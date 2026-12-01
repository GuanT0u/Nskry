#include <windows.h>
#include <commdlg.h>
#undef GetCurrentTime
#include <winrt/Microsoft.UI.Xaml.h>
#include <winrt/Microsoft.UI.Xaml.Media.h>
#include "appearance_forms.h"
#include <memory>

namespace nskry::settings_poc {
namespace {
using namespace winrt;
using namespace xaml;
using namespace controls;
using json::Value;

struct WindowEffects {
    WindowVisualSettings draft;
    CheckBox shadow{nullptr}, corners{nullptr};
    ComboBox shadowPreset{nullptr}, cornerPreset{nullptr}, mode{nullptr};
    std::array<Slider, 6> values{nullptr, nullptr, nullptr, nullptr, nullptr, nullptr};
    Border preview{nullptr}, shadowPreview{nullptr};
    Media::SolidColorBrush shadowBrush;
    bool refreshing{};

    std::array<int*, 6> Members() {
        return {&draft.shadowOpacity, &draft.shadowBlur, &draft.shadowRange, &draft.shadowOffset,
                &draft.cornerRadius, &draft.cornerPercent};
    }

    void Refresh() {
        refreshing = true;
        shadowPreset.SelectedIndex(int(draft.shadowPreset));
        cornerPreset.SelectedIndex(int(draft.cornerPreset));
        mode.SelectedIndex(int(draft.cornerMode));
        shadowPreset.IsEnabled(draft.shadowEnabled);
        cornerPreset.IsEnabled(draft.cornersEnabled);
        mode.IsEnabled(draft.cornersEnabled);
        const auto members = Members();
        for (size_t i = 0; i < values.size(); ++i) {
            values[i].Value(*members[i]);
            values[i].IsEnabled(i < 4 ? draft.shadowEnabled : draft.cornersEnabled &&
                draft.cornerMode == (i == 4 ? CornerMode::Fixed : CornerMode::Percent));
        }
        const double radius = WindowCornerRadius(draft, 220, 88, 96);
        preview.CornerRadius(CornerRadius{radius, radius, radius, radius});
        shadowPreview.CornerRadius(preview.CornerRadius());
        shadowPreview.Visibility(draft.shadowEnabled ? Visibility::Visible : Visibility::Collapsed);
        const double spread = (draft.shadowRange + draft.shadowBlur) / 4.0;
        shadowPreview.Width(220 + spread);
        shadowPreview.Height(88 + spread);
        shadowPreview.Margin(Thickness{0, double(draft.shadowOffset), 0, 0});
        shadowBrush.Color(Microsoft::UI::ColorHelper::FromArgb(uint8_t(draft.shadowOpacity * 255 / 100), 0, 0, 0));
        refreshing = false;
    }
};

struct ColorField {
    COLORREF color;
    Button button{nullptr};
    Media::SolidColorBrush swatch;

