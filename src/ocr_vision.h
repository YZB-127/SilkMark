#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace silk::clicker {

struct OcrWordSpan {
    std::wstring text;
    RECT         screenRect{}; // Physical screen pixel rect
};

struct OcrItem {
    std::wstring             text;        // Line text (whitespace stripped for CJK display clarity)
    std::wstring             rawText;     // Original line text
    RECT                     screenRect{};// Physical screen pixel bounding rect
    POINT                    center{};    // Physical screen pixel center
    std::vector<OcrWordSpan> words;       // Word-level rects for exact sub-line click targeting
};

struct OcrMatch {
    bool         found = false;
    std::wstring matchedText;
    RECT         screenRect{};
    POINT        center{};
    int          itemIndex = -1;
};

struct VisionPreview {
    int                  imgW = 0;
    int                  imgH = 0;
    int                  srcOriginX = 0;
    int                  srcOriginY = 0;
    int                  srcWidth   = 0;
    int                  srcHeight  = 0;
    std::vector<uint8_t> bgraPixels; // Downscaled preview BGRA (alpha=255) for D2D bitmap display
    std::vector<OcrItem> items;
    OcrMatch             match;
    bool                 isStopHit = false;
    std::wstring         summary;
    double               elapsedMs = 0.0;
};

// Zero-dependency Offline OCR Vision Engine powered by built-in Windows 10/11 WinRT OcrEngine.
// Supports Simplified Chinese (zh-Hans-CN) + English natively with zero external DLLs or Python.
class VisionEngine {
public:
    struct LoopCallbacks {
        std::function<void(const std::wstring&)> onLog;
        std::function<void(std::shared_ptr<VisionPreview>)> onPreview;
        std::function<void(const std::wstring&)> onStop;
    };

    VisionEngine() = default;
    ~VisionEngine();

    // Captures the primary (or specified) screen region and runs offline Windows WinRT OCR.
    // Populates outPreview with a downscaled BGRA preview image when buildPreview is true.
    bool ScanScreen(
        const std::vector<std::wstring>& highlightKeywords,
        bool buildPreview,
        std::shared_ptr<VisionPreview>& outPreview,
        std::wstring& outError
    );

    // Runs offline Windows WinRT OCR directly on an in-memory top-down 32bpp BGRA image buffer.
    bool RecognizeBgraBuffer(
        const uint8_t* bgra,
        int width,
        int height,
        int originX,
        int originY,
        const std::vector<std::wstring>& highlightKeywords,
        bool buildPreview,
        std::shared_ptr<VisionPreview>& outPreview,
        std::wstring& outError
    );

    // Sub-line word-accurate keyword matcher (normalizes case & strips whitespace for Chinese WinRT OCR).
    static OcrMatch FindMatchingItem(
        const std::vector<OcrItem>& items,
        const std::vector<std::wstring>& keywords
    );

    // Splits comma/Chinese-comma separated keyword text into clean list.
    static std::vector<std::wstring> SplitKeywords(const std::wstring& raw);

    bool StartVisionLoop(
        std::vector<std::wstring> targetKeywords,
        std::vector<std::wstring> stopKeywords,
        float intervalSec,
        bool humanize,
        int maxHits,
        LoopCallbacks cb
    );

    void Stop(const std::wstring& reason = L"用户手动停止");
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

private:
    void WorkerLoop(
        std::vector<std::wstring> targetKeywords,
        std::vector<std::wstring> stopKeywords,
        float intervalSec,
        bool humanize,
        int maxHits
    );
    bool WaitInterruptibleMs(double ms, std::wstring& outReason);

    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};

    std::mutex cbMutex_;
    LoopCallbacks cb_{};
    std::wstring stopReasonOverride_;

    std::mutex engineMutex_;
    void* cachedOcrEngineAbi_ = nullptr; // Cached WinRT OcrEngine ABI pointer (avoids ~35ms reload per scan)

    std::thread worker_;
};

} // namespace silk::clicker
