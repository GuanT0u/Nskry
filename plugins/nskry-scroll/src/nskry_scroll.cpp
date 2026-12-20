#include "../../common/native_ui.h"
#include <shellscalingapi.h>
#include <dwmapi.h>
#include "nskry_toolbar_icons.h"
#include "nskry_toolbar_hint.h"
#include "nskry_plugin.h"
#include "scroll_composite.h"
#include "scroll_local_match.h"
#include "scroll_sampler.h"
#include "scroll_input.h"
#include "scroll_preferences.h"
#include "scroll_settings_ids.h"

#include <algorithm>
#include <cmath>
#include <climits>
#include <cstring>
#include <limits>
#include <new>
#include <string>
#include <utility>
#include <vector>

namespace {
constexpr UINT_PTR kCaptureTimer = 1;
// Sampling at roughly 11 fps lets a normal wheel/trackpad gesture be
// committed while it is still in flight, rather than only after it rests.
constexpr UINT kCaptureIntervalMs = 90;
constexpr UINT kAutoScrollIntervalMs = 450;
constexpr int kAutoWheelDelta = WHEEL_DELTA / 2;
constexpr int kAutoButton = 101, kCopyButton = 102, kEditButton = 103, kCancelButton = 104;
constexpr UINT kFocusSource = WM_APP + 1;
constexpr int kHorizontal = 109, kSaveButton = 110, kAutoLeftButton = 106, kVirtualCursorButton = 107, kDirection = 108;
using namespace nskry::scroll;
constexpr size_t kMaxStitchedBytes = 192ull * 1024 * 1024;
constexpr size_t kMaxWorkingBytes = 512ull * 1024 * 1024;

NskryPluginInfo kInfo{ sizeof(NskryPluginInfo), NSKRY_PLUGIN_API_VERSION,
    L"Long Screenshot", L"nskry-scroll", L"0.6.2", L"Nscry Team",
    L"Vertical and horizontal scrolling capture with live preview", nullptr,
    NSKRY_CAP_TOOLBAR_ACTION | NSKRY_CAP_NO_HOST_D3D, {} };

HINSTANCE ModuleHandle() noexcept {
    HMODULE module = nullptr;
    ::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&kInfo), &module);
    return module;
}

bool ReadBitmap(HBITMAP bitmap, Frame& frame) {
    return ReadBitmapInto(bitmap, frame);
}

HBITMAP MakeBitmap(const Frame& frame, ScrollAxis axis) {
    if (!ValidFrame(frame, kMaxStitchedBytes)) return nullptr;
    BITMAPINFO bmi{}; bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bmi.bmiHeader.biWidth = frame.width;
    bmi.bmiHeader.biHeight = -frame.height; bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    if (axis == ScrollAxis::Horizontal) {
        bmi.bmiHeader.biWidth = frame.height;
        bmi.bmiHeader.biHeight = -frame.width;
    }
    void* bits = nullptr; HBITMAP bitmap = ::CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) { if (bitmap) ::DeleteObject(bitmap); return nullptr; }
    if (axis == ScrollAxis::Horizontal)
        TransposePixels(frame, static_cast<unsigned int*>(bits));
    else
        std::memcpy(bits, frame.pixels.data(), frame.pixels.size() * sizeof(unsigned int));
    return bitmap;
}

void StyleAxis(HWND vertical, HWND horizontal, ScrollAxis axis, NskryUiTheme theme) {
    using namespace nskry::desktop_style;
    for (auto button : {vertical, horizontal}) {
        const bool active = (button == horizontal) == (axis == ScrollAxis::Horizontal);
        ::SendMessageW(button, BM_SETCHECK, active ? BST_CHECKED : BST_UNCHECKED, 0);
        StyleButton(button, theme, active ? ButtonRole::Primary : ButtonRole::Neutral);
    }
}

class ScrollCaptureUi {
    struct CaptureContext {
        RECT capturedRegion;
        HWND mainHwnd;
        HWND sourceHwnd;
        decltype(NskryHostContext::copyBitmapToClipboard) copyBitmapToClipboard;
        decltype(NskryHostContext::openBitmapEditor) openBitmapEditor;
        decltype(NskryHostContext::saveBitmapToFile) saveBitmapToFile;
    };
public:
    ScrollCaptureUi(const NskryHostContext& context, Frame first, bool chinese, NskryUiTheme theme)
        : m_context{context.capturedRegion, context.mainHwnd, context.sourceHwnd,
                    context.copyBitmapToClipboard, context.openBitmapEditor,
                    context.structSize >= offsetof(NskryHostContext, saveBitmapToFile) + sizeof(context.saveBitmapToFile)
                        ? context.saveBitmapToFile : nullptr},
          m_input(context.capturedRegion), m_stitched(std::move(first)), m_chinese(chinese), m_theme(theme) {}
    ~ScrollCaptureUi() { Cleanup(); }

