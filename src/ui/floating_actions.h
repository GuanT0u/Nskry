#pragma once
#include <algorithm>
#include <windows.h>
#include "ui/editor_icons.h"
#include "ui/floating_image_preview.h"
#include "ui/floating_control_style.h"
#include "ui/ui_preferences.h"

namespace nskry {
enum class FloatingActionLayout { Hidden, Full, Overflow };

inline FloatingActionLayout LayoutFloatingActions(HWND parent, const HWND (&buttons)[4], bool hasImageActions, FloatingPreviewButtons& previews) {
    const UINT dpi = ::GetDpiForWindow(parent);
    const auto dip = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
    const int gap = dip(4), margin = dip(8);
    RECT client{};
    ::GetClientRect(parent, &client);
    const int count = (hasImageActions ? 4 : 3) + static_cast<int>(previews.Count());
    const int size = (std::min)({dip(32), (int(client.right) - 2 * margin - (count - 1) * gap) / count,
                                int(client.bottom) - 2 * margin});
    const int width = count * size + (count - 1) * gap;
    if (size < dip(22)) {
        const int available = (std::min)({dip(32), int(client.right) - 2 * margin, int(client.bottom) - 2 * margin});
        if (available < dip(22) || !buttons[1]) return FloatingActionLayout::Hidden;
        ::SetWindowPos(buttons[1], HWND_TOP, client.right - margin - available, margin,
                       available, available, SWP_NOACTIVATE);
        return FloatingActionLayout::Overflow;
    }
    int x = client.right - margin - width;
    for (size_t index = 0; index < 4; ++index) {
        if (index == 1) previews.Layout(x, margin, size, gap);
        if (index == 1 && !hasImageActions)
            continue;
        if (buttons[index])
            ::SetWindowPos(buttons[index], HWND_TOP, x, margin, size, size, SWP_NOACTIVATE);
        x += size + gap;
    }
    return FloatingActionLayout::Full;
}

inline void ShowFloatingActions(const HWND (&buttons)[4], FloatingPreviewButtons& previews,
                                FloatingActionLayout layout, bool hasActions) {
    previews.Show(layout == FloatingActionLayout::Full);
    for (size_t i = 0; i < std::size(buttons); ++i) {
        if (!buttons[i]) continue;
        const bool visible = layout == FloatingActionLayout::Full ? i != 1 || hasActions :
            layout == FloatingActionLayout::Overflow && i == 1;
        if ((::IsWindowVisible(buttons[i]) != FALSE) != visible)
            ::ShowWindow(buttons[i], visible ? SW_SHOWNOACTIVATE : SW_HIDE);
    }
}

inline bool PaintFloatingAction(const DRAWITEMSTRUCT& item, const HWND (&buttons)[4], const DesktopPalette& palette) {
    const auto match = std::find(std::begin(buttons), std::end(buttons), item.hwndItem);
    if (!item.hwndItem || match == std::end(buttons)) return false;
    constexpr EditorIcon icons[] = {EditorIcon::Edit, EditorIcon::More, EditorIcon::Minimize, EditorIcon::Close};
    const UINT dpi = ::GetDpiForWindow(item.hwndItem);
    const auto ink = PaintFloatingControl(item, palette);
    DrawCenteredEditorIcon(item.hDC, item.rcItem, icons[match - std::begin(buttons)], dpi ? dpi : 96, ink);
    PaintFloatingFocus(item);
    return true;
}

inline bool IsFloatingContextKey(WPARAM key) {
    return key == VK_APPS || (key == VK_F10 && ::GetKeyState(VK_SHIFT) < 0);
}
} // namespace nskry
