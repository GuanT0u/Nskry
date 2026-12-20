#include <windows.h>
#undef GetCurrentTime
#include "settings_pages.h"
#include "core/capture_preferences.h"
#include "core/screenshot_filename.h"
#include "ui/filename_token_options.h"
#include "ui/shortcut_layout.h"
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

SettingsPages::SettingsPages(std::shared_ptr<HotkeyRecording> recording, ManagePlugin manage)
    : m_recording(std::move(recording)), m_manage(std::move(manage)) {}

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
    m_generalLinks.fill(nullptr);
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

Value::Object SettingsPages::Draft() const {
    Value::Object changed;
    for (const auto& page : m_views) {
        if (!page.fields) continue;
        auto values = page.fields();
        for (auto& [key, value] : values)
            if (value != page.initial.at(key)) changed.emplace(key, std::move(value));
    }
    Value::Object shortcuts;
    if (const auto* rows = m_hotkeys.Find(L"rows"); rows && rows->AsArray()) {
        for (const auto& row : *rows->AsArray()) {
            const auto id = String(row, L"id");
            const auto field = m_hotkeyFields.find(id);
            if (field == m_hotkeyFields.end()) continue;
            const std::wstring value(field->second.Text());
            if (value != String(row, L"value")) shortcuts.emplace(id, Value(value));
        }
    }
    if (!shortcuts.empty()) changed.emplace(L"shortcuts", Value(std::move(shortcuts)));
    return changed;
}

