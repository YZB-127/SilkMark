#pragma once

#include "snap_config.h"
#include <windows.h>
#include <winhttp.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace silk::snap {

// Self-contained, zero-third-party-dependency native C++20 DeepSeek Flash 1017 Multimodal API client.
// Uses Windows Imaging Component (WIC) for in-memory PNG/JPEG encoding and native WinHTTP for TLS + SSE streaming.
// Designed for drop-in integration into SilkMark without external DLLs.
class DeepSeekTranslator {
public:
    struct Callbacks {
        // Invoked on the worker thread whenever a streamed text delta arrives.
        std::function<void(const std::wstring& delta)> onDelta;
        // Invoked on the worker thread when translation finishes (success = true) or fails (errorMsg set).
        std::function<void(bool success, const std::wstring& errorMsg, uint32_t elapsedMs)> onFinished;
    };

    DeepSeekTranslator() = default;
    ~DeepSeekTranslator();

    DeepSeekTranslator(const DeepSeekTranslator&) = delete;
    DeepSeekTranslator& operator=(const DeepSeekTranslator&) = delete;

    // Encodes a top-down 32-bit BGRA pixel buffer in memory into PNG (or JPEG if PNG > 1.2 MB).
    static bool EncodeBgraToImage(const uint8_t* bgraPixels, int width, int height, int strideBytes,
                                  std::vector<uint8_t>& outBytes, std::string& outMime);

    // Starts an asynchronous streaming translation/vision-ask request. Cancels any prior in-flight request first.
    void StartTranslateAsync(const DeepSeekConfig& cfg,
                             std::vector<uint8_t> imageBytes,
                             std::string mimeType,
                             Callbacks callbacks,
                             std::wstring userPromptOverride = {});

    // Immediately aborts any in-flight HTTP request and joins the worker thread safely.
    void Cancel();

    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

private:
    struct HttpResult {
        bool ok = false;
        DWORD statusCode = 0;
        bool shouldRetryWithoutThinking = false;
        std::wstring errorMsg;
    };

    HttpResult ExecuteRequest(const DeepSeekConfig& cfg,
                              const std::string& payloadJson,
                              bool allowThinkingRetry,
                              const Callbacks& callbacks);

    void RegisterActiveHandles(HINTERNET hSession, HINTERNET hConnect, HINTERNET hRequest);
    void ClearActiveHandles();

    std::atomic<bool> running_{false};
    std::atomic<bool> cancelFlag_{false};
    std::mutex handleMutex_;
    HINTERNET activeRequest_ = nullptr;
    HINTERNET activeConnect_ = nullptr;
    HINTERNET activeSession_ = nullptr;
    std::thread worker_;
};

} // namespace silk::snap
