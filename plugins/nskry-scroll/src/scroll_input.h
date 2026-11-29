#pragma once

#include "scroll_orientation.h"
#include <optional>
#include <windows.h>
#include <windowsx.h>

namespace nskry::scroll {
// A viewport-relative target for synthetic wheel messages. It has no OS cursor
// state and does not generate mouse movement or button presses in the source.
class ScrollInput {
public:
    explicit ScrollInput(RECT region) noexcept : m_region(region) {}

    void Pin(POINT offset) noexcept {
        m_pinned = ::PtInRect(&m_region, {m_region.left + offset.x, m_region.top + offset.y})
            ? std::optional{offset} : std::nullopt;
    }

    void Reset() noexcept { m_pinned.reset(); }

    POINT Offset(ScrollAxis axis, FixedBands bands) const noexcept {
        if (m_pinned)
            return *m_pinned;
        if (axis == ScrollAxis::Horizontal)
            bands = {bands.left, bands.right, bands.top, bands.bottom};
        return {(m_region.right - m_region.left + bands.left - bands.right) / 2,
                (m_region.bottom - m_region.top + bands.top - bands.bottom) / 2};
    }

    bool PostWheel(HWND source, HWND panel, ScrollAxis axis, FixedBands bands, int delta) const noexcept {
        const HWND root = ::GetAncestor(source, GA_ROOT);
        if (!root || !delta || ::IsIconic(root))
            return false;
        const auto offset = Offset(axis, bands);
        const POINT point{m_region.left + offset.x, m_region.top + offset.y};
        if (!::PtInRect(&m_region, point))
            return false;
        HWND target = ::WindowFromPoint(point);
        if (target && ::GetAncestor(target, GA_ROOT) == panel) {
            // The excluded preview can sit over a full-monitor capture.
            // Resolve through the source's child hierarchy in that case.
            RECT bounds{};
            if (!::GetWindowRect(root, &bounds) || !::PtInRect(&bounds, point))
                return false;
            target = root;
            for (;;) {
                POINT local = point;
                if (!::ScreenToClient(target, &local))
                    return false;
                const HWND child = ::ChildWindowFromPointEx(target, local,
                    CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
                if (!child || child == target)
                    break;
                target = child;
            }
        }
        if (!target || ::GetAncestor(target, GA_ROOT) != root)
            return false;
        const UINT message = axis == ScrollAxis::Horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL;
        return ::PostMessageW(target, message, MAKEWPARAM(0, static_cast<WORD>(delta)),
                              MAKELPARAM(point.x, point.y)) != FALSE;
    }

    static int ManualDelta(ScrollAxis axis, UINT message, WPARAM wheel) noexcept {
        const int delta = GET_WHEEL_DELTA_WPARAM(wheel);
        if (message == WM_MOUSEHWHEEL)
            return axis == ScrollAxis::Horizontal ? delta : 0;
        // A standard wheel can also drive a horizontal screenshot.
        return axis == ScrollAxis::Horizontal ? std::clamp(-delta, -32768, 32767) : delta;
    }

private:
    RECT m_region;
    std::optional<POINT> m_pinned;
};
} // namespace nskry::scroll
