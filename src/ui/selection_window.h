#pragma once

#include "interop/window_info.h"
#include "interop/element_hit_test.h"
#include "core/capture_preferences.h"
#include "capture/crop_region.h"
#include "ui/annotation/annotation_engine.h"
#include "core/plugin_actions.h"
#include "ui/toolbar_accessibility.h"
#include "ui/editor_icons.h"
#include "ui/annotation_toolbar_controls.h"
#include "ui/toolbar_tooltip.h"
#include "ui/ui_preferences.h"
#include "ui/snap_backdrop.h"
#include "ui/snap_transition.h"
#include <functional>
#include <vector>
#include <mutex>
#include <memory>
#include <type_traits>

namespace nskry {

// ============================================================================
// Selection actions available after the user finishes drawing a region
// ============================================================================

enum class SelectionAction {
    Copy,       // Copy screenshot to clipboard
    Save,       // Save screenshot to file
    Edit,       // Core structural image editor (no plugin required)
    Pin,        // Pin static screenshot on top of desktop
    PiP,        // Start WGC live capture PiP
    Plugin,     // Execute a lazy-loaded toolbar plugin
    Cancel      // User cancelled (ESC / right-click)
};

/// Result data produced by SelectionWindow after region selection.
struct SelectionResult {
    struct DeleteBitmap {
        void operator()(HBITMAP image) const noexcept { ::DeleteObject(image); }
    };

    HWND                  targetHwnd{};    // The window under the selection start point
    CropRegion            crop{};          // Crop region relative to targetHwnd (for PiP)
    std::unique_ptr<std::remove_pointer_t<HBITMAP>, DeleteBitmap> bitmap;
    int                   bitmapWidth{};
    int                   bitmapHeight{};
    AnnotationEngine      annotationEngine; // Preserves vector shapes for secondary editing
    std::wstring          pluginId;
    std::wstring          pluginActionId;
    RECT                  screenRegion{};
};

// ============================================================================
// SelectionWindow — full-screen overlay with smart snapping + annotation toolbar
// ============================================================================

class SelectionWindow {
public:
    using CompletionCallback = std::function<void(SelectionAction action, SelectionResult result)>;
    using PreviewCallback = std::function<bool(const SelectionResult &)>;

    explicit SelectionWindow(CompletionCallback onComplete, std::vector<PluginToolbarAction> pluginActions = {},
        SelectionAction direct=SelectionAction::Cancel,std::wstring directPlugin={},std::wstring directActionId={});
    ~SelectionWindow();

    SelectionWindow(const SelectionWindow&)            = delete;
    SelectionWindow& operator=(const SelectionWindow&) = delete;

    void Show();
    void Close();
    void SetPreviewCallback(PreviewCallback preview) { m_onPreview = std::move(preview); }
    bool PreviewPending() const { return m_previewPending; }
    HWND Hwnd() const { return m_hwnd; }
    bool CompletePreview(HBITMAP bitmap, bool adjacent = false);

private:
    SelectionAction m_directAction=SelectionAction::Cancel;
    std::wstring m_directPlugin;
    std::wstring m_directActionId;
    friend struct SelectionWindowTestAccess; // Internal regression tests; not plugin API.
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void TakeSnapshot();
    void CleanupGdi();

    void OnMouseMove(int x, int y, bool keyboard = false);
    bool NudgeSelection(WPARAM key);
    void UpdateSnap(POINT screen);
    bool ScrollElement(int direction);
    void ShowSnapBounds(RECT screen);
    void ScrollRatio(short delta);
    void SetRatio(SIZE ratio, int preset);
    void ShowRatioMenu(RECT button);
    void DrawRatioDial(HDC dc);
    void ShowPaddingMenu(RECT button);
    void ScheduleWindowBackdrop();
    void RefreshWindowBackdrop();
    void PaintSnapBackdrop(HDC target, RECT capture, POINT offset) const;
    void OnLButtonDown(int x, int y);
    void OnLButtonUp(int x, int y);
    void OnPaint(HWND hwnd);
    void ClearPreview();
    void ScrollPreview(int pixels, bool horizontal);
    void DrawPreview(HDC dc, const RECT& destination);

    // Toolbar item representation
    enum class ToolbarItemType {
        Action,        // Copy, Save, Pin, PiP
        ToolToggle,    // Arrow, Pen, Mosaic, Text
        ToggleShapes,
        ChooseShape,
        MosaicStrength,
        Undo,
        Redo,
        WidthChoice,   // Stroke width
        ColorChoice,   // Palette color
        PluginAction,
        AspectRatio,
        SnapPadding,
        More
    };

    struct ToolbarItem {
        RECT            rect{};
        ToolbarItemType type = ToolbarItemType::Action;
        SelectionAction action = SelectionAction::Cancel;
        ToolType        tool   = ToolType::None;
        COLORREF        color  = 0;
        int             widthVal = 0;
        std::wstring    label;
        std::wstring    pluginId;
        std::wstring    pluginActionId;
        const PluginToolbarIcon* pluginIcon = nullptr;
        bool            hovered  = false;
        bool            selected = false;
        int             group = 0;

