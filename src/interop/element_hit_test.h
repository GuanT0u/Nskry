#pragma once

#include <windows.h>
#include <atomic>
#include <memory>
#include <vector>

namespace nskry {

struct ElementHitTest {
    HWND window{};
    POINT point{};
    RECT bounds{};
    // Published once on completion. The caller owns no provider COM objects.
    std::vector<RECT> containers;
    std::atomic<bool> ready{};
};

std::shared_ptr<ElementHitTest> RequestElementHitTest(HWND window, POINT point, RECT bounds);

} // namespace nskry
