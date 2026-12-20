#pragma once

#include <windows.h>
#include <vector>
#include <array>
#include <memory>
#include <functional>
#include <string>
#include <cmath>
#include <cstdint>
#include <algorithm>

namespace Gdiplus { using std::min; using std::max; }
#include <gdiplus.h>

namespace nskry {

enum class ToolType {
    None,
    Rect,
    Ellipse,
    Arrow,
    Pen,
    Mosaic,
    Text,
    Line,
    Number
};

struct ToolStyle {
    COLORREF color       = RGB(255, 59, 48); // Default highlight red
    int      strokeWidth = 3;                // 2, 4, 8
    bool     filled      = false;
    int      fontSize    = 16;
    int      mosaicBlockSize = 12;
};

inline RECT AnnotationBounds(POINT a, POINT b) {
    return {(std::min)(a.x, b.x), (std::min)(a.y, b.y), (std::max)(a.x, b.x), (std::max)(a.y, b.y)};
}

inline bool NearAnnotationSegment(POINT point, POINT a, POINT b, int tolerance) {
    const double x = b.x - a.x, y = b.y - a.y;
    const double length = x * x + y * y;
    const double t = length ? std::clamp(((point.x - a.x) * x + (point.y - a.y) * y) / length, 0.0, 1.0) : 0;
    const double dx = point.x - a.x - t * x, dy = point.y - a.y - t * y;
    return dx * dx + dy * dy <= double(tolerance) * tolerance;
}

class AnnotationShape {
public:
    bool shadow = false;
    static Gdiplus::Color Ink(COLORREF color, bool shade) {
        return shade ? Gdiplus::Color(115, 0, 0, 0) :
                       Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color));
    }

    virtual ~AnnotationShape() = default;
    virtual void Draw(Gdiplus::Graphics& g, HDC hdcBase, int baseOffsetX, int baseOffsetY, int baseW, int baseH, bool shade = false) = 0;
    virtual std::unique_ptr<AnnotationShape> Clone() const = 0;
    virtual RECT Bounds() const = 0;
    virtual void SetBoundsFrom(const AnnotationShape& before, RECT bounds) = 0;
    // Conservative overhang past Bounds() for fast viewport clip culling.
    virtual int InkMargin() const { return 4; }

    virtual bool HitTest(POINT point, int tolerance) const {
        auto bounds = Bounds();
        ::InflateRect(&bounds, tolerance, tolerance);
        return ::PtInRect(&bounds, point) != FALSE;
    }

    virtual std::array<POINT, 4> Handles() const {
        const auto [left, top, right, bottom] = Bounds();
        return {{{left, top}, {right, top}, {left, bottom}, {right, bottom}}};
    }
    virtual int HandleCount() const { return 4; }

    // Handle -1 moves the entire object. The original geometry is reused for
    // every drag update so rounding never accumulates.
    virtual void EditFrom(const AnnotationShape& before, int handle, POINT delta) {
        auto bounds = before.Bounds();
        if (handle < 0) {
            ::OffsetRect(&bounds, delta.x, delta.y);
        } else if (handle >= 4) {
            switch (handle) {
            case 4: bounds.left = (std::min)(bounds.right - 4, bounds.left + delta.x); break;
            case 5: bounds.right = (std::max)(bounds.left + 4, bounds.right + delta.x); break;
            case 6: bounds.top = (std::min)(bounds.bottom - 4, bounds.top + delta.y); break;
            case 7: bounds.bottom = (std::max)(bounds.top + 4, bounds.bottom + delta.y); break;
            }
        } else {
            if (handle & 1) bounds.right = (std::max)(bounds.left + 4, bounds.right + delta.x);
            else bounds.left = (std::min)(bounds.right - 4, bounds.left + delta.x);
            if (handle & 2) bounds.bottom = (std::max)(bounds.top + 4, bounds.bottom + delta.y);
            else bounds.top = (std::min)(bounds.bottom - 4, bounds.top + delta.y);
        }
        SetBoundsFrom(before, bounds);
    }
};