        EditorIcon Icon() const {
            if (type == ToolbarItemType::ToggleShapes) return EditorIcon::Shapes;
            if (type == ToolbarItemType::Undo) return EditorIcon::Undo;
            if (type == ToolbarItemType::Redo) return EditorIcon::Redo;
            if (type == ToolbarItemType::Action) {
                switch (action) {
                case SelectionAction::Cancel: return EditorIcon::Close;
                case SelectionAction::Copy: return EditorIcon::Check;
                case SelectionAction::Save: return EditorIcon::Save;
                case SelectionAction::Edit: return EditorIcon::Edit;
                case SelectionAction::Pin: return EditorIcon::Pin;
                case SelectionAction::PiP: return EditorIcon::PictureInPicture;
                default: break;
                }
            }
            return IconForTool(tool);
        }
    };

    void BuildToolbar(RECT selectionRect);
    void ActivateToolbarItem(ToolbarItem item);
    bool HandleToolbarKey(WPARAM key);
    void DrawToolbar(HDC hdc);
    void UpdateAccessibleToolbar();
    void NotifyToolbarFocus();
    void DrawInfoBox(HDC hdc, RECT selectionRect);
    HBITMAP CaptureSelectedRegion(RECT localRect, bool annotate = false);
    void FinishWithAction(SelectionAction action, std::wstring pluginId = {}, std::wstring actionId = {});
    void CommitTextEdit();
    void OpenTextEdit(POINT client, POINT image, std::optional<AnnotationEngine::TextTarget> target = {});

    // ---- Members ----
    HWND               m_hwnd{};
    CompletionCallback m_onComplete;
    PreviewCallback m_onPreview;
    bool m_previewPending{};
    decltype(SelectionResult::bitmap) m_previewBitmap;
    RECT m_previewViewport{};
    SIZE m_previewSize{};
    POINT m_previewOffset{};

    std::vector<WindowInfo> m_windows;

    // GDI resources
    HDC     m_hdcSnapshot{};
    HBITMAP m_bmpSnapshot{};
    HDC     m_hdcDimmed{};
    HBITMAP m_bmpDimmed{};
    HDC     m_hdcBack{};          // Persistent full-screen paint buffer; avoids allocating per mouse move.
    HBITMAP m_bmpBack{};
    HFONT   m_font{};

    // Virtual screen metrics (spans all monitors)
    int m_vX = 0, m_vY = 0, m_vW = 0, m_vH = 0;

    // State machine
    enum class State { Hovering, Dragging, Selected, Adjusting, Annotating };
    State m_state = State::Hovering;

    enum class HitZone : unsigned {
        None = 0, Left = 1, Right = 2, Top = 4, Bottom = 8,
        TopLeft = Top | Left, TopRight = Top | Right,
        BottomLeft = Bottom | Left, BottomRight = Bottom | Right,
        Inside = 16, Toolbar = 32
    };
    HitZone HitTest(int x, int y);
    void UpdateCursor(HitZone zone);

    // Hover / drag state
    HWND  m_targetHwnd{};
    RECT  m_targetBounds{};
    CapturePreferences m_preferences;
    std::shared_ptr<ElementHitTest> m_elementRequest;
    std::vector<RECT> m_elementPath;
    size_t m_elementLevel{};
    POINT m_lastElementPoint{LONG_MIN, LONG_MIN};
    RECT m_snapBounds{};
    RECT m_selectedSnapBounds{};
    HWND m_backdropSource{};
    RECT m_backdropBounds{};
    COLORREF m_backdropColor{};
    bool m_backdropPending{};
    SnapBackdrop m_backdrop;
    bool m_snapPadded{};
    bool m_selectedSnapPadded{};
    SnapTransition m_snapTransition;
    void StopSnapTransition();
    RECT  m_hoveredRect{};     // local coords
    POINT m_dragStart{};
    POINT m_pointer{};
    bool m_dragMoved{};
    SIZE m_ratio{};
    int m_ratioPreset = -1;
    int m_ratioWheelDelta{};
    bool m_ratioDial{};
    POINT m_ratioDialPoint{};
    RECT  m_dragRect{};        // local coords

    // Adjusting state (modifying selected rect)
    HitZone m_activeZone = HitZone::None;
    RECT    m_adjustStartRect{};
    POINT   m_adjustLastPt{};
    double  m_adjustRemainderX{};
    double  m_adjustRemainderY{};

    // Selected state
    RECT                     m_finalRect{};       // confirmed selection, local coords
    std::vector<ToolbarItem> m_toolbarItems;
    std::vector<ToolbarItem> m_overflowItems;
    ToolbarAccessibility m_accessibleToolbar;
    ToolbarTooltip m_toolbarTooltip;
    MosaicStrengthSlider m_mosaicSlider;
    int m_toolbarFocus = -1;
    UINT m_toolbarDpi = 96;
    DesktopPalette m_toolbarPalette;

    // Annotation Engine & In-place Text Editing
    AnnotationEngine m_annotationEngine;
    HWND             m_hTextEdit{};
    POINT            m_textEditPos{};
    std::optional<size_t> m_textEditTarget;
    std::vector<PluginToolbarAction> m_pluginActions;

    static constexpr wchar_t kClassName[] = L"NskrySelectionWindow";
    static inline std::once_flag s_classOnce;
};

} // namespace nskry
