#pragma once
#include "transfer.h"
#include <objidl.h>
#include "ui/annotation/annotation_engine.h"

namespace studio {
struct Picture {
    const int w, h;
    HDC dc{};
    HBITMAP dib{};
    HGDIOBJ old{};
    BYTE *data{};
    std::unique_ptr<Gdiplus::Bitmap> bitmap;
    nskry::AnnotationEngine marks;
    Picture(int width, int height);
    // Private drawing state over immutable pixels. No GDI handles cross threads.
    static std::shared_ptr<Picture> WorkerView(const std::shared_ptr<Picture> &source,
                                               nskry::AnnotationEngine snapshot);
    void DrawMarks(Gdiplus::Graphics &graphics);
    ~Picture();
    Picture(const Picture &) = delete;
    void LoadRgb(const void *bytes);

  private:
    explicit Picture(const std::shared_ptr<Picture> &source);
    std::shared_ptr<const Picture> owner;
    std::unique_ptr<Picture> samples;
    POINT sampleOrigin{};
};
using Image = std::shared_ptr<Picture>;
Image FromFile(const wchar_t *path);
Image Paste(HWND owner);
bool Copy(HWND owner, Gdiplus::Bitmap &image);
bool Save(Gdiplus::Bitmap &image, const wchar_t *path);
} // namespace studio
