#include "pch.h"
#include <windowsx.h>
#include "ui/ui_preferences.h"
#include "ui/rounded_panel.h"
#include "ui/shortcut_layout.h"
#include "ui/settings/native_controls.h"
#include "ui/settings/settings_window.h"
#include "ui/desktop_dialog_style.h"
#include "ui/resources/resource.h"
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <string_view>

namespace nskry {
namespace {
constexpr int IDC_KEY = 107, IDC_SEARCH = 108, IDC_DETECT = 109, IDC_RETURN_SOURCE = 110;
constexpr int IDC_TAB = 100, IDC_RUN = 101, IDC_NOTIFY = 102, IDC_THEME = 103;
constexpr int IDC_PLUGIN_LIST = 120, IDC_PLUGIN_TOGGLE = 121;
constexpr int IDC_PLUGIN_UNINSTALL = 122, IDC_PLUGIN_INSTALL = 123, IDC_PLUGIN_CHECK_UPDATES = 124, IDC_APPLY = 130;
constexpr int IDC_PLUGIN_DETAILS = 125, IDC_OFFICIAL_PLUGINS = 126, IDC_PLUGIN_POLICY = 127;
constexpr int IDC_PLUGIN_SETTINGS = 128, IDC_VIEWPORT = 131, IDC_CONTENT = 132;
constexpr const wchar_t* kThirdPartyPolicy =
    L"Official plugins are developed by Nscry's maintainer or explicitly adopted/certified developers or teams.\n\n"
    L"Other plugins are independent third-party software. Listing, installation, HTTPS or a hash does not certify their safety. "
    L"Native DLL plugins run with the same user permissions as Nscry; they are not sandboxed. They may access files, network and captures.\n\n"
    L"Check the publisher, source code, license and privacy policy before installing. The publisher is responsible for its plugin. "
    L"To the extent permitted by applicable law, Nscry's maintainers provide no warranty for third-party plugins. "
    L"This notice does not waive statutory rights, override GPL rights, or exclude liability that cannot legally be excluded.\n\n"
    L"An 'Official source' label currently records installation provenance, not a cryptographically verified publisher identity.";

void SetText(HWND hwnd, const std::wstring& text) { ::SetWindowTextW(hwnd, text.c_str()); }
HBRUSH Brush(HDC dc, COLORREF color) {
    ::SetDCBrushColor(dc, color);
    return static_cast<HBRUSH>(::GetStockObject(DC_BRUSH));
}
void ShowControl(HWND hwnd, bool show) {
    if (hwnd && bool(::GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_VISIBLE) != show)
        ::ShowWindow(hwnd, show ? SW_SHOWNA : SW_HIDE);
}
}

SettingsWindow::SettingsWindow(SettingsWindowServices services, std::function<void()> onClosed)
    : m_services(std::move(services)), m_onClosed(std::move(onClosed)) {}
SettingsWindow::~SettingsWindow() { m_updateLifetime.reset();CancelPluginUpdate();m_inputPage.reset();m_quickKeys.clear();m_interactionPage.reset();if (m_hwnd) ::DestroyWindow(m_hwnd); if (m_font) ::DeleteObject(m_font); if (m_headingFont) ::DeleteObject(m_headingFont); }

void SettingsWindow::Show(HWND owner, std::optional<std::wstring_view> pluginSelection) {
    std::call_once(s_classOnce, [] {
        WNDCLASSEXW wc{}; wc.cbSize = sizeof(wc); wc.lpfnWndProc = WndProc;
        wc.hInstance = ::GetModuleHandleW(nullptr); wc.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1); wc.lpszClassName = L"NskrySettings";
        ::RegisterClassExW(&wc);
        wc.lpfnWndProc = PageProc;
        wc.hbrBackground = nullptr;
        wc.lpszClassName = L"NskrySettingsPage";
        ::RegisterClassExW(&wc);
    });
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_BAR_CLASSES };
    ::InitCommonControlsEx(&icc);
    const UINT dpi = owner ? ::GetDpiForWindow(owner) : ::GetDpiForSystem();
    m_hwnd = ::CreateWindowExW(WS_EX_APPWINDOW, L"NskrySettings", UiText(L"Nscry Settings", L"Nscry 设置"),
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, CW_USEDEFAULT, CW_USEDEFAULT, ::MulDiv(864, dpi ? dpi : 96, 96),
        ::MulDiv(640, dpi ? dpi : 96, 96), owner, nullptr,
        ::GetModuleHandleW(nullptr), this);
    if (!m_hwnd) return;
    if (pluginSelection) {
        SelectPage(2);
        const auto selected = std::find_if(m_plugins.begin(), m_plugins.end(),
            [&](const auto& plugin) { return plugin.id == *pluginSelection; });
        if (selected != m_plugins.end()) {
            ::SendMessageW(m_pluginList, LB_SETCURSEL, std::distance(m_plugins.begin(), selected), 0);
            RefreshPluginDetails();
        }
    }
    ::ShowWindow(m_hwnd, SW_SHOW);
    ::SetForegroundWindow(m_hwnd);
}

bool SettingsWindow::HandleInput(const MSG &message) {
    if (!m_hwnd || (message.hwnd != m_hwnd && !::IsChild(m_hwnd, message.hwnd)))
        return false;
    if (message.message == WM_MOUSEWHEEL || message.message == WM_MOUSEHWHEEL)
        return RouteWheel(message);
    if (message.message != WM_KEYDOWN || message.wParam != VK_TAB || ::GetKeyState(VK_CONTROL) < 0)
        return false;
    const auto focus = ::GetFocus();
    const auto next = ::GetNextDlgTabItem(m_hwnd, ::IsChild(m_hwnd, focus) ? focus : nullptr,
                                         ::GetKeyState(VK_SHIFT) < 0);
    if (!next) return false;
    if (::IsChild(m_pageContent, next)) {
        if (m_inputPage) m_inputPage->EnsureVisible(next);
        if (m_interactionPage) m_interactionPage->EnsureVisible(next);
        RECT rect{}, client{};
        ::GetWindowRect(next, &rect);
        ::MapWindowPoints(HWND_DESKTOP, m_viewport, reinterpret_cast<POINT*>(&rect), 2);
        ::GetClientRect(m_viewport, &client);
        const UINT dpi = ::GetDpiForWindow(m_hwnd);
        const auto expose = [dpi](LONG start, LONG end, LONG viewport) {
            const LONG delta = start < 0 ? start : end > viewport ? end - viewport : 0;
            return ::MulDiv(delta, 96, dpi ? dpi : 96);
        };
        m_scrollX += expose(rect.left, rect.right, client.right);
        m_scrollY += expose(rect.top, rect.bottom, client.bottom);
        PositionPage();
    }
    ::SetFocus(next);
    return true;
}

bool SettingsWindow::RouteWheel(const MSG &message) {
    if (::GetKeyState(VK_CONTROL) < 0) return false;
    const POINT point{GET_X_LPARAM(message.lParam), GET_Y_LPARAM(message.lParam)};
    RECT viewport{};
    if (!::GetWindowRect(m_viewport, &viewport) || !::PtInRect(&viewport, point)) return false;
    const auto under = ::WindowFromPoint(point);
    const bool horizontal = message.message == WM_MOUSEHWHEEL || (GET_KEYSTATE_WPARAM(message.wParam) & MK_SHIFT);
    const int delta = GET_WHEEL_DELTA_WPARAM(message.wParam);
    if (!horizontal) {
        for (const auto pane : {m_pluginList, m_pluginDetails, m_inputPage ? m_inputPage->Hwnd() : nullptr,
                                m_interactionPage ? m_interactionPage->Hwnd() : nullptr}) {
            if (!pane || !::IsWindowVisible(pane) || (under != pane && !::IsChild(pane, under))) continue;
            SCROLLINFO info{sizeof(info), SIF_ALL};
            if (::GetScrollInfo(pane, SB_VERT, &info) && (delta > 0 ? info.nPos > info.nMin
                : info.nPos + static_cast<int>(info.nPage) <= info.nMax)) {
                ::SendMessageW(pane, message.message, message.wParam, message.lParam);
                return true;
            }
        }
    }
    m_wheelRemainder += delta;
    const int steps = m_wheelRemainder / WHEEL_DELTA;
    m_wheelRemainder %= WHEEL_DELTA;
    if (!steps) return true;
    if (horizontal) m_scrollX += (message.message == WM_MOUSEHWHEEL ? steps : -steps) * 48;
    else m_scrollY -= steps * 48;
    PositionPage();
    return true;
}

