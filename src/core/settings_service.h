#pragma once

#include "core/settings_manager.h"
#include <cstdint>
#include <functional>
#include <optional>

namespace nskry {

class HotkeyManager;

std::vector<std::pair<std::wstring, std::wstring>> GlobalShortcutBindings(
    const std::vector<ShortcutDefinition>& catalog, const UserSettings& settings);

struct SettingsSnapshot {
    UserSettings settings;
    uint64_t revision{};
};

/// Owns configuration commits on the Core message thread.
/// Persistence and hotkey registration use the same services as the native UI.
class SettingsService {
public:
    using ShortcutCatalog = std::function<std::vector<ShortcutDefinition>()>;
    using StartupRegistration = std::function<bool(bool)>;
    using Committed = std::function<void(const UserSettings&, const UserSettings&, std::wstring&)>;

    SettingsService(SettingsManager& settings, HotkeyManager& hotkeys, ShortcutCatalog shortcuts,
                    StartupRegistration setStartup, Committed onCommit);

    SettingsSnapshot Snapshot();
    bool Apply(const UserSettings& next, std::wstring& error, std::optional<uint64_t> expectedRevision = std::nullopt);

private:
    SettingsManager& m_settings;
    HotkeyManager& m_hotkeys;
    ShortcutCatalog m_shortcuts;
    StartupRegistration m_setStartup;
    Committed m_onCommit;
    SettingsSnapshot m_current;
};

} // namespace nskry
