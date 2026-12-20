#pragma once
#include "ui/long_image_crop_window.h"
#include "../plugins/nskry-scroll/src/scroll_composite.h"
#include "../plugins/nskry-scroll/src/scroll_local_match.h"
#include "../plugins/nskry-scroll/src/scroll_orientation.h"
#include "../plugins/nskry-scroll/src/scroll_sampler.h"
#include <psapi.h>
#include <algorithm>
#include <chrono>
#include <cstring>
#include <iomanip>
#include <iostream>
#include <numeric>
#include <string>
#include <vector>

namespace nskry::tests {

struct MemSnapshot {
    double privateMiB{};
    double peakCommitMiB{};
    double workingSetMiB{};
    double peakWorkingSetMiB{};
};

inline MemSnapshot QueryMemory() {
    PROCESS_MEMORY_COUNTERS_EX info{};
    if (!::GetProcessMemoryInfo(::GetCurrentProcess(),
                                reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info)))
        return {};
    constexpr double kMiB = 1048576.0;
    return {
        double(info.PrivateUsage) / kMiB,
        double(info.PeakPagefileUsage) / kMiB,
        double(info.WorkingSetSize) / kMiB,
        double(info.PeakWorkingSetSize) / kMiB
    };
}

struct DistStats {
    double median{};
    double p95{};
    double total{};
};

inline DistStats ComputeStats(std::vector<double> samples) {
    if (samples.empty()) return {};
    const double sum = std::accumulate(samples.begin(), samples.end(), 0.0);
    std::sort(samples.begin(), samples.end());
    const size_t n = samples.size();
    const size_t med = (n - 1) / 2;
    const size_t p95 = (std::min)(n - 1, (n * 95) / 100);
    return {samples[med], samples[p95], sum};
}

inline HBITMAP CreateSyntheticScreenshotDdb(int width, int height) {
    std::vector<uint32_t> pixels(size_t(width) * height);
    uint32_t seed = 0x9E3779B9u;
    for (int y = 0; y < height; ++y) {
        auto* row = pixels.data() + size_t(y) * width;
        const uint32_t band = (y / 48) % 2 ? 0x00F5F7FAu : 0x00E8EEF5u;
        for (int x = 0; x < width; ++x) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            const bool glyph = (y % 28 >= 6 && y % 28 <= 20) && ((x + (y / 28) * 37) % 19 < 11);
            row[x] = glyph ? (0x00243040u ^ (seed & 0x000F0F0Fu)) : band;
        }
    }
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC screen = ::GetDC(nullptr);
    HBITMAP ddb = ::CreateCompatibleBitmap(screen, width, height);
    if (ddb) {
        ::SetDIBits(screen, ddb, 0, height, pixels.data(), &bmi, DIB_RGB_COLORS);
    }
    ::ReleaseDC(nullptr, screen);
    return ddb;
}

// Scroll stage helpers matching plugins/nskry-scroll/src/nskry_scroll.cpp
namespace scroll_probe {
using namespace nskry::scroll;
constexpr size_t kMaxStitchedBytes = 192ull * 1024 * 1024;

inline bool ReadBitmapBaseline(HBITMAP bitmap, Frame& frame) {
    BITMAP info{};
    if (!bitmap || !::GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0) return false;
    size_t count = 0;
    if (!PixelCount(info.bmWidth, info.bmHeight, count)) return false;
    Frame result; result.width = info.bmWidth; result.height = info.bmHeight; result.pixels.resize(count);
    BITMAPINFO bmi{}; bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER); bmi.bmiHeader.biWidth = result.width;
    bmi.bmiHeader.biHeight = -result.height; bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    HDC dc = ::GetDC(nullptr); if (!dc) return false;
    const int rows = ::GetDIBits(dc, bitmap, 0, result.height, result.pixels.data(), &bmi, DIB_RGB_COLORS);
    ::ReleaseDC(nullptr, dc);
    if (rows != result.height) return false;
    frame = std::move(result); return true;
}

