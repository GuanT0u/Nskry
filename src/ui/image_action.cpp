#include "pch.h"
#include "ui/image_action.h"
#include "ui/toolbar_menu.h"

namespace nskry {
std::optional<size_t> ChooseImageAction(HWND owner, const ImageActions& actions, RECT screenAnchor) {
    if (actions.empty()) return std::nullopt;
    if (actions.size() == 1) return (actions.front().invoke || actions.front().preview) ? std::optional<size_t>{0} : std::nullopt;
    ToolbarMenu menu(::GetDpiForWindow(owner));
    for (size_t i = 0; i < actions.size() && i < 100; ++i)
        if (actions[i].invoke || actions[i].preview) menu.Add(static_cast<UINT>(i + 1), actions[i].label);
    if (::IsRectEmpty(&screenAnchor)) {
        POINT cursor{};
        ::GetCursorPos(&cursor);
        screenAnchor = {cursor.x, cursor.y, cursor.x + 1, cursor.y + 1};
    }
    ::SetForegroundWindow(owner);
    const UINT chosen = menu.ShowAtScreen(owner, screenAnchor);
    return chosen && chosen <= actions.size() ? std::optional<size_t>{chosen - 1} : std::nullopt;
}
} // namespace nskry
