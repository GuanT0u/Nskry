#pragma once
#include "ui/annotation_toolbar_items.h"
#include "ui/rounded_panel.h"

namespace nskry {
inline void PaintAnnotationToolbar(HDC dc, const std::vector<AnnotationToolbarItem>& items, HFONT font,
                                    UINT dpi, const DesktopPalette& palette) {
    const int radius = ::MulDiv(desktop_style::ToolbarRadius, dpi, 96);
    const int inset = ::MulDiv(desktop_style::ToolbarInset, dpi, 96);
    {
        Gdiplus::Graphics surface(dc);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        for (size_t first = 0; first < items.size();) {
            if (items[first].IsSeparator()) { ++first; continue; }
            RECT bar = items[first].rect;
            size_t last = first + 1;
            while (last < items.size() && !items[last].IsSeparator() && items[last].rect.top == bar.top) {
                bar.right = items[last].rect.right;
                ++last;
            }
            PaintRoundedPanel(surface, bar, radius, palette.panel, palette.border);
            first = last;
        }
        for (const auto& item : items) {
            const bool primary = item.action == AnnotationAction::Done;
            if (!item.IsSeparator() && (primary || item.selected || item.hovered)) {
                RECT face = item.rect;
                ::InflateRect(&face, -inset, -inset);
                PaintRoundedPanel(surface, face, radius - inset, primary ? palette.accent : palette.hover,
                                  primary || item.selected ? palette.accent : palette.hover);
            }
        }
    }
    const int state = ::SaveDC(dc);
    if (!state) return;
    ::SetBkMode(dc, TRANSPARENT);
    if (font) ::SelectObject(dc, font);
    for (const auto& item : items) {
        if (item.IsSeparator()) continue;
        const auto foreground = item.action == AnnotationAction::Done ? palette.onAccent : palette.text;
        if (item.action == AnnotationAction::Color) {
            const int x = (item.rect.left + item.rect.right) / 2;
            const int y = (item.rect.top + item.rect.bottom) / 2;
            const int r = ::MulDiv(6, dpi, 96);
            ::SelectObject(dc, ::GetStockObject(DC_BRUSH));
            ::SelectObject(dc, ::GetStockObject(DC_PEN));
            ::SetDCBrushColor(dc, item.color);
            ::SetDCPenColor(dc, item.selected ? palette.accent : palette.border);
            ::Ellipse(dc, x - r, y - r, x + r, y + r);
        } else if (item.Icon() != EditorIcon::None) {
            DrawCenteredEditorIcon(dc, item.rect, item.Icon(), dpi, foreground, item.action == AnnotationAction::ShapeMenu);
        } else if (item.action == AnnotationAction::MosaicStrength) {
            MosaicStrengthSlider::DrawLabel(dc, item.rect, dpi, foreground);
        } else if (item.label) {
            RECT bounds = item.rect;
            ::SetTextColor(dc, foreground);
            ::DrawTextW(dc, item.label, -1, &bounds, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX | DT_END_ELLIPSIS);
        }
    }
    ::RestoreDC(dc, state);
}
} // namespace nskry
