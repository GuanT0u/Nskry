#include "images.h"
#include <stdexcept>

namespace studio {
Picture::Picture(int width, int height) : w(width), h(height) {
    if (!SafeSize(w, h))
        throw std::invalid_argument("image size");
    auto info = Format(w, h);
    try {
        // A NULL reference makes the DC invalid when its creating thread
        // exits. Decoded pictures may outlive the short-lived loader.
        auto screen = GetDC(nullptr);
        if (!screen)
            throw std::bad_alloc();
        dc = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        dib = CreateDIBSection(dc, &info, DIB_RGB_COLORS, reinterpret_cast<void **>(&data), nullptr, 0);
        if (!dc || !dib || !(old = SelectObject(dc, dib)))
            throw std::bad_alloc();
        bitmap = std::make_unique<Gdiplus::Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, data);
        if (bitmap->GetLastStatus() != Gdiplus::Ok)
            throw std::bad_alloc();
    } catch (...) {
        bitmap.reset();
        if (dc)
            DeleteDC(dc);
        if (dib)
            DeleteObject(dib);
        throw;
    }
}
Picture::Picture(const Image &source) : w(source->w), h(source->h), data(source->data), owner(source) {
    bitmap = std::make_unique<Gdiplus::Bitmap>(w, h, w * 4, PixelFormat32bppPARGB, data);
    if (bitmap->GetLastStatus() != Gdiplus::Ok)
        throw std::bad_alloc();
}
Image Picture::WorkerView(const Image &source, nskry::AnnotationEngine snapshot) {
    Image view(new Picture(source));
    // Only mosaics sample through an HDC. Keep the original coordinates for
    // drawing, and give the worker a private DIB of just the sampled region.
    RECT area{}, bounds{0, 0, source->w, source->h};
    snapshot.VisitShapes([&](const auto &shape) {
        if (auto mosaic = dynamic_cast<const nskry::MosaicShape *>(&shape)) {
            RECT box = mosaic->Bounds(), clipped{};
            if (IntersectRect(&clipped, &box, &bounds))
                UnionRect(&area, &area, &clipped);
        }
    });
    if (!IsRectEmpty(&area)) {
        int width = area.right - area.left, height = area.bottom - area.top;
        view->sampleOrigin = {area.left, area.top};
        view->samples = std::make_unique<Picture>(width, height);
        for (int y = 0; y < height; ++y)
            memcpy(view->samples->data + size_t(y) * width * 4,
                   source->data + (size_t(y + area.top) * source->w + area.left) * 4, size_t(width) * 4);
    }
    view->marks = std::move(snapshot);
    return view;
}
void Picture::DrawMarks(Gdiplus::Graphics &graphics) {
    const auto &base = samples ? *samples : *this;
    marks.Draw(graphics, base.dc, -sampleOrigin.x, -sampleOrigin.y, base.w, base.h);
}
Picture::~Picture() {
    bitmap.reset();
    if (!dc)
        return;
    SelectObject(dc, old);
    DeleteDC(dc);
    DeleteObject(dib);
}
void Picture::LoadRgb(const void *bytes) {
    const auto *src = static_cast<const uint32_t *>(bytes);
    auto *out = reinterpret_cast<uint32_t *>(data);
    for (int i = 0; i < w * h; ++i)
        out[i] = src[i] | 0xff000000;
}
Image FromFile(const wchar_t *path) {
    Gdiplus::Bitmap file(path);
    if (file.GetLastStatus() != Gdiplus::Ok || !SafeSize(file.GetWidth(), file.GetHeight()))
        return {};
    auto result = std::make_shared<Picture>(file.GetWidth(), file.GetHeight());
    Gdiplus::Graphics g(result->bitmap.get());
    g.SetCompositingMode(Gdiplus::CompositingModeSourceCopy);
    if (g.DrawImage(&file, 0, 0, result->w, result->h) != Gdiplus::Ok)
        return {};
    return result;
}
struct Clipboard {
    ~Clipboard() { CloseClipboard(); }
};
Image Paste(HWND owner) {
    if (!OpenClipboard(owner))
        return {};
    Clipboard lock;
    auto bmp = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
    BITMAP bm{};
    if (!GetObjectW(bmp, sizeof(bm), &bm) || !SafeSize(bm.bmWidth, bm.bmHeight))
        return {};
    auto result = std::make_shared<Picture>(bm.bmWidth, bm.bmHeight);
    auto info = Format(result->w, result->h);
    if (GetDIBits(result->dc, bmp, 0, result->h, result->data, &info, DIB_RGB_COLORS) != result->h)
        return {};
    result->LoadRgb(result->data);
    return result;
}
bool Copy(HWND owner, Gdiplus::Bitmap &image) {
    HBITMAP bmp{};
    if (image.GetHBITMAP(Gdiplus::Color::White, &bmp) != Gdiplus::Ok)
        return false;
    if (OpenClipboard(owner)) {
        Clipboard lock;
        if (EmptyClipboard() && SetClipboardData(CF_BITMAP, bmp))
            return true;
    }
    DeleteObject(bmp);
    return false;
}
bool Save(Gdiplus::Bitmap &image, const wchar_t *path) {
    constexpr CLSID png{0x557cf406, 0x1a04, 0x11d3, {0x9a, 0x73, 0, 0, 0xf8, 0x1e, 0xf3, 0x2e}};
    return image.Save(path, &png) == Gdiplus::Ok;
}
} // namespace studio
