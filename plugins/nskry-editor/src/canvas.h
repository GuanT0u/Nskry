#pragma once
#include "images.h"
#include "effects.h"
#include <optional>

namespace studio {
enum class Layout { Free, Row, Column, Overlay };
struct Layer {
    Image image;
    int x{}, y{}, opacity{100}, scale{100};
    // Keep registration when switching between comparison and export layouts.
    int compareX{}, compareY{}, compareOpacity{-1};
    int turns{};
    struct Crop {
        int left{}, top{}, right{}, bottom{};
        bool operator==(const Crop &) const = default;
    } crop;
    uint64_t id{};
    RECT source() const { return {crop.left, crop.top, image->w - crop.right, image->h - crop.bottom}; }
    int sw() const { return image->w - crop.left - crop.right; }
    int sh() const { return image->h - crop.top - crop.bottom; }
    int width() const { return (std::max)(1, MulDiv(turns % 2 ? sh() : sw(), scale, 100)); }
    int height() const { return (std::max)(1, MulDiv(turns % 2 ? sw() : sh(), scale, 100)); }
    RECT rect() const { return {x, y, x + width(), y + height()}; }
    POINT local(POINT p) const;
    POINT vectorToSource(POINT d) const;
    Gdiplus::Matrix transform(float ox, float oy, float zoom) const;
    bool operator==(const Layer &) const = default;
};
struct Scene {
    std::vector<Layer> layers;
    int active{};
    Layout layout{Layout::Free};
    Backdrop backdrop;
    RECT Bounds() const;
    void Arrange(Layout mode);
    bool operator==(const Scene &) const = default;
};
bool PaintAnnotations(Gdiplus::Graphics &g, Picture &p, const Backdrop &backdrop, RECT crop, float scale,
                      int grip = 0, std::span<const COLORREF> erasures = {});
bool PaintLayer(Gdiplus::Graphics &, const Layer &, Picture &, const Backdrop &, float, float, float, int, bool,
                Gdiplus::Bitmap *plainPreview = nullptr);
// Only consume a private decoded layer, never an editable or shared picture.
bool CanFlattenOnWhite(const Layer &layer, const Backdrop &backdrop);
bool FlattenOnWhite(Layer &layer, const Backdrop &backdrop);
class Canvas;
bool RenderSingleLayer(Canvas &canvas, Picture &target);
class Canvas {
    // Layout changes store only geometry and shared references. Each image owns
    // its original pixels and the annotation engine's delta history exactly once.
    struct Change {
        std::optional<Scene> scene;
        int layer;
        std::weak_ptr<Picture> edited;
    };
    static constexpr size_t MaxHistory = 256;
    std::vector<Change> past, future;
    uint64_t nextId = 1, revision = 0;
    void TrimHistory(bool redo) noexcept;
    static void Discard(std::vector<Change> &entries, size_t count, bool redo) noexcept;
    void Record(Change change);

  public:
    static constexpr size_t HistoryPixelBudget = 64u * 1024 * 1024;
    Canvas() {
        // One spare slot so a successful document operation never allocates while publishing history.
        past.reserve(MaxHistory + 1);
        future.reserve(MaxHistory + 1);
    }
    Canvas(const Canvas &) = delete;
    Canvas &operator=(const Canvas &) = delete;
    size_t BeginEdit() {
        auto &engine = Marks();
        engine.ReserveEdit();
        return engine.HistoryDepth();
    }
    uint64_t Revision() const { return revision; }
    Scene scene;
    Layer &Current() { return scene.layers.at(scene.active); }
    nskry::AnnotationEngine &Marks() { return Current().image->marks; }
    void Restore(Scene loaded, uint64_t lastId = 0) {
        nextId = lastId + 1;
        for (auto &layer : loaded.layers)
            nextId = std::max(nextId, layer.id + 1);
        scene = std::move(loaded);
        past.clear();
        future.clear();
        ++revision;
    }
    void Select(int index);
    void Add(Image image);
    void Remove();
    void Arrange(Layout mode);
    void Nudge(int dx, int dy);
    void Raise();
    void Rotate(int steps);
    void Trim(RECT source);
    void Reflow();
    void Commit(Scene before);
    void MarkEdited(size_t oldDepth);
    bool History(bool redo);
    bool CanUndo() const { return !past.empty(); }
    bool CanRedo() const { return !future.empty(); }
    bool Draw(Gdiplus::Graphics &g, float x, float y, float zoom, int grip = 0, bool solo = false);
    std::unique_ptr<Gdiplus::Bitmap> Export(bool solo = false);
};
} // namespace studio
