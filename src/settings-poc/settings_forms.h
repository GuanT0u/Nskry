#pragma once

#include "settings_theme.h"
#include <winrt/Microsoft.UI.Xaml.Controls.Primitives.h>
#include <winrt/Microsoft.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Text.h>

namespace nskry::settings_poc {
namespace controls = xaml::Controls;

struct Form {
    controls::StackPanel panel;
    const SettingsTheme& theme;
    bool chinese;

    const wchar_t* Tr(const wchar_t* en, const wchar_t* zh) const { return chinese ? zh : en; }

    controls::TextBlock Label(std::wstring_view text) const {
        controls::TextBlock label;
        label.Text(winrt::hstring(text));
        label.Foreground(theme.text);
        label.TextWrapping(xaml::TextWrapping::Wrap);
        return label;
    }

    void Section(const wchar_t* name) const {
        auto title = Label(name);
        title.FontSize(16);
        title.FontWeight(winrt::Windows::UI::Text::FontWeight{600});
        title.Margin(xaml::Thickness{0, 10, 0, 0});
        panel.Children().Append(title);
    }

    void Style(const controls::Control& control) const {
        control.Foreground(theme.text);
        control.Background(theme.surface);
        control.BorderBrush(theme.border);
        control.FocusVisualPrimaryBrush(theme.accent);
    }

    void Identify(const xaml::FrameworkElement& control, const wchar_t* name, const wchar_t* id) const {
        xaml::Automation::AutomationProperties::SetName(control, name);
        if (*id) xaml::Automation::AutomationProperties::SetAutomationId(control, id);
    }

    controls::Button Button(const wchar_t* name, const wchar_t* id = L"") const {
        controls::Button button;
        Style(button);
        button.Content(Label(name));
        Identify(button, name, id);
        return button;
    }

    controls::CheckBox Toggle(const wchar_t* name, bool checked, const wchar_t* id = L"") const {
        controls::CheckBox control;
        control.Foreground(theme.text);
        control.FocusVisualPrimaryBrush(theme.accent);
        control.Content(Label(name));
        control.IsChecked(checked);
        Identify(control, name, id);
        panel.Children().Append(control);
        return control;
    }

    controls::ComboBox Choice(const wchar_t* name, int selected, std::initializer_list<const wchar_t*> items,
                              const wchar_t* id = L"") const {
        controls::ComboBox control;
        Style(control);
        control.Header(Label(name));
        Identify(control, name, id);
        for (const auto* text : items) {
            controls::ComboBoxItem item;
            item.Foreground(theme.text);
            item.Content(winrt::box_value(winrt::hstring(text)));
            control.Items().Append(item);
        }
        control.SelectedIndex(selected);
        panel.Children().Append(control);
        return control;
    }

    controls::Slider Slider(const wchar_t* name, int low, int high, int value, const wchar_t* id) const {
        controls::Slider control;
        control.Header(Label(name));
        control.Minimum(low);
        control.Maximum(high);
        control.StepFrequency(1);
        control.Value(value);
        control.MaxWidth(360);
        control.HorizontalAlignment(xaml::HorizontalAlignment::Left);
        control.Width(220);
        control.FocusVisualPrimaryBrush(theme.accent);
        Identify(control, name, id);
        panel.Children().Append(control);
        return control;
    }
};
} // namespace nskry::settings_poc