LRESULT CALLBACK SettingsWindow::PageProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE)
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA,
            reinterpret_cast<LONG_PTR>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams));
    const auto self = reinterpret_cast<SettingsWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return ::DefWindowProcW(hwnd, msg, wp, lp);
    switch (msg) {
    case WM_ERASEBKGND:
        self->PaintBackground(hwnd, reinterpret_cast<HDC>(wp));
        return TRUE;
    case WM_VSCROLL:
    case WM_HSCROLL:
        if (!lp && hwnd == self->m_viewport) {
            self->ScrollSettings(msg == WM_VSCROLL ? SB_VERT : SB_HORZ, LOWORD(wp));
            return 0;
        }
        if (!lp) break;
        [[fallthrough]];
    case WM_DRAWITEM:
        if (lp && CaptureFields::Draw(*reinterpret_cast<DRAWITEMSTRUCT*>(lp), self->m_captureDraft.snapBackdropColor))
            return TRUE;
        break;
    case WM_COMMAND:
    case WM_NOTIFY:
    case WM_NSKRY_SETTINGS_DIRTY:
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX:
        return ::SendMessageW(self->m_hwnd, msg, wp, lp);
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK SettingsWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<SettingsWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        self = reinterpret_cast<SettingsWindow*>(reinterpret_cast<CREATESTRUCTW*>(lp)->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self)); self->m_hwnd = hwnd;
    }
    return self ? self->HandleMessage(msg, wp, lp) : ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT SettingsWindow::HandleMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_ACTIVATEAPP:if(!wp && m_inputPage)m_inputPage->StopRecording();break;
    case WM_CREATE: CreateControls(); ::DragAcceptFiles(m_hwnd, TRUE); RefreshFromServices(); return 0;
    case WM_NOTIFY: if (reinterpret_cast<NMHDR*>(lp)->idFrom == IDC_TAB && reinterpret_cast<NMHDR*>(lp)->code == TCN_SELCHANGE) SelectPage(TabCtrl_GetCurSel(m_tab)); return 0;
    case WM_NSKRY_SETTINGS_DIRTY:
        RefreshDirtyState();
        return 0;
    case WM_COMMAND:
        if (LOWORD(wp) == IDC_RUN || LOWORD(wp) == IDC_NOTIFY || LOWORD(wp) == IDC_THEME ||
            LOWORD(wp) == 104 || LOWORD(wp) == 105)
            RefreshDirtyState();
        if (LOWORD(wp) == IDC_SEARCH && (HIWORD(wp) == EN_SETFOCUS || HIWORD(wp) == EN_KILLFOCUS)) {
            ::InvalidateRect(m_pageContent, nullptr, TRUE);
            return 0;
        }
        if (LOWORD(wp) == IDC_SEARCH && HIWORD(wp) == EN_CHANGE && m_inputPage) {
            wchar_t query[129]{};
            ::GetWindowTextW(m_search, query, 129);
            m_inputPage->Filter(query);
            return 0;
        }
        if (LOWORD(wp) == IDC_KEY && HIWORD(wp) == BN_CLICKED && m_inputPage) {
            m_inputPage->StartInline(HWND(lp));
            return 0;
        }
        if (LOWORD(wp) == IDC_DETECT || LOWORD(wp) == IDC_RETURN_SOURCE) {
            m_captureDraft.detectElements = SendMessageW(m_detect, BM_GETCHECK, 0, 0) == BST_CHECKED;
            m_captureDraft.pipReturnOnDoubleClick = SendMessageW(m_returnSource, BM_GETCHECK, 0, 0) == BST_CHECKED;
            RefreshDirtyState();
            return 0;
        }
        if (CaptureFields::Owns(LOWORD(wp))) {
            if (m_captureFields.Command(LOWORD(wp), HIWORD(wp), m_captureDraft)) RefreshDirtyState();
            return 0;
        }
        if (LOWORD(wp) == IDC_PLUGIN_SETTINGS) {
            if (m_updateBusy) return 0;
            const auto i = static_cast<int>(SendMessageW(m_pluginList, LB_GETCURSEL, 0, 0));
            if (i >= 0 && i < static_cast<int>(m_plugins.size()) && m_services.showPluginSettings &&
                !m_services.showPluginSettings(m_plugins[i].id, m_hwnd))
                MessageBoxW(m_hwnd, UiText(L"Plugin settings could not be opened.", L"无法打开插件设置。"), L"Nscry", MB_ICONWARNING);
            return 0;
        }
        if(m_updateBusy && (LOWORD(wp)==IDC_PLUGIN_TOGGLE || LOWORD(wp)==IDC_PLUGIN_UNINSTALL || LOWORD(wp)==IDC_PLUGIN_INSTALL))return 0;
        if (LOWORD(wp) >= 140 && LOWORD(wp) <= 154) { OnVisualControl(LOWORD(wp)); return 0; }
        if (LOWORD(wp) == IDC_APPLY) ApplySettings();
        else if (LOWORD(wp) == IDC_PLUGIN_TOGGLE) ToggleSelectedPlugin();
        else if (LOWORD(wp) == IDC_PLUGIN_UNINSTALL) UninstallSelectedPlugin();
        else if (LOWORD(wp) == IDC_PLUGIN_INSTALL) BrowseAndInstallPlugin();
        else if (LOWORD(wp) == IDC_PLUGIN_CHECK_UPDATES) CheckForPluginUpdates();
        else if (LOWORD(wp) == IDC_OFFICIAL_PLUGINS) OpenOfficialPluginsPage();
        else if (LOWORD(wp) == IDC_PLUGIN_POLICY) ShowThirdPartyPolicy();
        else if (LOWORD(wp) == IDC_PLUGIN_LIST && HIWORD(wp) == LBN_SELCHANGE) RefreshPluginDetails();
        return 0;
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        m_palette = GetDesktopPalette();
        ApplyUiFont();
        ::RedrawWindow(m_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
        return 0;
    case WM_ERASEBKGND:
        PaintBackground(m_hwnd, reinterpret_cast<HDC>(wp));
        return TRUE;
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        const auto dc = reinterpret_cast<HDC>(wp);
        const auto control = reinterpret_cast<HWND>(lp);
        const bool onPanel = control == m_footer || control == m_dirty || control == m_pluginDetails ||
            (m_page == 0 && (control == m_runAtStartup || control == m_notifications || control == m_hideMonitor || CaptureFields::Owns(GetDlgCtrlID(control)) ||
             std::find(m_generalHeadings.begin(), m_generalHeadings.end(), control) != m_generalHeadings.end() ||
             std::find(m_generalDecor.begin(), m_generalDecor.end(), control) != m_generalDecor.end()));
        const COLORREF color = msg != WM_CTLCOLORSTATIC || onPanel ? m_palette.panel : m_palette.window;
        ::SetBkColor(dc, color);
        ::SetTextColor(dc, m_captureFields.Muted(GetDlgCtrlID(control)) ? m_palette.secondary : m_palette.text);
        ::SetDCBrushColor(dc, color);
        return reinterpret_cast<LRESULT>(::GetStockObject(DC_BRUSH));
    }
    case WM_SIZE: LayoutControls(); return 0;
    case WM_DPICHANGED: {
        const auto& suggested = *reinterpret_cast<const RECT*>(lp);
        ::SetWindowPos(m_hwnd, nullptr, suggested.left, suggested.top, suggested.right - suggested.left,
                       suggested.bottom - suggested.top, SWP_NOZORDER | SWP_NOACTIVATE);
        ApplyUiFont();
        LayoutControls();
        return 0;
    }
    case WM_GETMINMAXINFO: {
        const UINT dpi = ::GetDpiForWindow(m_hwnd);
        reinterpret_cast<MINMAXINFO*>(lp)->ptMinTrackSize = {
            ::MulDiv(420, dpi ? dpi : 96, 96), ::MulDiv(340, dpi ? dpi : 96, 96)};
        return 0;
    }
    case WM_HSCROLL:
        for (int i = 0; i < 6; ++i)
            if (lp && reinterpret_cast<HWND>(lp) == m_visualSliders[i]) OnVisualControl(149 + i);
        return 0;
    case WM_DROPFILES: {
        const HDROP drop = reinterpret_cast<HDROP>(wp);
        const UINT count = ::DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
        if (count != 1) ::MessageBoxW(m_hwnd, UiText(L"Drop one .nskryplugin package at a time.", L"每次拖入一个 .nskryplugin 插件包。"), UiText(L"Nscry Settings", L"Nscry 设置"), MB_ICONINFORMATION);
        else {
            const UINT length = ::DragQueryFileW(drop, 0, nullptr, 0);
            std::vector<wchar_t> path(length + 1);
            ::DragQueryFileW(drop, 0, path.data(), static_cast<UINT>(path.size()));
            InstallThirdPartyPackage(path.data());
        }
        ::DragFinish(drop);
        return 0;
    }
    case WM_CLOSE:
        RequestClose();
        return 0;
    case WM_DESTROY: m_hwnd = nullptr; if (!m_closed) Close(); return 0;
    }
    return ::DefWindowProcW(m_hwnd, msg, wp, lp);
}

void SettingsWindow::PaintBackground(HWND surface, HDC dc) const {
    RECT client{};
    ::GetClientRect(surface, &client);
    ::FillRect(dc, &client, Brush(dc, m_palette.window));
    if (surface != m_pageContent || (m_page != 0 && m_page != 1)) return;
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const auto scale = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
    Gdiplus::Graphics graphics(dc);
    graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    if (m_page == 1) {
        RECT box{};
        ::GetWindowRect(m_search, &box);
        ::MapWindowPoints(HWND_DESKTOP, surface, reinterpret_cast<POINT*>(&box), 2);
        ::InflateRect(&box, scale(10), scale(6));
        PaintRoundedPanel(graphics, box, scale(desktop_style::ControlRadius), m_palette.panel,
                          ::GetFocus() == m_search ? m_palette.accent : m_palette.border);
        return;
    }
    for (const auto &card : m_generalCards) {
        const RECT bounds{scale(card.left), scale(card.top), scale(card.right), scale(card.bottom)};
        if (::RectVisible(dc, &bounds))
            PaintRoundedPanel(graphics, bounds, scale(12), m_palette.panel, m_palette.border);
    }
}

