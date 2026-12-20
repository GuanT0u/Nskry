#pragma once
#include "recent.h"
namespace studio::recent {
// A child editor receives only opaque IDs, never a name or a filesystem path.
inline std::wstring Request(Layout layout, const std::vector<std::wstring> &ids) {
    if (ids.size() == 1)
        return ids.front();
    std::wstring result = layout == Layout::Row ? L"row" : layout == Layout::Column ? L"column" : L"compare";
    for (auto &id : ids)
        result += L"," + id;
    return result;
}
ProjectResult OpenRequest(const std::wstring &request, Project &destination, bool &compare);
} // namespace studio::recent
