#pragma once
#include <windows.h>
#include <commctrl.h>
#include <algorithm>
#include <functional>
#include "core/capture_preferences.h"

namespace nskry {

class FloatingHoverFade {
public:
    FloatingHoverFade() = default;
    FloatingHoverFade(const FloatingHoverFade&) = delete;
    FloatingHoverFade& operator=(const FloatingHoverFade&) = delete;
    ~FloatingHoverFade() { Configure(nullptr, {}); }

    void Configure(HWND window, const CapturePreferences& settings, std::function<void()> onLayerChanged = {}) {
        if (m_window) {
            ::KillTimer(m_window, Id());
            ::RemoveWindowSubclass(m_window, Relay, Id());
            Restore();
        }
        m_onLayerChanged = std::move(onLayerChanged);
        m_window = nullptr;
        m_entered = 0;
        m_interval = 0;
        m_alpha = 255;
        if (!window || !settings.floatingHoverFade || settings.floatingFadeOpacity >= 100) return;
        m_window = window;
        m_delay = static_cast<unsigned>(settings.floatingFadeDelay);
        m_dimAlpha = settings.floatingFadeOpacity * 255 / 100;
        if (!::SetWindowSubclass(window, Relay, Id(), reinterpret_cast<DWORD_PTR>(this))) m_window = nullptr;
    }
    bool IsLayered() const { return m_layered; }

private:
    UINT_PTR Id() const { return reinterpret_cast<UINT_PTR>(this); }

    void Restore() {
        if (!m_layered || !m_window) return;
        ::SetLayeredWindowAttributes(m_window, 0, 255, LWA_ALPHA);
        const auto style = ::GetWindowLongPtrW(m_window, GWL_EXSTYLE);
        ::SetWindowLongPtrW(m_window, GWL_EXSTYLE, style & ~WS_EX_LAYERED);
        ::RedrawWindow(m_window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
        m_layered = false;
        if (m_onLayerChanged) m_onLayerChanged();
    }

    void Tick() {
        POINT pointer{};
        RECT bounds{};
        const bool visible = ::IsWindowVisible(m_window) && !::IsIconic(m_window);
        bool inside = visible && ::GetCursorPos(&pointer) && ::GetWindowRect(m_window, &bounds) &&
            ::PtInRect(&bounds, pointer);
        if (inside) {
            const HWND underPointer = ::WindowFromPoint(pointer);
            inside = underPointer == m_window || ::IsChild(m_window, underPointer);
        }
        const auto now = ::GetTickCount64();
        if (inside && !m_entered) m_entered = now;
        if (!inside) m_entered = 0;
        const auto elapsed = inside ? now - m_entered : 0;
        const int target = inside && elapsed >= m_delay ? m_dimAlpha : 255;
        const int next = m_alpha + std::clamp(target - m_alpha, -18, 18);
        if (next != m_alpha) {
            bool changedStyle = false;
            if (!m_layered) {
                const auto style = ::GetWindowLongPtrW(m_window, GWL_EXSTYLE);
                m_layered = (style & WS_EX_LAYERED) == 0;
                changedStyle = m_layered;
                if (changedStyle) ::SetWindowLongPtrW(m_window, GWL_EXSTYLE, style | WS_EX_LAYERED);
            }
            if (changedStyle && m_onLayerChanged) m_onLayerChanged();
            ::SetLayeredWindowAttributes(m_window, 0, static_cast<BYTE>(next), LWA_ALPHA);
            m_alpha = next;
        }
        if (!inside && m_alpha == 255) {
            ::KillTimer(m_window, Id());
            m_interval = 0;
            Restore();
            return;
        }
        // Child HWNDs own their mouse tracking. Poll slowly to detect transitions
        // across their boundaries, and animate only while alpha is changing.
        unsigned interval = 125;
        if (m_alpha != target) interval = 16;
        else if (inside && elapsed < m_delay)
            interval = static_cast<unsigned>((std::min)(125ULL, m_delay - elapsed));
        if (interval != m_interval) {
            ::SetTimer(m_window, Id(), interval, nullptr);
            m_interval = interval;
        }
    }

    static LRESULT CALLBACK Relay(HWND window, UINT message, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR data) {
        auto& self = *reinterpret_cast<FloatingHoverFade*>(data);
        if ((message == WM_MOUSEMOVE || message == WM_NCMOUSEMOVE) && !self.m_entered) {
            self.Tick();
            TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, window, 0};
            ::TrackMouseEvent(&tracking);
        } else if (message == WM_MOUSELEAVE) {
            self.Tick();
        } else if (message == WM_TIMER && wp == id) {
            self.Tick();
            return 0;
        } else if (message == WM_NCDESTROY) {
            ::KillTimer(window, id);
            ::RemoveWindowSubclass(window, Relay, id);
            self.m_window = nullptr;
            self.m_layered = false;
        }
        return ::DefSubclassProc(window, message, wp, lp);
    }

    HWND m_window{};
    ULONGLONG m_entered{};
    unsigned m_delay{}, m_interval{};
    int m_alpha = 255, m_dimAlpha{};
    bool m_layered{};
    std::function<void()> m_onLayerChanged;
};

} // namespace nskry
