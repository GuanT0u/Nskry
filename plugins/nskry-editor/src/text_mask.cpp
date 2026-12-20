#include "effects.h"
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

namespace studio {
TextAreas RecognizeTextAreas(const Picture &image, RECT area, const std::atomic_bool *cancel) {
    using namespace winrt::Windows;
    using namespace Graphics::Imaging;
    using Media::Ocr::OcrEngine;
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
        struct Apartment {
            ~Apartment() { winrt::uninit_apartment(); }
        } apartment;
        auto engine = OcrEngine::TryCreateFromUserProfileLanguages();
        if (!engine)
            return {};
        RECT bounds{0, 0, image.w, image.h};
        if (!IntersectRect(&area, &bounds, &area))
            return {};
        int w = area.right - area.left, h = area.bottom - area.top;
        const auto limit = int(OcrEngine::MaxImageDimension());
        if (w > limit || h > limit)
            return {};
        Storage::Streams::Buffer bytes(w * h * 4);
        bytes.Length(w * h * 4);
        auto dst = bytes.data();
        for (int y = 0; y < h; ++y)
            memcpy(dst + y * w * 4, image.data + ((y + area.top) * image.w + area.left) * 4, w * 4);
        auto bmp =
            SoftwareBitmap::CreateCopyFromBuffer(bytes, BitmapPixelFormat::Bgra8, w, h, BitmapAlphaMode::Ignore);
        auto operation = engine.RecognizeAsync(bmp);
        auto start = GetTickCount64();
        while (operation.Status() == Foundation::AsyncStatus::Started) {
            if ((cancel && cancel->load()) || GetTickCount64() - start > 12000) {
                operation.Cancel();
                return {};
            }
            Sleep(15);
        }
        auto result = operation.GetResults();
        TextAreas areas{{}, true};
        for (auto line : result.Lines())
            for (auto word : line.Words()) {
                auto b = word.BoundingRect();
                // Word boxes can omit ascenders and descenders even on clean samples.
                const int dx = std::max(3, int(std::ceil(b.Height * .13f)));
                const int dy = std::max(4, int(std::ceil(b.Height * .26f)));
                RECT box{area.left + LONG(b.X) - dx, area.top + LONG(b.Y) - dy,
                         area.left + LONG(std::ceil(b.X + b.Width)) + dx,
                         area.top + LONG(std::ceil(b.Y + b.Height)) + dy};
                if (IntersectRect(&box, &box, &area))
                    areas.boxes.push_back(box);
            }
        return areas;
    } catch (...) {
        return {};
    }
}
} // namespace studio
