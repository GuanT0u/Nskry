#include "pch.h"
#include "ui/long_image_crop_window.h"
#include "nskry_native_controls.h"
#include "ui/precision_loupe.h"
#include "ui/interaction_visuals.h"
#include "ui/editor_icons.h"
#include "ui/ui_preferences.h"

#include <algorithm>
#include <utility>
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
constexpr int kToolbarHeight = 46, kStatusHeight = 36;
constexpr int kShadowId = 19, kShadowAllId = 20, kClearShadowsId = 21;
constexpr int kNumberId = 22;
constexpr UINT kTextSelectionChanged = WM_APP + 0x246;

LRESULT CALLBACK DraftInput(HWND control, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR parent) {
    if (msg == WM_PRINT || msg == WM_PRINTCLIENT || msg == WM_ERASEBKGND) return 0;
    if (msg == WM_PAINT) { ::ValidateRect(control, nullptr); return 0; }
    if (msg == WM_NCDESTROY) ::RemoveWindowSubclass(control, DraftInput, id);
    const auto result = ::DefSubclassProc(control, msg, wp, lp);
    if (msg == WM_KEYUP || msg == EM_SETSEL)
        ::SendMessageW(HWND(parent), kTextSelectionChanged, 0, 0);
    return result;
}

constexpr int kOptionBase = 100;
constexpr int kOptionCount = std::size(AnnotationShapeTools) + std::size(AnnotationWidths) + std::size(AnnotationColors);
constexpr int kControlsHeight = kToolbarHeight + kStatusHeight;
constexpr int kCropId = 14, kRectId = 15, kArrowId = 16, kTextId = 17, kMosaicId = 18;

struct AnnotationShortcut { int id; ToolType tool; const wchar_t* en; const wchar_t* zh; };
constexpr AnnotationShortcut kAnnotations[] = {
    {kRectId, ToolType::Rect, L"Rectangle", L"矩形"},
    {kArrowId, ToolType::Arrow, L"Arrow", L"箭头"},
    {kNumberId, ToolType::Number, L"Number", L"序号"},
    {kTextId, ToolType::Text, L"Text", L"文字"},
    {kMosaicId, ToolType::Mosaic, L"Mosaic", L"马赛克"},
};
constexpr int kMinimumCropHeight = 1;
}

