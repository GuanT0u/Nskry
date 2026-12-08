// SPDX-License-Identifier: GPL-3.0-or-later
// Additional permission: Nscry Independent Open-Source Plugin Exception 1.0.
#pragma once

#include "nskry_ui_preferences.h"
#include <commctrl.h>
#include <string_view>

namespace nskry::desktop_style {
inline constexpr int ToolbarRadius = 10;
inline constexpr int ControlRadius = 7;
inline constexpr int ToolbarInset = 3;
inline constexpr int GlyphSize = 16;
inline constexpr float GlyphStroke = 1.5f;

struct Palette {
    COLORREF window{}, panel{}, hover{}, border{}, text{}, secondary{}, accent{}, onAccent{}, danger{}, onDanger{};
};

inline NskryUiTheme ResolveTheme(std::wstring_view preference) noexcept {
    if (preference == L"dark") return NSKRY_UI_THEME_DARK;
    if (preference == L"light") return NSKRY_UI_THEME_LIGHT;
    DWORD useLight = 1;
    DWORD bytes = sizeof(useLight);
    ::RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                   L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &useLight, &bytes);
    return useLight ? NSKRY_UI_THEME_LIGHT : NSKRY_UI_THEME_DARK;
}

inline bool HighContrast() noexcept {
    HIGHCONTRASTW contrast{sizeof(contrast)};
    return ::SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) &&
           (contrast.dwFlags & HCF_HIGHCONTRASTON);
}

inline Palette Colors(NskryUiTheme theme) noexcept {
    if (HighContrast()) {
        const auto face = ::GetSysColor(COLOR_BTNFACE);
        const auto text = ::GetSysColor(COLOR_BTNTEXT);
        return {::GetSysColor(COLOR_WINDOW), face, face, text, text, ::GetSysColor(COLOR_GRAYTEXT),
                ::GetSysColor(COLOR_HIGHLIGHT), ::GetSysColor(COLOR_HIGHLIGHTTEXT), face, text};
    }
    if (theme == NSKRY_UI_THEME_SYSTEM)
        theme = ResolveTheme({});
    if (theme == NSKRY_UI_THEME_DARK)
        return {RGB(32,32,32), RGB(43,43,43), RGB(60,60,60), RGB(131,131,131),
                RGB(245,245,245), RGB(198,198,198), RGB(160,205,255), RGB(24,24,24),
                RGB(255,179,184), RGB(32,32,32)};
    return {RGB(247,247,247), RGB(255,255,255), RGB(232,238,245), RGB(115,115,115),
            RGB(32,32,32), RGB(80,80,80), RGB(0,89,164), RGB(255,255,255),
            RGB(167,33,40), RGB(255,255,255)};
}

enum class ButtonRole : UINT_PTR { Neutral, Primary, Destructive };

