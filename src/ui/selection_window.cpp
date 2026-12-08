#include "pch.h"
#include "ui/selection_window.h"
#include "interop/window_enumerator.h"
#include "ui/precision_loupe.h"
#include "ui/interaction_visuals.h"
#include "ui/toolbar_layout.h"
#include "ui/rounded_panel.h"
#include "ui/plugin_toolbar_icon.h"
#include "ui/ui_preferences.h"
#include "nskry_adjacent_preview.h"
#include <windowsx.h>
#include <oleacc.h>
#include <shellscalingapi.h>
#pragma comment(lib, "shcore.lib")
#pragma comment(lib, "msimg32.lib")

namespace nskry {

// ============================================================================
// Construction
// ============================================================================

SelectionWindow::SelectionWindow(CompletionCallback onComplete, std::vector<PluginToolbarAction> pluginActions,
    SelectionAction direct,std::wstring directPlugin,std::wstring directActionId)
    : m_directAction(direct),m_directPlugin(std::move(directPlugin)),m_directActionId(std::move(directActionId)),
      m_onComplete(std::move(onComplete)),m_pluginActions(std::move(pluginActions))
{
    m_windows = WindowEnumerator::GetAllVisibleWindows();

    m_vX = ::GetSystemMetrics(SM_XVIRTUALSCREEN);
    m_vY = ::GetSystemMetrics(SM_YVIRTUALSCREEN);
    m_vW = ::GetSystemMetrics(SM_CXVIRTUALSCREEN);
    m_vH = ::GetSystemMetrics(SM_CYVIRTUALSCREEN);
    m_toolbarPalette = GetDesktopPalette();

    TakeSnapshot();

    m_font = ::CreateFontW(
        -14, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    std::call_once(s_classOnce, [] {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_DBLCLKS;
        wc.lpfnWndProc   = WndProc;
        wc.hInstance      = ::GetModuleHandleW(nullptr);
        wc.lpszClassName  = kClassName;
        wc.hCursor        = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32515));
        ::RegisterClassExW(&wc);
    });

    m_hwnd = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kClassName, L"Nscry Selection", WS_POPUP | WS_CLIPCHILDREN,
        m_vX, m_vY, m_vW, m_vH,
        nullptr, nullptr, ::GetModuleHandleW(nullptr), this);
    // Snapshot pixels were taken BEFORE this window existed. CaptureSelectedRegion
    // always reads that snapshot; exclusion additionally protects live capture.
    if (m_hwnd) ::SetWindowDisplayAffinity(m_hwnd, WDA_EXCLUDEFROMCAPTURE);
}

SelectionWindow::~SelectionWindow() {
    CommitTextEdit();
    Close();
    CleanupGdi();
    if (m_font)     { ::DeleteObject(m_font); m_font = nullptr; }
}

void SelectionWindow::TakeSnapshot() {
    HDC hdcScreen = ::GetDC(nullptr);

    m_hdcSnapshot = ::CreateCompatibleDC(hdcScreen);
    m_bmpSnapshot = ::CreateCompatibleBitmap(hdcScreen, m_vW, m_vH);
    ::SelectObject(m_hdcSnapshot, m_bmpSnapshot);
    ::BitBlt(m_hdcSnapshot, 0, 0, m_vW, m_vH, hdcScreen, m_vX, m_vY, SRCCOPY);

    m_hdcBlack = ::CreateCompatibleDC(hdcScreen);
    m_bmpBlack = ::CreateCompatibleBitmap(hdcScreen, m_vW, m_vH);
    ::SelectObject(m_hdcBlack, m_bmpBlack);
    RECT r{ 0, 0, m_vW, m_vH };
    HBRUSH blackBrush = ::CreateSolidBrush(RGB(0, 0, 0));
    ::FillRect(m_hdcBlack, &r, blackBrush);
    ::DeleteObject(blackBrush);

    m_hdcBack = ::CreateCompatibleDC(hdcScreen);
    m_bmpBack = ::CreateCompatibleBitmap(hdcScreen, m_vW, m_vH);
    if (m_hdcBack && m_bmpBack) ::SelectObject(m_hdcBack, m_bmpBack);

    ::ReleaseDC(nullptr, hdcScreen);
}

void SelectionWindow::CleanupGdi() {
    if (m_hdcSnapshot) { ::DeleteDC(m_hdcSnapshot); m_hdcSnapshot = nullptr; }
    if (m_bmpSnapshot) { ::DeleteObject(m_bmpSnapshot); m_bmpSnapshot = nullptr; }
    if (m_hdcBlack)    { ::DeleteDC(m_hdcBlack); m_hdcBlack = nullptr; }
    if (m_bmpBlack)    { ::DeleteObject(m_bmpBlack); m_bmpBlack = nullptr; }
    if (m_hdcBack)     { ::DeleteDC(m_hdcBack); m_hdcBack = nullptr; }
    if (m_bmpBack)     { ::DeleteObject(m_bmpBack); m_bmpBack = nullptr; }
}

void SelectionWindow::Show() {
    if (m_hwnd) {
        ::SetWindowPos(m_hwnd, HWND_TOPMOST, m_vX, m_vY, m_vW, m_vH, SWP_SHOWWINDOW);
        ::ShowWindow(m_hwnd, SW_SHOWNA);
        ::UpdateWindow(m_hwnd);
        ::SetForegroundWindow(m_hwnd);
        ::SetFocus(m_hwnd);
    }
}

