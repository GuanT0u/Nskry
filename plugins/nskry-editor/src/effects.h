#pragma once
#include "images.h"
#include <atomic>
#include <span>

namespace studio {
enum class Action { None, Crop, Spot, Cover, Erase, TextMask };
struct Backdrop {
    int preset{}, padding{}, radius{}, shade{60};
    bool shadow{};
    bool operator==(const Backdrop &) const = default;
    void Paint(Gdiplus::Graphics &g, const Gdiplus::RectF &canvas) const;
    void Frame(Gdiplus::Graphics &g, const Gdiplus::RectF &frame, float zoom) const;
};

// Coordinates stay in the original bitmap, including grouped OCR masks.
class Effect final : public nskry::BoundedAnnotation {
    RECT original;
    std::vector<RECT> regions;

  public:
    Action action;
    COLORREF color;
    Effect(Action a, RECT r, COLORREF c = RGB(25, 25, 28), std::vector<RECT> boxes = {})
        : BoundedAnnotation({r.left, r.top}, {r.right, r.bottom}), original(r), regions(std::move(boxes)),
          action(a), color(c) {}
    std::unique_ptr<AnnotationShape> Clone() const override { return std::make_unique<Effect>(*this); }
    RECT Original() const { return original; }
    const auto &Regions() const { return regions; }
    // The compositor groups spotlights, then places opaque masks above all ordinary marks.
    void Draw(Gdiplus::Graphics &, HDC, int, int, int, int, bool) override {}
    bool HitTest(POINT p, int tolerance) const override;
    template <class Fn> void Each(Fn fn) const {
        auto b = Bounds();
        if (regions.empty()) {
            fn(b);
            return;
        }
        auto x = [&](LONG v) {
            return b.left + MulDiv(v - original.left, b.right - b.left, original.right - original.left);
        };
        auto y = [&](LONG v) {
            return b.top + MulDiv(v - original.top, b.bottom - b.top, original.bottom - original.top);
        };
        for (auto r : regions)
            fn(RECT{x(r.left), y(r.top), std::max(x(r.left) + 1, x(r.right)),
                    std::max(y(r.top) + 1, y(r.bottom))});
    }
};
COLORREF SurroundingColor(const Picture &image, RECT r);
std::vector<COLORREF> SampleErasures(const Picture &p);
bool CompositeEffects(Gdiplus::Graphics &g, const Picture &p, int shade, RECT crop, float outputScale,
                      std::span<const COLORREF> erasures = {});
struct TextAreas {
    std::vector<RECT> boxes;
    bool available{};
};
TextAreas RecognizeTextAreas(const Picture &image, RECT area, const std::atomic_bool *cancel = nullptr);
} // namespace studio