class BoundedAnnotation : public AnnotationShape {
public:
    BoundedAnnotation(POINT start, POINT end) : startPt(start), endPt(end) {}
    RECT Bounds() const override { return AnnotationBounds(startPt, endPt); }
    void SetBoundsFrom(const AnnotationShape&, RECT bounds) override {
        startPt = {bounds.left, bounds.top};
        endPt = {bounds.right, bounds.bottom};
    }
    POINT startPt{}, endPt{};
};

class SegmentAnnotation : public BoundedAnnotation {
public:
    using BoundedAnnotation::BoundedAnnotation;
    bool HitTest(POINT point, int tolerance) const override {
        return NearAnnotationSegment(point, startPt, endPt, tolerance);
    }
    std::array<POINT, 4> Handles() const override { return {{startPt, endPt}}; }
    int HandleCount() const override { return 2; }
    void EditFrom(const AnnotationShape& before, int handle, POINT delta) override {
        const auto& segment = static_cast<const SegmentAnnotation&>(before);
        startPt = segment.startPt;
        endPt = segment.endPt;
        if (handle != 1) { startPt.x += delta.x; startPt.y += delta.y; }
        if (handle != 0) { endPt.x += delta.x; endPt.y += delta.y; }
    }
};

// ============================================================================
// RectShape
// ============================================================================
class RectShape : public BoundedAnnotation {
public:
    COLORREF  color{};
    int       strokeWidth = 3;
    bool      filled = false;

    RectShape(POINT start, POINT end, COLORREF col, int width, bool isFilled)
        : BoundedAnnotation(start, end), color(col), strokeWidth(width), filled(isFilled) {}

    int InkMargin() const override { return (strokeWidth + 1) / 2 + 4; }

    bool HitTest(POINT point, int tolerance) const override {
        if (filled) return AnnotationShape::HitTest(point, tolerance);
        const auto [left, top, right, bottom] = Bounds();
        const int reach = tolerance + (strokeWidth + 1) / 2;
        return NearAnnotationSegment(point, {left, top}, {right, top}, reach) ||
               NearAnnotationSegment(point, {right, top}, {right, bottom}, reach) ||
               NearAnnotationSegment(point, {right, bottom}, {left, bottom}, reach) ||
               NearAnnotationSegment(point, {left, bottom}, {left, top}, reach);
    }

    void Draw(Gdiplus::Graphics& g, HDC /*hdcBase*/, int /*baseOffsetX*/, int /*baseOffsetY*/, int /*baseW*/, int /*baseH*/, bool shade = false) override {
        int x = (std::min)(startPt.x, endPt.x);
        int y = (std::min)(startPt.y, endPt.y);
        int w = std::abs(endPt.x - startPt.x);
        int h = std::abs(endPt.y - startPt.y);
        if (w <= 0 || h <= 0) return;

        const auto gdiColor = Ink(color, shade);
        if (filled) {
            Gdiplus::SolidBrush brush(gdiColor);
            g.FillRectangle(&brush, x, y, w, h);
        } else {
            Gdiplus::Pen pen(gdiColor, static_cast<Gdiplus::REAL>(strokeWidth));
            pen.SetLineJoin(Gdiplus::LineJoinRound);
            g.DrawRectangle(&pen, x, y, w, h);
        }
    }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<RectShape>(*this);
    }
};

// ============================================================================
// EllipseShape
// ============================================================================
class EllipseShape : public BoundedAnnotation {
public:
    COLORREF  color{};
    int       strokeWidth = 3;
    bool      filled = false;

    EllipseShape(POINT start, POINT end, COLORREF col, int width, bool isFilled)
        : BoundedAnnotation(start, end), color(col), strokeWidth(width), filled(isFilled) {}

    int InkMargin() const override { return (strokeWidth + 1) / 2 + 4; }

