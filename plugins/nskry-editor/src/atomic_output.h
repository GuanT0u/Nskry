#pragma once
#include <windows.h>
#include <string>

namespace studio {
// Writers must create the sibling exclusively, then set created. An unsuccessful
// writer can never delete another process's temporary file or truncate the target.
class AtomicOutput {
    const std::wstring target;

  public:
    const std::wstring path;
    LONG created{};
    explicit AtomicOutput(const std::wstring &name)
        : target(name), path(name + L"." + std::to_wstring(GetCurrentProcessId()) + L"." +
                             std::to_wstring(GetTickCount64()) + L".tmp") {}
    AtomicOutput(const AtomicOutput &) = delete;
    AtomicOutput &operator=(const AtomicOutput &) = delete;
    ~AtomicOutput() {
        if (created)
            DeleteFileW(path.c_str());
    }
    bool Publish() {
        if (!created ||
            !MoveFileExW(path.c_str(), target.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH))
            return false;
        created = 0;
        return true;
    }
};
} // namespace studio
