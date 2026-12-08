#include <windows.h>
#undef GetCurrentTime
#include "settings_pages.h"
#include <winrt/Microsoft.UI.Dispatching.h>

namespace nskry::settings_poc {
namespace {
using namespace winrt;
using namespace xaml;
using namespace controls;
using json::Value;

std::wstring String(const Value& object, const wchar_t* key) {
    std::wstring value;
    object.GetString(key, value);
    return value;
}

bool Boolean(const Value& object, const wchar_t* key) {
    bool value{};
    object.GetBool(key, value);
    return value;
}

std::wstring ShortcutLabel(const Value& row, bool chinese) {
    const auto localized = String(row, L"labelZh");
    return chinese && !localized.empty() ? localized : String(row, L"label");
}
} // namespace

SettingsPages::SettingsPages(std::shared_ptr<HotkeyRecording> recording, ShortcutJump jump, ManagePlugin manage)
    : m_recording(std::move(recording)), m_jump(std::move(jump)), m_manage(std::move(manage)) {}

StackPanel SettingsPages::Body(SettingsPage page, const Form& style, const Value& settings, HWND owner) {
    auto& view = m_views[page];
    if (view.body) return view.body;
    view.body = StackPanel();
    view.body.Spacing(10);
    view.body.Margin(Thickness{0, 0, 12, 12});
    const Form form{view.body, style.theme, style.chinese};
    switch (page) {
    case General: view.fields = AddGeneral(form, settings); break;
    case Appearance: view.fields = AddAppearance(form, settings); break;
    case Interaction: view.fields = AddInteraction(form, settings, owner); break;
    case Hotkeys: view.fields = AddHotkeys(form); break;
    case Plugins: AddPlugins(form); break;
    case About: AddAbout(form, settings); break;
    default: break;
    }
    if (view.fields) view.initial = view.fields();
    return view.body;
}

void SettingsPages::Reset() {
    m_views = {};
    m_hotkeys = {};
    m_plugins.reset();
    m_hotkeyFields.clear();
    m_generalLinks = nullptr;
}

void SettingsPages::SetHotkeys(Value hotkeys, const Form& style) {
    m_hotkeys = std::move(hotkeys);
    m_hotkeyFields.clear();
    m_views[Hotkeys] = {};
    RefreshGeneralLinks(style);
}

void SettingsPages::SetPlugins(const Value& plugins) {
    if (const auto* rows = plugins.AsArray()) m_plugins = std::make_shared<const Value::Array>(*rows);
    else m_plugins.reset();
    m_views[Plugins] = {};
}

bool SettingsPages::FocusShortcut(std::wstring_view id) const {
    const auto field = m_hotkeyFields.find(id);
    if (field == m_hotkeyFields.end()) return false;
    return field->second.DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low,
        [edit = field->second] { edit.Focus(FocusState::Programmatic); edit.StartBringIntoView(); });
}

Value::Object SettingsPages::Draft() const {
    Value::Object changed;
    for (const auto& page : m_views) {
        if (!page.fields) continue;
        auto values = page.fields();
        for (auto& [key, value] : values)
            if (value != page.initial.at(key)) changed.emplace(key, std::move(value));
    }
    return changed;
}

ReadFields SettingsPages::AddGeneral(const Form& form, const Value& settings) {
    form.Section(form.Tr(L"Startup and notifications", L"启动与通知"));
    const auto startup = form.Toggle(form.Tr(L"Launch at sign-in", L"登录时启动"), Boolean(settings, L"runAtStartup"), L"runAtStartup");
    const auto notifications = form.Toggle(form.Tr(L"Show notifications", L"显示通知"), Boolean(settings, L"notifications"), L"notifications");
    const auto hint = form.Toggle(form.Tr(L"Show startup hint", L"显示启动提示"), Boolean(settings, L"showStartupHint"), L"showStartupHint");
    const auto autoHide = form.Toggle(form.Tr(L"Hide picture in picture when its source has focus", L"来源窗口聚焦时隐藏画中画"),
        Boolean(settings, L"hideMonitorOnSourceFocus"), L"hideMonitorOnSourceFocus");
    form.Section(form.Tr(L"Language", L"语言"));
    static constexpr std::array<const wchar_t*, 3> languages{L"system", L"zh-CN", L"en"};
    const auto current = String(settings, L"language");
    const auto language = form.Choice(form.Tr(L"Display language", L"显示语言"), current == languages[1] ? 1 : current == languages[2] ? 2 : 0,
        {form.Tr(L"System", L"跟随系统"), L"简体中文", L"English"}, L"language");
    m_generalLinks = StackPanel();
    m_generalLinks.Spacing(8);
    form.panel.Children().Append(m_generalLinks);
    RefreshGeneralLinks(form);
    return [startup, notifications, hint, autoHide, language] {
        return Value::Object{{L"runAtStartup", Value(startup.IsChecked().Value())},
            {L"notifications", Value(notifications.IsChecked().Value())}, {L"showStartupHint", Value(hint.IsChecked().Value())},
            {L"hideMonitorOnSourceFocus", Value(autoHide.IsChecked().Value())},
            {L"language", Value(std::wstring(languages[language.SelectedIndex()]))}};
    };
}

void SettingsPages::RefreshGeneralLinks(const Form& style) {
    const auto* rows = m_hotkeys.Find(L"rows");
    if (!m_generalLinks || !rows || !rows->AsArray()) return;
    m_generalLinks.Children().Clear();
    const Form form{m_generalLinks, style.theme, style.chinese};
    form.Section(form.Tr(L"Frequently used shortcuts", L"常用快捷键"));
    for (const auto& row : *rows->AsArray()) {
        const auto id = String(row, L"id");
        if (id != L"core.capture" && id != L"core.exit" && !Boolean(row, L"generalJump")) continue;
        const auto value = String(row, L"value");
        const auto text = ShortcutLabel(row, form.chinese) + L"  ·  " + (value.empty() ? form.Tr(L"Not set", L"未设置") : value);
        auto jump = form.Button(text.c_str(), (L"Jump." + id).c_str());
        jump.Click([jump = m_jump, id](const auto&, const auto&) { jump(id); });
        form.panel.Children().Append(jump);
    }
}

