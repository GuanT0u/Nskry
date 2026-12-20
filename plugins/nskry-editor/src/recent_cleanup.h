#pragma once
#include "recent.h"
#include "transfer.h"
#include <string_view>
namespace studio::recent::cleanup {
// Called under the history mutex. Only editor-owned names may be swept.
inline bool Valid(std::wstring_view s) {
    if (s.size() != 38 || s.front() != '{' || s.back() != '}')
        return false;
    for (size_t i = 1; i < 37; ++i) {
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (s[i] != '-')
                return false;
        } else if (!iswxdigit(s[i]))
            return false;
    }
    return true;
}
inline bool Temporary(std::wstring_view s) {
    if (!s.ends_with(L".tmp"))
        return false;
    s.remove_suffix(4);
    for (int i = 0; i < 2; ++i) {
        auto dot = s.rfind(L'.');
        if (dot == s.npos || dot + 1 == s.size() || s.find_first_not_of(L"0123456789", dot + 1) != s.npos)
            return false;
        s = s.substr(0, dot);
    }
    return s == L"settings.v1" ||
           (Valid(s.substr(0, 38)) && (s.substr(38) == L".recent" || s.substr(38) == L".label"));
}
inline bool Erase(const fs::path &p) {
    return DeleteFileW(p.c_str()) || GetLastError() == ERROR_FILE_NOT_FOUND;
}
inline fs::path Marker(const fs::path &p) {
    return fs::path(p).replace_extension(L".pending-delete");
}
// A failed delete stays hidden and will be retried on the next access.
inline bool Remove(const fs::path &path) {
    auto retry = Marker(path);
    bool ok = Erase(path);
    ok = Erase(fs::path(path).replace_extension(L".label")) && ok;
    if (ok)
        return Erase(retry);
    Handle marker{CreateFileW(retry.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (marker.value == INVALID_HANDLE_VALUE)
        marker.value = nullptr;
    return false;
}
inline bool Sweep(const fs::path &dir, bool all) {
    bool ok = true;
    for (auto &file : fs::directory_iterator(dir)) {
        auto p = file.path();
        auto name = p.filename().wstring();
        auto attr = GetFileAttributesW(p.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || attr & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT))
            continue;
        if (Temporary(name)) {
            // Writers deny deletion until publication. Their destructor cleans canceled work.
            if (!Erase(p) && GetLastError() != ERROR_SHARING_VIOLATION)
                ok = false;
            continue;
        }
        if (!Valid(p.stem().wstring()))
            continue;
        auto ext = p.extension();
        if (ext == L".pending-delete" || (all && ext == L".recent")) {
            if (!Remove(fs::path(p).replace_extension(L".recent")))
                ok = false;
        } else if (ext == L".label" && (all || !fs::exists(fs::path(p).replace_extension(L".recent")))) {
            if (!Erase(p))
                ok = false;
        }
    }
    return ok;
}
} // namespace studio::recent::cleanup
