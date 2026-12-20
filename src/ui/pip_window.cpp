#include "pch.h"
#include "ui/toolbar_menu.h"
#include "ui/floating_actions.h"
#include <oleacc.h>
#include "ui/ui_preferences.h"
#include "ui/interaction_visuals.h"
#include "ui/pip_window.h"
#include "ui/annotation_toolbar_paint.h"
#include "ui/toolbar_layout.h"
#include <algorithm>
#include <d3dcompiler.h>
#include <windowsx.h>

namespace nskry {

namespace {
constexpr UINT_PTR kPipQuickHideTimer = 0x51B;
constexpr int kPipQuickEditId = 7201;
constexpr int kPipQuickImageActionId = 7202;
constexpr int kPipQuickMinimizeId = 7203;
constexpr int kPipQuickCloseId = 7204;
constexpr UINT kFreshFrameMessage = WM_APP + 52;
}

static const char kPipShaderSource[] = R"(
struct VS_OUT {
    float4 pos : SV_Position;
    float2 uv  : TEXCOORD0;
};
VS_OUT vs_main(uint id : SV_VertexID) {
    VS_OUT output;
    output.uv = float2((id << 1) & 2, id & 2);
    output.pos = float4(output.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}
Texture2D g_tex : register(t0);
SamplerState g_samp : register(s0);
float4 ps_main(VS_OUT input) : SV_Target {
    return g_tex.Sample(g_samp, input.uv);
}
)";

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

PipWindow::PipWindow(
    std::shared_ptr<D3DDevice> device,
    UINT contentWidth, UINT contentHeight,
    std::function<void()> onCloseRequest,
    AnnotationEngine initialEngine,
    ImageActions imageActions,
    RECT initialScreenRect, ImageEditorCallback editor)
    : m_device(std::move(device))
    , m_contentW(contentWidth)
    , m_contentH(contentHeight)
    , m_onClose(std::move(onCloseRequest))
    , m_annotationEngine(std::move(initialEngine))
    , m_imageActions(std::move(imageActions)), m_editor(std::move(editor))
{
    // --- Register main window class (once) ---------------------------------
    std::call_once(s_classOnce, [&] {
        WNDCLASSEXW wc{};
        wc.cbSize        = sizeof(wc);
        wc.style         = CS_DBLCLKS;
        wc.lpfnWndProc   = WndProc;
        wc.hInstance      = ::GetModuleHandleW(nullptr);
        wc.lpszClassName  = kClassName;
        wc.hbrBackground  = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
        wc.hCursor        = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        ::RegisterClassExW(&wc);
    });

    // --- Register toolbar child window class (once) ------------------------
    std::call_once(s_toolbarClassOnce, [&] {
        WNDCLASSEXW twc{};
        twc.cbSize        = sizeof(twc);
        twc.style         = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
        twc.lpfnWndProc   = ToolbarWndProc;
        twc.hInstance      = ::GetModuleHandleW(nullptr);
        twc.lpszClassName  = kToolbarClassName;
        twc.hbrBackground  = static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH));
        twc.hCursor        = ::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
        ::RegisterClassExW(&twc);
    });

    m_font = ::CreateFontW(
        -12, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");

    // --- Calculate initial window size (≈ 400px wide, aspect-preserving) ----
    constexpr int kDefaultWidth = 400;
    const bool useScreenRect = initialScreenRect.right > initialScreenRect.left &&
                               initialScreenRect.bottom > initialScreenRect.top;
    const float aspect = contentHeight ? static_cast<float>(contentWidth) / static_cast<float>(contentHeight) : 1.0f;
    int winW = useScreenRect ? initialScreenRect.right - initialScreenRect.left : kDefaultWidth;
    int winH = useScreenRect ? initialScreenRect.bottom - initialScreenRect.top : static_cast<int>(winW / aspect);
    if (!useScreenRect && winH < 100) {
        winH = 100;
        winW = static_cast<int>(winH * aspect);
    }

    const DWORD style   = WS_POPUP | WS_THICKFRAME | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_APPWINDOW;

    // --- Create the main window --------------------------------------------
    m_hwnd = ::CreateWindowExW(
        exStyle, kClassName, UiText(L"Nscry — Picture in picture", L"Nscry — 画中画"),
        style,
        useScreenRect ? initialScreenRect.left : CW_USEDEFAULT,
        useScreenRect ? initialScreenRect.top : CW_USEDEFAULT,
        winW, winH,
        nullptr, nullptr,
        ::GetModuleHandleW(nullptr),
        this);

    // --- Create DXGI swap chain --------------------------------------------
    CreateSwapChain(contentWidth, contentHeight);

    // --- Initialize D3D overlay pipeline -----------------------------------
    InitD3DOverlayPipeline();

    // --- Render initial annotations if present -----------------------------
    if (!m_annotationEngine.IsEmpty()) {
        UpdateOverlayFromEngine();
    }

    // --- Create toolbar child window (initially hidden) --------------------
    CreateToolbarWindow();
    m_imagePreview.SetVisibilityHandler([this](bool visible) {
        m_inlinePreviewVisible = visible;
        m_previewButtons.Refresh(m_imageActions, m_imagePreview);
        UseWindowPainter(m_hoverFade.IsLayered() || visible);
    });
}