    bool Run() {
        if (!RegisterClasses() || !CreateOverlay() || !CreatePanel())
            return false;
        MSG message{};
        while (!m_finished) {
            const BOOL status = ::GetMessageW(&message, nullptr, 0, 0);
            if (status <= 0) {
                if (status == 0) ::PostQuitMessage(static_cast<int>(message.wParam));
                break;
            }
            if ((message.hwnd == m_panel || ::IsChild(m_panel, message.hwnd)) &&
                ::IsDialogMessageW(m_panel, &message))
                continue;
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
        }
        return true;
    }

private:
    static LRESULT CALLBACK PanelProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) noexcept {
        auto* self = reinterpret_cast<ScrollCaptureUi*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) { self = static_cast<ScrollCaptureUi*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams); ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); self->m_panel = hwnd; }
        if (!self) return ::DefWindowProcW(hwnd, message, wp, lp);
        try { return self->HandlePanel(message, wp, lp); }
        catch (const std::bad_alloc&) { self->Abort(self->Text(L"Not enough memory to continue capture", L"内存不足，无法继续长截图。")); return 0; }
        catch (...) { self->Abort(self->Text(L"Long screenshot stopped after an unexpected error", L"长截图遇到意外错误。")); return 0; }
    }
    static LRESULT CALLBACK OverlayProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) noexcept {
        auto* self = reinterpret_cast<ScrollCaptureUi*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (message == WM_NCCREATE) { self = static_cast<ScrollCaptureUi*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams); ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); self->m_overlay = hwnd; }
        if (!self || message != WM_PAINT) return ::DefWindowProcW(hwnd, message, wp, lp);
        try { return self->PaintOverlay(); }
        catch (...) { self->Abort(self->Text(L"Long screenshot preview could not be drawn", L"无法绘制长截图预览。")); return 0; }
    }

    static bool RegisterClasses() noexcept {
        static const bool registered = []() noexcept {
        const HINSTANCE module = ModuleHandle(); if (!module) return false;
        WNDCLASSEXW panel{}; panel.cbSize = sizeof(panel); panel.lpfnWndProc = PanelProc; panel.hInstance = module;
        panel.hCursor = ::LoadCursorW(nullptr, IDC_ARROW); panel.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1); panel.lpszClassName = L"NskryScrollPanel";
        if (!::RegisterClassExW(&panel) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        WNDCLASSEXW overlay = panel; overlay.lpfnWndProc = OverlayProc; overlay.hbrBackground = nullptr; overlay.lpszClassName = L"NskryScrollOverlay";
        if (!::RegisterClassExW(&overlay) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;
        return true;
        }();
        return registered;
    }

    bool CreateOverlay() noexcept {
        m_virtual = { ::GetSystemMetrics(SM_XVIRTUALSCREEN), ::GetSystemMetrics(SM_YVIRTUALSCREEN),
            ::GetSystemMetrics(SM_XVIRTUALSCREEN) + ::GetSystemMetrics(SM_CXVIRTUALSCREEN), ::GetSystemMetrics(SM_YVIRTUALSCREEN) + ::GetSystemMetrics(SM_CYVIRTUALSCREEN) };
        if (m_virtual.right <= m_virtual.left || m_virtual.bottom <= m_virtual.top) return false;
        m_overlay = ::CreateWindowExW(WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_TOPMOST | WS_EX_NOACTIVATE,
            L"NskryScrollOverlay", L"", WS_POPUP, m_virtual.left, m_virtual.top, m_virtual.right - m_virtual.left, m_virtual.bottom - m_virtual.top,
            nullptr, nullptr, ModuleHandle(), this);
        if (!m_overlay || !::SetLayeredWindowAttributes(m_overlay, RGB(255, 0, 255), 170, LWA_COLORKEY | LWA_ALPHA)) return false;
        ::ShowWindow(m_overlay, SW_SHOWNOACTIVATE); return true;
    }

    const wchar_t* Text(const wchar_t* en, const wchar_t* zh) const noexcept {
        return m_chinese ? zh : en;
    }

    bool CreatePanel() {
        const RECT region = m_context.capturedRegion;
        const HMONITOR display = ::MonitorFromRect(&region, MONITOR_DEFAULTTONEAREST);
        MONITORINFO monitor{sizeof(monitor)};
        if (!::GetMonitorInfoW(display, &monitor))
            return false;
        const RECT work = monitor.rcWork;
        UINT dpi = 96, dpiY = 96;
        if (FAILED(::GetDpiForMonitor(display, MDT_EFFECTIVE_DPI, &dpi, &dpiY)))
            dpi = 96;
        const auto dip = [dpi](int n) { return ::MulDiv(n, dpi, 96); };
        const int margin = dip(12);
        const int width = (std::min)(dip(292), static_cast<int>(work.right - work.left) - 2 * margin);
        const int height = (std::min)(dip(528), static_cast<int>(work.bottom - work.top) - 2 * margin);
        if (width < dip(238) || height < dip(232))
            return false;
        int x = region.right + margin;
        const int left = region.left - margin - width;
        if (x + width > work.right - margin)
            x = left >= work.left + margin ? left : work.right - margin - width;
        const int y = std::clamp<int>(region.top, work.top + margin, work.bottom - margin - height);
        m_panel = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_TOPMOST, L"NskryScrollPanel",
            Text(L"Scrolling capture", L"长截图"), WS_POPUP | WS_CLIPCHILDREN,
            x, y, width, height, m_context.mainHwnd, nullptr, ModuleHandle(), this);
        if (!m_panel)
            return false;
        const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        ::DwmSetWindowAttribute(m_panel, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        m_panelExcludedFromCapture = ::SetWindowDisplayAffinity(m_panel, WDA_EXCLUDEFROMCAPTURE) != FALSE;

        const auto control = [&](const wchar_t* type, const wchar_t* label, DWORD style, int id) {
            return ::CreateWindowExW(0, type, label, WS_CHILD | WS_VISIBLE | style, 0, 0, 1, 1,
                m_panel, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        };
        const auto button = [&](int id, const wchar_t* label, DWORD style = 0) {
            return control(L"BUTTON", label, WS_TABSTOP | BS_MULTILINE | style, id);
        };
        constexpr DWORD option = BS_AUTORADIOBUTTON | BS_PUSHLIKE;
        m_direction = button(kDirection, Text(L"Vertical", L"竖向"), option | WS_GROUP);
        m_horizontal = button(kHorizontal, Text(L"Horizontal", L"横向"), option);
        m_virtualCursorButton = button(kVirtualCursorButton, Text(L"Virtual cursor", L"虚拟光标"), BS_AUTOCHECKBOX | WS_GROUP);
        m_status = control(L"STATIC", L"", SS_LEFT | SS_NOPREFIX, 0);
        const auto action = [&](int id, const wchar_t* label) {
            auto child = button(id, label, BS_OWNERDRAW);
            if (child) m_hints.Add(m_panel, child, {}, label, true);
            return child;
        };
        m_autoLeft = action(kAutoLeftButton, Text(L"Auto scroll left", L"自动向左"));
        m_autoButton = action(kAutoButton, Text(L"Auto scroll down", L"自动向下"));
        m_edit = action(kEditButton, Text(L"Edit", L"编辑"));
        m_close = action(kCancelButton, Text(L"Cancel", L"取消"));
        m_save = action(kSaveButton, Text(L"Save", L"保存"));
        m_copy = action(kCopyButton, Text(L"Copy", L"复制"));
        if (!m_horizontal || !m_direction || !m_save || !m_autoLeft || !m_autoButton ||
            !m_copy || !m_edit || !m_close || !m_virtualCursorButton || !m_status)
            return false;
        nskry::native_controls::StyleWindow(m_panel, m_theme);
        if (!m_context.saveBitmapToFile) ::ShowWindow(m_save, SW_HIDE);
        const auto preferences = LoadScrollPreferences();
        const bool vertical = SupportsAxis(m_stitched.width, m_stitched.height, ScrollAxis::Vertical);
        const bool horizontal = SupportsAxis(m_stitched.width, m_stitched.height, ScrollAxis::Horizontal) &&
            m_stitched.pixels.size() <= kMaxWorkingBytes / (5 * sizeof(unsigned int));
        if (!vertical && !horizontal) return false;
        ::EnableWindow(m_direction, vertical);
        ::EnableWindow(m_horizontal, horizontal);
        ::SendMessageW(m_virtualCursorButton, BM_SETCHECK, preferences.virtualCursor ? BST_CHECKED : BST_UNCHECKED, 0);
        const auto axis = !vertical ? ScrollAxis::Horizontal : !horizontal ? ScrollAxis::Vertical : preferences.axis;
        if (!BeginCapture(axis)) return false;
        ::ShowWindow(m_panel, SW_SHOW);
        ::SendMessageW(m_panel, WM_CHANGEUISTATE, MAKEWPARAM(UIS_INITIALIZE, 0), 0);
        ::SetFocus(Horizontal() ? m_horizontal : m_direction);
        ::UpdateWindow(m_panel);
        return true;
    }

    bool LayoutPanel(UINT dpi) {
        const auto dip = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
        const int margin = dip(12), gap = dip(8);
        HFONT font = nullptr;
        NONCLIENTMETRICSW metrics{sizeof(metrics)};
        if (::SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi))
            font = ::CreateFontIndirectW(&metrics.lfMessageFont);
        if (!font) font = static_cast<HFONT>(::GetStockObject(DEFAULT_GUI_FONT));
        HDC dc = ::GetDC(m_panel);
        TEXTMETRICW textMetrics{};
        if (dc) {
            const auto old = ::SelectObject(dc, font);
            ::GetTextMetricsW(dc, &textMetrics);
            ::SelectObject(dc, old);
            ::ReleaseDC(m_panel, dc);
        }
        const int line = (std::max)(dip(16), static_cast<int>(textMetrics.tmHeight));
        const int row = (std::max)(dip(32), line + 2 * gap);
        RECT client{};
        ::GetClientRect(m_panel, &client);
        const int content = client.right - 2 * margin;
        const int footer = client.bottom - margin - row;
        const int statusY = margin + row + gap;
        const RECT preview{margin, statusY + 2 * line + gap, client.right - margin, footer - gap};
        if (preview.bottom <= preview.top || content <= 4 * gap) {
            if (font != ::GetStockObject(DEFAULT_GUI_FONT)) ::DeleteObject(font);
            return false;
        }
        const auto move = [&](HWND child, int x, int y, int w, int h) {
            ::SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(font), FALSE);
            ::SetWindowPos(child, nullptr, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
        };
        const int segment = (content - gap) * 30 / 100;
        move(m_direction, margin, margin, segment, row);
        move(m_horizontal, margin + segment + dip(2), margin, segment, row);
        move(m_virtualCursorButton, margin + 2 * segment + gap, margin, content - 2 * segment - gap, row);
        move(m_status, margin, statusY, content, 2 * line);
        const int step = content / 6, size = (std::min)(step - dip(2), row);
        int x = margin;
        if (Horizontal()) { move(m_autoLeft, x, footer, size, row); x += step; }
        move(m_autoButton, x, footer, size, row);
        move(m_edit, x + step, footer, size, row);
        x = client.right - margin - size;
        move(m_copy, x, footer, size, row);
        if (m_context.saveBitmapToFile) { x -= step; move(m_save, x, footer, size, row); }
        move(m_close, x - step, footer, size, row);
        if (m_font) ::DeleteObject(m_font);
        m_font = font == ::GetStockObject(DEFAULT_GUI_FONT) ? nullptr : font;
        m_previewPixels.resize(size_t(preview.right - preview.left) * (preview.bottom - preview.top));
        m_preview = preview;
        ::InvalidateRect(m_panel, nullptr, TRUE);
        return true;
    }

    LRESULT HandlePanel(UINT message, WPARAM wp, LPARAM lp) {
        switch (message) {
        case WM_DPICHANGED: {
            const auto& bounds = *reinterpret_cast<const RECT*>(lp);
            ::SetWindowPos(m_panel, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                           bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
            LayoutPanel(LOWORD(wp));
            return 0;
        }
        case kFocusSource:
            if (!m_virtualCursor && ::GetForegroundWindow() == m_panel)
                ::SetForegroundWindow(::GetAncestor(m_context.sourceHwnd, GA_ROOT));
            return 0;
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL: {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            if (m_virtualCursor && m_timerRunning && ::ScreenToClient(m_panel, &point) &&
                ::PtInRect(&m_preview, point)) {
                ForwardPreviewWheel(message, wp);
                return 0;
            }
            break;
        }
        case WM_DRAWITEM: {
            using namespace nskry;
            const auto& item = *reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            EditorIcon icon{};
            switch (item.CtlID) {
            case kAutoLeftButton: icon = m_autoDirection < 0 ? EditorIcon::Pause : EditorIcon::AutoLeft; break;
            case kAutoButton: icon = m_autoDirection > 0 ? EditorIcon::Pause :
                Horizontal() ? EditorIcon::AutoRight : EditorIcon::AutoDown; break;
            case kCopyButton: icon = EditorIcon::Check; break;
            case kSaveButton: icon = EditorIcon::Save; break;
            case kCancelButton: icon = EditorIcon::Close; break;
            case kEditButton: icon = EditorIcon::Edit; break;
            default: return FALSE;
            }
            DrawToolbarButton(item, icon, plugin_ui::Colors(m_theme), item.CtlID == kCopyButton);
            return TRUE;
        }
        case WM_LBUTTONDOWN:
            if (m_virtualCursor && PinPreviewPoint({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)})) {
                ::SetFocus(m_panel);
                return 0;
            }
            return ::SendMessageW(m_panel, WM_NCLBUTTONDOWN, HTCAPTION, ::GetMessagePos());
        case DM_GETDEFID:
            return MAKELONG(kCopyButton, DC_HASDEFID);
        case WM_TIMER:
            if (!m_exporting && m_timerRunning && wp == kCaptureTimer)
                Tick();
            return 0;
        case WM_COMMAND:
            switch (LOWORD(wp)) {
            case kDirection:
            case kHorizontal:
                if (!m_captureLocked && HIWORD(wp) == BN_CLICKED && ::IsWindowEnabled(::GetDlgItem(m_panel, LOWORD(wp))))
                    BeginCapture(LOWORD(wp) == kHorizontal ? ScrollAxis::Horizontal : ScrollAxis::Vertical);
                return 0;
            case kVirtualCursorButton:
                if (!m_captureLocked) {
                    SetVirtualCursor();
                    ::PostMessageW(m_panel, kFocusSource, 0, 0);
                }
                return 0;
            case kAutoButton: if (m_timerRunning) ToggleAuto(1); return 0;
            case kAutoLeftButton: if (m_timerRunning && Horizontal()) ToggleAuto(-1); return 0;
            case kSaveButton: if (m_timerRunning && m_context.saveBitmapToFile) Export(true); return 0;
            case IDOK:
            case kCopyButton: if (m_timerRunning) Export(false); return 0;
            case kEditButton: if (m_timerRunning) Edit(); return 0;
            case kCancelButton:
            case IDCANCEL: Finish(); return 0;
            }
            break;
        case WM_ERASEBKGND: return nskry::plugin_ui::Background(m_panel, wp, m_theme);
        case WM_CTLCOLORLISTBOX: return nskry::plugin_ui::ControlColors(wp, m_theme, true);
        case WM_CTLCOLORSTATIC: return nskry::plugin_ui::ControlColors(wp, m_theme);
        case WM_PAINT: PaintPanel(); return 0;
        case WM_CLOSE: Finish(); return 0;
        }
        return ::DefWindowProcW(m_panel, message, wp, lp);
    }

    LRESULT PaintOverlay() {
        PAINTSTRUCT paint{}; HDC dc = ::BeginPaint(m_overlay, &paint); if (!dc) return 0;
        RECT client{}; ::GetClientRect(m_overlay, &client);
        HBRUSH dim = ::CreateSolidBrush(RGB(0, 0, 0)); if (dim) { ::FillRect(dc, &client, dim); ::DeleteObject(dim); }
        RECT clear = m_context.capturedRegion; ::OffsetRect(&clear, -m_virtual.left, -m_virtual.top);
        HBRUSH key = ::CreateSolidBrush(RGB(255, 0, 255)); if (key) { ::FillRect(dc, &clear, key); ::DeleteObject(key); }
        HBRUSH border = ::CreateSolidBrush(nskry::plugin_ui::Colors(m_theme).accent);
        RECT top{ clear.left - 2, clear.top - 2, clear.right + 2, clear.top };
        RECT bottom{ clear.left - 2, clear.bottom, clear.right + 2, clear.bottom + 2 };
        RECT left{ clear.left - 2, clear.top, clear.left, clear.bottom };
        RECT right{ clear.right, clear.top, clear.right + 2, clear.bottom };
        if (border) {
            ::FillRect(dc, &top, border); ::FillRect(dc, &bottom, border); ::FillRect(dc, &left, border); ::FillRect(dc, &right, border);
            ::DeleteObject(border);
        }
        ::EndPaint(m_overlay, &paint); return 0;
    }

    void PaintPanel() {
        PAINTSTRUCT paint{}; HDC dc = ::BeginPaint(m_panel, &paint); if (!dc) return;
        const RECT preview = m_preview;
        m_drawnPreview = {};
        const auto colors = nskry::plugin_ui::Colors(m_theme);
        const auto background = nskry::desktop_style::HighContrast() ? colors.panel :
            GetRValue(colors.window) < 128 ? RGB(23,23,23) : RGB(235,235,235);
        ::FillRect(dc, &preview, nskry::plugin_ui::Brush(dc, background));
        if (ValidFrame(m_stitched, kMaxStitchedBytes) && preview.right > preview.left && preview.bottom > preview.top) {
            if (!PaintStitchedPreview(dc, preview, m_stitched, m_axis, m_previewPixels, m_drawnPreview)) {
                ::EndPaint(m_panel, &paint);
                return;
            }
            const int x = m_drawnPreview.left, y = m_drawnPreview.top;
            const int dw = m_drawnPreview.right - x, dh = m_drawnPreview.bottom - y;
            if (m_virtualCursor) {
                POINT target = m_input.Offset(m_axis, m_fixed);
                if (Horizontal()) target.x += m_position;
                else target.y += m_position;
                const int markerX = x + ::MulDiv(target.x, dw - 1, OutputWidth());
                const int markerY = y + ::MulDiv(target.y, dh - 1, OutputHeight());
                const auto light = static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH));
                const auto dark = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
                RECT ring{markerX - 6, markerY - 6, markerX + 7, markerY + 7};
                ::FrameRect(dc, &ring, dark);
                ::InflateRect(&ring, -1, -1);
                ::FrameRect(dc, &ring, light);
            }
        }
        ::EndPaint(m_panel, &paint);
    }

    bool PanelOverlapsCapture() const { RECT panel{}, intersection{}; return !m_panelExcludedFromCapture && m_panel && ::GetWindowRect(m_panel, &panel) && ::IntersectRect(&intersection, &panel, &m_context.capturedRegion) != FALSE; }

    bool Horizontal() const noexcept { return m_axis == ScrollAxis::Horizontal; }
    int OutputWidth() const noexcept { return Horizontal() ? m_stitched.height : m_stitched.width; }
    int OutputHeight() const noexcept { return Horizontal() ? m_stitched.width : m_stitched.height; }

    bool CaptureFrame(Frame &frame, ScrollAxis axis) {
        const bool hide = PanelOverlapsCapture();
        if (hide) { ::ShowWindow(m_panel, SW_HIDE); ::Sleep(15); }
        const bool captured = m_sampler.CaptureScreen(m_context.capturedRegion, axis, frame);
        if (hide) ::ShowWindow(m_panel, SW_SHOWNOACTIVATE);
        return captured;
    }

    const wchar_t* VirtualCursorHint() const noexcept {
        return Text(L"Scroll on preview · Click to aim",
                    L"在预览上滚动，点击定位光标");
    }

    void SetVirtualCursor() {
        m_virtualCursor = ::SendMessageW(m_virtualCursorButton, BM_GETCHECK, 0, 0) == BST_CHECKED;
        if (!m_virtualCursor)
            m_input.Reset();
        if (m_virtualCursor && PanelOverlapsCapture()) {
            m_virtualCursor = false;
            m_input.Reset();
            ::SendMessageW(m_virtualCursorButton, BM_SETCHECK, BST_UNCHECKED, 0);
            SetStatus(Text(L"Move the preview outside the selection to use the virtual cursor.",
                           L"请将预览移出选区，再启用虚拟光标。"));
        } else if (m_virtualCursor) {
            SetStatus(VirtualCursorHint(), true);
        } else {
            SetStatus(Horizontal() ? Text(L"Scroll left or right in the selection", L"在选区内左右滚动")
                                   : Text(L"Scroll up or down in the selection", L"在选区内上下滚动"), true);
        }
        ::InvalidateRect(m_panel, &m_preview, FALSE);
    }

    bool PinPreviewPoint(POINT point) {
        if (!::PtInRect(&m_drawnPreview, point))
            return false;
        POINT offset{
            static_cast<LONG>(int64_t(point.x - m_drawnPreview.left) * OutputWidth() /
                              (m_drawnPreview.right - m_drawnPreview.left)),
            static_cast<LONG>(int64_t(point.y - m_drawnPreview.top) * OutputHeight() /
                              (m_drawnPreview.bottom - m_drawnPreview.top))};
        if (Horizontal()) offset.x -= m_position;
        else offset.y -= m_position;
        const RECT viewport{0, 0, m_context.capturedRegion.right - m_context.capturedRegion.left,
                            m_context.capturedRegion.bottom - m_context.capturedRegion.top};
        if (!::PtInRect(&viewport, offset)) {
            SetStatus(Text(L"Choose a point in the current viewport.", L"请点击对应当前可见内容的位置。"));
            return true;
        }
        m_input.Pin(offset);
        SetStatus(VirtualCursorHint(), true);
        ::InvalidateRect(m_panel, &m_preview, FALSE);
        return true;
    }

    bool SendWheel(int delta) {
        if (!m_input.PostWheel(m_context.sourceHwnd, m_panel, m_axis, m_fixed, delta)) {
            SetAutoDirection(0);
            SetStatus(Text(L"Could not send scroll input. Bring the source window back into view.",
                           L"无法发送滚动输入。请确认源窗口可见。"));
            return false;
        }
        return true;
    }

    void ForwardPreviewWheel(UINT message, WPARAM wheel) {
        if (PanelOverlapsCapture()) {
            ::SendMessageW(m_virtualCursorButton, BM_SETCHECK, BST_UNCHECKED, 0);
            SetVirtualCursor();
            SetStatus(Text(L"Move the preview outside the selection to use the virtual cursor.",
                           L"请将预览移出选区，再启用虚拟光标。"));
            return;
        }
        const int delta = ScrollInput::ManualDelta(m_axis, message, wheel);
        if (!delta || !SendWheel(delta))
            return;
        SetAutoDirection(0);
        m_waitingForSettle = false;
        m_noProgressCount = 0;
        SetStatus(VirtualCursorHint(), true);
    }

    void LockCapture() {
        if (m_captureLocked) return;
        m_captureLocked = true;
        // Keep the chosen direction highlighted even after the axis locks.
        ::EnableWindow(Horizontal() ? m_direction : m_horizontal, FALSE);
        ::EnableWindow(m_virtualCursorButton, FALSE);
    }

    bool BeginCapture(ScrollAxis axis) {
        if (m_timerRunning && m_axis == axis) return true;
        if (!m_timerRunning && !::SetTimer(m_panel, kCaptureTimer, kCaptureIntervalMs, nullptr))
            return false;
        m_timerRunning = true;
        // Before the first stitch an axis change simply establishes a fresh baseline.
        Frame fresh;
        if (CaptureFrame(fresh, axis))
            m_last = std::move(fresh);
        else
            m_last = m_axis == axis ? m_stitched : OrientFrame(std::move(m_stitched), ScrollAxis::Horizontal);
        m_axis = axis;
        m_stitched = m_last;
        m_probe = {};
        m_rejectedAtRest = m_waitingForSettle = false;
        m_stableSamples = m_noProgressCount = 0;

        StyleAxis(m_direction, m_horizontal, axis, m_theme);
        if (!LayoutPanel(::GetDpiForWindow(m_panel))) return false;
        ::ShowWindow(m_autoLeft, Horizontal() ? SW_SHOWNOACTIVATE : SW_HIDE);
        ::EnableWindow(m_autoLeft, Horizontal());
        SetAutoDirection(0);
        SetVirtualCursor();
        ::PostMessageW(m_panel, kFocusSource, 0, 0);
        return true;
    }

    void SetStatus(const wchar_t* detail, bool showSize = false) {
        // Alignment errors get both lines. Routine prompts share the space with the live dimensions.
        std::wstring status = detail ? detail : L"";
        if (showSize || status.empty()) {
            if (!status.empty()) status += L"\n";
            status += std::to_wstring(OutputWidth()) + L" × " + std::to_wstring(OutputHeight()) + L" px";
        }
        if (status != m_displayStatus) {
            m_displayStatus = std::move(status);
            ::SetWindowTextW(m_status, m_displayStatus.c_str());
        }
    }

    void UpdateCaptureStatus() {
        SetStatus(m_autoDirection ? Text(L"Auto-scrolling", L"自动滚动中") : m_virtualCursor ? VirtualCursorHint() : nullptr, true);
        ::InvalidateRect(m_panel, nullptr, FALSE);
    }

    // Commits only a bounded, confidently aligned increment.  This is called
    // while the page is still moving as well as at its final resting point.
    bool CommitFrame(Frame&& next, int maximumAdvance) {
        Alignment alignment = FindAlignment(m_last, next, maximumAdvance, m_haveAlignment ? &m_fixed : nullptr);
        if (!alignment.shift && alignment.issue != Alignment::Issue::LayoutChanged &&
            !m_probe.pixels.empty() && !SameFrame(m_probe, next)) {
            const auto bridge = BridgeAlignment(m_last, m_probe, next, maximumAdvance,
                                                m_haveAlignment ? &m_fixed : nullptr);
            const auto trial = PlaceFrame(m_position, bridge.shift, next.height, m_stitched.height);
            if (bridge.shift && (trial.prepend || trial.append))
                alignment = bridge;
        }
        const int advance = alignment.shift;
        m_alignmentHint = m_haveAlignment ? Text(L"Could not align · scroll back to the last captured position", L"这一步没有拼上。请回到上次成功的位置。")
                                         : Text(L"First step did not match. Scroll back and try a smaller step.", L"首步没有拼上。请往回滚，再缩小滚动幅度。");
        if (!advance) {
            if (alignment.issue == Alignment::Issue::LayoutChanged)
                m_alignmentHint = Text(L"Layout changed · reselect the scrolling pane", L"布局已改变，请重新框选滚动区域。");
            if (alignment.issue == Alignment::Issue::MixedMotion)
                m_alignmentHint = Text(L"Fixed background · select a smaller scrolling region", L"检测到固定背景，请缩小选区。");
            return false;
        }
        if (m_haveAlignment && alignment.fixed != m_fixed) {
            m_alignmentHint = Text(L"Scrolling pane changed · start a new capture", L"滚动区域已改变，请重新开始长截图。");
            return false;
        }
        const Placement placement = PlaceFrame(m_position, advance, next.height, m_stitched.height);
        // Keep the user's selection bitmap available for Copy/Edit until
        // the live baseline has actually produced a verified extension.
        const auto &mosaic = m_haveAlignment ? m_stitched : m_last;
        const auto join = FindJoin(mosaic, m_last, next, placement, alignment);
        if (join.row < 0 && join.path.empty()) {
            m_alignmentHint = Text(L"No clean join · avoid fixed overlays or scroll back", L"这一步没有拼上。请避开悬浮元素或往回滚一点。");
            return false;
        }
        const size_t width = next.width - alignment.fixed.left - alignment.fixed.right;
        const size_t newPixels = (size_t(m_stitched.height) + placement.prepend + placement.append) * width;
        const size_t maxPixels = kMaxStitchedBytes / sizeof(unsigned int);
        if (newPixels > maxPixels) {
            SetAutoDirection(0);
            m_alignmentHint = Text(L"Maximum capture size reached", L"已达到尺寸上限，仍可复制或编辑当前结果。"); return false;
        }
        if (newPixels > m_stitched.pixels.capacity()) {
            constexpr size_t growthPixels = (16ull * 1024 * 1024) / sizeof(unsigned int);
            const size_t targetCapacity = (std::min)(maxPixels, (std::max)(newPixels, m_stitched.pixels.capacity() + growthPixels));
            const size_t residentBytes = (m_stitched.pixels.capacity() + targetCapacity + m_last.pixels.capacity() +
                m_probe.pixels.capacity() + next.pixels.capacity()) * sizeof(unsigned int);
            const size_t samplingBytes = (targetCapacity + 4 * next.pixels.size()) * sizeof(unsigned int);
            if (residentBytes > kMaxWorkingBytes || (Horizontal() && samplingBytes > kMaxWorkingBytes)) {
                SetAutoDirection(0);
                m_alignmentHint = Text(L"Capture stopped at the memory safety limit", L"已达到内存上限，仍可复制或编辑当前结果。"); return false;
            }
            m_stitched.pixels.reserve(targetCapacity);
        }
        if (!m_haveAlignment)
            std::copy(m_last.pixels.begin(), m_last.pixels.end(), m_stitched.pixels.begin());
        Extend(m_stitched, next, placement, alignment.fixed, join.row, join.path);
        m_fixed = alignment.fixed;
        m_haveAlignment = true;
        LockCapture();
        m_position = placement.top + placement.prepend;
        m_sampler.Recycle(std::move(m_last));
        m_sampler.Recycle(std::move(m_probe));
        m_last = std::move(next); m_probe = {};
        m_noProgressCount = 0; m_autoStepAdvanced = true; UpdateCaptureStatus();
        return true;
    }

    void Tick() {
        if (m_autoDirection && !m_waitingForSettle && ::GetTickCount64() - m_lastAutoScroll >= kAutoScrollIntervalMs) {
            // Half a notch leaves enough overlap for alignment.
            const int delta = (Horizontal() ? m_autoDirection : -m_autoDirection) * kAutoWheelDelta;
            if (SendWheel(delta)) {
                m_waitingForSettle = true; m_autoStepAdvanced = false; m_stableSamples = 0;
                return;
            }
        }
        Frame next;
        struct RecycleGuard {
            ScrollFrameSampler& sampler;
            Frame& frame;
            ~RecycleGuard() { if (!frame.pixels.empty()) sampler.Recycle(std::move(frame)); }
        } recycleNext{m_sampler, next};
        if (!CaptureFrame(next, m_axis))
            return;
        const int advanceLimit = (std::max)(24, m_last.height * 70 / 100);
        // The last accepted frame is also the probe until an unaligned frame
        // needs to be retained for bridging or a retry after settling.
        if (!m_probe.pixels.empty() && SameFrame(m_last, next)) {
            // Returning to the last accepted position ends the failed attempt.
            m_sampler.Recycle(std::move(m_probe));
            m_probe = {};
            m_rejectedAtRest = false;
            m_stableSamples = 0;
            if (m_haveAlignment) UpdateCaptureStatus();
            else SetVirtualCursor();
        } else if (!SameFrame(m_probe.pixels.empty() ? m_last : m_probe, next)) {
            m_rejectedAtRest = false;
            // Do not defer all work until scrolling stops.  Small deltas are
            // appended as they arrive. A live step may cover up to 70% of the
            // viewport, which handles ordinary wheel and trackpad gestures;
            // movements beyond the searchable overlap remain safely rejected.
            if (!CommitFrame(std::move(next), advanceLimit)) {
                m_sampler.Recycle(std::move(m_probe));
                m_probe = std::move(next);
                SetStatus(m_alignmentHint);
            }
            m_stableSamples = 0;
            return;
        }
        if (m_rejectedAtRest && !m_waitingForSettle) return;
        if (++m_stableSamples < 2) return;
        m_stableSamples = 0;
        if (m_probe.pixels.empty()) {
            if (m_waitingForSettle) {
                m_waitingForSettle = false; m_lastAutoScroll = ::GetTickCount64();
                if (!m_autoStepAdvanced && ++m_noProgressCount >= 2) {
                    SetAutoDirection(0);
                    SetStatus(Text(L"No further scroll in this direction.", L"该方向没有新增内容。可手动滚动或导出。"));
                }
            }
            return;
        }
        // The resting frame is always checked too, so the last short movement
        // is not lost even if it happened just before the user released input.
        if (!CommitFrame(std::move(next), advanceLimit)) {
            m_sampler.Recycle(std::move(m_probe));
            m_probe = std::move(next); m_waitingForSettle = false; m_rejectedAtRest = true;
            SetAutoDirection(0);
            SetStatus(m_alignmentHint);
            return;
        }
        m_waitingForSettle = false; m_lastAutoScroll = ::GetTickCount64(); m_noProgressCount = 0;
    }

    void SetAutoDirection(int direction) {
        m_autoDirection = direction;
        const auto update = [&](HWND button, const wchar_t* label) {
            if (!button) return;
            ::SetWindowTextW(button, label);
            m_hints.SetText(button, label);
            ::InvalidateRect(button, nullptr, FALSE);
        };
        const auto pause = Text(L"Pause", L"暂停");
        update(m_autoButton, direction > 0 ? pause : Horizontal() ? Text(L"Auto scroll right", L"自动向右") : Text(L"Auto scroll down", L"自动向下"));
        update(m_autoLeft, direction < 0 ? pause : Text(L"Auto scroll left", L"自动向左"));
    }

    void ToggleAuto(int direction) {
        SetAutoDirection(m_autoDirection == direction ? 0 : direction);
        if (m_autoDirection) LockCapture();
        m_waitingForSettle = false;
        m_lastAutoScroll = m_autoDirection ? 0 : ::GetTickCount64();
        m_noProgressCount = 0;
        SetStatus(m_autoDirection ? Text(L"Auto scrolling…", L"自动滚动中…") : m_virtualCursor ? VirtualCursorHint() : Text(L"Paused · manual scrolling enabled", L"已暂停自动滚动，仍可手动滚动。"));
        ::PostMessageW(m_panel, kFocusSource, 0, 0);
    }

    void Export(bool save) {
        if (m_finished || m_exporting) return;
        if (!save && !m_context.copyBitmapToClipboard) { SetStatus(Text(L"Clipboard service is unavailable", L"剪贴板暂不可用。")); return; }
        HBITMAP bitmap = MakeBitmap(m_stitched, m_axis);
        if (!bitmap) { SetStatus(Text(L"Could not create the final bitmap", L"无法生成结果图片。")); return; }
        int32_t done = 0;
        m_exporting = true;
        try {
            if (save) SetAutoDirection(0);
            done = save ? m_context.saveBitmapToFile(m_panel, bitmap, m_context.sourceHwnd)
                        : m_context.copyBitmapToClipboard(bitmap);
        } catch (...) { ::DeleteObject(bitmap); throw; }
        m_exporting = false;
        ::DeleteObject(bitmap);
        if (!done) {
            SetStatus(save ? Text(L"Not saved. Continue scrolling or retry.", L"未保存，可继续滚动或重新保存。")
                           : Text(L"Could not copy the image to the clipboard", L"无法复制到剪贴板，请重试。"));
            return;
        }
        Finish();
    }

    void StopSampling() noexcept {
        if (m_timerRunning && m_panel) ::KillTimer(m_panel, kCaptureTimer);
        m_timerRunning = false;
    }

    void Finish() noexcept {
        if (m_finished) return;
        StopSampling();
        m_finished = true; if (m_panel) ::PostMessageW(m_panel, WM_NULL, 0, 0);
    }

    void Edit() {
        if (m_finished) return;
        if (!m_context.openBitmapEditor) { SetStatus(Text(L"Bitmap editor is unavailable", L"图片编辑器暂不可用。")); return; }
        HBITMAP bitmap = MakeBitmap(m_stitched, m_axis); if (!bitmap) { SetStatus(Text(L"Could not create the final bitmap", L"无法生成结果图片。")); return; }
        try { m_context.openBitmapEditor(bitmap, OutputWidth(), OutputHeight()); }
        catch (...) { ::DeleteObject(bitmap); throw; }
        Finish();
    }

    void Abort(const wchar_t* message) noexcept {
        m_autoDirection = 0;
        if (m_status && message) ::SetWindowTextW(m_status, message);
        Finish();
    }

    void Cleanup() noexcept {
        StopSampling();
        if (m_panel && ::IsWindow(m_panel)) ::DestroyWindow(m_panel);
        m_panel = nullptr; m_autoButton = nullptr; m_status = nullptr;
        if (m_font) { ::DeleteObject(m_font); m_font = nullptr; }
        if (m_overlay && ::IsWindow(m_overlay)) ::DestroyWindow(m_overlay);
        m_overlay = nullptr;
    }

    CaptureContext m_context;
    ScrollInput m_input;
    ScrollFrameSampler m_sampler;
    Frame m_last, m_probe, m_stitched;
    std::vector<unsigned int> m_previewPixels;
    RECT m_virtual{};
    const bool m_chinese;
    const NskryUiTheme m_theme;
    RECT m_preview{}, m_drawnPreview{};
    HFONT m_font{};
    HWND m_close{}, m_horizontal{}, m_virtualCursorButton{};
    HWND m_panel{}, m_overlay{}, m_direction{}, m_save{}, m_autoLeft{}, m_autoButton{}, m_copy{}, m_edit{}, m_status{};
    ScrollAxis m_axis = ScrollAxis::Vertical;
    int m_autoDirection = 0;
    nskry::ToolbarHint m_hints{[] { return nskry::plugin_ui::Colors(nskry::plugin_ui::preferences.theme); }};
    bool m_exporting = false;
    bool m_captureLocked = false;
    bool m_finished = false, m_waitingForSettle = false, m_autoStepAdvanced = false, m_timerRunning = false;
    bool m_panelExcludedFromCapture = false, m_virtualCursor = false;
    FixedBands m_fixed{};
    const wchar_t* m_alignmentHint = L"";
    std::wstring m_displayStatus;
    bool m_haveAlignment = false;
    bool m_rejectedAtRest = false;
    int m_position = 0; // Viewport origin on the stitch axis, rebased after prepending.
    int m_stableSamples = 0, m_noProgressCount = 0; ULONGLONG m_lastAutoScroll{};
};
} // namespace

