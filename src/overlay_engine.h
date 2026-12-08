#pragma once

#include "app_state.h"
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_3.h>
#include <d2d1_1.h>
#include <dcomp.h>
#include <wrl/client.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <vector>

namespace silk {

struct DrawCommand {
    enum class Type : uint8_t {
        BeginStroke,
        AddPoint,
        EndStroke,
        UndoLast,
        ClearAll,
        SetToolMode
    };
    Type type;
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    uint32_t colorRgb = 0xFF2424;
    AnnotateTool tool = AnnotateTool::None;
};

// Dedicated hardware-accelerated transparent overlay using
// Direct3D11 + DirectComposition + Direct2D.
// - Click-through when AnnotateTool::None (drawn strokes stay visible over desktop).
// - Interactive with crisp DPI-aware Pen / PPT-style Stroke Eraser cursor while tool active.
// - Consumes 0.0% CPU when idle; hides window and trims GPU memory when cleared & inactive.
class OverlayEngine {
public:
    explicit OverlayEngine(SharedState& state);
    ~OverlayEngine();

    bool Start(HINSTANCE hInstance, HWND notifyHwnd = nullptr);
    void Stop();

    // Non-blocking producer methods called from the main / tray thread.
    void SetToolMode(AnnotateTool tool);
    void BeginStroke(int screenX, int screenY);
    void AddPoint(int screenX, int screenY);
    void EndStroke();
    void UndoLastStroke();
    void ClearAll();

    // Thread-safe helpers for Circle-to-Ask (Alt+Q):
    // Returns the virtual-screen bounding box of the most recent stroke (padded & clamped).
    bool GetLastStrokeScreenRect(RECT& outRect);
    // Synchronously hides/restores overlay window for 1ms clean desktop capture without ink occlusion.
    void SetTempHidden(bool hidden);

private:
    struct Stroke {
        enum class ShapeKind : uint8_t {
            Freehand = 0,
            Line     = 1,
            Ellipse  = 2,
            Rect     = 3
        };
        std::vector<D2D1_POINT_2F> points;
        D2D1_RECT_F bounds{0.0f, 0.0f, 0.0f, 0.0f};
        float width = 4.0f;
        uint32_t colorRgb = 0xFF2424;
        ShapeKind shapeKind = ShapeKind::Freehand;
        bool isLaser = false;
        ULONGLONG finishTick = 0;
        Microsoft::WRL::ComPtr<ID2D1PathGeometry> bakedGeometry;
    };

    void ThreadMain(HINSTANCE hInstance);
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    bool CreateOverlayWindow(HINSTANCE hInstance);
    bool EnsureGraphicsInitialized();
    void ReleaseSwapChainResources();
    void ReleaseDeviceResources();
    void ReleaseAllGraphics();
    void ResizeToVirtualScreen();

    void ApplyToolMode(AnnotateTool next);
    void EnsureCursors();
    void DestroyCursors();
    HCURSOR BuildPenCursor(int sizePx, uint32_t inkRgb);
    HCURSOR BuildEraserCursor(int sizePx);

    void StartLocalStroke(float lx, float ly, float width, uint32_t colorRgb);
    void AddLocalPoint(float lx, float ly);
    void FinishActiveStroke();
    void TrySnapStrokeToShape(Stroke& s);
    void PruneExpiredLaserStrokes(ULONGLONG nowTick);
    bool HasActiveLaserStrokes() const;
    void UpdateLastStrokeBoundsCache(const Stroke& s);
    void EraseAlongSegment(D2D1_POINT_2F a, D2D1_POINT_2F b);

    void ProcessCommands();
    void RenderFrame();
    Microsoft::WRL::ComPtr<ID2D1PathGeometry> BuildSmoothGeometry(const std::vector<D2D1_POINT_2F>& pts, Stroke::ShapeKind kind);
    void PushCommand(const DrawCommand& cmd);

    SharedState& state_;
    HWND notifyHwnd_ = nullptr;
    HANDLE wakeEvent_ = nullptr;
    std::thread worker_;
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> initDone_{false};
    std::atomic<bool> initSuccess_{false};

    HWND hwnd_ = nullptr;
    int virtualLeft_ = 0;
    int virtualTop_ = 0;
    int virtualWidth_ = 0;
    int virtualHeight_ = 0;
    bool overlayVisible_ = false;
    bool needsRender_ = false;
    bool needsTrim_ = false;
    ULONGLONG lastClearTick_ = 0;

    // Interactive Pen / PPT-style Eraser tool state (worker-thread owned).
    AnnotateTool toolMode_ = AnnotateTool::None;
    bool isErasing_ = false;
    D2D1_POINT_2F lastErasePt_{0.0f, 0.0f};

    HCURSOR penCursor_ = nullptr;
    HCURSOR eraserCursor_ = nullptr;
    uint32_t penCursorRgb_ = 0xFFFFFFFFu;
    int penCursorSize_ = 0;
    int eraserCursorSize_ = 0;

    // Fast SRWLOCK-protected command buffer (swapped in O(1) on render thread).
    SRWLOCK cmdLock_ = SRWLOCK_INIT;
    std::vector<DrawCommand> pendingCmds_;
    std::vector<DrawCommand> localCmds_;

    // Cached virtual-screen bounds of the most recent stroke for Circle-to-Ask (Alt+Q).
    SRWLOCK boundsLock_ = SRWLOCK_INIT;
    RECT lastStrokeScreenRect_{};
    bool hasLastStrokeRect_ = false;
    ULONGLONG lastStrokeRectTick_ = 0;

    // Retained strokes.
    std::vector<Stroke> completedStrokes_;
    Stroke activeStroke_;
    bool hasActiveStroke_ = false;
    bool tempHidden_ = false;

    // Direct3D11 / DXGI / Direct2D / DirectComposition objects.
    bool graphicsReady_ = false;
    Microsoft::WRL::ComPtr<ID3D11Device> d3dDevice_;
    Microsoft::WRL::ComPtr<IDXGIDevice3> dxgiDevice_;
    Microsoft::WRL::ComPtr<ID2D1Factory1> d2dFactory_;
    Microsoft::WRL::ComPtr<ID2D1Device> d2dDevice_;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext> d2dContext_;
    Microsoft::WRL::ComPtr<IDXGISwapChain1> swapChain_;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1> targetBitmap_;
    Microsoft::WRL::ComPtr<IDCompositionDevice> dcompDevice_;
    Microsoft::WRL::ComPtr<IDCompositionTarget> dcompTarget_;
    Microsoft::WRL::ComPtr<IDCompositionVisual> dcompVisual_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> redBrush_;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> glowBrush_;
    Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStrokeStyle_;
};

} // namespace silk
