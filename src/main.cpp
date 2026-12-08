#include "app_state.h"
#include "zoom_engine.h"
#include "overlay_engine.h"
#include "toast_overlay.h"
#include "capture_overlay.h"
#include "translation_popup.h"
#include "pin_overlay.h"
#include "presenter_overlay.h"
#include "glass_toys.h"
#include "tts_engine.h"
#include "ocr_vision.h"
#include "snap_config.h"
#include "workbench_window.h"
#include "../resources/resource.h"

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <commctrl.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

namespace {

using namespace silk;

constexpr wchar_t kMutexName[]    = L"Local\\SilkMark_SingleInstance_Mutex_v1";
constexpr wchar_t kTrayWndClass[] = L"SilkMark_TrayHost_Class";
constexpr wchar_t kRegRunPath[]   = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRegAppName[]   = L"SilkMark";
constexpr UINT_PTR kDelayedCaptureTimerId = 8801;

SharedState                  g_state;
ZoomEngine*                  g_zoom       = nullptr;
OverlayEngine*               g_overlay    = nullptr;
ToastOverlay*                g_toast      = nullptr;
silk::snap::CaptureOverlay*      g_capture    = nullptr;
silk::snap::TranslationPopup*    g_transPopup = nullptr;
silk::pin::PinManager*           g_pinMgr     = nullptr;
silk::presenter::SpotlightOverlay* g_spotlight = nullptr;
silk::presenter::KeycastOverlay*   g_keycast   = nullptr;
silk::toys::PrivacyBlurManager*    g_blurMgr   = nullptr;
silk::toys::GhostWindowManager*    g_ghostMgr  = nullptr;
silk::tts::TtsEngine*              g_tts       = nullptr;
WorkbenchWindow*                 g_workbench  = nullptr;
HHOOK                            g_mouseHook  = nullptr;
HWND                             g_trayHwnd   = nullptr;
HICON                            g_trayIcon   = nullptr;
NOTIFYICONDATAW                  g_nid{};

struct OcrToastResult {
    bool         ok = false;
    std::wstring text;
    std::wstring err;
    double       elapsedMs = 0.0;
};

void CopyWideTextToClipboard(HWND owner, const std::wstring& txt) {
    if (txt.empty()) return;
    const size_t bytes = (txt.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return;
    if (void* ptr = GlobalLock(hMem)) {
        std::memcpy(ptr, txt.c_str(), bytes);
        GlobalUnlock(hMem);
        if (OpenClipboard(owner)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
                GlobalFree(hMem);
            }
            CloseClipboard();
            return;
        }
    }
    GlobalFree(hMem);
}

std::thread g_ocrThread;
std::atomic<bool> g_ocrRunning{false};
std::atomic<bool> g_appShuttingDown{false};

void RunOfflineOcrToClipboardAsync(std::vector<uint8_t> bgra, int w, int h) {
    if (bgra.empty() || w <= 0 || h <= 0) return;
    if (g_ocrRunning.exchange(true, std::memory_order_acq_rel)) return; // Prevent overlapping OCR storms
    if (g_ocrThread.joinable()) {
        g_ocrThread.join();
    }
    HWND tray = g_trayHwnd;
    g_ocrThread = std::thread([bgra = std::move(bgra), w, h, tray]() {
        silk::clicker::VisionEngine ve;
        std::shared_ptr<silk::clicker::VisionPreview> pv;
        std::wstring err;
        auto* res = new OcrToastResult();
        if (ve.RecognizeBgraBuffer(bgra.data(), w, h, 0, 0, {}, false, pv, err) && pv) {
            res->ok = true;
            res->elapsedMs = pv->elapsedMs;
            for (size_t i = 0; i < pv->items.size(); ++i) {
                if (i > 0) res->text += L"\r\n";
                res->text += pv->items[i].text;
            }
        } else {
            res->ok = false;
            res->err = err.empty() ? L"离线 OCR 识别失败" : err;
        }
        g_ocrRunning.store(false, std::memory_order_release);
        if (!g_appShuttingDown.load(std::memory_order_acquire) && tray && IsWindow(tray)) {
            if (!PostMessageW(tray, WM_APP_OCR_DONE, 0, reinterpret_cast<LPARAM>(res))) {
                delete res;
            }
        } else {
            delete res;
        }
    });
}

// Load crisp HiDPI application icon embedded in SilkMark.exe resources.
HICON LoadAppTrayIcon(HINSTANCE hInstance) {
    const UINT dpi = GetDpiForSystem();
    const int cx = GetSystemMetricsForDpi(SM_CXSMICON, dpi);
    const int cy = GetSystemMetricsForDpi(SM_CYSMICON, dpi);
    HICON icon = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, cx, cy, LR_DEFAULTCOLOR));
    return icon ? icon : LoadIconW(nullptr, IDI_APPLICATION);
}

bool IsAutoStartEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegRunPath, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    DWORD type = 0;
    DWORD size = 0;
    bool exists = (RegQueryValueExW(hKey, kRegAppName, nullptr, &type, nullptr, &size) == ERROR_SUCCESS);
    RegCloseKey(hKey);
    return exists;
}

void SetAutoStartEnabled(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRegRunPath, 0, KEY_WRITE, &hKey) != ERROR_SUCCESS) {
        return;
    }
    if (enable) {
        wchar_t exePath[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring cmd = L"\"";
        cmd += exePath;
        cmd += L"\" --minimized";
        RegSetValueExW(
            hKey,
            kRegAppName,
            0,
            REG_SZ,
            reinterpret_cast<const BYTE*>(cmd.c_str()),
            static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t))
        );
    } else {
        RegDeleteValueW(hKey, kRegAppName);
    }
    RegCloseKey(hKey);
}

void SetAnnotateTool(AnnotateTool next, bool showToast = true) {
    const auto prev = static_cast<AnnotateTool>(g_state.annotateTool.exchange(static_cast<int>(next), std::memory_order_acq_rel));

    if (g_trayHwnd) {
        if (next != AnnotateTool::None) {
            RegisterHotKey(g_trayHwnd, HOTKEY_ANNOTATE_EXIT, 0, VK_ESCAPE);
        } else {
            UnregisterHotKey(g_trayHwnd, HOTKEY_ANNOTATE_EXIT);
        }
    }

    if (g_overlay) {
        g_overlay->SetToolMode(next);
    }

    if (showToast && g_toast && next != prev) {
        if (next == AnnotateTool::Pen) {
            int cIdx = g_state.strokeColorIndex.load(std::memory_order_relaxed);
            if (cIdx < 0 || cIdx >= kColorPresetCount) cIdx = 0;
            g_toast->ShowInfoToast(L"画笔标注模式", L"左键拖动划线 · 右键 / Esc / 再按退出", kColorPresets[cIdx].rgb);
        } else if (next == AnnotateTool::Eraser) {
            g_toast->ShowInfoToast(L"橡皮擦模式", L"左键按住擦除整笔 · 右键 / Esc / 再按退出", 0xF472B6);
        } else {
            g_toast->ShowInfoToast(L"已退出标注模式", L"已恢复正常鼠标操作", 0x94A3B8);
        }
    }

    if (g_trayHwnd) {
        PostMessageW(g_trayHwnd, WM_APP_SYNC_WORKBENCH, 0, 0);
    }
}

void TriggerTogglePen() {
    if (g_state.recordingShortcut.load(std::memory_order_acquire) ||
        g_state.screenshotActive.load(std::memory_order_acquire)) {
        return;
    }
    const auto cur = static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire));
    SetAnnotateTool(cur == AnnotateTool::Pen ? AnnotateTool::None : AnnotateTool::Pen, true);
}

