#pragma once

#include "app_state.h"
#include "theme.h"
#include "liquid_glass_renderer.h"
#include "snap_config.h"
#include "smart_clicker.h"
#include "ocr_vision.h"
#include "ai_workflow.h"
#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string_view>
#include <vector>

namespace silk {

struct WorkbenchCallbacks {
    std::function<void(bool followMode)> onModeChanged;
    std::function<void()> onResetZoom;
    std::function<void()> onClearLines;
    std::function<void()> onStartCapture;
    std::function<void()> onShortcutsChanged;
    std::function<void(bool recording)> onRecordingChanged;
    std::function<void(bool enabled)> onSpotlightToggled;
    std::function<void()> onSpotlightParamsChanged;
    std::function<void(bool enabled)> onKeycastToggled;
    std::function<void()> onKeycastDemo;
    std::function<void()> onCloseAllPins;
    std::function<void()> onThemeOrSyncChanged;
    std::function<void()> onPreviewPopup;
    std::function<void()> onPreviewToast;
    std::function<void()> onSpawnBlurPatch;
    std::function<void()> onCloseAllBlurs;
    std::function<void(int opacityPct)> onGhostOpacityChanged;
    std::function<void()> onRestoreAllGhosts;
    std::function<void(bool stealth)> onStealthChanged;
    std::function<void()> onCircleAsk;
    std::function<void()> onTtsTestToggle;
    std::function<bool()> isAutoStart;
    std::function<void(bool)> setAutoStart;
    std::function<void()> onQuitApp;
};

// Native Direct2D + DirectWrite Fullscreen Extensible Studio Workbench:
//   - Defaults to full work-area fullscreen (mi.rcWork) with instant Windowed toggle (titlebar / F11 / drag-detach).
//   - Left extensible frosted-glass sidebar dock (effortlessly accommodates future modules & pages).
//   - Right responsive centered Bento canvas with smooth vertical mouse-wheel scrolling & scrollbar.
//   - All 6 themes render through the unified DXGI Flip-Model SwapChain (LiquidGlassRenderer).
//   - Closing or minimizing hides cleanly to the system tray and releases 100% of GPU resources (0% CPU).
class WorkbenchWindow {
public:
    WorkbenchWindow(SharedState& state, WorkbenchCallbacks callbacks);
    ~WorkbenchWindow();

    bool Initialize(HINSTANCE hInstance);
    void Shutdown();

    void Show();
    void BringToFront();
    void HideToTray();
    void Refresh();
    bool IsVisible() const;
    bool IsFullscreen() const { return isFullscreen_; }
    void SetFullscreen(bool fullscreen, bool useCursorMonitor = false, bool animate = true);

    // SmartClicker AI (智点) global hotkey & tray controls.
    void OpenSmartClickerPage();
    void ToggleSmartClicker();
    void PickClickerCoordinate();
    void StopAllSmartClickerTasks(const std::wstring& reason = L"按下 ESC 紧急急停");
    bool IsAnySmartClickerRunning() const;