ReadFields SettingsPages::AddGeneral(const Form& form, const Value& settings) {
    const auto bindings = [&](size_t index) {
        auto& panel = m_generalLinks[index];
        panel = StackPanel();
        panel.Spacing(6);
        form.panel.Children().Append(panel);
    };
    form.panel.Spacing(6);
    const auto addAutoHide = [&] {
        return form.Toggle(form.Tr(L"Hide picture in picture when its source has focus", L"来源窗口聚焦时隐藏画中画"),
            Boolean(settings, L"hideMonitorOnSourceFocus"), L"hideMonitorOnSourceFocus");
    };
    CheckBox autoHide{nullptr};
    CapturePreferences capture;
    const auto* available = settings.Find(L"capture");
    if (available) DecodeCapturePreferences(*available, capture);
    auto captureFields = std::function<Value()>{};
    if (available) {
        const auto valueSlider = [&](const Form& target, const wchar_t* label, const wchar_t* unit, int low, int high, int value,
                                     const wchar_t* id) {
            const auto control = target.Slider(label, low, high, value, id);
            const auto header = control.Header().as<TextBlock>();
            const auto format = [title = std::wstring(label), suffix = std::wstring(unit)](int number) {
                return hstring(title + L"  ·  " + std::to_wstring(number) + suffix);
            };
            header.Text(format(value));
            control.ValueChanged([header, format](const auto&, const auto& args) {
                header.Text(format(static_cast<int>(args.NewValue())));
            });
            return control;
        };
        form.Section(form.Tr(L"Capture and selection", L"截图与框选"));
        bindings(1);
        const auto detector = form.Toggle(form.Tr(L"Detect interface elements", L"检测界面元素"), capture.detectElements, L"detectElements");
        const auto marker = form.Choice(form.Tr(L"Number style", L"序号样式"), capture.numberStyle,
            {form.Tr(L"Circle", L"圆形"), form.Tr(L"Square", L"方形"), form.Tr(L"Diamond", L"菱形")}, L"numberStyle");
        form.Section(form.Tr(L"Selection snapping", L"选区吸附"));
        const auto& snap = form;
        const auto expand = snap.Toggle(form.Tr(L"Expand snapped selections", L"扩展吸附选区"), capture.snapPaddingEnabled, L"snapPaddingEnabled");
        const auto padding = valueSlider(snap, form.Tr(L"Padding", L"扩展距离"), L" px", 0, 200, capture.snapPadding, L"snapPadding");
        const auto replace = snap.Toggle(form.Tr(L"Replace padding background", L"替换扩展区域背景"), capture.snapBackdropEnabled, L"snapBackdropEnabled");
        const auto edit = [&](const Form& target, const wchar_t* label, const wchar_t* id, std::wstring_view value, int limit) {
            TextBox box;
            form.Style(box);
            box.Header(form.Label(label));
            box.MaxLength(limit);
            box.Text(hstring(value));
            form.Identify(box, label, id);
            target.panel.Children().Append(box);
            return box;
        };
        wchar_t rgb[8]{};
        swprintf_s(rgb, L"#%06X", capture.snapBackdropColor);
        const auto color = edit(snap, form.Tr(L"Background color", L"背景颜色"), L"snapBackdropColor", rgb, 7);
        color.Width(148);
        color.HorizontalAlignment(HorizontalAlignment::Left);
        color.PlaceholderText(L"#RRGGBB");
        const auto colorLabel = color.Header().as<TextBlock>();
        const auto swatch = Border();
        swatch.Width(14);
        swatch.Height(14);
        swatch.CornerRadius(CornerRadius{3, 3, 3, 3});
        swatch.BorderThickness(Thickness{1});
        swatch.BorderBrush(form.theme.border);
        const auto colorHeader = StackPanel();
        colorHeader.Orientation(Orientation::Horizontal);
        colorHeader.Spacing(8);
        color.Header(nullptr);
        colorHeader.Children().Append(swatch);
        colorHeader.Children().Append(colorLabel);
        color.Header(colorHeader);
        const auto parseColor = [](std::wstring_view hex) -> std::optional<int> {
            if (hex.size() != 7 || hex.front() != L'#' ||
                hex.find_first_not_of(L"0123456789abcdefABCDEF", 1) != std::wstring_view::npos) return {};
            return int(std::wcstoul(std::wstring(hex).c_str(), nullptr, 16));
        };
        const auto previewColor = [swatch](std::optional<int> value) {
            if (!value) { swatch.Background(nullptr); return; }
            const auto rgb = static_cast<unsigned>(*value);
            swatch.Background(xaml::Media::SolidColorBrush(Microsoft::UI::ColorHelper::FromArgb(
                255, uint8_t(rgb >> 16), uint8_t(rgb >> 8), uint8_t(rgb))));
        };
        previewColor(capture.snapBackdropColor);
        color.TextChanged([parseColor, previewColor](const auto& sender, const auto&) {
            previewColor(parseColor(sender.template as<TextBox>().Text().c_str()));
        });
        const auto updatePadding = [padding, replace, color](bool enabled) {
            padding.IsEnabled(enabled);
            replace.IsEnabled(enabled);
            color.IsEnabled(enabled && replace.IsChecked().Value());
        };
        updatePadding(capture.snapPaddingEnabled);
        const auto onExpand = [updatePadding](const auto& sender, const auto&) {
            updatePadding(sender.template as<CheckBox>().IsChecked().Value());
        };
        expand.Checked(onExpand);
        expand.Unchecked(onExpand);
        const auto onReplace = [color, expand = make_weak(expand)](const auto& sender, const auto&) {
            if (auto paddingToggle = expand.get()) {
                const bool checked = sender.template as<CheckBox>().IsChecked().Value();
                color.IsEnabled(paddingToggle.IsChecked().Value() && checked);
            }
        };
        replace.Checked(onReplace);
        replace.Unchecked(onReplace);
        const auto toolbar = snap.Toggle(form.Tr(L"Show padding controls in the toolbar", L"在截图工具栏显示扩展设置"), capture.snapPaddingToolbar, L"snapPaddingToolbar");

        form.Section(form.Tr(L"Floating windows", L"悬浮窗口"));
        bindings(2);
        autoHide = addAutoHide();
        const auto jump = form.Toggle(form.Tr(L"Double-click PiP to return to its source", L"双击画中画回到来源窗口"), capture.pipReturnOnDoubleClick, L"pipReturnOnDoubleClick");
        const auto& floating = form;
        const auto corner = floating.Choice(form.Tr(L"Initial PiP location", L"画中画初始位置"), capture.pipCorner,
            {form.Tr(L"Off", L"关闭"), form.Tr(L"Bottom left", L"左下角"), form.Tr(L"Bottom right", L"右下角"),
             form.Tr(L"Top left", L"左上角"), form.Tr(L"Top right", L"右上角")}, L"pipCorner");
        const auto fade = floating.Toggle(form.Tr(L"Fade pinned and PiP windows on hover", L"悬停时降低钉图和画中画的不透明度"), capture.floatingHoverFade, L"floatingHoverFade");
        const auto delay = valueSlider(floating, form.Tr(L"Hover delay", L"悬停延迟"), L" ms", 0, 5000, capture.floatingFadeDelay, L"floatingFadeDelay");
        const auto opacity = valueSlider(floating, form.Tr(L"Hover opacity", L"悬停不透明度"), L"%", 10, 100, capture.floatingFadeOpacity, L"floatingFadeOpacity");
        delay.IsEnabled(capture.floatingHoverFade);
        opacity.IsEnabled(capture.floatingHoverFade);
        const auto onFade = [delay, opacity](const auto& sender, const auto&) {
            const bool enabled = sender.template as<CheckBox>().IsChecked().Value();
            delay.IsEnabled(enabled);
            opacity.IsEnabled(enabled);
        };
        fade.Checked(onFade);
        fade.Unchecked(onFade);

        form.Section(form.Tr(L"Screenshot filenames", L"截图文件名"));
        const auto& names = form;
        const auto filename = edit(names, form.Tr(L"Filename template", L"文件名模板"), L"filenameTemplate", capture.filenameTemplate, 160);
        const std::wstring examplePrefix = form.Tr(L"Example · ", L"示例 · ");
        const auto example = form.Label(examplePrefix + ScreenshotFilename(capture.filenameTemplate));
        filename.TextChanged([example, examplePrefix](const auto& sender, const auto&) {
            example.Text(hstring(examplePrefix + ScreenshotFilename(sender.template as<TextBox>().Text().c_str())));
        });
        names.panel.Children().Append(example);
        Grid tokens;
        tokens.ColumnSpacing(6);
        tokens.RowSpacing(4);
        for (const auto& token : FilenameTokenOptions) {
            const std::wstring code{L'%', token.token};
            const auto label = token.Label(form.chinese);
            auto button = form.Button(label.c_str(), (L"FilenameToken." + code).c_str());
            button.HorizontalAlignment(HorizontalAlignment::Stretch);
            button.HorizontalContentAlignment(HorizontalAlignment::Left);
            button.Padding(Thickness{6, 3, 6, 3});
            StackPanel entry;
            entry.Orientation(Orientation::Horizontal);
            auto badge = form.Label(code);
            badge.Width(36);
            badge.Foreground(form.theme.accent);
            badge.FontWeight(winrt::Windows::UI::Text::FontWeight{600});
            entry.Children().Append(badge);
            entry.Children().Append(form.Label(form.chinese ? token.chinese : token.english));
            button.Content(entry);
            button.Click([filename, code](const auto&, const auto&) {
                const auto start = filename.SelectionStart();
                if (filename.Text().size() - filename.SelectionLength() + code.size() > 160) return;
                filename.SelectedText(hstring(code));
                filename.Focus(FocusState::Programmatic);
                filename.Select(start + 2, 0);
            });
            tokens.Children().Append(button);
        }
        const auto arrange = [](const Grid& grid, int columns) {
            if (grid.ColumnDefinitions().Size() == unsigned(columns)) return;
            grid.ColumnDefinitions().Clear();
            grid.RowDefinitions().Clear();
            for (int i = 0; i < columns; ++i) grid.ColumnDefinitions().Append(ColumnDefinition());
            int index = 0;
            for (auto child : grid.Children()) {
                if (index % columns == 0) {
                    RowDefinition row;
                    row.Height(GridLength{1, GridUnitType::Auto});
                    grid.RowDefinitions().Append(row);
                }
                auto item = child.as<Button>();
                Grid::SetRow(item, index / columns);
                Grid::SetColumn(item, index % columns);
                ++index;
            }
        };
        arrange(tokens, 1);
        tokens.SizeChanged([arrange](const auto& sender, const SizeChangedEventArgs& args) {
            arrange(sender.template as<Grid>(), std::clamp(int(args.NewSize().Width / 194), 1, 3));
        });
        names.panel.Children().Append(tokens);
        const auto reset = form.Button(form.Tr(L"Reset template", L"重置模板"), L"resetFilenameTemplate");
        reset.Click([filename](const auto&, const auto&) { filename.Text(hstring(CapturePreferences{}.filenameTemplate)); });
        names.panel.Children().Append(reset);
        captureFields = [capture, marker, detector, jump, corner, fade, delay, opacity, expand, padding, replace, toolbar, color, filename, parseColor] {
            auto current = capture;
            current.numberStyle = marker.SelectedIndex();
            current.detectElements = detector.IsChecked().Value();
            current.pipReturnOnDoubleClick = jump.IsChecked().Value();
            current.pipCorner = corner.SelectedIndex();
            current.floatingHoverFade = fade.IsChecked().Value();
            current.floatingFadeDelay = int(delay.Value());
            current.floatingFadeOpacity = int(opacity.Value());
            current.snapPaddingEnabled = expand.IsChecked().Value();
            current.snapPadding = int(padding.Value());
            current.snapBackdropEnabled = replace.IsChecked().Value();
            current.snapPaddingToolbar = toolbar.IsChecked().Value();
            if (const auto rgb = parseColor(color.Text().c_str())) current.snapBackdropColor = *rgb;
            current.filenameTemplate = filename.Text().c_str();
            return EncodeCapturePreferences(current);
        };
    } else { bindings(1); bindings(2); autoHide = addAutoHide(); }
    form.Section(form.Tr(L"Startup and notifications", L"启动与通知"));
    const auto startup = form.Toggle(form.Tr(L"Launch at sign-in", L"登录时启动"), Boolean(settings, L"runAtStartup"), L"runAtStartup");
    const auto notifications = form.Toggle(form.Tr(L"Show notifications", L"显示通知"), Boolean(settings, L"notifications"), L"notifications");
    const auto hint = form.Toggle(form.Tr(L"Show startup hint", L"显示启动提示"), Boolean(settings, L"showStartupHint"), L"showStartupHint");
    bindings(0);
    form.Section(form.Tr(L"Language", L"语言"));
    static constexpr std::array<const wchar_t*, 3> languages{L"system", L"zh-CN", L"en"};
    const auto current = String(settings, L"language");
    const auto language = form.Choice(form.Tr(L"Display language", L"显示语言"), current == languages[1] ? 1 : current == languages[2] ? 2 : 0,
        {form.Tr(L"System", L"跟随系统"), L"简体中文", L"English"}, L"language");
    bindings(3);
    RefreshGeneralLinks(form);
    return [startup, notifications, hint, autoHide, language, captureFields] {
        Value::Object fields{{L"runAtStartup", Value(startup.IsChecked().Value())},
            {L"notifications", Value(notifications.IsChecked().Value())}, {L"showStartupHint", Value(hint.IsChecked().Value())},
            {L"hideMonitorOnSourceFocus", Value(autoHide.IsChecked().Value())},
            {L"language", Value(std::wstring(languages[language.SelectedIndex()]))}};
        if (captureFields) fields.emplace(L"capture", captureFields());
        return fields;
    };
}