void TriggerToggleEraser() {
    if (g_state.recordingShortcut.load(std::memory_order_acquire) ||
        g_state.screenshotActive.load(std::memory_order_acquire)) {
        return;
    }
    const auto cur = static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire));
    SetAnnotateTool(cur == AnnotateTool::Eraser ? AnnotateTool::None : AnnotateTool::Eraser, true);
}

void TriggerToggleMode() {
    const bool newFollow = !g_state.panFollowMode.load(std::memory_order_relaxed);
    g_state.panFollowMode.store(newFollow, std::memory_order_release);
    if (g_zoom) {
        g_zoom->OnPanModeChanged(newFollow);
    }
    if (g_trayHwnd) {
        PostMessageW(g_trayHwnd, WM_APP_SHOW_TOAST, newFollow ? 1 : 0, 0);
        PostMessageW(g_trayHwnd, WM_APP_SYNC_WORKBENCH, 0, 0);
    }
}

void TriggerClearLines() {
    g_state.hasStrokes.store(false, std::memory_order_release);
    if (g_overlay) g_overlay->ClearAll();
    const auto cur = static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire));
    if (cur == AnnotateTool::Eraser) {
        SetAnnotateTool(AnnotateTool::None, false);
    }
}

void ApplyGlobalStealth(bool stealth, bool showToast = false) {
    g_state.stealthMode.store(stealth, std::memory_order_release);
    SaveConfig(g_state);
    if (g_pinMgr)     g_pinMgr->SetGlobalStealth(stealth);
    if (g_transPopup) g_transPopup->SetStealthMode(stealth);
    if (showToast && g_toast) {
        g_toast->ShowInfoToast(
            stealth ? L"防录屏 / 防共享隐身已开启" : L"防录屏 / 防共享隐身已关闭",
            stealth ? L"贴图与 AI 翻译弹窗在腾讯会议 / OBS 中完全不可见" : L"贴图与 AI 弹窗恢复正常屏幕捕获可见",
            stealth ? 0x06B6D4u : 0x94A3B8u
        );
    }
    if (g_workbench) g_workbench->Refresh();
}

void TriggerCircleToAsk() {
    if (!g_overlay || !g_transPopup) return;
    if (g_state.recordingShortcut.load(std::memory_order_acquire) ||
        g_state.screenshotActive.load(std::memory_order_acquire)) {
        return;
    }

    RECT rc{};
    if (!g_overlay->GetLastStrokeScreenRect(rc)) {
        if (g_toast) {
            g_toast->ShowInfoToast(L"画圈即问 (Alt + Q)", L"请先用画笔圈出想提问的内容，再按 Alt + Q 提问", 0xF59E0Bu);
        }
        return;
    }

    if (static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire)) != AnnotateTool::None) {
        SetAnnotateTool(AnnotateTool::None, false);
    }

    const int w = std::max<int>(1, rc.right - rc.left);
    const int h = std::max<int>(1, rc.bottom - rc.top);

    // Briefly hide annotation ink for 1ms so DeepSeek sees a 100% clean unobstructed desktop crop!
    g_overlay->SetTempHidden(true);
    DwmFlush();

    silk::snap::CropPayload payload{};
    payload.width = w;
    payload.height = h;
    payload.screenRect = rc;
    payload.bgraPixels.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);

    bool captured = false;
    HDC screenDC = GetDC(nullptr);
    if (screenDC) {
        HDC memDC = CreateCompatibleDC(screenDC);
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = w;
        bmi.bmiHeader.biHeight = -h; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP hBmp = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (memDC && hBmp && bits) {
            HGDIOBJ old = SelectObject(memDC, hBmp);
            if (BitBlt(memDC, 0, 0, w, h, screenDC, rc.left, rc.top, SRCCOPY)) {
                std::memcpy(payload.bgraPixels.data(), bits, payload.bgraPixels.size());
                for (size_t i = 3; i < payload.bgraPixels.size(); i += 4) {
                    payload.bgraPixels[i] = 255;
                }
                captured = true;
            }
            SelectObject(memDC, old);
        }
        if (hBmp) DeleteObject(hBmp);
        if (memDC) DeleteDC(memDC);
        ReleaseDC(nullptr, screenDC);
    }

    g_overlay->SetTempHidden(false);

    if (!captured) {
        if (g_toast) {
            g_toast->ShowInfoToast(L"画圈即问：桌面取样失败",
                                   L"当前桌面处于锁屏或受保护界面，无法截取画面", 0xEF4444u);
        }
        return;
    }

    auto cfg = silk::snap::LoadSnapConfig();
    silk::snap::TranslationPopup::Callbacks pcb{};
    pcb.onRecapture = []() {
        if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_START_CAPTURE, 0, 0);
    };
    pcb.onStealthToggled = [](bool st) {
        ApplyGlobalStealth(st, true);
    };
    pcb.onSpeakToggle = [](const std::wstring& txt) {
        if (!g_tts) return;
        if (g_tts->IsSpeaking()) {
            g_tts->Stop();
        } else {
            g_tts->Speak(txt, g_state.ttsRate.load(std::memory_order_relaxed),
                         g_state.ttsVoiceIndex.load(std::memory_order_relaxed));
        }
    };
    pcb.isSpeaking = []() {
        return g_tts && g_tts->IsSpeaking();
    };
    const int popupTheme = ResolveWidgetTheme(g_state, g_state.popupThemeIndex.load(std::memory_order_relaxed));
    const bool stealth = g_state.stealthMode.load(std::memory_order_relaxed);
    g_transPopup->ShowAndAsk(std::move(payload), std::move(cfg), std::move(pcb), popupTheme, stealth);
}

bool ReadWideTextFromClipboard(HWND owner, std::wstring& outText) {
    outText.clear();
    if (!IsClipboardFormatAvailable(CF_UNICODETEXT)) return false;
    if (!OpenClipboard(owner)) return false;
    bool ok = false;
    HANDLE hData = GetClipboardData(CF_UNICODETEXT);
    if (hData) {
        const wchar_t* ptr = static_cast<const wchar_t*>(GlobalLock(hData));
        if (ptr) {
            outText = ptr;
            GlobalUnlock(hData);
            ok = true;
        }
    }
    CloseClipboard();
    return ok;
}

