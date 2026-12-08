#include "pch.h"
#include "ui/long_image_crop_window.h"
#include "ui/precision_loupe.h"
#include "ui/interaction_visuals.h"
#include "ui/editor_icons.h"
#include "ui/ui_preferences.h"

#include <algorithm>
#include <windowsx.h>

namespace nskry {
namespace {
const wchar_t* EditorText(const wchar_t* en, const wchar_t* zh) {
    return DesktopUiChinese() ? zh : en;
}
constexpr int kApplyId = 1;
constexpr int kCancelId = 2;
constexpr int kZoomInId = 3;
constexpr int kZoomOutId = 4;
constexpr int kImageActionId = 5;
constexpr int kCopyId = 6;
constexpr int kSaveId = 7;
constexpr int kCutRowsId = 8, kCutColumnsId = 9, kConfirmCutId = 10, kExitCutId = 11;
constexpr int kUndoCutId = 12, kRedoCutId = 13;
constexpr int kCanvasMargin = 14;
constexpr int kControlsHeight = 150;
constexpr int kMinimumCropHeight = 1;
}

LongImageCropWindow::LongImageCropWindow(HBITMAP bitmap, int width, int height,
                                         ApplyCallback apply, CloseCallback closed,
                                         ImageActions imageActions,
                                         ExportCallback copy, ExportCallback save)
    : m_bitmap(bitmap), m_width(width), m_height(height),
      m_cropBottom(height), m_apply(std::move(apply)), m_closed(std::move(closed)),
      m_imageActions(std::move(imageActions)), m_copy(std::move(copy)), m_save(std::move(save)) {
    if (!m_bitmap || m_width <= 0 || m_height < kMinimumCropHeight) return;
    BITMAP bitmapInfo{};
    if (::GetObjectW(m_bitmap, sizeof(bitmapInfo), &bitmapInfo) != sizeof(bitmapInfo) ||
        bitmapInfo.bmWidth <= 0 || bitmapInfo.bmHeight == 0) {
        return;
    }
    m_width = (std::min)(m_width, static_cast<int>(bitmapInfo.bmWidth));
    const int bitmapHeight = bitmapInfo.bmHeight < 0 ? -bitmapInfo.bmHeight : bitmapInfo.bmHeight;
    m_height = (std::min)(m_height, bitmapHeight);
    if (m_width <= 0 || m_height < kMinimumCropHeight) return;
    m_cropBottom = m_height;
    m_cropRight = m_width;
    m_model = ImageEditModel(m_width, m_height);
    m_zoomFocusY = m_height / 2;

    std::call_once(s_classOnce, [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.hInstance = ::GetModuleHandleW(nullptr);
        wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = static_cast<HBRUSH>(::GetStockObject(WHITE_BRUSH));
        wc.lpszClassName = kClassName;
        ::RegisterClassExW(&wc);
    });

    POINT cursor{};
    ::GetCursorPos(&cursor);
    MONITORINFO monitorInfo{ sizeof(monitorInfo) };
    RECT work{ 0, 0, 1024, 768 };
    const HMONITOR monitor = ::MonitorFromPoint(cursor, MONITOR_DEFAULTTOPRIMARY);
    if (monitor && ::GetMonitorInfoW(monitor, &monitorInfo)) work = monitorInfo.rcWork;
    const int workW = (std::max)(1, static_cast<int>(work.right - work.left));
    const int workH = (std::max)(1, static_cast<int>(work.bottom - work.top));
    const int windowW = (std::min)(660, workW);
    const int windowH = (std::min)(760, workH);

    m_hwnd = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kClassName,
        EditorText(L"Nscry — Image editor", L"Nscry — 图片编辑"), WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
            WS_THICKFRAME | WS_MINIMIZEBOX | WS_MAXIMIZEBOX | WS_CLIPCHILDREN,
        work.left + (workW - windowW) / 2, work.top + (workH - windowH) / 2,
        windowW, windowH, nullptr, nullptr,
        ::GetModuleHandleW(nullptr), this);
}

LongImageCropWindow::~LongImageCropWindow() {
    m_destroying = true;
    if (m_hwnd) ::DestroyWindow(m_hwnd);
    if (m_bitmap) ::DeleteObject(m_bitmap);
    if (m_backDc) { ::SelectObject(m_backDc, m_backOriginal); ::DeleteDC(m_backDc); }
    if (m_backBitmap) ::DeleteObject(m_backBitmap);
    if (m_uiFont) ::DeleteObject(m_uiFont);
}

bool LongImageCropWindow::Show(HWND owner) {
    if (!m_hwnd) return false;
    if (owner) ::SetWindowLongPtrW(m_hwnd, GWLP_HWNDPARENT, reinterpret_cast<LONG_PTR>(owner));
    LayoutControls();
    RelayCoreButtons(m_hwnd, ButtonKeyContext::ImageEditor);
    ::ShowWindow(m_hwnd, SW_SHOW);
    ::SetForegroundWindow(m_hwnd);
    return true;
}

LRESULT CALLBACK LongImageCropWindow::WndProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        const auto* cs = reinterpret_cast<const CREATESTRUCTW*>(lp);
        auto* self = static_cast<LongImageCropWindow*>(cs->lpCreateParams);
        self->m_hwnd = hwnd; // WM_CREATE lays out and styles this window's child controls.
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
    }
    auto* self = reinterpret_cast<LongImageCropWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (message == WM_NCDESTROY && self) {
        self->m_hwnd = nullptr;
        self->m_applyButton = nullptr;
        self->m_cancelButton = nullptr;
        self->m_zoomInButton = nullptr;
        self->m_zoomOutButton = nullptr;
        self->m_imageActionButton = nullptr;
        self->m_copyButton = nullptr;
        self->m_saveButton = nullptr;
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        auto closed = self->m_destroying ? CloseCallback{} : std::move(self->m_closed);
        const LRESULT result = ::DefWindowProcW(hwnd, message, wp, lp);
        if (closed) {
            try { closed(); } catch (...) { /* Never unwind through Win32. */ }
        }
        return result;
    }
    return self ? self->HandleMessage(hwnd, message, wp, lp) : ::DefWindowProcW(hwnd, message, wp, lp);
}

bool LongImageCropWindow::HandleTab(const MSG &message) const {
    if (!m_hwnd || message.message != WM_KEYDOWN || message.wParam != VK_TAB ||
        (message.hwnd != m_hwnd && !::IsChild(m_hwnd, message.hwnd)) ||
        ::GetKeyState(VK_CONTROL) < 0)
        return false;
    const HWND focused = ::GetFocus();
    const HWND next = ::GetNextDlgTabItem(m_hwnd, ::IsChild(m_hwnd, focused) ? focused : nullptr,
                                        ::GetKeyState(VK_SHIFT) < 0);
    if (!next)
        return false;
    ::SetFocus(next);
    return true;
}

int LongImageCropWindow::Dip(int value) const {
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    return ::MulDiv(value, dpi ? dpi : 96, 96);
}