    // Helpers for offscreen visual verification / testing.
    void SetActivePage(int pageIndex) {
        int next = (pageIndex >= 0 && pageIndex <= 5) ? pageIndex : 0;
        if (next != activePage_) {
            activePage_ = next;
            scrollY_ = 0.0f;
            layoutDirty_ = true;
        }
    }
    void SetClickerSubTab(int subTab) {
        int next = (subTab >= 0 && subTab <= 4) ? subTab : 0;
        if (next != clickerSubTab_) {
            clickerSubTab_ = next;
            scrollY_ = 0.0f;
            layoutDirty_ = true;
        }
    }
    bool RenderToRenderTarget(ID2D1RenderTarget* rt, float widthDip, float heightDip,
                              bool glassPassActive = false, bool clearTransparent = false);
    const std::vector<GlassCardDesc>& CollectGlassCards(float w, float h);

private:
    enum class ControlId : int {
        None = 0,
        TabGeneral,
        TabCaptureHub,
        TabSmartClicker,
        TabAiEngine,
        TabThemes,
        TabShortcuts,
        BtnQuickCapture,
        BtnToggleFullscreen,
        BtnMinimize,
        BtnClose,
        // Page 0 (General)
        SegModeFixed,
        SegModeFollow,
        SliderZoomSpeed,
        ToggleFixedClip,
        SwatchColor0,
        SwatchColor1,
        SwatchColor2,
        SwatchColor3,
        SwatchColor4,
        SliderStrokeWidth,
        ToggleLaserMode,
        ToggleSmartShape,
        SegBtnX2,
        SegBtnX1,
        BtnStartCapture,
        BtnResetZoom,
        BtnClearLines,
        ToggleToast,
        BtnJumpShortcuts,
        ToggleAutoStart,
        // Page 1 (Shortcuts)
        BtnResetShortcuts,
        KeySlot0,
        KeySlot1,
        KeySlot2,
        KeySlot3,
        KeySlot4,
        KeySlot5,
        KeySlot6,
        // Page 4 (Appearance & Per-Widget Visual Preview Studio)
        ThemeCard0,
        ThemeCard1,
        ThemeCard2,
        ThemeCard3,
        ThemeCard4,
        ThemeCard5,
        ToggleToastSyncTheme,
        TogglePopupSyncTheme,
        ToggleOverlaySyncTheme,
        BtnPreviewPopup,
        BtnPreviewToast,
        BtnPreviewCapture,
        BtnPreviewKeycast,
        WidgetPopupThemeFollow,
        WidgetPopupTheme0,
        WidgetPopupTheme1,
        WidgetPopupTheme2,
        WidgetPopupTheme3,
        WidgetPopupTheme4,
        WidgetPopupTheme5,
        WidgetToastThemeFollow,
        WidgetToastTheme0,
        WidgetToastTheme1,
        WidgetToastTheme2,
        WidgetToastTheme3,
        WidgetToastTheme4,
        WidgetToastTheme5,
        WidgetCaptureThemeFollow,
        WidgetCaptureTheme0,
        WidgetCaptureTheme1,
        WidgetCaptureTheme2,
        WidgetCaptureTheme3,
        WidgetCaptureTheme4,
        WidgetCaptureTheme5,
        WidgetPresenterThemeFollow,
        WidgetPresenterTheme0,
        WidgetPresenterTheme1,
        WidgetPresenterTheme2,
        WidgetPresenterTheme3,
        WidgetPresenterTheme4,
        WidgetPresenterTheme5,
        // Page 3 (Unified AI Engine Hub)
        BtnSnapApiConfig,
        ToggleSnapThinking,
        BtnAiJumpCapture,
        BtnAiJumpClicker,
        // Page 1 (Capture, Pin & Translation Display)
        CapBtnStartCapture,
        CapBtnCloseAllPins,
        CapSliderPopupFont,
        CapToggleStealth,
        CapBtnJumpAiEngine,
        CapBtnJumpHotkey,
        CapTtsVoice0,
        CapTtsVoice1,
        CapTtsVoice2,
        CapTtsVoice3,
        CapTtsVoice4,
        CapTtsVoice5,
        CapSliderTtsRate,
        CapBtnTtsTest,
        // Page 5 (System & Startup toggles)
        ToggleDefaultFullscreen,
        // Page 4 (SmartClicker AI — 智点)
        ClkSubTabClicker,
        ClkSubTabVision,
        ClkSubTabPlanner,
        ClkSubTabPlayground,
        ClkSubTabLogs,
        // Page 4.0: Clicker
        ClkSegModeFollow,
        ClkSegModeFixed,
        ClkBtnEditCoords,
        ClkBtnPickCoords,
        ClkSegBtnLeft,
        ClkSegBtnRight,
        ClkSegTypeSingle,
        ClkSegTypeDouble,
        ClkSliderInterval,
        ClkBtnEditMaxClicks,
        ClkToggleHumanize,
        ClkSliderJitter,
        ClkToggleFailsafe,
        ClkToggleLockWin,
        ClkBtnToggleRun,
        // Page 4.1: Vision OCR
        ClkBtnEditVisionTarget,
        ClkBtnEditVisionStop,
        ClkSliderVisionInterval,
        ClkBtnVisionScanOnce,
        ClkBtnVisionToggle,
        // Page 4.2: AI Planner
        ClkBtnPreset0,
        ClkBtnPreset1,
        ClkBtnPreset2,
        ClkBtnEditPrompt,
        ClkBtnGeneratePlan,
        ClkBtnTogglePlan,
        ClkBtnEditPlanJson,
        ClkBtnPlanApiConfig,
        // Page 4.3: Interactive Playground
        ClkPgBullseyeArea,
        ClkBtnPgReset,
        ClkBtnPgMovingTarget,
        // Page 4.4: Logs
        ClkBtnExportLogs,
        ClkBtnClearLogs,
        // Page 0 Row 2 (Spotlight & KeyCast Presenter controls)
        PresToggleSpotlight,
        PresSliderSpotRadius,
        PresSliderSpotDim,
        PresToggleKeycast,
        PresToggleKeycastPrivacy,
        PresSegKcCenter,
        PresSegKcLeft,
        PresSegKcRight,
        PresBtnKeycastDemo,
        // Page 0 Row 3 (Privacy Blur Patches + Ghost Window Click-Through)
        ToyBtnSpawnBlur,
        ToyBtnClearBlurs,
        ToySliderGhostOpacity,
        ToyBtnRestoreGhosts,
        // Footer
        BtnQuitApp
    };

