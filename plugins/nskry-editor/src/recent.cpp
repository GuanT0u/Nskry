#include "recent.h"
#include "recent_snapshot.h"
#include "recent_cleanup.h"
#include "atomic_output.h"
#include <share.h>
#include <io.h>
#include <fcntl.h>

namespace studio::recent {
using archive::Check;
namespace {

// Keep an immutable handle to the old version without blocking replace or clear.
File OpenSnapshot(const fs::path &path) {
    Handle file{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                            OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr)};
    if (file.value == INVALID_HANDLE_VALUE) {
        file.value = nullptr;
        return File(nullptr, fclose);
    }
    int fd = _open_osfhandle(reinterpret_cast<intptr_t>(file.value), _O_RDONLY | _O_BINARY);
    Check(fd != -1, ProjectResult::Io);
    file.value = nullptr;
    File stream(_fdopen(fd, "rb"), fclose);
    if (!stream)
        _close(fd);
    return stream;
}
struct Guard {
    Handle mutex{CreateMutexW(nullptr, FALSE, L"Local\\Nscry.ExtendedEditor.History.v1")};
    Guard() {
        auto r = WaitForSingleObject(mutex.value, 5000);
        Check(r == WAIT_OBJECT_0 || r == WAIT_ABANDONED, ProjectResult::Io);
    }
    ~Guard() { ReleaseMutex(mutex.value); }
};
using cleanup::Valid;
fs::path Path(const std::wstring &id) {
    Check(Valid(id));
    return Directory() / (id + L".recent");
}
void Finish(File &f) {
    Check(fflush(f.get()) == 0 && _commit(_fileno(f.get())) == 0, ProjectResult::Io);
    Check(fclose(f.release()) == 0, ProjectResult::Io);
}
void Validate(const Options &o) {
    Check(o.count >= 1 && o.count <= 100 && o.megabytes >= 1 && o.megabytes <= 4096 && o.days >= 1 &&
          o.days <= 365 && o.enabled <= 1 && o.clearOnExit <= 1);
}
void WriteOptions(const Options &o) {
    Validate(o);
    fs::create_directories(Directory());
    AtomicOutput temp((Directory() / L"settings.v1").wstring());
    File f(_wfsopen(temp.path.c_str(), L"wbx", _SH_DENYRW), fclose);
    Check(bool(f), ProjectResult::Io);
    temp.created = 1;
    Check(fwrite(&o, sizeof(o), 1, f.get()) == 1, ProjectResult::Io);
    Finish(f);
    Check(temp.Publish(), ProjectResult::Io);
}
uint64_t Ticks(FILETIME t) {
    return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
}
// P1 snapshots stay byte-compatible. Labels have a separate lifetime so renaming
// never rewrites image data or changes the timestamp used by Restore Last.
struct Label {
    DWORD pinned{};
    wchar_t name[MaxName + 1]{};
};
fs::path LabelPath(const std::wstring &id) {
    return Path(id).replace_extension(L".label");
}
Label ReadLabel(const std::wstring &id) {
    Label label{};
    const auto path = LabelPath(id);
    if (!fs::exists(path))
        return label;
    auto f = OpenSnapshot(path);
    Check(bool(f), ProjectResult::Io);
    ProtectedStream input(f.get(), true, sizeof(label));
    input.Cover(&label, sizeof(label));
    Check(label.pinned <= 1 && !label.name[MaxName]);
    return label;
}
void WriteLabel(const std::wstring &id, Label label) {
    Check(fs::is_regular_file(Path(id)), ProjectResult::Io);
    auto path = LabelPath(id);
    if (!label.pinned && !label.name[0]) {
        fs::remove(path);
        return;
    }
    AtomicOutput temp(path.wstring());
    File f(_wfsopen(temp.path.c_str(), L"wbx", _SH_DENYRW), fclose);
    Check(bool(f), ProjectResult::Io);
    temp.created = 1;
    ProtectedStream output(f.get(), false, sizeof(label));
    output.Cover(&label, sizeof(label));
    Finish(f);
    Check(temp.Publish(), ProjectResult::Io);
}
std::vector<Entry> Scan() {
    std::vector<Entry> entries;
    if (!fs::exists(Directory()))
        return entries;

    cleanup::Sweep(Directory(), false);
    for (auto &file : fs::directory_iterator(Directory())) {
        const auto &path = file.path();
        if (path.extension() != L".recent" || !Valid(path.stem().wstring()))
            continue;
        WIN32_FILE_ATTRIBUTE_DATA a{};
        if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &a) ||
            (a.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)))
            continue;
        Entry e{path.stem().wstring(), Ticks(a.ftLastWriteTime),
                (uint64_t(a.nFileSizeHigh) << 32) | a.nFileSizeLow};
        if (fs::exists(cleanup::Marker(path)))
            continue;
        try {
            auto label = ReadLabel(e.id);
            e.pinned = label.pinned != 0;
            e.name = label.name;
        } catch (...) {
            // Protect an unreadable pin from eviction. Delete and clear remain available.
            e.pinned = true;
        }
        entries.push_back(std::move(e));
    }
    std::sort(entries.begin(), entries.end(), [](const auto &a, const auto &b) { return a.time > b.time; });
    return entries;
}
uint64_t PinnedSize(const std::vector<Entry> &entries, const std::wstring &exclude = {}) {
    uint64_t total = 0;
    for (const auto &e : entries)
        if (e.pinned && e.id != exclude)
            total += e.size;
    return total;
}
std::vector<Entry> Prune(const Options &o, std::vector<Entry> entries) {
    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    uint64_t total = PinnedSize(entries);
    size_t keep = 0;
    std::erase_if(entries, [&](const Entry &e) {
        if (e.pinned)
            return false;
        if (e.time + o.days * 864000000000ULL < Ticks(now) || keep >= o.count ||
            total + e.size > uint64_t(o.megabytes) * 1048576) {
            cleanup::Remove(Path(e.id));
            return true;
        }
        ++keep;
        total += e.size;
        return false;
    });
    return entries;
}
Thumbnail Render(const Scene &scene, archive::Marks &marks, const std::atomic_bool &cancel) {
    using namespace Gdiplus;
    Thumbnail pixels{};
    Bitmap image(ThumbW, ThumbH, ThumbW * 4, PixelFormat32bppARGB, reinterpret_cast<BYTE *>(pixels.data()));
    Graphics g(&image);
    const auto b = scene.Bounds();
    float w = float(b.right - b.left), h = float(b.bottom - b.top);
    float z = std::min(ThumbW / w, ThumbH / h);
    float x = (ThumbW - w * z) / 2, y = (ThumbH - h * z) / 2;
    Check(g.Clear(Color(255, 232, 234, 238)) == Ok);
    scene.backdrop.Paint(g, {x, y, w * z, h * z});
    for (size_t i = 0; i < marks.size(); ++i) {
        if (cancel.load())
            throw ProjectResult::Canceled;
        const auto &layer = scene.layers[i];
        auto &src = *layer.image;
        if (marks[i].IsEmpty()) {
            // Immutable DIB bytes, independent worker-side GDI+ wrapper.
            Bitmap view(src.w, src.h, src.w * 4, PixelFormat32bppPARGB, src.data);
            Check(view.GetLastStatus() == Ok &&
                  PaintLayer(g, layer, src, scene.backdrop, x - b.left * z, y - b.top * z, z, 0, false, &view));
            continue;
        }
        auto picture = Picture::WorkerView(layer.image, std::move(marks[i]));
        Check(PaintLayer(g, layer, *picture, scene.backdrop, x - b.left * z, y - b.top * z, z, 0, false));
        marks[i] = std::move(picture->marks);
    }
    g.Flush(FlushIntentionSync);
    return pixels;
}
} // namespace
fs::path Directory() {
    wchar_t root[32768]{};
    auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, 32768);
    Check(n && n < 32768 && fs::path(root).is_absolute(), ProjectResult::Io);
    return fs::path(root) / L"Nskry" / L"editor-history";
}
std::wstring NewId() {
    GUID id{};
    wchar_t name[40]{};
    Check(SUCCEEDED(CoCreateGuid(&id)) && StringFromGUID2(id, name, 40));
    return name;
}
Options Settings() {
    auto path = Directory() / L"settings.v1";
    if (!fs::exists(path))
        return {};
    auto f = OpenSnapshot(path);
    Options o;
    Check(bool(f), ProjectResult::Io);
    if (fread(&o, sizeof(o), 1, f.get()) != 1 || fgetc(f.get()) != EOF)
        return {};
    try {
        Validate(o);
    } catch (ProjectResult) {
        return {};
    }
    return o;
}
void Configure(Options o) {
    Guard guard;
    auto entries = Scan();
    Check(PinnedSize(entries) <= uint64_t(o.megabytes) * 1048576, ProjectResult::Limit);
    auto old = Settings();
    o.generation = old.generation;
    if (old.enabled != o.enabled)
        Check(SUCCEEDED(CoCreateGuid(&o.generation)));
    auto marker = Directory() / L"clear-on-exit";
    fs::create_directories(Directory());
    if (o.clearOnExit) {
        File f(_wfsopen(marker.c_str(), L"ab", _SH_DENYWR), fclose);
        Check(bool(f), ProjectResult::Io);
    }
    WriteOptions(o);
    if (!o.clearOnExit)
        fs::remove(marker);
    Prune(o, std::move(entries));
}
std::vector<Entry> List() {
    Guard guard;
    auto options = Settings();
    auto entries = Scan();
    if (IsEqualGUID(options.generation, GUID_NULL))
        return entries;
    return Prune(options, std::move(entries));
}
void Rename(const std::wstring &id, const std::wstring &name) {
    Guard guard;
    Check(name.size() <= MaxName && std::none_of(name.begin(), name.end(), [](wchar_t c) { return c < 32; }));
    auto label = ReadLabel(id);
    std::fill_n(label.name, MaxName + 1, L'\0');
    std::copy(name.begin(), name.end(), label.name);
    WriteLabel(id, label);
}
void Pin(const std::wstring &id, bool pinned) {
    Guard guard;
    auto label = ReadLabel(id);
    if (pinned && !label.pinned) {
        auto entries = Scan();
        Check(std::count_if(entries.begin(), entries.end(), [](const Entry &e) { return e.pinned; }) < 100,
              ProjectResult::Limit);
    }
    label.pinned = pinned;
    WriteLabel(id, label);
}
void Delete(const std::wstring &id) {
    Guard guard;
    Check(cleanup::Remove(Path(id)), ProjectResult::Io);
}
void Clear(bool atExit) {
    Guard guard;
    auto o = Settings();
    if (atExit && !o.clearOnExit &&
        !(IsEqualGUID(o.generation, GUID_NULL) && fs::exists(Directory() / L"clear-on-exit")))
        return;
    Check(SUCCEEDED(CoCreateGuid(&o.generation)));
    WriteOptions(o);
    Check(cleanup::Sweep(Directory(), true), ProjectResult::Io);
}
bool Preview(const std::wstring &id, Thumbnail &thumb) {
    try {
        auto f = OpenSnapshot(Path(id));
        if (!f)
            return false;
        ProtectedStream stream(f.get(), true, sizeof(thumb));
        Summary info;
        stream.Header(info);
        stream.Cover(thumb.data(), sizeof(thumb));
        return true;
    } catch (...) {
        return false;
    }
}
std::vector<std::unique_ptr<Snapshot>> Acquire(const std::vector<std::wstring> &ids) {
    std::vector<std::unique_ptr<Snapshot>> batch;
    {
        Guard guard;
        auto entries = List();
        for (auto &id : ids) {
            auto key = id.empty() && !entries.empty() ? entries.front().id : id;
            Check(std::any_of(entries.begin(), entries.end(), [&](const Entry &e) { return e.id == key; }),
                  ProjectResult::Io);
            auto f = OpenSnapshot(Path(key));
            Check(bool(f), ProjectResult::Io);
            batch.push_back(std::make_unique<Snapshot>(std::move(f)));
        }
    }
    for (auto &item : batch)
        item->Inspect();
    return batch;
}
ProjectResult Restore(const std::wstring &id, Project &destination) {
    try {
        auto batch = Acquire({id});
        destination = batch.front()->Decode();
        return ProjectResult::Ok;
    } catch (ProjectResult e) {
        return e;
    } catch (const std::bad_alloc &) {
        return ProjectResult::Limit;
    } catch (...) {
        return ProjectResult::Io;
    }
}
std::future<ProjectResult> Save(const std::wstring &id, const Options &options, bool existing, const Scene &scene,
                                Comparison comparison, int numberStyle, std::atomic_bool &cancel) {
    Project project{scene, comparison, numberStyle};
    return std::async(std::launch::async, [id, options, existing, project = std::move(project),
                                           marks = archive::Freeze(scene), &cancel]() mutable {
        try {
            auto target = Path(id);
            AtomicOutput temp(target.wstring());
            auto info = Describe(project.scene);
            Check(info.pixels <= archive::Stream::MaxPixels, ProjectResult::Limit);
            auto policy = Settings();
            if (!policy.enabled || !IsEqualGUID(policy.generation, options.generation) || cancel.load())
                return ProjectResult::Canceled;
            auto thumb = Render(project.scene, marks, cancel);
            File file(_wfsopen(temp.path.c_str(), L"wbx", _SH_DENYRW), fclose);
            Check(bool(file), ProjectResult::Io);
            temp.created = 1;
            ProtectedStream stream(file.get(), false);
            stream.Header(info);
            stream.Cover(thumb.data(), sizeof(thumb));
            archive::Transfer(stream, project, &marks, &cancel);
            Check(_ftelli64(file.get()) <= int64_t(options.megabytes) * 1048576, ProjectResult::Limit);
            Guard guard;
            auto current = Settings();
            if (cancel.load() || !current.enabled || !IsEqualGUID(current.generation, options.generation) ||
                fs::exists(cleanup::Marker(target)) || (existing && !fs::exists(target)))
                return ProjectResult::Canceled;
            auto entries = Scan();
            Finish(file);
            auto bytes = fs::file_size(temp.path);
            Check(PinnedSize(entries, id) + bytes <= uint64_t(current.megabytes) * 1048576, ProjectResult::Limit);
            Entry updated{id, 0, bytes};
            std::erase_if(entries, [&](const Entry &e) {
                if (e.id != id)
                    return false;
                updated.pinned = e.pinned;
                return true;
            });
            FILETIME now{};
            GetSystemTimeAsFileTime(&now);
            updated.time = Ticks(now);
            entries.insert(entries.begin(), std::move(updated));
            Check(temp.Publish(), ProjectResult::Io);
            // Publication is final. A failed eviction is retried during the next scan.
            try {
                Prune(current, std::move(entries));
            } catch (...) {
            }
            return ProjectResult::Ok;
        } catch (ProjectResult e) {
            return e;
        } catch (...) {
            return ProjectResult::Io;
        }
    });
}
} // namespace studio::recent
