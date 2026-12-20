#pragma once
#include "ui/ui_preferences.h"
#include "ui/toolbar_tooltip.h"


#include <functional>
#include <mutex>
#include <windows.h>
#include "ui/image_action.h"
#include "ui/editor_annotations.h"
#include "ui/annotation_toolbar_items.h"
#include "core/image_edit_model.h"

namespace nskry {

// Core image crop/annotation workflow, available without nskry-scroll or OCR.
// LongImageCropWindow is a historical name, not a plugin dependency. It keeps
// the original bitmap intact until a crop is confirmed; plugins use the public
// host callback rather than depending on this private C++ class.
class LongImageCropWindow {
public:
    using CloseCallback = std::function<void()>;
    using ExportCallback = std::function<bool(HWND, HBITMAP, int, int)>;

    // Takes ownership of bitmap.
    LongImageCropWindow(HBITMAP bitmap, int width, int height,
                        CloseCallback closed,
                        ImageActions imageActions = {},
                        ExportCallback copy = {}, ExportCallback save = {});
    ~LongImageCropWindow();

    LongImageCropWindow(const LongImageCropWindow&) = delete;
    LongImageCropWindow& operator=(const LongImageCropWindow&) = delete;

    [[nodiscard]] bool Show(HWND owner);
    bool HandleTab(const MSG &message) const;
    HWND Hwnd() const { return m_hwnd; }

private:
    ToolbarTooltip m_tooltip;
    DesktopPalette m_palette = GetDesktopPalette();
    HFONT m_uiFont{};
    int Dip(int value) const;
    void RefreshFont();
    friend struct ImageEditorTestAccess;
    enum class DragHandle { None, Top, Bottom, Left, Right, Pan, OcrArea, Cut, Annotation };

    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(HWND, UINT, WPARAM, LPARAM);
    void Paint(HWND);
    void LayoutControls();
    void RefreshLabels();
    RECT ImageRect() const;
    void CenterViewOn(int sourceY);
    void ScrollView(int wheelDelta);
    void ScrollHorizontal(int wheelDelta);
    void ZoomAt(POINT clientPoint, int wheelDelta);
    void SetOcrSelectionMode(bool enabled);
    int SourceYFromClientY(int y) const;
    POINT SourcePointFromClient(POINT point) const;
    HBITMAP CreateCroppedBitmap() const;
    HBITMAP CreateRegionBitmap(RECT source) const;
    void SelectTool(ToolType tool);
    void LayoutOptions(RECT client);
    void History(bool redo);
    void OpenText(POINT origin, const AnnotationEngine::TextTarget* target = nullptr);
    void CommitText();
    void UpdateDraft();
    void RefreshShadowButtons();
    int HandleRadius() const;
    void ExportCrop(bool save);
    void RunImageAction(size_t actionIndex);
    void SetCutMode(int mode);
    void ConfirmCut();
    void SyncModel();
    void DrawMappedImage(HDC target, HDC source, RECT destination, nskry::ImageRect region) const;

    HWND m_hwnd{};
    HWND m_applyButton{};
    HWND m_cancelButton{};
    HWND m_zoomInButton{};
    HWND m_zoomOutButton{};
    HWND m_imageActionButton{};
    HWND m_copyButton{};
    HWND m_saveButton{};
    HBITMAP m_bitmap{};
    int m_cutMode{}, m_cutFirst{}, m_cutSecond{}; // 1 rows, 2 columns; pending only
    bool m_hasCut{};
    bool m_cutMovingFirst{};
    HDC m_backDc{};
    HBITMAP m_backBitmap{};
    HGDIOBJ m_backOriginal{};
    SIZE m_backSize{};
    int m_width{};
    int m_height{};
    int m_cropTop{};
    int m_cropBottom{};
    int m_cropLeft{};
    int m_cropRight{};
    RECT m_ocrSelection{};
    POINT m_ocrDragStart{};
    bool m_selectingOcr{};
    DragHandle m_drag = DragHandle::None;
    POINT m_dragLastPoint{};
    double m_dragRemainderY{};
    double m_dragRemainderX{};
    double m_zoom = 1.0;
    int m_zoomFocusY{};
    double m_viewTopY{};       // Source-space y at the top of the zoomed viewport.
    double m_viewLeftX{};
    EditorAnnotations m_annotations;
    std::vector<AnnotationToolbarItem> m_options;
    MosaicStrengthSlider m_strength;
    HWND m_edit{};
    std::optional<AnnotationEngine::TextDraft> m_draft;
    POINT m_textOrigin{};
    std::optional<size_t> m_textIndex;
    CloseCallback m_closed;
    ImageActions m_imageActions;
    ExportCallback m_copy;
    ExportCallback m_save;
    bool m_destroying = false;

    static constexpr wchar_t kClassName[] = L"NskryLongImageCropWindow";
    static inline std::once_flag s_classOnce;
};

} // namespace nskry
