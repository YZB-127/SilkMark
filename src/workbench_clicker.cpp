#include "workbench_window.h"

#include <commdlg.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <random>
#include <sstream>

#pragma comment(lib, "comdlg32.lib")

namespace silk {

namespace {

constexpr float kClkGap = 16.0f;

std::wstring FormatNowHms() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[16]{};
    swprintf_s(buf, L"%02u:%02u:%02u", st.wHour, st.wMinute, st.wSecond);
    return buf;
}

bool ParseTwoInts(const std::wstring& s, int& outA, int& outB) {
    std::wstring clean = s;
    for (wchar_t& c : clean) {
        if (c == L',' || c == L'，' || c == L';' || c == L':' || c == L'(' || c == L')' || c == L'（' || c == L'）') {
            c = L' ';
        }
    }
    std::wistringstream iss(clean);
    return static_cast<bool>(iss >> outA >> outB);
}

static constexpr const wchar_t* kPresetPrompts[3] = {
    L"每隔1秒找屏幕上的「点我领取」并点击，一共执行5次",
    L"在当前位置每秒点击6次，一共连点15次",
    L"先找屏幕上的「下一步」点击，等待1.5秒，如果出现「已完成」就停止，循环8次"
};

} // namespace

void WorkbenchWindow::InitSmartClickerDefaults() {
    currentPlan_ = silk::clicker::OfflineParseInstruction(plannerPrompt_);
    currentPlanJson_ = silk::clicker::WorkflowPlanToJson(currentPlan_);
    hasGeneratedPlan_ = true;

    AppendClickerLog(L"智点 AI（原生 C++20 重构版）已就绪！全局快捷键：F6 启停连点 | F7 拾取坐标 | ESC 紧急急停");
    AppendClickerLog(L"提示：内置 Windows 离线 OCR（零 Python/ONNX 依赖），可在「互动靶场」安全体验落点热力与 AI 追字点击。");
}

void WorkbenchWindow::ShutdownSmartClickerEngines() {
    clickerShuttingDown_.store(true, std::memory_order_release);
    clickerEngine_.Stop(L"关闭程序");
    visionEngine_.Stop(L"关闭程序");
    workflowExecutor_.Stop(L"关闭程序");
    if (ocrPreviewThread_.joinable()) {
        ocrPreviewThread_.join();
    }
    if (workflowGenThread_.joinable()) {
        workflowGenThread_.join();
    }
}

bool WorkbenchWindow::IsAnySmartClickerRunning() const {
    return clickerEngine_.IsRunning() || visionEngine_.IsRunning() || workflowExecutor_.IsRunning();
}

void WorkbenchWindow::StopAllSmartClickerTasks(const std::wstring& reason) {
    if (clickerEngine_.IsRunning())    clickerEngine_.Stop(reason);
    if (visionEngine_.IsRunning())     visionEngine_.Stop(reason);
    if (workflowExecutor_.IsRunning()) workflowExecutor_.Stop(reason);
    PostClickerUiSync();
}

void WorkbenchWindow::OpenSmartClickerPage() {
    activePage_ = 2; // 智点 AI is Page 2 under 核心能力
    snapCfg_ = silk::snap::LoadSnapConfig();
    scrollY_ = 0.0f;
    layoutDirty_ = true;
    uiLayerDirty_ = true;
    Show();
}

void WorkbenchWindow::PostClickerUiSync() {
    if (hwnd_) {
        PostMessageW(hwnd_, kMsgClickerUiSync, 0, 0);
    }
}

void WorkbenchWindow::AppendClickerLog(const std::wstring& msg) {
    const std::wstring line = L"[" + FormatNowHms() + L"] " + msg;
    {
        std::lock_guard<std::mutex> lk(clickerUiMutex_);
        clickerLogs_.push_back(line);
        if (clickerLogs_.size() > 400) {
            clickerLogs_.erase(clickerLogs_.begin(), clickerLogs_.begin() + 100);
        }
    }
    PostClickerUiSync();
}

void WorkbenchWindow::PickClickerCoordinate() {
    const POINT pt = silk::clicker::GetCursorPosScreen();
    clickerCfg_.fixedX = pt.x;
    clickerCfg_.fixedY = pt.y;
    wchar_t buf[96]{};
    swprintf_s(buf, L"[拾取坐标] 已锁定固定坐标 (%ld, %ld)", pt.x, pt.y);
    AppendClickerLog(buf);
}

void WorkbenchWindow::ToggleSmartClicker() {
    if (clickerEngine_.IsRunning()) {
        clickerEngine_.Stop(L"用户按下停止");
        PostClickerUiSync();
        return;
    }
    if (visionEngine_.IsRunning() || workflowExecutor_.IsRunning()) {
        StopAllSmartClickerTasks(L"切换至智能连点");
    }

    silk::clicker::ClickerConfig cfg = clickerCfg_;
    if (cfg.lockWindow) {
        cfg.lockedWindowTitle = silk::clicker::GetForegroundWindowTitle();
        clickerCfg_.lockedWindowTitle = cfg.lockedWindowTitle;
    } else {
        cfg.lockedWindowTitle.clear();
    }

    silk::clicker::SmartClickerEngine::Callbacks cb{};
    cb.onLog = [this](const std::wstring& m) { AppendClickerLog(m); };
    cb.onStats = [this](const silk::clicker::ClickerStats&) { PostClickerUiSync(); };
    cb.onStop = [this](const std::wstring&) { PostClickerUiSync(); };
    clickerEngine_.Start(cfg, std::move(cb));
    PostClickerUiSync();
}

void WorkbenchWindow::RunSingleOcrPreviewAsync() {
    if (visionScanningOnce_.exchange(true, std::memory_order_acq_rel)) return;
    if (ocrPreviewThread_.joinable()) {
        ocrPreviewThread_.join();
    }
    const auto targets = silk::clicker::VisionEngine::SplitKeywords(visionTargetText_);
    AppendClickerLog(L"[视觉预览] 正在调用 Windows 离线 OCR 扫描屏幕...");
    PostClickerUiSync();

    ocrPreviewThread_ = std::thread([this, targets]() {
        std::shared_ptr<silk::clicker::VisionPreview> pv;
        std::wstring err;
        const bool ok = visionEngine_.ScanScreen(targets, true, pv, err);
        if (!clickerShuttingDown_.load(std::memory_order_acquire)) {
            if (ok && pv) {
                wchar_t sbuf[256]{};
                if (pv->match.found) {
                    swprintf_s(sbuf, L"识别 %zu 行文字，命中「%s」@ (%ld, %ld)（耗时 %.0fms）",
                               pv->items.size(), pv->match.matchedText.c_str(),
                               pv->match.center.x, pv->match.center.y, pv->elapsedMs);
                } else {
                    swprintf_s(sbuf, L"识别 %zu 行文字，未命中目标（耗时 %.0fms）",
                               pv->items.size(), pv->elapsedMs);
                }
                pv->summary = sbuf;
                {
                    std::lock_guard<std::mutex> lk(clickerUiMutex_);
                    latestVisionPreview_ = pv;
                    ++visionPreviewGen_;
                }
                AppendClickerLog(std::wstring(L"[视觉预览] ") + sbuf);
            } else {
                AppendClickerLog(L"[视觉错误] " + (err.empty() ? L"扫描失败" : err));
            }
            visionScanningOnce_.store(false, std::memory_order_release);
            PostClickerUiSync();
        } else {
            visionScanningOnce_.store(false, std::memory_order_release);
        }
    });
}

void WorkbenchWindow::ToggleVisionTracking() {
    if (visionEngine_.IsRunning()) {
        visionEngine_.Stop(L"用户手动停止");
        PostClickerUiSync();
        return;
    }
    if (clickerEngine_.IsRunning() || workflowExecutor_.IsRunning()) {
        StopAllSmartClickerTasks(L"切换至 AI 视觉追踪");
    }

    auto targets = silk::clicker::VisionEngine::SplitKeywords(visionTargetText_);
    if (targets.empty()) {
        AppendClickerLog(L"[视觉提示] 请先点击「目标文字」输入至少一个关键词！");
        return;
    }
    auto stops = silk::clicker::VisionEngine::SplitKeywords(visionStopText_);

    silk::clicker::VisionEngine::LoopCallbacks cb{};
    cb.onLog = [this](const std::wstring& m) { AppendClickerLog(m); };
    cb.onPreview = [this](std::shared_ptr<silk::clicker::VisionPreview> pv) {
        {
            std::lock_guard<std::mutex> lk(clickerUiMutex_);
            latestVisionPreview_ = std::move(pv);
            ++visionPreviewGen_;
        }
        PostClickerUiSync();
    };
    cb.onStop = [this](const std::wstring&) { PostClickerUiSync(); };

    visionEngine_.StartVisionLoop(
        std::move(targets), std::move(stops), visionIntervalSec_, clickerCfg_.humanize, 0, std::move(cb));
    PostClickerUiSync();
}

