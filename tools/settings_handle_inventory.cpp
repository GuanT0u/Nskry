// Read-only process handle or virtual-address-space snapshot.
#include <windows.h>
#include <processsnapshot.h>
#include <cstdio>
#include <cwchar>
#include <string_view>

namespace {
struct Process {
    HANDLE handle;
    ~Process() { CloseHandle(handle); }
};
struct Snapshot {
    HPSS handle{};
    ~Snapshot() { if (handle) PssFreeSnapshot(GetCurrentProcess(), handle); }
};
struct Marker {
    HPSSWALK handle{};
    ~Marker() { if (handle) PssWalkMarkerFree(handle); }
};

bool Check(DWORD result, const wchar_t* operation) {
    if (result == ERROR_SUCCESS) return true;
    std::fwprintf(stderr, L"%ls failed: %lu\n", operation, result);
    return false;
}

void Cell(const wchar_t* value, USHORT bytes) {
    std::putwchar(L'"');
    if (value) {
        for (wchar_t character : std::wstring_view(value, bytes / sizeof(*value))) {
            if (character == L'\0') break;
            if (character == L'"') std::putwchar(L'"');
            std::putwchar(character);
        }
    }
    std::putwchar(L'"');
}
}

int wmain(int argc, wchar_t** argv) {
    const bool regions = argc == 3 && std::wstring_view(argv[2]) == L"--regions";
    wchar_t* end{};
    const DWORD pid = argc == 2 || regions ? std::wcstoul(argv[1], &end, 10) : 0;
    if (!pid || !end || *end) return 2;
    const Process process{OpenProcess(PROCESS_QUERY_INFORMATION | PROCESS_VM_READ | PROCESS_DUP_HANDLE, FALSE, pid)};
    if (!process.handle) {
        Check(GetLastError(), L"OpenProcess");
        return 1;
    }
    Snapshot snapshot;
    if (regions) {
        if (!Check(PssCaptureSnapshot(process.handle, PSS_CAPTURE_VA_SPACE, 0, &snapshot.handle),
                   L"PssCaptureSnapshot VA space")) return 1;
        Marker marker;
        if (!Check(PssWalkMarkerCreate(nullptr, &marker.handle), L"PssWalkMarkerCreate")) return 1;
        std::wprintf(L"Base,AllocationBase,Bytes,State,Type,Protect\n");
        PSS_VA_SPACE_ENTRY entry{};
        for (;;) {
            const DWORD result = PssWalkSnapshot(snapshot.handle, PSS_WALK_VA_SPACE, marker.handle, &entry, sizeof(entry));
            if (result == ERROR_NO_MORE_ITEMS) return 0;
            if (!Check(result, L"PssWalkSnapshot VA space")) return 1;
            std::wprintf(L"%p,%p,%llu,%lu,%lu,%lu\n", entry.BaseAddress, entry.AllocationBase,
                         static_cast<unsigned long long>(entry.RegionSize), entry.State, entry.Type, entry.Protect);
        }
    }
    const auto flags = PSS_CAPTURE_HANDLES | PSS_CAPTURE_HANDLE_NAME_INFORMATION | PSS_CAPTURE_HANDLE_BASIC_INFORMATION;
    if (!Check(PssCaptureSnapshot(process.handle, flags, 0, &snapshot.handle), L"PssCaptureSnapshot")) return 1;
    Marker marker;
    if (!Check(PssWalkMarkerCreate(nullptr, &marker.handle), L"PssWalkMarkerCreate")) return 1;
    std::wprintf(L"Handle,Type,Name,GrantedAccess\n");
    PSS_HANDLE_ENTRY entry{};
    for (;;) {
        const auto result = PssWalkSnapshot(snapshot.handle, PSS_WALK_HANDLES, marker.handle, &entry, sizeof(entry));
        if (result == ERROR_NO_MORE_ITEMS) break;
        if (!Check(result, L"PssWalkSnapshot")) return 1;
        std::wprintf(L"%p,", entry.Handle);
        Cell(entry.TypeName, entry.TypeNameLength);
        std::putwchar(L',');
        Cell(entry.ObjectName, entry.ObjectNameLength);
        std::wprintf(L",%08lX\n", entry.GrantedAccess);
    }
}