    void Set(COLORREF value) {
        color = value;
        swatch.Color(Microsoft::UI::ColorHelper::FromArgb(255, GetRValue(value), GetGValue(value), GetBValue(value)));
        wchar_t hex[8]{};
        swprintf_s(hex, L"#%02X%02X%02X", GetRValue(value), GetGValue(value), GetBValue(value));
        button.Content(box_value(hstring(hex)));
    }
};

std::shared_ptr<ColorField> AddColor(const Form& form, HWND owner, const wchar_t* label, const wchar_t* id, COLORREF initial) {
    auto field = std::make_shared<ColorField>();
    form.panel.Children().Append(form.Label(label));
    StackPanel row;
    row.Orientation(Orientation::Horizontal);
    row.Spacing(8);
    Border sample;
    sample.Width(24);
    sample.Height(24);
    sample.CornerRadius(CornerRadius{4, 4, 4, 4});
    sample.BorderBrush(form.theme.border);
    sample.BorderThickness(Thickness{1, 1, 1, 1});
    sample.Background(field->swatch);
    row.Children().Append(sample);
    field->button = form.Button(label, id);
    field->Set(initial);
    field->button.Click([weak = std::weak_ptr(field), owner](const auto&, const auto&) {
        const auto field = weak.lock();
        if (!field) return;
        static COLORREF custom[16]{};
        CHOOSECOLORW dialog{sizeof(dialog)};
        dialog.hwndOwner = owner;
        dialog.rgbResult = field->color;
        dialog.lpCustColors = custom;
        dialog.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (::ChooseColorW(&dialog)) field->Set(dialog.rgbResult);
    });
    row.Children().Append(field->button);
    form.panel.Children().Append(row);
    return field;
}

struct CursorField {
    ComboBox kind{nullptr};
    TextBox path{nullptr};
};
} // namespace

ReadFields AddAppearance(const Form& form, const Value& settings) {
    const auto Tr = [&](const wchar_t* en, const wchar_t* zh) { return form.Tr(en, zh); };
    static constexpr std::array<const wchar_t*, 3> themes{L"system", L"light", L"dark"};
    std::wstring selectedTheme;
    settings.GetString(L"theme", selectedTheme);
    const auto theme = form.Choice(Tr(L"Theme", L"主题"),
        selectedTheme == L"dark" ? 2 : selectedTheme == L"light" ? 1 : 0,
        {Tr(L"System", L"跟随系统"), Tr(L"Light", L"浅色"), Tr(L"Dark", L"深色")}, L"theme");
    auto effects = std::make_shared<WindowEffects>();
    if (const auto* value = settings.Find(L"visuals")) settings_wire::style_fields::Decode(*value, effects->draft);
    else {
        settings.GetBool(L"shadowEnabled", effects->draft.shadowEnabled);
        settings.GetBool(L"cornersEnabled", effects->draft.cornersEnabled);
    }
    const auto presets = {Tr(L"Windows 11", L"Windows 11 风格"), Tr(L"macOS style", L"近似 macOS 风格"),
        Tr(L"Custom", L"自定义")};
    form.Section(Tr(L"Window effects", L"窗口效果"));
    form.panel.Children().Append(form.Label(Tr(L"Window effects do not change copied or saved images.",
        L"窗口效果仅用于显示，复制和保存的图片使用原图。")));
    Grid example;
    example.Height(104);
    example.HorizontalAlignment(HorizontalAlignment::Left);
    effects->shadowPreview = Border();
    effects->shadowPreview.Background(effects->shadowBrush);
    effects->shadowPreview.HorizontalAlignment(HorizontalAlignment::Left);
    effects->shadowPreview.VerticalAlignment(VerticalAlignment::Center);
    example.Children().Append(effects->shadowPreview);
    effects->preview = Border();
    effects->preview.Width(220);
    effects->preview.Height(88);
    effects->preview.Background(form.theme.accent);
    effects->preview.HorizontalAlignment(HorizontalAlignment::Left);
    effects->preview.VerticalAlignment(VerticalAlignment::Center);
    auto previewText = form.Label(Tr(L"Window preview", L"窗口预览"));
    previewText.Foreground(form.theme.onAccent);
    previewText.HorizontalAlignment(HorizontalAlignment::Center);
    previewText.VerticalAlignment(VerticalAlignment::Center);
    effects->preview.Child(previewText);
    example.Children().Append(effects->preview);
    form.panel.Children().Append(example);
    effects->shadow = form.Toggle(Tr(L"Window shadows", L"窗口阴影"), effects->draft.shadowEnabled, L"shadowEnabled");
    effects->shadowPreset = form.Choice(Tr(L"Shadow preset", L"阴影预设"), int(effects->draft.shadowPreset), presets, L"shadowPreset");
    effects->values[0] = form.Slider(Tr(L"Shadow opacity (%)", L"阴影不透明度（%）"), 0, 50, effects->draft.shadowOpacity, L"shadowOpacity");
    effects->values[1] = form.Slider(Tr(L"Shadow blur (DIP)", L"阴影模糊（DIP）"), 0, 8, effects->draft.shadowBlur, L"shadowBlur");
    effects->values[2] = form.Slider(Tr(L"Shadow range (DIP)", L"阴影范围（DIP）"), 0, 24, effects->draft.shadowRange, L"shadowRange");
    effects->values[3] = form.Slider(Tr(L"Vertical offset (DIP)", L"阴影纵向偏移（DIP）"), 0, 6, effects->draft.shadowOffset, L"shadowOffset");
    effects->corners = form.Toggle(Tr(L"Rounded corners", L"窗口圆角"), effects->draft.cornersEnabled, L"cornersEnabled");
    effects->cornerPreset = form.Choice(Tr(L"Corner preset", L"圆角预设"), int(effects->draft.cornerPreset), presets, L"cornerPreset");
    effects->mode = form.Choice(Tr(L"Corner size rule", L"圆角尺寸规则"), int(effects->draft.cornerMode),
        {Tr(L"System", L"跟随系统"), Tr(L"Fixed radius", L"固定半径"), Tr(L"Short-edge percentage", L"短边比例")}, L"cornerMode");
    effects->values[4] = form.Slider(Tr(L"Radius (DIP)", L"半径（DIP）"), 0, 24, effects->draft.cornerRadius, L"cornerRadius");
    effects->values[5] = form.Slider(Tr(L"Short-edge percentage", L"短边比例（%）"), 0, 15, effects->draft.cornerPercent, L"cornerPercent");
    const std::weak_ptr<WindowEffects> weak = effects;
    const auto syncToggles = [weak](const auto&, const auto&) {
        if (auto state = weak.lock()) {
            state->draft.shadowEnabled = state->shadow.IsChecked().Value();
            state->draft.cornersEnabled = state->corners.IsChecked().Value();
            state->Refresh();
        }
    };
    effects->shadow.Click(syncToggles);
    effects->corners.Click(syncToggles);
    effects->shadowPreset.SelectionChanged([weak](const auto& sender, const auto&) {
        if (auto state = weak.lock(); state && !state->refreshing) {
            SetShadowPreset(state->draft, VisualPreset(sender.template as<ComboBox>().SelectedIndex()));
            state->Refresh();
        }
    });
    effects->cornerPreset.SelectionChanged([weak](const auto& sender, const auto&) {
        if (auto state = weak.lock(); state && !state->refreshing) {
            SetCornerPreset(state->draft, VisualPreset(sender.template as<ComboBox>().SelectedIndex()));
            state->Refresh();
        }
    });
    effects->mode.SelectionChanged([weak](const auto& sender, const auto&) {
        if (auto state = weak.lock(); state && !state->refreshing) {
            state->draft.cornerMode = CornerMode(sender.template as<ComboBox>().SelectedIndex());
            state->draft.cornerPreset = state->draft.cornerMode == CornerMode::System ? VisualPreset::Win11 : VisualPreset::Custom;
            state->Refresh();
        }
    });
    for (size_t i = 0; i < effects->values.size(); ++i) {
        effects->values[i].ValueChanged([weak, i](const auto&, const Primitives::RangeBaseValueChangedEventArgs& args) {
            if (auto state = weak.lock(); state && !state->refreshing) {
                *state->Members()[i] = int(args.NewValue());
                (i < 4 ? state->draft.shadowPreset : state->draft.cornerPreset) = VisualPreset::Custom;
                state->Refresh();
            }
        });
    }
    effects->Refresh();
    return [theme, effects] {
        return Value::Object{{L"theme", Value(std::wstring(themes[theme.SelectedIndex()]))},
            {L"visuals", settings_wire::style_fields::Encode(effects->draft)}};
    };
}

ReadFields AddInteraction(const Form& form, const Value& settings, HWND owner) {
    const auto Tr = [&](const wchar_t* en, const wchar_t* zh) { return form.Tr(en, zh); };
    InteractionStyle initial;
    if (const auto* value = settings.Find(L"interaction")) settings_wire::style_fields::Decode(*value, initial);
    form.Section(Tr(L"Annotation", L"标注"));
    const auto shape = form.Choice(Tr(L"Default shape", L"默认形状"), int(initial.defaultShape),
        {Tr(L"Rectangle", L"矩形"), Tr(L"Ellipse", L"椭圆"), Tr(L"Line", L"直线")}, L"defaultShape");
    form.Section(Tr(L"Selection border", L"选区边线"));
    const auto dashed = form.Choice(Tr(L"Line style", L"线型"), initial.dashed,
        {Tr(L"Solid", L"实线"), Tr(L"Dashed", L"虚线")}, L"borderStyle");
    const auto width = form.Slider(Tr(L"Width (px)", L"边线宽度（px）"), 1, 6, initial.borderWidth, L"borderWidth");
    const auto borderOpacity = form.Slider(Tr(L"Border opacity (%)", L"边线不透明度（%）"), 0, 100, initial.borderOpacity, L"borderOpacity");
    const auto borderColor = AddColor(form, owner, Tr(L"Border color", L"边线颜色"), L"borderColor", initial.borderColor);
    form.Section(Tr(L"Cut preview", L"切除预览"));
    const auto cutStyle = form.Choice(Tr(L"Preview style", L"预览样式"), initial.cutStyle,
        {Tr(L"Translucent mask", L"半透明蒙层"), Tr(L"Mask and grid", L"蒙层和网格"),
         Tr(L"Cut edges only", L"仅显示切除边线"), Tr(L"Legacy hatch", L"交叉纹理")}, L"cutStyle");
    const auto cutOpacity = form.Slider(Tr(L"Mask opacity (%)", L"蒙层不透明度（%）"), 0, 100, initial.cutOpacity, L"cutOpacity");
    const auto cutColor = AddColor(form, owner, Tr(L"Mask color", L"蒙层颜色"), L"cutColor", initial.cutColor);
    const auto cutEdges = form.Toggle(Tr(L"Also show cut edges", L"同时显示切除边线"), initial.cutEdges || initial.cutStyle == 2, L"cutEdges");
    cutEdges.IsEnabled(initial.cutStyle != 2);
    const auto extraEdges = std::make_shared<bool>(initial.cutEdges);
    cutEdges.Click([extraEdges](const auto& sender, const auto&) {
        *extraEdges = sender.template as<CheckBox>().IsChecked().Value();
    });
    cutStyle.SelectionChanged([cutEdges, extraEdges](const auto& sender, const auto&) {
        const bool edgesOnly = sender.template as<ComboBox>().SelectedIndex() == 2;
        cutEdges.IsChecked(edgesOnly || *extraEdges);
        cutEdges.IsEnabled(!edgesOnly);
    });
    form.Section(Tr(L"Cursors", L"光标"));
    const auto styles = {Tr(L"Arrow", L"箭头"), Tr(L"Cross", L"十字"), Tr(L"Hand", L"手形"),
        Tr(L"Move", L"移动"), Tr(L"Horizontal resize", L"横向调整大小"),
        Tr(L"Vertical resize", L"竖向调整大小"), Tr(L"Custom .cur / .ani", L"自定义 .cur／.ani")};
    const std::array names{Tr(L"Selection / dragging", L"框选／拖动"), Tr(L"Selection move", L"移动选区"),
        Tr(L"Cut rows", L"切除行"), Tr(L"Cut columns", L"切除列"), Tr(L"Image pan", L"平移图片")};
    std::array<CursorField, 5> cursors;
    for (size_t i = 0; i < cursors.size(); ++i) {
        auto& [kind, path] = cursors[i];
        kind = form.Choice(names[i], int(initial.cursors[i].style), styles, (L"cursorStyle" + std::to_wstring(i)).c_str());
        path = TextBox();
        path.IsReadOnly(true);
        path.Text(initial.cursors[i].file);
        form.Style(path);
        form.Identify(path, names[i], (L"cursorFile" + std::to_wstring(i)).c_str());
        auto browse = form.Button(Tr(L"Choose cursor…", L"选择光标…"));
        browse.Click([owner, path, kind](const auto&, const auto&) {
            std::wstring file(32768, L'\0');
            OPENFILENAMEW dialog{sizeof(dialog)};
            dialog.hwndOwner = owner;
            dialog.lpstrFilter = L"Cursor (*.cur;*.ani)\0*.cur;*.ani\0\0";
            dialog.lpstrFile = file.data();
            dialog.nMaxFile = static_cast<DWORD>(file.size());
            dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
            if (::GetOpenFileNameW(&dialog)) {
                path.Text(file.c_str());
                kind.SelectedIndex(int(CursorStyle::Custom));
            }
        });
        form.panel.Children().Append(path);
        form.panel.Children().Append(browse);
    }
    auto reset = form.Button(Tr(L"Reset input appearance", L"重置输入外观"), L"resetInteraction");
    reset.Click([=](const auto&, const auto&) {
        const InteractionStyle defaults;
        shape.SelectedIndex(int(defaults.defaultShape));
        dashed.SelectedIndex(defaults.dashed);
        width.Value(defaults.borderWidth);
        borderOpacity.Value(defaults.borderOpacity);
        borderColor->Set(defaults.borderColor);
        cutStyle.SelectedIndex(defaults.cutStyle);
        cutOpacity.Value(defaults.cutOpacity);
        cutColor->Set(defaults.cutColor);
        *extraEdges = defaults.cutEdges;
        cutEdges.IsChecked(defaults.cutEdges);
        for (size_t i = 0; i < cursors.size(); ++i) {
            cursors[i].kind.SelectedIndex(int(defaults.cursors[i].style));
            cursors[i].path.Text(L"");
        }
    });
    form.panel.Children().Append(reset);
    return [=] {
        InteractionStyle draft;
        draft.defaultShape = DefaultShape(shape.SelectedIndex());
        draft.dashed = dashed.SelectedIndex() == 1;
        draft.borderWidth = int(width.Value());
        draft.borderOpacity = int(borderOpacity.Value());
        draft.borderColor = borderColor->color;
        draft.cutStyle = cutStyle.SelectedIndex();
        draft.cutOpacity = int(cutOpacity.Value());
        draft.cutColor = cutColor->color;
        draft.cutEdges = *extraEdges;
        for (size_t i = 0; i < cursors.size(); ++i)
            draft.cursors[i] = {CursorStyle(cursors[i].kind.SelectedIndex()), std::wstring(cursors[i].path.Text())};
        return Value::Object{{L"interaction", settings_wire::style_fields::Encode(draft)}};
    };
}
} // namespace nskry::settings_poc