PipWindow::~PipWindow() {
    m_imagePreview.SetVisibilityHandler({});
    m_imagePreview.Clear();
    m_hoverFade.Configure(nullptr, {});
    m_visualStyle.reset();
    CommitTextEdit();
    if (m_font) {
        ::DeleteObject(m_font);
        m_font = nullptr;
    }
    if (m_hwndToolbar) {
        ::DestroyWindow(m_hwndToolbar);
        m_hwndToolbar = nullptr;
    }
    {
        std::lock_guard lk(m_renderMutex);
        m_swapChain = nullptr;
        m_overlaySRV = nullptr;
        m_overlayTex = nullptr;
        m_vs = nullptr;
        m_ps = nullptr;
        m_blendState = nullptr;
        m_sampler = nullptr;
        m_lastFrameTex = nullptr;
        m_stagingTex = nullptr;
    }
    if (m_hwnd) {
        ::DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
    if (m_quickFont) { ::DeleteObject(m_quickFont); m_quickFont = nullptr; }
}

// ---------------------------------------------------------------------------
// Show
// ---------------------------------------------------------------------------

void PipWindow::SetHoverFade(const CapturePreferences& settings) {
    m_hoverFade.Configure(nullptr, {});
    UseWindowPainter(m_inlinePreviewVisible);
    m_hoverFade.Configure(m_hwnd, settings, [this] {
        UseWindowPainter(m_hoverFade.IsLayered() || m_inlinePreviewVisible);
    });
}

void PipWindow::UseWindowPainter(bool enabled) {
    if (enabled != m_layerCompatible) {
        {
            std::lock_guard lock(m_renderMutex);
            if (enabled) {
                // A DXGI HWND swap chain is composed apart from the native
                // layered window. The opt-in path paints into its redirection surface.
                m_swapChain = nullptr;
                m_device->Context()->Flush();
                m_layerCompatible = true;
            } else {
                try {
                    CreateSwapChain(m_contentW, m_contentH);
                    m_layerCompatible = false;
                    m_scaledFrame = {};
                    m_scaledTarget = nullptr;
                    m_scaledStaging = nullptr;
                    m_scaledView = nullptr;
                    m_scaledSize = {};
                    m_frameView = nullptr;
                    if (m_lastFrameTex) BlitAndPresent(m_lastFrameTex.get(), m_contentW, m_contentH);
                } catch (const winrt::hresult_error&) {
                    // Keep the window usable if a driver cannot recreate this swap chain.
                }
            }
        }
        ::InvalidateRect(m_hwnd, nullptr, FALSE);
    }
}

void PipWindow::PaintLayeredFrame(HWND window) {
    PAINTSTRUCT paint{};
    const auto dc = ::BeginPaint(window, &paint);
    RECT client{};
    ::GetClientRect(window, &client);
    if (m_inlinePreviewVisible) {
        ::EndPaint(window, &paint);
        return;
    }
    if (m_annotationEngine.IsEmpty() && PaintScaledFrame(dc, client)) {
        ::EndPaint(window, &paint);
        return;
    }
    auto frame = GetLastFrameHdc();
    if (frame.hdc && frame.hbmp && m_contentW && m_contentH) {
        ::SetStretchBltMode(dc, HALFTONE);
        ::StretchBlt(dc, 0, 0, client.right, client.bottom, frame.hdc, 0, 0, m_contentW, m_contentH, SRCCOPY);
        if (!m_annotationEngine.IsEmpty()) {
            Gdiplus::Graphics graphics(dc);
            graphics.ScaleTransform(float(client.right) / m_contentW, float(client.bottom) / m_contentH);
            m_annotationEngine.Draw(graphics, frame.hdc, 0, 0, m_contentW, m_contentH);
            if (m_isEditing) {
                const int radius = AnnotationEngine::HandleRadius(client, m_contentW, m_contentH, ::GetDpiForWindow(window));
                m_annotationEngine.DrawSelection(graphics, radius);
            }
        }
    } else {
        ::FillRect(dc, &client, static_cast<HBRUSH>(::GetStockObject(BLACK_BRUSH)));
    }
    ::EndPaint(window, &paint);
}

bool PipWindow::ReturnToSource() {
    if (!m_returnOnDoubleClick || !::IsWindow(m_sourceWindow)) return false;
    const HWND root = ::GetAncestor(m_sourceWindow, GA_ROOT);
    if (!root) return false;
    if (::IsIconic(root)) ::ShowWindowAsync(root, SW_RESTORE);
    ::SetForegroundWindow(root);
    return true;
}

void PipWindow::PositionAtScreenCorner(int corner, RECT reference) {
    if (corner < 1 || corner > 4) return;
    MONITORINFO monitor{sizeof(monitor)};
    RECT bounds{};
    if (!::GetMonitorInfoW(::MonitorFromRect(&reference, MONITOR_DEFAULTTONEAREST), &monitor) ||
        !::GetWindowRect(m_hwnd, &bounds)) return;
    const auto& work = monitor.rcWork;
    const int margin = ::MulDiv(12, ::GetDpiForWindow(m_hwnd), 96);
    const int width = (std::min)(bounds.right - bounds.left, work.right - work.left - margin * 2);
    const int height = (std::min)(bounds.bottom - bounds.top, work.bottom - work.top - margin * 2);
    const double scale = (std::min)(double(width) / (bounds.right - bounds.left),
                                    double(height) / (bounds.bottom - bounds.top));
    if (scale <= 0) return;
    const auto w = static_cast<int>((bounds.right - bounds.left) * scale);
    const auto h = static_cast<int>((bounds.bottom - bounds.top) * scale);
    const int x = corner % 2 ? work.left + margin : work.right - margin - w;
    const int y = corner <= 2 ? work.bottom - margin - h : work.top + margin;
    ::SetWindowPos(m_hwnd, nullptr, x, y, w, h, SWP_NOACTIVATE | SWP_NOZORDER);
}

void PipWindow::Show() {
    ::ShowWindow(m_hwnd, SW_SHOWNA);
    ::UpdateWindow(m_hwnd);
    POINT cursor{};
    RECT bounds{};
    if (::GetCursorPos(&cursor) && ::GetWindowRect(m_hwnd, &bounds) && ::PtInRect(&bounds, cursor))
        ShowQuickActions(true);
}

// ---------------------------------------------------------------------------
// D3D11 Overlay Pipeline & Texture Update
// ---------------------------------------------------------------------------

void PipWindow::InitD3DOverlayPipeline() {
    auto dev = m_device->Device();

    winrt::com_ptr<ID3DBlob> vsBlob, psBlob, errBlob;
    if (FAILED(::D3DCompile(kPipShaderSource, sizeof(kPipShaderSource) - 1, nullptr, nullptr, nullptr,
                            "vs_main", "vs_4_0", 0, 0, vsBlob.put(), errBlob.put()))) return;
    if (FAILED(::D3DCompile(kPipShaderSource, sizeof(kPipShaderSource) - 1, nullptr, nullptr, nullptr,
                            "ps_main", "ps_4_0", 0, 0, psBlob.put(), errBlob.put()))) return;

    dev->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, m_vs.put());
    dev->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, m_ps.put());

    // Alpha blend state (premultiplied / standard over blend)
    D3D11_BLEND_DESC bd{};
    bd.RenderTarget[0].BlendEnable           = TRUE;
    bd.RenderTarget[0].SrcBlend              = D3D11_BLEND_SRC_ALPHA;
    bd.RenderTarget[0].DestBlend             = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOp               = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].SrcBlendAlpha         = D3D11_BLEND_ONE;
    bd.RenderTarget[0].DestBlendAlpha        = D3D11_BLEND_INV_SRC_ALPHA;
    bd.RenderTarget[0].BlendOpAlpha          = D3D11_BLEND_OP_ADD;
    bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
    dev->CreateBlendState(&bd, m_blendState.put());

    // Sampler state
    D3D11_SAMPLER_DESC sd{};
    sd.Filter   = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    dev->CreateSamplerState(&sd, m_sampler.put());
}

PipWindow::FrameHdcGuard PipWindow::GetLastFrameHdc() {
    FrameHdcGuard frame;
    std::lock_guard lock(m_renderMutex);
    if (!ReadFrameHdc(m_lastFrameTex.get(), m_contentW, m_contentH, m_stagingTex, frame)) frame = {};
    return frame;
}

bool PipWindow::ReadFrameHdc(ID3D11Texture2D* texture, UINT width, UINT height,
                             winrt::com_ptr<ID3D11Texture2D>& staging, FrameHdcGuard& frame) {
    if (!texture || !width || !height) return false;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    if (staging) {
        D3D11_TEXTURE2D_DESC cached{};
        staging->GetDesc(&cached);
        if (cached.Width != desc.Width || cached.Height != desc.Height || cached.Format != desc.Format)
            staging = nullptr;
    }
    if (!staging) {
        desc.Usage = D3D11_USAGE_STAGING;
        desc.BindFlags = 0;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        desc.MiscFlags = 0;
        if (FAILED(m_device->Device()->CreateTexture2D(&desc, nullptr, staging.put()))) return false;
    }

    if (!frame.bits) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = static_cast<LONG>(width);
        bmi.bmiHeader.biHeight = -static_cast<LONG>(height);
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        frame.hdc = ::CreateCompatibleDC(nullptr);
        if (frame.hdc) {
            frame.hbmp = ::CreateDIBSection(frame.hdc, &bmi, DIB_RGB_COLORS, &frame.bits, nullptr, 0);
            if (frame.hbmp) frame.oldBmp = ::SelectObject(frame.hdc, frame.hbmp);
        }
        if (!frame.bits || !frame.oldBmp || frame.oldBmp == HGDI_ERROR) {
            frame.oldBmp = nullptr;
            frame = {};
            return false;
        }
    }

    ::GdiFlush(); // A previous BitBlt can still be reading the reused DIB.
    auto ctx = m_device->Context();
    ctx->CopyResource(staging.get(), texture);
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(staging.get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;
    auto* destination = static_cast<BYTE*>(frame.bits);
    const auto* source = static_cast<const BYTE*>(mapped.pData);
    const size_t rowBytes = size_t(width) * 4;
    const size_t copyBytes = size_t((std::min)(width, desc.Width)) * 4;
    const UINT rows = (std::min)(height, desc.Height);
    for (UINT row = 0; row < rows; ++row) {
        auto* output = destination + row * rowBytes;
        memcpy(output, source + row * mapped.RowPitch, copyBytes);
        if (copyBytes < rowBytes) memset(output + copyBytes, 0, rowBytes - copyBytes);
    }
    if (rows < height) memset(destination + rows * rowBytes, 0, (height - rows) * rowBytes);
    ctx->Unmap(staging.get(), 0);
    return true;
}

