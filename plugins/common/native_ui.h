#pragma once
#include "nskry_native_controls.h"
#include <commctrl.h>

namespace nskry::plugin_ui {
using NativeColors = desktop_style::Palette;
inline NativeColors Colors(NskryUiTheme theme) noexcept { return desktop_style::Colors(theme); }

inline HBRUSH Brush(HDC dc, COLORREF color) noexcept {
    ::SetDCBrushColor(dc, color);
    return static_cast<HBRUSH>(::GetStockObject(DC_BRUSH));
}

inline LRESULT Background(HWND window, WPARAM dc, NskryUiTheme theme) {
    RECT bounds{};
    ::GetClientRect(window, &bounds);
    const auto canvas = reinterpret_cast<HDC>(dc);
    ::FillRect(canvas, &bounds, Brush(canvas, Colors(theme).window));
    return TRUE;
}

inline LRESULT ControlColors(WPARAM dc, NskryUiTheme theme, bool field = false) {
    const auto canvas = reinterpret_cast<HDC>(dc);
    const auto colors = Colors(theme);
    const auto background = field ? colors.panel : colors.window;
    ::SetBkColor(canvas, background);
    ::SetTextColor(canvas, colors.text);
    return reinterpret_cast<LRESULT>(Brush(canvas, background));
}

inline HFONT CreateMessageFont(HWND window) {
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    const UINT dpi = ::GetDpiForWindow(window);
    return ::SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi ? dpi : 96)
        ? ::CreateFontIndirectW(&metrics.lfMessageFont) : nullptr;
}
inline void UseMessageFont(HWND window);

inline LRESULT CALLBACK FontProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
    if (msg == WM_NCDESTROY) {
        ::RemoveWindowSubclass(w, FontProc, id);
        ::DeleteObject(reinterpret_cast<HFONT>(data));
    } else if (msg == WM_DPICHANGED) {
        UseMessageFont(w);
    }
    return ::DefSubclassProc(w, msg, wp, lp);
}

inline void UseMessageFont(HWND window) {
    constexpr UINT_PTR id = 0x199;
    const auto font = CreateMessageFont(window);
    if (!font) return;
    DWORD_PTR previous{};
    ::GetWindowSubclass(window, FontProc, id, &previous);
    if (!::SetWindowSubclass(window, FontProc, id, reinterpret_cast<DWORD_PTR>(font))) {
        ::DeleteObject(font);
        return;
    }
    for (auto w = ::GetWindow(window, GW_CHILD); w; w = ::GetWindow(w, GW_HWNDNEXT))
        ::SendMessageW(w, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    if (previous) ::DeleteObject(reinterpret_cast<HFONT>(previous));
}

inline LRESULT CALLBACK TabRelay(HWND window, UINT message, WPARAM key, LPARAM data,
                                 UINT_PTR id, DWORD_PTR dialog) {
    if (message == WM_KEYDOWN && key == VK_TAB && ::GetKeyState(VK_CONTROL) >= 0) {
        const auto parent = reinterpret_cast<HWND>(dialog);
        const auto focus = ::GetFocus();
        const auto next = ::GetNextDlgTabItem(parent, ::IsChild(parent, focus) ? focus : nullptr,
                                             ::GetKeyState(VK_SHIFT) < 0);
        if (next) {
            ::SetFocus(next);
            return 0;
        }
    }
    if (message == WM_NCDESTROY) ::RemoveWindowSubclass(window, TabRelay, id);
    return ::DefSubclassProc(window, message, key, data);
}

inline void AttachTabNavigation(HWND window) {
    if (!window) return;
    constexpr UINT_PTR id = 0x198;
    const auto dialog = reinterpret_cast<DWORD_PTR>(window);
    ::SetWindowSubclass(window, TabRelay, id, dialog);
    ::EnumChildWindows(window, [](HWND child, LPARAM parent) -> BOOL {
        ::SetWindowSubclass(child, TabRelay, id, static_cast<DWORD_PTR>(parent));
        return TRUE;
    }, dialog);
}
} // namespace nskry::plugin_ui
