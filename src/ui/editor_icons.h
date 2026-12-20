#pragma once
#include <initializer_list>
#include <memory>
#include "ui/annotation/annotation_shape.h"
#include "ui/toolbar_glyph.h"

namespace nskry {
inline EditorIcon IconForTool(ToolType tool) {
    switch (tool) {
    case ToolType::Rect: return EditorIcon::Rectangle;
    case ToolType::Ellipse: return EditorIcon::Ellipse;
    case ToolType::Arrow: return EditorIcon::Arrow;
    case ToolType::Pen: return EditorIcon::Pen;
    case ToolType::Mosaic: return EditorIcon::Mosaic;
    case ToolType::Line: return EditorIcon::Line;
    case ToolType::Number: return EditorIcon::Number;
    case ToolType::Text: return EditorIcon::Text;
    default: return EditorIcon::None;
    }
}

} // namespace nskry
