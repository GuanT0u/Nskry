#pragma once
#include <initializer_list>
#include <memory>
#include "ui/annotation/annotation_shape.h"
#include "ui/toolbar_glyph.h"

namespace nskry {
enum class EditorIcon { None, Rectangle, Ellipse, Arrow, Pen, Mosaic, Text, Undo, Redo, Shapes, Line, Check, Close, Save, Edit, Pin, PictureInPicture, More, Minimize, Copy };

inline EditorIcon IconForTool(ToolType tool) {
    switch (tool) {
    case ToolType::Rect: return EditorIcon::Rectangle;
    case ToolType::Ellipse: return EditorIcon::Ellipse;
    case ToolType::Arrow: return EditorIcon::Arrow;
    case ToolType::Pen: return EditorIcon::Pen;
    case ToolType::Mosaic: return EditorIcon::Mosaic;
    case ToolType::Line: return EditorIcon::Line;
    case ToolType::Text: return EditorIcon::Text;
    default: return EditorIcon::None;
    }
}

// Draw the same 16-unit vector geometry at the device size of each toolbar.
inline void DrawEditorIcon(HDC dc, EditorIcon icon, int x, int y, int size, COLORREF color) {
    using namespace Gdiplus;
    PaintToolbarGlyph(dc, x, y, size, color, [&](Graphics& graphics, Pen& stroke, const Color& ink) {
        const auto lines = [&](std::initializer_list<PointF> points) {
            graphics.DrawLines(&stroke, points.begin(), static_cast<INT>(points.size()));
        };

        switch (icon) {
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
                                   COLORREF color, bool dropdown = false) {
    const int size = ::MulDiv(desktop_style::GlyphSize, dpi, 96);
    const int left = bounds.left + (bounds.right - bounds.left - size) / 2;
    const int top = bounds.top + (bounds.bottom - bounds.top - size) / 2;
    const int offset = dropdown ? ::MulDiv(4, dpi, 96) : 0;
    DrawEditorIcon(dc, icon, left - offset, top, size, color);
    if (dropdown) {
        Gdiplus::Graphics graphics(dc);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        const auto x = static_cast<Gdiplus::REAL>(left + size - offset);
        const auto y = static_cast<Gdiplus::REAL>(top + size / 2);
        const float step = size / 8.0f;
        Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)), size / 12.0f);
        const Gdiplus::PointF points[] = {{x, y - step}, {x + step, y}, {x + 2 * step, y - step}};
        graphics.DrawLines(&pen, points, 3);
    }
}
} // namespace nskry
