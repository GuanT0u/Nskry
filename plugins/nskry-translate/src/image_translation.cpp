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


struct PixelSize { int width{}, height{}; };

constexpr UINT TextFlags = DT_NOPREFIX | DT_WORDBREAK | DT_EDITCONTROL;
constexpr UINT SingleLineFlags = DT_NOPREFIX | DT_SINGLELINE;

HFONT TranslationFont(int height, int width = 0) {
    return CreateFontW(-height, width, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                       OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY,
                       DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
}

using Font = std::unique_ptr<std::remove_pointer_t<HFONT>, decltype(&DeleteObject)>;

bool MeasureText(HDC dc, std::wstring_view text, const RECT& box, UINT flags, RECT& measured) {
    measured = {0, 0, box.right - box.left, 0};
    return DrawTextW(dc, text.data(), static_cast<int>(text.size()), &measured, flags | DT_CALCRECT) &&
           measured.right <= box.right - box.left && measured.bottom <= box.bottom - box.top;
}

bool IsEnglishFromChinese(const ImageTextSpan& span, std::wstring_view text) {
    return !span.vertical && std::any_of(span.text.begin(), span.text.end(), [](wchar_t c) {
        return c >= 0x3400 && c <= 0x9fff;
    }) && std::any_of(text.begin(), text.end(), [](wchar_t c) {
        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z');
    });
}

struct TextLayout {
    RECT bounds{};
    int fontHeight{}, fontWidth{}, textHeight{};
    UINT flags{TextFlags};
};

TextLayout FitText(HDC dc, std::wstring_view text, RECT box, UINT flags, int maxHeight, int minHeight,
                   bool allowCondensed) {
    for (int height = maxHeight; height >= minHeight; --height) {
        Font normal(TranslationFont(height), DeleteObject);
        if (!normal) return {};
        const auto initial = SelectObject(dc, normal.get());
        if (!initial || initial == HGDI_ERROR) return {};
        RECT measured{};
        if (MeasureText(dc, text, box, flags, measured)) {
            SelectObject(dc, initial);
            if (flags == SingleLineFlags) box.right = box.left + measured.right;
            return {box, height, 0, int(measured.bottom), flags};
        }
        TEXTMETRICW metrics{};
        GetTextMetricsW(dc, &metrics);
        SelectObject(dc, initial);
        if (!allowCondensed || metrics.tmAveCharWidth < 5) continue;
        const int width = MulDiv(metrics.tmAveCharWidth, 86, 100);
        Font condensed(TranslationFont(height, width), DeleteObject);
        if (!condensed) continue;
        SelectObject(dc, condensed.get());
        const bool fits = MeasureText(dc, text, box, flags, measured);
        SelectObject(dc, initial);
        if (fits) {
            if (flags == SingleLineFlags) box.right = box.left + measured.right;
            return {box, height, width, int(measured.bottom), flags};
        }
    }
    return {};
}

RECT AvailableArea(const std::vector<Pixel>& pixels, PixelSize size, const std::vector<RECT>& occupied,
                   size_t index, RECT box, COLORREF background) {
    const auto clear = [&](const RECT& strip) {
        for (int y = strip.top; y < strip.bottom; ++y) {
            for (int x = strip.left; x < strip.right; ++x) {
                const auto pixel = pixels[size_t(y) * size.width + x];
                if (std::abs(int(BYTE(pixel >> 16)) - GetRValue(background)) > 10 ||
                    std::abs(int(BYTE(pixel >> 8)) - GetGValue(background)) > 10 ||
                    std::abs(int(BYTE(pixel)) - GetBValue(background)) > 10) return false;
            }
        }
        return true;
    };
    const int lineHeight = box.bottom - box.top;
    LONG right = size.width;
    for (size_t i = 0; i < occupied.size(); ++i) {
        const auto& neighbor = occupied[i];
        if (i != index && neighbor.top < box.bottom && neighbor.bottom > box.top && neighbor.right > box.right)
            right = (std::min)(right, neighbor.left);
    }
    while (box.right < right && clear({box.right, box.top, box.right + 1, box.bottom})) ++box.right;
    LONG bottom = (std::min)(size.height, int(box.bottom) + lineHeight * 3 / 2);
    for (size_t i = 0; i < occupied.size(); ++i) {
        const auto& neighbor = occupied[i];
        if (i != index && neighbor.left < box.right && neighbor.right > box.left && neighbor.bottom > box.bottom)
            bottom = (std::min)(bottom, neighbor.top);
    }
    while (box.bottom < bottom && clear({box.left, box.bottom, box.right, box.bottom + 1})) ++box.bottom;
    return box;
}

TextLayout ReflowEnglish(HDC dc, std::wstring_view text, RECT original, RECT available, int readableHeight) {
    const int height = original.bottom - original.top;
    const int maximum = (std::min)(height, 160);
    const int minimum = (std::max)(readableHeight, height * 2 / 3);
    if (auto line = FitText(dc, text, available, SingleLineFlags, maximum, minimum, true); line.fontHeight)
        return line;
    if (auto wrapped = FitText(dc, text, available, TextFlags, maximum, minimum, true); wrapped.fontHeight)
        return wrapped;
    const auto single = FitText(dc, text, available, SingleLineFlags, (std::min)(maximum, minimum - 1), 1, true);
    const auto wrapped = FitText(dc, text, available, TextFlags, (std::min)(maximum, minimum - 1), 1, true);
    return single.fontHeight >= wrapped.fontHeight ? single : wrapped;
}

COLORREF Foreground(COLORREF background) {
    const int light = (299 * GetRValue(background) + 587 * GetGValue(background) + 114 * GetBValue(background)) / 1000;
    return light >= 145 ? RGB(0, 0, 0) : RGB(255, 255, 255);
}

void DrawSpan(HDC dc, const ImageTextSpan& span, TextLayout layout, std::wstring_view text, COLORREF background) {
    const int saved = SaveDC(dc);
    if (!saved) return;
    const RECT& box = span.bounds;
    RECT clip{};
    UnionRect(&clip, &box, &layout.bounds);
    IntersectClipRect(dc, clip.left, clip.top, clip.right, clip.bottom);
    SetDCBrushColor(dc, background);
    FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetTextColor(dc, Foreground(background));
    SetBkMode(dc, TRANSPARENT);
    if (span.vertical && SetGraphicsMode(dc, GM_ADVANCED)) {
        const XFORM rotation{0, 1, -1, 0, float(box.right), float(box.top)};
        if (SetWorldTransform(dc, &rotation))
            layout.bounds = {0, 0, box.bottom - box.top, box.right - box.left};
    }
    if (!layout.fontHeight) {
        const RECT bounds = layout.bounds;
        layout = FitText(dc, text, bounds, TextFlags, (std::min)(int(bounds.bottom - bounds.top), 160), 1, false);
        if (!layout.fontHeight) layout = {bounds, 1};
    }
    if (Font font(TranslationFont(layout.fontHeight, layout.fontWidth), DeleteObject); font) {
        SelectObject(dc, font.get());
        RECT textBox = layout.bounds;
        const int sourceHeight = span.vertical ? box.right - box.left : box.bottom - box.top;
        textBox.top += (std::max)(0, sourceHeight - layout.textHeight) / 2;
        DrawTextW(dc, text.data(), static_cast<int>(text.size()), &textBox, layout.flags);
        RestoreDC(dc, saved);
        return;
    }
    RestoreDC(dc, saved);
}

TranslationBitmap ComposeAdjacent(HDC dc, const std::vector<std::wstring_view>& text, int width,
                                  int fontHeight, COLORREF background) {
    const int padding = fontHeight;
    const int textWidth = width - padding * 2;
    if (textWidth < fontHeight * 4) return {};
    const int saved = SaveDC(dc);
    if (!saved) return {};
    Font font(TranslationFont(fontHeight), DeleteObject);
    if (!font) {
        RestoreDC(dc, saved);
        return {};
    }
    SelectObject(dc, font.get());
    TEXTMETRICW metric{};
    GetTextMetricsW(dc, &metric);
    const int lineHeight = metric.tmHeight + (std::max)(2, fontHeight / 6);
    std::vector<std::pair<std::wstring_view, int>> rows;
    int y = padding;
    for (auto paragraph : text) {
        while (!paragraph.empty()) {
            int count{};
            SIZE extent{};
            if (!GetTextExtentExPointW(dc, paragraph.data(), static_cast<int>(paragraph.size()), textWidth,
                                       &count, nullptr, &extent)) {
                RestoreDC(dc, saved);
                return {};
            }
            size_t end = (std::max)(1, count);
            if (end < paragraph.size() && paragraph[end] != L' ') {
                const auto space = paragraph.substr(0, end).find_last_of(L" \t");
                if (space != paragraph.npos && space > 0) end = space;
            }
            if (end < paragraph.size() && IS_LOW_SURROGATE(paragraph[end]))
                end = end == 1 ? end + 1 : end - 1;
            rows.emplace_back(paragraph.substr(0, end), y);
            y += lineHeight;
            const auto next = paragraph.find_first_not_of(L" \t", end);
            if (next == paragraph.npos) break;
            paragraph.remove_prefix(next);
        }
        y += fontHeight / 3;
    }
    const int height = y + padding;
    if (int64_t(width) * height > 12'000'000) {
        RestoreDC(dc, saved);
        return {};
    }
    BITMAPINFO format{};
    format.bmiHeader = {sizeof(BITMAPINFOHEADER), width, -height, 1, 32, BI_RGB};
    void* bits{};
    TranslationBitmap bitmap(CreateDIBSection(dc, &format, DIB_RGB_COLORS, &bits, nullptr, 0),
        [](void* handle) { if (handle) DeleteObject(handle); });
    const auto previous = bitmap ? SelectObject(dc, bitmap.get()) : nullptr;
    if (previous && previous != HGDI_ERROR) {
        const RECT box{0, 0, width, height};
        SetDCBrushColor(dc, background);
        FillRect(dc, &box, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        SetTextColor(dc, Foreground(background));
        SetBkMode(dc, TRANSPARENT);
        for (const auto& [line, top] : rows)
            TextOutW(dc, padding, top, line.data(), static_cast<int>(line.size()));
        GdiFlush();
    } else bitmap.reset();
    RestoreDC(dc, saved);
    return bitmap;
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
    AdjacentTranslation adjacent;
    return RenderImageTranslation(original, spans, translated, adjacent);
}

TranslationBitmap RenderImageTranslation(HBITMAP original, const std::vector<ImageTextSpan>& spans,
                                         std::wstring_view translated, AdjacentTranslation& adjacent) {
    adjacent.image.reset();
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
    std::vector<RECT> occupied;
    occupied.reserve(spans.size());
    for (const auto& span : spans) occupied.push_back(span.bounds);
    bool needsAdjacent = false;
    const PixelSize size{int(source.bmWidth), int(source.bmHeight)};
    COLORREF adjacentBackground{};
    for (size_t i = 0; i < spans.size(); ++i) {
        const auto& span = spans[i];
        const auto background = Background(pixels, size.width, size.height, span.bounds);
        TextLayout layout{span.bounds};
        if (IsEnglishFromChinese(span, lines[i])) {
            const auto available = AvailableArea(pixels, size, occupied, i, span.bounds, background);
            const int minimum = adjacent.readableHeight > 0 ? adjacent.readableHeight : 1;
            layout = ReflowEnglish(dc, lines[i], span.bounds, available, minimum);
            if (layout.fontHeight) {
                layout.bounds.bottom = (std::max)(span.bounds.bottom, span.bounds.top + layout.textHeight);
                UnionRect(&occupied[i], &span.bounds, &layout.bounds);
            } else {
                layout.bounds = span.bounds;
            }
            if (layout.fontHeight < minimum && !needsAdjacent) {
                needsAdjacent = true;
                adjacentBackground = background;
            }
        }
        DrawSpan(dc, span, layout, lines[i], background);
    }
    GdiFlush();
    SelectObject(dc, oldBitmap);
    if (needsAdjacent && adjacent.width > 0 && adjacent.readableHeight > 0)
        adjacent.image = ComposeAdjacent(dc, lines, adjacent.width, adjacent.readableHeight * 4 / 3, adjacentBackground);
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