LongImageCropWindow::LongImageCropWindow(HBITMAP bitmap, int width, int height,
                                         CloseCallback closed,
                                         ImageActions imageActions,
                                         ExportCallback copy, ExportCallback save)
    : m_bitmap(bitmap), m_width(width), m_height(height),
      m_cropBottom(height), m_closed(std::move(closed)),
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
    m_annotations = EditorAnnotations(m_width, m_height);
    m_zoomFocusY = m_height / 2;

    std::call_once(s_classOnce, [] {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = WndProc;
        wc.style = CS_DBLCLKS;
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
    const auto dpi = ::GetDpiForSystem();
    const int windowW = (std::min)(::MulDiv(960, dpi, 96), workW);
    const int windowH = (std::min)(::MulDiv(650, dpi, 96), workH);

    m_hwnd = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_APPWINDOW, kClassName,
        EditorText(L"Image editor", L"图片编辑"), WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU |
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
        native_controls::StyleWindow(hwnd, DesktopUiPreferences().theme, kCopyId);
        ::SetWindowTextW(hwnd, UiText(L"Image editor", L"图片编辑"));
        RefreshLabels();
        LayoutControls();
        ::InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_CREATE: {
        const auto button = [hwnd](int id, DWORD style = BS_OWNERDRAW) {
            return ::CreateWindowExW(0, L"BUTTON", L"", WS_CHILD | WS_VISIBLE | WS_TABSTOP | style,
                0, 0, 1, 1, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                ::GetModuleHandleW(nullptr), nullptr);
        };
        for (int id : {kCropId, kCutRowsId, kCutColumnsId, kConfirmCutId, kExitCutId})
            if (!button(id)) return -1;
        for (const auto& command : kAnnotations)
            if (!button(command.id)) return -1;
        m_applyButton = button(kApplyId);
        m_cancelButton = button(kCancelId);
        if (!button(kShadowId) || !button(kShadowAllId) || !button(kClearShadowsId) ||
            !button(kUndoCutId) || !button(kRedoCutId)) return -1;
        if (!m_imageActions.empty()) m_imageActionButton = button(kImageActionId);
        m_saveButton = button(kSaveId, BS_PUSHBUTTON);
        m_copyButton = button(kCopyId, BS_DEFPUSHBUTTON);
        m_zoomOutButton = button(kZoomOutId);
        m_zoomInButton = button(kZoomInId);
        for (int i = 0; i < kOptionCount; ++i)
            if (!button(kOptionBase + i)) return -1;
    }
        if (!m_applyButton || !m_cancelButton || !m_zoomOutButton || !m_zoomInButton ||
            !m_copyButton || !m_saveButton ||
            (!m_imageActions.empty() && !m_imageActionButton)) return -1;
        RefreshFont();
        native_controls::StyleWindow(hwnd, DesktopUiPreferences().theme, kCopyId);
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
        CommitText();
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
    case WM_HSCROLL:
        if (m_strength.Read(lp, m_annotations.Engine())) return 0;
        break;
    case WM_DRAWITEM: {
        const auto &item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
        const auto tool = m_annotations.Engine().GetTool();
        if (item.CtlID >= kOptionBase && item.CtlID < kOptionBase + m_options.size()) {
            const auto& option = m_options[item.CtlID - kOptionBase];
            DrawToolbarButton(item, option.Icon(), m_palette, option.selected);
            if (option.action == AnnotationAction::Color) {
                Gdiplus::Graphics g(item.hDC);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                const auto c = option.color;
                Gdiplus::SolidBrush fill(Gdiplus::Color(255, GetRValue(c), GetGValue(c), GetBValue(c)));
                const auto r = Dip(6);
                const Gdiplus::Rect dot(int(item.rcItem.right / 2) - r, int(item.rcItem.bottom / 2) - r, r * 2, r * 2);
                g.FillEllipse(&fill, dot);
                Gdiplus::Pen edge(Gdiplus::Color(150, 128, 128, 128));
                g.DrawEllipse(&edge, dot);
            } else if (option.action == AnnotationAction::Width) {
                ::SetBkMode(item.hDC, TRANSPARENT);
                ::SetTextColor(item.hDC, option.selected ? m_palette.onAccent : m_palette.text);
                const auto old = ::SelectObject(item.hDC, m_uiFont);
                RECT rect = item.rcItem;
                ::DrawTextW(item.hDC, option.label, -1, &rect, DT_CENTER | DT_SINGLELINE | DT_VCENTER);
                ::SelectObject(item.hDC, old);
            }
            return TRUE;
        }
        EditorIcon icon{};
        bool active = false;
        switch (item.CtlID) {
        case kCropId: icon = EditorIcon::Crop; active = !m_cutMode && !m_selectingOcr && tool == ToolType::None; break;
        case kCutRowsId: icon = EditorIcon::CutRows; active = m_cutMode == 1; break;
        case kCutColumnsId: icon = EditorIcon::CutColumns; active = m_cutMode == 2; break;
        case kConfirmCutId: icon = EditorIcon::Check; active = true; break;
        case kExitCutId: case kCancelId: icon = EditorIcon::Close; break;
        case kShadowId: icon = EditorIcon::Shadow; active = m_annotations.Engine().ShadowEnabled(); break;
        case kShadowAllId: icon = EditorIcon::ShadowAll; break;
        case kClearShadowsId: icon = EditorIcon::ClearShadows; break;
        case kUndoCutId: icon = EditorIcon::Undo; break;
        case kRedoCutId: icon = EditorIcon::Redo; break;
        case kZoomInId: icon = EditorIcon::ZoomIn; break;
        case kZoomOutId: icon = EditorIcon::ZoomOut; break;
        case kImageActionId: icon = EditorIcon::More; break;
        case kApplyId: icon = m_selectingOcr ? EditorIcon::Check : EditorIcon::Pen; active = m_selectingOcr || tool == ToolType::Pen; break;
        default:
            for (const auto& command : kAnnotations)
                if (item.CtlID == static_cast<UINT>(command.id)) icon = IconForTool(command.tool);
            if (item.CtlID == kRectId && IsShapeTool(tool)) icon = IconForTool(tool);
            if (icon == EditorIcon::None) return FALSE;
            active = icon == IconForTool(tool);
        }
        DrawToolbarButton(item, icon, m_palette, active);
        return TRUE;
    }
    case WM_PAINT:
        Paint(hwnd);
        return 0;
    case WM_LBUTTONDBLCLK:
    case WM_LBUTTONDOWN: {
        ::SetFocus(hwnd);
        const RECT image = ImageRect();
        const int y = GET_Y_LPARAM(lp);
        RECT client{};
        ::GetClientRect(hwnd, &client);
        if (y < Dip(kToolbarHeight) || y >= client.bottom - Dip(kStatusHeight)) return 0;
        if (m_height <= 0 || image.bottom <= image.top) return 0;
        auto& engine = m_annotations.Engine();
        const POINT pointer{GET_X_LPARAM(lp), y};
        if (!m_cutMode && !m_selectingOcr && ::GetKeyState(VK_SPACE) >= 0 && ::PtInRect(&image, pointer)) {
            const auto source = SourcePointFromClient(pointer);
            RECT crop{m_cropLeft, m_cropTop, m_cropRight, m_cropBottom};
            if (::PtInRect(&crop, source)) {
                const auto radius = HandleRadius();
                if (message == WM_LBUTTONDBLCLK) {
                    if (auto text = engine.SelectTextAt(source, radius)) {
                        OpenText(text->position, &*text);
                        return 0;
                    }
                }
                const bool editing = engine.BeginPointerEdit(source, radius, ::GetKeyState(VK_MENU) < 0);
                RefreshShadowButtons();
                if (editing || engine.GetTool() != ToolType::None) {
                    if (!editing && engine.GetTool() == ToolType::Text) {
                        OpenText(source);
                        return 0;
                    }
                    if (!editing) BeginAnnotation(engine, source);
                    m_drag = DragHandle::Annotation;
                    ::SetCapture(hwnd);
                    ::InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
                ::InvalidateRect(hwnd, nullptr, FALSE);
            } else if (engine.GetTool() != ToolType::None) return 0;
        }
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
            if (m_drag == DragHandle::Annotation) {
                auto& engine = m_annotations.Engine();
                const auto source = SourcePointFromClient({pointerX, pointerY});
                engine.OnMouseMove(source, ShapeConstraintHeld());
                if (auto cursor = engine.PointerCursor(source, 0)) ::SetCursor(cursor);
                ::InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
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
        if (m_drag == DragHandle::Annotation) {
            auto& engine = m_annotations.Engine();
            engine.OnMouseUp(SourcePointFromClient({GET_X_LPARAM(lp), GET_Y_LPARAM(lp)}), ShapeConstraintHeld());
            RefreshShadowButtons();
        }
        if (m_drag != DragHandle::None) { m_drag = DragHandle::None; m_dragRemainderY = 0.0; m_dragRemainderX = 0.0; ::ReleaseCapture(); ::InvalidateRect(hwnd, nullptr, FALSE); }
        return 0;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (m_drag == DragHandle::Annotation) m_annotations.Engine().CancelPointer();
        m_drag = DragHandle::None;
        ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    case WM_MOUSEWHEEL: {
        CommitText();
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
        RECT client{};
        ::GetClientRect(hwnd, &client);
        if (point.y < Dip(kToolbarHeight) || point.y >= client.bottom - Dip(kStatusHeight)) break;
        RECT canvas{Dip(kCanvasMargin), Dip(kToolbarHeight + kCanvasMargin),
                    client.right - Dip(kCanvasMargin), client.bottom - Dip(kStatusHeight)};
        if (!m_selectingOcr && !m_cutMode && ::PtInRect(&image, point) && ::PtInRect(&canvas, point)) {
            const auto source = SourcePointFromClient(point);
            RECT crop{m_cropLeft, m_cropTop, m_cropRight, m_cropBottom};
            if (::PtInRect(&crop, source)) {
                const auto cursor = ::GetKeyState(VK_SPACE) < 0 ? InteractionCursor(4) :
                    m_annotations.Engine().PointerCursor(source, HandleRadius(), ::GetKeyState(VK_MENU) < 0);
                if (cursor) { ::SetCursor(cursor); return TRUE; }
            }
        }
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
    case kTextSelectionChanged:
        UpdateDraft();
        return 0;
    case WM_COMMAND:
        if (m_edit && reinterpret_cast<HWND>(lp) == m_edit) {
            if (HIWORD(wp) == EN_KILLFOCUS) CommitText();
            else if (HIWORD(wp) == EN_CHANGE) UpdateDraft();
            return 0;
        }
        CommitText();
        if (LOWORD(wp) == kShadowId || LOWORD(wp) == kShadowAllId || LOWORD(wp) == kClearShadowsId) {
            auto& engine = m_annotations.Engine();
            if (LOWORD(wp) == kShadowId) engine.ToggleShadow();
            else engine.SetAllShadows(LOWORD(wp) == kShadowAllId);
            RefreshShadowButtons();
            ::SetFocus(hwnd);
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (LOWORD(wp) >= kOptionBase && LOWORD(wp) < kOptionBase + m_options.size()) {
            m_options[LOWORD(wp) - kOptionBase].ApplySetting(m_annotations.Engine());
            LayoutControls();
            ::SetFocus(hwnd);
            return 0;
        }
        if (LOWORD(wp) == kCropId) {
            if (m_selectingOcr) SetOcrSelectionMode(false);
            SelectTool(ToolType::None);
            return 0;
        }
        for (const auto& command : kAnnotations)
            if (LOWORD(wp) == command.id) {
                const auto current = m_annotations.Engine().GetTool();
                SelectTool((command.id == kRectId && IsShapeTool(current)) || current == command.tool
                           ? ToolType::None : command.tool);
                return 0;
            }
        if (LOWORD(wp) == kCutRowsId) { SetCutMode(m_cutMode == 1 ? 0 : 1); return 0; }
        if (LOWORD(wp) == kCutColumnsId) { SetCutMode(m_cutMode == 2 ? 0 : 2); return 0; }
        if (LOWORD(wp) == kConfirmCutId) { ConfirmCut(); return 0; }
        if (LOWORD(wp) == kExitCutId) { SetCutMode(0); return 0; }
        if (LOWORD(wp) == kUndoCutId || LOWORD(wp) == kRedoCutId) {
            History(LOWORD(wp) == kRedoCutId); return 0;
        }
        if (LOWORD(wp) == kApplyId) { if (m_selectingOcr) ::SendMessageW(hwnd, WM_COMMAND, kImageActionId, 0); else SelectTool(m_annotations.Engine().GetTool() == ToolType::Pen ? ToolType::None : ToolType::Pen); return 0; }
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
                    ::GetWindowRect(m_applyButton, &button);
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
    case WM_KEYUP: case WM_SYSKEYUP:
    case WM_KEYDOWN: case WM_SYSKEYDOWN: {
        auto& engine = m_annotations.Engine();
        const bool down = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        if (m_drag == DragHandle::Annotation && HandleShapeConstraintKey(engine, UINT(wp), down)) {
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (!down) break;
        if (Shortcut(L"core.editor.cancel", UINT(wp))) {
            if (m_drag == DragHandle::Annotation) ::ReleaseCapture();
            else if (m_cutMode) SetCutMode(0);
            else if (m_selectingOcr) SetOcrSelectionMode(false);
            else if (engine.ClearSelection()) { RefreshShadowButtons(); ::InvalidateRect(hwnd, nullptr, FALSE); }
            else if (engine.GetTool() != ToolType::None) SelectTool(ToolType::None);
            else ::DestroyWindow(hwnd);
            return 0;
        }
        if (m_drag != DragHandle::None) break;
        if (IsAnnotationDeleteKey(message, wp)) {
            if (engine.DeleteSelected()) {
                RefreshShadowButtons();
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        if (Shortcut(L"core.undo", UINT(wp))) { History(false); return 0; }
        if (Shortcut(L"core.redo", UINT(wp))) { History(true); return 0; }
        if (Shortcut(L"core.editor.confirm",UINT(wp))) {
            if(m_cutMode)ConfirmCut();else if(m_selectingOcr)::SendMessageW(hwnd, WM_COMMAND, kImageActionId, 0);return 0;}
        break;
    }
    case WM_DESTROY:
        m_edit = nullptr;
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
    const int step = (std::min)(Dip(36), (static_cast<int>(client.right) - Dip(180)) / (10 + int(std::size(kAnnotations))));
    int x = Dip(10);
    const auto tool = [&](int id, bool visible = true) {
        auto child = ::GetDlgItem(m_hwnd, id);
        if (!child) return;
        if (((::GetWindowLongPtrW(child, GWL_STYLE) & WS_VISIBLE) != 0) != visible)
            ::ShowWindow(child, visible ? SW_SHOWNA : SW_HIDE);
        if (!visible) return;
        ::SetWindowPos(child, nullptr, x, Dip(7), (std::min)(Dip(32), step - Dip(2)), Dip(32),
                       SWP_NOACTIVATE | SWP_NOZORDER);
        ::InvalidateRect(child, nullptr, FALSE);
        x += step;
    };
    tool(kCropId);
    tool(kCutRowsId, !m_selectingOcr);
    tool(kCutColumnsId, !m_selectingOcr);
    x += Dip(6);
    tool(kExitCutId, m_cutMode != 0);
    tool(kConfirmCutId, m_cutMode != 0);
    for (const auto& command : kAnnotations) tool(command.id, !m_cutMode && !m_selectingOcr);
    tool(kCancelId, m_selectingOcr);
    tool(kApplyId, !m_cutMode);
    tool(kShadowId, !m_cutMode && !m_selectingOcr);
    tool(kShadowAllId, !m_cutMode && !m_selectingOcr);
    tool(kClearShadowsId, !m_cutMode && !m_selectingOcr);
    x += Dip(6);
    tool(kUndoCutId, !m_selectingOcr);
    tool(kRedoCutId, !m_selectingOcr);
    tool(kImageActionId, !m_selectingOcr);
    place(m_saveButton, client.right - Dip(150), Dip(8), 62, 30);
    place(m_copyButton, client.right - Dip(80), Dip(8), 70, 30);
    place(m_zoomOutButton, client.right - Dip(70), client.bottom - Dip(32), 28, 28);
    place(m_zoomInButton, client.right - Dip(38), client.bottom - Dip(32), 28, 28);
    LayoutOptions(client);
    RefreshShadowButtons();
}

void LongImageCropWindow::RefreshLabels() {
    const std::pair<int, const wchar_t*> labels[] = {
        {kShadowId, EditorText(L"Add shadow", L"添加阴影")},
        {kClearShadowsId, EditorText(L"Remove shadows from all annotations", L"为全部标注去除阴影")},
        {kShadowAllId, EditorText(L"Add shadows to all annotations", L"为全部标注添加阴影")},
        {kCropId, EditorText(L"Crop · drag image edges", L"裁剪 · 拖动图片边线")},
        {kImageActionId, EditorText(L"Select area for a plugin", L"框选区域使用插件")},
        {kCutRowsId, m_cutMode == 1 ? EditorText(L"Rows (on)", L"切除行（开启）") : EditorText(L"Cut rows", L"切除行")},
        {kCutColumnsId, m_cutMode == 2 ? EditorText(L"Columns (on)", L"切除列（开启）") : EditorText(L"Cut columns", L"切除列")},
        {kConfirmCutId, EditorText(L"Delete strip", L"删除区段")},
        {kExitCutId, EditorText(L"Cancel cut", L"取消切除")},
        {kUndoCutId, EditorText(L"Undo", L"撤销")},
        {kRedoCutId, EditorText(L"Redo", L"重做")},
        {kApplyId, m_selectingOcr ? EditorText(L"Run on selection", L"处理选区")
                                : EditorText(L"Pen", L"画笔")},
        {kCancelId, m_selectingOcr ? EditorText(L"Cancel selection", L"取消选择") : EditorText(L"Cancel", L"取消")},
        {kZoomOutId, EditorText(L"Zoom -", L"缩小")}, {kZoomInId, EditorText(L"Zoom +", L"放大")},
        {kCopyId, EditorText(L"Copy", L"复制")}, {kSaveId, EditorText(L"Save", L"保存")},
    };
    m_tooltip.Reset();
    for (int i = 0; i < kOptionCount; ++i)
        m_tooltip.Add(m_hwnd, ::GetDlgItem(m_hwnd, kOptionBase + i), {}, L"", true);
    const auto labelButton = [&](int id, const wchar_t* label) {
        const auto button = ::GetDlgItem(m_hwnd, id);
        if (!button) return;
        ::SetWindowTextW(button, label);
        if (id != kSaveId && id != kCopyId) m_tooltip.Add(m_hwnd, button, {}, label, true);
    };
    for (const auto &[id, label] : labels) labelButton(id, label);
    for (const auto& command : kAnnotations) labelButton(command.id, EditorText(command.en, command.zh));
}

void LongImageCropWindow::RefreshShadowButtons() {
    auto& engine = m_annotations.Engine();
    const auto single = ::GetDlgItem(m_hwnd, kShadowId);
    const auto all = ::GetDlgItem(m_hwnd, kShadowAllId);
    const auto label = engine.HasSelection()
        ? (engine.ShadowEnabled() ? EditorText(L"Remove shadow", L"移除阴影") : EditorText(L"Add shadow", L"添加阴影"))
        : EditorText(L"Add shadow to next annotation", L"添加阴影 · 仅下一个标注");
    ::SetWindowTextW(single, label);
    m_tooltip.SetText(single, label);
    ::EnableWindow(all, !engine.IsEmpty());
    ::EnableWindow(::GetDlgItem(m_hwnd, kClearShadowsId), !engine.IsEmpty());
    ::InvalidateRect(single, nullptr, FALSE);
}

void LongImageCropWindow::LayoutOptions(RECT client) {
    auto& engine = m_annotations.Engine();
    m_options.clear();
    AppendAnnotationOptions(engine, m_options);
    const auto shapeLabel = IsShapeTool(engine.GetTool()) ? AnnotationShapeLabel(engine.GetTool())
                                                        : AnnotationShapeLabel(ToolType::Rect);
    const auto shapeButton = ::GetDlgItem(m_hwnd, kRectId);
    ::SetWindowTextW(shapeButton, shapeLabel);
    m_tooltip.SetText(shapeButton, shapeLabel);
    const bool mosaic = engine.GetTool() == ToolType::Mosaic;
    const int count = mosaic ? 0 : static_cast<int>(m_options.size());
    const int step = count ? (std::min)(Dip(30), (int(client.right) - Dip(190)) / count) : 0;
    const int width = mosaic ? Dip(kMosaicSliderWidth) : count * step;
    int x = (std::max)(Dip(110), (int(client.right) - width) / 2);
    const int y = client.bottom - Dip(32);
    if (mosaic) {
        auto& rect = m_options.front().rect;
        rect = {x, y, x + width, y + Dip(28)};
        m_strength.Update(m_hwnd, m_hwnd, rect, ::GetDpiForWindow(m_hwnd), engine);
    } else m_strength.Hide();
    for (int i = 0; i < kOptionCount; ++i) {
        const auto button = ::GetDlgItem(m_hwnd, kOptionBase + i);
        if (i >= count) {
            if (::GetWindowLongPtrW(button, GWL_STYLE) & WS_VISIBLE) ::ShowWindow(button, SW_HIDE);
            continue;
        }
        auto& option = m_options[i];
        option.rect = {x, y, x + step, y + Dip(28)};
        std::wstring name;
        if (option.action == AnnotationAction::Color)
            name = EditorText(L"Color ", L"颜色 ") + std::to_wstring(GetRValue(option.color)) + L", " +
                   std::to_wstring(GetGValue(option.color)) + L", " + std::to_wstring(GetBValue(option.color));
        else if (option.action == AnnotationAction::Width)
            name = EditorText(L"Stroke width ", L"粗细 ") + std::to_wstring(option.widthVal);
        else name = option.label;
        ::SetWindowTextW(button, name.c_str());
        m_tooltip.SetText(button, name);
        ::SetWindowPos(button, nullptr, x, y, step - Dip(1), Dip(28),
                       SWP_NOZORDER | SWP_SHOWWINDOW | SWP_NOACTIVATE);
        ::InvalidateRect(button, nullptr, FALSE);
        x += step;
    }
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

int LongImageCropWindow::HandleRadius() const {
    return AnnotationEngine::HandleRadius(ImageRect(), m_width, m_height, ::GetDpiForWindow(m_hwnd));
}

void LongImageCropWindow::SelectTool(ToolType tool) {
    CommitText();
    m_annotations.Engine().SetTool(tool);
    SetCutMode(0);
    ::SetFocus(m_hwnd);
}

void LongImageCropWindow::History(bool redo) {
    if (m_drag != DragHandle::None || m_selectingOcr) return;
    CommitText();
    if (m_cutMode) SetCutMode(0);
    EditorAnnotations::Change change = EditorAnnotations::Change::None;
    try { change = m_annotations.History(redo); }
    catch (const std::bad_alloc&) { return; }
    if (change == EditorAnnotations::Change::Cut) SyncModel();
    RefreshShadowButtons();
    if (change != EditorAnnotations::Change::None) ::InvalidateRect(m_hwnd, nullptr, FALSE);
    ::SetFocus(m_hwnd);
}

void LongImageCropWindow::OpenText(POINT origin, const AnnotationEngine::TextTarget* target) {
    const RECT image = ImageRect();
    RECT client{};
    ::GetClientRect(m_hwnd, &client);
    m_textOrigin = origin;
    m_textIndex = target ? std::optional{target->index} : std::nullopt;
    const int x = std::clamp<int>(image.left + ::MulDiv(origin.x, image.right - image.left, m_width),
                                  0, client.right - 1);
    const int y = std::clamp<int>(image.top + ::MulDiv(origin.y, image.bottom - image.top, m_height),
                                  Dip(kToolbarHeight), client.bottom - Dip(kStatusHeight) - 1);
    // The native edit owns focus, IME, clipboard and keyboard selection. Only
    // the canvas paints the glyphs, using the final text shape and transform.
    m_edit = ::CreateWindowExW(0, L"EDIT", target ? target->text.c_str() : L"",
        WS_CHILD | ES_AUTOHSCROLL, x, y, 0, 0, m_hwnd,
        nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!m_edit) return;
    m_draft = m_annotations.Engine().DraftText(origin, m_textIndex);
    ::SetWindowSubclass(m_edit, TextKeyRelay, 1, reinterpret_cast<DWORD_PTR>(m_hwnd));
    ::SetWindowSubclass(m_edit, DraftInput, 2, reinterpret_cast<DWORD_PTR>(m_hwnd));
    ::ShowWindow(m_edit, SW_SHOWNA);
    ::SetFocus(m_edit);
    if (target) ::SendMessageW(m_edit, EM_SETSEL, 0, -1);
    UpdateDraft();
    RefreshShadowButtons();
}

void LongImageCropWindow::UpdateDraft() {
    if (!m_edit || !m_draft) return;
    std::wstring value(::GetWindowTextLengthW(m_edit) + 1, L'\0');
    value.resize(::GetWindowTextW(m_edit, value.data(), static_cast<int>(value.size())));
    if (value != m_draft->shape.text) m_draft->shape.SetText(std::move(value));
    DWORD first{}, last{};
    ::SendMessageW(m_edit, EM_GETSEL, WPARAM(&first), LPARAM(&last));
    m_draft->first = first;
    m_draft->last = last;
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::CommitText() {
    if (!m_edit) return;
    m_draft.reset();
    const auto edit = std::exchange(m_edit, nullptr);
    std::wstring value(::GetWindowTextLengthW(edit) + 1, L'\0');
    value.resize(::GetWindowTextW(edit, value.data(), static_cast<int>(value.size())));
    ::DestroyWindow(edit);
    auto& engine = m_annotations.Engine();
    engine.CommitText(m_textOrigin, m_textIndex, std::move(value));
    RefreshShadowButtons();
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::SetOcrSelectionMode(bool enabled) {
    if (enabled) SelectTool(ToolType::None);
    m_selectingOcr = enabled;
    m_drag = DragHandle::None;
    if (!enabled) m_ocrSelection = {};
    RefreshLabels();
    if (m_copyButton) ::EnableWindow(m_copyButton, !enabled);
    if (m_saveButton) ::EnableWindow(m_saveButton, !enabled);
    LayoutControls();
    if (m_hwnd) ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void LongImageCropWindow::SetCutMode(int mode) {
    if (mode && m_selectingOcr) SetOcrSelectionMode(false);
    if (mode) m_annotations.Engine().SetTool(ToolType::None);
    m_drag = DragHandle::None; if (::GetCapture() == m_hwnd) ::ReleaseCapture();
    const int previous = m_cutMode; m_cutMode = mode; m_hasCut = false;
    if (previous != mode) {
        const auto updateCutButton = [&](int id, const wchar_t* label) {
            if (const auto btn = ::GetDlgItem(m_hwnd, id)) {
                ::SetWindowTextW(btn, label);
                m_tooltip.SetText(btn, label);
            }
        };
        updateCutButton(kCutRowsId, m_cutMode == 1 ? EditorText(L"Rows (on)", L"切除行（开启）") : EditorText(L"Cut rows", L"切除行"));
        updateCutButton(kCutColumnsId, m_cutMode == 2 ? EditorText(L"Columns (on)", L"切除列（开启）") : EditorText(L"Cut columns", L"切除列"));
    }
    LayoutControls();
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}
void LongImageCropWindow::ConfirmCut() {
    if (!m_cutMode || !m_hasCut) return;
    bool applied = false;
    try {
        applied = m_annotations.Cut(m_cutMode == 2, m_cutFirst, m_cutSecond,
                                    {m_cropLeft, m_cropTop, m_cropRight, m_cropBottom});
    } catch (const std::bad_alloc&) {
        ::MessageBoxW(m_hwnd, EditorText(L"Not enough memory to apply this cut.", L"内存不足，无法执行此次切除。"), L"Nscry", MB_ICONERROR);
        return;
    }
    if (!applied) {
        ::MessageBoxW(m_hwnd, L"Choose two different lines inside the crop, leaving at least one pixel.\nThe history/fragment limit may also have been reached.", L"Nscry", MB_ICONINFORMATION); return;
    }
    SetCutMode(0);
    SyncModel();
}
void LongImageCropWindow::SyncModel() {
    m_width = m_annotations.Model().Width(); m_height = m_annotations.Model().Height();
    const auto crop = m_annotations.Model().Crop(); m_cropLeft = crop.left; m_cropTop = crop.top;
    m_cropRight = crop.right; m_cropBottom = crop.bottom; m_ocrSelection = {};
    m_viewTopY = m_viewLeftX = 0.0; ::InvalidateRect(m_hwnd, nullptr, FALSE);
}
void LongImageCropWindow::DrawMappedImage(HDC target, HDC source, RECT destination, nskry::ImageRect region) const {
    if (region.right <= region.left || region.bottom <= region.top ||
        destination.right <= destination.left || destination.bottom <= destination.top) return;
    const int saved = ::SaveDC(target);
    ::IntersectClipRect(target, destination.left, destination.top, destination.right, destination.bottom);
    RECT clip{};
    if (::GetClipBox(target, &clip) == NULLREGION || !::IntersectRect(&clip, &clip, &destination)) {
        ::RestoreDC(target, saved);
        return;
    }
    const long long destW = destination.right - destination.left;
    const long long destH = destination.bottom - destination.top;
    const long long regW = region.right - region.left;
    const long long regH = region.bottom - region.top;
    const auto dx = [&](int value) {
        return destination.left + static_cast<int>((value - region.left) * destW / regW);
    };
    const auto dy = [&](int value) {
        return destination.top + static_cast<int>((value - region.top) * destH / regH);
    };
    const int visLeft = (std::clamp)(region.left + static_cast<int>((clip.left - destination.left) * regW / destW) - 2,
                                     region.left, region.right);
    const int visTop = (std::clamp)(region.top + static_cast<int>((clip.top - destination.top) * regH / destH) - 2,
                                    region.top, region.bottom);
    const int visRight = (std::clamp)(region.left + static_cast<int>(((clip.right - destination.left) * regW + destW - 1) / destW) + 2,
                                      visLeft, region.right);
    const int visBottom = (std::clamp)(region.top + static_cast<int>(((clip.bottom - destination.top) * regH + destH - 1) / destH) + 2,
                                       visTop, region.bottom);
    for (const auto& piece : m_annotations.Model().Pieces({visLeft, visTop, visRight, visBottom})) {
        const auto& r = piece.output; const auto& s = piece.source;
        RECT out{dx(r.left), dy(r.top), dx(r.right), dy(r.bottom)}, visible{};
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
    int top = Dip(kToolbarHeight + kCanvasMargin) + (availableHeight - height) / 2;
    if (height > availableHeight) {
        const double visibleSourceHeight = static_cast<double>(availableHeight) / scale;
        const double maximumTop = (std::max)(0.0, static_cast<double>(m_height) - visibleSourceHeight);
        const double viewTop = (std::clamp)(m_viewTopY, 0.0, maximumTop);
        top = Dip(kToolbarHeight + kCanvasMargin) - static_cast<int>(viewTop * scale);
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
    if (m_height * newScale > availableHeight) m_viewTopY = sourceY - (clientPoint.y - Dip(kToolbarHeight + kCanvasMargin)) / newScale;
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
    RECT canvas{0, Dip(kToolbarHeight), client.right, client.bottom - Dip(kStatusHeight)};
    const auto canvasColor = desktop_style::HighContrast() ? palette.window :
        GetRValue(palette.window) < 128 ? RGB(23,23,23) : RGB(233,233,233);
    ::FillRect(dc, &canvas, desktop_style::detail::Brush(dc, canvasColor));
    ::IntersectClipRect(dc, Dip(kCanvasMargin), canvas.top + Dip(kCanvasMargin),
                        client.right - Dip(kCanvasMargin), canvas.bottom);
    if (m_bitmap && image.right > image.left && image.bottom > image.top) {
        HDC memory = ::CreateCompatibleDC(dc);
        HGDIOBJ old = memory ? ::SelectObject(memory, m_bitmap) : nullptr;
        if (old && old != HGDI_ERROR) {
            ::SetStretchBltMode(dc, HALFTONE);
            ::SetBrushOrgEx(dc, 0, 0, nullptr);
            DrawMappedImage(dc, memory, image, {0, 0, m_width, m_height});
            m_annotations.Draw(dc, memory, image, HandleRadius(), m_draft ? &*m_draft : nullptr);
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
        const bool cropped = m_cropTop || m_cropLeft || m_cropBottom != m_height || m_cropRight != m_width;
        HPEN pen = ::CreatePen(PS_SOLID, cropped ? 2 : 1, cropped ? palette.accent : palette.border);
        HGDIOBJ oldPen = pen ? ::SelectObject(dc, pen) : nullptr;
        if (oldPen && oldPen != HGDI_ERROR) {
            ::MoveToEx(dc, image.left, topY, nullptr); ::LineTo(dc, image.right, topY);
            ::MoveToEx(dc, image.left, bottomY, nullptr); ::LineTo(dc, image.right, bottomY);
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
                for (const auto& piece : m_annotations.Model().Pieces(roi)) {
                    const auto& r = piece.output; const auto& s = piece.source;
                    ::BitBlt(loupe, r.left - sourceX + half, r.top - sourceY + half,
                        r.right - r.left, r.bottom - r.top, memory, s.left, s.top, SRCCOPY);
                }
                DrawPrecisionLoupe(dc, loupe, RECT{0, 0, side, side}, POINT{half, half},
                    m_dragLastPoint, client, coordinate, palette, ::GetDpiForWindow(m_hwnd));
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
    auto status = std::to_wstring(m_cropRight - m_cropLeft) + L" × " + std::to_wstring(m_cropBottom - m_cropTop);
    if (m_cutMode) status += EditorText(L"    Drag a strip, then press Enter to remove it", L"    拖选要删除的区段，按 Enter 或点击勾确认");
    if (m_selectingOcr) status += EditorText(L"    Select an area and click the check mark", L"    框选内容后点击勾执行插件操作");
    const auto oldFont = m_uiFont ? ::SelectObject(dc, m_uiFont) : nullptr;
    RECT helpArea{Dip(kCanvasMargin), canvas.bottom, client.right - Dip(80), client.bottom};
    if (!m_options.empty()) {
        helpArea.right = m_options.front().rect.left - Dip(4);
        if (m_options.front().action == AnnotationAction::MosaicStrength)
            MosaicStrengthSlider::DrawLabel(dc, m_options.front().rect, ::GetDpiForWindow(hwnd), palette.text);
    }
    ::DrawTextW(dc, status.c_str(), -1, &helpArea, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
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
    if (selected) for (const auto& piece : m_annotations.Model().Pieces({sourceRegion.left, sourceRegion.top, sourceRegion.right, sourceRegion.bottom})) {
        const auto& r = piece.output; const auto& s = piece.source;
        copied = ::BitBlt(target, r.left - sourceRegion.left, r.top - sourceRegion.top, r.right - r.left, r.bottom - r.top,
                          source, s.left, s.top, SRCCOPY) != FALSE && copied;
    }
    if (copied) m_annotations.Draw(target, source, {-sourceRegion.left, -sourceRegion.top,
                                                    m_width - sourceRegion.left, m_height - sourceRegion.top});
    if (oldSource && oldSource != HGDI_ERROR) ::SelectObject(source, oldSource);
    if (oldTarget && oldTarget != HGDI_ERROR) ::SelectObject(target, oldTarget);
    ::DeleteDC(source); ::DeleteDC(target); ::ReleaseDC(nullptr, screen);
    if (!copied) { ::DeleteObject(result); return nullptr; }
    return result;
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
