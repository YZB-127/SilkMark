#pragma once

#include "app_state.h"
#include <windows.h>
#include <atomic>
#include <thread>

namespace silk {

// Hardware-accelerated desktop magnification engine using Windows Magnification API
// (DWM GPU compositor) paced by DwmFlush().
// - Zero-jitter anchor-locked zoom math (no double-lag drift, no integer sawtooth wobble).
// - Tripod-steady comfort-zone panning so moving/drawing inside the zoomed view never shakes.
// - Uses 0.0% CPU when idle.
class ZoomEngine {
public:
    explicit ZoomEngine(SharedState& state);
    ~ZoomEngine();

    bool Start();
    void Stop();

    // Thread-safe triggers called from the mouse hook / hotkey thread (non-blocking).
    void AdjustZoomByWheel(int wheelDelta, int cursorX, int cursorY);
    void AdjustZoomStep(bool zoomIn);
    void ResetZoom();
    void NotifyCursorMoved(int cursorX, int cursorY);
    void OnPanModeChanged(bool followMode);

private:
    void ThreadMain();
    void Wake();

    SharedState& state_;
    HANDLE wakeEvent_ = nullptr;
    std::thread worker_;
    std::atomic<bool> stopRequested_{false};
    std::atomic<bool> initDone_{false};
    std::atomic<bool> initSuccess_{false};

    // Lightweight SRWLOCK for atomic zoom-intent handoff (zero contention, nanoseconds).
    SRWLOCK zoomLock_ = SRWLOCK_INIT;
    double targetMag_ = 1.0;
    bool hasPendingZoomAnchor_ = false;
    double pendingAnchorX_ = 0.0;
    double pendingAnchorY_ = 0.0;
    ULONGLONG lastWheelTick_ = 0;

    bool cursorMovedPending_ = false;
    int32_t latestCursorX_ = 0;
    int32_t latestCursorY_ = 0;

    std::atomic<bool> dirty_{false};
};

} // namespace silk
