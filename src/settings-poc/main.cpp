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
#include "settings_connection.h"
#include "settings_pages.h"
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
using Request = SettingsRequest;

constexpr std::array<const wchar_t*, PageCount> English{L"General", L"Appearance", L"Input appearance", L"Hotkeys", L"Plugins", L"About"};
constexpr std::array<const wchar_t*, PageCount> Chinese{L"常规", L"外观", L"输入外观", L"快捷键", L"插件", L"关于"};
constexpr std::array<const wchar_t*, PageCount> PageIds{L"General", L"Appearance", L"Interaction", L"Hotkeys", L"Plugins", L"About"};

std::wstring String(const Value& object, const wchar_t* key) {
    std::wstring value;
    object.GetString(key, value);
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
        auto pipe = PipeArgument();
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
                else if (self->m_dialogOpen || (self->m_pages && !self->m_pages->Draft().empty())) {
                    args.Cancel(true);
                    self->ConfirmClose();
                }
            }
        });
        m_window.Activated([weak = get_weak()](const auto&, const WindowActivatedEventArgs& args) {
            if (const auto self = weak.get(); self && self->m_recording &&
                args.WindowActivationState() == WindowActivationState::Deactivated)
                self->m_recording->Stop();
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
        const auto weak = get_weak();
        m_recording = std::make_shared<HotkeyRecording>(
            [weak] {
                if (const auto self = weak.get()) return self->Run(Request::BeginHotkeyCapture);
                return false;
            },
            [weak] {
                if (const auto self = weak.get()) self->Run(Request::EndHotkeyCapture);
            },
            [weak](const wchar_t* status) {
                if (const auto self = weak.get()) self->m_status.Text(status);
            });
        m_pages.emplace(m_recording,
            [weak](std::wstring id) {
                if (const auto self = weak.get(); self && !self->Busy() && !self->m_recording->Active()) {
                    self->m_jumpTo = std::move(id);
                    self->Navigate(Hotkeys);
                    self->FocusShortcut();
                }
            },
            [weak](std::wstring id) {
                if (const auto self = weak.get(); self && !self->Busy()) self->OpenPluginManager(std::move(id));
            });
        m_connection.Connect(std::move(pipe), [weak](Value response) {
            if (const auto self = weak.get(); self && !self->m_closing) self->Open(std::move(response));
        });
    }

private:
    bool Busy() const { return m_connection.Busy(); }

    const wchar_t* Tr(const wchar_t* english, const wchar_t* chinese) const {
        return m_chinese ? chinese : english;
    }
    Form Fields(const StackPanel& panel = nullptr) const { return {panel, *m_theme, m_chinese}; }

    void Open(Value response) {
        try {
            const auto* result = response.Find(L"result");
            if (!result || !result->IsObject()) { Exit(); return; }
            m_settings = *result;
            SetLanguage();
            for (size_t page = 0; page < PageCount; ++page) {
                Button item;
                item.HorizontalAlignment(HorizontalAlignment::Stretch);
                item.HorizontalContentAlignment(HorizontalAlignment::Left);
                item.CornerRadius(CornerRadius{7, 7, 7, 7});
                Automation::AutomationProperties::SetAutomationId(item, L"Nav" + hstring(PageIds[page]));
                item.Click([weak = get_weak(), page](const auto&, const auto&) {
                    if (const auto self = weak.get()) self->Navigate(static_cast<SettingsPage>(page));
                });
                m_navigation.Children().Append(item);
            }
            Render();
            m_window.Activate();
            Run(Request::Ready);
        } catch (...) {
            Exit();
        }
    }

    void SetLanguage() {
        const auto language = String(m_settings, L"language");
        m_chinese = language == L"zh-CN" || (language != L"en" &&
            PRIMARYLANGID(::GetUserDefaultUILanguage()) == LANG_CHINESE);
    }

    void LoadPage() {
        if (Busy()) return;
        if ((m_page == Hotkeys || m_page == General) && !m_pages->HasHotkeys()) Run(Request::GetHotkeys);
        if (m_page == Plugins && !m_pages->HasPlugins()) Run(Request::ListInstalledPlugins);
    }

    void Navigate(SettingsPage page) {
        if (Busy() || m_recording->Active() || m_page == page) return;
        m_page = page;
        m_status.Text(L"");
        Render();
        LoadPage();
    }

    bool Run(Request request, Value payload = {}) {
        if (Busy() || m_closing) return false;
        m_applying = request == Request::ApplySettings;
        if (m_applying && m_scroll) m_scroll.IsEnabled(false);
        if (m_apply) m_apply.IsEnabled(false);
        if (m_applying || request == Request::ListInstalledPlugins || request == Request::OpenPluginManager)
            m_status.Text(Tr(L"Working…", L"处理中…"));
        m_connection.Send(request, std::move(payload), [weak = get_weak(), request](Value response) {
            if (const auto self = weak.get(); self && !self->m_closing)
                self->Complete(request, response);
        });
        return true;
    }

    void Complete(Request request, const Value& response) {
        m_applying = false;
        try {
            if (m_scroll) m_scroll.IsEnabled(true);
            if (const auto* result = response.Find(L"result")) OnResult(request, *result);
            else OnError(request, response.Find(L"error"));
            if (m_apply && !Busy()) m_apply.IsEnabled(!m_recording->Active());
        } catch (...) {
            Close();
        }
    }

    void OnResult(Request request, const Value& result) {
        if (request == Request::Ready) {
            m_window.Title(L"Nskry Settings (Preview)");
            LoadPage();
        } else if (request == Request::GetHotkeys) {
            m_pages->SetHotkeys(result, Fields());
            if (m_page == Hotkeys) {
                Render();
                FocusShortcut();
            }
        } else if (request == Request::ListInstalledPlugins) {
            m_pages->SetPlugins(result);
            m_status.Text(L"");
            Render();
        } else if (request == Request::ApplySettings || request == Request::GetSettings) {
            if (std::exchange(m_closeAfterApply, false)) { Close(); return; }
            const auto* settings = request == Request::GetSettings ? &result : result.Find(L"settings");
            if (!settings) return;
            m_settings = *settings;
            SetLanguage();
            m_pages->Reset();
            m_reloadAvailable = false;
            const auto warning = String(result, L"warning");
            m_status.Text(request == Request::GetSettings ? L"" :
                warning.empty() ? Tr(L"Settings applied.", L"设置已应用。") : warning.c_str());
            Render();
            LoadPage();
        } else if (request == Request::BeginHotkeyCapture) {
            m_recording->BeginCompleted(true);
        } else if (request == Request::OpenPluginManager) {
            Close();
        }
    }

    void OnError(Request request, const Value* error) {
        m_closeAfterApply = false;
        if (request == Request::BeginHotkeyCapture) m_recording->BeginCompleted(false);
        if (error && String(*error, L"code") == L"conflict") {
            m_status.Text(Tr(L"Settings changed in Nskry. Reload before applying.", L"Nskry 中的设置已变化，请重新读取后再应用。"));
            m_reloadAvailable = true;
            Render();
        } else {
            const auto message = error ? String(*error, L"message") : L"";
            m_status.Text(message.empty() ? Tr(L"Unable to complete the request.", L"无法完成此操作。") : message.c_str());
        }
    }

    void FocusShortcut() {
        if (m_pages->FocusShortcut(m_jumpTo)) m_jumpTo.clear();
    }

    void Apply() {
        if (Busy() || m_recording->Active()) return;
        auto fields = m_pages->Draft();
        if (fields.empty()) {
            m_status.Text(Tr(L"No changes to apply.", L"没有待应用的更改。"));
            return;
        }
        fields.emplace(L"revision", Value(String(m_settings, L"revision")));
        Run(Request::ApplySettings, Value(std::move(fields)));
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
        if (result == ContentDialogResult::Primary && !Busy() && !m_recording->Active()) {
            m_closeAfterApply = true;
            Apply();
        } else if (result == ContentDialogResult::Secondary) Close();
    }

    fire_and_forget ConfirmReload() {
        if (Busy() || m_dialogOpen) co_return;
        m_dialogOpen = true;
        auto lifetime = get_strong();
        auto dialog = Dialog(Tr(L"Reload settings?", L"重新读取设置？"),
            Tr(L"Reloading discards your unapplied changes.", L"重新读取会放弃尚未应用的更改。"));
        dialog.PrimaryButtonText(Tr(L"Reload", L"重新读取"));
        const auto result = co_await dialog.ShowAsync();
        m_dialogOpen = false;
        if (result == ContentDialogResult::Primary) Run(Request::GetSettings);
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

        const auto body = m_pages->Body(m_page, Fields(), m_settings, m_hwnd);
        if (m_scroll) m_scroll.Content(nullptr);
        m_scroll = ScrollViewer();
        m_scroll.HorizontalScrollMode(ScrollMode::Disabled);
        m_scroll.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);
        m_scroll.Content(body);
        Grid::SetRow(m_scroll, 2);
        m_content.Children().Append(m_scroll);

        const auto apply = Tr(L"Apply", L"应用");
        m_apply = Fields().Button(apply, L"ApplySettings");
        auto label = Label(apply);
        label.Foreground(m_theme->onAccent);
        m_apply.Content(label);
        m_theme->ApplyButton(m_apply);
        m_apply.IsEnabled(!Busy() && !m_recording->Active());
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

    fire_and_forget OpenPluginManager(std::wstring id) {
        if (m_dialogOpen) co_return;
        auto lifetime = get_strong();
        if (!m_pages->Draft().empty()) {
            m_dialogOpen = true;
            auto dialog = Dialog(Tr(L"Unsaved settings", L"有未保存的设置"),
                Tr(L"Apply your changes first, or discard them to continue to plugin management.",
                   L"请先应用更改，或放弃更改后继续打开插件管理。"));
            dialog.PrimaryButtonText(Tr(L"Discard and continue", L"放弃更改并继续"));
            const auto result = co_await dialog.ShowAsync();
            m_dialogOpen = false;
            if (result != ContentDialogResult::Primary) co_return;
        }
        Run(Request::OpenPluginManager, Value(Value::Object{{L"pluginId", Value(std::move(id))}}));
    }

    XamlTypeInfo::XamlControlsXamlMetaDataProvider m_xamlTypes;
    Window m_window{nullptr};
    HWND m_hwnd{};
    Grid m_shell{nullptr};
    StackPanel m_navigation{nullptr};
    StackPanel m_footer{nullptr};
    Grid m_content{nullptr};
    TextBlock m_status{nullptr};
    ScrollViewer m_scroll{nullptr};
    Button m_apply{nullptr};
    std::optional<nskry::settings_poc::SettingsTheme> m_theme;
    UISettings m_systemColors{nullptr};
    UISettings::ColorValuesChanged_revoker m_colorChanged;
    SettingsConnection m_connection;
    std::shared_ptr<HotkeyRecording> m_recording;
    std::optional<SettingsPages> m_pages;
    Value m_settings;
    std::wstring m_jumpTo;
    SettingsPage m_page{General};
    bool m_chinese{}, m_closing{}, m_allowClose{}, m_dialogOpen{};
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
