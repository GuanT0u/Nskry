#pragma once

#include <d3d11_4.h>
#include <memory>
#include <dxgi1_6.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

namespace nskry {

/// Owns a D3D11 device + immediate context and exposes a WinRT IDirect3DDevice
/// wrapper required by the WGC frame pool.  Provides helper factories for textures.
class D3DDevice {
public:
    D3DDevice();
    ~D3DDevice() = default;

    D3DDevice(const D3DDevice&)            = delete;
    D3DDevice& operator=(const D3DDevice&) = delete;

    [[nodiscard]] ID3D11Device*        Device()      const { return m_device.get();  }
    [[nodiscard]] ID3D11DeviceContext*  Context()     const { return m_context.get(); }
    [[nodiscard]] ID3D11Multithread*   ContextThreading() const { return m_threading.get(); }
    [[nodiscard]] auto                 WinRTDevice() const { return m_winrtDevice;   }

    /// Create a BGRA texture with the given dimensions and flags.
    [[nodiscard]] winrt::com_ptr<ID3D11Texture2D> CreateTexture(
        UINT width, UINT height,
        D3D11_USAGE usage    = D3D11_USAGE_DEFAULT,
        UINT bindFlags       = 0,
        UINT miscFlags       = 0,
        DXGI_FORMAT format   = DXGI_FORMAT_B8G8R8A8_UNORM) const;

private:
    void InitD3D11();
    void WrapAsWinRT();

    winrt::com_ptr<ID3D11Device>        m_device;
    winrt::com_ptr<ID3D11DeviceContext>  m_context;
    winrt::com_ptr<ID3D11Multithread> m_threading;
    winrt::Windows::Graphics::DirectX::Direct3D11::IDirect3DDevice m_winrtDevice{ nullptr };
};

// UI thread only. PiP sessions own their device. API2 plugins that borrow
// raw pointers also need an owner until plugin shutdown.
class HostGraphics {
public:
    static constexpr UINT ReopenMs = 5000;

    std::shared_ptr<D3DDevice> Acquire() {
        if (m_idle) {
            if (GetTickCount64() < m_deadline && SUCCEEDED(m_idle->Device()->GetDeviceRemovedReason()))
                return std::move(m_idle);
            m_idle.reset();
        }
        auto device = m_current.lock();
        if (!device) {
            device = std::make_shared<D3DDevice>();
            m_current = device;
        }
        return device;
    }
    // Hold the last PiP reference across window destruction without creating
    // a new device or changing the state of an API2 borrower's context.
    std::shared_ptr<D3DDevice> Current() const { return m_current.lock(); }
    bool Park(std::shared_ptr<D3DDevice> device) {
        if (!device || m_pluginDevice || device.use_count() != 1 ||
            FAILED(device->Device()->GetDeviceRemovedReason())) return false;
        device->Context()->ClearState();
        device->Context()->Flush();
        winrt::com_ptr<IDXGIDevice3> dxgi;
        if (SUCCEEDED(device->Device()->QueryInterface(IID_PPV_ARGS(dxgi.put())))) dxgi->Trim();
        m_idle = std::move(device);
        m_deadline = GetTickCount64() + ReopenMs;
        return true;
    }
    // A queued WM_TIMER can outlive the timer it came from. Report the
    // remaining delay so the host can rearm it for the current deadline.
    struct IdleCheck {
        UINT remainingMs{};
        bool released{};
    };
    IdleCheck ExpireIdle() {
        if (!m_idle) return {};
        const auto now = GetTickCount64();
        if (now < m_deadline) return {static_cast<UINT>(m_deadline - now), false};
        m_idle.reset();
        return {0, true};
    }
    void DropIdle() { m_idle.reset(); }
    D3DDevice& BorrowForPlugin() {
        if (!m_pluginDevice) m_pluginDevice = Acquire();
        return *m_pluginDevice;
    }
    void PluginsStopped() { m_pluginDevice.reset(); }

private:
    std::weak_ptr<D3DDevice> m_current;
    std::shared_ptr<D3DDevice> m_idle;
    ULONGLONG m_deadline{};
    std::shared_ptr<D3DDevice> m_pluginDevice;
};

} // namespace nskry