bool PipWindow::PaintScaledFrame(HDC target, RECT client) {
    const SIZE size{client.right, client.bottom};
    if (size.cx <= 0 || size.cy <= 0) return false;
    std::lock_guard lock(m_renderMutex);
    if (!m_lastFrameTex || !m_vs || !m_ps || !m_sampler) return false;
    D3D11_TEXTURE2D_DESC source{};
    m_lastFrameTex->GetDesc(&source);
    // Keep the original canvas and black padding if the capture has shrunk.
    if (source.Width != m_contentW || source.Height != m_contentH) return false;

    auto* readback = m_lastFrameTex.get();
    if (UINT(size.cx) != source.Width || UINT(size.cy) != source.Height) {
        auto* device = m_device->Device();
        if (!m_frameView &&
            FAILED(device->CreateShaderResourceView(m_lastFrameTex.get(), nullptr, m_frameView.put()))) return false;
        if (!m_scaledView || size.cx != m_scaledSize.cx || size.cy != m_scaledSize.cy) {
            m_scaledTarget = nullptr;
            m_scaledView = nullptr;
            auto desc = source;
            desc.Width = size.cx;
            desc.Height = size.cy;
            desc.BindFlags = D3D11_BIND_RENDER_TARGET;
            if (FAILED(device->CreateTexture2D(&desc, nullptr, m_scaledTarget.put())) ||
                FAILED(device->CreateRenderTargetView(m_scaledTarget.get(), nullptr, m_scaledView.put()))) return false;
        }
        DrawTexture(m_scaledView.get(), m_frameView.get(), nullptr, size.cx, size.cy);
        readback = m_scaledTarget.get();
    }
    if (size.cx != m_scaledSize.cx || size.cy != m_scaledSize.cy) {
        m_scaledFrame = {};
        m_scaledSize = size;
    }
    if (!ReadFrameHdc(readback, size.cx, size.cy, m_scaledStaging, m_scaledFrame)) return false;
    return ::BitBlt(target, 0, 0, size.cx, size.cy, m_scaledFrame.hdc, 0, 0, SRCCOPY) != FALSE;
}

void PipWindow::UpdateOverlayFromEngine() {
    if (m_contentW == 0 || m_contentH == 0) return;

    std::vector<uint32_t> pixels;
    if (!m_annotationEngine.IsEmpty()) {
        FrameHdcGuard fg = GetLastFrameHdc();
        RECT client{};
        ::GetClientRect(m_hwnd, &client);
        const int radius = m_isEditing
            ? AnnotationEngine::HandleRadius(client, m_contentW, m_contentH, ::GetDpiForWindow(m_hwnd)) : 0;
        pixels = m_annotationEngine.RenderOverlayRgba(fg.hdc, 0, 0, m_contentW, m_contentH, radius);
    }

    std::lock_guard lk(m_renderMutex);
    if (pixels.empty()) {
        m_overlaySRV = nullptr;
        m_overlayTex = nullptr;
    } else {
        auto dev = m_device->Device();
        if (!m_overlayTex) {
            D3D11_TEXTURE2D_DESC desc{};
            desc.Width            = m_contentW;
            desc.Height           = m_contentH;
            desc.MipLevels        = 1;
            desc.ArraySize        = 1;
            desc.Format           = DXGI_FORMAT_B8G8R8A8_UNORM;
            desc.SampleDesc.Count = 1;
            desc.Usage            = D3D11_USAGE_DEFAULT;
            desc.BindFlags        = D3D11_BIND_SHADER_RESOURCE;

            D3D11_SUBRESOURCE_DATA subData{};
            subData.pSysMem     = pixels.data();
            subData.SysMemPitch = m_contentW * sizeof(uint32_t);

            if (SUCCEEDED(dev->CreateTexture2D(&desc, &subData, m_overlayTex.put()))) {
                dev->CreateShaderResourceView(m_overlayTex.get(), nullptr, m_overlaySRV.put());
            }
        } else {
            m_device->Context()->UpdateSubresource(
                m_overlayTex.get(), 0, nullptr,
                pixels.data(), m_contentW * sizeof(uint32_t), 0);
        }
    }

    // Re-present on last known frame if available
    if (m_layerCompatible) ::InvalidateRect(m_hwnd, nullptr, FALSE);
    else if (m_lastFrameTex) BlitAndPresent(m_lastFrameTex.get(), m_contentW, m_contentH);
}

void PipWindow::BlitAndPresent(ID3D11Texture2D* frameTex, UINT w, UINT h) {
    if (!m_swapChain || !frameTex) return;

    // Get back buffer
    winrt::com_ptr<ID3D11Texture2D> backBuf;
    if (FAILED(m_swapChain->GetBuffer(0, __uuidof(ID3D11Texture2D), backBuf.put_void()))) return;

    D3D11_TEXTURE2D_DESC bbDesc{};
    backBuf->GetDesc(&bbDesc);
    D3D11_TEXTURE2D_DESC sourceDesc{};
    frameTex->GetDesc(&sourceDesc);
    w = (std::min)(w, sourceDesc.Width);
    h = (std::min)(h, sourceDesc.Height);
    if (!w || !h) return;

    if (bbDesc.Width == sourceDesc.Width && bbDesc.Height == sourceDesc.Height &&
        bbDesc.Width == w && bbDesc.Height == h) {
        m_device->Context()->CopyResource(backBuf.get(), frameTex);
    } else {
        if (w < bbDesc.Width || h < bbDesc.Height) {
            winrt::com_ptr<ID3D11RenderTargetView> clearView;
            if (FAILED(m_device->Device()->CreateRenderTargetView(backBuf.get(), nullptr, clearView.put()))) return;
            constexpr float black[4] = {0, 0, 0, 1};
            m_device->Context()->ClearRenderTargetView(clearView.get(), black);
        }
        D3D11_BOX box{ 0, 0, 0, (std::min)(w, bbDesc.Width), (std::min)(h, bbDesc.Height), 1 };
        m_device->Context()->CopySubresourceRegion(backBuf.get(), 0, 0, 0, 0, frameTex, 0, &box);
    }

    // Blend annotation overlay on top if present.
    if (m_overlaySRV && m_vs && m_ps) {
        winrt::com_ptr<ID3D11RenderTargetView> rtv;
        if (SUCCEEDED(m_device->Device()->CreateRenderTargetView(backBuf.get(), nullptr, rtv.put())))
            DrawTexture(rtv.get(), m_overlaySRV.get(), m_blendState.get(), bbDesc.Width, bbDesc.Height);
    }
    m_swapChain->Present(1, 0);
}

void PipWindow::DrawTexture(ID3D11RenderTargetView* target, ID3D11ShaderResourceView* source,
                            ID3D11BlendState* blend, UINT width, UINT height) {
    struct ContextGuard {
        ID3D11Multithread* threading;
        explicit ContextGuard(ID3D11Multithread* value) : threading(value) { threading->Enter(); }
        ~ContextGuard() { threading->Leave(); }
    } guard(m_device->ContextThreading());
    auto* ctx = m_device->Context();
    ctx->OMSetRenderTargets(1, &target, nullptr);
    ctx->OMSetBlendState(blend, nullptr, 0xffffffff);
    const D3D11_VIEWPORT viewport{0, 0, float(width), float(height), 0, 1};
    ctx->RSSetViewports(1, &viewport);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(m_vs.get(), nullptr, 0);
    ctx->PSSetShader(m_ps.get(), nullptr, 0);
    ctx->PSSetShaderResources(0, 1, &source);
    auto* sampler = m_sampler.get();
    ctx->PSSetSamplers(0, 1, &sampler);
    ctx->Draw(3, 0);
    ID3D11ShaderResourceView* nullSource{};
    ctx->PSSetShaderResources(0, 1, &nullSource);
    ctx->OMSetRenderTargets(0, nullptr, nullptr);
}

// Called from the capture session's frame callback.

void PipWindow::RenderFrame(ID3D11Texture2D* croppedTexture, UINT w, UINT h) {
    std::lock_guard lk(m_renderMutex);
    if ((!m_swapChain && !m_layerCompatible) || !::IsWindowVisible(m_hwnd) || ::IsIconic(m_hwnd)) return;
    if (m_waitingFrame.exchange(false)) ::PostMessageW(m_hwnd, kFreshFrameMessage, 0, 0);

    // Cache latest frame
    if (m_lastFrameTex) {
        D3D11_TEXTURE2D_DESC cached{}, input{};
        m_lastFrameTex->GetDesc(&cached); croppedTexture->GetDesc(&input);
        if (cached.Width != input.Width || cached.Height != input.Height) {
            m_lastFrameTex = nullptr;
            m_frameView = nullptr;
        }
    }
    if (!m_lastFrameTex) {
        D3D11_TEXTURE2D_DESC d{};
        croppedTexture->GetDesc(&d);
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        d.Usage     = D3D11_USAGE_DEFAULT;
        m_device->Device()->CreateTexture2D(&d, nullptr, m_lastFrameTex.put());
    }
    if (m_lastFrameTex) {
        m_device->Context()->CopyResource(m_lastFrameTex.get(), croppedTexture);
    }

    if (m_layerCompatible) {
        const auto now = ::GetTickCount64();
        if (!m_inlinePreviewVisible && now - m_lastLayeredPaint >= 15) {
            m_lastLayeredPaint = now;
            ::InvalidateRect(m_hwnd, nullptr, FALSE);
        }
    } else BlitAndPresent(croppedTexture, w, h);
}

