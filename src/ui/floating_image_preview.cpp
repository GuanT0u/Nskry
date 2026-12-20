#include "pch.h"
#include "ui/floating_image_preview.h"
#include <windowsx.h>
#include <cstring>
#include <mutex>
#include <unordered_map>
#include "ui/editor_icons.h"
#include "ui/floating_control_style.h"

namespace nskry {
namespace {
std::mutex pendingMutex;
struct PendingPreview { FloatingImagePreview* instance; DWORD uiThread; };
std::unordered_map<uint64_t, PendingPreview> pendingPreviews;
uint64_t nextToken{};
HBITMAP CopyPreviewBitmap(HBITMAP bitmap) {
    return static_cast<HBITMAP>(::CopyImage(bitmap, IMAGE_BITMAP, 0, 0, LR_CREATEDIBSECTION));
}
} // namespace

bool FloatingImagePreview::Toggle(const ImageAction& action, HWND parent, RECT bounds, HBITMAP bitmap, RECT source) {
    if (HasAction(action)) { Clear(); return true; }
    if (!action.preview || !bitmap || ::IsRectEmpty(&bounds)) return false;
    Clear();
    BITMAP dimensions{};
    if (!::GetObjectW(bitmap, sizeof(dimensions), &dimensions) || dimensions.bmWidth <= 0 || dimensions.bmHeight <= 0)
        return false;
    m_size = {dimensions.bmWidth, dimensions.bmHeight};
    m_bitmap.reset(CopyPreviewBitmap(bitmap));
    if (!m_bitmap) return false;

    static constexpr wchar_t name[] = L"NscryFloatingImagePreview";
    const auto module = ::GetModuleHandleW(nullptr);
    static const bool registered = [module] {
        WNDCLASSW type{};
        type.hInstance = module;
        type.lpfnWndProc = WindowProc;
        type.lpszClassName = name;
        type.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        return ::RegisterClassW(&type) != 0;
    }();
    if (!registered) { Clear(); return false; }
    m_window = ::CreateWindowExW(0, name, nullptr, WS_CHILD | WS_CLIPSIBLINGS,
        bounds.left, bounds.top, bounds.right - bounds.left, bounds.bottom - bounds.top,
        parent, nullptr, module, this);
    if (!m_window) { Clear(); return false; }
    m_id = action.id;
    try {
        std::lock_guard lock(pendingMutex);
        pendingPreviews.emplace(++nextToken, PendingPreview{this, ::GetCurrentThreadId()});
        m_token = nextToken;
    } catch (...) { Clear(); return false; }
    NskryHostContext context{};
    context.structSize = sizeof(context);
    context.apiVersion = NSKRY_PLUGIN_API_VERSION;
    context.capturedBitmap = bitmap;
    context.capturedRegion = source;
    context.selectionPreviewOwner = parent;
    context.selectionPreviewToken = m_token;
    context.isSelectionPreviewCurrent = Current;
    context.completeSelectionPreview = CompleteImage;
    context.completeImageTextPreview = CompleteText;
    if (!action.preview(context)) { Clear(); return false; }
    if (Current(m_token) && !::SetTimer(m_window, 1, 90000, nullptr)) { Clear(); return false; }
    return true;
}

void FloatingImagePreview::Clear() {
    Unregister();
    if (const HWND window = std::exchange(m_window, nullptr)) ::DestroyWindow(window);
    m_bitmap.reset();
    m_words.clear();
    m_text.clear();
    m_id.clear();
    m_hasSelection = m_selecting = false;
    if (std::exchange(m_visible, false) && m_visibilityChanged) m_visibilityChanged(false);
}

void FloatingImagePreview::Layout(RECT bounds) {
    if (m_window && !::IsRectEmpty(&bounds))
        ::SetWindowPos(m_window, HWND_BOTTOM, bounds.left, bounds.top, bounds.right - bounds.left,
                       bounds.bottom - bounds.top, SWP_NOACTIVATE);
}

void FloatingImagePreview::Unregister() {
    if (!m_token) return;
    std::lock_guard lock(pendingMutex);
    pendingPreviews.erase(std::exchange(m_token, 0));
}

FloatingImagePreview* FloatingImagePreview::FindPending(uint64_t token, bool requireUiThread) {
    std::lock_guard lock(pendingMutex);
    const auto it = pendingPreviews.find(token);
    if (it == pendingPreviews.end() || (requireUiThread && it->second.uiThread != ::GetCurrentThreadId()))
        return nullptr;
    return it->second.instance;
}

int32_t FloatingImagePreview::Current(uint64_t token) { return FindPending(token, false) != nullptr; }

int32_t FloatingImagePreview::CompleteImage(uint64_t token, HBITMAP image) {
    auto* target = FindPending(token, true);
    // Completion runs on the owning UI thread. Current also supports worker polling.
    if (!target) return 0;
    auto& preview = *target;
    if (!image) { preview.Clear(); return 1; }
    auto copy = decltype(m_bitmap)(CopyPreviewBitmap(image));
    if (!copy) return 0;
    preview.m_bitmap = std::move(copy);
    preview.Unregister();
    ::KillTimer(preview.m_window, 1);
    preview.m_visible = true;
    if (preview.m_visibilityChanged) preview.m_visibilityChanged(true);
    ::SetWindowPos(preview.m_window, HWND_BOTTOM, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ::InvalidateRect(preview.m_window, nullptr, FALSE);
    return 1;
}

int32_t FloatingImagePreview::CompleteText(uint64_t token, const NskryOcrLayoutV1* layout) {
    auto* target = FindPending(token, true);
    // Completion runs on the owning UI thread. Current also supports worker polling.
    if (!target) return 0;
    auto& preview = *target;
    if (!layout || !layout->text || !layout->words || !layout->wordCount ||
        layout->wordCount > 100000 || layout->length > 1000000) {
        preview.Clear();
        return 1;
    }
    try {
        preview.m_text.assign(layout->text, layout->length);
        for (uint32_t index = 0; index < layout->wordCount; ++index) {
            const auto& word = layout->words[index];
            if (word.offset <= layout->length && word.length <= layout->length - word.offset &&
                word.length && !::IsRectEmpty(&word.bounds)) preview.m_words.push_back(word);
        }
    } catch (...) { preview.Clear(); return 0; }
    if (preview.m_words.empty()) { preview.Clear(); return 1; }
    preview.Unregister();
    ::KillTimer(preview.m_window, 1);
    preview.m_visible = true;
    if (preview.m_visibilityChanged) preview.m_visibilityChanged(true);
    ::SetWindowPos(preview.m_window, HWND_BOTTOM, 0, 0, 0, 0,
                   SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    ::InvalidateRect(preview.m_window, nullptr, FALSE);
    return 1;
}

LRESULT CALLBACK FloatingImagePreview::WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_NCCREATE)
        ::SetWindowLongPtrW(window, GWLP_USERDATA,
            reinterpret_cast<LPARAM>(reinterpret_cast<const CREATESTRUCTW*>(lp)->lpCreateParams));
    const auto self = reinterpret_cast<FloatingImagePreview*>(::GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->HandleMessage(window, message, wp, lp) : ::DefWindowProcW(window, message, wp, lp);
}

LRESULT FloatingImagePreview::HandleMessage(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    const POINT point{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
    switch (message) {
    case WM_PAINT: Paint(window); return 0;
    case WM_NCHITTEST: {
        POINT clientPoint = point;
        ::ScreenToClient(window, &clientPoint);
        RECT bounds{};
        ::GetClientRect(window, &bounds);
        for (const auto& word : m_words) {
            const auto box = MapRect(word.bounds, bounds);
            if (::PtInRect(&box, clientPoint)) return HTCLIENT;
        }
        return HTTRANSPARENT;
    }
    case WM_SETCURSOR:
        if (!m_words.empty() && LOWORD(lp) == HTCLIENT) {
            ::SetCursor(::LoadCursorW(nullptr, IDC_IBEAM));
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (m_selecting) UpdateTextSelection(point, false);
        else {
            POINT parentPoint = point;
            const HWND parent = ::GetParent(window);
            ::MapWindowPoints(window, parent, &parentPoint, 1);
            ::SendMessageW(parent, WM_MOUSEMOVE, wp, MAKELPARAM(parentPoint.x, parentPoint.y));
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (!m_words.empty()) {
            ::SetFocus(window);
            UpdateTextSelection(point, true);
            if (m_hasSelection) {
                m_selecting = true;
                ::SetCapture(window);
            }
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (m_selecting) {
            UpdateTextSelection(point, false);
            m_selecting = false;
            ::ReleaseCapture();
        }
        return 0;
    case WM_CAPTURECHANGED: m_selecting = false; break;
    case WM_KEYDOWN:
        if ((wp == 'C' || wp == VK_INSERT) && ::GetKeyState(VK_CONTROL) < 0) { CopySelection(); return 0; }
        if (wp == VK_ESCAPE) { Clear(); return 0; }
        break;
    case WM_TIMER: if (wp == 1 && Current(m_token)) { Clear(); return 0; } break;
    case WM_NCDESTROY:
        Unregister();
        m_window = nullptr;
        break;
    }
    return ::DefWindowProcW(window, message, wp, lp);
}

RECT FloatingImagePreview::MapRect(RECT pixels, RECT client) const {
    return {::MulDiv(pixels.left, client.right, m_size.cx), ::MulDiv(pixels.top, client.bottom, m_size.cy),
            ::MulDiv(pixels.right, client.right, m_size.cx), ::MulDiv(pixels.bottom, client.bottom, m_size.cy)};
}

void FloatingImagePreview::UpdateTextSelection(POINT point, bool first) {
    RECT client{};
    ::GetClientRect(m_window, &client);
    size_t nearest = m_words.size();
    long long best{};
    for (size_t i = 0; i < m_words.size(); ++i) {
        const auto box = MapRect(m_words[i].bounds, client);
        if (::PtInRect(&box, point)) { nearest = i; break; }
        if (first) continue;
        const auto dx = point.x - std::clamp(point.x, box.left, box.right);
        const auto dy = point.y - std::clamp(point.y, box.top, box.bottom);
        const auto distance = 1LL * dx * dx + 1LL * dy * dy;
        if (nearest == m_words.size() || distance < best) { best = distance; nearest = i; }
    }
    if (first) m_hasSelection = nearest < m_words.size();
    if (m_hasSelection && nearest < m_words.size()) {
        if (first) m_first = nearest;
        m_last = nearest;
    }
    ::InvalidateRect(m_window, nullptr, FALSE);
}

void FloatingImagePreview::CopySelection() const {
    if (!m_hasSelection) return;
    const auto& first = m_words[(std::min)(m_first, m_last)];
    const auto& last = m_words[(std::max)(m_first, m_last)];
    const auto end = last.offset + last.length;
    if (end <= first.offset) return;
    const auto text = m_text.substr(first.offset, end - first.offset);
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    const HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!memory) return;
    const auto destination = ::GlobalLock(memory);
    if (!destination) { ::GlobalFree(memory); return; }
    std::memcpy(destination, text.c_str(), bytes);
    ::GlobalUnlock(memory);
    if (::OpenClipboard(m_window)) {
        ::EmptyClipboard();
        const auto copied = ::SetClipboardData(CF_UNICODETEXT, memory);
        ::CloseClipboard();
        if (copied) return;
    }
    ::GlobalFree(memory);
}

void FloatingImagePreview::Paint(HWND window) {
    PAINTSTRUCT paint{};
    const auto dc = ::BeginPaint(window, &paint);
    RECT client{};
    ::GetClientRect(window, &client);
    if (m_bitmap) {
        const auto source = ::CreateCompatibleDC(dc);
        if (source) {
            const auto previous = ::SelectObject(source, m_bitmap.get());
            ::SetStretchBltMode(dc, HALFTONE);
            ::StretchBlt(dc, 0, 0, client.right, client.bottom, source, 0, 0, m_size.cx, m_size.cy, SRCCOPY);
            if (previous && previous != HGDI_ERROR) ::SelectObject(source, previous);
            ::DeleteDC(source);
        }
    }
    Gdiplus::Graphics graphics(dc);
    const auto accent = GetDesktopPalette().accent;
    const Gdiplus::SolidBrush highlight(Gdiplus::Color(55, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
    const Gdiplus::SolidBrush selection(Gdiplus::Color(150, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
    const Gdiplus::Pen selectionEdge(Gdiplus::Color(255, GetRValue(accent), GetGValue(accent), GetBValue(accent)));
    for (size_t index = 0; index < m_words.size(); ++index) {
        const auto box = MapRect(m_words[index].bounds, client);
        const bool selected = m_hasSelection && index >= (std::min)(m_first, m_last) && index <= (std::max)(m_first, m_last);
        graphics.FillRectangle(selected ? &selection : &highlight, int(box.left), int(box.top),
                               int(box.right - box.left), int(box.bottom - box.top));
        if (selected && box.right > box.left && box.bottom > box.top)
            graphics.DrawRectangle(&selectionEdge, int(box.left), int(box.top),
                                   int(box.right - box.left - 1), int(box.bottom - box.top - 1));
    }
    ::EndPaint(window, &paint);
}

void FloatingPreviewButtons::Create(HWND parent, const ImageActions& actions) {
    for (size_t index = 0; index < actions.size() && index < 64 && m_buttons.size() < 4; ++index) {
        const auto& action = actions[index];
        if (!action.preview) continue;
        const auto id = reinterpret_cast<HMENU>(static_cast<INT_PTR>(CommandBase + index));
        const auto create = [&](DWORD style) {
            return ::CreateWindowExW(style, L"BUTTON", action.label.c_str(), WS_CHILD | BS_OWNERDRAW,
                0, 0, 1, 1, parent, id, ::GetModuleHandleW(nullptr), nullptr);
        };
        auto button = create(WS_EX_LAYERED);
        if (!button) button = create(0);
        if (!button) continue;
        if ((::GetWindowLongPtrW(button, GWL_EXSTYLE) & WS_EX_LAYERED) &&
            !::SetLayeredWindowAttributes(button, 0, DesktopHighContrast() ? 255 : 235, LWA_ALPHA))
            ::SetWindowLongPtrW(button, GWL_EXSTYLE, 0);
        m_buttons.push_back({button, index});
        m_tooltip.Add(parent, button, {}, action.label.c_str(), true);
    }
}

bool FloatingPreviewButtons::Paint(const DRAWITEMSTRUCT& item, const ImageActions& actions,
                                   const DesktopPalette& palette) const {
    const auto match = std::find_if(m_buttons.begin(), m_buttons.end(),
        [&](const Button& button) { return item.hwndItem == button.hwnd; });
    if (match == m_buttons.end()) return false;
    const auto dpi = ::GetDpiForWindow(item.hwndItem);
    const auto ink = PaintFloatingControl(item, palette, match->active);
    const auto& icon = actions[match->action].icon;
    if (!icon.empty()) DrawPluginToolbarIcon(item.hDC, item.rcItem, icon, dpi ? dpi : 96, ink);
    else DrawCenteredEditorIcon(item.hDC, item.rcItem, EditorIcon::More, dpi ? dpi : 96, ink);
    PaintFloatingFocus(item);
    return true;
}

void FloatingPreviewButtons::Refresh(const ImageActions& actions, const FloatingImagePreview& preview) {
    for (auto& button : m_buttons) {
        const auto& action = actions[button.action];
        const bool active = preview.ShowsAction(action);
        if (button.active == active) continue;
        button.active = active;
        const auto label = active ? UiText(L"Hide · ", L"关闭 · ") + action.label : action.label;
        ::SetWindowTextW(button.hwnd, label.c_str());
        m_tooltip.SetText(button.hwnd, label);
        ::InvalidateRect(button.hwnd, nullptr, FALSE);
    }
}

bool FloatingPreviewButtons::Contains(POINT client, HWND parent) const {
    for (const auto& button : m_buttons) {
        RECT bounds{};
        if (!::IsWindowVisible(button.hwnd) || !::GetWindowRect(button.hwnd, &bounds)) continue;
        ::MapWindowPoints(nullptr, parent, reinterpret_cast<POINT*>(&bounds), 2);
        if (::PtInRect(&bounds, client)) return true;
    }
    return false;
}

void FloatingPreviewButtons::Show(bool enabled) {
    for (const auto& button : m_buttons)
        if ((::IsWindowVisible(button.hwnd) != FALSE) != enabled)
            ::ShowWindow(button.hwnd, enabled ? SW_SHOWNOACTIVATE : SW_HIDE);
}

void FloatingPreviewButtons::Layout(int& x, int y, int size, int gap) {
    for (const auto& button : m_buttons) {
        ::SetWindowPos(button.hwnd, HWND_TOP, x, y, size, size, SWP_NOACTIVATE);
        x += size + gap;
    }
}
} // namespace nskry
