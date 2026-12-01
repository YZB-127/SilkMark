#include "zoom_engine.h"

#include <magnification.h>
#include <dwmapi.h>
#include <algorithm>
#include <cmath>

#pragma comment(lib, "Magnification.lib")
#pragma comment(lib, "Dwmapi.lib")

namespace silk {

namespace {
constexpr double kMinMag = 1.0;
constexpr double kZoomSmoothRate  = 24.0;          // crisp, zero-sluggish exponential rate
constexpr double kPanSmoothRate   = 26.0;          // responsive comfort-zone edge pan rate
constexpr double kMagSnapEpsilon  = 0.004;         // clean snap to avoid long-tail integer crawl
constexpr double kPanSnapEpsilon  = 0.25;
constexpr double kEdgeMarginRatio = 0.16;          // central 68% comfort zone stays 100% rock-steady
constexpr ULONGLONG kAnchorHoldMs = 280;           // lock zoom anchor during rapid wheel scroll burst
constexpr double kAnchorBreakDistSq = 36.0 * 36.0; // re-anchor if user deliberately moved mouse > 36px
} // namespace

ZoomEngine::ZoomEngine(SharedState& state) : state_(state) {}

ZoomEngine::~ZoomEngine() {
    Stop();
}

bool ZoomEngine::Start() {
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wakeEvent_) return false;

    stopRequested_.store(false, std::memory_order_relaxed);
    initDone_.store(false, std::memory_order_relaxed);
    initSuccess_.store(false, std::memory_order_relaxed);

    worker_ = std::thread(&ZoomEngine::ThreadMain, this);

    initDone_.wait(false, std::memory_order_acquire);
    return initSuccess_.load(std::memory_order_acquire);
}

void ZoomEngine::Stop() {
    stopRequested_.store(true, std::memory_order_release);
    Wake();
    if (worker_.joinable()) {
        worker_.join();
    }
    if (wakeEvent_) {
        CloseHandle(wakeEvent_);
        wakeEvent_ = nullptr;
    }
}

