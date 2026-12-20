#pragma once
#include "ui/editor_annotations.h"
#include <psapi.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <string>
#include <string_view>
#include <vector>

namespace nskry::tests {
// Use a fresh process per workload so allocator retention cannot bias the next run.
// Measures image metadata and annotation history, not screen capture or rasterization.
inline int MeasureEditorCutsMode(std::wstring_view mode) {
    using Clock = std::chrono::steady_clock;
    const auto commit = [] {
        PROCESS_MEMORY_COUNTERS_EX info{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info)))
            return SIZE_T{};
        return info.PrivateUsage;
    };
    const bool shift = mode == L"shift";
    const bool crossing = mode == L"cross";
    const bool wide = mode == L"wide";
    const bool varied = mode == L"varied";
    const bool textMode = mode == L"text";
    if (!shift && !crossing && !wide && !varied && !textMode) return 1;

    EditorAnnotations edits(3840, 2160);
    const auto& model = edits.Model();
    auto& engine = edits.Engine();

    if (textMode) {
        for (int i = 0; i < 16; ++i) {
            engine.SetTool(ToolType::Pen);
            auto point = [&](int j) -> POINT { return {300 + j * 2, 220 + i * 24 + j / 3}; };
            engine.OnMouseDown(point(0));
            for (int j = 1; j < 1023; ++j) engine.OnMouseMove(point(j));
            engine.OnMouseUp(point(1023));
        }
        engine.SetFontSize(18);
        for (int i = 0; i < 256; ++i) {
            const LONG x = 180 + (i % 16) * 210;
            const LONG y = 140 + (i / 16) * 115;
            engine.CommitText({x, y}, {}, L"Nscry Editor Benchmark Line " + std::to_wstring(i));
        }
    } else {
        for (int i = 0; i < 64; ++i) {
            engine.SetTool(ToolType::Pen);
            auto point = [&](int j) -> POINT {
                if (shift) return {1800 + j / 2, 1300 + i + j / 4};
                return {400 + j, 300 + i + j / 2};
            };
            engine.OnMouseDown(point(0));
            for (int j = 1; j < 2047; ++j) engine.OnMouseMove(point(j));
            engine.OnMouseUp(point(2047));
            if (!wide) {
                engine.SetTool(ToolType::Rect);
                engine.OnMouseDown({2100, 1400 + i});
                engine.OnMouseUp({2700, 1730 + i});
            }
        }
        if (wide) {
            engine.SetTool(ToolType::Rect);
            // Place 256 small shapes inside the upcoming wide cut bands to exercise batch removals.
            for (int band = 0; band < 8; ++band) {
                for (int k = 0; k < 16; ++k) {
                    const LONG cx = 604 + band * 64 + (k % 4) * 8;
                    engine.OnMouseDown({cx, 180 + k * 90});
                    engine.OnMouseUp({cx + 16, 220 + k * 90});
                    const LONG ry = 404 + band * 64 + (k % 4) * 8;
                    engine.OnMouseDown({180 + k * 180, ry});
                    engine.OnMouseUp({240 + k * 180, ry + 16});
                }
            }
        }
    }

    const auto initial = commit();
    if (!initial) return 2;

    const size_t cutCount = wide ? 16 : 64;
    const int cutSpan = wide ? 64 : (varied || textMode ? 8 : 4);
    std::vector<double> times(cutCount);
    double firstCutUs = 0.0;
    for (size_t i = 0; i < cutCount; ++i) {
        const bool columns = varied ? false : (i % 2 != 0);
        int first = 32;
        if (crossing) first = columns ? 1200 : 800;
        else if (wide) first = columns ? 600 : 400;
        else if (varied) first = 320 + static_cast<int>(i) * 12;
        else if (textMode) first = columns ? (480 + static_cast<int>(i / 16) * 420)
                                           : (260 + static_cast<int>(i / 16) * 260);
        const auto start = Clock::now();
        if (!edits.Cut(columns, first, first + cutSpan, model.Crop())) return 3;
        times[i] = std::chrono::duration<double, std::micro>(Clock::now() - start).count();
        if (i == 0) firstCutUs = times[i];
    }
    const auto after = commit();
    std::sort(times.begin(), times.end());
    const int expectedW = varied ? 3840 : (3840 - static_cast<int>(cutCount / 2) * cutSpan);
    const int expectedH = varied ? (2160 - static_cast<int>(cutCount) * cutSpan)
                                 : (2160 - static_cast<int>(cutCount / 2) * cutSpan);
    const auto start = Clock::now();
    for (bool redo : {false, true}) {
        for (size_t i = 0; i < cutCount; ++i)
            if (edits.History(redo) != EditorAnnotations::Change::Cut) return 4;
        if (model.Width() != (redo ? expectedW : 3840) || model.Height() != (redo ? expectedH : 2160)) return 5;
    }
    const auto history = std::chrono::duration<double, std::milli>(Clock::now() - start).count();
    const size_t medIdx = cutCount / 2 - 1;
    const size_t p95Idx = (std::min)(cutCount - 1, (cutCount * 95) / 100);
    std::string label;
    for (wchar_t ch : mode) label.push_back(static_cast<char>(ch));
    std::cout << label << "," << (double(after) - initial) / 1048576.0
              << "," << times[medIdx] << "," << times[p95Idx] << "," << history;
    if (wide || varied || textMode) std::cout << ",firstUs=" << firstCutUs;
    std::cout << "\n";
    return 0;
}

inline int MeasureEditorCuts(bool crossing) {
    return MeasureEditorCutsMode(crossing ? L"cross" : L"shift");
}
} // namespace nskry::tests