void WorkbenchWindow::GenerateWorkflowAsync() {
    if (plannerGenerating_.exchange(true, std::memory_order_acq_rel)) return;
    if (workflowGenThread_.joinable()) {
        workflowGenThread_.join();
    }
    plannerStatusNote_ = L"正在解析自然语言指令并生成结构化流程...";
    PostClickerUiSync();

    const std::wstring promptCopy = plannerPrompt_;
    const silk::snap::DeepSeekConfig apiCopy = silk::snap::LoadSnapConfig();
    snapCfg_ = apiCopy;

    workflowGenThread_ = std::thread([this, promptCopy, apiCopy]() {
        std::wstring note;
        silk::clicker::WorkflowPlan plan = silk::clicker::GenerateWorkflow(promptCopy, apiCopy, note);
        std::wstring jsonStr = silk::clicker::WorkflowPlanToJson(plan);
        if (!clickerShuttingDown_.load(std::memory_order_acquire)) {
            {
                std::lock_guard<std::mutex> lk(clickerUiMutex_);
                currentPlan_ = std::move(plan);
                currentPlanJson_ = std::move(jsonStr);
                hasGeneratedPlan_ = true;
                plannerStatusNote_ = note;
            }
            plannerGenerating_.store(false, std::memory_order_release);
            AppendClickerLog(L"[AI规划] " + note + L" | 指令：" + promptCopy);
        } else {
            plannerGenerating_.store(false, std::memory_order_release);
        }
    });
}

void WorkbenchWindow::ToggleWorkflowExecution() {
    if (workflowExecutor_.IsRunning()) {
        workflowExecutor_.Stop(L"用户手动停止");
        PostClickerUiSync();
        return;
    }
    if (clickerEngine_.IsRunning() || visionEngine_.IsRunning()) {
        StopAllSmartClickerTasks(L"切换至 AI 流程执行");
    }

    silk::clicker::WorkflowPlan planCopy;
    {
        std::lock_guard<std::mutex> lk(clickerUiMutex_);
        if (!hasGeneratedPlan_ || currentPlan_.steps.empty()) {
            AppendClickerLog(L"[流程提示] 请先点击「AI 生成流程」生成有效脚本！");
            return;
        }
        planCopy = currentPlan_;
    }

    silk::clicker::WorkflowExecutor::Callbacks cb{};
    cb.onLog = [this](const std::wstring& m) { AppendClickerLog(m); };
    cb.onStop = [this](const std::wstring&) { PostClickerUiSync(); };
    workflowExecutor_.Start(planCopy, std::move(cb));
    PostClickerUiSync();
}

