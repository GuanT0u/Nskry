#pragma once
#include "ui/annotation/annotation_engine.h"
#include <cstdint>

namespace nskry {

// Cut coordinates collapse onto first. Translation elsewhere is reversible.
// Only remember pen samples whose original position is lost at that seam.
class EditorStrip final : public AnnotationEngine::Transform {
    struct Sample { uint32_t index; LONG value; };
    enum class Kind : uint8_t { Removed, Alternate, Translate, Pen };
    struct Edit {
        size_t index;
        Kind kind;
        std::unique_ptr<AnnotationShape> alternate;
        std::vector<Sample> seam;
    };
    bool m_columns;
    LONG m_first, m_last;
    bool m_prepared{};
    size_t m_removedCount{};
    std::vector<Edit> m_edits;

    LONG& Axis(POINT& p) const noexcept { return m_columns ? p.x : p.y; }
    LONG Collapse(LONG v) const noexcept {
        return v <= m_first ? v : v >= m_last ? v - (m_last - m_first) : m_first;
    }

    void ApplyInPlace(AnnotationShape& target, Edit& edit, bool undo) noexcept {
        const LONG delta = m_last - m_first;
        switch (edit.kind) {
        case Kind::Removed:
            break;
        case Kind::Alternate:
            break;
        case Kind::Translate: {
            const LONG step = undo ? delta : -delta;
            if (auto* bounded = dynamic_cast<BoundedAnnotation*>(&target)) {
                Axis(bounded->startPt) += step;
                Axis(bounded->endPt) += step;
            } else {
                auto& text = static_cast<TextShape&>(target);
                Axis(text.pt) += step;
            }
            break;
        }
        case Kind::Pen: {
            auto& pen = static_cast<PenShape&>(target);
            auto& points = pen.points;
            if (points.empty()) break;
            if (undo) {
                if (edit.seam.empty()) {
                    RECT b = pen.Bounds();
                    const auto unshift = [&](LONG v) { return v > m_first ? v + delta : v; };
                    if (m_columns) { b.left = unshift(b.left); b.right = unshift(b.right); }
                    else { b.top = unshift(b.top); b.bottom = unshift(b.bottom); }
                    for (auto& point : points) {
                        auto& v = Axis(point);
                        if (v > m_first) v += delta;
                    }
                    pen.SetCachedBounds(b);
                } else {
                    for (auto& point : points) {
                        auto& v = Axis(point);
                        if (v > m_first) v += delta;
                    }
                    for (const auto& saved : edit.seam) Axis(points[saved.index]) = saved.value;
                    pen.InvalidateBounds();
                }
            } else {
                RECT b = pen.Bounds();
                if (m_columns) { b.left = Collapse(b.left); b.right = Collapse(b.right); }
                else { b.top = Collapse(b.top); b.bottom = Collapse(b.bottom); }
                for (auto& point : points) Axis(point) = Collapse(Axis(point));
                pen.SetCachedBounds(b);
            }
            break;
        }
        }
    }

public:
    EditorStrip(bool columns, int first, int last) : m_columns(columns),
        m_first((std::min)(first, last)), m_last((std::max)(first, last)) {}

    std::unique_ptr<Transform> Clone() const override {
        auto result = std::make_unique<EditorStrip>(m_columns, m_first, m_last);
        result->m_prepared = m_prepared;
        result->m_removedCount = m_removedCount;
        result->m_edits.reserve(m_edits.size());
        for (const auto& edit : m_edits)
            result->m_edits.push_back({edit.index, edit.kind,
                edit.alternate ? edit.alternate->Clone() : nullptr, edit.seam});
        return result;
    }

