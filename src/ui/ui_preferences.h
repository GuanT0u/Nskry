#pragma once
#include "core/settings_manager.h"
#include "nskry_desktop_style.h"

namespace nskry {
inline constexpr UINT WM_NSKRY_SETTINGS_DIRTY = WM_APP + 0x197;
inline constexpr UINT WM_NSKRY_REFRESH_UI = WM_APP + 0x198;
inline bool DesktopHighContrast() { return desktop_style::HighContrast(); }

inline NskryUiPreferencesV1 DesktopUiPreferences() {
    const auto &settings = SettingsManager::Instance();
    const auto &language = settings.Language();
    const auto &theme = settings.Theme();
    const LANGID resolved = language == L"zh-CN" ? MAKELANGID(LANG_CHINESE, SUBLANG_CHINESE_SIMPLIFIED)
                          : language == L"en" ? MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US)
                          : ::GetUserDefaultUILanguage();
    return {sizeof(NskryUiPreferencesV1), resolved, desktop_style::ResolveTheme(theme)};
}

inline bool DesktopUiChinese() {
    const auto &language = SettingsManager::Instance().Language();
    return language == L"zh-CN" ||
           (language != L"en" && PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
}
inline const wchar_t* UiText(const wchar_t* en, const wchar_t* zh) {
    return DesktopUiChinese() ? zh : en;
}
using DesktopPalette = desktop_style::Palette;

inline DesktopPalette GetDesktopPalette() {
    return desktop_style::Colors(DesktopUiPreferences().theme);
}
} // namespace nskry
