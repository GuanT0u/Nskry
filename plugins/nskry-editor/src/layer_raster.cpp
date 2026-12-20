#include "canvas.h"
#include <emmintrin.h>
#include <utility>
namespace studio {
namespace {
// PARGB over white adds (255 - alpha) to every channel including alpha.
void OverWhite(BYTE *bytes, size_t n) {
    const auto white = _mm_set1_epi32(-1);
    for (; n >= 4; n -= 4, bytes += 16) {
        auto *ptr = reinterpret_cast<__m128i *>(bytes);
        auto v = _mm_loadu_si128(ptr);
        if ((_mm_movemask_epi8(_mm_cmpeq_epi8(v, white)) & 0x8888) == 0x8888)
            continue;
        auto add = _mm_srli_epi32(_mm_xor_si128(v, white), 24);
        add = _mm_or_si128(add, _mm_slli_epi32(add, 8));
        add = _mm_or_si128(add, _mm_slli_epi32(add, 16));
        _mm_storeu_si128(ptr, _mm_adds_epu8(v, add));
    }
    for (; n; --n, bytes += 4) {
        int add = 255 - bytes[3];
        for (int k = 0; k < 3; k++)
            bytes[k] = BYTE(std::min(255, bytes[k] + add));
        bytes[3] = 255;
    }
}

// Integer quarter-turns and crops need no resampling. Work in tiles so
// both the source and transposed destination fit into the CPU cache.
void CopyLayer(const Layer &l, Picture &out, int dx, int dy) {
    auto &src = *l.image;
    const int w = l.sw(), h = l.sh();
    for (int top = 0; top < h; top += 32) {
        for (int left = 0; left < w; left += 32) {
            for (int y = top; y < std::min(h, top + 32); ++y) {
                auto row = src.data + 4 * ((y + l.crop.top) * src.w + l.crop.left);
                int count = std::min(w - left, 32);
                auto dst = out.data + 4 * (dy * out.w + dx);
                if (!l.turns) {
                    memcpy(dst + 4 * (y * out.w + left), row + 4 * left, count * 4);
                    continue;
                }
                for (int x = left; x < left + count; ++x) {
                    int index = l.turns == 1   ? x * out.w + h - 1 - y
                                : l.turns == 2 ? (h - 1 - y) * out.w + w - 1 - x
                                               : (w - 1 - x) * out.w + y;
                    memcpy(dst + 4 * index, row + 4 * x, 4);
                }
            }
        }
    }
    for (int y = 0; y < l.height(); ++y)
        OverWhite(out.data + 4 * ((dy + y) * out.w + dx), l.width());
}
} // namespace
bool CanFlattenOnWhite(const Layer &layer, const Backdrop &backdrop) {
    return layer.image.use_count() == 1 && layer.scale == 100 && !layer.turns && layer.opacity == 100 &&
           layer.crop == Layer::Crop{} && backdrop == Backdrop{};
}
bool FlattenOnWhite(Layer &layer, const Backdrop &backdrop) {
    if (!CanFlattenOnWhite(layer, backdrop))
        return false;
    auto &src = *layer.image;
    if (src.marks.IsEmpty()) {
        OverWhite(src.data, size_t(src.w) * src.h);
        return true;
    }
    auto colors = SampleErasures(src);
    // Freeze all source-dependent samples before modifying the decoded copy.
    auto view = Picture::WorkerView(layer.image, std::exchange(src.marks, {}));
    OverWhite(src.data, size_t(src.w) * src.h);
    Gdiplus::Graphics g(src.bitmap.get());
    return g.GetLastStatus() == Gdiplus::Ok && PaintAnnotations(g, *view, backdrop, layer.source(), 1, 0, colors);
}
bool RenderSingleLayer(Canvas &canvas, Picture &target) {
    const auto b = canvas.scene.Bounds();
    auto &layer = canvas.Current();
    if (layer.image->data == target.data || layer.sw() <= 0 || layer.sh() <= 0 || layer.crop.top < 0 ||
        layer.crop.left < 0 || layer.crop.right < 0 || layer.crop.bottom < 0 || layer.x < b.left ||
        layer.y < b.top || layer.x + layer.width() > b.right || layer.y + layer.height() > b.bottom)
        return false;
    if (target.w != b.right - b.left || target.h != b.bottom - b.top)
        return false;
    if (canvas.scene.backdrop == Backdrop{} && layer.scale == 100 && layer.opacity == 100) {
        if (layer.width() != target.w || layer.height() != target.h)
            memset(target.data, 255, size_t(target.w) * target.h * 4);
        CopyLayer(layer, target, layer.x - b.left, layer.y - b.top);
        if (layer.image->marks.IsEmpty())
            return true;
        Gdiplus::Graphics g(target.bitmap.get());
        auto transform = layer.transform(float(-b.left), float(-b.top), 1);
        if (g.SetTransform(&transform) != Gdiplus::Ok ||
            g.SetClip(Gdiplus::Rect(layer.crop.left, layer.crop.top, layer.sw(), layer.sh()),
                      Gdiplus::CombineModeIntersect) != Gdiplus::Ok)
            return false;
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        g.SetInterpolationMode(Gdiplus::InterpolationModeNearestNeighbor);
        return PaintAnnotations(g, *layer.image, canvas.scene.backdrop, layer.source(), 1);
    }
    Gdiplus::Graphics g(target.bitmap.get());
    return g.GetLastStatus() == Gdiplus::Ok && canvas.Draw(g, float(-b.left), float(-b.top), 1, 0, true);
}
} // namespace studio
