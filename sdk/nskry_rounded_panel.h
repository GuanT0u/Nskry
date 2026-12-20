// SPDX-License-Identifier: GPL-3.0-or-later
// Additional permission: Nscry Independent Open-Source Plugin Exception 1.0.
#pragma once
#include <algorithm>
#include <windows.h>
namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

namespace nskry {
inline void PaintRoundedPanel(Gdiplus::Graphics &graphics, RECT bounds, int radius, COLORREF fill, COLORREF border) {
    using namespace Gdiplus;
    const float width = static_cast<float>(bounds.right - bounds.left - 1);
    const float height = static_cast<float>(bounds.bottom - bounds.top - 1);
    if (width <= 0 || height <= 0) return;
    const float x = bounds.left + .5f, y = bounds.top + .5f;
    const float d = (std::min)({width, height, 2.0f * radius});
    const auto color = [](COLORREF rgb) { return Color(255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb)); };
    SolidBrush brush(color(fill));
    Pen pen(color(border));
    GraphicsPath path;
    path.AddArc(x, y, d, d, 180.f, 90.f);
    path.AddArc(x + width - d, y, d, d, 270.f, 90.f);
    path.AddArc(x + width - d, y + height - d, d, d, 0.f, 90.f);
    path.AddArc(x, y + height - d, d, d, 90.f, 90.f);
    path.CloseFigure();
    graphics.FillPath(&brush, &path);
    if (fill != border) graphics.DrawPath(&pen, &path);
}
} // namespace nskry
