#include "ui/shortcut_layout.h"
#include "nskry_native_controls.h"
#include "ui/ui_preferences.h"
#include "ui/settings/input_page.h"
#include "pch.h"
#include <commctrl.h>
#include <windowsx.h>
namespace nskry {
namespace {
std::wstring Text(HWND w) {
    std::wstring s(GetWindowTextLengthW(w) + 1, L'\0');
    GetWindowTextW(w, s.data(), int(s.size()));
    s.pop_back();
    return s;
}
UINT RecordedKey(WPARAM key, LPARAM flags) {
    if (key == VK_CONTROL)
        return flags & (1LL << 24) ? VK_RCONTROL : VK_LCONTROL;
    if (key == VK_MENU)
        return flags & (1LL << 24) ? VK_RMENU : VK_LMENU;
    if (key == VK_SHIFT) {
        const auto physical = MapVirtualKeyW(UINT((flags >> 16) & 255), MAPVK_VSC_TO_VK_EX);
        return physical ? physical : VK_LSHIFT;
    }
    return UINT(key);
}
} // namespace
InputPage::InputPage(HWND parent, std::vector<ShortcutDefinition> definitions, std::function<void(bool)> recording)
    : m_recordState(std::move(recording)) {
    static std::once_flag once;
    std::call_once(once, [] {
        WNDCLASSW c{};
        c.lpfnWndProc = Proc;
        c.hInstance = GetModuleHandleW(nullptr);
        c.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        c.hbrBackground = HBRUSH(COLOR_WINDOW + 1);
        c.lpszClassName = L"NskryInputPage";
        RegisterClassW(&c);
    });
    const DWORD style = WS_CHILD | WS_CLIPCHILDREN | WS_VSCROLL;
    m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"NskryInputPage", L"", style, 0, 0, 10, 10, parent,
                             nullptr, GetModuleHandleW(nullptr), this);
    auto create = [&](const wchar_t *cls, const std::wstring &text, DWORD style, int id) {
        HWND w = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, m_hwnd,
                                 HMENU(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(w, WM_SETFONT, WPARAM(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return w;
    };
    using namespace shortcut_layout;
    m_empty = create(L"STATIC", UiText(L"No matching shortcuts", L"没有匹配的快捷键"), SS_CENTER, 0);
    for (auto group : {Global, Selection, Annotation, Editor, Plugin}) {
        std::wstring last;
        bool first = true;
        for (const auto& def : definitions) {
            if ((def.pluginId.empty() ? Category(def.id) : Plugin) != group) continue;
            if (first || last != def.pluginId) {
                first = false;
                last = def.pluginId;
                std::wstring title = Title(group, DesktopUiChinese());
                if (!def.pluginName.empty()) title += L"  ·  " + def.pluginName;
                m_headings.push_back({create(L"STATIC", title, SS_NOPREFIX | SS_ENDELLIPSIS, 0),
                                      0, m_rows.size(), title});
            }
            m_rows.push_back({def});
        }
    }
    Layout();
}
InputPage::~InputPage() {
    StopRecording();
    for (auto& row : m_rows) if (row.key) RemoveWindowSubclass(row.key, KeyProc, 1);
    if (m_hwnd)
        DestroyWindow(m_hwnd);
}
void InputPage::CreateRow(size_t i) {
    auto &row = m_rows[i];
    auto create = [&](const wchar_t *cls, const std::wstring &text, DWORD flags, int id) {
        HWND w = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | flags, 0, 0, 10, 10, m_hwnd,
                                 HMENU(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(w, WM_SETFONT, WPARAM(m_font ? m_font : GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return w;
    };
    row.label = create(L"STATIC", row.definition.label, SS_NOPREFIX, 0);
    const auto& value = m_values.try_emplace(row.definition.id, row.definition.defaultShortcut).first->second;
    row.display = create(L"BUTTON", value.empty() ? UiText(L"Not set", L"未设置") : value, BS_PUSHBUTTON | WS_TABSTOP, 10000);
    row.edit = create(L"EDIT", value, WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 30000);
    SetWindowSubclass(row.edit, EditProc, i, DWORD_PTR(this));
    row.type = create(L"BUTTON", UiText(L"Type", L"输入"), BS_PUSHBUTTON | WS_TABSTOP, 10001);
    row.remove = create(L"BUTTON", UiText(L"Clear", L"清除"), BS_PUSHBUTTON | WS_TABSTOP, 10002);
    for (auto button : {row.display, row.type, row.remove})
        SetWindowLongPtrW(button, GWLP_USERDATA, LONG_PTR(i + 1));
    const auto theme = DesktopUiPreferences().theme;
    native_controls::StyleField(row.edit, theme, DesktopHighContrast());
    desktop_style::StyleButton(row.display, theme);
    desktop_style::StyleButton(row.type, theme);
    desktop_style::StyleButton(row.remove, theme);
}
void InputPage::ReleaseRow(size_t i) {
    TypeDone(i);
    auto &r = m_rows[i];
    for (HWND w : {r.label, r.display, r.edit, r.type, r.remove})
        if (w)
            DestroyWindow(w);
    r.label = r.display = r.edit = r.type = r.remove = nullptr;
}
void InputPage::Load(const UserSettings &settings) {
    StopRecording();
    m_values = settings.shortcuts;
    m_filterDirty = true;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        auto &row = m_rows[i];
        if (!m_values.contains(row.definition.id))
            m_values[row.definition.id] = row.definition.defaultShortcut;
        const auto &value = m_values[row.definition.id];
        UpdateKey(row);
        if (!row.edit) continue;
        if (Text(row.edit) != value) SetWindowTextW(row.edit, value.c_str());
        ShowWindow(row.edit, SW_HIDE);
        ShowWindow(row.display, SW_SHOW);
    }
    Layout();
}
void InputPage::Draft(UserSettings &settings) const {
    settings.shortcuts = m_values;
    for (const auto &row : m_rows)
        if (row.edit && (::GetWindowLongPtrW(row.edit, GWL_STYLE) & WS_VISIBLE))
            settings.shortcuts[row.definition.id] = Text(row.edit);
    if (const auto it = settings.shortcuts.find(L"core.capture"); it != settings.shortcuts.end())
        settings.captureShortcut = it->second;
    if (const auto it = settings.shortcuts.find(L"core.exit"); it != settings.shortcuts.end())
        settings.exitShortcut = it->second;
}

void InputPage::Store(UserSettings &settings) {
    StopRecording();
    for (size_t i = 0; i < m_rows.size(); ++i)
        TypeDone(i);
    Draft(settings);
}
void InputPage::TypeDone(size_t i) {
    if (i >= m_rows.size())
        return;
    auto &row = m_rows[i];
    if (row.edit && (GetWindowLongPtrW(row.edit, GWL_STYLE) & WS_VISIBLE)) {
        m_values[row.definition.id] = Text(row.edit);
        ::PostMessageW(::GetParent(m_hwnd), WM_NSKRY_SETTINGS_DIRTY, 0, 0);
        UpdateKey(row);
        ShowWindow(row.edit, SW_HIDE);
        ShowWindow(row.display, SW_SHOW);
    }
}
void InputPage::StopRecording(bool accept) {
    if (m_recording < 0)
        return;
    const auto i = size_t(m_recording);
    m_recording = -1;
    auto &row = m_rows[i];
    if (accept) {
        m_values[row.definition.id] = m_recorder.Text(row.definition.kind == input::Kind::Wheel);
        ::PostMessageW(::GetParent(m_hwnd), WM_NSKRY_SETTINGS_DIRTY, 0, 0);
    }
    UpdateKey(row);
    m_inline = nullptr;
    if (m_recordState)
        m_recordState(false);
    m_recorder.Reset();
}
void InputPage::BeginRecord(size_t i) {
    if (m_recording == int(i)) {
        StopRecording();
        return;
    }
    StopRecording();
    for (size_t j = 0; j < m_rows.size(); ++j)
        TypeDone(j);
    m_recording = int(i);
    m_recorder.Reset();
    SetWindowTextW(m_inline ? m_inline : m_rows[i].display, UiText(L"Press keys…", L"请按快捷键…"));
    if (m_recordState)
        m_recordState(true);
    SetFocus(m_inline ? m_inline : m_hwnd);
}
void InputPage::UpdateKey(Row& row) {
    const auto& value = m_values.at(row.definition.id);
    for (auto button : {row.display, row.key})
        if (button) SetWindowTextW(button, value.empty() ? UiText(L"Not set", L"未设置") : value.c_str());
}
void InputPage::BindKey(HWND button, const std::wstring& id) {
    for (auto& row : m_rows) if (row.definition.id == id) {
        row.key = button;
        SetWindowSubclass(button, KeyProc, 1, DWORD_PTR(this));
        return;
    }
}
bool InputPage::StartInline(HWND button) {
    for (size_t i = 0; i < m_rows.size(); ++i) if (button && m_rows[i].key == button) {
        if (m_inline == button) StopRecording();
        else {
            StopRecording();
            m_inline = button;
            BeginRecord(i);
        }
        return true;
    }
    return false;
}
LRESULT CALLBACK InputPage::KeyProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref) {
    auto self = reinterpret_cast<InputPage*>(ref);
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(w, KeyProc, id);
    if (self->m_inline == w) {
        if (msg == WM_KILLFOCUS) self->StopRecording();
        if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN || msg == WM_KEYUP || msg == WM_SYSKEYUP)
            return self->Handle(msg, wp, lp);
    }
    return DefSubclassProc(w, msg, wp, lp);
}
void InputPage::Filter(std::wstring_view query) {
    StopRecording();
    m_query = query;
    m_filterDirty = true;
    m_scroll = 0;
    Layout();
}
void InputPage::Reflow() {
    m_filterDirty = false;
    int yNext = 4;
    using shortcut_layout::Matches;
    for (size_t h = 0; h < m_headings.size(); ++h) {
        auto& heading = m_headings[h];
        const auto end = h + 1 < m_headings.size() ? m_headings[h + 1].rowsBefore : m_rows.size();
        heading.y = -1;
        const bool all = Matches(heading.title, m_query);
        for (size_t i = heading.rowsBefore; i < end; ++i) {
            auto& row = m_rows[i];
            row.y = -1;
            if (!all && !Matches(row.definition.label, m_query) &&
                (!m_values.contains(row.definition.id) || !Matches(m_values.at(row.definition.id), m_query))) continue;
            if (heading.y < 0) {
                heading.y = yNext;
                yNext += 30;
            }
            row.y = yNext;
            yNext += 42 + m_extraRowHeight;
        }
        if (heading.y >= 0) yNext += 12;
    }
    m_height = yNext;
}
void InputPage::Layout() {
    RECT r{};
    GetClientRect(m_hwnd, &r);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const int units = dpi ? dpi : 96;
    const auto move = [units](HWND control, HWND, int x, int y, int w, int h, UINT flags) {
        const auto scale = [units](int n) { return ::MulDiv(n, units, 96); };
        ::SetWindowPos(control, nullptr, scale(x), scale(y), scale(w), scale(h), flags | SWP_NOCOPYBITS | SWP_NOREDRAW);
    };
    r.right = ::MulDiv(r.right, 96, units);
    r.bottom = ::MulDiv(r.bottom, 96, units);
    if (r.right <= 10 || r.bottom <= 10) return;
    const int w = (std::max)(150L, r.right);
    const int extra = w < 490 ? 32 : 0;
    if (extra != m_extraRowHeight || m_filterDirty) {
        m_extraRowHeight = extra;
        Reflow();
    }
    {
        m_scroll = std::clamp(m_scroll, 0, (std::max)(0, m_height - static_cast<int>(r.bottom)));
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, (std::max)(0, m_height - 1),
                        UINT((std::max)(0L, r.bottom)), m_scroll};
        SetScrollInfo(m_hwnd, SB_VERT, &info, TRUE);
    }
    constexpr UINT flags = SWP_NOZORDER | SWP_NOACTIVATE;
    move(m_empty, nullptr, 0, 24, w, 28, flags | (m_height == 4 ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    for (const auto& h : m_headings)
        move(h.hwnd, nullptr, 4, h.y - m_scroll, (std::max)(1, w - 8), 24,
             flags | (h.y < 0 ? SWP_HIDEWINDOW : SWP_SHOWWINDOW));
    for (size_t i = 0; i < m_rows.size(); ++i) {
        auto& row = m_rows[i];
        const int y = RowTop(i) - m_scroll;
        if (row.y < 0 || y + 42 + m_extraRowHeight < 0 || y > r.bottom + 32) {
            if (row.label) ReleaseRow(i);
            continue;
        }
        const bool created = !row.display;
        if (created) CreateRow(i);
        const UINT show = created ? SWP_SHOWWINDOW : 0;
        const int keyWidth = m_extraRowHeight ? (std::min)(184, w - 124) : 174;
        const int keyX = m_extraRowHeight ? 4 : w - keyWidth - 122;
        const int line = y + m_extraRowHeight;
        move(row.label, nullptr, 4, y + 5, m_extraRowHeight ? w - 8 : keyX - 12, m_extraRowHeight ? 27 : 37, flags | show);
        move(row.display, nullptr, keyX, line, keyWidth, 32, flags | show);
        move(row.edit, nullptr, keyX, line, keyWidth, 32, flags);
        move(row.type, nullptr, keyX + keyWidth + 6, line, 52, 32, flags | show);
        move(row.remove, nullptr, keyX + keyWidth + 64, line, 52, 32, flags | show);
    }
    // Moving many siblings individually can copy an overlapping neighbour's pixels.
    // Invalidate the final arrangement once, including newly exposed background.
    RedrawWindow(m_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}
void InputPage::Scroll(int offset) {
    StopRecording();
    RECT r{};
    GetClientRect(m_hwnd, &r);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const int units = dpi ? dpi : 96;
    r.right = ::MulDiv(r.right, 96, units);
    r.bottom = ::MulDiv(r.bottom, 96, units);
    const int next = std::clamp(offset, 0, (std::max)(0, m_height - int(r.bottom)));
    if (next == m_scroll) return;
    m_scroll = next;
    Layout();
}
void InputPage::EnsureVisible(HWND control) {
    if (!control || ::GetParent(control) != m_hwnd) return;
    RECT bounds{}, client{};
    ::GetWindowRect(control, &bounds);
    ::MapWindowPoints(HWND_DESKTOP, m_hwnd, reinterpret_cast<POINT*>(&bounds), 2);
    ::GetClientRect(m_hwnd, &client);
    const int delta = bounds.top < 0 ? bounds.top : bounds.bottom > client.bottom ? bounds.bottom - client.bottom : 0;
    if (delta) Scroll(m_scroll + ::MulDiv(delta, 96, ::GetDpiForWindow(m_hwnd)));
}

void InputPage::SetHeadingFont(HFONT font) {
    for (const auto& heading : m_headings)
        ::SendMessageW(heading.hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}

void InputPage::Jump(const std::wstring &id) {
    for (size_t i = 0; i < m_rows.size(); ++i)
        if (m_rows[i].definition.id == id) {
            Scroll(RowTop(i) - 16);
            if (m_flashRow >= 0 && m_rows[m_flashRow].label)
                InvalidateRect(m_rows[m_flashRow].label, nullptr, TRUE);
            m_flashRow = int(i);
            m_flashPhase = 0;
            SetTimer(m_hwnd, 1, 220, nullptr);
            InvalidateRect(m_rows[i].label, nullptr, TRUE);
            return;
        }
}
LRESULT CALLBACK InputPage::Proc(HWND w, UINT m, WPARAM p, LPARAM l) {
    if (m == WM_NCCREATE)
        SetWindowLongPtrW(w, GWLP_USERDATA, LONG_PTR(reinterpret_cast<CREATESTRUCTW *>(l)->lpCreateParams));
    auto self = reinterpret_cast<InputPage *>(GetWindowLongPtrW(w, GWLP_USERDATA));
    if (self && m == WM_NCCREATE)
        self->m_hwnd = w;
    if (self && m == WM_NCDESTROY) {
        self->StopRecording();
        SetWindowLongPtrW(w, GWLP_USERDATA, 0);
        self->m_hwnd = nullptr;
        return DefWindowProcW(w, m, p, l);
    }
    return self ? self->Handle(m, p, l) : DefWindowProcW(w, m, p, l);
}
LRESULT CALLBACK InputPage::EditProc(HWND w, UINT m, WPARAM p, LPARAM l, UINT_PTR id, DWORD_PTR ref) {
    auto self = reinterpret_cast<InputPage *>(ref);
    if (m == WM_KEYDOWN && p == VK_RETURN) {
        self->TypeDone(id);
        SetFocus(self->m_hwnd);
        return 0;
    }
    if (m == WM_KILLFOCUS)
        self->TypeDone(id);
    if (m == WM_NCDESTROY)
        RemoveWindowSubclass(w, EditProc, id);
    return DefSubclassProc(w, m, p, l);
}
LRESULT InputPage::Handle(UINT m, WPARAM p, LPARAM l) {
    switch (m) {
    case WM_SETFONT: m_font = reinterpret_cast<HFONT>(p); return 0;
    case WM_SIZE:
        Layout();
        return 0;
    case WM_MOUSEWHEEL:
        if (m_recording >= 0 && m_rows[m_recording].definition.kind == input::Kind::Wheel) {
            StopRecording(true);
            return 0;
        }
        Scroll(m_scroll - GET_WHEEL_DELTA_WPARAM(p) / WHEEL_DELTA * 100);
        return 0;
    case WM_VSCROLL: {
        SCROLLINFO s{sizeof(s), SIF_ALL};
        GetScrollInfo(m_hwnd, SB_VERT, &s);
        int pos = m_scroll;
        switch (LOWORD(p)) {
        case SB_LINEUP:
            pos -= 40;
            break;
        case SB_LINEDOWN:
            pos += 40;
            break;
        case SB_PAGEUP:
            pos -= int(s.nPage);
            break;
        case SB_PAGEDOWN:
            pos += int(s.nPage);
            break;
        case SB_THUMBPOSITION:
        case SB_THUMBTRACK:
            pos = s.nTrackPos;
            break;
        }
        Scroll(pos);
        return 0;
    }
    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (m_recording >= 0) {
            m_recorder.Down(RecordedKey(p, l));
            SetWindowTextW(m_inline ? m_inline : m_rows[m_recording].display,
                           m_recorder.Text(m_rows[m_recording].definition.kind == input::Kind::Wheel).c_str());
            return 0;
        }
        break;
    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (m_recording >= 0) {
            if (m_recorder.Up(RecordedKey(p, l)))
                StopRecording(true);
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        StopRecording();
        break;
    case WM_SHOWWINDOW:
        if (!p)
            StopRecording();
        break;
    case WM_COMMAND: {
        if (HIWORD(p) == EN_CHANGE) ::PostMessageW(::GetParent(m_hwnd), WM_NSKRY_SETTINGS_DIRTY, 0, 0);
        // WM_COMMAND carries only a 16-bit control ID. Store the full row index on
        // the sender instead, so a large plugin catalog cannot alias another row.
        const HWND sender = HWND(l);
        const int id = LOWORD(p), action = id - 10000;
        const LONG_PTR stored = sender ? GetWindowLongPtrW(sender, GWLP_USERDATA) : 0;
        const size_t index = stored > 0 ? size_t(stored - 1) : m_rows.size();
        if (id >= 10000 && id <= 10002 && index < m_rows.size() && HIWORD(p) == BN_CLICKED &&
            GetParent(sender) == m_hwnd &&
            sender == (action == 0   ? m_rows[index].display
                       : action == 1 ? m_rows[index].type
                                     : m_rows[index].remove)) {
            if (action == 0)
                BeginRecord(index);
            else {
                StopRecording();
                auto &row = m_rows[index];
                if (action == 1) {
                    SetWindowTextW(row.edit, m_values[row.definition.id].c_str());
                    ShowWindow(row.display, SW_HIDE);
                    ShowWindow(row.edit, SW_SHOW);
                    SetFocus(row.edit);
                    SendMessageW(row.edit, EM_SETSEL, 0, -1);
                }
                if (action == 2) {
                    ShowWindow(row.edit, SW_HIDE);
                    m_values[row.definition.id].clear();
                    ::PostMessageW(::GetParent(m_hwnd), WM_NSKRY_SETTINGS_DIRTY, 0, 0);
                    UpdateKey(row);
                    ShowWindow(row.display, SW_SHOW);
                }
            }
            return 0;
        }
        break;
    }
    case WM_TIMER:
        if (p == 1) {
            const HWND label = m_flashRow >= 0 ? m_rows[m_flashRow].label : nullptr;
            ++m_flashPhase;
            if (m_flashPhase >= 4) {
                KillTimer(m_hwnd, 1);
                m_flashRow = -1;
            }
            if (label)
                InvalidateRect(label, nullptr, TRUE);
        }
        return 0;
    case WM_ERASEBKGND: {
        RECT client{};
        ::GetClientRect(m_hwnd, &client);
        const auto dc = reinterpret_cast<HDC>(p);
        ::SetDCBrushColor(dc, GetDesktopPalette().window);
        ::FillRect(dc, &client, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
        return TRUE;
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORSTATIC: {
        const auto palette = GetDesktopPalette();
        if (m_flashRow >= 0 && (m_flashPhase % 2) == 0 && HWND(l) == m_rows[m_flashRow].label) {
            SetTextColor(HDC(p), palette.onAccent);
            SetBkColor(HDC(p), palette.accent);
            SetDCBrushColor(HDC(p), palette.accent);
            return LRESULT(GetStockObject(DC_BRUSH));
        }
        const COLORREF background = m == WM_CTLCOLOREDIT ? palette.panel : palette.window;
        SetTextColor(HDC(p), palette.text);
        SetBkColor(HDC(p), background);
        SetDCBrushColor(HDC(p), background);
        return LRESULT(GetStockObject(DC_BRUSH));
    }
    }
    return DefWindowProcW(m_hwnd, m, p, l);
}
} // namespace nskry