void TriggerSpeakSelection() {
    if (!g_tts) return;
    if (g_tts->IsSpeaking()) {
        g_tts->Stop();
        if (g_toast) {
            g_toast->ShowInfoToast(L"已停止朗读", L"选中文字按 Alt + R 可随时再次朗读", 0x94A3B8u);
        }
        return;
    }

    // Wait briefly for Alt key release so synthetic Ctrl+C is never misinterpreted as Alt+Ctrl+C.
    for (int i = 0; i < 16 && IsAltPressed(); ++i) {
        Sleep(10);
    }

    // Snapshot existing plain text clipboard so we can restore it non-destructively!
    std::wstring savedClip;
    const bool hadSavedClip = ReadWideTextFromClipboard(g_trayHwnd, savedClip);
    const DWORD seqBefore = GetClipboardSequenceNumber();

    // Synthesize Ctrl + C into the active foreground application.
    INPUT inputs[6]{};
    int n = 0;
    if (IsAltPressed()) {
        inputs[n].type = INPUT_KEYBOARD; inputs[n].ki.wVk = VK_MENU;    inputs[n].ki.dwFlags = KEYEVENTF_KEYUP; ++n;
    }
    inputs[n].type = INPUT_KEYBOARD; inputs[n].ki.wVk = VK_CONTROL; inputs[n].ki.dwFlags = 0;               ++n;
    inputs[n].type = INPUT_KEYBOARD; inputs[n].ki.wVk = 'C';        inputs[n].ki.dwFlags = 0;               ++n;
    inputs[n].type = INPUT_KEYBOARD; inputs[n].ki.wVk = 'C';        inputs[n].ki.dwFlags = KEYEVENTF_KEYUP; ++n;
    inputs[n].type = INPUT_KEYBOARD; inputs[n].ki.wVk = VK_CONTROL; inputs[n].ki.dwFlags = KEYEVENTF_KEYUP; ++n;
    SendInput(static_cast<UINT>(n), inputs, sizeof(INPUT));

    // Wait up to 240ms for foreground app to populate clipboard.
    bool gotNewClip = false;
    for (int i = 0; i < 24; ++i) {
        Sleep(10);
        if (GetClipboardSequenceNumber() != seqBefore) {
            gotNewClip = true;
            break;
        }
    }

    std::wstring selected;
    if (gotNewClip) {
        ReadWideTextFromClipboard(g_trayHwnd, selected);
        if (hadSavedClip) {
            CopyWideTextToClipboard(g_trayHwnd, savedClip);
        }
    }

    // Trim whitespace check
    bool hasVisible = false;
    for (wchar_t c : selected) {
        if (c != L' ' && c != L'\t' && c != L'\r' && c != L'\n') {
            hasVisible = true;
            break;
        }
    }
    if (!hasVisible) {
        if (g_toast) {
            g_toast->ShowInfoToast(L"全局划词朗读 (Alt + R)",
                                   L"请先用鼠标选中一段文字，再按 Alt + R 开始朗读", 0xF59E0Bu);
        }
        return;
    }

    g_tts->Speak(selected, g_state.ttsRate.load(std::memory_order_relaxed),
                 g_state.ttsVoiceIndex.load(std::memory_order_relaxed));

    if (g_toast) {
        std::wstring preview;
        preview.reserve(32);
        for (wchar_t c : selected) {
            if (c == L'\r' || c == L'\n' || c == L'\t') c = L' ';
            if (c == L' ' && (preview.empty() || preview.back() == L' ')) continue;
            preview.push_back(c);
            if (preview.size() >= 24) { preview += L"…"; break; }
        }
        g_toast->ShowInfoToast(L"🔊 正在朗读选中文字",
                               L"「" + preview + L"」 · 再按 Alt + R 停止", 0x06B6D4u);
    }
}

void StartCaptureFlow() {
    if (!g_capture || g_capture->IsActive()) return;
    if (g_transPopup) {
        g_transPopup->Close(false);
    }

    // Exit interactive Pen/Eraser mode cleanly before screenshot while keeping drawn strokes visible for capture.
    if (static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire)) != AnnotateTool::None) {
        SetAnnotateTool(AnnotateTool::None, false);
    }

    // Release Fixed-mode ClipCursor so user can freely select across the entire screen.
    if (g_state.clipActive.load(std::memory_order_acquire)) {
        ClipCursor(nullptr);
    }
    g_state.screenshotActive.store(true, std::memory_order_release);

    silk::snap::CaptureOverlay::Callbacks cb{};
    cb.onCaptured = [](int w, int h) {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_COPIED, static_cast<WPARAM>(w), static_cast<LPARAM>(h));
        }
    };
    cb.onPin = [](silk::snap::CropPayload&& payload) {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
        }
        if (g_pinMgr) {
            g_pinMgr->CreatePin(std::move(payload));
        }
    };
    cb.onOcr = [](silk::snap::CropPayload&& payload) {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
        }
        RunOfflineOcrToClipboardAsync(std::move(payload.bgraPixels), payload.width, payload.height);
    };
    cb.onTranslate = [](silk::snap::CropPayload&& payload) {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
        }
        if (g_transPopup) {
            auto cfg = silk::snap::LoadSnapConfig();
            silk::snap::TranslationPopup::Callbacks pcb{};
            pcb.onRecapture = []() {
                if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_START_CAPTURE, 0, 0);
            };
            pcb.onStealthToggled = [](bool st) {
                ApplyGlobalStealth(st, true);
            };
            pcb.onSpeakToggle = [](const std::wstring& txt) {
                if (!g_tts) return;
                if (g_tts->IsSpeaking()) {
                    g_tts->Stop();
                } else {
                    g_tts->Speak(txt, g_state.ttsRate.load(std::memory_order_relaxed),
                                 g_state.ttsVoiceIndex.load(std::memory_order_relaxed));
                }
            };
            pcb.isSpeaking = []() {
                return g_tts && g_tts->IsSpeaking();
            };
            const int popupTheme = ResolveWidgetTheme(g_state, g_state.popupThemeIndex.load(std::memory_order_relaxed));
            const bool stealth = g_state.stealthMode.load(std::memory_order_relaxed);
            g_transPopup->ShowAndTranslate(std::move(payload), std::move(cfg), std::move(pcb), popupTheme, stealth);
        }
    };
    cb.onCancelled = []() {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
        }
    };
    cb.onOpenSettings = [](HWND owner) {
        auto cfg = silk::snap::LoadSnapConfig();
        if (silk::snap::OpenApiSettingsDialog(owner, cfg) && g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_SYNC_WORKBENCH, 0, 0);
        }
    };

    const int capTheme = ResolveWidgetTheme(g_state, g_state.captureThemeIndex.load(std::memory_order_relaxed));
    if (!g_capture->StartCapture(std::move(cb), capTheme)) {
        g_state.screenshotActive.store(false, std::memory_order_release);
        if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_CAPTURE_ENDED, 0, 0);
    }
}

void UnregisterAppHotkeys(HWND hwnd) {
    UnregisterHotKey(hwnd, HOTKEY_ZOOM_IN);
    UnregisterHotKey(hwnd, HOTKEY_ZOOM_OUT);
    UnregisterHotKey(hwnd, HOTKEY_ZOOM_RESET);
    UnregisterHotKey(hwnd, HOTKEY_TOGGLE_MODE);
    UnregisterHotKey(hwnd, HOTKEY_TOGGLE_PEN);
    UnregisterHotKey(hwnd, HOTKEY_TOGGLE_ERASER);
    UnregisterHotKey(hwnd, HOTKEY_CLEAR_LINES);
    UnregisterHotKey(hwnd, HOTKEY_SCREENSHOT);
    UnregisterHotKey(hwnd, HOTKEY_CLICKER_TOGGLE);
    UnregisterHotKey(hwnd, HOTKEY_CLICKER_PICK);
    UnregisterHotKey(hwnd, HOTKEY_SPOTLIGHT);
    UnregisterHotKey(hwnd, HOTKEY_KEYCAST);
    UnregisterHotKey(hwnd, HOTKEY_ANNOTATE_EXIT);
    UnregisterHotKey(hwnd, HOTKEY_CIRCLE_ASK);
    UnregisterHotKey(hwnd, HOTKEY_BLUR_PATCH);
    UnregisterHotKey(hwnd, HOTKEY_GHOST_WINDOW);
    UnregisterHotKey(hwnd, HOTKEY_SPEAK_SELECTION);
}

