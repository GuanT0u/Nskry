#include "transfer.h"
#include "nskry_commands.h"
#include "nskry_ui_preferences.h"
#include <string>
#include <vector>

extern "C" IMAGE_DOS_HEADER __ImageBase;
namespace {
using namespace studio;
bool Launch(HBITMAP source, const wchar_t *command = nullptr) {
    std::wstring path(32768, 0);
    const auto len = GetModuleFileNameW(reinterpret_cast<HMODULE>(&__ImageBase), path.data(), DWORD(path.size()));
    if (!len || len >= path.size())
        return false;
    path.resize(len);
    path.resize(path.find_last_of(L'\\') + 1);
    path += L"Nscry.Editor.exe";
    if (command) {
        auto prefs = nskry::plugin_ui::preferences;
        auto cmd = L"\"" + path + L"\" " + command + L" " + std::to_wstring(prefs.language) + L" " +
                   std::to_wstring(prefs.theme);
        STARTUPINFOW si{sizeof(si)};
        PROCESS_INFORMATION pi{};
        if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi))
            return false;
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        return true;
    }
    BITMAP bm{};
    if (!GetObjectW(source, sizeof(bm), &bm) || !SafeSize(bm.bmWidth, bm.bmHeight))
        return false;
    SECURITY_ATTRIBUTES sa{sizeof(sa), nullptr, TRUE};
    Handle map{
        CreateFileMappingW(INVALID_HANDLE_VALUE, &sa, PAGE_READWRITE, 0, bm.bmWidth * bm.bmHeight * 4, nullptr)};
    if (!map.value)
        return false;
    View pixels{MapViewOfFile(map.value, FILE_MAP_WRITE, 0, 0, 0)};
    if (!pixels.data)
        return false;
    auto info = Format(bm.bmWidth, bm.bmHeight);
    auto dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return false;
    const int rows = GetDIBits(dc, source, 0, bm.bmHeight, pixels.data, &info, DIB_RGB_COLORS);
    DeleteDC(dc);
    if (rows != bm.bmHeight)
        return false;

    // Share just the anonymous screenshot mapping, never other inheritable host handles.
    SIZE_T bytes{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &bytes);
    std::vector<BYTE> buffer(bytes);
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.lpAttributeList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(buffer.data());
    if (!InitializeProcThreadAttributeList(si.lpAttributeList, 1, 0, &bytes))
        return false;
    struct Cleanup {
        LPPROC_THREAD_ATTRIBUTE_LIST list;
        ~Cleanup() { DeleteProcThreadAttributeList(list); }
    } cleanup{si.lpAttributeList};
    if (!UpdateProcThreadAttribute(si.lpAttributeList, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &map.value,
                                   sizeof(HANDLE), nullptr, nullptr))
        return false;
    const auto prefs = nskry::plugin_ui::preferences;
    auto cmd = L"\"" + path + L"\" " + std::to_wstring(uintptr_t(map.value)) + L" " + std::to_wstring(bm.bmWidth) +
               L" " + std::to_wstring(bm.bmHeight) + L" " + std::to_wstring(prefs.language) + L" " +
               std::to_wstring(prefs.theme);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(path.c_str(), cmd.data(), nullptr, nullptr, TRUE, EXTENDED_STARTUPINFO_PRESENT, nullptr,
                        nullptr, &si.StartupInfo, &process))
        return false;
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return true;
}
} // namespace

extern "C" NSKRY_API const NskryPluginInfo *NSKRY_CALL nskry_plugin_info() {
    static const NskryPluginInfo info{sizeof(info),
                                      NSKRY_PLUGIN_API_VERSION,
                                      L"Extended Editor",
                                      L"nskry-editor",
                                      L"0.4.5",
                                      L"Nscry Team",
                                      L"Arrange and compare screenshots",
                                      nullptr,
                                      NSKRY_CAP_TOOLBAR_ACTION | NSKRY_CAP_NO_HOST_D3D,
                                      {}};
    return &info;
}
extern "C" NSKRY_API int32_t NSKRY_CALL nskry_plugin_init(const NskryHostContext *ctx) {
    return ctx && ctx->apiVersion == NSKRY_PLUGIN_API_VERSION &&
           ctx->structSize >= NSKRY_HOST_CONTEXT_API2_BASE_SIZE;
}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_shutdown() {
    try {
        wchar_t root[32768]{};
        auto n = GetEnvironmentVariableW(L"LOCALAPPDATA", root, 32768);
        if (n && n < 32768 &&
            GetFileAttributesW((std::wstring(root) + L"\\Nskry\\editor-history\\clear-on-exit").c_str()) !=
                INVALID_FILE_ATTRIBUTES)
            Launch(nullptr, L"--cleanup");
    } catch (...) {
    }
}
extern "C" NSKRY_API int32_t NSKRY_CALL nskry_plugin_command_v1(const NskryCommandV1 *req,
                                                                NskryCommandResultV1 *) {
    if (!req || req->structSize < sizeof(*req) || req->version != 1 || !req->id)
        return NSKRY_COMMAND_FAILED;
    try {
        const auto arg = !wcscmp(req->id, L"recent")    ? L"--recent"
                         : !wcscmp(req->id, L"restore") ? L"--restore"
                                                        : nullptr;
        if (!arg)
            return NSKRY_COMMAND_UNSUPPORTED;
        return Launch(nullptr, arg) ? NSKRY_COMMAND_OK : NSKRY_COMMAND_FAILED;
    } catch (...) {
        return NSKRY_COMMAND_FAILED;
    }
}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_set_ui_preferences_v1(const NskryUiPreferencesV1 *ui) {
    nskry::plugin_ui::SetPreferences(ui);
}
extern "C" NSKRY_API void NSKRY_CALL nskry_plugin_execute(const NskryHostContext *ctx) {
    if (!nskry_plugin_init(ctx))
        return;
    try {
        if (Launch(ctx->capturedBitmap))
            return;
    } catch (...) {
    }
    if (ctx->showNotification)
        ctx->showNotification(
            nskry::plugin_ui::Text(L"Could not start the editor. Check installation or image size.",
                                   L"无法启动扩展编辑器，请检查插件安装或图片尺寸。"),
            4000);
}
