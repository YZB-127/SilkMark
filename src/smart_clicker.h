#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace silk::clicker {

struct ClickerConfig {
    bool         fixedMode         = false;  // false = follow cursor, true = fixed (fixedX, fixedY)
    int          fixedX            = 500;
    int          fixedY            = 500;
    bool         rightButton       = false;  // false = left, true = right
    bool         doubleClick       = false;  // false = single, true = double
    float        intervalMs        = 120.0f; // 25 .. 1500 ms
    int          maxClicks         = 0;      // 0 = unlimited
    bool         humanize          = true;   // Clamped Gaussian timing + spatial jitter
    float        jitterPx          = 2.0f;   // 0 .. 15 px
    float        timeJitter        = 0.25f;  // sigma ratio
    bool         cornerFailsafe    = true;   // Top-left (<=8, <=8) emergency stop
    bool         lockWindow        = false;  // Pause if foreground window changes
    std::wstring lockedWindowTitle;
};

struct ClickerStats {
    int   totalClicks = 0;
    float currentCps  = 0.0f;
    bool  running     = false;
};

// Low-level Win32 input & safety helpers shared with VisionEngine and WorkflowExecutor.
POINT        GetCursorPosScreen();
std::wstring GetForegroundWindowTitle();
bool         IsCornerFailsafeTriggered(int margin = 8);
bool         IsEscapeKeyDown();

// Performs a Win32 mouse click via SendInput, optionally with clamped Gaussian spatial jitter.
// Pass useExplicitPos=false to click at the current cursor position.
POINT PerformClick(
    bool useExplicitPos,
    int x,
    int y,
    bool rightButton = false,
    bool doubleClick = false,
    bool humanize = false,
    float jitterPx = 4.0f
);

// Computes delay (in milliseconds) until next click using clamped Gaussian distribution when humanized.
double ComputeNextIntervalMs(double baseIntervalMs, bool humanize, double strength = 0.25);

// High-DPI native Win32 dark-mode text input modal dialog (zero external dependencies).
// Used by Workbench SmartClicker pages for editing coordinates, keywords, prompts, and workflow JSON.
bool OpenTextInputDialog(
    HWND parentHwnd,
    const wchar_t* title,
    const wchar_t* label,
    std::wstring& inOutText,
    bool multiline = false,
    bool monospace = false
);

// Native C++20 Smart Clicker engine with Gaussian humanization, live CPS telemetry, and 3x safety guards.
class SmartClickerEngine {
public:
    struct Callbacks {
        std::function<void(const std::wstring&)> onLog;
        std::function<void(const ClickerStats&)> onStats;
        std::function<void(const std::wstring&)> onStop;
    };

    SmartClickerEngine() = default;
    ~SmartClickerEngine();

    bool Start(const ClickerConfig& cfg, Callbacks cb);
    void Stop(const std::wstring& reason = L"用户手动停止");
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

    ClickerStats GetStats() const;

private:
    void RunLoop(ClickerConfig cfg);
    bool WaitInterruptibleMs(double ms, bool checkCornerFailsafe, std::wstring& outReason);

    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};
    std::atomic<int>  totalClicks_{0};
    std::atomic<float> currentCps_{0.0f};

    std::mutex cbMutex_;
    Callbacks cb_{};
    std::wstring stopReasonOverride_;

    std::thread worker_;
};

} // namespace silk::clicker
