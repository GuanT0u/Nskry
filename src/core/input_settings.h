#pragma once
#include "../../sdk/nskry_input.h"
namespace nskry {
inline constexpr wchar_t ShapeConstraintId[] = L"core.annotation.constraint";

inline UINT ShapeConstraintKey(std::wstring_view text) {
    const auto first = text.find_first_not_of(L" \t");
    if (first == text.npos) return 0;
    text = text.substr(first, text.find_last_not_of(L" \t") - first + 1);
    const auto equals = [&](std::wstring_view key) {
        return text.size() == key.size() &&
            ::CompareStringOrdinal(text.data(), int(text.size()), key.data(), int(key.size()), TRUE) == CSTR_EQUAL;
    };
    if (equals(L"Shift")) return VK_SHIFT;
    if (equals(L"Ctrl") || equals(L"Control")) return VK_CONTROL;
    if (equals(L"Alt")) return VK_MENU;
    return 0;
}

struct ShortcutDefinition {
    std::wstring id, label, defaultShortcut, pluginId, pluginName;
    input::Kind kind = input::Kind::Key;
    bool official = false, generalJump = false;
    bool pluginCommand = false; // Optional commands v1; not a capture/launch route.
    std::wstring captureAction; // Empty routes a capture shortcut to primary execute.
    bool loadForCommand = false;
};
inline const ShortcutDefinition ShapeConstraintShortcut{
    ShapeConstraintId, L"Hold to constrain annotation shapes (Shift, Ctrl or Alt)", L"Shift", {}, {}, input::Kind::Hold};

inline std::vector<ShortcutDefinition> CoreShortcuts() {
    using K = input::Kind;
    return {{L"core.capture", L"Capture", L"Ctrl+Alt+A", {}, {}, K::Global},
            {L"core.exit", L"Quit", L"Ctrl+Alt+Q", {}, {}, K::Global},
            {L"core.monitor", L"Monitor a selected region", L"", {}, {}, K::Global, false, true},
            {L"core.cancel", L"Cancel selection / annotation", L"Esc"},
            {L"core.undo", L"Undo annotation", L"Ctrl+Z"},
            {L"core.redo", L"Redo annotation", L"Ctrl+Y"},
            {L"core.copy", L"Copy selection", L"Ctrl+C"},
            {L"core.save", L"Save selection", L"Ctrl+S"},
            {L"core.text.accept", L"Confirm annotation text", L"Enter"},
            {L"core.text.cancel", L"Cancel annotation text", L"Esc"},
            {L"core.editor.cancel", L"Cancel editor / tool mode", L"Esc"},
            {L"core.editor.confirm", L"Confirm cut / OCR selection", L"Enter"},
            {L"core.precision", L"Hold for precision adjustment", L"Alt", {}, {}, K::Hold},
            ShapeConstraintShortcut,
            {L"core.editor.zoom", L"Editor zoom", L"Wheel", {}, {}, K::Wheel},
            {L"core.editor.pan_x", L"Editor horizontal pan", L"Shift+Wheel", {}, {}, K::Wheel},
            {L"core.editor.pan_y", L"Editor vertical pan", L"Alt+Wheel", {}, {}, K::Wheel}};
}
inline const wchar_t* ShortcutLabelZh(std::wstring_view id) {
    constexpr std::pair<std::wstring_view, const wchar_t*> labels[] = {
        {L"core.capture", L"截图"}, {L"core.exit", L"退出"}, {L"core.monitor", L"框选画中画区域"},
        {L"core.cancel", L"取消框选或标注"}, {L"core.undo", L"撤销标注"}, {L"core.redo", L"重做标注"},
        {L"core.copy", L"复制选区"}, {L"core.save", L"保存选区"}, {L"core.text.accept", L"确认文字标注"},
        {L"core.text.cancel", L"取消文字标注"}, {L"core.editor.cancel", L"取消编辑或退出工具"},
        {L"core.editor.confirm", L"确认切除或文字识别选区"}, {L"core.precision", L"按住以精细调整"},
        {ShapeConstraintId, L"按住以绘制标准形状（Shift、Ctrl 或 Alt）"},
        {L"core.editor.zoom", L"编辑器缩放"}, {L"core.editor.pan_x", L"编辑器水平平移"},
        {L"core.editor.pan_y", L"编辑器垂直平移"},
        {L"plugin.nskry-ocr.launch", L"框选识别文字"}, {L"plugin.nskry-scroll.launch", L"框选滚动截图"},
        {L"plugin.nskry-qr.launch", L"框选二维码并打开链接"},
        {L"plugin.nskry-editor.launch", L"框选后进入扩展编辑器"},
        {L"plugin.nskry-editor.recent", L"打开最近编辑"},
        {L"plugin.nskry-editor.restore", L"恢复上一次编辑"},
        {L"plugin.nskry-record.launch", L"框选录屏"}, {L"plugin.nskry-record.stop", L"停止并保存录屏"},
        {L"plugin.nskry-record.pause_resume", L"暂停或继续录屏"}, {L"plugin.nskry-translate.launch", L"框选翻译"},
        {L"plugin.nskry-translate.in-place", L"原位翻译"},
    };
    const auto match = std::find_if(std::begin(labels), std::end(labels),
        [&](const auto& entry) { return entry.first == id; });
    return match == std::end(labels) ? L"" : match->second;
}
// Product launch placeholders only. Installed DLL-local bindings must come from its manifest.
inline void AddBuiltinCapturePlaceholders(std::vector<ShortcutDefinition> &rows) {
    struct CapturePlugin {
        const wchar_t *id, *name, *launchLabel;
    };
    static constexpr CapturePlugin plugins[] = {
        {L"nskry-ocr", L"Text recognition", L"Recognize a selected region"},
        {L"nskry-scroll", L"Long Screenshot", L"Scroll capture a selected region"},
    };
    for (const auto &[id, name, label] : plugins) {
        const bool present = std::any_of(rows.begin(), rows.end(), [&](const auto &row) { return row.pluginId == id; });
        if (!present)
            rows.push_back({std::wstring(L"plugin.") + id + L".launch", label, L"", id, name,
                            input::Kind::Global, true, true});
    }
}
inline bool ValidateShortcuts(const std::vector<ShortcutDefinition> &definitions,
                              const std::unordered_map<std::wstring, std::wstring> &values, std::wstring &error,
                              bool chinese = false) {
    error.clear();
    struct Used {
        input::Chord chord;
        input::Kind kind;
        std::wstring scope, label;
    };
    std::vector<Used> used;
    for (const auto &row : definitions) {
        auto it = values.find(row.id);
        const auto text = it == values.end() ? row.defaultShortcut : it->second;
        if (text.empty())
            continue;
        const auto* localized = chinese ? ShortcutLabelZh(row.id) : L"";
        const auto label = *localized ? std::wstring(localized) : row.label;
        if (row.id == ShapeConstraintId && !ShapeConstraintKey(text)) {
            error = chinese ? L"标准形状快捷键请选择 Shift、Ctrl 或 Alt。" :
                              L"Choose Shift, Ctrl or Alt for the shape constraint.";
            return false;
        }
        input::Chord c;
        if (!input::Parse(text, row.kind, c)) {
            error = chinese ? L"「" + label + L"」的快捷键无效。请使用修饰键与一个主键。滚轮快捷键可使用 Shift+Wheel。"
                            : L"Invalid shortcut for " + label +
                                  L". Use modifiers and one main key. For wheel shortcuts, try Shift+Wheel.";
            return false;
        }
        std::wstring scope = row.pluginId.empty() ? L"core.annotation" : row.pluginId;
        if (row.id == ShapeConstraintId)
            scope = row.id; // Precision adjusts capture bounds. Shape constraint applies only while drawing.
        if (row.id.starts_with(L"core.editor."))
            scope = L"core.editor";
        if (row.id.starts_with(L"core.text."))
            scope = L"core.text";
        for (const auto &old : used) {
            const bool global = row.kind == input::Kind::Global || old.kind == input::Kind::Global;
            const bool keyKinds = (row.kind == input::Kind::Key || row.kind == input::Kind::Global) &&
                                  (old.kind == input::Kind::Key || old.kind == input::Kind::Global);
            if (c.modifiers == old.chord.modifiers && c.key == old.chord.key && c.wheel == old.chord.wheel &&
                ((global && keyKinds) || (scope == old.scope && row.kind == old.kind))) {
                error = (chinese ? L"快捷键冲突：" : L"Conflicting shortcuts: ") + old.label + L" / " + label;
                return false;
            }
        }
        used.push_back({c, row.kind, scope, label});
    }
    return true;
}
enum class CursorStyle {
    Arrow,
    Cross,
    Hand,
    SizeAll,
    SizeWE,
    SizeNS,
    Custom
};
struct CursorChoice {
    CursorStyle style = CursorStyle::Arrow;
    std::wstring file;
    bool operator==(const CursorChoice &) const = default;
};
enum class DefaultShape { Rectangle, Ellipse, Line };

struct InteractionStyle {
    DefaultShape defaultShape = DefaultShape::Rectangle;
    bool dashed = false;
    int borderWidth = 2, borderOpacity = 100;
    COLORREF borderColor = RGB(20, 150, 255);
    int cutStyle = 0, cutOpacity = 30;
    COLORREF cutColor = RGB(190, 30, 30);
    bool cutEdges = false;
    std::array<CursorChoice, 5> cursors{{{CursorStyle::Cross, {}},
                                         {CursorStyle::SizeAll, {}},
                                         {CursorStyle::SizeNS, {}},
                                         {CursorStyle::SizeWE, {}},
                                         {CursorStyle::SizeAll, {}}}};
    bool operator==(const InteractionStyle &) const = default;
};
inline InteractionStyle NormalizeInteractionStyle(InteractionStyle s) {
    if (s.defaultShape != DefaultShape::Ellipse && s.defaultShape != DefaultShape::Line)
        s.defaultShape = DefaultShape::Rectangle;
    s.borderWidth = std::clamp(s.borderWidth, 1, 6);
    s.borderOpacity = std::clamp(s.borderOpacity, 0, 100);
    s.cutStyle = std::clamp(s.cutStyle, 0, 3);
    s.cutOpacity = std::clamp(s.cutOpacity, 0, 100);
    for (auto &c : s.cursors)
        if (int(c.style) < 0 || int(c.style) > 6)
            c.style = CursorStyle::Arrow;
    return s;
}
} // namespace nskry
