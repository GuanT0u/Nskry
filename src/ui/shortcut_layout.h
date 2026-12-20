#pragma once
#include <string_view>
#include <windows.h>

namespace nskry::shortcut_layout {
enum Group { Global, Selection, Annotation, Editor, Plugin };
inline Group Category(std::wstring_view id) {
    if (id.starts_with(L"plugin.")) return Plugin;
    if (id == L"core.capture" || id == L"core.monitor" || id == L"core.exit") return Global;
    if (id.starts_with(L"core.editor.")) return Editor;
    if (id.starts_with(L"core.text.") || id.starts_with(L"core.annotation.") ||
        id == L"core.undo" || id == L"core.redo") return Annotation;
    return Selection;
}
inline const wchar_t* Title(Group group, bool zh) {
    constexpr const wchar_t* en[] = {L"Global", L"Selection", L"Annotation", L"Editor", L"Plugins"};
    constexpr const wchar_t* cn[] = {L"全局", L"框选", L"标注", L"编辑器", L"插件"};
    return zh ? cn[group] : en[group];
}
inline const wchar_t* PluginNameZh(std::wstring_view id) {
    if (id.starts_with(L"plugin.nskry-ocr.")) return L"文字识别";
    if (id.starts_with(L"plugin.nskry-scroll.")) return L"长截图";
    if (id.starts_with(L"plugin.nskry-qr.")) return L"二维码";
    if (id.starts_with(L"plugin.nskry-editor.")) return L"扩展编辑器";
    if (id.starts_with(L"plugin.nskry-record.")) return L"录屏";
    if (id.starts_with(L"plugin.nskry-translate.")) return L"翻译";
    return L"";
}
inline bool Matches(std::wstring_view text, std::wstring_view query) {
    return query.empty() || (!text.empty() && FindStringOrdinal(FIND_FROMSTART, text.data(),
        int(text.size()), query.data(), int(query.size()), TRUE) >= 0);
}
} // namespace nskry::shortcut_layout
