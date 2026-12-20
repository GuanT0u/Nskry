#include "ui/snap_backdrop.h"
#include "interop/window_enumerator.h"
#include <dwmapi.h>
#include <algorithm>
#include <cstdlib>

namespace nskry {

bool CanPadSnap(RECT bounds, RECT root, RECT workspace, int padding, bool screenFilling) {
    if (::IsRectEmpty(&bounds) || padding <= 0) return false;
    if (!screenFilling) return true;
    if (::EqualRect(&bounds, &root)) return false;
    ::InflateRect(&bounds, padding, padding);
    RECT allowed{}, clipped{};
    return ::IntersectRect(&allowed, &root, &workspace) &&
           ::IntersectRect(&clipped, &allowed, &bounds) && ::EqualRect(&clipped, &bounds);
}

namespace {
constexpr wchar_t BackdropClass[] = L"NscrySnapBackdrop";

LRESULT CALLBACK BackdropProc(HWND hwnd, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE) {
        const auto& create = *reinterpret_cast<const CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create.lpCreateParams));
    } else if (message == WM_NCHITTEST) return HTTRANSPARENT;
    else if (message == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    else if (message == WM_PAINT) {
        PAINTSTRUCT paint{};
        const auto dc = ::BeginPaint(hwnd, &paint);
        ::SetDCBrushColor(dc, static_cast<COLORREF>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA)));
        ::FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
        ::EndPaint(hwnd, &paint);
        return 0;
    }
    return ::DefWindowProcW(hwnd, message, wp, lp);
}

class OverlayRing {
public:
    bool Open(HWND window, RECT inner, RECT outer) {
        DWORD process{};
        RECT bounds{};
        ::GetWindowThreadProcessId(window, &process);
        if (process != ::GetCurrentProcessId() || !::IsWindowVisible(window) || !::GetWindowRect(window, &bounds))
            return false;

        ::OffsetRect(&inner, -bounds.left, -bounds.top);
        ::OffsetRect(&outer, -bounds.left, -bounds.top);
        m_original = ::CreateRectRgn(0, 0, 0, 0);
        HRGN shape = ::CreateRectRgn(0, 0, bounds.right - bounds.left, bounds.bottom - bounds.top);
        HRGN ring = ::CreateRectRgnIndirect(&outer);
        HRGN center = ::CreateRectRgnIndirect(&inner);
        if (m_original && shape && ring && center) {
            m_hasOriginal = ::GetWindowRgn(window, m_original) != ERROR;
            const bool prepared = (!m_hasOriginal || ::CombineRgn(shape, m_original, nullptr, RGN_COPY) != ERROR) &&
                ::CombineRgn(ring, ring, center, RGN_DIFF) != ERROR &&
                ::CombineRgn(shape, shape, ring, RGN_DIFF) != ERROR;
            if (prepared && ::SetWindowRgn(window, shape, TRUE)) {
                m_window = window;
                shape = nullptr; // Windows owns the installed HRGN.
            }
        }
        if (shape) ::DeleteObject(shape);
        if (ring) ::DeleteObject(ring);
        if (center) ::DeleteObject(center);
        return m_window != nullptr;
    }
    ~OverlayRing() {
        if (m_window && ::SetWindowRgn(m_window, m_hasOriginal ? m_original : nullptr, TRUE) && m_hasOriginal)
            m_original = nullptr;
        if (m_original) ::DeleteObject(m_original);
    }
private:
    HWND m_window{};
    HRGN m_original{};
    bool m_hasOriginal{};
};

