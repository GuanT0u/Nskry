#include <windows.h>
#include <shellapi.h>
#include <unknwn.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include "core/settings_client.h"
#include "settings_theme.h"
#include <array>
#include <memory>
#include <optional>

namespace {
using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Windows::UI::ViewManagement;
using nskry::json::Value;

constexpr std::array<const wchar_t*, 4> English{L"General", L"Appearance", L"Hotkeys", L"Plugins"};
constexpr std::array<const wchar_t*, 4> Chinese{L"常规", L"外观", L"快捷键", L"插件"};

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

std::wstring PipeArgument() {
    int count{};
    const auto arguments = ::CommandLineToArgvW(::GetCommandLineW(), &count);
    if (!arguments) return {};
    std::wstring pipe;
    if (count == 3 && std::wstring_view(arguments[1]) == L"--pipe") pipe = arguments[2];
    ::LocalFree(arguments);
    return pipe;
}

struct SettingsApp : ApplicationT<SettingsApp, Markup::IXamlMetadataProvider> {
    Markup::IXamlType GetXamlType(const hstring& type) const { return m_xamlTypes.GetXamlType(type); }
    Markup::IXamlType GetXamlType(const Windows::UI::Xaml::Interop::TypeName& type) const {
        return m_xamlTypes.GetXamlType(type);
    }
    com_array<Markup::XmlnsDefinition> GetXmlnsDefinitions() const { return m_xamlTypes.GetXmlnsDefinitions(); }

    void OnLaunched(const LaunchActivatedEventArgs&) {
        const auto pipe = PipeArgument();
        if (pipe.empty()) { Exit(); return; }
        // Code-only WinUI applications still load XAML for native control
        // templates, including the editable-text context and selection menus.
        Resources().MergedDictionaries().Append(XamlControlsResources());
        m_window = Window();
        m_window.Title(L"Nskry Settings");
        m_window.Closed([weak = get_weak()](const auto&, const auto&) {
            if (const auto self = weak.get()) self->m_closing = true;
        });
        m_shell = Grid();
        m_theme.emplace();
        m_shell.Background(m_theme->window);
        const auto refreshColors = [weak = get_weak(), queue = m_window.DispatcherQueue()](const auto&, const auto&) {
            queue.TryEnqueue([weak] {
                if (const auto self = weak.get(); self && !self->m_closing)
                    self->ApplyTheme();
            });
        };
        m_systemColors = UISettings();
        m_colorChanged = m_systemColors.ColorValuesChanged(auto_revoke, refreshColors);
        m_navigation = StackPanel();
        m_content = Grid();
        m_footer = StackPanel();
        m_footer.Margin(Thickness{0, 12, 0, 0});
        m_status = TextBlock();
        m_status.Foreground(m_theme->text);
        m_navigation.Spacing(4);
        m_navigation.Margin(Thickness{12, 20, 12, 20});
        for (const auto width : {GridLength{152, GridUnitType::Pixel}, GridLength{1, GridUnitType::Star}}) {
            ColumnDefinition column;
            column.Width(width);
            m_shell.ColumnDefinitions().Append(column);
        }
        m_status.TextWrapping(TextWrapping::Wrap);
        Automation::AutomationProperties::SetAutomationId(m_status, L"SettingsStatus");
        Automation::AutomationProperties::SetLiveSetting(m_status, Automation::Peers::AutomationLiveSetting::Polite);
        m_content.Margin(Thickness{24, 20, 24, 20});
        for (const auto unit : {GridUnitType::Auto, GridUnitType::Auto, GridUnitType::Star, GridUnitType::Auto}) {
            RowDefinition row;
            row.Height(GridLength{1, unit});
            m_content.RowDefinitions().Append(row);
        }
        Grid::SetColumn(m_content, 1);
        m_shell.Children().Append(m_navigation);
        m_shell.Children().Append(m_content);
        m_window.Content(m_shell);
        Start(pipe);
    }

private:
    const wchar_t* Tr(const wchar_t* english, const wchar_t* chinese) const {
        return m_chinese ? chinese : english;
    }