ReadFields SettingsPages::AddHotkeys(const Form& form) {
    const auto* rows = m_hotkeys.Find(L"rows");
    if (!rows || !rows->AsArray()) return {};
    form.panel.Background(Media::SolidColorBrush(Microsoft::UI::Colors::Transparent()));
    m_recording->BindWheel(form.panel);
    form.panel.Children().Append(form.Label(form.Tr(
        L"Type a shortcut or record it. For wheel shortcuts, hold any modifiers and scroll.",
        L"可以直接输入或录制快捷键。录制滚轮快捷键时，按住所需修饰键并滚动。")));
    struct Field { std::wstring id, original; TextBox edit; };
    std::vector<Field> fields;
    m_hotkeyFields.clear();
    for (const auto& row : *rows->AsArray()) {
        const auto id = String(row, L"id");
        const auto plugin = String(row, L"pluginName");
        const auto caption = ShortcutLabel(row, form.chinese);
        const auto title = plugin.empty() ? caption : plugin + L" · " + caption;
        const auto current = String(row, L"value");
        unsigned kind{};
        row.GetUnsigned(L"kind", kind);
        TextBox edit;
        form.Style(edit);
        edit.Header(form.Label(title));
        form.Identify(edit, title.c_str(), id.c_str());
        edit.Text(current);
        edit.PlaceholderText(form.Tr(L"Not set", L"未设置"));
        edit.MaxLength(64);
        form.panel.Children().Append(edit);
        StackPanel actions;
        actions.Orientation(Orientation::Horizontal);
        actions.Spacing(8);
        const auto record = form.Button(form.Tr(L"Record", L"录制"), (L"Record." + id).c_str());
        const auto clear = form.Button(form.Tr(L"Clear", L"清除"), (L"Clear." + id).c_str());
        m_recording->Bind(record, edit, input::Kind(kind), form.chinese);
        clear.Click([edit](const auto&, const auto&) { edit.Text(L""); });
        actions.Children().Append(record);
        actions.Children().Append(clear);
        form.panel.Children().Append(actions);
        m_hotkeyFields.emplace(id, edit);
        fields.push_back({id, current, edit});
    }
    return [fields = std::move(fields)] {
        Value::Object shortcuts;
        for (const auto& field : fields) {
            const std::wstring value(field.edit.Text());
            if (value != field.original) shortcuts.emplace(field.id, Value(value));
        }
        return Value::Object{{L"shortcuts", Value(std::move(shortcuts))}};
    };
}

void SettingsPages::AddPlugins(const Form& form) {
    const auto plugins = m_plugins;
    if (!plugins) return;
    ListView list;
    list.Foreground(form.theme.text);
    list.SelectionMode(ListViewSelectionMode::Single);
    if (plugins->empty()) {
        auto empty = form.Label(form.Tr(L"No plugins installed.", L"尚未安装插件。"));
        Automation::AutomationProperties::SetAutomationId(empty, L"PluginListReady");
        form.panel.Children().Append(empty);
    } else {
        form.Section(form.Tr(L"Installed plugins", L"已安装插件"));
        Automation::AutomationProperties::SetAutomationId(list, L"PluginListReady");
        list.MaxHeight(240);
        for (const auto& plugin : *plugins) {
            ListViewItem item;
            const auto name = String(plugin, L"name");
            item.Content(form.Label(name + L"  " + String(plugin, L"version")));
            Automation::AutomationProperties::SetName(item, hstring(name));
            list.Items().Append(item);
        }
        form.panel.Children().Append(list);
        form.Section(form.Tr(L"Plugin details", L"插件详情"));
        auto status = form.Label(L"");
        auto description = form.Label(L"");
        list.SelectionChanged([plugins, status, description](const auto& sender, const auto&) {
            const auto selected = sender.template as<ListView>().SelectedIndex();
            if (selected < 0) return;
            const auto& plugin = (*plugins)[selected];
            auto text = String(plugin, L"status");
            const auto author = String(plugin, L"author");
            if (!author.empty()) text += L"  ·  " + author;
            status.Text(text);
            description.Text(String(plugin, L"description"));
        });
        form.panel.Children().Append(status);
        form.panel.Children().Append(description);
        list.SelectedIndex(0);
    }
    const auto manage = form.Button(form.Tr(L"Open plugin manager…", L"打开插件管理…"), L"OpenPluginManager");
    form.panel.Children().Append(manage);
    manage.Click([plugins, list, manage = m_manage](const auto&, const auto&) {
        const int selected = list.SelectedIndex();
        manage(selected >= 0 ? String((*plugins)[selected], L"id") : std::wstring{});
    });
}

void SettingsPages::AddAbout(const Form& form, const Value& settings) {
    form.Section(L"Nscry");
    form.panel.Children().Append(form.Label(form.Tr(L"Lightweight Windows capture and picture in picture.",
        L"轻量 Windows 截图与画中画工具。")));
    const auto version = String(settings, L"appVersion");
    if (!version.empty())
        form.panel.Children().Append(form.Label(form.Tr(L"Version ", L"版本 ") + version));
    unsigned api{};
    if (settings.GetUnsigned(L"pluginApi", api))
        form.panel.Children().Append(form.Label(form.Tr(L"Plugin API version ", L"插件 API 版本 ") + std::to_wstring(api)));
}

} // namespace nskry::settings_poc
