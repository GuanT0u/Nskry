#pragma once
#include "inspection.h"
#include "ui/annotation/annotation_engine.h"
#include "ui/annotation/number_shape.h"

namespace studio {
using namespace nskry;
struct Properties {
    COLORREF color{};
    int size{};
    bool canFill{}, filled{}, number{}, mosaic{}, text{};
    int style{};
};

inline Properties Read(const AnnotationEngine &e) {
    const auto *shape = e.SelectedShape();
    Properties p{e.GetColor(), e.GetStrokeWidth()};
    if (!shape) {
        auto t = e.GetTool();
        p.number = t == ToolType::Number;
        p.mosaic = t == ToolType::Mosaic;
        p.text = t == ToolType::Text;
        p.canFill = t == ToolType::Rect || t == ToolType::Ellipse;
        p.filled = e.IsFilled();
        if (p.text)
            p.size = e.GetFontSize();
        if (p.mosaic)
            p.size = e.GetMosaicBlockSize();
    } else if (auto s = dynamic_cast<const RectShape *>(shape))
        p = {s->color, s->strokeWidth, true, s->filled};
    else if (auto s = dynamic_cast<const EllipseShape *>(shape))
        p = {s->color, s->strokeWidth, true, s->filled};
    else if (auto s = dynamic_cast<const ArrowShape *>(shape))
        p = {s->color, s->strokeWidth};
    else if (auto s = dynamic_cast<const PenShape *>(shape))
        p = {s->color, s->strokeWidth};
    else if (auto s = dynamic_cast<const Dimension *>(shape))
        p = {s->color, s->strokeWidth};
    else if (auto s = dynamic_cast<const LineShape *>(shape))
        p = {s->ColorValue(), s->StrokeWidth()};
    else if (auto s = dynamic_cast<const TextShape *>(shape)) {
        p.color = s->color;
        p.size = s->fontSize;
        p.text = true;
    } else if (auto s = dynamic_cast<const NumberShape *>(shape)) {
        p.color = s->ColorValue();
        p.style = s->Style();
        p.number = true;
        auto b = s->Bounds();
        p.size = std::max(1L, (b.right - b.left - 18) / 4);
    } else if (auto s = dynamic_cast<const MosaicShape *>(shape)) {
        p.size = s->blockSize;
        p.mosaic = true;
    }
    return p;
}
inline void Apply(AnnotationEngine &e, Properties p) {
    if (!e.HasSelection()) {
        e.SetColor(p.color);
        if (p.text)
            e.SetFontSize(p.size);
        else if (p.mosaic)
            e.SetMosaicBlockSize(p.size);
        else
            e.SetStrokeWidth(p.size);
        if (p.canFill)
            e.SetFilled(p.filled);
        return;
    }
    const auto old = Read(e);
    e.EditSelected([&](AnnotationShape &shape) {
        auto stroke = [&](auto *s) {
            s->color = p.color;
            s->strokeWidth = p.size;
        };
        if (auto s = dynamic_cast<RectShape *>(&shape)) {
            stroke(s);
            s->filled = p.filled;
        } else if (auto s = dynamic_cast<EllipseShape *>(&shape)) {
            stroke(s);
            s->filled = p.filled;
        } else if (auto s = dynamic_cast<ArrowShape *>(&shape))
            stroke(s);
        else if (auto s = dynamic_cast<PenShape *>(&shape))
            stroke(s);
        else if (auto s = dynamic_cast<Dimension *>(&shape))
            stroke(s);
        else if (auto s = dynamic_cast<LineShape *>(&shape))
            s->SetStroke(p.color, p.size);
        else if (auto s = dynamic_cast<TextShape *>(&shape)) {
            s->color = p.color;
            s->fontSize = p.size;
            s->SetText(s->text);
        } else if (auto s = dynamic_cast<NumberShape *>(&shape)) {
            s->SetColor(p.color);
            s->SetStyle(p.style);
            if (old.size != p.size) {
                const auto [l, t, r, b] = s->Bounds();
                int x = (l + r) / 2, y = (t + b) / 2, d = 9 + 2 * p.size;
                s->SetBoundsFrom(*s, {x - d, y - d, x + d, y + d});
            }
        } else if (auto s = dynamic_cast<MosaicShape *>(&shape))
            s->blockSize = p.size;
        else
            return false;
        return true;
    });
}
} // namespace studio
