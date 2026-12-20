#pragma once
#include "canvas.h"
#include <future>

namespace studio {
// Bind to stable layer identities. Indices are derived only for display.
struct Comparison {
    int first = 0, second = 1, delay = 1000;
    uint64_t a{}, b{};
    void Sync(const Scene &source);
    void Cycle(bool changeFirst, const Scene &source);
    bool Ready() const { return first >= 0 && second >= 0 && first != second; }
    bool Prepare(const Scene &source, Canvas &output) const;
    std::future<bool> StartGif(const Scene &source, std::wstring path, std::atomic_bool &cancel) const;
    bool SaveGif(const Scene &source, const std::wstring &path) const;
};
} // namespace studio
