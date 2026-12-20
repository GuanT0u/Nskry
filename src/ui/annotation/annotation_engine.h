#pragma once

#include "ui/annotation/annotation_shape.h"
#include <memory>
#include <optional>
#include <vector>

namespace nskry {

class AnnotationEngine {
public:
    AnnotationEngine() = default;
    ~AnnotationEngine() = default;

    AnnotationEngine(AnnotationEngine&&) noexcept            = default;
    AnnotationEngine& operator=(AnnotationEngine&&) noexcept = default;
    AnnotationEngine(const AnnotationEngine&)                = delete;
    AnnotationEngine& operator=(const AnnotationEngine&)     = delete;

    AnnotationEngine Clone() const;
    // Detached render state for asynchronous consumers. Do not copy undo stacks or gestures.
    AnnotationEngine SnapshotShapes() const {
        AnnotationEngine copy;
        copy.m_shapes.reserve(m_shapes.size());
        for(const auto& shape:m_shapes) copy.m_shapes.push_back(shape->Clone());
        return copy;
    }
    using Shapes = std::vector<std::unique_ptr<AnnotationShape>>;
    static AnnotationEngine FromShapes(Shapes shapes) {
        AnnotationEngine engine;
        engine.m_shapes = std::move(shapes);
        engine.Renumber();
        return engine;
    }
    // Structural edits share the same undo order as ordinary shape commands.
    // The engine knows nothing about the image editor or its pixel storage.
    class Transform {
    public:
        virtual ~Transform() = default;
        virtual std::unique_ptr<Transform> Clone() const = 0;
        virtual void Prepare(const Shapes&) {}
        virtual void ReserveUndo(Shapes&) const {}
        virtual void Apply(Shapes& shapes, bool undo) = 0;
    };
    void PrepareTransform(Transform& transform) const { transform.Prepare(m_shapes); }
    void ReserveTransformSlot() { m_undoStack.reserve(m_undoStack.size() + 1); }
    void CommitPreparedTransform(std::unique_ptr<Transform> transform) noexcept;
    void ApplyTransform(std::unique_ptr<Transform> transform);
    bool NextIsTransform(bool redo) const;
    void ReserveHistory(bool redo);
    // Prepare both containers before changing selection, replacing a shape or drawing.
    void ReserveEdit() {
        auto grow=[](auto& items) {
            if(items.size()==items.capacity()) items.reserve(items.size()+items.size()/2+1);
        };
        grow(m_undoStack);
        grow(m_shapes);
    }
    // A document grouping per-image commands may evict only the oldest entries.
    void DiscardOldestHistory(bool redo) noexcept {
        auto& entries=redo?m_redoStack:m_undoStack;
        if(!entries.empty()) entries.erase(entries.begin());
    }
    bool ShadowEnabled() const { return m_selected ? m_shapes[*m_selected]->shadow : m_nextShadow; }
    void ToggleShadow();
    void SetAllShadows(bool enabled);
    struct TextDraft {
        TextShape shape;
        std::optional<size_t> target;
        unsigned first{}, last{};
    };
    TextDraft DraftText(POINT origin, std::optional<size_t> target) const;
    void RestoreFrom(const AnnotationEngine& other) { *this = other.Clone(); }

    // Tool & Style Configuration
    void     SetTool(ToolType tool);
    ToolType GetTool() const               { return m_currentTool; }
    void     SetColor(COLORREF color)      { m_style.color = color; }
    COLORREF GetColor() const              { return m_style.color; }
    void     SetStrokeWidth(int width)     { m_style.strokeWidth = width; }
    int      GetStrokeWidth() const        { return m_style.strokeWidth; }
    void     SetFilled(bool filled)        { m_style.filled = filled; }
    bool     IsFilled() const              { return m_style.filled; }
    void     SetFontSize(int size)         { m_style.fontSize = size; }
    int      GetFontSize() const           { return m_style.fontSize; }

    static constexpr int MinMosaicBlockSize = 6;
    static constexpr int MaxMosaicBlockSize = 48;
    void SetMosaicBlockSize(int size) { m_style.mosaicBlockSize = std::clamp(size, MinMosaicBlockSize, MaxMosaicBlockSize); }
    int GetMosaicBlockSize() const { return m_style.mosaicBlockSize; }

    const ToolStyle& GetStyle() const      { return m_style; }

    // Mouse Interactions (coordinates in selection/target local space)
    void OnMouseDown(POINT localPt, int numberStyle = 0);
    void OnMouseMove(POINT localPt, bool constrain = false);
    void OnMouseUp(POINT localPt, bool constrain = false);
    bool SetDrawingConstraint(bool enabled);