namespace {
Grid BindingRow(const Form& form, const std::wstring& caption, const FrameworkElement& action, double threshold) {
    Grid grid;
    grid.ColumnSpacing(10);
    grid.RowSpacing(3);
    for (auto unit : {GridUnitType::Star, GridUnitType::Auto}) {
        ColumnDefinition col;
        col.Width(GridLength{1, unit});
        grid.ColumnDefinitions().Append(col);
        RowDefinition line;
        line.Height(GridLength{1, GridUnitType::Auto});
        grid.RowDefinitions().Append(line);
    }
    auto label = form.Label(caption);
    label.VerticalAlignment(VerticalAlignment::Center);
    grid.Children().Append(label);
    grid.Children().Append(action);
    Grid::SetColumn(action, 1);
    grid.SizeChanged([threshold, label, action](const auto&, const SizeChangedEventArgs& args) {
        const bool narrow = args.NewSize().Width < threshold;
        Grid::SetColumnSpan(label, narrow ? 2 : 1);
        Grid::SetColumn(action, narrow ? 0 : 1);
        Grid::SetColumnSpan(action, narrow ? 2 : 1);
        Grid::SetRow(action, narrow ? 1 : 0);
    });
    return grid;
}
} // namespace

void SettingsPages::RefreshGeneralLinks(const Form& style) {
    const auto* rows = m_hotkeys.Find(L"rows");
    if (!m_generalLinks[0] || !rows || !rows->AsArray()) return;
    for (const auto& panel : m_generalLinks) panel.Children().Clear();
    std::wstring lastPlugin;
    for (const auto& row : *rows->AsArray()) {
        const auto id = String(row, L"id");
        const size_t group = id == L"core.exit" ? 0 : id == L"core.capture" || id == L"core.precision" ? 1 :
                             id == L"core.monitor" ? 2 : 3;
        if (group == 3 && !Boolean(row, L"generalJump")) continue;
        const Form form{m_generalLinks[group], style.theme, style.chinese};
        const auto plugin = form.chinese && *shortcut_layout::PluginNameZh(id) ? shortcut_layout::PluginNameZh(id) : String(row, L"pluginName");
        if (group == 3 && lastPlugin != plugin) {
            lastPlugin = plugin;
            form.Section(plugin.c_str());
        }
        const auto title = ShortcutLabel(row, form.chinese);
        auto [field, created] = m_hotkeyFields.try_emplace(id);
        if (created) field->second.Text(String(row, L"value"));
        const auto edit = field->second;
        const auto empty = form.Tr(L"Not set", L"未设置");
        auto key = form.Button(edit.Text().empty() ? empty : edit.Text().c_str(), (L"Bind." + id).c_str());
        key.Width(168);
        unsigned kind{};
        row.GetUnsigned(L"kind", kind);
        m_recording->Bind(key, edit, input::Kind(kind), form.chinese, true);
        edit.TextChanged([weak = make_weak(key), empty](const auto& sender, const auto&) {
            if (auto button = weak.get()) {
                const auto text = sender.template as<TextBox>().Text();
                const auto value = text.empty() ? empty : text.c_str();
                button.Content().as<TextBlock>().Text(value);
                Automation::AutomationProperties::SetName(button, value);
            }
        });
        form.panel.Children().Append(BindingRow(form, title, key, 320));
    }
}

