#pragma once
#include "project.h"
#include <array>
#include <filesystem>

namespace studio::recent {
namespace fs = std::filesystem;
struct Options {
    DWORD enabled{}, count = 10, megabytes = 512, days = 7, clearOnExit{};
    GUID generation{};
};
struct Entry {
    std::wstring id;
    uint64_t time{}, size{};
    bool pinned{};
    std::wstring name;
};
constexpr int ThumbW = 144, ThumbH = 86;
using Thumbnail = std::array<uint32_t, ThumbW * ThumbH>;
fs::path Directory();
std::wstring NewId();
Options Settings();
std::wstring ShowRecent(HWND owner, bool *skip = nullptr, const std::wstring &current = {}, bool paused = false,
                        bool *applied = nullptr);
void Configure(Options options);
std::vector<Entry> List();
constexpr size_t MaxName = 64;
void Rename(const std::wstring &id, const std::wstring &name);
void Pin(const std::wstring &id, bool pinned);
void Delete(const std::wstring &id);
void Clear(bool atExit = false);
bool Preview(const std::wstring &id, Thumbnail &thumbnail);
ProjectResult Restore(const std::wstring &id, Project &destination);
std::future<ProjectResult> Save(const std::wstring &id, const Options &options, bool existing, const Scene &scene,
                                Comparison comparison, int numberStyle, std::atomic_bool &cancel);
} // namespace studio::recent