    void Draw(Gdiplus::Graphics& g, HDC /*hdcBase*/, int /*baseOffsetX*/, int /*baseOffsetY*/, int /*baseW*/, int /*baseH*/, bool shade = false) override {
        int x = (std::min)(startPt.x, endPt.x);
        int y = (std::min)(startPt.y, endPt.y);
        int w = std::abs(endPt.x - startPt.x);
        int h = std::abs(endPt.y - startPt.y);
        if (w <= 0 || h <= 0) return;

        const auto gdiColor = Ink(color, shade);
        if (filled) {
            Gdiplus::SolidBrush brush(gdiColor);
            g.FillEllipse(&brush, x, y, w, h);
        } else {
            Gdiplus::Pen pen(gdiColor, static_cast<Gdiplus::REAL>(strokeWidth));
            g.DrawEllipse(&pen, x, y, w, h);
        }
    }

    bool HitTest(POINT point, int tolerance) const override {
        if (!AnnotationShape::HitTest(point, tolerance + (filled ? 1 : (strokeWidth + 1) / 2 + 1)))
            return false;
        const auto bounds = Bounds();
        const INT x = point.x, y = point.y;
        Gdiplus::GraphicsPath path;
        path.AddEllipse(Gdiplus::Rect{INT(bounds.left), INT(bounds.top), INT(bounds.right - bounds.left),
                                      INT(bounds.bottom - bounds.top)});
        const Gdiplus::Pen hitPen(Gdiplus::Color(255, 0, 0, 0),
            static_cast<Gdiplus::REAL>(2 * tolerance + (filled ? 0 : strokeWidth)));
        return (filled && path.IsVisible(x, y)) || path.IsOutlineVisible(x, y, &hitPen);
    }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<EllipseShape>(*this);
    }
};

// ============================================================================
// ArrowShape
// ============================================================================
class ArrowShape : public SegmentAnnotation {
public:
    COLORREF color{};
    int      strokeWidth = 3;

    ArrowShape(POINT start, POINT end, COLORREF col, int width)
        : SegmentAnnotation(start, end), color(col), strokeWidth(width) {}

    int InkMargin() const override {
        return static_cast<int>(std::ceil((std::max)(12.0, strokeWidth * 4.5))) + strokeWidth + 4;
    }

    bool HitTest(POINT point, int tolerance) const override {
        if (!AnnotationShape::HitTest(point, tolerance + (std::max)(6, 2 * strokeWidth) + 1))
            return false;
        const auto geometry = Outline();
        if (!geometry.valid) return false;
        if (NearAnnotationSegment(point, startPt, geometry.shaftEnd, tolerance + (strokeWidth + 1) / 2))
            return true;
        Gdiplus::GraphicsPath path;
        path.AddPolygon(geometry.head.data(), static_cast<INT>(geometry.head.size()));
        const INT x = point.x, y = point.y;
        const Gdiplus::Pen hitPen(Gdiplus::Color(255, 0, 0, 0), static_cast<Gdiplus::REAL>(2 * tolerance));
        return path.IsVisible(x, y) || path.IsOutlineVisible(x, y, &hitPen);
    }

    void Draw(Gdiplus::Graphics& g, HDC /*hdcBase*/, int /*baseOffsetX*/, int /*baseOffsetY*/, int /*baseW*/, int /*baseH*/, bool shade = false) override {
        const auto geometry = Outline();
        if (!geometry.valid) return;
        const auto gdiColor = Ink(color, shade);
        Gdiplus::Pen pen(gdiColor, static_cast<Gdiplus::REAL>(strokeWidth));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        g.DrawLine(&pen, INT(startPt.x), INT(startPt.y), INT(geometry.shaftEnd.x), INT(geometry.shaftEnd.y));
        Gdiplus::SolidBrush brush(gdiColor);
        g.FillPolygon(&brush, geometry.head.data(), static_cast<INT>(geometry.head.size()));
    }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<ArrowShape>(*this);
    }