    bool BeginPointerEdit(POINT localPt, int tolerance, bool drawOver = false);
    HCURSOR PointerCursor(POINT localPt, int tolerance, bool drawOver = false, bool showToolCursor = true) const;
    void CancelPointer();
    bool ClearSelection();
    bool DeleteSelected();
    bool HasSelection() const { return m_selected.has_value(); }
    size_t HistoryDepth() const { return m_undoStack.size(); }
    // Extension shapes use the same selection, transforms and history as built-in marks.
    void InsertShape(std::unique_ptr<AnnotationShape> shape) {
        if (!shape) return;
        ClearSelection();
        AddShape(std::move(shape));
        m_selected = m_shapes.size() - 1;
    }
    template<class Visit> void VisitShapes(Visit visit) const {
        for (const auto& shape : m_shapes) visit(static_cast<const AnnotationShape&>(*shape));
    }
    const AnnotationShape* SelectedShape() const {
        return m_selected ? m_shapes[*m_selected].get() : nullptr;
    }
    // Property edits participate in the same undo ordering as pointer edits.
    template<class Edit> bool EditSelected(Edit edit) {
        if (!m_selected || m_pointerEdit || m_isDrawing) return false;
        auto& shape = m_shapes[*m_selected];
        auto replacement = shape->Clone();
        if (!edit(*replacement)) return false;
        m_undoStack.reserve(m_undoStack.size() + 1);
        RecordChange(*m_selected, std::move(shape));
        shape = std::move(replacement);
        return true;
    }

    struct TextTarget { size_t index; POINT position; std::wstring text; };
    std::optional<TextTarget> SelectTextAt(POINT localPt, int tolerance);
    void CommitText(POINT localPt, std::optional<size_t> target, std::wstring text);

    void DrawSelection(Gdiplus::Graphics& graphics, int radius) const;
    static int HandleRadius(RECT viewport, int width, int height, UINT dpi);

    // History
    bool Undo();
    bool Redo();
    bool CanUndo() const { return !m_undoStack.empty(); }
    bool CanRedo() const { return !m_redoStack.empty(); }
    void Clear();
    bool IsEmpty() const { return m_shapes.empty() && !m_inProgressShape; }

    // Drawing onto a Graphics context
    void Draw(Gdiplus::Graphics& g, HDC hdcBase, int baseOffsetX, int baseOffsetY, int baseW, int baseH,
              const MosaicShape::SourceMap& map = {}, TextDraft* draft = nullptr) const;

    // Bake annotations with a base snapshot into a new HBITMAP
    // baseLocalRect: the rectangle in hdcBase corresponding to the cropped region
    HBITMAP BakeToBitmap(HDC hdcBase, RECT baseLocalRect, int outW, int outH);

    // Renders only the annotations onto an ARGB 32bpp transparent buffer for PiP video overlay
    std::vector<uint32_t> RenderOverlayRgba(HDC hdcBase, int baseOffsetX, int baseOffsetY, int outW, int outH, int selectionRadius = 0);

private:
    ToolType  m_currentTool = ToolType::None;
    ToolStyle m_style{};
    bool m_nextShadow = false;

    Shapes m_shapes;
    struct Change {
        size_t index;
        std::unique_ptr<AnnotationShape> alternate;
        bool changesShapeCount;
        std::vector<size_t> shadowToggles{};
        std::unique_ptr<Transform> transform{};
    };
    void AddShape(std::unique_ptr<AnnotationShape> shape);
    void RecordChange(size_t index, std::unique_ptr<AnnotationShape> alternate, bool changesShapeCount = false);
    bool ApplyHistory(std::vector<Change>& from, std::vector<Change>& to);
    struct PointerTarget { size_t shape; int handle; };
    std::optional<PointerTarget> HitPointer(POINT point, int tolerance, bool drawOver) const;
    void Renumber() noexcept;
    void UpdateDrawingEndpoint();

    std::vector<Change> m_undoStack, m_redoStack;
    std::unique_ptr<AnnotationShape> m_inProgressShape;
    std::optional<size_t> m_selected;
    struct PointerEdit {
        POINT start;
        int handle;
        std::unique_ptr<AnnotationShape> before;
    };
    std::optional<PointerEdit> m_pointerEdit;
    ToolType m_drawingTool = ToolType::None;
    POINT m_rawEndpoint{};
    bool m_constrainDrawing = false;

    bool  m_isDrawing = false;
};

} // namespace nskry
