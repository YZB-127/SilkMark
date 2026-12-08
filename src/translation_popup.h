#pragma once

#include "capture_overlay.h"
#include "deepseek_translator.h"
#include "rich_math_renderer.h"
#include "snap_config.h"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>

namespace silk::snap {

// Ultra-lightweight native Direct2D Software DC + DirectWrite + DWM Rounded floating translation card.
// - Zero D3D11/DXGI GPU driver overhead (~8-12 MB total RAM, 0.00 ms idle CPU).
// - Streams DeepSeek Flash 1017 tokens in real time with pulsing indicator & latency badge.
// - Always-on-top pin toggle, draggable header, mouse-wheel scroll, dynamic height, one-click copy.
class TranslationPopup {
public:
    struct Callbacks {
        std::function<void()> onRecapture;
        std::function<void()> onClosed;
        std::function<void(bool stealth)> onStealthToggled;
        std::function<void(const std::wstring& text)> onSpeakToggle;
        std::function<bool()> isSpeaking;
    };

    TranslationPopup() = default;
    ~TranslationPopup();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    void ShowAndTranslate(CropPayload&& payload, DeepSeekConfig cfg, Callbacks callbacks, int themeIndex = -1,
                          bool stealth = false, std::wstring customTitle = {}, std::wstring customUserPrompt = {});
    void ShowAndAsk(CropPayload&& payload, DeepSeekConfig cfg, Callbacks callbacks, int themeIndex = -1,
                    bool stealth = false);
    void ShowPreview(DeepSeekConfig cfg, Callbacks callbacks, int themeIndex = -1, bool stealth = false);
    void SetThemeIndex(int themeIndex); // -1 = classic dark, 0..5 = synced SilkMark theme
    void SetStealthMode(bool stealth);  // WDA_EXCLUDEFROMCAPTURE toggle (invisible to screen share/OBS)
    void RefreshSpeakState();
    void Close(bool notifyCallback = true);
    bool IsOpen() const { return hwnd_ != nullptr; }

private:
    enum class Status : uint8_t {
        Translating,
        Done,
        Error,
        MissingApiKey
    };

    enum class HitId : uint8_t {
        None,
        HeaderDrag,
        BtnFontDec,
        BtnFontReset,
        BtnFontInc,
        BtnSpeak,
        BtnWide,
        BtnStealth,
        BtnPin,
        BtnSettings,
        BtnClose,
        BtnCopyText,
        BtnCopyMd,
        BtnCopyImage,
        BtnRecapture,
        BtnDeepExplain,
        BtnRetry,
        BtnConfigInline
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnPaint(HDC targetHdc);
    void EnsureBackBuffer(int w, int h);
    void RebuildBodyFont();
    void AdjustFontSize(float newSize, bool saveConfig = true);
    void ToggleWideMode();
    void TriggerDeepExplain();
    int ComputePreferredWidth() const;
    int ComputeMaxHeight() const;
    RichMathTheme BuildRichTheme(bool isErrorState) const;
    void UpdateLayoutAndText(bool keepWindowSize = false);
    void StartTranslationJob();
    void CopyTextToClipboard(bool rawMarkdown);
    void CopyImageToClipboard();
    void OpenSettingsAndMaybeRetry();
    void HandleStreamDelta();
    void HandleStreamFinished();
    void ReleaseRenderResources();
    void PositionNearRect(const RECT& targetRect, int winW, int winH);
    HitId HitTest(float x, float y) const;

    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;
    HCURSOR hCursorArrow_ = nullptr;
    HCURSOR hCursorHand_  = nullptr;

    DeepSeekConfig cfg_{};
    CropPayload crop_{};
    Callbacks callbacks_{};
    DeepSeekTranslator translator_;

    Status status_ = Status::Translating;
    int themeIndex_ = -1; // -1 = classic dark, 0..5 = synced SilkMark ThemePalette
    bool pinned_ = true;
    bool stealth_ = false;
    bool isAskMode_ = false;
    bool deepExplainActive_ = false;
    bool wideMode_ = false;
    bool userSized_ = false;
    std::wstring headerTitle_ = L"DeepSeek 翻译";
    std::wstring userPromptOverride_;
    uint32_t elapsedMs_ = 0;
    int animFrame_ = 0;
    uint64_t copyFeedbackUntil_ = 0;
    std::wstring copyFeedbackLabel_;

    std::wstring translatedText_;
    std::wstring errorText_;

    std::mutex streamMutex_;
    std::wstring pendingDelta_;
    bool pendingFinish_ = false;
    bool pendingSuccess_ = false;
    std::wstring pendingError_;
    uint32_t pendingElapsedMs_ = 0;

    int winW_ = 460;
    int winH_ = 260;
    int maxWinH_ = 540;
    float dpiScale_ = 1.0f;
    float scrollY_ = 0.0f;
    float contentHeight_ = 0.0f;
    float bodyTop_ = 48.0f;
    float bodyBottom_ = 200.0f;

    bool dragging_ = false;
    bool mouseTracking_ = false;
    POINT dragStartCursor_{};
    POINT dragStartWin_{};
    HitId hover_ = HitId::None;

    D2D1_RECT_F rcHeader_{};
    D2D1_RECT_F rcFontGroup_{};
    D2D1_RECT_F rcFontDec_{};
    D2D1_RECT_F rcFontVal_{};
    D2D1_RECT_F rcFontInc_{};
    D2D1_RECT_F rcSpeak_{};
    D2D1_RECT_F rcWide_{};
    D2D1_RECT_F rcStealth_{};
    D2D1_RECT_F rcPin_{};
    D2D1_RECT_F rcSettings_{};
    D2D1_RECT_F rcClose_{};
    D2D1_RECT_F rcBody_{};
    D2D1_RECT_F rcCopyText_{};
    D2D1_RECT_F rcCopyMd_{};
    D2D1_RECT_F rcCopyImage_{};
    D2D1_RECT_F rcRecapture_{};
    D2D1_RECT_F rcDeepExplain_{};
    D2D1_RECT_F rcRetry_{};
    D2D1_RECT_F rcConfigInline_{};
    bool showConfigInline_ = false;
    bool showRetry_ = false;
    bool showDeepExplain_ = false;

    RichMathDocument richDoc_;

    HDC     backDC_     = nullptr;
    HBITMAP backBmp_    = nullptr;
    HGDIOBJ backOldBmp_ = nullptr;
    int     backW_      = 0;
    int     backH_      = 0;

    Microsoft::WRL::ComPtr<ID2D1Factory> d2dFactory_;
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1DCRenderTarget> dcRt_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> scratchBrush_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> metaFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fontCtrlFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> bodyFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> btnFmt_;
    Microsoft::WRL::ComPtr<IDWriteTextLayout> bodyLayout_;
};

} // namespace silk::snap