private:
    struct ArrowOutline {
        bool valid{};
        POINT shaftEnd{};
        std::array<Gdiplus::PointF, 3> head{};
    };

    ArrowOutline Outline() const {
        const double dx = double(endPt.x) - startPt.x, dy = double(endPt.y) - startPt.y;
        const double length = std::hypot(dx, dy);
        if (length < 4.0) return {};
        const double headLength = std::min(length * 0.7, std::max(12.0, strokeWidth * 4.5));
        const double angle = std::atan2(dy, dx);
        constexpr double headAngle = 0.45;
        const auto base = [&](double direction) {
            return Gdiplus::PointF{float(endPt.x - headLength * std::cos(direction)),
                                   float(endPt.y - headLength * std::sin(direction))};
        };
        const double shaftRatio = (length - headLength * 0.6) / length;
        return {true, {LONG(startPt.x + dx * shaftRatio), LONG(startPt.y + dy * shaftRatio)},
                {Gdiplus::PointF{float(endPt.x), float(endPt.y)}, base(angle - headAngle), base(angle + headAngle)}};
    }
};

// ============================================================================
// PenShape (Smooth freehand curve)
// ============================================================================
class PenShape : public AnnotationShape {
public:
    std::vector<POINT> points;
    COLORREF           color{};
    int                strokeWidth = 3;

    PenShape(POINT firstPt, COLORREF col, int width)
        : color(col), strokeWidth(width),
          m_bounds{firstPt.x, firstPt.y, firstPt.x, firstPt.y}, m_boundsValid(true) {
        points.push_back(firstPt);
    }

    int InkMargin() const override { return (strokeWidth + 1) / 2 + 4; }

    void AddPoint(POINT pt) {
        points.push_back(pt);
        if (m_boundsValid) {
            m_bounds.left = (std::min)(m_bounds.left, pt.x);
            m_bounds.top = (std::min)(m_bounds.top, pt.y);
            m_bounds.right = (std::max)(m_bounds.right, pt.x);
            m_bounds.bottom = (std::max)(m_bounds.bottom, pt.y);
        }
    }

    void SetCachedBounds(RECT bounds) noexcept {
        m_bounds = bounds;
        m_boundsValid = true;
    }

    void InvalidateBounds() noexcept { m_boundsValid = false; }

    void Draw(Gdiplus::Graphics& g, HDC /*hdcBase*/, int /*baseOffsetX*/, int /*baseOffsetY*/, int /*baseW*/, int /*baseH*/, bool shade = false) override {
        if (points.empty()) return;

        const auto gdiColor = Ink(color, shade);
        Gdiplus::Pen pen(gdiColor, static_cast<Gdiplus::REAL>(strokeWidth));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);

        if (points.size() == 1) {
            Gdiplus::SolidBrush brush(gdiColor);
            float r = static_cast<float>(strokeWidth) / 2.0f;
            g.FillEllipse(&brush, points[0].x - r, points[0].y - r, r * 2, r * 2);
            return;
        }

        std::vector<Gdiplus::Point> gdiPoints;
        gdiPoints.reserve(points.size());
        for (const auto& pt : points) {
            gdiPoints.emplace_back(pt.x, pt.y);
        }

        g.DrawLines(&pen, gdiPoints.data(), static_cast<INT>(gdiPoints.size()));
    }

    RECT Bounds() const override {
        if (m_boundsValid) return m_bounds;
        if (points.empty()) return {};
        auto bounds = AnnotationBounds(points.front(), points.front());
        for (const auto point : points) {
            bounds.left = (std::min)(bounds.left, point.x);
            bounds.top = (std::min)(bounds.top, point.y);
            bounds.right = (std::max)(bounds.right, point.x);
            bounds.bottom = (std::max)(bounds.bottom, point.y);
        }
        m_bounds = bounds;
        m_boundsValid = true;
        return bounds;
    }
    bool HitTest(POINT point, int tolerance) const override {
        if (!AnnotationShape::HitTest(point, tolerance + strokeWidth / 2)) return false;
        for (size_t i = 0; i < points.size(); ++i)
            if (NearAnnotationSegment(point, points[i ? i - 1 : 0], points[i], tolerance + strokeWidth / 2))
                return true;
        return false;
    }
    void SetBoundsFrom(const AnnotationShape& before, RECT bounds) override {
        const auto& original = static_cast<const PenShape&>(before);
        const auto old = original.Bounds();
        for (size_t i = 0; i < points.size(); ++i) {
            const auto p = original.points[i];
            points[i] = {bounds.left + ::MulDiv(p.x - old.left, bounds.right - bounds.left, (std::max)(1L, old.right - old.left)),
                         bounds.top + ::MulDiv(p.y - old.top, bounds.bottom - bounds.top, (std::max)(1L, old.bottom - old.top))};
        }
        m_boundsValid = false;
    }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<PenShape>(*this);
    }

