#include "pch.h"
#include "capture/capture_session.h"
#include "capture/desktop_region.h"
#include "ui/pip_window.h"
#include <gdiplus.h>
#include <psapi.h>
#include <iostream>
#include <chrono>
#include <future>
#include <thread>

namespace nskry {
struct MonitorFrameTestAccess {
    static bool Verify(PipWindow& window) {
        auto frame = window.GetLastFrameHdc();
        if (!frame.bits || !frame.hbmp) return false;
        const auto pixels = static_cast<const unsigned long*>(frame.bits);
        // Source shrank to 32x24; the original 80x60 monitor canvas is retained.
        for (unsigned y = 0; y < 60; ++y) for (unsigned x = 0; x < 80; ++x) {
            const unsigned long expected = x < 32 && y < 24 ? 0xff204060UL : 0;
            if (pixels[y * 80 + x] != expected) return false;
        }
        window.UpdateOverlayFromEngine(); // Redraw with the original canvas dimensions.
        return true;
    }
    static bool VerifyAnnotationToolbar(PipWindow& window) {
        window.EnterEditMode();
        RECT client{};
        bool valid = ::GetClientRect(window.m_hwndToolbar, &client) != FALSE &&
                     ::IsWindowVisible(window.m_hwndToolbar) && !window.m_toolbarItems.empty();
        for (const auto& item : window.m_toolbarItems) {
            RECT intersection{};
            valid &= ::IntersectRect(&intersection, &client, &item.rect) &&
                     ::EqualRect(&intersection, &item.rect);
        }
        RECT owner{};
        ::GetClientRect(window.m_hwnd, &owner);
        window.m_annotationEngine.SetTool(ToolType::Rect);
        window.BuildToolbar(owner.right, owner.bottom);
        for (ToolType shape : AnnotationShapeTools) {
            const auto choice = std::find_if(window.m_toolbarItems.begin(), window.m_toolbarItems.end(),
                [shape](const auto& item) { return item.action == AnnotationAction::ChooseShape && item.tool == shape; });
            valid &= choice != window.m_toolbarItems.end() && !::IsRectEmpty(&choice->rect) &&
                     choice->selected == (shape == ToolType::Rect);
        }
        window.m_annotationEngine.SetTool(ToolType::Mosaic);
        window.BuildToolbar(owner.right, owner.bottom);
        const HWND slider = ::FindWindowExW(window.m_hwndToolbar, nullptr, TRACKBAR_CLASSW, nullptr);
        if (slider) {
            ::SendMessageW(slider, TBM_SETPOS, TRUE, 42);
            ::SendMessageW(window.m_hwndToolbar, WM_HSCROLL, TB_THUMBPOSITION, reinterpret_cast<LPARAM>(slider));
        }
        valid &= slider && ::IsWindowVisible(slider) && window.m_annotationEngine.GetMosaicBlockSize() == 42;
        window.FinishEdit(false);
        return valid && !::IsWindowVisible(window.m_hwndToolbar);
    }
    static bool ShowTestPreview(PipWindow& window) {
        const auto screen = ::GetDC(nullptr);
        const auto dc = ::CreateCompatibleDC(screen);
        const auto bitmap = ::CreateCompatibleBitmap(screen, 80, 60);
        ::ReleaseDC(nullptr, screen);
        if (!dc || !bitmap) {
            if (dc) ::DeleteDC(dc);
            if (bitmap) ::DeleteObject(bitmap);
            return false;
        }
        const auto old = ::SelectObject(dc, bitmap);
        RECT pixels{0, 0, 80, 60};
        ::SetDCBrushColor(dc, RGB(224, 40, 60));
        ::FillRect(dc, &pixels, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
        ::SelectObject(dc, old);
        ::DeleteDC(dc);
        RECT client{};
        ::GetClientRect(window.Hwnd(), &client);
        ImageAction action{};
        action.id = L"monitor-preview-test";
        action.preview = [&](NskryHostContext& context) {
            return context.completeSelectionPreview(context.selectionPreviewToken, bitmap) == 1;
        };
        const bool shown = window.m_imagePreview.Toggle(action, window.Hwnd(), client, bitmap, {});
        ::DeleteObject(bitmap);
        return shown;
    }
    static bool UsesSwapChain(PipWindow& window) {
        std::lock_guard lock(window.m_renderMutex);
        return bool(window.m_swapChain) && !window.m_layerCompatible;
    }
    static UINT Presents(PipWindow& window) {
        std::lock_guard lock(window.m_renderMutex);
        UINT count{};
        if (window.m_swapChain) window.m_swapChain->GetLastPresentCount(&count);
        return count;
    }
    static void HideTestPreview(PipWindow& window) { window.m_imagePreview.Clear(); }
    static bool Empty(PipWindow& window) { return !window.m_lastFrameTex; }
    static bool HasLiveColor(PipWindow& window) {
        auto frame = window.GetLastFrameHdc();
        return frame.bits && (static_cast<const unsigned long*>(frame.bits)[40 + 30 * 80] & 0xffffffu) == 0x204060u;
    }
};

int MeasurePip(const std::shared_ptr<D3DDevice>& device) {
    using Clock = std::chrono::steady_clock;
    if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) return 1;
    const auto module = GetModuleHandleW(nullptr);
    WNDCLASSW type{};
    type.hInstance = module;
    type.lpszClassName = L"NscryPipBenchmarkSource";
    type.lpfnWndProc = [](HWND window, UINT message, WPARAM wp, LPARAM lp) -> LRESULT {
        if (message != WM_PAINT) return DefWindowProcW(window, message, wp, lp);
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        const unsigned frame = static_cast<unsigned>(GetWindowLongPtrW(window, GWLP_USERDATA));
        SetDCBrushColor(dc, RGB(32 + frame % 192, 100, 160));
        FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        EndPaint(window, &paint);
        return 0;
    };
    if (!RegisterClassW(&type)) return 1;

