#include "in_place_overlay.h"
#include "nskry_adjacent_preview.h"
#include "nskry_ui_preferences.h"
#include <windowsx.h>

namespace nskry::translate {
namespace {
constexpr wchar_t ClassName[] = L"NskryInPlaceTranslationV1";
constexpr int EscapeHotkey = 1;
}

InPlaceOverlay *InPlaceOverlay::s_passive{};

bool InPlaceOverlay::Show(HINSTANCE module, RECT region, HWND returnFocus, TranslationBitmap image) {
    const int width = region.right - region.left, height = region.bottom - region.top;
    BITMAP bitmap{};
    if (!image || !::GetObjectW(image.get(), sizeof(bitmap), &bitmap) ||
        bitmap.bmWidth != width || bitmap.bmHeight != height)
        return false;
    return ShowViewport(module, region, returnFocus, std::move(image), {bitmap.bmWidth, bitmap.bmHeight});
}

bool InPlaceOverlay::ShowAdjacent(HINSTANCE module, RECT region, HWND returnFocus, TranslationBitmap image, UINT dpi) {
    BITMAP bitmap{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!image || !::GetObjectW(image.get(), sizeof(bitmap), &bitmap) ||
        !::GetMonitorInfoW(::MonitorFromRect(&region, MONITOR_DEFAULTTONEAREST), &monitor)) return false;
    const SIZE size{bitmap.bmWidth, bitmap.bmHeight};
    const auto viewport = PlaceAdjacentPreview(monitor.rcWork, region, size, ::MulDiv(8, dpi, 96), ::MulDiv(64, dpi, 96));
    if (::IsRectEmpty(&viewport)) return false;
    m_dpi = dpi;
    return ShowViewport(module, viewport, returnFocus, std::move(image), size);
}

bool InPlaceOverlay::ShowViewport(HINSTANCE module, RECT region, HWND returnFocus, TranslationBitmap image, SIZE size) {
    Close();
    WNDCLASSW windowClass{};
    windowClass.hInstance = module;
    windowClass.lpszClassName = ClassName;
    windowClass.lpfnWndProc = Procedure;
    windowClass.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
    if (!::RegisterClassW(&windowClass) && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        return false;

    m_image = std::move(image);
    m_imageSize = size;
    m_imageOffset = {};
    m_returnFocus = returnFocus;
    m_window = ::CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, ClassName,
        plugin_ui::Text(L"In-place translation — Esc to close", L"原位翻译 — 按 Esc 关闭"), WS_POPUP,
        region.left, region.top, region.right - region.left, region.bottom - region.top,
        nullptr, nullptr, module, this);
    if (!m_window) {
        m_image.reset();
        m_returnFocus = nullptr;
        return false;
    }
    ::SetWindowDisplayAffinity(m_window, WDA_EXCLUDEFROMCAPTURE);
    // Leave focus and text input with the original app. Esc is registered
    // only while this result is visible, and an app switch releases it.
    m_foreground = ::GetForegroundWindow();
    if (m_foreground && ::RegisterHotKey(m_window, EscapeHotkey, MOD_NOREPEAT, VK_ESCAPE)) {
        m_foregroundHook = ::SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
            nullptr, ForegroundChanged, 0, 0, WINEVENT_OUTOFCONTEXT);
        if (m_foregroundHook) s_passive = this;
        else ::UnregisterHotKey(m_window, EscapeHotkey);
    }
    ::ShowWindow(m_window, SW_SHOWNOACTIVATE);
    if (!m_foregroundHook && !::SetForegroundWindow(m_window) && ::GetForegroundWindow() != m_window) {
        Close();
        return false;
    }
    ::UpdateWindow(m_window);
    return true;
}

void CALLBACK InPlaceOverlay::ForegroundChanged(HWINEVENTHOOK hook, DWORD, HWND, LONG, LONG, DWORD, DWORD) {
    if (s_passive && hook == s_passive->m_foregroundHook &&
        ::GetForegroundWindow() != s_passive->m_foreground)
        s_passive->Close();
}

void InPlaceOverlay::Close() {
    if (m_window) ::DestroyWindow(m_window);
}

void InPlaceOverlay::Unregister(HINSTANCE module) {
    Close();
    ::UnregisterClassW(ClassName, module);
}

void InPlaceOverlay::Paint(HDC dc) const {
    RECT bounds{};
    ::GetClientRect(m_window, &bounds);
    const auto memory = ::CreateCompatibleDC(dc);
    if (!memory) return;
    const auto old = ::SelectObject(memory, m_image.get());
    if (old && old != HGDI_ERROR) {
        ::BitBlt(dc, 0, 0, bounds.right, bounds.bottom, memory, m_imageOffset.x, m_imageOffset.y, SRCCOPY);
        ::SelectObject(memory, old);
    }
    ::DeleteDC(memory);
}

LRESULT CALLBACK InPlaceOverlay::Procedure(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE)
        ::SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(
            reinterpret_cast<const CREATESTRUCTW *>(lp)->lpCreateParams));
    const auto self = reinterpret_cast<InPlaceOverlay *>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!self) return ::DefWindowProcW(window, message, wp, lp);

    switch (message) {
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        self->Paint(::BeginPaint(window, &paint));
        ::EndPaint(window, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        self->Paint(reinterpret_cast<HDC>(wp));
        return 0;
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_MOUSEWHEEL:
    case WM_MOUSEHWHEEL: {
        RECT client{};
        ::GetClientRect(window, &client);
        const bool horizontal = message == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(wp) & MK_SHIFT);
        auto& offset = horizontal ? self->m_imageOffset.x : self->m_imageOffset.y;
        const LONG extent = horizontal ? self->m_imageSize.cx - client.right : self->m_imageSize.cy - client.bottom;
        const int delta = GET_WHEEL_DELTA_WPARAM(wp) * ::MulDiv(64, self->m_dpi, 96) / WHEEL_DELTA;
        offset = std::clamp(offset + (message == WM_MOUSEHWHEEL ? delta : -delta), 0L, (std::max)(0L, extent));
        ::InvalidateRect(window, nullptr, FALSE);
        return 0;
    }
    case WM_HOTKEY:
        if (wp == EscapeHotkey && self->m_foregroundHook)
            ::SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) ::SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_LBUTTONUP:
    case WM_RBUTTONUP:
        ::SendMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_ACTIVATE:
        if (LOWORD(wp) == WA_INACTIVE)
            ::PostMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_DISPLAYCHANGE:
        ::PostMessageW(window, WM_CLOSE, 0, 0);
        return 0;
    case WM_DPICHANGED:
        // The bitmap and region already use physical screen pixels.
        return 0;
    case WM_CLOSE: {
        const auto previous = self->m_returnFocus;
        const bool restore = ::GetForegroundWindow() == window;
        self->Close();
        if (restore && ::IsWindow(previous) && !::IsIconic(previous))
            ::SetForegroundWindow(previous);
        return 0;
    }
    case WM_NCDESTROY:
        if (self->m_foregroundHook) {
            s_passive = nullptr;
            ::UnhookWinEvent(self->m_foregroundHook);
            ::UnregisterHotKey(window, EscapeHotkey);
            self->m_foregroundHook = nullptr;
        }
        self->m_window = nullptr;
        self->m_returnFocus = nullptr;
        self->m_foreground = nullptr;
        self->m_image.reset();
        ::SetWindowLongPtrW(window, GWLP_USERDATA, 0);
        break;
    }
    return ::DefWindowProcW(window, message, wp, lp);
}
} // namespace nskry::translate
