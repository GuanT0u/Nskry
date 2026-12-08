#pragma once

#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>

namespace nskry {
// Prefer a full-size preview above the anchor. If the image is larger than
// every free area, keep its pixel size and use the largest available viewport.
inline RECT PlaceAdjacentPreview(const RECT& work, const RECT& anchor, SIZE image, int gap, int minHeight) {
    const std::array<RECT, 4> slots{{
        {work.left, work.top, work.right, (std::min)(work.bottom, anchor.top - gap)},
        {work.left, (std::max)(work.top, anchor.bottom + gap), work.right, work.bottom},
        {(std::max)(work.left, anchor.right + gap), work.top, work.right, work.bottom},
        {work.left, work.top, (std::min)(work.right, anchor.left - gap), work.bottom},
    }};
    RECT result{};
    int64_t bestArea{};
    for (size_t i = 0; i < slots.size(); ++i) {
        const auto& slot = slots[i];
        const LONG width = (std::min)(image.cx, slot.right - slot.left);
        const LONG height = (std::min)(image.cy, slot.bottom - slot.top);
        const auto area = int64_t(width) * height;
        if (width < (std::min)(image.cx, LONG(minHeight * 4)) ||
            height < (std::min)(image.cy, LONG(minHeight)) || area <= bestArea) continue;
        const LONG x = i < 2 ? std::clamp(anchor.left, slot.left, slot.right - width)
                            : i == 2 ? slot.left : slot.right - width;
        const LONG y = i == 0 ? slot.bottom - height : i == 1 ? slot.top
                           : std::clamp(anchor.top, slot.top, slot.bottom - height);
        result = {x, y, x + width, y + height};
        bestArea = area;
        if (width == image.cx && height == image.cy) break;
    }
    return result;
}
} // namespace nskry
