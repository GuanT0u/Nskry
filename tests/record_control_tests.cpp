#include "nskry_actions.h"
#include "nskry_commands.h"
#include "nskry_plugin.h"
#include "nskry_ui_preferences.h"
#include "record_session.h"
#include "test_artifacts.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <iostream>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <winrt/base.h>
using namespace nskry::record;
extern "C" int32_t NSKRY_CALL nskry_plugin_command_v1(const NskryCommandV1 *, NskryCommandResultV1 *);
// Internal seam exists only in this test's statically linked UI source.
HWND RecordControlTestStart(NskryCaptureServiceV1, RECT, const std::wstring &);
bool RecordControlTestAlive();
Snapshot RecordControlTestStatus();
void RecordControlTestHoldPrompt(bool);
void RecordControlTestUpdate();
void RecordControlTestEnableResult(const std::wstring &);
bool RecordControlTestPreviewReady();
bool RecordControlTestPreviewAlive();
bool RecordControlTestCleanupPending();
bool RecordControlTestExportAlive();
void RecordControlTestExportCopy(const std::wstring &, const std::wstring &);
extern "C" int32_t NSKRY_CALL nskry_plugin_connect_capture_v2(const NskryCaptureServiceV2 *);
extern "C" int32_t NSKRY_CALL nskry_plugin_capture_action_v1(const NskryCaptureActionV1 *);
extern "C" int32_t NSKRY_CALL nskry_plugin_show_settings_v1(HWND);
namespace {
std::atomic<int> captures{};
HANDLE closeEntered{}, closeAllowed{};
std::atomic<bool> delayClose{};
unsigned heartbeats{};
bool Check(bool passed, int line) {
    if (!passed)
        std::cerr << "Record control check failed at line " << line << '\n';
    return passed;
}
void CALLBACK Heartbeat(HWND, UINT, UINT_PTR, DWORD) { ++heartbeats; }
bool DecodeFirstFrame(const std::filesystem::path &path) {
    if (FAILED(MFStartup(MF_VERSION)))
        return false;
    bool decoded = false;
    try {
        winrt::com_ptr<IMFSourceReader> reader;
        winrt::check_hresult(MFCreateSourceReaderFromURL(path.c_str(), nullptr, reader.put()));
        winrt::com_ptr<IMFMediaType> type;
        winrt::check_hresult(MFCreateMediaType(type.put()));
        winrt::check_hresult(type->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video));
        winrt::check_hresult(type->SetGUID(MF_MT_SUBTYPE, MFVideoFormat_NV12));
        winrt::check_hresult(reader->SetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, nullptr, type.get()));
        for (int i = 0; i < 10; ++i) {
            DWORD flags{};
            LONGLONG stamp{};
            winrt::com_ptr<IMFSample> sample;
            winrt::check_hresult(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, nullptr,
                                                    &flags, &stamp, sample.put()));
            if (sample) {
                DWORD length{};
                winrt::check_hresult(sample->GetTotalLength(&length));
                decoded = length != 0;
                break;
            }
            if (flags & MF_SOURCE_READERF_ENDOFSTREAM)
                break;
        }
    } catch (...) {
    }
    MFShutdown();
    return decoded;
}
HRESULT __cdecl Open(RECT, uint32_t, void **value, NskryCaptureDescriptionV1 *d, wchar_t *, uint32_t) {
    *value = new int(1);
    *d = {sizeof(*d), 1, 160, 90, 640};
    ++captures;
    return S_OK;
}
HRESULT __cdecl Read(void *, uint8_t *pixels, uint32_t count) {
    memset(pixels, 100, count);
    return S_OK;
}
void __cdecl Close(void *value) {
    if (delayClose) {
        SetEvent(closeEntered);
        WaitForSingleObject(closeAllowed, 3000);
    }
    delete static_cast<int *>(value);
    --captures;
}
HRESULT __cdecl OpenV2(const NskryCaptureRequestV2 *r, void **v, NskryCaptureDescriptionV1 *d, wchar_t *e, uint32_t n) {
    return Open(r->physicalRegion, r->fps, v, d, e, n);
}
HRESULT __cdecl Bounds(void *, RECT *r) {
    *r = {0, 0, 160, 90};
    return S_OK;
}
HWND OwnControl() {
    HWND result{};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM p) -> BOOL {
            wchar_t name[128]{};
            GetClassNameW(h, name, 128);
            if (!wcscmp(name, L"NskryRecordControlV1"))
                *reinterpret_cast<HWND *>(p) = h;
            return TRUE;
        },
        LPARAM(&result));
    return result;
}
bool Pump(const std::function<bool()> &done) {
    const auto end = GetTickCount64() + 8000;
    while (!done() && GetTickCount64() < end) {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
        MSG m{};
        while (PeekMessageW(&m, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageW(&m);
        }
    }
    return done();
}
} // namespace
int wmain(int argc, wchar_t **argv) {
    if (argc != 2)
        return 2;
    std::cout << std::unitbuf;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    // These assertions compare English control labels. Select that language
    // explicitly, just as the host does, even on a Chinese Windows profile.
    const NskryUiPreferencesV1 ui{sizeof(ui), MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), NSKRY_UI_THEME_LIGHT};
    nskry::plugin_ui::SetPreferences(&ui);
    const nskry::test::Artifacts artifacts(argv[1], L"record-control");
    const auto &root = artifacts.Path();
    NskryCaptureServiceV1 capture{sizeof(capture), 1, Open, Read, Close};
    HWND hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, (root / L"save.mp4").wstring());
    bool ok = Check(hwnd && Pump([] { return RecordControlTestStatus().state == State::Recording; }), __LINE__);
    DWORD affinity{};
    ok &= Check(GetWindowDisplayAffinity(hwnd, &affinity) && affinity == WDA_EXCLUDEFROMCAPTURE, __LINE__);
    wchar_t commandError[256]{};
    NskryCommandV1 pauseCommand{sizeof(pauseCommand), 1, L"pause_resume"};
    NskryCommandResultV1 pauseResult{sizeof(pauseResult), 1, commandError, 256};
    ok &= Check(nskry_plugin_command_v1(&pauseCommand, &pauseResult) == NSKRY_COMMAND_OK, __LINE__);
    ok &= Check(Pump([] { return !captures; }) && RecordControlTestStatus().state == State::Paused, __LINE__);
    ok &= Check(nskry_plugin_command_v1(&pauseCommand, &pauseResult) == NSKRY_COMMAND_OK, __LINE__);
    ok &= Check(Pump([] { return captures == 1; }), __LINE__);
    const auto until = GetTickCount64() + 200;
    Pump([&] { return GetTickCount64() >= until; });
    // A global Stop may complete while inline close confirmation remains open.
    RecordControlTestHoldPrompt(true);
    NskryCommandV1 stopCommand{sizeof(stopCommand), 1, L"stop"};
    ok &= Check(nskry_plugin_command_v1(&stopCommand, &pauseResult) == NSKRY_COMMAND_OK, __LINE__);
    ok &= Check(Pump([] { return RecordControlTestStatus().state == State::Done; }), __LINE__);
    RecordControlTestUpdate();
    ok &= Check(RecordControlTestAlive() && !captures && IsWindow(hwnd), __LINE__);
    SendMessageW(hwnd, WM_CLOSE, 0, 0); // recursive close during confirmation must be ignored
    ok &= Check(RecordControlTestAlive() && IsWindow(hwnd), __LINE__);
    RecordControlTestHoldPrompt(false);
    RecordControlTestUpdate();
    ok &= Check(!RecordControlTestAlive() && std::filesystem::exists(root / L"save.mp4"), __LINE__);
    SendMessageW(hwnd, WM_CLOSE, 0, 0);
    ok &= Check(!IsWindow(hwnd), __LINE__);
    for (const auto save : {true, false}) {
        const auto path = root / (save ? L"inline-save.mp4" : L"inline-discard.mp4");
        hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, path.wstring());
        ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().frames >= 2; }), __LINE__);
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
        wchar_t label[64]{};
        GetWindowTextW(GetDlgItem(hwnd, 1), label, 64);
        ok &= Check(!wcscmp(label, L"Save / close") && RecordControlTestAlive(), __LINE__);
        SendMessageW(hwnd, WM_COMMAND, 3, 0); // Back preserves the live recording.
        GetWindowTextW(GetDlgItem(hwnd, 2), label, 64);
        ok &= Check(!wcscmp(label, L"Stop / save"), __LINE__);
        ok &= Check(RecordControlTestStatus().state == State::Recording, __LINE__);
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
        SendMessageW(hwnd, WM_COMMAND, save ? 1 : 2, 0);
        ok &= Check(Pump([&] { return !IsWindow(hwnd); }) && !RecordControlTestAlive() && !captures &&
             std::filesystem::exists(path) == save, __LINE__);
    }
    hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, (root / L"discard.mp4").wstring());
    ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().state == State::Recording; }), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 3, 0);
    ok &= Check(Pump([&] { return !IsWindow(hwnd); }) && !RecordControlTestAlive() && !captures &&
         !std::filesystem::exists(root / L"discard.mp4"), __LINE__);
    for (const auto message : {WM_DISPLAYCHANGE, WM_POWERBROADCAST}) {
        const auto path = root / (message == WM_DISPLAYCHANGE ? L"display-change.mp4" : L"suspend.mp4");
        hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, path.wstring());
        ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().frames >= 2; }), __LINE__);
        SendMessageW(hwnd, message, message == WM_POWERBROADCAST ? PBT_APMSUSPEND : 0, 0);
        ok &= Check(Pump([] { return !RecordControlTestAlive(); }) && !captures && std::filesystem::exists(path), __LINE__);
        SendMessageW(hwnd, WM_CLOSE, 0, 0);
    }
    const auto postPath = root / L"post-result.mp4";
    hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, postPath.wstring());
    RecordControlTestEnableResult(postPath.wstring());
    ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().frames >= 2; }), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 2, 0);
    ok &= Check(Pump([] { return !RecordControlTestAlive(); }) && std::filesystem::exists(postPath), __LINE__);
    wchar_t resultLabel[64]{};
    GetWindowTextW(GetDlgItem(hwnd, 1), resultLabel, 64);
    ok &= Check(!wcscmp(resultLabel, L"Save...") && IsWindowVisible(GetDlgItem(hwnd, 4)), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 4, 0);
    ok &= Check(IsWindowVisible(GetDlgItem(hwnd, 12)) && IsWindowVisible(GetDlgItem(hwnd, 13)), __LINE__);
    HWND range = GetDlgItem(hwnd, 14);
    RECT track{};
    GetClientRect(range, &track);
    SendMessageW(range, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16, 16));
    SendMessageW(range, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(track.right / 4, 16));
    SendMessageW(range, WM_LBUTTONUP, 0, MAKELPARAM(track.right / 4, 16));
    // Start/release another gesture before the previous decoder has drained.
    SendMessageW(range, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(track.right / 4, 16));
    SendMessageW(range, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(track.right / 3, 16));
    SendMessageW(range, WM_LBUTTONUP, 0, MAKELPARAM(track.right / 3, 16));
    const bool previewOk = Pump([] { return RecordControlTestPreviewReady() && !RecordControlTestPreviewAlive(); });
    std::cout << "Timeline preview and idle cleanup=" << previewOk << '\n';
    ok &= Check(previewOk, __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 6, 0);
    ok &= Check(!IsWindowVisible(GetDlgItem(hwnd, 12)) && !IsWindowVisible(GetDlgItem(hwnd, 13)), __LINE__);
    ok &= Check(Pump([] { return !RecordControlTestPreviewAlive(); }) && !RecordControlTestPreviewReady(), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 3, 0); // Explicit discard, no native modal dialog.
    ok &= Check(!IsWindow(hwnd) && !std::filesystem::exists(postPath), __LINE__);
    NskryCaptureServiceV2 capture2{sizeof(capture2), 2, OpenV2, Read, Bounds, Close};
    ok &= Check(nskry_plugin_connect_capture_v2(&capture2) != 0, __LINE__);
    MONITORINFO mi{sizeof(mi)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &mi);
    NskryHostContext context{sizeof(context), 2};
    context.capturedRegion = {mi.rcMonitor.left, mi.rcMonitor.top, mi.rcMonitor.left + 160, mi.rcMonitor.top + 90};
    nskry_plugin_execute(&context);
    hwnd = OwnControl();
    ok &= Check(hwnd && SendMessageW(GetDlgItem(hwnd, 7), CB_GETCOUNT, 0, 0) == 2 &&
         SendMessageW(GetDlgItem(hwnd, 8), CB_GETCOUNT, 0, 0) == 3 && !captures, __LINE__);
    RECT bar{};
    GetWindowRect(hwnd, &bar);
    bool outline = false;
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND h, LPARAM value) -> BOOL {
            wchar_t name[128]{};
            GetClassNameW(h, name, 128);
            if (!wcscmp(name, L"NskryRecordAreaV1") && IsWindowVisible(h))
                *reinterpret_cast<bool *>(value) = true;
            return TRUE;
        },
        LPARAM(&outline));
    const bool setupOk = outline && (GetWindowLongPtrW(hwnd, GWL_STYLE) & WS_CAPTION) != WS_CAPTION &&
                         bar.top >= context.capturedRegion.bottom;
    std::cout << "Preflight outline and horizontal bar=" << setupOk << '\n';
    ok &= Check(setupOk, __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 3, 0);
    NskryCaptureActionV1 gif{sizeof(gif), 1, L"gif", &context};
    ok &= Check(nskry_plugin_capture_action_v1(&gif) != 0, __LINE__);
    hwnd = OwnControl();
    ok &= Check(hwnd && !IsWindowEnabled(GetDlgItem(hwnd, 7)) && !IsWindowEnabled(GetDlgItem(hwnd, 8)) && !captures, __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 3, 0);
    ok &= Check(nskry_plugin_show_settings_v1(nullptr) != 0, __LINE__);
    hwnd = OwnControl();
    ok &= Check(hwnd && IsWindowVisible(GetDlgItem(hwnd, 15)) && !IsWindowVisible(GetDlgItem(hwnd, 9)) && !captures, __LINE__);
    // Do not invoke Explorer or touch the user's recording cache in this regression.
    SendMessageW(hwnd, WM_COMMAND, 3, 0);
    // Owner destruction bypasses WM_CLOSE: no capture/worker may be orphaned.
    closeEntered = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    closeAllowed = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    const auto orphanPath = root / L"owner-destroyed.mp4";
    hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, orphanPath.wstring());
    ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().frames >= 2; }), __LINE__);
    delayClose = true;
    const auto destroyStart = GetTickCount64();
    DestroyWindow(hwnd);
    const auto destroyMs = GetTickCount64() - destroyStart;
    ok &= Check(destroyMs < 250 && RecordControlTestCleanupPending(), __LINE__);
    ok &= Check(Pump([] { return WaitForSingleObject(closeEntered, 0) == WAIT_OBJECT_0; }), __LINE__);
    const auto heartbeat = SetTimer(nullptr, 0, 10, Heartbeat);
    const auto untilCleanup = GetTickCount64() + 150;
    Pump([&] { return GetTickCount64() >= untilCleanup; });
    KillTimer(nullptr, heartbeat);
    ok &= Check(heartbeat && heartbeats >= 5 && captures == 1, __LINE__);
    ok &= Check(!RecordControlTestStart(capture, {0, 0, 160, 90}, (root / L"must-not-start.mp4").wstring()), __LINE__);
    SetEvent(closeAllowed);
    ok &= Check(Pump([] { return !RecordControlTestCleanupPending(); }) && !captures &&
         !RecordControlTestAlive() && std::filesystem::exists(orphanPath) && DecodeFirstFrame(orphanPath), __LINE__);
    delayClose = false;
    CloseHandle(closeEntered);
    CloseHandle(closeAllowed);
    std::cout << "Abrupt recording close ms=" << destroyMs << ", UI heartbeats=" << heartbeats << '\n';

    // Preview can wait for a held drag indefinitely. Destroying its UI must
    // cancel that request, release the decoder, and preserve the source file.
    hwnd = RecordControlTestStart(capture, {0, 0, 160, 90}, (root / L"owner-preview.mp4").wstring());
    RecordControlTestEnableResult((root / L"owner-preview.mp4").wstring());
    ok &= Check(hwnd && Pump([] { return RecordControlTestStatus().frames >= 2; }), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 2, 0);
    ok &= Check(Pump([] { return !RecordControlTestAlive(); }), __LINE__);
    SendMessageW(hwnd, WM_COMMAND, 4, 0);
    range = GetDlgItem(hwnd, 14);
    SendMessageW(range, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(16, 16));
    ok &= Check(RecordControlTestPreviewAlive(), __LINE__);
    DestroyWindow(hwnd);
    ok &= Check(Pump([] { return !RecordControlTestCleanupPending(); }) && !RecordControlTestPreviewAlive() &&
         !RecordControlTestPreviewReady() && std::filesystem::exists(root / L"owner-preview.mp4"), __LINE__);

    ok &= Check(nskry_plugin_show_settings_v1(nullptr) != 0, __LINE__);
    hwnd = OwnControl();
    RecordControlTestExportCopy(orphanPath.wstring(), (root / L"owner-export.mp4").wstring());
    DestroyWindow(hwnd);
    ok &= Check(Pump([] { return !RecordControlTestCleanupPending(); }) && !RecordControlTestExportAlive() &&
         std::filesystem::exists(orphanPath), __LINE__);
    ok &= Check(!FindWindowExW(HWND_MESSAGE, nullptr, L"NskryRecordCleanupV1", nullptr), __LINE__);
    ok &= Check(nskry_plugin_show_settings_v1(nullptr) != 0, __LINE__);
    SendMessageW(OwnControl(), WM_CLOSE, 0, 0);
    nskry_plugin_shutdown();
    for (const auto &file : std::filesystem::directory_iterator(root))
        ok &= Check(!file.path().filename().wstring().starts_with(L".nskry-record-"), __LINE__);
    winrt::uninit_apartment();
    ok &= Check(artifacts.Finish(ok), __LINE__);
    std::cout
        << (ok ? "Record control UI pause/resume/save/discard, capture exclusion and inline-close lifetime passed.\n"
               : "Record control UI regression failed.\n");
    return ok ? 0 : 1;
}
