#include "pch.h"
#include "ui/annotation/annotation_engine.h"
#include "ui/annotation/number_shape.h"
#include <numbers>
#include <climits>
#include <utility>

namespace nskry {
namespace {
bool SupportsConstraint(ToolType tool) {
    return tool == ToolType::Rect || tool == ToolType::Ellipse || tool == ToolType::Line || tool == ToolType::Arrow;
}

int Octant(POINT start, POINT end) {
    const auto angle = std::atan2(double(end.y) - start.y, double(end.x) - start.x);
    return (int(std::lround(angle / (std::numbers::pi / 4))) + 8) % 8;
}

POINT ConstrainedEndpoint(ToolType tool, POINT start, POINT end) {
    const LONG dx = end.x - start.x, dy = end.y - start.y;
    if (tool == ToolType::Rect || tool == ToolType::Ellipse) {
        const LONG side = (std::max)(std::abs(dx), std::abs(dy));
        return {start.x + (dx < 0 ? -side : side), start.y + (dy < 0 ? -side : side)};
    }
    constexpr POINT directions[]{{1, 0}, {1, 1}, {0, 1}, {-1, 1}, {-1, 0}, {-1, -1}, {0, -1}, {1, -1}};
    const auto direction = directions[Octant(start, end)];
    const double length = std::hypot(double(dx), double(dy));
    const LONG step = std::lround(direction.x && direction.y ? length / std::numbers::sqrt2 : length);
    return {start.x + direction.x * step, start.y + direction.y * step};
}
// 4..7 are left, right, top and bottom. Use one geometry for paint and input.
RECT EdgeGrip(RECT b, int handle, int radius) {
    const bool vertical = handle < 6;
    const LONG length = vertical ? b.bottom - b.top : b.right - b.left;
    const LONG r = (std::max)(1L, (std::min)(LONG(radius), length / 5));
    const LONG half = length < 10 * r ? r : (std::min)(3 * r, length / 6);
    const LONG x = vertical ? (handle == 4 ? b.left : b.right) : (b.left + b.right) / 2;
    const LONG y = vertical ? (b.top + b.bottom) / 2 : (handle == 6 ? b.top : b.bottom);
    const LONG dx = vertical ? r : half, dy = vertical ? half : r;
    return {x - dx, y - dy, x + dx + 1, y + dy + 1};
}
} // namespace

AnnotationEngine AnnotationEngine::Clone() const {
    AnnotationEngine copy;
    copy.m_currentTool = m_currentTool;
    copy.m_style = m_style;
    copy.m_nextShadow = m_nextShadow;
    for (const auto& shape : m_shapes) copy.m_shapes.push_back(shape->Clone());
    const auto cloneHistory = [](const auto& source, auto& destination) {
        for (const auto& change : source)
            destination.push_back({change.index, change.alternate ? change.alternate->Clone() : nullptr,
                                   change.changesShapeCount, change.shadowToggles,
                                   change.transform ? change.transform->Clone() : nullptr});
    };
    cloneHistory(m_undoStack, copy.m_undoStack);
    cloneHistory(m_redoStack, copy.m_redoStack);
    return copy;
}

void AnnotationEngine::CommitPreparedTransform(std::unique_ptr<Transform> transform) noexcept {
    // Caller must have called PrepareTransform() and ReserveTransformSlot() first.
    ClearSelection();
    m_undoStack.push_back({0, nullptr, false, {}, std::move(transform)});
    m_undoStack.back().transform->Apply(m_shapes, false);
    Renumber();
    m_redoStack.clear();
}

void AnnotationEngine::ApplyTransform(std::unique_ptr<Transform> transform) {
    PrepareTransform(*transform);
    ReserveTransformSlot();
    CommitPreparedTransform(std::move(transform));
}

bool AnnotationEngine::NextIsTransform(bool redo) const {
    const auto& history = redo ? m_redoStack : m_undoStack;
    return !history.empty() && history.back().transform != nullptr;
}

void AnnotationEngine::ReserveHistory(bool redo) {
    const auto& from = redo ? m_redoStack : m_undoStack;
    auto& to = redo ? m_undoStack : m_redoStack;
    if (from.empty()) return;
    to.reserve(to.size() + 1);
    const auto& change = from.back();
    if (change.transform) {
        if (!redo) change.transform->ReserveUndo(m_shapes);
    } else if (change.changesShapeCount && change.alternate) {
        m_shapes.reserve(m_shapes.size() + 1);
    }
}

void AnnotationEngine::ToggleShadow() {
    if (!m_selected) {
        m_nextShadow = !m_nextShadow;
        return;
    }
    const auto i = *m_selected;
    m_undoStack.push_back({i, nullptr, false, {i}});
    m_redoStack.clear();
    m_shapes[i]->shadow = !m_shapes[i]->shadow;
}

void AnnotationEngine::SetAllShadows(bool enabled) {
    Change change{};
    for (size_t i = 0; i < m_shapes.size(); ++i)
        if (m_shapes[i]->shadow != enabled) change.shadowToggles.push_back(i);
    if (change.shadowToggles.empty()) return;
    m_undoStack.push_back(std::move(change));
    m_redoStack.clear();
    for (auto i : m_undoStack.back().shadowToggles) m_shapes[i]->shadow = enabled;
}

AnnotationEngine::TextDraft AnnotationEngine::DraftText(POINT origin, std::optional<size_t> target) const {
    if (target && *target < m_shapes.size())
        if (const auto* text = dynamic_cast<const TextShape*>(m_shapes[*target].get()))
            return {*text, target};
    TextShape shape(origin, L"", m_style.color, m_style.fontSize);
    shape.shadow = m_nextShadow;
    return {std::move(shape), std::nullopt};
}

void AnnotationEngine::Renumber() noexcept {
    size_t ordinal = 0;
    for (auto& shape : m_shapes)
        if (auto* number = dynamic_cast<NumberShape*>(shape.get())) number->ordinal = ++ordinal;
}

void AnnotationEngine::OnMouseDown(POINT localPt, int numberStyle) {
    if (m_currentTool == ToolType::None) return;

    m_isDrawing = true;
    m_drawingTool = m_currentTool;
    m_rawEndpoint = localPt;
    m_constrainDrawing = false;

    switch (m_drawingTool) {
    case ToolType::Number: {
        size_t ordinal = 1;
        for (auto it = m_shapes.rbegin(); it != m_shapes.rend(); ++it) {
            if (auto* last = dynamic_cast<const NumberShape*>(it->get())) {
                ordinal = last->ordinal + 1;
                break;
            }
        }
        m_inProgressShape = std::make_unique<NumberShape>(
            localPt, 9 + 2 * m_style.strokeWidth, m_style.color, numberStyle, ordinal);
        break;
    }
    case ToolType::Rect:
        m_inProgressShape = std::make_unique<RectShape>(
            localPt, localPt, m_style.color, m_style.strokeWidth, m_style.filled);
        break;
    case ToolType::Ellipse:
        m_inProgressShape = std::make_unique<EllipseShape>(
            localPt, localPt, m_style.color, m_style.strokeWidth, m_style.filled);
        break;
    case ToolType::Arrow:
        m_inProgressShape = std::make_unique<ArrowShape>(
            localPt, localPt, m_style.color, m_style.strokeWidth);
        break;
    case ToolType::Line:
        m_inProgressShape = std::make_unique<LineShape>(localPt, localPt, m_style.color, m_style.strokeWidth);
        break;
    case ToolType::Pen:
        m_inProgressShape = std::make_unique<PenShape>(
            localPt, m_style.color, m_style.strokeWidth);
        break;
    case ToolType::Mosaic:
        m_inProgressShape = std::make_unique<MosaicShape>(
            localPt, localPt, m_style.mosaicBlockSize);
        break;
    default:
        break;
    }
    if (m_inProgressShape) m_inProgressShape->shadow = m_nextShadow;
}

void AnnotationEngine::SetTool(ToolType tool) {
    if (tool != m_currentTool) ClearSelection();
    m_currentTool = tool;
}

std::optional<AnnotationEngine::PointerTarget> AnnotationEngine::HitPointer(POINT point, int tolerance,
                                                                         bool drawOver) const {
    if (drawOver && m_currentTool != ToolType::None) return std::nullopt;
    if (m_selected) {
        const auto& shape = *m_shapes[*m_selected];
        const auto handles = shape.Handles();
        const auto bounds = shape.Bounds();
        int best = -1;
        long long distance = LLONG_MAX;
        // When the whole side is shorter than two corner hit targets, its
        // center must still be reachable. Prefer the nearest visible grip.
        const auto consider = [&](int handle, LONG x, LONG y) {
            const long long dx = point.x - x, dy = point.y - y;
            const auto d = dx * dx + dy * dy;
            if (d < distance) { best = handle; distance = d; }
        };
        for (int i = 0; i < shape.HandleCount(); ++i) {
            if (std::abs(point.x - handles[i].x) <= tolerance && std::abs(point.y - handles[i].y) <= tolerance)
                consider(i, handles[i].x, handles[i].y);
        }
        if (shape.HandleCount() == 4) {
            for (int handle = 4; handle < 8; ++handle) {
                const auto grip = EdgeGrip(bounds, handle, tolerance);
                if (::PtInRect(&grip, point))
                    consider(handle, (grip.left + grip.right - 1) / 2, (grip.top + grip.bottom - 1) / 2);
            }
        }
        if (best >= 0) return PointerTarget{*m_selected, best};
    }
    for (size_t i = m_shapes.size(); i > 0; --i) {
        if (m_shapes[i - 1]->HitTest(point, tolerance)) return PointerTarget{i - 1, -1};
    }
    return std::nullopt;
}

bool AnnotationEngine::BeginPointerEdit(POINT point, int tolerance, bool drawOver) {
    if (const auto target = HitPointer(point, tolerance, drawOver)) {
        m_selected = target->shape;
        m_rawEndpoint = point;
        m_pointerEdit = PointerEdit{point, target->handle, m_shapes[*m_selected]->Clone()};
        return true;
    }
    m_selected.reset();
    return false;
}

HCURSOR AnnotationEngine::PointerCursor(POINT point, int tolerance, bool drawOver, bool showToolCursor) const {
    if (m_isDrawing) return ::LoadCursorW(nullptr, IDC_CROSS);
    const auto target = m_pointerEdit ? std::optional{PointerTarget{*m_selected, m_pointerEdit->handle}}
                                      : HitPointer(point, tolerance, drawOver);
    if (target) {
        if (target->handle >= 4) return ::LoadCursorW(nullptr, target->handle < 6 ? IDC_SIZEWE : IDC_SIZENS);
        if (target->handle < 0) return ::LoadCursorW(nullptr, IDC_SIZEALL);
        const auto& shape = m_pointerEdit ? *m_pointerEdit->before : *m_shapes[target->shape];
        if (shape.HandleCount() == 2) {
            const auto handles = shape.Handles();
            const LPCWSTR cursors[]{IDC_SIZEWE, IDC_SIZENWSE, IDC_SIZENS, IDC_SIZENESW};
            return ::LoadCursorW(nullptr, cursors[Octant(handles[0], handles[1]) % 4]);
        }
        return ::LoadCursorW(nullptr, target->handle == 1 || target->handle == 2 ? IDC_SIZENESW : IDC_SIZENWSE);
    }
    if (!showToolCursor || m_currentTool == ToolType::None) return nullptr;
    return ::LoadCursorW(nullptr, m_currentTool == ToolType::Text ? IDC_IBEAM : IDC_CROSS);
}

void AnnotationEngine::UpdateDrawingEndpoint() {
    auto& shape = static_cast<BoundedAnnotation&>(*m_inProgressShape);
    shape.endPt = m_constrainDrawing ? ConstrainedEndpoint(m_drawingTool, shape.startPt, m_rawEndpoint) : m_rawEndpoint;
}

bool AnnotationEngine::SetDrawingConstraint(bool enabled) {
    if (m_pointerEdit && m_pointerEdit->handle >= 0 && m_pointerEdit->before->HandleCount() == 2) {
        OnMouseMove(m_rawEndpoint, enabled);
        return true;
    }
    if (!m_isDrawing || !m_inProgressShape || !SupportsConstraint(m_drawingTool)) return false;
    if (m_constrainDrawing != enabled) {
        m_constrainDrawing = enabled;
        UpdateDrawingEndpoint();
    }
    return true;
}

void AnnotationEngine::OnMouseMove(POINT localPt, bool constrain) {
    if (m_pointerEdit) {
        const auto& drag = *m_pointerEdit;
        m_rawEndpoint = localPt;
        POINT delta{localPt.x - drag.start.x, localPt.y - drag.start.y};
        if (constrain && drag.handle >= 0 && drag.before->HandleCount() == 2) {
            const auto ends = drag.before->Handles();
            const auto moving = ends[drag.handle];
            // Preserve the grab offset and anchor the opposite endpoint, even for reversed arrows.
            const auto snapped = ConstrainedEndpoint(ToolType::Line, ends[1 - drag.handle],
                                                     {moving.x + delta.x, moving.y + delta.y});
            delta = {snapped.x - moving.x, snapped.y - moving.y};
        }
        m_shapes[*m_selected]->EditFrom(*drag.before, drag.handle, delta);
        return;
    }
    if (!m_isDrawing || !m_inProgressShape) return;

    if (m_drawingTool == ToolType::Number) {
        static_cast<NumberShape*>(m_inProgressShape.get())->Place(localPt);
    } else if (m_drawingTool == ToolType::Pen) {
        static_cast<PenShape*>(m_inProgressShape.get())->AddPoint(localPt);
    } else {
        m_rawEndpoint = localPt;
        m_constrainDrawing = constrain && SupportsConstraint(m_drawingTool);
        UpdateDrawingEndpoint();
    }
}

void AnnotationEngine::OnMouseUp(POINT localPt, bool constrain) {
    if (m_pointerEdit) {
        const auto start = m_pointerEdit->start;
        if (start.x != localPt.x || start.y != localPt.y) {
            OnMouseMove(localPt, constrain);
            RecordChange(*m_selected, std::move(m_pointerEdit->before));
        } else {
            m_shapes[*m_selected] = std::move(m_pointerEdit->before);
        }
        m_pointerEdit.reset();
        return;
    }
    if (!m_isDrawing) return;
    OnMouseMove(localPt, constrain);
    m_isDrawing = false;
    if (m_inProgressShape) AddShape(std::move(m_inProgressShape));
}

void AnnotationEngine::CancelPointer() {
    if (m_pointerEdit) m_shapes[*m_selected] = std::move(m_pointerEdit->before);
    m_pointerEdit.reset();
    m_inProgressShape.reset();
    m_isDrawing = false;
}

bool AnnotationEngine::ClearSelection() {
    CancelPointer();
    return std::exchange(m_selected, std::nullopt).has_value();
}

bool AnnotationEngine::DeleteSelected() {
    if (!m_selected || m_pointerEdit || m_isDrawing) return false;
    const auto index = *m_selected;
    auto shape = m_shapes.begin() + index;
    RecordChange(index, std::move(*shape), true);
    m_shapes.erase(shape);
    Renumber();
    m_selected.reset();
    return true;
}

std::optional<AnnotationEngine::TextTarget> AnnotationEngine::SelectTextAt(POINT point, int tolerance) {
    for (size_t i = m_shapes.size(); i > 0; --i) {
        const auto* text = dynamic_cast<const TextShape*>(m_shapes[i - 1].get());
        if (!text || !text->HitTest(point, tolerance)) continue;
        m_selected = i - 1;
        return TextTarget{i - 1, text->pt, text->text};
    }
    return std::nullopt;
}

void AnnotationEngine::CommitText(POINT localPt, std::optional<size_t> target, std::wstring text) {
    if (text.empty()) return;
    if (!target) {
        AddShape(std::make_unique<TextShape>(localPt, std::move(text), m_style.color, m_style.fontSize));
        return;
    }
    if (*target >= m_shapes.size()) return;
    auto* shape = dynamic_cast<TextShape*>(m_shapes[*target].get());
    if (!shape || shape->text == text) return;
    auto before = shape->Clone();
    shape->SetText(std::move(text));
    RecordChange(*target, std::move(before));
}

void AnnotationEngine::AddShape(std::unique_ptr<AnnotationShape> shape) {
    shape->shadow = std::exchange(m_nextShadow, false);
    const auto index = m_shapes.size();
    m_shapes.push_back(std::move(shape));
    RecordChange(index, nullptr, true);
}

void AnnotationEngine::RecordChange(size_t index, std::unique_ptr<AnnotationShape> alternate, bool changesShapeCount) {
    m_undoStack.push_back({index, std::move(alternate), changesShapeCount});
    m_redoStack.clear();
}

bool AnnotationEngine::ApplyHistory(std::vector<Change>& from, std::vector<Change>& to) {
    if (from.empty()) return false;
    ReserveHistory(&from == &m_redoStack);
    ClearSelection();
    auto& change = from.back();
    if (change.transform) {
        change.transform->Apply(m_shapes, &from == &m_undoStack);
    } else if (!change.shadowToggles.empty()) {
        for (auto i : change.shadowToggles) m_shapes[i]->shadow = !m_shapes[i]->shadow;
    } else if (change.changesShapeCount) {
        const auto position = m_shapes.begin() + change.index;
        if (change.alternate) {
            m_shapes.insert(position, std::move(change.alternate));
        } else {
            change.alternate = std::move(*position);
            m_shapes.erase(position);
        }
    } else {
        change.alternate.swap(m_shapes[change.index]);
        m_selected = change.index;
    }
    if (change.transform || change.changesShapeCount) Renumber();
    to.push_back(std::move(change));
    from.pop_back();
    return true;
}

bool AnnotationEngine::Undo() { return ApplyHistory(m_undoStack, m_redoStack); }
bool AnnotationEngine::Redo() { return ApplyHistory(m_redoStack, m_undoStack); }

void AnnotationEngine::Clear() {
    ClearSelection();
    m_nextShadow = false;
    m_shapes.clear();
    m_undoStack.clear();
    m_redoStack.clear();
}

int AnnotationEngine::HandleRadius(RECT viewport, int width, int height, UINT dpi) {
    const int radius = ::MulDiv(5, dpi ? dpi : 96, 96);
    const int screenWidth = (std::max)(1L, viewport.right - viewport.left);
    const int screenHeight = (std::max)(1L, viewport.bottom - viewport.top);
    return (std::max)({2, ::MulDiv(radius, width, screenWidth), ::MulDiv(radius, height, screenHeight)});
}

void AnnotationEngine::DrawSelection(Gdiplus::Graphics& graphics, int radius) const {
    if (!m_selected || radius <= 0) return;
    using namespace Gdiplus;
    const auto& shape = *m_shapes[*m_selected];
    const auto bounds = shape.Bounds();
    const auto handles = shape.Handles();
    const REAL width = (std::max)(1.0f, radius * 0.25f);
    const Color outline(255, 0, 89, 164);
    Pen border(outline, width);
    Pen shadow(Color(255, 255, 255, 255), width * 2.5f);
    if (shape.HandleCount() > 2) {
        const auto w = (std::max)(1L, bounds.right - bounds.left);
        const auto h = (std::max)(1L, bounds.bottom - bounds.top);
        graphics.DrawRectangle(&shadow, REAL(bounds.left), REAL(bounds.top), REAL(w), REAL(h));
        border.SetDashStyle(DashStyleDash);
        graphics.DrawRectangle(&border, REAL(bounds.left), REAL(bounds.top), REAL(w), REAL(h));
        border.SetDashStyle(DashStyleSolid);
    }
    const SolidBrush fill(Color(255, 255, 255, 255));
    const int corner = shape.HandleCount() == 2 ? radius :
        (std::max)(1, (std::min)({radius, int(bounds.right - bounds.left) / 5, int(bounds.bottom - bounds.top) / 5}));
    for (int i = 0; i < shape.HandleCount(); ++i) {
        const RectF handle(REAL(handles[i].x - corner), REAL(handles[i].y - corner), REAL(2 * corner), REAL(2 * corner));
        graphics.FillRectangle(&fill, handle);
        graphics.DrawRectangle(&border, handle);
    }
    if (shape.HandleCount() == 4) {
        for (int i = 4; i < 8; ++i) {
            const auto r = EdgeGrip(bounds, i, radius);
            const RectF grip(REAL(r.left), REAL(r.top), REAL(r.right-r.left-1), REAL(r.bottom-r.top-1));
            if (grip.Width == grip.Height) {
                graphics.FillEllipse(&fill, grip);
                graphics.DrawEllipse(&border, grip);
            } else {
                graphics.FillRectangle(&fill, grip);
                graphics.DrawRectangle(&border, grip);
            }
        }
    }
}

void AnnotationEngine::Draw(Gdiplus::Graphics& g, HDC hdcBase, int baseOffsetX, int baseOffsetY, int baseW, int baseH,
                            const MosaicShape::SourceMap& map, TextDraft* draft) const {
    Gdiplus::RectF clipBounds{};
    const bool hasClip = g.GetVisibleClipBounds(&clipBounds) == Gdiplus::Ok;
    if (hasClip && (clipBounds.Width <= 0.0f || clipBounds.Height <= 0.0f)) return;

    g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
    g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
    g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

    const float clipRight = clipBounds.X + clipBounds.Width;
    const float clipBottom = clipBounds.Y + clipBounds.Height;
    const auto draw = [&](AnnotationShape* shape, bool allowCull) {
        if (allowCull && hasClip) {
            const RECT b = shape->Bounds();
            const int pad = shape->InkMargin() + (shape->shadow ? 4 : 0);
            if (float(b.right + pad) < clipBounds.X || float(b.left - pad) > clipRight ||
                float(b.bottom + pad) < clipBounds.Y || float(b.top - pad) > clipBottom) {
                return;
            }
        }
        if (shape->shadow) {
            const auto state = g.Save();
            g.TranslateTransform(2.f, 2.f);
            shape->Draw(g, hdcBase, baseOffsetX, baseOffsetY, baseW, baseH, true);
            g.Restore(state);
        }
        if (map) {
            if (auto mosaic = dynamic_cast<MosaicShape*>(shape)) {
                mosaic->DrawMapped(g, hdcBase, baseOffsetX, baseOffsetY, baseW, baseH, map);
                return;
            }
        }
        shape->Draw(g, hdcBase, baseOffsetX, baseOffsetY, baseW, baseH);
    };
    for (size_t i = 0; i < m_shapes.size(); ++i) {
        const bool isDraftTarget = draft && draft->target == i;
        draw(isDraftTarget ? &draft->shape : m_shapes[i].get(), !isDraftTarget);
    }
    if (draft) {
        if (!draft->target) draw(&draft->shape, false);
        draft->shape.DrawCaret(g, draft->first, draft->last);
    }
    if (m_inProgressShape) draw(m_inProgressShape.get(), false);
}

HBITMAP AnnotationEngine::BakeToBitmap(HDC hdcBase, RECT baseLocalRect, int outW, int outH) {
    if (!hdcBase || outW <= 0 || outH <= 0) return nullptr;

    HDC hdcScreen = ::GetDC(nullptr);
    HDC hdcMem    = ::CreateCompatibleDC(hdcScreen);
    HBITMAP hbmp  = ::CreateCompatibleBitmap(hdcScreen, outW, outH);
    HGDIOBJ old   = ::SelectObject(hdcMem, hbmp);

    // 1. Copy base image to output bitmap
    ::BitBlt(hdcMem, 0, 0, outW, outH,
             hdcBase, baseLocalRect.left, baseLocalRect.top, SRCCOPY);

    // 2. Render all annotations on top
    {
        Gdiplus::Graphics g(hdcMem);
        Draw(g, hdcBase, baseLocalRect.left, baseLocalRect.top, baseLocalRect.left + outW, baseLocalRect.top + outH);
    }

    ::SelectObject(hdcMem, old);
    ::DeleteDC(hdcMem);
    ::ReleaseDC(nullptr, hdcScreen);

    return hbmp;
}

std::vector<uint32_t> AnnotationEngine::RenderOverlayRgba(HDC hdcBase, int baseOffsetX, int baseOffsetY, int outW, int outH, int selectionRadius) {
    if (IsEmpty() || outW <= 0 || outH <= 0) return {};

    std::vector<uint32_t> pixels(outW * outH, 0); // 0 = fully transparent ARGB

    Gdiplus::Bitmap bmp(outW, outH, outW * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE*>(pixels.data()));
    Gdiplus::Graphics g(&bmp);

    Draw(g, hdcBase, baseOffsetX, baseOffsetY, baseOffsetX + outW, baseOffsetY + outH);

    DrawSelection(g, selectionRadius);
    return pixels;
}

} // namespace nskry