// ---------------------------------------------------------------------------
// Swap chain (DXGI 1.2+ FLIP_DISCARD with STRETCH scaling)
// ---------------------------------------------------------------------------

void PipWindow::CreateSwapChain(UINT w, UINT h) {
    auto dxgiDev = m_device->Device();

    winrt::com_ptr<IDXGIDevice2> dxgi;
    winrt::check_hresult(dxgiDev->QueryInterface(
        __uuidof(IDXGIDevice2), dxgi.put_void()));

    winrt::com_ptr<IDXGIAdapter> adapter;
    winrt::check_hresult(dxgi->GetAdapter(adapter.put()));

    winrt::com_ptr<IDXGIFactory2> factory;
    winrt::check_hresult(adapter->GetParent(
        __uuidof(IDXGIFactory2), factory.put_void()));

    DXGI_SWAP_CHAIN_DESC1 desc{};
    desc.Width              = w;
    desc.Height             = h;
    desc.Format             = DXGI_FORMAT_B8G8R8A8_UNORM;
    desc.SampleDesc.Count   = 1;
    desc.BufferUsage        = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    desc.BufferCount        = 2;
    desc.SwapEffect         = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    desc.Scaling            = DXGI_SCALING_STRETCH;   // DWM handles resize
    desc.AlphaMode          = DXGI_ALPHA_MODE_IGNORE;

    winrt::check_hresult(factory->CreateSwapChainForHwnd(
        m_device->Device(), m_hwnd,
        &desc, nullptr, nullptr,
        m_swapChain.put()));

    // Disable Alt+Enter fullscreen toggle
    factory->MakeWindowAssociation(m_hwnd, DXGI_MWA_NO_ALT_ENTER);
}

// ---------------------------------------------------------------------------
// WndProc dispatch
// ---------------------------------------------------------------------------