ReadFields SettingsPages::AddHotkeys(const Form& form) {
    const auto* rows = m_hotkeys.Find(L"rows");
    if (!rows || !rows->AsArray()) return {};
    form.panel.Spacing(6);
    form.panel.Background(Media::SolidColorBrush(Microsoft::UI::Colors::Transparent()));
    m_recording->BindWheel(form.panel);
    TextBox search;
    form.Style(search);
    const auto hint = form.Tr(L"Find action, plugin or shortcut", L"搜索动作、插件或快捷键");
    search.PlaceholderText(hint);
    form.Identify(search, hint, L"ShortcutSearch");
    form.panel.Children().Append(search);
    struct Item { Grid row; TextBox field; std::wstring caption; };
    struct Section { StackPanel body; std::wstring title; std::vector<Item> items; };
    std::vector<Section> sections;
    using namespace shortcut_layout;
    for (auto group : {Global, Selection, Annotation, Editor, Plugin}) {
        std::wstring last;
        bool first = true;
        for (const auto& row : *rows->AsArray()) {
            const auto id = String(row, L"id");
            const auto plugin = form.chinese && *shortcut_layout::PluginNameZh(id) ? shortcut_layout::PluginNameZh(id) : String(row, L"pluginName");
            if ((plugin.empty() ? Category(id) : Plugin) != group) continue;
            if (first || last != plugin) {
                last = plugin;
                first = false;
                std::wstring title = Title(group, form.chinese);
                if (!plugin.empty()) title += L"  ·  " + plugin;
                StackPanel body;
                body.Spacing(6);
                Form{body, form.theme, form.chinese}.Section(title.c_str());
                form.panel.Children().Append(body);
                sections.push_back({body, title, {}});
            }
            const auto caption = ShortcutLabel(row, form.chinese);
            auto [field, created] = m_hotkeyFields.try_emplace(id);
            const auto edit = field->second;
            if (created) edit.Text(String(row, L"value"));
            form.Style(edit);
            form.Identify(edit, caption.c_str(), id.c_str());
            edit.PlaceholderText(form.Tr(L"Not set", L"未设置"));
            edit.MaxLength(64);
            edit.Width(158);
            StackPanel actions;
            actions.Orientation(Orientation::Horizontal);
            actions.Spacing(6);
            actions.Children().Append(edit);
            const auto record = form.Button(form.Tr(L"Record", L"录制"), (L"Record." + id).c_str());
            const auto clear = form.Button(form.Tr(L"Clear", L"清除"), (L"Clear." + id).c_str());
            unsigned kind{};
            row.GetUnsigned(L"kind", kind);
            m_recording->Bind(record, edit, input::Kind(kind), form.chinese);
            clear.Click([edit](const auto&, const auto&) { edit.Text(L""); });
            actions.Children().Append(record);
            actions.Children().Append(clear);
            auto line = BindingRow(form, caption, actions, 492);
            sections.back().items.push_back({line, edit, caption});
            sections.back().body.Children().Append(line);
        }
    }
    auto empty = form.Label(form.Tr(L"No matching shortcuts", L"没有匹配的快捷键"));
    empty.Visibility(Visibility::Collapsed);
    form.panel.Children().Append(empty);
    search.TextChanged([sections = std::move(sections), empty](const auto& sender, const auto&) {
        const auto query = sender.template as<TextBox>().Text();
        bool any = false;
        for (const auto& section : sections) {
            bool visible = false;
            const bool all = Matches(section.title, query);
            for (const auto& item : section.items) {
                const bool show = all || Matches(item.caption, query) || Matches(item.field.Text(), query);
                item.row.Visibility(show ? Visibility::Visible : Visibility::Collapsed);
                visible |= show;
            }
            section.body.Visibility(visible ? Visibility::Visible : Visibility::Collapsed);
            any |= visible;
        }
        empty.Visibility(any ? Visibility::Collapsed : Visibility::Visible);
    });
    return {};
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
