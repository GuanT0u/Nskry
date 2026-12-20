#pragma once
#include "ui/image_action.h"
#include "ui/toolbar_tooltip.h"
#include "ui/plugin_toolbar_icon.h"
#include "ui/ui_preferences.h"
#include "nskry_ocr_layout.h"
#include <memory>
#include <type_traits>

namespace nskry {

class FloatingImagePreview {
public:
    FloatingImagePreview() = default;
    FloatingImagePreview(const FloatingImagePreview&) = delete;
    FloatingImagePreview& operator=(const FloatingImagePreview&) = delete;
    ~FloatingImagePreview() { Clear(); }

    bool Toggle(const ImageAction& action, HWND parent, RECT bounds, HBITMAP bitmap, RECT source);
    void Clear();
    void Layout(RECT bounds);
    void SetVisibilityHandler(std::function<void(bool)> handler) { m_visibilityChanged = std::move(handler); }
    bool ShowsAction(const ImageAction& action) const { return m_visible && HasAction(action); }
    bool HasAction(const ImageAction& action) const { return !m_id.empty() && m_id == action.id; }

private:
    static LRESULT CALLBACK WindowProc(HWND window, UINT message, WPARAM wp, LPARAM lp);
    LRESULT HandleMessage(HWND window, UINT message, WPARAM wp, LPARAM lp);
    static FloatingImagePreview* FindPending(uint64_t token, bool requireUiThread);
    void Unregister();
    static int32_t Current(uint64_t token);
    static int32_t CompleteImage(uint64_t token, HBITMAP image);
    static int32_t CompleteText(uint64_t token, const NskryOcrLayoutV1* layout);
    void UpdateTextSelection(POINT point, bool first);
    void CopySelection() const;
    RECT MapRect(RECT pixels, RECT client) const;
    void Paint(HWND window);

    struct BitmapDelete { void operator()(HBITMAP bitmap) const { ::DeleteObject(bitmap); } };
    std::unique_ptr<std::remove_pointer_t<HBITMAP>, BitmapDelete> m_bitmap;
    std::vector<NskryOcrWordV1> m_words;
    std::wstring m_text, m_id;
    size_t m_first{}, m_last{};
    bool m_selecting{}, m_hasSelection{}, m_visible{};
    std::function<void(bool)> m_visibilityChanged;
    HWND m_window{};
    SIZE m_size{};
    uint64_t m_token{};

};

// The buttons use the same manifest icons as the screenshot toolbar.
class FloatingPreviewButtons {
public:
    static constexpr int CommandBase = 7400;
    void Create(HWND parent, const ImageActions& actions);
    bool Paint(const DRAWITEMSTRUCT& item, const ImageActions& actions, const DesktopPalette& palette) const;
    void Refresh(const ImageActions& actions, const FloatingImagePreview& preview);
    bool Contains(POINT client, HWND parent) const;
    void Show(bool enabled);
    size_t Count() const { return m_buttons.size(); }
    void Layout(int& x, int y, int size, int gap);
private:
    struct Button { HWND hwnd{}; size_t action{}; bool active{}; };
    std::vector<Button> m_buttons;
    ToolbarTooltip m_tooltip;
};

} // namespace nskry
