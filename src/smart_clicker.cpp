#include "smart_clicker.h"

#include <dwmapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <random>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace silk::clicker {

namespace {

thread_local std::mt19937 t_rng{std::random_device{}()};

double RandGaussian(double mean, double sigma) {
    if (sigma <= 0.0) return mean;
    std::normal_distribution<double> dist(mean, sigma);
    return dist(t_rng);
}

double RandUniform(double lo, double hi) {
    std::uniform_real_distribution<double> dist(lo, hi);
    return dist(t_rng);
}

void SendMouseButtonFlag(DWORD flags) {
    INPUT inp{};
    inp.type = INPUT_MOUSE;
    inp.mi.dwFlags = flags;
    SendInput(1, &inp, sizeof(INPUT));
}

} // namespace

POINT GetCursorPosScreen() {
    POINT pt{};
    GetCursorPos(&pt);
    return pt;
}

std::wstring GetForegroundWindowTitle() {
    HWND hwnd = GetForegroundWindow();
    if (!hwnd) return {};
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len + 1), L'\0');
    const int copied = GetWindowTextW(hwnd, buf.data(), len + 1);
    buf.resize(static_cast<size_t>(std::max(0, copied)));
    return buf;
}

bool IsCornerFailsafeTriggered(int margin) {
    const POINT pt = GetCursorPosScreen();
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    return (pt.x <= vx + margin && pt.y <= vy + margin) || (pt.x <= margin && pt.y <= margin);
}

bool IsEscapeKeyDown() {
    return (GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0;
}

POINT PerformClick(
    bool useExplicitPos,
    int x,
    int y,
    bool rightButton,
    bool doubleClick,
    bool humanize,
    float jitterPx
) {
    int cx = x;
    int cy = y;
    if (!useExplicitPos) {
        const POINT cur = GetCursorPosScreen();
        cx = cur.x;
        cy = cur.y;
    }

    if (humanize && jitterPx > 0.0f) {
        const double maxJ = static_cast<double>(jitterPx) * 2.0;
        const double dx = std::clamp(RandGaussian(0.0, static_cast<double>(jitterPx)), -maxJ, maxJ);
        const double dy = std::clamp(RandGaussian(0.0, static_cast<double>(jitterPx)), -maxJ, maxJ);
        const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        cx = std::clamp(static_cast<int>(std::lround(cx + dx)), vx, vx + std::max(1, vw) - 1);
        cy = std::clamp(static_cast<int>(std::lround(cy + dy)), vy, vy + std::max(1, vh) - 1);
    }

    if (useExplicitPos || (humanize && jitterPx > 0.0f)) {
        SetCursorPos(cx, cy);
    }

    const DWORD downFlag = rightButton ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_LEFTDOWN;
    const DWORD upFlag   = rightButton ? MOUSEEVENTF_RIGHTUP   : MOUSEEVENTF_LEFTUP;
    const int clicks = doubleClick ? 2 : 1;

    for (int i = 0; i < clicks; ++i) {
        SendMouseButtonFlag(downFlag);
        if (humanize) {
            Sleep(static_cast<DWORD>(std::lround(RandUniform(12.0, 32.0))));
        }
        SendMouseButtonFlag(upFlag);
        if (i + 1 < clicks) {
            Sleep(humanize ? static_cast<DWORD>(std::lround(RandUniform(40.0, 80.0))) : 40);
        }
    }

    return POINT{cx, cy};
}

double ComputeNextIntervalMs(double baseIntervalMs, bool humanize, double strength) {
    const double base = std::max(10.0, baseIntervalMs);
    if (!humanize) return base;
    const double sigma = base * std::clamp(strength, 0.05, 0.5);
    const double delay = RandGaussian(base, sigma);
    return std::clamp(delay, 15.0, base * 2.2);
}

// ---------------------------------------------------------------------------
// SmartClickerEngine
// ---------------------------------------------------------------------------
SmartClickerEngine::~SmartClickerEngine() {
    Stop(L"关闭程序");
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool SmartClickerEngine::Start(const ClickerConfig& cfg, Callbacks cb) {
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        cb_ = std::move(cb);
        stopReasonOverride_.clear();
    }
    stopRequested_.store(false, std::memory_order_release);
    totalClicks_.store(0, std::memory_order_relaxed);
    currentCps_.store(0.0f, std::memory_order_relaxed);
    running_.store(true, std::memory_order_release);

    worker_ = std::thread(&SmartClickerEngine::RunLoop, this, cfg);
    return true;
}

void SmartClickerEngine::Stop(const std::wstring& reason) {
    if (!running_.load(std::memory_order_acquire)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (stopReasonOverride_.empty()) {
            stopReasonOverride_ = reason;
        }
    }
    stopRequested_.store(true, std::memory_order_release);
}

ClickerStats SmartClickerEngine::GetStats() const {
    return ClickerStats{
        totalClicks_.load(std::memory_order_relaxed),
        currentCps_.load(std::memory_order_relaxed),
        running_.load(std::memory_order_acquire)
    };
}

bool SmartClickerEngine::WaitInterruptibleMs(double ms, bool checkCornerFailsafe, std::wstring& outReason) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::microseconds(static_cast<int64_t>(ms * 1000.0));
    while (std::chrono::steady_clock::now() < deadline) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            outReason = L"用户手动停止";
            return true;
        }
        if (IsEscapeKeyDown()) {
            outReason = L"按下 ESC 紧急急停";
            return true;
        }
        if (checkCornerFailsafe && IsCornerFailsafeTriggered()) {
            outReason = L"触发左上角安全急停";
            return true;
        }
        const auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (remaining <= 0) break;
        Sleep(static_cast<DWORD>(std::min<int64_t>(remaining, 12)));
    }
    return false;
}

