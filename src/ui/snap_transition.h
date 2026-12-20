#pragma once
#include <windows.h>
#include <cmath>

namespace nskry {
// The actual capture bounds always belong to SelectionWindow.
struct SnapTransition {
    static constexpr UINT DurationMs = 140;
    RECT from{};
    ULONGLONG started{};
    bool running{};

    RECT Sample(RECT target, ULONGLONG now) const {
        if (!running || now - started >= DurationMs) return target;
        const double remaining = 1.0 - double(now - started) / DurationMs;
        const auto edge = [remaining](LONG a, LONG b) {
            return b + std::lround((a - b) * remaining * remaining * remaining);
        };
        return {edge(from.left, target.left), edge(from.top, target.top),
                edge(from.right, target.right), edge(from.bottom, target.bottom)};
    }
};
} // namespace nskry