LRESULT CALLBACK SettingsWindow::NavigationProc(HWND window, UINT message, WPARAM wp, LPARAM lp,
                                                UINT_PTR id, DWORD_PTR data) {
    const auto self = reinterpret_cast<SettingsWindow*>(data);
    if (message == WM_ERASEBKGND) return TRUE;
    if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = ::BeginPaint(window, &paint);
        self->PaintNavigation(window, dc);
        ::EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_PRINTCLIENT) {
        self->PaintNavigation(window, reinterpret_cast<HDC>(wp));
        return 0;
    }
    if (message == WM_KEYDOWN) {
        const int last = TabCtrl_GetItemCount(window) - 1;
        if (last >= 0) {
            int page = TabCtrl_GetCurSel(window);
            switch (wp) {
            case VK_UP:   page = (std::max)(0, page - 1); break;
            case VK_DOWN: page = (std::min)(last, page + 1); break;
            case VK_HOME: page = 0; break;
            case VK_END:  page = last; break;
            default: return ::DefSubclassProc(window, message, wp, lp);
            }
            self->SelectPage(page);
            return 0;
        }
    }
    if (message == WM_NCDESTROY) ::RemoveWindowSubclass(window, NavigationProc, id);
    return ::DefSubclassProc(window, message, wp, lp);
}

void SettingsWindow::PaintNavigation(HWND window, HDC dc) const {
    RECT bounds{};
    ::GetClientRect(window, &bounds);
    ::FillRect(dc, &bounds, Brush(dc, m_palette.window));
    const int count = TabCtrl_GetItemCount(window);
    RECT panel{};
    for (int i = 0; i < count; ++i) {
        RECT item{};
        if (TabCtrl_GetItemRect(window, i, &item)) ::UnionRect(&panel, &panel, &item);
    }
    if (!::IsRectEmpty(&panel)) {
        Gdiplus::Graphics canvas(dc);
        canvas.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const auto radius = ::MulDiv(desktop_style::ToolbarRadius, ::GetDpiForWindow(m_hwnd), 96);
        PaintRoundedPanel(canvas, panel, radius, m_palette.panel, m_palette.border);
    }
    const int focus = ::GetFocus() == window ? TabCtrl_GetCurSel(window) : -1;
    for (int i = 0; i < count; ++i) {
        RECT item{};
        if (TabCtrl_GetItemRect(window, i, &item)) PaintTab(dc, item, i, i == focus);
    }
}

void SettingsWindow::PaintTab(HDC dc, RECT bounds, int index, bool focused) const {
    const bool selected = index == m_page;
    const auto dpi = ::GetDpiForWindow(m_hwnd);
    const int inset = ::MulDiv(desktop_style::ToolbarInset, dpi, 96);
    ::InflateRect(&bounds, -inset, -inset);
    if (selected) {
        Gdiplus::Graphics surface(dc);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const bool highContrast = DesktopHighContrast();
        PaintRoundedPanel(surface, bounds, ::MulDiv(desktop_style::ControlRadius, dpi, 96),
                          highContrast ? m_palette.accent : m_palette.hover, m_palette.accent);
    }
    wchar_t title[80]{};
    TCITEMW tab{};
    tab.mask = TCIF_TEXT;
    tab.pszText = title;
    tab.cchTextMax = ARRAYSIZE(title);
    TabCtrl_GetItem(m_tab, index, &tab);
    const auto font = selected && m_headingFont ? m_headingFont : m_font;
    const auto old = font ? ::SelectObject(dc, font) : nullptr;
    ::SetBkMode(dc, TRANSPARENT);
    ::SetTextColor(dc, selected && DesktopHighContrast() ? m_palette.onAccent : m_palette.text);
    RECT textBounds = bounds;
    ::InflateRect(&textBounds, -::MulDiv(10, dpi, 96), 0);
    ::DrawTextW(dc, title, -1, &textBounds, DT_LEFT | DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS | DT_NOPREFIX);
    if (old) ::SelectObject(dc, old);
    if (focused) {
        ::InflateRect(&bounds, -3, -3);
        ::DrawFocusRect(dc, &bounds);
    }
}

