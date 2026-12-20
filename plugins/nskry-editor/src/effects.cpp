#include "effects.h"
#include <array>
namespace studio {
using namespace Gdiplus;
namespace {
void Rounded(GraphicsPath &path, RectF box, float radius) {
    float d = std::min({radius * 2, box.Width, box.Height});
    if (d < 1) {
        path.AddRectangle(box);
        return;
    }
    float l = box.X, t = box.Y, r = l + box.Width - d, b = t + box.Height - d;
    path.AddArc(l, t, d, d, 180, 90);
    path.AddArc(r, t, d, d, 270, 90);
    path.AddArc(r, b, d, d, 0, 90);
    path.AddArc(l, b, d, d, 90, 90);
    path.CloseFigure();
}
} // namespace
void Backdrop::Paint(Graphics &g, const RectF &canvas) const {
    static constexpr ARGB colors[][2] = {{0xffffffff, 0xffffffff},
                                         {0xff20232b, 0xff20232b},
                                         {0xffc4e7ff, 0xff9c93ee},
                                         {0xffffdeb0, 0xffff92ae},
                                         {0xffa6efdb, 0xff4694bf}};
    const auto &pair = colors[preset];
    if (pair[0] == pair[1]) {
        SolidBrush solid{Color(pair[0])};
        g.FillRectangle(&solid, canvas);
        return;
    }
    LinearGradientBrush brush(canvas, Color(pair[0]), Color(pair[1]), 38.f);
    g.FillRectangle(&brush, canvas);
}
void Backdrop::Frame(Graphics &g, const RectF &frame, float zoom) const {
    if (!radius && !shadow)
        return;
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    if (shadow && padding) {
        const float spread = std::min(18.f, padding * .6f) * zoom;
        SolidBrush ink(Color(9, 0, 0, 0));
        for (int i = 1; i <= 10; ++i) {
            auto box = frame;
            float r = i * spread / 10;
            box.Inflate(r, r);
            box.Y += spread * .46f;
            GraphicsPath path;
            Rounded(path, box, radius * zoom + r);
            g.FillPath(&ink, &path);
        }
    }
    if (radius) {
        GraphicsPath clip;
        Rounded(clip, frame, radius * zoom);
        g.SetClip(&clip, CombineModeIntersect);
    }
}
bool Effect::HitTest(POINT p, int tolerance) const {
    // The lit interior is transparent. Leave annotations below it selectable.
    if (action == Action::Spot)
        return nskry::RectShape(startPt, endPt, 0, 1, false).HitTest(p, tolerance);
    bool hit = false;
    Each([&](RECT r) {
        InflateRect(&r, tolerance, tolerance);
        if (PtInRect(&r, p))
            hit = true;
    });
    return hit;
}
COLORREF SurroundingColor(const Picture &image, RECT r) {
    // Bounded sampling cost, independent of the selected area. Use a median so
    // an adjacent glyph or cursor does not dominate the background estimate.
    std::array<std::array<BYTE, 256>, 3> channels{};
    int count = 0;
    auto sample = [&](int x, int y) {
        if (x < 0 || y < 0 || x >= image.w || y >= image.h)
            return;
        auto pixel = image.data + 4 * (y * image.w + x);
        if (pixel[3] != 255)
            return;
        for (int i = 0; i < 3; ++i)
            channels[i][count] = pixel[2 - i];
        ++count;
    };
    for (int i = 0; i < 64; ++i) {
        int x = r.left + (r.right - r.left) * i / 64;
        int y = r.top + (r.bottom - r.top) * i / 64;
        sample(x, r.top - 1);
        sample(x, r.bottom);
        sample(r.left - 1, y);
        sample(r.right, y);
    }
    if (!count)
        return RGB(255, 255, 255);
    for (auto &channel : channels)
        std::nth_element(channel.begin(), channel.begin() + count / 2, channel.begin() + count);
    return RGB(channels[0][count / 2], channels[1][count / 2], channels[2][count / 2]);
}
std::vector<COLORREF> SampleErasures(const Picture &p) {
    std::vector<COLORREF> colors;
    p.marks.VisitShapes([&](const auto &shape) {
        auto effect = dynamic_cast<const Effect *>(&shape);
        if (effect && effect->action == Action::Erase)
            effect->Each([&](RECT r) { colors.push_back(SurroundingColor(p, r)); });
    });
    return colors;
}
bool CompositeEffects(Graphics &g, const Picture &p, int shade, RECT crop, float outputScale,
                      std::span<const COLORREF> erasures) {
    if (p.marks.IsEmpty())
        return true;
    bool ok = true;
    auto state = g.Save();
    bool spot = false;
    p.marks.VisitShapes([&](const nskry::AnnotationShape &s) {
        auto effect = dynamic_cast<const Effect *>(&s);
        if (!effect || effect->action != Action::Spot)
            return;
        RECT r{}, bounds = effect->Bounds();
        if (!IntersectRect(&r, &bounds, &crop))
            return;
        spot = true;
        g.ExcludeClip(Rect(r.left, r.top, r.right - r.left, r.bottom - r.top));
    });
    if (spot) {
        SolidBrush black(Color(BYTE(shade * 255 / 100), 0, 0, 0));
        g.FillRectangle(&black, 0, 0, p.w, p.h);
    }
    g.Restore(state);
    g.SetSmoothingMode(SmoothingModeNone);
    p.marks.VisitShapes([&](const nskry::AnnotationShape &s) {
        auto effect = dynamic_cast<const Effect *>(&s);
        if (!effect || effect->action == Action::Spot)
            return;
        effect->Each([&](RECT r) {
            auto c = effect->color;
            if (effect->action == Action::Erase) {
                if (erasures.empty())
                    c = SurroundingColor(p, r);
                else {
                    c = erasures.front();
                    erasures = erasures.subspan(1);
                }
            }
            SolidBrush paint(nskry::AnnotationShape::Ink(c, false));
            // Include filter support at fractional scales to avoid translucent borders.
            if (outputScale < 1.f) {
                int guard = int(std::ceil(1.f / outputScale));
                InflateRect(&r, guard, guard);
            }
            if (paint.GetLastStatus() != Ok || g.FillRectangle(&paint, int(r.left), int(r.top),
                                                               int(r.right - r.left), int(r.bottom - r.top)) != Ok)
                ok = false;
        });
    });
    return ok;
}
} // namespace studio
