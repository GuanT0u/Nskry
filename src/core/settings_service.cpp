#include "core/settings_service.h"
#include "core/hotkey_manager.h"
#include <utility>

namespace nskry {

std::vector<std::pair<std::wstring, std::wstring>> GlobalShortcutBindings(
    const std::vector<ShortcutDefinition>& catalog, const UserSettings& settings) {
    std::vector<std::pair<std::wstring, std::wstring>> bindings;
    for (const auto& shortcut : catalog) {
        if (shortcut.kind != input::Kind::Global) continue;
        const auto value = settings.shortcuts.find(shortcut.id);
        bindings.emplace_back(shortcut.id, value == settings.shortcuts.end() ? shortcut.defaultShortcut : value->second);
    }
    return bindings;
}

SettingsService::SettingsService(SettingsManager& settings, HotkeyManager& hotkeys, ShortcutCatalog shortcuts,
                                 StartupRegistration setStartup, Committed onCommit)
    : m_settings(settings), m_hotkeys(hotkeys), m_shortcuts(std::move(shortcuts)),
      m_setStartup(std::move(setStartup)), m_onCommit(std::move(onCommit)),
      m_current{settings.GetUserSettings(), 1} {}

SettingsSnapshot SettingsService::Snapshot() {
    auto actual = m_settings.GetUserSettings();
    if (actual != m_current.settings) {
        m_current.settings = std::move(actual);
        ++m_current.revision;
    }
    return m_current;
}

bool SettingsService::Apply(const UserSettings& next, std::wstring& error, std::optional<uint64_t> expectedRevision) {
    error.clear();
    const auto previous = Snapshot();
    if (expectedRevision && *expectedRevision != previous.revision) {
        error = L"Settings changed since this page was opened. Reload and try again.";
        return false;
    }
    const auto catalog = m_shortcuts();
    const auto& language = previous.settings.language;
    const bool chinese = language == L"zh-CN" ||
        (language != L"en" && PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
    if (!ValidateShortcuts(catalog, next.shortcuts, error, chinese) ||
        !m_hotkeys.ApplyBindings(GlobalShortcutBindings(catalog, next), error)) return false;

    const auto restoreBindings = [&] {
        std::wstring rollback;
        if (!m_hotkeys.ApplyBindings(GlobalShortcutBindings(catalog, previous.settings), rollback))
            error += L"\nShortcut rollback failed: " + rollback;
    };
    const bool startupChanged = next.runAtStartup != previous.settings.runAtStartup;
    if (startupChanged && !m_setStartup(next.runAtStartup)) {
        error = L"Unable to update the Windows startup setting.";
        restoreBindings();
        return false;
    }
    m_settings.SetUserSettings(next);
    std::wstring saveError;
    if (!m_settings.Save(&saveError)) {
        m_settings.SetUserSettings(previous.settings);
        error = L"Unable to save settings.json. In-memory settings restored. " + saveError;
        restoreBindings();
        if (startupChanged && !m_setStartup(previous.settings.runAtStartup))
            error += L"\nThe Windows startup setting could not be restored.";
        return false;
    }

    const auto applied = Snapshot();
    if (m_onCommit) m_onCommit(applied.settings, previous.settings, error);
    return true;
}

} // namespace nskry
