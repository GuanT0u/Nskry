#include "image_translation.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <limits>

namespace nskry::translate {
namespace {
using Pixel = uint32_t;
COLORREF Background(const std::vector<Pixel>& pixels, int width, int height, const RECT& bounds) {
    std::array<std::array<unsigned, 256>, 3> channels{};
    unsigned count = 0;
    const auto sample = [&](int x, int y) {
        const Pixel pixel = pixels[size_t(y) * width + x];
        ++channels[0][BYTE(pixel >> 16)];
        ++channels[1][BYTE(pixel >> 8)];
        ++channels[2][BYTE(pixel)];
        ++count;
    };
    const int stepX = (std::max)(1L, (bounds.right - bounds.left) / 48);
    const int stepY = (std::max)(1L, (bounds.bottom - bounds.top) / 48);
    for (int y = bounds.top; y < bounds.bottom; y += stepY) {
        if (bounds.left > 0) sample(bounds.left - 1, y);
        if (bounds.right < width) sample(bounds.right, y);
    }
    for (int x = bounds.left; x < bounds.right; x += stepX) {
        if (bounds.top > 0) sample(x, bounds.top - 1);
        if (bounds.bottom < height) sample(x, bounds.bottom);
    }
    if (!count) {
        for (int x = bounds.left; x < bounds.right; x += stepX) {
            sample(x, bounds.top);
            sample(x, bounds.bottom - 1);
        }
    }
    const auto median = [count](const auto& channel) {
        unsigned total = 0;
        for (unsigned i = 0; i < channel.size(); ++i) {
            total += channel[i];
            if (total > count / 2) return i;
        }
        return 0u;
    };
    return RGB(median(channels[0]), median(channels[1]), median(channels[2]));
}

void DrawSpan(HDC dc, const ImageTextSpan& span, std::wstring_view text, COLORREF background) {
    const int saved = SaveDC(dc);
    if (!saved) return;
    const RECT& box = span.bounds;
    IntersectClipRect(dc, box.left, box.top, box.right, box.bottom);
    SetDCBrushColor(dc, background);
    FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    const int light = (299 * GetRValue(background) + 587 * GetGValue(background) + 114 * GetBValue(background)) / 1000;
    SetTextColor(dc, light >= 145 ? RGB(0, 0, 0) : RGB(255, 255, 255));
    SetBkMode(dc, TRANSPARENT);
    RECT textBox = box;
    if (span.vertical && SetGraphicsMode(dc, GM_ADVANCED)) {
        const XFORM rotation{0, 1, -1, 0, float(box.right), float(box.top)};
        if (SetWorldTransform(dc, &rotation))
            textBox = {0, 0, box.bottom - box.top, box.right - box.left};
    }
    const int height = textBox.bottom - textBox.top;
    const int width = textBox.right - textBox.left;
    const auto size = static_cast<int>(text.size());
    // Fit within the original text box. Keep each visual row and column in place.
    for (int fontHeight = (std::min)(height, 160); fontHeight >= 1; --fontHeight) {
        const HFONT font = CreateFontW(-fontHeight, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                      OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                                      DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
        if (!font) break;
        const auto previous = SelectObject(dc, font);
        constexpr UINT flags = DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL;
        RECT measured{0, 0, width, 0};
        DrawTextW(dc, text.data(), size, &measured, flags | DT_CALCRECT);
        const bool fits = measured.right <= width && measured.bottom <= height;
        if (fits || fontHeight == 1) {
            if (fits) textBox.top += (height - measured.bottom) / 2;
            DrawTextW(dc, text.data(), size, &textBox, flags);
        }
        SelectObject(dc, previous);
        DeleteObject(font);
        if (fits) break;
    }
    RestoreDC(dc, saved);
}
} // namespace

std::vector<ImageTextSpan> ImageTextSpans(const NskryOcrLayoutV1& layout, int width, int height) {
    struct Range {
        uint32_t begin = (std::numeric_limits<uint32_t>::max)();
        uint32_t end{};
        uint32_t words{};
    };
    std::vector<Range> ranges(layout.lineCount);
    for (uint32_t i = 0; i < layout.wordCount; ++i) {
        const auto& word = layout.words[i];
        auto& range = ranges[word.line];
        range.begin = (std::min)(range.begin, word.offset);
        range.end = (std::max)(range.end, word.offset + word.length);
        ++range.words;
    }
    const RECT image{0, 0, width, height};
    std::vector<ImageTextSpan> spans;
    const std::wstring_view text(layout.text, layout.length);
    for (uint32_t i = 0; i < layout.lineCount; ++i) {
        const auto& range = ranges[i];
        RECT bounds{};
        if (!range.words || !IntersectRect(&bounds, &layout.lines[i], &image)) continue;
        const auto source = text.substr(range.begin, range.end - range.begin);
        if (source.find_first_not_of(L" \t\r\n") == source.npos ||
            source.find_first_of(L"\r\n") != source.npos) continue;
        const bool vertical = range.words > 1 && (bounds.bottom - bounds.top) > 1.55 * (bounds.right - bounds.left);
        spans.push_back({bounds, std::wstring(source), vertical});
    }
    return spans;
}

std::wstring JoinImageText(const std::vector<ImageTextSpan>& spans) {
    std::wstring text;
    for (const auto& span : spans) {
        if (!text.empty()) text += L"\r\n";
        text += span.text;
    }
    return text;
}

TranslationBitmap RenderImageTranslation(HBITMAP original, const std::vector<ImageTextSpan>& spans,
                                         std::wstring_view translated) {
    std::vector<std::wstring_view> lines;
    for (size_t start = 0; start < translated.size();) {
        const size_t end = translated.find_first_of(L"\r\n", start);
        auto line = translated.substr(start, end == translated.npos ? end : end - start);
        if (line.find_first_not_of(L" \t") == line.npos) return {};
        lines.push_back(line);
        if (end == translated.npos) break;
        start = end + (translated[end] == L'\r' && end + 1 < translated.size() && translated[end + 1] == L'\n' ? 2 : 1);
    }
    if (spans.empty() || lines.size() != spans.size()) return {};
    BITMAP source{};
    if (!GetObjectW(original, sizeof(source), &source) || source.bmWidth <= 0 || source.bmHeight <= 0) return {};
    BITMAPINFO format{};
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = source.bmWidth;
    format.bmiHeader.biHeight = -source.bmHeight;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    std::vector<Pixel> pixels(size_t(source.bmWidth) * source.bmHeight);
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc) return {};
    const std::unique_ptr<std::remove_pointer_t<HDC>, decltype(&DeleteDC)> device(dc, DeleteDC);
    if (GetDIBits(dc, original, 0, source.bmHeight, pixels.data(), &format, DIB_RGB_COLORS) != source.bmHeight)
        return {};
    void* destination{};
    TranslationBitmap bitmap(CreateDIBSection(dc, &format, DIB_RGB_COLORS, &destination, nullptr, 0),
        [](void* handle) { if (handle) DeleteObject(handle); });
    if (!bitmap) return {};
    const auto oldBitmap = SelectObject(dc, static_cast<HBITMAP>(bitmap.get()));
    if (!oldBitmap || oldBitmap == HGDI_ERROR) return {};
    std::memcpy(destination, pixels.data(), pixels.size() * sizeof(Pixel));
    for (size_t i = 0; i < spans.size(); ++i) {
        const auto& span = spans[i];
        DrawSpan(dc, span, lines[i], Background(pixels, source.bmWidth, source.bmHeight, span.bounds));
    }
    GdiFlush();
    SelectObject(dc, oldBitmap);
    return bitmap;
}

void DrawImageTranslation(HDC dc, HBITMAP image, const RECT& canvas) {
    BITMAP source{};
    if (IsRectEmpty(&canvas) || !GetObjectW(image, sizeof(source), &source) ||
        source.bmWidth <= 0 || source.bmHeight <= 0) return;
    const double scale = (std::min)({1.0, double(canvas.right - canvas.left) / source.bmWidth,
                                   double(canvas.bottom - canvas.top) / source.bmHeight});
    const int width = (std::max)(1, int(source.bmWidth * scale));
    const int height = (std::max)(1, int(source.bmHeight * scale));
    const int x = (canvas.left + canvas.right - width) / 2;
    const int y = (canvas.top + canvas.bottom - height) / 2;
    if (const HDC input = CreateCompatibleDC(dc)) {
        const auto oldBitmap = SelectObject(input, image);
        if (oldBitmap && oldBitmap != HGDI_ERROR) {
            SetStretchBltMode(dc, HALFTONE);
            SetBrushOrgEx(dc, 0, 0, nullptr);
            StretchBlt(dc, x, y, width, height, input, 0, 0, source.bmWidth, source.bmHeight, SRCCOPY);
            SelectObject(input, oldBitmap);
        }
        DeleteDC(input);
    }
}
} // namespace nskry::translate