void RegisterAppHotkeys(HWND hwnd) {
    UnregisterAppHotkeys(hwnd);

    uint32_t conflicts = 0;
    const uint32_t zMods = g_state.zoomMods.load(std::memory_order_relaxed);
    if (zMods != 0) {
        RegisterHotKey(hwnd, HOTKEY_ZOOM_IN,  zMods, VK_OEM_PLUS);
        RegisterHotKey(hwnd, HOTKEY_ZOOM_OUT, zMods, VK_OEM_MINUS);
    }

    auto regSlot = [&](int hotkeyId, ShortcutSlot slot, uint64_t packed) {
        HotkeyBinding b = UnpackBinding(packed);
        if (b.vk == 0 || IsMouseVk(b.vk)) return; // Mouse bindings are handled in WH_MOUSE_LL.
        if (!RegisterHotKey(hwnd, hotkeyId, b.mods, b.vk)) {
            conflicts |= (1u << static_cast<int>(slot));
        }
    };

    regSlot(HOTKEY_ZOOM_RESET,    SLOT_ZOOM_RESET,  g_state.bindZoomReset.load(std::memory_order_relaxed));
    regSlot(HOTKEY_TOGGLE_MODE,   SLOT_TOGGLE_MODE, g_state.bindToggleMode.load(std::memory_order_relaxed));
    regSlot(HOTKEY_TOGGLE_PEN,    SLOT_DRAW_BTN,    g_state.bindDrawBtn.load(std::memory_order_relaxed));
    regSlot(HOTKEY_TOGGLE_ERASER, SLOT_ERASER_BTN,  g_state.bindEraserBtn.load(std::memory_order_relaxed));
    regSlot(HOTKEY_CLEAR_LINES,   SLOT_CLEAR_LINES, g_state.bindClearLines.load(std::memory_order_relaxed));
    regSlot(HOTKEY_SCREENSHOT,    SLOT_SCREENSHOT,  g_state.bindScreenshot.load(std::memory_order_relaxed));

    // SmartClicker AI, Presenter & v5.4 Power Toys global hotkeys.
    RegisterHotKey(hwnd, HOTKEY_CLICKER_TOGGLE, 0, VK_F6);
    RegisterHotKey(hwnd, HOTKEY_CLICKER_PICK,   0, VK_F7);
    RegisterHotKey(hwnd, HOTKEY_SPOTLIGHT,      MOD_CONTROL | MOD_SHIFT, 'L');
    RegisterHotKey(hwnd, HOTKEY_KEYCAST,        MOD_CONTROL | MOD_SHIFT, 'K');
    RegisterHotKey(hwnd, HOTKEY_CIRCLE_ASK,     MOD_ALT, 'Q');
    RegisterHotKey(hwnd, HOTKEY_BLUR_PATCH,     MOD_CONTROL | MOD_SHIFT, 'B');
    RegisterHotKey(hwnd, HOTKEY_GHOST_WINDOW,   MOD_CONTROL | MOD_SHIFT, 'T');
    RegisterHotKey(hwnd, HOTKEY_SPEAK_SELECTION, MOD_ALT, 'R');

    if (static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire)) != AnnotateTool::None) {
        RegisterHotKey(hwnd, HOTKEY_ANNOTATE_EXIT, 0, VK_ESCAPE);
    }

    g_state.hotkeyConflictMask.store(conflicts, std::memory_order_release);
}

// Convert WM_XBUTTONDOWN/UP or WM_MBUTTONDOWN/UP to unified mouse VK.
inline uint32_t GetMouseVkFromMessage(WPARAM wParam, const MSLLHOOKSTRUCT* ms) {
    if (wParam == WM_XBUTTONDOWN || wParam == WM_XBUTTONUP) {
        const uint16_t xb = HIWORD(ms->mouseData);
        return (xb == XBUTTON1) ? VK_XBUTTON1 : (xb == XBUTTON2 ? VK_XBUTTON2 : 0);
    }
    if (wParam == WM_MBUTTONDOWN || wParam == WM_MBUTTONUP) {
        return VK_MBUTTON;
    }
    return 0;
}

