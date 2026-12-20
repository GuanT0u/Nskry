#include "canvas.h"
#include <stdexcept>

namespace studio {
POINT Layer::vectorToSource(POINT d) const {
    switch (turns) {
    case 1:
        return {d.y, -d.x};
    case 2:
        return {-d.x, -d.y};
    case 3:
        return {-d.y, d.x};
    default:
        return d;
    }
}
POINT Layer::local(POINT p) const {
    auto v = vectorToSource({p.x - x, p.y - y});
    int a = turns % 2 ? height() : width(), b = turns % 2 ? width() : height();
    if (turns == 2 || turns == 3)
        v.x += a - 1;
    if (turns == 1 || turns == 2)
        v.y += b - 1;
    return {crop.left + MulDiv(v.x, sw(), a), crop.top + MulDiv(v.y, sh(), b)};
}
Gdiplus::Matrix Layer::transform(float ox, float oy, float zoom) const {
    const float w = width() * zoom, h = height() * zoom;
    const float dx = ox + x * zoom, dy = oy + y * zoom;
    const float u = crop.left, v = crop.top;
    switch (turns) {
    case 1:
        return {0, h / sw(), -w / sh(), 0, dx + w + v * w / sh(), dy - u * h / sw()};
    case 2:
        return {-w / sw(), 0, 0, -h / sh(), dx + w + u * w / sw(), dy + h + v * h / sh()};
    case 3:
        return {0, -h / sw(), w / sh(), 0, dx - v * w / sh(), dy + h + u * h / sw()};
    default:
        return {w / sw(), 0, 0, h / sh(), dx - u * w / sw(), dy - v * h / sh()};
    }
}
void Canvas::Reflow() {
    if (scene.layout == Layout::Row || scene.layout == Layout::Column)
        scene.Arrange(scene.layout);
}
void Canvas::Rotate(int steps) {
    auto previous = scene;
    Current().turns = (Current().turns + steps + 4) % 4;
    Reflow();
    Commit(std::move(previous));
}
void Canvas::Trim(RECT source) {
    auto &l = Current();
    RECT full{0, 0, l.image->w, l.image->h};
    if (!IntersectRect(&source, &full, &source))
        return;
    auto previous = scene;
    Marks().ClearSelection();
    l.crop = {int(source.left), int(source.top), int(full.right - source.right), int(full.bottom - source.bottom)};
    Reflow();
    Commit(std::move(previous));
}
RECT Scene::Bounds() const {
    RECT result{};
    for (auto &layer : layers) {
        auto r = layer.rect();
        UnionRect(&result, &result, &r);
    }
    InflateRect(&result, backdrop.padding, backdrop.padding);
    return result;
}
void Scene::Arrange(Layout mode) {
    if (layout == Layout::Overlay) {
        for (auto &l : layers) {
            l.compareX = l.x;
            l.compareY = l.y;
            l.compareOpacity = l.opacity;
        }
    }
    const bool keepOpacity = layout == mode && (mode == Layout::Row || mode == Layout::Column);
    layout = mode;
    if (mode == Layout::Free)
        return;
    int x = 0, y = 0;
    for (auto &layer : layers) {
        layer.x = mode == Layout::Overlay ? layer.compareX : x;
        layer.y = mode == Layout::Overlay ? layer.compareY : y;
        if (!keepOpacity)
            layer.opacity = 100;
        if (mode == Layout::Overlay)
            layer.opacity =
                layer.compareOpacity >= 0 ? layer.compareOpacity : (&layer == &layers.front() ? 100 : 50);
        if (mode == Layout::Row)
            x += layer.width();
        if (mode == Layout::Column)
            y += layer.height();
    }
}
void Canvas::Select(int index) {
    if (!scene.layers.empty())
        Marks().ClearSelection();
    scene.active = index;
}
void Canvas::Discard(std::vector<Change> &entries, size_t count, bool redo) noexcept {
    for (size_t i = 0; i < count; ++i)
        if (auto p = entries[i].edited.lock())
            p->marks.DiscardOldestHistory(redo);
    entries.erase(entries.begin(), entries.begin() + count);
}
void Canvas::TrimHistory(bool redo) noexcept {
    auto &entries = redo ? future : past;
    if (entries.size() > MaxHistory)
        Discard(entries, entries.size() - MaxHistory, redo);
    // Only a layer insertion/removal can change the set of retained pictures.
    if (entries.empty() || !entries.back().scene || entries.back().scene->layers.size() == scene.layers.size())
        return;
    // Keep a contiguous suffix. A transition introduces at most one new picture.
    std::array<const Picture *, 32 + MaxHistory> seen{};
    size_t used = 0;
    for (auto &l : scene.layers)
        seen[used++] = l.image.get();
    size_t remaining = HistoryPixelBudget;
    for (size_t i = entries.size(); i > 0; --i) {
        const auto &old = entries[i - 1].scene;
        if (!old)
            continue;
        for (auto &l : old->layers) {
            auto *p = l.image.get();
            auto end = seen.begin() + used;
            if (std::find(seen.begin(), end, p) != end)
                continue;
            size_t bytes = size_t(p->w) * p->h * 4;
            if (bytes > remaining || used == seen.size()) {
                Discard(entries, i, redo);
                return;
            }
            seen[used++] = p;
            remaining -= bytes;
        }
    }
}
void Canvas::Record(Change change) {
    ++revision;
    past.push_back(std::move(change));
    Discard(future, future.size(), true);
    TrimHistory(false);
}
void Canvas::Commit(Scene before) {
    if (before.layers.empty()) {
        ++revision;
        return;
    }
    if (before == scene)
        return;
    Record({std::move(before), 0});
}
void Canvas::MarkEdited(size_t oldDepth) {
    if (Marks().HistoryDepth() != oldDepth)
        Record({{}, scene.active, Current().image});
}
void Canvas::Add(Image image) {
    if (!image || scene.layers.size() >= 32)
        throw std::invalid_argument("image limit");
    auto before = scene;
    scene.layers.reserve(scene.layers.size() + 1);
    auto b = scene.Bounds();
    InflateRect(&b, -scene.backdrop.padding, -scene.backdrop.padding);
    if (!scene.layers.empty())
        Marks().ClearSelection();
    if (scene.layout == Layout::Overlay)
        scene.layers.push_back({std::move(image), 0, 0, 50});
    else
        scene.layers.push_back({std::move(image), b.right, b.top});
    scene.layers.back().id = nextId++;
    scene.active = int(scene.layers.size()) - 1;
    scene.Arrange(scene.layout);
    Commit(std::move(before));
}
void Canvas::Remove() {
    if (scene.layers.size() < 2)
        return;
    auto before = scene;
    Marks().ClearSelection();
    scene.layers.erase(scene.layers.begin() + scene.active);
    scene.active = (std::min)(scene.active, int(scene.layers.size() - 1));
    if (scene.layout == Layout::Row || scene.layout == Layout::Column)
        scene.Arrange(scene.layout);
    Commit(std::move(before));
}
void Canvas::Arrange(Layout mode) {
    auto before = scene;
    scene.Arrange(mode);
    if (mode == Layout::Overlay)
        Select(int(scene.layers.size()) - 1);
    Commit(std::move(before));
}
void Canvas::Nudge(int dx, int dy) {
    auto before = scene;
    Current().x += dx;
    Current().y += dy;
    if (scene.layout != Layout::Overlay)
        scene.layout = Layout::Free;
    Commit(std::move(before));
}
void Canvas::Raise() {
    if (scene.active + 1 == scene.layers.size())
        return;
    auto before = scene;
    std::rotate(scene.layers.begin() + scene.active, scene.layers.begin() + scene.active + 1, scene.layers.end());
    scene.active = int(scene.layers.size()) - 1;
    if (scene.layout != Layout::Overlay)
        scene.layout = Layout::Free;
    Commit(std::move(before));
}
bool Canvas::History(bool redo) {
    auto &from = redo ? future : past;
    auto &to = redo ? past : future;
    if (from.empty())
        return false;
    auto &change = from.back();
    if (change.scene) {
        Marks().ClearSelection();
        std::swap(scene, *change.scene);
    } else {
        auto p = change.edited.lock();
        if (!p || scene.layers.at(change.layer).image != p)
            return false;
        auto &marks = p->marks;
        if (!(redo ? marks.CanRedo() : marks.CanUndo()))
            return false;
        marks.ReserveHistory(redo);
        Select(change.layer);
        if (!(redo ? marks.Redo() : marks.Undo()))
            return false;
    }
    to.push_back(std::move(change));
    from.pop_back();
    ++revision;
    TrimHistory(!redo);
    return true;
}
bool Canvas::Draw(Gdiplus::Graphics &g, float x, float y, float zoom, int grip, bool solo) {
    using namespace Gdiplus;
    const auto b = scene.Bounds();
    scene.backdrop.Paint(
        g, {x + b.left * zoom, y + b.top * zoom, (b.right - b.left) * zoom, (b.bottom - b.top) * zoom});
    for (auto &layer : scene.layers) {
        if (solo && &layer != &Current())
            continue;
        if (!PaintLayer(g, layer, *layer.image, scene.backdrop, x, y, zoom, &layer == &Current() ? grip : 0, solo))
            return false;
    }
    return true;
}
bool PaintLayer(Gdiplus::Graphics &g, const Layer &layer, Picture &p, const Backdrop &backdrop, float x, float y,
                float zoom, int grip, bool solo, Gdiplus::Bitmap *plainPreview) {
    using namespace Gdiplus;
    auto state = g.Save();
    backdrop.Frame(g, {x + layer.x * zoom, y + layer.y * zoom, layer.width() * zoom, layer.height() * zoom}, zoom);
    auto transform = layer.transform(x, y, zoom);
    g.SetTransform(&transform);
    g.SetClip(Rect(layer.crop.left, layer.crop.top, layer.sw(), layer.sh()), CombineModeIntersect);
    g.SetPixelOffsetMode(PixelOffsetModeHalf);
    const float outputScale = zoom * layer.scale / 100.f;
    g.SetInterpolationMode(outputScale >= 1 ? InterpolationModeNearestNeighbor
                           : plainPreview   ? InterpolationModeBilinear
                                            : InterpolationModeHighQualityBilinear);
    ImageAttributes attr;
    attr.SetWrapMode(WrapModeTileFlipXY);
    if (layer.opacity < 100 && !solo) {
        ColorMatrix alpha{};
        for (int i = 0; i < 5; ++i)
            alpha.m[i][i] = 1;
        alpha.m[3][3] = layer.opacity / 100.f;
        attr.SetColorMatrix(&alpha);
    }
    auto bitmap = plainPreview ? plainPreview : p.bitmap.get();
    const auto status = outputScale == 1.f && layer.turns == 0 && (solo || layer.opacity == 100)
                            ? g.DrawImage(bitmap, 0, 0, p.w, p.h)
                            : g.DrawImage(bitmap, Rect(0, 0, p.w, p.h), 0, 0, p.w, p.h, UnitPixel, &attr);
    if (plainPreview) {
        g.Restore(state);
        return status == Ok;
    }
    bool ok = status == Ok && PaintAnnotations(g, p, backdrop, layer.source(), outputScale, grip);
    g.Restore(state);
    return ok;
}
bool PaintAnnotations(Gdiplus::Graphics &g, Picture &p, const Backdrop &backdrop, RECT crop, float scale, int grip,
                      std::span<const COLORREF> erasures) {
    p.DrawMarks(g);
    const bool masked = CompositeEffects(g, p, backdrop.shade, crop, scale, erasures);
    if (grip)
        p.marks.DrawSelection(g, grip);
    return masked;
}
std::unique_ptr<Gdiplus::Bitmap> Canvas::Export(bool solo) {
    const auto b = scene.Bounds();
    const int w = b.right - b.left, h = b.bottom - b.top;
    if (!SafeSize(w, h))
        return {};
    auto result = std::make_unique<Gdiplus::Bitmap>(w, h, PixelFormat32bppARGB);
    if (result->GetLastStatus() != Gdiplus::Ok)
        return {};
    Gdiplus::Graphics g(result.get());
    if (g.Clear(Gdiplus::Color::White) != Gdiplus::Ok || !Draw(g, float(-b.left), float(-b.top), 1, 0, solo))
        return {};
    return result;
}
} // namespace studio
