#pragma once
#include "project.h"
#include "nskry_ui_preferences.h"
#include <commdlg.h>
#include <shellapi.h>
#include <shlwapi.h>

namespace studio {
using nskry::plugin_ui::Text;
inline bool ProjectFile(const wchar_t *path) {
    return _wcsicmp(PathFindExtensionW(path), L".nscryproj") == 0;
}
inline std::wstring ProjectDialog(HWND owner, bool save, const std::wstring &current = {}) {
    wchar_t path[32768]{};
    if (save && current.size() < std::size(path))
        wcscpy_s(path, current.c_str());
    OPENFILENAMEW of{sizeof(of)};
    of.hwndOwner = owner;
    of.lpstrFile = path;
    of.nMaxFile = DWORD(std::size(path));
    of.lpstrDefExt = L"nscryproj";
    of.lpstrFilter = L"Nscry Project (*.nscryproj)\0*.nscryproj\0";
    of.lpstrTitle = save ? Text(L"Save project — includes originals before redaction",
                                L"保存工程（包含遮盖和裁剪前的原图，请勿直接分享）")
                         : Text(L"Open project in a new window", L"在新窗口打开工程");
    of.Flags = OFN_EXPLORER | OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST | OFN_DONTADDTORECENT |
               (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    if (!(save ? GetSaveFileNameW(&of) : GetOpenFileNameW(&of)))
        return {};
    if (!ProjectFile(path)) {
        MessageBoxW(owner, Text(L"Use the .nscryproj extension.", L"工程文件请使用 .nscryproj 扩展名。"), L"Nscry",
                    MB_ICONWARNING);
        return {};
    }
    return path;
}
inline bool LaunchProject(const std::wstring &path) {
    wchar_t exe[32768]{};
    auto n = GetModuleFileNameW(nullptr, exe, DWORD(std::size(exe)));
    if (!n || n >= std::size(exe) || path.find(L'"') != std::wstring::npos)
        return false;
    auto prefs = nskry::plugin_ui::preferences;
    auto cmd = std::wstring(L"\"") + exe + L"\" \"" + path + L"\" " + std::to_wstring(prefs.language) + L" " +
               std::to_wstring(prefs.theme);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
        return false;
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
inline const wchar_t *ProjectError(ProjectResult result) {
    switch (result) {
    case ProjectResult::Unsupported:
        return Text(L"Unsupported project version or object.", L"不支持此工程版本或标注类型。");
    case ProjectResult::Limit:
        return Text(L"Project exceeds memory or size limits.", L"工程超出容量上限或可用内存不足。");
    case ProjectResult::Canceled:
        return Text(L"Project save canceled.", L"已取消保存工程。");
    case ProjectResult::Io:
        return Text(L"Project I/O failed. Check the path, permissions and disk space.",
                    L"无法读写工程，请检查路径、权限和磁盘空间。");
    default:
        return Text(L"Invalid or incomplete project.", L"工程数据无效或不完整。");
    }
}
} // namespace studio
