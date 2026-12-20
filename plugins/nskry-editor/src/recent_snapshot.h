#pragma once
#include "recent.h"
#include "recent_cipher.h"
namespace studio::recent {
using File = std::unique_ptr<FILE, decltype(&fclose)>;
using Summary = ProtectedStream::Summary;
inline Summary Describe(const Scene &s) {
    auto b = s.Bounds();
    Summary info{b.right - b.left, b.bottom - b.top};
    for (const auto &l : s.layers)
        info.pixels += uint64_t(l.image->w) * l.image->h;
    return info;
}
// Handles share delete but deny writes. Atomic replacement cannot mix versions
// between preflight and decode. Retain a tiny buffer until this entry is needed.
struct Snapshot {
    File file;
    ProtectedStream stream;
    Summary info{};
    explicit Snapshot(File input) : file(std::move(input)), stream(file.get(), true, sizeof(Summary)) {}
    void Inspect() { stream.Header(info); }
    Project Decode(size_t retained = 0) {
        archive::Check(retained < archive::Stream::MaxPixels, ProjectResult::Limit);
        stream.pixelsLeft -= retained;
        if (info.width) {
            archive::Check(info.pixels && info.pixels <= stream.pixelsLeft, ProjectResult::Limit);
            stream.pixelsLeft = info.pixels;
        }
        stream.Expand();
        Thumbnail thumb;
        stream.Cover(thumb.data(), sizeof(thumb));
        Project project;
        archive::Transfer(stream, project);
        if (info.width) {
            auto actual = Describe(project.scene);
            archive::Check(info.width == actual.width && info.height == actual.height &&
                           info.pixels == actual.pixels);
        }
        return project;
    }
};
std::vector<std::unique_ptr<Snapshot>> Acquire(const std::vector<std::wstring> &ids);
} // namespace studio::recent
