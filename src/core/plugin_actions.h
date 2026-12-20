#pragma once

#include <cstddef>
#include <string>
#include <vector>

namespace nskry {

struct PluginIconPoint { float x, y; };
using PluginToolbarIcon = std::vector<std::vector<PluginIconPoint>>;
inline constexpr std::size_t kMaxPluginIconStrokePoints = 16;

struct PluginToolbarAction {
    std::wstring id;
    std::wstring label;
    std::wstring actionId;
    PluginToolbarIcon icon;
};
struct PluginImageAction {
    std::wstring id;
    std::wstring label;
    PluginToolbarIcon icon;
    bool preview{};
};

} // namespace nskry
