#pragma once
#include "recent.h"

namespace studio::recent {
// At most one writer and one pending revision. Policy invalidation is distinct
// from private mode: a stale writer must never recreate a cleared record.
class Session {
    struct Key {
        uint64_t revision, a, b;
        int delay, style;
        bool operator==(const Key &) const = default;
    };
    Options options{};
    std::wstring id;
    Key last{};
    bool started{}, dirty{}, skip{}, exists{}, capture{}, paused{}, failed{};
    std::atomic_bool cancel{};
    std::future<ProjectResult> writer;
    ProjectResult Finish() {
        if (!writer.valid())
            return ProjectResult::Ok;
        auto result = writer.get();
        if (cancel.exchange(false))
            return ProjectResult::Ok;
        if (result == ProjectResult::Ok)
            exists = true;
        else if (result == ProjectResult::Canceled) {
            paused = true;
            dirty = false;
        }
        failed = result != ProjectResult::Ok && !paused;
        return result;
    }

  public:
    static constexpr UINT Timer = 6;
    void Start(bool fresh) {
        capture = fresh;
        try {
            options = Settings();
        } catch (...) {
            options = {};
        }
    }
    bool Pending() const { return writer.valid() || dirty; }
    bool Paused() const { return paused; }
    void Retry() {
        if (!skip && !paused && options.enabled)
            dirty = true;
    }
    void Observe(HWND w, const Canvas &doc, const Comparison &c, int style) {
        Key next{doc.Revision(), c.a, c.b, c.delay, style};
        bool changed = started ? !(last == next) : capture;
        started = true;
        last = next;
        if (changed && options.enabled && !skip && !paused) {
            dirty = true;
            if (w)
                SetTimer(w, Timer, 1800, nullptr);
        }
    }
    ProjectResult Tick(HWND w, const Canvas &doc, const Comparison &c, int style, bool flush = false) noexcept {
        try {
            if (!flush && writer.valid() && writer.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
                return ProjectResult::Ok;
            if (w)
                KillTimer(w, Timer);
            auto result = Finish();
            if (dirty && options.enabled && !skip && !paused) {
                dirty = false;
                if (id.empty())
                    id = NewId();
                writer = Save(id, options, exists, doc.scene, c, style, cancel);
                if (flush || !w || !SetTimer(w, Timer, 250, nullptr))
                    return Finish();
            }
            return failed && !writer.valid() ? ProjectResult::Io : result;
        } catch (...) {
            failed = true;
            return ProjectResult::Io;
        }
    }
    std::wstring Browse(HWND w) {
        bool privateMode = skip, applied = false;
        auto next = Settings();
        if (!IsEqualGUID(next.generation, options.generation))
            paused = true;
        KillTimer(w, Timer);
        struct Rearm {
            HWND w;
            Session &session;
            ~Rearm() {
                if (session.Pending())
                    SetTimer(w, Timer, 250, nullptr);
            }
        } rearm{w, *this};
        auto selected = ShowRecent(w, &privateMode, id, paused, &applied);
        next = Settings();
        bool reset = !IsEqualGUID(next.generation, options.generation);
        if (!applied) {
            if (reset) {
                paused = true;
                dirty = false;
            }
            return selected;
        }
        bool resume = (!options.enabled || paused || skip) && next.enabled && !privateMode;
        skip = privateMode;
        if (skip || !next.enabled || reset || paused) {
            if (writer.valid())
                cancel = true;
            dirty = failed = false;
        }
        if (skip && !id.empty())
            Delete(id);
        if (skip) {
            id.clear();
            exists = false;
        } else if ((reset || paused) && !id.empty()) {
            // Retain the identity of a surviving session when recording is toggled.
            // A deleted session may only restart under a fresh ID after explicit consent.
            const auto entries = List();
            exists =
                std::any_of(entries.begin(), entries.end(), [&](const Entry &entry) { return entry.id == id; });
            if (!exists)
                id.clear();
        }
        options = next;
        paused = false;
        if (resume)
            dirty = true;
        return selected;
    }
};
} // namespace studio::recent
