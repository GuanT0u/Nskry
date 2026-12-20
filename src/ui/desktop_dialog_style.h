#pragma once
#include "nskry_native_controls.h"
#include "ui/ui_preferences.h"

namespace nskry {
inline void StyleDesktopDialog(HWND dialog) {
    const auto theme = DesktopUiPreferences().theme;
    native_controls::StyleWindow(dialog, theme, IDOK);
}

inline INT_PTR PaintDesktopDialog(HWND dialog, UINT message, WPARAM wp) {
    switch (message) {
    case WM_ERASEBKGND: {
        const auto dc = reinterpret_cast<HDC>(wp);
        RECT bounds{};
        ::GetClientRect(dialog, &bounds);
        ::FillRect(dc, &bounds, desktop_style::detail::Brush(dc, GetDesktopPalette().window));
        return TRUE;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
    case WM_CTLCOLORDLG: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto palette = GetDesktopPalette();
        const auto surface = message == WM_CTLCOLOREDIT || message == WM_CTLCOLORLISTBOX
            ? palette.panel : palette.window;
        ::SetTextColor(dc, palette.text);
        ::SetBkColor(dc, surface);
        return reinterpret_cast<INT_PTR>(desktop_style::detail::Brush(dc, surface));
    }
    default: return FALSE;
    }
}
} // namespace nskry
