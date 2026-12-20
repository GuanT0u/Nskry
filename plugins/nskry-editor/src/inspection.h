#pragma once
#include "canvas.h"

namespace studio {
enum class Inspect { None, Horizontal, Vertical, Picker };
class Dimension final : public nskry::SegmentAnnotation {
  public:
    bool vertical;
    COLORREF color;
    int strokeWidth;
    Dimension(POINT a, POINT b, bool v, COLORREF c, int stroke = 2)
        : SegmentAnnotation(a, b), vertical(v), color(c), strokeWidth(stroke) {
        Align(1);
    }
    int Pixels() const { return 1 + std::abs(vertical ? startPt.y - endPt.y : startPt.x - endPt.x); }
    int CanvasPixels(const Layer &l) const;
    int InkMargin() const override { return 90; }
    void Align(int handle);
    void EditFrom(const AnnotationShape &before, int handle, POINT delta) override;
    std::unique_ptr<AnnotationShape> Clone() const override { return std::make_unique<Dimension>(*this); }
    void Draw(Gdiplus::Graphics &g, HDC, int, int, int w, int h, bool shade = false) override;
};
POINT SourcePixel(const Layer &layer, POINT pointer, float ox, float oy, float zoom);
Dimension Measure(const Layer &layer, POINT start, POINT end, bool screenVertical, bool automatic);
std::wstring ColorText(COLORREF c, bool rgb);
bool CopyText(HWND hwnd, const std::wstring &text);
struct Magnifier {
    static constexpr int cells = 11;
    std::array<uint32_t, cells * cells> pixels{};
    COLORREF color{};
    bool Sample(Canvas &doc, POINT world, bool solo);
    void Draw(Gdiplus::Graphics &g, POINT cursor, int w, int h, int dpi, bool rgb) const;
};
} // namespace studio
