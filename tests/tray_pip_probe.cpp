// Run with the absolute Release Nscry.exe path. Uses a private profile on the active desktop.

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>
#include <windows.h>
#include <psapi.h>

namespace
{
struct Probe
{
    PROCESS_INFORMATION proc{};
    HWND main{}, source{};
    std::vector<ULONG_PTR> buf = std::vector<ULONG_PTR>(131072);
    ~Probe()
    {
        if (main && find(L"NskryMain", HWND_MESSAGE) == main)
            PostMessageW(main, WM_CLOSE, 0, 0);
        if (proc.hProcess)
        {
            if (WaitForSingleObject(proc.hProcess, 4000) == WAIT_TIMEOUT)
                TerminateProcess(proc.hProcess, 1);
            CloseHandle(proc.hProcess);
            CloseHandle(proc.hThread);
        }
        if (source)
            DestroyWindow(source);
    }
    void pump(int ms)
    {
        const auto end = GetTickCount64() + ms;
        do
        {
            MSG msg{};
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE))
            {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(5);
        } while (GetTickCount64() < end);
    }
    HWND find(const wchar_t *cls, HWND parent = nullptr)
    {
        HWND w{};
        while ((w = FindWindowExW(parent, w, cls, nullptr)))
        {
            DWORD pid{};
            GetWindowThreadProcessId(w, &pid);
            if (pid == proc.dwProcessId)
                return w;
        }
        return nullptr;
    }
    HWND wait(const wchar_t *cls, HWND parent = nullptr)
    {
        for (int i = 0; i < 400; ++i)
        {
            if (auto w = find(cls, parent))
                return w;
            if (WaitForSingleObject(proc.hProcess, 0) != WAIT_TIMEOUT)
                break;
            pump(12);
        }
        std::wcerr << L"Missing " << cls << L" pid " << proc.dwProcessId << std::endl;
        throw std::runtime_error("Window unavailable");
    }
    void start(const wchar_t *app)
    {
        const auto name = L"NscryTrayTest-" + std::to_wstring(GetCurrentProcessId());
        const auto root = std::filesystem::temp_directory_path() / (name + L"-" + std::to_wstring(GetTickCount64()));
        std::filesystem::create_directories(root / L"Nskry/config");
        std::ofstream(root / L"Nskry/config/settings.json")
            << R"({"general":{"show_startup_hint":false},"hotkeys":{"core.capture":"Ctrl+Alt+Shift+F9","core.exit":"Ctrl+Alt+Shift+F10","core.monitor":"Ctrl+Alt+Shift+F11"}})";
        if (!SetEnvironmentVariableW(L"LOCALAPPDATA", root.c_str()))
            throw std::runtime_error("profile");
        source = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, L"STATIC", L"Nscry PiP timer test source",
                                 WS_OVERLAPPEDWINDOW | WS_VISIBLE, 80, 80, 600, 420, nullptr, nullptr,
                                 GetModuleHandleW(nullptr), nullptr);
        if (!source)
            throw std::runtime_error("source");
        STARTUPINFOW si{sizeof(si)};
        if (!CreateProcessW(app, nullptr, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &proc))
            throw std::runtime_error("launch");
        main = wait(L"NskryMain", HWND_MESSAGE);
        pump(700);
        std::cout << "stage,ms,commitKiB,privateWsKiB,privatePagesKiB,imageKiB,mappedKiB,handles,gdi,user" << std::endl;
    }
    size_t sample(const char *stage, ULONGLONG start = 0)
    {
        HANDLE p = proc.hProcess;
        auto ms = start ? GetTickCount64() - start : 0;
        PROCESS_MEMORY_COUNTERS_EX m{};
        if (!GetProcessMemoryInfo(p, (PROCESS_MEMORY_COUNTERS *)&m, sizeof(m)) ||
            !QueryWorkingSet(p, buf.data(), DWORD(buf.size() * sizeof(ULONG_PTR))))
            throw std::runtime_error("query");
        auto ws = (PSAPI_WORKING_SET_INFORMATION *)buf.data();
        size_t priv = 0, image = 0, mapped = 0;
        for (size_t i = 0; i < ws->NumberOfEntries; ++i)
        {
            if (ws->WorkingSetInfo[i].Shared)
                continue;
            MEMORY_BASIC_INFORMATION region{};
            if (!VirtualQueryEx(p, (void *)(ws->WorkingSetInfo[i].VirtualPage << 12), &region, sizeof(region)))
                continue;
            if (region.Type == MEM_IMAGE)
                image += 4;
            else if (region.Type == MEM_MAPPED)
                mapped += 4;
            else
                priv += 4;
        }
        DWORD handles{};
        GetProcessHandleCount(p, &handles);
        std::cout << stage << ',' << ms << ',' << m.PrivateUsage / 1024 << ',' << priv + image + mapped << ',' << priv
                  << ',' << image << ',' << mapped << ',' << handles << ',' << GetGuiResources(p, 0) << ','
                  << GetGuiResources(p, 1) << std::endl;
        return m.PrivateUsage / 1024;
    }
    void open()
    {
        auto start = GetTickCount64();
        // CoreShortcuts registers capture, exit and monitor in that order.
        PostMessageW(main, WM_HOTKEY, 3, MAKELPARAM(MOD_CONTROL | MOD_ALT | MOD_SHIFT, VK_F11));
        auto sel = wait(L"NskrySelectionWindow");
        for (int i = 0; i < 200 && !IsWindowVisible(sel); ++i)
            pump(10);
        if (!IsWindowVisible(sel))
            throw std::runtime_error("hidden overlay");
        POINT a{200, 190}, b{460, 350};
        ScreenToClient(sel, &a);
        ScreenToClient(sel, &b);
        PostMessageW(sel, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(a.x, a.y));
        PostMessageW(sel, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(b.x, b.y));
        PostMessageW(sel, WM_LBUTTONUP, 0, MAKELPARAM(b.x, b.y));
        auto pip = wait(L"NskryPipWindow");
        for (int i = 0; i < 300 && !IsWindowVisible(pip); i++)
            pump(12);
        pump(350);
        if (!IsWindowVisible(pip))
        {
            sample("failed");
            std::cerr << "exists=" << IsWindow(pip) << " dialog=" << !!find(L"#32770") << std::endl;
            throw std::runtime_error("pip invisible");
        }
        sample("open", start);
    }
    ULONGLONG close(bool closeSource = false)
    {
        auto w = wait(L"NskryPipWindow");
        if (closeSource)
        {
            DestroyWindow(source);
            source = nullptr;
        }
        else
            PostMessageW(w, WM_CLOSE, 0, 0);
        for (int i = 0; i < 400 && IsWindow(w); ++i)
            pump(10);
        if (IsWindow(w))
            throw std::runtime_error("close");
        return GetTickCount64();
    }
};
} // namespace
int wmain(int argc, wchar_t **argv)
{
    if (argc != 2 || !std::filesystem::path(argv[1]).is_absolute())
        return 2;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    try
    {
        Probe t;
        t.start(argv[1]);
        t.sample("cold");
        t.open();
        auto first = t.close();
        t.pump(400);
        // A live D3D device adds about 34 MiB on the reference PC.
        // Use a conservative 16 MiB step to distinguish it from transient UI allocations.
        constexpr size_t deltaKiB = 16 * 1024;
        auto parked = t.sample("closed", first);
        t.pump(1200);
        t.open();
        auto second = t.close();
        t.pump(350);
        auto active = t.sample("reclosed", second);
        if (active + deltaKiB < parked)
            throw std::runtime_error("early release");
        bool staleChecked = false;
        size_t released = 0;
        for (int i = 0; i < 70; ++i)
        {
            t.pump(100);
            auto dt = GetTickCount64() - second;
            if (dt < 4300 && GetTickCount64() - first < 5400)
                continue;
            auto current = t.sample("idle", second);
            if (current + deltaKiB < active)
            {
                if (dt < 4800 || dt > 6500)
                    throw std::runtime_error("timer timing");
                released = current;
                break;
            }
            if (dt < 4550 && GetTickCount64() - first >= 5200)
                staleChecked = true;
        }
        if (!released || !staleChecked)
            throw std::runtime_error("missing timer or stale timer check");
        t.pump(1500);
        t.sample("settled", second);
        t.open();
        // Source destruction also reaches the tray through WM_CLEANUP.
        auto third = t.close(true);
        t.pump(500);
        if (t.sample("coldReopen", third) < released + deltaKiB)
            throw std::runtime_error("missing recreated device");
        t.pump(5300);
        if (t.sample("releasedAgain", third) + deltaKiB > active)
            throw std::runtime_error("second release");
        PostMessageW(t.main, WM_HOTKEY, 2, 0);
        if (WaitForSingleObject(t.proc.hProcess, 5000) != WAIT_OBJECT_0)
            throw std::runtime_error("shutdown");
        DWORD exitCode{};
        if (!GetExitCodeProcess(t.proc.hProcess, &exitCode) || exitCode)
            throw std::runtime_error("abnormal shutdown");
        t.main = nullptr;
        return 0;
    }
    catch (const std::exception &e)
    {
        std::cerr << e.what() << std::endl;
        return 1;
    }
}
