#pragma once
#include "ui/editor_icons.h"
#include "ui/rounded_panel.h"
#include "ui/ui_preferences.h"
#include <optional>
#include <vector>

namespace nskry {

class ToolbarMenu {
public:
    struct Item {
        UINT command{};
        std::wstring label;
        bool selected{};
        std::optional<COLORREF> swatch;
    };

    explicit ToolbarMenu(UINT dpi) : m_dpi(dpi ? dpi : 96), m_palette(GetDesktopPalette()) {}
    void Add(UINT command, std::wstring label, bool selected = false, std::optional<COLORREF> swatch = {}) {
        m_items.push_back({command, std::move(label), selected, swatch});
    }
    void Separator() { m_items.push_back({}); }

    UINT Show(HWND owner, RECT anchor) {
        ::MapWindowPoints(owner, nullptr, reinterpret_cast<POINT*>(&anchor), 2);
        return ShowAtScreen(owner, anchor);
    }

    UINT ShowAtScreen(HWND owner, RECT anchor, UINT defaultCommand = 0) {
        const HMENU menu = ::CreatePopupMenu();
        if (!menu) return 0;
        const auto id = reinterpret_cast<UINT_PTR>(this);
        const bool custom = !DesktopHighContrast() &&
            ::SetWindowSubclass(owner, Relay, id, reinterpret_cast<DWORD_PTR>(this));
        if (custom) m_font = ::CreateFontW(-Dip(13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        MENUINFO info{sizeof(info)};
        info.fMask = MIM_BACKGROUND;
        if (custom) {
            m_brush = ::CreateSolidBrush(m_palette.panel);
            if (m_brush) {
                info.hbrBack = m_brush;
                ::SetMenuInfo(menu, &info);
            }
        }
        for (const auto& item : m_items) {
            if (!item.command) { ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr); continue; }
            auto nativeLabel = item.label;
            if (!custom)
                for (size_t pos = 0; (pos = nativeLabel.find(L'&', pos)) != std::wstring::npos; pos += 2)
                    nativeLabel.insert(pos, 1, L'&');
            ::AppendMenuW(menu, MF_STRING | (item.selected ? MF_CHECKED : 0), item.command, nativeLabel.c_str());
            if (custom) {
                MENUITEMINFOW style{sizeof(style)};
                style.fMask = MIIM_FTYPE | MIIM_DATA;
                style.fType = MFT_OWNERDRAW;
                style.dwItemData = reinterpret_cast<ULONG_PTR>(&item);
                ::SetMenuItemInfoW(menu, item.command, FALSE, &style);
            }
        }
        if (defaultCommand) ::SetMenuDefaultItem(menu, defaultCommand, FALSE);
        TPMPARAMS placement{sizeof(placement), anchor};
        const auto picked = ::TrackPopupMenuEx(menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_VERTICAL,
            anchor.left, anchor.bottom + Dip(4), owner, &placement);
        if (custom) ::RemoveWindowSubclass(owner, Relay, id);
        ::DestroyMenu(menu);
        if (m_brush) ::DeleteObject(m_brush);
        if (m_font) ::DeleteObject(m_font);
        return picked;
    }

private:
    int Dip(int size) const { return ::MulDiv(size, m_dpi, 96); }
    static LRESULT CALLBACK Relay(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        const auto& self = *reinterpret_cast<ToolbarMenu*>(data);
        const auto contains = [&](ULONG_PTR item) {
            return std::any_of(self.m_items.begin(), self.m_items.end(),
                [item](const Item& value) { return reinterpret_cast<ULONG_PTR>(&value) == item; });
        };
        if (message == WM_MEASUREITEM) {
            auto& measure = *reinterpret_cast<MEASUREITEMSTRUCT*>(lp);
            if (measure.CtlType == ODT_MENU && contains(measure.itemData)) {
                const auto& item = *reinterpret_cast<const Item*>(measure.itemData);
                const auto dc = ::GetDC(window);
                SIZE text{};
                if (dc) {
                    const auto old = self.m_font ? ::SelectObject(dc, self.m_font) : nullptr;
                    ::GetTextExtentPoint32W(dc, item.label.c_str(), static_cast<int>(item.label.size()), &text);
                    if (old) ::SelectObject(dc, old);
                    ::ReleaseDC(window, dc);
                }
                measure.itemWidth = (std::max)(self.Dip(128), int(text.cx) + self.Dip(52));
                if (item.label.find(L'\t') != std::wstring::npos) measure.itemWidth += self.Dip(30);
                measure.itemHeight = self.Dip(30);
                return TRUE;
            }
        }
        if (message == WM_DRAWITEM) {
            const auto& draw = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (draw.CtlType == ODT_MENU && contains(draw.itemData)) {
                self.Paint(draw, *reinterpret_cast<const Item*>(draw.itemData));
                return TRUE;
            }
        }
        if (message == WM_NCDESTROY) ::RemoveWindowSubclass(window, Relay, id);
        return ::DefSubclassProc(window, message, wp, lp);
    }

    void Paint(const DRAWITEMSTRUCT& draw, const Item& item) const {
        const auto dc = draw.hDC;
        const int saved = ::SaveDC(dc);
        if (!saved) return;
        ::FillRect(dc, &draw.rcItem, desktop_style::detail::Brush(dc, m_palette.panel));
        RECT face = draw.rcItem;
        ::InflateRect(&face, -Dip(3), -Dip(2));
        if (draw.itemState & ODS_SELECTED) {
            Gdiplus::Graphics surface(dc);
            surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            PaintRoundedPanel(surface, face, Dip(desktop_style::ControlRadius), m_palette.hover, m_palette.hover);
        }
        RECT glyph{face.left, face.top, face.left + Dip(26), face.bottom};
        if (item.selected) DrawCenteredEditorIcon(dc, glyph, EditorIcon::Check, m_dpi, m_palette.accent);
        RECT text = face;
        text.left = glyph.right;
        text.right -= Dip(item.swatch ? 27 : 7);
        if (m_font) ::SelectObject(dc, m_font);
        ::SetTextColor(dc, m_palette.text);
        ::SetBkMode(dc, TRANSPARENT);
        const auto split = item.label.find(L'\t');
        constexpr UINT format = DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX | DT_END_ELLIPSIS;
        if (split != std::wstring::npos) {
            const auto key = item.label.c_str() + split + 1;
            RECT size{};
            ::DrawTextW(dc, key, -1, &size, DT_CALCRECT | DT_SINGLELINE | DT_NOPREFIX);
            ::SetTextColor(dc, m_palette.secondary);
            ::DrawTextW(dc, key, -1, &text, format | DT_RIGHT);
            text.right -= size.right + Dip(16);
            ::SetTextColor(dc, m_palette.text);
        }
        ::DrawTextW(dc, item.label.c_str(), split == std::wstring::npos ? -1 : int(split), &text, format);
        if (item.swatch) {
            const int top = (face.top + face.bottom - Dip(14)) / 2;
            RECT sample{face.right - Dip(21), top, face.right - Dip(7), top + Dip(14)};
            ::FillRect(dc, &sample, desktop_style::detail::Brush(dc, *item.swatch));
            ::FrameRect(dc, &sample, desktop_style::detail::Brush(dc, m_palette.border));
        }
        ::RestoreDC(dc, saved);
    }

    UINT m_dpi{};
    DesktopPalette m_palette;
    HFONT m_font{};
    HBRUSH m_brush{};
    std::vector<Item> m_items;
};

} // namespace nskry