    struct HitRect {
        ControlId id;
        D2D1_RECT_F rect;
    };

    // Shared responsive frame metrics for sidebar + scrollable right canvas.
    struct CanvasFrame {
        D2D1_RECT_F sidebarRect{};
        float viewLeft = 0, viewRight = 0, viewTop = 0, viewBottom = 0;
        float contentX = 0, contentW = 0, contentTop = 0;
    };
    struct GeneralMetrics {
        float headerY = 0, colW = 0, leftX = 0, rightX = 0;
        float row1Y = 0, row1H = 0, row2Y = 0, row2H = 0;
        float row3Y = 0, row3H = 0;
        float totalBottom = 0;
    };
    struct ShortcutsMetrics {
        float headerY = 0, listTop = 0, listBot = 0, rowH = 0;
        float totalBottom = 0;
    };
    struct ThemesMetrics {
        float headerY = 0, gridTop = 0, cardW = 0, cardH = 0, barY = 0;
        float totalBottom = 0;
    };
    struct SnapMetrics {
        float headerY = 0, colW = 0, leftX = 0, rightX = 0;
        float cardY = 0, cardH = 0;
        float totalBottom = 0;
    };

    static CanvasFrame      CalcCanvasFrame(float w, float h);
    static GeneralMetrics   CalcGeneralMetrics(const CanvasFrame& f);
    static ShortcutsMetrics CalcShortcutsMetrics(const CanvasFrame& f);
    static ThemesMetrics    CalcThemesMetrics(const CanvasFrame& f);
    static SnapMetrics      CalcSnapMetrics(const CanvasFrame& f);

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    void OnPaint();
    void ReleaseRenderTarget();
    void OnMinimizedToTaskbar();
    void ApplyWindowBackdrop();
    RECT CalcTargetBounds(bool fullscreen, bool useCursorMonitor) const;
    void ApplyWindowBounds(bool fullscreen, bool useCursorMonitor);
    void RunBoundsAnimation(bool targetFullscreen, bool useCursorMonitor);
    void StopBoundsAnimation();
    void EnsureLayout(float w, float h);
    ControlId HitTest(float xDip, float yDip) const;
    void HandleClick(ControlId id, float xDip);
    void HandleSliderDrag(ControlId id, float xDip);
    float GetDpiScale() const;
    const ThemePalette& ActiveTheme() const;

    // Zero-allocation reusable solid brush & string_view text helper.
    ID2D1SolidColorBrush* Solid(ID2D1RenderTarget* rt, D2D1_COLOR_F color);
    void DrawTextStr(ID2D1RenderTarget* rt, std::wstring_view text, IDWriteTextFormat* fmt,
                     const D2D1_RECT_F& rect, D2D1_COLOR_F color);

    // Live shortcut recording helpers.
    void BeginRecording(int slot);
    void CancelRecording();
    void CommitRecordedBinding(uint32_t mods, uint32_t vk);
    void CommitZoomMods(uint32_t mods);
    void HandleRecordKeyDown(uint32_t vk);
    void HandleRecordKeyUp(uint32_t vk);
    void HandleRecordMouseBtn(uint32_t mvk);

    void DrawGlassSurface(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float radius,
                          const ThemePalette& th, D2D1_COLOR_F fillOverride, bool useFillOverride);
    void DrawCard(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view title,
                  std::wstring_view badgeText, D2D1_COLOR_F accent, const ThemePalette& th);
    void DrawToggle(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool on, bool hovered,
                    D2D1_COLOR_F onColor, const ThemePalette& th);
    void DrawSlider(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float normVal, bool active,
                    D2D1_COLOR_F accent, const ThemePalette& th);
    void DrawPillButton(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view label,
                        bool hovered, bool primary, bool danger, D2D1_COLOR_F accent, const ThemePalette& th);
    void DrawSegment(ID2D1RenderTarget* rt, const D2D1_RECT_F& leftR, const D2D1_RECT_F& rightR,
                     std::wstring_view leftText, std::wstring_view rightText,
                     bool rightSelected, ControlId hoveredId, ControlId leftId, ControlId rightId,
                     D2D1_COLOR_F leftAccent, D2D1_COLOR_F rightAccent, const ThemePalette& th);

