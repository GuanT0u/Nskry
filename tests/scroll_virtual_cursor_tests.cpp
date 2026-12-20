#include "nskry_plugin.h"
#include "nskry_ui_preferences.h"
#include "../plugins/nskry-scroll/src/scroll_preferences.h"
#include "../plugins/nskry-scroll/src/scroll_settings_ids.h"
#include <string>
#include <vector>
#include <iostream>
#include <windowsx.h>
#include <dwmapi.h>

namespace {
struct TestRun {
    RECT region{};
    HWND source{}, child{};
    bool horizontal{};
    int step{}, messages{}, expected{};
    bool passed = true;
    bool configuring{}, direct{}, copied{};
    int saves{};
    int offset{};
    UINT message{};
    int delta{};
    HWND wheelTarget{};
    POINT wheelPoint{};
};

TestRun* run{};

HWND FindPanel() {
    HWND panel{};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM out) -> BOOL {
        wchar_t name[32]{};
        GetClassNameW(candidate, name, ARRAYSIZE(name));
        if (wcscmp(name, L"NskryScrollPanel") == 0) {
            *reinterpret_cast<HWND*>(out) = candidate;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&panel));
    return panel;
}

void Check(bool valid, const char* description) {
    if (!valid)
        std::cerr << (run->horizontal ? "Horizontal: " : "Vertical: ") << description << '\n';
    run->passed &= valid;
}

void SendWheel(HWND panel, POINT screen, UINT message, int delta) {
    SendMessageW(panel, message, MAKEWPARAM(MK_CONTROL, static_cast<WORD>(delta)), MAKELPARAM(screen.x, screen.y));
}

struct TestPreferences {
    std::wstring path = L"Software\\NskryTests\\ScrollDefaults-" + std::to_wstring(GetCurrentProcessId()) +
                        L"-" + std::to_wstring(GetTickCount64());
    HKEY key{};
    bool active{};
    TestPreferences() {
        DWORD disposition{};
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &key, &disposition)
                == ERROR_SUCCESS && disposition == REG_CREATED_NEW_KEY)
            active = RegOverridePredefKey(HKEY_CURRENT_USER, key) == ERROR_SUCCESS;
    }
    ~TestPreferences() {
        if (active) RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        if (key) RegCloseKey(key);
        if (active) RegDeleteTreeW(HKEY_CURRENT_USER, path.c_str());
    }
};

