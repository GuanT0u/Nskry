#pragma once
#include <algorithm>
#include <windows.h>
#include "ui/editor_icons.h"
#include "ui/ui_preferences.h"

namespace nskry {
inline bool LayoutFloatingActions(HWND parent, const HWND (&buttons)[4], bool hasImageActions) {
    const UINT dpi = ::GetDpiForWindow(parent);
    const auto dip = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
    const int size = dip(32), gap = dip(4), margin = dip(8);
    RECT client{};
    ::GetClientRect(parent, &client);
    const int count = hasImageActions ? 4 : 3;
    const int width = count * size + (count - 1) * gap;
    if (client.right < width + 2 * margin || client.bottom < size + 2 * margin)
        return false;
    int x = client.right - margin - width;
    for (size_t index = 0; index < 4; ++index) {
        if (index == 1 && !hasImageActions)
            continue;
        if (buttons[index])
            ::SetWindowPos(buttons[index], HWND_TOP, x, margin, size, size, SWP_NOACTIVATE);
        x += size + gap;
    }
    return true;
}

inline bool PaintFloatingAction(const DRAWITEMSTRUCT& item, const HWND (&buttons)[4], const DesktopPalette& palette) {
    const auto match = std::find(std::begin(buttons), std::end(buttons), item.hwndItem);
    if (!item.hwndItem || match == std::end(buttons)) return false;
    constexpr EditorIcon icons[] = {EditorIcon::Edit, EditorIcon::More, EditorIcon::Minimize, EditorIcon::Close};
    const UINT dpi = ::GetDpiForWindow(item.hwndItem);
    const bool pressed = item.itemState & ODS_SELECTED;
    const auto fill = pressed ? palette.accent : palette.panel;
    ::SetDCBrushColor(item.hDC, palette.window);
    ::FillRect(item.hDC, &item.rcItem, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
    {
        Gdiplus::Graphics surface(item.hDC);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(surface, item.rcItem, ::MulDiv(desktop_style::ControlRadius, dpi ? dpi : 96, 96),
                          fill, pressed ? palette.accent : palette.border);
    }
    DrawCenteredEditorIcon(item.hDC, item.rcItem, icons[match - std::begin(buttons)], dpi ? dpi : 96,
                           pressed ? palette.onAccent : palette.text);
    if ((item.itemState & ODS_FOCUS) && !(item.itemState & ODS_NOFOCUSRECT)) {
        RECT focus = item.rcItem;
        const int inset = ::MulDiv(3, dpi ? dpi : 96, 96);
        ::InflateRect(&focus, -inset, -inset);
        ::DrawFocusRect(item.hDC, &focus);
    }
    return true;
}

inline bool IsFloatingContextKey(WPARAM key) {
    return key == VK_APPS || (key == VK_F10 && ::GetKeyState(VK_SHIFT) < 0);
}
} // namespace nskry
