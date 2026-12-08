#include <windows.h>
#include <shellapi.h>
#include <unknwn.h>
#undef GetCurrentTime
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Markup.h>
#include <winrt/Microsoft.UI.Xaml.XamlTypeInfo.h>
#include "core/settings_client.h"
#include "settings_theme.h"
#include <array>
#include <memory>
#include <optional>

namespace {
using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;

struct Probe : ApplicationT<Probe, Markup::IXamlMetadataProvider> {
    XamlTypeInfo::XamlControlsXamlMetaDataProvider metadata{nullptr};
    Window window{nullptr};
    std::optional<nskry::settings_poc::SettingsTheme> theme;
    std::shared_ptr<nskry::SettingsClient> connection;
    std::array<StackPanel, 4> pages{nullptr, nullptr, nullptr, nullptr};

    Markup::IXamlType GetXamlType(const hstring& name) const {
        return metadata ? metadata.GetXamlType(name) : nullptr;
    }
    Markup::IXamlType GetXamlType(const Windows::UI::Xaml::Interop::TypeName& name) const {
        return metadata ? metadata.GetXamlType(name) : nullptr;
    }
    com_array<Markup::XmlnsDefinition> GetXmlnsDefinitions() const {
        if (metadata) return metadata.GetXmlnsDefinitions();
        return {};
    }

    fire_and_forget OnLaunched(const LaunchActivatedEventArgs&) {
        wchar_t choice[2]{};
        int count{};
        const auto args = ::CommandLineToArgvW(::GetCommandLineW(), &count);
        std::wstring pipe;
        if (args && count == 3 && std::wstring_view(args[1]) == L"--pipe") pipe = args[2];
        if (args) ::LocalFree(args);
        if (pipe.empty() || ::GetEnvironmentVariableW(L"NSKRY_FRAMEWORK_LAYER", choice, 2) != 1 ||
            choice[0] < L'0' || choice[0] > L'3') { Exit(); co_return; }
        const int layer = choice[0] - L'0';
        const auto lifetime = get_strong();
        const apartment_context ui;
        auto client = std::make_shared<nskry::SettingsClient>();
        connection = client;
        co_await resume_background();
        const bool connected = client->Connect(pipe);
        co_await ui;
        if (!connected) { Exit(); co_return; }
        window = Window();
        window.Title(L"Nscry Settings Framework Probe");
        Grid root;
        if (layer >= 1) {
            metadata = XamlTypeInfo::XamlControlsXamlMetaDataProvider();
            Resources().MergedDictionaries().Append(XamlControlsResources());
            theme.emplace();
            theme->Apply(root, L"light");
            root.Background(theme->window);
        }
        if (layer >= 2) {
            ColumnDefinition rail;
            rail.Width(GridLength{152, GridUnitType::Pixel});
            ColumnDefinition remaining;
            remaining.Width(GridLength{1, GridUnitType::Star});
            root.ColumnDefinitions().Append(rail);
            root.ColumnDefinitions().Append(remaining);
            StackPanel buttons;
            ScrollViewer content;
            Grid::SetColumn(content, 1);
            root.Children().Append(buttons);
            root.Children().Append(content);
            constexpr std::array names{L"General", L"Appearance", L"Hotkeys", L"Plugins"};
            for (size_t i = 0; i < names.size(); ++i) {
                Button button;
                button.Content(box_value(hstring(names[i])));
                if (layer == 3) {
                    pages[i] = StackPanel();
                    TextBlock heading;
                    heading.Text(names[i]);
                    pages[i].Children().Append(heading);
                    CheckBox option;
                    option.Content(box_value(hstring(L"Example setting")));
                    pages[i].Children().Append(option);
                    button.Click([weak = get_weak(), content, i](const auto&, const auto&) {
                        if (auto self = weak.get()) content.Content(self->pages[i]);
                    });
                }
                buttons.Children().Append(button);
            }
            if (layer == 3) content.Content(pages[0]);
        }
        window.Content(root);
        window.Activate();
        co_await resume_background();
        client->Call(L"Ready");
    }
};
}

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    Application::Start([](const auto&) { winrt::make<Probe>(); });
    return 0;
}
