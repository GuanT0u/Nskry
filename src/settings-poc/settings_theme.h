#pragma once

#include "nskry_desktop_style.h"
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Microsoft.UI.h>
#include <winrt/Microsoft.UI.Xaml.Controls.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include <initializer_list>

namespace nskry::settings_poc {
namespace xaml = winrt::Microsoft::UI::Xaml;

// Keep the programmatic preview's surfaces and primary controls aligned with
// the desktop palette. Native templates supply the remaining control states.
class SettingsTheme {
public:
    void Apply(const xaml::Controls::Grid& root, std::wstring_view preference) {
        const auto mode = desktop_style::ResolveTheme(preference);
        const auto colors = desktop_style::Colors(mode);
        Set(window, colors.window);
        Set(surface, colors.panel);
        Set(border, colors.border);
        Set(text, colors.text);
        Set(accent, colors.accent);
        Set(onAccent, colors.onAccent);
        root.RequestedTheme(mode == NSKRY_UI_THEME_DARK ? xaml::ElementTheme::Dark : xaml::ElementTheme::Light);
    }

    void ApplyButton(const xaml::Controls::Button& button) const {
        button.Foreground(onAccent);
        button.Background(accent);
        button.BorderBrush(accent);
        button.CornerRadius(xaml::CornerRadius{7, 7, 7, 7});
        const auto resources = button.Resources();
        Bind(resources, onAccent, {L"ButtonForegroundPointerOver", L"ButtonForegroundPressed"});
        Bind(resources, accent, {L"ButtonBackgroundPointerOver", L"ButtonBackgroundPressed"});
    }

    xaml::Media::SolidColorBrush window, surface, border, text, accent, onAccent;

private:
    static void Set(const xaml::Media::SolidColorBrush& brush, COLORREF color) {
        brush.Color(winrt::Microsoft::UI::ColorHelper::FromArgb(255, GetRValue(color), GetGValue(color), GetBValue(color)));
    }

    static void Bind(const xaml::ResourceDictionary& resources, const xaml::Media::SolidColorBrush& brush,
                     std::initializer_list<const wchar_t*> keys) {
        for (const auto key : keys) resources.Insert(winrt::box_value(winrt::hstring(key)), brush);
    }
};
} // namespace nskry::settings_poc