// Ultra-fast low-level mouse hook. Never blocks, never renders, sub-microsecond hot path.
LRESULT CALLBACK LowLevelMouseProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode != HC_ACTION) {
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    // While Alt+A screenshot overlay or Workbench shortcut recorder is active, pass all mouse events cleanly.
    if (g_state.screenshotActive.load(std::memory_order_acquire) ||
        g_state.recordingShortcut.load(std::memory_order_acquire)) {
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lParam);

    // 1. Hot path: Mouse movement.
    if (wParam == WM_MOUSEMOVE) {
        if (g_state.clipActive.load(std::memory_order_acquire)) {
            const int32_t cl = g_state.clipLeft.load(std::memory_order_relaxed);
            const int32_t ct = g_state.clipTop.load(std::memory_order_relaxed);
            const int32_t cr = g_state.clipRight.load(std::memory_order_relaxed);
            const int32_t cb = g_state.clipBottom.load(std::memory_order_relaxed);
            if (cr > cl && cb > ct &&
                (ms->pt.x < cl || ms->pt.x >= cr || ms->pt.y < ct || ms->pt.y >= cb)) {
                RECT rc{cl, ct, cr, cb};
                ClipCursor(&rc);
                const int clampedX = std::clamp(static_cast<int>(ms->pt.x), cl, cr - 1);
                const int clampedY = std::clamp(static_cast<int>(ms->pt.y), ct, cb - 1);
                SetCursorPos(clampedX, clampedY);
                if (g_state.spotlightEnabled.load(std::memory_order_relaxed) && g_spotlight) {
                    g_spotlight->NotifyCursorMoved(clampedX, clampedY);
                }
                return 1;
            }
        }

        if (g_state.isZoomed.load(std::memory_order_relaxed) && g_zoom) {
            g_zoom->NotifyCursorMoved(ms->pt.x, ms->pt.y);
        }
        if (g_state.spotlightEnabled.load(std::memory_order_relaxed) && g_spotlight) {
            g_spotlight->NotifyCursorMoved(ms->pt.x, ms->pt.y);
        }
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    // 2. Smooth Zoom (configured mods + Wheel).
    if (wParam == WM_MOUSEWHEEL) {
        const uint32_t reqMods = g_state.zoomMods.load(std::memory_order_relaxed);
        if (reqMods != 0) {
            // Fast short-circuit: avoid querying all 9 modifier keys on normal scrolling!
            if (((reqMods & MOD_CONTROL) && !IsCtrlPressed()) ||
                ((reqMods & MOD_ALT)     && !IsAltPressed())  ||
                ((reqMods & MOD_SHIFT)   && !IsShiftPressed())) {
                return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
            }
            const short wheelDelta = static_cast<short>(HIWORD(ms->mouseData));
            if (wheelDelta != 0 && g_zoom) {
                g_zoom->AdjustZoomByWheel(wheelDelta, ms->pt.x, ms->pt.y);
            }
            return 1;
        }
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    // 3. Mouse button down (XButton1, XButton2, Middle Button): dispatch custom mouse bindings!
    if (wParam == WM_XBUTTONDOWN || wParam == WM_MBUTTONDOWN) {
        const uint32_t mvk = GetMouseVkFromMessage(wParam, ms);
        const uint32_t mBit = MouseVkToBit(mvk);
        if (mvk == 0 || mBit == 0) return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);

        const uint32_t curMods = GetCurrentModMask();
        auto matches = [&](uint64_t packed) {
            HotkeyBinding b = UnpackBinding(packed);
            return b.vk == mvk && b.mods == curMods;
        };

        // Check modified/specific action bindings FIRST (so e.g. Shift+X2 beats bare X2 draw!).
        if (matches(g_state.bindClearLines.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            TriggerClearLines();
            return 1;
        }
        if (matches(g_state.bindToggleMode.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            TriggerToggleMode();
            return 1;
        }
        if (matches(g_state.bindScreenshot.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_START_CAPTURE, 0, 0);
            return 1;
        }
        if (matches(g_state.bindZoomReset.load(std::memory_order_relaxed)) ||
            (mvk == VK_MBUTTON && curMods == g_state.zoomMods.load(std::memory_order_relaxed) &&
             g_state.isZoomed.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            if (g_zoom) g_zoom->ResetZoom();
            return 1;
        }

        // Toggle PPT-style stroke Eraser cursor mode (default: Back side button / XButton1).
        if (matches(g_state.bindEraserBtn.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            TriggerToggleEraser();
            return 1;
        }

        // Toggle Pen / Brush cursor mode (default: Forward side button / XButton2).
        if (matches(g_state.bindDrawBtn.load(std::memory_order_relaxed))) {
            g_state.swallowedMouseUpMask.fetch_or(mBit, std::memory_order_relaxed);
            TriggerTogglePen();
            return 1;
        }

        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    // 4. Mouse button up: swallow matching button-up for intercepted bindings (bitmask-safe).
    if (wParam == WM_XBUTTONUP || wParam == WM_MBUTTONUP) {
        const uint32_t mvk = GetMouseVkFromMessage(wParam, ms);
        const uint32_t mBit = MouseVkToBit(mvk);
        if (mvk != 0 && mBit != 0) {
            if ((g_state.swallowedMouseUpMask.fetch_and(~mBit, std::memory_order_relaxed) & mBit) != 0) {
                return 1;
            }
        }
        return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
    }

    return CallNextHookEx(g_mouseHook, nCode, wParam, lParam);
}

void ShowTrayContextMenu(HWND hwnd) {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_OPEN_WORKBENCH, L"打开 SilkMark 工作台");
    SetMenuDefaultItem(menu, IDM_OPEN_WORKBENCH, FALSE);
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    std::wstring scLabel = L"截屏 / 贴图 / 识字 / 翻译 (" + FormatBindingPacked(g_state.bindScreenshot.load(std::memory_order_relaxed)) + L")";
    AppendMenuW(menu, MF_STRING, IDM_SCREENSHOT,    scLabel.c_str());
    AppendMenuW(menu, MF_STRING, IDM_SMART_CLICKER, L"智点 AI（连点 · 找字 · 脚本）");
    AppendMenuW(menu, MF_STRING | (g_state.spotlightEnabled.load(std::memory_order_relaxed) ? MF_CHECKED : 0),
                IDM_TOGGLE_SPOTLIGHT, L"鼠标聚光灯 (Ctrl+Shift+L)");
    AppendMenuW(menu, MF_STRING | (g_state.keycastEnabled.load(std::memory_order_relaxed) ? MF_CHECKED : 0),
                IDM_TOGGLE_KEYCAST, L"按键实时回显 (Ctrl+Shift+K)");
    AppendMenuW(menu, MF_STRING, IDM_NEW_BLUR_PATCH, L"新建隐私打码块 (Ctrl+Shift+B)");
    AppendMenuW(menu, MF_STRING | (g_state.stealthMode.load(std::memory_order_relaxed) ? MF_CHECKED : 0),
                IDM_TOGGLE_STEALTH, L"防录屏 / 防共享隐身模式");
    const int pins = g_state.activePinCount.load(std::memory_order_relaxed);
    if (pins > 0) {
        std::wstring pinLbl = L"关闭全部桌面贴图 (" + std::to_wstring(pins) + L" 张)";
        AppendMenuW(menu, MF_STRING, IDM_CLOSE_ALL_PINS, pinLbl.c_str());
    }
    const int blurs = g_state.activeBlurCount.load(std::memory_order_relaxed);
    if (blurs > 0) {
        std::wstring bLbl = L"关闭全部隐私打码块 (" + std::to_wstring(blurs) + L" 个)";
        AppendMenuW(menu, MF_STRING, IDM_CLOSE_ALL_BLURS, bLbl.c_str());
    }
    const int ghosts = g_state.activeGhostCount.load(std::memory_order_relaxed);
    if (ghosts > 0) {
        std::wstring gLbl = L"还原全部幽灵窗口 (" + std::to_wstring(ghosts) + L" 个)";
        AppendMenuW(menu, MF_STRING, IDM_RESTORE_GHOSTS, gLbl.c_str());
    }
    const auto curTool = static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_relaxed));
    std::wstring penLbl = L"画笔标注模式 (" + FormatBindingPacked(g_state.bindDrawBtn.load(std::memory_order_relaxed)) + L")";
    std::wstring eraLbl = L"橡皮擦模式 (" + FormatBindingPacked(g_state.bindEraserBtn.load(std::memory_order_relaxed)) + L")";
    AppendMenuW(menu, MF_STRING | (curTool == AnnotateTool::Pen ? MF_CHECKED : 0), IDM_TOGGLE_PEN, penLbl.c_str());
    AppendMenuW(menu, MF_STRING | (curTool == AnnotateTool::Eraser ? MF_CHECKED : 0), IDM_TOGGLE_ERASER, eraLbl.c_str());
    AppendMenuW(menu, MF_STRING, IDM_CIRCLE_ASK, L"画圈即问 DeepSeek (Alt+Q)");
    AppendMenuW(menu, MF_STRING | (g_state.ttsSpeaking.load(std::memory_order_relaxed) ? MF_CHECKED : 0),
                IDM_SPEAK_SELECTION,
                g_state.ttsSpeaking.load(std::memory_order_relaxed) ? L"停止朗读 (Alt+R)" : L"全局划词朗读 (Alt+R)");
    AppendMenuW(menu, MF_STRING, IDM_API_SETTINGS,  L"DeepSeek 翻译 API 设置...");
    AppendMenuW(menu, MF_STRING, IDM_RESET_ZOOM,   L"重置缩放 (100%)");
    AppendMenuW(menu, MF_STRING, IDM_CLEAR_LINES,  L"清除所有线条");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    const bool follow = g_state.panFollowMode.load(std::memory_order_relaxed);
    AppendMenuW(menu, MF_STRING | (!follow ? MF_CHECKED : 0), IDM_MODE_FIXED,  L"固定模式");
    AppendMenuW(menu, MF_STRING | (follow  ? MF_CHECKED : 0), IDM_MODE_FOLLOW, L"移动模式");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);

    AppendMenuW(menu, MF_STRING | (IsAutoStartEnabled() ? MF_CHECKED : 0), IDM_AUTOSTART, L"开机自动静默启动");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出 SilkMark");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd);
    TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN | TPM_LEFTALIGN, pt.x, pt.y, 0, hwnd, nullptr);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
}

LRESULT CALLBACK TrayWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    static UINT s_taskbarCreatedMsg = RegisterWindowMessageW(L"TaskbarCreated");

    if (msg == s_taskbarCreatedMsg && g_nid.cbSize > 0) {
        Shell_NotifyIconW(NIM_ADD, &g_nid);
        return 0;
    }

    switch (msg) {
    case WM_HOTKEY:
        if (g_state.recordingShortcut.load(std::memory_order_acquire)) return 0;
        switch (static_cast<int>(wParam)) {
        case HOTKEY_ZOOM_IN:
            if (g_zoom) g_zoom->AdjustZoomStep(true);
            break;
        case HOTKEY_ZOOM_OUT:
            if (g_zoom) g_zoom->AdjustZoomStep(false);
            break;
        case HOTKEY_ZOOM_RESET:
            if (g_zoom) g_zoom->ResetZoom();
            break;
        case HOTKEY_TOGGLE_MODE:
            TriggerToggleMode();
            break;
        case HOTKEY_TOGGLE_PEN:
            TriggerTogglePen();
            break;
        case HOTKEY_TOGGLE_ERASER:
            TriggerToggleEraser();
            break;
        case HOTKEY_ANNOTATE_EXIT:
            if (static_cast<AnnotateTool>(g_state.annotateTool.load(std::memory_order_acquire)) != AnnotateTool::None) {
                SetAnnotateTool(AnnotateTool::None, true);
            }
            break;
        case HOTKEY_CLEAR_LINES:
            TriggerClearLines();
            break;
        case HOTKEY_SCREENSHOT:
            StartCaptureFlow();
            break;
        case HOTKEY_CLICKER_TOGGLE:
            if (g_workbench) g_workbench->ToggleSmartClicker();
            break;
        case HOTKEY_CLICKER_PICK:
            if (g_workbench) g_workbench->PickClickerCoordinate();
            break;
        case HOTKEY_SPOTLIGHT:
            if (g_spotlight) {
                const bool next = !g_spotlight->IsEnabled();
                g_spotlight->SetEnabled(next);
                if (g_toast) g_toast->ShowInfoToast(next ? L"鼠标聚光灯已开启" : L"鼠标聚光灯已关闭",
                                                    L"Ctrl + Shift + L 随时切换", 0xEC4899);
                if (g_workbench) g_workbench->Refresh();
            }
            break;
        case HOTKEY_KEYCAST:
            if (g_keycast) {
                const bool next = !g_keycast->IsEnabled();
                g_keycast->SetEnabled(next);
                if (g_toast) g_toast->ShowInfoToast(next ? L"按键回显已开启" : L"按键回显已关闭",
                                                    L"Ctrl + Shift + K 随时切换", 0x38BDF8);
                if (g_workbench) g_workbench->Refresh();
            }
            break;
        case HOTKEY_CIRCLE_ASK:
            TriggerCircleToAsk();
            break;
        case HOTKEY_BLUR_PATCH:
            if (g_blurMgr) g_blurMgr->SpawnPatchNearCursor();
            break;
        case HOTKEY_GHOST_WINDOW:
            if (g_ghostMgr) g_ghostMgr->ToggleWindowUnderCursor(g_state.ghostOpacityPct.load(std::memory_order_relaxed));
            break;
        case HOTKEY_SPEAK_SELECTION:
            TriggerSpeakSelection();
            break;
        }
        return 0;

    case WM_TIMER:
        if (wParam == kDelayedCaptureTimerId) {
            KillTimer(hwnd, kDelayedCaptureTimerId);
            StartCaptureFlow();
        }
        return 0;

    case WM_APP_OPEN_WORKBENCH:
        if (g_workbench) g_workbench->Show();
        return 0;

    case WM_APP_START_CAPTURE:
        SetTimer(hwnd, kDelayedCaptureTimerId, 70, nullptr);
        return 0;

    case WM_APP_SHOW_TOAST:
        SaveConfig(g_state);
        if (g_toast) g_toast->ShowModeToast(wParam != 0);
        return 0;

    case WM_APP_SYNC_WORKBENCH:
        if (g_workbench) g_workbench->Refresh();
        return 0;

    case WM_APP_RELOAD_HOTKEYS:
        RegisterAppHotkeys(hwnd);
        if (g_workbench) g_workbench->Refresh();
        return 0;

    case WM_APP_SUSPEND_HOTKEYS:
        if (wParam != 0) {
            UnregisterAppHotkeys(hwnd);
        } else {
            RegisterAppHotkeys(hwnd);
            if (g_workbench) g_workbench->Refresh();
        }
        return 0;

    case WM_APP_CAPTURE_ENDED:
        if (g_zoom && g_state.isZoomed.load(std::memory_order_acquire)) {
            g_zoom->OnPanModeChanged(g_state.panFollowMode.load(std::memory_order_acquire));
        }
        return 0;

    case WM_APP_CAPTURE_COPIED:
        if (g_toast) {
            g_toast->ShowCaptureToast(static_cast<int>(wParam), static_cast<int>(lParam));
        }
        return 0;

    case WM_APP_OCR_DONE: {
        std::unique_ptr<OcrToastResult> res(reinterpret_cast<OcrToastResult*>(lParam));
        if (res) {
            if (res->ok && !res->text.empty()) {
                CopyWideTextToClipboard(hwnd, res->text);
                if (g_toast) {
                    wchar_t sub[96]{};
                    swprintf_s(sub, L"共识别 %zu 字 · 耗时 %.0fms · 已复制", res->text.size(), res->elapsedMs);
                    g_toast->ShowInfoToast(L"离线识字已复制", sub, 0x06B6D4);
                }
            } else if (res->ok) {
                if (g_toast) g_toast->ShowInfoToast(L"离线识字", L"选区内未检测到可识别文字", 0xF59E0B);
            } else if (g_toast) {
                g_toast->ShowInfoToast(L"离线识字失败", res->err, 0xEF4444);
            }
        }
        return 0;
    }

    case WM_APP_ANNOTATE_TOOL_CHANGED: {
        const auto tool = static_cast<AnnotateTool>(wParam);
        g_state.annotateTool.store(static_cast<int>(tool), std::memory_order_release);
        if (tool == AnnotateTool::None) {
            UnregisterHotKey(hwnd, HOTKEY_ANNOTATE_EXIT);
            if (g_toast) {
                g_toast->ShowInfoToast(L"已退出标注模式", L"已恢复正常鼠标操作", 0x94A3B8);
            }
        }
        if (g_workbench) g_workbench->Refresh();
        return 0;
    }

    case WM_APP_TTS_STATE:
        g_state.ttsSpeaking.store(wParam != 0, std::memory_order_release);
        if (g_transPopup) g_transPopup->RefreshSpeakState();
        if (g_workbench) g_workbench->Refresh();
        return 0;

    case WM_APP_TRAYICON:
        if (LOWORD(lParam) == WM_RBUTTONUP || LOWORD(lParam) == WM_CONTEXTMENU) {
            ShowTrayContextMenu(hwnd);
        } else if (LOWORD(lParam) == WM_LBUTTONUP || LOWORD(lParam) == WM_LBUTTONDBLCLK) {
            if (g_workbench) {
                g_workbench->BringToFront();
            }
        }
        return 0;

    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case IDM_OPEN_WORKBENCH:
            if (g_workbench) g_workbench->Show();
            break;
        case IDM_SCREENSHOT:
            SetTimer(hwnd, kDelayedCaptureTimerId, 70, nullptr);
            break;
        case IDM_SMART_CLICKER:
            if (g_workbench) g_workbench->OpenSmartClickerPage();
            break;
        case IDM_TOGGLE_SPOTLIGHT:
            if (g_spotlight) {
                const bool next = !g_spotlight->IsEnabled();
                g_spotlight->SetEnabled(next);
                if (g_toast) g_toast->ShowInfoToast(next ? L"鼠标聚光灯已开启" : L"鼠标聚光灯已关闭",
                                                    L"Ctrl + Shift + L 随时切换", 0xEC4899);
                if (g_workbench) g_workbench->Refresh();
            }
            break;
        case IDM_TOGGLE_KEYCAST:
            if (g_keycast) {
                const bool next = !g_keycast->IsEnabled();
                g_keycast->SetEnabled(next);
                if (g_toast) g_toast->ShowInfoToast(next ? L"按键回显已开启" : L"按键回显已关闭",
                                                    L"Ctrl + Shift + K 随时切换", 0x38BDF8);
                if (g_workbench) g_workbench->Refresh();
            }
            break;
        case IDM_CLOSE_ALL_PINS:
            if (g_pinMgr) g_pinMgr->CloseAll();
            break;
        case IDM_TOGGLE_PEN:
            TriggerTogglePen();
            break;
        case IDM_TOGGLE_ERASER:
            TriggerToggleEraser();
            break;
        case IDM_NEW_BLUR_PATCH:
            if (g_blurMgr) g_blurMgr->SpawnPatchNearCursor();
            break;
        case IDM_CLOSE_ALL_BLURS:
            if (g_blurMgr) g_blurMgr->CloseAll();
            break;
        case IDM_RESTORE_GHOSTS:
            if (g_ghostMgr) g_ghostMgr->RestoreAll(true);
            break;
        case IDM_TOGGLE_STEALTH:
            ApplyGlobalStealth(!g_state.stealthMode.load(std::memory_order_relaxed), true);
            break;
        case IDM_CIRCLE_ASK:
            TriggerCircleToAsk();
            break;
        case IDM_SPEAK_SELECTION:
            TriggerSpeakSelection();
            break;
        case IDM_API_SETTINGS: {
            auto cfg = silk::snap::LoadSnapConfig();
            if (silk::snap::OpenApiSettingsDialog(nullptr, cfg) && g_workbench) {
                g_workbench->Refresh();
            }
            break;
        }
        case IDM_RESET_ZOOM:
            if (g_zoom) g_zoom->ResetZoom();
            break;
        case IDM_CLEAR_LINES:
            TriggerClearLines();
            break;
        case IDM_MODE_FIXED:
            g_state.panFollowMode.store(false, std::memory_order_release);
            SaveConfig(g_state);
            if (g_zoom) g_zoom->OnPanModeChanged(false);
            if (g_toast) g_toast->ShowModeToast(false);
            if (g_workbench) g_workbench->Refresh();
            break;
        case IDM_MODE_FOLLOW:
            g_state.panFollowMode.store(true, std::memory_order_release);
            SaveConfig(g_state);
            if (g_zoom) g_zoom->OnPanModeChanged(true);
            if (g_toast) g_toast->ShowModeToast(true);
            if (g_workbench) g_workbench->Refresh();
            break;
        case IDM_AUTOSTART:
            SetAutoStartEnabled(!IsAutoStartEnabled());
            if (g_workbench) g_workbench->Refresh();
            break;
        case IDM_EXIT:
            DestroyWindow(hwnd);
            break;
        }
        return 0;

    case WM_ENDSESSION:
        ClipCursor(nullptr);
        if (g_ghostMgr) g_ghostMgr->RestoreAll(false);
        if (g_zoom) g_zoom->ResetZoom();
        return 0;

    case WM_DESTROY:
        UnregisterAppHotkeys(hwnd);
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    HANDLE hMutex = CreateMutexW(nullptr, TRUE, kMutexName);
    if (!hMutex || GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(kTrayWndClass, nullptr)) {
            PostMessageW(existing, WM_APP_OPEN_WORKBENCH, 0, 0);
        }
        if (hMutex) CloseHandle(hMutex);
        CoUninitialize();
        return 0;
    }

    LoadConfig(g_state);
    const bool startMinimized = (lpCmdLine && wcsstr(lpCmdLine, L"--minimized") != nullptr);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = TrayWndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kTrayWndClass;
    RegisterClassExW(&wc);

    g_trayHwnd = CreateWindowExW(
        0, kTrayWndClass, L"SilkMark", 0,
        0, 0, 0, 0, nullptr, nullptr, hInstance, nullptr
    );
    if (!g_trayHwnd) {
        CloseHandle(hMutex);
        CoUninitialize();
        return 1;
    }

    g_trayIcon = LoadAppTrayIcon(hInstance);
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = g_trayHwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAYICON;
    g_nid.hIcon = g_trayIcon;
    std::wstring trayTip = std::wstring(L"SilkMark ") + kAppVersion + L" - 缩放 · 标注 · 截屏翻译 · 智点AI";
    wcscpy_s(g_nid.szTip, trayTip.c_str());
    Shell_NotifyIconW(NIM_ADD, &g_nid);

    RegisterAppHotkeys(g_trayHwnd);

    ToastOverlay toastOverlay(g_state);
    toastOverlay.Initialize(hInstance);
    g_toast = &toastOverlay;

    silk::snap::CaptureOverlay captureOverlay;
    captureOverlay.Initialize(hInstance);
    g_capture = &captureOverlay;

    silk::snap::TranslationPopup transPopup;
    transPopup.Initialize(hInstance);
    g_transPopup = &transPopup;

    silk::pin::PinManager pinManager;
    silk::pin::PinManager::Callbacks pinCb{};
    pinCb.onToast = [](const std::wstring& title, const std::wstring& sub, uint32_t accent) {
        if (g_toast) g_toast->ShowInfoToast(title, sub, accent);
    };
    pinCb.onOcrRequest = [](const std::vector<uint8_t>& bgra, int w, int h) {
        RunOfflineOcrToClipboardAsync(bgra, w, h);
    };
    pinCb.onCountChanged = []() {
        if (g_pinMgr) {
            g_state.activePinCount.store(g_pinMgr->Count(), std::memory_order_release);
        }
        if (g_workbench) g_workbench->Refresh();
    };
    pinManager.Initialize(hInstance, std::move(pinCb));
    g_pinMgr = &pinManager;

    silk::presenter::SpotlightOverlay spotlightOverlay(g_state);
    spotlightOverlay.Initialize(hInstance);
    g_spotlight = &spotlightOverlay;

    silk::presenter::KeycastOverlay keycastOverlay(g_state);
    keycastOverlay.Initialize(hInstance);
    g_keycast = &keycastOverlay;

    silk::toys::PrivacyBlurManager blurManager;
    silk::toys::PrivacyBlurManager::Callbacks blurCb{};
    blurCb.onToast = [](const std::wstring& title, const std::wstring& sub, uint32_t accent) {
        if (g_toast) g_toast->ShowInfoToast(title, sub, accent);
    };
    blurCb.onCountChanged = []() {
        if (g_blurMgr) {
            g_state.activeBlurCount.store(g_blurMgr->Count(), std::memory_order_release);
        }
        if (g_workbench) g_workbench->Refresh();
    };
    blurManager.Initialize(hInstance, std::move(blurCb));
    g_blurMgr = &blurManager;

    silk::toys::GhostWindowManager ghostManager;
    silk::toys::GhostWindowManager::Callbacks ghostCb{};
    ghostCb.onToast = [](const std::wstring& title, const std::wstring& sub, uint32_t accent) {
        if (g_toast) g_toast->ShowInfoToast(title, sub, accent);
    };
    ghostCb.onCountChanged = []() {
        if (g_ghostMgr) {
            g_state.activeGhostCount.store(g_ghostMgr->Count(), std::memory_order_release);
        }
        if (g_workbench) g_workbench->Refresh();
    };
    ghostManager.Initialize(std::move(ghostCb));
    g_ghostMgr = &ghostManager;

    silk::tts::TtsEngine ttsEngine;
    silk::tts::TtsEngine::Callbacks ttsCb{};
    ttsCb.onStateChanged = [](bool speaking, const std::wstring&) {
        g_state.ttsSpeaking.store(speaking, std::memory_order_release);
        if (g_trayHwnd) {
            PostMessageW(g_trayHwnd, WM_APP_TTS_STATE, speaking ? 1 : 0, 0);
        }
    };
    ttsEngine.Initialize(std::move(ttsCb));
    g_tts = &ttsEngine;

    pinManager.SetGlobalStealth(g_state.stealthMode.load(std::memory_order_relaxed));

    auto syncGlobalOverlayThemes = []() {
        const int popupTh = ResolveWidgetTheme(g_state, g_state.popupThemeIndex.load(std::memory_order_relaxed));
        const int capTh   = ResolveWidgetTheme(g_state, g_state.captureThemeIndex.load(std::memory_order_relaxed));
        const int presTh  = ResolveWidgetTheme(g_state, g_state.presenterThemeIndex.load(std::memory_order_relaxed));
        if (g_transPopup) {
            g_transPopup->SetThemeIndex(popupTh);
        }
        if (g_pinMgr) {
            g_pinMgr->SetBorderAccent(GetTheme(capTh).accentPrimary);
        }
        if (g_blurMgr) {
            g_blurMgr->SetBorderAccent(GetTheme(presTh).accentPrimary);
        }
        if (g_spotlight) {
            g_spotlight->RefreshParams();
        }
    };
    syncGlobalOverlayThemes();

    ZoomEngine zoomEngine(g_state);
    OverlayEngine overlayEngine(g_state);
    g_zoom = &zoomEngine;
    g_overlay = &overlayEngine;

    WorkbenchCallbacks wbCb{};
    wbCb.onModeChanged = [](bool follow) {
        if (g_zoom) g_zoom->OnPanModeChanged(follow);
        if (g_toast) g_toast->ShowModeToast(follow);
    };
    wbCb.onResetZoom = []() {
        if (g_zoom) g_zoom->ResetZoom();
    };
    wbCb.onClearLines = []() {
        TriggerClearLines();
    };
    wbCb.onStartCapture = []() {
        if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_START_CAPTURE, 0, 0);
    };
    wbCb.onShortcutsChanged = []() {
        if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_RELOAD_HOTKEYS, 0, 0);
    };
    wbCb.onRecordingChanged = [](bool rec) {
        if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_SUSPEND_HOTKEYS, rec ? 1 : 0, 0);
    };
    wbCb.onSpotlightToggled = [](bool en) {
        if (g_spotlight) g_spotlight->SetEnabled(en);
    };
    wbCb.onSpotlightParamsChanged = []() {
        if (g_spotlight) g_spotlight->RefreshParams();
    };
    wbCb.onKeycastToggled = [](bool en) {
        if (g_keycast) g_keycast->SetEnabled(en);
    };
    wbCb.onKeycastDemo = []() {
        if (g_keycast) g_keycast->PushDemoKey(L"Ctrl + Shift + K");
    };
    wbCb.onCloseAllPins = []() {
        if (g_pinMgr) g_pinMgr->CloseAll();
    };
    wbCb.onThemeOrSyncChanged = [syncGlobalOverlayThemes]() {
        syncGlobalOverlayThemes();
    };
    wbCb.onPreviewPopup = []() {
        if (!g_transPopup) return;
        auto cfg = silk::snap::LoadSnapConfig();
        silk::snap::TranslationPopup::Callbacks pcb{};
        pcb.onRecapture = []() {
            if (g_trayHwnd) PostMessageW(g_trayHwnd, WM_APP_START_CAPTURE, 0, 0);
        };
        pcb.onStealthToggled = [](bool st) {
            ApplyGlobalStealth(st, true);
        };
        pcb.onSpeakToggle = [](const std::wstring& txt) {
            if (!g_tts) return;
            if (g_tts->IsSpeaking()) {
                g_tts->Stop();
            } else {
                g_tts->Speak(txt, g_state.ttsRate.load(std::memory_order_relaxed),
                             g_state.ttsVoiceIndex.load(std::memory_order_relaxed));
            }
        };
        pcb.isSpeaking = []() {
            return g_tts && g_tts->IsSpeaking();
        };
        const int popupTheme = ResolveWidgetTheme(g_state, g_state.popupThemeIndex.load(std::memory_order_relaxed));
        const bool stealth = g_state.stealthMode.load(std::memory_order_relaxed);
        g_transPopup->ShowPreview(std::move(cfg), std::move(pcb), popupTheme, stealth);
    };
    wbCb.onPreviewToast = []() {
        if (!g_toast) return;
        const int toastTh = ResolveWidgetTheme(g_state, g_state.toastThemeIndex.load(std::memory_order_relaxed));
        const ThemePalette& tp = GetTheme(toastTh);
        std::wstring sub = std::wstring(L"当前皮肤：") + std::wstring(tp.name);
        g_toast->ShowInfoToast(L"Toast 实景预览", sub, tp.accentPrimary);
    };
    wbCb.onSpawnBlurPatch = []() {
        if (g_blurMgr) g_blurMgr->SpawnPatchNearCursor();
    };
    wbCb.onCloseAllBlurs = []() {
        if (g_blurMgr) g_blurMgr->CloseAll();
    };
    wbCb.onGhostOpacityChanged = [](int pct) {
        if (g_ghostMgr) g_ghostMgr->ApplyOpacityPct(pct);
    };
    wbCb.onRestoreAllGhosts = []() {
        if (g_ghostMgr) g_ghostMgr->RestoreAll(true);
    };
    wbCb.onStealthChanged = [](bool st) {
        ApplyGlobalStealth(st, true);
    };
    wbCb.onCircleAsk = []() {
        TriggerCircleToAsk();
    };
    wbCb.onTtsTestToggle = []() {
        if (!g_tts) return;
        if (g_tts->IsSpeaking()) {
            g_tts->Stop();
            return;
        }
        const int vi = g_state.ttsVoiceIndex.load(std::memory_order_relaxed);
        const float rate = g_state.ttsRate.load(std::memory_order_relaxed);
        const wchar_t* sample = (vi == 4 || vi == 5)
            ? L"Hello! SilkMark global read aloud is ready. Select any text and press Alt plus R."
            : L"你好，这是 SilkMark 全局划词朗读试听。在任意软件里选中文字，按 Alt 加 R 即可朗读。";
        g_tts->Speak(sample, rate, vi);
    };
    wbCb.isAutoStart = []() { return IsAutoStartEnabled(); };
    wbCb.setAutoStart = [](bool en) { SetAutoStartEnabled(en); };
    wbCb.onQuitApp = []() {
        if (g_trayHwnd) DestroyWindow(g_trayHwnd);
    };

    WorkbenchWindow workbench(g_state, std::move(wbCb));
    workbench.Initialize(hInstance);
    g_workbench = &workbench;

    zoomEngine.Start();
    overlayEngine.Start(hInstance, g_trayHwnd);

    g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, LowLevelMouseProc, hInstance, 0);

    if (!startMinimized) {
        workbench.Show();
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g_appShuttingDown.store(true, std::memory_order_release);
    g_state.running.store(false, std::memory_order_release);
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    if (g_ocrThread.joinable()) {
        g_ocrThread.join();
    }

    workbench.Shutdown();
    g_workbench = nullptr;

    ghostManager.Shutdown();
    g_ghostMgr = nullptr;

    ttsEngine.Shutdown();
    g_tts = nullptr;

    blurManager.Shutdown();
    g_blurMgr = nullptr;

    keycastOverlay.Shutdown();
    g_keycast = nullptr;

    spotlightOverlay.Shutdown();
    g_spotlight = nullptr;

    pinManager.Shutdown();
    g_pinMgr = nullptr;

    transPopup.Shutdown();
    g_transPopup = nullptr;

    captureOverlay.Shutdown();
    g_capture = nullptr;

    toastOverlay.Shutdown();
    g_toast = nullptr;

    overlayEngine.Stop();
    zoomEngine.Stop();
    g_zoom = nullptr;
    g_overlay = nullptr;

    if (g_trayIcon) {
        DestroyIcon(g_trayIcon);
        g_trayIcon = nullptr;
    }
    CloseHandle(hMutex);
    CoUninitialize();
    return 0;
}
