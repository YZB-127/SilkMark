#pragma once

#include "ocr_vision.h"
#include "snap_config.h"
#include <windows.h>
#include <atomic>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace silk::clicker {

enum class StepAction : uint8_t {
    Wait,
    ClickText,
    ClickPos,
    ClickHere
};

struct WorkflowStep {
    StepAction   action      = StepAction::Wait;
    double       seconds     = 1.0;
    std::wstring text;
    int          x           = 500;
    int          y           = 500;
    int          count       = 5;
    int          intervalMs  = 150;
    bool         rightButton = false;
    bool         doubleClick = false;
    std::wstring desc;
};

struct WorkflowPlan {
    std::wstring              name;
    int                       repeat   = 1;
    bool                      humanize = true;
    std::wstring              stopIfText;
    std::wstring              source;
    std::vector<WorkflowStep> steps;
};

// Built-in zero-config offline Chinese NLP instruction parser.
WorkflowPlan OfflineParseInstruction(const std::wstring& prompt);

// Pretty-prints a WorkflowPlan as readable indented JSON (UTF-16).
std::wstring WorkflowPlanToJson(const WorkflowPlan& plan);

// Parses a JSON string (with or without markdown fences) into a WorkflowPlan.
bool ParseWorkflowPlanJson(const std::wstring& jsonText, WorkflowPlan& outPlan, std::wstring& outError);

// Calls configured DeepSeek/OpenAI-compatible API via WinHTTP if apiKey is present,
// otherwise falls back seamlessly to OfflineParseInstruction.
WorkflowPlan GenerateWorkflow(
    const std::wstring& prompt,
    const silk::snap::DeepSeekConfig& apiCfg,
    std::wstring& outStatusNote
);

// Executes structured WorkflowPlan step-by-step on a background thread with ESC & corner failsafe.
class WorkflowExecutor {
public:
    struct Callbacks {
        std::function<void(const std::wstring&)> onLog;
        std::function<void(const std::wstring&)> onStop;
    };

    explicit WorkflowExecutor(VisionEngine& vision) : vision_(vision) {}
    ~WorkflowExecutor();

    bool Start(const WorkflowPlan& plan, Callbacks cb);
    void Stop(const std::wstring& reason = L"用户手动停止");
    bool IsRunning() const { return running_.load(std::memory_order_acquire); }

private:
    void RunWorker(WorkflowPlan plan);
    bool WaitInterruptibleMs(double ms, std::wstring& outReason);

    VisionEngine& vision_;
    std::atomic<bool> running_{false};
    std::atomic<bool> stopRequested_{false};

    std::mutex cbMutex_;
    Callbacks cb_{};
    std::wstring stopReasonOverride_;

    std::thread worker_;
};

} // namespace silk::clicker
