#include <windows.h>
#include <shellapi.h>
#include <unknwn.h>
#undef GetCurrentTime
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.ViewManagement.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Dispatching.h>
#include <winrt/Microsoft.UI.Windowing.h>
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Input.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Microsoft.UI.Xaml.Automation.Peers.h>
#include <microsoft.ui.xaml.window.h>
#include "core/settings_client.h"
#include "appearance_forms.h"
#include <array>
#include <memory>
#include <optional>

namespace {
using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Windows::UI::ViewManagement;
using namespace nskry::settings_poc;
using nskry::json::Value;
namespace input = nskry::input;

enum Page : size_t { General, Appearance, Interaction, Hotkeys, Plugins, About, PageCount };
constexpr std::array<const wchar_t*, PageCount> English{L"General", L"Appearance", L"Input appearance", L"Hotkeys", L"Plugins", L"About"};
constexpr std::array<const wchar_t*, PageCount> Chinese{L"常规", L"外观", L"输入外观", L"快捷键", L"插件", L"关于"};
constexpr std::array<const wchar_t*, PageCount> PageIds{L"General", L"Appearance", L"Interaction", L"Hotkeys", L"Plugins", L"About"};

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
        check_hresult(m_window.as<::IWindowNative>()->get_WindowHandle(&m_hwnd));
        m_window.Title(L"Nskry Settings");
        m_window.Closed([weak = get_weak()](const auto&, const auto&) {
            if (const auto self = weak.get()) self->m_closing = true;
        });
        m_window.AppWindow().Closing([weak = get_weak()](const auto&, const auto& args) {
            if (auto self = weak.get(); self && !self->m_allowClose) {
                if (self->m_applying) args.Cancel(true);
                else if (self->m_dialogOpen || !self->Draft().empty()) {
                    args.Cancel(true);
                    self->ConfirmClose();
                }
            }
        });
        m_window.Activated([weak = get_weak()](const auto&, const WindowActivatedEventArgs& args) {
            if (auto self = weak.get(); self && args.WindowActivationState() == WindowActivationState::Deactivated)
                self->StopRecording();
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
        ScrollViewer rail;
        rail.Content(m_navigation);
        m_shell.Children().Append(rail);
        m_shell.Children().Append(m_content);
        m_window.Content(m_shell);
        Start(pipe);
    }

private:
    struct PageView {
        StackPanel body{nullptr};
        ReadFields fields;
        Value::Object initial;
    };

    struct Recording {
        Button button;
        TextBox edit;
        input::Kind kind;
        input::Recorder keys;
        bool ready{};
    };

    const wchar_t* Tr(const wchar_t* english, const wchar_t* chinese) const {
        return m_chinese ? chinese : english;
    }
    Form Fields(const StackPanel& panel = nullptr) const { return {panel, *m_theme, m_chinese}; }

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
                    Automation::AutomationProperties::SetAutomationId(item, L"Nav" + hstring(PageIds[page]));
                    item.Click([weak = self->get_weak(), page](const auto&, const auto&) {
                        const auto app = weak.get();
                        if (app) app->Navigate(static_cast<Page>(page));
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
        m_chinese = language == L"zh-CN" || (language != L"en" &&
            PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
    }

    void LoadPage() {
        if (m_busy) return;
        if ((m_page == Hotkeys || m_page == General) && m_hotkeys.IsNull()) Run(L"GetHotkeys");
        if (m_page == Plugins && m_plugins.IsNull()) Run(L"ListInstalledPlugins");
    }

    void Navigate(Page page) {
        if (m_busy || m_recording || m_page == page) return;
        m_page = page;
        m_status.Text(L"");
        Render();
        LoadPage();
    }

    fire_and_forget Run(std::wstring method, Value payload = {}) {
        if (m_busy) co_return;
        m_busy = true;
        m_applying = method == L"ApplySettings";
        if (m_applying && m_scroll) m_scroll.IsEnabled(false);
        if (m_apply) m_apply.IsEnabled(false);
        if (method == L"ApplySettings" || method == L"ListInstalledPlugins" || method == L"OpenPluginManager")
            m_status.Text(Tr(L"Working…", L"处理中…"));
        const auto lifetime = get_weak();
        const apartment_context ui;
        auto client = m_client;
        co_await resume_background();
        Value response;
        try { response = client->Call(method, std::move(payload)); } catch (...) {}
        try { co_await ui; } catch (...) { co_return; }
        const auto self = lifetime.get();
        if (!self || self->m_closing) co_return;
        self->m_busy = self->m_applying = false;
        if (self->m_scroll) self->m_scroll.IsEnabled(true);
        try {
            if (const auto* result = response.Find(L"result")) self->OnResult(method, *result);
            else self->OnError(method, response.Find(L"error"));
            if (self->m_apply && !self->m_busy) self->m_apply.IsEnabled(!self->m_recording);
        } catch (...) {
            self->Close();
        }
    }

    void OnResult(std::wstring_view method, const Value& result) {
        if (method == L"Ready") {
            m_window.Title(L"Nskry Settings (Preview)");
            LoadPage();
        } else if (method == L"GetHotkeys") {
            m_hotkeys = result;
            RefreshGeneralLinks();
            if (m_page == Hotkeys) {
                m_pages[Hotkeys] = {};
                Render();
                FocusShortcut();
            }
        } else if (method == L"ListInstalledPlugins") {
            m_plugins = result;
            m_status.Text(L"");
            m_pages[Plugins] = {};
            Render();
        } else if (method == L"ApplySettings" || method == L"GetSettings") {
            if (std::exchange(m_closeAfterApply, false)) { Close(); return; }
            const auto* settings = method == L"GetSettings" ? &result : result.Find(L"settings");
            if (!settings) return;
            m_settings = *settings;
            SetLanguage();
            m_pages = {};
            m_hotkeyFields.clear();
            m_generalLinks = nullptr;
            m_hotkeys = {};
            m_plugins = {};
            m_reloadAvailable = false;
            const auto warning = String(result, L"warning");
            m_status.Text(method == L"GetSettings" ? L"" :
                warning.empty() ? Tr(L"Settings applied.", L"设置已应用。") : warning.c_str());
            Render();
            LoadPage();
        } else if (method == L"BeginHotkeyCapture") {
            if (m_recording && m_recording->button.FocusState() != FocusState::Unfocused) {
                m_recording->ready = true;
                m_status.Text(m_recording->kind == input::Kind::Wheel
                    ? Tr(L"Scroll to record. Hold any modifiers you want to include.", L"滚动以录制。需要修饰键时请按住再滚动。")
                    : Tr(L"Press a shortcut, then release all keys.", L"按下组合键，然后松开所有按键。"));
            } else {
                CancelRecording();
                Run(L"EndHotkeyCapture");
            }
        } else if (method == L"OpenPluginManager") {
            Close();
        }
    }

    void OnError(std::wstring_view method, const Value* error) {
        m_closeAfterApply = false;
        if (method == L"BeginHotkeyCapture") CancelRecording();
        if (error && String(*error, L"code") == L"conflict") {
            m_status.Text(Tr(L"Settings changed in Nskry. Reload before applying.", L"Nskry 中的设置已变化，请重新读取后再应用。"));
            m_reloadAvailable = true;
            Render();
        } else {
            const auto message = error ? String(*error, L"message") : L"";
            m_status.Text(message.empty() ? Tr(L"Unable to complete the request.", L"无法完成此操作。") : message.c_str());
        }
    }

    Value::Object Draft() const {
        Value::Object changed;
        for (const auto& page : m_pages) {
            if (!page.fields) continue;
            auto values = page.fields();
            for (auto& [key, value] : values)
                if (value != page.initial.at(key)) changed.emplace(key, std::move(value));
        }
        return changed;
    }

    void Apply() {
        if (m_busy || m_recording) return;
        auto fields = Draft();
        if (fields.empty()) {
            m_status.Text(Tr(L"No changes to apply.", L"没有待应用的更改。"));
            return;
        }
        fields.emplace(L"revision", Value(String(m_settings, L"revision")));
        Run(L"ApplySettings", Value(std::move(fields)));
    }

    void Close() {
        m_allowClose = m_closing = true;
        m_window.Close();
    }

    ContentDialog Dialog(const wchar_t* title, const wchar_t* message) const {
        ContentDialog dialog;
        dialog.XamlRoot(m_shell.XamlRoot());
        dialog.RequestedTheme(m_shell.RequestedTheme());
        dialog.Title(box_value(hstring(title)));
        dialog.Content(Fields().Label(message));
        dialog.CloseButtonText(Tr(L"Keep editing", L"继续编辑"));
        dialog.DefaultButton(ContentDialogButton::Close);
        return dialog;
    }

    fire_and_forget ConfirmClose() {
        if (m_dialogOpen) co_return;
        m_dialogOpen = true;
        auto lifetime = get_strong();
        auto dialog = Dialog(Tr(L"Unsaved settings", L"有未保存的设置"),
            Tr(L"Apply your changes before closing?", L"关闭前要应用更改吗？"));
        dialog.PrimaryButtonText(Tr(L"Apply and close", L"应用并关闭"));
        dialog.SecondaryButtonText(Tr(L"Discard changes", L"放弃更改"));
        const auto result = co_await dialog.ShowAsync();
        m_dialogOpen = false;
        if (result == ContentDialogResult::Primary && !m_busy && !m_recording) {
            m_closeAfterApply = true;
            Apply();
        } else if (result == ContentDialogResult::Secondary) Close();
    }

    fire_and_forget ConfirmReload() {
        if (m_busy || m_dialogOpen) co_return;
        m_dialogOpen = true;
        auto lifetime = get_strong();
        auto dialog = Dialog(Tr(L"Reload settings?", L"重新读取设置？"),
            Tr(L"Reloading discards your unapplied changes.", L"重新读取会放弃尚未应用的更改。"));
        dialog.PrimaryButtonText(Tr(L"Reload", L"重新读取"));
        const auto result = co_await dialog.ShowAsync();
        m_dialogOpen = false;
        if (result == ContentDialogResult::Primary) Run(L"GetSettings");
    }

    void ApplyTheme() {
        m_theme->Apply(m_shell, String(m_settings, L"theme"));
    }

    TextBlock Label(std::wstring_view text) const {
        return Fields().Label(text);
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
        Automation::AutomationProperties::SetAutomationId(title, L"Page" + hstring(PageIds[m_page]));
        title.FontSize(20);
        title.FontWeight(Windows::UI::Text::FontWeight{600});
        title.Margin(Thickness{0, 0, 0, 12});
        m_content.Children().Append(title);
        Grid::SetRow(m_status, 1);
        m_content.Children().Append(m_status);
        Grid::SetRow(m_footer, 3);
        m_content.Children().Append(m_footer);

        auto& page = m_pages[m_page];
        if (!page.body) {
            page.body = StackPanel();
            page.body.Spacing(10);
            page.body.Margin(Thickness{0, 0, 12, 12});
            const auto form = Fields(page.body);
            switch (m_page) {
            case General: page.fields = AddGeneral(form); break;
            case Appearance: page.fields = AddAppearance(form, m_settings); break;
            case Interaction: page.fields = AddInteraction(form, m_settings, m_hwnd); break;
            case Hotkeys: page.fields = AddHotkeys(form); break;
            case Plugins: AddPlugins(form); break;
            case About: AddAbout(form); break;
            default: break;
            }
            if (page.fields) page.initial = page.fields();
        }
        if (m_scroll) m_scroll.Content(nullptr);
        m_scroll = ScrollViewer();
        m_scroll.HorizontalScrollMode(ScrollMode::Disabled);
        m_scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        m_scroll.Content(page.body);
        Grid::SetRow(m_scroll, 2);
        m_content.Children().Append(m_scroll);

        const auto apply = Tr(L"Apply", L"应用");
        m_apply = Fields().Button(apply, L"ApplySettings");
        auto label = Label(apply);
        label.Foreground(m_theme->onAccent);
        m_apply.Content(label);
        m_theme->ApplyButton(m_apply);
        m_apply.IsEnabled(!m_busy && !m_recording);
        m_apply.Click([weak = get_weak()](const auto&, const auto&) {
            if (const auto self = weak.get()) self->Apply();
        });
        m_footer.Children().Append(m_apply);
        if (m_reloadAvailable) {
            auto reload = Fields().Button(Tr(L"Reload settings", L"重新读取设置"));
            reload.Margin(Thickness{8, 0, 0, 0});
            reload.Click([weak = get_weak()](const auto&, const auto&) {
                if (const auto self = weak.get()) self->ConfirmReload();
            });
            m_footer.Children().Append(reload);
        }
    }

    ReadFields AddGeneral(const Form& form) {
        form.Section(Tr(L"Startup and notifications", L"启动与通知"));
        const auto startup = form.Toggle(Tr(L"Launch at sign-in", L"登录时启动"), Boolean(m_settings, L"runAtStartup"), L"runAtStartup");
        const auto notifications = form.Toggle(Tr(L"Show notifications", L"显示通知"), Boolean(m_settings, L"notifications"), L"notifications");
        const auto hint = form.Toggle(Tr(L"Show startup hint", L"显示启动提示"), Boolean(m_settings, L"showStartupHint"), L"showStartupHint");
        const auto autoHide = form.Toggle(Tr(L"Hide picture in picture when its source has focus", L"来源窗口聚焦时隐藏画中画"),
            Boolean(m_settings, L"hideMonitorOnSourceFocus"), L"hideMonitorOnSourceFocus");
        form.Section(Tr(L"Language", L"语言"));
        static constexpr std::array<const wchar_t*, 3> languages{L"system", L"zh-CN", L"en"};
        const auto current = String(m_settings, L"language");
        const auto language = form.Choice(Tr(L"Display language", L"显示语言"), current == languages[1] ? 1 : current == languages[2] ? 2 : 0,
            {Tr(L"System", L"跟随系统"), L"简体中文", L"English"}, L"language");
        m_generalLinks = StackPanel();
        m_generalLinks.Spacing(8);
        form.panel.Children().Append(m_generalLinks);
        RefreshGeneralLinks();
        return [startup, notifications, hint, autoHide, language] {
            return Value::Object{{L"runAtStartup", Value(startup.IsChecked().Value())},
                {L"notifications", Value(notifications.IsChecked().Value())}, {L"showStartupHint", Value(hint.IsChecked().Value())},
                {L"hideMonitorOnSourceFocus", Value(autoHide.IsChecked().Value())},
                {L"language", Value(std::wstring(languages[language.SelectedIndex()]))}};
        };
    }

    std::wstring ShortcutLabel(const Value& row) const {
        const auto localized = String(row, L"labelZh");
        return m_chinese && !localized.empty() ? localized : String(row, L"label");
    }

    void RefreshGeneralLinks() {
        const auto* rows = m_hotkeys.Find(L"rows");
        if (!m_generalLinks || !rows || !rows->AsArray()) return;
        m_generalLinks.Children().Clear();
        const auto form = Fields(m_generalLinks);
        form.Section(Tr(L"Frequently used shortcuts", L"常用快捷键"));
        for (const auto& row : *rows->AsArray()) {
            const auto id = String(row, L"id");
            if (id != L"core.capture" && id != L"core.exit" && !Boolean(row, L"generalJump")) continue;
            const auto value = String(row, L"value");
            const auto text = ShortcutLabel(row) + L"  ·  " + (value.empty() ? Tr(L"Not set", L"未设置") : value);
            auto jump = form.Button(text.c_str(), (L"Jump." + id).c_str());
            jump.Click([weak = get_weak(), id](const auto&, const auto&) {
                if (const auto self = weak.get(); self && !self->m_busy) {
                    self->m_jumpTo = id;
                    self->Navigate(Hotkeys);
                    self->FocusShortcut();
                }
            });
            form.panel.Children().Append(jump);
        }
    }

    void FocusShortcut() {
        const auto field = m_hotkeyFields.find(m_jumpTo);
        if (field == m_hotkeyFields.end()) return;
        m_window.DispatcherQueue().TryEnqueue(Microsoft::UI::Dispatching::DispatcherQueuePriority::Low,
            [edit = field->second] { edit.Focus(FocusState::Programmatic); edit.StartBringIntoView(); });
        m_jumpTo.clear();
    }

    ReadFields AddHotkeys(const Form& form) {
        const auto* rows = m_hotkeys.Find(L"rows");
        if (!rows || !rows->AsArray()) return {};
        form.panel.Background(Media::SolidColorBrush(Microsoft::UI::Colors::Transparent()));
        form.panel.PointerWheelChanged([weak = get_weak()](const auto&, const Input::PointerRoutedEventArgs& args) {
            if (const auto self = weak.get()) self->CaptureWheel(args);
        });
        form.panel.Children().Append(form.Label(Tr(
            L"Type a shortcut or record it. For wheel shortcuts, hold any modifiers and scroll.",
            L"可以直接输入或录制快捷键。录制滚轮快捷键时，按住所需修饰键并滚动。")));
        struct Field { std::wstring id, original; TextBox edit; };
        std::vector<Field> fields;
        m_hotkeyFields.clear();
        for (const auto& row : *rows->AsArray()) {
            const auto id = String(row, L"id");
            const auto plugin = String(row, L"pluginName");
            const auto caption = ShortcutLabel(row);
            const auto title = plugin.empty() ? caption : plugin + L" · " + caption;
            const auto current = String(row, L"value");
            unsigned kind{};
            row.GetUnsigned(L"kind", kind);
            TextBox edit;
            form.Style(edit);
            edit.Header(form.Label(title));
            form.Identify(edit, title.c_str(), id.c_str());
            edit.Text(current);
            edit.PlaceholderText(Tr(L"Not set", L"未设置"));
            edit.MaxLength(64);
            form.panel.Children().Append(edit);
            StackPanel actions;
            actions.Orientation(Orientation::Horizontal);
            actions.Spacing(8);
            const auto record = form.Button(Tr(L"Record", L"录制"), (L"Record." + id).c_str());
            const auto clear = form.Button(Tr(L"Clear", L"清除"), (L"Clear." + id).c_str());
            ConfigureRecording(record, edit, input::Kind(kind));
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

    void ConfigureRecording(const Button& button, const TextBox& edit, input::Kind kind) {
        const auto weak = get_weak();
        button.Click([weak, edit, kind](const auto& sender, const auto&) {
            const auto self = weak.get();
            if (!self || self->m_busy) return;
            if (self->m_recording) { self->StopRecording(); return; }
            auto button = sender.template as<Button>();
            button.Focus(FocusState::Programmatic);
            self->m_recording.emplace(Recording{button, edit, kind});
            self->SetRecordingCaption(button, self->Tr(L"Cancel recording", L"取消录制"));
            self->Run(L"BeginHotkeyCapture");
        });
        button.LostFocus([weak](const auto&, const auto&) {
            if (const auto self = weak.get()) self->StopRecording();
        });
        button.PreviewKeyDown([weak](const auto&, const Input::KeyRoutedEventArgs& args) {
            if (const auto self = weak.get(); self && self->m_recording) {
                args.Handled(true);
                if (self->m_recording->ready) self->m_recording->keys.Down(static_cast<UINT>(args.OriginalKey()));
            }
        });
        button.PreviewKeyUp([weak](const auto&, const Input::KeyRoutedEventArgs& args) {
            if (const auto self = weak.get(); self && self->m_recording) {
                args.Handled(true);
                auto& capture = *self->m_recording;
                if (capture.ready && capture.keys.Up(static_cast<UINT>(args.OriginalKey()))) {
                    if (capture.kind == input::Kind::Wheel) capture.keys.Reset();
                    else self->SaveRecording(capture.keys.Text());
                }
            }
        });
    }

    void CaptureWheel(const Input::PointerRoutedEventArgs& args) {
        if (!m_recording || !m_recording->ready || m_recording->kind != input::Kind::Wheel) return;
        args.Handled(true);
        std::vector<UINT> modifiers;
        const auto state = input::CurrentModifiers();
        for (const auto key : {UINT(VK_CONTROL), UINT(VK_MENU), UINT(VK_SHIFT), UINT(VK_LWIN)})
            if (state & input::Modifier(key)) modifiers.push_back(key);
        SaveRecording(input::Format(modifiers, true));
    }

    void SaveRecording(const std::wstring& text) {
        input::Chord chord;
        if (input::Parse(text, m_recording->kind, chord)) {
            m_recording->edit.Text(text);
            StopRecording();
        } else {
            m_recording->keys.Reset();
            m_status.Text(Tr(L"Invalid shortcut. Try again or cancel recording.", L"快捷键无效，请重试或取消录制。"));
        }
    }

    void SetRecordingCaption(const Button& button, const wchar_t* caption) const {
        button.Content(Fields().Label(caption));
        Automation::AutomationProperties::SetName(button, caption);
    }

    void CancelRecording() {
        if (!m_recording) return;
        auto previous = std::exchange(m_recording, std::nullopt);
        SetRecordingCaption(previous->button, Tr(L"Record", L"录制"));
        m_status.Text(L"");
    }

    void StopRecording() {
        if (!m_recording) return;
        const bool ready = m_recording->ready;
        CancelRecording();
        if (ready && !m_closing) Run(L"EndHotkeyCapture");
    }

    void AddPlugins(const Form& form) {
        const auto* plugins = m_plugins.AsArray();
        if (!plugins) return;
        ListView list;
        list.Foreground(m_theme->text);
        list.SelectionMode(ListViewSelectionMode::Single);
        if (plugins->empty()) {
            auto empty = form.Label(Tr(L"No plugins installed.", L"尚未安装插件。"));
            Automation::AutomationProperties::SetAutomationId(empty, L"PluginListReady");
            form.panel.Children().Append(empty);
        } else {
            form.Section(Tr(L"Installed plugins", L"已安装插件"));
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
            form.Section(Tr(L"Plugin details", L"插件详情"));
            auto status = form.Label(L"");
            auto description = form.Label(L"");
            list.SelectionChanged([weak = get_weak(), status, description](const auto& sender, const auto&) {
                const auto self = weak.get();
                const auto selected = sender.template as<ListView>().SelectedIndex();
                if (!self || selected < 0 || !self->m_plugins.IsArray()) return;
                const auto& plugin = (*self->m_plugins.AsArray())[selected];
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
        const auto manage = form.Button(Tr(L"Open plugin manager…", L"打开插件管理…"), L"OpenPluginManager");
        form.panel.Children().Append(manage);
        manage.Click([weak = get_weak(), list](const auto&, const auto&) {
            if (const auto self = weak.get(); self && !self->m_busy) {
                std::wstring id;
                if (list.SelectedIndex() >= 0) id = String((*self->m_plugins.AsArray())[list.SelectedIndex()], L"id");
                self->OpenPluginManager(std::move(id));
            }
        });
    }

    fire_and_forget OpenPluginManager(std::wstring id) {
        if (m_dialogOpen) co_return;
        auto lifetime = get_strong();
        if (!Draft().empty()) {
            m_dialogOpen = true;
            auto dialog = Dialog(Tr(L"Unsaved settings", L"有未保存的设置"),
                Tr(L"Apply your changes first, or discard them to continue to plugin management.",
                   L"请先应用更改，或放弃更改后继续打开插件管理。"));
            dialog.PrimaryButtonText(Tr(L"Discard and continue", L"放弃更改并继续"));
            const auto result = co_await dialog.ShowAsync();
            m_dialogOpen = false;
            if (result != ContentDialogResult::Primary) co_return;
        }
        Run(L"OpenPluginManager", Value(Value::Object{{L"pluginId", Value(std::move(id))}}));
    }

    void AddAbout(const Form& form) {
        form.Section(L"Nskry");
        form.panel.Children().Append(form.Label(Tr(L"Lightweight Windows capture and picture in picture.",
            L"轻量 Windows 截图与画中画工具。")));
        const auto version = String(m_settings, L"appVersion");
        if (!version.empty())
            form.panel.Children().Append(form.Label(Tr(L"Version ", L"版本 ") + version));
        unsigned api{};
        if (m_settings.GetUnsigned(L"pluginApi", api))
            form.panel.Children().Append(form.Label(Tr(L"Plugin API version ", L"插件 API 版本 ") + std::to_wstring(api)));
    }

    XamlTypeInfo::XamlControlsXamlMetaDataProvider m_xamlTypes;
    Window m_window{nullptr};
    HWND m_hwnd{};
    Grid m_shell{nullptr};
    StackPanel m_navigation{nullptr};
    StackPanel m_footer{nullptr};
    Grid m_content{nullptr};
    TextBlock m_status{nullptr};
    StackPanel m_generalLinks{nullptr};
    ScrollViewer m_scroll{nullptr};
    Button m_apply{nullptr};
    std::optional<nskry::settings_poc::SettingsTheme> m_theme;
    UISettings m_systemColors{nullptr};
    UISettings::ColorValuesChanged_revoker m_colorChanged;
    std::shared_ptr<nskry::SettingsClient> m_client = std::make_shared<nskry::SettingsClient>();
    Value m_settings, m_hotkeys, m_plugins;
    std::array<PageView, PageCount> m_pages;
    std::map<std::wstring, TextBox> m_hotkeyFields;
    std::wstring m_jumpTo;
    std::optional<Recording> m_recording;
    Page m_page{General};
    bool m_chinese{}, m_busy{}, m_closing{}, m_allowClose{}, m_dialogOpen{};
    bool m_applying{}, m_closeAfterApply{}, m_reloadAvailable{};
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