private:
    mutable RECT m_bounds{};
    mutable bool m_boundsValid = false;
};

class LineShape : public SegmentAnnotation {
public:
    LineShape(POINT start, POINT end, COLORREF color, int width)
        : SegmentAnnotation(start, end), m_color(color), m_width(width) {}
    COLORREF ColorValue() const { return m_color; }
    int StrokeWidth() const { return m_width; }
    void SetStroke(COLORREF color, int width) { m_color = color; m_width = width; }

    int InkMargin() const override { return (m_width + 1) / 2 + 4; }

    bool HitTest(POINT point, int tolerance) const override {
        return SegmentAnnotation::HitTest(point, tolerance + (m_width + 1) / 2);
    }
    void Draw(Gdiplus::Graphics& graphics, HDC, int, int, int, int, bool shade = false) override {
        Gdiplus::Pen pen(Ink(m_color, shade),
                        static_cast<Gdiplus::REAL>(m_width));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        graphics.DrawLine(&pen, static_cast<INT>(startPt.x), static_cast<INT>(startPt.y),
                          static_cast<INT>(endPt.x), static_cast<INT>(endPt.y));
    }
    std::unique_ptr<AnnotationShape> Clone() const override { return std::make_unique<LineShape>(*this); }

private:
    COLORREF m_color{};
    int m_width{};
};

// ============================================================================
// MosaicShape (High performance pixelation)
// ============================================================================
class MosaicShape : public BoundedAnnotation {
public:
    int   blockSize = 10; // Pixel block size

    MosaicShape(POINT start, POINT end, int block = 10)
        : BoundedAnnotation(start, end), blockSize(block) {}

    int InkMargin() const override { return 2; }

    void Draw(Gdiplus::Graphics& g, HDC hdcBase, int baseOffsetX, int baseOffsetY, int baseW, int baseH, bool shade = false) override {
        if (shade) {
            const auto r = Bounds();
            Gdiplus::SolidBrush brush(Ink(0, true));
            g.FillRectangle(&brush, int(r.left), int(r.top), int(r.right - r.left), int(r.bottom - r.top));
            return;
        }
        DrawMapped(g, hdcBase, baseOffsetX, baseOffsetY, baseW, baseH, {});
    }

