#include "pch.h"
#include "ui/precision_loupe.h"

#include <algorithm>
#include "ui/rounded_panel.h"

namespace nskry {

void DrawPrecisionLoupe(HDC target, HDC source, RECT sourceBounds, POINT sourcePoint,
                        POINT cursorPoint, RECT targetBounds,
                        std::wstring_view coordinateText, const DesktopPalette& palette, UINT dpi) {
    if (!target || !source || sourceBounds.right <= sourceBounds.left || sourceBounds.bottom <= sourceBounds.top) return;

    const auto dip = [dpi](int size) { return ::MulDiv(size, dpi ? dpi : 96, 96); };
    constexpr int kPixels = 13;
    const int pixelSize = dip(9);
    const int imageSize = kPixels * pixelSize;
    const int padding = dip(7);
    const int textHeight = dip(34);
    const int state = ::SaveDC(target);
    if (!state) return;
    struct FontCache {
        HFONT font{};
        UINT dpi{};
        ~FontCache() { if (font) ::DeleteObject(font); }
    };
    thread_local FontCache cached;
    if (!cached.font || dpi != cached.dpi) {
        if (auto font = ::CreateFontW(-dip(12), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI")) {
            if (cached.font) ::DeleteObject(cached.font);
            cached.font = font;
            cached.dpi = dpi;
        }
    }
    if (cached.font) ::SelectObject(target, cached.font);
    SIZE label{};
    ::GetTextExtentPoint32W(target, coordinateText.data(), static_cast<int>(coordinateText.size()), &label);
    const int panelWidth = (std::max)(imageSize, static_cast<int>(label.cx)) + padding * 2;
    const int panelHeight = imageSize + padding * 2 + textHeight;

    sourcePoint.x = (std::clamp)(sourcePoint.x, sourceBounds.left, sourceBounds.right - 1);
    sourcePoint.y = (std::clamp)(sourcePoint.y, sourceBounds.top, sourceBounds.bottom - 1);
    const int gap = dip(18), margin = dip(4);
    int left = cursorPoint.x + gap;
    int top = cursorPoint.y + gap;
    if (left + panelWidth > targetBounds.right) left = cursorPoint.x - panelWidth - gap;
    if (top + panelHeight > targetBounds.bottom) top = cursorPoint.y - panelHeight - gap;
    const int targetLeft = static_cast<int>(targetBounds.left);
    const int targetTop = static_cast<int>(targetBounds.top);
    const int targetRight = static_cast<int>(targetBounds.right);
    const int targetBottom = static_cast<int>(targetBounds.bottom);
    left = (std::clamp)(left, targetLeft + margin, (std::max)(targetLeft + margin, targetRight - panelWidth - margin));
    top = (std::clamp)(top, targetTop + margin, (std::max)(targetTop + margin, targetBottom - panelHeight - margin));

    RECT panel{ left, top, left + panelWidth, top + panelHeight };
    {
        Gdiplus::Graphics surface(target);
        surface.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        PaintRoundedPanel(surface, panel, dip(desktop_style::ToolbarRadius), palette.panel, palette.border);
    }
    HGDIOBJ oldPen{};

    const int half = kPixels / 2;
    const int sourceLeft = (std::clamp)(sourcePoint.x - half, sourceBounds.left, (std::max)(sourceBounds.left, sourceBounds.right - kPixels));
    const int sourceTop = (std::clamp)(sourcePoint.y - half, sourceBounds.top, (std::max)(sourceBounds.top, sourceBounds.bottom - kPixels));
    const int imageLeft = left + (panelWidth - imageSize) / 2;
    const int imageTop = top + padding;
    ::SetStretchBltMode(target, COLORONCOLOR);
    ::StretchBlt(target, imageLeft, imageTop, imageSize, imageSize, source,
                 sourceLeft, sourceTop, kPixels, kPixels, SRCCOPY);

    HPEN grid = ::CreatePen(PS_SOLID, 1, palette.border);
    oldPen = grid ? ::SelectObject(target, grid) : nullptr;
    for (int index = 0; index <= kPixels; ++index) {
        const int offset = index * pixelSize;
        ::MoveToEx(target, imageLeft + offset, imageTop, nullptr);
        ::LineTo(target, imageLeft + offset, imageTop + imageSize);
        ::MoveToEx(target, imageLeft, imageTop + offset, nullptr);
        ::LineTo(target, imageLeft + imageSize, imageTop + offset);
    }
    if (oldPen && oldPen != HGDI_ERROR) ::SelectObject(target, oldPen);
    if (grid) ::DeleteObject(grid);

    HPEN crosshair = ::CreatePen(PS_SOLID, (std::max)(1, dip(2)), palette.accent);
    oldPen = crosshair ? ::SelectObject(target, crosshair) : nullptr;
    const int cellLeft = imageLeft + (sourcePoint.x - sourceLeft) * pixelSize;
    const int cellTop = imageTop + (sourcePoint.y - sourceTop) * pixelSize;
    const int centerX = cellLeft + pixelSize / 2, centerY = cellTop + pixelSize / 2;
    const auto line = [target](int x1, int y1, int x2, int y2) {
        ::MoveToEx(target, x1, y1, nullptr);
        ::LineTo(target, x2, y2);
    };
    line(centerX, imageTop, centerX, cellTop);
    line(centerX, cellTop + pixelSize, centerX, imageTop + imageSize);
    line(imageLeft, centerY, cellLeft, centerY);
    line(cellLeft + pixelSize, centerY, imageLeft + imageSize, centerY);
    const auto brush = ::SelectObject(target, ::GetStockObject(HOLLOW_BRUSH));
    ::Rectangle(target, cellLeft, cellTop, cellLeft + pixelSize + 1, cellTop + pixelSize + 1);
    if (brush && brush != HGDI_ERROR) ::SelectObject(target, brush);
    if (oldPen && oldPen != HGDI_ERROR) ::SelectObject(target, oldPen);
    if (crosshair) ::DeleteObject(crosshair);

    const COLORREF color = ::GetPixel(source, sourcePoint.x, sourcePoint.y);
    wchar_t colorText[32]{};
    if (color != CLR_INVALID) {
        swprintf_s(colorText, L"#%02X%02X%02X", GetRValue(color), GetGValue(color), GetBValue(color));
    } else {
        wcscpy_s(colorText, L"#------");
    }
    RECT text{ left + padding, imageTop + imageSize + dip(4), panel.right - padding, panel.bottom - dip(2) };
    ::SetBkMode(target, TRANSPARENT);
    ::SetTextColor(target, palette.text);
    std::wstring firstLine(coordinateText);
    ::DrawTextW(target, firstLine.c_str(), static_cast<int>(firstLine.size()), &text, DT_LEFT | DT_TOP | DT_SINGLELINE);
    text.top += dip(16);
    ::SetTextColor(target, palette.accent);
    ::DrawTextW(target, colorText, -1, &text, DT_LEFT | DT_TOP | DT_SINGLELINE);
    ::RestoreDC(target, state);
}

} // namespace nskry