void SettingsWindow::CreateControls() {
    m_tab = ::CreateWindowExW(0, WC_TABCONTROLW, nullptr, WS_CHILD | WS_VISIBLE | WS_TABSTOP |
        WS_CLIPSIBLINGS | TCS_FIXEDWIDTH | TCS_MULTILINE | TCS_VERTICAL,
        0, 0, 1, 1, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TAB)), nullptr, nullptr);
    const wchar_t* tabs[] = { UiText(L"General", L"常规"), UiText(L"Hotkeys", L"快捷键"), UiText(L"Plugins", L"插件"), UiText(L"About", L"关于"), UiText(L"Window effects", L"窗口效果"), UiText(L"Input style", L"输入外观") };
    for (const auto* tab : tabs) { TCITEMW item{}; item.mask = TCIF_TEXT; item.pszText = const_cast<wchar_t*>(tab); TabCtrl_InsertItem(m_tab, TabCtrl_GetItemCount(m_tab), &item); }
    ::SetWindowSubclass(m_tab, NavigationProc, 1, reinterpret_cast<DWORD_PTR>(this));
    const auto page = [&](HWND parent, int id, DWORD flags) {
        return ::CreateWindowExW(WS_EX_CONTROLPARENT | (id == IDC_VIEWPORT ? WS_EX_COMPOSITED : 0), L"NskrySettingsPage", L"",
            WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN | flags, 0, 0, 0, 0, parent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), ::GetModuleHandleW(nullptr), this);
    };
    m_viewport = page(m_hwnd, IDC_VIEWPORT, WS_VSCROLL | WS_HSCROLL);
    m_pageContent = page(m_viewport, IDC_CONTENT, 0);
    auto control = [&](DWORD style, const wchar_t* text, int id, int x, int y, int w, int h) {
        return ::CreateWindowExW(0, L"BUTTON", text, WS_CHILD | style | ((style & BS_TYPEMASK) == BS_GROUPBOX ? 0 : WS_TABSTOP), x, y, w, h, m_pageContent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr); };
    const auto labelAt = [&](const wchar_t *label, int x, int y, int width) {
        return ::CreateWindowExW(0, L"STATIC", label, WS_CHILD | SS_CENTERIMAGE | SS_NOPREFIX,
                                 x, y, width, 24, m_pageContent, nullptr, nullptr, nullptr);
    };
    m_generalHeadings = {
        labelAt(UiText(L"Capture", L"截图与框选"), 0, 0, 0),
        labelAt(UiText(L"Picture in picture", L"画中画"), 0, 0, 0),
        labelAt(UiText(L"Startup and notifications", L"启动与通知"), 0, 0, 0),
        labelAt(UiText(L"Appearance", L"外观与语言"), 0, 0, 0)
    };
    m_detect = control(BS_AUTOCHECKBOX, UiText(L"Detect interface elements", L"检测界面元素"), IDC_DETECT, 0,0,0,0);
    m_returnSource = control(BS_AUTOCHECKBOX | BS_MULTILINE, UiText(L"Double-click to return to source", L"双击回到来源窗口"), IDC_RETURN_SOURCE, 0,0,0,0);
    m_generalDecor = {m_detect, m_returnSource};
    m_runAtStartup = control(BS_AUTOCHECKBOX, UiText(L"Start Nscry when I sign in", L"登录 Windows 时启动 Nscry"), IDC_RUN, 48, 103, 292, 28);
    m_notifications = control(BS_AUTOCHECKBOX, UiText(L"Show notifications", L"显示通知"), IDC_NOTIFY, 48, 139, 292, 28);
    m_hideMonitor = control(BS_AUTOCHECKBOX | BS_MULTILINE, UiText(L"Hide when source has focus", L"来源窗口聚焦时自动隐藏"),
                           104, 48, 175, 292, 32);
    m_captureFields.Create(m_pageContent);
    m_generalDecor.push_back(labelAt(UiText(L"Theme", L"主题"), 390, 105, 92));
    m_generalDecor.push_back(labelAt(UiText(L"Language", L"语言"), 390, 151, 92));
    m_theme = ::CreateWindowExW(0, WC_COMBOBOXW, nullptr, WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST, 484, 104, 160, 150,
                            m_pageContent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_THEME)), nullptr, nullptr);
    for (const auto *label : {UiText(L"System", L"跟随系统"), UiText(L"Light", L"浅色"), UiText(L"Dark", L"深色")})
        ::SendMessageW(m_theme, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    m_language = ::CreateWindowExW(0, WC_COMBOBOXW, nullptr, WS_CHILD | WS_TABSTOP | CBS_DROPDOWNLIST,
        484, 150, 160, 150, m_pageContent, reinterpret_cast<HMENU>(105), nullptr, nullptr);
    for (const auto* label : {L"System / 跟随系统", L"简体中文", L"English"})
        ::SendMessageW(m_language, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label));
    auto definitions = m_services.getShortcuts ? m_services.getShortcuts() : CoreShortcuts();
    if (DesktopUiChinese()) {
        for (auto& definition : definitions) {
            if (const auto* label = ShortcutLabelZh(definition.id); *label) definition.label = label;
            if (const auto* name = shortcut_layout::PluginNameZh(definition.id); *name) definition.pluginName = name;
        }
    }
    m_inputPage = std::make_unique<InputPage>(m_pageContent, definitions, m_services.setRecording);
    auto quickKey = [&](const auto& def, size_t card, const wchar_t* name) {
        auto label = labelAt(name, 0, 0, 0);
        auto button = control(BS_PUSHBUTTON, L"", IDC_KEY, 0,0,0,0);
        m_inputPage->BindKey(button, def.id);
        m_quickKeys.push_back({label, button, card});
        m_generalDecor.push_back(label);
        m_generalDecor.push_back(button);
    };
    std::wstring plugin;
    for (const auto& def : definitions) {
        if (def.id == L"core.capture") quickKey(def, 0, UiText(L"Capture", L"发起截图"));
        else if (def.id == L"core.monitor") quickKey(def, 1, UiText(L"Start PiP", L"框选画中画"));
        else if (def.id == L"core.exit") quickKey(def, 2, UiText(L"Quit", L"退出程序"));
        else if (def.id == L"core.precision") quickKey(def, 0, UiText(L"Precision", L"精细调整"));
        else if (def.generalJump && !def.pluginId.empty()) {
            if (plugin != def.pluginId) {
                plugin = def.pluginId;
                m_generalHeadings.push_back(labelAt(def.pluginName.c_str(), 0, 0, 0));
            }
            quickKey(def, m_generalHeadings.size() - 1, def.label.c_str());
        }
    }
    // Native Tab traversal follows sibling order, independently of visual positions.
    HWND previous = HWND_TOP;
    const auto next = [&](HWND item) {
        SetWindowPos(item, previous, 0,0,0,0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
        previous = item;
    };
    for (size_t card = 0; card < m_generalHeadings.size(); ++card) {
        if (card == 0) next(m_detect);
        if (card == 1) { next(m_hideMonitor); next(m_returnSource); }
        if (card == 2) { m_captureFields.TabOrder(next); next(m_runAtStartup); next(m_notifications); }
        if (card == 3) { next(m_theme); next(m_language); }
        for (auto key : m_quickKeys) if (key.card == card) next(key.button);
    }
    m_search = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_TABSTOP | ES_AUTOHSCROLL,
        0,0,0,0,m_pageContent, HMENU(INT_PTR(IDC_SEARCH)), nullptr, nullptr);
    next(m_search);
    SendMessageW(m_search, EM_SETLIMITTEXT, 128, 0);
    SendMessageW(m_search, EM_SETCUEBANNER, TRUE, LPARAM(UiText(L"Find action, plugin or shortcut", L"搜索动作、插件或快捷键")));
    m_hotkeyDecor = {m_search, labelAt(UiText(L"Search", L"搜索"), 0,0,0), labelAt(UiText(L"Click a binding to record. Release to finish.", L"点击键位录制，松开完成。"), 0,0,0)};

    m_pluginHeadings = {labelAt(UiText(L"Installed plugins", L"已安装插件"), 32, 61, 240),
                        labelAt(UiText(L"Plugin details", L"插件详情"), 282, 61, 350)};
    m_pluginList = ::CreateWindowExW(0, L"LISTBOX", nullptr, WS_CHILD | WS_TABSTOP | LBS_NOTIFY | WS_VSCROLL | WS_HSCROLL | LBS_NOINTEGRALHEIGHT, 32, 58, 630, 240, m_pageContent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLUGIN_LIST)), nullptr, nullptr);
    m_pluginToggle = control(BS_PUSHBUTTON, UiText(L"Enable / Disable", L"启用或禁用"), IDC_PLUGIN_TOGGLE, 32, 315, 130, 28);
    m_pluginUninstall = control(BS_PUSHBUTTON, UiText(L"Uninstall", L"卸载"), IDC_PLUGIN_UNINSTALL, 175, 315, 100, 28);
    m_pluginInstall = control(BS_PUSHBUTTON, UiText(L"Install third-party plugin...", L"安装第三方插件…"), IDC_PLUGIN_INSTALL, 288, 315, 190, 28);
    m_pluginCheckUpdates = control(BS_PUSHBUTTON, UiText(L"Check for updates", L"检查更新"), IDC_PLUGIN_CHECK_UPDATES, 492, 315, 170, 28);
    m_pluginDetails = ::CreateWindowExW(0, L"EDIT", UiText(L"Select a plugin to view its information.", L"选择插件以查看详情。"),
        WS_CHILD | WS_TABSTOP | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL,
        32, 250, 630, 130, m_pageContent, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PLUGIN_DETAILS)), nullptr, nullptr);
    m_officialPlugins = control(BS_PUSHBUTTON, UiText(L"Browse official plugins...", L"浏览官方插件…"), IDC_OFFICIAL_PLUGINS, 32, 420, 210, 28);
    m_thirdPartyPolicy = control(BS_PUSHBUTTON, UiText(L"Third-party plugin policy...", L"第三方插件政策…"), IDC_PLUGIN_POLICY, 255, 420, 220, 28);
    m_pluginSettings = control(BS_PUSHBUTTON, UiText(L"Plugin settings...", L"插件设置…"), IDC_PLUGIN_SETTINGS, 488, 420, 174, 28);
    m_aboutText = ::CreateWindowExW(0, L"STATIC", UiText(
        L"Nscry\n\nLightweight Windows capture and picture in picture.\n\nVersion " NSKRY_VERSION L"\nPlugin API version 2",
        L"Nscry\n\n轻量 Windows 截图与画中画工具。\n\n版本 " NSKRY_VERSION L"\n插件 API 版本 2"), WS_CHILD | SS_LEFT,
        52, 72, 520, 180, m_pageContent, nullptr, nullptr, nullptr);
    m_footer = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFT, 0, 0, 0, 0,
        m_hwnd, nullptr, nullptr, nullptr);
    m_dirty = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_LEFT | SS_CENTERIMAGE,
        0, 0, 0, 0, m_hwnd, nullptr, nullptr, nullptr);
    m_apply = ::CreateWindowExW(0, L"BUTTON", UiText(L"Apply", L"应用"), WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
        0, 0, 0, 0, m_hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_APPLY)), nullptr, nullptr);
    ApplyUiFont();
    SelectPage(0);
}

void SettingsWindow::CreateEffects() {
    m_effectPlacements.clear();
    auto visual = [&](EffectRole role, const wchar_t* type, const wchar_t* text, DWORD style, int id, int y) {
        HWND item = ::CreateWindowExW(0, type, text, WS_CHILD | style | (id ? WS_TABSTOP : 0), 0, 0, 0, 0, m_pageContent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), nullptr, nullptr);
        m_effectPlacements.push_back({item, role, y});
        m_visualControls.push_back(item); return item;
    };
    auto preset = [&](int id, int y) {
        HWND combo = visual(EffectRole::Choice, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST, id, y);
        for (const auto* text : {UiText(L"Win11 style", L"Windows 11 风格"), UiText(L"macOS style (approx.)", L"近似 macOS 风格"), UiText(L"Custom", L"自定义")})
            ::SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
        return combo;
    };
    m_shadowEnabled = visual(EffectRole::Toggle, L"BUTTON", UiText(L"Shadow", L"阴影"), BS_AUTOCHECKBOX, 140, 16);
    m_shadowPreset = preset(141, 14);
    m_cornersEnabled = visual(EffectRole::Toggle, L"BUTTON", UiText(L"Rounded corners", L"圆角"), BS_AUTOCHECKBOX, 142, 203);
    m_cornerPreset = preset(143, 201);
    m_cornerMode = visual(EffectRole::Choice, WC_COMBOBOXW, L"", CBS_DROPDOWNLIST, 144, 237);
    for (const auto* text : {UiText(L"Win11 system preference", L"Windows 11 系统设置"), UiText(L"Fixed radius (DIP)", L"固定半径（DIP）"), UiText(L"Percentage of short edge", L"短边比例")})
        ::SendMessageW(m_cornerMode, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text));
    visual(EffectRole::Label, L"STATIC", UiText(L"Corner size rule:", L"圆角尺寸规则"), 0, 0, 241);
    const wchar_t* labels[] = {UiText(L"Opacity (%)", L"不透明度（%）"), UiText(L"Blur sigma (DIP)", L"模糊强度（DIP）"), UiText(L"Range (DIP)", L"范围（DIP）"), UiText(L"Offset Y (DIP)", L"纵向偏移（DIP）"), UiText(L"Radius (DIP; system ref.)", L"半径（DIP，系统参考值）"), UiText(L"Short-edge percentage", L"短边比例")};
    const int maximum[] = {50, 8, 24, 6, 24, 15};
    for (int i = 0; i < 6; ++i) {
        const int y = i < 4 ? 52 + i * 35 : 276 + (i - 4) * 35;
        visual(EffectRole::Label, L"STATIC", labels[i], 0, 0, y + 4);
        m_visualSliders[i] = visual(EffectRole::Slider, TRACKBAR_CLASSW, L"", TBS_HORZ | TBS_NOTICKS, 149 + i, y);
        ::SendMessageW(m_visualSliders[i], TBM_SETRANGE, TRUE, MAKELPARAM(0, maximum[i]));
        m_visualValues[i] = visual(EffectRole::Value, L"STATIC", L"", 0, 0, y + 4);
    }
    visual(EffectRole::Help, L"STATIC", UiText(
           L"Effects apply to the window appearance. Copy, Save and OCR use the original image.\nSelect Apply to update existing and future windows.",
           L"窗口效果仅用于显示。复制、保存和文字识别使用原图。\n选择「应用」以更新现有及之后打开的窗口。"),
           0, 0, 364);
    RefreshVisualControls();
}