    fire_and_forget Start(std::wstring pipe) {
        const auto lifetime = get_weak();
        const apartment_context ui;
        auto client = m_client;
        co_await resume_background();
        Value initial;
        try {
            if (client->Connect(pipe)) initial = client->Call(L"GetSettings");
        } catch (...) {}
        try { co_await ui; } catch (...) { co_return; }
        if (const auto self = lifetime.get()) {
            try {
                const auto* result = initial.Find(L"result");
                if (!result || !result->IsObject()) { self->Exit(); co_return; }
                self->m_settings = *result;
                self->SetLanguage();
                for (size_t page = 0; page < English.size(); ++page) {
                    Button item;
                    item.HorizontalAlignment(HorizontalAlignment::Stretch);
                    item.HorizontalContentAlignment(HorizontalAlignment::Left);
                    item.CornerRadius(CornerRadius{7, 7, 7, 7});
                    Automation::AutomationProperties::SetAutomationId(item, L"Nav" + hstring(English[page]));
                    item.Click([weak = self->get_weak(), page](const auto&, const auto&) {
                        const auto app = weak.get();
                        if (!app || app->m_busy || app->m_page == page) return;
                        app->m_page = page;
                        app->m_status.Text(L"");
                        app->Render();
                        app->LoadPage();
                    });
                    self->m_navigation.Children().Append(item);
                }
                self->Render();
                self->m_window.Activate();
                self->Run(L"Ready");
            } catch (...) {
                self->Exit();
            }
        }
    }