void WorkbenchWindow::ExportClickerLogsToTxt() {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t fileBuf[MAX_PATH]{};
    swprintf_s(fileBuf, L"SilkMark_智点AI_运行日志_%04u%02u%02u_%02u%02u%02u.txt",
               st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"文本文件 (*.txt)\0*.txt\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.lpstrDefExt = L"txt";
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;
    if (!GetSaveFileNameW(&ofn)) return;

    std::wstring all = L"=== SilkMark 智点 AI（SmartClicker）运行日志 ===\r\n";
    {
        std::lock_guard<std::mutex> lk(clickerUiMutex_);
        for (const auto& line : clickerLogs_) {
            all += line + L"\r\n";
        }
    }
    const std::string utf8 = "\xEF\xBB\xBF" + silk::snap::WideToUtf8(all);
    HANDLE hFile = CreateFileW(fileBuf, GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
        CloseHandle(hFile);
        AppendClickerLog(std::wstring(L"[导出] 日志已保存至 ") + fileBuf);
    }
}

// ---------------------------------------------------------------------------
// Layout & Hit-Test Registration for Page 4 (智点 AI)
// ---------------------------------------------------------------------------
float WorkbenchWindow::LayoutSmartClickerPage(const CanvasFrame& f) {
    auto addHit = [&](ControlId id, D2D1_RECT_F r) {
        r.top    -= scrollY_;
        r.bottom -= scrollY_;
        if (r.bottom <= f.viewTop || r.top >= f.viewBottom) return;
        r.top    = std::max(r.top, f.viewTop);
        r.bottom = std::min(r.bottom, f.viewBottom);
        hitRects_.push_back({id, r});
    };
    auto addCard = [&](float l, float t, float r, float b, float rad) {
        t -= scrollY_;
        b -= scrollY_;
        if (b <= f.viewTop + 2.0f || t >= f.viewBottom - 2.0f) return;
        cachedGlassCards_.push_back({l, std::max(t, f.viewTop), r, std::min(b, f.viewBottom), rad});
    };

    const float headerY = f.contentTop;
    const float tabBarY = headerY + 56.0f;
    const float tabH = 38.0f;
    const float tabGap = 8.0f;
    const float tabW = (f.contentW - tabGap * 4.0f) / 5.0f;
    static constexpr ControlId kSubTabIds[5] = {
        ControlId::ClkSubTabClicker,
        ControlId::ClkSubTabVision,
        ControlId::ClkSubTabPlanner,
        ControlId::ClkSubTabPlayground,
        ControlId::ClkSubTabLogs
    };
    for (int i = 0; i < 5; ++i) {
        const float tx = f.contentX + static_cast<float>(i) * (tabW + tabGap);
        addHit(kSubTabIds[i], D2D1::RectF(tx, tabBarY, tx + tabW, tabBarY + tabH));
    }

    const float bodyY = tabBarY + tabH + 14.0f;
    const float colW = (f.contentW - kClkGap) * 0.5f;
    const float leftX = f.contentX;
    const float rightX = f.contentX + colW + kClkGap;

    if (clickerSubTab_ == 0) {
        // Sub-tab 0: Smart Clicker
        const float row1H = 296.0f;
        const float row2Y = bodyY + row1H + kClkGap;
        const float row2H = 118.0f;
        addCard(leftX,  bodyY, leftX  + colW, bodyY + row1H, 14.0f);
        addCard(rightX, bodyY, rightX + colW, bodyY + row1H, 14.0f);
        addCard(f.contentX, row2Y, f.contentX + f.contentW, row2Y + row2H, 14.0f);

        // Left card controls
        {
            const float cx = leftX + 20.0f;
            const float cw = colW - 40.0f;
            const float halfSeg = (cw - 8.0f) * 0.5f;
            addHit(ControlId::ClkSegModeFollow, D2D1::RectF(cx, bodyY + 54.0f, cx + halfSeg, bodyY + 90.0f));
            addHit(ControlId::ClkSegModeFixed,  D2D1::RectF(cx + halfSeg + 8.0f, bodyY + 54.0f, cx + cw, bodyY + 90.0f));

            const float pickW = 104.0f;
            addHit(ControlId::ClkBtnEditCoords, D2D1::RectF(cx, bodyY + 102.0f, cx + cw - pickW - 8.0f, bodyY + 136.0f));
            addHit(ControlId::ClkBtnPickCoords, D2D1::RectF(cx + cw - pickW, bodyY + 102.0f, cx + cw, bodyY + 136.0f));

            const float qW = (cw - 18.0f) * 0.25f;
            const float bY = bodyY + 148.0f;
            addHit(ControlId::ClkSegBtnLeft,    D2D1::RectF(cx, bY, cx + qW, bY + 34.0f));
            addHit(ControlId::ClkSegBtnRight,   D2D1::RectF(cx + qW + 4.0f, bY, cx + qW * 2.0f + 4.0f, bY + 34.0f));
            addHit(ControlId::ClkSegTypeSingle, D2D1::RectF(cx + qW * 2.0f + 14.0f, bY, cx + qW * 3.0f + 14.0f, bY + 34.0f));
            addHit(ControlId::ClkSegTypeDouble, D2D1::RectF(cx + qW * 3.0f + 18.0f, bY, cx + cw, bY + 34.0f));

            clkSliderIntervalTrack_ = D2D1::RectF(cx, bodyY + 218.0f, cx + cw, bodyY + 225.0f);
            addHit(ControlId::ClkSliderInterval, D2D1::RectF(cx - 4.0f, bodyY + 204.0f, cx + cw + 4.0f, bodyY + 238.0f));

            addHit(ControlId::ClkBtnEditMaxClicks, D2D1::RectF(cx + cw - 118.0f, bodyY + 248.0f, cx + cw, bodyY + 278.0f));
        }

        // Right card controls
        {
            const float cx = rightX + 20.0f;
            const float cw = colW - 40.0f;
            addHit(ControlId::ClkToggleHumanize, D2D1::RectF(cx + cw - 46.0f, bodyY + 58.0f, cx + cw, bodyY + 82.0f));

            clkSliderJitterTrack_ = D2D1::RectF(cx, bodyY + 128.0f, cx + cw, bodyY + 135.0f);
            addHit(ControlId::ClkSliderJitter, D2D1::RectF(cx - 4.0f, bodyY + 114.0f, cx + cw + 4.0f, bodyY + 148.0f));

            addHit(ControlId::ClkToggleFailsafe, D2D1::RectF(cx + cw - 46.0f, bodyY + 162.0f, cx + cw, bodyY + 186.0f));
            addHit(ControlId::ClkToggleLockWin,  D2D1::RectF(cx + cw - 46.0f, bodyY + 206.0f, cx + cw, bodyY + 230.0f));
        }

        // Bottom telemetry & big toggle button
        const float btnW = 236.0f;
        addHit(ControlId::ClkBtnToggleRun,
               D2D1::RectF(f.contentX + f.contentW - 22.0f - btnW, row2Y + 33.0f,
                           f.contentX + f.contentW - 22.0f, row2Y + 85.0f));

        return row2Y + row2H + 24.0f;
    }

    if (clickerSubTab_ == 1) {
        // Sub-tab 1: Vision OCR
        const float ctrlH = 180.0f;
        const float prevY = bodyY + ctrlH + kClkGap;
        const float prevH = 380.0f;
        addCard(f.contentX, bodyY, f.contentX + f.contentW, bodyY + ctrlH, 14.0f);
        addCard(f.contentX, prevY, f.contentX + f.contentW, prevY + prevH, 14.0f);

        const float cx = f.contentX + 20.0f;
        const float cw = f.contentW - 40.0f;
        const float halfW = (cw - 16.0f) * 0.5f;
        addHit(ControlId::ClkBtnEditVisionTarget, D2D1::RectF(cx, bodyY + 72.0f, cx + halfW, bodyY + 104.0f));
        addHit(ControlId::ClkBtnEditVisionStop,   D2D1::RectF(cx + halfW + 16.0f, bodyY + 72.0f, cx + cw, bodyY + 104.0f));

        const float slW = std::min(300.0f, cw * 0.36f);
        clkSliderVisionTrack_ = D2D1::RectF(cx, bodyY + 144.0f, cx + slW, bodyY + 151.0f);
        addHit(ControlId::ClkSliderVisionInterval, D2D1::RectF(cx - 4.0f, bodyY + 130.0f, cx + slW + 4.0f, bodyY + 164.0f));

        const float bToggleW = 196.0f;
        const float bScanW = 148.0f;
        const float bY = bodyY + 124.0f;
        addHit(ControlId::ClkBtnVisionToggle,   D2D1::RectF(cx + cw - bToggleW, bY, cx + cw, bY + 38.0f));
        addHit(ControlId::ClkBtnVisionScanOnce, D2D1::RectF(cx + cw - bToggleW - 10.0f - bScanW, bY, cx + cw - bToggleW - 10.0f, bY + 38.0f));

        return prevY + prevH + 24.0f;
    }

    if (clickerSubTab_ == 2) {
        // Sub-tab 2: AI Planner
        const float inH = 226.0f;
        const float outY = bodyY + inH + kClkGap;
        const float outH = 336.0f;
        addCard(f.contentX, bodyY, f.contentX + f.contentW, bodyY + inH, 14.0f);
        addCard(f.contentX, outY,  f.contentX + f.contentW, outY + outH, 14.0f);

        const float cx = f.contentX + 20.0f;
        const float cw = f.contentW - 40.0f;
        float px = cx + 76.0f;
        const float pw[3] = {112.0f, 98.0f, 128.0f};
        static constexpr ControlId kPreIds[3] = {
            ControlId::ClkBtnPreset0, ControlId::ClkBtnPreset1, ControlId::ClkBtnPreset2
        };
        for (int i = 0; i < 3; ++i) {
            addHit(kPreIds[i], D2D1::RectF(px, bodyY + 52.0f, px + pw[i], bodyY + 78.0f));
            px += pw[i] + 8.0f;
        }
        addHit(ControlId::ClkBtnEditPrompt, D2D1::RectF(cx, bodyY + 88.0f, cx + cw, bodyY + 150.0f));

        const float actY = bodyY + 168.0f;
        const float runW = 148.0f;
        const float genW = 156.0f;
        const float apiW = 108.0f;
        addHit(ControlId::ClkBtnTogglePlan,   D2D1::RectF(cx + cw - runW, actY, cx + cw, actY + 38.0f));
        addHit(ControlId::ClkBtnGeneratePlan, D2D1::RectF(cx + cw - runW - 10.0f - genW, actY, cx + cw - runW - 10.0f, actY + 38.0f));
        addHit(ControlId::ClkBtnPlanApiConfig,D2D1::RectF(cx + cw - runW - 20.0f - genW - apiW, actY, cx + cw - runW - 20.0f - genW, actY + 38.0f));

        addHit(ControlId::ClkBtnEditPlanJson, D2D1::RectF(f.contentX + f.contentW - 20.0f - 116.0f, outY + 14.0f, f.contentX + f.contentW - 20.0f, outY + 42.0f));
        return outY + outH + 24.0f;
    }

    if (clickerSubTab_ == 3) {
        // Sub-tab 3: Interactive Playground
        const float cardH = 490.0f;
        addCard(leftX,  bodyY, leftX  + colW, bodyY + cardH, 14.0f);
        addCard(rightX, bodyY, rightX + colW, bodyY + cardH, 14.0f);

        // Left: Bullseye heatmap canvas + reset button
        clkPgBullseyeRect_ = D2D1::RectF(leftX + 20.0f, bodyY + 82.0f, leftX + colW - 20.0f, bodyY + cardH - 64.0f);
        addHit(ControlId::ClkPgBullseyeArea, clkPgBullseyeRect_);
        addHit(ControlId::ClkBtnPgReset, D2D1::RectF(leftX + (colW - 156.0f) * 0.5f, bodyY + cardH - 50.0f,
                                                     leftX + (colW + 156.0f) * 0.5f, bodyY + cardH - 16.0f));

        // Right: Moving OCR Target arena + button
        clkPgArenaRect_ = D2D1::RectF(rightX + 20.0f, bodyY + 82.0f, rightX + colW - 20.0f, bodyY + cardH - 20.0f);
        const float aw = clkPgArenaRect_.right - clkPgArenaRect_.left;
        const float ah = clkPgArenaRect_.bottom - clkPgArenaRect_.top;
        const float bw = 136.0f;
        const float bh = 48.0f;
        const float tcx = clkPgArenaRect_.left + std::clamp(pgTargetRelX_, 0.16f, 0.84f) * aw;
        const float tcy = clkPgArenaRect_.top  + std::clamp(pgTargetRelY_, 0.16f, 0.84f) * ah;
        clkPgMovingTargetRect_ = D2D1::RectF(tcx - bw * 0.5f, tcy - bh * 0.5f, tcx + bw * 0.5f, tcy + bh * 0.5f);
        addHit(ControlId::ClkBtnPgMovingTarget, clkPgMovingTargetRect_);

        return bodyY + cardH + 24.0f;
    }

    // Sub-tab 4: Logs
    const float logH = 510.0f;
    addCard(f.contentX, bodyY, f.contentX + f.contentW, bodyY + logH, 14.0f);
    const float bxR = f.contentX + f.contentW - 20.0f;
    addHit(ControlId::ClkBtnClearLogs,  D2D1::RectF(bxR - 92.0f, bodyY + 50.0f, bxR, bodyY + 82.0f));
    addHit(ControlId::ClkBtnExportLogs, D2D1::RectF(bxR - 92.0f - 10.0f - 166.0f, bodyY + 50.0f, bxR - 92.0f - 10.0f, bodyY + 82.0f));
    return bodyY + logH + 24.0f;
}

// ---------------------------------------------------------------------------
// Direct2D Rendering for Page 4 (智点 AI) — Unified across all 6 Themes!
// ---------------------------------------------------------------------------
void WorkbenchWindow::DrawSmartClickerPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kRed     = ThemeRgb(th.accentDanger);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);
    const D2D1_COLOR_F boxBg    = ThemeRgb(th.grooveRgb, th.grooveAlpha);
    const D2D1_COLOR_F boxRim   = ThemeRgb(th.borderRgb, th.borderAlpha * 0.85f);

    const float headerY = f.contentTop;
    DrawTextStr(rt, L"智点 AI（SmartClicker）", fmtPageTitle_.Get(),
                D2D1::RectF(f.contentX, headerY, f.contentX + 320.0f, headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"原生 C++20 拟人化连点 · Windows 离线 OCR 视觉找字 · 自然语言脚本 · F6 启停 / F7 拾取 / ESC 急停",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, headerY + 30.0f, f.contentX + f.contentW - 150.0f, headerY + 50.0f), cMuted);

    // Top-right live status badge
    const bool clkRun = clickerEngine_.IsRunning();
    const bool visRun = visionEngine_.IsRunning();
    const bool wfRun  = workflowExecutor_.IsRunning();
    std::wstring statusTxt = L"● 待机中";
    D2D1_COLOR_F statusCol = kGreen;
    if (clkRun)      { statusTxt = L"● 连点运行中"; statusCol = kRed; }
    else if (visRun) { statusTxt = L"● 视觉追踪中"; statusCol = kAmber; }
    else if (wfRun)  { statusTxt = L"● AI 流程运行中"; statusCol = kViolet; }

    D2D1_RECT_F stPill = D2D1::RectF(f.contentX + f.contentW - 134.0f, headerY + 4.0f, f.contentX + f.contentW, headerY + 32.0f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(stPill, 8.0f, 8.0f), Solid(rt, D2D1::ColorF(statusCol.r, statusCol.g, statusCol.b, 0.16f)));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(stPill, 8.0f, 8.0f), Solid(rt, D2D1::ColorF(statusCol.r, statusCol.g, statusCol.b, 0.55f)), 1.0f);
    DrawTextStr(rt, statusTxt, fmtBtn_.Get(), stPill, statusCol);

    // 5 Sub-Tab Segmented Switcher
    const float tabBarY = headerY + 56.0f;
    const float tabH = 38.0f;
    const float tabGap = 8.0f;
    const float tabW = (f.contentW - tabGap * 4.0f) / 5.0f;
    struct SubTabDef { ControlId id; std::wstring_view label; D2D1_COLOR_F acc; };
    const SubTabDef tabs[5] = {
        {ControlId::ClkSubTabClicker,    L"智能连点",   kCyan},
        {ControlId::ClkSubTabVision,     L"视觉找字",   kGreen},
        {ControlId::ClkSubTabPlanner,    L"一句话脚本", kViolet},
        {ControlId::ClkSubTabPlayground, L"互动靶场",   kAmber},
        {ControlId::ClkSubTabLogs,       L"运行日志",   kBlue},
    };
    for (int i = 0; i < 5; ++i) {
        const float tx = f.contentX + static_cast<float>(i) * (tabW + tabGap);
        D2D1_RECT_F tr = D2D1::RectF(tx, tabBarY, tx + tabW, tabBarY + tabH);
        const bool sel = (clickerSubTab_ == i);
        const bool hov = (hoveredId_ == tabs[i].id);
        D2D1_ROUNDED_RECT trr = D2D1::RoundedRect(tr, 9.5f, 9.5f);
        if (sel) {
            rt->FillRoundedRectangle(trr, Solid(rt, D2D1::ColorF(tabs[i].acc.r, tabs[i].acc.g, tabs[i].acc.b, th.isLight ? 0.18f : 0.24f)));
            rt->DrawRoundedRectangle(trr, Solid(rt, D2D1::ColorF(tabs[i].acc.r, tabs[i].acc.g, tabs[i].acc.b, 0.72f)), 1.2f);
        } else {
            rt->FillRoundedRectangle(trr, Solid(rt, ThemeRgb(th.btnRgb, hov ? th.btnAlpha * 1.35f : th.btnAlpha * 0.85f)));
            rt->DrawRoundedRectangle(trr, Solid(rt, boxRim), 1.0f);
        }
        DrawTextStr(rt, tabs[i].label, fmtBtn_.Get(), tr,
                    sel ? (th.isLight ? tabs[i].acc : ThemeRgb(0xFFFFFF)) : (hov ? cPrimary : cMuted));
    }

    const float bodyY = tabBarY + tabH + 14.0f;
    const float colW = (f.contentW - kClkGap) * 0.5f;
    const float leftX = f.contentX;
    const float rightX = f.contentX + colW + kClkGap;

    // -----------------------------------------------------------------------
    // SUB-TAB 0: 智能连点
    // -----------------------------------------------------------------------
    if (clickerSubTab_ == 0) {
        const float row1H = 296.0f;
        const float row2Y = bodyY + row1H + kClkGap;
        const float row2H = 118.0f;

        DrawCard(rt, D2D1::RectF(leftX, bodyY, leftX + colW, bodyY + row1H), L"基础点击参数", L"F6 启停", kCyan, th);
        {
            const float cx = leftX + 20.0f;
            const float cw = colW - 40.0f;
            const float halfSeg = (cw - 8.0f) * 0.5f;
            DrawSegment(rt,
                D2D1::RectF(cx, bodyY + 54.0f, cx + halfSeg, bodyY + 90.0f),
                D2D1::RectF(cx + halfSeg + 8.0f, bodyY + 54.0f, cx + cw, bodyY + 90.0f),
                L"跟随鼠标", L"固定坐标", clickerCfg_.fixedMode, hoveredId_,
                ControlId::ClkSegModeFollow, ControlId::ClkSegModeFixed, kCyan, kBlue, th);

            const float pickW = 104.0f;
            D2D1_RECT_F coordBox = D2D1::RectF(cx, bodyY + 102.0f, cx + cw - pickW - 8.0f, bodyY + 136.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(coordBox, 7.5f, 7.5f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(coordBox, 7.5f, 7.5f),
                                     Solid(rt, hoveredId_ == ControlId::ClkBtnEditCoords ? kCyan : boxRim), 1.0f);
            wchar_t cbuf[64]{};
            swprintf_s(cbuf, L"固定坐标：X=%d, Y=%d（点击修改）", clickerCfg_.fixedX, clickerCfg_.fixedY);
            DrawTextStr(rt, cbuf, fmtSmall_.Get(), D2D1::RectF(coordBox.left + 12.0f, coordBox.top, coordBox.right - 8.0f, coordBox.bottom), cPrimary);
            DrawPillButton(rt, D2D1::RectF(cx + cw - pickW, bodyY + 102.0f, cx + cw, bodyY + 136.0f),
                           L"F7 拾取", hoveredId_ == ControlId::ClkBtnPickCoords, false, false, kCyan, th);

            const float qW = (cw - 18.0f) * 0.25f;
            const float bY = bodyY + 148.0f;
            DrawSegment(rt,
                D2D1::RectF(cx, bY, cx + qW, bY + 34.0f),
                D2D1::RectF(cx + qW + 4.0f, bY, cx + qW * 2.0f + 4.0f, bY + 34.0f),
                L"左键", L"右键", clickerCfg_.rightButton, hoveredId_,
                ControlId::ClkSegBtnLeft, ControlId::ClkSegBtnRight, kCyan, kViolet, th);
            DrawSegment(rt,
                D2D1::RectF(cx + qW * 2.0f + 14.0f, bY, cx + qW * 3.0f + 14.0f, bY + 34.0f),
                D2D1::RectF(cx + qW * 3.0f + 18.0f, bY, cx + cw, bY + 34.0f),
                L"单击", L"双击", clickerCfg_.doubleClick, hoveredId_,
                ControlId::ClkSegTypeSingle, ControlId::ClkSegTypeDouble, kBlue, kAmber, th);

            wchar_t ivBuf[32]{};
            swprintf_s(ivBuf, L"%.0f ms", static_cast<double>(clickerCfg_.intervalMs));
            DrawTextStr(rt, L"点击间隔", fmtLabel_.Get(), D2D1::RectF(cx, bodyY + 190.0f, cx + 140.0f, bodyY + 212.0f), cMuted);
            DrawTextStr(rt, ivBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 80.0f, bodyY + 190.0f, cx + cw, bodyY + 212.0f), cPrimary);
            const float ivNorm = std::clamp((clickerCfg_.intervalMs - 25.0f) / (1500.0f - 25.0f), 0.0f, 1.0f);
            DrawSlider(rt, clkSliderIntervalTrack_, ivNorm,
                       hoveredId_ == ControlId::ClkSliderInterval || draggingSlider_ == ControlId::ClkSliderInterval, kCyan, th);

            DrawTextStr(rt, L"次数上限（0 表示无限连点）", fmtLabel_.Get(),
                        D2D1::RectF(cx, bodyY + 250.0f, cx + cw - 126.0f, bodyY + 276.0f), cMuted);
            D2D1_RECT_F mcBox = D2D1::RectF(cx + cw - 118.0f, bodyY + 248.0f, cx + cw, bodyY + 278.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(mcBox, 7.0f, 7.0f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(mcBox, 7.0f, 7.0f),
                                     Solid(rt, hoveredId_ == ControlId::ClkBtnEditMaxClicks ? kCyan : boxRim), 1.0f);
            std::wstring mcStr = clickerCfg_.maxClicks <= 0 ? L"无限 (点击改)" : (std::to_wstring(clickerCfg_.maxClicks) + L" 次");
            DrawTextStr(rt, mcStr, fmtMono_.Get(), mcBox, cPrimary);
        }

        DrawCard(rt, D2D1::RectF(rightX, bodyY, rightX + colW, bodyY + row1H), L"拟人化与安全防护", L"ESC 急停", kGreen, th);
        {
            const float cx = rightX + 20.0f;
            const float cw = colW - 40.0f;
            DrawTextStr(rt, L"开启正态分布拟人化（时间波动 + 坐标微抖动）", fmtLabel_.Get(),
                        D2D1::RectF(cx, bodyY + 56.0f, cx + cw - 58.0f, bodyY + 84.0f), cPrimary);
            DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, bodyY + 58.0f, cx + cw, bodyY + 82.0f),
                       clickerCfg_.humanize, hoveredId_ == ControlId::ClkToggleHumanize, kGreen, th);

            wchar_t jpBuf[24]{};
            swprintf_s(jpBuf, L"%.0f px", static_cast<double>(clickerCfg_.jitterPx));
            DrawTextStr(rt, L"空间抖动半径（0 = 原地点击）", fmtLabel_.Get(),
                        D2D1::RectF(cx, bodyY + 100.0f, cx + cw - 72.0f, bodyY + 122.0f), cMuted);
            DrawTextStr(rt, jpBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 68.0f, bodyY + 100.0f, cx + cw, bodyY + 122.0f), cPrimary);
            const float jpNorm = std::clamp(clickerCfg_.jitterPx / 15.0f, 0.0f, 1.0f);
            DrawSlider(rt, clkSliderJitterTrack_, jpNorm,
                       hoveredId_ == ControlId::ClkSliderJitter || draggingSlider_ == ControlId::ClkSliderJitter, kGreen, th);

            DrawTextStr(rt, L"左上角急停保护（鼠标甩至左上角即停）", fmtLabel_.Get(),
                        D2D1::RectF(cx, bodyY + 160.0f, cx + cw - 58.0f, bodyY + 188.0f), cMuted);
            DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, bodyY + 162.0f, cx + cw, bodyY + 186.0f),
                       clickerCfg_.cornerFailsafe, hoveredId_ == ControlId::ClkToggleFailsafe, kCyan, th);

            DrawTextStr(rt, L"窗口锁定防误触（切出当前窗口自动暂停）", fmtLabel_.Get(),
                        D2D1::RectF(cx, bodyY + 204.0f, cx + cw - 58.0f, bodyY + 232.0f), cMuted);
            DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, bodyY + 206.0f, cx + cw, bodyY + 230.0f),
                       clickerCfg_.lockWindow, hoveredId_ == ControlId::ClkToggleLockWin, kAmber, th);

            std::wstring lockHint = (clickerCfg_.lockWindow && !clickerCfg_.lockedWindowTitle.empty())
                ? (L"已绑定窗口：" + clickerCfg_.lockedWindowTitle.substr(0, 28))
                : L"提示：开启窗口锁定后，按下 F6 启动时自动绑定前台窗口";
            DrawTextStr(rt, lockHint, fmtSmall_.Get(), D2D1::RectF(cx, bodyY + 250.0f, cx + cw, bodyY + 278.0f), cDim);
        }

        // Bottom Telemetry & Toggle Card
        DrawGlassSurface(rt, D2D1::RectF(f.contentX, row2Y, f.contentX + f.contentW, row2Y + row2H), 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);
        const auto stats = clickerEngine_.GetStats();
        const POINT curPt = silk::clicker::GetCursorPosScreen();
        const float btnW = 236.0f;
        const float statAreaW = f.contentW - btnW - 56.0f;
        const float statColW = statAreaW / 3.0f;

        wchar_t s1[32]{}, s2[32]{}, s3[48]{};
        swprintf_s(s1, L"%d", stats.totalClicks);
        swprintf_s(s2, L"%.1f", static_cast<double>(stats.currentCps));
        swprintf_s(s3, L"%ld, %ld", curPt.x, curPt.y);

        struct StatCol { const wchar_t* val; const wchar_t* lbl; D2D1_COLOR_F col; };
        const StatCol scols[3] = {
            {s1, L"本次累计点击",      kCyan},
            {s2, L"实时点击频率 (CPS)", kGreen},
            {s3, L"当前鼠标坐标 (X,Y)", cPrimary},
        };
        for (int i = 0; i < 3; ++i) {
            const float sx = f.contentX + 20.0f + static_cast<float>(i) * statColW;
            DrawTextStr(rt, scols[i].val, fmtPageTitle_.Get(), D2D1::RectF(sx, row2Y + 26.0f, sx + statColW - 8.0f, row2Y + 62.0f), scols[i].col);
            DrawTextStr(rt, scols[i].lbl, fmtSmall_.Get(),     D2D1::RectF(sx, row2Y + 66.0f, sx + statColW - 8.0f, row2Y + 90.0f), cMuted);
        }

        DrawPillButton(rt,
                       D2D1::RectF(f.contentX + f.contentW - 22.0f - btnW, row2Y + 33.0f,
                                   f.contentX + f.contentW - 22.0f, row2Y + 85.0f),
                       clkRun ? L"⏹ 停止智能连点 (F6)" : L"▶ 开始智能连点 (F6)",
                       hoveredId_ == ControlId::ClkBtnToggleRun, !clkRun, clkRun, clkRun ? kRed : kCyan, th);
        return;
    }

    // -----------------------------------------------------------------------
    // SUB-TAB 1: 视觉找字 (Windows WinRT Offline OCR)
    // -----------------------------------------------------------------------
    if (clickerSubTab_ == 1) {
        const float ctrlH = 180.0f;
        const float prevY = bodyY + ctrlH + kClkGap;
        const float prevH = 380.0f;

        DrawCard(rt, D2D1::RectF(f.contentX, bodyY, f.contentX + f.contentW, bodyY + ctrlH),
                 L"离线 WinRT OCR 视觉找字", L"中英离线 · 零外部库", kGreen, th);
        {
            const float cx = f.contentX + 20.0f;
            const float cw = f.contentW - 40.0f;
            const float halfW = (cw - 16.0f) * 0.5f;

            DrawTextStr(rt, L"目标文字（逗号分隔多关键词，点击修改）", fmtSmall_.Get(),
                        D2D1::RectF(cx, bodyY + 50.0f, cx + halfW, bodyY + 70.0f), cDim);
            D2D1_RECT_F rTgt = D2D1::RectF(cx, bodyY + 72.0f, cx + halfW, bodyY + 104.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(rTgt, 7.5f, 7.5f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rTgt, 7.5f, 7.5f),
                                     Solid(rt, hoveredId_ == ControlId::ClkBtnEditVisionTarget ? kGreen : boxRim), 1.0f);
            DrawTextStr(rt, visionTargetText_.empty() ? L"点击输入目标文字..." : visionTargetText_,
                        fmtSmall_.Get(), D2D1::RectF(rTgt.left + 12.0f, rTgt.top, rTgt.right - 12.0f, rTgt.bottom),
                        visionTargetText_.empty() ? cDim : cPrimary);

            DrawTextStr(rt, L"停止词（出现即自动停止，可选，点击修改）", fmtSmall_.Get(),
                        D2D1::RectF(cx + halfW + 16.0f, bodyY + 50.0f, cx + cw, bodyY + 70.0f), cDim);
            D2D1_RECT_F rStop = D2D1::RectF(cx + halfW + 16.0f, bodyY + 72.0f, cx + cw, bodyY + 104.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(rStop, 7.5f, 7.5f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(rStop, 7.5f, 7.5f),
                                     Solid(rt, hoveredId_ == ControlId::ClkBtnEditVisionStop ? kAmber : boxRim), 1.0f);
            DrawTextStr(rt, visionStopText_.empty() ? L"留空表示不启用停止词（例如：已完成,成功）" : visionStopText_,
                        fmtSmall_.Get(), D2D1::RectF(rStop.left + 12.0f, rStop.top, rStop.right - 12.0f, rStop.bottom),
                        visionStopText_.empty() ? cDim : kAmber);

            const float slW = std::min(300.0f, cw * 0.36f);
            wchar_t vIvBuf[32]{};
            swprintf_s(vIvBuf, L"%.2f s", static_cast<double>(visionIntervalSec_));
            DrawTextStr(rt, L"扫描间隔", fmtLabel_.Get(), D2D1::RectF(cx, bodyY + 118.0f, cx + 100.0f, bodyY + 138.0f), cMuted);
            DrawTextStr(rt, vIvBuf, fmtMono_.Get(), D2D1::RectF(cx + slW - 64.0f, bodyY + 118.0f, cx + slW, bodyY + 138.0f), cPrimary);
            const float vNorm = std::clamp((visionIntervalSec_ - 0.25f) / (3.0f - 0.25f), 0.0f, 1.0f);
            DrawSlider(rt, clkSliderVisionTrack_, vNorm,
                       hoveredId_ == ControlId::ClkSliderVisionInterval || draggingSlider_ == ControlId::ClkSliderVisionInterval, kGreen, th);

            const float bToggleW = 196.0f;
            const float bScanW = 148.0f;
            const float bY = bodyY + 124.0f;
            DrawPillButton(rt, D2D1::RectF(cx + cw - bToggleW - 10.0f - bScanW, bY, cx + cw - bToggleW - 10.0f, bY + 38.0f),
                           visionScanningOnce_ ? L"扫描中..." : L"🔍 立即扫描预览",
                           hoveredId_ == ControlId::ClkBtnVisionScanOnce, false, false, kBlue, th);
            DrawPillButton(rt, D2D1::RectF(cx + cw - bToggleW, bY, cx + cw, bY + 38.0f),
                           visRun ? L"⏹ 停止视觉追踪 (ESC)" : L"▶ 启动视觉追踪点击",
                           hoveredId_ == ControlId::ClkBtnVisionToggle, !visRun, visRun, visRun ? kRed : kGreen, th);
        }

        DrawCard(rt, D2D1::RectF(f.contentX, prevY, f.contentX + f.contentW, prevY + prevH),
                 L"实时 OCR 视觉识别预览", L"绿框=文字 · 橙框=命中", kCyan, th);
        {
            std::shared_ptr<silk::clicker::VisionPreview> pv;
            uint64_t gen = 0;
            {
                std::lock_guard<std::mutex> lk(clickerUiMutex_);
                pv = latestVisionPreview_;
                gen = visionPreviewGen_;
            }

            const float cx = f.contentX + 20.0f;
            const float cw = f.contentW - 40.0f;
            const std::wstring sum = pv ? pv->summary : L"点击上方「立即扫描预览」查看 Windows 离线 OCR 实时识别框与命中坐标";
            DrawTextStr(rt, sum, fmtSmall_.Get(), D2D1::RectF(cx, prevY + 50.0f, cx + cw, prevY + 72.0f), pv ? cPrimary : cMuted);

            D2D1_RECT_F frameR = D2D1::RectF(cx, prevY + 78.0f, cx + cw, prevY + prevH - 18.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(frameR, 10.0f, 10.0f), Solid(rt, ThemeRgb(0x0B111E, 0.90f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(frameR, 10.0f, 10.0f), Solid(rt, boxRim), 1.0f);

            if (pv && pv->imgW > 0 && pv->imgH > 0 && !pv->bgraPixels.empty()) {
                Microsoft::WRL::ComPtr<ID2D1Bitmap> drawBmp;
                if (rt == visionPreviewBmpOwner_ && visionPreviewBmp_ && uploadedPreviewGen_ == gen) {
                    drawBmp = visionPreviewBmp_;
                } else {
                    D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE), 96.0f, 96.0f);
                    if (SUCCEEDED(rt->CreateBitmap(D2D1::SizeU(static_cast<UINT32>(pv->imgW), static_cast<UINT32>(pv->imgH)),
                                                   pv->bgraPixels.data(), static_cast<UINT32>(pv->imgW * 4), bp, &drawBmp))) {
                        if (rt == static_cast<ID2D1RenderTarget*>(glassRenderer_.GetD2DContext())) {
                            visionPreviewBmp_ = drawBmp;
                            visionPreviewBmpOwner_ = rt;
                            uploadedPreviewGen_ = gen;
                        }
                    }
                }
                if (drawBmp) {
                    const float fw = frameR.right - frameR.left - 16.0f;
                    const float fh = frameR.bottom - frameR.top - 16.0f;
                    const float sc = std::min(fw / static_cast<float>(pv->imgW), fh / static_cast<float>(pv->imgH));
                    const float dw = static_cast<float>(pv->imgW) * sc;
                    const float dh = static_cast<float>(pv->imgH) * sc;
                    const float dx = frameR.left + (frameR.right - frameR.left - dw) * 0.5f;
                    const float dy = frameR.top  + (frameR.bottom - frameR.top - dh) * 0.5f;
                    D2D1_RECT_F dstR = D2D1::RectF(dx, dy, dx + dw, dy + dh);
                    rt->DrawBitmap(drawBmp.Get(), dstR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);

                    // Overlay green OCR bounding boxes & orange target highlight
                    const float sx = (pv->srcWidth > 0) ? (dw / static_cast<float>(pv->srcWidth)) : 1.0f;
                    const float sy = (pv->srcHeight > 0) ? (dh / static_cast<float>(pv->srcHeight)) : 1.0f;
                    auto mapRect = [&](const RECT& sr) -> D2D1_RECT_F {
                        return D2D1::RectF(
                            dx + static_cast<float>(sr.left   - pv->srcOriginX) * sx,
                            dy + static_cast<float>(sr.top    - pv->srcOriginY) * sy,
                            dx + static_cast<float>(sr.right  - pv->srcOriginX) * sx,
                            dy + static_cast<float>(sr.bottom - pv->srcOriginY) * sy
                        );
                    };
                    for (const auto& item : pv->items) {
                        rt->DrawRectangle(mapRect(item.screenRect), Solid(rt, ThemeRgb(0x34D399, 0.85f)), 1.3f);
                    }
                    if (pv->match.found) {
                        const D2D1_COLOR_F hitCol = pv->isStopHit ? kRed : ThemeRgb(0xFF6B00, 1.0f);
                        const D2D1_RECT_F mr = mapRect(pv->match.screenRect);
                        rt->DrawRectangle(mr, Solid(rt, hitCol), 2.5f);
                        const float mcx = (mr.left + mr.right) * 0.5f;
                        const float mcy = (mr.top + mr.bottom) * 0.5f;
                        rt->FillEllipse(D2D1::Ellipse({mcx, mcy}, 4.5f, 4.5f), Solid(rt, hitCol));
                        rt->DrawEllipse(D2D1::Ellipse({mcx, mcy}, 10.5f, 10.5f), Solid(rt, ThemeRgb(0xFACC15, 0.95f)), 1.6f);
                    }
                }
            } else {
                DrawTextStr(rt, L"暂无视觉预览画面（点击「立即扫描预览」实时识别当前屏幕中英文）",
                            fmtBtn_.Get(), frameR, cDim);
            }
        }
        return;
    }

    // -----------------------------------------------------------------------
    // SUB-TAB 2: 一句话脚本 (Natural Language -> JSON Workflow)
    // -----------------------------------------------------------------------
    if (clickerSubTab_ == 2) {
        const float inH = 226.0f;
        const float outY = bodyY + inH + kClkGap;
        const float outH = 336.0f;

        DrawCard(rt, D2D1::RectF(f.contentX, bodyY, f.contentX + f.contentW, bodyY + inH),
                 L"AI 一句话生成自动化流程", L"云端 DeepSeek / 离线解析", kViolet, th);
        {
            const float cx = f.contentX + 20.0f;
            const float cw = f.contentW - 40.0f;
            DrawTextStr(rt, L"快捷示例：", fmtSmall_.Get(), D2D1::RectF(cx, bodyY + 52.0f, cx + 74.0f, bodyY + 78.0f), cDim);

            static constexpr const wchar_t* kPreLbls[3] = {L"追踪靶场按钮", L"拟人化连点", L"多步找字+停止词"};
            static constexpr ControlId kPreIds[3] = {ControlId::ClkBtnPreset0, ControlId::ClkBtnPreset1, ControlId::ClkBtnPreset2};
            const float pw[3] = {112.0f, 98.0f, 128.0f};
            float px = cx + 76.0f;
            for (int i = 0; i < 3; ++i) {
                DrawPillButton(rt, D2D1::RectF(px, bodyY + 52.0f, px + pw[i], bodyY + 78.0f),
                               kPreLbls[i], hoveredId_ == kPreIds[i], false, false, kViolet, th);
                px += pw[i] + 8.0f;
            }

            D2D1_RECT_F prBox = D2D1::RectF(cx, bodyY + 88.0f, cx + cw, bodyY + 150.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(prBox, 9.0f, 9.0f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(prBox, 9.0f, 9.0f),
                                     Solid(rt, hoveredId_ == ControlId::ClkBtnEditPrompt ? kViolet : boxRim), 1.2f);
            DrawTextStr(rt, plannerPrompt_.empty() ? L"点击此处输入中文自然语言自动化指令..." : plannerPrompt_,
                        fmtLabel_.Get(), D2D1::RectF(prBox.left + 14.0f, prBox.top + 8.0f, prBox.right - 90.0f, prBox.bottom - 8.0f),
                        plannerPrompt_.empty() ? cDim : cPrimary);
            DrawTextStr(rt, L"点击编辑 ✎", fmtSmall_.Get(),
                        D2D1::RectF(prBox.right - 84.0f, prBox.top, prBox.right - 12.0f, prBox.bottom), kViolet);

            const float actY = bodyY + 168.0f;
            const float runW = 148.0f;
            const float genW = 156.0f;
            const float apiW = 108.0f;
            std::wstring noteCopy;
            {
                std::lock_guard<std::mutex> lk(clickerUiMutex_);
                noteCopy = plannerStatusNote_;
            }
            DrawTextStr(rt, noteCopy, fmtSmall_.Get(),
                        D2D1::RectF(cx, actY, cx + cw - runW - genW - apiW - 34.0f, actY + 38.0f), cMuted);
            DrawPillButton(rt, D2D1::RectF(cx + cw - runW - 20.0f - genW - apiW, actY, cx + cw - runW - 20.0f - genW, actY + 38.0f),
                           L"⚙ API 设置", hoveredId_ == ControlId::ClkBtnPlanApiConfig, false, false, kAmber, th);
            DrawPillButton(rt, D2D1::RectF(cx + cw - runW - 10.0f - genW, actY, cx + cw - runW - 10.0f, actY + 38.0f),
                           plannerGenerating_ ? L"思考生成中..." : L"✨ AI 生成流程",
                           hoveredId_ == ControlId::ClkBtnGeneratePlan, true, false, kBlue, th);
            DrawPillButton(rt, D2D1::RectF(cx + cw - runW, actY, cx + cw, actY + 38.0f),
                           wfRun ? L"⏹ 停止流程 (ESC)" : L"▶ 运行当前流程",
                           hoveredId_ == ControlId::ClkBtnTogglePlan, !wfRun, wfRun, wfRun ? kRed : kGreen, th);
        }

        std::wstring planJsonCopy;
        std::wstring srcBadge = L"结构化 JSON";
        {
            std::lock_guard<std::mutex> lk(clickerUiMutex_);
            planJsonCopy = currentPlanJson_;
            if (!currentPlan_.source.empty()) srcBadge = currentPlan_.source;
        }
        DrawCard(rt, D2D1::RectF(f.contentX, outY, f.contentX + f.contentW, outY + outH),
                 L"生成的结构化执行脚本", L"", kCyan, th);
        DrawPillButton(rt, D2D1::RectF(f.contentX + f.contentW - 20.0f - 116.0f, outY + 14.0f,
                                       f.contentX + f.contentW - 20.0f, outY + 42.0f),
                       L"✎ 编辑 JSON", hoveredId_ == ControlId::ClkBtnEditPlanJson, false, false, kCyan, th);
        {
            const float cx = f.contentX + 20.0f;
            const float cw = f.contentW - 40.0f;
            DrawTextStr(rt, L"解析来源：" + srcBadge, fmtSmall_.Get(), D2D1::RectF(cx, outY + 48.0f, cx + cw, outY + 68.0f), cDim);
            D2D1_RECT_F codeR = D2D1::RectF(cx, outY + 72.0f, cx + cw, outY + outH - 18.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(codeR, 9.0f, 9.0f), Solid(rt, ThemeRgb(0x0B111E, 0.88f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(codeR, 9.0f, 9.0f), Solid(rt, boxRim), 1.0f);

            // Render up to 13 clean lines of JSON using left-aligned small font.
            std::wistringstream iss(planJsonCopy);
            std::wstring line;
            float ly = codeR.top + 10.0f;
            int lineCnt = 0;
            while (std::getline(iss, line) && lineCnt < 13 && ly + 18.0f < codeR.bottom - 6.0f) {
                DrawTextStr(rt, line, fmtSmall_.Get(), D2D1::RectF(codeR.left + 14.0f, ly, codeR.right - 14.0f, ly + 18.0f), ThemeRgb(0xBAE6FD));
                ly += 18.0f;
                ++lineCnt;
            }
        }
        return;
    }

    // -----------------------------------------------------------------------
    // SUB-TAB 3: 互动测试靶场 (Bullseye Heatmap + Moving OCR Target)
    // -----------------------------------------------------------------------
    if (clickerSubTab_ == 3) {
        const float cardH = 490.0f;
        wchar_t cpsBadge[32]{};
        swprintf_s(cpsBadge, L"%.1f CPS", static_cast<double>(pgCps_));
        DrawCard(rt, D2D1::RectF(leftX, bodyY, leftX + colW, bodyY + cardH), L"靶场 1：拟人化落点分布测试", cpsBadge, kCyan, th);
        {
            const float cx = leftX + 20.0f;
            const float cw = colW - 40.0f;
            wchar_t pgStats[128]{};
            swprintf_s(pgStats, L"靶心命中：%d 次  |  实时测速：%.1f CPS（将鼠标移至靶心按 F6 对比散射）", pgHits_, static_cast<double>(pgCps_));
            DrawTextStr(rt, pgStats, fmtSmall_.Get(), D2D1::RectF(cx, bodyY + 52.0f, cx + cw, bodyY + 76.0f), cMuted);

            const D2D1_RECT_F& br = clkPgBullseyeRect_;
            rt->FillRoundedRectangle(D2D1::RoundedRect(br, 10.0f, 10.0f), Solid(rt, ThemeRgb(0x0B1220, 0.94f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(br, 10.0f, 10.0f), Solid(rt, boxRim), 1.0f);

            const float bx = (br.left + br.right) * 0.5f;
            const float by = (br.top + br.bottom) * 0.5f;
            const float maxR = std::min((br.right - br.left) * 0.42f, (br.bottom - br.top) * 0.42f);
            const float rings[4] = {maxR, maxR * 0.70f, maxR * 0.40f, 10.0f};
            const uint32_t ringCols[4] = {0x1E293B, 0x334155, 0x475569, 0x38BDF8};
            for (int i = 0; i < 4; ++i) {
                rt->DrawEllipse(D2D1::Ellipse({bx, by}, rings[i], rings[i]), Solid(rt, ThemeRgb(ringCols[i])), i == 3 ? 2.0f : 1.5f);
            }
            rt->DrawLine({bx - maxR - 14.0f, by}, {bx + maxR + 14.0f, by}, Solid(rt, ThemeRgb(0x1E293B)), 1.0f);
            rt->DrawLine({bx, by - maxR - 14.0f}, {bx, by + maxR + 14.0f}, Solid(rt, ThemeRgb(0x1E293B)), 1.0f);

            const float bw = br.right - br.left;
            const float bh = br.bottom - br.top;
            for (size_t i = 0; i < pgDots_.size(); ++i) {
                const float alpha = 0.35f + 0.65f * static_cast<float>(i + 1) / static_cast<float>(std::max<size_t>(1, pgDots_.size()));
                const float px = br.left + pgDots_[i].nx * bw;
                const float py = br.top  + pgDots_[i].ny * bh;
                rt->FillEllipse(D2D1::Ellipse({px, py}, 3.4f, 3.4f), Solid(rt, ThemeRgb(0x38BDF8, alpha)));
            }

            DrawPillButton(rt, D2D1::RectF(leftX + (colW - 156.0f) * 0.5f, bodyY + cardH - 50.0f,
                                           leftX + (colW + 156.0f) * 0.5f, bodyY + cardH - 16.0f),
                           L"清空靶纸与计数", hoveredId_ == ControlId::ClkBtnPgReset, false, false, kBlue, th);
        }

        wchar_t hitBadge[32]{};
        swprintf_s(hitBadge, L"命中 %d 次", pgOcrHits_);
        DrawCard(rt, D2D1::RectF(rightX, bodyY, rightX + colW, bodyY + cardH), L"靶场 2：AI 找字追踪移动靶", hitBadge, kAmber, th);
        {
            const float cx = rightX + 20.0f;
            const float cw = colW - 40.0f;
            DrawTextStr(rt, L"每次被点中都会随机瞬移！可用「视觉找字」或「一句话脚本」让 AI 追着点它",
                        fmtSmall_.Get(), D2D1::RectF(cx, bodyY + 52.0f, cx + cw, bodyY + 76.0f), cMuted);

            const D2D1_RECT_F& ar = clkPgArenaRect_;
            rt->FillRoundedRectangle(D2D1::RoundedRect(ar, 10.0f, 10.0f), Solid(rt, ThemeRgb(0x0B1220, 0.94f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(ar, 10.0f, 10.0f), Solid(rt, boxRim), 1.0f);

            const bool hovTgt = (hoveredId_ == ControlId::ClkBtnPgMovingTarget);
            D2D1_ROUNDED_RECT trr = D2D1::RoundedRect(clkPgMovingTargetRect_, 10.0f, 10.0f);
            rt->FillRoundedRectangle(trr, Solid(rt, ThemeRgb(hovTgt ? 0xFBBF24 : 0xF59E0B, 1.0f)));
            rt->DrawRoundedRectangle(trr, Solid(rt, ThemeRgb(0xFEF3C7, 0.85f)), 1.5f);
            // High-contrast centered 16pt Bold dark text on bright amber background -> ~100% Windows WinRT OCR accuracy!
            if (dwriteFactory_ && fmtBtn_) {
                const wchar_t* tgtLbl = L"点我领取";
                Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
                const float tw = clkPgMovingTargetRect_.right - clkPgMovingTargetRect_.left;
                const float thH = clkPgMovingTargetRect_.bottom - clkPgMovingTargetRect_.top;
                if (SUCCEEDED(dwriteFactory_->CreateTextLayout(tgtLbl, 4, fmtBtn_.Get(), tw, thH, &tl)) && tl) {
                    DWRITE_TEXT_RANGE full{0, 4};
                    tl->SetFontSize(16.0f, full);
                    tl->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, full);
                    tl->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                    tl->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                    rt->DrawTextLayout(D2D1::Point2F(clkPgMovingTargetRect_.left, clkPgMovingTargetRect_.top),
                                       tl.Get(), Solid(rt, ThemeRgb(0x0F172A, 1.0f)));
                }
            }
        }
        return;
    }

    // -----------------------------------------------------------------------
    // SUB-TAB 4: 运行日志与证据导出
    // -----------------------------------------------------------------------
    const float logH = 510.0f;
    std::vector<std::wstring> logsCopy;
    {
        std::lock_guard<std::mutex> lk(clickerUiMutex_);
        logsCopy = clickerLogs_;
    }
    wchar_t cntBadge[32]{};
    swprintf_s(cntBadge, L"%zu 条记录", logsCopy.size());
    DrawCard(rt, D2D1::RectF(f.contentX, bodyY, f.contentX + f.contentW, bodyY + logH),
             L"运行日志与实践证据导出", cntBadge, kBlue, th);
    {
        const float cx = f.contentX + 20.0f;
        const float cw = f.contentW - 40.0f;
        const float bxR = f.contentX + f.contentW - 20.0f;

        DrawTextStr(rt, L"自动记录连点、离线 OCR 视觉命中、AI 流程执行与靶场测试时间戳日志",
                    fmtSmall_.Get(), D2D1::RectF(cx, bodyY + 54.0f, bxR - 278.0f, bodyY + 80.0f), cMuted);
        DrawPillButton(rt, D2D1::RectF(bxR - 92.0f - 10.0f - 166.0f, bodyY + 50.0f, bxR - 92.0f - 10.0f, bodyY + 82.0f),
                       L"💾 导出实践日志 (.txt)", hoveredId_ == ControlId::ClkBtnExportLogs, true, false, kBlue, th);
        DrawPillButton(rt, D2D1::RectF(bxR - 92.0f, bodyY + 50.0f, bxR, bodyY + 82.0f),
                       L"清空日志", hoveredId_ == ControlId::ClkBtnClearLogs, false, false, kRed, th);

        D2D1_RECT_F logBox = D2D1::RectF(cx, bodyY + 96.0f, cx + cw, bodyY + logH - 18.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(logBox, 9.0f, 9.0f), Solid(rt, ThemeRgb(0x0B111E, 0.88f)));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(logBox, 9.0f, 9.0f), Solid(rt, boxRim), 1.0f);

        const int maxLines = 19;
        const size_t startIdx = (logsCopy.size() > static_cast<size_t>(maxLines))
            ? (logsCopy.size() - static_cast<size_t>(maxLines)) : 0;
        float ly = logBox.top + 10.0f;
        for (size_t i = startIdx; i < logsCopy.size() && ly + 19.0f < logBox.bottom - 6.0f; ++i) {
            D2D1_COLOR_F col = ThemeRgb(0xCBD5E1);
            if (logsCopy[i].find(L"[错误]") != std::wstring::npos || logsCopy[i].find(L"[视觉错误]") != std::wstring::npos) {
                col = kRed;
            } else if (logsCopy[i].find(L"命中") != std::wstring::npos || logsCopy[i].find(L"启动") != std::wstring::npos) {
                col = kGreen;
            } else if (logsCopy[i].find(L"停止") != std::wstring::npos || logsCopy[i].find(L"急停") != std::wstring::npos) {
                col = kAmber;
            }
            DrawTextStr(rt, logsCopy[i], fmtSmall_.Get(), D2D1::RectF(logBox.left + 12.0f, ly, logBox.right - 12.0f, ly + 19.0f), col);
            ly += 20.0f;
        }
    }
}

// ---------------------------------------------------------------------------
// Click & Slider Interaction Handlers for Page 4 (智点 AI)
// ---------------------------------------------------------------------------
bool WorkbenchWindow::HandleSmartClickerSlider(ControlId id, float xDip) {
    if (id == ControlId::ClkSliderInterval) {
        const float norm = std::clamp((xDip - clkSliderIntervalTrack_.left) /
                                      std::max(1.0f, clkSliderIntervalTrack_.right - clkSliderIntervalTrack_.left), 0.0f, 1.0f);
        clickerCfg_.intervalMs = std::round((25.0f + norm * (1500.0f - 25.0f)) / 5.0f) * 5.0f;
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (id == ControlId::ClkSliderJitter) {
        const float norm = std::clamp((xDip - clkSliderJitterTrack_.left) /
                                      std::max(1.0f, clkSliderJitterTrack_.right - clkSliderJitterTrack_.left), 0.0f, 1.0f);
        clickerCfg_.jitterPx = std::round(norm * 15.0f);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (id == ControlId::ClkSliderVisionInterval) {
        const float norm = std::clamp((xDip - clkSliderVisionTrack_.left) /
                                      std::max(1.0f, clkSliderVisionTrack_.right - clkSliderVisionTrack_.left), 0.0f, 1.0f);
        visionIntervalSec_ = std::round((0.25f + norm * (3.0f - 0.25f)) * 20.0f) / 20.0f;
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    return false;
}

bool WorkbenchWindow::HandleSmartClickerClick(ControlId id, float xDip, float yDip) {
    switch (id) {
    case ControlId::ClkSubTabClicker:
    case ControlId::ClkSubTabVision:
    case ControlId::ClkSubTabPlanner:
    case ControlId::ClkSubTabPlayground:
    case ControlId::ClkSubTabLogs: {
        const int next = static_cast<int>(id) - static_cast<int>(ControlId::ClkSubTabClicker);
        if (next == clickerSubTab_) return false;
        clickerSubTab_ = next;
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        return true;
    }

    case ControlId::ClkSegModeFollow:
        clickerCfg_.fixedMode = false;
        return true;
    case ControlId::ClkSegModeFixed:
        clickerCfg_.fixedMode = true;
        return true;

    case ControlId::ClkBtnEditCoords: {
        std::wstring val = std::to_wstring(clickerCfg_.fixedX) + L", " + std::to_wstring(clickerCfg_.fixedY);
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"设置固定点击坐标", L"请输入物理像素坐标（格式：X, Y，例如 800, 450）：", val, false, true)) {
            int nx = clickerCfg_.fixedX, ny = clickerCfg_.fixedY;
            if (ParseTwoInts(val, nx, ny)) {
                clickerCfg_.fixedX = nx;
                clickerCfg_.fixedY = ny;
                clickerCfg_.fixedMode = true;
            }
        }
        return true;
    }
    case ControlId::ClkBtnPickCoords:
        PickClickerCoordinate();
        clickerCfg_.fixedMode = true;
        return true;

    case ControlId::ClkSegBtnLeft:
        clickerCfg_.rightButton = false;
        return true;
    case ControlId::ClkSegBtnRight:
        clickerCfg_.rightButton = true;
        return true;
    case ControlId::ClkSegTypeSingle:
        clickerCfg_.doubleClick = false;
        return true;
    case ControlId::ClkSegTypeDouble:
        clickerCfg_.doubleClick = true;
        return true;

    case ControlId::ClkSliderInterval:
    case ControlId::ClkSliderJitter:
    case ControlId::ClkSliderVisionInterval:
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandleSmartClickerSlider(id, xDip);
        return false;

    case ControlId::ClkBtnEditMaxClicks: {
        std::wstring val = std::to_wstring(clickerCfg_.maxClicks);
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"设置点击次数上限", L"请输入目标点击次数（填 0 表示无限连点）：", val, false, true)) {
            try {
                clickerCfg_.maxClicks = std::max(0, std::stoi(val));
            } catch (...) {}
        }
        return true;
    }

    case ControlId::ClkToggleHumanize:
        clickerCfg_.humanize = !clickerCfg_.humanize;
        return true;
    case ControlId::ClkToggleFailsafe:
        clickerCfg_.cornerFailsafe = !clickerCfg_.cornerFailsafe;
        return true;
    case ControlId::ClkToggleLockWin:
        clickerCfg_.lockWindow = !clickerCfg_.lockWindow;
        if (!clickerCfg_.lockWindow) clickerCfg_.lockedWindowTitle.clear();
        return true;
    case ControlId::ClkBtnToggleRun:
        ToggleSmartClicker();
        return true;

    // Vision OCR
    case ControlId::ClkBtnEditVisionTarget: {
        std::wstring val = visionTargetText_;
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"设置视觉目标文字", L"请输入要识别并点击的文字（多个关键词用逗号分隔）：", val, false, false)) {
            visionTargetText_ = val;
        }
        return true;
    }
    case ControlId::ClkBtnEditVisionStop: {
        std::wstring val = visionStopText_;
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"设置停止词（可选）", L"屏幕上出现以下任意文字时自动停止（留空禁用，逗号分隔）：", val, false, false)) {
            visionStopText_ = val;
        }
        return true;
    }
    case ControlId::ClkBtnVisionScanOnce:
        RunSingleOcrPreviewAsync();
        return true;
    case ControlId::ClkBtnVisionToggle:
        ToggleVisionTracking();
        return true;

    // AI Planner
    case ControlId::ClkBtnPreset0:
    case ControlId::ClkBtnPreset1:
    case ControlId::ClkBtnPreset2: {
        const int idx = static_cast<int>(id) - static_cast<int>(ControlId::ClkBtnPreset0);
        plannerPrompt_ = kPresetPrompts[idx];
        return true;
    }
    case ControlId::ClkBtnEditPrompt: {
        std::wstring val = plannerPrompt_;
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"编辑自然语言指令", L"用一句话描述你想要的自动化流程（Ctrl+Enter 确定）：", val, true, false)) {
            plannerPrompt_ = val;
        }
        return true;
    }
    case ControlId::ClkBtnGeneratePlan:
        GenerateWorkflowAsync();
        return true;
    case ControlId::ClkBtnTogglePlan:
        ToggleWorkflowExecution();
        return true;
    case ControlId::ClkBtnPlanApiConfig:
        activePage_ = 3; // Jump straight to unified AI 引擎 page!
        snapCfg_ = silk::snap::LoadSnapConfig();
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        return true;
    case ControlId::ClkBtnEditPlanJson: {
        std::wstring val;
        {
            std::lock_guard<std::mutex> lk(clickerUiMutex_);
            val = currentPlanJson_;
        }
        if (silk::clicker::OpenTextInputDialog(hwnd_, L"编辑自动化脚本 JSON", L"可直接修改步骤 JSON（Ctrl+Enter 保存校验）：", val, true, true)) {
            silk::clicker::WorkflowPlan parsed{};
            std::wstring err;
            if (silk::clicker::ParseWorkflowPlanJson(val, parsed, err)) {
                std::lock_guard<std::mutex> lk(clickerUiMutex_);
                currentPlan_ = std::move(parsed);
                currentPlanJson_ = silk::clicker::WorkflowPlanToJson(currentPlan_);
                hasGeneratedPlan_ = true;
                plannerStatusNote_ = L"已手动更新结构化脚本 JSON";
            } else {
                AppendClickerLog(L"[JSON 错误] " + err);
            }
        }
        return true;
    }

    // Interactive Playground
    case ControlId::ClkPgBullseyeArea: {
        const float contentY = yDip + scrollY_;
        const float bw = std::max(1.0f, clkPgBullseyeRect_.right - clkPgBullseyeRect_.left);
        const float bh = std::max(1.0f, clkPgBullseyeRect_.bottom - clkPgBullseyeRect_.top);
        const float nx = std::clamp((xDip - clkPgBullseyeRect_.left) / bw, 0.01f, 0.99f);
        const float ny = std::clamp((contentY - clkPgBullseyeRect_.top) / bh, 0.01f, 0.99f);

        ++pgHits_;
        pgDots_.push_back(PgDot{nx, ny});
        if (pgDots_.size() > 300) pgDots_.pop_front();

        const double nowSec = std::chrono::duration<double>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
        pgClickTimes_.push_back(nowSec);
        while (!pgClickTimes_.empty() && pgClickTimes_.front() < nowSec - 1.5) {
            pgClickTimes_.pop_front();
        }
        pgCps_ = static_cast<float>(static_cast<double>(pgClickTimes_.size()) / 1.5);
        return true;
    }
    case ControlId::ClkBtnPgReset:
        pgHits_ = 0;
        pgCps_ = 0.0f;
        pgDots_.clear();
        pgClickTimes_.clear();
        return true;

    case ControlId::ClkBtnPgMovingTarget: {
        ++pgOcrHits_;
        static thread_local std::mt19937 s_rng{std::random_device{}()};
        std::uniform_real_distribution<float> dist(0.18f, 0.82f);
        pgTargetRelX_ = dist(s_rng);
        pgTargetRelY_ = dist(s_rng);
        layoutDirty_ = true;
        wchar_t buf[96]{};
        swprintf_s(buf, L"[靶场] 移动靶「点我领取」被命中（第 %d 次），已随机瞬移", pgOcrHits_);
        AppendClickerLog(buf);
        return true;
    }

    // Logs
    case ControlId::ClkBtnExportLogs:
        ExportClickerLogsToTxt();
        return true;
    case ControlId::ClkBtnClearLogs: {
        std::lock_guard<std::mutex> lk(clickerUiMutex_);
        clickerLogs_.clear();
        return true;
    }

    default:
        return false;
    }
}

} // namespace silk
