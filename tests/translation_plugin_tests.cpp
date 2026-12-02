#include "test_ocr_provider.h"
#include "nskry_actions.h"
#include "nskry_ui_preferences.h"
#include "nskry_plugin.h"
#include "nskry_text_translation.h"
#include "nskry_image_recognition.h"
#include <chrono>
#include <functional>
#include <gdiplus.h>
#include <iostream>
#include <thread>
#include <winrt/base.h>
bool Pump(const std::function<bool()> &done, DWORD timeout = 15000) {
    const auto end = GetTickCount64() + timeout;
    while (!done() && GetTickCount64() < end) {
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 10, QS_ALLINPUT);
    }
    return done();
}
HWND OwnWindow() {
    HWND result{};
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND hwnd, LPARAM output) -> BOOL {
            wchar_t name[80]{};
            GetClassNameW(hwnd, name, 80);
            if (!wcscmp(name, L"NskryTranslateV1"))
                *reinterpret_cast<HWND *>(output) = hwnd;
            return TRUE;
        },
        LPARAM(&result));
    return result;
}
unsigned uploadDialogs{};
ULONGLONG recognitionDeadline{};
bool recognitionReleased{}, recognitionEarlyRelease{}, recognitionCanceled{};
unsigned cleanupHeartbeats{};
void CALLBACK CleanupHeartbeat(HWND, UINT, UINT_PTR, DWORD) { ++cleanupHeartbeats; }
int32_t NSKRY_CALL TestImageAvailable(const wchar_t*) { return 1; }
int32_t NSKRY_CALL TestImageBegin(const wchar_t*, HBITMAP, uint64_t* ticket) {
    recognitionDeadline = GetTickCount64() + 700;
    recognitionReleased = recognitionEarlyRelease = recognitionCanceled = false;
    *ticket = 1;
    return NSKRY_IMAGE_PENDING;
}
int32_t NSKRY_CALL TestImagePoll(uint64_t, NskryImageTextV1*) {
    return GetTickCount64() < recognitionDeadline ? NSKRY_IMAGE_PENDING : NSKRY_IMAGE_CANCELED;
}
void NSKRY_CALL TestImageCancel(uint64_t) { recognitionCanceled = true; }
void NSKRY_CALL TestImageRelease(uint64_t) {
    const auto now = GetTickCount64();
    recognitionEarlyRelease = now < recognitionDeadline;
    if (recognitionEarlyRelease)
        Sleep(DWORD(recognitionDeadline - now));
    recognitionReleased = true;
}
bool allowPublicUpload{};
NskryTranslateTextV1 reentrantProvider{};
int32_t reentrantStatus{};
void CALLBACK RejectUpload(HWND, UINT, UINT_PTR, DWORD) {
    EnumThreadWindows(
        GetCurrentThreadId(),
        [](HWND hwnd, LPARAM) -> BOOL {
            wchar_t title[100]{};
            GetWindowTextW(hwnd, title, 100);
            if (!wcscmp(title, L"Confirm online text upload") || !wcscmp(title, L"确认在线上传")) {
                ++uploadDialogs;
                if (reentrantProvider) {
                    const wchar_t value[] = L"Public synthetic text";
                    NskryTextTranslationV1 request{sizeof(request), 1, nullptr, value,
                                                   uint32_t(wcslen(value))};
                    reentrantStatus = reentrantProvider(&request, nullptr);
                }
                SendMessageW(hwnd, WM_COMMAND, allowPublicUpload ? IDYES : IDNO, 0);
            }
            return TRUE;
        },
        0);
}
HBITMAP SyntheticScreenshot() {
    HDC screen = GetDC(nullptr), dc = CreateCompatibleDC(screen);
    HBITMAP bitmap = CreateCompatibleBitmap(screen, 480, 120);
    auto old = SelectObject(dc, bitmap);
    RECT area{0, 0, 480, 120};
    FillRect(dc, &area, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
    RECT secondRow{0, 58, 480, 120};
    SetDCBrushColor(dc, RGB(235, 242, 252));
    FillRect(dc, &secondRow, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    SetTextColor(dc, RGB(0, 0, 0));
    SetBkMode(dc, TRANSPARENT);
    HFONT font =
        CreateFontW(32, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                    CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY, DEFAULT_PITCH, L"Segoe UI");
    auto oldFont = SelectObject(dc, font);
    TextOutW(dc, 10, 15, L"Hello world", 11);
    TextOutW(dc, 10, 69, L"Good morning", 12);
    SelectObject(dc, oldFont);
    DeleteObject(font);
    SelectObject(dc, old);
    DeleteDC(dc);
    ReleaseDC(nullptr, screen);
    return bitmap;
}
bool copiedImage{};
int32_t CopyTranslatedImage(HBITMAP translated) {
    HBITMAP original = SyntheticScreenshot();
    HDC first = CreateCompatibleDC(nullptr), second = CreateCompatibleDC(nullptr);
    const auto oldOriginal = SelectObject(first, original), oldTranslated = SelectObject(second, translated);
    BITMAP size{};
    bool exactSize = GetObjectW(translated, sizeof(size), &size) && size.bmWidth == 480 && size.bmHeight == 120;
    const auto different = [&](int top, int bottom) {
        for (int y = top; y < bottom; y += 2)
            for (int x = 8; x < 208; x += 2)
                if (GetPixel(first, x, y) != GetPixel(second, x, y)) return true;
        return false;
    };
    copiedImage = exactSize && different(15, 48) && different(69, 103) &&
        GetPixel(second, 479, 12) == RGB(255, 255, 255) && GetPixel(second, 479, 118) == RGB(235, 242, 252);
    SelectObject(first, oldOriginal);
    SelectObject(second, oldTranslated);
    DeleteObject(original);
    DeleteDC(first);
    DeleteDC(second);
    return copiedImage;
}
int wmain(int argc, wchar_t **argv) {
    if (argc != 2 && argc != 3 && argc != 4)
        return 2;
    const bool liveFree = argc == 4 && !wcscmp(argv[3], L"--live-free");
    const bool onlineCandidate = argc >= 3 && !wcscmp(argv[2], L"--online-candidate");
    struct Registry {
        HKEY key{};
        std::wstring path;
        bool active{};
        ~Registry() {
            if (active)
                RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
            if (key)
                RegCloseKey(key);
            if (active)
                RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
        }
    } registry;
    registry.path = L"Software\\NskryTests\\TranslationUi-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                    std::to_wstring(GetTickCount64());
    DWORD created{};
    if (RegCreateKeyExW(HKEY_CURRENT_USER, registry.path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr,
                        &registry.key, &created) ||
        created != REG_CREATED_NEW_KEY || RegOverridePredefKey(HKEY_CURRENT_USER, registry.key))
        return 8;
    registry.active = true;
    winrt::init_apartment(winrt::apartment_type::single_threaded);
    HMODULE dll =
        LoadLibraryExW(argv[1], nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (!dll || !ConnectTestOcr(dll))
        return 3;
    const auto settings =
        reinterpret_cast<NskryShowSettingsV1>(GetProcAddress(dll, "nskry_plugin_show_settings_v1"));
    const auto shutdown =
        reinterpret_cast<decltype(&nskry_plugin_shutdown)>(GetProcAddress(dll, "nskry_plugin_shutdown"));
    const auto execute =
        reinterpret_cast<decltype(&nskry_plugin_execute)>(GetProcAddress(dll, "nskry_plugin_execute"));
    const auto init =
        reinterpret_cast<decltype(&nskry_plugin_init)>(GetProcAddress(dll, "nskry_plugin_init"));
    const auto translateText =
        reinterpret_cast<NskryTranslateTextV1>(GetProcAddress(dll, "nskry_plugin_translate_text_v1"));
    if (!settings || !shutdown || !execute || !init || !translateText || !init(nullptr))
        return 4;
    const auto setUi = reinterpret_cast<NskrySetUiPreferencesV1>(GetProcAddress(dll, kNskrySetUiPreferencesV1));
    const NskryUiPreferencesV1 preferences{sizeof(NskryUiPreferencesV1),
        MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), NSKRY_UI_THEME_LIGHT};
    if (setUi) setUi(&preferences);
    bool ok = setUi && settings && shutdown && settings(nullptr);
    const bool timedOffline = argc == 3 && !onlineCandidate;
    auto phaseStarted = GetTickCount64();
    auto checkpoint = [&](const char *name) {
        const auto now = GetTickCount64();
        if (timedOffline)
            std::cerr << name << ": " << now - phaseStarted << " ms\n";
        phaseStarted = now;
        if (!ok)
            std::cerr << "Failed checkpoint: " << name << '\n';
    };
    HWND window = OwnWindow();
    ok = window && ok;
    if (onlineCandidate) {
        constexpr wchar_t key[] = L"Software\\Nskry\\Plugins\\nskry-translate";
        const auto selection = [&] { return SendDlgItemMessageW(window, 20, CB_GETCURSEL, 0, 0); };
        const auto checkChoice = [&] {
            wchar_t hint[200]{};
            GetDlgItemTextW(window, 14, hint, 200);
            return window && selection() == 0 && !IsWindowVisible(GetDlgItem(window, 12)) &&
                   !IsWindowEnabled(GetDlgItem(window, 21)) && wcsstr(hint, L"Choose an online engine");
        };
        ok = checkChoice() && ok;
        SendMessageW(window, WM_CLOSE, 0, 0);
        const DWORD offline = 0;
        ok = RegSetKeyValueW(HKEY_CURRENT_USER, key, L"PreferredProviderV1", REG_DWORD, &offline,
                             sizeof(offline)) == ERROR_SUCCESS && settings(nullptr) && ok;
        window = OwnWindow();
        ok = checkChoice() && ok;
        checkpoint("online package first use and saved offline preference");
        const auto translate = [&](const wchar_t *source) {
            NskryTextTranslationV1 request{sizeof(request), 1, nullptr, source, uint32_t(wcslen(source))};
            return translateText(&request, nullptr);
        };
        ok = translate(L"Hello world.") == NSKRY_TRANSLATION_ACCEPTED && uploadDialogs == 0 &&
             GetWindowTextLengthW(GetDlgItem(window, 10)) == 12 &&
             !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        NskryHostContext context{sizeof(context), NSKRY_PLUGIN_API_VERSION};
        context.capturedBitmap = SyntheticScreenshot();
        execute(&context);
        DeleteObject(context.capturedBitmap);
        ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) && ok;
        wchar_t recognized[128]{};
        GetDlgItemTextW(window, 10, recognized, 128);
        ok = wcsstr(recognized, L"world") && uploadDialogs == 0 &&
             !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        checkpoint("local screenshot OCR before engine choice");
        SendDlgItemMessageW(window, 20, CB_SETCURSEL, 3, 0);
        SendMessageW(window, WM_COMMAND, MAKEWPARAM(20, CBN_SELCHANGE), LPARAM(GetDlgItem(window, 20)));
        ok = uploadDialogs == 0 && ok;
        allowPublicUpload = false;
        const auto timer = SetTimer(nullptr, 0, 20, RejectUpload);
        if (!timer)
            return 7;
        ok = translate(L"Hello world.") == NSKRY_TRANSLATION_CANCELED && uploadDialogs == 1 &&
             !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        checkpoint("online package requires upload consent");
        if (liveFree) {
            allowPublicUpload = true;
            for (const auto toChinese : {true, false}) {
                const auto *source = toChinese ? L"Hello world." : L"你好，世界。";
                const bool finished = translate(source) == NSKRY_TRANSLATION_ACCEPTED &&
                    Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }, 65000);
                wchar_t result[256]{};
                const int units = GetDlgItemTextW(window, 11, result, 256);
                CharLowerBuffW(result, DWORD(units));
                std::cout << "MyMemory " << (toChinese ? "en-zh" : "zh-en") << " result units=" << units << '\n';
                ok = finished && wcsstr(result, toChinese ? L"世界" : L"world") && ok;
            }
            ok = uploadDialogs == 3 && ok;
            checkpoint("MyMemory bidirectional live translation");
        }
        KillTimer(nullptr, timer);
        SendMessageW(window, WM_CLOSE, 0, 0);
        ok = settings(nullptr) && ok;
        window = OwnWindow();
        ok = window && selection() == 3 && ok;
        checkpoint("explicit online choice persists after reopen");
        shutdown();
        FreeLibrary(dll);
        std::cout << "Online package first use, upgrade preference, consent and persistence=" << ok << '\n';
        return ok ? 0 : 1;
    }
    if (window) {
        ok = SendDlgItemMessageW(window, 20, CB_GETCURSEL, 0, 0) == 0 && ok;
        // Explicit online choice still requires per-request upload authorization.
        // This test rejects the owned dialog; no external text is uploaded.
        SendDlgItemMessageW(window, 20, CB_SETCURSEL, 3, 0);
        const wchar_t source[] = L"Public synthetic hello";
        NskryTextTranslationV1 online{sizeof(online), 1, nullptr, source, uint32_t(wcslen(source))};
        reentrantProvider = translateText;
        const auto timer = SetTimer(nullptr, 0, 20, RejectUpload);
        if (!timer)
            return 7;
        ok = translateText(&online, nullptr) == NSKRY_TRANSLATION_CANCELED && ok;
        KillTimer(nullptr, timer);
        reentrantProvider = nullptr;
        ok = uploadDialogs == 1 && reentrantStatus == NSKRY_TRANSLATION_BUSY &&
             IsWindowEnabled(GetDlgItem(window, 1)) && !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        SendDlgItemMessageW(window, 20, CB_SETCURSEL, 0, 0);
        checkpoint("upload confirmation canceled without task");
        // Missing engine/model must fail without an online fallback or stuck task.
        SetWindowTextW(GetDlgItem(window, 12), L"Z:\\nskry-test-missing-model");
        // Empty/too-long input must not start a task or silently truncate.
        SetWindowTextW(GetDlgItem(window, 10), L"");
        SendMessageW(window, WM_COMMAND, 1, 0);
        ok = IsWindowEnabled(GetDlgItem(window, 1)) && ok;
        const std::wstring excessive(16001, L'a');
        SetWindowTextW(GetDlgItem(window, 10), excessive.c_str());
        SendMessageW(window, WM_COMMAND, 1, 0);
        ok = IsWindowEnabled(GetDlgItem(window, 1)) && ok;
        SetWindowTextW(GetDlgItem(window, 10), L"Hello");
        SendMessageW(window, WM_COMMAND, 1, 0);
        ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) &&
             !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        checkpoint("missing engine/model");
        if (argc >= 3) {
            SetWindowTextW(GetDlgItem(window, 12), argv[2]);
            SetWindowTextW(GetDlgItem(window, 10), L"Save the screenshot to the clipboard.");
            SendMessageW(window, WM_COMMAND, 1, 0);
            ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) && ok;
            wchar_t translated[2048]{};
            GetWindowTextW(GetDlgItem(window, 11), translated, 2048);
            ok = translated[0] && ok;
            checkpoint("real offline short text");
            std::wstring paragraph;
            for (int i = 0; i < 35; ++i)
                paragraph += L"Save the screenshot to the clipboard. Keep the application open. ";
            SetWindowTextW(GetDlgItem(window, 10), paragraph.c_str());
            SendMessageW(window, WM_COMMAND, 1, 0);
            ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }, 25000) &&
                 GetWindowTextLengthW(GetDlgItem(window, 11)) > 0 && ok;
            wchar_t status[512]{};
            GetWindowTextW(GetDlgItem(window, 14), status, 512);
            ok = wcsstr(status, L"bounded parts") && ok;
            checkpoint("real long paragraph");
        }
        // Independent screenshot OCR path: only this test's synthetic bitmap.
        HBITMAP bitmap = SyntheticScreenshot();
        NskryHostContext context{sizeof(context), NSKRY_PLUGIN_API_VERSION};
        context.capturedBitmap = bitmap;
        context.copyBitmapToClipboard = CopyTranslatedImage;
        if (execute)
            execute(&context);
        SendMessageW(window, WM_COMMAND, 2, 0); // Cancel recognition: no automatic translation may follow.
        ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) &&
             !GetWindowTextLengthW(GetDlgItem(window, 11)) && ok;
        if (execute)
            execute(&context);
        DeleteObject(bitmap); // execute must have copied borrowed pixels before returning.
        ok = execute && Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) && ok;
        wchar_t recognized[2048]{};
        GetWindowTextW(GetDlgItem(window, 10), recognized, 2048);
        ok = wcsstr(recognized, L"world") != nullptr && ok;
        checkpoint("screenshot OCR");
        if (argc >= 3) {
            wchar_t automatic[2048]{};
            GetWindowTextW(GetDlgItem(window, 11), automatic, 2048);
            ok = automatic[0] && SendMessageW(GetDlgItem(window, 13), CB_GETCURSEL, 0, 0) == 0 && ok;
            const HWND compare = GetDlgItem(window, 27), copyImage = GetDlgItem(window, 28);
            ok = IsWindowVisible(compare) && IsWindowVisible(copyImage) && IsWindowEnabled(copyImage) && ok;
            SendMessageW(window, WM_COMMAND, 27, 0);
            ok = !IsWindowEnabled(copyImage) && ok;
            SendMessageW(window, WM_COMMAND, 27, 0);
            SendMessageW(window, WM_COMMAND, 28, 0);
            ok = copiedImage && ok;
            SendMessageW(window, WM_COMMAND, 26, 0);
            ok = IsWindowVisible(GetDlgItem(window, 11)) && !IsWindowVisible(copyImage) && ok;
            checkpoint("two-row screenshot translation and original/text switches");
            // OCR handoff accepts a copied, length-delimited source, detects zh→en,
            // and starts immediately, without clicking the Translate button.
            std::wstring chinese = L"请不要关闭应用程序。";
            NskryTextTranslationV1 request{sizeof(request), 1, nullptr, chinese.data(),
                                           uint32_t(chinese.size())};
            wchar_t error[256]{};
            NskryTranslationResultV1 reply{sizeof(reply), 1, error, 256};
            ok = translateText(&request, &reply) == NSKRY_TRANSLATION_ACCEPTED && ok;
            ok = translateText(&request, &reply) == NSKRY_TRANSLATION_BUSY && ok;
            chinese.assign(chinese.size(), L'x'); // Provider must not retain this borrowed pointer.
            ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }) && ok;
            GetWindowTextW(GetDlgItem(window, 11), automatic, 2048);
            ok = automatic[0] && wcsstr(automatic, L"close") && ok;
            checkpoint("real offline Chinese handoff");
        }
        if (liveFree) {
            allowPublicUpload = true;
            SetWindowTextW(GetDlgItem(window, 10), L"Hello world.");
            SendDlgItemMessageW(window, 20, CB_SETCURSEL, 3, 0);
            const auto timer = SetTimer(nullptr, 0, 20, RejectUpload);
            const auto start = GetTickCount64();
            SendMessageW(window, WM_COMMAND, 1, 0);
            KillTimer(nullptr, timer);
            ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }, 20000) &&
                 GetWindowTextLengthW(GetDlgItem(window, 11)) > 0 && ok;
            std::cout << "Public free API full UI elapsed_ms=" << GetTickCount64() - start
                      << " output_units=" << GetWindowTextLengthW(GetDlgItem(window, 11)) << '\n';
            allowPublicUpload = false;
            SendDlgItemMessageW(window, 20, CB_SETCURSEL, 0, 0);
        }
        if (argc == 4 && !liveFree) {
            Gdiplus::GdiplusStartupInput input;
            ULONG_PTR token{};
            HBITMAP fixture{};
            if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok)
                return 5;
            {
                Gdiplus::Bitmap image(argv[3]);
                if (image.GetLastStatus() == Gdiplus::Ok)
                    image.GetHBITMAP(Gdiplus::Color::White, &fixture);
            }
            Gdiplus::GdiplusShutdown(token);
            if (!fixture)
                return 6;
            context.capturedBitmap = fixture;
            for (int run = 0; run < 3; ++run) {
                const auto began = GetTickCount64();
                execute(&context);
                const bool finished = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }, 20000);
                const auto sourceUnits = GetWindowTextLengthW(GetDlgItem(window, 10));
                const auto resultUnits = GetWindowTextLengthW(GetDlgItem(window, 11));
                ok = finished && sourceUnits > 0 && resultUnits > 0 && ok;
                // Counts only; arbitrary local test screenshots must not be logged as plaintext.
                std::cout << "Fixture direct translation run=" << run + 1 << ", source units=" << sourceUnits
                          << ", result units=" << resultUnits << ", elapsed ms=" << GetTickCount64() - began
                          << '\n';
            }
            DeleteObject(fixture);
        }
        SetWindowTextW(GetDlgItem(window, 10), L"Hello");
        SendMessageW(window, WM_COMMAND, 1, 0);
        SendMessageW(window, WM_COMMAND, 1, 0); // Repeated start is ignored, not queued.
        SendMessageW(window, WM_COMMAND, 2, 0);
        ok = Pump([&] { return IsWindowEnabled(GetDlgItem(window, 1)); }, 5000) && ok;
        SendMessageW(window, WM_COMMAND, 1, 0);
        SendMessageW(window, WM_CLOSE, 0, 0);
        ok = Pump([&] { return !IsWindow(window); }, 5000) && ok;
        checkpoint("cancel and close");
    }
    if (shutdown)
        shutdown();
    // Reopen after cleanup, then shutdown with a live task; no DLL thread may survive.
    ok = init(nullptr) && settings(nullptr) && ok;
    HWND reopened = OwnWindow();
    ok = reopened && ok;
    if (reopened) {
        SetWindowTextW(GetDlgItem(reopened, 12), argc >= 3 ? argv[2] : L"Z:\\nskry-test-missing-model");
        SetWindowTextW(GetDlgItem(reopened, 10), L"Hello");
        SendMessageW(reopened, WM_COMMAND, 1, 0);
    }
    const auto stopTime = GetTickCount64();
    shutdown();
    ok = !IsWindow(reopened) && GetTickCount64() - stopTime < 5000 && ok;
    checkpoint("shutdown running task");
    ok = init(nullptr) && settings(nullptr) && ok;
    reopened = OwnWindow();
    if (reopened) {
        ok = SendDlgItemMessageW(reopened, 20, CB_GETCURSEL, 0, 0) == 0 && ok;
        // A modeless settings window must not survive its owning result window.
        SendDlgItemMessageW(reopened, 20, CB_SETCURSEL, 1, 0);
        SendMessageW(reopened, WM_COMMAND, 21, 0);
        HWND settingsWindow{};
        EnumThreadWindows(
            GetCurrentThreadId(),
            [](HWND hwnd, LPARAM result) -> BOOL {
                wchar_t name[100]{};
                GetClassNameW(hwnd, name, 100);
                if (!wcscmp(name, L"NskryTranslationOnlineSettingsV1"))
                    *reinterpret_cast<HWND *>(result) = hwnd;
                return TRUE;
            },
            LPARAM(&settingsWindow));
        ok = settingsWindow && (GetWindowLongPtrW(GetDlgItem(settingsWindow, 12), GWL_STYLE) & ES_PASSWORD) &&
             ok;
        checkpoint("online configuration window");
        SendDlgItemMessageW(reopened, 20, CB_SETCURSEL, 0, 0);
        SetWindowTextW(GetDlgItem(reopened, 12), L"Z:\\nskry-test-missing-model");
        SetWindowTextW(GetDlgItem(reopened, 10), L"Hello");
        SendMessageW(reopened, WM_COMMAND, 1, 0);
        DestroyWindow(reopened); // Abrupt owner destruction bypasses WM_CLOSE.
        ok = !IsWindow(settingsWindow) && ok;
    } else {
        ok = false;
    }
    shutdown();
    // Remember only an explicit engine selection, inside the isolated registry.
    ok = settings(nullptr) && ok;
    reopened = OwnWindow();
    SendDlgItemMessageW(reopened, 20, CB_SETCURSEL, 3, 0);
    SendMessageW(reopened, WM_COMMAND, MAKEWPARAM(20, CBN_SELCHANGE), LPARAM(GetDlgItem(reopened, 20)));
    SendMessageW(reopened, WM_CLOSE, 0, 0);
    ok = settings(nullptr) && ok;
    reopened = OwnWindow();
    ok = reopened && SendDlgItemMessageW(reopened, 20, CB_GETCURSEL, 0, 0) == 3 && ok;
    shutdown();
    // Deliberately slow cooperative cancellation: owner destruction must return
    // before completion, and release must wait asynchronously for terminal poll.
    const auto connect = reinterpret_cast<NskryConnectImageRecognitionV1>(
        GetProcAddress(dll, "nskry_plugin_connect_image_recognition_v1"));
    NskryImageRecognitionServiceV1 imageService{sizeof(imageService), 1, TestImageAvailable,
        TestImageBegin, TestImagePoll, TestImageCancel, TestImageRelease};
    ok = connect && connect(&imageService) && settings(nullptr) && ok;
    reopened = OwnWindow();
    SendDlgItemMessageW(reopened, 22, BM_CLICK, 0, 0);
    HBITMAP testBitmap = CreateBitmap(20, 20, 1, 32, nullptr);
    NskryHostContext imageContext{sizeof(imageContext), 2};
    imageContext.capturedBitmap = testBitmap;
    const auto executeImage = reinterpret_cast<decltype(&nskry_plugin_execute)>(
        GetProcAddress(dll, "nskry_plugin_execute"));
    executeImage(&imageContext);
    DeleteObject(testBitmap);
    const auto destroyStart = GetTickCount64();
    DestroyWindow(reopened);
    const auto destroyMs = GetTickCount64() - destroyStart;
    ok = destroyMs < 250 && recognitionCanceled && !recognitionReleased && ok;
    ok = !settings(nullptr) && !OwnWindow() && ok; // No new UI/task while old one drains.
    const auto heartbeat = SetTimer(nullptr, 0, 10, CleanupHeartbeat);
    ok = Pump([] { return recognitionReleased; }, 3000) && !recognitionEarlyRelease && ok;
    KillTimer(nullptr, heartbeat);
    ok = heartbeat && cleanupHeartbeats >= 5 && ok;
    ok = !FindWindowExW(HWND_MESSAGE, nullptr, L"NskryTranslateTaskV1", nullptr) && ok;
    std::cout << "Delayed-provider owner destruction ms=" << destroyMs
              << ", UI heartbeats during cleanup=" << cleanupHeartbeats << '\n';
    ok = settings(nullptr) && ok; // No stale closing flag or outstanding slot.
    shutdown();
    FreeLibrary(dll);
    winrt::uninit_apartment();
    std::cout << "Translation UI, actual offline worker, cancel/close/unload=" << ok << '\n';
    return ok ? 0 : 1;
}
