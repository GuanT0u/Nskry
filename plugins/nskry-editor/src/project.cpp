#include "project_archive.h"
#include "atomic_output.h"
#include <compressapi.h>
#include <io.h>
#include <share.h>
#include <cstring>

namespace studio {
namespace {
using namespace archive;
constexpr int Version = 1;

constexpr DWORD Algorithm = COMPRESS_ALGORITHM_XPRESS_HUFF | COMPRESS_RAW;
using File = std::unique_ptr<FILE, decltype(&fclose)>;

// Compress the original premultiplied BGRA bytes, not a re-rendered PNG.
// Independent blocks bound scratch memory even for a tall scrolling capture.
struct Pixels {
    COMPRESSOR_HANDLE encoder{};
    DECOMPRESSOR_HANDLE decoder{};
    std::array<BYTE, 65536> scratch{};

    explicit Pixels(bool read) {
        Check(read ? CreateDecompressor(Algorithm, nullptr, &decoder)
                   : CreateCompressor(Algorithm, nullptr, &encoder),
              ProjectResult::Io);
    }
    ~Pixels() {
        if (encoder)
            CloseCompressor(encoder);
        if (decoder)
            CloseDecompressor(decoder);
    }
    void Transfer(Stream &io, Image &image, const std::atomic_bool *cancel) {
        int w = io.N(image ? image->w : 0, 1, 32767);
        int h = io.N(image ? image->h : 0, 1, 32767);
        size_t pixels = size_t(w) * h;
        Check(SafeSize(w, h) && pixels <= io.pixelsLeft, ProjectResult::Limit);
        io.pixelsLeft -= pixels;
        if (io.reading)
            image = std::make_shared<Picture>(w, h);
        size_t total = pixels * 4;
        for (size_t offset = 0; offset < total; offset += scratch.size()) {
            if (cancel && cancel->load())
                throw ProjectResult::Canceled;
            auto raw = image->data + offset;
            size_t length = std::min(scratch.size(), total - offset), packed{};
            if (!io.reading && length >= 256 &&
                (!Compress(encoder, raw, length, scratch.data(), scratch.size(), &packed) || packed >= length))
                packed = 0;
            int bytes = io.N(int(packed), 0, int(length) - 1);
            if (!bytes)
                io.Bytes(raw, length);
            else {
                io.Bytes(scratch.data(), bytes);
                if (io.reading) {
                    size_t written{};
                    Check(Decompress(decoder, scratch.data(), bytes, raw, length, &written) && written == length);
                }
            }
        }
    }
};
void Geometry(Stream &io, Layer &layer) {
    auto &l = layer;
    l.id = io.N(int(l.id), 1, INT_MAX - 1);
    l.x = io.N(l.x, -10000000, 10000000);
    l.y = io.N(l.y, -10000000, 10000000);
    l.compareX = io.N(l.compareX, -10000000, 10000000);
    l.compareY = io.N(l.compareY, -10000000, 10000000);
    l.opacity = io.N(l.opacity, 0, 100);
    l.compareOpacity = io.N(l.compareOpacity, -1, 100);
    l.scale = io.N(l.scale, 10, 400);
    l.turns = io.N(l.turns, 0, 3);
    for (auto p : {&l.crop.left, &l.crop.top, &l.crop.right, &l.crop.bottom})
        *p = io.N(*p, 0, 32766);
}
} // namespace
namespace archive {
Marks Freeze(const Scene &scene) {
    Marks frozen;
    frozen.reserve(scene.layers.size());
    for (auto &layer : scene.layers)
        frozen.push_back(layer.image->marks.SnapshotShapes());
    return frozen;
}
void Transfer(Stream &io, Project &project, Marks *frozen, const std::atomic_bool *cancel) {
    char signature[] = "NSCRYPRJ";
    io.Bytes(signature, 8);
    Check(std::memcmp(signature, "NSCRYPRJ", 8) == 0);
    Check(io.N(Version, 0, INT_MAX) == Version, ProjectResult::Unsupported);
    auto &scene = project.scene;
    auto &bg = scene.backdrop;
    auto &ab = project.comparison;
    int count = io.N(int(scene.layers.size()), 1, 32);
    if (io.reading)
        scene.layers.resize(count);
    scene.active = io.N(scene.active, 0, count - 1);
    scene.layout = Layout(io.N(int(scene.layout), 0, 3));
    bg.preset = io.N(bg.preset, 0, 4);
    bg.padding = io.N(bg.padding, 0, 96);
    bg.radius = io.N(bg.radius, 0, 36);
    bg.shade = io.N(bg.shade, 10, 90);
    bg.shadow = io.Flag(bg.shadow);
    project.numberStyle = io.N(project.numberStyle, 0, 2);
    ab.a = io.N(int(ab.a), 0, INT_MAX - 1);
    ab.b = io.N(int(ab.b), 0, INT_MAX - 1);
    ab.delay = io.N(ab.delay, 100, 10000);
    Pixels pixels(io.reading);
    for (int i = 0; i < count; ++i) {
        auto &l = scene.layers[i];
        Geometry(io, l);
        for (int j = 0; j < i; ++j)
            Check(l.id != scene.layers[j].id);
        pixels.Transfer(io, l.image, cancel);
        Check(l.sw() > 0 && l.sh() > 0);
        Shapes(io, frozen ? (*frozen)[i] : l.image->marks);
    }
    io.Finish();
    ab.Sync(scene);
}
} // namespace archive
namespace {
ProjectResult Write(Project &project, Marks &frozen, const std::wstring &path, const std::atomic_bool &cancel) {
    AtomicOutput temp(path);
    {
        File file(_wfsopen(temp.path.c_str(), L"wbx", _SH_DENYRW), fclose);
        Check(bool(file), ProjectResult::Io);
        temp.created = 1;
        Stream io(file.get(), false);
        Transfer(io, project, &frozen, &cancel);
        Check(fflush(file.get()) == 0 && _commit(_fileno(file.get())) == 0, ProjectResult::Io);
        Check(fclose(file.release()) == 0, ProjectResult::Io);
    }
    if (cancel.load())
        return ProjectResult::Canceled;
    Check(temp.Publish(), ProjectResult::Io);
    return ProjectResult::Ok;
}
} // namespace
ProjectResult LoadProject(const std::wstring &path, Project &destination) noexcept {
    try {
        File f(_wfsopen(path.c_str(), L"rb", _SH_DENYWR), fclose);
        Check(bool(f), ProjectResult::Io);
        Project temp;
        Stream io(f.get(), true);
        Transfer(io, temp);
        destination = std::move(temp);
        return ProjectResult::Ok;
    } catch (ProjectResult e) {
        return e;
    } catch (const std::bad_alloc &) {
        return ProjectResult::Limit;
    } catch (...) {
        return ProjectResult::Invalid;
    }
}
std::future<ProjectResult> SaveProject(const Scene &scene, Comparison comparison, int numberStyle,
                                       std::wstring path, std::atomic_bool &cancel) {
    Project project{scene, comparison, numberStyle};
    auto frozen = archive::Freeze(scene);
    return std::async(std::launch::async, [project = std::move(project), frozen = std::move(frozen),
                                           path = std::move(path), &cancel]() mutable {
        try {
            return Write(project, frozen, path, cancel);
        } catch (ProjectResult e) {
            return e;
        } catch (...) {
            return ProjectResult::Io;
        }
    });
}
} // namespace studio
