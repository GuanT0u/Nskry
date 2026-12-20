#include "canvas.h"
#include "comparison.h"
#include "project.h"
#include "recent_session.h"
#include "recent_cipher.h"
#include "recent_composition.h"
#include "viewport.h"
#include "properties.h"
#include <psapi.h>
#include <filesystem>
#include <iostream>
#include <fstream>
#include <stdexcept>
#include <utility>
#include <cstdlib>
#include <new>

// Fault injection is local to the test executable and disabled outside the tested call.
namespace {
thread_local int allocationsUntilFailure = -1;
}
void *operator new(std::size_t n) {
    if (allocationsUntilFailure >= 0 && allocationsUntilFailure-- == 0)
        throw std::bad_alloc{};
    if (auto p = std::malloc(n ? n : 1))
        return p;
    throw std::bad_alloc{};
}
void operator delete(void *p) noexcept {
    std::free(p);
}
void operator delete(void *p, std::size_t) noexcept {
    std::free(p);
}

using namespace studio;
namespace fs = std::filesystem;
#define CHECK(x)                                                                                                  \
    do {                                                                                                          \
        if (!(x))                                                                                                 \
            throw std::runtime_error(#x);                                                                         \
    } while (false)

Image Solid(int w, int h, uint32_t rgb) {
    auto image = std::make_shared<Picture>(w, h);
    std::fill_n(reinterpret_cast<uint32_t *>(image->data), w * h, rgb | 0xff000000);
    return image;
}
uint32_t Pixel(Gdiplus::Bitmap &bmp, int x, int y) {
    Gdiplus::Color c;
    CHECK(bmp.GetPixel(x, y, &c) == Gdiplus::Ok);
    return c.GetValue() & 0xffffff;
}
void FailureAndCache() {
    Canvas c;
    c.Add(Solid(48, 48, 0xff0000));
    auto fails = [](auto op, int index = 0) {
        allocationsUntilFailure = index;
        try {
            op();
        } catch (const std::bad_alloc &) {
            allocationsUntilFailure = -1;
            return true;
        }
        allocationsUntilFailure = -1;
        return false;
    };
    CHECK(fails([&] { c.BeginEdit(); }, 1));
    CHECK(c.Marks().IsEmpty() && !c.CanUndo());
    Viewport viewport;
    Gdiplus::Bitmap surface(48, 48, PixelFormat32bppARGB);
    auto draw = [&] {
        {
            Gdiplus::Graphics g(&surface);
            CHECK(viewport.Draw(g, c, 48, 48, 0, 0, 1, 0, false, Gdiplus::Color::White));
        }
        return Pixel(surface, 24, 24);
    };
    CHECK(draw() == 0xff0000 && draw() == 0xff0000);
    auto n = c.BeginEdit();
    auto mask = std::make_unique<Effect>(Action::Cover, RECT{8, 8, 40, 40}, RGB(0, 255, 0));
    CHECK(!fails([&] {
        c.Marks().InsertShape(std::move(mask));
        c.MarkEdited(n);
    }));
    CHECK(draw() == 0x00ff00 && draw() == 0x00ff00);
    auto selected = c.Marks().SelectedShape();
    CHECK(selected && fails([&] { c.History(false); }));
    CHECK(c.Marks().SelectedShape() == selected && c.CanUndo() && !c.CanRedo() && draw() == 0x00ff00);
    CHECK(c.History(false) && draw() == 0xff0000);
    auto next = Solid(16, 16, 0);
    CHECK(fails([&] { c.Add(next); }));
    CHECK(c.scene.layers.size() == 1 && c.CanRedo() && c.Marks().CanRedo());
    CHECK(c.History(true) && draw() == 0x00ff00);
}
void ArchiveChecksum() {
    struct Sink : archive::Stream {
        Sink() : Stream(nullptr, false) {}
        uint32_t last{};
        void Raw(void *p, size_t size) override {
            if (size == 4)
                memcpy(&last, p, 4);
        }
    };
    char check[] = "123456789";
    for (size_t split = 0; split <= 9; ++split) {
        Sink sink;
        sink.Bytes(check, split);
        sink.Bytes(check + split, 9 - split);
        sink.Finish();
        CHECK(sink.last == 0xcbf43926u);
    }
}
void LayerEquivalence(recent::Options options) {
    constexpr int w = 257, h = 131;
    options.count = 4;
    recent::Configure(options);
    auto policy = recent::Settings();
    std::atomic_bool cancel{};
    std::vector<std::wstring> ids;
    std::vector<Image> expected;
    for (int variant = 0; variant < 4; ++variant) {
        Canvas c;
        auto source = Solid(w, h, 0);
        for (int i = 0; i < w * h; ++i) {
            auto a = uint32_t(i % 256);
            reinterpret_cast<uint32_t *>(source->data)[i] = (a << 24) | ((a / 2) << 16) | ((a / 3) << 8) | a;
        }
        c.Add(source);
        if (variant) {
            auto box =
                std::make_unique<nskry::RectShape>(POINT{5, 10}, POINT{245, 125}, RGB(200, 16, 42), 4, false);
            box->shadow = true;
            c.Marks().InsertShape(std::move(box));
            c.Marks().InsertShape(std::make_unique<Effect>(Action::Cover, RECT{55, 38, 151, 76}, RGB(18, 20, 22)));
        }
        if (variant == 2) {
            c.Marks().InsertShape(std::make_unique<nskry::MosaicShape>(POINT{30, 20}, POINT{176, 92}, 9));
            c.Marks().InsertShape(std::make_unique<nskry::MosaicShape>(POINT{268, 135}, POINT{190, 89}, 13));
        }
        if (variant == 3)
            c.Marks().InsertShape(std::make_unique<Effect>(Action::Erase, RECT{160, 70, 205, 119}, 0));
        auto reference = Solid(w, h, 0xffffff);
        {
            Gdiplus::Graphics g(reference->bitmap.get());
            CHECK(c.Draw(g, 0, 0, 1));
        }
        // Compare the shared GIF/composition raster against the full canvas.
        for (int turns = 0; turns < 5; ++turns) {
            Canvas test;
            test.Add(source);
            auto &l = test.Current();
            l.x = -37;
            l.y = 18;
            l.turns = turns % 4;
            l.crop = {3, 5, 8, 13};
            if (turns == 4)
                l.scale = 75;
            auto actual = Solid(l.width(), l.height(), 0);
            auto baseline = Solid(l.width(), l.height(), 0xffffff);
            {
                Gdiplus::Graphics g(baseline->bitmap.get());
                CHECK(test.Draw(g, 37, -18, 1));
            }
            CHECK(RenderSingleLayer(test, *actual));
            CHECK(memcmp(actual->data, baseline->data, size_t(l.width()) * l.height() * 4) == 0);
        }
        expected.push_back(reference);
        Canvas worker;
        auto view = Picture::WorkerView(source, c.Marks().SnapshotShapes());
        CHECK(view->data == source->data && view->bitmap != source->bitmap);
        worker.Add(view);
        auto rendered = Solid(w, h, 0xffffff);
        {
            Gdiplus::Graphics g(rendered->bitmap.get());
            CHECK(worker.Draw(g, 0, 0, 1));
        }
        CHECK(memcmp(reference->data, rendered->data, w * h * 4) == 0);
        ids.push_back(recent::NewId());
        CHECK(recent::Save(ids.back(), policy, false, c.scene, {}, 0, cancel).get() == ProjectResult::Ok);
    }
    Project joined;
    bool compare = false;
    CHECK(recent::OpenRequest(recent::Request(Layout::Row, ids), joined, compare) == ProjectResult::Ok);
    for (size_t i = 0; i < ids.size(); ++i) {
        auto &p = *joined.scene.layers.at(i).image;
        CHECK(p.marks.IsEmpty() && memcmp(expected[i]->data, p.data, w * h * 4) == 0);
        Project original;
        CHECK(recent::Restore(ids[i], original) == ProjectResult::Ok);
        auto &src = *original.scene.layers.front().image;
        CHECK(src.data[3] == 0 && src.marks.IsEmpty() == (i == 0));
    }
    recent::Clear();
    policy = recent::Settings(); // Clear invalidates all previous save tokens.
    // Deliberately unsorted, large enough for bounded concurrent decoding.
    ids.clear();
    for (int width : {1100, 1400, 1200}) {
        Canvas c;
        c.Add(Solid(width, 1024, 0x335577));
        ids.push_back(recent::NewId());
        CHECK(recent::Save(ids.back(), policy, false, c.scene, {}, 0, cancel).get() == ProjectResult::Ok);
    }
    CHECK(recent::OpenRequest(recent::Request(Layout::Column, ids), joined, compare) == ProjectResult::Ok);
    int widths[] = {1100, 1400, 1200};
    for (int i = 0; i < 3; ++i) {
        auto &l = joined.scene.layers.at(i);
        CHECK(l.id == i + 1 && l.image->w == widths[i] && l.y == i * 1024);
        CHECK(GetCurrentObject(l.image->dc, OBJ_BITMAP) == l.image->dib);
    }
    recent::Clear();
}
void RecentHistory() {
    namespace h = studio::recent;
    wchar_t previous[32768]{};
    GetEnvironmentVariableW(L"LOCALAPPDATA", previous, 32768);
    auto temp = fs::temp_directory_path() / h::NewId();
    struct Cleanup {
        fs::path path;
        wchar_t *env;
        ~Cleanup() {
            SetEnvironmentVariableW(L"LOCALAPPDATA", *env ? env : nullptr);
            std::error_code ec;
            fs::remove_all(path, ec);
        }
    } cleanup{temp, previous};
    CHECK(SetEnvironmentVariableW(L"LOCALAPPDATA", temp.c_str()));
    auto o = h::Settings();
    CHECK(!o.enabled && h::List().empty());
    Canvas c;
    c.Add(Solid(64, 64, 0xff0000));
    c.Marks().InsertShape(std::make_unique<Effect>(Action::Cover, RECT{10, 10, 50, 50}, RGB(0, 255, 0)));
    Comparison ab;
    ab.Sync(c.scene);
    auto flush = [&](bool fresh) {
        h::Session session;
        session.Start(fresh);
        session.Observe(nullptr, c, ab, 1);
        CHECK(session.Tick(nullptr, c, ab, 1, true) == ProjectResult::Ok);
    };
    flush(true);
    CHECK(!fs::exists(h::Directory()));
    o.enabled = 1;
    o.count = 1;
    LayerEquivalence(o);
    h::Configure(o);
    o = h::Settings();
    flush(false);
    CHECK(h::List().empty());
    flush(true);
    auto entries = h::List();
    CHECK(entries.size() == 1);
    auto first = entries.front().id;
    h::Thumbnail thumb;
    CHECK(h::Preview(first, thumb));
    CHECK((thumb[h::ThumbW * 43 + 72] & 0xffffff) == 0x00ff00);
    Project p;
    CHECK(h::Restore({}, p) == ProjectResult::Ok && p.numberStyle == 1);
    int count = 0;
    p.scene.layers.at(0).image->marks.VisitShapes([&](const auto &) { ++count; });
    CHECK(count == 1);
    auto path = h::Directory() / (first + L".recent");
    CHECK(LoadProject(path.wstring(), p) != ProjectResult::Ok);
    std::atomic_bool cancel{};
    auto save = [&](const std::wstring &id, bool exists = false) {
        return h::Save(id, o, exists, c.scene, ab, 2, cancel).get();
    };
    auto second = h::NewId();
    {
        Handle lock{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)};
        CHECK(lock.value != INVALID_HANDLE_VALUE);
        CHECK(save(second) == ProjectResult::Ok);
        CHECK(h::List().size() == 1 && h::List().front().id == second);
        CHECK(fs::exists(path));
    }
    CHECK(h::List().size() == 1 && !fs::exists(path));
    h::Delete(second);
    CHECK(save(first) == ProjectResult::Ok);
    {
        std::fstream file(path, std::ios::in | std::ios::out | std::ios::binary);
        file.seekg(-1, std::ios::end);
        char end{};
        file.get(end);
        file.seekp(-1, std::ios::end);
        file.put(end ^ 1);
    }
    CHECK(h::Restore(first, p) != ProjectResult::Ok && p.numberStyle == 1);
    {
        auto file = std::unique_ptr<FILE, decltype(&fclose)>(_wfopen(path.c_str(), L"wb"), fclose);
        CHECK(file);
        h::ProtectedStream legacy(file.get(), false);
        legacy.Cover(thumb.data(), sizeof(thumb));
        archive::Transfer(legacy, p);
    }
    CHECK(h::Preview(first, thumb) && h::Restore(first, p) == ProjectResult::Ok && p.numberStyle == 1);
    auto modified = fs::last_write_time(path);
    h::Rename(first, L"Sample & 示例");
    h::Pin(first, true);
    CHECK(fs::last_write_time(path) == modified);
    CHECK(h::List().front().pinned && h::List().front().name == L"Sample & 示例");
    CHECK(save(first, true) == ProjectResult::Ok && h::List().front().pinned);
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(24 * 8));
    CHECK(save(second) == ProjectResult::Ok);
    CHECK(h::List().size() == 2 && h::List().front().id == second);
    bool compare = false;
    Project joined;
    auto combine = [&](Layout mode) { return h::OpenRequest(h::Request(mode, {first, second}), joined, compare); };
    CHECK(combine(Layout::Row) == ProjectResult::Ok && !compare);
    CHECK(joined.scene.layers.size() == 2 && joined.scene.layers.at(1).x == 64);
    CHECK(Pixel(*joined.scene.layers.front().image->bitmap, 32, 32) == 0x00ff00);
    CHECK(combine(Layout::Column) == ProjectResult::Ok && joined.scene.layers.at(1).y == 64);
    CHECK(combine(Layout::Overlay) == ProjectResult::Ok && compare && joined.comparison.Ready());
    CHECK(joined.scene.layers.at(1).opacity == 50 && joined.comparison.a != joined.comparison.b);
    CHECK(h::OpenRequest(h::Request(Layout::Overlay, {first, first}), joined, compare) == ProjectResult::Invalid);
    h::Delete(second);
    CHECK(combine(Layout::Row) == ProjectResult::Io && joined.scene.layout == Layout::Overlay);
    h::Pin(first, false);
    CHECK(h::List().empty() && !fs::exists(h::Directory() / (first + L".label")));
    CHECK(save(second) == ProjectResult::Ok && !fs::exists(path));
    CHECK(save(first, true) == ProjectResult::Canceled);
    path = h::Directory() / (second + L".recent");
    fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(24 * 8));
    CHECK(h::List().empty() && !fs::exists(path));
    CHECK(save(second) == ProjectResult::Ok);
    h::Delete(second);
    CHECK(save(second, true) == ProjectResult::Canceled);
    h::Clear();
    CHECK(save(second) == ProjectResult::Canceled);
    o.clearOnExit = 1;
    o.megabytes = 1;
    h::Configure(o);
    o = h::Settings();
    CHECK(save(second) == ProjectResult::Ok);
    fs::resize_file(path, 1048577);
    CHECK(h::List().empty());
    CHECK(save(second) == ProjectResult::Ok);
    h::Rename(second, L"private");
    h::Pin(second, true);
    fs::resize_file(path, 1048576);
    CHECK(save(first) == ProjectResult::Limit);
    CHECK(h::List().size() == 1 && h::List().front().id == second);
    CHECK(save(second, true) == ProjectResult::Ok);
    CHECK(h::List().front().name == L"private" && h::List().front().pinned);
    o.megabytes = 2;
    h::Configure(o);
    fs::resize_file(path, 1048577);
    o.megabytes = 1;
    bool rejected = false;
    try {
        h::Configure(o);
    } catch (ProjectResult error) {
        rejected = error == ProjectResult::Limit;
    }
    CHECK(rejected && h::Settings().megabytes == 2 && fs::exists(path));
    h::Clear(true);
    CHECK(!fs::exists(h::Directory() / (second + L".label")));
    CHECK(h::List().empty());
    auto orphan = h::Directory() / (first + L".label");
    auto abandoned = h::Directory() / (first + L".recent.1111.555.tmp");
    auto unrelated = h::Directory() / L"other.tmp";
    for (auto f : {orphan, abandoned, unrelated, h::Directory() / L"settings.v1"})
        std::ofstream(f) << "test";
    CHECK(!h::Settings().enabled);
    h::Clear();
    CHECK(!fs::exists(orphan) && !fs::exists(abandoned) && fs::exists(unrelated));
    o.enabled = 0;
    o.clearOnExit = 0;
    h::Configure(o);
    CHECK(save(second) == ProjectResult::Canceled);
}
void ProjectRoundTrip() {
    Effect spot(Action::Spot, {0, 0, 100, 100});
    CHECK(!spot.HitTest({50, 50}, 5) && spot.HitTest({50, 1}, 5));
    Canvas c;
    auto first = Solid(400, 330, 0x916734);
    c.Add(first);
    auto insert = [&](auto s) {
        auto n = c.BeginEdit();
        c.Marks().InsertShape(std::move(s));
        c.MarkEdited(n);
    };
    POINT a{15, 25}, b{65, 70};
    auto red = RGB(222, 0, 0);
    insert(std::make_unique<RectShape>(a, b, red, 4, false));
    insert(std::make_unique<EllipseShape>(POINT{90, 20}, POINT{150, 70}, red, 2, true));
    insert(std::make_unique<ArrowShape>(b, POINT{107, 90}, red, 2));
    insert(std::make_unique<LineShape>(b, POINT{46, 122}, red, 4));
    auto pen = std::make_unique<PenShape>(POINT{12, 120}, red, 3);
    pen->AddPoint({90, 117});
    pen->AddPoint({108, 126});
    insert(std::move(pen));
    insert(std::make_unique<MosaicShape>(POINT{121, 111}, POINT{180, 150}, 8));
    insert(std::make_unique<NumberShape>(POINT{250, 65}, 17, red, 2, 1));
    insert(std::make_unique<Dimension>(POINT{100, 200}, POINT{242, 200}, false, red, 3));
    auto label = std::make_unique<TextShape>(POINT{22, 230}, L"Nscry 文字", red, 18);
    label->SetScale(1.253, 1.728);
    insert(std::move(label));
    c.Marks().ToggleShadow();
    insert(std::make_unique<Effect>(Action::Spot, RECT{14, 24, 330, 310}, 0));
    insert(std::make_unique<Effect>(Action::Cover, RECT{150, 151, 183, 175}, red));
    insert(std::make_unique<Effect>(Action::Erase, RECT{203, 125, 262, 147}, 0));
    auto ocr = std::make_unique<Effect>(Action::TextMask, RECT{200, 250, 300, 290}, red,
                                        std::vector<RECT>{{200, 250, 240, 290}, {260, 250, 300, 290}});
    ocr->endPt = {350, 310};
    insert(std::move(ocr));
    c.Trim({3, 4, 390, 324});
    c.Rotate(1);
    c.Current().scale = 130;
    auto second = Solid(100, 60, 0x224466);
    reinterpret_cast<uint32_t *>(second->data)[42] = 0x80101010;
    c.Add(second);
    c.Arrange(Layout::Overlay);
    c.Nudge(6, -3);
    c.Current().opacity = 35;
    c.Arrange(Layout::Row);
    c.scene.backdrop = {2, 32, 12, 60, true};
    Comparison ab;
    ab.Sync(c.scene);
    ab.Cycle(true, c.scene);
    ab.delay = 1500;
    auto original = c.Export();
    auto path =
        fs::temp_directory_path() / (L"Nscry-test-" + std::to_wstring(GetCurrentProcessId()) + L".nscryproj");
    std::atomic_bool cancel{};
    auto save = SaveProject(c.scene, ab, 2, path.wstring(), cancel);
    c.Select(0);
    CHECK(c.Marks().SelectTextAt({30, 240}, 3));
    CHECK(c.Marks().DeleteSelected());
    c.Nudge(55, 7);
    auto saved = save.get();
    if (saved != ProjectResult::Ok)
        std::cerr << "Project save result " << int(saved) << "\n";
    CHECK(saved == ProjectResult::Ok);
    Project project;
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Ok);
    CHECK(project.comparison.first == 1 && project.comparison.delay == 1500 && project.numberStyle == 2);
    Canvas restored;
    restored.Restore(std::move(project.scene));
    CHECK(!restored.CanUndo() && !restored.CanRedo() && restored.scene.layers.size() == 2);
    CHECK(restored.Current().compareX == 6 && restored.Current().compareY == -3 &&
          restored.Current().compareOpacity == 35);
    CHECK(reinterpret_cast<uint32_t *>(restored.Current().image->data)[42] == 0x80101010);
    auto reopened = restored.Export();
    CHECK(original && reopened && original->GetWidth() == reopened->GetWidth() &&
          original->GetHeight() == reopened->GetHeight());
    for (unsigned y = 0; y < original->GetHeight(); ++y)
        for (unsigned x = 0; x < original->GetWidth(); ++x)
            CHECK(Pixel(*original, x, y) == Pixel(*reopened, x, y));
    restored.Select(0);
    auto target = restored.Marks().SelectTextAt({30, 240}, 3);
    CHECK(target && target->text == L"Nscry 文字");
    auto n = restored.BeginEdit();
    restored.Marks().CommitText(target->position, target->index, L"Updated");
    restored.MarkEdited(n);
    CHECK(restored.History(false) && restored.History(true));
    restored.Add(Solid(25, 25, 0));
    CHECK(restored.Current().id > 2);
    cancel = true;
    CHECK(SaveProject(c.scene, ab, 1, path.wstring(), cancel).get() == ProjectResult::Canceled);
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Ok && project.numberStyle == 2);
    cancel = false;
    {
        Handle lock{CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr)};
        CHECK(lock.value != INVALID_HANDLE_VALUE);
        CHECK(SaveProject(c.scene, ab, 1, path.wstring(), cancel).get() == ProjectResult::Io);
    }
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Ok && project.numberStyle == 2);
    CHECK(SaveProject(c.scene, ab, 1, path.wstring(), cancel).get() == ProjectResult::Ok);
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Ok && project.numberStyle == 1);
    auto retained = project.scene.layers[0].image;
    {
        std::fstream f(path, std::ios::out | std::ios::in | std::ios::binary);
        f.seekg(-1, std::ios::end);
        int v = f.get();
        f.seekp(-1, std::ios::end);
        f.put(char(v ^ 1));
    }
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Invalid &&
          project.scene.layers[0].image == retained);
    auto length = fs::file_size(path);
    fs::resize_file(path, length - 1);
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Invalid &&
          project.scene.layers[0].image == retained);
    {
        std::fstream f(path, std::ios::out | std::ios::in | std::ios::binary);
        f.seekp(8);
        f.put(99);
    }
    CHECK(LoadProject(path.wstring(), project) == ProjectResult::Unsupported);
    fs::remove(path);
}
void HistoryLimits() {
    Canvas c, pair;
    Comparison ab;
    auto a = Solid(10, 10, 0xff0000), b = Solid(10, 10, 255);
    c.Add(a);
    c.Add(b);
    ab.Sync(c.scene);
    c.Add(Solid(10, 10, 0xff00));
    c.Select(0);
    c.Raise();
    CHECK(ab.Prepare(c.scene, pair) && pair.Current().image == a && pair.scene.layers[1].image == b);
    c.Remove();
    CHECK(!ab.Prepare(c.scene, pair));
    CHECK(c.History(false) && ab.Prepare(c.scene, pair));
    CHECK(c.History(true) && !ab.Prepare(c.scene, pair));
    ab.Cycle(true, c.scene);
    CHECK(ab.Prepare(c.scene, pair) && pair.Current().image != b);
    Canvas history;
    history.Add(a);
    auto mark = [&]() {
        auto n = history.BeginEdit();
        history.Marks().InsertShape(std::make_unique<Dimension>(POINT{1, 2}, POINT{4, 2}, false, 0));
        history.MarkEdited(n);
    };
    for (int i = 0; i < 300; ++i)
        mark();
    CHECK(history.Marks().HistoryDepth() == 256);
    for (int i = 0; i < 256; ++i)
        CHECK(history.History(false));
    CHECK(!history.History(false) && !history.Marks().CanUndo());
    CHECK(history.History(true));
    history.Nudge(1, 0);
    CHECK(!history.CanRedo() && !history.Marks().CanRedo());
    std::weak_ptr<Picture> expired;
    for (int i = 0; i < 5; ++i) {
        history.Add(Solid(3840, 2160, 0));
        if (!i)
            expired = history.Current().image;
        history.Remove();
    }
    CHECK(expired.expired());
    CHECK(history.History(false) && history.scene.layers.size() == 2);
    CHECK(history.History(true) && history.scene.layers.size() == 1);
}
void DesignTools() {
    Canvas doc;
    auto img = Solid(96, 64, 0xabc123);
    doc.Add(img);
    auto data = reinterpret_cast<uint32_t *>(img->data);
    data[12 * 96 + 23] = 0xff000000;
    doc.Trim({8, 5, 88, 55});
    auto &l = doc.Current();
    l.scale = 50;
    for (int turn = 0; turn < 4; ++turn) {
        l.turns = turn;
        auto t = l.transform(13, 17, 8);
        for (float offset : {.125f, .875f}) {
            Gdiplus::PointF pos(23 + offset, 12 + offset);
            t.TransformPoints(&pos, 1);
            auto src = SourcePixel(l, {LONG(pos.X), LONG(pos.Y)}, 13, 17, 8);
            CHECK(src.x == 23 && src.y == 12);
        }
    }
    l.turns = 0;
    l.scale = 100;
    auto span = Measure(l, {12, 12}, {}, false, true);
    CHECK(span.Pixels() == 15 && span.startPt.x == 8 && span.endPt.x == 22);
    CHECK(Measure(l, {23, 12}, {}, false, true).Pixels() == 1);
    l.turns = 1;
    l.scale = 150;
    auto rotated = Measure(l, {12, 12}, {}, false, true);
    CHECK(rotated.Pixels() == 50 && rotated.CanvasPixels(l) == 75);
    CHECK(span.CanvasPixels(l) == 23);
    auto manual = Measure(l, {48, 17}, {17, 24}, true, false);
    CHECK(manual.Pixels() == 32 && manual.endPt.y == 17);
    manual.EditFrom(span, 1, {7, 9});
    CHECK(manual.endPt.y == manual.startPt.y);
    auto n = doc.Marks().HistoryDepth();
    doc.Marks().InsertShape(std::make_unique<Dimension>(span));
    doc.MarkEdited(n);
    CHECK(doc.History(false) && doc.History(true));
    CHECK(doc.Export());
    CHECK(doc.History(false));
    Magnifier lens;
    CHECK(lens.Sample(doc, {20, 20}, false));
    CHECK(ColorText(lens.color, false) == L"#ABC123" && ColorText(lens.color, true) == L"rgb(171, 193, 35)");
    CHECK(!lens.Sample(doc, {-1, -1}, false));
    l.turns = 0;
    l.scale = 100;
    doc.Marks().InsertShape(std::make_unique<Effect>(Action::Cover, RECT{12, 10, 50, 40}, RGB(10, 20, 30)));
    CHECK(lens.Sample(doc, {15, 15}, false) && lens.color == RGB(10, 20, 30));
    Canvas ab, pair;
    Comparison c;
    ab.Add(Solid(103, 71, 0xff0000));
    CHECK(!c.Prepare(ab.scene, pair));
    ab.Add(Solid(103, 71, 0x0000ff));
    ab.Arrange(Layout::Overlay);
    ab.Nudge(6, 0);
    ab.Arrange(Layout::Row);
    CHECK(c.Prepare(ab.scene, pair) && pair.scene.layers[1].x == 6);
    c.Cycle(true, ab.scene);
    CHECK(c.first == 1 && c.second == 0);
    c.Cycle(false, ab.scene);
    auto path = fs::temp_directory_path() / (L"Nscry-compare-" + std::to_wstring(GetCurrentProcessId()) + L".gif");
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    bool ok = c.SaveGif(ab.scene, path.wstring());
    CoUninitialize();
    CHECK(ok);
    {
        Gdiplus::Bitmap gif(path.c_str());
        CHECK(gif.GetWidth() == 109 && gif.GetHeight() == 71 &&
              gif.GetFrameCount(&Gdiplus::FrameDimensionTime) == 2);
        CHECK(Pixel(gif, 20, 20) == 0xff0000);
        CHECK(gif.SelectActiveFrame(&Gdiplus::FrameDimensionTime, 1) == Gdiplus::Ok);
        CHECK(Pixel(gif, 20, 20) == 0x0000ff && Pixel(gif, 1, 20) == 0xffffff);
    }
    std::atomic_bool cancel{true};
    auto pending = c.StartGif(ab.scene, path.wstring(), cancel);
    CHECK(pending.valid() && !pending.get() && fs::exists(path));
    fs::remove(path);
}
void Effects() {
    Canvas doc;
    auto img = Solid(96, 64, 0xffeedd);
    doc.Add(img);
    auto data = reinterpret_cast<uint32_t *>(img->data);
    data[10 * 96 + 18] = 0xff00ff00;
    doc.Trim({8, 5, 88, 55});
    doc.Rotate(1);
    auto rotated = doc.Export();
    CHECK(rotated && rotated->GetWidth() == 50 && rotated->GetHeight() == 80);
    CHECK(Pixel(*rotated, 44, 10) == 0x00ff00);
    auto pt = doc.Current().local({44, 10});
    CHECK(pt.x == 18 && pt.y == 10);
    auto add = [&](Action action, RECT box, COLORREF color = RGB(0, 0, 0), std::vector<RECT> regions = {}) {
        auto n = doc.Marks().HistoryDepth();
        doc.Marks().InsertShape(std::make_unique<Effect>(action, box, color, std::move(regions)));
        doc.MarkEdited(n);
    };
    add(Action::Erase, {16, 8, 21, 15});
    CHECK(Pixel(*doc.Export(), 44, 10) == 0xffeedd);
    CHECK(doc.History(false) && Pixel(*doc.Export(), 44, 10) == 0x00ff00);
    CHECK(doc.History(true));
    doc.Rotate(-1);
    add(Action::Spot, {10, 7, 32, 24});
    add(Action::Spot, {22, 12, 50, 28});
    auto spot = doc.Export();
    CHECK(Pixel(*spot, 5, 5) == 0xffeedd && Pixel(*spot, 18, 10) == 0xffeedd && Pixel(*spot, 40, 20) == 0xffeedd);
    CHECK(Pixel(*spot, 68, 38) != 0xffeedd);
    add(Action::Cover, {20, 15, 45, 33}, RGB(15, 33, 50));
    doc.Current().opacity = 40;
    auto mask = doc.Export();
    for (int y = 10; y < 28; ++y)
        for (int x = 12; x < 37; ++x)
            CHECK(Pixel(*mask, x, y) == 0x0f2132);
    doc.Rotate(1);
    auto &e = doc.Marks();
    auto pick = doc.Current().local({32, 23});
    CHECK(e.BeginPointerEdit(pick, 2));
    auto moved = doc.Current().local({36, 23});
    auto n = e.HistoryDepth();
    e.OnMouseUp(moved);
    doc.MarkEdited(n);
    CHECK(Pixel(*doc.Export(), 41, 20) == 0x0f2132);
    CHECK(doc.History(false) && Pixel(*doc.Export(), 41, 20) != 0x0f2132);
    CHECK(doc.History(true));
    doc.Rotate(-1);
    add(Action::TextMask, {50, 12, 80, 40}, RGB(1, 2, 3), {{50, 12, 60, 20}, {64, 30, 80, 40}});
    auto group = doc.Export();
    CHECK(Pixel(*group, 43, 8) == 0x010203 && Pixel(*group, 60, 27) == 0x010203 &&
          Pixel(*group, 55, 18) != 0x010203);
    CHECK(doc.History(false) && Pixel(*doc.Export(), 43, 8) != 0x010203);
    auto before = doc.scene;
    doc.scene.backdrop = {2, 24, 12, 60, true};
    doc.Commit(std::move(before));
    auto bg = doc.Export();
    CHECK(bg->GetWidth() == 128 && bg->GetHeight() == 98 && Pixel(*bg, 0, 0) != Pixel(*bg, 127, 97));
    CHECK(doc.History(false) && doc.Export()->GetWidth() == 80);
    CHECK(doc.History(true) && doc.Export()->GetWidth() == 128);
    for (int cycle = 0; cycle < 4; ++cycle)
        doc.Rotate(1);
    CHECK(doc.Current().turns == 0 && doc.Current().image == img && data[10 * 96 + 18] == 0xff00ff00);
}
void OcrMask(const fs::path &folder) {
    auto image = Solid(800, 200, 0xffffff);
    {
        Gdiplus::Graphics g(image->bitmap.get());
        Gdiplus::Font font(L"Segoe UI", 52, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush black(Gdiplus::Color::Black);
        g.DrawString(L"Hello world", -1, &font, Gdiplus::PointF(80, 55), &black);
    }
    RECT r{30, 20, 720, 180};
    auto result = RecognizeTextAreas(*image, r);
    std::cout << "Windows OCR available=" << result.available << " boxes=" << result.boxes.size() << "\n";
    CHECK(result.available && !result.boxes.empty());
    Canvas doc;
    doc.Add(image);
    doc.Marks().InsertShape(std::make_unique<Effect>(Action::TextMask, r, RGB(24, 24, 24), result.boxes));
    auto output = doc.Export();
    for (auto box : result.boxes)
        for (int y = box.top; y < box.bottom; ++y)
            for (int x = box.left; x < box.right; ++x)
                CHECK(Pixel(*output, x, y) == 0x181818);
    CHECK(Pixel(*output, 700, 100) == 0xffffff);
    CHECK(Save(*output, (folder / L"ocr-mask.png").c_str()));
    for (int y = 0; y < image->h; ++y)
        for (int x = 0; x < image->w; ++x) {
            if (Pixel(*image->bitmap, x, y) != 0xffffff)
                CHECK(Pixel(*output, x, y) == 0x181818);
        }
}
void Large(const fs::path &folder) {
    Canvas c;
    c.Add(Solid(3840, 2160, 0x233445));
    c.Add(Solid(3840, 2160, 0x80b0e0));
    auto commit = [] {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        CHECK(GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                                   sizeof(counters)));
        return counters.PrivateUsage;
    };
    c.Arrange(Layout::Overlay);
    auto base = commit();
    for (int i = 0; i < 100; ++i)
        c.Nudge(1, 0);
    for (int i = 0; i < 99; ++i)
        CHECK(c.History(false));
    c.Arrange(Layout::Row);
    c.Arrange(Layout::Overlay);
    CHECK(c.Current().x == 1 && c.Current().opacity == 50);
    auto after = commit();
    std::cout << "4K pair commit before/after 100 moves, 99 undo and relayout: " << base << " / " << after
              << " bytes\n";
    CHECK(after < base + 16 * 1024 * 1024);
    c.Arrange(Layout::Row);
    auto &e = c.Marks();
    e.SetTool(ToolType::Number);
    e.OnMouseDown({140, 155});
    e.OnMouseUp({140, 155});
    c.MarkEdited(0);
    auto image = c.Export();
    CHECK(image && image->GetWidth() == 7680 && image->GetHeight() == 2160);
    CHECK(Pixel(*image, 3839, 100) == 0x233445 && Pixel(*image, 3840, 100) == 0x80b0e0);
    CHECK(Pixel(*image, 3840 + 130, 155) != 0x80b0e0);
    CHECK(Save(*image, (folder / L"4k-pair.png").c_str()));
    image.reset();
    std::atomic_bool stop{};
    auto projectFile = folder / L"4k.nscryproj";
    auto t = std::chrono::steady_clock::now();
    auto elapsed = [&] {
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    };
    auto saving = SaveProject(c.scene, Comparison{}, 0, projectFile.wstring(), stop);
    auto dispatch = elapsed();
    CHECK(saving.get() == ProjectResult::Ok);
    std::cout << "4K project dispatch, total ms: " << dispatch << ", " << elapsed()
              << "; file bytes: " << fs::file_size(projectFile) << "\n";
    {
        Project loaded;
        t = std::chrono::steady_clock::now();
        CHECK(LoadProject(projectFile.wstring(), loaded) == ProjectResult::Ok);
        std::cout << "4K load ms: " << elapsed() << "\n";
        CHECK(loaded.scene.layers.size() == 2 && !loaded.scene.layers[1].image->marks.IsEmpty());
    }
    auto tick = GetTickCount64();
    CHECK(SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)));
    std::atomic_bool cancel{};
    auto begin = std::chrono::steady_clock::now();
    auto job = Comparison{}.StartGif(c.scene, (folder / L"4k-comparison.gif").wstring(), cancel);
    std::cout << "GIF dispatch ms: "
              << std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - begin).count()
              << "\n";
    CHECK(job.valid());
    CHECK(c.History(false));
    bool ok = job.get();
    CoUninitialize();
    CHECK(ok);
    std::cout << "4K GIF export ms: " << GetTickCount64() - tick << "\n";
}
void Model() {
    Canvas doc;
    auto a = Solid(100, 80, 0xff0000), b = Solid(80, 60, 0x0000ff);
    doc.Add(a);
    doc.Add(b);
    doc.Arrange(Layout::Row);
    auto row = doc.Export();
    CHECK(row && row->GetWidth() == 180 && row->GetHeight() == 80);
    CHECK(Pixel(*row, 99, 10) == 0xff0000 && Pixel(*row, 100, 10) == 255 && Pixel(*row, 170, 79) == 0xffffff);
    doc.Arrange(Layout::Column);
    auto col = doc.Export();
    CHECK(col->GetWidth() == 100 && col->GetHeight() == 140 && Pixel(*col, 50, 80) == 255);
    doc.Arrange(Layout::Overlay);
    auto overlay = doc.Export();
    CHECK(overlay->GetWidth() == 100);
    auto mixed = Pixel(*overlay, 20, 20);
    CHECK((mixed >> 16) >= 126 && (mixed >> 16) <= 129 && (mixed & 255) >= 126 && (mixed & 255) <= 129);
    doc.Nudge(-1, -2);
    CHECK(doc.Export()->GetWidth() == 101 && doc.Export()->GetHeight() == 82);
    CHECK(doc.History(false) && doc.Current().x == 0);
    CHECK(doc.History(true) && doc.Current().x == -1);
    doc.Arrange(Layout::Row);
    auto &e = doc.Marks();
    auto n = e.HistoryDepth();
    e.SetTool(ToolType::Rect);
    e.SetFilled(true);
    e.SetColor(RGB(0, 255, 0));
    e.OnMouseDown({10, 10});
    e.OnMouseUp({50, 50});
    doc.MarkEdited(n);
    CHECK(Pixel(*doc.Export(), 120, 20) == 0x00ff00);
    CHECK(e.BeginPointerEdit({20, 20}, 2));
    e.OnMouseUp({20, 20});
    auto p = Read(e);
    p.color = RGB(255, 255, 0);
    n = e.HistoryDepth();
    Apply(e, p);
    doc.MarkEdited(n);
    CHECK(Pixel(*doc.Export(), 120, 20) == 0xffff00);
    doc.Arrange(Layout::Column);
    CHECK(Pixel(*doc.Export(), 20, 100) == 0xffff00);
    CHECK(doc.History(false) && doc.History(false) && Pixel(*doc.Export(), 120, 20) == 0x00ff00);
    CHECK(doc.History(true) && doc.History(true));
    doc.Remove();
    CHECK(doc.scene.layers.size() == 1 && doc.History(false) && doc.Current().image == b);
    CHECK(Pixel(*doc.Export(), 20, 100) == 0xffff00);
    doc.Select(0);
    doc.Raise();
    CHECK(doc.Current().image == a);
    CHECK(doc.History(false) && doc.scene.layers[0].image == a);
    doc.Current().scale = 200;
    CHECK(doc.Export()->GetWidth() == 200);
    doc.Current().x = -40000;
    CHECK(!doc.Export());
    for (auto type : {ToolType::Rect, ToolType::Arrow, ToolType::Ellipse, ToolType::Line, ToolType::Number,
                      ToolType::Pen, ToolType::Mosaic, ToolType::Text}) {
        AnnotationEngine marks;
        marks.SetTool(type);
        if (type == ToolType::Text)
            marks.CommitText({12, 12}, {}, L"abc");
        else {
            marks.OnMouseDown({12, 12});
            marks.OnMouseUp({60, 60});
        }
        POINT pt = type == ToolType::Number    ? POINT{60, 60}
                   : type == ToolType::Ellipse ? POINT{36, 12}
                                               : POINT{12, 12};
        CHECK(marks.BeginPointerEdit(pt, 4));
        marks.OnMouseUp(pt);
        auto props = Read(marks);
        props.size = props.text ? 36 : props.mosaic ? 24 : 8;
        props.color = RGB(15, 22, 33);
        props.style = 2;
        Apply(marks, props);
        CHECK(Read(marks).size == props.size);
        CHECK(props.mosaic || Read(marks).color == props.color);
        CHECK(!props.number || Read(marks).style == 2);
        CHECK(marks.Undo() && marks.Redo());
    }
}
HWND WaitWindow(const wchar_t *cls, HWND root = nullptr) {
    for (int i = 0; i < 120; ++i) {
        HWND w{};
        while ((w = FindWindowExW(root, w, cls, nullptr)))
            if (root || IsWindowVisible(w))
                return w;
        Sleep(50);
    }
    return nullptr;
}
void Desktop(const fs::path &root) {
    const auto name = L"NscryEditorTest" + std::to_wstring(GetCurrentProcessId());
    auto desk = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    CHECK(desk && SetThreadDesktop(desk));
    auto profile = root / L"profile";
    CHECK(fs::exists(profile / L"Nskry/plugins/nskry-editor/Nscry.Editor.exe"));
    fs::create_directories(profile / L"Nskry/config");
    std::ofstream(profile / L"Nskry/config/settings.json")
        << R"({"general":{"show_startup_hint":false,"language":"zh-CN","theme":"light"},"hotkeys":{"core.capture":"Ctrl+Alt+Shift+F11","core.exit":"","plugin.nskry-editor.launch":"Ctrl+Alt+Shift+F8","plugin.nskry-editor.recent":"Ctrl+Alt+Shift+F6","plugin.nskry-editor.restore":"Ctrl+Alt+Shift+F7"}})";
    SetEnvironmentVariableW(L"LOCALAPPDATA", profile.c_str());
    STARTUPINFOW si{sizeof(si)};
    si.lpDesktop = const_cast<wchar_t *>(name.c_str());
    PROCESS_INFORMATION pi{};
    CHECK(CreateProcessW((root / L"Nscry.exe").c_str(), nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                         &pi));
    CloseHandle(pi.hThread);
    Handle core{pi.hProcess};
    auto main = WaitWindow(L"NskryMain", HWND_MESSAGE);
    DWORD pid{};
    CHECK(main && GetWindowThreadProcessId(main, &pid) && pid == pi.dwProcessId);
    struct Close {
        HWND w;
        ~Close() { PostMessageW(w, WM_CLOSE, 0, 0); }
    } close{main};
    Sleep(800);
    const auto coreCommit = [&] {
        PROCESS_MEMORY_COUNTERS_EX counters{};
        CHECK(GetProcessMemoryInfo(core.value, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&counters),
                                   sizeof(counters)));
        return counters.PrivateUsage;
    };
    const auto initialBytes = coreCommit();
    PostMessageW(main, WM_HOTKEY, 3, 0);
    auto recentWindow = WaitWindow(L"#32770");
    CHECK(recentWindow && GetDlgItem(recentWindow, 101) && !IsDlgButtonChecked(recentWindow, 101));
    CHECK(!FindWindowW(L"NskrySelectionWindow", nullptr));
    SendDlgItemMessageW(recentWindow, 101, BM_CLICK, 0, 0);
    SendDlgItemMessageW(recentWindow, 104, BM_CLICK, 0, 0);
    SendDlgItemMessageW(recentWindow, 111, BM_CLICK, 0, 0);
    CHECK(recent::Settings().enabled && recent::Settings().clearOnExit);
    PostMessageW(main, WM_HOTKEY, 1, 0);
    auto selection = WaitWindow(L"NskrySelectionWindow");
    CHECK(selection);
    auto click = [](HWND w, int x, int y, int dx = 0, int dy = 0) {
        SendMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(x, y));
        if (dx || dy)
            SendMessageW(w, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(x + dx, y + dy));
        SendMessageW(w, WM_LBUTTONUP, 0, MAKELPARAM(x + dx, y + dy));
    };
    click(selection, 60, 60, 360, 240);
    SendMessageW(selection, WM_RBUTTONUP, 0, MAKELPARAM(420, 300));
    Sleep(500);
    CHECK(!IsWindowVisible(selection));
    const auto captureBytes = coreCommit();
    PostMessageW(main, WM_HOTKEY, 2, 0);
    selection = WaitWindow(L"NskrySelectionWindow");
    CHECK(selection);
    click(selection, 60, 60, 360, 240);
    auto window = WaitWindow(L"NscryExtendedEditor");
    CHECK(window);
    Close editor{window};
    CHECK(GetWindowThreadProcessId(window, &pid) && pid != pi.dwProcessId);
    Handle child{OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)};
    CHECK(child.value);
    RECT r{};
    GetClientRect(window, &r);
    auto dpi = GetDpiForWindow(window);
    auto d = [&](int x) { return MulDiv(x, dpi, 96); };
    auto snapshot = [&](const wchar_t *file) {
        auto img = Solid(r.right, r.bottom, 0);
        CHECK(PrintWindow(window, img->dc, PW_CLIENTONLY));
        GdiFlush();
        img->LoadRgb(img->data);
        CHECK(Save(*img->bitmap, (root / file).c_str()));
    };
    snapshot(L"first.png");
    auto sample = Solid(360, 240, 0xe7efff);
    {
        Gdiplus::Graphics g(sample->bitmap.get());
        Gdiplus::Font font(L"Segoe UI", 32, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush black(Gdiplus::Color::Black);
        g.DrawString(L"Hello world", -1, &font, Gdiplus::PointF(25, 183), &black);
    }
    CHECK(Save(*sample->bitmap, (root / L"import.png").c_str()));
    auto dialogPath = [&](const fs::path &file, int button, int line = 20) {
        auto path = file.wstring();
        std::cout << "Dialog x=" << button << " y=" << line << std::endl;
        PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(button, d(line)));
        auto dialog = WaitWindow(L"#32770");
        CHECK(dialog && GetWindow(dialog, GW_OWNER) == window);
        Sleep(350);
        HWND input{};
        EnumChildWindows(
            dialog,
            [](HWND w, LPARAM arg) -> BOOL {
                wchar_t name[64]{};
                GetClassNameW(w, name, 64);
                if (IsWindowVisible(w) && !_wcsicmp(name, L"Edit")) {
                    *reinterpret_cast<HWND *>(arg) = w;
                    return FALSE;
                }
                return TRUE;
            },
            LPARAM(&input));
        CHECK(input);
        SendMessageW(input, WM_SETTEXT, 0, LPARAM(path.c_str()));
        PostMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), LPARAM(GetDlgItem(dialog, IDOK)));
        for (int i = 0; i < 60 && IsWindow(dialog); ++i)
            Sleep(50);
        if (IsWindow(dialog))
            PostMessageW(dialog, WM_CLOSE, 0, 0);
        CHECK(!IsWindow(dialog));
    };
    dialogPath(root / L"import.png", d(36));
    click(window, d(382), d(20));
    snapshot(L"overlay.png");
    click(window, d(231), d(20));
    click(window, d(85), d(64));
    int x = r.right / 2 + 52, y = (r.bottom + d(56)) / 2 - 50;
    click(window, x, y, 110, 96);
    // Exercise selecting an existing annotation with its drawing tool still active.
    click(window, x, y + 40);
    click(window, r.right - d(467) + d(4 * 27 + 12), d(119));
    snapshot(L"properties.png");
    auto exported = root / (std::to_wstring(GetTickCount64()) + L"-export.png");
    dialogPath(exported, r.right - d(120));
    for (int i = 0; i < 30 && !fs::exists(exported); ++i)
        Sleep(50);
    auto output = FromFile(exported.c_str());
    CHECK(output && output->w == 720 && output->h == 240);
    CHECK(Pixel(*output->bitmap, 412, 90) == 0x007aff);
    click(window, d(34), d(64));
    snapshot(L"result.png");
    auto check = FromFile((root / L"result.png").c_str());
    CHECK(check);
    CHECK(Pixel(*check->bitmap, x + 20, y + 20) == 0xe7efff);
    CHECK(Pixel(*check->bitmap, x, y + 40) == 0x007aff || Pixel(*check->bitmap, x, y + 20) == 0x007aff);
    click(window, r.right - d(204), d(20)); // Effects
    click(window, d(521), d(64));           // Erase
    click(window, x - 40, y + 104, 238, 60);
    snapshot(L"erase.png");
    auto cleaned = FromFile((root / L"erase.png").c_str());
    CHECK(cleaned);
    for (int j = 183; j < 227; ++j)
        for (int i = 22; i < 223; ++i)
            CHECK(Pixel(*cleaned->bitmap, x - 52 + i, y - 70 + j) == 0xe7efff);
    click(window, r.right - d(101), d(64)); // Undo
    click(window, d(601), d(64));           // OCR
    click(window, x - 40, y + 100, 240, 66);
    bool masked = false;
    for (int attempt = 0; attempt < 50 && !masked; ++attempt) {
        Sleep(150);
        auto img = Solid(r.right, r.bottom, 0);
        CHECK(PrintWindow(window, img->dc, PW_CLIENTONLY));
        GdiFlush();
        masked = GetPixel(img->dc, x - 52 + 52, y - 70 + 204) == RGB(30, 30, 35);
    }
    snapshot(L"text-mask.png");
    CHECK(masked);
    click(window, r.right - d(101), d(64)); // Undo OCR group
    click(window, d(45), d(64));            // Backdrop
    click(window, d(160), d(120));          // Blue-violet
    click(window, d(475), d(120));          // Radius
    click(window, d(595), d(120));          // Shadow
    snapshot(L"backdrop.png");
    click(window, d(360), d(64)); // Spotlight
    click(window, x - 18, y - 18, 150, 132);
    click(window, x + 170, y, 56, 60);
    click(window, d(446), d(64)); // Redact
    click(window, x + 14, y + 28, 75, 24);
    snapshot(L"effects.png");
    auto finalFile = root / (std::to_wstring(GetTickCount64()) + L"-effects.png");
    dialogPath(finalFile, r.right - d(120));
    snapshot(L"saved.png");
    auto effects = FromFile(finalFile.c_str());
    CHECK(effects && effects->w == 784 && effects->h == 304);
    CHECK(Pixel(*effects->bitmap, 8, 8) != Pixel(*effects->bitmap, 770, 290));
    CHECK(Pixel(*effects->bitmap, 444 + 31, 102 + 39) == 0x1e1e23);
    CHECK(Pixel(*effects->bitmap, 444 + 193, 102 + 23) == 0xe7efff);
    click(window, d(293), d(64)); // Clockwise
    snapshot(L"rotated.png");
    click(window, d(125), d(64)); // Crop current image
    int left = r.right / 2 + 60, top = (r.bottom + d(56)) / 2 - 180;
    click(window, left + 20, top + 20, 188, 310);
    snapshot(L"cropped.png");
    click(window, d(190), d(64)); // Restore
    click(window, d(255), d(64)); // Counterclockwise
    snapshot(L"restored.png");
    auto restored = FromFile((root / L"restored.png").c_str());
    CHECK(restored && Pixel(*restored->bitmap, x + 31, y + 39) == 0x1e1e23);
    click(window, r.right - d(276), d(20));
    click(window, d(45), d(64));
    click(window, x + 10, y + 92, 120, 0);
    snapshot(L"dimension.png");
    click(window, d(200), d(64));
    SendMessageW(window, WM_MOUSEMOVE, 0, MAKELPARAM(x + 31, y + 39));
    snapshot(L"picker.png");
    auto picker = FromFile((root / L"picker.png").c_str());
    auto center = 5 * d(12) + d(12) / 2;
    CHECK(picker && Pixel(*picker->bitmap, x + 31 + d(22) + center, y + 39 + d(18) + center) == 0x1e1e23);
    click(window, d(530), d(64));
    snapshot(L"compare.png");
    click(window, d(530), d(64));
    auto animated = root / (std::to_wstring(GetTickCount64()) + L"-comparison.gif");
    dialogPath(animated, d(610), 64);
    for (int i = 0; i < 80 && !fs::exists(animated); ++i)
        Sleep(50);
    CHECK(fs::exists(animated));
    Gdiplus::Bitmap gif(animated.c_str());
    CHECK(gif.GetFrameCount(&Gdiplus::FrameDimensionTime) == 2);
    CHECK(gif.SelectActiveFrame(&Gdiplus::FrameDimensionTime, 1) == Gdiplus::Ok);
    // Adaptive GIF quantization on a gradient can round channels by several levels.
    auto covered = Pixel(gif, 32 + 52 + 31, 32 + 70 + 39);
    CHECK(abs(int(covered >> 16) - 30) <= 8 && abs(int((covered >> 8) & 255) - 30) <= 8 &&
          abs(int(covered & 255) - 35) <= 8);
    auto projectFile = root / (std::to_wstring(GetTickCount64()) + L"-demo.nscryproj");
    dialogPath(projectFile, r.right - d(350));
    for (int i = 0; i < 100 && !fs::exists(projectFile); ++i)
        Sleep(50);
    CHECK(fs::exists(projectFile));
    Project project;
    CHECK(LoadProject(projectFile.wstring(), project) == ProjectResult::Ok);
    CHECK(project.scene.layers.size() == 2 && project.scene.backdrop.padding == 32);
    dialogPath(projectFile, r.right - d(450));
    HWND opened{};
    for (int i = 0; i < 100 && !opened; ++i) {
        HWND w{};
        while ((w = FindWindowExW(nullptr, w, L"NscryExtendedEditor", nullptr))) {
            if (w != window && IsWindowVisible(w)) {
                opened = w;
                break;
            }
        }
        if (!opened)
            Sleep(50);
    }
    CHECK(opened && IsWindow(window));
    Close reopenedWindow{opened};
    auto original = window;
    window = opened;
    snapshot(L"project-reopened.png");
    auto loaded = FromFile((root / L"project-reopened.png").c_str());
    CHECK(loaded && Pixel(*loaded->bitmap, x + 31, y + 39) == 0x1e1e23);
    click(window, x, y + 40);
    click(window, r.right - d(467) + d(12), d(119));
    auto edited = root / (std::to_wstring(GetTickCount64()) + L"-recolored.png");
    dialogPath(edited, r.right - d(120));
    for (int i = 0; i < 60 && !fs::exists(edited); ++i)
        Sleep(50);
    auto png = FromFile(edited.c_str());
    CHECK(png && Pixel(*png->bitmap, 444, 102 + 40) == 0xff3b30);
    SendMessageW(window, WM_CLOSE, 0, 0);
    window = original;
    PostMessageW(window, WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(child.value, 5000) == WAIT_OBJECT_0);
    DWORD code{};
    CHECK(GetExitCodeProcess(child.value, &code) && code == 0);
    CHECK(WaitForSingleObject(core.value, 0) == WAIT_TIMEOUT);
    Sleep(500);
    std::cout << "Core commit startup / ordinary selection / after editor exit: " << initialBytes << " / "
              << captureBytes << " / " << coreCommit() << " bytes\n";
    PostMessageW(main, WM_HOTKEY, 1, 0);
    selection = WaitWindow(L"NskrySelectionWindow");
    CHECK(selection);
    click(selection, 50, 50, 260, 180);
    SendMessageW(selection, WM_KEYDOWN, VK_ESCAPE, 0);
    auto entries = recent::List();
    CHECK(!entries.empty());
    PostMessageW(main, WM_HOTKEY, 4, 0);
    window = WaitWindow(L"NscryExtendedEditor");
    CHECK(window && !FindWindowW(L"NskrySelectionWindow", nullptr));
    snapshot(L"recent-restored.png");
    SendMessageW(window, WM_CLOSE, 0, 0);
    CHECK(recent::List().size() == entries.size());
    PostMessageW(main, WM_HOTKEY, 3, 0);
    recentWindow = WaitWindow(L"#32770");
    CHECK(recentWindow && size_t(SendDlgItemMessageW(recentWindow, 112, LB_GETCOUNT, 0, 0)) == entries.size());
    window = recentWindow;
    GetClientRect(window, &r);
    CHECK(entries.size() == 2);
    snapshot(L"initial-panel.png");
    CHECK(SendDlgItemMessageW(window, 116, WM_SETTEXT, 0, reinterpret_cast<LPARAM>(L"Before & After")));
    CHECK(SendDlgItemMessageW(window, 116, WM_GETTEXTLENGTH, 0, 0) == 14);
    SendDlgItemMessageW(window, 117, BM_CLICK, 0, 0);
    SendDlgItemMessageW(window, 118, BM_CLICK, 0, 0);
    snapshot(L"renamed-panel.png");
    CHECK(recent::List().front().name == L"Before & After");
    CHECK(recent::List().front().pinned);
    snapshot(L"recent-list.png");
    for (int action : {120, 121, 122}) {
        auto list = GetDlgItem(window, 112);
        SendMessageW(list, LB_SETSEL, TRUE, 1);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(112, LBN_SELCHANGE), reinterpret_cast<LPARAM>(list));
        CHECK(IsWindowEnabled(GetDlgItem(window, action)) && !IsWindowEnabled(GetDlgItem(window, IDOK)));
        if (action == 120)
            snapshot(L"recent-multiple.png");
        SendDlgItemMessageW(window, action, BM_CLICK, 0, 0);
        window = WaitWindow(L"NscryExtendedEditor");
        CHECK(window);
        GetClientRect(window, &r);
        snapshot(action == 120 ? L"recent-row.png" : action == 121 ? L"recent-column.png" : L"recent-compare.png");
        SendMessageW(window, WM_CLOSE, 0, 0);
        PostMessageW(main, WM_HOTKEY, 3, 0);
        recentWindow = window = WaitWindow(L"#32770");
        CHECK(window && recent::List().size() == entries.size());
    }
    // Open from the list, create a fresh autosave, then opt this window out.
    SendDlgItemMessageW(recentWindow, IDOK, BM_CLICK, 0, 0);
    window = WaitWindow(L"NscryExtendedEditor");
    CHECK(window);
    GetClientRect(window, &r);
    PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0);
    for (int i = 0; i < 90 && recent::List().size() == entries.size(); ++i)
        Sleep(50);
    CHECK(recent::List().size() == entries.size() + 1);
    auto browse = [&] {
        PostMessageW(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(r.right - d(490), d(20)));
        PostMessageW(window, WM_LBUTTONUP, 0, MAKELPARAM(r.right - d(490), d(20)));
        recentWindow = WaitWindow(L"#32770");
        CHECK(recentWindow && IsWindowVisible(GetDlgItem(recentWindow, 102)));
    };
    Sleep(350);
    const auto beforeToggle = recent::List().front();
    auto options = recent::Settings();
    options.enabled = 0;
    recent::Configure(options);
    options.enabled = 1;
    recent::Configure(options);
    PostMessageW(window, WM_KEYDOWN, VK_RIGHT, 0);
    Sleep(2400);
    CHECK(recent::List().front().time == beforeToggle.time);
    browse();
    SendDlgItemMessageW(recentWindow, 111, BM_CLICK, 0, 0);
    for (int i = 0; i < 90 && recent::List().front().time == beforeToggle.time; ++i)
        Sleep(50);
    auto resumed = recent::List().front();
    CHECK(resumed.id == beforeToggle.id && resumed.time > beforeToggle.time);
    browse();
    SendDlgItemMessageW(recentWindow, 102, BM_CLICK, 0, 0);
    // Pinned original and the oldest source, excluding this window's own autosave.
    SendDlgItemMessageW(recentWindow, 112, LB_SETSEL, TRUE, 2);
    SendMessageW(recentWindow, WM_COMMAND, MAKEWPARAM(112, LBN_SELCHANGE),
                 reinterpret_cast<LPARAM>(GetDlgItem(recentWindow, 112)));
    SendDlgItemMessageW(recentWindow, 120, BM_CLICK, 0, 0);
    SendMessageW(window, WM_CLOSE, 0, 0);
    CHECK(recent::List().size() == entries.size());
    auto joinedWindow = WaitWindow(L"NscryExtendedEditor");
    CHECK(joinedWindow);
    SendMessageW(joinedWindow, WM_CLOSE, 0, 0);
    PostMessageW(main, WM_CLOSE, 0, 0);
    CHECK(WaitForSingleObject(core.value, 5000) == WAIT_OBJECT_0);
    for (int i = 0; i < 100 && !recent::List().empty(); ++i)
        Sleep(50);
    CHECK(recent::List().empty());
}
int wmain(int argc, wchar_t **argv) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    ULONG_PTR token{};
    Gdiplus::GdiplusStartupInput input;
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok)
        return 1;
    int status = 0;
    try {
        if (argc == 3 && std::wstring_view(argv[1]) == L"--desktop")
            Desktop(fs::absolute(argv[2]));
        else if (argc == 3 && std::wstring_view(argv[1]) == L"--4k")
            Large(fs::absolute(argv[2]));
        else if (argc == 3 && std::wstring_view(argv[1]) == L"--ocr")
            OcrMask(fs::absolute(argv[2]));
        else {
            ArchiveChecksum();
            RecentHistory();
            ProjectRoundTrip();
            FailureAndCache();
            HistoryLimits();
            DesignTools();
            Model();
            Effects();
        }
    } catch (const std::exception &e) {
        std::cerr << "FAILED: " << e.what() << '\n';
        status = 1;
    }
    Gdiplus::GdiplusShutdown(token);
    return status;
}
