#include "pch.h"
#include "capture/capture_session.h"
#include "ui/pip_window.h"
#include <gdiplus.h>
#include <iostream>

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
    static bool Empty(PipWindow& window) { return !window.m_lastFrameTex; }
    static bool HasLiveColor(PipWindow& window) {
        auto frame = window.GetLastFrameHdc();
        return frame.bits && (static_cast<const unsigned long*>(frame.bits)[40 + 30 * 80] & 0xffffffu) == 0x204060u;
    }
};

bool VerifyLiveWindow(const std::shared_ptr<D3DDevice>& device) {
    if (!winrt::Windows::Graphics::Capture::GraphicsCaptureSession::IsSupported()) {
        std::cout << "Windows Graphics Capture unavailable in this session. Live window check skipped.\n";
        return true;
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
        WS_POPUP, work.left + 32, work.top + 32, 160, 120, nullptr, nullptr, module, nullptr);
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
    session.Stop();
    std::cout << "Live WGC window crop to visible monitor: " << hasFrame
              << ", frames acquired=" << session.Stats().acquired << '\n';
    return hasFrame;
}
}
int wmain() {
    winrt::init_apartment(winrt::apartment_type::multi_threaded);
    Gdiplus::GdiplusStartupInput input; ULONG_PTR token{};
    if (Gdiplus::GdiplusStartup(&token, &input, nullptr) != Gdiplus::Ok) return 1;
    int result = 0;
    try {
        auto device = std::make_shared<nskry::D3DDevice>();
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
