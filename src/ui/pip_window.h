#pragma once
#include "ui/floating_hover_fade.h"
#include "ui/floating_image_preview.h"
#include "ui/ui_preferences.h"
#include "ui/annotation_toolbar_input.h"


#include "capture/d3d_device.h"
#include "ui/annotation/annotation_engine.h"
#include "ui/image_action.h"
#include "core/monitor_visibility_policy.h"
#include <atomic>
#include "ui/window_visual_style.h"
#include <functional>
#include <mutex>
#include <vector>

namespace nskry {

/// Always-on-top Win32 window that renders captured frames via a DXGI SwapChain.
///
/// The SwapChain is created at the captured content's native resolution;
/// DXGI_SCALING_STRETCH lets DWM scale the output to the actual window size,
/// so the PiP can be freely resized without recreating the swap chain.
///
/// Supports dragging, aspect-ratio locked resizing, right-click context menu,
/// and in-place GPU annotation overlay editing.
class PipWindow {
public:
    PipWindow(std::shared_ptr<D3DDevice> device,
              UINT contentWidth, UINT contentHeight,
              std::function<void()> onCloseRequest,
              AnnotationEngine initialEngine = {},
              ImageActions imageActions = {}, RECT initialScreenRect = {}, ImageEditorCallback editor = {});
    ~PipWindow();

    PipWindow(const PipWindow&)            = delete;
    PipWindow& operator=(const PipWindow&) = delete;

    void Show();

    /// Blit the cropped texture into the swap-chain back buffer, blend annotations if present, and Present.
    /// Safe to call from any thread (internally mutex-protected).
    void RenderFrame(ID3D11Texture2D* croppedTexture, UINT w, UINT h);

    [[nodiscard]] HWND Hwnd() const { return m_hwnd; }
    void SetVisibilityServices(std::function<void()> refresh,
                               std::function<MonitorHideOverride()> get,
                               std::function<void(MonitorHideOverride)> set);
    bool IsProtectedInteraction() const { return m_isEditing || m_menuActive; }
    void SetAutoHidden(bool hidden);
    void SetCaptureStatus(const wchar_t* text, bool waiting = false);
    bool SetVisualSettings(WindowVisualSettings settings);
    void SetHoverFade(const CapturePreferences& settings);
    void SetSourceNavigation(HWND source, bool enabled) { m_sourceWindow = source; m_returnOnDoubleClick = enabled; }
    void PositionAtScreenCorner(int corner, RECT reference);


private:
    FloatingHoverFade m_hoverFade;
    FloatingImagePreview m_imagePreview;
    FloatingPreviewButtons m_previewButtons;
    ToolbarTooltip m_quickTooltip;
    bool ReturnToSource();
    HWND m_sourceWindow{};
    bool m_returnOnDoubleClick{};