void SelectionWindow::Close() {
    if (m_hwnd) {
        ::DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

// ============================================================================
// WndProc dispatch
// ============================================================================

LRESULT CALLBACK SelectionWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto self = reinterpret_cast<SelectionWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->HandleMessage(hwnd, msg, wp, lp);
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SelectionWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_GETOBJECT:
        if (static_cast<LONG>(lp) == OBJID_CLIENT)
            return m_accessibleToolbar.GetObject(hwnd, wp, lp);
        break;
    case ToolbarAccessibility::InvokeMessage:
    case ToolbarAccessibility::FocusMessage: {
        if (m_state != State::Selected || !m_accessibleToolbar.Current(static_cast<UINT>(wp)))
            return 0;
        LONG child = 0;
        for (size_t i = 0; i < m_toolbarItems.size(); ++i) {
            if (++child != lp)
                continue;
            if (msg == ToolbarAccessibility::InvokeMessage)
                ActivateToolbarItem(m_toolbarItems[i]);
            else {
                ::SetFocus(hwnd);
                m_toolbarFocus = static_cast<int>(i);
                NotifyToolbarFocus();
                ::InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;
        }
        return 0;
    }
    case WM_HSCROLL:
        if (m_mosaicSlider.Read(lp, m_annotationEngine)) return 0;
        break;
    case WM_NCDESTROY:
        m_toolbarTooltip.Reset();
        m_accessibleToolbar.Detach();
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        break;
    case WM_MOUSEMOVE:   OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL:
        if (!::IsRectEmpty(&m_previewViewport)) {
            POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ::ScreenToClient(hwnd, &point);
            if (::PtInRect(&m_previewViewport, point)) {
                const int delta = GET_WHEEL_DELTA_WPARAM(wp) * ::MulDiv(64, m_toolbarDpi, 96) / WHEEL_DELTA;
                ScrollPreview(msg == WM_MOUSEHWHEEL ? delta : -delta,
                              msg == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT));
                return 0;
            }
        }
        break;
    case WM_LBUTTONDBLCLK:
        if (m_previewPending) return 0;
        if (m_state == State::Selected && HitTest(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)) != HitZone::Toolbar) {
            CommitTextEdit();
            const POINT local{GET_X_LPARAM(lp) - m_finalRect.left, GET_Y_LPARAM(lp) - m_finalRect.top};
            if (auto text = m_annotationEngine.SelectTextAt(local, ::MulDiv(desktop_style::ToolbarInset, m_toolbarDpi, 96))) {
                const POINT image = text->position;
                OpenTextEdit({m_finalRect.left + image.x, m_finalRect.top + image.y}, image, std::move(text));
                return 0;
            }
        }
        [[fallthrough]];
    case WM_LBUTTONDOWN: OnLButtonDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_LBUTTONUP:   OnLButtonUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp)); return 0;
    case WM_CAPTURECHANGED:
    case WM_CANCELMODE:
        if (m_state == State::Annotating) {
            m_annotationEngine.CancelPointer();
            m_state = State::Selected;
            ::InvalidateRect(hwnd, nullptr, FALSE);
        }
        if (m_state == State::Adjusting) {
            m_state = State::Selected;
            BuildToolbar(m_finalRect);
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_RBUTTONUP:
        if (m_previewPending || m_previewBitmap) {
            FinishWithAction(SelectionAction::Cancel);
            return 0;
        }
        if (m_annotationEngine.GetTool() != ToolType::None) {
            CommitTextEdit();
            m_annotationEngine.SetTool(ToolType::None);
            BuildToolbar(m_finalRect);
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
            return 0;
        }
        FinishWithAction(SelectionAction::Cancel);
        return 0;

    case WM_KEYUP: case WM_SYSKEYUP:
        if (m_state == State::Annotating && HandleShapeConstraintKey(m_annotationEngine, UINT(wp), false)) {
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        break;

    case WM_KEYDOWN:case WM_SYSKEYDOWN:
        if ((m_previewPending || m_previewBitmap) && (wp == VK_ESCAPE || Shortcut(L"core.cancel", UINT(wp)))) {
            FinishWithAction(SelectionAction::Cancel);
            return 0;
        }
        if (m_previewPending) {
            if (msg == WM_KEYDOWN) HandleToolbarKey(wp);
            return 0;
        }
        if (msg == WM_KEYDOWN && !::IsRectEmpty(&m_previewViewport) && (wp == VK_PRIOR || wp == VK_NEXT)) {
            const int page = m_previewViewport.bottom - m_previewViewport.top;
            ScrollPreview(wp == VK_NEXT ? page : -page, false);
            return 0;
        }
        if (m_state == State::Annotating && HandleShapeConstraintKey(m_annotationEngine, UINT(wp), true)) {
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (m_state == State::Selected && !m_hTextEdit && IsAnnotationDeleteKey(msg, wp) &&
            m_annotationEngine.DeleteSelected()) {
            ::InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (Shortcut(L"core.cancel",UINT(wp))) {
            if (m_annotationEngine.GetTool() != ToolType::None) {
                CommitTextEdit();
                m_annotationEngine.SetTool(ToolType::None);
                BuildToolbar(m_finalRect);
                ::InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            FinishWithAction(SelectionAction::Cancel);
            return 0;
        }
        {
            if (Shortcut(L"core.undo",UINT(wp))) {
                ClearPreview();
                CommitTextEdit();
                m_annotationEngine.Undo();
                ::InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            if (Shortcut(L"core.redo",UINT(wp))) {
                ClearPreview();
                CommitTextEdit();
                m_annotationEngine.Redo();
                ::InvalidateRect(m_hwnd, nullptr, FALSE);
                return 0;
            }
            if (m_state==State::Selected && Shortcut(L"core.copy",UINT(wp))) {
                FinishWithAction(SelectionAction::Copy);
                return 0;
            }
            if (m_state==State::Selected && Shortcut(L"core.save",UINT(wp))) {
                FinishWithAction(SelectionAction::Save);
                return 0;
            }
        }
        if (msg == WM_KEYDOWN && m_state == State::Selected && !m_hTextEdit && HandleToolbarKey(wp))
            return 0;
        break;

    case WM_SETCURSOR:
        if (reinterpret_cast<HWND>(wp) != hwnd) break;
        if (m_state == State::Selected || m_state == State::Adjusting || m_state == State::Annotating) {
            POINT pt;
            ::GetCursorPos(&pt);
            ::ScreenToClient(hwnd, &pt);
            HitZone zone = (m_state == State::Adjusting) ? m_activeZone : HitTest(pt.x, pt.y);
            if (m_state == State::Annotating || (m_state == State::Selected && zone != HitZone::Toolbar)) {
                const POINT local{pt.x - m_finalRect.left, pt.y - m_finalRect.top};
                if (const auto cursor = m_annotationEngine.PointerCursor(local, ::MulDiv(5, m_toolbarDpi, 96),
                                                                        ::GetKeyState(VK_MENU) < 0, zone == HitZone::Inside)) {
                    ::SetCursor(cursor);
                    return TRUE;
                }
            }
            UpdateCursor(zone);
            return TRUE;
        }
        ::SetCursor(InteractionCursor(0));return TRUE;

    case WM_COMMAND:
        if (HIWORD(wp) == EN_KILLFOCUS && reinterpret_cast<HWND>(lp) == m_hTextEdit) {
            CommitTextEdit();
            return 0;
        }
        break;

    case WM_PAINT:       OnPaint(hwnd); return 0;
    case WM_ERASEBKGND:  return 1;
    case WM_DESTROY:     m_hwnd = nullptr; return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ============================================================================
// Hit Testing & Cursors
// ============================================================================

SelectionWindow::HitZone SelectionWindow::HitTest(int x, int y) {
    POINT pt{ x, y };

    // 1. Toolbar items
    for (const auto& item : m_toolbarItems) {
        if (::PtInRect(&item.rect, pt)) return HitZone::Toolbar;
    }

    // 2. If annotation tool is active, inside area is canvas for drawing
    if (m_annotationEngine.GetTool() != ToolType::None) {
        if (::PtInRect(&m_finalRect, pt)) return HitZone::Inside;
    }

    // 3. Selection adjustment handles
    const int grip = 6;
    RECT r = m_finalRect;

    RECT tl = { r.left - grip, r.top - grip, r.left + grip, r.top + grip };
    RECT tr = { r.right - grip, r.top - grip, r.right + grip, r.top + grip };
    RECT bl = { r.left - grip, r.bottom - grip, r.left + grip, r.bottom + grip };
    RECT br = { r.right - grip, r.bottom - grip, r.right + grip, r.bottom + grip };
    if (::PtInRect(&tl, pt)) return HitZone::TopLeft;
    if (::PtInRect(&tr, pt)) return HitZone::TopRight;
    if (::PtInRect(&bl, pt)) return HitZone::BottomLeft;
    if (::PtInRect(&br, pt)) return HitZone::BottomRight;

    RECT top = { r.left, r.top - grip, r.right, r.top + grip };
    RECT bot = { r.left, r.bottom - grip, r.right, r.bottom + grip };
    RECT lft = { r.left - grip, r.top, r.left + grip, r.bottom };
    RECT rgt = { r.right - grip, r.top, r.right + grip, r.bottom };
    if (::PtInRect(&top, pt)) return HitZone::Top;
    if (::PtInRect(&bot, pt)) return HitZone::Bottom;
    if (::PtInRect(&lft, pt)) return HitZone::Left;
    if (::PtInRect(&rgt, pt)) return HitZone::Right;

    if (::PtInRect(&r, pt)) return HitZone::Inside;

    return HitZone::None;
}

void SelectionWindow::UpdateCursor(HitZone zone) {
    if(zone==HitZone::Inside){::SetCursor(InteractionCursor(1));return;}
    if(zone==HitZone::None){::SetCursor(InteractionCursor(0));return;}
    LPCWSTR id = MAKEINTRESOURCEW(32515);
    switch (zone) {
    case HitZone::TopLeft:
    case HitZone::BottomRight: id = MAKEINTRESOURCEW(32642); break; // IDC_SIZENWSE
    case HitZone::TopRight:
    case HitZone::BottomLeft:  id = MAKEINTRESOURCEW(32643); break; // IDC_SIZENESW
    case HitZone::Top:
    case HitZone::Bottom:      id = MAKEINTRESOURCEW(32645); break; // IDC_SIZENS
    case HitZone::Left:
    case HitZone::Right:       id = MAKEINTRESOURCEW(32644); break; // IDC_SIZEWE
    case HitZone::Inside:      id = MAKEINTRESOURCEW(32646); break; // IDC_SIZEALL
    case HitZone::Toolbar:     id = MAKEINTRESOURCEW(32649); break; // IDC_HAND
    case HitZone::None:        id = MAKEINTRESOURCEW(32515); break;
    }
    ::SetCursor(::LoadCursorW(nullptr, id));
}

// ============================================================================
// Mouse handling
// ============================================================================

void SelectionWindow::OnMouseMove(int x, int y) {
    if (m_state == State::Hovering) {
        int sx = x + m_vX, sy = y + m_vY;
        POINT pt{ sx, sy };
        bool found = false;

        for (const auto& wi : m_windows) {
            if (wi.contains(pt)) {
                if (m_targetHwnd != wi.hwnd) {
                    m_targetHwnd   = wi.hwnd;
                    m_targetBounds = wi.bounds;
                    m_hoveredRect  = wi.bounds;
                    ::OffsetRect(&m_hoveredRect, -m_vX, -m_vY);
                    ::InvalidateRect(m_hwnd, nullptr, FALSE);
                }
                found = true;
                break;
            }
        }
        if (!found && m_targetHwnd) {
            m_targetHwnd   = nullptr;
            m_targetBounds = {};
            m_hoveredRect  = {};
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }
    else if (m_state == State::Dragging) {
        m_dragRect.left   = (std::min)(static_cast<int>(m_dragStart.x), x);
        m_dragRect.top    = (std::min)(static_cast<int>(m_dragStart.y), y);
        m_dragRect.right  = (std::max)(static_cast<int>(m_dragStart.x), x);
        m_dragRect.bottom = (std::max)(static_cast<int>(m_dragStart.y), y);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else if (m_state == State::Selected) {
        bool needRepaint = false;
        for (auto& item : m_toolbarItems) {
            POINT pt{ x, y };
            bool inside = ::PtInRect(&item.rect, pt);
            if (inside != item.hovered) {
                item.hovered = inside;
                needRepaint = true;
            }
        }
        if (needRepaint)
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else if (m_state == State::Adjusting) {
        const bool precision = Shortcut(L"core.precision",0,input::Kind::Hold);
        const double scale = precision ? 0.125 : 1.0;
        const double scaledX = m_adjustRemainderX + (x - m_adjustLastPt.x) * scale;
        const double scaledY = m_adjustRemainderY + (y - m_adjustLastPt.y) * scale;
        const int dx = static_cast<int>(std::trunc(scaledX));
        const int dy = static_cast<int>(std::trunc(scaledY));
        m_adjustRemainderX = scaledX - dx;
        m_adjustRemainderY = scaledY - dy;
        m_adjustLastPt = { x, y };
        RECT r = m_finalRect;

        const auto previousZone = m_activeZone;
        auto edges = static_cast<unsigned>(m_activeZone);
        const auto mask = [](HitZone edge) { return static_cast<unsigned>(edge); };
        if (m_activeZone == HitZone::Inside) {
            ::OffsetRect(&r, dx, dy);
        } else {
            if (edges & mask(HitZone::Left)) r.left += dx;
            if (edges & mask(HitZone::Right)) r.right += dx;
            if (edges & mask(HitZone::Top)) r.top += dy;
            if (edges & mask(HitZone::Bottom)) r.bottom += dy;
            // Once an axis crosses its anchor, subsequent deltas must follow the new edge.
            if (r.left > r.right) {
                std::swap(r.left, r.right);
                edges ^= mask(HitZone::Left) | mask(HitZone::Right);
            }
            if (r.top > r.bottom) {
                std::swap(r.top, r.bottom);
                edges ^= mask(HitZone::Top) | mask(HitZone::Bottom);
            }
            m_activeZone = static_cast<HitZone>(edges);
            if (m_activeZone != previousZone) UpdateCursor(m_activeZone);
        }

        r.left = std::clamp(r.left, 0L, static_cast<LONG>(m_vW));
        r.right = std::clamp(r.right, 0L, static_cast<LONG>(m_vW));
        r.top = std::clamp(r.top, 0L, static_cast<LONG>(m_vH));
        r.bottom = std::clamp(r.bottom, 0L, static_cast<LONG>(m_vH));

        m_finalRect = r;
        if (precision && m_activeZone != HitZone::Inside) {
            // Match the physical cursor to the damped edge/corner. The next
            // mouse delta then starts from this reduced-speed position too.
            POINT snapped{ x, y };
            if (edges & mask(HitZone::Left)) snapped.x = r.left;
            if (edges & mask(HitZone::Right)) snapped.x = r.right;
            if (edges & mask(HitZone::Top)) snapped.y = r.top;
            if (edges & mask(HitZone::Bottom)) snapped.y = r.bottom;
            POINT screenPoint{ snapped.x + m_vX, snapped.y + m_vY };
            ::SetCursorPos(screenPoint.x, screenPoint.y);
            m_adjustLastPt = snapped;
        }
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else if (m_state == State::Annotating) {
        POINT localPt{ x - m_finalRect.left, y - m_finalRect.top };
        m_annotationEngine.OnMouseMove(localPt, ShapeConstraintHeld());
        if (const auto cursor = m_annotationEngine.PointerCursor(localPt, 0)) ::SetCursor(cursor);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SelectionWindow::OnLButtonDown(int x, int y) {
    if (m_state == State::Hovering) {
        // Snapping is optional; desktop/empty space must also accept a drag.
        // Refresh the target at mouse-down, even if no mouse-move arrived first.
        OnMouseMove(x, y);
        m_state     = State::Dragging;
        m_dragStart = { x, y };
        m_dragRect  = { x, y, x, y };
        ::SetCapture(m_hwnd);
    }
    else if (m_state == State::Selected) {
        POINT pt{ x, y };

        // 1. Check toolbar click
        for (const auto& item : m_toolbarItems) {
            if (::PtInRect(&item.rect, pt)) {
                ActivateToolbarItem(item);
                return;
            }
        }
        if (m_previewPending) return;
        if (m_previewBitmap) {
            if (::PtInRect(&m_previewViewport, pt)) return;
            ClearPreview();
        }
        if (m_toolbarFocus >= 0) { m_toolbarFocus = -1; NotifyToolbarFocus(); }
        ::InvalidateRect(m_hwnd, nullptr, FALSE);

        // Existing objects and handles take priority over starting a new mark.
        CommitTextEdit();
        const POINT localPt{x - m_finalRect.left, y - m_finalRect.top};
        if (m_annotationEngine.BeginPointerEdit(localPt, ::MulDiv(5, m_toolbarDpi, 96), ::GetKeyState(VK_MENU) < 0)) {
            m_state = State::Annotating;
            ::SetCapture(m_hwnd);
            ::SetCursor(m_annotationEngine.PointerCursor(localPt, 0));
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
        if (m_annotationEngine.GetTool() != ToolType::None && ::PtInRect(&m_finalRect, pt)) {
            if (m_annotationEngine.GetTool() == ToolType::Text) {
                OpenTextEdit(pt, localPt);
            } else {
                m_state = State::Annotating;
                m_annotationEngine.OnMouseDown(localPt);
                ::SetCapture(m_hwnd);
                ::InvalidateRect(m_hwnd, nullptr, FALSE);
            }
            return;
        }

        // 3. Selection handle adjustment
        HitZone zone = HitTest(x, y);
        if (zone != HitZone::None && zone != HitZone::Toolbar) {
            CommitTextEdit();
            m_state = State::Adjusting;
            UpdateAccessibleToolbar();
            m_activeZone = zone;
            m_adjustStartRect = m_finalRect;
            m_adjustLastPt = { x, y };
            m_adjustRemainderX = 0.0;
            m_adjustRemainderY = 0.0;
            ::SetCapture(m_hwnd);
        } else {
            // Clicked outside — reset selection to hovering
            CommitTextEdit();
            m_annotationEngine.Clear();
            m_annotationEngine.SetTool(ToolType::None);
            m_state = State::Hovering;
            m_toolbarItems.clear();
            m_overflowItems.clear();
            UpdateAccessibleToolbar();
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    }
}

void SelectionWindow::OnLButtonUp(int x, int y) {
    if (m_state == State::Dragging) {
        // The release position can arrive without a final WM_MOUSEMOVE.
        OnMouseMove(x, y);
        ::ReleaseCapture();

        RECT activeRect = m_dragRect;
        if (activeRect.right - activeRect.left < 5 && activeRect.bottom - activeRect.top < 5)
            activeRect = m_hoveredRect;

        if (activeRect.right <= activeRect.left || activeRect.bottom <= activeRect.top) {
            m_state = State::Hovering;
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }

        m_finalRect = activeRect;
        m_state     = State::Selected;
        if(m_directAction!=SelectionAction::Cancel){FinishWithAction(m_directAction,m_directPlugin,m_directActionId);return;}
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else if (m_state == State::Adjusting) {
        if (x != m_adjustLastPt.x || y != m_adjustLastPt.y) OnMouseMove(x, y);
        if (::IsRectEmpty(&m_finalRect)) m_finalRect = m_adjustStartRect;
        ::ReleaseCapture();
        m_state = State::Selected;
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
    else if (m_state == State::Annotating) {
        POINT localPt{ x - m_finalRect.left, y - m_finalRect.top };
        m_annotationEngine.OnMouseUp(localPt, ShapeConstraintHeld());
        m_state = State::Selected;
        ::ReleaseCapture();
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void SelectionWindow::OpenTextEdit(POINT client, POINT image, std::optional<AnnotationEngine::TextTarget> target) {
    m_hTextEdit = ::CreateWindowExW(0, L"EDIT", target ? target->text.c_str() : L"",
        WS_CHILD | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL, client.x, client.y, target ? 220 : 140, 26,
        m_hwnd, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(101)), ::GetModuleHandleW(nullptr), nullptr);
    if (!m_hTextEdit) return;
    m_textEditPos = image;
    m_textEditTarget = target ? std::optional{target->index} : std::nullopt;
    ::SendMessageW(m_hTextEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    ::SetWindowSubclass(m_hTextEdit, TextKeyRelay, 1, DWORD_PTR(m_hwnd));
    if (target) ::SendMessageW(m_hTextEdit, EM_SETSEL, 0, -1);
    ::SetFocus(m_hTextEdit);
}

void SelectionWindow::CommitTextEdit() {
    if (!m_hTextEdit) return;

    const HWND edit = std::exchange(m_hTextEdit, nullptr);
    int len = ::GetWindowTextLengthW(edit);
    if (len > 0) {
        std::vector<wchar_t> buf(len + 1);
        ::GetWindowTextW(edit, buf.data(), len + 1);
        m_annotationEngine.CommitText(m_textEditPos, m_textEditTarget, buf.data());
    }

    ::DestroyWindow(edit);
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

// ============================================================================
// Toolbar Construction & Painting
// ============================================================================

void SelectionWindow::ActivateToolbarItem(ToolbarItem item) {
    const bool cancel = item.type == ToolbarItemType::Action && item.action == SelectionAction::Cancel;
    if (m_previewPending && !cancel) return;
    if (m_previewBitmap && item.type != ToolbarItemType::Action && item.type != ToolbarItemType::More)
        ClearPreview();
    CommitTextEdit();
    switch (item.type) {
    case ToolbarItemType::Action:
        FinishWithAction(item.action);
        return;

    case ToolbarItemType::PluginAction:
        FinishWithAction(SelectionAction::Plugin, item.pluginId, item.pluginActionId);
        return;

    case ToolbarItemType::ToggleShapes:
        ToggleShapeTool(m_annotationEngine);
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::ChooseShape:
        m_annotationEngine.SetTool(item.tool);
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::MosaicStrength:
        m_mosaicSlider.Focus();
        return;

    case ToolbarItemType::ToolToggle:
        ToggleAnnotationTool(m_annotationEngine, item.tool);
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::Undo:
        m_annotationEngine.Undo();
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::Redo:
        m_annotationEngine.Redo();
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::WidthChoice:
        ApplyAnnotationWidth(m_annotationEngine, item.widthVal);
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;

    case ToolbarItemType::ColorChoice:
        m_annotationEngine.SetColor(item.color);
        BuildToolbar(m_finalRect);
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return;
    case ToolbarItemType::More: {
        if (m_overflowItems.empty())
            return;
        HMENU menu = ::CreatePopupMenu();
        if (!menu)
            return;
        int group = m_overflowItems.front().group;
        for (size_t i = 0; i < m_overflowItems.size(); ++i) {
            const auto &entry = m_overflowItems[i];
            if (group != entry.group)
                ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            group = entry.group;
            std::wstring label = entry.label;
            for (size_t pos = 0; (pos = label.find(L'&', pos)) != std::wstring::npos; pos += 2)
                label.insert(pos, 1, L'&');
            ::AppendMenuW(menu, MF_STRING | (entry.selected ? MF_CHECKED : 0), i + 1, label.c_str());
        }
        POINT position{item.rect.left, item.rect.bottom};
        ::ClientToScreen(m_hwnd, &position);
        RECT exclude = item.rect;
        ::OffsetRect(&exclude, position.x - item.rect.left, position.y - item.rect.bottom);
        TPMPARAMS params{sizeof(params), exclude};
        const UINT picked = ::TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_VERTICAL,
                                               position.x, position.y, m_hwnd, &params);
        ::DestroyMenu(menu);
        if (picked && picked <= m_overflowItems.size())
            ActivateToolbarItem(m_overflowItems[picked - 1]);
        return;
    }
    }
}

bool SelectionWindow::HandleToolbarKey(WPARAM key) {
    if (m_toolbarItems.empty() || ::GetKeyState(VK_CONTROL) < 0 || ::GetKeyState(VK_MENU) < 0)
        return false;
    if (key == VK_TAB || (m_toolbarFocus >= 0 && (key == VK_LEFT || key == VK_RIGHT))) {
        const int step = (key == VK_LEFT || (key == VK_TAB && ::GetKeyState(VK_SHIFT) < 0)) ? -1 : 1;
        const int count = static_cast<int>(m_toolbarItems.size());
        if (m_toolbarFocus < 0)
            m_toolbarFocus = step > 0 ? count - 1 : 0;
        m_toolbarFocus = (m_toolbarFocus + step + count) % count;
        NotifyToolbarFocus();
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
        return true;
    }
    if (m_toolbarFocus >= 0 && (key == VK_RETURN || key == VK_SPACE)) {
        ActivateToolbarItem(m_toolbarItems[m_toolbarFocus]);
        return true;
    }
    return false;
}

void SelectionWindow::BuildToolbar(RECT selRect) {
    const ToolbarItem focused = m_toolbarFocus >= 0 ? m_toolbarItems[m_toolbarFocus] : ToolbarItem{};
    const bool restoreFocus = m_toolbarFocus >= 0;
    m_toolbarFocus = -1;
    m_toolbarItems.clear();
    m_overflowItems.clear();

    RECT physical = selRect;
    ::OffsetRect(&physical, m_vX, m_vY);
    const HMONITOR display = ::MonitorFromRect(&physical, MONITOR_DEFAULTTONEAREST);
    MONITORINFO monitor{sizeof(monitor)};
    RECT viewport{0, 0, m_vW, m_vH};
    if (::GetMonitorInfoW(display, &monitor)) {
        viewport = monitor.rcWork;
        ::OffsetRect(&viewport, -m_vX, -m_vY);
    }
    UINT dpi = 96, dpiY = 96;
    if (FAILED(::GetDpiForMonitor(display, MDT_EFFECTIVE_DPI, &dpi, &dpiY)))
        dpi = 96;
    const auto dip = [dpi](int n) { return ::MulDiv(n, dpi, 96); };
    if (dpi != m_toolbarDpi) {
        HFONT font = ::CreateFontW(-dip(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                                   DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        if (font) {
            if (m_hTextEdit)
                ::SendMessageW(m_hTextEdit, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
            ::DeleteObject(m_font);
            m_font = font;
            m_toolbarDpi = dpi;
        }
    }
    const bool chinese = DesktopUiChinese();
    m_toolbarPalette = GetDesktopPalette();
    HDC dc = ::GetDC(m_hwnd);
    HGDIOBJ oldFont = dc ? ::SelectObject(dc, m_font) : nullptr;
    const auto measure = [&](const std::wstring &label) {
        SIZE size{};
        if (!dc || !::GetTextExtentPoint32W(dc, label.c_str(), static_cast<int>(label.size()), &size))
            size.cx = static_cast<LONG>(label.size()) * dip(12);
        return static_cast<int>(size.cx) + dip(24);
    };
    struct Candidate { ToolbarItem item; int width; int priority; bool visible = true; };
    std::vector<Candidate> items;
    const auto add = [&](ToolbarItem item, int priority) {
        const int width = item.Icon() != EditorIcon::None || item.pluginIcon ? dip(32) : measure(item.label);
        items.push_back({std::move(item), width, priority});
    };
    const auto tool = [&](ToolType type, const wchar_t *en, const wchar_t *zh) {
        ToolbarItem item;
        item.type = ToolbarItemType::ToolToggle;
        item.tool = type;
        item.label = chinese ? zh : en;
        item.selected = m_annotationEngine.GetTool() == type;
        const int priority = item.selected ? 0 : 2;
        add(std::move(item), priority);
    };
    ToolbarItem shapes;
    shapes.type = ToolbarItemType::ToggleShapes;
    shapes.label = chinese ? L"形状" : L"Shapes";
    shapes.selected = IsShapeTool(m_annotationEngine.GetTool());
    add(std::move(shapes), 0);
    tool(ToolType::Arrow, L"Arrow", L"箭头");
    tool(ToolType::Pen, L"Pen", L"画笔");
    tool(ToolType::Mosaic, L"Mosaic", L"马赛克");
    tool(ToolType::Text, L"Text", L"文字");
    const auto command = [&](ToolbarItemType type, SelectionAction action, int group, int priority,
                             const wchar_t *en, const wchar_t *zh) {
        ToolbarItem item;
        item.type = type;
        item.action = action;
        item.group = group;
        item.label = chinese ? zh : en;
        add(std::move(item), priority);
    };
    command(ToolbarItemType::Undo, SelectionAction::Cancel, 0, 3, L"Undo", L"撤销");
    command(ToolbarItemType::Redo, SelectionAction::Cancel, 0, 3, L"Redo", L"重做");
    command(ToolbarItemType::Action, SelectionAction::Cancel, 1, 0, L"Cancel capture", L"取消截图");
    command(ToolbarItemType::Action, SelectionAction::Copy, 1, 0, L"Copy image", L"复制图片");
    command(ToolbarItemType::Action, SelectionAction::Save, 1, 1, L"Save", L"保存");
    command(ToolbarItemType::Action, SelectionAction::Edit, 1, 1, L"Edit", L"编辑");
    command(ToolbarItemType::Action, SelectionAction::Pin, 1, 3, L"Pin", L"固定");
    command(ToolbarItemType::Action, SelectionAction::PiP, 1, 3, L"Picture in picture", L"画中画");
    for (const auto &action : m_pluginActions) {
        ToolbarItem item;
        item.group = 2;
        item.type = ToolbarItemType::PluginAction;
        item.label = action.label;
        item.pluginId = action.id;
        item.pluginActionId = action.actionId;
        if (!action.icon.empty()) item.pluginIcon = &action.icon;
        add(std::move(item), 4);
    }

    ToolbarItem more;
    more.type = ToolbarItemType::More;
    more.group = 2;
    more.label = chinese ? L"更多" : L"More";
    const int gap = dip(4), moreWidth = measure(more.label);
    const int available = viewport.right - viewport.left - 2 * gap;
    if (dc) {
        ::SelectObject(dc, oldFont);
        ::ReleaseDC(m_hwnd, dc);
    }
    const auto total = [&] {
        int width = 0;
        for (const auto &entry : items)
            if (entry.visible) width += entry.width;
        return width;
    };
    if (total() > available) {
        for (int priority = 4; priority >= 1 && total() + moreWidth > available; --priority)
            for (auto it = items.rbegin(); it != items.rend() && total() + moreWidth > available; ++it)
                if (it->priority == priority)
                    it->visible = false;
    }
    std::vector<int> widths;
    const auto place = [&](ToolbarItem item, int width) {
        m_toolbarItems.push_back(std::move(item));
        widths.push_back(width);
    };
    for (auto &entry : items) {
        if (!entry.visible) {
            m_overflowItems.push_back(std::move(entry.item));
            continue;
        }
        place(std::move(entry.item), entry.width);
    }
    if (!m_overflowItems.empty())
        place(std::move(more), moreWidth);
    const auto mainCount = widths.size();
    if (m_annotationEngine.GetTool() == ToolType::Mosaic) {
        ToolbarItem item;
        item.type = ToolbarItemType::MosaicStrength;
        item.label = UiText(L"Mosaic strength", L"马赛克强度");
        place(std::move(item), dip(kMosaicSliderWidth));
    } else if (m_annotationEngine.GetTool() != ToolType::None) {
        if (IsShapeTool(m_annotationEngine.GetTool())) {
            for (ToolType shape : AnnotationShapeTools) {
                ToolbarItem item;
                item.type = ToolbarItemType::ChooseShape;
                item.tool = shape;
                item.label = AnnotationShapeLabel(shape);
                item.selected = m_annotationEngine.GetTool() == shape;
                place(std::move(item), dip(32));
            }
        }
        for (const auto& width : AnnotationWidths) {
            ToolbarItem item;
            item.type = ToolbarItemType::WidthChoice;
            item.widthVal = width.stroke;
            item.label = width.label;
            item.selected = m_annotationEngine.GetStrokeWidth() == width.stroke;
            place(std::move(item), dip(32));
        }
        for (COLORREF color : AnnotationColors) {
            ToolbarItem item;
            item.type = ToolbarItemType::ColorChoice;
            item.color = color;
            item.selected = m_annotationEngine.GetColor() == color;
            place(std::move(item), dip(32));
        }
    }
    const auto layout = LayoutSelectionToolbar(widths, selRect, viewport, mainCount, dpi);
    for (size_t i = 0; i < layout.size(); ++i)
        m_toolbarItems[i].rect = layout[i];
    if (restoreFocus) {
        const auto match = std::find_if(m_toolbarItems.begin(), m_toolbarItems.end(), [&](const ToolbarItem &item) {
            return item.type == focused.type && item.action == focused.action &&
                   item.tool == focused.tool && item.pluginId == focused.pluginId &&
                   item.pluginActionId == focused.pluginActionId && item.widthVal == focused.widthVal &&
                   item.color == focused.color;
        });
        if (match != m_toolbarItems.end())
            m_toolbarFocus = static_cast<int>(match - m_toolbarItems.begin());
    }
    UpdateAccessibleToolbar();
}

void SelectionWindow::UpdateAccessibleToolbar() {
    m_toolbarTooltip.Reset();
    if (m_state == State::Selected && m_annotationEngine.GetTool() == ToolType::Mosaic && !m_toolbarItems.empty())
        m_mosaicSlider.Update(m_hwnd, m_hwnd, m_toolbarItems.back().rect, m_toolbarDpi, m_annotationEngine);
    else
        m_mosaicSlider.Hide();
    std::vector<ToolbarAccessibility::Item> items;
    if (m_state == State::Selected) {
        for (const auto &item : m_toolbarItems) {
            std::wstring name = item.label;
            if (item.type == ToolbarItemType::WidthChoice)
                name = UiText(L"Stroke width · ", L"线宽 · ") + name + L" px";
            if (item.type == ToolbarItemType::ColorChoice)
                name = UiText(L"Color · ", L"颜色 · ") +
                    std::to_wstring(GetRValue(item.color)) + L", " +
                    std::to_wstring(GetGValue(item.color)) + L", " + std::to_wstring(GetBValue(item.color));
            if (item.Icon() != EditorIcon::None || item.pluginIcon)
                m_toolbarTooltip.Add(m_hwnd, m_hwnd, item.rect, name.c_str());
            items.push_back({std::move(name), item.rect, item.selected});
        }
    }
    m_accessibleToolbar.Update(m_hwnd, m_hwnd, std::move(items), UiText(L"Capture toolbar", L"截图工具栏"),
                               UiText(L"Activate", L"执行"));
    if (m_toolbarFocus >= 0)
        NotifyToolbarFocus();
}

void SelectionWindow::NotifyToolbarFocus() {
    m_accessibleToolbar.Focus(m_hwnd, m_toolbarFocus + 1);
}

void SelectionWindow::DrawToolbar(HDC hdc) {
    ::SetBkMode(hdc, TRANSPARENT);

    const auto &palette = m_toolbarPalette;
    const int inset = ::MulDiv(desktop_style::ToolbarInset, m_toolbarDpi, 96);
    const int radius = ::MulDiv(desktop_style::ToolbarRadius, m_toolbarDpi, 96);
    {
        Gdiplus::Graphics surface(hdc);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        for (size_t start = 0; start < m_toolbarItems.size();) {
            const auto &first = m_toolbarItems[start];
            RECT bar = first.rect;
            size_t end = start + 1;
            while (end < m_toolbarItems.size() && m_toolbarItems[end].group == first.group &&
                   m_toolbarItems[end].rect.top == bar.top) {
                bar.right = m_toolbarItems[end].rect.right;
                ++end;
            }
            PaintRoundedPanel(surface, bar, radius, palette.panel, palette.border);
            start = end;
        }
        for (const auto &item : m_toolbarItems) {
            const bool primary = item.type == ToolbarItemType::Action && item.action == SelectionAction::Copy;
            if (primary || item.hovered || item.selected) {
                RECT face = item.rect;
                ::InflateRect(&face, -inset, -inset);
                PaintRoundedPanel(surface, face, radius - inset, primary ? palette.accent : palette.hover,
                                  item.selected ? palette.accent : (primary ? palette.accent : palette.hover));
            }
        }
    }
    for (const auto& item : m_toolbarItems) {
        const auto drawFocus = [&] {
            if (m_toolbarFocus >= 0 && &item == &m_toolbarItems[m_toolbarFocus]) {
                RECT focus = item.rect;
                ::InflateRect(&focus, -2, -2);
                ::DrawFocusRect(hdc, &focus);
            }
        };
        if (item.type == ToolbarItemType::ColorChoice) {
            // Color circle inside
            int cx = (item.rect.left + item.rect.right) / 2;
            int cy = (item.rect.top + item.rect.bottom) / 2;
            int r  = 7;

            HBRUSH colBrush = ::CreateSolidBrush(item.color);
            HPEN borderPen  = ::CreatePen(PS_SOLID, 1, palette.border);
            HGDIOBJ oldBrush = ::SelectObject(hdc, colBrush);
            HGDIOBJ oldPen   = ::SelectObject(hdc, borderPen);

            ::Ellipse(hdc, cx - r, cy - r, cx + r, cy + r);

            // Selected outline ring
            if (item.selected) {
                HPEN ringPen = ::CreatePen(PS_SOLID, 2, palette.accent);
                ::SelectObject(hdc, ringPen);
                ::SelectObject(hdc, ::GetStockObject(NULL_BRUSH));
                ::Ellipse(hdc, cx - r - 2, cy - r - 2, cx + r + 3, cy + r + 3);
                ::SelectObject(hdc, borderPen);
                ::DeleteObject(ringPen);
            }

            ::SelectObject(hdc, oldBrush);
            ::SelectObject(hdc, oldPen);
            ::DeleteObject(colBrush);
            ::DeleteObject(borderPen);
            drawFocus();
            continue;
        }

        const bool primary = item.type == ToolbarItemType::Action && item.action == SelectionAction::Copy;
        if (!item.label.empty()) {
            HFONT oldFont = static_cast<HFONT>(::SelectObject(hdc, m_font));

            const auto foreground = primary ? palette.onAccent : palette.text;
            if (item.pluginIcon)
                DrawPluginToolbarIcon(hdc, item.rect, *item.pluginIcon, m_toolbarDpi, palette.text);
            else if (item.Icon() != EditorIcon::None)
                DrawCenteredEditorIcon(hdc, item.rect, item.Icon(), m_toolbarDpi, foreground);
            else if (item.type == ToolbarItemType::MosaicStrength)
                MosaicStrengthSlider::DrawLabel(hdc, item.rect, m_toolbarDpi, foreground);
            else {
                RECT bounds = item.rect;
                ::SetTextColor(hdc, foreground);
                ::DrawTextW(hdc, item.label.c_str(), -1, &bounds,
                            DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
            }
            ::SelectObject(hdc, oldFont);
        }
        drawFocus();
    }
}

void SelectionWindow::DrawInfoBox(HDC hdc, RECT selRect) {
    int w = selRect.right - selRect.left;
    int h = selRect.bottom - selRect.top;

    wchar_t text[64];
    ::_snwprintf_s(text, _TRUNCATE, L"%d \u00D7 %d", w, h);
    if (m_previewPending)
        wcscpy_s(text, UiText(L"Translating…  ·  Esc to close", L"正在翻译…  ·  Esc 关闭"));

    HFONT oldFont = static_cast<HFONT>(::SelectObject(hdc, m_font));
    ::SetBkMode(hdc, TRANSPARENT);

    SIZE sz{};
    ::GetTextExtentPoint32W(hdc, text, static_cast<int>(wcslen(text)), &sz);

    const auto dip = [this](int n) { return ::MulDiv(n, m_toolbarDpi, 96); };
    const int padX = dip(8), padY = dip(3), gap = dip(5);
    const int badgeWidth = sz.cx + padX * 2, badgeHeight = sz.cy + padY * 2;
    RECT client{};
    ::GetClientRect(m_hwnd, &client);
    const int px = std::clamp<int>(selRect.left, 0, (std::max)(0, int(client.right) - badgeWidth));
    int py = selRect.top - badgeHeight - gap;
    if (py < gap) py = selRect.top + gap;
    py = std::clamp(py, 0, (std::max)(0, int(client.bottom) - badgeHeight));
    const RECT badge{px, py, px + badgeWidth, py + badgeHeight};
    const auto &palette = m_toolbarPalette;
    {
        Gdiplus::Graphics surface(hdc);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(surface, badge, dip(desktop_style::ControlRadius), palette.panel, palette.border);
    }
    ::SetTextColor(hdc, palette.text);
    ::TextOutW(hdc, px + padX, py + padY, text, static_cast<int>(wcslen(text)));

    ::SelectObject(hdc, oldFont);
}

// ============================================================================
// Bitmap capture from snapshot
// ============================================================================

HBITMAP SelectionWindow::CaptureSelectedRegion(RECT localRect) {
    int w = localRect.right  - localRect.left;
    int h = localRect.bottom - localRect.top;
    if (w <= 0 || h <= 0) return nullptr;

    HDC hdcScreen = ::GetDC(nullptr);
    HDC hdcMem    = ::CreateCompatibleDC(hdcScreen);
    HBITMAP hbmp  = ::CreateCompatibleBitmap(hdcScreen, w, h);
    HGDIOBJ old   = ::SelectObject(hdcMem, hbmp);

    ::BitBlt(hdcMem, 0, 0, w, h,
             m_hdcSnapshot, localRect.left, localRect.top, SRCCOPY);

    ::SelectObject(hdcMem, old);
    ::DeleteDC(hdcMem);
    ::ReleaseDC(nullptr, hdcScreen);
    return hbmp;
}

// ============================================================================
// Finish and invoke callback
// ============================================================================

void SelectionWindow::ClearPreview() {
    m_previewBitmap.reset();
    m_previewViewport = {};
    m_previewSize = {};
    m_previewOffset = {};
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
}

void SelectionWindow::ScrollPreview(int pixels, bool horizontal) {
    auto &offset = horizontal ? m_previewOffset.x : m_previewOffset.y;
    const LONG excess = horizontal ? m_previewSize.cx - (m_previewViewport.right - m_previewViewport.left)
                                   : m_previewSize.cy - (m_previewViewport.bottom - m_previewViewport.top);
    offset = std::clamp(offset + pixels, 0L, (std::max)(0L, excess));
    ::InvalidateRect(m_hwnd, &m_previewViewport, FALSE);
}

void SelectionWindow::DrawPreview(HDC dc, const RECT& destination) {
    const auto previous = ::SelectObject(m_hdcSnapshot, m_previewBitmap.get());
    if (!previous || previous == HGDI_ERROR) return;
    ::BitBlt(dc, destination.left, destination.top, destination.right - destination.left, destination.bottom - destination.top,
             m_hdcSnapshot, m_previewOffset.x, m_previewOffset.y, SRCCOPY);
    ::SelectObject(m_hdcSnapshot, previous);
}

bool SelectionWindow::CompletePreview(HBITMAP bitmap, bool adjacent) {
    if (!m_previewPending || !m_hwnd) return false;
    RECT viewport{};
    BITMAP dimensions{};
    if (bitmap) {
        if (!::GetObjectW(bitmap, sizeof(dimensions), &dimensions)) return false;
        if (adjacent) {
            RECT anchor = m_finalRect;
            ::OffsetRect(&anchor, m_vX, m_vY);
            const auto monitor = ::MonitorFromRect(&anchor, MONITOR_DEFAULTTONEAREST);
            MONITORINFO display{sizeof(display)};
            if (!::GetMonitorInfoW(monitor, &display)) return false;
            anchor.top -= ::MulDiv(28, m_toolbarDpi, 96); // Selection dimensions badge.
            for (const auto& item : m_toolbarItems) {
                RECT bounds = item.rect;
                ::OffsetRect(&bounds, m_vX, m_vY);
                ::UnionRect(&anchor, &anchor, &bounds);
            }
            viewport = PlaceAdjacentPreview(display.rcWork, anchor, {dimensions.bmWidth, dimensions.bmHeight},
                                           ::MulDiv(8, m_toolbarDpi, 96), ::MulDiv(64, m_toolbarDpi, 96));
            if (::IsRectEmpty(&viewport)) return false;
            ::OffsetRect(&viewport, -m_vX, -m_vY);
        } else if (dimensions.bmWidth != m_finalRect.right - m_finalRect.left ||
                   dimensions.bmHeight != m_finalRect.bottom - m_finalRect.top) {
            return false;
        }
        m_previewBitmap.reset(static_cast<HBITMAP>(::CopyImage(bitmap, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION)));
        if (!m_previewBitmap) return false;
    }
    m_previewPending = false;
    m_previewViewport = viewport;
    m_previewSize = {dimensions.bmWidth, dimensions.bmHeight};
    m_previewOffset = {};
    ::InvalidateRect(m_hwnd, nullptr, FALSE);
    return true;
}

void SelectionWindow::FinishWithAction(SelectionAction action, std::wstring pluginId, std::wstring actionId) {
    SelectionResult result{};

    if (action != SelectionAction::Cancel) {
        CommitTextEdit();

        result.targetHwnd  = m_targetHwnd;
        result.pluginId = std::move(pluginId);
        result.pluginActionId = std::move(actionId);
        result.bitmapWidth = m_finalRect.right  - m_finalRect.left;
        result.bitmapHeight= m_finalRect.bottom - m_finalRect.top;

        int screenLeft = m_finalRect.left + m_vX;
        int screenTop  = m_finalRect.top  + m_vY;
        result.screenRegion = { screenLeft, screenTop, screenLeft + result.bitmapWidth, screenTop + result.bitmapHeight };
        result.crop.x      = screenLeft - m_targetBounds.left;
        result.crop.y      = screenTop  - m_targetBounds.top;
        result.crop.width  = result.bitmapWidth;
        result.crop.height = result.bitmapHeight;

        const bool usePreview = m_previewBitmap && (action == SelectionAction::Copy || action == SelectionAction::Save ||
                                                   action == SelectionAction::Edit || action == SelectionAction::Pin);
        if (!usePreview && (action == SelectionAction::Pin || action == SelectionAction::PiP))
            result.annotationEngine = m_annotationEngine.Clone();

        if (usePreview) {
            result.bitmapWidth = m_previewSize.cx;
            result.bitmapHeight = m_previewSize.cy;
            result.bitmap = std::move(m_previewBitmap);
        } else if (action != SelectionAction::PiP) {
            result.bitmap.reset(action == SelectionAction::Pin || m_annotationEngine.IsEmpty()
                ? CaptureSelectedRegion(m_finalRect)
                : m_annotationEngine.BakeToBitmap(m_hdcSnapshot, m_finalRect, result.bitmapWidth, result.bitmapHeight));
        }
    }

    if (action == SelectionAction::Plugin && m_directAction == SelectionAction::Cancel && result.pluginActionId.empty() &&
        result.bitmap && m_onPreview) {
        m_previewPending = true;
        if (m_onPreview(result)) {
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
            return;
        }
        m_previewPending = false;
    }
    auto completion=m_onComplete;
    Close();
    if (completion) completion(action, std::move(result));
}

// ============================================================================
// Painting
// ============================================================================

void SelectionWindow::OnPaint(HWND hwnd) {
    PAINTSTRUCT ps;
    HDC hdcPaint = ::BeginPaint(hwnd, &ps);

    // Double buffering
    HDC hdcBack = m_hdcBack;
    if (!hdcPaint || !hdcBack || !m_hdcSnapshot || !m_hdcBlack) {
        if (hdcPaint) ::EndPaint(hwnd, &ps);
        return;
    }

    // 1. Draw original snapshot
    ::BitBlt(hdcBack, 0, 0, m_vW, m_vH, m_hdcSnapshot, 0, 0, SRCCOPY);

    // 2. Overlay dark mask
    BLENDFUNCTION bf{};
    bf.BlendOp             = AC_SRC_OVER;
    bf.SourceConstantAlpha = 120;
    ::AlphaBlend(hdcBack, 0, 0, m_vW, m_vH, m_hdcBlack, 0, 0, m_vW, m_vH, bf);

    // 3. Determine active rectangle
    RECT activeRect{};
    if (m_state == State::Selected || m_state == State::Adjusting || m_state == State::Annotating)
        activeRect = m_finalRect;
    else if (m_state == State::Dragging)
        activeRect = m_dragRect;
    else
        activeRect = m_hoveredRect;

    // 4. Punch through the mask
    if (activeRect.right > activeRect.left && activeRect.bottom > activeRect.top) {
        ::BitBlt(hdcBack,
            activeRect.left, activeRect.top,
            activeRect.right - activeRect.left, activeRect.bottom - activeRect.top,
            m_hdcSnapshot, activeRect.left, activeRect.top, SRCCOPY);

        // 4.1 Render annotations in activeRect
        if (m_previewBitmap && ::IsRectEmpty(&m_previewViewport)) {
            DrawPreview(hdcBack, activeRect);
        } else if (m_state == State::Selected || m_state == State::Adjusting || m_state == State::Annotating) {
            Gdiplus::Graphics g(hdcBack);
            g.TranslateTransform(
                static_cast<Gdiplus::REAL>(activeRect.left),
                static_cast<Gdiplus::REAL>(activeRect.top));
            m_annotationEngine.Draw(g, m_hdcSnapshot, activeRect.left, activeRect.top, m_vW, m_vH);
            m_annotationEngine.DrawSelection(g, ::MulDiv(4, m_toolbarDpi, 96));
        }

        // Border (2px blue)
        SelectionBorder(hdcBack,activeRect);

        // Size info
        DrawInfoBox(hdcBack, activeRect);

        if (m_state == State::Adjusting) {
            wchar_t coordinate[80]{};
            swprintf_s(coordinate, L"Screen: %d, %d%s", m_adjustLastPt.x + m_vX, m_adjustLastPt.y + m_vY,
                       Shortcut(L"core.precision",0,input::Kind::Hold) ? L"  (precision)" : L"");
            DrawPrecisionLoupe(hdcBack, m_hdcSnapshot, RECT{ 0, 0, m_vW, m_vH }, m_adjustLastPt,
                               m_adjustLastPt, RECT{ 0, 0, m_vW, m_vH }, coordinate);
        }
    }

    // Hide controls while the selection bounds are being dragged.
    if (m_state == State::Selected || m_state == State::Annotating) {
        DrawToolbar(hdcBack);
    }
    if (m_previewBitmap && !::IsRectEmpty(&m_previewViewport)) {
        DrawPreview(hdcBack, m_previewViewport);
        ::SetDCBrushColor(hdcBack, m_toolbarPalette.border);
        ::FrameRect(hdcBack, &m_previewViewport, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
    }

    // 6. Blit to screen
    ::BitBlt(hdcPaint, 0, 0, m_vW, m_vH, hdcBack, 0, 0, SRCCOPY);

    ::EndPaint(hwnd, &ps);
}

} // namespace nskry