    POINT original{};
    GetCursorPos(&original);
    struct RestorePointer { POINT point; ~RestorePointer() { SetCursorPos(point.x, point.y); } } restore{original};
    RECT work{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    constexpr int w = 1280, h = 720, pw = 640, ph = 360;
    std::promise<HWND> sourceReady;
    std::jthread sourceThread([&](std::stop_token stop) {
        const HWND source = CreateWindowExW(WS_EX_NOACTIVATE, type.lpszClassName, L"Nscry 60 fps benchmark source",
            WS_POPUP | WS_VISIBLE, work.left + 16, work.top + 16, w, h, nullptr, nullptr, module, nullptr);
        sourceReady.set_value(source);
        if (!source) return;
        const auto timer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        LARGE_INTEGER first{}; first.QuadPart = -10000;
        if (timer) SetWaitableTimer(timer, &first, 17, nullptr, nullptr, FALSE);
        for (unsigned frame = 0; !stop.stop_requested(); ++frame) {
            if (timer) WaitForSingleObject(timer, 50); else Sleep(17);
            MSG message{};
            while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            SetWindowLongPtrW(source, GWLP_USERDATA, frame);
            InvalidateRect(source, nullptr, FALSE);
            UpdateWindow(source);
        }
        if (timer) CloseHandle(timer);
        DestroyWindow(source);
    });
    const HWND source = sourceReady.get_future().get();
    if (!source) return 1;
    const LONG x = work.right - pw - 20, y = work.top + 80;
    PipWindow monitor(device, w, h, [] {}, {}, {}, {x, y, x + pw, y + ph});
    monitor.Show();
    const POINT outside{work.left + 18, work.top + 70}, inside{x + pw / 2, y + ph / 2};
    SetCursorPos(outside.x, outside.y);

    unsigned paints{};
    const auto observePaint = +[](HWND hwnd, UINT message, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR data) -> LRESULT {
        RECT invalid{};
        if (message == WM_PAINT && GetUpdateRect(hwnd, &invalid, FALSE)) ++*reinterpret_cast<unsigned*>(data);
        return DefSubclassProc(hwnd, message, wp, lp);
    };
    if (!SetWindowSubclass(monitor.Hwnd(), observePaint, 7, reinterpret_cast<DWORD_PTR>(&paints))) return 1;
    CaptureSession session(device, source, {0, 0, w, h});
    session.SetFrameCallback([&](ID3D11Texture2D* frame, UINT width, UINT height) { monitor.RenderFrame(frame, width, height); });
    session.Start();
    const auto pumpUntil = [](auto done, std::chrono::milliseconds limit) {
        const auto end = Clock::now() + limit;
        while (!done() && Clock::now() < end) {
            MsgWaitForMultipleObjects(0, nullptr, FALSE, 5, QS_ALLINPUT);
            MSG message{};
            for (int i = 0; i < 100 && PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE); ++i)
                DispatchMessageW(&message);
        }
        return done();
    };
    const auto wait = [&](int ms) { pumpUntil([] { return false; }, std::chrono::milliseconds(ms)); };
    const auto alpha = [&] {
        BYTE value = 255;
        GetLayeredWindowAttributes(monitor.Hwnd(), nullptr, &value, nullptr);
        return value;
    };
    auto cpuUs = [&](int which) {
        FILETIME start{}, exit{}, kernel{}, user{};
        if (which == 0) GetProcessTimes(GetCurrentProcess(), &start, &exit, &kernel, &user);
        else GetThreadTimes(which == 1 ? GetCurrentThread() : sourceThread.native_handle(), &start, &exit, &kernel, &user);
        const auto asInt = [](FILETIME t) { return (uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime; };
        return (asInt(kernel) + asInt(user)) / 10.0;
    };
    struct Snapshot {
        Clock::time_point time;
        double cpu, ui, source;
        CaptureSession::FrameStats stats;
        unsigned present, paints;
    };
    const auto sample = [&] { return Snapshot{Clock::now(), cpuUs(0), cpuUs(1), cpuUs(2), session.Stats(),
        MonitorFrameTestAccess::Presents(monitor), paints}; };
    const auto report = [](const char* state, int round, const Snapshot& before, const Snapshot& after, bool gdi) {
        const double sec = std::chrono::duration<double>(after.time - before.time).count();
        const auto frames = gdi ? after.paints - before.paints : after.present - before.present;
        std::cout << state << ',' << round << ',' << sec << ',' << (after.stats.processed - before.stats.processed) / sec
                  << ',' << frames / sec << ',' << (after.cpu - before.cpu - (after.source - before.source)) / sec / 1000
                  << ',' << (after.ui - before.ui) / sec / 1000 << '\n';
    };
    std::cout << "# source=1280x720, pip=640x360, source_period_ms=17, CPU=ms/s excluding source thread\n"
              << "state,round,seconds,input_fps,pip_render_fps,cpu_ms_per_s,ui_cpu_ms_per_s\n";
    CapturePreferences fade;
    fade.floatingHoverFade = true;
    fade.floatingFadeDelay = 20;
    fade.floatingFadeOpacity = 10;
    bool ok = true;
    for (int round = 0; round < 8; ++round) {
        SetCursorPos(outside.x, outside.y);
        monitor.SetHoverFade({});
        wait(250);
        auto before = sample();
        wait(1250);
        report("disabled", round, before, sample(), false);
        monitor.SetHoverFade(fade);
        wait(120);
        before = sample();
        wait(1250);
        report("enabled_outside", round, before, sample(), false);
        ok &= MonitorFrameTestAccess::UsesSwapChain(monitor);
        SetCursorPos(inside.x, inside.y);
        ::SendMessageW(monitor.Hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(pw / 2, ph / 2));
        ok &= pumpUntil([&] { return alpha() < 255; }, std::chrono::milliseconds(700));
        before = sample();
        ok &= pumpUntil([&] { return alpha() == 25; }, std::chrono::milliseconds(700));
        report("fading", round, before, sample(), true);
        wait(150);
        before = sample();
        wait(1250);
        report("settled", round, before, sample(), true);
        ok &= alpha() == 25 && !MonitorFrameTestAccess::UsesSwapChain(monitor);
    }
    session.Stop();
    RemoveWindowSubclass(monitor.Hwnd(), observePaint, 7);
    return ok ? 0 : 1;
}

bool VerifyLiveWindow(const std::shared_ptr<D3DDevice>& device,
                      std::chrono::steady_clock::time_point* firstFrame = nullptr) {
    if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
        std::cout << "Windows Graphics Capture unavailable in this session. Live window check skipped.\n";
        return !firstFrame;
    }
    const auto module = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass{};
    windowClass.hInstance = module;
    windowClass.lpszClassName = L"NskryMonitorLiveTestSource";
    windowClass.lpfnWndProc = [](HWND window, UINT message, WPARAM wp, LPARAM lp) -> LRESULT {
        if (message != WM_PAINT) return DefWindowProcW(window, message, wp, lp);
        PAINTSTRUCT paint{};
        const auto dc = BeginPaint(window, &paint);
        SetDCBrushColor(dc, RGB(0x20, 0x40, 0x60));
        FillRect(dc, &paint.rcPaint, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
        RECT white{};
        GetClientRect(window, &white);
        white.left = 180;
        FillRect(dc, &white, static_cast<HBRUSH>(GetStockObject(WHITE_BRUSH)));
        EndPaint(window, &paint);
        return 0;
    };
    const auto registered = RegisterClassW(&windowClass);
    struct SourceWindow {
        HINSTANCE module;
        ATOM windowClass;
        HWND hwnd{};
        ~SourceWindow() {
            if (hwnd) DestroyWindow(hwnd);
            if (windowClass) UnregisterClassW(MAKEINTATOM(windowClass), module);
        }
    } source{module, registered};
    if (!registered) return false;

    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) return false;
    source.hwnd = CreateWindowExW(WS_EX_TOPMOST | WS_EX_NOACTIVATE, MAKEINTATOM(registered), L"Monitor test",
        WS_POPUP, work.left + 32, work.top + 32, 320, 120, nullptr, nullptr, module, nullptr);
    if (!source.hwnd) return false;
    ShowWindow(source.hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(source.hwnd);
    DwmFlush();

    const int x = work.left + 220, y = work.top + 32;
    PipWindow monitor(device, 80, 60, [] {}, {}, {}, {x, y, x + 80, y + 60});
    monitor.Show();
    CaptureSession session(device, source.hwnd, {24, 24, 80, 60});
    session.SetFrameCallback([&](ID3D11Texture2D* texture, UINT width, UINT height) {
        monitor.RenderFrame(texture, width, height);
    });
    session.Start();
    const auto deadline = GetTickCount64() + 7000;
    bool hasFrame = false;
    do {
        MsgWaitForMultipleObjects(0, nullptr, FALSE, 30, QS_ALLINPUT);
        MSG message{};
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        hasFrame = MonitorFrameTestAccess::HasLiveColor(monitor);
    } while (!hasFrame && GetTickCount64() < deadline);
    if (firstFrame) *firstFrame = std::chrono::steady_clock::now();
    session.Stop();
    if (firstFrame) return hasFrame;
    if (hasFrame) {
        const POINT inside{x + 10, y + 30};
        const POINT sample{x + 55, y + 30};
        std::unique_ptr<DesktopRegion> desktop;
        try {
            desktop = std::make_unique<DesktopRegion>(::MonitorFromPoint(sample, MONITOR_DEFAULTTONEAREST),
                RECT{sample.x, sample.y, sample.x + 1, sample.y + 1}, 1, 1);
        } catch (const winrt::hresult_error&) {}
        POINT restore{};
        ::GetCursorPos(&restore);
        struct RestorePointer {
            POINT point;
            ~RestorePointer() { ::SetCursorPos(point.x, point.y); }
        } restorePointer{restore};
        const auto pump = [](DWORD duration) {
            const auto until = GetTickCount64() + duration;
            do {
                MsgWaitForMultipleObjects(0, nullptr, FALSE, 15, QS_ALLINPUT);
                MSG message{};
                while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&message);
            } while (GetTickCount64() < until);
            DwmFlush();
        };
        const auto pixel = [&] {
            if (desktop) {
                uint8_t pixels[4]{};
                try {
                    for (int attempt = 0; attempt < 10; ++attempt) {
                        if (desktop->Read(pixels) == S_OK) return RGB(pixels[2], pixels[1], pixels[0]);
                        pump(20);
                    }
                } catch (const winrt::hresult_error&) { desktop.reset(); }
            }
            auto screen = ::GetDC(nullptr);
            const auto sampleDc = ::CreateCompatibleDC(screen);
            const auto buffer = ::CreateCompatibleBitmap(screen, 1, 1);
            const auto old = ::SelectObject(sampleDc, buffer);
            ::BitBlt(sampleDc, 0, 0, 1, 1, screen, sample.x, sample.y, SRCCOPY | CAPTUREBLT);
            const auto value = ::GetPixel(sampleDc, 0, 0);
            ::SelectObject(sampleDc, old);
            ::DeleteObject(buffer);
            ::DeleteDC(sampleDc);
            ::ReleaseDC(nullptr, screen);
            return value;
        };
        const auto opaque = pixel();
        const bool previewShown = MonitorFrameTestAccess::ShowTestPreview(monitor);
        pump(120);
        const auto preview = pixel();
        MonitorFrameTestAccess::HideTestPreview(monitor);
        pump(120);
        const auto afterPreview = pixel();
        const bool inlinePreview = previewShown && GetRValue(preview) >= 190 && GetRValue(afterPreview) < 100;
        std::cout << "PiP inline preview red channel (visible, cleared): " << unsigned(GetRValue(preview))
                  << ", " << unsigned(GetRValue(afterPreview)) << '\n';
        hasFrame &= inlinePreview;
        CapturePreferences preferences;
        preferences.floatingHoverFade = true;
        preferences.floatingFadeDelay = 20;
        preferences.floatingFadeOpacity = 50;
        monitor.SetHoverFade(preferences);
        const bool opaqueGpu = MonitorFrameTestAccess::UsesSwapChain(monitor);
        ::SetCursorPos(inside.x, inside.y);
        POINT client = inside;
        ::ScreenToClient(monitor.Hwnd(), &client);
        ::SendMessageW(monitor.Hwnd(), WM_MOUSEMOVE, 0, MAKELPARAM(client.x, client.y));
        pump(350);
        BYTE alpha = 255;
        ::GetLayeredWindowAttributes(monitor.Hwnd(), nullptr, &alpha, nullptr);
        const auto faded = pixel();
        const bool translucentPainter = !MonitorFrameTestAccess::UsesSwapChain(monitor);
        ::SetCursorPos(work.left + 45, work.top + 45);
        pump(350);
        const auto restored = pixel();
        const bool restoredGpu = MonitorFrameTestAccess::UsesSwapChain(monitor);
        ::ShowWindow(monitor.Hwnd(), SW_HIDE);
        pump(100);
        const auto behind = pixel();
        const unsigned opaqueRed = GetRValue(opaque), dimmedRed = GetRValue(faded);
        const bool translucency = opaqueRed < 100 && dimmedRed > opaqueRed + 35 && dimmedRed < 245 &&
            std::abs(int(GetRValue(restored)) - int(opaqueRed)) <= 12;
        std::cout << "PiP hover red channel (opaque, faded, restored): " << opaqueRed << ", " << dimmedRed
                  << ", " << unsigned(GetRValue(restored)) << " (window alpha " << unsigned(alpha) << ", backdrop red " << unsigned(GetRValue(behind)) << ")" << '\n';
        hasFrame &= translucency && opaqueGpu && translucentPainter && restoredGpu;
    }
    std::cout << "Live WGC window crop to visible monitor: " << hasFrame
              << ", frames acquired=" << session.Stats().acquired << '\n';
    return hasFrame;
}

bool MeasurePipLifetime(bool reuse) {
    HostGraphics graphics;
    std::vector<ULONG_PTR> buffer(65536);
    const auto sample = [&](int cycle, const char* stage, double ms = 0, double frameMs = 0) {
        if (!QueryWorkingSet(GetCurrentProcess(), buffer.data(), DWORD(buffer.size() * sizeof(ULONG_PTR))))
            throw std::runtime_error("QueryWorkingSet failed");
        const auto* pages = reinterpret_cast<const PSAPI_WORKING_SET_INFORMATION*>(buffer.data());
        size_t privatePages = 0;
        for (ULONG_PTR i = 0; i < pages->NumberOfEntries; ++i)
            if (!pages->WorkingSetInfo[i].Shared) ++privatePages;
        PROCESS_MEMORY_COUNTERS_EX info{};
        if (!GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&info), sizeof(info)))
            throw std::runtime_error("GetProcessMemoryInfo failed");
        std::cout << cycle << ',' << stage << ',' << info.PrivateUsage / 1024 << ','
                  << info.WorkingSetSize / 1024 << ',' << privatePages * 4 << ',' << ms << ',' << frameMs << '\n';
    };
    std::cout << "cycle,stage,privateKiB,workingSetKiB,privateWsKiB,deviceInitMs,frameReadyMs\n";
    sample(0, "cold");
    std::weak_ptr<D3DDevice> observed;
    for (int i = 1; i <= 15; ++i) {
        const auto start = std::chrono::steady_clock::now();
        auto device = graphics.Acquire();
        const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start);
        if (reuse && i > 1 && observed.lock() != device) return false;
        observed = device;
        std::chrono::steady_clock::time_point frame;
        if (!VerifyLiveWindow(device, &frame)) return false;
        sample(i, "afterSession", elapsed.count(), std::chrono::duration<double, std::milli>(frame - start).count());
        if (reuse) {
            if (!graphics.Park(std::move(device)) || !graphics.ExpireIdle().remainingMs) return false;
        } else {
            device.reset();
            if (!observed.expired()) return false;
        }
        Sleep(500);
        sample(i, reuse ? "parked" : "released");
    }
    if (reuse) {
        Sleep(HostGraphics::ReopenMs);
        if (!graphics.ExpireIdle().released || !observed.expired() || graphics.ExpireIdle().released) return false;
        Sleep(500);
        sample(15, "released");
    }
    HEAP_OPTIMIZE_RESOURCES_INFORMATION info{HEAP_OPTIMIZE_RESOURCES_CURRENT_VERSION, 0};
    if (HeapSetInformation(GetProcessHeap(), HeapOptimizeResources, &info, sizeof(info)))
        sample(15, "heapProbe");
    auto pip = graphics.Acquire();
    std::weak_ptr<D3DDevice> borrowed = pip;
    if (!graphics.Park(std::move(pip)) || &graphics.BorrowForPlugin() != borrowed.lock().get()) return false;
    graphics.DropIdle();
    if (graphics.ExpireIdle().released) return false;
    if (borrowed.expired() || graphics.Acquire() != borrowed.lock()) return false;
    graphics.PluginsStopped();
    return borrowed.expired();
}
}
int wmain(int argc, wchar_t** argv) {
    ::SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    Gdiplus::GdiplusStartupInput input; ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    int result = 0;
    try {
        const bool reuse = argc == 2 && std::wstring_view(argv[1]) == L"--measure-pip-reuse";
        if (reuse || (argc == 2 && std::wstring_view(argv[1]) == L"--measure-pip-lifetime")) {
            result = nskry::MeasurePipLifetime(reuse) ? 0 : 1;
        } else {
            nskry::HostGraphics graphics;
            auto device = graphics.Acquire();
            if (argc == 2 && std::wstring_view(argv[1]) == L"--measure-pip") {
                result = nskry::MeasurePip(device);
            } else {
                std::vector<unsigned long> pixels(32 * 24, 0xff204060UL);
                D3D11_TEXTURE2D_DESC desc{}; desc.Width = 32; desc.Height = 24;
                desc.MipLevels = desc.ArraySize = desc.SampleDesc.Count = 1;
                desc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
                D3D11_SUBRESOURCE_DATA data{pixels.data(), 32 * 4, 0};
                winrt::com_ptr<ID3D11Texture2D> texture;
                winrt::check_hresult(device->Device()->CreateTexture2D(&desc, &data, texture.put()));
                // Test-owned offscreen window: never activate or capture another app.
                nskry::PipWindow window(device, 80, 60, [] {}, {}, {}, {-20000,-20000,-19920,-19940});
                window.RenderFrame(texture.get(), 32, 24);
                if (!nskry::MonitorFrameTestAccess::Empty(window)) result = 1;
                window.Show();
                window.RenderFrame(texture.get(), 32, 24);
                if (!nskry::MonitorFrameTestAccess::Verify(window)) result = 1;
                window.SetAutoHidden(true);
                auto replacement = device->CreateTexture(80, 60);
                window.RenderFrame(replacement.get(), 80, 60);
                if (!nskry::MonitorFrameTestAccess::Verify(window)) result = 1;
                window.SetAutoHidden(false);
                if (!nskry::MonitorFrameTestAccess::VerifyAnnotationToolbar(window)) {
                    std::cerr << "PiP annotation controls must fit inside the visible toolbar\n";
                    result = 1;
                }
                if (!nskry::VerifyLiveWindow(device)) result = 1;
            }
        }
    } catch (const winrt::hresult_error& error) {
        std::cerr << "D3D/window integration failure: " << std::hex << error.code().value << '\n';
        result = 1;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; result = 1;
    }
    Gdiplus::GdiplusShutdown(token);
    winrt::uninit_apartment();
    return result;
}
