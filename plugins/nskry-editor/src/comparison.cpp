#include "comparison.h"
#include "atomic_output.h"
#include "gif_encoder.h"
#include <cstring>

namespace studio {
namespace {
int Find(const Scene &s, uint64_t id) {
    for (int i = 0; i < int(s.layers.size()); ++i)
        if (id && s.layers[i].id == id)
            return i;
    return -1;
}
} // namespace
void Comparison::Sync(const Scene &source) {
    if (!a && source.layers.size() >= 2) {
        a = source.layers[0].id;
        b = source.layers[1].id;
    }
    first = Find(source, a);
    second = Find(source, b);
}
void Comparison::Cycle(bool changeFirst, const Scene &source) {
    Sync(source);
    int count = int(source.layers.size());
    if (count < 2)
        return;
    if (count == 2 && Ready())
        std::swap(a, b);
    else {
        int i = changeFirst ? first : second;
        do
            i = (i + 1) % count;
        while (i == (changeFirst ? second : first));
        (changeFirst ? a : b) = source.layers[i].id;
    }
    Sync(source);
}
bool Comparison::Prepare(const Scene &source, Canvas &output) const {
    auto selected = *this;
    selected.Sync(source);
    if (!selected.Ready())
        return false;
    Scene pair;
    pair.backdrop = source.backdrop;
    for (int i : {selected.first, selected.second}) {
        auto l = source.layers[i];
        if (source.layout != Layout::Overlay) {
            l.x = l.compareX;
            l.y = l.compareY;
        }
        l.opacity = 100;
        pair.layers.push_back(std::move(l));
    }
    const auto b = pair.Bounds();
    if (!SafeSize(b.right - b.left, b.bottom - b.top) || int64_t(b.right - b.left) * (b.bottom - b.top) > 16777216)
        return false;
    output.scene = std::move(pair);
    return true;
}
namespace {
// Input pixels are immutable. Only the worker owns the GDI objects used for rendering.
// The worker has its own bitmap wrapper and frozen marks, with no undo history.
struct ExportSnapshot {
    Scene scene;
    nskry::AnnotationEngine marks[2];
};
bool Encode(Canvas &pair, int delay, const std::wstring &path, std::atomic_bool *cancel = nullptr,
            ExportSnapshot *frozen = nullptr) {
    auto b = pair.scene.Bounds();
    AtomicOutput pending(path);
    try {
        {
            nskry::record::GifEncoder encoder;
            encoder.OpenComparison(pending.path, b.right - b.left, b.bottom - b.top, &pending.created);
            Picture frame(b.right - b.left, b.bottom - b.top);
            for (int i = 0; i < 2; ++i) {
                if (cancel && cancel->load())
                    return false;
                pair.scene.active = i;
                auto &layer = pair.Current();
                if (frozen)
                    layer.image = Picture::WorkerView(layer.image, std::move(frozen->marks[i]));
                if (!RenderSingleLayer(pair, frame))
                    return false;
                if (frozen)
                    layer.image = std::move(frozen->scene.layers[i].image);
                if (cancel && cancel->load())
                    return false;
                encoder.Write(frame.data, i * delay * 10000LL, delay * 10000LL);
            }
            encoder.Finalize();
        }
        if (cancel && cancel->load())
            return false;
        return pending.Publish();
    } catch (...) {
        return false;
    }
}

} // namespace
bool Comparison::SaveGif(const Scene &source, const std::wstring &path) const {
    Canvas pair;
    return Prepare(source, pair) && !path.empty() && delay >= 100 && delay <= 10000 && Encode(pair, delay, path);
}
std::future<bool> Comparison::StartGif(const Scene &source, std::wstring path, std::atomic_bool &cancel) const {
    Canvas pair;
    if (!Prepare(source, pair) || path.empty() || delay < 100 || delay > 10000)
        return {};
    ExportSnapshot job{std::move(pair.scene)};
    for (int i = 0; i < 2; ++i)
        job.marks[i] = job.scene.layers[i].image->marks.SnapshotShapes();
    return std::async(std::launch::async,
                      [snapshot = std::move(job), path = std::move(path), ms = delay, &cancel]() mutable {
                          if (FAILED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)))
                              return false;
                          struct Apartment {
                              ~Apartment() { CoUninitialize(); }
                          } apartment;
                          try {
                              Canvas frames;
                              frames.scene = snapshot.scene;
                              return Encode(frames, ms, path, &cancel, &snapshot);
                          } catch (...) {
                              return false;
                          }
                      });
}
} // namespace studio