void SmartClickerEngine::RunLoop(ClickerConfig cfg) {
    auto emitLog = [&](const std::wstring& msg) {
        std::function<void(const std::wstring&)> fn;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            fn = cb_.onLog;
        }
        if (fn) fn(msg);
    };
    auto emitStats = [&](int clicks, float cps, bool isRun) {
        std::function<void(const ClickerStats&)> fn;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            fn = cb_.onStats;
        }
        if (fn) fn(ClickerStats{clicks, cps, isRun});
    };

    wchar_t startBuf[256]{};
    swprintf_s(startBuf, L"[连点启动] 模式=%s | 间隔=%.0fms | 拟人化=%s",
               cfg.fixedMode ? L"固定点" : L"跟随鼠标",
               static_cast<double>(cfg.intervalMs),
               cfg.humanize ? L"开" : L"关");
    emitLog(startBuf);

    const auto startTime = std::chrono::steady_clock::now();
    std::deque<double> recentTimes;
    std::wstring stopReason = L"任务完成";

    bool hasAnchor = false;
    POINT anchor{};
    POINT lastSent{};
    auto lastStatsEmit = startTime;

    while (!stopRequested_.load(std::memory_order_acquire)) {
        if (IsEscapeKeyDown()) {
            stopReason = L"按下 ESC 紧急急停";
            break;
        }
        if (cfg.cornerFailsafe && IsCornerFailsafeTriggered()) {
            stopReason = L"触发左上角安全急停";
            break;
        }
        if (cfg.lockWindow && !cfg.lockedWindowTitle.empty()) {
            const std::wstring active = GetForegroundWindowTitle();
            if (active.find(cfg.lockedWindowTitle) == std::wstring::npos) {
                if (WaitInterruptibleMs(120.0, cfg.cornerFailsafe, stopReason)) {
                    break;
                }
                continue;
            }
        }

        bool usePos = false;
        int tx = 0;
        int ty = 0;
        if (cfg.fixedMode) {
            usePos = true;
            tx = cfg.fixedX;
            ty = cfg.fixedY;
        } else if (cfg.humanize && cfg.jitterPx > 0.0f) {
            const POINT cur = GetCursorPosScreen();
            if (!hasAnchor || std::abs(cur.x - lastSent.x) > 1 || std::abs(cur.y - lastSent.y) > 1) {
                anchor = cur;
                hasAnchor = true;
            }
            usePos = true;
            tx = anchor.x;
            ty = anchor.y;
        } else {
            hasAnchor = false;
        }

        const POINT sent = PerformClick(
            usePos, tx, ty, cfg.rightButton, cfg.doubleClick, cfg.humanize, cfg.jitterPx);
        if (!cfg.fixedMode && cfg.humanize && cfg.jitterPx > 0.0f) {
            lastSent = sent;
        }

        const auto nowTp = std::chrono::steady_clock::now();
        const double nowSec = std::chrono::duration<double>(nowTp - startTime).count();
        const int clicks = totalClicks_.fetch_add(1, std::memory_order_relaxed) + 1;
        recentTimes.push_back(nowSec);
        const double cutoff = nowSec - 1.5;
        while (!recentTimes.empty() && recentTimes.front() < cutoff) {
            recentTimes.pop_front();
        }
        const double span = std::min(1.5, std::max(0.05, nowSec));
        const float cps = static_cast<float>(static_cast<double>(recentTimes.size()) / span);
        currentCps_.store(cps, std::memory_order_relaxed);

        // Throttle stats UI callback to ~20 Hz so high-CPS clicking never floods the UI message queue.
        if (std::chrono::duration_cast<std::chrono::milliseconds>(nowTp - lastStatsEmit).count() >= 50 ||
            clicks == 1 || (cfg.maxClicks > 0 && clicks >= cfg.maxClicks)) {
            lastStatsEmit = nowTp;
            emitStats(clicks, cps, true);
        }

        if (cfg.maxClicks > 0 && clicks >= cfg.maxClicks) {
            wchar_t doneBuf[96]{};
            swprintf_s(doneBuf, L"已达到目标次数 (%d 次)", cfg.maxClicks);
            stopReason = doneBuf;
            break;
        }

        const double delayMs = ComputeNextIntervalMs(cfg.intervalMs, cfg.humanize, cfg.timeJitter);
        if (WaitInterruptibleMs(delayMs, cfg.cornerFailsafe, stopReason)) {
            break;
        }
    }

    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (!stopReasonOverride_.empty()) {
            stopReason = stopReasonOverride_;
        }
    }

    const int finalClicks = totalClicks_.load(std::memory_order_relaxed);
    currentCps_.store(0.0f, std::memory_order_relaxed);
    running_.store(false, std::memory_order_release);

    wchar_t stopBuf[256]{};
    swprintf_s(stopBuf, L"[连点停止] %s（本次共点击 %d 次）", stopReason.c_str(), finalClicks);
    emitLog(stopBuf);
    emitStats(finalClicks, 0.0f, false);

    std::function<void(const std::wstring&)> stopFn;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        stopFn = cb_.onStop;
    }
    if (stopFn) stopFn(stopReason);
}

