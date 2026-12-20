#pragma once
#include "core/capture_preferences.h"
#include "core/screenshot_filename.h"
#include "ui/filename_token_options.h"
#include "ui/ui_preferences.h"
#include "ui/rounded_panel.h"
#include <commdlg.h>
#include <vector>

namespace nskry {

// All controls belong to the General page. Its viewport owns scrolling and tab traversal.
class CaptureFields {
    static constexpr int FirstToken = 350;
    HWND parent{};
    std::vector<HWND> items;
    bool loading{};
    HWND Item(int id) const { return GetDlgItem(parent, id); }
    bool Checked(int id) const { return IsDlgButtonChecked(parent, id) == BST_CHECKED; }
    std::wstring Pattern() const {
        wchar_t text[161]{};
        GetDlgItemTextW(parent, 311, text, ARRAYSIZE(text));
        return text;
    }
    void Preview() const {
        const auto label = std::wstring(UiText(L"Example: ", L"示例：")) + ScreenshotFilename(Pattern());
        SetDlgItemTextW(parent, 312, label.c_str());
    }
    void UpdateEnabled() const {
        const bool padding = Checked(303);
        for (int id : {304,307}) EnableWindow(Item(id), padding);
        for (int id : {308,326}) EnableWindow(Item(id), padding && Checked(304));
        for (int id : {309,310}) EnableWindow(Item(id), Checked(302));
        // Disabled STATIC text uses a system embossed shadow even in dark mode.
        for (int id : {328,322,323}) InvalidateRect(Item(id), nullptr, TRUE);
    }
    static LRESULT CALLBACK TrackToken(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR) {
        if (msg == WM_MOUSEMOVE) {
            TRACKMOUSEEVENT track{sizeof(track), TME_QUERY, hwnd};
            if (!TrackMouseEvent(&track) || !(track.dwFlags & TME_LEAVE)) {
                track = {sizeof(track), TME_LEAVE, hwnd};
                TrackMouseEvent(&track);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        } else if (msg == WM_MOUSELEAVE) InvalidateRect(hwnd, nullptr, FALSE);
        else if (msg == WM_NCDESTROY) RemoveWindowSubclass(hwnd, TrackToken, id);
        return DefSubclassProc(hwnd, msg, wp, lp);
    }
    static bool Token(int id) { return id >= FirstToken && id < FirstToken + int(std::size(FilenameTokenOptions)); }
public:
    void Create(HWND page) {
        parent = page;
        items.clear();
        const auto add = [&](int id, const wchar_t* cls, const wchar_t* name, DWORD style) {
            auto hwnd = CreateWindowExW(0, cls, name, WS_CHILD | style, 0,0,0,0, parent,
                                        HMENU(INT_PTR(id)), nullptr, nullptr);
            items.push_back(hwnd);
            return hwnd;
        };
        const auto label = [&](int id, const wchar_t* name) {
            add(id, L"STATIC", name, SS_CENTERIMAGE | SS_NOPREFIX | SS_ENDELLIPSIS);
        };
        const auto toggle = [&](int id, const wchar_t* name) {
            add(id, L"BUTTON", name, BS_AUTOCHECKBOX | BS_MULTILINE | WS_TABSTOP);
        };
        const auto number = [&](int id) {
            add(id, L"EDIT", L"", ES_NUMBER | ES_CENTER | WS_BORDER | WS_TABSTOP);
            SendDlgItemMessageW(page, id, EM_SETLIMITTEXT, 4, 0);
        };
        label(315, UiText(L"Number style", L"序号样式"));
        const auto marker = add(316, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP);
        for (auto text : {UiText(L"Circle", L"圆形"), UiText(L"Square", L"方形"), UiText(L"Diamond", L"菱形")})
            SendMessageW(marker, CB_ADDSTRING, 0, LPARAM(text));
        label(325, UiText(L"Selection snapping", L"选区吸附"));
        toggle(303, UiText(L"Expand snapped selections", L"扩展吸附选区"));
        label(328, UiText(L"Padding (px)", L"扩展距离 (px)"));
        number(307);
        toggle(304, UiText(L"Replace background", L"替换扩展区域背景"));
        add(308, L"BUTTON", UiText(L"Color…", L"颜色…"), WS_TABSTOP);
        add(326, L"STATIC", L"", SS_OWNERDRAW);
        toggle(305, UiText(L"Show padding in capture toolbar", L"在截图工具栏显示扩展设置"));
        label(327, UiText(L"Floating windows", L"悬浮窗口"));
        label(321, UiText(L"PiP position", L"画中画位置"));
        const auto corner = add(306, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL);
        for (auto text : {UiText(L"Off", L"关闭"), UiText(L"Bottom left", L"左下角"),
                UiText(L"Bottom right", L"右下角"), UiText(L"Top left", L"左上角"), UiText(L"Top right", L"右上角")})
            SendMessageW(corner, CB_ADDSTRING, 0, LPARAM(text));
        toggle(302, UiText(L"Fade pins and PiP on hover", L"悬停时淡化钉图和画中画"));
        label(322, UiText(L"Hover delay (ms)", L"悬停延迟 (ms)"));
        number(309);
        label(323, UiText(L"Opacity (%)", L"悬停不透明度 (%)"));
        number(310);
        label(324, UiText(L"Screenshot filename template", L"截图文件名模板"));
        add(311, L"EDIT", L"", WS_BORDER | ES_AUTOHSCROLL | ES_NOHIDESEL | WS_TABSTOP);
        SendDlgItemMessageW(page, 311, EM_SETLIMITTEXT, 160, 0);
        add(314, L"BUTTON", UiText(L"Reset", L"重置"), WS_TABSTOP);
        label(312, L"");
        int id = FirstToken;
        for (const auto& token : FilenameTokenOptions)
            SetWindowSubclass(add(id++, L"BUTTON", token.Label(DesktopUiChinese()).c_str(),
                                  BS_OWNERDRAW | WS_TABSTOP), TrackToken, 1, 0);
    }
    bool Muted(int id) const {
        return (id == 328 && !Checked(303)) || ((id == 322 || id == 323) && !Checked(302));
    }
    void Show(bool visible) const {
        for (auto item : items) if (bool(GetWindowLongPtrW(item, GWL_STYLE) & WS_VISIBLE) != visible)
            ShowWindow(item, visible ? SW_SHOWNA : SW_HIDE);
    }
    template<class Next> void TabOrder(Next next) const {
        for (auto item : items) if (GetWindowLongPtrW(item, GWL_STYLE) & WS_TABSTOP) next(item);
    }
    void HeadingFont(HFONT font) const {
        for (int id : {324,325,327}) SendMessageW(Item(id), WM_SETFONT, WPARAM(font), TRUE);
    }
    static bool Owns(int id) { return (id >= 302 && id <= 328) || Token(id); }
    void Load(const CapturePreferences& draft) {
        loading = true;
        CheckDlgButton(parent, 302, draft.floatingHoverFade);
        CheckDlgButton(parent, 303, draft.snapPaddingEnabled);
        CheckDlgButton(parent, 304, draft.snapBackdropEnabled);
        CheckDlgButton(parent, 305, draft.snapPaddingToolbar);
        SendDlgItemMessageW(parent, 316, CB_SETCURSEL, draft.numberStyle, 0);
        SendDlgItemMessageW(parent, 306, CB_SETCURSEL, draft.pipCorner, 0);
        SetDlgItemInt(parent, 307, draft.snapPadding, FALSE);
        SetDlgItemInt(parent, 309, draft.floatingFadeDelay, FALSE);
        SetDlgItemInt(parent, 310, draft.floatingFadeOpacity, FALSE);
        SetDlgItemTextW(parent, 311, draft.filenameTemplate.c_str());
        UpdateEnabled();
        Preview();
        loading = false;
    }
    void Read(CapturePreferences& draft) const {
        draft.floatingHoverFade = Checked(302);
        draft.snapPaddingEnabled = Checked(303);
        draft.snapBackdropEnabled = Checked(304);
        draft.snapPaddingToolbar = Checked(305);
        draft.numberStyle = int(SendDlgItemMessageW(parent, 316, CB_GETCURSEL, 0, 0));
        draft.pipCorner = int(SendDlgItemMessageW(parent, 306, CB_GETCURSEL, 0, 0));
        const auto number = [&](int id, int fallback, unsigned low, unsigned high) {
            BOOL valid{};
            const auto value = GetDlgItemInt(parent, id, &valid, FALSE);
            return valid ? int(std::clamp(value, low, high)) : fallback;
        };
        draft.snapPadding = number(307, draft.snapPadding, 0, 200);
        draft.floatingFadeDelay = number(309, draft.floatingFadeDelay, 0, 5000);
        draft.floatingFadeOpacity = number(310, draft.floatingFadeOpacity, 10, 100);
        draft.filenameTemplate = Pattern();
    }
    bool Command(int id, int code, CapturePreferences& draft) {
        if (loading) return false;
        if (code == BN_CLICKED && Token(id)) {
            DWORD start{}, end{};
            auto edit = Item(311);
            SendMessageW(edit, EM_GETSEL, WPARAM(&start), LPARAM(&end));
            if (GetWindowTextLengthW(edit) - int(end - start) + 2 > 160) return false;
            const wchar_t text[]{L'%', FilenameTokenOptions[id - FirstToken].token, 0};
            SetFocus(edit);
            SendMessageW(edit, EM_SETSEL, start, end);
            SendMessageW(edit, EM_REPLACESEL, TRUE, LPARAM(text));
            return false; // EN_CHANGE updates the draft.
        }
        if (id == 314 && code == BN_CLICKED) {
            SetDlgItemTextW(parent, 311, CapturePreferences{}.filenameTemplate.c_str());
            return false;
        }
        if (id == 308 && code == BN_CLICKED) {
            COLORREF swatches[16]{};
            const auto color = static_cast<unsigned>(draft.snapBackdropColor);
            CHOOSECOLORW picker{sizeof(picker), GetAncestor(parent, GA_ROOT)};
            picker.rgbResult = RGB(color >> 16, color >> 8, color);
            picker.lpCustColors = swatches;
            picker.Flags = CC_RGBINIT | CC_FULLOPEN;
            if (::ChooseColorW(&picker)) draft.snapBackdropColor = (GetRValue(picker.rgbResult) << 16) |
                (GetGValue(picker.rgbResult) << 8) | GetBValue(picker.rgbResult);
            InvalidateRect(Item(326), nullptr, TRUE);
            return true;
        }
        if (id == 311 && code == EN_CHANGE) Preview();
        if (id >= 302 && id <= 305 && code == BN_CLICKED) UpdateEnabled();
        return code == EN_CHANGE || code == CBN_SELCHANGE || code == BN_CLICKED;
    }
    template<class Move>
    int Layout(int left, int y, int width, bool wide, Move move, std::vector<RECT>& cards) const {
        const int column = wide ? (width - 12) / 2 : width;
        const int span = column - 28;
        const bool stacked = span < 252;
        const int height = stacked ? 238 : 200;
        const auto put = [&](int id, int x, int top, int w, int h = 30) { move(Item(id), x, top, w, h); };
        cards.push_back({left, y, left + column, y + height});
        const int x = left + 14;
        put(325, x, y + 9, span, 24);
        put(303, x, y + 40, span, 36);
        put(328, x, y + 80, span - 82);
        put(307, x + span - 74, y + 82, 74, 25);
        put(304, x, y + 114, stacked ? span : span - 98, 36);
        const int colorY = y + (stacked ? 155 : 117);
        put(326, x + span - 88, colorY + 5, 20, 20);
        put(308, x + span - 62, colorY, 62);
        put(305, x, colorY + 35, span, 38);
        const int right = wide ? left + column + 12 : left;
        if (!wide) y += height + 12;
        cards.push_back({right, y, right + column, y + height});
        const int body = right + 14;
        put(327, body, y + 9, span, 24);
        put(321, body, y + 43, stacked ? span : span - 142);
        put(306, body + span - 134, y + (stacked ? 81 : 43), 134, 160);
        const int line = y + (stacked ? 116 : 78);
        put(302, body, line, span, 36);
        for (int i = 0; i < 2; ++i) {
            put(322 + i, body, line + 38 + 38 * i, span - 80);
            put(309 + i, body + span - 74, line + 40 + 38 * i, 74, 25);
        }
        y += height + 12;
        const int inner = width - 28;
        const int columns = std::clamp(inner / 192, 1, 3);
        const int cell = (inner + 6) / columns;
        const bool wrap = inner < 304;
        put(324, x, y + 10, wrap ? inner : inner - 78, 26);
        put(314, x + inner - 68, y + (wrap ? 42 : 8), 68);
        put(311, x, y + 43, inner - (wrap ? 76 : 0), 28);
        put(312, x, y + 74, inner, 26);
        int index = 0;
        while (index < int(std::size(FilenameTokenOptions))) {
            put(FirstToken + index, x + index % columns * cell, y + 106 + index / columns * 34, cell - 6);
            ++index;
        }
        const int bottom = y + 114 + (index + columns - 1) / columns * 34;
        cards.push_back({left, y, left + width, bottom});
        return bottom + 12;
    }
    static bool Draw(const DRAWITEMSTRUCT& item, int rgb) {
        if (!Token(item.CtlID) && item.CtlID != 326) return false;
        auto dc = item.hDC;
        const auto palette = GetDesktopPalette();
        const auto saved = SaveDC(dc);
        if (item.CtlID == 326) {
            auto fill = item.itemState & ODS_DISABLED ? palette.hover : RGB(rgb >> 16, rgb >> 8, rgb);
            FillRect(dc, &item.rcItem, desktop_style::detail::Brush(dc, fill));
            FrameRect(dc, &item.rcItem, desktop_style::detail::Brush(dc, palette.border));
        } else {
            const auto dip = [dpi = GetDpiForWindow(item.hwndItem)](int n) { return MulDiv(n, dpi, 96); };
            const auto& token = FilenameTokenOptions[item.CtlID - FirstToken];
            const wchar_t code[]{L'%', token.token, 0};
            POINT cursor{};
            const bool hot = GetCursorPos(&cursor) && WindowFromPoint(cursor) == item.hwndItem;
            const bool pressed = item.itemState & ODS_SELECTED;
            auto box = item.rcItem;
            InflateRect(&box, -dip(3), -dip(3));
            box.right = box.left + dip(38);
            FillRect(dc, &item.rcItem, desktop_style::detail::Brush(dc, palette.panel));
            {
                Gdiplus::Graphics g(dc);
                g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
                auto fill = pressed || hot ? palette.accent : palette.hover;
                PaintRoundedPanel(g, box, dip(6), fill, fill);
            }
            SetBkMode(dc, TRANSPARENT);
            SelectObject(dc, HFONT(SendMessageW(item.hwndItem, WM_GETFONT, 0, 0)));
            SetTextColor(dc, pressed || hot ? palette.onAccent : palette.accent);
            DrawTextW(dc, code, -1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            auto text = item.rcItem;
            text.left = box.right + dip(8);
            SetTextColor(dc, palette.text);
            DrawTextW(dc, DesktopUiChinese() ? token.chinese : token.english, -1, &text,
                      DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS);
            if (item.itemState & ODS_FOCUS) DrawFocusRect(dc, &item.rcItem);
        }
        RestoreDC(dc, saved);
        return true;
    }
};
} // namespace nskry