void ZoomEngine::Wake() {
    dirty_.store(true, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void ZoomEngine::AdjustZoomByWheel(int wheelDelta, int cursorX, int cursorY) {
    const double notches = static_cast<double>(wheelDelta) / static_cast<double>(WHEEL_DELTA);
    const double wheelFactor = std::clamp(static_cast<double>(state_.wheelZoomFactor.load(std::memory_order_relaxed)), 1.08, 1.35);
    const double maxMag = std::clamp(static_cast<double>(state_.maxZoom.load(std::memory_order_relaxed)), 2.0, 12.0);
    const double factor = std::pow(wheelFactor, notches);
    const ULONGLONG nowTick = GetTickCount64();

    AcquireSRWLockExclusive(&zoomLock_);
    double newMag = targetMag_ * factor;
    if (newMag < 1.03 && wheelDelta < 0) {
        newMag = kMinMag;
    } else {
        newMag = std::clamp(newMag, kMinMag, maxMag);
    }
    targetMag_ = newMag;

    // Lock zoom anchor during rapid scroll bursts so slight finger/hand tremor while
    // spinning the scroll wheel NEVER shakes the camera.
    const bool inBurst = (nowTick - lastWheelTick_) <= kAnchorHoldMs;
    const double dx = static_cast<double>(cursorX) - pendingAnchorX_;
    const double dy = static_cast<double>(cursorY) - pendingAnchorY_;
    if (!inBurst || (dx * dx + dy * dy) > kAnchorBreakDistSq) {
        pendingAnchorX_ = static_cast<double>(cursorX);
        pendingAnchorY_ = static_cast<double>(cursorY);
        hasPendingZoomAnchor_ = true;
    }
    lastWheelTick_ = nowTick;
    latestCursorX_ = cursorX;
    latestCursorY_ = cursorY;
    ReleaseSRWLockExclusive(&zoomLock_);

    if (newMag > kMinMag) {
        state_.isZoomed.store(true, std::memory_order_release);
    }
    Wake();
}

void ZoomEngine::AdjustZoomStep(bool zoomIn) {
    POINT pt{};
    GetCursorPos(&pt);
    AdjustZoomByWheel(zoomIn ? WHEEL_DELTA : -WHEEL_DELTA, pt.x, pt.y);
}

void ZoomEngine::ResetZoom() {
    AcquireSRWLockExclusive(&zoomLock_);
    targetMag_ = kMinMag;
    ReleaseSRWLockExclusive(&zoomLock_);
    Wake();
}

void ZoomEngine::NotifyCursorMoved(int cursorX, int cursorY) {
    // In Fixed mode (固定模式), moving the mouse never pans the viewport -> 0.0% CPU wakeups!
    if (!state_.isZoomed.load(std::memory_order_acquire) ||
        !state_.panFollowMode.load(std::memory_order_acquire)) {
        return;
    }

    AcquireSRWLockExclusive(&zoomLock_);
    latestCursorX_ = cursorX;
    latestCursorY_ = cursorY;
    cursorMovedPending_ = true;
    ReleaseSRWLockExclusive(&zoomLock_);
    Wake();
}

void ZoomEngine::OnPanModeChanged(bool followMode) {
    if (followMode) {
        // Switching to Follow mode (移动模式): immediately release cursor confinement!
        if (state_.clipActive.exchange(false, std::memory_order_acq_rel)) {
            ClipCursor(nullptr);
        }
    }
    if (state_.isZoomed.load(std::memory_order_acquire)) {
        // Wake zoom thread to immediately apply ClipCursor (if Fixed) or refresh pan state (if Follow).
        Wake();
    }
}

void ZoomEngine::ThreadMain() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);

    bool magOk = (MagInitialize() == TRUE);
    initSuccess_.store(magOk, std::memory_order_release);
    initDone_.store(true, std::memory_order_release);
    initDone_.notify_all();
    if (!magOk) {
        return;
    }

    LARGE_INTEGER qpcFreq{};
    QueryPerformanceFrequency(&qpcFreq);
    const double invFreq = 1.0 / static_cast<double>(qpcFreq.QuadPart);

    double currentMag = kMinMag;
    double currentOffX = 0.0;
    double currentOffY = 0.0;
    double targetOffX = 0.0;
    double targetOffY = 0.0;

    // Exact anchor locked during zoom animation so offset & mag stay in 100% mathematical lockstep.
    double anchorDesktopX = 0.0;
    double anchorDesktopY = 0.0;
    double anchorScreenX = 0.0;
    double anchorScreenY = 0.0;

    bool hasPrevCursor = false;
    int32_t prevCursorX = 0;
    int32_t prevCursorY = 0;

    bool transformActive = false;
    float lastSentMag = 1.0f;
    int lastSentOffX = 0;
    int lastSentOffY = 0;

    bool cursorClipped = false;
    RECT lastClipRect{};

    auto releaseClip = [&]() {
        if (cursorClipped || state_.clipActive.load(std::memory_order_relaxed)) {
            state_.clipActive.store(false, std::memory_order_release);
            ClipCursor(nullptr);
            cursorClipped = false;
            lastClipRect = RECT{};
        }
    };

    auto applyFixedClip = [&](float magVal, int offXVal, int offYVal,
                              int vLeftI, int vTopI, int vWidthI, int vHeightI) {
        const int vRightI  = vLeftI + vWidthI;
        const int vBottomI = vTopI + vHeightI;

        RECT clip{};
        const int cLeft   = std::clamp(offXVal, vLeftI, vRightI - 8);
        const int cTop    = std::clamp(offYVal, vTopI,  vBottomI - 8);
        const int cRight  = std::clamp(offXVal + static_cast<int>(std::floor(static_cast<double>(vWidthI)  / magVal)),
                                       cLeft + 8, vRightI);
        const int cBottom = std::clamp(offYVal + static_cast<int>(std::floor(static_cast<double>(vHeightI) / magVal)),
                                       cTop  + 8, vBottomI);
        clip.left   = cLeft;
        clip.top    = cTop;
        clip.right  = cRight;
        clip.bottom = cBottom;

        state_.clipLeft.store(clip.left, std::memory_order_relaxed);
        state_.clipTop.store(clip.top, std::memory_order_relaxed);
        state_.clipRight.store(clip.right, std::memory_order_relaxed);
        state_.clipBottom.store(clip.bottom, std::memory_order_relaxed);
        state_.clipActive.store(true, std::memory_order_release);

        if (!cursorClipped ||
            clip.left   != lastClipRect.left ||
            clip.top    != lastClipRect.top  ||
            clip.right  != lastClipRect.right ||
            clip.bottom != lastClipRect.bottom) {
            ClipCursor(&clip);
            lastClipRect = clip;
            cursorClipped = true;
        }
    };

    while (!stopRequested_.load(std::memory_order_acquire)) {
        WaitForSingleObject(wakeEvent_, INFINITE);
        if (stopRequested_.load(std::memory_order_acquire)) break;

        LARGE_INTEGER lastTime{};
        QueryPerformanceCounter(&lastTime);

        while (!stopRequested_.load(std::memory_order_acquire)) {
            dirty_.store(false, std::memory_order_relaxed);

            if (FAILED(DwmFlush())) {
                Sleep(8);
            }

            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            double dt = static_cast<double>(now.QuadPart - lastTime.QuadPart) * invFreq;
            lastTime = now;
            dt = std::clamp(dt, 0.001, 0.05);

            // Virtual screen bounds (physical pixels, Per-Monitor V2 DPI aware).
            const int vLeftI   = GetSystemMetrics(SM_XVIRTUALSCREEN);
            const int vTopI    = GetSystemMetrics(SM_YVIRTUALSCREEN);
            const int vWidthI  = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
            const int vHeightI = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
            const double vLeft   = static_cast<double>(vLeftI);
            const double vTop    = static_cast<double>(vTopI);
            const double vWidth  = static_cast<double>(vWidthI);
            const double vHeight = static_cast<double>(vHeightI);

            // Snapshot shared intent atomically.
            double tgtMag = kMinMag;
            bool newAnchor = false;
            double newAnchorX = 0.0;
            double newAnchorY = 0.0;
            bool cursorMoved = false;
            int32_t curX = 0;
            int32_t curY = 0;

            AcquireSRWLockExclusive(&zoomLock_);
            tgtMag = targetMag_;
            if (hasPendingZoomAnchor_) {
                newAnchor = true;
                newAnchorX = pendingAnchorX_;
                newAnchorY = pendingAnchorY_;
                hasPendingZoomAnchor_ = false;
            }
            if (cursorMovedPending_) {
                cursorMoved = true;
                curX = latestCursorX_;
                curY = latestCursorY_;
                cursorMovedPending_ = false;
            }
            ReleaseSRWLockExclusive(&zoomLock_);

            // Re-anchor zoom center cleanly with exact screen continuity (zero jump!).
            if (newAnchor) {
                anchorDesktopX = newAnchorX;
                anchorDesktopY = newAnchorY;
                if (currentMag <= kMinMag + 1e-6) {
                    anchorScreenX = anchorDesktopX;
                    anchorScreenY = anchorDesktopY;
                } else {
                    anchorScreenX = (anchorDesktopX - currentOffX) * currentMag;
                    anchorScreenY = (anchorDesktopY - currentOffY) * currentMag;
                }
            }

            const bool wasZoomAnimating = std::fabs(tgtMag - currentMag) > kMagSnapEpsilon;
            bool stillZoomAnimating = false;

            if (wasZoomAnimating) {
                const double magAlpha = 1.0 - std::exp(-dt * kZoomSmoothRate);
                currentMag += (tgtMag - currentMag) * magAlpha;
                if (std::fabs(tgtMag - currentMag) <= kMagSnapEpsilon) {
                    currentMag = tgtMag;
                    stillZoomAnimating = false;
                } else {
                    stillZoomAnimating = true;
                }
            } else {
                currentMag = tgtMag;
            }

            if (currentMag <= kMinMag) {
                currentMag = kMinMag;
                currentOffX = 0.0;
                currentOffY = 0.0;
                targetOffX = 0.0;
                targetOffY = 0.0;
                hasPrevCursor = false;

                releaseClip();

                if (transformActive) {
                    MagSetFullscreenTransform(1.0f, 0, 0);
                    transformActive = false;
                    lastSentMag = 1.0f;
                    lastSentOffX = 0;
                    lastSentOffY = 0;
                }
                state_.currentMag.store(1.0f, std::memory_order_release);
                state_.currentOffX.store(0, std::memory_order_relaxed);
                state_.currentOffY.store(0, std::memory_order_relaxed);
                state_.isZoomed.store(false, std::memory_order_release);

                if (!dirty_.load(std::memory_order_acquire)) {
                    break; // Return to 0.0% CPU INFINITE sleep!
                }
                continue;
            }

            // Compute valid offset bounds at currentMag.
            const double visW = vWidth / currentMag;
            const double visH = vHeight / currentMag;
            const double minOffX = vLeft;
            const double maxOffX = vLeft + vWidth - visW;
            const double minOffY = vTop;
            const double maxOffY = vTop + vHeight - visH;
            const bool followMode = state_.panFollowMode.load(std::memory_order_acquire);

            if (wasZoomAnimating || newAnchor) {
                // DIRECT anchor-locked offset: mathematically locked to currentMag with ZERO lag!
                double exactOffX = std::clamp(anchorDesktopX - anchorScreenX / currentMag, minOffX, maxOffX);
                double exactOffY = std::clamp(anchorDesktopY - anchorScreenY / currentMag, minOffY, maxOffY);
                currentOffX = exactOffX;
                currentOffY = exactOffY;
                targetOffX = exactOffX;
                targetOffY = exactOffY;
                if (cursorMoved) {
                    prevCursorX = curX;
                    prevCursorY = curY;
                    hasPrevCursor = true;
                }
            } else if (followMode) {
                // Follow mode (移动模式): tripod-steady directional comfort-zone panning!
                if (cursorMoved) {
                    if (!hasPrevCursor) {
                        prevCursorX = curX;
                        prevCursorY = curY;
                        hasPrevCursor = true;
                    }
                    const int32_t moveDx = curX - prevCursorX;
                    const int32_t moveDy = curY - prevCursorY;
                    prevCursorX = curX;
                    prevCursorY = curY;

                    const double marginX = visW * kEdgeMarginRatio;
                    const double marginY = visH * kEdgeMarginRatio;
                    const double fx = static_cast<double>(curX);
                    const double fy = static_cast<double>(curY);

                    if (moveDx < 0 && fx < targetOffX + marginX) {
                        targetOffX = std::clamp(fx - marginX, minOffX, maxOffX);
                    } else if (moveDx > 0 && fx > targetOffX + visW - marginX) {
                        targetOffX = std::clamp(fx - (visW - marginX), minOffX, maxOffX);
                    }

                    if (moveDy < 0 && fy < targetOffY + marginY) {
                        targetOffY = std::clamp(fy - marginY, minOffY, maxOffY);
                    } else if (moveDy > 0 && fy > targetOffY + visH - marginY) {
                        targetOffY = std::clamp(fy - (visH - marginY), minOffY, maxOffY);
                    }
                }

                targetOffX = std::clamp(targetOffX, minOffX, maxOffX);
                targetOffY = std::clamp(targetOffY, minOffY, maxOffY);

                const double panAlpha = 1.0 - std::exp(-dt * kPanSmoothRate);
                currentOffX += (targetOffX - currentOffX) * panAlpha;
                currentOffY += (targetOffY - currentOffY) * panAlpha;
                if (std::fabs(targetOffX - currentOffX) <= kPanSnapEpsilon) currentOffX = targetOffX;
                if (std::fabs(targetOffY - currentOffY) <= kPanSnapEpsilon) currentOffY = targetOffY;
            } else {
                // Fixed mode (固定模式): keep viewport completely locked while mouse moves.
                hasPrevCursor = false;
                targetOffX = currentOffX;
                targetOffY = currentOffY;
            }

            // Anti-jitter integer offset quantization: micro-align sendMag on dominant anchor axis.
            const int offX = static_cast<int>(std::llround(currentOffX));
            const int offY = static_cast<int>(std::llround(currentOffY));
            double sendMag = currentMag;

            if (stillZoomAnimating) {
                const double dynMaxMag = std::clamp(static_cast<double>(state_.maxZoom.load(std::memory_order_relaxed)), 2.0, 12.0);
                const bool xUnclamped = (currentOffX > minOffX + 1.0) && (currentOffX < maxOffX - 1.0);
                const bool yUnclamped = (currentOffY > minOffY + 1.0) && (currentOffY < maxOffY - 1.0);
                const double denomX = anchorDesktopX - static_cast<double>(offX);
                const double denomY = anchorDesktopY - static_cast<double>(offY);
                if (xUnclamped && (!yUnclamped || std::fabs(denomX) >= std::fabs(denomY)) &&
                    std::fabs(denomX) >= 180.0 && anchorScreenX > 180.0) {
                    const double alignedMag = anchorScreenX / denomX;
                    if (alignedMag >= kMinMag && alignedMag <= dynMaxMag &&
                        std::fabs(alignedMag - currentMag) <= 0.015 * currentMag) {
                        sendMag = alignedMag;
                    }
                } else if (yUnclamped && std::fabs(denomY) >= 180.0 && anchorScreenY > 180.0) {
                    const double alignedMag = anchorScreenY / denomY;
                    if (alignedMag >= kMinMag && alignedMag <= dynMaxMag &&
                        std::fabs(alignedMag - currentMag) <= 0.015 * currentMag) {
                        sendMag = alignedMag;
                    }
                }
            }

            const float fMag = static_cast<float>(sendMag);
            if (!transformActive ||
                offX != lastSentOffX ||
                offY != lastSentOffY ||
                std::fabs(fMag - lastSentMag) > 0.0005f) {
                MagSetFullscreenTransform(fMag, offX, offY);
                transformActive = true;
                lastSentMag = fMag;
                lastSentOffX = offX;
                lastSentOffY = offY;
                state_.currentMag.store(fMag, std::memory_order_release);
                state_.currentOffX.store(offX, std::memory_order_relaxed);
                state_.currentOffY.store(offY, std::memory_order_relaxed);
            }
            state_.isZoomed.store(true, std::memory_order_release);

            // Enforce or release cursor confinement strictly matching Fixed vs Follow mode & user setting.
            if (!followMode && state_.fixedCursorClip.load(std::memory_order_acquire)) {
                applyFixedClip(fMag, offX, offY, vLeftI, vTopI, vWidthI, vHeightI);
            } else {
                releaseClip();
            }

            // Check if completely settled -> return to 0.0% CPU sleep!
            const bool panDone = (std::fabs(targetOffX - currentOffX) <= kPanSnapEpsilon) &&
                                 (std::fabs(targetOffY - currentOffY) <= kPanSnapEpsilon);
            if (!stillZoomAnimating && panDone && !dirty_.load(std::memory_order_acquire)) {
                break;
            }
        }
    }

    releaseClip();
    if (transformActive) {
        MagSetFullscreenTransform(1.0f, 0, 0);
    }
    state_.currentMag.store(1.0f, std::memory_order_release);
    state_.currentOffX.store(0, std::memory_order_relaxed);
    state_.currentOffY.store(0, std::memory_order_relaxed);
    state_.isZoomed.store(false, std::memory_order_release);
    MagUninitialize();
}

} // namespace silk
