#pragma once
#include "ui/annotation/annotation_shape.h"

namespace nskry {

class NumberShape final : public BoundedAnnotation {
public:
    size_t ordinal;
    COLORREF ColorValue() const { return m_color; }
    void SetColor(COLORREF color) { m_color = color; }
    int Style() const { return m_style; }
    void SetStyle(int style) { m_style = style; }

    NumberShape(POINT center, int radius, COLORREF color, int style, size_t value)
        : BoundedAnnotation({}, {}), ordinal(value), m_radius(radius), m_color(color), m_style(style) {
        Place(center);
    }
    void Place(POINT center) {
        startPt = {center.x - m_radius, center.y - m_radius};
        endPt = {center.x + m_radius, center.y + m_radius};
    }
    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<NumberShape>(*this);
    }
    bool HitTest(POINT point, int tolerance) const override {
        const auto [l,t,r,b] = Bounds();
        const double x = std::abs(2.0 * point.x - l - r) / (std::max)(1L, r-l+2*tolerance);
        const double y = std::abs(2.0 * point.y - t - b) / (std::max)(1L, b-t+2*tolerance);
        if (m_style == 1) return x <= 1 && y <= 1;
        return m_style == 2 ? x+y <= 1 : x*x+y*y <= 1;
    }
    void Draw(Gdiplus::Graphics& g, HDC, int, int, int, int, bool shade) override {
        using namespace Gdiplus;
        const auto [l,t,r,b] = Bounds();
        const RectF box(float(l), float(t), float(r-l), float(b-t));
        const float cx = (l+r)*0.5f, cy = (t+b)*0.5f;
        SolidBrush fill(Ink(m_color, shade));
        if (m_style == 1) g.FillRectangle(&fill, box);
        else if (m_style == 2) {
            const PointF vertices[]{{cx,float(t)}, {float(r),cy}, {cx,float(b)}, {float(l),cy}};
            g.FillPolygon(&fill, vertices, 4);
        } else g.FillEllipse(&fill, box);
        if (shade) return;

        // Fit the actual glyph outlines, including multi-digit labels, to the badge.
        const auto label = std::to_wstring(ordinal);
        GraphicsPath digits;
        digits.AddString(label.c_str(), -1, FontFamily::GenericSansSerif(), FontStyleBold,
                         64.f, PointF{}, StringFormat::GenericTypographic());
        RectF ink{};
        digits.GetBounds(&ink);
        if (ink.Width <= 0 || ink.Height <= 0) return;
        const float scale = m_style == 2
            ? 0.84f / (ink.Width / box.Width + ink.Height / box.Height)
            : (std::min)(0.72f * box.Width / ink.Width, 0.54f * box.Height / ink.Height);
        Matrix fit(scale, 0, 0, scale, cx - scale*(ink.X + ink.Width/2), cy - scale*(ink.Y + ink.Height/2));
        digits.Transform(&fit);
        const int brightness = 299*GetRValue(m_color) + 587*GetGValue(m_color) + 114*GetBValue(m_color);
        SolidBrush foreground(brightness >= 150000 ? Color::Black : Color::White);
        g.FillPath(&foreground, &digits);
    }
private:
    int m_radius;
    COLORREF m_color;
    int m_style;
};

} // namespace nskry
