#pragma once
#include <windows.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace nskry {

inline constexpr std::array<SIZE, 8> SelectionRatios{{{1,1}, {16,9}, {4,3}, {2,1}, {0,0}, {1,2}, {3,4}, {9,16}}};

inline constexpr int FreeRatioIndex = 4;
static_assert(!SelectionRatios[FreeRatioIndex].cx);

inline constexpr int NextSelectionRatio(int current, int step) {
    const int count = static_cast<int>(SelectionRatios.size());
    return current < 0 ? 0 : (current + count + step) % count;
}

inline std::wstring RatioLabel(SIZE ratio) {
    return std::to_wstring(ratio.cx) + L":" + std::to_wstring(ratio.cy);
}

inline RECT FitSelectionRatio(POINT anchor, POINT endpoint, SIZE ratio, SIZE viewport, bool useWidth = false,
                              bool useHeight = false) {
    const auto dx = endpoint.x - anchor.x, dy = endpoint.y - anchor.y;
    const auto width = std::abs(dx), height = std::abs(dy);
    if ((!width && !height) || ratio.cx <= 0 || ratio.cy <= 0)
        return { (std::min)(anchor.x, endpoint.x), (std::min)(anchor.y, endpoint.y),
                 (std::max)(anchor.x, endpoint.x), (std::max)(anchor.y, endpoint.y) };
    const double scaleX = double(width) / ratio.cx, scaleY = double(height) / ratio.cy;
    const bool useX = useWidth || (!useHeight && scaleX >= scaleY);
    const auto availableX = dx < 0 ? anchor.x : viewport.cx - anchor.x;
    const auto availableY = dy < 0 ? anchor.y : viewport.cy - anchor.y;
    const double scale = (std::min)({useX ? scaleX : scaleY, double(availableX) / ratio.cx, double(availableY) / ratio.cy});
    const auto w = std::clamp<LONG>(std::lround(scale * ratio.cx), 0, availableX);
    const auto h = std::clamp<LONG>(std::lround(scale * ratio.cy), 0, availableY);
    return {dx < 0 ? anchor.x - w : anchor.x, dy < 0 ? anchor.y - h : anchor.y,
            dx < 0 ? anchor.x : anchor.x + w, dy < 0 ? anchor.y : anchor.y + h};
}
} // namespace nskry
