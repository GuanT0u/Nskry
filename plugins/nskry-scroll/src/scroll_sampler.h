#pragma once
#include "scroll_orientation.h"
#include <windows.h>
#include <algorithm>
#include <cstring>
#include <utility>
#include <vector>

namespace nskry::scroll {

inline bool ReadBitmapInto(HBITMAP bitmap, Frame& frame) {
    BITMAP info{};
    if (!bitmap || !::GetObjectW(bitmap, sizeof(info), &info) || info.bmWidth <= 0 || info.bmHeight <= 0)
        return false;
    size_t count = 0;
    if (!PixelCount(info.bmWidth, info.bmHeight, count))
        return false;
    frame.width = info.bmWidth;
    frame.height = info.bmHeight;
    if (frame.pixels.size() != count)
        frame.pixels.resize(count);
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = frame.width;
    bmi.bmiHeader.biHeight = -frame.height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    HDC dc = ::GetDC(nullptr);
    if (!dc) return false;
    const int rows = ::GetDIBits(dc, bitmap, 0, frame.height, frame.pixels.data(), &bmi, DIB_RGB_COLORS);
    ::ReleaseDC(nullptr, dc);
    return rows == frame.height;
}

class ScrollFrameSampler {
public:
    ScrollFrameSampler() = default;
    ~ScrollFrameSampler() { ReleaseSurface(); }
    ScrollFrameSampler(const ScrollFrameSampler&) = delete;
    ScrollFrameSampler& operator=(const ScrollFrameSampler&) = delete;

    void Recycle(Frame&& old) noexcept {
        if (old.pixels.capacity() > m_orientedPool.pixels.capacity())
            m_orientedPool = std::move(old);
    }

    Frame TakePool() noexcept {
        return std::move(m_orientedPool);
    }

    void OrientInto(Frame&& raw, ScrollAxis axis, Frame& out) {
        if (axis == ScrollAxis::Vertical) {
            out = std::move(raw);
            return;
        }
        const size_t count = raw.pixels.size();
        out.width = raw.height;
        out.height = raw.width;
        if (out.pixels.size() != count)
            out.pixels.resize(count);
        TransposePixels(raw, out.pixels.data());
        if (raw.pixels.capacity() > m_rawScratch.pixels.capacity())
            m_rawScratch = std::move(raw);
    }

    bool ReadAndOrientBitmap(HBITMAP bitmap, ScrollAxis axis, Frame& out) {
        if (axis == ScrollAxis::Vertical) {
            out = TakePool();
            return ReadBitmapInto(bitmap, out);
        }
        if (!ReadBitmapInto(bitmap, m_rawScratch))
            return false;
        out = TakePool();
        const size_t count = m_rawScratch.pixels.size();
        out.width = m_rawScratch.height;
        out.height = m_rawScratch.width;
        if (out.pixels.size() != count)
            out.pixels.resize(count);
        TransposePixels(m_rawScratch, out.pixels.data());
        return true;
    }

    bool CaptureScreen(const RECT& region, ScrollAxis axis, Frame& out) {
        const int width = region.right - region.left;
        const int height = region.bottom - region.top;
        size_t count = 0;
        if (width < 32 || height < 32 || !PixelCount(width, height, count))
            return false;
        HDC screen = ::GetDC(nullptr);
        if (!screen) return false;
        if (!EnsureSurface(screen, width, height)) {
            ::ReleaseDC(nullptr, screen);
            return false;
        }
        const bool copied = ::BitBlt(m_dc, 0, 0, width, height, screen,
                                     region.left, region.top, SRCCOPY | CAPTUREBLT) != FALSE;
        ::ReleaseDC(nullptr, screen);
        if (!copied) return false;
        return ReadAndOrientBitmap(m_bitmap, axis, out);
    }

private:
    bool EnsureSurface(HDC screen, int width, int height) noexcept {
        if (m_dc && m_bitmap && m_width == width && m_height == height)
            return true;
        ReleaseSurface();
        m_dc = ::CreateCompatibleDC(screen);
        if (!m_dc) return false;
        m_bitmap = ::CreateCompatibleBitmap(screen, width, height);
        if (!m_bitmap) {
            ReleaseSurface();
            return false;
        }
        m_old = ::SelectObject(m_dc, m_bitmap);
        if (!m_old || m_old == HGDI_ERROR) {
            m_old = nullptr;
            ReleaseSurface();
            return false;
        }
        m_width = width;
        m_height = height;
        return true;
    }

