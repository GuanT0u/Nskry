#pragma once
#include "core/image_edit_model.h"
#include "ui/editor_strip.h"

namespace nskry {

// Keep pixel spans and drawing commands in one chronological history. Only
// structural commands advance the image model. A new drawing after Undo
// invalidates later cuts through the engine's normal redo invalidation.
class EditorAnnotations {
    ImageEditModel m_model;
    AnnotationEngine m_engine;

public:
    explicit EditorAnnotations(int width = 0, int height = 0) : m_model(width, height) {}
    AnnotationEngine& Engine() { return m_engine; }
    const ImageEditModel& Model() const { return m_model; }

    bool Cut(bool columns, int first, int last, ImageRect crop) {
        ImageEditModel::PreparedCut preparedModel;
        if (!m_model.PrepareCut(columns, first, last, crop, preparedModel)) return false;
        auto strip = std::make_unique<EditorStrip>(columns, first, last);
        m_engine.PrepareTransform(*strip);
        m_model.ReserveCutUndo();
        m_engine.ReserveTransformSlot();
        m_model.CommitCut(std::move(preparedModel));
        m_engine.CommitPreparedTransform(std::move(strip));
        return true;
    }

    enum class Change { None, Drawing, Cut };
    Change History(bool redo) {
        if (!(redo ? m_engine.CanRedo() : m_engine.CanUndo())) return Change::None;
        const bool cut = m_engine.NextIsTransform(redo);
        if (cut && !m_model.CanHistory(redo)) return Change::None;
        if (cut) m_model.ReserveHistory(redo);
        m_engine.ReserveHistory(redo);
        if (cut && !(redo ? m_model.Redo() : m_model.Undo())) return Change::None;
        if (!(redo ? m_engine.Redo() : m_engine.Undo())) return Change::None;
        return cut ? Change::Cut : Change::Drawing;
    }

    void Draw(HDC target, HDC original, RECT image, int radius = 0,
              AnnotationEngine::TextDraft* draft = nullptr) const {
        if (!draft && m_engine.IsEmpty()) return;
        const int width = m_model.Width(), height = m_model.Height();
        Gdiplus::Graphics g(target);
        g.TranslateTransform(float(image.left), float(image.top));
        g.ScaleTransform(float(image.right - image.left) / width, float(image.bottom - image.top) / height);
        g.SetClip(Gdiplus::Rect(0, 0, width, height), Gdiplus::CombineModeIntersect);
        MosaicShape::SourceMap sample;
        if (m_model.HasCuts()) sample = [this](POINT p) {
            return POINT{m_model.SourceX(p.x), m_model.SourceY(p.y)};
        };
        m_engine.Draw(g, original, 0, 0, width, height, sample, draft);
        if (radius && !draft) m_engine.DrawSelection(g, radius);
    }
};
} // namespace nskry
