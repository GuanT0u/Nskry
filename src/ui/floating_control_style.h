#pragma once
#include <algorithm>
#include <windows.h>
#include "ui/rounded_panel.h"
#include "ui/ui_preferences.h"

namespace nskry {
inline COLORREF PaintFloatingControl(const DRAWITEMSTRUCT& item, const DesktopPalette& palette, bool active = false) {
    const UINT dpi = ::GetDpiForWindow(item.hwndItem);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    POINT pointer{};
    const bool hovered = !disabled && ::GetCursorPos(&pointer) && ::WindowFromPoint(pointer) == item.hwndItem;
    const bool filled = !disabled && (active || (item.itemState & ODS_SELECTED));
    const auto backdrop = filled ? palette.accent : hovered ? palette.hover : palette.panel;
    const auto edge = filled || hovered ? palette.accent : palette.border;
    ::FillRect(item.hDC, &item.rcItem, desktop_style::detail::Brush(item.hDC, palette.window));
    {
        Gdiplus::Graphics surface(item.hDC);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(surface, item.rcItem, ::MulDiv(desktop_style::ControlRadius, dpi ? dpi : 96, 96), backdrop, edge);
    }
    return disabled ? palette.secondary : filled ? palette.onAccent : palette.text;
}

inline void PaintFloatingFocus(const DRAWITEMSTRUCT& item) {
    if (!(item.itemState & ODS_FOCUS) || (item.itemState & ODS_NOFOCUSRECT)) return;
    RECT focus = item.rcItem;
    const UINT dpi = ::GetDpiForWindow(item.hwndItem);
    const int inset = ::MulDiv(3, dpi ? dpi : 96, 96);
    ::InflateRect(&focus, -inset, -inset);
    ::DrawFocusRect(item.hDC, &focus);
}
} // namespace nskry