void SettingsWindow::ScrollSettings(int bar, int request) {
    SCROLLINFO info{sizeof(info), SIF_ALL};
    if (!::GetScrollInfo(m_viewport, bar, &info)) return;
    int &position = bar == SB_HORZ ? m_scrollX : m_scrollY;
    switch (request) {
    case SB_LINEUP: position -= 32; break;
    case SB_LINEDOWN: position += 32; break;
    case SB_PAGEUP: position -= static_cast<int>(info.nPage) / 2; break;
    case SB_PAGEDOWN: position += static_cast<int>(info.nPage) / 2; break;
    case SB_THUMBPOSITION:
    case SB_THUMBTRACK: position = info.nTrackPos; break;
    case SB_TOP: position = 0; break;
    case SB_BOTTOM: position = info.nMax; break;
    default: return;
    }
    PositionPage();
}

void SettingsWindow::ApplyUiFont() {
    NONCLIENTMETRICSW metrics{sizeof(metrics)};
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    if (!::SystemParametersInfoForDpi(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0, dpi))
        return;
    metrics.lfMessageFont.lfHeight = (std::min<LONG>)(metrics.lfMessageFont.lfHeight, -::MulDiv(14, dpi ? dpi : 96, 96));
    HFONT font = ::CreateFontIndirectW(&metrics.lfMessageFont);
    if (!font) return;
    ::EnumChildWindows(m_hwnd, [](HWND child, LPARAM value) -> BOOL {
        ::SendMessageW(child, WM_SETFONT, value, TRUE);
        return TRUE;
    }, reinterpret_cast<LPARAM>(font));
    if (m_font) ::DeleteObject(m_font);
    m_font = font;
    const auto theme = DesktopUiPreferences().theme;
    settings_style::Style(m_hwnd);
    const BOOL dark = !DesktopHighContrast() && theme == NSKRY_UI_THEME_DARK;
    ::DwmSetWindowAttribute(m_hwnd, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    desktop_style::StyleButtons(m_hwnd, theme, IDC_APPLY);
    desktop_style::StyleButtons(m_pageContent, theme, IDC_PLUGIN_SETTINGS, IDC_PLUGIN_UNINSTALL);
    if (m_interactionPage) desktop_style::StyleButtons(m_interactionPage->Hwnd(), theme);
    metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
    metrics.lfMessageFont.lfHeight = (std::min<LONG>)(metrics.lfMessageFont.lfHeight, -::MulDiv(16, dpi ? dpi : 96, 96));
    HFONT heading = ::CreateFontIndirectW(&metrics.lfMessageFont);
    if (m_interactionPage) m_interactionPage->SetHeadingFont(heading ? heading : font);
    for (const auto &headings : {&m_generalHeadings, &m_pluginHeadings})
        for (const auto child : *headings)
            ::SendMessageW(child, WM_SETFONT, reinterpret_cast<WPARAM>(heading ? heading : font), TRUE);
    if (auto* input = m_inputPage.get()) {
        input->SetHeadingFont(heading ? heading : font);
        desktop_style::StyleButtons(input->Hwnd(), theme);
    }
    if (m_headingFont) ::DeleteObject(m_headingFont);
    m_headingFont = heading;
    m_captureFields.HeadingFont(heading ? heading : font);
}

void SettingsWindow::PositionPage(bool layout) {
    RECT viewport{};
    ::GetClientRect(m_viewport, &viewport);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const auto scale = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
    const auto scroll = [&](int axis, int extent, int visible, int &offset) {
        const int view = ::MulDiv(visible, 96, dpi ? dpi : 96);
        offset = std::clamp(offset, 0, (std::max)(0, extent - view));
        SCROLLINFO info{sizeof(info), SIF_RANGE | SIF_PAGE | SIF_POS,
                        0, (std::max)(0, extent - 1), static_cast<UINT>(view), offset};
        if (layout) ::SetScrollInfo(m_viewport, axis, &info, TRUE);
        else if (::GetScrollPos(m_viewport, axis) != offset) ::SetScrollPos(m_viewport, axis, offset, TRUE);
    };
    scroll(SB_HORZ, m_contentWidth, viewport.right, m_scrollX);
    scroll(SB_VERT, m_contentHeight, viewport.bottom, m_scrollY);
    if (!layout) {
        // Move the whole page as one unit. Retain valid pixels, including child controls.
        ::SetWindowPos(m_pageContent, nullptr, -scale(m_scrollX), -scale(m_scrollY), 0, 0,
                       SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_DEFERERASE);
        return;
    }
    ::SetWindowPos(m_pageContent, nullptr, -scale(m_scrollX), -scale(m_scrollY),
                   scale(m_contentWidth), scale(m_contentHeight), SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOCOPYBITS);
    ::RedrawWindow(m_viewport, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_FRAME | RDW_ALLCHILDREN);
}

void SettingsWindow::LayoutControls() {
    if (!m_pageContent || !m_tab || !m_apply) return;
    RECT client{};
    ::GetClientRect(m_hwnd, &client);
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    const auto scale = [dpi](int n) { return ::MulDiv(n, dpi ? dpi : 96, 96); };
    const auto logical = [dpi](int n) { return ::MulDiv(n, 96, dpi ? dpi : 96); };
    const int viewWidth = logical(client.right), viewHeight = logical(client.bottom);
    constexpr int top = 8, railLeft = 8, railGap = 8, rowHeight = 38;
    const int railWidth = std::clamp(viewWidth - 320, 112, 156);
    const int paneLeft = railLeft + railWidth + railGap;
    const int footer = (::GetWindowLongPtrW(m_footer, GWL_STYLE) & WS_VISIBLE) ? 52 : 0;
    const auto move = [&](HWND control, int x, int y, int width, int height) {
        if (control) ::SetWindowPos(control, nullptr, scale(x), scale(y), scale((std::max)(1, width)),
                                    scale((std::max)(1, height)), SWP_NOZORDER | SWP_NOACTIVATE);
    };
    // The native vertical tab control takes the along-column dimension first.
    TabCtrl_SetItemSize(m_tab, scale(rowHeight), scale(railWidth - 8));
    move(m_tab, railLeft, top, railWidth, viewHeight - 2 * top);
    move(m_viewport, paneLeft, top, viewWidth - paneLeft, viewHeight - top - footer);
    move(m_footer, paneLeft, viewHeight - 52, viewWidth - paneLeft, 52);
    move(m_dirty, paneLeft + 16, viewHeight - 42, viewWidth - paneLeft - 150, 32);
    move(m_apply, viewWidth - 120, viewHeight - 42, 104, 32);

    ::ShowScrollBar(m_viewport, SB_HORZ, FALSE);
    // Reserve the page scrollbar before measuring cards. Dedicated lists own their scroll.
    if (m_page == 1 || m_page == 5) ::ShowScrollBar(m_viewport, SB_VERT, FALSE);
    else ::ShowScrollBar(m_viewport, SB_VERT, TRUE);
    RECT viewport{};
    ::GetClientRect(m_viewport, &viewport);
    const int width = (std::max)(252, logical(viewport.right));
    const int availableHeight = logical(viewport.bottom);
    const int left = 16, right = width - 16, content = right - left;
    int bottom = 0;

    if (m_page == 0) {
        const bool wide = content >= 580;
        const int column = wide ? (content - 12) / 2 : content;
        const int inner = column - 28;
        m_generalCards.resize(m_generalHeadings.size());
        int y = 12;
        for (size_t i = 0; i < m_generalHeadings.size(); ++i) {
            if (i == 2) y = m_captureFields.Layout(left, y, content, wide, move, m_generalCards);
            const bool plugin = i >= 4;
            const int x = left + (!plugin && wide && i % 2 ? column + 12 : 0);
            const int body = x + 14;
            const int span = plugin ? content - 28 : inner;
            const int field = (std::min)(span * 3 / 5, 168);
            const int value = body + span - field;
            move(m_generalHeadings[i], body, y + 9, span, 24);
            int line = y + 40;
            auto toggle = [&](HWND item) { move(item, body, line, span, 36); line += 38; };
            if (i == 0) toggle(m_detect);
            if (i == 1) { toggle(m_hideMonitor); toggle(m_returnSource); }
            if (i == 2) { toggle(m_runAtStartup); toggle(m_notifications); }
            if (i == 3) {
                for (auto item : {m_theme, m_language}) {
                    move(m_generalDecor[item == m_theme ? 2 : 3], body, line, value - body - 6, 28);
                    move(item, value, line, field, 160);
                    line += 40;
                }
            }
            for (auto key : m_quickKeys) if (key.card == i) {
                const bool stacked = plugin && span < 380;
                move(key.label, body, line, stacked ? span : value - body - 6, 30);
                if (stacked) line += 30;
                move(key.button, value, line, field, 30);
                line += 38;
            }
            if (i == 0) {
                const int choice = (std::min)(span / 2, 134);
                move(GetDlgItem(m_pageContent, 315), body, line, span - choice - 6, 28);
                move(GetDlgItem(m_pageContent, 316), body + span - choice, line, choice, 130);
            }
            const int end = plugin ? line + 6 : y + (i == 0 || (wide && i == 1) ? 200 : i == 3 && !wide ? 126 : 162);
            m_generalCards[i] = {x, y, x + span + 28, end};
            if (!wide || plugin || i % 2) y = end + 12;
        }
        bottom = y;
    } else if (m_page == 1) {
        const bool narrow = content < (DesktopUiChinese() ? 450 : 596);
        const int search = narrow ? content : (std::min)(content / 2, 360);
        const int caption = DesktopUiChinese() ? 40 : 58;
        move(m_hotkeyDecor[1], left, 12, caption, 30);
        move(m_search, left + caption + 10, 18, search - caption - 20, 20);
        move(m_hotkeyDecor.back(), narrow ? left : left + search + 12, narrow ? 46 : 12,
             narrow ? content : content - search - 12, 30);
        const int listStart = narrow ? 80 : 56;
        bottom = (std::max)(listStart + 64, availableHeight - 16);
        move(m_inputPage->Hwnd(), left, listStart, content, bottom - listStart);
    } else if (m_page == 2) {
        const bool wide = content >= 570;
        const int listWidth = wide ? content / 3 : content;
        const int detailsX = wide ? left + listWidth + 12 : left;
        const int detailsY = wide ? 44 : 178;
        const int detailsHeight = wide ? (std::max)(160, availableHeight - 174) : 192;
        move(m_pluginHeadings[0], left, 14, listWidth, 26);
        move(m_pluginList, left, 44, listWidth, wide ? detailsHeight : 96);
        move(m_pluginHeadings[1], detailsX, detailsY - 30, right - detailsX, 26);
        move(m_pluginDetails, detailsX, detailsY, right - detailsX, detailsHeight);
        const HWND actions[] = {m_pluginSettings, m_pluginToggle, m_pluginUninstall, m_pluginCheckUpdates};
        const HWND management[] = {m_pluginInstall, m_officialPlugins, m_thirdPartyPolicy};
        const int columns = wide ? 4 : 2;
        const int actionWidth = (content - 8 * (columns - 1)) / columns;
        int y = detailsY + detailsHeight + 12;
        for (int i = 0; i < 4; ++i)
            move(actions[i], left + (i % columns) * (actionWidth + 8),
                 y + (i / columns) * 40, actionWidth, 32);
        y += 4 / columns * 40 + 8;
        const int manageColumns = wide ? 3 : 1;
        const int manageWidth = (content - 8 * (manageColumns - 1)) / manageColumns;
        for (int i = 0; i < 3; ++i)
            move(management[i], left + (i % manageColumns) * (manageWidth + 8),
                 y + (i / manageColumns) * 40, manageWidth, 32);
        bottom = y + (2 / manageColumns) * 40 + 32;
    } else if (m_page == 3) {
        move(m_aboutText, left, 16, content, 170);
        bottom = 186;
    } else if (m_page == 4) {
        const bool compact = content < 560;
        const int fieldX = left + (compact ? content / 2 : 240);
        for (const auto &[control, role, y] : m_effectPlacements) {
            switch (role) {
            case EffectRole::Choice: move(control, fieldX, y, right - fieldX, 140); break;
            case EffectRole::Slider: move(control, fieldX, y, right - fieldX - 40, 30); break;
            case EffectRole::Value: move(control, right - 32, y, 32, 26); break;
            case EffectRole::Help: move(control, left, y, content, compact ? 100 : 62); break;
            case EffectRole::Toggle: move(control, left, y, fieldX - left - 8, 28); break;
            case EffectRole::Label: move(control, left, y, fieldX - left - 8, 34); break;
            }
        }
        bottom = compact ? 464 : 426;
    } else {
        bottom = (std::max)(240, availableHeight - 16);
        move(m_interactionPage->Hwnd(), left, 12, content, bottom - 12);
    }
    m_contentWidth = width;
    m_contentHeight = bottom + 16;
    PositionPage(true);
}

void SettingsWindow::SelectPage(int page) {
    if (page < 0 || page >= TabCtrl_GetItemCount(m_tab)) return;
    if (m_page != page) m_scrollX = m_scrollY = m_wheelRemainder = 0;
    if (page == 5 && !m_interactionPage) {
        m_interactionPage = std::make_unique<InteractionPage>(m_pageContent);
        m_interactionPage->Load(m_appliedDraft.interaction);
        ApplyUiFont();
    }
    if (page == 4 && m_visualControls.empty()) {
        CreateEffects();
        ApplyUiFont();
    }
    m_page = page;
    TabCtrl_SetCurSel(m_tab, page);
    const bool general = page == 0, hotkeys = page == 1, plugins = page == 2, about = page == 3;
    ShowControl(m_runAtStartup, general); ShowControl(m_notifications, general); ShowControl(m_theme, general); ShowControl(m_language, general);
    ShowControl(m_hideMonitor, general);
    m_captureFields.Show(general);
    if(m_inputPage)ShowControl(m_inputPage->Hwnd(),hotkeys);

    if(m_interactionPage)ShowControl(m_interactionPage->Hwnd(),page==5);
    ShowControl(m_pluginList, plugins); ShowControl(m_pluginToggle, plugins); ShowControl(m_pluginUninstall, plugins); ShowControl(m_pluginInstall, plugins); ShowControl(m_pluginCheckUpdates, plugins);
    if (plugins) RefreshPluginList();
    RefreshDirtyState();
    for (auto control : m_visualControls) ShowControl(control, page == 4);
    ShowControl(m_pluginDetails, plugins); ShowControl(m_officialPlugins, plugins); ShowControl(m_thirdPartyPolicy, plugins);
    ShowControl(m_pluginSettings, plugins);
    for (HWND hwnd : m_generalDecor) ShowControl(hwnd, general);
    for (HWND hwnd : m_generalHeadings) ShowControl(hwnd, general);
    for (HWND hwnd : m_pluginHeadings) ShowControl(hwnd, plugins);
    for (HWND hwnd : m_hotkeyDecor) ShowControl(hwnd, hotkeys);
    ShowControl(m_aboutText, about);
    LayoutControls();
    ::InvalidateRect(m_tab, nullptr, TRUE);
    ::InvalidateRect(m_hwnd, nullptr, TRUE);
}

void SettingsWindow::SyncCaptureControls() {
    SendMessageW(m_detect, BM_SETCHECK, m_captureDraft.detectElements, 0);
    SendMessageW(m_returnSource, BM_SETCHECK, m_captureDraft.pipReturnOnDoubleClick, 0);
}

void SettingsWindow::RefreshFromServices() {
    if (!m_services.getSettings) return; const UserSettings settings = m_services.getSettings();
    ::SendMessageW(m_runAtStartup, BM_SETCHECK, settings.runAtStartup ? BST_CHECKED : BST_UNCHECKED, 0);
    ::SendMessageW(m_notifications, BM_SETCHECK, settings.notifications ? BST_CHECKED : BST_UNCHECKED, 0);
    ::SendMessageW(m_hideMonitor, BM_SETCHECK, settings.hideMonitorOnSourceFocus ? BST_CHECKED : BST_UNCHECKED, 0);
    if(m_inputPage)m_inputPage->Load(settings);
    if(m_interactionPage)m_interactionPage->Load(settings.interaction);
    const int selection = settings.theme == L"light" ? 1 : settings.theme == L"dark" ? 2 : 0; ::SendMessageW(m_theme, CB_SETCURSEL, selection, 0);
    ::SendMessageW(m_language, CB_SETCURSEL, settings.language == L"zh-CN" ? 1 : settings.language == L"en" ? 2 : 0, 0);
    m_captureDraft = settings.capture;
    m_captureFields.Load(m_captureDraft);
    SyncCaptureControls();
    m_visualDraft = settings.visuals;
    if (!m_visualControls.empty()) RefreshVisualControls();
    m_appliedDraft = ReadSettingsDraft();
    m_hasDraft = true;
    RefreshDirtyState();
}

void SettingsWindow::RefreshPluginList() {
    const int oldSelection = static_cast<int>(::SendMessageW(m_pluginList, LB_GETCURSEL, 0, 0));
    const std::wstring selectedId = oldSelection >= 0 && oldSelection < static_cast<int>(m_plugins.size()) ? m_plugins[oldSelection].id : L"";
    ::SendMessageW(m_pluginList, LB_RESETCONTENT, 0, 0); m_plugins = m_services.getPlugins ? m_services.getPlugins() : std::vector<SettingsPluginItem>{};
    const auto dc = ::GetDC(m_pluginList);
    const auto font = dc && m_font ? ::SelectObject(dc, m_font) : nullptr;
    LONG extent = 0;
    for (const auto &plugin : m_plugins) {
        ::SendMessageW(m_pluginList, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(plugin.name.c_str()));
        SIZE text{};
        if (dc && ::GetTextExtentPoint32W(dc, plugin.name.c_str(), static_cast<int>(plugin.name.size()), &text))
            extent = (std::max)(extent, text.cx + 12);
    }
    if (font) ::SelectObject(dc, font);
    if (dc) ::ReleaseDC(m_pluginList, dc);
    ::SendMessageW(m_pluginList, LB_SETHORIZONTALEXTENT, extent, 0);
    int selection = m_plugins.empty() ? -1 : 0;
    for (size_t i = 0; i < m_plugins.size(); ++i) if (m_plugins[i].id == selectedId) selection = static_cast<int>(i);
    ::SendMessageW(m_pluginList, LB_SETCURSEL, selection, 0);
    RefreshPluginDetails();
}

void SettingsWindow::RefreshPluginDetails() {
    const int selected = static_cast<int>(::SendMessageW(m_pluginList, LB_GETCURSEL, 0, 0));
    const bool valid = selected >= 0 && selected < static_cast<int>(m_plugins.size());
    EnableWindow(m_pluginSettings, valid && !m_updateBusy && m_plugins[selected].enabled && m_plugins[selected].hasSettings);
    ::EnableWindow(m_pluginToggle, valid && !m_updateBusy); ::EnableWindow(m_pluginUninstall, valid && !m_updateBusy);
    const auto notice=m_updateNotice.empty()?L"":m_updateNotice+L"\r\n\r\n";
    if (!valid) { SetText(m_pluginDetails, notice+UiText(L"No plugin selected. Use Browse official plugins or install a local package.", L"尚未选择插件。可浏览官方插件或安装本地插件包。")); return; }
    const auto& plugin = m_plugins[selected];
    const wchar_t* source = plugin.source == PluginSource::Official ? UiText(L"Official source (identity not verified)", L"官方来源（身份未经验证）") :
        plugin.source == PluginSource::ThirdParty ? UiText(L"Third-party", L"第三方") : plugin.source == PluginSource::Legacy ? UiText(L"Legacy", L"旧版安装") : UiText(L"Local / unverified", L"本地安装／未经验证");
    SetText(m_pluginDetails, notice + plugin.name + L"  v" + plugin.version + L"\r\n" + plugin.description +
        L"\r\n\r\n" + UiText(L"Plugin ID  ", L"插件 ID  ") + plugin.id +
        L"\r\n" + UiText(L"Author  ", L"作者  ") + plugin.author +
        L"\r\n" + UiText(L"Source  ", L"来源  ") + source +
        L"\r\n" + UiText(L"State  ", L"状态  ") + plugin.status +
        L"\r\n" + UiText(L"Load policy  ", L"加载方式  ") + plugin.loadPolicy +
        L"\r\n" + UiText(L"Compatible Nscry versions  ", L"兼容的 Nscry 版本  ") +
        (plugin.minVersion.empty() ? UiText(L"unspecified", L"未指定") : plugin.minVersion) +
        L" — " + (plugin.maxVersion.empty() ? UiText(L"no maximum", L"无上限") : plugin.maxVersion) +
        L"\r\n\r\n" + UiText(L"Homepage  ", L"主页  ") + plugin.homepage +
        L"\r\n" + UiText(L"Repository  ", L"代码仓库  ") + plugin.repository +
        L"\r\n" + UiText(L"Update feed  ", L"更新源  ") +
        (plugin.updateUrl.empty() ? UiText(L"not configured", L"未设置") : plugin.updateUrl));
}

void SettingsWindow::OpenOfficialPluginsPage() {
    const std::wstring url = m_services.getOfficialPluginsPageUrl ? m_services.getOfficialPluginsPageUrl() : L"";
    if (url.empty()) {
        ::MessageBoxW(m_hwnd, L"The official plugin website is not online/configured yet.\n\nNo network request was made.",
            UiText(L"Official plugins", L"官方插件"), MB_OK | MB_ICONINFORMATION); return;
    }
    if (!IsPluginHttpsUrl(url)) {
        ::MessageBoxW(m_hwnd, UiText(L"The official plugin page must be a valid HTTPS URL.", L"官方插件页面需要有效的 HTTPS 地址。"), UiText(L"Official plugins", L"官方插件"), MB_OK | MB_ICONERROR); return;
    }
    if (reinterpret_cast<INT_PTR>(::ShellExecuteW(m_hwnd, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) <= 32)
        ::MessageBoxW(m_hwnd, UiText(L"Could not open the plugin website in your browser.", L"无法在浏览器中打开插件网站。"), UiText(L"Official plugins", L"官方插件"), MB_OK | MB_ICONERROR);
}
void SettingsWindow::ShowThirdPartyPolicy() {
    ::MessageBoxW(m_hwnd, kThirdPartyPolicy, UiText(L"Third-party plugin policy", L"第三方插件政策"), MB_OK | MB_ICONINFORMATION);
}

UserSettings SettingsWindow::ReadSettingsDraft(bool commit) const {
    UserSettings settings = m_services.getSettings();
    settings.runAtStartup = ::SendMessageW(m_runAtStartup, BM_GETCHECK, 0, 0) == BST_CHECKED;
    settings.notifications = ::SendMessageW(m_notifications, BM_GETCHECK, 0, 0) == BST_CHECKED;
    settings.hideMonitorOnSourceFocus = ::SendMessageW(m_hideMonitor, BM_GETCHECK, 0, 0) == BST_CHECKED;
    settings.capture = m_captureDraft;
    m_captureFields.Read(settings.capture);
    settings.visuals = m_visualDraft;
    if (m_inputPage) {
        if (commit) m_inputPage->Store(settings);
        else m_inputPage->Draft(settings);
    }
    if(m_interactionPage)settings.interaction=m_interactionPage->Value();
    const int theme = static_cast<int>(::SendMessageW(m_theme, CB_GETCURSEL, 0, 0)); settings.theme = theme == 1 ? L"light" : theme == 2 ? L"dark" : L"system";
    const auto language = ::SendMessageW(m_language, CB_GETCURSEL, 0, 0);
    settings.language = language == 1 ? L"zh-CN" : language == 2 ? L"en" : L"system";
    return settings;
}

void SettingsWindow::RefreshDirtyState() {
    if (!m_apply) return;
    const bool changed = m_hasDraft && ReadSettingsDraft() != m_appliedDraft;
    const bool editablePage = m_page == 0 || m_page == 1 || m_page == 4 || m_page == 5;
    const bool resize = bool(GetWindowLongPtrW(m_footer, GWL_STYLE) & WS_VISIBLE) != (editablePage || changed);
    ShowControl(m_footer, editablePage || changed);
    ShowControl(m_dirty, changed);
    ShowControl(m_apply, editablePage || changed);
    SetText(m_dirty, UiText(L"Unsaved changes", L"有未应用的更改"));
    if (resize && m_hasDraft) LayoutControls();
    ::EnableWindow(m_apply, changed);
}

bool SettingsWindow::ApplySettings() {
    if (!m_services.getSettings || !m_services.applySettings) return false;
    const auto settings = ReadSettingsDraft(true);
    const auto before = m_services.getSettings();
    std::wstring error;
    if (!m_services.applySettings(settings, error)) {
        ::MessageBoxW(m_hwnd, error.c_str(), UiText(L"Nscry Settings", L"Nscry 设置"), MB_ICONERROR);
        return false;
    }
    if (before.language != settings.language) {
        const int page = m_page;
        m_hasDraft = false;
        m_effectPlacements.clear();
        m_inputPage.reset(); m_quickKeys.clear(); m_interactionPage.reset();
        std::fill(std::begin(m_visualSliders), std::end(m_visualSliders), nullptr);
        while (HWND child = ::GetWindow(m_hwnd, GW_CHILD)) ::DestroyWindow(child);
        m_tab = m_apply = m_viewport = m_pageContent = nullptr;
        m_generalDecor.clear(); m_hotkeyDecor.clear(); m_visualControls.clear();
        m_generalHeadings.clear(); m_pluginHeadings.clear();
        m_scrollX = m_scrollY = 0;
        ::SetWindowTextW(m_hwnd, UiText(L"Nscry Settings", L"Nscry 设置"));
        CreateControls();
        SelectPage(page);
        ::SetFocus(m_apply);
    }
    RefreshFromServices();
    m_palette = GetDesktopPalette();
    ApplyUiFont();
    ::RedrawWindow(m_hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN);
    if (!error.empty())
        ::MessageBoxW(m_hwnd, error.c_str(), UiText(L"Nscry Settings", L"Nscry 设置"), MB_ICONWARNING);
    return true;
}

void SettingsWindow::RefreshVisualControls() {
    ::SendMessageW(m_shadowEnabled, BM_SETCHECK, m_visualDraft.shadowEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    ::SendMessageW(m_cornersEnabled, BM_SETCHECK, m_visualDraft.cornersEnabled ? BST_CHECKED : BST_UNCHECKED, 0);
    ::SendMessageW(m_shadowPreset, CB_SETCURSEL, static_cast<int>(m_visualDraft.shadowPreset), 0);
    ::SendMessageW(m_cornerPreset, CB_SETCURSEL, static_cast<int>(m_visualDraft.cornerPreset), 0);
    ::SendMessageW(m_cornerMode, CB_SETCURSEL, static_cast<int>(m_visualDraft.cornerMode), 0);
    const int values[] = {m_visualDraft.shadowOpacity, m_visualDraft.shadowBlur, m_visualDraft.shadowRange,
                         m_visualDraft.shadowOffset, m_visualDraft.cornerRadius, m_visualDraft.cornerPercent};
    for (int i = 0; i < 6; ++i) {
        ::SendMessageW(m_visualSliders[i], TBM_SETPOS, TRUE, values[i]);
        ::SetWindowTextW(m_visualValues[i], std::to_wstring(values[i]).c_str());
        ::EnableWindow(m_visualSliders[i], i < 4 ? m_visualDraft.shadowEnabled :
            m_visualDraft.cornersEnabled && (i == 4 ? m_visualDraft.cornerMode == CornerMode::Fixed : m_visualDraft.cornerMode == CornerMode::Percent));
    }
    ::EnableWindow(m_shadowPreset, m_visualDraft.shadowEnabled);
    ::EnableWindow(m_cornerPreset, m_visualDraft.cornersEnabled);
    ::EnableWindow(m_cornerMode, m_visualDraft.cornersEnabled);
}
void SettingsWindow::OnVisualControl(int id) {
    if (id == 140) m_visualDraft.shadowEnabled = ::SendMessageW(m_shadowEnabled, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (id == 142) m_visualDraft.cornersEnabled = ::SendMessageW(m_cornersEnabled, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (id == 141) SetShadowPreset(m_visualDraft, static_cast<VisualPreset>(::SendMessageW(m_shadowPreset, CB_GETCURSEL, 0, 0)));
    if (id == 143) SetCornerPreset(m_visualDraft, static_cast<VisualPreset>(::SendMessageW(m_cornerPreset, CB_GETCURSEL, 0, 0)));
    if (id == 144) {
        m_visualDraft.cornerMode = static_cast<CornerMode>(::SendMessageW(m_cornerMode, CB_GETCURSEL, 0, 0));
        m_visualDraft.cornerPreset = m_visualDraft.cornerMode == CornerMode::System ? VisualPreset::Win11 : VisualPreset::Custom;
    }
    if (id >= 149 && id <= 154) {
        const int i = id - 149;
        int* values[] = {&m_visualDraft.shadowOpacity, &m_visualDraft.shadowBlur, &m_visualDraft.shadowRange,
                        &m_visualDraft.shadowOffset, &m_visualDraft.cornerRadius, &m_visualDraft.cornerPercent};
        *values[i] = static_cast<int>(::SendMessageW(m_visualSliders[i], TBM_GETPOS, 0, 0));
        if (i < 4) m_visualDraft.shadowPreset = VisualPreset::Custom;
        else m_visualDraft.cornerPreset = VisualPreset::Custom;
    }
    RefreshVisualControls();
    RefreshDirtyState();
}

void SettingsWindow::ToggleSelectedPlugin() {
    const int i = static_cast<int>(::SendMessageW(m_pluginList, LB_GETCURSEL, 0, 0));
    if (i < 0 || i >= static_cast<int>(m_plugins.size()) || !m_services.setPluginEnabled) return;
    if (!m_services.setPluginEnabled(m_plugins[i].id, !m_plugins[i].enabled))
        ::MessageBoxW(m_hwnd, UiText(L"Could not save plugin enablement. The previous state is retained.", L"无法保存插件启用状态，已保留原设置。"), UiText(L"Nscry Settings", L"Nscry 设置"), MB_OK | MB_ICONERROR);
    RefreshPluginList();
}
void SettingsWindow::UninstallSelectedPlugin() { const int i = static_cast<int>(::SendMessageW(m_pluginList, LB_GETCURSEL, 0, 0)); if (i < 0 || i >= static_cast<int>(m_plugins.size()) || !m_services.uninstallPlugin) return; if (::MessageBoxW(m_hwnd, UiText(L"Remove this plugin when Nscry restarts?", L"在 Nscry 重启时卸载此插件？"), UiText(L"Nscry Settings", L"Nscry 设置"), MB_YESNO | MB_ICONWARNING) == IDYES) { std::wstring error; if (!m_services.uninstallPlugin(m_plugins[i].id, error)) ::MessageBoxW(m_hwnd, error.c_str(), UiText(L"Nscry Settings", L"Nscry 设置"), MB_ICONERROR); RefreshPluginList(); } }

void SettingsWindow::BrowseAndInstallPlugin() {
    std::vector<wchar_t> path(32768);
    OPENFILENAMEW dialog{}; dialog.lStructSize = sizeof(dialog); dialog.hwndOwner = m_hwnd;
    dialog.lpstrFilter = L"Nscry plugin packages (*.nskryplugin)\0*.nskryplugin\0All files (*.*)\0*.*\0";
    dialog.lpstrFile = path.data(); dialog.nMaxFile = static_cast<DWORD>(path.size());
    dialog.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;
    if (::GetOpenFileNameW(&dialog)) InstallThirdPartyPackage(path.data());
}

void SettingsWindow::InstallThirdPartyPackage(const std::wstring& packagePath) {
    if(m_updateBusy)return;
    constexpr std::wstring_view extension = L".nskryplugin";
    if (packagePath.size() < extension.size() ||
        _wcsicmp(packagePath.c_str() + packagePath.size() - extension.size(), extension.data()) != 0) {
        ::MessageBoxW(m_hwnd, UiText(L"Choose a .nskryplugin package.", L"请选择 .nskryplugin 插件包。"), UiText(L"Nscry Settings", L"Nscry 设置"), MB_ICONERROR);
        return;
    }
    if (!m_services.inspectPluginPackage || !m_services.installThirdPartyPlugin) return;
    PluginManifest manifest;
    std::wstring error;
    if (!m_services.inspectPluginPackage(packagePath, manifest, error)) {
        ::MessageBoxW(m_hwnd, error.c_str(), UiText(L"Plugin package rejected", L"插件包未通过验证"), MB_ICONERROR);
        return;
    }
    const std::wstring source = !manifest.homepage.empty() ? manifest.homepage :
        (!manifest.repository.empty() ? manifest.repository : L"Local package selected by you");
    const std::wstring warning = L"Third-party native plugin\n\nAuthor: " + manifest.author +
        L"\nSource: " + source + L"\nVersion: " + manifest.version +
        L"\nDescription: " + manifest.description +
        L"\nLoad policy: " + (manifest.loadPolicy == PluginLoadPolicy::Startup ?
            L"STARTUP - can run whenever Nscry starts" : L"On demand") +
        L"\n\n" + kThirdPartyPolicy + L"\n\nInstall '" + manifest.name + L"'?";
    if (::MessageBoxW(m_hwnd, warning.c_str(), UiText(L"Install third-party plugin?", L"安装这个第三方插件？"), MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) return;
    const PluginPackageResult result = m_services.installThirdPartyPlugin(packagePath);
    if (!result.success) {
        ::MessageBoxW(m_hwnd, result.message.c_str(), UiText(L"Plugin installation failed", L"插件安装失败"), MB_ICONERROR);
        return;
    }
    RefreshPluginList();
    OfferPluginRestart(result.restartRequired);
}

bool SettingsWindow::RequestClose() {
    if (m_closed) return true;
    if (!ConfirmSettingsClose()) return false;
    Close();
    return true;
}

bool SettingsWindow::ConfirmSettingsClose() {
    if (!m_services.getSettings || ReadSettingsDraft() == m_appliedDraft) return true;
    const int choice = ::MessageBoxW(m_hwnd,
        UiText(L"Apply your changes before closing Settings?", L"关闭设置前要应用更改吗？"),
        UiText(L"Nscry Settings", L"Nscry 设置"), MB_YESNOCANCEL | MB_ICONQUESTION | MB_DEFBUTTON3);
    return choice == IDNO || (choice == IDYES && ApplySettings());
}

namespace {
INT_PTR CALLBACK PluginRestartDialog(HWND dialog, UINT message, WPARAM wp, LPARAM param) {
    if (message == WM_INITDIALOG) {
        const bool staged = param != 0;
        ::SetWindowTextW(dialog, UiText(L"Restart Nscry", L"重启 Nscry"));
        ::SetDlgItemTextW(dialog, IDC_PLUGIN_RESTART_MESSAGE, staged
            ? UiText(L"The plugin update is ready. Restart Nscry to apply it.", L"插件更新已准备就绪。重启 Nscry 后将应用新版本。")
            : UiText(L"The plugin is installed. Restart Nscry to load its startup features and shortcuts.", L"插件已安装。重启 Nscry 可加载插件的启动功能和快捷键。"));
        ::SetDlgItemTextW(dialog, IDYES, UiText(L"Restart now", L"立即重启 App"));
        ::SetDlgItemTextW(dialog, IDCANCEL, UiText(L"Restart later", L"暂不重启"));
        return TRUE;
    }
    if (message == WM_CLOSE || (message == WM_COMMAND && (LOWORD(wp) == IDYES || LOWORD(wp) == IDCANCEL))) {
        ::EndDialog(dialog, message == WM_CLOSE ? IDCANCEL : LOWORD(wp));
        return TRUE;
    }
    return FALSE;
}
} // namespace

void SettingsWindow::OfferPluginRestart(bool stagedUpdate) {
    if (!m_services.restartApp) return;
    const auto choice = ::DialogBoxParamW(::GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDD_PLUGIN_RESTART),
                                          m_hwnd, PluginRestartDialog, stagedUpdate);
    if (choice != IDYES || !ConfirmSettingsClose()) return;
    const auto error = m_services.restartApp();
    if (error != ERROR_SUCCESS) {
        const auto message = UiText(L"Could not restart Nscry. Windows error: ", L"无法重启 Nscry。Windows 错误代码：") +
            std::to_wstring(error);
        ::MessageBoxW(m_hwnd, message.c_str(), L"Nscry", MB_OK | MB_ICONERROR);
    }
}
void SettingsWindow::Close() { if (m_closed) return; m_closed = true;m_updateLifetime.reset();CancelPluginUpdate(); if (m_hwnd) ::DestroyWindow(m_hwnd); if (m_onClosed) m_onClosed(); }

} // namespace nskry