    void SetLanguage() {
        const auto language = String(m_settings, L"language");
        m_chinese = language == L"zh-CN" || (language == L"system" &&
            PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
    }

    void LoadPage() {
        if (m_busy) return;
        if (m_page == 2 && m_hotkeys.IsNull()) Run(L"GetHotkeys");
        if (m_page == 3 && m_plugins.IsNull()) Run(L"ListInstalledPlugins");
    }

    fire_and_forget Run(std::wstring method, Value payload = {}) {
        if (m_busy) co_return;
        m_busy = true;
        if (method != L"Ready") m_status.Text(Tr(L"Working…", L"处理中…"));
        const auto lifetime = get_weak();
        const apartment_context ui;
        auto client = m_client;
        co_await resume_background();
        Value response;
        try { response = client->Call(method, std::move(payload)); } catch (...) {}
        try { co_await ui; } catch (...) { co_return; }
        const auto self = lifetime.get();
        if (!self || self->m_closing) co_return;
        self->m_busy = false;
        if (const auto* result = response.Find(L"result")) {
            if (method == L"Ready") self->m_window.Title(L"Nskry Settings (Preview)");
            if (method == L"GetHotkeys") self->m_hotkeys = *result;
            if (method == L"ListInstalledPlugins") self->m_plugins = *result;
            self->m_status.Text(L"");
            if (method == L"ApplySettings") {
                if (const auto* settings = result->Find(L"settings")) {
                    self->m_settings = *settings;
                    self->SetLanguage();
                    self->m_hotkeys = {};
                }
                const auto warning = String(*result, L"warning");
                self->m_status.Text(warning.empty() ? self->Tr(L"Settings applied.", L"设置已应用。") : warning);
            }
            if (method == L"GetSettings") {
                self->m_settings = *result;
                self->m_hotkeys = {};
            }
            if (method != L"Ready") self->Render();
            self->LoadPage();
        } else if (const auto* error = response.Find(L"error")) {
            self->m_status.Text(String(*error, L"message"));
        } else {
            self->m_status.Text(self->Tr(L"Unable to load settings.", L"无法读取设置。"));
        }
    }

    void Apply(Value::Object fields, std::wstring revision) {
        fields.emplace(L"revision", Value(std::move(revision)));
        Run(L"ApplySettings", Value(std::move(fields)));
    }

    void ApplyTheme() {
        m_theme->Apply(m_shell, String(m_settings, L"theme"));
    }

    TextBlock Label(std::wstring_view text) const {
        TextBlock label;
        label.Text(hstring(text));
        label.Foreground(m_theme->text);
        label.TextWrapping(TextWrapping::Wrap);
        return label;
    }

    void StyleField(const Control& control) const {
        control.Foreground(m_theme->text);
        control.Background(m_theme->surface);
        control.BorderBrush(m_theme->border);
        control.FocusVisualPrimaryBrush(m_theme->accent);
    }

    void Render() {
        ApplyTheme();
        for (uint32_t page = 0; page < m_navigation.Children().Size(); ++page) {
            const auto item = m_navigation.Children().GetAt(page).as<Button>();
            const auto label = m_chinese ? Chinese[page] : English[page];
            const bool selected = page == m_page;
            item.Content(Label(label));
            item.Foreground(m_theme->text);
            item.Background(selected ? m_theme->surface : m_theme->window);
            item.BorderBrush(selected ? m_theme->accent : m_theme->window);
            item.BorderThickness(Thickness{1, 1, 1, 1});
            item.FocusVisualPrimaryBrush(m_theme->accent);
            Automation::AutomationProperties::SetName(item, label);
            Automation::AutomationProperties::SetHelpText(item, selected ? Tr(L"Current page", L"当前页面") : L"");
        }
        m_content.Children().Clear();
        m_footer.Children().Clear();
        auto title = Label(m_chinese ? Chinese[m_page] : English[m_page]);
        Automation::AutomationProperties::SetAutomationId(title, L"Page" + hstring(English[m_page]));
        title.FontSize(20);
        title.Margin(Thickness{0, 0, 0, 12});
        m_content.Children().Append(title);
        Grid::SetRow(m_status, 1);
        m_content.Children().Append(m_status);
        Grid::SetRow(m_footer, 3);
        m_content.Children().Append(m_footer);

        StackPanel body;
        body.Spacing(12);
        if (m_page == 0) RenderGeneral(body);
        if (m_page == 1) RenderAppearance(body);
        if (m_page == 2) RenderHotkeys(body);
        if (m_page == 3) {
            ListView list;
            list.Foreground(m_theme->text);
            if (const auto* plugins = m_plugins.AsArray()) {
                Automation::AutomationProperties::SetAutomationId(list, L"PluginListReady");
                for (const auto& plugin : *plugins)
                    list.Items().Append(box_value(hstring(String(plugin, L"name") + L"  " +
                        String(plugin, L"version") + L"\n" + String(plugin, L"status"))));
                if (plugins->empty()) {
                    auto empty = Label(Tr(L"No plugins installed.", L"尚未安装插件。"));
                    Automation::AutomationProperties::SetAutomationId(empty, L"PluginListReady");
                    Grid::SetRow(empty, 2);
                    m_content.Children().Append(empty);
                    return;
                }
            }
            Grid::SetRow(list, 2);
            m_content.Children().Append(list);
        } else {
            ScrollViewer scroll;
            scroll.Content(body);
            Grid::SetRow(scroll, 2);
            m_content.Children().Append(scroll);
        }
    }

    CheckBox Toggle(StackPanel const& panel, const wchar_t* field, const wchar_t* label) {
        CheckBox control;
        control.Foreground(m_theme->text);
        control.FocusVisualPrimaryBrush(m_theme->accent);
        control.Content(Label(label));
        Automation::AutomationProperties::SetName(control, label);
        Automation::AutomationProperties::SetAutomationId(control, field);
        control.IsChecked(Boolean(m_settings, field));
        panel.Children().Append(control);
        return control;
    }

    ComboBox Choice(StackPanel const& panel, const wchar_t* field, const wchar_t* name,
                    const std::array<const wchar_t*, 3>& values, const std::array<const wchar_t*, 3>& labels) {
        ComboBox control;
        StyleField(control);
        control.Header(Label(name));
        Automation::AutomationProperties::SetName(control, name);
        const auto current = String(m_settings, field);
        int selected = 0;
        for (size_t index = 0; index < values.size(); ++index) {
            ComboBoxItem item;
            item.Foreground(m_theme->text);
            item.Content(box_value(hstring(labels[index])));
            control.Items().Append(item);
            if (current == values[index]) selected = static_cast<int>(index);
        }
        control.SelectedIndex(selected);
        panel.Children().Append(control);
        return control;
    }

    template<class F>
    void ApplyButton(F read, std::wstring revision) {
        Button button;
        const auto text = Tr(L"Apply", L"应用");
        auto label = Label(text);
        label.Foreground(m_theme->onAccent);
        button.Content(label);
        m_theme->ApplyButton(button);
        button.FocusVisualPrimaryBrush(m_theme->accent);
        Automation::AutomationProperties::SetName(button, text);
        Automation::AutomationProperties::SetAutomationId(button, L"ApplySettings");
        button.Click([weak = get_weak(), read = std::move(read), revision = std::move(revision)](const auto&, const auto&) {
            if (const auto self = weak.get()) self->Apply(read(), revision);
        });
        m_footer.Children().Append(button);
    }

    void RenderGeneral(const StackPanel& panel) {
        const auto startup = Toggle(panel, L"runAtStartup", Tr(L"Launch at sign-in", L"登录时启动"));
        const auto notifications = Toggle(panel, L"notifications", Tr(L"Show notifications", L"显示通知"));
        const auto autoHide = Toggle(panel, L"hideMonitorOnSourceFocus", Tr(L"Hide monitor when the source is focused", L"来源窗口聚焦时隐藏监控"));
        static constexpr std::array<const wchar_t*, 3> languages{L"system", L"zh-CN", L"en"};
        const auto language = Choice(panel, L"language", Tr(L"Language", L"语言"), languages,
                                     {Tr(L"System", L"跟随系统"), L"简体中文", L"English"});
        ApplyButton([startup, notifications, autoHide, language] {
            return Value::Object{{L"runAtStartup", Value(startup.IsChecked().Value())},
                {L"notifications", Value(notifications.IsChecked().Value())},
                {L"hideMonitorOnSourceFocus", Value(autoHide.IsChecked().Value())},
                {L"language", Value(std::wstring(languages[language.SelectedIndex()]))}};
        }, String(m_settings, L"revision"));
    }

    void RenderAppearance(const StackPanel& panel) {
        static constexpr std::array<const wchar_t*, 3> themes{L"system", L"light", L"dark"};
        const auto theme = Choice(panel, L"theme", Tr(L"Theme", L"主题"), themes,
                                 {Tr(L"System", L"跟随系统"), Tr(L"Light", L"浅色"), Tr(L"Dark", L"深色")});
        const auto corners = Toggle(panel, L"cornersEnabled", Tr(L"Rounded window corners", L"窗口圆角"));
        const auto shadows = Toggle(panel, L"shadowEnabled", Tr(L"Window shadows", L"窗口阴影"));
        Grid sample;
        sample.HorizontalAlignment(HorizontalAlignment::Left);
        Border shadow;
        shadow.Width(220);
        shadow.Height(88);
        shadow.Margin(Thickness{4, 6, 0, 0});
        shadow.Background(Media::SolidColorBrush(Microsoft::UI::ColorHelper::FromArgb(38, 0, 0, 0)));
        shadow.Visibility(shadows.IsChecked().Value() ? Visibility::Visible : Visibility::Collapsed);
        shadows.Click([shadow](const auto& control, const auto&) {
            shadow.Visibility(control.template as<CheckBox>().IsChecked().Value() ? Visibility::Visible : Visibility::Collapsed);
        });
        sample.Children().Append(shadow);
        Border preview;
        preview.Width(220);
        preview.Height(88);
        preview.HorizontalAlignment(HorizontalAlignment::Left);
        preview.Background(m_theme->accent);
        auto example = Label(Tr(L"Window preview", L"窗口预览"));
        example.HorizontalAlignment(HorizontalAlignment::Center);
        example.VerticalAlignment(VerticalAlignment::Center);
        example.Foreground(m_theme->onAccent);
        preview.Child(example);
        const auto updateCorners = [preview, shadow](const auto& control, const auto&) {
            const double radius = control.template as<CheckBox>().IsChecked().Value() ? 12 : 0;
            preview.CornerRadius(CornerRadius{radius, radius, radius, radius});
            shadow.CornerRadius(preview.CornerRadius());
        };
        updateCorners(corners, nullptr);
        corners.Click(updateCorners);
        sample.Children().Append(preview);
        panel.Children().Append(sample);
        ApplyButton([theme, corners, shadows] {
            return Value::Object{{L"theme", Value(std::wstring(themes[theme.SelectedIndex()]))},
                {L"cornersEnabled", Value(corners.IsChecked().Value())},
                {L"shadowEnabled", Value(shadows.IsChecked().Value())}};
        }, String(m_settings, L"revision"));
    }

    void RenderHotkeys(const StackPanel& panel) {
        const auto* rows = m_hotkeys.Find(L"rows");
        if (!rows || !rows->AsArray()) return;
        struct Field { std::wstring id, value; TextBox edit; };
        std::vector<Field> fields;
        for (const auto& row : *rows->AsArray()) {
            Field field{String(row, L"id"), String(row, L"value"), TextBox()};
            StyleField(field.edit);
            const auto caption = String(row, L"label");
            field.edit.Header(Label(caption));
            Automation::AutomationProperties::SetName(field.edit, hstring(caption));
            field.edit.Text(field.value);
            field.edit.MaxLength(64);
            panel.Children().Append(field.edit);
            fields.push_back(std::move(field));
        }
        ApplyButton([fields = std::move(fields)] {
            Value::Object changed;
            for (const auto& field : fields) {
                const std::wstring value(field.edit.Text());
                if (value != field.value) changed.emplace(field.id, Value(value));
            }
            return Value::Object{{L"shortcuts", Value(std::move(changed))}};
        }, String(m_hotkeys, L"revision"));
    }

    XamlTypeInfo::XamlControlsXamlMetaDataProvider m_xamlTypes;
    Window m_window{nullptr};
    Grid m_shell{nullptr};
    StackPanel m_navigation{nullptr};
    StackPanel m_footer{nullptr};
    Grid m_content{nullptr};
    TextBlock m_status{nullptr};
    std::optional<nskry::settings_poc::SettingsTheme> m_theme;
    UISettings m_systemColors{nullptr};
    UISettings::ColorValuesChanged_revoker m_colorChanged;
    std::shared_ptr<nskry::SettingsClient> m_client = std::make_shared<nskry::SettingsClient>();
    Value m_settings, m_hotkeys, m_plugins;
    size_t m_page{};
    bool m_chinese{}, m_busy{}, m_closing{};
};
} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    try {
        winrt::init_apartment(winrt::apartment_type::single_threaded);
        Application::Start([](const auto&) { winrt::make<SettingsApp>(); });
        return 0;
    } catch (const winrt::hresult_error& error) {
        return error.code().value;
    }
}
