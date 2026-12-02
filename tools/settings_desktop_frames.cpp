#include <windows.h>
#include <tlhelp32.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <winrt/base.h>
#include <cstdint>
#include <cstdio>
#include <cwchar>

namespace {
long long Qpc() {
    LARGE_INTEGER value{};
    QueryPerformanceCounter(&value);
    return value.QuadPart;
}

bool IsSettings(DWORD owner, DWORD core) {
    if (!owner || owner == core) return false;
    const auto handle = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (handle == INVALID_HANDLE_VALUE) return false;
    winrt::handle snapshot(handle);
    PROCESSENTRY32W entry{sizeof(entry)};
    if (!Process32FirstW(snapshot.get(), &entry)) return false;
    do {
        if (entry.th32ProcessID == owner)
            return entry.th32ParentProcessID == core && !_wcsicmp(entry.szExeFile, L"Nskry.Settings.exe");
    } while (Process32NextW(snapshot.get(), &entry));
    return false;
}

bool ClientOnOutput(HWND window, const RECT& output, RECT& client) {
    if (!GetClientRect(window, &client) || client.right < 200 || client.bottom < 160) return false;
    POINT origin{};
    if (!ClientToScreen(window, &origin)) return false;
    OffsetRect(&client, origin.x, origin.y);
    return client.left >= output.left && client.top >= output.top &&
           client.right <= output.right && client.bottom <= output.bottom;
}

int Capture(DWORD core, HWND main) {
    winrt::com_ptr<IDXGIFactory1> factory;
    winrt::check_hresult(CreateDXGIFactory1(__uuidof(IDXGIFactory1), factory.put_void()));
    winrt::com_ptr<IDXGIOutput1> output;
    winrt::com_ptr<IDXGIAdapter1> adapter;
    DXGI_OUTPUT_DESC description{};
    const HMONITOR primary = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    for (UINT a = 0; !output; ++a) {
        winrt::check_hresult(factory->EnumAdapters1(a, adapter.put()));
        for (UINT o = 0; !output; ++o) {
            winrt::com_ptr<IDXGIOutput> candidate;
            const auto result = adapter->EnumOutputs(o, candidate.put());
            if (result == DXGI_ERROR_NOT_FOUND) break;
            winrt::check_hresult(result);
            winrt::check_hresult(candidate->GetDesc(&description));
            if (description.Monitor == primary) output = candidate.as<IDXGIOutput1>();
        }
        if (!output) adapter = nullptr;
    }
    if (description.Rotation != DXGI_MODE_ROTATION_IDENTITY) return 3;
    winrt::com_ptr<ID3D11Device> device;
    winrt::com_ptr<ID3D11DeviceContext> context;
    winrt::check_hresult(D3D11CreateDevice(adapter.get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, 0, nullptr, 0,
                                          D3D11_SDK_VERSION, device.put(), nullptr, context.put()));
    winrt::com_ptr<IDXGIOutputDuplication> duplication;
    winrt::check_hresult(output->DuplicateOutput(device.get(), duplication.put()));
    LARGE_INTEGER frequency{};
    QueryPerformanceFrequency(&frequency);
    {
        DXGI_OUTDUPL_FRAME_INFO frame{};
        winrt::com_ptr<IDXGIResource> image;
        if (SUCCEEDED(duplication->AcquireNextFrame(200, &frame, image.put()))) duplication->ReleaseFrame();
    }
    const auto request = Qpc();
    if (!PostMessageW(main, WM_APP + 0x6f0, 0x4e534b, 0)) return 4;
    std::puts("RequestQpc,FrameQpc,QpcFrequency,FrameMs,OwnerPid,Accumulated,Hash,NonUniform");
    const auto& desktop = description.DesktopCoordinates;
    winrt::com_ptr<ID3D11Texture2D> staging;
    DWORD cachedOwner = 0;
    bool owned = false;
    HWND settings = nullptr;
    while (Qpc() - request < 2 * frequency.QuadPart) {
        DXGI_OUTDUPL_FRAME_INFO frame{};
        winrt::com_ptr<IDXGIResource> image;
        const auto result = duplication->AcquireNextFrame(25, &frame, image.put());
        if (result == DXGI_ERROR_WAIT_TIMEOUT) continue;
        winrt::check_hresult(result);
        struct Release {
            IDXGIOutputDuplication* value;
            ~Release() { value->ReleaseFrame(); }
        } release{duplication.get()};
        if (frame.LastPresentTime.QuadPart < request || frame.ProtectedContentMaskedOut) continue;
        const auto foreground = GetForegroundWindow();
        DWORD owner = 0;
        GetWindowThreadProcessId(foreground, &owner);
        if (owner != cachedOwner) {
            cachedOwner = owner;
            owned = IsSettings(owner, core);
        }
        const double milliseconds = 1000.0 * (frame.LastPresentTime.QuadPart - request) / frequency.QuadPart;
        uint64_t hash = 0;
        bool nonuniform = false;
        RECT client{};
        if (owned && ClientOnOutput(foreground, desktop, client)) {
            settings = foreground;
            const auto texture = image.as<ID3D11Texture2D>();
            if (!staging) {
                D3D11_TEXTURE2D_DESC desc{};
                texture->GetDesc(&desc);
                if (desc.Format != DXGI_FORMAT_B8G8R8A8_UNORM ||
                    desc.Width != UINT(desktop.right - desktop.left) ||
                    desc.Height != UINT(desktop.bottom - desktop.top))
                    return 5;
                desc.Usage = D3D11_USAGE_STAGING;
                desc.BindFlags = 0;
                desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
                desc.MiscFlags = 0;
                winrt::check_hresult(device->CreateTexture2D(&desc, nullptr, staging.put()));
            }
            context->CopyResource(staging.get(), texture.get());
            D3D11_MAPPED_SUBRESOURCE mapped{};
            winrt::check_hresult(context->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped));
            auto* pixels = static_cast<const uint8_t*>(mapped.pData);
            hash = 14695981039346656037ULL;
            uint32_t first = 0;
            for (int row = 1; row <= 9; ++row) {
                for (int col = 1; col <= 13; ++col) {
                    const auto x = client.left - desktop.left + (client.right - client.left) * col / 14;
                    const auto y = client.top - desktop.top + (client.bottom - client.top) * row / 10;
                    const auto px = pixels + y * mapped.RowPitch + 4 * x;
                    const auto rgb = (uint32_t(px[0]) | uint32_t(px[1]) << 8 | uint32_t(px[2]) << 16) & 0xF8F8F8;
                    if (row == 1 && col == 1) first = rgb;
                    nonuniform |= rgb != first;
                    hash = (hash ^ rgb) * 1099511628211ULL;
                }
            }
            context->Unmap(staging.get(), 0);
        }
        std::printf("%lld,%lld,%lld,%.5f,%lu,%u,%llu,%d\n", request, frame.LastPresentTime.QuadPart, frequency.QuadPart,
                    milliseconds, owned ? owner : 0, frame.AccumulatedFrames, hash, int(nonuniform));
    }
    if (settings) PostMessageW(settings, WM_CLOSE, 0, 0);
    return settings ? 0 : 6;
}
}

int wmain(int argc, wchar_t** argv) {
    if (argc != 3) return 2;
    if (!SetThreadDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2)) return 3;
    const auto core = std::wcstoul(argv[1], nullptr, 10);
    const auto main = reinterpret_cast<HWND>(std::wcstoull(argv[2], nullptr, 10));
    DWORD owner = 0;
    GetWindowThreadProcessId(main, &owner);
    if (!core || core != owner) return 2;
    try {
        return Capture(core, main);
    } catch (const winrt::hresult_error& error) {
        std::fwprintf(stderr, L"Desktop Duplication failed: 0x%08X %ls\n", unsigned(error.code().value),
                      error.message().c_str());
        return 1;
    }
}
