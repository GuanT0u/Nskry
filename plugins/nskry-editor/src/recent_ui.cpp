#include "recent_composition.h"
#include "nskry_ui_preferences.h"
#include "../../common/native_ui.h"
#include <map>

namespace studio::recent {
namespace {
using namespace nskry::plugin_ui;
struct Panel {
    HWND w{}, list{};
    bool *skip{}, *applied{};
    std::wstring current;
    bool paused{};
    Options original;
    std::vector<Entry> items;
    std::map<std::wstring, Thumbnail> covers;
    std::wstring selected;
    std::vector<std::wstring> Selection() {
        std::vector<std::wstring> ids;
        for (size_t i = 0; i < items.size(); ++i)
            if (SendMessageW(list, LB_GETSEL, i, 0) > 0)
                ids.push_back(items[i].id);
        return ids;
    }
    void Update() {
        auto ids = Selection();
        auto n = ids.size();
        for (auto id : {IDOK, 114, 116, 117, 118})
            EnableWindow(GetDlgItem(w, id), n == 1);
        for (auto id : {120, 121})
            EnableWindow(GetDlgItem(w, id), n >= 2 && n <= 32);
        EnableWindow(GetDlgItem(w, 122), n == 2);
        auto row = std::find_if(items.begin(), items.end(),
                                [&](const Entry &e) { return n == 1 && e.id == ids.front(); });
        SetDlgItemTextW(w, 116, row == items.end() ? L"" : row->name.c_str());
        SetDlgItemTextW(w, 118,
                        row != items.end() && row->pinned ? Text(L"Unpin", L"取消固定") : Text(L"Pin", L"固定"));
        SetDlgItemTextW(w, 123, (std::to_wstring(n) + Text(L" selected", L" 项已选")).c_str());
    }
    void Reload(std::wstring focus = {}) {
        SendMessageW(list, LB_RESETCONTENT, 0, 0);
        covers.clear();
        items = List();
        std::stable_partition(items.begin(), items.end(), [](const Entry &e) { return e.pinned; });
        size_t index = 0;
        for (auto &e : items) {
            if (e.id == focus)
                index = &e - items.data();
            SendMessageW(list, LB_ADDSTRING, 0,
                         reinterpret_cast<LPARAM>(e.name.empty() ? e.id.c_str() : e.name.c_str()));
        }
        for (auto id : {IDOK, 114, 112})
            EnableWindow(GetDlgItem(w, id), !items.empty());
        ShowWindow(GetDlgItem(w, 113), items.empty() ? SW_SHOW : SW_HIDE);
        ShowWindow(list, items.empty() ? SW_HIDE : SW_SHOW);
        if (!items.empty()) {
            SendMessageW(list, LB_SETSEL, TRUE, index);
            SendMessageW(list, LB_SETCARETINDEX, index, FALSE);
            SendMessageW(list, LB_SETANCHORINDEX, index, 0);
        }
        Update();
    }
    void Init() {
        list = GetDlgItem(w, 112);
        SetWindowTextW(w, Text(L"Recent edits · Nscry", L"最近编辑 · Nscry"));
        auto label = [&](int id, auto en, auto zh) { SetDlgItemTextW(w, id, Text(en, zh)); };
        label(101, L"Remember editor sessions", L"自动记录扩展编辑器会话");
        label(102, L"Skip this session", L"本次不记录");
        label(103,
              L"History includes originals under masks. Protected locally by your Windows account. Turning this "
              L"off keeps existing entries.",
              L"记录包含遮盖前的原图，仅保存在本机，使用当前 Windows 账户加密。关闭自动记录会保留已有历史。");
        label(104, L"Clear on normal Nscry exit after using the plugin",
              L"本次使用插件后，正常退出 Nscry 时清空历史");
        label(106, L"entries", L"条");
        label(110, L"days", L"天");
        label(111, L"Apply", L"应用设置");
        label(113, L"No recent edits", L"暂无最近编辑");
        label(117, L"Rename", L"重命名");
        label(119, L"Ctrl / Shift to select · One layer per snapshot, in list order",
              L"Ctrl / Shift 多选，按列表顺序将每条记录的成图作为独立图层");
        label(120, L"Join across", L"横向拼图");
        label(121, L"Join down", L"纵向拼图");
        label(122, L"Compare A/B", L"对比两张");
        SendDlgItemMessageW(w, 116, EM_SETLIMITTEXT, MaxName, 0);
        SendDlgItemMessageW(w, 116, EM_SETCUEBANNER, TRUE,
                            reinterpret_cast<LPARAM>(Text(L"Name · clear to reset", L"输入名称，留空恢复默认")));
        label(114, L"Delete", L"删除");
        label(115, L"Clear all", L"清空全部");
        label(IDOK, L"Open", L"打开");
        label(IDCANCEL, L"Close", L"关闭");
        original = Settings();
        if (paused)
            label(103,
                  L"Recording paused after a history change. Apply to resume. Originals under masks are included.",
                  L"历史状态已变更，记录已暂停。应用设置可恢复记录，记录包含遮盖前的原图。");
        CheckDlgButton(w, 101, original.enabled);
        CheckDlgButton(w, 104, original.clearOnExit);
        if (skip)
            CheckDlgButton(w, 102, *skip);
        else
            ShowWindow(GetDlgItem(w, 102), SW_HIDE);
        SetDlgItemInt(w, 105, original.count, FALSE);
        SetDlgItemInt(w, 107, original.megabytes, FALSE);
        SetDlgItemInt(w, 109, original.days, FALSE);
        UseMessageFont(w);
        nskry::native_controls::StyleWindow(w, preferences.theme, IDOK, 115);
        Reload();
    }
    bool Apply() {
        Options o = original;
        o.enabled = IsDlgButtonChecked(w, 101);
        o.clearOnExit = IsDlgButtonChecked(w, 104);
        o.count = GetDlgItemInt(w, 105, nullptr, FALSE);
        o.megabytes = GetDlgItemInt(w, 107, nullptr, FALSE);
        o.days = GetDlgItemInt(w, 109, nullptr, FALSE);
        if (!o.count || o.count > 100 || !o.megabytes || o.megabytes > 4096 || !o.days || o.days > 365) {
            MessageBoxW(
                w,
                Text(L"Use 1–100 entries, 1–4096 MiB and 1–365 days.", L"请输入 1–100 条、1–4096 MiB、1–365 天。"),
                L"Nscry", MB_ICONWARNING);
            return false;
        }
        if (o.enabled != original.enabled || o.clearOnExit != original.clearOnExit || o.count != original.count ||
            o.megabytes != original.megabytes || o.days != original.days) {
            Configure(o);
            original = Settings();
        }
        if (applied)
            *applied = true;
        if (skip)
            *skip = IsDlgButtonChecked(w, 102) == BST_CHECKED;
        return true;
    }
    void Action(int id) {
        if (id == IDCANCEL) {
            EndDialog(w, 0);
            return;
        }
        if (id == 111) {
            if (Apply())
                EndDialog(w, 111);
            return;
        }
        auto ids = Selection();
        if (id == IDOK || (id >= 120 && id <= 122)) {
            if (id == IDOK ? ids.size() != 1
                           : (ids.size() < 2 || ids.size() > 32 || (id == 122 && ids.size() != 2)))
                return;
            if (skip && IsDlgButtonChecked(w, 102) && std::find(ids.begin(), ids.end(), current) != ids.end()) {
                MessageBoxW(w,
                            Text(L"Skip removes this session. Deselect it or apply without opening.",
                                 L"本次不记录会删除当前副本。请取消选中该记录，或直接应用设置。"),
                            L"Nscry", MB_ICONINFORMATION);
                return;
            }
            if (!Apply())
                return;
            selected = Request(id == 120 ? Layout::Row : id == 121 ? Layout::Column : Layout::Overlay, ids);
            EndDialog(w, IDOK);
            return;
        }
        if (items.empty() || (id != 115 && ids.size() != 1))
            return;
        auto row = std::find_if(items.begin(), items.end(),
                                [&](const Entry &e) { return !ids.empty() && e.id == ids.front(); });
        if (id == 117 || id == 118) {
            if (id == 118) {
                if (row->pinned && MessageBoxW(w,
                                               Text(L"Unpin? Retention limits will apply immediately.",
                                                    L"取消固定后将立即按保留期限和条数清理，是否继续？"),
                                               L"Nscry", MB_YESNO | MB_DEFBUTTON2) != IDYES)
                    return;
                Pin(row->id, !row->pinned);
            } else {
                wchar_t value[MaxName + 1]{};
                GetDlgItemTextW(w, 116, value, MaxName + 1);
                std::wstring name = value;
                name.erase(0, name.find_first_not_of(L" "));
                name.erase(name.find_last_not_of(L" ") + 1);
                Rename(row->id, name);
            }
            Reload(ids.front());
            SetFocus(list);
        } else if (id == 114 || id == 115) {
            auto message =
                id == 114 ? Text(L"Delete this entry?", L"删除这条记录？")
                          : Text(L"Clear all edits, including pinned entries?", L"清空全部编辑记录，包括固定项？");
            if (MessageBoxW(w, message, L"Nscry", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) == IDYES) {
                if (id == 114)
                    Delete(ids.front());
                else
                    Clear();
                Reload();
            }
        }
    }
    void Draw(DRAWITEMSTRUCT &d) {
        if (d.itemID >= items.size())
            return;
        auto &e = items[d.itemID];
        auto dc = d.hDC;
        auto box = d.rcItem;
        auto pal = Colors(preferences.theme);
        bool active = d.itemState & ODS_SELECTED;
        FillRect(dc, &box, Brush(dc, active ? GetSysColor(COLOR_HIGHLIGHT) : pal.panel));
        auto [it, added] = covers.try_emplace(e.id);
        if (added && !Preview(e.id, it->second))
            it->second.fill(0xff888888);
        int h = box.bottom - box.top - 10, width = h * ThumbW / ThumbH;
        auto info = Format(ThumbW, ThumbH);
        StretchDIBits(dc, box.left + 6, box.top + 5, width, h, 0, 0, ThumbW, ThumbH, it->second.data(), &info,
                      DIB_RGB_COLORS, SRCCOPY);
        FILETIME utc{DWORD(e.time), DWORD(e.time >> 32)}, local{};
        SYSTEMTIME t{};
        FileTimeToLocalFileTime(&utc, &local);
        FileTimeToSystemTime(&local, &t);
        wchar_t line[96]{};
        swprintf_s(line, L"%04u-%02u-%02u    %02u:%02u:%02u     %.2f MiB", t.wYear, t.wMonth, t.wDay, t.wHour,
                   t.wMinute, t.wSecond, double(e.size) / 1048576);
        box.left += width + 20;
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, active ? GetSysColor(COLOR_HIGHLIGHTTEXT) : pal.text);
        auto title = (e.pinned ? Text(L"[Pinned] ", L"【固定】 ") : L"") +
                     (e.name.empty() ? std::wstring(Text(L"Untitled", L"未命名")) : e.name);
        RECT header = box;
        header.bottom = box.top + (box.bottom - box.top) / 2;
        header.top += 5;
        DrawTextW(dc, title.c_str(), -1, &header, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
        box.top = header.bottom;
        box.bottom -= 5;
        DrawTextW(dc, line, -1, &box, DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
    }
    static INT_PTR CALLBACK Proc(HWND w, UINT msg, WPARAM wp, LPARAM lp) {
        auto p = reinterpret_cast<Panel *>(GetWindowLongPtrW(w, DWLP_USER));
        try {
            switch (msg) {
            case WM_INITDIALOG:
                SetWindowLongPtrW(w, DWLP_USER, lp);
                p = reinterpret_cast<Panel *>(lp);
                p->w = w;
                p->Init();
                return TRUE;
            case WM_MEASUREITEM:
                reinterpret_cast<MEASUREITEMSTRUCT *>(lp)->itemHeight = MulDiv(80, GetDpiForWindow(w), 96);
                return TRUE;
            case WM_DRAWITEM:
                if (p && wp == 112) {
                    p->Draw(*reinterpret_cast<DRAWITEMSTRUCT *>(lp));
                    return TRUE;
                }
                break;
            case WM_CTLCOLORDLG:
            case WM_CTLCOLORSTATIC:
                return ControlColors(wp, preferences.theme);
            case WM_CTLCOLOREDIT:
            case WM_CTLCOLORLISTBOX:
                return ControlColors(wp, preferences.theme, true);
            case WM_COMMAND:
                if (!p)
                    return FALSE;
                if (LOWORD(wp) == 112 && HIWORD(wp) == LBN_SELCHANGE)
                    p->Update();
                else if (LOWORD(wp) == 112 && HIWORD(wp) == LBN_DBLCLK)
                    p->Action(IDOK);
                else if (HIWORD(wp) == BN_CLICKED)
                    p->Action(LOWORD(wp) == IDOK && GetFocus() == GetDlgItem(w, 116) ? 117 : LOWORD(wp));
                return TRUE;
            }
        } catch (ProjectResult error) {
            MessageBoxW(w,
                        error == ProjectResult::Limit ? Text(L"Check pinned count (max 100) and storage budget.",
                                                             L"请检查固定项数量（最多 100 条）及容量上限。")
                                                      : Text(L"Could not update history.", L"无法更新记录。"),
                        L"Nscry", MB_ICONWARNING);
            if (msg == WM_INITDIALOG)
                EndDialog(w, 0);
        } catch (...) {
            MessageBoxW(w, Text(L"Could not access editor history.", L"无法读写编辑历史。"), L"Nscry",
                        MB_ICONERROR);
            EndDialog(w, 0);
        }
        return FALSE;
    }
};
} // namespace
std::wstring ShowRecent(HWND owner, bool *skip, const std::wstring &current, bool paused, bool *applied) {
    Panel panel;
    panel.skip = skip;
    panel.current = current;
    panel.paused = paused;
    panel.applied = applied;
    DialogBoxParamW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(4100), owner, Panel::Proc,
                    reinterpret_cast<LPARAM>(&panel));
    return panel.selected;
}
} // namespace studio::recent