void AdjustDefaults(HWND source) {
    HWND dialog{};
    EnumThreadWindows(GetCurrentThreadId(), [](HWND candidate, LPARAM out) -> BOOL {
        if (GetDlgItem(candidate, IDC_SCROLL_DIRECTION)) {
            *reinterpret_cast<HWND*>(out) = candidate;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&dialog));
    if (!dialog) return;
    KillTimer(source, 1);
    const bool defaultHorizontal = run->direct ? run->horizontal : !run->horizontal;
    SendDlgItemMessageW(dialog, defaultHorizontal ? IDC_SCROLL_HORIZONTAL : IDC_SCROLL_DIRECTION, BM_CLICK, 0, 0);
    CheckDlgButton(dialog, IDC_SCROLL_VIRTUAL_CURSOR, run->direct && run->horizontal ? BST_CHECKED : BST_UNCHECKED);
    SendMessageW(dialog, WM_COMMAND, IDOK, 0);
}

void Step(HWND source) {
    if (run->configuring) {
        AdjustDefaults(source);
        return;
    }
    const HWND panel = FindPanel();
    if (!panel)
        return;
    const HWND checkbox = GetDlgItem(panel, 107);
    RECT bounds{};
    GetClientRect(panel, &bounds);
    const POINT preview{bounds.right / 2, bounds.bottom / 2};
    POINT screen = preview;
    ClientToScreen(panel, &screen);
    const int standard = run->horizontal ? WM_MOUSEHWHEEL : WM_MOUSEWHEEL;
    const auto direction = GetDlgItem(panel, 108), start = GetDlgItem(panel, 105);
    if (run->direct) {
        if (++run->step == 1) {
            Check(!start && IsWindowEnabled(direction) &&
                  SendMessageW(checkbox, BM_GETCHECK, 0, 0) == (run->horizontal ? BST_CHECKED : BST_UNCHECKED),
                  "Saved options allow scrolling immediately");
            if (run->horizontal)
                SendWheel(panel, screen, WM_MOUSEHWHEEL, 120);
            else
                SendMessageW(run->child, WM_MOUSEWHEEL, MAKEWPARAM(0, static_cast<WORD>(-120)), 0);
        } else if (!IsWindowEnabled(checkbox) || run->step == 18) {
            Check(!IsWindowEnabled(checkbox) && !IsWindowEnabled(GetDlgItem(panel, run->horizontal ? 108 : 109)),
                  "First stitched movement locks the capture options");
            if (IsWindowEnabled(checkbox)) {
                HWND status = FindWindowExW(panel, nullptr, L"STATIC", nullptr);

                wchar_t hint[128]{};
                GetWindowTextW(status, hint, ARRAYSIZE(hint));
                std::wcerr << L"Wheel count " << run->messages << L", panel status " << hint << L'\n';
            }
            KillTimer(source, 1);
            Check(IsWindowVisible(GetDlgItem(panel, 110)), "Save available on a current host");
            SendDlgItemMessageW(panel, 110, BM_CLICK, 0, 0);
            Check(run->saves == 1 && IsWindowVisible(panel), "Cancel save keeps the stitched result");
            if (run->horizontal) SendDlgItemMessageW(panel, 110, BM_CLICK, 0, 0);
            else SendMessageW(panel, WM_COMMAND, 102, 0);
            SendMessageW(panel, WM_CLOSE, 0, 0);
        }
        return;
    }
    switch (run->step++) {
    case 0:
        Check(!start && !IsWindowVisible(GetDlgItem(panel, 110)) && IsWindowEnabled(GetDlgItem(panel, 102)) &&
              IsWindowEnabled(direction) && SendMessageW(direction, BM_GETCHECK, 0, 0) == int(run->horizontal),
              "The saved direction is ready immediately and first-scroll options are still available");
        SendWheel(panel, screen, WM_MOUSEWHEEL, -120);
        break;
    case 1:
        Check(run->messages == 0, "Preview does not forward input while disabled");
        SendDlgItemMessageW(panel, run->horizontal ? 109 : 108, BM_CLICK, 0, 0);
        SendMessageW(checkbox, BM_SETCHECK, BST_CHECKED, 0);
        SendMessageW(panel, WM_COMMAND, MAKEWPARAM(107, BN_CLICKED), reinterpret_cast<LPARAM>(checkbox));
        Check(!start && IsWindowEnabled(GetDlgItem(panel, 102)) && IsWindowEnabled(checkbox) &&
              IsWindowEnabled(direction) && IsDlgButtonChecked(panel, run->horizontal ? 109 : 108) == BST_CHECKED,
              "Adjusted options take effect without a Start step");
        break;
    case 2:
        SendMessageW(panel, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(preview.x - 20, preview.y));
        SendWheel(panel, screen, WM_MOUSEWHEEL, -120);
        run->expected = run->horizontal ? 120 : -120;
        break;
    case 3:
        Check(run->messages == 1 && run->message == standard && run->delta == run->expected &&
              run->wheelTarget == run->child && PtInRect(&run->region, run->wheelPoint) &&
              run->wheelPoint.x < (run->region.left + run->region.right) / 2,
              "Preview forwards a standard wheel to the pinned viewport point and child window");
        SendWheel(panel, screen, WM_MOUSEHWHEEL, -120);
        break;
    case 4:
        Check(run->messages == (run->horizontal ? 2 : 1) &&
              (!run->horizontal || (run->message == WM_MOUSEHWHEEL && run->delta == -120)),
              "Horizontal wheel preserves sign and only drives horizontal capture");
        SendWheel(panel, {run->region.left + 10, run->region.top + 10}, WM_MOUSEWHEEL, 120);
        break;
    default:
        Check(run->messages == (run->horizontal ? 2 : 1), "Preview route ignores input outside its bounds");
        KillTimer(source, 1);
        SendMessageW(panel, WM_CLOSE, 0, 0);
        break;
    }
}

LRESULT CALLBACK SourceWindow(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_TIMER) {
        Step(window);
        return 0;
    }
    if (message == WM_PAINT && run && window == run->child) {
        PAINTSTRUCT paint{};
        auto dc = BeginPaint(window, &paint);
        BITMAPINFO info{};
        info.bmiHeader = {sizeof(BITMAPINFOHEADER), 240, -210, 1, 32, BI_RGB};
        constexpr int documentWidth = 320;
        static const auto document = [] {
            std::vector<unsigned> image(documentWidth * 290);
            unsigned seed = 43791;
            for (auto &pixel : image) {
                seed ^= seed << 13;
                seed ^= seed >> 17;
                seed ^= seed << 5;
                pixel = seed & 0xffffff;
            }
            return image;
        }();
        std::vector<unsigned> pixels(240 * 210);
        for (int y = 0; y < 210; ++y) {
            for (int x = 0; x < 240; ++x) {
                const int xx = x + (run->horizontal ? run->offset : 0);
                const int yy = y + (run->horizontal ? 0 : run->offset);
                pixels[y * 240 + x] = document[yy * documentWidth + xx];
            }
        }
        StretchDIBits(dc, 0, 0, 240, 210, 0, 0, 240, 210, pixels.data(), &info, DIB_RGB_COLORS, SRCCOPY);
        EndPaint(window, &paint);
        return 0;
    }
    if (message == WM_MOUSEWHEEL || message == WM_MOUSEHWHEEL) {
        ++run->messages;
        run->wheelTarget = window;
        run->message = message;
        run->delta = GET_WHEEL_DELTA_WPARAM(wp);
        run->wheelPoint = {GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        Check(!GET_KEYSTATE_WPARAM(wp), "Virtual scroll must not forward a zoom modifier");
        if (run->direct) {
            run->offset += 36;
            InvalidateRect(window, nullptr, FALSE);
            UpdateWindow(window);
            GdiFlush();
            DwmFlush();
        }
        return 0;
    }
    return DefWindowProcW(window, message, wp, lp);
}
} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc != 2)
        return 2;
    TestPreferences preferences;
    if (!preferences.active)
        return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const auto dll = LoadLibraryW(argv[1]);
    if (!dll)
        return 2;
    const auto info = reinterpret_cast<decltype(&nskry_plugin_info)>(GetProcAddress(dll, "nskry_plugin_info"));
    const auto* metadata = info ? info() : nullptr;
    if (!metadata || !(metadata->caps & NSKRY_CAP_NO_HOST_D3D)) {
        std::cerr << "Scrolling capture must not require a shared D3D device.\n";
        return 2;
    }
    const auto execute = reinterpret_cast<decltype(&nskry_plugin_execute)>(GetProcAddress(dll, "nskry_plugin_execute"));
    const auto setUi = reinterpret_cast<NskrySetUiPreferencesV1>(GetProcAddress(dll, kNskrySetUiPreferencesV1));
    const auto settings = reinterpret_cast<int32_t(NSKRY_CALL*)(HWND)>(
        GetProcAddress(dll, "nskry_plugin_show_settings_v1"));
    if (!execute || !setUi || !settings)
        return 2;
    const NskryUiPreferencesV1 ui{sizeof(ui), MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), NSKRY_UI_THEME_LIGHT};
    setUi(&ui);

    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    const auto instance = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.hInstance = instance;
    type.lpfnWndProc = SourceWindow;
    type.hbrBackground = GetSysColorBrush(COLOR_WINDOW);
    type.lpszClassName = L"NskryScrollVirtualSource";
    if (!RegisterClassW(&type))
        return 2;

    bool passed = true;
    for (int attempt = 0; attempt < 4; ++attempt) {
        const bool horizontal = (attempt & 1) != 0;
        TestRun test;
        test.direct = attempt >= 2;
        run = &test;
        test.horizontal = horizontal;
        test.source = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW, type.lpszClassName, L"", WS_POPUP | WS_VISIBLE,
                                      work.left + 25, work.top + 25, 240, 210, nullptr, nullptr, instance, nullptr);
        if (!test.source)
            return 2;
        test.child = CreateWindowExW(0, type.lpszClassName, L"", WS_CHILD | WS_VISIBLE, 0, 0, 240, 210,
                                     test.source, nullptr, instance, nullptr);
        if (!test.child || !GetWindowRect(test.child, &test.region))
            return 2;
        test.configuring = true;
        if (!SetTimer(test.source, 1, 30, nullptr) || !settings(test.source))
            return 2;
        test.configuring = false;
        const auto stored = nskry::scroll::LoadScrollPreferences();
        const bool defaultHorizontal = test.direct ? horizontal : !horizontal;
        passed &= (stored.axis == nskry::scroll::ScrollAxis::Horizontal) == defaultHorizontal &&
                  stored.virtualCursor == (test.direct && test.horizontal);
        InvalidateRect(test.child, nullptr, FALSE);
        UpdateWindow(test.child);
        GdiFlush();
        DwmFlush();
        const auto dc = GetDC(test.child);
        const auto bitmap = CreateCompatibleBitmap(dc, 240, 210);
        ReleaseDC(test.child, dc);
        if (!bitmap || !SetTimer(test.source, 1, 120, nullptr))
            return 2;
        NskryHostContext context{sizeof(context), NSKRY_PLUGIN_API_VERSION};
        context.sourceHwnd = test.source;
        context.capturedRegion = test.region;
        context.capturedBitmap = bitmap;
        context.copyBitmapToClipboard = [](HBITMAP result) -> int32_t {
            BITMAP info{};
            if (GetObjectW(result, sizeof(info), &info))
                run->copied = run->horizontal ? info.bmWidth == 276 && info.bmHeight == 210
                                               : info.bmWidth == 240 && info.bmHeight == 246;
            return 1;
        };
        context.saveBitmapToFile = [](HWND owner, HBITMAP result, HWND source) -> int32_t {
            BITMAP info{};
            Check(owner == FindPanel() && source == run->source && GetObjectW(result, sizeof(info), &info) &&
                  (run->horizontal ? info.bmWidth == 276 && info.bmHeight == 210
                                   : info.bmWidth == 240 && info.bmHeight == 246), "Save receives the stitched bitmap");
            return ++run->saves == 2;
        };
        if (!test.direct) context.structSize = NSKRY_HOST_CONTEXT_TEXT_PREVIEW_SIZE;
        execute(&context);
        const auto next = nskry::scroll::LoadScrollPreferences();
        passed &= test.passed && (test.direct ? (horizontal ? test.saves == 2 : test.copied) : test.step == 6) &&
                  next.axis == stored.axis && next.virtualCursor == stored.virtualCursor;
        DeleteObject(bitmap);
        DestroyWindow(test.source);
    }
    FreeLibrary(dll);
    return passed ? 0 : 1;
}
