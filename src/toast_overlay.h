#pragma once

#include "app_state.h"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <string>

namespace silk {

// Self-drawn native sleek bottom-right HUD toast popup (no Windows notification / sound).
// Dark glass gradient card + soft layered drop shadow + vector icon badge + subtle slide & fade.
// Click-through, non-activating, and 0.0% CPU when hidden.
class ToastOverlay {
public:
    explicit ToastOverlay(SharedState& state);
    ~ToastOverlay();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    // Show or update the toast immediately (must be called on the UI/tray thread).
    void ShowModeToast(bool followMode);
    void ShowCaptureToast(int widthPx, int heightPx);
    void ShowInfoToast(const std::wstring& title, const std::wstring& sub, uint32_t accentRgb = 0x38BDF8);

private:
    enum class ToastKind : uint8_t {
        FixedMode,
        FollowMode,
        CaptureCopied,
        InfoAccent
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void ShowToastInternal(ToastKind kind, const std::wstring& title, const std::wstring& sub);
    void OnAnimationTick();
    bool RenderToastBitmap(ToastKind kind, const std::wstring& title, const std::wstring& sub,
                           int canvasW, int canvasH, float scale);
    void DrawToastIcon(ID2D1RenderTarget* rt, ToastKind kind, float cx, float cy, float scale,
                       ID2D1Brush* strokeBrush);
    void ApplyLayeredFrame(BYTE alpha, int offsetY);
    void HideImmediate();

    SharedState& state_;
    HWND hwnd_ = nullptr;
    HDC memDC_ = nullptr;
    HBITMAP dibBmp_ = nullptr;
    HGDIOBJ oldBmp_ = nullptr;
    void* dibBits_ = nullptr;
    int bmpWidth_ = 0;
    int bmpHeight_ = 0;
    int basePosX_ = 0;
    int basePosY_ = 0;
    int slideDistPx_ = 10;

    enum class AnimPhase : uint8_t {
        Hidden,
        FadeIn,
        Hold,
        FadeOut
    };

    bool visible_ = false;
    AnimPhase phase_ = AnimPhase::Hidden;
    ULONGLONG showStartTick_ = 0;
    uint32_t customAccentRgb_ = 0x38BDF8;

    // Pre-initialized lightweight Direct2D / DirectWrite / WIC factories (zero lag on trigger).
    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<IWICImagingFactory> wicFactory_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStroke_;
};

} // namespace silk
