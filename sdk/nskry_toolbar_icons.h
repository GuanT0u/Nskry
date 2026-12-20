#pragma once
#include <initializer_list>
#include "nskry_desktop_style.h"
#include "nskry_rounded_panel.h"

namespace nskry {
// Both Core glyphs and plug-in paths use the same optical box and weight.
template<class Draw>
void PaintToolbarGlyph(HDC dc, int x, int y, int size, COLORREF color, Draw draw) {
    using namespace Gdiplus;
    Graphics graphics(dc);
    graphics.SetSmoothingMode(SmoothingModeAntiAlias);
    graphics.TranslateTransform(static_cast<REAL>(x), static_cast<REAL>(y));
    const auto scale = static_cast<REAL>(size) / desktop_style::GlyphSize;
    graphics.ScaleTransform(scale, scale);
    const Color ink(255, GetRValue(color), GetGValue(color), GetBValue(color));
    Pen stroke(ink, desktop_style::GlyphStroke);
    stroke.SetStartCap(LineCapRound);
    stroke.SetEndCap(LineCapRound);
    stroke.SetLineJoin(LineJoinRound);
    draw(graphics, stroke, ink);
}
enum class EditorIcon { None, Rectangle, Ellipse, Arrow, Pen, Mosaic, Text, Undo, Redo, Shapes, Line, Check, Close, Save, Edit, Pin, PictureInPicture, More, Minimize, Copy, Crop, CutRows, CutColumns, ZoomIn, ZoomOut, AutoDown, AutoLeft, AutoRight, Pause, Shadow, ShadowAll, ClearShadows, Number };

// Draw the same 16-unit vector geometry at the device size of each toolbar.
inline void DrawEditorIcon(HDC dc, EditorIcon icon, int x, int y, int size, COLORREF color) {
    using namespace Gdiplus;
    PaintToolbarGlyph(dc, x, y, size, color, [&](Graphics& graphics, Pen& stroke, const Color& ink) {
        const auto lines = [&](std::initializer_list<PointF> points) {
            graphics.DrawLines(&stroke, points.begin(), static_cast<INT>(points.size()));
        };

        switch (icon) {
        case EditorIcon::Shadow:
        case EditorIcon::ShadowAll:
        case EditorIcon::ClearShadows: {
            const SolidBrush shade(Color(135, ink.GetR(), ink.GetG(), ink.GetB()));
            graphics.FillRectangle(&shade, 5, 10, 9, 4);
            graphics.FillRectangle(&shade, 10, 5, 4, 5);
            graphics.DrawRectangle(&stroke, 2.f, 2.f, 8.f, 8.f);
            if (icon != EditorIcon::Shadow) lines({{4, 6}, {8, 6}});
            if (icon == EditorIcon::ShadowAll) lines({{6, 4}, {6, 8}});
            break;
        }
        case EditorIcon::Crop:
            lines({{4, 1}, {4, 12}, {15, 12}});
            lines({{1, 4}, {12, 4}, {12, 15}});
            break;
        case EditorIcon::CutRows:
        case EditorIcon::CutColumns:
            for (float i : {4.f, 8.f, 12.f}) {
                if (icon == EditorIcon::CutRows) lines({{2, i}, {14, i}});
                else lines({{i, 2}, {i, 14}});
            }
            break;
        case EditorIcon::ZoomIn:
        case EditorIcon::ZoomOut:
            lines({{3, 8}, {13, 8}});
            if (icon == EditorIcon::ZoomIn) lines({{8, 3}, {8, 13}});
            break;
        case EditorIcon::Pause:
            lines({{5, 3}, {5, 13}});
            lines({{11, 3}, {11, 13}});
            break;
        case EditorIcon::AutoDown:
            lines({{3, 3}, {8, 8}, {13, 3}});
            lines({{3, 8}, {8, 13}, {13, 8}});
            break;
        case EditorIcon::AutoLeft:
        case EditorIcon::AutoRight: {
            const float d = icon == EditorIcon::AutoLeft ? -5.f : 5.f;
            lines({{8-d, 3}, {8, 8}, {8-d, 13}});
            lines({{8, 3}, {8+d, 8}, {8, 13}});
            break;
        }
        case EditorIcon::Rectangle:
            graphics.DrawRectangle(&stroke, 2.5f, 3.5f, 11.0f, 9.0f);
            break;
        case EditorIcon::Ellipse:
            graphics.DrawEllipse(&stroke, 2.25f, 3.75f, 11.5f, 8.5f);
            break;
        case EditorIcon::Arrow:
            lines({{3, 13}, {13, 3}});
            lines({{7.5f, 3}, {13, 3}, {13, 8.5f}});
            break;
        case EditorIcon::Pen:
            lines({{2.5f, 13.5f}, {3.5f, 9.5f}, {10.5f, 2.5f}, {13.5f, 5.5f},
                   {6.5f, 12.5f}, {2.5f, 13.5f}});
            lines({{8.75f, 4.25f}, {11.75f, 7.25f}});
            break;
        case EditorIcon::Mosaic: {
            const SolidBrush fill(ink);
            graphics.FillRectangle(&fill, 2, 2, 5, 5);
            graphics.DrawRectangle(&stroke, 9.75f, 2.75f, 3.5f, 3.5f);
            graphics.DrawRectangle(&stroke, 2.75f, 9.75f, 3.5f, 3.5f);
            graphics.FillRectangle(&fill, 9, 9, 5, 5);
            break;
        }
        case EditorIcon::Number:
            graphics.DrawEllipse(&stroke, 1.5f, 1.5f, 13.f, 13.f);
            lines({{6.25f, 6.25f}, {8.5f, 4.75f}, {8.5f, 11.25f}});
            lines({{6.5f, 11.25f}, {10.5f, 11.25f}});
            break;
        case EditorIcon::Text:
            lines({{3, 5}, {3, 3}, {13, 3}, {13, 5}});
            lines({{8, 3}, {8, 13}});
            lines({{5.5f, 13}, {10.5f, 13}});
            break;
        case EditorIcon::Undo:
        case EditorIcon::Redo:
            if (icon == EditorIcon::Redo) {
                graphics.TranslateTransform(16, 0);
                graphics.ScaleTransform(-1, 1);
            }
            lines({{6, 3}, {2.5f, 6.5f}, {6, 10}});
            graphics.DrawBezier(&stroke, PointF(2.5f, 6.5f), PointF(8, 6.5f), PointF(13, 5.5f), PointF(13, 12.5f));
            break;
        case EditorIcon::Shapes:
            lines({{5, 10}, {2, 10}, {2, 2}, {10, 2}, {10, 5}});
            graphics.DrawEllipse(&stroke, 7.5f, 7.5f, 6.5f, 6.5f);
            break;
        case EditorIcon::Line:
            lines({{3, 13}, {13, 3}});
            break;
        case EditorIcon::Check:
            lines({{2.5f, 8}, {6.25f, 11.5f}, {13.5f, 4.25f}});
            break;
        case EditorIcon::Close:
            lines({{3.5f, 3.5f}, {12.5f, 12.5f}});
            lines({{12.5f, 3.5f}, {3.5f, 12.5f}});
            break;
        case EditorIcon::Save:
            lines({{2.5f, 2.5f}, {11, 2.5f}, {13.5f, 5}, {13.5f, 13.5f}, {2.5f, 13.5f}, {2.5f, 2.5f}});
            lines({{5, 2.5f}, {5, 6}, {10, 6}, {10, 2.5f}});
            lines({{5, 13.5f}, {5, 9}, {11, 9}, {11, 13.5f}});
            break;
        case EditorIcon::Edit:
            lines({{6, 3}, {3, 3}, {3, 13}, {13, 13}, {13, 10}});
            lines({{7, 9}, {8, 6.5f}, {12.5f, 2}, {14.5f, 4}, {10, 8.5f}, {7, 9}});
            break;
        case EditorIcon::Pin:
            lines({{6.5f, 2.5f}, {9.5f, 2.5f}, {9.5f, 6.25f}, {11.5f, 8}, {11.5f, 9.5f},
                   {4.5f, 9.5f}, {4.5f, 8}, {6.5f, 6.25f}, {6.5f, 2.5f}});
            lines({{8, 9.5f}, {8, 14}});
            break;
        case EditorIcon::PictureInPicture:
            graphics.DrawRectangle(&stroke, 2.0f, 3.5f, 12.0f, 9.0f);
            graphics.DrawRectangle(&stroke, 7.8f, 7.5f, 4.1f, 2.8f);
            break;
        case EditorIcon::More: {
            const SolidBrush fill(ink);
            for (const float x : {3.0f, 8.0f, 13.0f})
                graphics.FillEllipse(&fill, x - 0.9f, 7.1f, 1.8f, 1.8f);
            break;
        }
        case EditorIcon::Minimize:
            lines({{3, 8}, {13, 8}});
            break;
        case EditorIcon::Copy:
            lines({{5, 11}, {2.5f, 11}, {2.5f, 2.5f}, {11, 2.5f}, {11, 5}});
            graphics.DrawRectangle(&stroke, 5.0f, 5.0f, 8.5f, 8.5f);
            break;
        case EditorIcon::None:
            break;
        }
    });
}

inline void DrawCenteredEditorIcon(HDC dc, const RECT& bounds, EditorIcon icon, UINT dpi,
                                   COLORREF color) {
    const int size = ::MulDiv(desktop_style::GlyphSize, dpi, 96);
    const int left = bounds.left + (bounds.right - bounds.left - size) / 2;
    const int top = bounds.top + (bounds.bottom - bounds.top - size) / 2;
    DrawEditorIcon(dc, icon, left, top, size, color);
}

inline void DrawToolbarButton(const DRAWITEMSTRUCT& item, EditorIcon icon,
                              const desktop_style::Palette& colors, bool active = false) {
    const UINT dpi = ::GetDpiForWindow(item.hwndItem);
    const bool disabled = (item.itemState & ODS_DISABLED) != 0;
    POINT pt{};
    ::GetCursorPos(&pt);
    ::ScreenToClient(item.hwndItem, &pt);
    const bool hover = !disabled && ::PtInRect(&item.rcItem, pt);
    const bool selected = !disabled && (active || (item.itemState & ODS_SELECTED));
    ::FillRect(item.hDC, &item.rcItem, desktop_style::detail::Brush(item.hDC, colors.window));
    if (selected || hover) {
        const auto fill = selected ? colors.accent : colors.hover;
        Gdiplus::Graphics surface(item.hDC);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(surface, item.rcItem, ::MulDiv(desktop_style::ControlRadius, dpi, 96), fill, fill);
    }
    DrawCenteredEditorIcon(item.hDC, item.rcItem, icon, dpi,
                           disabled ? colors.border : selected ? colors.onAccent : colors.text);
    if ((item.itemState & (ODS_FOCUS | ODS_NOFOCUSRECT)) == ODS_FOCUS) {
        RECT focus = item.rcItem;
        ::InflateRect(&focus, -3, -3);
        ::DrawFocusRect(item.hDC, &focus);
    }
}
} // namespace nskry