    DesktopPalette m_palette = GetDesktopPalette();
    AnnotationToolbarInput m_toolbarInput;
    MosaicStrengthSlider m_mosaicSlider;
    friend struct MonitorFrameTestAccess;
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    static LRESULT CALLBACK ToolbarWndProc(HWND, UINT, WPARAM, LPARAM);
    LRESULT HandleToolbarMessage(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    static LRESULT CALLBACK TextEditSubclassProc(HWND, UINT, WPARAM, LPARAM);

    void CreateSwapChain(UINT w, UINT h);
    void PaintLayeredFrame(HWND window);
    void UseWindowPainter(bool enabled);
    std::atomic_bool m_inlinePreviewVisible{};
    bool m_layerCompatible{};
    ULONGLONG m_lastLayeredPaint{};
    void InitD3DOverlayPipeline();
    void UpdateOverlayFromEngine();
    void BlitAndPresent(ID3D11Texture2D* frameTex, UINT w, UINT h);

    struct FrameHdcGuard {
        HDC     hdc    = nullptr;
        HBITMAP hbmp   = nullptr;
        HGDIOBJ oldBmp = nullptr;
        void*   bits   = nullptr;

        FrameHdcGuard() = default;
        ~FrameHdcGuard() {
            if (hdc) {
                if (oldBmp) ::SelectObject(hdc, oldBmp);
                ::DeleteDC(hdc);
            }
            if (hbmp) ::DeleteObject(hbmp);
        }
        FrameHdcGuard(const FrameHdcGuard&) = delete;
        FrameHdcGuard& operator=(const FrameHdcGuard&) = delete;
        FrameHdcGuard(FrameHdcGuard&& o) noexcept
            : hdc(o.hdc), hbmp(o.hbmp), oldBmp(o.oldBmp), bits(o.bits) {
            o.hdc = nullptr; o.hbmp = nullptr; o.oldBmp = nullptr; o.bits = nullptr;
        }
        FrameHdcGuard& operator=(FrameHdcGuard&& o) noexcept {
            if (this != &o) {
                if (hdc) {
                    if (oldBmp) ::SelectObject(hdc, oldBmp);
                    ::DeleteDC(hdc);
                }
                if (hbmp) ::DeleteObject(hbmp);
                hdc = o.hdc; hbmp = o.hbmp; oldBmp = o.oldBmp; bits = o.bits;
                o.hdc = nullptr; o.hbmp = nullptr; o.oldBmp = nullptr; o.bits = nullptr;
            }
            return *this;
        }
    };
    FrameHdcGuard GetLastFrameHdc();
    bool ReadFrameHdc(ID3D11Texture2D* texture, UINT width, UINT height,
                      winrt::com_ptr<ID3D11Texture2D>& staging, FrameHdcGuard& frame);
    bool PaintScaledFrame(HDC target, RECT client);
    void DrawTexture(ID3D11RenderTargetView* target, ID3D11ShaderResourceView* source,
                     ID3D11BlendState* blend, UINT width, UINT height);

    FrameHdcGuard m_scaledFrame;
    winrt::com_ptr<ID3D11Texture2D> m_scaledTarget, m_scaledStaging;
    winrt::com_ptr<ID3D11RenderTargetView> m_scaledView;
    SIZE m_scaledSize{};
    winrt::com_ptr<ID3D11ShaderResourceView> m_frameView;

    void ShowContextMenu(int screenX, int screenY);
    void EnterEditMode();
    void FinishEdit(bool apply);
    void CommitTextEdit();
    void OpenTextEdit(POINT client, POINT image, std::optional<AnnotationEngine::TextTarget> target = {});
    void CreateQuickActions(HWND parent);
    void LayoutQuickActions();
    void ShowQuickActions(bool show);
    void RunQuickImageAction();
    void RunImageAction(size_t index);
    void OpenStructureEditor();
    bool IsQuickActionPoint(POINT clientPoint) const;

    void CreateToolbarWindow();
    void BuildToolbar(int clientW, int clientH);
    void DrawToolbar(HDC hdc, int clientW, int clientH);

    void OnLButtonDown(int x, int y);
    void OnMouseMove(int x, int y);
    POINT AnnotationPoint(POINT client, RECT viewport) const;
    void OnLButtonUp(int x, int y);

    std::shared_ptr<D3DDevice>      m_device;
    HWND                            m_hwnd{};
    winrt::com_ptr<IDXGISwapChain1> m_swapChain;
    std::mutex                      m_renderMutex;
    UINT                            m_contentW{};
    UINT                            m_contentH{};
    std::function<void()>           m_onClose;
    ImageActions                    m_imageActions;
    ImageEditorCallback             m_editor;
    std::function<void()> m_visibilityRefresh;
    std::function<MonitorHideOverride()> m_getHideOverride;
    std::function<void(MonitorHideOverride)> m_setHideOverride;
    bool m_autoHidden{}, m_menuActive{};
    std::atomic<bool> m_waitingFrame{false};
    HWND m_captureStatus{};
    std::unique_ptr<WindowVisualStyle> m_visualStyle;

    // GPU annotation overlay resources
    winrt::com_ptr<ID3D11Texture2D>          m_overlayTex;
    winrt::com_ptr<ID3D11ShaderResourceView> m_overlaySRV;
    winrt::com_ptr<ID3D11VertexShader>       m_vs;
    winrt::com_ptr<ID3D11PixelShader>        m_ps;
    winrt::com_ptr<ID3D11BlendState>         m_blendState;
    winrt::com_ptr<ID3D11SamplerState>       m_sampler;
    winrt::com_ptr<ID3D11Texture2D>          m_lastFrameTex;
    winrt::com_ptr<ID3D11Texture2D>          m_stagingTex;

    // In-place annotation editing state
    bool             m_isEditing = false;
    AnnotationEngine m_annotationEngine;
    AnnotationEngine m_backupEngine;
    bool             m_isDrawing = false;
    HWND             m_hwndToolbar{};
    HWND             m_quickButtons[4]{};
    bool             m_quickActionsVisible{};
    bool             m_quickActionsOverflow{};
    HWND             m_hTextEdit{};
    POINT            m_textEditPos{};
    std::optional<size_t> m_textEditTarget;
    HFONT            m_font{};
    HFONT            m_quickFont{};

    std::vector<AnnotationToolbarItem> m_toolbarItems;

    static constexpr wchar_t kClassName[] = L"NskryPipWindow";
    static constexpr wchar_t kToolbarClassName[] = L"NskryPipToolbar";
    static inline std::once_flag s_classOnce;
    static inline std::once_flag s_toolbarClassOnce;
};

} // namespace nskry
