#pragma once
#include "comparison.h"

namespace studio {
enum class ProjectResult { Ok, Invalid, Unsupported, Limit, Io, Canceled };
struct Project {
    Scene scene;
    Comparison comparison;
    int numberStyle{};
};
// Load publishes only after the entire document passes validation.
ProjectResult LoadProject(const std::wstring &path, Project &destination) noexcept;
std::future<ProjectResult> SaveProject(const Scene &scene, Comparison comparison, int numberStyle,
                                       std::wstring path, std::atomic_bool &cancel);
} // namespace studio
