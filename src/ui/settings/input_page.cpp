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
InputPage::InputPage(HWND parent, std::vector<ShortcutDefinition> definitions, bool jumps,
                     std::function<void(bool)> recording, std::function<void(const std::wstring &)> navigate)
    : m_jumps(jumps), m_recordState(std::move(recording)), m_navigate(std::move(navigate)) {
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
    const DWORD style = WS_CHILD | WS_CLIPCHILDREN | (m_jumps ? 0 : WS_VSCROLL);
    m_hwnd = CreateWindowExW(WS_EX_CONTROLPARENT, L"NskryInputPage", L"", style, 0, 0, 10, 10, parent,
                             nullptr, GetModuleHandleW(nullptr), this);
    auto create = [&](const wchar_t *cls, const std::wstring &text, DWORD style, int id) {
        HWND w = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | style, 0, 0, 10, 10, m_hwnd,
                                 HMENU(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(w, WM_SETFONT, WPARAM(GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return w;
    };
    int y = 8;
    const auto belongs = [jumps](const ShortcutDefinition& definition, int section) {
        const int group = definition.pluginId.empty() ? 0 : definition.official ? 1 : 2;
        return group == section && (!jumps || definition.generalJump);
    };
    for (int section = 0; section < 3; ++section) {
        if (std::none_of(definitions.begin(), definitions.end(), [&](const auto& row) { return belongs(row, section); }))
            continue;
        m_headings.push_back({create(L"STATIC",
                                     section == 0   ? UiText(L"General / Core", L"常规／核心")
                                     : section == 1 ? UiText(L"Official plugin profiles", L"官方插件")
                                                    : UiText(L"Third-party plugins", L"第三方插件"),
                                     0, 0),
                              y, m_rows.size()});
        y += 32;
        std::wstring last;
        for (auto &definition : definitions) {
            if (!belongs(definition, section))
                continue;
            if (!definition.pluginId.empty() && last != definition.pluginId) {
                last = definition.pluginId;
                m_headings.push_back({create(L"STATIC", definition.pluginName, 0, 0), y, m_rows.size()});
                y += 26;
            }
            Row row;
            row.definition = definition;
            row.y = y;
            m_rows.push_back(std::move(row));
            y += 52;
        }
        y += 10;
    }
    m_height = m_baseHeight = y;
    Layout();
}
InputPage::~InputPage() {
    StopRecording();
    if (m_hwnd)
        DestroyWindow(m_hwnd);
}
void InputPage::CreateRow(size_t i) {
    auto &row = m_rows[i];
    auto create = [&](const wchar_t *cls, const std::wstring &text, DWORD flags, int id) {
        HWND w = CreateWindowExW(0, cls, text.c_str(), WS_CHILD | WS_VISIBLE | flags, 0, 0, 10, 10, m_hwnd,
                                 HMENU(INT_PTR(id)), nullptr, nullptr);
        SendMessageW(w, WM_SETFONT, WPARAM(m_font ? m_font : GetStockObject(DEFAULT_GUI_FONT)), FALSE);
        return w;
    };
    if (!m_jumps) {
        row.label = create(L"STATIC", row.definition.label, SS_NOPREFIX, 0);
        const auto &value = m_values.try_emplace(row.definition.id, row.definition.defaultShortcut).first->second;
        row.display = create(L"STATIC", value.empty() ? UiText(L"Not set", L"未设置") : value, SS_CENTERIMAGE, 0);
    }
    row.record = create(L"BUTTON", m_jumps ? UiText(L"Shortcut · ", L"快捷键 · ") + row.definition.label : UiText(L"Record", L"录制"),
                        BS_PUSHBUTTON | WS_TABSTOP, 10000);
    SetWindowLongPtrW(row.record, GWLP_USERDATA, LONG_PTR(i + 1));
    if (!m_jumps) {
        row.edit = create(L"EDIT", m_values.at(row.definition.id), WS_BORDER | ES_AUTOHSCROLL | WS_TABSTOP, 30000);
        ShowWindow(row.edit, SW_HIDE);
        SetWindowSubclass(row.edit, EditProc, i, DWORD_PTR(this));
        row.type = create(L"BUTTON", UiText(L"Type", L"输入"), BS_PUSHBUTTON | WS_TABSTOP, 10001);
        row.remove = create(L"BUTTON", UiText(L"Delete", L"删除"), BS_PUSHBUTTON | WS_TABSTOP, 10002);
        SetWindowLongPtrW(row.type, GWLP_USERDATA, LONG_PTR(i + 1));
        SetWindowLongPtrW(row.remove, GWLP_USERDATA, LONG_PTR(i + 1));
    }
    const auto theme = DesktopUiPreferences().theme;
    desktop_style::StyleButton(row.record, theme);
    desktop_style::StyleButton(row.type, theme);
    desktop_style::StyleButton(row.remove, theme);
}
void InputPage::ReleaseRow(size_t i) {
    TypeDone(i);
    auto &r = m_rows[i];
    for (HWND w : {r.label, r.display, r.edit, r.record, r.type, r.remove})
        if (w)
            DestroyWindow(w);
    r.label = r.display = r.edit = r.record = r.type = r.remove = nullptr;
}
void InputPage::Load(const UserSettings &settings) {
    StopRecording();
    m_values = settings.shortcuts;
    for (size_t i = 0; i < m_rows.size(); ++i) {
        auto &row = m_rows[i];
        if (!m_values.contains(row.definition.id))
            m_values[row.definition.id] = row.definition.defaultShortcut;
        const auto &value = m_values[row.definition.id];
        SetWindowTextW(row.display, value.empty() ? UiText(L"Not set", L"未设置") : value.c_str());
        SetWindowTextW(row.edit, value.c_str());
        ShowWindow(row.edit, SW_HIDE);
        if (!m_jumps)
            ShowWindow(row.display, SW_SHOW);
    }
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
        SetWindowTextW(row.display,
                       m_values[row.definition.id].empty() ? UiText(L"Not set", L"未设置") : m_values[row.definition.id].c_str());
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
    const auto &value = m_values[row.definition.id];
    SetWindowTextW(row.display, value.empty() ? UiText(L"Not set", L"未设置") : value.c_str());
    SetWindowTextW(row.record, UiText(L"Record", L"录制"));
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
    SetWindowTextW(m_rows[i].record, UiText(L"Cancel", L"取消"));
    SetWindowTextW(m_rows[i].display, UiText(L"Press keys...", L"请按快捷键…"));
    if (m_recordState)
        m_recordState(true);
    SetFocus(m_hwnd);
}
void InputPage::Layout() {
    RECT r{};
    GetClientRect(m_hwnd, &r);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const int units = dpi ? dpi : 96;
    const auto move = [units](HWND control, HWND, int x, int y, int w, int h, UINT flags) {
        const auto scale = [units](int n) { return ::MulDiv(n, units, 96); };
        ::SetWindowPos(control, nullptr, scale(x), scale(y), scale(w), scale(h), flags);
    };
    r.right = ::MulDiv(r.right, 96, units);
    r.bottom = ::MulDiv(r.bottom, 96, units);
    const int w = r.right;
    m_extraRowHeight = !m_jumps && w < 616 ? 30 : 0;
    m_height = m_baseHeight + static_cast<int>(m_rows.size()) * m_extraRowHeight;
    if (!m_jumps) {
        m_scroll = std::clamp(m_scroll, 0, (std::max)(0, m_height - static_cast<int>(r.bottom)));
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS, 0, (std::max)(0, m_height - 1),
                        UINT((std::max)(0L, r.bottom)), m_scroll};
        SetScrollInfo(m_hwnd, SB_VERT, &info, TRUE);
    }
    for (auto h : m_headings)
        move(h.hwnd, nullptr, 8, h.y + static_cast<int>(h.rowsBefore) * m_extraRowHeight - m_scroll, (std::max)(1, w - 16), 24, SWP_NOZORDER | SWP_NOACTIVATE);
    for (size_t i = 0; i < m_rows.size(); ++i) {
        auto &row = m_rows[i];
        const int top = RowTop(i);
        const bool visible = m_jumps || (top + 52 + m_extraRowHeight >= m_scroll && top <= m_scroll + r.bottom + 52);
        if (!visible) {
            if (row.label)
                ReleaseRow(i);
            continue;
        }
        if (!row.record)
            CreateRow(i);
        const int y = top - m_scroll;
        if (m_jumps) {
            move(row.record, nullptr, 16, y, (std::max)(1, w - 32), 34, SWP_NOZORDER | SWP_NOACTIVATE);
        } else {
            const bool compact = m_extraRowHeight != 0;
            const int labelW = compact ? w - 16 : (std::max)(140, w - 470);
            const int valueX = compact ? 8 : labelW + 14;
            const int commandY = compact ? y + 38 : y;
            const int buttonWidth = compact ? (std::max)(42, (w - 104) / 3) : 72;
            const int valueW = compact ? (std::max)(58, w - 32 - 3 * buttonWidth) : 170;
            const int buttonsX = valueX + valueW + 6;
            move(row.label, nullptr, 8, y, labelW, compact ? 38 : 44, SWP_NOZORDER | SWP_NOACTIVATE);
            for (HWND c : {row.display, row.edit})
                move(c, nullptr, valueX, commandY, valueW, 32, SWP_NOZORDER | SWP_NOACTIVATE);
            move(row.record, nullptr, buttonsX, commandY, buttonWidth, 32, SWP_NOZORDER | SWP_NOACTIVATE);
            move(row.type, nullptr, buttonsX + buttonWidth + 4, commandY, buttonWidth, 32, SWP_NOZORDER | SWP_NOACTIVATE);
            move(row.remove, nullptr, buttonsX + 2 * (buttonWidth + 4), commandY, buttonWidth, 32, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
    InvalidateRect(m_hwnd, nullptr, FALSE);
}
void InputPage::Scroll(int offset) {
    StopRecording();
    RECT r{};
    GetClientRect(m_hwnd, &r);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const int units = dpi ? dpi : 96;
    r.right = ::MulDiv(r.right, 96, units);
    r.bottom = ::MulDiv(r.bottom, 96, units);
    m_scroll = std::clamp(offset, 0, (std::max)(0, m_height - int(r.bottom)));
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
        if (m_jumps) Layout();
        else Scroll(m_scroll);
        return 0;
    case WM_MOUSEWHEEL:
        if (m_jumps) break;
        if (m_recording >= 0 && m_rows[m_recording].definition.kind == input::Kind::Wheel) {
            StopRecording(true);
            return 0;
        }
        Scroll(m_scroll - GET_WHEEL_DELTA_WPARAM(p) / WHEEL_DELTA * 100);
        return 0;
    case WM_VSCROLL: {
        if (m_jumps) break;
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
            SetWindowTextW(m_rows[m_recording].display,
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
            sender == (action == 0   ? m_rows[index].record
                       : action == 1 ? m_rows[index].type
                                     : m_rows[index].remove)) {
            if (m_jumps) {
                if (m_navigate)
                    m_navigate(m_rows[index].definition.id);
                return 0;
            }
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
                    SetWindowTextW(row.display, UiText(L"Not set", L"未设置"));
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