    void DrawSidebar(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    void DrawGeneralPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    void DrawShortcutsPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    void DrawThemesPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    void DrawSnapPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    void DrawSmartClickerPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    float LayoutSmartClickerPage(const CanvasFrame& f);
    bool HandleSmartClickerClick(ControlId id, float xDip, float yDip);
    bool HandleSmartClickerSlider(ControlId id, float xDip);
    void DrawCaptureHubPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th);
    float LayoutCaptureHubPage(const CanvasFrame& f);
    bool HandleCaptureHubClick(ControlId id, float xDip);
    bool HandleCaptureHubSlider(ControlId id, float xDip);
    void DrawPresenterCardsInGeneral(ID2D1RenderTarget* rt, const GeneralMetrics& m, const ThemePalette& th);
    void LayoutPresenterCardsInGeneral(const CanvasFrame& f, const GeneralMetrics& m);
    bool HandlePresenterClick(ControlId id, float xDip);
    bool HandlePresenterSlider(ControlId id, float xDip);
    void InitSmartClickerDefaults();
    void ShutdownSmartClickerEngines();
    void AppendClickerLog(const std::wstring& msg);
    void PostClickerUiSync();
    void RunSingleOcrPreviewAsync();
    void ToggleVisionTracking();
    void GenerateWorkflowAsync();
    void ToggleWorkflowExecution();
    void ExportClickerLogsToTxt();
    void LoadEmbeddedLogo(HINSTANCE hInstance);

    SharedState& state_;
    WorkbenchCallbacks cb_;
    HINSTANCE hInstance_ = nullptr;
    HWND hwnd_ = nullptr;

    // Restored windowed logical size (generous for sidebar + Bento layout) & fullscreen mode state.
    float windowedW_ = 1080.0f;
    float windowedH_ = 700.0f;
    bool  isFullscreen_ = true;

    int activePage_ = 0; // 0 = 常规设置, 1 = 快捷键, 2 = 外观主题, 3 = 截屏翻译, 4 = 智点 AI
    int clickerSubTab_ = 0; // 0 = 智能连点, 1 = 视觉找字, 2 = 一句话脚本, 3 = 互动靶场, 4 = 运行日志
    int recordingSlot_ = -1;
    uint32_t recordingPeakMods_ = 0;
    silk::snap::DeepSeekConfig snapCfg_{};

    // SmartClicker AI (智点) state & zero-dependency native C++20 engines.
    static constexpr UINT kMsgClickerUiSync = WM_APP + 52;
    silk::clicker::ClickerConfig clickerCfg_{};
    silk::clicker::SmartClickerEngine clickerEngine_;
    silk::clicker::VisionEngine visionEngine_;
    silk::clicker::WorkflowExecutor workflowExecutor_{visionEngine_};

    std::wstring visionTargetText_ = L"点我领取";
    std::wstring visionStopText_;
    float        visionIntervalSec_ = 0.8f;
    std::atomic<bool> visionScanningOnce_{false};
    std::atomic<bool> clickerShuttingDown_{false};
    std::thread       ocrPreviewThread_;
    std::thread       workflowGenThread_;

    std::wstring plannerPrompt_ = L"每隔1秒找屏幕上的「点我领取」并点击，一共执行5次";
    std::wstring plannerStatusNote_ = L"支持 DeepSeek / OpenAI 兼容接口，未配置 Key 时自动使用内置离线智能解析";
    silk::clicker::WorkflowPlan currentPlan_{};
    std::wstring currentPlanJson_;
    bool         hasGeneratedPlan_ = false;
    std::atomic<bool> plannerGenerating_{false};

    // Interactive Playground state (bullseye heatmap + teleporting OCR target).
    struct PgDot { float nx; float ny; }; // normalized [0..1] inside bullseye rect
    std::deque<PgDot> pgDots_;
    std::deque<double> pgClickTimes_;
    int   pgHits_ = 0;
    float pgCps_  = 0.0f;
    int   pgOcrHits_ = 0;
    float pgTargetRelX_ = 0.5f;
    float pgTargetRelY_ = 0.5f;

