#pragma once
#include "nskry_desktop_style.h"
#include "ui/rounded_panel.h"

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
} // namespace nskry
