#pragma once
#include "ui/ui_preferences.h"
#include "nskry_native_controls.h"

namespace nskry::settings_style {
inline void Style(HWND root) {
    const auto theme = DesktopUiPreferences().theme;
    const LPARAM flags = (LPARAM(theme) << 1) | LPARAM(DesktopHighContrast());
    EnumChildWindows(root, [](HWND w, LPARAM flags) -> BOOL {
        wchar_t name[32]{};
        GetClassNameW(w, name, ARRAYSIZE(name));
        const int id = GetDlgCtrlID(w);
        const bool panel = !lstrcmpiW(name, L"ComboBox") ? id == 103 || id == 105 || id == 306
            : (id >= 100 && id < 120) || (id >= 302 && id <= 305);
        const bool scroll = !lstrcmpiW(name, L"NskryInputPage") ||
            !lstrcmpiW(name, L"NskryInteractionPage") || id == 131;
        native_controls::StyleField(w, static_cast<NskryUiTheme>(flags >> 1), flags & 1, panel, scroll);
        return TRUE;
    }, flags);
}
} // namespace nskry::settings_style