    void ReleaseSurface() noexcept {
        if (m_dc && m_old) {
            ::SelectObject(m_dc, m_old);
            m_old = nullptr;
        }
        if (m_bitmap) {
            ::DeleteObject(m_bitmap);
            m_bitmap = nullptr;
        }
        if (m_dc) {
            ::DeleteDC(m_dc);
            m_dc = nullptr;
        }
        m_width = m_height = 0;
    }

    HDC m_dc{};
    HBITMAP m_bitmap{};
    HGDIOBJ m_old{};
    int m_width{}, m_height{};
    Frame m_rawScratch;
    Frame m_orientedPool;
};

// Sample directly into the small preview buffer when downscaling on either axis
// so long vertical captures do not push multi-megapixel DIBs through HALFTONE StretchDIBits.
inline bool PaintStitchedPreview(HDC dc, const RECT& preview, const Frame& stitched, ScrollAxis axis,
                                 std::vector<unsigned int>& previewPixels, RECT& drawnOut) {
    drawnOut = {};
    if (preview.right <= preview.left || preview.bottom <= preview.top)
        return false;
    const int aw = preview.right - preview.left;
    const int ah = preview.bottom - preview.top;
    const bool horizontal = axis == ScrollAxis::Horizontal;
    int width = horizontal ? stitched.height : stitched.width;
    int height = horizontal ? stitched.width : stitched.height;
    if (width <= 0 || height <= 0)
        return false;
    const double scale = (std::min)(static_cast<double>(aw) / width, static_cast<double>(ah) / height);
    const int dw = (std::max)(1, static_cast<int>(width * scale));
    const int dh = (std::max)(1, static_cast<int>(height * scale));
    if (horizontal && size_t(dw) * dh > previewPixels.size())
        return false;

    const unsigned int* pixels = stitched.pixels.data();
    if (horizontal) {
        for (int y = 0; y < dh; ++y) {
            const size_t sourceY = size_t(y) * height / dh;
            auto* dstRow = previewPixels.data() + size_t(y) * dw;
            for (int x = 0; x < dw; ++x) {
                const size_t sourceX = size_t(x) * width / dw;
                dstRow[x] = pixels[sourceX * height + sourceY];
            }
        }
        pixels = previewPixels.data();
        width = dw;
        height = dh;
    } else if ((dw < width || dh < height) && size_t(dw) * dh <= previewPixels.size()) {
        for (int y = 0; y < dh; ++y) {
            const auto* srcRow = pixels + (size_t(y) * height / dh) * width;
            auto* dstRow = previewPixels.data() + size_t(y) * dw;
            for (int x = 0; x < dw; ++x) {
                dstRow[x] = srcRow[size_t(x) * width / dw];
            }
        }
        pixels = previewPixels.data();
        width = dw;
        height = dh;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = width;
    bmi.bmiHeader.biHeight = -height;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    ::SetStretchBltMode(dc, HALFTONE);
    const int x = preview.left + (aw - dw) / 2;
    const int y = preview.top + (ah - dh) / 2;
    drawnOut = {x, y, x + dw, y + dh};
    ::StretchDIBits(dc, x, y, dw, dh, 0, 0, width, height, pixels, &bmi, DIB_RGB_COLORS, SRCCOPY);
    return true;
}

} // namespace nskry::scroll
