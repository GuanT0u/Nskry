#pragma once
#include "canvas.h"

namespace studio {
// Own the selected bitmap and its memory DC as a unit, even during exception unwinding.
class BackBuffer {
    HDC dc{};
    HBITMAP bitmap{};
    HGDIOBJ old{};
    int w{}, h{};

  public:
    BackBuffer() = default;
    BackBuffer(const BackBuffer &) = delete;
    BackBuffer &operator=(const BackBuffer &) = delete;
    ~BackBuffer() { Reset(); }
    void Reset() {
        if (old)
            SelectObject(dc, old);
        if (dc)
            DeleteDC(dc);
        if (bitmap)
            DeleteObject(bitmap);
        dc = nullptr;
        bitmap = nullptr;
        old = nullptr;
    }
    HDC Acquire(HDC target, int width, int height) {
        if (dc && width == w && height == h)
            return dc;
        Reset();
        w = width;
        h = height;
        dc = CreateCompatibleDC(target);
        bitmap = CreateCompatibleBitmap(target, w, h);
        if (!dc || !bitmap || !(old = SelectObject(dc, bitmap)))
            Reset();
        return dc;
    }
};
struct PaintSession {
    HWND hwnd;
    PAINTSTRUCT ps{};
    HDC dc;
    explicit PaintSession(HWND window) : hwnd(window), dc(BeginPaint(hwnd, &ps)) {}
    ~PaintSession() { EndPaint(hwnd, &ps); }
};

// One opaque viewport, never a full resolution image per layer. The caller invalidates
// on document/selection changes. Transient guides and the magnifier are drawn later.
class Viewport {
    struct Key {
        const Canvas *doc;
        uint64_t revision;
        int w, h, grip;
        float x, y, zoom;
        bool solo;
        Gdiplus::ARGB bg;
        bool operator==(const Key &) const = default;
    } key{};
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    bool valid{};

  public:
    void Invalidate() { valid = false; }
    void Reset() {
        bitmap.reset();
        Invalidate();
    }
    bool Draw(Gdiplus::Graphics &g, Canvas &doc, int w, int h, float x, float y, float zoom, int grip, bool solo,
              Gdiplus::Color bg) {
        Key next{&doc, doc.Revision(), w, h, grip, x, y, zoom, solo, bg.GetValue()};
        if (key.w != w || key.h != h)
            Reset();
        if (!(key == next))
            Invalidate();
        key = next;
        if (!bitmap && int64_t(w) * h <= 16777216) {
            bitmap = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppPARGB);
            if (bitmap->GetLastStatus() != Gdiplus::Ok)
                Reset();
        }
        if (bitmap && !valid) {
            Gdiplus::Graphics cache(bitmap.get());
            valid = cache.Clear(bg) == Gdiplus::Ok && doc.Draw(cache, x, y, zoom, grip, solo);
        }
        if (valid && g.DrawImage(bitmap.get(), 0, 0, w, h) == Gdiplus::Ok)
            return true;
        return doc.Draw(g, x, y, zoom, grip, solo);
    }
};
} // namespace studio