extern "C" NSKRY_API const NskryPluginInfo* NSKRY_CALL nskry_plugin_info() { return &kInfo; }
extern "C" NSKRY_API int32_t NSKRY_CALL nskry_plugin_init(const NskryHostContext* context) {
    return context && context->structSize >= NSKRY_HOST_CONTEXT_API2_BASE_SIZE &&
        context->apiVersion == NSKRY_PLUGIN_API_VERSION ? 1 : 0;
}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_shutdown() {}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_set_ui_preferences_v1(const NskryUiPreferencesV1* ui) {
    nskry::plugin_ui::SetPreferences(ui);
}

extern "C" NSKRY_API int32_t NSKRY_CALL nskry_plugin_show_settings_v1(HWND owner) {
    return ::DialogBoxParamW(ModuleHandle(), MAKEINTRESOURCEW(IDD_SCROLL_SETTINGS), owner,
        [](HWND dialog, UINT message, WPARAM wp, LPARAM) -> INT_PTR {
            const auto text = nskry::plugin_ui::Text;
            if (message == WM_INITDIALOG) {
                ::SetWindowTextW(dialog, text(L"Long screenshot defaults", L"长截图默认参数"));
                ::SetDlgItemTextW(dialog, IDC_SCROLL_DIRECTION_LABEL, text(L"Default direction", L"默认方向"));
                ::SetDlgItemTextW(dialog, IDC_SCROLL_VIRTUAL_CURSOR, text(L"Use virtual cursor", L"启用虚拟光标"));
                ::SetDlgItemTextW(dialog, IDOK, text(L"Save", L"保存"));
                ::SetDlgItemTextW(dialog, IDCANCEL, text(L"Cancel", L"取消"));
                ::SetDlgItemTextW(dialog, IDC_SCROLL_DIRECTION, text(L"Vertical", L"竖向"));
                ::SetDlgItemTextW(dialog, IDC_SCROLL_HORIZONTAL, text(L"Horizontal", L"横向"));
                const auto options = LoadScrollPreferences();
                StyleAxis(::GetDlgItem(dialog, IDC_SCROLL_DIRECTION), ::GetDlgItem(dialog, IDC_SCROLL_HORIZONTAL),
                          options.axis, nskry::plugin_ui::preferences.theme);
                ::CheckDlgButton(dialog, IDC_SCROLL_VIRTUAL_CURSOR, options.virtualCursor ? BST_CHECKED : BST_UNCHECKED);
                nskry::native_controls::StyleWindow(dialog, nskry::plugin_ui::preferences.theme, IDOK);
                return TRUE;
            }
            const auto theme = nskry::plugin_ui::preferences.theme;
            if (message == WM_ERASEBKGND) return nskry::plugin_ui::Background(dialog, wp, theme);
            if (message == WM_CTLCOLORDLG || message == WM_CTLCOLORSTATIC || message == WM_CTLCOLORLISTBOX)
                return nskry::plugin_ui::ControlColors(wp, theme, message == WM_CTLCOLORLISTBOX);
            if (message != WM_COMMAND) return FALSE;
            switch (LOWORD(wp)) {
            case IDC_SCROLL_DIRECTION:
            case IDC_SCROLL_HORIZONTAL:
                StyleAxis(::GetDlgItem(dialog, IDC_SCROLL_DIRECTION), ::GetDlgItem(dialog, IDC_SCROLL_HORIZONTAL),
                          LOWORD(wp) == IDC_SCROLL_HORIZONTAL ? ScrollAxis::Horizontal : ScrollAxis::Vertical, theme);
                return TRUE;
            case IDOK: {
                const auto axis = ::IsDlgButtonChecked(dialog, IDC_SCROLL_HORIZONTAL) == BST_CHECKED
                    ? ScrollAxis::Horizontal : ScrollAxis::Vertical;
                if (!SaveScrollPreferences({axis, ::IsDlgButtonChecked(dialog, IDC_SCROLL_VIRTUAL_CURSOR) == BST_CHECKED})) {
                    ::MessageBoxW(dialog, text(L"Could not save the defaults.", L"无法保存默认参数。"),
                                  text(L"Long screenshot", L"长截图"), MB_ICONERROR);
                    return TRUE;
                }
            } [[fallthrough]];
            case IDCANCEL:
                ::EndDialog(dialog, LOWORD(wp));
                return TRUE;
            default:
                return FALSE;
            }
        }, 0) != -1;
}

extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_execute(const NskryHostContext* context) {
    const auto ui = nskry::plugin_ui::preferences;
    const LANGID language = ui.language ? ui.language : ::GetUserDefaultUILanguage();
    const bool chinese = PRIMARYLANGID(language) == LANG_CHINESE;
    const auto text = [chinese](const wchar_t* en, const wchar_t* zh) { return chinese ? zh : en; };
    const auto title = text(L"Scrolling capture", L"长截图");
    try {
        if (!context || context->structSize < NSKRY_HOST_CONTEXT_API2_BASE_SIZE ||
            context->apiVersion != NSKRY_PLUGIN_API_VERSION || !context->sourceHwnd ||
            !::IsWindow(context->sourceHwnd) || !context->capturedBitmap) {
            ::MessageBoxW(nullptr, text(L"Select a visible scrollable region first.", L"请先框选一个可滚动区域。"), title, MB_ICONWARNING); return;
        }
        const int regionWidth = context->capturedRegion.right - context->capturedRegion.left;
        const int regionHeight = context->capturedRegion.bottom - context->capturedRegion.top;
        if (!SupportsAxis(regionWidth, regionHeight, ScrollAxis::Vertical) &&
            !SupportsAxis(regionWidth, regionHeight, ScrollAxis::Horizontal)) {
            ::MessageBoxW(context->mainHwnd, text(L"Select at least 64 × 96 pixels for vertical capture or 96 × 64 for horizontal capture.", L"竖向长截图至少需要 64 × 96 像素，横向至少需要 96 × 64 像素。"),
                title, MB_ICONWARNING); return;
        }
        Frame first;
        if (!ReadBitmap(context->capturedBitmap, first) || first.width != regionWidth || first.height != regionHeight ||
            first.pixels.size() * sizeof(unsigned int) * 3 > kMaxWorkingBytes) {
            ::MessageBoxW(context->mainHwnd, text(L"The selected region could not be prepared safely.", L"无法准备所选区域，请缩小选区后重试。"), title, MB_ICONERROR); return;
        }
        ScrollCaptureUi capture(*context, std::move(first), chinese, ui.theme);
        if (!capture.Run()) ::MessageBoxW(context->mainHwnd, text(L"Long screenshot controls could not be initialized.", L"无法打开长截图面板。"), title, MB_ICONERROR);
    } catch (const std::bad_alloc&) {
        ::MessageBoxW(context ? context->mainHwnd : nullptr, text(L"Not enough memory to start long screenshot capture.", L"内存不足，无法开始长截图。"), title, MB_ICONERROR);
    } catch (...) {
        ::MessageBoxW(context ? context->mainHwnd : nullptr, text(L"Long screenshot stopped after an unexpected error.", L"长截图遇到意外错误。"), title, MB_ICONERROR);
    }
}
