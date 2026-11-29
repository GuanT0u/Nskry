#pragma once

#include "scroll_orientation.h"
#include <windows.h>

namespace nskry::scroll {
struct ScrollPreferences {
    ScrollAxis axis = ScrollAxis::Vertical;
    bool virtualCursor = false;
};

inline constexpr wchar_t kScrollPreferencesKey[] = L"Software\\Nskry\\Plugins\\nskry-scroll";
inline constexpr wchar_t kScrollPreferencesValue[] = L"CaptureDefaults";

inline ScrollPreferences LoadScrollPreferences() noexcept {
    DWORD stored{}, size = sizeof(stored);
    if (::RegGetValueW(HKEY_CURRENT_USER, kScrollPreferencesKey, kScrollPreferencesValue,
                       RRF_RT_REG_DWORD, nullptr, &stored, &size) != ERROR_SUCCESS || stored > 3)
        return {};
    return {(stored & 1) ? ScrollAxis::Horizontal : ScrollAxis::Vertical, (stored & 2) != 0};
}

inline bool SaveScrollPreferences(ScrollPreferences options) noexcept {
    const DWORD stored = (options.axis == ScrollAxis::Horizontal ? 1u : 0u) | (options.virtualCursor ? 2u : 0u);
    HKEY key{};
    if (::RegCreateKeyExW(HKEY_CURRENT_USER, kScrollPreferencesKey, 0, nullptr, 0,
                          KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS)
        return false;
    const auto result = ::RegSetValueExW(key, kScrollPreferencesValue, 0, REG_DWORD,
                                         reinterpret_cast<const BYTE*>(&stored), sizeof(stored));
    ::RegCloseKey(key);
    return result == ERROR_SUCCESS;
}
} // namespace nskry::scroll