    // Thread-safe shared state updated by background engines.
    mutable std::mutex clickerUiMutex_;
    std::vector<std::wstring> clickerLogs_;
    std::shared_ptr<silk::clicker::VisionPreview> latestVisionPreview_;
    uint64_t visionPreviewGen_ = 0;
    uint64_t uploadedPreviewGen_ = 0;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> visionPreviewBmp_;
    ID2D1RenderTarget* visionPreviewBmpOwner_ = nullptr;

    // SmartClicker dynamic layout rects (in scrolled content DIP coordinates).
    D2D1_RECT_F clkSliderIntervalTrack_{};
    D2D1_RECT_F clkSliderJitterTrack_{};
    D2D1_RECT_F clkSliderVisionTrack_{};
    D2D1_RECT_F clkPgBullseyeRect_{};
    D2D1_RECT_F clkPgArenaRect_{};
    D2D1_RECT_F clkPgMovingTargetRect_{};
    D2D1_RECT_F presSliderRadiusTrack_{};
    D2D1_RECT_F presSliderDimTrack_{};
    D2D1_RECT_F toySliderGhostOpacityTrack_{};
    D2D1_RECT_F capSliderPopupFontTrack_{};
    D2D1_RECT_F capSliderTtsRateTrack_{};
    float       lastClickYDip_ = 0.0f;

    // Smooth vertical scroll state for the right main canvas (ready for arbitrarily many future cards!).
    float scrollY_ = 0.0f;
    float maxScrollY_ = 0.0f;

    // Unified DXGI Flip-Model SwapChain + Direct2D + HLSL Liquid Glass renderer for ALL 6 themes.
    LiquidGlassRenderer glassRenderer_;
    bool glassPassActive_ = false;
    bool uiLayerDirty_ = true;
    bool excludeFromCaptureActive_ = false;
    bool autoStartCached_ = false;
    bool mouseTracking_ = false;
    bool recoveringDevice_ = false;
    bool wasMinimizedToTaskbar_ = false;
    float mouseXpx_ = 160.0f;
    float mouseYpx_ = 90.0f;

    // VSync-locked DwmFlush fullscreen <-> windowed morph animation state.
    bool boundsAnimating_ = false;

    // Silky custom manual window drag (works identically on 1x desktop AND 1.5x~8x magnified screen,
    // plus drag-to-detach from fullscreen titlebar!).
    bool isDraggingWindow_ = false;
    bool pendingDetachDrag_ = false;
    POINT detachStartPt_{};
    int  dragOffsetX_ = 0;
    int  dragOffsetY_ = 0;
    int  dragWinX_ = 0;
    int  dragWinY_ = 0;
    int64_t qpcFreq_ = 1;
    int64_t lastDragPaintQpc_ = 0;
    int64_t lastRimPaintQpc_ = 0;

    // Cached layout & HLSL glass card descriptors (rebuilt only on size/page/scroll change).
    bool layoutDirty_ = true;
    float layoutW_ = 0.0f;
    float layoutH_ = 0.0f;
    int layoutPage_ = -1;
    float layoutScrollY_ = -1.0f;
    std::vector<HitRect> hitRects_;
    std::vector<GlassCardDesc> cachedGlassCards_;
    D2D1_RECT_F sliderZoomTrack_{};
    D2D1_RECT_F sliderWidthTrack_{};
    D2D1_RECT_F previewCurveBox_{};

    ControlId hoveredId_ = ControlId::None;
    ControlId draggingSlider_ = ControlId::None;

    // Lightweight DirectWrite factory & reusable D2D scratch brush (no duplicate ID2D1Factory!).
    Microsoft::WRL::ComPtr<IDWriteFactory> dwriteFactory_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> scratchBrush_;
    ID2D1RenderTarget* scratchBrushOwner_ = nullptr;
    Microsoft::WRL::ComPtr<ID2D1Bitmap> logoBitmap_;
    ID2D1RenderTarget* logoBitmapOwner_ = nullptr;

    std::vector<uint8_t> logoPixels_;
    UINT logoW_ = 0;
    UINT logoH_ = 0;
    HICON hIconBig_ = nullptr;
    HICON hIconSmall_ = nullptr;
    HCURSOR hCursorArrow_ = nullptr;
    HCURSOR hCursorHand_ = nullptr;

    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBrand_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtPageTitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtCardTitle_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtLabel_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtSmall_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtBtn_;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> fmtMono_;
};

} // namespace silk
