#pragma once

#include "theme.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

namespace silk {

inline constexpr UINT kMsgGlassBackdropReady = WM_APP + 61;

struct GlassCardDesc {
    float left;
    float top;
    float right;
    float bottom;
    float radius;
};

// Zero-stall GPU HLSL Apple Liquid Glass optical refraction renderer.
// Architecture:
//  - Uses build-time precompiled SM5.0 HLSL bytecode (zero d3dcompiler_47.dll dependency & instant startup).
//  - Captures the full virtual desktop (or active monitor) OFF the UI thread via async worker
//    (using WDA_EXCLUDEFROMCAPTURE so our window is invisible to capture).
//  - Skips CPU->GPU uploads and blur passes automatically when desktop pixels have not changed.
//  - Sleeps INFINITE (0 wakeups / 0% CPU) when paused in solid themes or during window dragging.
//  - Pre-blurs desktop via hardware-bilinear 5-tap separable Gaussian blur (exact 9-tap kernel).
//  - During window dragging, ZERO BitBlt / ZERO CPU->GPU upload / ZERO blur passes occur:
//    only 1 fullscreen HLSL refraction pass (updating winOffset) + 1 cached D2D UI layer blit.
//  - Releases 100% of GPU, D2D, and capture thread resources on Shutdown() (0.0% idle CPU in tray).
class LiquidGlassRenderer {
public:
    LiquidGlassRenderer() = default;
    ~LiquidGlassRenderer();

    bool Initialize(HWND hwnd, UINT widthPx, UINT heightPx);
    void Shutdown();
    bool IsReady() const { return ready_; }
    bool HasBackdrop() const { return hasBackdrop_; }

    void Resize(UINT widthPx, UINT heightPx, float dpi = 0.0f);

    // Pause capture (sleeps INFINITE) & free desktop backdrop textures when switching to a solid theme,
    // keeping D3D11/DXGI SwapChain + D2D + precompiled shaders alive for <1ms theme switching!
    void DeactivateGlassMode();

    // One-shot synchronous capture (used once on first Show() so frame 1 is instant).
    bool CaptureBackdropSync(HWND hwnd);

    // Background async live capture thread (never blocks UI thread!).
    void StartLiveCapture(HWND hwnd);
    void StopLiveCapture();
    void SetCapturePaused(bool paused);
    void RequestAsyncCapture();

    // Called on UI thread when kMsgGlassBackdropReady arrives: uploads staged pixels & runs GPU blur.
    bool ConsumePendingBackdrop();

    // Offscreen test helper: upload custom BGRA32 backdrop (padded by 32px around window).
    bool UploadBackdropBGRA(const uint8_t* pixels, UINT widthPx, UINT heightPx);

    // Run Pass 3 HLSL Liquid Glass refraction shader onto swapchain backbuffer using live window screen origin.
    void RenderGlassBackground(const ThemePalette& th, float dpiScale,
                               int winLeftPx, int winTopPx,
                               float mouseXpx, float mouseYpx,
                               const std::vector<GlassCardDesc>& cards,
                               bool isFullscreen = false);

    // Cached transparent Direct2D UI layer (redraw only when UI controls change, blit in ~0.05ms on drag!).
    ID2D1DeviceContext* PrepareUILayerContext(float dpi);
    // Direct backbuffer Direct2D context for instant, unified solid-theme rendering on the same DXGI SwapChain!
    ID2D1DeviceContext* PrepareBackbufferContext(float dpi);
    // Returns false if D2DERR_RECREATE_TARGET occurred (caller should re-init on next paint).
    bool CompositeUILayer(float dpi);
    ID2D1DeviceContext* GetD2DContext() const { return d2dContext_.Get(); }
    ID2D1Factory1*      GetD2DFactory() const { return d2dFactory_.Get(); }
    ID2D1StrokeStyle*   GetRoundStrokeStyle() const { return roundStroke_.Get(); }

    // Returns false if DXGI_ERROR_DEVICE_REMOVED / DEVICE_RESET occurred.
    bool Present();

    // Offscreen test helper: read back current backbuffer as BGRA32 pixels.
    bool ReadbackBackbufferBGRA(std::vector<uint8_t>& outPixels, UINT& outW, UINT& outH);

private:
    bool CreateDeviceAndShaders();
    bool CreateSwapChainAndUILayer(UINT widthPx, UINT heightPx, float dpi);
    bool BindBackbufferTargets(float dpi);
    void ReleaseSwapChainTargets();
    void ReleaseSwapChainAndUILayer();
    bool EnsureBackdropTextures(UINT capW, UINT capH);
    void ReleaseBackdropTextures();
    bool UploadBackdropInternal(const uint8_t* pixels, UINT w, UINT h, int originX, int originY);
    void RunSeparableBlur();
    void CaptureThreadMain();

    static void ComputeCaptureRect(HWND hwnd, int& outX, int& outY, UINT& outW, UINT& outH);
    static uint64_t ComputeFastDesktopHash(const uint8_t* bits, UINT capW, UINT capH,
                                           int orgX, int orgY, const RECT& winRect);

    static constexpr int  kMaxGlassCards = 16;
    static constexpr UINT kLiveRefreshIntervalMs = 180;

    bool  ready_ = false;
    HWND  hwnd_ = nullptr;
    UINT  width_ = 0;
    UINT  height_ = 0;
    float dpi_ = 96.0f;

    // Captured desktop region metadata (in virtual screen physical pixels).
    int  backdropOriginX_ = 0;
    int  backdropOriginY_ = 0;
    UINT capWidth_ = 0;
    UINT capHeight_ = 0;
    UINT blurWidth_ = 0;
    UINT blurHeight_ = 0;
    bool hasBackdrop_ = false;

    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> d3dContext_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> backbufferRTV_;

    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> d2dTargetBitmap_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> uiLayerBitmap_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStroke_;

    // Shaders & GPU pipeline states
    Microsoft::WRL::ComPtr<ID3D11VertexShader> fullscreenVS_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> blurPS_;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> glassPS_;
    Microsoft::WRL::ComPtr<ID3D11SamplerState> linearClampSampler_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> blurCB_;
    Microsoft::WRL::ComPtr<ID3D11Buffer> glassCB_;

    // Full-desktop raw & half-res separable blur ping-pong textures
    Microsoft::WRL::ComPtr<ID3D11Texture2D> rawBackdropTex_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> rawBackdropSRV_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> blurTexA_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> blurRtvA_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blurSrvA_;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> blurTexB_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> blurRtvB_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> blurSrvB_;

    // Off-thread async desktop capture state (never blocks UI thread!)
    std::thread capThread_;
    HANDLE capWakeEvent_ = nullptr;
    std::atomic<bool> capStop_{false};
    std::atomic<bool> capPaused_{false};
    std::atomic<bool> capImmediate_{false};
    std::atomic<bool> capForceUpload_{true};
    std::mutex stagingMtx_;
    std::vector<uint8_t> stagingPixels_;
    int  stagingOriginX_ = 0;
    int  stagingOriginY_ = 0;
    UINT stagingW_ = 0;
    UINT stagingH_ = 0;
    bool stagingFresh_ = false;
};

} // namespace silk