LRESULT CALLBACK PipWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        auto* created = static_cast<PipWindow*>(cs->lpCreateParams);
        created->m_hwnd = hwnd;
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(created));
    }
    auto self = reinterpret_cast<PipWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->HandleMessage(hwnd, msg, wp, lp);
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PipWindow::HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_DRAWITEM:
        if (lp) {
            const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
            if (PaintFloatingAction(item, m_quickButtons, m_palette) ||
                m_previewButtons.Paint(item, m_imageActions, m_palette)) return TRUE;
        }
        break;

    case WM_GETOBJECT:
        if (m_isEditing && static_cast<LONG>(lp) == OBJID_CLIENT)
            return m_toolbarInput.GetObject(hwnd, wp, lp);
        break;
    case ToolbarAccessibility::InvokeMessage:
    case ToolbarAccessibility::FocusMessage:
        if (m_isEditing) m_toolbarInput.HandleObjectAction(hwnd, m_hwndToolbar, msg, wp, lp);
        return 0;

    case WM_NSKRY_REFRESH_UI:
    case WM_SETTINGCHANGE:
    case WM_SYSCOLORCHANGE:
        m_palette = GetDesktopPalette();
        ::SetWindowTextW(hwnd, UiText(L"Nscry — Picture in picture", L"Nscry — 画中画"));
        if (m_isEditing && m_hwndToolbar) {
            RECT bounds{}; ::GetClientRect(hwnd, &bounds);
            BuildToolbar(bounds.right, bounds.bottom);
            ::InvalidateRect(m_hwndToolbar, nullptr, FALSE);
        }
        ::InvalidateRect(hwnd, nullptr, TRUE);
        return 0;
    case WM_ENTERSIZEMOVE: if (m_visualStyle) m_visualStyle->BeginSizeMove(); break;
    case WM_EXITSIZEMOVE: if (m_visualStyle) m_visualStyle->EndSizeMove(); break;
    case WM_DPICHANGED:
        LayoutQuickActions();
        if (m_visualStyle) m_visualStyle->Sync();
        break;
    case WM_PAINT:
        if (m_layerCompatible) { PaintLayeredFrame(hwnd); return 0; }
        break;
    case WM_CTLCOLORSTATIC:
        if (reinterpret_cast<HWND>(lp) == m_captureStatus) {
            const auto dc = reinterpret_cast<HDC>(wp);
            ::SetTextColor(dc, m_palette.text);
            ::SetBkColor(dc, m_palette.panel);
            return reinterpret_cast<LRESULT>(desktop_style::detail::Brush(dc, m_palette.panel));
        }
        break;
    case kFreshFrameMessage:
        if (!m_waitingFrame.load() && m_captureStatus) ::ShowWindow(m_captureStatus, SW_HIDE);
        return 0;
    case WM_CREATE:
        {
            const COLORREF noBorder = DWMWA_COLOR_NONE;
            ::DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &noBorder, sizeof(noBorder));
        }
        CreateQuickActions(hwnd);
        m_captureStatus = ::CreateWindowExW(0, L"STATIC", L"", WS_CHILD | SS_CENTER,
            0, 0, 120, 22, hwnd, nullptr, ::GetModuleHandleW(nullptr), nullptr);
        return 0;

    case WM_NCHITTEST: {
        POINT point{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        RECT window{}; ::GetWindowRect(hwnd, &window);
        if (!m_isEditing && !m_quickActionsVisible && !::IsIconic(hwnd) && ::PtInRect(&window, point))
            ShowQuickActions(true);
        const int border = (std::max)(6, ::GetSystemMetricsForDpi(SM_CXSIZEFRAME, ::GetDpiForWindow(hwnd)));
        const bool left = point.x < window.left + border;
        const bool right = point.x >= window.right - border;
        const bool top = point.y < window.top + border;
        const bool bottom = point.y >= window.bottom - border;
        if (top && left) return HTTOPLEFT;
        if (top && right) return HTTOPRIGHT;
        if (bottom && left) return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left) return HTLEFT;
        if (right) return HTRIGHT;
        if (top) return HTTOP;
        if (bottom) return HTBOTTOM;
        POINT clientPoint = point; ::ScreenToClient(hwnd, &clientPoint);
        if (IsQuickActionPoint(clientPoint) || m_isEditing) return HTCLIENT;
        return HTCAPTION;
    }

    case WM_NCCALCSIZE:
        return 0; // Remove the system frame while retaining custom resize hit targets.

    case WM_NCACTIVATE:
        return TRUE;

    case WM_NCPAINT:
        return 0;

    case WM_SIZING: {
        if (m_contentH == 0) break;
        // Free resize for edge drags
        if (wp == WMSZ_LEFT || wp == WMSZ_RIGHT || wp == WMSZ_TOP || wp == WMSZ_BOTTOM) {
            return TRUE;
        }

        // Corner drag — lock aspect ratio
        RECT* r = reinterpret_cast<RECT*>(lp);
        const int bw = 0;
        const int bh = 0;

        float aspect = static_cast<float>(m_contentW) / static_cast<float>(m_contentH);

        int proposedCW = (r->right - r->left) - bw;
        int proposedCH = (r->bottom - r->top) - bh;
        if (proposedCW < 1) proposedCW = 1;
        if (proposedCH < 1) proposedCH = 1;

        int cwFromH = static_cast<int>(proposedCH * aspect);
        int chFromW = static_cast<int>(proposedCW / aspect);

        int finalCW, finalCH;
        if (cwFromH > proposedCW) {
            finalCW = proposedCW;
            finalCH = chFromW;
        } else {
            finalCW = cwFromH;
            finalCH = proposedCH;
        }

        finalCW = (std::max)(1, finalCW);
        finalCH = (std::max)(1, finalCH);
        bool anchorRight  = (wp == WMSZ_TOPLEFT  || wp == WMSZ_BOTTOMLEFT);
        bool anchorBottom = (wp == WMSZ_TOPLEFT  || wp == WMSZ_TOPRIGHT);

        if (anchorRight) r->left   = r->right  - finalCW - bw;
        else             r->right  = r->left   + finalCW + bw;

        if (anchorBottom) r->top   = r->bottom - finalCH - bh;
        else              r->bottom = r->top   + finalCH + bh;

        return TRUE;
    }

    case WM_GETMINMAXINFO: {
        auto* limits = reinterpret_cast<MINMAXINFO*>(lp);
        if (limits) {
            limits->ptMinTrackSize.x = 1;
            limits->ptMinTrackSize.y = 1;
        }
        return 0;
    }

    case WM_NCRBUTTONUP:
        if (wp == HTCAPTION) {
            POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
            ShowContextMenu(pt.x, pt.y);
            return 0;
        }
        break;

    case WM_NCLBUTTONDBLCLK:
        if (wp == HTCAPTION) {
            if (!ReturnToSource()) EnterEditMode();
            return 0;
        }
        break;

    case WM_CONTEXTMENU: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        if (pt.x == -1 && pt.y == -1) {
            RECT rc{}; ::GetWindowRect(hwnd, &rc);
            pt = { rc.left + 20, rc.top + 20 };
        }
        ShowContextMenu(pt.x, pt.y);
        return 0;
    }

    case WM_RBUTTONUP: {
        if (m_isEditing) {
            if (m_annotationEngine.GetTool() != ToolType::None) {
                m_annotationEngine.SetTool(ToolType::None);
                RECT rc{}; ::GetClientRect(hwnd, &rc);
                BuildToolbar(rc.right, rc.bottom);
                UpdateOverlayFromEngine();
            } else {
                FinishEdit(false);
            }
            return 0;
        }
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        ::ClientToScreen(hwnd, &pt);
        ShowContextMenu(pt.x, pt.y);
        return 0;
    }

    case WM_LBUTTONDBLCLK:
        if (!m_isEditing) {
            if (!ReturnToSource()) EnterEditMode();
            return 0;
        } else {
            const POINT client{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            RECT viewport{};
            ::GetClientRect(hwnd, &viewport);
            CommitTextEdit();
            const int tolerance = AnnotationEngine::HandleRadius(viewport, m_contentW, m_contentH, ::GetDpiForWindow(hwnd));
            if (auto text = m_annotationEngine.SelectTextAt(AnnotationPoint(client, viewport), tolerance / 2)) {
                const auto origin = text->position;
                OpenTextEdit({::MulDiv(origin.x, viewport.right, m_contentW), ::MulDiv(origin.y, viewport.bottom, m_contentH)},
                             origin, std::move(text));
                UpdateOverlayFromEngine();
                return 0;
            }
            OnLButtonDown(client.x, client.y);
            return 0;
        }

    case WM_LBUTTONDOWN:
        if (m_isEditing) {
            OnLButtonDown(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        }
        break;

    case WM_MOUSEMOVE:
        if (m_isEditing) {
            OnMouseMove(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        }
        ShowQuickActions(true);
        break;

    case WM_NCMOUSEMOVE:
        if (!m_isEditing) ShowQuickActions(true);
        break;

    case WM_CANCELMODE:
    case WM_CAPTURECHANGED:
        if (m_isDrawing) {
            m_isDrawing = false;
            m_annotationEngine.CancelPointer();
            UpdateOverlayFromEngine();
        }
        break;
    case WM_LBUTTONUP:
        if (m_isEditing) {
            OnLButtonUp(GET_X_LPARAM(lp), GET_Y_LPARAM(lp));
            return 0;
        }
        break;

    case WM_SETCURSOR:
        if (m_isEditing && reinterpret_cast<HWND>(wp) == hwnd && LOWORD(lp) == HTCLIENT) {
            POINT pt;
            ::GetCursorPos(&pt);
            ::ScreenToClient(hwnd, &pt);
            RECT rc{}; ::GetClientRect(hwnd, &rc);
            if (::PtInRect(&rc, pt)) {
                const int tolerance = AnnotationEngine::HandleRadius(rc, m_contentW, m_contentH, ::GetDpiForWindow(hwnd));
                const auto cursor = m_annotationEngine.PointerCursor(AnnotationPoint(pt, rc), tolerance, ::GetKeyState(VK_MENU) < 0);
                ::SetCursor(cursor ? cursor : ::LoadCursorW(nullptr, IDC_ARROW));
                return TRUE;
            }
        }
        break;

    case WM_WINDOWPOSCHANGED: {
        if (m_visualStyle) m_visualStyle->Sync();
        if (m_visibilityRefresh) m_visibilityRefresh();
        auto pos = reinterpret_cast<WINDOWPOS*>(lp);
        if (m_isEditing && m_hwndToolbar) {
            if (!(pos->flags & SWP_NOMOVE) || !(pos->flags & SWP_NOSIZE)) {
                if (m_hTextEdit && !(pos->flags & SWP_NOMOVE)) {
                    CommitTextEdit();
                }
                RECT rc{}; ::GetClientRect(hwnd, &rc);
                BuildToolbar(rc.right, rc.bottom);
                if (m_annotationEngine.HasSelection()) UpdateOverlayFromEngine();
            }
        }
        break;
    }

    case WM_SHOWWINDOW: {
        if (m_hwndToolbar) {
            if (!wp) {
                ::ShowWindow(m_hwndToolbar, SW_HIDE);
            } else if (m_isEditing) {
                ::ShowWindow(m_hwndToolbar, SW_SHOWNOACTIVATE);
            }
        }
        break;
    }

    case WM_KEYUP: case WM_SYSKEYUP:
        if (m_isDrawing && HandleShapeConstraintKey(m_annotationEngine, UINT(wp), false)) {
            UpdateOverlayFromEngine();
            return 0;
        }
        break;

    case WM_KEYDOWN:case WM_SYSKEYDOWN:
        if (!m_isEditing && IsFloatingContextKey(wp))
            return ::SendMessageW(hwnd, WM_CONTEXTMENU, reinterpret_cast<WPARAM>(hwnd), -1);
        if (m_isEditing) {
            if (!m_hTextEdit && IsAnnotationDeleteKey(msg, wp) && m_annotationEngine.DeleteSelected()) {
                UpdateOverlayFromEngine();
                return 0;
            }
            if (m_isDrawing && HandleShapeConstraintKey(m_annotationEngine, UINT(wp), true)) {
                UpdateOverlayFromEngine();
                return 0;
            }
            if (Shortcut(L"core.cancel",UINT(wp))) {
                if (m_annotationEngine.GetTool() != ToolType::None) {
                    CommitTextEdit();
                    m_annotationEngine.SetTool(ToolType::None);
                    RECT rc{}; ::GetClientRect(hwnd, &rc);
                    BuildToolbar(rc.right, rc.bottom);
                    UpdateOverlayFromEngine();
                } else {
                    FinishEdit(false);
                }
                return 0;
            }
            {
                if (Shortcut(L"core.undo",UINT(wp))) {
                    CommitTextEdit();
                    m_annotationEngine.Undo();
                    UpdateOverlayFromEngine();
                    return 0;
                }
                if (Shortcut(L"core.redo",UINT(wp))) {
                    CommitTextEdit();
                    m_annotationEngine.Redo();
                    UpdateOverlayFromEngine();
                    return 0;
                }
            }
            if (msg == WM_KEYDOWN && !m_hTextEdit && m_toolbarInput.Press(hwnd, m_hwndToolbar, wp))
                return 0;
        }
        break;

    case WM_COMMAND:
        if (LOWORD(wp) >= FloatingPreviewButtons::CommandBase && LOWORD(wp) < FloatingPreviewButtons::CommandBase + 64) {
            const size_t index = LOWORD(wp) - FloatingPreviewButtons::CommandBase;
            if (index < m_imageActions.size() && m_imageActions[index].preview) RunImageAction(index);
            return 0;
        }
        switch (LOWORD(wp)) {
        case kPipQuickEditId: EnterEditMode(); return 0;
        case kPipQuickImageActionId: RunQuickImageAction(); return 0;
        case kPipQuickMinimizeId: ShowQuickActions(false); ::ShowWindow(hwnd, SW_MINIMIZE); return 0;
        case kPipQuickCloseId: if (m_onClose) m_onClose(); return 0;
        default: break;
        }
        if (HIWORD(wp) == EN_KILLFOCUS && reinterpret_cast<HWND>(lp) == m_hTextEdit) {
            CommitTextEdit();
            return 0;
        }
        break;

    case WM_SIZE: {
        RECT rc{}; ::GetClientRect(hwnd, &rc);
        if (m_isEditing) {
            BuildToolbar(rc.right, rc.bottom);
        }
        m_imagePreview.Layout(rc);
        LayoutQuickActions();
        return 0;
    }

    case WM_TIMER:
        if (wp == kPipQuickHideTimer && m_quickActionsVisible && !m_isEditing) {
            POINT cursor{};
            RECT window{};
            ::GetCursorPos(&cursor);
            ::GetWindowRect(hwnd, &window);
            if (!::PtInRect(&window, cursor)) ShowQuickActions(false);
            return 0;
        }
        break;

    case WM_CLOSE:
        FinishEdit(false);
        if (m_onClose) m_onClose();
        return 0;

    case WM_DESTROY:
        m_toolbarInput.Clear();
        m_visualStyle.reset();
        m_hwnd = nullptr;
        return 0;
    }

    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

// ---------------------------------------------------------------------------
// Context Menu
// ---------------------------------------------------------------------------

void PipWindow::ShowContextMenu(int screenX, int screenY) {
    m_menuActive = true; if (m_visibilityRefresh) m_visibilityRefresh();
    m_quickTooltip.Hide();
    ToolbarMenu menu(::GetDpiForWindow(m_hwnd));
    menu.Add(301, UiText(L"Edit annotations", L"编辑标注"));
    if (m_editor) menu.Add(303, UiText(L"Crop or cut strips in current frame", L"裁剪或切除当前帧的区段"));
    if (!m_imageActions.empty()) {
        menu.Separator();
        for (size_t index = 0; index < m_imageActions.size() && index < 100; ++index) {
            const auto& action = m_imageActions[index];
            menu.Add(320 + static_cast<UINT>(index), action.label, m_imagePreview.ShowsAction(action));
        }
    }
    if (m_getHideOverride && m_setHideOverride) {
        menu.Separator();
        const auto selected = m_getHideOverride();
        const wchar_t* labels[] = {
            UiText(L"Auto-hide · Follow settings", L"自动隐藏 · 跟随设置"),
            UiText(L"Auto-hide · On for this window", L"自动隐藏 · 此窗口开启"),
            UiText(L"Auto-hide · Off for this window", L"自动隐藏 · 此窗口关闭")
        };
        for (int i = 0; i < 3; ++i) menu.Add(310 + i, labels[i], static_cast<int>(selected) == i);
    }
    menu.Separator();
    menu.Add(308, UiText(L"Minimize", L"最小化"));
    menu.Add(302, UiText(L"Close", L"关闭"));
    ::SetForegroundWindow(m_hwnd);
    const int cmd = menu.ShowAtScreen(m_hwnd, {screenX, screenY, screenX + 1, screenY + 1});
    m_menuActive = false;
    if (cmd >= 310 && cmd <= 312 && m_setHideOverride) m_setHideOverride(static_cast<MonitorHideOverride>(cmd - 310));
    if (m_visibilityRefresh) m_visibilityRefresh();

    switch (cmd) {
    case 301: EnterEditMode(); break;
    case 308: ShowQuickActions(false); ::ShowWindow(m_hwnd, SW_MINIMIZE); break;
    case 302: if (m_onClose) m_onClose(); break;
    case 303: OpenStructureEditor(); break;
    default:
        if (cmd >= 320 && cmd < 320 + static_cast<int>(m_imageActions.size())) {
            RunImageAction(cmd - 320);
        }
        break;
    }
}

void PipWindow::SetVisibilityServices(std::function<void()> refresh,
    std::function<MonitorHideOverride()> get, std::function<void(MonitorHideOverride)> set) {
    m_visibilityRefresh = std::move(refresh); m_getHideOverride = std::move(get); m_setHideOverride = std::move(set);
}
void PipWindow::SetAutoHidden(bool hidden) {
    if (m_autoHidden == hidden) return;
    m_autoHidden = hidden;
    if (hidden) { ShowQuickActions(false); if (m_hwndToolbar) ::ShowWindow(m_hwndToolbar, SW_HIDE); }
    if (!::IsIconic(m_hwnd)) ::ShowWindow(m_hwnd, hidden ? SW_HIDE : SW_SHOWNOACTIVATE);
}
void PipWindow::SetCaptureStatus(const wchar_t* text, bool waiting) {
    m_waitingFrame.store(waiting);
    if (!m_captureStatus) return;
    RECT client{}; ::GetClientRect(m_hwnd, &client);
    ::SetWindowTextW(m_captureStatus, text);
    ::SetWindowPos(m_captureStatus, HWND_TOP, 0, (std::max)(0L, client.bottom - 24), client.right, 24,
                   SWP_NOACTIVATE | (text && *text ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
}
bool PipWindow::SetVisualSettings(WindowVisualSettings settings) {
    RelayCoreButtons(m_hwnd);
    if (!m_hwnd) return false;
    if (!m_visualStyle) m_visualStyle = std::make_unique<WindowVisualStyle>(m_hwnd);
    return m_visualStyle->SetSettings(settings);
}

void PipWindow::OpenStructureEditor() {
    if (!m_editor) return;
    FrameHdcGuard frame = GetLastFrameHdc();
    if (!frame.hbmp) return;
    if (frame.oldBmp) { ::SelectObject(frame.hdc, frame.oldBmp); frame.oldBmp = nullptr; }
    HBITMAP bitmap = frame.hbmp; frame.hbmp = nullptr;
    m_editor(bitmap, static_cast<int>(m_contentW), static_cast<int>(m_contentH));
}

// ---------------------------------------------------------------------------
// In-place Annotation Editing
// ---------------------------------------------------------------------------

void PipWindow::EnterEditMode() {
    m_imagePreview.Clear();
    ShowQuickActions(false);
    m_isEditing = true;
    if (m_visibilityRefresh) m_visibilityRefresh();
    m_backupEngine = m_annotationEngine.Clone();
    m_annotationEngine.SetTool(ToolType::Pen);

    RECT rc{}; ::GetClientRect(m_hwnd, &rc);
    BuildToolbar(rc.right, rc.bottom);
    ::ShowWindow(m_hwndToolbar, SW_SHOWNOACTIVATE);
    ::InvalidateRect(m_hwndToolbar, nullptr, FALSE);
    ::UpdateWindow(m_hwndToolbar);
}

void PipWindow::CreateQuickActions(HWND parent) {
    m_quickFont = ::CreateFontW(-::MulDiv(16, ::GetDpiForWindow(parent), 96), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    const wchar_t* labels[] = {UiText(L"Edit", L"编辑"), UiText(L"More actions", L"更多操作"),
                               UiText(L"Minimize", L"最小化"), UiText(L"Close", L"关闭")};
    const int ids[] = { kPipQuickEditId, kPipQuickImageActionId, kPipQuickMinimizeId, kPipQuickCloseId };
    for (size_t index = 0; index < 4; ++index) {
        m_quickButtons[index] = ::CreateWindowExW(WS_EX_LAYERED, L"BUTTON", labels[index],
            WS_CHILD | BS_OWNERDRAW, 0, 0, 16, 14, parent,
            reinterpret_cast<HMENU>(static_cast<INT_PTR>(ids[index])), ::GetModuleHandleW(nullptr), nullptr);
        if (!m_quickButtons[index])
            m_quickButtons[index] = ::CreateWindowExW(0, L"BUTTON", labels[index],
                WS_CHILD | BS_OWNERDRAW, 0, 0, 16, 14, parent,
                reinterpret_cast<HMENU>(static_cast<INT_PTR>(ids[index])), ::GetModuleHandleW(nullptr), nullptr);
        if (m_quickButtons[index]) {
            if ((::GetWindowLongPtrW(m_quickButtons[index], GWL_EXSTYLE) & WS_EX_LAYERED) != 0 &&
                !::SetLayeredWindowAttributes(m_quickButtons[index], 0, DesktopHighContrast() ? 255 : 235, LWA_ALPHA))
                ::SetWindowLongPtrW(m_quickButtons[index], GWL_EXSTYLE, 0);
            if (m_quickFont) ::SendMessageW(m_quickButtons[index], WM_SETFONT, reinterpret_cast<WPARAM>(m_quickFont), TRUE);
            m_quickTooltip.Add(parent, m_quickButtons[index], {}, labels[index], true);
        }
    }
    m_previewButtons.Create(parent, m_imageActions);
    LayoutQuickActions();
}

void PipWindow::LayoutQuickActions() {
    if (m_quickActionsVisible) ShowQuickActions(true);
}

bool PipWindow::IsQuickActionPoint(POINT clientPoint) const {
    if (m_previewButtons.Contains(clientPoint, m_hwnd)) return true;
    for (HWND button : m_quickButtons) {
        if (!button || !::IsWindowVisible(button)) continue;
        RECT rect{}; ::GetWindowRect(button, &rect);
        ::MapWindowPoints(HWND_DESKTOP, m_hwnd, reinterpret_cast<POINT*>(&rect), 2);
        if (::PtInRect(&rect, clientPoint)) return true;
    }
    return false;
}

void PipWindow::ShowQuickActions(bool show) {
    const auto layout = show && !m_isEditing
        ? LayoutFloatingActions(m_hwnd, m_quickButtons, !m_imageActions.empty(), m_previewButtons)
        : FloatingActionLayout::Hidden;
    m_quickActionsOverflow = layout == FloatingActionLayout::Overflow;
    ShowFloatingActions(m_quickButtons, m_previewButtons, layout, !m_imageActions.empty());
    const bool visible = layout != FloatingActionLayout::Hidden;
    if (m_quickActionsVisible == visible) return;
    m_quickActionsVisible = visible;
    if (visible) ::SetTimer(m_hwnd, kPipQuickHideTimer, 120, nullptr);
    else if (m_hwnd) ::KillTimer(m_hwnd, kPipQuickHideTimer);
}

void PipWindow::RunQuickImageAction() {
    RECT anchor{};
    ::GetWindowRect(m_quickButtons[1], &anchor);
    m_quickTooltip.Hide();
    if (m_quickActionsOverflow) {
        ShowContextMenu(anchor.left, anchor.bottom);
        return;
    }
    const auto index = ChooseImageAction(m_hwnd, m_imageActions, anchor);
    if (index) RunImageAction(*index);
}

void PipWindow::RunImageAction(size_t index) {
    if (index >= m_imageActions.size()) return;
    const auto& action = m_imageActions[index];
    if (m_imagePreview.HasAction(action)) { m_imagePreview.Clear(); return; }
    if (!action.invoke && !action.preview) return;
    FrameHdcGuard frame = GetLastFrameHdc();
    if (!frame.hbmp) {
        ::MessageBoxW(m_hwnd, UiText(L"Waiting for the first frame. Try again shortly.", L"正在等待首帧，请稍后重试。"),
                      L"Nscry — Image action", MB_OK | MB_ICONINFORMATION);
        return;
    }
    // Other callers need the selected frame DC for annotation rendering, but
    // the OCR plug-in reads its bitmap with GetDIBits, which requires deselection.
    if (frame.hdc && frame.oldBmp && frame.oldBmp != HGDI_ERROR) {
        ::SelectObject(frame.hdc, frame.oldBmp);
        frame.oldBmp = nullptr;
    }
    RECT region{};
    ::GetWindowRect(m_hwnd, &region);
    if (action.preview) {
        RECT client{};
        ::GetClientRect(m_hwnd, &client);
        m_imagePreview.Toggle(action, m_hwnd, client, frame.hbmp, region);
    } else action.invoke(frame.hbmp, static_cast<int>(m_contentW), static_cast<int>(m_contentH), region, m_hwnd);
}

void PipWindow::FinishEdit(bool apply) {
    CommitTextEdit();

    if (!apply) {
        m_annotationEngine.RestoreFrom(m_backupEngine);
    }

    m_annotationEngine.ClearSelection();
    m_annotationEngine.SetTool(ToolType::None);
    m_isEditing = false;
    m_mosaicSlider.Hide();
    m_toolbarInput.Clear();
    if (m_visibilityRefresh) m_visibilityRefresh();
    if (m_hwndToolbar) {
        ::ShowWindow(m_hwndToolbar, SW_HIDE);
    }
    UpdateOverlayFromEngine();
}

static WNDPROC s_origPipEditProc = nullptr;
LRESULT CALLBACK PipWindow::TextEditSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto pip = reinterpret_cast<PipWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_GETDLGCODE) {
        return DLGC_WANTALLKEYS;
    }
    if (msg == WM_KEYDOWN || msg==WM_SYSKEYDOWN) {
        if (Shortcut(L"core.text.accept",UINT(wp))) {
            if (pip) pip->CommitTextEdit();
            return 0;
        }
        if (Shortcut(L"core.text.cancel",UINT(wp))) {
            HWND h = hwnd;
            ::DestroyWindow(h);
            return 0;
        }
    } else if (msg == WM_KILLFOCUS) {
        if (pip) pip->CommitTextEdit();
        return 0;
    }
    return ::CallWindowProcW(s_origPipEditProc, hwnd, msg, wp, lp);
}

void PipWindow::CommitTextEdit() {
    if (!m_hTextEdit) return;

    HWND hEdit = m_hTextEdit;
    m_hTextEdit = nullptr;

    int len = ::GetWindowTextLengthW(hEdit);
    if (len > 0) {
        std::vector<wchar_t> buf(len + 1);
        ::GetWindowTextW(hEdit, buf.data(), len + 1);
        m_annotationEngine.CommitText(m_textEditPos, m_textEditTarget, buf.data());
        UpdateOverlayFromEngine();
    }

    ::DestroyWindow(hEdit);
}

POINT PipWindow::AnnotationPoint(POINT client, RECT viewport) const {
    return {::MulDiv(client.x, m_contentW, (std::max)(1L, viewport.right)),
            ::MulDiv(client.y, m_contentH, (std::max)(1L, viewport.bottom))};
}

void PipWindow::OnLButtonDown(int x, int y) {
    CommitTextEdit();
    RECT viewport{};
    ::GetClientRect(m_hwnd, &viewport);
    if (::IsRectEmpty(&viewport)) return;
    const POINT image = AnnotationPoint({x, y}, viewport);
    const int tolerance = AnnotationEngine::HandleRadius(viewport, m_contentW, m_contentH, ::GetDpiForWindow(m_hwnd));
    if (m_annotationEngine.BeginPointerEdit(image, tolerance, ::GetKeyState(VK_MENU) < 0)) {
        m_isDrawing = true;
        ::SetCapture(m_hwnd);
        ::SetCursor(m_annotationEngine.PointerCursor(image, 0));
    } else if (m_annotationEngine.GetTool() == ToolType::Text) {
        OpenTextEdit({x, y}, image);
    } else if (m_annotationEngine.GetTool() != ToolType::None) {
        m_isDrawing = true;
        BeginAnnotation(m_annotationEngine, image);
        ::SetCapture(m_hwnd);
    }
    UpdateOverlayFromEngine();
}

void PipWindow::OpenTextEdit(POINT client, POINT image, std::optional<AnnotationEngine::TextTarget> target) {
    m_textEditPos = image;
    m_textEditTarget = target ? std::optional{target->index} : std::nullopt;
    POINT screen = client;
    ::ClientToScreen(m_hwnd, &screen);

    const int width = target ? 220 : 140;
    MONITORINFO monitor{sizeof(monitor)};
    if (::GetMonitorInfoW(::MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
        screen.x = std::clamp(screen.x, monitor.rcWork.left,
                              (std::max)(monitor.rcWork.left, monitor.rcWork.right - width));
        screen.y = std::clamp(screen.y, monitor.rcWork.top,
                              (std::max)(monitor.rcWork.top, monitor.rcWork.bottom - 26));
    }
    m_hTextEdit = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW, L"EDIT", target ? target->text.c_str() : L"",
        WS_POPUP | WS_VISIBLE | WS_BORDER | ES_AUTOHSCROLL,
        screen.x, screen.y, width, 26, m_hwnd, nullptr, ::GetModuleHandleW(nullptr), nullptr);
    if (!m_hTextEdit) return;
    ::SetWindowLongPtrW(m_hTextEdit, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    s_origPipEditProc = reinterpret_cast<WNDPROC>(::SetWindowLongPtrW(
        m_hTextEdit, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(TextEditSubclassProc)));
    ::SendMessageW(m_hTextEdit, WM_SETFONT, reinterpret_cast<WPARAM>(m_font), TRUE);
    if (target) ::SendMessageW(m_hTextEdit, EM_SETSEL, 0, -1);
    ::SetActiveWindow(m_hTextEdit);
    ::SetFocus(m_hTextEdit);
}

void PipWindow::OnMouseMove(int x, int y) {
    if (!m_isDrawing) return;
    RECT viewport{};
    ::GetClientRect(m_hwnd, &viewport);
    if (::IsRectEmpty(&viewport)) return;
    const auto image = AnnotationPoint({x, y}, viewport);
    m_annotationEngine.OnMouseMove(image, ShapeConstraintHeld());
    if (const auto cursor = m_annotationEngine.PointerCursor(image, 0)) ::SetCursor(cursor);
    UpdateOverlayFromEngine();
}

void PipWindow::OnLButtonUp(int x, int y) {
    if (!m_isDrawing) return;
    m_isDrawing = false;
    RECT viewport{};
    ::GetClientRect(m_hwnd, &viewport);
    if (::IsRectEmpty(&viewport)) m_annotationEngine.CancelPointer();
    else m_annotationEngine.OnMouseUp(AnnotationPoint({x, y}, viewport), ShapeConstraintHeld());
    ::ReleaseCapture();
    UpdateOverlayFromEngine();
}

// ---------------------------------------------------------------------------
// Toolbar Child Window
// ---------------------------------------------------------------------------

void PipWindow::CreateToolbarWindow() {
    m_hwndToolbar = ::CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kToolbarClassName, L"",
        WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 100, 30,
        m_hwnd, nullptr,
        ::GetModuleHandleW(nullptr),
        this);
}

LRESULT CALLBACK PipWindow::ToolbarWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_NCCREATE) {
        auto cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
    }
    auto self = reinterpret_cast<PipWindow*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (self) return self->HandleToolbarMessage(hwnd, msg, wp, lp);
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PipWindow::HandleToolbarMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
    case WM_HSCROLL:
        if (m_mosaicSlider.Read(lp, m_annotationEngine)) return 0;
        break;
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = ::BeginPaint(hwnd, &ps);

        RECT rc{}; ::GetClientRect(hwnd, &rc);
        int w = rc.right;
        int h = rc.bottom;

        HDC hdcMem = ::CreateCompatibleDC(hdc);
        HBITMAP hbmp = ::CreateCompatibleBitmap(hdc, w, h);
        HGDIOBJ oldBmp = ::SelectObject(hdcMem, hbmp);

        DrawToolbar(hdcMem, w, h);

        ::BitBlt(hdc, 0, 0, w, h, hdcMem, 0, 0, SRCCOPY);

        ::SelectObject(hdcMem, oldBmp);
        ::DeleteObject(hbmp);
        ::DeleteDC(hdcMem);

        ::EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_LBUTTONDBLCLK:
        return HandleToolbarMessage(hwnd, WM_LBUTTONDOWN, wp, lp);

    case WM_SETCURSOR: {
        POINT pt;
        ::GetCursorPos(&pt);
        ::ScreenToClient(hwnd, &pt);
        for (const auto& item : m_toolbarItems) {
            if (!item.IsSeparator() && ::PtInRect(&item.rect, pt)) {
                ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32649))); // IDC_HAND
                return TRUE;
            }
        }
        ::SetCursor(::LoadCursorW(nullptr, MAKEINTRESOURCEW(32512))); // IDC_ARROW
        return TRUE;
    }

    case WM_MOUSEMOVE: {
        int x = GET_X_LPARAM(lp);
        int y = GET_Y_LPARAM(lp);
        POINT pt{ x, y };

        TRACKMOUSEEVENT tme{ sizeof(tme), TME_LEAVE, hwnd, 0 };
        ::TrackMouseEvent(&tme);

        bool needRepaint = false;
        for (auto& item : m_toolbarItems) {
            if (item.IsSeparator()) continue;
            bool inside = ::PtInRect(&item.rect, pt);
            if (inside != item.hovered) {
                item.hovered = inside;
                needRepaint = true;
            }
        }
        if (needRepaint) ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOUSELEAVE: {
        bool needRepaint = false;
        for (auto& item : m_toolbarItems) {
            if (item.hovered) {
                item.hovered = false;
                needRepaint = true;
            }
        }
        if (needRepaint) ::InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_LBUTTONDOWN: {
        POINT pt{ GET_X_LPARAM(lp), GET_Y_LPARAM(lp) };
        for (const auto& item : m_toolbarItems) {
            if (item.IsSeparator()) continue;
            if (::PtInRect(&item.rect, pt)) {
                CommitTextEdit();

                if (item.action == AnnotationAction::Done) { FinishEdit(true);  return 0; } // Done
                if (item.action == AnnotationAction::Cancel) { FinishEdit(false); return 0; } // Cancel
                if (item.action == AnnotationAction::Undo) { m_annotationEngine.Undo(); UpdateOverlayFromEngine(); return 0; }
                if (item.action == AnnotationAction::Redo) { m_annotationEngine.Redo(); UpdateOverlayFromEngine(); return 0; }

                if (item.action == AnnotationAction::MosaicStrength) {
                    m_mosaicSlider.Focus();
                    return 0;
                }

                const auto previousTool = m_annotationEngine.GetTool();
                if (item.ApplySetting(m_annotationEngine)) {
                    RECT rc{};
                    ::GetClientRect(m_hwnd, &rc);
                    BuildToolbar(rc.right, rc.bottom);
                    if (m_annotationEngine.GetTool() != previousTool) UpdateOverlayFromEngine();
                    return 0;
                }
            }
        }
        return 0;
    }
    }
    return ::DefWindowProcW(hwnd, msg, wp, lp);
}