inline bool CaptureScreenBaseline(const RECT& region, Frame& frame) {
    const int width = region.right - region.left, height = region.bottom - region.top;
    size_t count = 0; if (width < 32 || height < 32 || !PixelCount(width, height, count)) return false;
    HDC screen = ::GetDC(nullptr); if (!screen) return false;
    HDC memory = ::CreateCompatibleDC(screen); if (!memory) { ::ReleaseDC(nullptr, screen); return false; }
    HBITMAP bitmap = ::CreateCompatibleBitmap(screen, width, height);
    if (!bitmap) { ::DeleteDC(memory); ::ReleaseDC(nullptr, screen); return false; }
    HGDIOBJ old = ::SelectObject(memory, bitmap);
    if (!old || old == HGDI_ERROR) { ::DeleteObject(bitmap); ::DeleteDC(memory); ::ReleaseDC(nullptr, screen); return false; }
    const bool copied = ::BitBlt(memory, 0, 0, width, height, screen, region.left, region.top, SRCCOPY | CAPTUREBLT) != FALSE;
    ::SelectObject(memory, old); ::DeleteDC(memory); ::ReleaseDC(nullptr, screen);
    bool read = copied && ReadBitmapBaseline(bitmap, frame);
    ::DeleteObject(bitmap);
    return read;
}

inline HBITMAP MakeBitmapBaseline(const Frame& frame, ScrollAxis axis) {
    if (!ValidFrame(frame, kMaxStitchedBytes)) return nullptr;
    BITMAPINFO bmi{}; bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = axis == ScrollAxis::Horizontal ? frame.height : frame.width;
    bmi.bmiHeader.biHeight = -(axis == ScrollAxis::Horizontal ? frame.width : frame.height);
    bmi.bmiHeader.biPlanes = 1; bmi.bmiHeader.biBitCount = 32; bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr; HBITMAP bitmap = ::CreateDIBSection(nullptr, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bitmap || !bits) { if (bitmap) ::DeleteObject(bitmap); return nullptr; }
    if (axis == ScrollAxis::Horizontal)
        TransposePixels(frame, static_cast<unsigned int*>(bits));
    else
        std::memcpy(bits, frame.pixels.data(), frame.pixels.size() * sizeof(unsigned int));
    return bitmap;
}

inline void PaintPreviewCurrent(HDC dc, RECT preview, const Frame& stitched, ScrollAxis axis,
                                 std::vector<unsigned int>& previewPixels) {
    RECT drawn{};
    PaintStitchedPreview(dc, preview, stitched, axis, previewPixels, drawn);
    ::GdiFlush();
}
} // namespace scroll_probe