    // Editors which remove strips can sample the original bitmap without flattening it.
    using SourceMap = std::function<POINT(POINT)>;
    void DrawMapped(Gdiplus::Graphics& g, HDC hdcBase, int baseOffsetX, int baseOffsetY,
                    int baseW, int baseH, const SourceMap& map) {
        int x = (std::min)(startPt.x, endPt.x);
        int y = (std::min)(startPt.y, endPt.y);
        int w = std::abs(endPt.x - startPt.x);
        int h = std::abs(endPt.y - startPt.y);
        if (w <= 0 || h <= 0) return;

        const int bs = (blockSize < 4) ? 4 : blockSize;
        int firstCol = 0, lastCol = (w + bs - 1) / bs;
        int firstRow = 0, lastRow = (h + bs - 1) / bs;
        Gdiplus::RectF clip{};
        if (g.GetVisibleClipBounds(&clip) == Gdiplus::Ok) {
            if (clip.Width <= 0.0f || clip.Height <= 0.0f) return;
            const int clipL = static_cast<int>(std::floor(clip.X)) - 1;
            const int clipT = static_cast<int>(std::floor(clip.Y)) - 1;
            const int clipR = static_cast<int>(std::ceil(clip.X + clip.Width)) + 1;
            const int clipB = static_cast<int>(std::ceil(clip.Y + clip.Height)) + 1;
            if (clipR <= x || clipL >= x + w || clipB <= y || clipT >= y + h) return;
            if (clipL > x) firstCol = (std::min)(lastCol, (clipL - x) / bs);
            if (clipR < x + w) lastCol = (std::max)(firstCol, (clipR - x + bs - 1) / bs);
            if (clipT > y) firstRow = (std::min)(lastRow, (clipT - y) / bs);
            if (clipB < y + h) lastRow = (std::max)(firstRow, (clipB - y + bs - 1) / bs);
            if (firstCol >= lastCol || firstRow >= lastRow) return;
        }

        const int visCols = lastCol - firstCol;
        const int visRows = lastRow - firstRow;
        std::vector<uint32_t> tiles(size_t(visCols) * visRows);

        if (!hdcBase || baseW <= 0 || baseH <= 0) {
            // Fallback when base HDC is not available: draw alternating frosted mosaic tiles
            for (int r = 0; r < visRows; ++r) {
                const int curY = y + (firstRow + r) * bs;
                for (int c = 0; c < visCols; ++c) {
                    const int curX = x + (firstCol + c) * bs;
                    const int tile = ((curX / bs) + (curY / bs)) % 3;
                    const uint32_t val = (tile == 0) ? 170u : ((tile == 1) ? 200u : 225u);
                    tiles[size_t(r) * visCols + c] = 0xFF000000u | (val << 16) | (val << 8) | val;
                }
            }
        } else {
            std::vector<POINT> samples(size_t(visCols) * visRows);
            int minSx = INT_MAX, maxSx = INT_MIN;
            for (int r = 0; r < visRows; ++r) {
                const int curY = y + (firstRow + r) * bs;
                const int curH = (std::min)(bs, (y + h) - curY);
                const int sy = std::clamp(baseOffsetY + curY + curH / 2, 0, baseH - 1);
                for (int c = 0; c < visCols; ++c) {
                    const int curX = x + (firstCol + c) * bs;
                    const int curW = (std::min)(bs, (x + w) - curX);
                    const int sx = std::clamp(baseOffsetX + curX + curW / 2, 0, baseW - 1);
                    const POINT pt = map ? map({sx, sy}) : POINT{sx, sy};
                    samples[size_t(r) * visCols + c] = pt;
                    if (pt.x >= 0) {
                        minSx = (std::min)(minSx, int(pt.x));
                        maxSx = (std::max)(maxSx, int(pt.x));
                    }
                }
            }

            bool sampled = false;
            const HBITMAP hbmp = static_cast<HBITMAP>(::GetCurrentObject(hdcBase, OBJ_BITMAP));
            if (hbmp && maxSx >= minSx) {
                BITMAP bm{};
                if (::GetObjectW(hbmp, sizeof(bm), &bm) == sizeof(bm) && bm.bmWidth > 0 && bm.bmHeight != 0) {
                    const int bmpW = bm.bmWidth;
                    const int bmpH = std::abs(bm.bmHeight);
                    const int stripLeft = std::clamp(minSx, 0, bmpW - 1);
                    const int stripRight = std::clamp(maxSx, stripLeft, bmpW - 1);
                    const int stripW = stripRight - stripLeft + 1;
                    HDC rowDc = ::CreateCompatibleDC(hdcBase);
                    BITMAPINFO bmi{};
                    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                    bmi.bmiHeader.biWidth = stripW;
                    bmi.bmiHeader.biHeight = -1;
                    bmi.bmiHeader.biPlanes = 1;
                    bmi.bmiHeader.biBitCount = 32;
                    bmi.bmiHeader.biCompression = BI_RGB;
                    void* rowBits = nullptr;
                    HBITMAP rowBmp = rowDc ? ::CreateDIBSection(rowDc, &bmi, DIB_RGB_COLORS, &rowBits, nullptr, 0) : nullptr;
                    HGDIOBJ oldBmp = (rowDc && rowBmp && rowBits) ? ::SelectObject(rowDc, rowBmp) : nullptr;
                    if (oldBmp && oldBmp != HGDI_ERROR) {
                        const auto* pixels = static_cast<const uint32_t*>(rowBits);
                        int cachedY = -1;
                        sampled = true;
                        for (size_t i = 0; i < samples.size(); ++i) {
                            const int sx = std::clamp<int>(samples[i].x, stripLeft, stripRight);
                            const int sy = std::clamp<int>(samples[i].y, 0, bmpH - 1);
                            if (sy != cachedY) {
                                if (!::BitBlt(rowDc, 0, 0, stripW, 1, hdcBase, stripLeft, sy, SRCCOPY)) {
                                    sampled = false;
                                    break;
                                }
                                ::GdiFlush();
                                cachedY = sy;
                            }
                            tiles[i] = 0xFF000000u | (pixels[sx - stripLeft] & 0x00FFFFFFu);
                        }
                        ::SelectObject(rowDc, oldBmp);
                    }
                    if (rowBmp) ::DeleteObject(rowBmp);
                    if (rowDc) ::DeleteDC(rowDc);
                }
            }

            if (!sampled) {
                for (size_t i = 0; i < samples.size(); ++i) {
                    const COLORREF c = ::GetPixel(hdcBase, samples[i].x, samples[i].y);
                    tiles[i] = 0xFF000000u | (uint32_t(GetRValue(c)) << 16) |
                               (uint32_t(GetGValue(c)) << 8) | uint32_t(GetBValue(c));
                }
            }
        }

        const int gridLeft = x + firstCol * bs;
        const int gridTop = y + firstRow * bs;
        const int visRight = (std::min)(x + w, gridLeft + visCols * bs);
        const int visBottom = (std::min)(y + h, gridTop + visRows * bs);
        Gdiplus::Bitmap tileBmp(visCols, visRows, visCols * 4, PixelFormat32bppARGB,
                                reinterpret_cast<BYTE*>(tiles.data()));
        const auto savedState = g.Save();
        g.SetClip(Gdiplus::Rect(gridLeft, gridTop, visRight - gridLeft, visBottom - gridTop),
                  Gdiplus::CombineModeIntersect);
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::ImageAttributes attrs;
        attrs.SetWrapMode(Gdiplus::WrapModeTileFlipXY);
        g.DrawImage(&tileBmp, Gdiplus::Rect(gridLeft, gridTop, visCols * bs, visRows * bs),
                    0, 0, visCols, visRows, Gdiplus::UnitPixel, &attrs);
        g.Restore(savedState);
    }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<MosaicShape>(*this);
    }
};

