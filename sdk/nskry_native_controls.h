// SPDX-License-Identifier: GPL-3.0-or-later
// Additional permission: Nscry Independent Open-Source Plugin Exception 1.0.
#pragma once
#include "nskry_desktop_style.h"
#include <dwmapi.h>
#include <objidl.h>
#include "nskry_rounded_panel.h"
#include <commctrl.h>

namespace nskry::native_controls {
namespace detail {
enum class Field : UINT_PTR { Check, Choice, Slider };

inline void PaintSlider(HWND w, HDC dc, const desktop_style::Palette& colors, bool hot) {
    RECT thumb{}, channel{};
    SendMessageW(w, TBM_GETTHUMBRECT, 0, LPARAM(&thumb));
    SendMessageW(w, TBM_GETCHANNELRECT, 0, LPARAM(&channel));
    const int x = (thumb.left + thumb.right) / 2, y = (thumb.top + thumb.bottom) / 2;
    const int dpi = GetDpiForWindow(w);
    const int radius = MulDiv(hot || GetFocus() == w ? 8 : 7, dpi, 96);
    const int half = MulDiv(2, dpi, 96);
    const auto accent = IsWindowEnabled(w) ? colors.accent : colors.border;
    Gdiplus::Graphics g(dc);
    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    PaintRoundedPanel(g, {channel.left, y - half, channel.right, y + half}, half, colors.border, colors.border);
    PaintRoundedPanel(g, {channel.left, y - half, x, y + half}, half, accent, accent);
    PaintRoundedPanel(g, {x - radius, y - radius, x + radius, y + radius}, radius, accent, colors.window);
    if (GetFocus() == w && !(SendMessageW(w, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
        Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
        g.DrawEllipse(&pen, x - radius - 1, y - radius - 1, 2 * radius + 2, 2 * radius + 2);
    }
}

inline void PaintField(HWND window, HDC dc, Field field, DWORD_PTR options) {
    const bool panel = options & 1;
    const auto colors = desktop_style::Colors(static_cast<NskryUiTheme>(options >> 1));
    const int saved = SaveDC(dc);
    if (!saved) return;
    const auto dip = [dpi = GetDpiForWindow(window)](int n) { return MulDiv(n, dpi, 96); };
    RECT r{};
    GetClientRect(window, &r);
    const auto background = panel ? colors.panel : colors.window;
    FillRect(dc, &r, desktop_style::detail::Brush(dc, background));
    const bool enabled = IsWindowEnabled(window);
    POINT pt{};
    const bool hot = enabled && GetCursorPos(&pt) && WindowFromPoint(pt) == window;
    if (field == Field::Slider) {
        PaintSlider(window, dc, colors, hot);
        RestoreDC(dc, saved);
        return;
    }
    const bool focus = GetFocus() == window;
    const auto edge = !enabled ? colors.hover : hot || focus ? colors.accent : colors.border;
    const auto ink = enabled ? colors.text : colors.secondary;
    const int mid = r.bottom / 2;
    const bool check = field == Field::Check;
    {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const bool checked = check && SendMessageW(window, BM_GETCHECK, 0, 0) == BST_CHECKED;
        const auto stroke = checked && enabled ? colors.onAccent : ink;
        Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(stroke), GetGValue(stroke), GetBValue(stroke)),
                         1.6f * GetDpiForWindow(window) / 96.f);
        pen.SetLineCap(Gdiplus::LineCapRound, Gdiplus::LineCapRound, Gdiplus::DashCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        if (check) {
            const int half = dip(8);
            RECT box{1, mid - half, 1 + 2 * half, mid + half};
            const auto fill = checked && enabled ? colors.accent : hot ? colors.hover : colors.panel;
            PaintRoundedPanel(g, box, dip(4), fill, checked && !focus ? fill : edge);
            if (checked) {
                Gdiplus::Point tick[]{{1 + dip(4), mid}, {1 + dip(7), mid + dip(3)}, {1 + dip(12), mid - dip(3)}};
                g.DrawLines(&pen, tick, 3);
            }
            r.left += dip(24);
        } else {
            PaintRoundedPanel(g, r, dip(desktop_style::ControlRadius), hot ? colors.hover : colors.panel, edge);
            const int x = r.right - dip(14);
            const int d = SendMessageW(window, CB_GETDROPPEDSTATE, 0, 0) ? -dip(2) : dip(2);
            Gdiplus::Point arrow[]{{x - dip(4), mid - d}, {x, mid + d}, {x + dip(4), mid - d}};
            g.DrawLines(&pen, arrow, 3);
            r.left += dip(9);
            r.right -= dip(26);
        }
    }
    if (auto font = SendMessageW(window, WM_GETFONT, 0, 0)) SelectObject(dc, HFONT(font));
    SetTextColor(dc, ink);
    SetBkMode(dc, TRANSPARENT);
    wchar_t text[512]{};
    GetWindowTextW(window, text, ARRAYSIZE(text));
    UINT format = DT_NOPREFIX | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS;
    if (check && (GetWindowLongPtrW(window, GWL_STYLE) & BS_MULTILINE)) {
        RECT measured = r;
        DrawTextW(dc, text, -1, &measured, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
        r.top = (std::max)(0L, (r.bottom - measured.bottom) / 2);
        format = DT_WORDBREAK | DT_NOPREFIX;
    }
    DrawTextW(dc, text, -1, &r, format);
    if (check && focus && !(SendMessageW(window, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS))
        DrawFocusRect(dc, &r);
    RestoreDC(dc, saved);
}

inline LRESULT CALLBACK FieldProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR options) {
    switch (msg) {
    case WM_CTLCOLORLISTBOX: {
        const auto colors = desktop_style::Colors(static_cast<NskryUiTheme>(options >> 1));
        const auto dc = reinterpret_cast<HDC>(wp);
        SetBkColor(dc, colors.panel);
        SetTextColor(dc, colors.text);
        return reinterpret_cast<LRESULT>(desktop_style::detail::Brush(dc, colors.panel));
    }
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        auto dc = BeginPaint(w, &paint);
        PaintField(w, dc, Field(id), options);
        EndPaint(w, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        PaintField(w, HDC(wp), Field(id), options);
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT t{sizeof(t), TME_QUERY, w};
        if (!TrackMouseEvent(&t) || !(t.dwFlags & TME_LEAVE)) {
            t = {sizeof(t), TME_LEAVE, w};
            TrackMouseEvent(&t);
            InvalidateRect(w, nullptr, FALSE);
        }
        break;
    }
    case TBM_SETPOS:
        if (Field(id) == Field::Slider) InvalidateRect(w, nullptr, FALSE);
        break;
    case WM_MOUSELEAVE: case WM_ENABLE: case WM_SETFOCUS: case WM_KILLFOCUS:
    case WM_UPDATEUISTATE: case WM_SETTEXT: case BM_SETCHECK: case BM_SETSTATE:
    case CB_SETCURSEL: case CB_SHOWDROPDOWN: case WM_KEYUP: case WM_LBUTTONUP: case WM_CAPTURECHANGED:
        InvalidateRect(w, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        RemoveWindowSubclass(w, FieldProc, id);
        break;
    }
    return DefSubclassProc(w, msg, wp, lp);
}

// Keep Windows in charge of hit testing, thumb tracking, accessibility and DPI.
inline void PaintScroll(HWND w, DWORD_PTR options, HDC target = nullptr) {
    SCROLLBARINFO info{sizeof(info)};
    if (!GetScrollBarInfo(w, OBJID_VSCROLL, &info) || (info.rgstate[0] & STATE_SYSTEM_INVISIBLE)) return;
    RECT bounds{};
    GetWindowRect(w, &bounds);
    RECT track = info.rcScrollBar;
    OffsetRect(&track, -bounds.left, -bounds.top);
    if (IsRectEmpty(&track)) return;
    HDC dc = target ? target : GetWindowDC(w);
    if (!dc) return;
    const int saved = SaveDC(dc);
    auto colors = desktop_style::Colors(static_cast<NskryUiTheme>(options >> 1));
    FillRect(dc, &track, desktop_style::detail::Brush(dc, options & 1 ? colors.panel : colors.window));
    if (info.xyThumbBottom > info.xyThumbTop && !(info.rgstate[0] & STATE_SYSTEM_UNAVAILABLE)) {
        const int mid = (track.left + track.right) / 2;
        const int half = MulDiv(3, GetDpiForWindow(w), 96);
        RECT thumb{mid - half, track.top + info.xyThumbTop, mid + half, track.top + info.xyThumbBottom};
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(g, thumb, half, colors.border, colors.border);
    }
    RestoreDC(dc, saved);
    if (!target) ReleaseDC(w, dc);
}

// Draw only the native edit frame. Windows still owns selection, IME, keyboard and password masking.
inline void EditFrame(HWND w, DWORD_PTR options, HDC target = nullptr) {
    RECT r{};
    GetWindowRect(w, &r);
    OffsetRect(&r, -r.left, -r.top);
    if (IsRectEmpty(&r)) return;
    const auto colors = desktop_style::Colors(static_cast<NskryUiTheme>(options >> 1));
    const auto dc = target ? target : GetWindowDC(w);
    if (!dc) return;
    const int saved = SaveDC(dc);
    if (saved) {
        RECT client{};
        GetClientRect(w, &client);
        POINT origin{};
        ClientToScreen(w, &origin);
        RECT bounds{};
        GetWindowRect(w, &bounds);
        OffsetRect(&client, origin.x - bounds.left, origin.y - bounds.top);
        ExcludeClipRect(dc, client.left, client.top, client.right, client.bottom);
        FillRect(dc, &r, desktop_style::detail::Brush(dc, colors.window));
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.ExcludeClip(Gdiplus::Rect(client.left, client.top, client.right - client.left, client.bottom - client.top));
        const auto edge = !IsWindowEnabled(w) ? colors.hover : GetFocus() == w ? colors.accent : colors.border;
        PaintRoundedPanel(g, r, MulDiv(desktop_style::ControlRadius, GetDpiForWindow(w), 96), colors.panel, edge);
    }
    if (saved) RestoreDC(dc, saved);
    if (!target) ReleaseDC(w, dc);
}

inline LRESULT CALLBACK ScrollProc(HWND w, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR options) {
    if (msg == WM_NCDESTROY) RemoveWindowSubclass(w, ScrollProc, id);
    auto result = DefSubclassProc(w, msg, wp, lp);
    if (id == 2 && (msg == WM_NCPAINT || msg == WM_SETFOCUS || msg == WM_KILLFOCUS || msg == WM_ENABLE ||
                    (msg == WM_PRINT && (lp & PRF_NONCLIENT))))
        EditFrame(w, options, msg == WM_PRINT ? HDC(wp) : nullptr);
    switch (msg) {
    case WM_SETFOCUS: case WM_KILLFOCUS: case WM_ENABLE:
    case WM_NCPAINT: case WM_VSCROLL: case WM_MOUSEWHEEL: case WM_NCMOUSELEAVE:
    case WM_NCLBUTTONDOWN: case WM_NCMOUSEMOVE: case WM_SIZE:
        if (GetWindowLongPtrW(w, GWL_STYLE) & WS_VSCROLL) PaintScroll(w, options);
        break;
    case WM_PRINT:
        if (lp & PRF_NONCLIENT) PaintScroll(w, options, HDC(wp));
        break;
    }
    return result;
}
} // namespace detail

// Capture the resolved palette choice at attachment time, not on each mouse move.
inline void StyleField(HWND w, NskryUiTheme theme, bool native, bool panel = false, bool scrollable = false) {
    wchar_t name[32]{};
    GetClassNameW(w, name, ARRAYSIZE(name));
    const auto style = GetWindowLongPtrW(w, GWL_STYLE);
    const auto options = (DWORD_PTR(theme) << 1) | DWORD_PTR(panel);
    const auto field = [&](detail::Field kind) {
        if (native) RemoveWindowSubclass(w, detail::FieldProc, UINT_PTR(kind));
        else SetWindowSubclass(w, detail::FieldProc, UINT_PTR(kind), options);
    };
    if (!lstrcmpiW(name, L"Button") && (style & BS_TYPEMASK) == BS_AUTOCHECKBOX) {
        field(detail::Field::Check);
    } else if (!lstrcmpiW(name, L"ComboBox") && (style & 3) == CBS_DROPDOWNLIST) {
        field(detail::Field::Choice);
        COMBOBOXINFO combo{sizeof(combo)};
        if (GetComboBoxInfo(w, &combo) && combo.hwndList) {
            if (native) RemoveWindowSubclass(combo.hwndList, detail::ScrollProc, 1);
            else SetWindowSubclass(combo.hwndList, detail::ScrollProc, 1, options | 1);
        }
    } else if (!lstrcmpiW(name, TRACKBAR_CLASSW) && !(style & TBS_VERT)) {
        field(detail::Field::Slider);
    } else {
        const bool edit = !lstrcmpiW(name, L"Edit") &&
            ((style & WS_BORDER) || (GetWindowLongPtrW(w, GWL_EXSTYLE) & WS_EX_CLIENTEDGE));
        if (edit || scrollable || (style & WS_VSCROLL)) {
            const UINT_PTR id = edit ? 2 : 1;
            if (native) RemoveWindowSubclass(w, detail::ScrollProc, id);
            else SetWindowSubclass(w, detail::ScrollProc, id, edit ? options | 1 : options);
        }
    }
}

inline void StyleWindow(HWND window, NskryUiTheme theme, int primary = -1, int destructive = -1) {
    if (!window) return;
    if (theme == NSKRY_UI_THEME_SYSTEM) theme = desktop_style::ResolveTheme({});
    const bool native = desktop_style::HighContrast();
    const BOOL dark = !native && theme == NSKRY_UI_THEME_DARK;
    DwmSetWindowAttribute(window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    desktop_style::StyleButtons(window, theme, primary, destructive);
    for (auto w = GetWindow(window, GW_CHILD); w; w = GetWindow(w, GW_HWNDNEXT))
        StyleField(w, theme, native);
}
} // namespace nskry::native_controls