inline int MeasureScrollStages() {
    using Clock = std::chrono::steady_clock;
    using namespace nskry::scroll;
    using namespace scroll_probe;

    constexpr int kViewW = 1280, kViewH = 960;
    constexpr int kDocH = 6400, kDocW = 6400;

    // Build deterministic textured document for vertical & horizontal scroll feeds.
    auto makeDoc = [](int w, int h) {
        Frame doc{w, h, std::vector<unsigned int>(size_t(w) * h)};
        uint32_t seed = 0x12345678u;
        for (int y = 0; y < h; ++y) {
            const int lineIdx = y / 28;
            for (int x = 0; x < w; ++x) {
                seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5;
                const unsigned cellHash = (unsigned(lineIdx) * 1315423911u) ^ (unsigned(x / 9) * 2654435761u);
                const bool gap = ((cellHash >> 5) & 7) == 0 || ((x / 180 + lineIdx) % 7 == 0 && (x % 180) > 130);
                const bool text = (y % 28 >= 6 && y % 28 <= 21) && !gap && ((cellHash & 7) < 5);
                const uint32_t ink = 0x101820u + ((cellHash & 0x7F) << 16) + (((cellHash >> 7) & 0x7F) << 8) + ((seed & 0x3F));
                doc.pixels[size_t(y) * w + x] = text ? ink : ((y / 112 + lineIdx % 3) % 2 ? 0xFAFBFDu : 0xECEFF4u);
            }
        }
        return doc;
    };
    const Frame vDoc = makeDoc(kViewW, kDocH);
    const Frame hDoc = makeDoc(kDocW, kViewH);

    auto sliceV = [&](int top) {
        Frame f{kViewW, kViewH, std::vector<unsigned int>(size_t(kViewW) * kViewH)};
        std::memcpy(f.pixels.data(), vDoc.pixels.data() + size_t(top) * kViewW, f.pixels.size() * sizeof(unsigned int));
        return f;
    };
    auto sliceH = [&](int left) {
        Frame f{kViewW, kViewH, std::vector<unsigned int>(size_t(kViewW) * kViewH)};
        for (int y = 0; y < kViewH; ++y)
            std::memcpy(f.pixels.data() + size_t(y) * kViewW,
                        hDoc.pixels.data() + size_t(y) * kDocW + left, size_t(kViewW) * sizeof(unsigned int));
        return f;
    };

    std::cout << std::fixed << std::setprecision(3);

    // 1. Real screen read (BitBlt SRCCOPY|CAPTUREBLT + GetDIBits) & ReadBitmapInto with ScrollFrameSampler
    {
        RECT region{0, 0, kViewW, kViewH};
        std::vector<double> capMs, readMs;
        HBITMAP sampleBmp = CreateSyntheticScreenshotDdb(kViewW, kViewH);
        ScrollFrameSampler sampler;
        Frame f2;
        for (int i = 0; i < 15; ++i) {
            Frame f;
            auto t0 = Clock::now();
            sampler.CaptureScreen(region, ScrollAxis::Vertical, f);
            capMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            sampler.Recycle(std::move(f));

            auto t1 = Clock::now();
            ReadBitmapInto(sampleBmp, f2);
            readMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t1).count());
        }
        ::DeleteObject(sampleBmp);
        auto cs = ComputeStats(capMs), rs = ComputeStats(readMs);
        std::cout << "scroll_stage,ScreenCapture_1280x960,medMs=" << cs.median << ",p95Ms=" << cs.p95 << "\n";
        std::cout << "scroll_stage,ReadBitmap_1280x960,medMs=" << rs.median << ",p95Ms=" << rs.p95 << "\n";
    }

    // Preview target surface (268 x 380, matching NskryScrollPanel at 96-120 DPI)
    HDC screen = ::GetDC(nullptr);
    HDC previewDc = ::CreateCompatibleDC(screen);
    HBITMAP previewBmp = ::CreateCompatibleBitmap(screen, 292, 528);
    HGDIOBJ oldPreview = ::SelectObject(previewDc, previewBmp);
    ::ReleaseDC(nullptr, screen);
    const RECT previewRect{12, 80, 280, 460};
    std::vector<unsigned int> previewPixels(size_t(268) * 380);

    // Run full 4-scenario pipeline for Vertical and Horizontal
    for (ScrollAxis axis : {ScrollAxis::Vertical, ScrollAxis::Horizontal}) {
        const char* axisName = axis == ScrollAxis::Horizontal ? "Horizontal" : "Vertical";
        const auto getRaw = [&](int offset) { return axis == ScrollAxis::Horizontal ? sliceH(offset) : sliceV(offset); };

        // Scenario A: BeginCapture + ImmediateExport
        {
            const auto t0 = Clock::now();
            Frame first = getRaw(0);
            auto tOrient0 = Clock::now();
            Frame last = axis == ScrollAxis::Horizontal ? OrientFrame(std::move(first), axis) : std::move(first);
            const double orientMs = std::chrono::duration<double, std::milli>(Clock::now() - tOrient0).count();
            Frame stitched = last;
            auto tPaint0 = Clock::now();
            PaintPreviewCurrent(previewDc, previewRect, stitched, axis, previewPixels);
            const double paintMs = std::chrono::duration<double, std::milli>(Clock::now() - tPaint0).count();
            const double beginMs = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();

            auto tExp0 = Clock::now();
            HBITMAP out = MakeBitmapBaseline(stitched, axis);
            const double exportMs = std::chrono::duration<double, std::milli>(Clock::now() - tExp0).count();
            if (out) ::DeleteObject(out);
            std::cout << "scroll_scenario," << axisName << "_BeginAndImmediateExport,beginMs=" << beginMs
                      << ",orientMs=" << orientMs << ",previewMs=" << paintMs << ",export1xMs=" << exportMs << "\n";
        }

        // Prepare pre-built HBITMAPs for 25 frames so ReadBitmap allocation + GetDIBits is realistically included
        std::vector<HBITMAP> frameBitmaps;
        for (int step = 0; step <= 20; ++step) {
            Frame f = getRaw(step * 180);
            HBITMAP bmp = MakeBitmapBaseline(f, ScrollAxis::Vertical);
            frameBitmaps.push_back(bmp);
        }
        // Unaligned jump frame (distinct high-entropy content, zero valid alignment with frame 0)
        Frame unalignedRaw{kViewW, kViewH, std::vector<unsigned int>(size_t(kViewW) * kViewH)};
        {
            uint32_t s = 0xCAFEBABEu;
            for (auto& px : unalignedRaw.pixels) {
                s ^= s << 13; s ^= s >> 17; s ^= s << 5;
                px = s & 0x00FFFFFFu;
            }
        }
        HBITMAP unalignedBmp = MakeBitmapBaseline(unalignedRaw, ScrollAxis::Vertical);

        // Scenario B: Stationary (20 ticks on frame 0)
        {
            ScrollFrameSampler sampler;
            Frame last, raw;
            ReadBitmapInto(frameBitmaps[0], last);
            if (axis == ScrollAxis::Horizontal) last = OrientFrame(std::move(last), axis);
            std::vector<double> readT, orientT, cmpT, tickT;
            for (int i = 0; i < 20; ++i) {
                auto tTick = Clock::now();
                Frame next = sampler.TakePool();
                auto tR = Clock::now();
                ReadBitmapInto(frameBitmaps[0], axis == ScrollAxis::Horizontal ? raw : next);
                readT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tR).count());
                auto tO = Clock::now();
                if (axis == ScrollAxis::Horizontal) {
                    next.width = raw.height; next.height = raw.width;
                    if (next.pixels.size() != raw.pixels.size()) next.pixels.resize(raw.pixels.size());
                    TransposePixels(raw, next.pixels.data());
                }
                orientT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tO).count());
                auto tC = Clock::now();
                volatile bool same = SameFrame(last, next);
                (void)same;
                cmpT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tC).count());
                sampler.Recycle(std::move(next));
                tickT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tTick).count());
            }
            std::cout << "scroll_scenario," << axisName << "_Stationary20Ticks"
                      << ",tickMedMs=" << ComputeStats(tickT).median
                      << ",readMedMs=" << ComputeStats(readT).median
                      << ",orientMedMs=" << ComputeStats(orientT).median
                      << ",cmpMedMs=" << ComputeStats(cmpT).median << "\n";
        }

        // Scenario C: Continuous scrolling (20 steps x 180px) + Export at 20 steps
        {
            ScrollFrameSampler sampler;
            Frame last, raw;
            ReadBitmapInto(frameBitmaps[0], last);
            if (axis == ScrollAxis::Horizontal) last = OrientFrame(std::move(last), axis);
            Frame stitched = last;
            FixedBands fixed{};
            bool haveAlignment = false;
            int position = 0;
            const int advanceLimit = (std::max)(24, last.height * 70 / 100);

            std::vector<double> orientT, cmpT, alignT, extendT, previewT, stepT;
            for (int step = 1; step <= 20; ++step) {
                auto tStep = Clock::now();
                Frame next = sampler.TakePool();
                ReadBitmapInto(frameBitmaps[step], axis == ScrollAxis::Horizontal ? raw : next);
                auto tO = Clock::now();
                if (axis == ScrollAxis::Horizontal) {
                    next.width = raw.height; next.height = raw.width;
                    if (next.pixels.size() != raw.pixels.size()) next.pixels.resize(raw.pixels.size());
                    TransposePixels(raw, next.pixels.data());
                }
                orientT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tO).count());

                auto tC = Clock::now();
                const bool same = SameFrame(last, next);
                cmpT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tC).count());
                if (same) return 2;

                auto tA = Clock::now();
                Alignment alignment = FindAlignment(last, next, advanceLimit, haveAlignment ? &fixed : nullptr);
                if (!alignment.shift) return 3;
                const Placement placement = PlaceFrame(position, alignment.shift, next.height, stitched.height);
                const auto& mosaic = haveAlignment ? stitched : last;
                const auto join = FindJoin(mosaic, last, next, placement, alignment);
                alignT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tA).count());

                auto tE = Clock::now();
                const size_t width = next.width - alignment.fixed.left - alignment.fixed.right;
                const size_t newPixels = (size_t(stitched.height) + placement.prepend + placement.append) * width;
                if (newPixels > stitched.pixels.capacity()) {
                    constexpr size_t growthPixels = (16ull * 1024 * 1024) / sizeof(unsigned int);
                    stitched.pixels.reserve((std::max)(newPixels, stitched.pixels.capacity() + growthPixels));
                }
                if (!haveAlignment) std::copy(last.pixels.begin(), last.pixels.end(), stitched.pixels.begin());
                Extend(stitched, next, placement, alignment.fixed, join.row, join.path);
                fixed = alignment.fixed;
                haveAlignment = true;
                position = placement.top + placement.prepend;
                sampler.Recycle(std::move(last));
                last = std::move(next);
                extendT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tE).count());

                auto tP = Clock::now();
                PaintPreviewCurrent(previewDc, previewRect, stitched, axis, previewPixels);
                previewT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tP).count());

                stepT.push_back(std::chrono::duration<double, std::milli>(Clock::now() - tStep).count());
            }
            auto tExp = Clock::now();
            HBITMAP out = MakeBitmapBaseline(stitched, axis);
            const double export20xMs = std::chrono::duration<double, std::milli>(Clock::now() - tExp).count();
            if (out) ::DeleteObject(out);

            std::cout << "scroll_scenario," << axisName << "_ContinuousScroll20"
                      << ",stepMedMs=" << ComputeStats(stepT).median << ",stepP95Ms=" << ComputeStats(stepT).p95
                      << ",orientMedMs=" << ComputeStats(orientT).median
                      << ",cmpMedMs=" << ComputeStats(cmpT).median
                      << ",alignJoinMedMs=" << ComputeStats(alignT).median << ",alignJoinP95Ms=" << ComputeStats(alignT).p95
                      << ",extendMedMs=" << ComputeStats(extendT).median
                      << ",previewMedMs=" << ComputeStats(previewT).median << ",previewLastMs=" << previewT.back()
                      << ",export20xMs=" << export20xMs << "\n";
        }

        // Scenario D: Alignment failure -> rest retry -> rejected rest -> return to accepted origin
        {
            ScrollFrameSampler sampler;
            Frame last;
            if (!sampler.ReadAndOrientBitmap(frameBitmaps[0], axis, last)) return 4;
            Frame probe;
            const int advanceLimit = (std::max)(24, last.height * 70 / 100);

            // 1) Unaligned frame arrives
            auto tFail0 = Clock::now();
            Frame bad;
            if (!sampler.ReadAndOrientBitmap(unalignedBmp, axis, bad)) return 4;
            Alignment a1 = FindAlignment(last, bad, advanceLimit, nullptr);
            if (a1.shift != 0) return 4;
            sampler.Recycle(std::move(probe));
            probe = std::move(bad);
            const double failTickMs = std::chrono::duration<double, std::milli>(Clock::now() - tFail0).count();

            // 2) Rest settle retry on same unaligned frame
            auto tRest0 = Clock::now();
            Frame bad2;
            if (!sampler.ReadAndOrientBitmap(unalignedBmp, axis, bad2)) return 5;
            const bool sameProbe = SameFrame(probe, bad2);
            Alignment a2 = FindAlignment(last, bad2, advanceLimit, nullptr);
            if (!sameProbe || a2.shift != 0) return 5;
            sampler.Recycle(std::move(probe));
            probe = std::move(bad2);
            const double restRetryMs = std::chrono::duration<double, std::milli>(Clock::now() - tRest0).count();

            // 3) Return to accepted position (frameBitmaps[0])
            auto tRet0 = Clock::now();
            Frame back;
            if (!sampler.ReadAndOrientBitmap(frameBitmaps[0], axis, back)) return 6;
            if (!(!probe.pixels.empty() && SameFrame(last, back))) return 6;
            sampler.Recycle(std::move(probe));
            sampler.Recycle(std::move(back));
            probe = {};
            const double returnOriginMs = std::chrono::duration<double, std::milli>(Clock::now() - tRet0).count();

            std::cout << "scroll_scenario," << axisName << "_FailAndReturn"
                      << ",failTickMs=" << failTickMs
                      << ",restRetryMs=" << restRetryMs
                      << ",returnOriginMs=" << returnOriginMs << "\n";
        }

        for (HBITMAP b : frameBitmaps) if (b) ::DeleteObject(b);
        if (unalignedBmp) ::DeleteObject(unalignedBmp);
    }

    ::SelectObject(previewDc, oldPreview);
    ::DeleteObject(previewBmp);
    ::DeleteDC(previewDc);
    return 0;
}

} // namespace nskry::tests