// ============================================================================
// TextShape
// ============================================================================
class TextShape : public AnnotationShape {
public:
    POINT        pt{};
    std::wstring text;
    COLORREF     color{};
    int          fontSize = 16;

    TextShape(POINT p, std::wstring txt, COLORREF col, int size)
        : pt(p), text(std::move(txt)), color(col), fontSize(size) {}

    int InkMargin() const override { return (std::max)(8, fontSize / 2); }

    void Draw(Gdiplus::Graphics& g, HDC /*hdcBase*/, int /*baseOffsetX*/, int /*baseOffsetY*/, int /*baseW*/, int /*baseH*/, bool shade = false) override {
        if (text.empty()) return;

        Gdiplus::Font font(L"Segoe UI", static_cast<Gdiplus::REAL>(fontSize), Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush brush(Ink(color, shade));
        const auto state = g.Save();
        g.TranslateTransform(Gdiplus::REAL(pt.x), Gdiplus::REAL(pt.y));
        g.ScaleTransform(Gdiplus::REAL(m_scaleX), Gdiplus::REAL(m_scaleY));
        Gdiplus::PointF origin(0, 0);
        g.DrawString(text.c_str(), -1, &font, origin, &brush);
        g.Restore(state);
    }

    RECT Bounds() const override {
        const auto extent = NaturalExtent();
        return {pt.x, pt.y, pt.x + (std::max)(4L, std::lround(extent.cx * m_scaleX)),
                pt.y + (std::max)(4L, std::lround(extent.cy * m_scaleY))};
    }

    void SetBoundsFrom(const AnnotationShape& before, RECT bounds) override {
        const auto& original = static_cast<const TextShape&>(before);
        const auto old = original.Bounds();
        const auto extent = NaturalExtent();
        pt = {bounds.left, bounds.top};
        m_scaleX = bounds.right - bounds.left == old.right - old.left
            ? original.m_scaleX : double(bounds.right - bounds.left) / extent.cx;
        m_scaleY = bounds.bottom - bounds.top == old.bottom - old.top
            ? original.m_scaleY : double(bounds.bottom - bounds.top) / extent.cy;
    }
    void DrawCaret(Gdiplus::Graphics& g, unsigned first, unsigned last) const {
        using namespace Gdiplus;
        const auto state = g.Save();
        g.TranslateTransform(REAL(pt.x), REAL(pt.y));
        g.ScaleTransform(REAL(m_scaleX), REAL(m_scaleY));
        Font font(L"Segoe UI", REAL(fontSize), FontStyleBold, UnitPixel);
        StringFormat format;
        format.SetFormatFlags(StringFormatFlagsMeasureTrailingSpaces | StringFormatFlagsNoWrap);
        const auto advance = [&](unsigned count) {
            RectF area{};
            if (count) g.MeasureString(text.c_str(), int((std::min)(size_t(count), text.size())), &font,
                                       PointF(0, 0), &format, &area);
            return area.Width;
        };
        const REAL x = advance(first), height = font.GetHeight(&g);
        if (first != last) {
            SolidBrush highlight(Color(95, 54, 146, 245));
            g.FillRectangle(&highlight, x, 0.f, advance(last) - x, height);
        } else {
            Pen caret(Ink(color, false), 0.f);
            g.DrawLine(&caret, x, 0.f, x, height);
        }
        g.Restore(state);
    }

    double ScaleX() const { return m_scaleX; }
    double ScaleY() const { return m_scaleY; }
    void SetScale(double x, double y) { m_scaleX = x; m_scaleY = y; }
    void SetText(std::wstring value) { text = std::move(value); m_extent = {}; }

    std::unique_ptr<AnnotationShape> Clone() const override {
        return std::make_unique<TextShape>(*this);
    }

private:
    static HDC MeasureDc() noexcept {
        struct MeasureSurface {
            HDC dc{};
            HBITMAP bmp{};
            HGDIOBJ old{};
            MeasureSurface() noexcept {
                if (HDC screen = ::GetDC(nullptr)) {
                    dc = ::CreateCompatibleDC(screen);
                    bmp = dc ? ::CreateCompatibleBitmap(screen, 1, 1) : nullptr;
                    if (dc && bmp) old = ::SelectObject(dc, bmp);
                    ::ReleaseDC(nullptr, screen);
                }
            }
            ~MeasureSurface() {
                if (dc && old) ::SelectObject(dc, old);
                if (bmp) ::DeleteObject(bmp);
                if (dc) ::DeleteDC(dc);
            }
        };
        thread_local MeasureSurface surface;
        return surface.dc;
    }

    SIZE NaturalExtent() const {
        if (!m_extent.cx || !m_extent.cy) {
            SIZE extent{fontSize, fontSize + 4};
            if (HDC dc = MeasureDc()) {
                Gdiplus::Graphics graphics(dc);
                graphics.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
                Gdiplus::Font font(L"Segoe UI", static_cast<Gdiplus::REAL>(fontSize), Gdiplus::FontStyleBold,
                                   Gdiplus::UnitPixel);
                Gdiplus::RectF ink;
                if (graphics.MeasureString(text.c_str(), -1, &font, Gdiplus::PointF(0, 0), &ink) == Gdiplus::Ok)
                    extent = {static_cast<LONG>(std::ceil(ink.Width)) + 1, static_cast<LONG>(std::ceil(ink.Height)) + 1};
            }
            m_extent = extent;
        }
        return m_extent;
    }

    mutable SIZE m_extent{};
    double m_scaleX = 1.0, m_scaleY = 1.0;
};

} // namespace nskry
