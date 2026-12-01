#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <vector>

namespace silk::snap {

// Cropped image payload passed to the DeepSeek translator (in-memory only, zero files saved).
struct CropPayload {
    int width = 0;
    int height = 0;
    RECT screenRect{};               // Selection rectangle in virtual screen coordinates
    std::vector<uint8_t> bgraPixels; // Tightly packed top-down BGRA32 (stride = width * 4)
};

// Interactive ultra-low-memory fullscreen screenshot overlay.
// - Uses single-copy DIBSection + Direct2D Software DCRenderTarget (zero D3D11/DXGI driver overhead!).
// - Releases left mouse button -> DOES NOT finish capture; pops up floating [捕获] & [翻译] options
//   at the top-right of the mouse cursor.
// - [捕获]: copies cropped region strictly to Windows Clipboard (CF_DIB, zero disk files).
// - [翻译]: delivers in-memory CropPayload for DeepSeek Flash 1017 translation & frees fullscreen buffer.
// - Fully decoupled from SilkMark's SharedState for plug-and-play future integration.
class CaptureOverlay {
public:
    struct Callbacks {
        std::function<void(int width, int height)> onCaptured;
        std::function<void(CropPayload&& payload)> onPin;
        std::function<void(CropPayload&& payload)> onOcr;
        std::function<void(CropPayload&& payload)> onTranslate;
        std::function<void()> onCancelled;
        std::function<void(HWND overlayHwnd)> onOpenSettings;
    };

    CaptureOverlay() = default;
    ~CaptureOverlay();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    bool StartCapture(Callbacks callbacks, int themeIndex = -1);
    void CancelCapture(bool notifyCallback = true);
    bool IsActive() const { return active_; }

    // Reusable zero-disk CF_DIB clipboard writer (used by both CaptureOverlay and TranslationPopup).
    static bool CopyBgraToClipboard(HWND ownerHwnd, const uint8_t* bgraTopDown,
                                    int width, int height, int strideBytes);

private:
    enum class Mode : uint8_t {
        Idle,
        Dragging,
        Selected,
        MovingSelection
    };

    enum class HoverTarget : uint8_t {
        None,
        BtnCapture,
        BtnPin,
        BtnOcr,
        BtnTranslate,
        BtnSettings
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnPaint(HDC targetHdc);
    void UpdateLayout(float dpiScale);
    HoverTarget HitTest(float x, float y) const;
    RECT GetNormalizedSelection() const;
    bool ExtractCropPayload(CropPayload& outPayload) const;
    void ExecuteCapture();
    void ExecutePin();
    void ExecuteOcr();
    void ExecuteTranslate();
    void ReleaseResources();
    void CloseOverlayInternal();
    void DrawCursorCoordPill(float fw, float fh, float dpiScale, const D2D1_RECT_F* avoidRect);
    void DrawActionBar(float dpiScale);

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HCURSOR hCursorCross_ = nullptr;
    HCURSOR hCursorArrow_ = nullptr;
    HCURSOR hCursorHand_  = nullptr;
    HCURSOR hCursorMove_  = nullptr;

    bool active_ = false;
    int themeIndex_ = -1; // -1 = classic dark sky, 0..5 = synced SilkMark ThemePalette
    Mode mode_ = Mode::Idle;
    HoverTarget hover_ = HoverTarget::None;
    Callbacks callbacks_{};

    int vLeft_ = 0;
    int vTop_ = 0;
    int vWidth_ = 0;
    int vHeight_ = 0;

    POINT startPt_{};
    POINT curPt_{};
    POINT mousePt_{};
    POINT menuAnchor_{};

    RECT moveOrigRect_{};
    POINT moveGrabPt_{};

    D2D1_RECT_F barRect_{};
    D2D1_RECT_F captureBtnRect_{};
    D2D1_RECT_F pinBtnRect_{};
    D2D1_RECT_F ocrBtnRect_{};
    D2D1_RECT_F translateBtnRect_{};
    D2D1_RECT_F settingsBtnRect_{};
    bool hasActionBar_ = false;
    bool hasSettingsBtn_ = false;

    // Single-copy frozen desktop DIB + pre-baked dimmed DIB (eliminates full-screen software alpha blend per mouse move!).
    HDC     screenMemDC_  = nullptr;
    HBITMAP screenBmp_    = nullptr;
    HGDIOBJ screenOldBmp_ = nullptr;
    uint8_t* screenBits_  = nullptr;

    HDC     dimMemDC_     = nullptr;
    HBITMAP dimBmp_       = nullptr;
    HGDIOBJ dimOldBmp_    = nullptr;

    // Double-buffered back surface for flicker-free Direct2D DC rendering.
    HDC     backDC_     = nullptr;
    HBITMAP backBmp_    = nullptr;
    HGDIOBJ backOldBmp_ = nullptr;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcRt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> scratchBrush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStroke_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> badgeFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> coordFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> actionFmt_;
};

} // namespace silk::snap
