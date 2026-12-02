#pragma once

#include "appearance_forms.h"
#include "hotkey_recording.h"
#include <array>

namespace nskry::settings_poc {

enum SettingsPage : size_t { General, Appearance, Interaction, Hotkeys, Plugins, About, PageCount };

class SettingsPages {
public:
    using ShortcutJump = std::function<void(std::wstring)>;
    using ManagePlugin = std::function<void(std::wstring)>;

    SettingsPages(std::shared_ptr<HotkeyRecording> recording, ShortcutJump jump, ManagePlugin manage);
    winrt::Microsoft::UI::Xaml::Controls::StackPanel Body(SettingsPage page, const Form& style,
                                                       const json::Value& settings, HWND owner);
    json::Value::Object Draft() const;
    void Reset();
    bool HasHotkeys() const { return !m_hotkeys.IsNull(); }
    bool HasPlugins() const { return bool(m_plugins); }
    void SetHotkeys(json::Value hotkeys, const Form& style);
    void SetPlugins(const json::Value& plugins);
    bool FocusShortcut(std::wstring_view id) const;

private:
    struct PageView {
        controls::StackPanel body{nullptr};
        ReadFields fields;
        json::Value::Object initial;
    };

    ReadFields AddGeneral(const Form& form, const json::Value& settings);
    void RefreshGeneralLinks(const Form& form);
    ReadFields AddHotkeys(const Form& form);
    void AddPlugins(const Form& form);
    static void AddAbout(const Form& form, const json::Value& settings);

    std::array<PageView, PageCount> m_views;
    json::Value m_hotkeys;
    std::shared_ptr<const json::Value::Array> m_plugins;
    controls::StackPanel m_generalLinks{nullptr};
    std::map<std::wstring, controls::TextBox, std::less<>> m_hotkeyFields;
    std::shared_ptr<HotkeyRecording> m_recording;
    ShortcutJump m_jump;
    ManagePlugin m_manage;
};

} // namespace nskry::settings_poc
