#pragma once
#include "core/plugin_manifest.h"
#include "ui/toolbar_glyph.h"
#include <iterator>

namespace nskry {
inline void DrawPluginToolbarIcon(HDC dc, const RECT& bounds, const PluginToolbarIcon& icon,
                                  UINT dpi, COLORREF color) {
    using namespace Gdiplus;
    const int size = ::MulDiv(desktop_style::GlyphSize, dpi, 96);
    const int x = bounds.left + (bounds.right - bounds.left - size) / 2;
    const int y = bounds.top + (bounds.bottom - bounds.top - size) / 2;
    PaintToolbarGlyph(dc, x, y, size, color, [&](Graphics& graphics, Pen& pen, const Color&) {
        PointF points[kMaxPluginIconStrokePoints]{};
        for (const auto& stroke : icon) {
            if (stroke.size() < 2 || stroke.size() > std::size(points)) continue;
            for (size_t i = 0; i < stroke.size(); ++i)
                points[i] = PointF(stroke[i].x, stroke[i].y);
            graphics.DrawLines(&pen, points, static_cast<INT>(stroke.size()));
        }
    });
}
} // namespace nskry