namespace detail {
inline HBRUSH Brush(HDC dc, COLORREF color) noexcept {
    ::SetDCBrushColor(dc, color);
    return static_cast<HBRUSH>(::GetStockObject(DC_BRUSH));
}

inline void PaintButton(HWND button, HDC dc, NskryUiTheme theme, ButtonRole role) noexcept {
    const int saved = ::SaveDC(dc);
    if (!saved) return;
    RECT bounds{};
    ::GetClientRect(button, &bounds);
    const auto palette = Colors(theme);
    const auto state = ::SendMessageW(button, BM_GETSTATE, 0, 0);
    const bool enabled = ::IsWindowEnabled(button) != FALSE;
    POINT cursor{};
    const bool hot = enabled && ::GetCursorPos(&cursor) && ::WindowFromPoint(cursor) == button;
    const bool pressed = enabled && (state & BST_PUSHED);
    const bool focus = (state & BST_FOCUS) && !(::SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS);
    const bool filled = enabled && (role == ButtonRole::Primary || pressed);
    const auto background = filled ? palette.accent : hot ? palette.hover : palette.panel;
    const auto edge = !enabled ? palette.hover : filled || focus || hot ? palette.accent : palette.border;
    const auto foreground = !enabled ? palette.secondary : filled ? palette.onAccent
        : role == ButtonRole::Destructive ? palette.danger : palette.text;
    ::FillRect(dc, &bounds, Brush(dc, palette.window));
    ::SelectObject(dc, Brush(dc, background));
    ::SelectObject(dc, ::GetStockObject(DC_PEN));
    ::SetDCPenColor(dc, edge);
    const UINT dpi = ::GetDpiForWindow(button);
    const int diameter = ::MulDiv(2 * ControlRadius, dpi ? dpi : 96, 96);
    ::RoundRect(dc, bounds.left, bounds.top, bounds.right, bounds.bottom, diameter, diameter);
    if (const auto font = ::SendMessageW(button, WM_GETFONT, 0, 0))
        ::SelectObject(dc, reinterpret_cast<HFONT>(font));
    ::SetTextColor(dc, foreground);
    ::SetBkMode(dc, TRANSPARENT);
    wchar_t label[512]{};
    ::GetWindowTextW(button, label, ARRAYSIZE(label));
    ::InflateRect(&bounds, -::MulDiv(8, dpi ? dpi : 96, 96), -2);
    RECT text = bounds;
    const UINT prefix = (::SendMessageW(button, WM_QUERYUISTATE, 0, 0) & UISF_HIDEACCEL) ? DT_HIDEPREFIX : 0;
    ::DrawTextW(dc, label, -1, &text, DT_CALCRECT | DT_WORDBREAK | prefix);
    if (text.bottom - text.top <= bounds.bottom - bounds.top) {
        bounds.top += ((bounds.bottom - bounds.top) - (text.bottom - text.top)) / 2;
        ::DrawTextW(dc, label, -1, &bounds, DT_CENTER | DT_WORDBREAK | prefix);
    } else {
        ::DrawTextW(dc, label, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | prefix);
    }
    if (focus) {
        RECT ring{};
        ::GetClientRect(button, &ring);
        ::InflateRect(&ring, -3, -3);
        ::DrawFocusRect(dc, &ring);
    }
    ::RestoreDC(dc, saved);
}

inline LRESULT CALLBACK ButtonProc(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR style) noexcept {
    switch (message) {
    case WM_ERASEBKGND: return TRUE;
    case WM_PAINT: {
        PAINTSTRUCT paint{};
        const auto dc = ::BeginPaint(window, &paint);
        PaintButton(window, dc, static_cast<NskryUiTheme>(style >> 8), static_cast<ButtonRole>(style & 0xff));
        ::EndPaint(window, &paint);
        return 0;
    }
    case WM_PRINTCLIENT:
        PaintButton(window, reinterpret_cast<HDC>(wp), static_cast<NskryUiTheme>(style >> 8),
                    static_cast<ButtonRole>(style & 0xff));
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
        TRACKMOUSEEVENT current{sizeof(current), TME_QUERY, window, 0};
        if (!::TrackMouseEvent(&current) || !(current.dwFlags & TME_LEAVE)) {
            ::TrackMouseEvent(&tracking);
            ::InvalidateRect(window, nullptr, FALSE);
        }
        break;
    }
    case WM_MOUSELEAVE:
    case WM_SYSCOLORCHANGE:
    case WM_THEMECHANGED:
    case WM_DPICHANGED_AFTERPARENT:
    case BM_SETSTATE:
    case WM_ENABLE:
    case WM_SETFOCUS:
    case WM_KILLFOCUS:
    case WM_UPDATEUISTATE:
    case WM_SETTEXT:
        ::InvalidateRect(window, nullptr, FALSE);
        break;
    case WM_NCDESTROY:
        ::RemoveWindowSubclass(window, ButtonProc, id);
        break;
    }
    return ::DefSubclassProc(window, message, wp, lp);
}
} // namespace detail

inline void StyleButton(HWND button, NskryUiTheme theme, ButtonRole role = ButtonRole::Neutral) {
    if (!button) return;
    ::SetWindowSubclass(button, detail::ButtonProc, 0x19A,
        (static_cast<DWORD_PTR>(theme) << 8) | static_cast<DWORD_PTR>(role));
    ::InvalidateRect(button, nullptr, FALSE);
}

inline void StyleButtons(HWND container, NskryUiTheme theme, int primary = -1, int destructive = -1) {
    for (auto child = ::GetWindow(container, GW_CHILD); child; child = ::GetWindow(child, GW_HWNDNEXT)) {
        wchar_t type[16]{};
        ::GetClassNameW(child, type, ARRAYSIZE(type));
        if (::lstrcmpiW(type, L"Button")) continue;
        const auto style = ::GetWindowLongPtrW(child, GWL_STYLE) & BS_TYPEMASK;
        if (style != BS_PUSHBUTTON && style != BS_DEFPUSHBUTTON) continue;
        const auto id = ::GetDlgCtrlID(child);
        const auto role = id == primary ? ButtonRole::Primary : id == destructive ? ButtonRole::Destructive : ButtonRole::Neutral;
        StyleButton(child, theme, role);
    }
}
} // namespace nskry::desktop_style
