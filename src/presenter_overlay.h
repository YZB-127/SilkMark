#pragma once

#include "app_state.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <atomic>
#include <cstdint>
#include <deque>
#include <string>
#include <thread>

namespace silk::presenter {

// Hardware-accelerated DirectComposition + Flip-Model VSync Mouse Spotlight overlay:
// - 0% CPU & 0 MB VRAM when disabled (worker thread & D3D11/DComp pipeline exist ONLY while enabled).
// - Woken in < 1 us directly from WH_MOUSE_LL on cursor move; sleeps INFINITE (0.00% CPU) when stationary!
// - Renders feathered spotlight hole + glowing accent ring in a SINGLE GPU radial-gradient draw call
//   (D2D1_PRIMITIVE_BLEND_COPY) locked to native monitor VSync (60 / 120 / 144 / 165 / 240 Hz).
class SpotlightOverlay {
public:
    explicit SpotlightOverlay(SharedState& state);
    ~SpotlightOverlay();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_.load(std::memory_order_relaxed); }
    void NotifyCursorMoved(int screenX, int screenY);
    void RefreshParams();

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void ThreadMain();

    SharedState& state_;
    HINSTANCE hInstance_ = nullptr;

    std::thread worker_;
    HANDLE wakeEvent_ = nullptr;
    std::atomic<bool> enabled_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> paramsDirty_{true};
    std::atomic<bool> displayChanged_{false};
};

// Apple-style Live KeyCast OSD overlay (installs WH_KEYBOARD_LL ONLY while enabled -> 0 hooks / 0% CPU when off).
// Timer runs ONLY during active pill display & auto-stops once pills fade out (0.00 ms idle CPU).
class KeycastOverlay {
public:
    explicit KeycastOverlay(SharedState& state);
    ~KeycastOverlay();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    void SetEnabled(bool enabled);
    bool IsEnabled() const { return enabled_; }
    void PushDemoKey(const std::wstring& label);

private:
    struct KeyPill {
        std::wstring label;
        int          repeatCount = 1;
        uint64_t     createdTick = 0;
        uint64_t     updatedTick = 0;
        // Cached layout metrics so RenderFrame allocates ZERO IDWriteTextLayout COM objects per tick!
        int          measuredRepeat = -1;
        float        measuredDpi = 0.0f;
        float        cachedWidthPx = 0.0f;
    };

    static LRESULT CALLBACK LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void HandleKeyEvent(uint32_t vk, uint32_t scanCode);
    void PushKeyLabel(const std::wstring& label);
    void RenderFrame();
    void EnsureOverlayWindow();
    void DestroyOverlayWindow();
    void EnsureBackBuffer(int w, int h);
    void EnsureTextFormats(float dpi);

    static KeycastOverlay* s_instance_;

    SharedState& state_;
    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HHOOK kbdHook_ = nullptr;
    bool enabled_ = false;
    bool timerRunning_ = false;

    std::deque<KeyPill> pills_;

    HDC memDC_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    int bufW_ = 0;
    int bufH_ = 0;
    float fmtDpi_ = 0.0f;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcRt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brush_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtKey_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBadge_;
};

} // namespace silk::presenter