    void Prepare(const AnnotationEngine::Shapes& shapes) override {
        if (m_prepared) return;
        for (size_t i = 0; i < shapes.size(); ++i) {
            const auto& shape = shapes[i];
            const auto bounds = shape->Bounds();
            const auto lo = m_columns ? bounds.left : bounds.top;
            const auto hi = m_columns ? bounds.right : bounds.bottom;
            const bool removed = lo >= m_first && lo < m_last && hi <= m_last;
            if (!removed && hi <= m_first) continue;
            if (removed) {
                ++m_removedCount;
                m_edits.push_back({i, Kind::Removed, {}, {}});
            } else if (const auto* pen = dynamic_cast<const PenShape*>(shape.get())) {
                Edit edit{i, Kind::Pen, {}, {}};
                // Keep the left boundary fixed. Consecutive cuts at the
                // same seam must not keep saving previously collapsed points.
                if (lo <= m_last) {
                    const auto count = static_cast<uint32_t>(pen->points.size());
                    for (uint32_t j = 0; j < count; ++j) {
                        auto p = pen->points[j];
                        const LONG value = Axis(p);
                        if (value > m_first && value <= m_last) edit.seam.push_back({j, value});
                    }
                }
                m_edits.push_back(std::move(edit));
            } else if (lo >= m_last &&
                       (dynamic_cast<const BoundedAnnotation*>(shape.get()) ||
                        dynamic_cast<const TextShape*>(shape.get()))) {
                m_edits.push_back({i, Kind::Translate, {}, {}});
            } else {
                // Preserve endpoint direction and exact pre-cut text scaling across the seam.
                Edit edit{i, Kind::Alternate, shape->Clone(), {}};
                if (auto* bounded = dynamic_cast<BoundedAnnotation*>(edit.alternate.get())) {
                    Axis(bounded->startPt) = Collapse(Axis(bounded->startPt));
                    Axis(bounded->endPt) = Collapse(Axis(bounded->endPt));
                } else {
                    auto b = bounds;
                    if (m_columns) { b.left = Collapse(b.left); b.right = Collapse(b.right); }
                    else { b.top = Collapse(b.top); b.bottom = Collapse(b.bottom); }
                    edit.alternate->SetBoundsFrom(*shape, b);
                }
                m_edits.push_back(std::move(edit));
            }
        }
        m_prepared = true;
    }

    void ReserveUndo(AnnotationEngine::Shapes& shapes) const override {
        if (m_removedCount) shapes.reserve(shapes.size() + m_removedCount);
    }

    void Apply(AnnotationEngine::Shapes& shapes, bool undo) override {
        if (!m_prepared) Prepare(shapes);
        if (undo) {
            if (m_removedCount) {
                const size_t oldSize = shapes.size();
                const size_t newSize = oldSize + m_removedCount;
                shapes.resize(newSize);
                size_t readPos = oldSize;
                auto remIt = m_edits.rbegin();
                for (size_t idx = newSize; idx-- > 0;) {
                    while (remIt != m_edits.rend() && remIt->kind != Kind::Removed) ++remIt;
                    if (remIt == m_edits.rend()) break;
                    if (remIt->index == idx) {
                        shapes[idx] = std::move(remIt->alternate);
                        ++remIt;
                    } else {
                        --readPos;
                        if (readPos != idx) shapes[idx] = std::move(shapes[readPos]);
                    }
                }
            }
            for (auto& edit : m_edits) {
                if (edit.kind == Kind::Removed) continue;
                if (edit.kind == Kind::Alternate) edit.alternate.swap(shapes[edit.index]);
                else ApplyInPlace(*shapes[edit.index], edit, true);
            }
        } else {
            for (auto& edit : m_edits) {
                if (edit.kind == Kind::Removed) edit.alternate = std::move(shapes[edit.index]);
                else if (edit.kind == Kind::Alternate) edit.alternate.swap(shapes[edit.index]);
                else ApplyInPlace(*shapes[edit.index], edit, false);
            }
            if (m_removedCount) {
                std::erase_if(shapes, [](const auto& s) { return !s; });
            }
        }
    }
};
} // namespace nskry