void PipWindow::BuildToolbar(int clientW, int clientH) {
    size_t mainCount = 0;
    m_toolbarItems = BuildAnnotationToolbarItems(m_annotationEngine, false, mainCount);
    const UINT windowDpi = ::GetDpiForWindow(m_hwnd);
    const UINT dpi = windowDpi ? windowDpi : 96;
    const auto dip = [dpi](int value) { return ::MulDiv(value, dpi, 96); };
    const auto widths = MeasureAnnotationToolbarItems(m_hwnd, m_font, m_toolbarItems, dpi);
    const int margin = dip(4);
    POINT origin{};
    ::ClientToScreen(m_hwnd, &origin);
    const HMONITOR monitor = ::MonitorFromWindow(m_hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO info{sizeof(info)};
    const bool hasWorkArea = ::GetMonitorInfoW(monitor, &info) != FALSE;

    int preferredWidth = 0;
    int rowWidth = 0;
    for (size_t i = 0; i < widths.size(); ++i) {
        if (i == mainCount) rowWidth = 0;
        rowWidth += widths[i] + margin;
        preferredWidth = (std::max)(preferredWidth, rowWidth + margin);
    }
    const int toolbarWidth = hasWorkArea
        ? (std::min)(preferredWidth, (std::max)(1, static_cast<int>(info.rcWork.right - info.rcWork.left) - 2 * margin))
        : preferredWidth;
    // Lay out at the top of a synthetic viewport so wrapped rows determine the popup height.
    const int maximumHeight = dip(36) * static_cast<int>(widths.size()) + 2 * margin;
    const auto layout = LayoutSelectionToolbar(widths, {0, 0, toolbarWidth, 0},
        {0, 0, toolbarWidth, maximumHeight}, mainCount, dpi);
    for (size_t i = 0; i < layout.size(); ++i) m_toolbarItems[i].rect = layout[i];
    const int toolbarHeight = layout.back().bottom + margin;

    int x = origin.x + (clientW - toolbarWidth) / 2;
    int y = (std::max)(origin.y + margin, origin.y + clientH - toolbarHeight - dip(10));
    if (hasWorkArea) {
        x = std::clamp(x, static_cast<int>(info.rcWork.left) + margin,
                      (std::max)(static_cast<int>(info.rcWork.left) + margin,
                                 static_cast<int>(info.rcWork.right) - margin - toolbarWidth));
        y = std::clamp(y, static_cast<int>(info.rcWork.top) + margin,
                      (std::max)(static_cast<int>(info.rcWork.top) + margin,
                                 static_cast<int>(info.rcWork.bottom) - margin - toolbarHeight));
    }
    if (m_hwndToolbar) {
        ::SetWindowPos(m_hwndToolbar, HWND_TOPMOST, x, y, toolbarWidth, toolbarHeight,
                       SWP_NOACTIVATE | (m_isEditing ? SWP_SHOWWINDOW : SWP_HIDEWINDOW));
    }

    if (m_hwndToolbar) {
        ::InvalidateRect(m_hwndToolbar, nullptr, FALSE);
        ::UpdateWindow(m_hwndToolbar);
    }
    if (m_isEditing && m_hwndToolbar) {
        m_toolbarInput.Update(m_hwnd, m_hwndToolbar, m_toolbarItems);
        if (m_annotationEngine.GetTool() == ToolType::Mosaic)
            m_mosaicSlider.Update(m_hwndToolbar, m_hwnd, m_toolbarItems.back().rect, dpi, m_annotationEngine);
        else
            m_mosaicSlider.Hide();
    }
}

void PipWindow::DrawToolbar(HDC hdc, int clientW, int clientH) {
    RECT bounds{0, 0, clientW, clientH};
    ::SetDCBrushColor(hdc, m_palette.window);
    ::FillRect(hdc, &bounds, static_cast<HBRUSH>(::GetStockObject(DC_BRUSH)));
    const UINT dpi = ::GetDpiForWindow(m_hwnd);
    PaintAnnotationToolbar(hdc, m_toolbarItems, m_font, dpi ? dpi : 96, m_palette);
    m_toolbarInput.DrawFocus(hdc);
}

} // namespace nskry