namespace nskry {
template <typename Access>
int RunEditorUiBenchmark() {
    using Clock = std::chrono::steady_clock;
    using namespace nskry::tests;

    std::cout << std::fixed << std::setprecision(3);
    const auto memStart = QueryMemory();
    double maxObservedPrivateMiB = memStart.privateMiB;
    const auto observeMem = [&] {
        const auto m = QueryMemory();
        maxObservedPrivateMiB = (std::max)(maxObservedPrivateMiB, m.privateMiB);
        return m;
    };

    HBITMAP ddb = CreateSyntheticScreenshotDdb(3840, 4320);
    if (!ddb) return 2;
    LongImageCropWindow editor(ddb, 3840, 4320, [] {});
    if (!editor.Show(nullptr)) return 3;
    const HWND hwnd = editor.Hwnd();
    ::SetWindowPos(hwnd, nullptr, 0, 0, 960, 650, SWP_NOZORDER | SWP_NOACTIVATE);
    ::InvalidateRect(hwnd, nullptr, FALSE);
    ::UpdateWindow(hwnd);
    ::GdiFlush();

    const auto memWindow = observeMem();

    // Populate annotations: 32x1024 pen strokes, 64 texts, 32 rects/arrows, 5 mosaics (4 coarse + 1 fine).
    auto& engine = Access::Annotations(editor).Engine();
    for (int i = 0; i < 32; ++i) {
        if (i < 8) engine.ToggleShadow();
        engine.SetTool(ToolType::Pen);
        auto pt = [&](int j) -> POINT { return {800 + j * 2, 1600 + i * 55 + (j % 64)}; };
        engine.OnMouseDown(pt(0));
        for (int j = 1; j < 1023; ++j) engine.OnMouseMove(pt(j));
        engine.OnMouseUp(pt(1023));
    }
    engine.SetFontSize(18);
    for (int i = 0; i < 64; ++i) {
        const LONG x = 750 + (i % 8) * 340;
        const LONG y = 900 + (i / 8) * 380;
        engine.CommitText({x, y}, {}, L"Nscry Section Note #" + std::to_wstring(i));
    }
    for (int i = 0; i < 16; ++i) {
        engine.SetTool(ToolType::Rect);
        engine.OnMouseDown({820 + i * 140, 1020 + (i % 4) * 500});
        engine.OnMouseUp({980 + i * 140, 1220 + (i % 4) * 500});
        engine.SetTool(ToolType::Arrow);
        engine.OnMouseDown({860 + i * 140, 1300 + (i % 4) * 500});
        engine.OnMouseUp({1040 + i * 140, 1440 + (i % 4) * 500});
    }
    engine.SetTool(ToolType::Mosaic);
    engine.SetMosaicBlockSize(12);
    const RECT coarseMosaics[] = {
        {900, 1100, 1500, 1500},
        {1800, 1200, 2400, 1600},
        {950, 2200, 1550, 2600},
        {1900, 2400, 2500, 2800},
    };
    for (const auto& r : coarseMosaics) {
        engine.OnMouseDown({r.left, r.top});
        engine.OnMouseUp({r.right, r.bottom});
    }
    engine.SetMosaicBlockSize(6);
    engine.OnMouseDown({1200, 1700});
    engine.OnMouseUp({1800, 2100});
    engine.SetTool(ToolType::None);

    const auto memAnnotated = observeMem();
    std::cout << "ui_mem,Initial,startPrivMiB=" << memStart.privateMiB
              << ",windowPrivMiB=" << memWindow.privateMiB
              << ",annotatedPrivMiB=" << memAnnotated.privateMiB << "\n";

    const auto forcePaint = [&] {
        const auto t0 = Clock::now();
        ::InvalidateRect(hwnd, nullptr, FALSE);
        ::UpdateWindow(hwnd);
        ::GdiFlush();
        return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    };

    // 1. ConfirmCut x 20 (10 distinct row cuts + 10 distinct col cuts => 11x11 = 121 fragments across mosaics/strokes)
    {
        std::vector<double> confirmOnlyMs, paintAfterCutMs, totalCutMs;
        for (int i = 0; i < 20; ++i) {
            const bool col = (i % 2) != 0;
            const int idx = i / 2;
            const int pos = col ? (950 + idx * 140) : (1150 + idx * 140);
            Access::PrepareCut(editor, col ? 2 : 1, pos, pos + 12);
            const auto t0 = Clock::now();
            Access::CallConfirmCut(editor);
            const auto t1 = Clock::now();
            ::UpdateWindow(hwnd);
            ::GdiFlush();
            const auto t2 = Clock::now();
            confirmOnlyMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            paintAfterCutMs.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
            totalCutMs.push_back(std::chrono::duration<double, std::milli>(t2 - t0).count());
            observeMem();
        }
        const auto c = ComputeStats(confirmOnlyMs), p = ComputeStats(paintAfterCutMs), tot = ComputeStats(totalCutMs);
        std::cout << "ui_stage,ConfirmCut20_To121Pieces"
                  << ",confirmMedMs=" << c.median << ",confirmP95Ms=" << c.p95
                  << ",paintMedMs=" << p.median << ",paintP95Ms=" << p.p95
                  << ",totalMedMs=" << tot.median << ",totalP95Ms=" << tot.p95 << "\n";
    }

    // 2. Paint at 1x fit zoom with 121 fragments + cross-seam mosaics + annotations
    {
        std::vector<double> paintMs;
        for (int i = 0; i < 15; ++i) paintMs.push_back(forcePaint());
        const auto s = ComputeStats(paintMs);
        std::cout << "ui_stage,Paint_1x_121Pieces,medMs=" << s.median << ",p95Ms=" << s.p95 << "\n";
    }

    // 3. Zoom steps (1x -> ~12x -> 1x)
    {
        const RECT img = Access::CallImageRect(editor);
        const POINT center{(img.left + img.right) / 2, (img.top + img.bottom) / 2};
        std::vector<double> zoomLogicMs, zoomPaintMs;
        for (int i = 0; i < 30; ++i) {
            const int delta = i < 15 ? WHEEL_DELTA : -WHEEL_DELTA;
            const auto t0 = Clock::now();
            Access::CallZoomAt(editor, center, delta);
            const auto t1 = Clock::now();
            ::UpdateWindow(hwnd);
            ::GdiFlush();
            const auto t2 = Clock::now();
            zoomLogicMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
            zoomPaintMs.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
        }
        const auto zl = ComputeStats(zoomLogicMs), zp = ComputeStats(zoomPaintMs);
        std::cout << "ui_stage,Zoom30_1xTo12x,zoomLogicMedMs=" << zl.median
                  << ",paintMedMs=" << zp.median << ",paintP95Ms=" << zp.p95 << "\n";
    }

    // 4. Pan at 12x over ON-SCREEN cross-seam mosaics & pen strokes
    {
        Access::SetViewport(editor, 12.0, 1220.0, 1620.0);
        forcePaint();
        std::vector<double> panPaintMs;
        for (int i = 0; i < 20; ++i) {
            Access::StepPan(editor, (i % 2 == 0 ? 18.0 : -12.0), 14.0);
            panPaintMs.push_back(forcePaint());
        }
        const auto s = ComputeStats(panPaintMs);
        std::cout << "ui_stage,Pan20_Zoom12x_OnScreenMosaicPen,medMs=" << s.median << ",p95Ms=" << s.p95 << "\n";
    }

    // 5. Pan at 12x over OFF-SCREEN region (top-left, zero annotations/mosaics visible)
    {
        Access::SetViewport(editor, 12.0, 40.0, 40.0);
        forcePaint();
        std::vector<double> panPaintMs;
        for (int i = 0; i < 20; ++i) {
            Access::StepPan(editor, 12.0, 10.0);
            panPaintMs.push_back(forcePaint());
        }
        const auto s = ComputeStats(panPaintMs);
        std::cout << "ui_stage,Pan20_Zoom12x_OffScreenAnnotations,medMs=" << s.median << ",p95Ms=" << s.p95 << "\n";
        Access::SetViewport(editor, 1.0, 0.0, 0.0);
        forcePaint();
    }

    // 6. History Undo x 20 + Redo x 20 on UI window (separating History() vs Paint)
    {
        std::vector<double> histOnlyMs, histPaintMs, histTotalMs;
        for (bool redo : {false, true}) {
            for (int i = 0; i < 20; ++i) {
                const auto t0 = Clock::now();
                Access::CallHistory(editor, redo);
                const auto t1 = Clock::now();
                ::UpdateWindow(hwnd);
                ::GdiFlush();
                const auto t2 = Clock::now();
                histOnlyMs.push_back(std::chrono::duration<double, std::milli>(t1 - t0).count());
                histPaintMs.push_back(std::chrono::duration<double, std::milli>(t2 - t1).count());
                histTotalMs.push_back(std::chrono::duration<double, std::milli>(t2 - t0).count());
            }
        }
        const auto h = ComputeStats(histOnlyMs), p = ComputeStats(histPaintMs), tot = ComputeStats(histTotalMs);
        std::cout << "ui_stage,History40_Undo20Redo20"
                  << ",historyMedMs=" << h.median << ",historyP95Ms=" << h.p95 << ",historySumMs=" << h.total
                  << ",paintMedMs=" << p.median << ",paintP95Ms=" << p.p95
                  << ",totalMedMs=" << tot.median << ",totalP95Ms=" << tot.p95 << "\n";
    }

    // 7. CreateRegionBitmap on 480x320 sub-region (away from mosaics/strokes)
    {
        std::vector<double> subMs;
        double peakDuringSubMiB = 0.0;
        for (int i = 0; i < 15; ++i) {
            const auto t0 = Clock::now();
            HBITMAP bmp = Access::CallCreateRegion(editor, {60, 60, 540, 380});
            subMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            if (!bmp) return 4;
            peakDuringSubMiB = (std::max)(peakDuringSubMiB, observeMem().privateMiB);
            ::DeleteObject(bmp);
        }
        const auto afterSub = observeMem();
        const auto s = ComputeStats(subMs);
        std::cout << "ui_stage,CreateRegionBitmap_480x320_SubRegion,medMs=" << s.median << ",p95Ms=" << s.p95
                  << ",peakPrivMiB=" << peakDuringSubMiB << ",retainedPrivMiB=" << afterSub.privateMiB << "\n";
    }

    // 8. CreateCroppedBitmap on full 3720x4200 121-piece edited image with all annotations & cross-seam mosaics
    {
        std::vector<double> fullMs;
        double peakDuringFullMiB = 0.0;
        for (int i = 0; i < 8; ++i) {
            const auto t0 = Clock::now();
            HBITMAP bmp = Access::CallCreateCropped(editor);
            fullMs.push_back(std::chrono::duration<double, std::milli>(Clock::now() - t0).count());
            if (!bmp) return 5;
            peakDuringFullMiB = (std::max)(peakDuringFullMiB, observeMem().privateMiB);
            ::DeleteObject(bmp);
        }
        const auto afterFull = observeMem();
        const auto s = ComputeStats(fullMs);
        std::cout << "ui_stage,CreateCroppedBitmap_Full121Pieces,medMs=" << s.median << ",p95Ms=" << s.p95
                  << ",peakPrivMiB=" << peakDuringFullMiB << ",retainedPrivMiB=" << afterFull.privateMiB
                  << ",osPeakCommitMiB=" << afterFull.peakCommitMiB
                  << ",maxObservedPrivMiB=" << maxObservedPrivateMiB << "\n";
    }

    ::SendMessageW(hwnd, WM_CLOSE, 0, 0);
    const auto afterClose = QueryMemory();
    std::cout << "ui_mem,AfterWindowClose,retainedPrivMiB=" << afterClose.privateMiB
              << ",osPeakCommitMiB=" << afterClose.peakCommitMiB << "\n";
    return 0;
}
} // namespace nskry
