#pragma once
#include <windows.h>
#include <array>
#include <memory>
#include <type_traits>

namespace nskry {

// A maximized/fullscreen root stays at its original size. Its descendants may
// expand when the full padding ring fits on the display and inside the root.
bool CanPadSnap(RECT bounds, RECT root, RECT workspace, int padding, bool screenFilling);

class SnapBackdrop {
public:
    explicit operator bool() const;
    bool Paint(HDC target, POINT origin) const;

private:
    struct BitmapDelete { void operator()(HBITMAP bitmap) const { ::DeleteObject(bitmap); } };
    struct Band {
        RECT bounds{};
        std::unique_ptr<std::remove_pointer_t<HBITMAP>, BitmapDelete> bitmap;
    };
    std::array<Band, 4> m_bands;
    friend SnapBackdrop CaptureWindowBackdrop(HWND, RECT, RECT, COLORREF, HWND);
};

// Captures only the padding around the window. An empty result requests fallback.
SnapBackdrop CaptureWindowBackdrop(HWND source, RECT bounds, RECT expanded, COLORREF color, HWND overlay = nullptr);

} // namespace nskry
