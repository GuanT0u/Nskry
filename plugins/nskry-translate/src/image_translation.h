#pragma once
#include "nskry_ocr_layout.h"
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace nskry::translate {
using TranslationBitmap = std::shared_ptr<void>;

struct ImageTextSpan {
    RECT bounds{};
    std::wstring text;
    bool vertical{};
};

std::vector<ImageTextSpan> ImageTextSpans(const NskryOcrLayoutV1& layout, int width, int height);
std::wstring JoinImageText(const std::vector<ImageTextSpan>& spans);
TranslationBitmap RenderImageTranslation(HBITMAP original, const std::vector<ImageTextSpan>& spans,
                                         std::wstring_view translated);
void DrawImageTranslation(HDC dc, HBITMAP image, const RECT& canvas);
} // namespace nskry::translate