// Reject overlapping higher-z windows even when their pixels happen to match
// the replacement color. Include space for their compositor shadows.
bool Unobscured(HWND source, HWND overlay, const std::array<RECT, 4>& bands) {
    HWND window = ::GetTopWindow(nullptr);
    for (unsigned visited = 0; window && visited < 4096;
         ++visited, window = ::GetWindow(window, GW_HWNDNEXT)) {
        if (window == source) return true;
        if (window == overlay || !::IsWindowVisible(window) || ::IsIconic(window)) continue;
        DWORD cloaked{};
        if (SUCCEEDED(::DwmGetWindowAttribute(window, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked)
            continue;
        RECT rect{};
        if (!::GetWindowRect(window, &rect)) return false;
        ::InflateRect(&rect, 32, 32);
        for (const auto& band : bands) {
            RECT overlap{};
            if (::IntersectRect(&overlap, &rect, &band)) return false;
        }
    }
    return false;
}
} // namespace

SnapBackdrop::operator bool() const {
    return std::any_of(m_bands.begin(), m_bands.end(), [](const auto& band) { return bool(band.bitmap); });
}

bool SnapBackdrop::Paint(HDC target, POINT origin) const {
    const auto dc = ::CreateCompatibleDC(target);
    if (!dc) return false;
    bool copied = true;
    for (const auto& [bounds, bitmap] : m_bands) {
        if (!bitmap) continue;
        const auto old = ::SelectObject(dc, bitmap.get());
        if (!old || old == HGDI_ERROR) { copied = false; break; }
        copied = ::BitBlt(target, origin.x + bounds.left, origin.y + bounds.top,
            bounds.right - bounds.left, bounds.bottom - bounds.top, dc, 0, 0, SRCCOPY) != FALSE;
        ::SelectObject(dc, old);
        if (!copied) break;
    }
    ::DeleteDC(dc);
    return copied;
}

SnapBackdrop CaptureWindowBackdrop(HWND source, RECT bounds, RECT expanded, COLORREF color, HWND overlay) {
    if (!::IsWindowVisible(source) || ::IsIconic(source) || ::GetAncestor(source, GA_ROOT) != source ||
        ::IsRectEmpty(&bounds) || ::IsRectEmpty(&expanded)) return {};
    const auto current = WindowEnumerator::GetAccurateBounds(source);
    if (!::EqualRect(&current, &bounds)) return {};
    RECT inner{};
    if (!::IntersectRect(&inner, &bounds, &expanded)) return {};
    const std::array<RECT, 4> bands{{
        {expanded.left, expanded.top, expanded.right, inner.top},
        {expanded.left, inner.bottom, expanded.right, expanded.bottom},
        {expanded.left, inner.top, inner.left, inner.bottom},
        {inner.right, inner.top, expanded.right, inner.bottom}
    }};
    if (!Unobscured(source, overlay, bands)) return {};
    const auto module = ::GetModuleHandleW(nullptr);
    static const bool registered = [module] {
        WNDCLASSW type{};
        type.hInstance = module;
        type.lpfnWndProc = BackdropProc;
        type.lpszClassName = BackdropClass;
        return ::RegisterClassW(&type) != 0;
    }();
    if (!registered) return {};
    const int width = expanded.right - expanded.left;
    const int height = expanded.bottom - expanded.top;
    const auto styles = ::GetWindowLongPtrW(source, GWL_EXSTYLE);
    const auto exstyle = WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_TRANSPARENT | (styles & WS_EX_TOPMOST);
    struct TemporaryWindow {
        HWND hwnd{};
        ~TemporaryWindow() { if (hwnd) ::DestroyWindow(hwnd); }
    } background{::CreateWindowExW(static_cast<DWORD>(exstyle), BackdropClass, nullptr, WS_POPUP,
        expanded.left, expanded.top, width, height, nullptr, nullptr, module,
        reinterpret_cast<void*>(static_cast<ULONG_PTR>(color)))};
    if (!background.hwnd) return {};
    const DWM_WINDOW_CORNER_PREFERENCE square = DWMWCP_DONOTROUND;
    ::DwmSetWindowAttribute(background.hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &square, sizeof(square));
    const auto posFlags = SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_NOOWNERZORDER;
    if (!::SetWindowPos(background.hwnd, source, 0, 0, 0, 0, posFlags) ||
        ::GetWindow(source, GW_HWNDNEXT) != background.hwnd) return {};
    ::UpdateWindow(background.hwnd);
    OverlayRing ring;
    if (overlay && ::IsWindowVisible(overlay) && !ring.Open(overlay, bounds, expanded)) return {};
    if (FAILED(::DwmFlush()) || !Unobscured(source, overlay, bands)) return {};

    const HDC screen = ::GetDC(nullptr);
    if (!screen) return {};
    const HDC dc = ::CreateCompatibleDC(screen);
    SnapBackdrop result;
    bool captured = dc != nullptr;
    for (size_t index = 0; captured && index < bands.size(); ++index) {
        const RECT rect = bands[index];
        if (::IsRectEmpty(&rect)) continue;
        auto& band = result.m_bands[index];
        band.bounds = rect;
        ::OffsetRect(&band.bounds, -expanded.left, -expanded.top);
        const int bandWidth = rect.right - rect.left, bandHeight = rect.bottom - rect.top;
        band.bitmap.reset(::CreateCompatibleBitmap(screen, bandWidth, bandHeight));
        const auto old = band.bitmap ? ::SelectObject(dc, band.bitmap.get()) : nullptr;
        if (!old || old == HGDI_ERROR) { captured = false; break; }
        captured = ::BitBlt(dc, 0, 0, bandWidth, bandHeight, screen, rect.left, rect.top,
                            SRCCOPY | CAPTUREBLT) != FALSE;
        ::SelectObject(dc, old);
    }
    if (dc) ::DeleteDC(dc);
    ::ReleaseDC(nullptr, screen);
    const auto after = WindowEnumerator::GetAccurateBounds(source);
    if (!captured || !::EqualRect(&after, &bounds) || !Unobscured(source, overlay, bands)) return {};
    return result;
}

} // namespace nskry