// ---------------------------------------------------------------------------
// Native lightweight dark-mode Win32 Text Input Dialog (zero extra DLLs)
// ---------------------------------------------------------------------------
namespace {

constexpr wchar_t kInputDlgClass[] = L"SilkMark_TextInput_Dlg";
constexpr int IDC_INPUT_EDIT   = 301;
constexpr int IDC_INPUT_OK     = 302;
constexpr int IDC_INPUT_CANCEL = 303;

struct InputDlgState {
    std::wstring* value = nullptr;
    bool accepted = false;
    bool closed = false;
    bool multiline = false;
    HFONT hFont = nullptr;
    HFONT hBoldFont = nullptr;
    HFONT hEditFont = nullptr;
    HBRUSH hBgBrush = nullptr;
    HBRUSH hEditBrush = nullptr;
    HWND hEdit = nullptr;
};

std::wstring ReadEditStr(HWND hwnd) {
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len + 1), L'\0');
    const int copied = GetWindowTextW(hwnd, s.data(), len + 1);
    s.resize(static_cast<size_t>(std::max(0, copied)));
    return s;
}

LRESULT CALLBACK InputDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<InputDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(226, 232, 240));
        SetBkColor(hdc, RGB(19, 23, 34));
        return reinterpret_cast<INT_PTR>(st ? st->hBgBrush : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLOREDIT: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(248, 250, 252));
        SetBkColor(hdc, RGB(30, 36, 52));
        return reinterpret_cast<INT_PTR>(st ? st->hEditBrush : GetStockObject(BLACK_BRUSH));
    }
    case WM_COMMAND:
        if (st) {
            const int id = LOWORD(wParam);
            if (id == IDC_INPUT_OK || id == IDOK) {
                *st->value = ReadEditStr(st->hEdit);
                st->accepted = true;
                st->closed = true;
                DestroyWindow(hwnd);
                return 0;
            }
            if (id == IDC_INPUT_CANCEL || id == IDCANCEL) {
                st->closed = true;
                DestroyWindow(hwnd);
                return 0;
            }
        }
        break;
    case WM_CLOSE:
        if (st) st->closed = true;
        DestroyWindow(hwnd);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