void LongImageCropWindow::RefreshFont() {
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    if (!::SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi ? dpi : 96))
        return;
    HFONT font = ::CreateFontIndirectW(&metrics.lfMessageFont);
    if (!font) return;
    ::EnumChildWindows(m_hwnd, [](HWND child, LPARAM value) -> BOOL {
        ::SendMessageW(child, WM_SETFONT, value, TRUE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(font));
    if (m_uiFont) ::DeleteObject(m_uiFont);
    m_uiFont = font;
}

LRESULT LongImageCropWindow::HandleMessage(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    switch (message) {
    case WM_NSKRY_REFRESH_UI:
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        m_palette = GetDesktopPalette();
        desktop_style::StyleButtons(hwnd, DesktopUiPreferences().theme, kApplyId, kConfirmCutId);
        ::SetWindowTextW(hwnd, UiText(L"Nscry — Image editor", L"Nscry — 图片编辑"));
        RefreshLabels();
        ::InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_CREATE:
        for (const auto& button : std::vector<std::pair<int, const wchar_t*>>{
            {kCutRowsId, EditorText(L"Cut rows", L"切除行")}, {kCutColumnsId, EditorText(L"Cut columns", L"切除列")}, {kConfirmCutId, EditorText(L"Delete strip", L"删除区段")},
            {kExitCutId, EditorText(L"Cancel cut", L"取消切除")}, {kUndoCutId, EditorText(L"Undo cut", L"撤销切除")}, {kRedoCutId, EditorText(L"Redo cut", L"重做切除")}})
            if (!::CreateWindowExW(0, L"BUTTON", button.second, WS_CHILD | WS_VISIBLE | WS_TABSTOP |
                    (button.first == kUndoCutId || button.first == kRedoCutId ? BS_OWNERDRAW : BS_PUSHBUTTON),
                0, 0, 80, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(button.first)),
                ::GetModuleHandleW(nullptr), nullptr)) return -1;
        m_applyButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Open annotation editor", L"打开标注"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
            0, 0, 160, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kApplyId)), ::GetModuleHandleW(nullptr), nullptr);
        m_cancelButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Cancel", L"取消"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 86, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCancelId)), ::GetModuleHandleW(nullptr), nullptr);
        m_zoomOutButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Zoom -", L"缩小"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 64, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomOutId)), ::GetModuleHandleW(nullptr), nullptr);
        m_zoomInButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Zoom +", L"放大"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 64, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kZoomInId)), ::GetModuleHandleW(nullptr), nullptr);
        m_copyButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Copy", L"复制"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 70, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kCopyId)), ::GetModuleHandleW(nullptr), nullptr);
        m_saveButton = ::CreateWindowExW(0, L"BUTTON", EditorText(L"Save", L"保存"), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
            0, 0, 70, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSaveId)), ::GetModuleHandleW(nullptr), nullptr);
        if (!m_imageActions.empty()) {
            const std::wstring label = m_imageActions.size() == 1
                ? EditorText(L"Select area for ", L"选取区域 · ") + m_imageActions.front().label
                : EditorText(L"Select image area", L"选取图片区域");
            m_imageActionButton = ::CreateWindowExW(0, L"BUTTON", label.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP,
                0, 0, 118, 30, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kImageActionId)), ::GetModuleHandleW(nullptr), nullptr);
        }
        if (!m_applyButton || !m_cancelButton || !m_zoomOutButton || !m_zoomInButton ||
            !m_copyButton || !m_saveButton ||
            (!m_imageActions.empty() && !m_imageActionButton)) return -1;
        RefreshFont();
        desktop_style::StyleButtons(hwnd, DesktopUiPreferences().theme, kApplyId, kConfirmCutId);
        RefreshLabels();
        LayoutControls();
        return 0;
    case WM_DPICHANGED: {
        const auto &bounds = *reinterpret_cast<const RECT*>(lp);
        ::SetWindowPos(hwnd, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                       bounds.bottom - bounds.top, SWP_NOACTIVATE | SWP_NOZORDER);
        RefreshFont();
        LayoutControls();
        return 0;
    }
    case WM_SIZE:
        LayoutControls();
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lp);
        if (limits) {
            limits->ptMinTrackSize.x = (std::max)(limits->ptMinTrackSize.x, static_cast<LONG>(Dip(560)));
            limits->ptMinTrackSize.y = (std::max)(limits->ptMinTrackSize.y, static_cast<LONG>(Dip(360)));
        }
        return 0;
    }
    case WM_DRAWITEM: {
        const auto &item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        if (item.CtlID != kUndoCutId && item.CtlID != kRedoCutId) break;
        const auto fill = [&](COLORREF color) {
            ::SetDCBrushColor(item.hDC, color);
            return static_cast<HBRUSH>(::GetStockObject(DC_BRUSH));
        };
        const bool pressed = (item.itemState & ODS_SELECTED) != 0;
        ::FillRect(item.hDC, &item.rcItem, fill(m_palette.window));
        {
            Gdiplus::Graphics surface(item.hDC);
            surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            PaintRoundedPanel(surface, item.rcItem, Dip(desktop_style::ControlRadius),
                              pressed ? m_palette.accent : m_palette.panel, m_palette.border);
        }
        const COLORREF foreground = item.itemState & ODS_DISABLED ? m_palette.secondary
            : pressed ? m_palette.onAccent : m_palette.text;
        const UINT dpi = ::GetDpiForWindow(hwnd);
        DrawCenteredEditorIcon(item.hDC, item.rcItem,
            item.CtlID == kUndoCutId ? EditorIcon::Undo : EditorIcon::Redo, dpi ? dpi : 96, foreground);
        if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
            RECT focus = item.rcItem;
            ::InflateRect(&focus, -Dip(3), -Dip(3));
            ::DrawFocusRect(item.hDC, &focus);
        }
        return TRUE;
    }
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_LBUTTONDOWN: {
        ::SetFocus(hwnd);
        const RECT image = ImageRect();
        const int y = GET_Y_LPARAM(lp);
        if (m_height <= 0 || image.bottom <= image.top) return 0;
        if (m_cutMode) {
            POINT point{GET_X_LPARAM(lp), y};
            if (!::PtInRect(&image, point)) return 0;
            const auto source = SourcePointFromClient(point);
            const int coordinate = m_cutMode == 2 ? source.x : source.y;
            m_cutMovingFirst = m_hasCut && abs(coordinate - m_cutFirst) < abs(coordinate - m_cutSecond);
            if (!m_hasCut) { m_cutFirst = coordinate; m_cutSecond = coordinate; m_hasCut = true; }
            else if (m_cutMovingFirst) m_cutFirst = coordinate;
            else m_cutSecond = coordinate;
            m_drag = DragHandle::Cut; m_dragLastPoint = point;
            m_dragRemainderX = m_dragRemainderY = 0.0; ::SetCapture(hwnd);
            ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
        }
        if (m_selectingOcr) {
            const POINT point{ GET_X_LPARAM(lp), y };
            if (::PtInRect(&image, point)) {
                m_drag = DragHandle::OcrArea;
                m_ocrDragStart = SourcePointFromClient(point);
                m_ocrSelection = { m_ocrDragStart.x, m_ocrDragStart.y,
                                   m_ocrDragStart.x + 1, m_ocrDragStart.y + 1 };
                m_dragLastPoint = point;
                ::SetCapture(hwnd);
            }
            return 0;
        }
        const int topY = image.top + static_cast<int>((static_cast<double>(m_cropTop) / m_height) * (image.bottom - image.top));
        const int bottomY = image.top + static_cast<int>((static_cast<double>(m_cropBottom) / m_height) * (image.bottom - image.top));
        const int leftX = image.left + static_cast<int>((static_cast<double>(m_cropLeft) / m_width) * (image.right - image.left));
        const int rightX = image.left + static_cast<int>((static_cast<double>(m_cropRight) / m_width) * (image.right - image.left));
        if (GET_X_LPARAM(lp) >= image.left - 12 && GET_X_LPARAM(lp) <= image.right + 12 && abs(y - topY) <= 12) m_drag = DragHandle::Top;
        else if (GET_X_LPARAM(lp) >= image.left - 12 && GET_X_LPARAM(lp) <= image.right + 12 && abs(y - bottomY) <= 12) m_drag = DragHandle::Bottom;
        else if (y >= image.top - 12 && y <= image.bottom + 12 && abs(GET_X_LPARAM(lp) - leftX) <= 12) m_drag = DragHandle::Left;
        else if (y >= image.top - 12 && y <= image.bottom + 12 && abs(GET_X_LPARAM(lp) - rightX) <= 12) m_drag = DragHandle::Right;
        else if (::PtInRect(&image, POINT{ GET_X_LPARAM(lp), y })) m_drag = DragHandle::Pan;
        if (m_drag != DragHandle::None) {
            m_dragLastPoint = { GET_X_LPARAM(lp), y };
            m_dragRemainderY = 0.0;
            m_dragRemainderX = 0.0;
            m_zoomFocusY = m_drag == DragHandle::Top ? m_cropTop : m_cropBottom;
            ::SetCapture(hwnd);
        }
        return 0;
    }
    case WM_MOUSEMOVE:
        if (m_drag != DragHandle::None) {
            const int pointerX = GET_X_LPARAM(lp);
            const int pointerY = GET_Y_LPARAM(lp);
            if (m_drag == DragHandle::Cut) {
                const bool columns = m_cutMode == 2;
                const auto image = ImageRect();
                int& line = m_cutMovingFirst ? m_cutFirst : m_cutSecond;
                int coordinate = columns ? static_cast<int>(static_cast<long long>(pointerX - image.left) * m_width / (image.right - image.left))
                                         : static_cast<int>(static_cast<long long>(pointerY - image.top) * m_height / (image.bottom - image.top));
                coordinate = (std::clamp)(coordinate, 0, columns ? m_width : m_height);
                if (Shortcut(L"core.precision",0,input::Kind::Hold)) {
                    const RECT image = ImageRect();
                    const double ratio = columns ? double(m_width) / (image.right - image.left)
                                                 : double(m_height) / (image.bottom - image.top);
                    double& remainder = columns ? m_dragRemainderX : m_dragRemainderY;
                    const int delta = columns ? pointerX - m_dragLastPoint.x : pointerY - m_dragLastPoint.y;
                    const double scaled = remainder + delta * ratio * 0.125;
                    const int step = static_cast<int>(std::trunc(scaled)); remainder = scaled - step;
                    coordinate = line + step;
                    coordinate = (std::clamp)(coordinate, 0, columns ? m_width : m_height);
                    POINT snapped{pointerX, pointerY};
                    if (columns) snapped.x = image.left + static_cast<int>(double(coordinate) / m_width * (image.right - image.left));
                    else snapped.y = image.top + static_cast<int>(double(coordinate) / m_height * (image.bottom - image.top));
                    m_dragLastPoint = snapped; ::ClientToScreen(hwnd, &snapped); ::SetCursorPos(snapped.x, snapped.y);
                } else m_dragLastPoint = {pointerX, pointerY};
                line = coordinate; ::InvalidateRect(hwnd, nullptr, FALSE); return 0;
            }
            if (m_drag == DragHandle::OcrArea) {
                const POINT current = SourcePointFromClient({ pointerX, pointerY });
                m_ocrSelection.left = (std::min)(m_ocrDragStart.x, current.x);
                m_ocrSelection.top = (std::min)(m_ocrDragStart.y, current.y);
                m_ocrSelection.right = (std::min)(m_width, static_cast<int>((std::max)(m_ocrDragStart.x, current.x)) + 1);
                m_ocrSelection.bottom = (std::min)(m_height, static_cast<int>((std::max)(m_ocrDragStart.y, current.y)) + 1);
                m_dragLastPoint = { pointerX, pointerY };
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (m_drag == DragHandle::Pan) {
                const RECT image = ImageRect();
                const double scale = image.right > image.left ? static_cast<double>(image.right - image.left) / m_width : 1.0;
                if (scale > 0.0) {
                    m_viewLeftX -= (pointerX - m_dragLastPoint.x) / scale;
                    m_viewTopY -= (pointerY - m_dragLastPoint.y) / scale;
                    m_dragLastPoint = { pointerX, pointerY };
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            if (m_drag == DragHandle::Left || m_drag == DragHandle::Right) {
                const bool precision = Shortcut(L"core.precision",0,input::Kind::Hold);
                int sourceX = SourcePointFromClient({ pointerX, pointerY }).x;
                if (precision) {
                    const RECT image = ImageRect();
                    const double sourcePerPixel = image.right > image.left
                        ? static_cast<double>(m_width) / (image.right - image.left) : 0.0;
                    const double scaled = m_dragRemainderX + (pointerX - m_dragLastPoint.x) * sourcePerPixel * 0.125;
                    const int step = static_cast<int>(std::trunc(scaled));
                    m_dragRemainderX = scaled - step;
                    sourceX = (m_drag == DragHandle::Left ? m_cropLeft : m_cropRight) + step;
                } else {
                    m_dragRemainderX = 0.0;
                }
                if (m_drag == DragHandle::Left) m_cropLeft = (std::clamp)(sourceX, 0, m_cropRight - kMinimumCropHeight);
                else m_cropRight = (std::clamp)(sourceX, m_cropLeft + kMinimumCropHeight, m_width);
                m_dragLastPoint = { pointerX, pointerY };
                if (precision) {
                    const RECT image = ImageRect();
                    const int edgeX = image.left + static_cast<int>(
                        (static_cast<double>(m_drag == DragHandle::Left ? m_cropLeft : m_cropRight) / m_width) *
                        (image.right - image.left));
                    POINT screenPoint{ edgeX, pointerY };
                    ::ClientToScreen(hwnd, &screenPoint);
                    ::SetCursorPos(screenPoint.x, screenPoint.y);
                    m_dragLastPoint.x = edgeX;
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            const bool precision = Shortcut(L"core.precision",0,input::Kind::Hold);
            int sourceY = SourceYFromClientY(pointerY);
            if (precision) {
                const RECT image = ImageRect();
                const double sourcePerPixel = image.bottom > image.top
                    ? static_cast<double>(m_height) / (image.bottom - image.top) : 0.0;
                const double scaled = m_dragRemainderY + (pointerY - m_dragLastPoint.y) * sourcePerPixel * 0.125;
                const int step = static_cast<int>(std::trunc(scaled));
                m_dragRemainderY = scaled - step;
                sourceY = (m_drag == DragHandle::Top ? m_cropTop : m_cropBottom) + step;
            } else {
                m_dragRemainderY = 0.0;
            }
            if (m_drag == DragHandle::Top) m_cropTop = (std::clamp)(sourceY, 0, m_cropBottom - kMinimumCropHeight);
            else m_cropBottom = (std::clamp)(sourceY, m_cropTop + kMinimumCropHeight, m_height);
            m_zoomFocusY = m_drag == DragHandle::Top ? m_cropTop : m_cropBottom;
            m_dragLastPoint = { pointerX, pointerY };
            if (precision) {
                // The actual pointer follows the damped edge. This keeps the
                // loupe's centre cross, the cursor, and the edited boundary
                // visually aligned instead of showing the unscaled raw input.
                const RECT image = ImageRect();
                const int edgeY = image.top + static_cast<int>(
                    (static_cast<double>(m_drag == DragHandle::Top ? m_cropTop : m_cropBottom) / m_height) *
                    (image.bottom - image.top));
                POINT screenPoint{ pointerX, edgeY };
                ::ClientToScreen(hwnd, &screenPoint);
                ::SetCursorPos(screenPoint.x, screenPoint.y);
                m_dragLastPoint.y = edgeY;
            }
            ::InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (m_drag != DragHandle::None) { m_drag = DragHandle::None; m_dragRemainderY = 0.0; m_dragRemainderX = 0.0; ::ReleaseCapture(); ::InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        m_drag = DragHandle::None;
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        POINT point{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) }; ::ScreenToClient(hwnd, &point);
        if (Shortcut(L"core.editor.pan_x",0,input::Kind::Wheel)) ScrollHorizontal(GET_WHEEL_DELTA_WPARAM(wp));
        else if (Shortcut(L"core.editor.pan_y",0,input::Kind::Wheel)) ScrollView(GET_WHEEL_DELTA_WPARAM(wp));
        else if(Shortcut(L"core.editor.zoom",0,input::Kind::Wheel)) ZoomAt(point, GET_WHEEL_DELTA_WPARAM(wp));
        return 0;
    }
    case WM_SETCURSOR: {
        if (LOWORD(lp) != HTCLIENT) break;
        POINT point{};
        ::GetCursorPos(&point);
        ::ScreenToClient(hwnd, &point);
        const RECT image = ImageRect();
        RECT client{};GetClientRect(hwnd,&client);RECT canvas{Dip(kCanvasMargin),Dip(kCanvasMargin),client.right-Dip(kCanvasMargin),client.bottom-Dip(kControlsHeight)};
        if(m_cutMode){::SetCursor(::PtInRect(&image,point) && ::PtInRect(&canvas,point)?InteractionCursor(m_cutMode==2?3:2):LoadCursorW(nullptr,IDC_ARROW));return TRUE;}
        if(m_selectingOcr){::SetCursor(::PtInRect(&image,point) && ::PtInRect(&canvas,point)?InteractionCursor(0):LoadCursorW(nullptr,IDC_ARROW));return TRUE;}
        if(m_drag==DragHandle::Pan){::SetCursor(InteractionCursor(4));return TRUE;}
        const int leftX = image.left + static_cast<int>((static_cast<double>(m_cropLeft) / m_width) * (image.right - image.left));
        const int rightX = image.left + static_cast<int>((static_cast<double>(m_cropRight) / m_width) * (image.right - image.left));
        if (point.y >= image.top - 12 && point.y <= image.bottom + 12 &&
            (m_drag == DragHandle::Left || m_drag == DragHandle::Right || abs(point.x - leftX) <= 12 || abs(point.x - rightX) <= 12)) {
            ::SetCursor(::LoadCursorW(nullptr, IDC_SIZEWE));
            return TRUE;
        }
        if (m_height > 0 && image.bottom > image.top &&
            point.x >= image.left - 12 && point.x <= image.right + 12) {
            const int topY = image.top + static_cast<int>((static_cast<double>(m_cropTop) / m_height) * (image.bottom - image.top));
            const int bottomY = image.top + static_cast<int>((static_cast<double>(m_cropBottom) / m_height) * (image.bottom - image.top));
            if (m_drag != DragHandle::None || abs(point.y - topY) <= 12 || abs(point.y - bottomY) <= 12) {
                ::SetCursor(::LoadCursorW(nullptr, IDC_SIZENS));
                return TRUE;
            }
        }
        ::SetCursor(::LoadCursorW(nullptr, IDC_ARROW));
        return TRUE;
    }
    case WM_COMMAND:
        if (LOWORD(wp) == kCutRowsId) { SetCutMode(m_cutMode == 1 ? 0 : 1); return 0; }
        if (LOWORD(wp) == kCutColumnsId) { SetCutMode(m_cutMode == 2 ? 0 : 2); return 0; }
        if (LOWORD(wp) == kConfirmCutId) { ConfirmCut(); return 0; }
        if (LOWORD(wp) == kExitCutId) { SetCutMode(0); return 0; }
        if (LOWORD(wp) == kUndoCutId || LOWORD(wp) == kRedoCutId) {
            SetCutMode(0); if (LOWORD(wp) == kUndoCutId ? m_model.Undo() : m_model.Redo()) SyncModel(); return 0;
        }
        if (LOWORD(wp) == kApplyId) { if (m_selectingOcr) RunImageAction(0); else ApplyCrop(); return 0; }
        if (LOWORD(wp) == kCopyId) { ExportCrop(false); return 0; }
        if (LOWORD(wp) == kSaveId) { ExportCrop(true); return 0; }
        if (LOWORD(wp) == kCancelId) { if (m_cutMode) SetCutMode(0); else if (m_selectingOcr) SetOcrSelectionMode(false); else ::DestroyWindow(hwnd); return 0; }
        if (LOWORD(wp) == kZoomInId) { m_zoom = (std::min)(16.0, m_zoom * 1.4); m_zoomFocusY = (m_cropTop + m_cropBottom) / 2; CenterViewOn(m_zoomFocusY); ::InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (LOWORD(wp) == kZoomOutId) { m_zoom = (std::max)(1.0, m_zoom / 1.4); m_zoomFocusY = (m_cropTop + m_cropBottom) / 2; CenterViewOn(m_zoomFocusY); ::InvalidateRect(hwnd, nullptr, FALSE); return 0; }
        if (LOWORD(wp) == kImageActionId) {
            if (!m_selectingOcr) {
                SetOcrSelectionMode(true);
                m_ocrSelection = { m_cropLeft, m_cropTop, m_cropRight, m_cropBottom };
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                if (m_imageActions.size() == 1) {
                    RunImageAction(0);
                } else {
                    HMENU menu = ::CreatePopupMenu();
                    for (size_t index = 0; menu && index < m_imageActions.size() && index < 100; ++index)
                        ::AppendMenuW(menu, MF_STRING, 600 + static_cast<UINT>(index), m_imageActions[index].label.c_str());
                    RECT button{};
                    ::GetWindowRect(m_imageActionButton, &button);
                    const int command = menu ? ::TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                        button.left, button.bottom, 0, hwnd, nullptr) : 0;
                    if (menu) ::DestroyMenu(menu);
                    if (command >= 600 && command < 600 + static_cast<int>(m_imageActions.size()))
                        RunImageAction(static_cast<size_t>(command - 600));
                }
            }
            return 0;
        }
        break;
    case WM_CLOSE:
        ::DestroyWindow(hwnd);
        return 0;
    case WM_KEYDOWN:case WM_SYSKEYDOWN:
        if (Shortcut(L"core.editor.cancel",UINT(wp))) {
            if(m_cutMode)SetCutMode(0);else if(m_selectingOcr)SetOcrSelectionMode(false);else ::DestroyWindow(hwnd);return 0;}
        if (Shortcut(L"core.editor.confirm",UINT(wp))) {
            if(m_cutMode)ConfirmCut();else if(m_selectingOcr)RunImageAction(0);return 0;}
        break;
    case WM_DESTROY:
        return 0;
    }
    return ::DefWindowProcW(hwnd, message, wp, lp);
}

void LongImageCropWindow::LayoutControls() {
    if (!m_hwnd || !m_applyButton || !m_cancelButton || !m_zoomInButton || !m_zoomOutButton ||
        !m_copyButton || !m_saveButton) return;
    RECT client{};
    if (!::GetClientRect(m_hwnd, &client)) return;
    const auto place = [&](HWND control, int x, int y, int width, int height = 32) {
        ::SetWindowPos(control, nullptr, x, y, Dip(width), Dip(height), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    const int upperY = (std::max)(0, static_cast<int>(client.bottom - Dip(84)));
    const int lowerY = (std::max)(0, static_cast<int>(client.bottom - Dip(44)));
    int cutX = Dip(12);
    for (int id : {kCutRowsId, kCutColumnsId, kConfirmCutId, kExitCutId, kUndoCutId, kRedoCutId}) {
        const int width = id == kCutColumnsId || id == kConfirmCutId ? 92
                        : id == kUndoCutId || id == kRedoCutId ? 36 : 76;
        place(::GetDlgItem(m_hwnd, id), cutX, client.bottom - Dip(124), width);
        cutX += Dip(width + 4);
    }
    const auto dpi = ::GetDpiForWindow(m_hwnd);
    const int contentWidth = ::MulDiv(client.right, 96, dpi ? dpi : 96);
    const int applyWidth = std::clamp(contentWidth / 3, 116, 192);
    const int cancelX = (std::max)(0, static_cast<int>(client.right - Dip(112)));
    const int applyX = (std::max)(0, cancelX - Dip(applyWidth + 8));
    const int imageActionWidth = std::clamp(contentWidth / 4, 96, 160);
    const int imageActionX = (std::max)(Dip(12), applyX - Dip(imageActionWidth + 8));
    place(m_zoomOutButton, Dip(12), upperY, 64);
    place(m_zoomInButton, Dip(82), upperY, 64);
    place(m_copyButton, Dip(152), upperY, 70);
    place(m_saveButton, Dip(228), upperY, 70);
    place(m_cancelButton, cancelX, lowerY, 100);
    place(m_applyButton, applyX, lowerY, applyWidth);
    if (m_imageActionButton) place(m_imageActionButton, imageActionX, lowerY, imageActionWidth);
}

void LongImageCropWindow::RefreshLabels() {
    const std::pair<int, const wchar_t*> labels[] = {
        {kCutRowsId, m_cutMode == 1 ? EditorText(L"Rows (on)", L"切除行（开启）") : EditorText(L"Cut rows", L"切除行")},
        {kCutColumnsId, m_cutMode == 2 ? EditorText(L"Columns (on)", L"切除列（开启）") : EditorText(L"Cut columns", L"切除列")},
        {kConfirmCutId, EditorText(L"Delete strip", L"删除区段")},
        {kExitCutId, EditorText(L"Cancel cut", L"取消切除")},
        {kUndoCutId, EditorText(L"Undo cut", L"撤销切除")},
        {kRedoCutId, EditorText(L"Redo cut", L"重做切除")},
        {kApplyId, m_selectingOcr ? EditorText(L"Recognize selection", L"识别选区")
                                : EditorText(L"Open annotation editor", L"打开标注")},
        {kCancelId, m_selectingOcr ? EditorText(L"Cancel selection", L"取消选择") : EditorText(L"Cancel", L"取消")},
        {kZoomOutId, EditorText(L"Zoom -", L"缩小")}, {kZoomInId, EditorText(L"Zoom +", L"放大")},
        {kCopyId, EditorText(L"Copy", L"复制")}, {kSaveId, EditorText(L"Save", L"保存")},
    };
    m_historyTooltip.Reset();
    for (const auto &[id, label] : labels) {
        ::SetDlgItemTextW(m_hwnd, id, label);
        if (id == kUndoCutId || id == kRedoCutId) {
            if (const auto button = ::GetDlgItem(m_hwnd, id))
                m_historyTooltip.Add(m_hwnd, button, {}, label, true);
        }
    }
}

void LongImageCropWindow::SetOcrSelectionMode(bool enabled) {
    if (enabled) SetCutMode(0);
    m_selectingOcr = enabled;
    m_drag = DragHandle::None;
    if (!enabled) m_ocrSelection = {};
    if (m_applyButton) ::SetWindowTextW(m_applyButton, enabled ? EditorText(L"Recognize selection", L"识别选区") : EditorText(L"Open annotation editor", L"打开标注"));
    if (m_cancelButton) ::SetWindowTextW(m_cancelButton, enabled ? EditorText(L"Cancel selection", L"取消选择") : EditorText(L"Cancel", L"取消"));
    if (m_copyButton) ::EnableWindow(m_copyButton, !enabled);
    if (m_saveButton) ::EnableWindow(m_saveButton, !enabled);
    if (m_imageActionButton) ::ShowWindow(m_imageActionButton, enabled ? SW_HIDE : SW_SHOW);
    for (int id : {kCutRowsId, kCutColumnsId, kConfirmCutId, kExitCutId, kUndoCutId, kRedoCutId})
        ::EnableWindow(::GetDlgItem(m_hwnd, id), !enabled);
    LayoutControls();
    if (m_hwnd) ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::SetCutMode(int mode) {
    if (mode && m_selectingOcr) SetOcrSelectionMode(false);
    m_drag = DragHandle::None; if (::GetCapture() == m_hwnd) ::ReleaseCapture();
    m_cutMode = mode; m_hasCut = false;
    ::SetWindowTextW(::GetDlgItem(m_hwnd, kCutRowsId), mode == 1 ? EditorText(L"Rows (on)", L"切除行（开启）") : EditorText(L"Cut rows", L"切除行"));
    ::SetWindowTextW(::GetDlgItem(m_hwnd, kCutColumnsId), mode == 2 ? EditorText(L"Columns (on)", L"切除列（开启）") : EditorText(L"Cut columns", L"切除列"));
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}
void LongImageCropWindow::ConfirmCut() {
    if (!m_cutMode || !m_hasCut) return;
    m_model.SetCrop({m_cropLeft, m_cropTop, m_cropRight, m_cropBottom});
    if (!m_model.Cut(m_cutMode == 2, m_cutFirst, m_cutSecond)) {
        ::MessageBoxW(m_hwnd, L"Choose two different lines inside the crop, leaving at least one pixel.\nThe history/fragment limit may also have been reached.", L"Nscry", MB_ICONINFORMATION); return;
    }
    m_hasCut = false; SyncModel();
}
void LongImageCropWindow::SyncModel() {
    m_width = m_model.Width(); m_height = m_model.Height();
    const auto crop = m_model.Crop(); m_cropLeft = crop.left; m_cropTop = crop.top;
    m_cropRight = crop.right; m_cropBottom = crop.bottom; m_ocrSelection = {};
    m_viewTopY = m_viewLeftX = 0.0; ::InvalidateRect(m_hwnd, nullptr, FALSE);
}
void LongImageCropWindow::DrawMappedImage(HDC target, HDC source, RECT destination, nskry::ImageRect region) const {
    const int saved = ::SaveDC(target); ::IntersectClipRect(target, destination.left, destination.top, destination.right, destination.bottom);
    for (const auto& piece : m_model.Pieces(region)) {
        const auto& r = piece.output; const auto& s = piece.source;
        const auto dx = [&](int value) { return destination.left + static_cast<int>(
            static_cast<long long>(value - region.left) * (destination.right - destination.left) / (region.right - region.left)); };
        const auto dy = [&](int value) { return destination.top + static_cast<int>(
            static_cast<long long>(value - region.top) * (destination.bottom - destination.top) / (region.bottom - region.top)); };
        RECT out{dx(r.left), dy(r.top), dx(r.right), dy(r.bottom)}, visible{};
        RECT clip{}; ::GetClipBox(target, &clip);
        if (!::IntersectRect(&visible, &out, &clip)) continue;
        ::StretchBlt(target, out.left, out.top, out.right - out.left, out.bottom - out.top,
                     source, s.left, s.top, s.right - s.left, s.bottom - s.top, SRCCOPY);
    }
    ::RestoreDC(target, saved);
}

RECT LongImageCropWindow::ImageRect() const {
    if (!m_hwnd || m_width <= 0 || m_height <= 0) return {};
    RECT client{}; ::GetClientRect(m_hwnd, &client);
    const int availableWidth = (std::max)(1, static_cast<int>(client.right) - 2 * Dip(kCanvasMargin));
    const int availableHeight = (std::max)(1, static_cast<int>(client.bottom) - Dip(kControlsHeight) - 2 * Dip(kCanvasMargin));
    const double fitScale = (std::min)(static_cast<double>(availableWidth) / m_width, static_cast<double>(availableHeight) / m_height);
    const double scale = fitScale * m_zoom;
    const int width = (std::max)(1, static_cast<int>(m_width * scale));
    const int height = (std::max)(1, static_cast<int>(m_height * scale));
    int left = (client.right - width) / 2;
    int top = Dip(kCanvasMargin) + (availableHeight - height) / 2;
    if (height > availableHeight) {
        const double visibleSourceHeight = static_cast<double>(availableHeight) / scale;
        const double maximumTop = (std::max)(0.0, static_cast<double>(m_height) - visibleSourceHeight);
        const double viewTop = (std::clamp)(m_viewTopY, 0.0, maximumTop);
        top = Dip(kCanvasMargin) - static_cast<int>(viewTop * scale);
    }
    if (width > availableWidth) {
        const double visibleSourceWidth = static_cast<double>(availableWidth) / scale;
        const double maximumLeft = (std::max)(0.0, static_cast<double>(m_width) - visibleSourceWidth);
        const double viewLeft = (std::clamp)(m_viewLeftX, 0.0, maximumLeft);
        left = Dip(kCanvasMargin) - static_cast<int>(viewLeft * scale);
    }
    return { left, top, left + width, top + height };
}

void LongImageCropWindow::ZoomAt(POINT clientPoint, int wheelDelta) {
    if (!m_hwnd || wheelDelta == 0 || m_width <= 0 || m_height <= 0) return;
    const RECT before = ImageRect();
    if (!::PtInRect(&before, clientPoint)) return;
    const double oldScale = static_cast<double>(before.right - before.left) / m_width;
    const double sourceX = (clientPoint.x - before.left) / oldScale;
    const double sourceY = (clientPoint.y - before.top) / oldScale;
    m_zoom = (std::clamp)(m_zoom * (wheelDelta > 0 ? 1.18 : 1.0 / 1.18), 1.0, 16.0);
    const RECT after = ImageRect();
    const double newScale = static_cast<double>(after.right - after.left) / m_width;
    RECT client{}; ::GetClientRect(m_hwnd, &client);
    const int availableWidth = (std::max)(1, static_cast<int>(client.right) - 2 * Dip(kCanvasMargin));
    const int availableHeight = (std::max)(1, static_cast<int>(client.bottom) - Dip(kControlsHeight) - 2 * Dip(kCanvasMargin));
    if (m_width * newScale > availableWidth) m_viewLeftX = sourceX - (clientPoint.x - Dip(kCanvasMargin)) / newScale;
    else m_viewLeftX = 0.0;
    if (m_height * newScale > availableHeight) m_viewTopY = sourceY - (clientPoint.y - Dip(kCanvasMargin)) / newScale;
    else m_viewTopY = 0.0;
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::CenterViewOn(int sourceY) {
    if (!m_hwnd || m_width <= 0 || m_height <= 0) return;
    RECT client{};
    if (!::GetClientRect(m_hwnd, &client)) return;
    const int availableWidth = (std::max)(1, static_cast<int>(client.right) - 2 * Dip(kCanvasMargin));
    const int availableHeight = (std::max)(1, static_cast<int>(client.bottom) - Dip(kControlsHeight) - 2 * Dip(kCanvasMargin));
    const double scale = (std::min)(static_cast<double>(availableWidth) / m_width,
                                    static_cast<double>(availableHeight) / m_height) * m_zoom;
    if (scale <= 0.0 || m_height * scale <= availableHeight) { m_viewTopY = 0.0; return; }
    const double visibleSourceHeight = static_cast<double>(availableHeight) / scale;
    const double maximumTop = (std::max)(0.0, static_cast<double>(m_height) - visibleSourceHeight);
    m_viewTopY = (std::clamp)(static_cast<double>(sourceY) - visibleSourceHeight / 2.0, 0.0, maximumTop);
}

void LongImageCropWindow::ScrollView(int wheelDelta) {
    if (m_zoom <= 1.0 || wheelDelta == 0 || !m_hwnd) return;
    RECT client{};
    if (!::GetClientRect(m_hwnd, &client)) return;
    const int availableWidth = (std::max)(1, static_cast<int>(client.right) - 2 * Dip(kCanvasMargin));
    const int availableHeight = (std::max)(1, static_cast<int>(client.bottom) - Dip(kControlsHeight) - 2 * Dip(kCanvasMargin));
    const double scale = (std::min)(static_cast<double>(availableWidth) / m_width,
                                    static_cast<double>(availableHeight) / m_height) * m_zoom;
    if (scale <= 0.0 || m_height * scale <= availableHeight) return;
    const double visibleSourceHeight = static_cast<double>(availableHeight) / scale;
    const double maximumTop = (std::max)(0.0, static_cast<double>(m_height) - visibleSourceHeight);
    m_viewTopY = (std::clamp)(m_viewTopY - (static_cast<double>(wheelDelta) / WHEEL_DELTA) * visibleSourceHeight * 0.20,
                              0.0, maximumTop);
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::ScrollHorizontal(int wheelDelta) {
    if (m_zoom <= 1.0 || wheelDelta == 0 || !m_hwnd) return;
    RECT client{}; if (!::GetClientRect(m_hwnd, &client)) return;
    const int availableWidth = (std::max)(1, static_cast<int>(client.right) - 2 * Dip(kCanvasMargin));
    const int availableHeight = (std::max)(1, static_cast<int>(client.bottom) - Dip(kControlsHeight) - 2 * Dip(kCanvasMargin));
    const double scale = (std::min)(static_cast<double>(availableWidth) / m_width,
                                    static_cast<double>(availableHeight) / m_height) * m_zoom;
    if (scale <= 0.0 || m_width * scale <= availableWidth) return;
    const double visibleSourceWidth = static_cast<double>(availableWidth) / scale;
    const double maximumLeft = (std::max)(0.0, static_cast<double>(m_width) - visibleSourceWidth);
    m_viewLeftX = (std::clamp)(m_viewLeftX - (static_cast<double>(wheelDelta) / WHEEL_DELTA) * visibleSourceWidth * 0.20,
                               0.0, maximumLeft);
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

int LongImageCropWindow::SourceYFromClientY(int y) const {
    const RECT image = ImageRect();
    if (image.bottom <= image.top) return 0;
    const double ratio = static_cast<double>(y - image.top) / (image.bottom - image.top);
    return static_cast<int>(ratio * m_height);
}

POINT LongImageCropWindow::SourcePointFromClient(POINT point) const {
    const RECT image = ImageRect();
    if (image.right <= image.left || image.bottom <= image.top || m_width <= 0 || m_height <= 0) return {};
    return {
        (std::clamp)(static_cast<int>(static_cast<double>(point.x - image.left) * m_width / (image.right - image.left)), 0, m_width - 1),
        (std::clamp)(SourceYFromClientY(point.y), 0, m_height - 1)
    };
}

void LongImageCropWindow::Paint(HWND hwnd) {
    PAINTSTRUCT ps{};
    HDC paintDc = ::BeginPaint(hwnd, &ps);
    if (!paintDc) return;
    RECT client{};
    ::GetClientRect(hwnd, &client);
    if (client.right <= 0 || client.bottom <= 0) { ::EndPaint(hwnd, &ps); return; }
    if (!m_backDc) m_backDc = ::CreateCompatibleDC(paintDc);
    if (m_backDc && (m_backSize.cx != client.right || m_backSize.cy != client.bottom)) {
        HBITMAP replacement = ::CreateCompatibleBitmap(paintDc, client.right, client.bottom);
        if (replacement) {
            HGDIOBJ previous = ::SelectObject(m_backDc, replacement);
            if (!m_backOriginal) m_backOriginal = previous;
            if (m_backBitmap) ::DeleteObject(m_backBitmap);
            m_backBitmap = replacement; m_backSize = {client.right, client.bottom};
        }
    }
    HDC dc = m_backDc;
    if (!dc || !m_backBitmap) {
        ::EndPaint(hwnd, &ps);
        return;
    }
    const auto &palette = m_palette;
    HBRUSH background = ::CreateSolidBrush(palette.window);
    ::FillRect(dc, &client, background ? background : static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH)));
    if (background) ::DeleteObject(background);
    const RECT image = ImageRect();
    const int canvasState = ::SaveDC(dc);
    ::IntersectClipRect(dc, Dip(kCanvasMargin), Dip(kCanvasMargin), client.right - Dip(kCanvasMargin), client.bottom - Dip(kControlsHeight));
    if (m_bitmap && image.right > image.left && image.bottom > image.top) {
        HDC memory = ::CreateCompatibleDC(dc);
        HGDIOBJ old = memory ? ::SelectObject(memory, m_bitmap) : nullptr;
        if (old && old != HGDI_ERROR) {
            ::SetStretchBltMode(dc, HALFTONE);
            ::SetBrushOrgEx(dc, 0, 0, nullptr);
            DrawMappedImage(dc, memory, image, {0, 0, m_width, m_height});
        }

        const int topY = image.top + static_cast<int>((static_cast<double>(m_cropTop) / m_height) * (image.bottom - image.top));
        const int bottomY = image.top + static_cast<int>((static_cast<double>(m_cropBottom) / m_height) * (image.bottom - image.top));
        const int leftX = image.left + static_cast<int>((static_cast<double>(m_cropLeft) / m_width) * (image.right - image.left));
        const int rightX = image.left + static_cast<int>((static_cast<double>(m_cropRight) / m_width) * (image.right - image.left));
        HBRUSH shade = ::CreateSolidBrush(palette.panel);
        RECT topShade{ image.left, image.top, image.right, topY };
        RECT bottomShade{ image.left, bottomY, image.right, image.bottom };
        RECT leftShade{ image.left, topY, leftX, bottomY };
        RECT rightShade{ rightX, topY, image.right, bottomY };
        if (shade) {
            ::FillRect(dc, &topShade, shade);
            ::FillRect(dc, &bottomShade, shade);
            ::FillRect(dc, &leftShade, shade);
            ::FillRect(dc, &rightShade, shade);
            ::DeleteObject(shade);
        }
        HPEN pen = ::CreatePen(PS_SOLID, 2, RGB(0, 174, 255));
        HGDIOBJ oldPen = pen ? ::SelectObject(dc, pen) : nullptr;
        if (oldPen && oldPen != HGDI_ERROR) {
            ::MoveToEx(dc, image.left - 8, topY, nullptr); ::LineTo(dc, image.right + 8, topY);
            ::MoveToEx(dc, image.left - 8, bottomY, nullptr); ::LineTo(dc, image.right + 8, bottomY);
            ::MoveToEx(dc, leftX, topY, nullptr); ::LineTo(dc, leftX, bottomY);
            ::MoveToEx(dc, rightX, topY, nullptr); ::LineTo(dc, rightX, bottomY);
            ::SelectObject(dc, oldPen);
        }
        if (pen) ::DeleteObject(pen);
        if (m_cutMode && m_hasCut) {
            const int first = (std::min)(m_cutFirst, m_cutSecond), last = (std::max)(m_cutFirst, m_cutSecond);
            RECT strip = image;
            if (m_cutMode == 2) {
                strip.left = image.left + static_cast<int>(static_cast<long long>(first) * (image.right - image.left) / m_width);
                strip.right = image.left + static_cast<int>(static_cast<long long>(last) * (image.right - image.left) / m_width);
            } else {
                strip.top = image.top + static_cast<int>(static_cast<long long>(first) * (image.bottom - image.top) / m_height);
                strip.bottom = image.top + static_cast<int>(static_cast<long long>(last) * (image.bottom - image.top) / m_height);
            }
            CutPreview(dc,strip,m_cutMode==2);
        }

        if (m_selectingOcr && m_ocrSelection.right > m_ocrSelection.left && m_ocrSelection.bottom > m_ocrSelection.top) {
            const int left = image.left + static_cast<int>(static_cast<double>(m_ocrSelection.left) / m_width * (image.right - image.left));
            const int right = image.left + static_cast<int>(static_cast<double>(m_ocrSelection.right) / m_width * (image.right - image.left));
            const int selectionTop = image.top + static_cast<int>(static_cast<double>(m_ocrSelection.top) / m_height * (image.bottom - image.top));
            const int selectionBottom = image.top + static_cast<int>(static_cast<double>(m_ocrSelection.bottom) / m_height * (image.bottom - image.top));
            HPEN selectionPen = ::CreatePen(PS_SOLID, 2, RGB(255, 191, 0));
            HGDIOBJ oldSelectionPen = selectionPen ? ::SelectObject(dc, selectionPen) : nullptr;
            HGDIOBJ oldSelectionBrush = ::SelectObject(dc, ::GetStockObject(NULL_BRUSH));
            ::Rectangle(dc, left, selectionTop, right, selectionBottom);
            if (oldSelectionPen && oldSelectionPen != HGDI_ERROR) ::SelectObject(dc, oldSelectionPen);
            ::SelectObject(dc, oldSelectionBrush);
            if (selectionPen) ::DeleteObject(selectionPen);
        }

        if ((m_drag == DragHandle::Top || m_drag == DragHandle::Bottom || m_drag == DragHandle::Left ||
             m_drag == DragHandle::Right || m_drag == DragHandle::OcrArea || m_drag == DragHandle::Cut) && memory && old && old != HGDI_ERROR) {
            // Inspect the pixel physically under the cursor, not the centre
            // of the long image. This matches the selection-overlay loupe.
            const int sourceX = (std::clamp)(static_cast<int>(
                static_cast<double>(m_dragLastPoint.x - image.left) * m_width / (image.right - image.left)),
                0, m_width - 1);
            const int sourceY = (std::clamp)(SourceYFromClientY(m_dragLastPoint.y), 0, m_height - 1);
            wchar_t coordinate[80]{};
            swprintf_s(coordinate, L"Image: %d, %d%s", sourceX, sourceY,
                       Shortcut(L"core.precision",0,input::Kind::Hold) ? L"  (precision)" : L"");
            // Sample a tiny stitched neighbourhood, not the original bitmap:
            // otherwise a seam's loupe would show pixels already deleted.
            constexpr int half = 6, side = half * 2 + 1;
            HDC loupe = ::CreateCompatibleDC(dc);
            HBITMAP sample = ::CreateCompatibleBitmap(dc, side, side);
            HGDIOBJ previous = loupe && sample ? ::SelectObject(loupe, sample) : nullptr;
            if (previous && previous != HGDI_ERROR) {
                ::PatBlt(loupe, 0, 0, side, side, BLACKNESS);
                const nskry::ImageRect roi{(std::max)(0, sourceX - half), (std::max)(0, sourceY - half),
                    (std::min)(m_width, sourceX + half + 1), (std::min)(m_height, sourceY + half + 1)};
                for (const auto& piece : m_model.Pieces(roi)) {
                    const auto& r = piece.output; const auto& s = piece.source;
                    ::BitBlt(loupe, r.left - sourceX + half, r.top - sourceY + half,
                        r.right - r.left, r.bottom - r.top, memory, s.left, s.top, SRCCOPY);
                }
                DrawPrecisionLoupe(dc, loupe, RECT{0, 0, side, side}, POINT{half, half},
                    m_dragLastPoint, client, coordinate);
                ::SelectObject(loupe, previous);
            }
            if (sample) ::DeleteObject(sample);
            if (loupe) ::DeleteDC(loupe);
        }
        if (memory && old && old != HGDI_ERROR) ::SelectObject(memory, old);
        if (memory) ::DeleteDC(memory);
    }
    ::RestoreDC(dc, canvasState);
    ::SetBkMode(dc, TRANSPARENT); ::SetTextColor(dc, palette.text);
    const wchar_t* help = m_cutMode ? EditorText(L"Choose/drag two cut lines, then Delete strip. Copy/Save use confirmed edits only.", L"选择或拖动两条切除线，再删除区段。复制和保存使用已确认的编辑。") : m_selectingOcr
        ? EditorText(L"Drag a gold rectangle around the target content, then run the selected image action", L"用金色矩形框选目标内容，再执行图片操作。")
        : EditorText(L"Drag crop lines · Zoom +/- for detail · Configure precision/gestures in Settings", L"拖动边线裁剪。使用缩放查看细节，在设置中配置精调与手势。");
    const auto oldFont = m_uiFont ? ::SelectObject(dc, m_uiFont) : nullptr;
    RECT helpArea{Dip(kCanvasMargin), client.bottom - Dip(148), client.right - Dip(kCanvasMargin), client.bottom - Dip(124)};
    ::DrawTextW(dc, help, -1, &helpArea, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (oldFont) ::SelectObject(dc, oldFont);
    ::BitBlt(paintDc, 0, 0, client.right - client.left, client.bottom - client.top, dc, 0, 0, SRCCOPY);
    ::EndPaint(hwnd, &ps);
}

HBITMAP LongImageCropWindow::CreateCroppedBitmap() const {
    return CreateRegionBitmap({ m_cropLeft, m_cropTop, m_cropRight, m_cropBottom });
}

HBITMAP LongImageCropWindow::CreateRegionBitmap(RECT sourceRegion) const {
    const int cropWidth = sourceRegion.right - sourceRegion.left;
    const int cropHeight = sourceRegion.bottom - sourceRegion.top;
    if (!m_bitmap || m_width <= 0 || cropWidth <= 0 || cropHeight <= 0 ||
        sourceRegion.left < 0 || sourceRegion.top < 0 || sourceRegion.right > m_width || sourceRegion.bottom > m_height) return nullptr;
    if (static_cast<unsigned long long>(cropWidth) * cropHeight * 4ULL > 512ULL * 1024 * 1024) return nullptr;
    HDC screen = ::GetDC(nullptr);
    if (!screen) return nullptr;
    HDC source = ::CreateCompatibleDC(screen);
    HDC target = ::CreateCompatibleDC(screen);
    if (!source || !target) {
        if (source) ::DeleteDC(source);
        if (target) ::DeleteDC(target);
        ::ReleaseDC(nullptr, screen);
        return nullptr;
    }
    HBITMAP result = ::CreateCompatibleBitmap(screen, cropWidth, cropHeight);
    if (!result) { ::DeleteDC(source); ::DeleteDC(target); ::ReleaseDC(nullptr, screen); return nullptr; }
    HGDIOBJ oldSource = ::SelectObject(source, m_bitmap);
    HGDIOBJ oldTarget = ::SelectObject(target, result);
    const bool selected = oldSource && oldSource != HGDI_ERROR && oldTarget && oldTarget != HGDI_ERROR;
    bool copied = selected;
    if (selected) for (const auto& piece : m_model.Pieces({sourceRegion.left, sourceRegion.top, sourceRegion.right, sourceRegion.bottom})) {
        const auto& r = piece.output; const auto& s = piece.source;
        copied = ::BitBlt(target, r.left - sourceRegion.left, r.top - sourceRegion.top, r.right - r.left, r.bottom - r.top,
                          source, s.left, s.top, SRCCOPY) != FALSE && copied;
    }
    if (oldSource && oldSource != HGDI_ERROR) ::SelectObject(source, oldSource);
    if (oldTarget && oldTarget != HGDI_ERROR) ::SelectObject(target, oldTarget);
    ::DeleteDC(source); ::DeleteDC(target); ::ReleaseDC(nullptr, screen);
    if (!copied) { ::DeleteObject(result); return nullptr; }
    return result;
}

void LongImageCropWindow::ApplyCrop() {
    HBITMAP cropped = CreateCroppedBitmap();
    if (!cropped) {
        ::MessageBoxW(m_hwnd, EditorText(L"Failed to crop the screenshot.", L"无法裁剪截图。"), L"Nscry", MB_ICONERROR);
        return;
    }
    if (m_apply) {
        try {
            m_apply(cropped, m_cropRight - m_cropLeft, m_cropBottom - m_cropTop);
        } catch (...) {
            // Ownership transfers when the callback is invoked; it remains the
            // callback's responsibility even when it reports failure by throwing.
            ::MessageBoxW(m_hwnd, EditorText(L"Failed to open the annotation editor.", L"无法打开标注编辑器。"), L"Nscry", MB_ICONERROR);
            return;
        }
    } else {
        ::DeleteObject(cropped);
    }
    if (m_hwnd) ::DestroyWindow(m_hwnd);
}

void LongImageCropWindow::ExportCrop(bool save) {
    const ExportCallback& callback = save ? m_save : m_copy;
    if (!callback) return;
    HBITMAP cropped = CreateCroppedBitmap();
    if (!cropped) {
        ::MessageBoxW(m_hwnd, EditorText(L"Failed to prepare the cropped screenshot.", L"无法准备裁剪后的截图。"), L"Nscry", MB_ICONERROR);
        return;
    }
    bool exported = false;
    try { exported = callback(m_hwnd, cropped, m_cropRight - m_cropLeft, m_cropBottom - m_cropTop); }
    catch (...) { exported = false; }
    ::DeleteObject(cropped);
    if (exported && m_hwnd) ::DestroyWindow(m_hwnd);
}

void LongImageCropWindow::RunImageAction(size_t actionIndex) {
    if (actionIndex >= m_imageActions.size()) return;
    HBITMAP cropped = CreateRegionBitmap(m_ocrSelection);
    if (!cropped) {
        ::MessageBoxW(m_hwnd, EditorText(L"Failed to prepare the selected screenshot area.", L"无法准备选中的截图区域。"), L"Nscry", MB_ICONERROR);
        return;
    }
    RECT region{};
    if (m_hwnd) ::GetWindowRect(m_hwnd, &region);
    const ImageAction& action = m_imageActions[actionIndex];
    try {
        if (action.invoke) action.invoke(cropped, m_ocrSelection.right - m_ocrSelection.left,
                                         m_ocrSelection.bottom - m_ocrSelection.top, region, nullptr);
    } catch (...) {
        ::DeleteObject(cropped);
        throw;
    }
    ::DeleteObject(cropped);
    if (m_hwnd) ::DestroyWindow(m_hwnd);
}

} // namespace nskry
