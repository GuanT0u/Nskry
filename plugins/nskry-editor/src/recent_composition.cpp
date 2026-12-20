#include "recent_composition.h"
#include "recent_snapshot.h"
#include <numeric>
namespace studio::recent {
using archive::Check;
namespace {
// Render one complete document into its final layer, including its backdrop,
// crop and masks. The original editable session remains independent.
Image Render(Scene scene, uint64_t &remaining) {
    Canvas source;
    source.Restore(std::move(scene));
    auto b = source.scene.Bounds();
    int w = b.right - b.left, h = b.bottom - b.top;
    Check(SafeSize(w, h) && uint64_t(w) * h <= remaining, ProjectResult::Limit);
    remaining -= uint64_t(w) * h;
    if (source.scene.layers.size() == 1 && CanFlattenOnWhite(source.Current(), source.scene.backdrop)) {
        Check(FlattenOnWhite(source.Current(), source.scene.backdrop));
        return std::move(source.Current().image);
    }
    auto image = std::make_shared<Picture>(w, h);
    if (source.scene.layers.size() == 1 && source.Current().opacity == 100) {
        Check(RenderSingleLayer(source, *image));
        return image;
    }
    Gdiplus::Graphics g(image->bitmap.get());
    Check(g.Clear(Gdiplus::Color::White) == Gdiplus::Ok && source.Draw(g, float(-b.left), float(-b.top), 1));
    g.Flush(Gdiplus::FlushIntentionSync);
    return image;
}
} // namespace
ProjectResult OpenRequest(const std::wstring &request, Project &destination, bool &compare) {
    compare = false;
    auto comma = request.find(L',');
    if (comma == std::wstring::npos)
        return Restore(request, destination);
    try {
        auto prefix = request.substr(0, comma);
        Check(prefix == L"row" || prefix == L"column" || prefix == L"compare");
        Layout mode = prefix == L"row" ? Layout::Row : prefix == L"column" ? Layout::Column : Layout::Overlay;
        std::vector<std::wstring> ids;
        while (comma != std::wstring::npos) {
            auto start = comma + 1;
            comma = request.find(L',', start);
            auto id = request.substr(start, comma - start);
            Check(ids.size() < 32 && id.size() == 38 && std::find(ids.begin(), ids.end(), id) == ids.end());
            ids.push_back(std::move(id));
        }
        Check(ids.size() >= 2 && (mode != Layout::Overlay || ids.size() == 2));
        auto inputs = Acquire(ids);
        int width = 0, height = 0;
        uint64_t sourcePixels = 0;
        for (const auto &item : inputs) {
            const auto &info = item->info;
            if (!info.width)
                continue; // legacy files retain the decode-time checks
            Check(SafeSize(info.width, info.height), ProjectResult::Limit);
            width = mode == Layout::Row ? width + info.width : std::max(width, info.width);
            height = mode == Layout::Column ? height + info.height : std::max(height, info.height);
            Check(SafeSize(width, height) && sourcePixels + info.pixels <= archive::Stream::MaxPixels,
                  ProjectResult::Limit);
            if (mode == Layout::Overlay)
                Check(uint64_t(width) * height <= 16777216, ProjectResult::Limit);
            sourcePixels += uint64_t(info.width) * info.height;
            Check(sourcePixels <= 64000000, ProjectResult::Limit);
        }
        Project result;
        uint64_t remaining = 64000000;
        // Decode large sources before retaining smaller outputs. Keep user order
        // for layout, IDs and A/B. Never reorder across a legacy or tight budget.
        std::vector<size_t> order(inputs.size());
        std::iota(order.begin(), order.end(), 0);
        if (std::all_of(inputs.begin(), inputs.end(), [&](const auto &item) {
                return item->info.width && item->info.pixels <= archive::Stream::MaxPixels - sourcePixels;
            }))
            std::stable_sort(order.begin(), order.end(),
                             [&](auto a, auto b) { return inputs[a]->info.pixels > inputs[b]->info.pixels; });
        result.scene.layers.resize(inputs.size());
        auto append = [&](size_t index, Project original) {
            inputs[index].reset();
            Layer layer;
            layer.image = Render(std::move(original.scene), remaining);
            layer.id = index + 1;
            result.scene.layers[index] = std::move(layer);
        };
        // Use at most one helper for decoding. Only overlap while both
        // decoded buffers fit inside the eventual output footprint, leaving
        // headroom for decompression. All drawing remains on this thread.
        for (size_t i = 0; i < order.size(); ++i) {
            auto index = order[i];
            auto retained = 64000000 - remaining;
            const auto &a = inputs[index]->info;
            if (i + 2 < order.size() && a.width && a.pixels >= 1000000) {
                auto next = order[i + 1];
                const auto &b = inputs[next]->info;
                auto flat = [](const Summary &v) { return v.width && uint64_t(v.width) * v.height == v.pixels; };
                if (flat(a) && flat(b) && b.pixels >= 1000000 &&
                    retained + a.pixels + b.pixels + 1048576 <= sourcePixels) {
                    auto task = std::async(std::launch::async | std::launch::deferred,
                                           [&inputs, next, retained] { return inputs[next]->Decode(retained); });
                    auto first = inputs[index]->Decode(retained);
                    auto second = task.get();
                    append(index, std::move(first));
                    append(next, std::move(second));
                    ++i;
                    continue;
                }
            }
            append(index, inputs[index]->Decode(retained));
        }
        result.scene.Arrange(mode);
        auto b = result.scene.Bounds();
        Check(SafeSize(b.right - b.left, b.bottom - b.top), ProjectResult::Limit);
        result.scene.active = int(ids.size()) - 1;
        result.comparison.Sync(result.scene);
        if (mode == Layout::Overlay) {
            Canvas preview;
            Check(result.comparison.Prepare(result.scene, preview), ProjectResult::Limit);
            compare = true;
        }
        destination = std::move(result);
        return ProjectResult::Ok;
    } catch (ProjectResult e) {
        return e;
    } catch (const std::bad_alloc &) {
        return ProjectResult::Limit;
    } catch (...) {
        return ProjectResult::Io;
    }
}
} // namespace studio::recent