bool OpenTextInputDialog(
    HWND parentHwnd,
    const wchar_t* title,
    const wchar_t* label,
    std::wstring& inOutText,
    bool multiline,
    bool monospace
) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    static bool s_registered = false;
    if (!s_registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = InputDlgProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(19, 23, 34));
        wc.lpszClassName = kInputDlgClass;
        RegisterClassExW(&wc);
        s_registered = true;
    }

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForSystem();
    auto S = [dpi](int v) -> int { return MulDiv(v, static_cast<int>(dpi), 96); };

    const int dlgW = S(multiline ? 580 : 480);
    const int dlgH = S(multiline ? 420 : 186);

    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = parentHwnd
        ? MonitorFromWindow(parentHwnd, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{};
    if (GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }
    const int posX = work.left + (work.right - work.left - dlgW) / 2;
    const int posY = work.top + (work.bottom - work.top - dlgH) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        kInputDlgClass,
        title ? title : L"编辑参数",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        posX, posY, dlgW, dlgH,
        parentHwnd, nullptr, hInst, nullptr
    );
    if (!hwnd) return false;

    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));

    InputDlgState st{};
    st.value = &inOutText;
    st.multiline = multiline;
    st.hBgBrush = CreateSolidBrush(RGB(19, 23, 34));
    st.hEditBrush = CreateSolidBrush(RGB(30, 36, 52));
    st.hFont = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.hBoldFont = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.hEditFont = CreateFontW(-S(monospace ? 13 : 14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | (monospace ? FF_MODERN : FF_SWISS),
                               monospace ? L"Consolas" : L"Microsoft YaHei UI");
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));

    RECT cr{};
    GetClientRect(hwnd, &cr);
    const int cw = cr.right - cr.left;
    const int ch = cr.bottom - cr.top;
    const int margin = S(20);
    const int fullW = cw - margin * 2;

    HWND hLbl = CreateWindowExW(0, L"STATIC", label ? label : L"请输入内容：",
                                WS_CHILD | WS_VISIBLE,
                                margin, S(16), fullW, S(24), hwnd, nullptr, hInst, nullptr);
    SendMessageW(hLbl, WM_SETFONT, reinterpret_cast<WPARAM>(st.hBoldFont), TRUE);

    // Convert \n -> \r\n for Win32 multiline EDIT control
    std::wstring editVal;
    editVal.reserve(inOutText.size() + 32);
    for (size_t i = 0; i < inOutText.size(); ++i) {
        if (inOutText[i] == L'\n' && (i == 0 || inOutText[i - 1] != L'\r')) {
            editVal += L"\r\n";
        } else {
            editVal += inOutText[i];
        }
    }

    const int editTop = S(46);
    const int btnH = S(34);
    const int btnY = ch - S(16) - btnH;
    const int editH = multiline ? std::max(S(100), btnY - editTop - S(14)) : S(32);

    DWORD editStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL;
    if (multiline) {
        editStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_BORDER | WS_VSCROLL |
                    ES_MULTILINE | ES_AUTOVSCROLL | ES_WANTRETURN;
    }
    st.hEdit = CreateWindowExW(0, L"EDIT", editVal.c_str(), editStyle,
                               margin, editTop, fullW, editH,
                               hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INPUT_EDIT)), hInst, nullptr);
    SendMessageW(st.hEdit, WM_SETFONT, reinterpret_cast<WPARAM>(st.hEditFont), TRUE);
    SendMessageW(st.hEdit, EM_SETLIMITTEXT, 65536, 0);

    const int btnW = S(96);
    HWND hCancel = CreateWindowExW(0, L"BUTTON", L"取消",
                                   WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
                                   cw - margin - btnW, btnY, btnW, btnH,
                                   hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INPUT_CANCEL)), hInst, nullptr);
    HWND hOk = CreateWindowExW(0, L"BUTTON", L"确定",
                               WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON,
                               cw - margin - btnW * 2 - S(10), btnY, btnW, btnH,
                               hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_INPUT_OK)), hInst, nullptr);
    SendMessageW(hCancel, WM_SETFONT, reinterpret_cast<WPARAM>(st.hFont), TRUE);
    SendMessageW(hOk, WM_SETFONT, reinterpret_cast<WPARAM>(st.hBoldFont), TRUE);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(st.hEdit);
    if (!multiline) {
        SendMessageW(st.hEdit, EM_SETSEL, 0, -1);
    }

    MSG msg{};
    while (!st.closed) {
        const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm <= 0) {
            if (gm == 0) PostQuitMessage(static_cast<int>(msg.wParam));
            DestroyWindow(hwnd);
            break;
        }
        if (msg.message == WM_KEYDOWN) {
            if (msg.wParam == VK_ESCAPE) {
                PostMessageW(hwnd, WM_COMMAND, IDC_INPUT_CANCEL, 0);
                continue;
            }
            if (msg.wParam == VK_RETURN) {
                const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
                if (!multiline || ctrl) {
                    PostMessageW(hwnd, WM_COMMAND, IDC_INPUT_OK, 0);
                    continue;
                }
            }
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }

    DeleteObject(st.hFont);
    DeleteObject(st.hBoldFont);
    DeleteObject(st.hEditFont);
    DeleteObject(st.hBgBrush);
    DeleteObject(st.hEditBrush);

    if (st.accepted) {
        // Normalize \r\n -> \n
        std::wstring norm;
        norm.reserve(inOutText.size());
        for (wchar_t c : inOutText) {
            if (c != L'\r') norm += c;
        }
        inOutText.swap(norm);
    }
    return st.accepted;
}

} // namespace silk::clicker
