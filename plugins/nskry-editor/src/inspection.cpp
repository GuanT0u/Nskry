#include "inspection.h"
#include <cstring>
#include <cwchar>

namespace studio {
using namespace Gdiplus;
void Dimension::Align(int handle) {
    auto &p = handle == 0 ? startPt : endPt;
    auto &fixed = handle == 0 ? endPt : startPt;
    if (vertical)
        p.x = fixed.x;
    else
        p.y = fixed.y;
}
void Dimension::EditFrom(const AnnotationShape &before, int handle, POINT delta) {
    SegmentAnnotation::EditFrom(before, handle, delta);
    Align(handle);
}
int Dimension::CanvasPixels(const Layer &l) const {
    const int span = (vertical != bool(l.turns % 2)) ? l.height() : l.width();
    return std::max(1, MulDiv(Pixels(), span, vertical ? l.sh() : l.sw()));
}
void Dimension::Draw(Graphics &g, HDC, int, int, int w, int h, bool shade) {
    auto state = g.Save();
    const auto ink = Ink(color, shade);
    Pen pen(ink, float(strokeWidth));
    g.DrawLine(&pen, int(startPt.x), int(startPt.y), int(endPt.x), int(endPt.y));
    int tick = 4 + strokeWidth;
    for (auto p : {startPt, endPt})
        g.DrawLine(&pen, int(p.x - (vertical ? tick : 0)), int(p.y - (vertical ? 0 : tick)),
                   int(p.x + (vertical ? tick : 0)), int(p.y + (vertical ? 0 : tick)));
    auto label = std::to_wstring(Pixels()) + L" px";
    float fontSize = float(12 + strokeWidth);
    Font font(L"Segoe UI", fontSize, FontStyleBold, UnitPixel);
    RectF bounds;
    g.MeasureString(label.c_str(), -1, &font, PointF{}, &bounds);
    float bw = std::ceil(bounds.Width) + 6, bh = std::ceil(bounds.Height) + 2;
    float x = (startPt.x + endPt.x) / 2.f - bw / 2, y = (startPt.y + endPt.y) / 2.f - bh / 2;
    if (vertical)
        x = startPt.x + tick + 3 + bw < w ? startPt.x + tick + 3.f : startPt.x - tick - 3.f - bw;
    else
        y = startPt.y >= bh + tick + 3 ? startPt.y - tick - 3.f - bh : startPt.y + tick + 3.f;
    RectF box(std::clamp(x, 0.f, std::max(0.f, w - bw)), std::clamp(y, 0.f, std::max(0.f, h - bh)), bw, bh);
    SolidBrush bg(ink);
    g.FillRectangle(&bg, box);
    if (!shade) {
        SolidBrush text(299 * GetRValue(color) + 587 * GetGValue(color) + 114 * GetBValue(color) > 150000
                            ? Color::Black
                            : Color::White);
        StringFormat fmt;
        fmt.SetAlignment(StringAlignmentCenter);
        fmt.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(label.c_str(), -1, &font, box, &fmt, &text);
    }
    g.Restore(state);
}
POINT SourcePixel(const Layer &layer, POINT pointer, float ox, float oy, float zoom) {
    // Map the pixel center once. Rounding through intermediate canvas coordinates
    // would skip source pixels when a downscaled layer is viewed at high zoom.
    auto inverse = layer.transform(ox, oy, zoom);
    auto crop = layer.source();
    Gdiplus::PointF p(pointer.x + .5f, pointer.y + .5f);
    if (inverse.Invert() != Gdiplus::Ok || inverse.TransformPoints(&p, 1) != Gdiplus::Ok)
        return {crop.left, crop.top};
    return {std::clamp(LONG(std::floor(p.X)), crop.left, crop.right - 1),
            std::clamp(LONG(std::floor(p.Y)), crop.top, crop.bottom - 1)};
}
Dimension Measure(const Layer &l, POINT a, POINT b, bool screenVertical, bool automatic) {
    const bool v = screenVertical != bool(l.turns % 2);
    auto crop = l.source();
    auto clamp = [&](POINT p) {
        return POINT{std::clamp(p.x, crop.left, crop.right - 1), std::clamp(p.y, crop.top, crop.bottom - 1)};
    };
    a = clamp(a);
    b = clamp(b);
    if (automatic) {
        // Find the contiguous run matching the pointed source pixel. Never cross
        // the current crop or compare against the preceding pixel on gradients.
        auto sample = [&](POINT p) {
            return reinterpret_cast<const uint32_t *>(l.image->data)[p.y * l.image->w + p.x];
        };
        auto reference = sample(a);
        auto edge = [&](POINT p, int step) {
            while (true) {
                POINT next = p;
                (v ? next.y : next.x) += step;
                if (!PtInRect(&crop, next) || sample(next) != reference)
                    return p;
                p = next;
            }
        };
        b = edge(a, 1);
        a = edge(a, -1);
    }
    return Dimension(a, b, v, l.image->marks.GetColor());
}
std::wstring ColorText(COLORREF c, bool rgb) {
    wchar_t value[40]{};
    swprintf_s(value, rgb ? L"rgb(%d, %d, %d)" : L"#%02X%02X%02X", GetRValue(c), GetGValue(c), GetBValue(c));
    return value;
}
bool CopyText(HWND hwnd, const std::wstring &text) {
    auto bytes = (text.size() + 1) * sizeof(wchar_t);
    auto mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!mem)
        return false;
    if (auto p = GlobalLock(mem)) {
        std::memcpy(p, text.c_str(), bytes);
        GlobalUnlock(mem);
        if (OpenClipboard(hwnd)) {
            bool ok = EmptyClipboard() && SetClipboardData(CF_UNICODETEXT, mem);
            CloseClipboard();
            if (ok)
                return true;
        }
    }
    GlobalFree(mem);
    return false;
}
bool Magnifier::Sample(Canvas &doc, POINT world, bool solo) {
    // Sample the composited canvas at export resolution, never the selection
    // outlines, display interpolation or unredacted source behind a mask.
    auto b = doc.scene.Bounds();
    if (!PtInRect(&b, world))
        return false;
    Bitmap buffer(cells, cells, cells * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE *>(pixels.data()));
    {
        Graphics g(&buffer);
        g.Clear(Color::White);
        if (!doc.Draw(g, float(cells / 2 - world.x), float(cells / 2 - world.y), 1.f, 0, solo))
            return false;
    }
    Color c(pixels[pixels.size() / 2]);
    color = RGB(c.GetR(), c.GetG(), c.GetB());
    return true;
}
void Magnifier::Draw(Graphics &g, POINT cursor, int width, int height, int dpi, bool rgb) const {
    auto d = [&](int n) { return MulDiv(n, dpi, 96); };
    int cell = d(12), side = cells * cell, left = cursor.x + d(22), top = cursor.y + d(18);
    if (left + side + d(12) > width)
        left = cursor.x - side - d(22);
    if (top + side + d(74) > height)
        top = cursor.y - side - d(56);
    top = std::max(top, d(95));
    SolidBrush bg(Color(255, 28, 29, 32)), text(Color::White);
    g.FillRectangle(&bg, left - d(5), top - d(5), side + d(10), side + d(39));
    for (int y = 0; y < cells; ++y)
        for (int x = 0; x < cells; ++x) {
            SolidBrush brush{Color(pixels[y * cells + x])};
            g.FillRectangle(&brush, left + x * cell, top + y * cell, cell, cell);
        }
    Pen light(Color::White, 1.f), dark(Color::Black, 1.f);
    auto mid = cell * (cells / 2);
    g.DrawRectangle(&dark, left + mid - 2, top + mid - 2, cell + 3, cell + 3);
    g.DrawRectangle(&light, left + mid - 1, top + mid - 1, cell + 1, cell + 1);
    Font font(L"Segoe UI", float(d(13)), FontStyleRegular, UnitPixel);
    auto value = ColorText(color, rgb);
    g.DrawString(value.c_str(), -1, &font, PointF(float(left), float(top + side + d(6))), &text);
}
} // namespace studio
