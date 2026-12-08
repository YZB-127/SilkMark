#pragma once

#include <windows.h>
#include <shlobj.h>
#include <atomic>
#include <cstdint>
#include <string>

#pragma comment(lib, "shell32.lib")

namespace silk {

inline constexpr wchar_t kAppVersion[] = L"v5.4";

struct StrokeColorPreset {
    const wchar_t* name;
    uint32_t rgb; // 0xRRGGBB
};

inline constexpr StrokeColorPreset kColorPresets[] = {
    {L"经典红", 0xFF2424},
    {L"荧光橙", 0xFF7A18},
    {L"极光蓝", 0x38BDF8},
    {L"亮琥珀", 0xFACC15},
    {L"翡翠绿", 0x22C55E},
};
inline constexpr int kColorPresetCount = static_cast<int>(sizeof(kColorPresets) / sizeof(kColorPresets[0]));

// Unified shortcut descriptor supporting BOTH keyboard keys and mouse side/middle buttons.
struct HotkeyBinding {
    uint32_t mods = 0; // MOD_ALT(1) | MOD_CONTROL(2) | MOD_SHIFT(4)
    uint32_t vk   = 0; // Keyboard VK or VK_XBUTTON1 / VK_XBUTTON2 / VK_MBUTTON
};

inline constexpr uint64_t PackBinding(uint32_t mods, uint32_t vk) {
    return (static_cast<uint64_t>(mods) << 32) | static_cast<uint64_t>(vk);
}

inline constexpr HotkeyBinding UnpackBinding(uint64_t packed) {
    return HotkeyBinding{
        static_cast<uint32_t>(packed >> 32),
        static_cast<uint32_t>(packed & 0xFFFFFFFFull)
    };
}

inline constexpr bool IsMouseVk(uint32_t vk) {
    return vk == VK_XBUTTON1 || vk == VK_XBUTTON2 || vk == VK_MBUTTON;
}

inline constexpr uint32_t MouseVkToBit(uint32_t vk) {
    switch (vk) {
    case VK_XBUTTON1: return 1u << 0;
    case VK_XBUTTON2: return 1u << 1;
    case VK_MBUTTON:  return 1u << 2;
    default:          return 0u;
    }
}

inline constexpr bool IsModifierVk(uint32_t vk) {
    return vk == VK_CONTROL || vk == VK_LCONTROL || vk == VK_RCONTROL ||
           vk == VK_MENU    || vk == VK_LMENU    || vk == VK_RMENU    ||
           vk == VK_SHIFT   || vk == VK_LSHIFT   || vk == VK_RSHIFT   ||
           vk == VK_LWIN    || vk == VK_RWIN;
}

// Shortcut slot indices for conflict bitmask & UI rows.
enum ShortcutSlot : int {
    SLOT_ZOOM_MODS    = 0, // Hold modifiers + Mouse Wheel
    SLOT_ZOOM_RESET   = 1, // Reset zoom to 100%
    SLOT_TOGGLE_MODE  = 2, // Fixed <-> Follow mode toggle
    SLOT_DRAW_BTN     = 3, // Toggle Pen/Brush cursor mode (LMB drag to draw)
    SLOT_ERASER_BTN   = 4, // Toggle PPT-style stroke Eraser cursor mode (LMB drag to erase)
    SLOT_CLEAR_LINES  = 5, // Clear all strokes
    SLOT_SCREENSHOT   = 6, // Region screenshot (clipboard only)
    SLOT_COUNT        = 7
};

// Active screen annotation cursor tool mode.
enum class AnnotateTool : int {
    None   = 0, // Click-through normal desktop cursor
    Pen    = 1, // Pen cursor: hold LMB to draw smooth strokes
    Eraser = 2  // PPT-style stroke eraser cursor: hold/click LMB to erase touched strokes
};

// Factory default bindings.
inline constexpr uint32_t kDefaultZoomMods    = MOD_CONTROL | MOD_ALT;
inline constexpr uint64_t kDefaultZoomReset   = PackBinding(MOD_CONTROL | MOD_ALT, '0');
inline constexpr uint64_t kDefaultToggleMode  = PackBinding(MOD_CONTROL, VK_SPACE);
inline constexpr uint64_t kDefaultDrawBtn     = PackBinding(0, VK_XBUTTON2);
inline constexpr uint64_t kDefaultEraserBtn   = PackBinding(0, VK_XBUTTON1);
inline constexpr uint64_t kDefaultClearLines  = PackBinding(MOD_SHIFT, VK_XBUTTON2);
inline constexpr uint64_t kDefaultScreenshot  = PackBinding(MOD_ALT, 'A');

// Configuration & shared atomics accessed across Hook / Zoom / Overlay / Toast / Workbench / Screenshot.
struct SharedState {
    // Stroke base width in DIPs (2.0f ~ 8.0f).
    std::atomic<float> strokeWidth{4.0f};

    // Selected color preset index [0 .. kColorPresetCount-1] (0 = vivid red default).
    std::atomic<int> strokeColorIndex{0};

    // Zoom pan mode: false = 固定模式 (default), true = 移动模式 (edge follow).
    std::atomic<bool> panFollowMode{false};

    // Fixed-mode cursor confinement enabled (default true).
    std::atomic<bool> fixedCursorClip{true};

    // Zoom speed per wheel notch (1.08f .. 1.32f, default 1.18f) and max magnification.
    std::atomic<float> wheelZoomFactor{1.18f};
    std::atomic<float> maxZoom{8.0f};

    // Show sleek bottom-right HUD toast on mode switch & screenshot copy.
    std::atomic<bool> toastEnabled{true};

    // UI theme index (0 = 液态玻璃 · 深空 default) & per-widget independent theme overrides (-1 = follow global, 0..5 = pinned skin).
    std::atomic<int> themeIndex{0};
    std::atomic<bool> toastSyncTheme{true};
    std::atomic<bool> popupSyncTheme{true};
    std::atomic<bool> overlaySyncTheme{true};
    std::atomic<int> toastThemeIndex{-1};     // -1 = follow global themeIndex, 0..5 = dedicated theme
    std::atomic<int> popupThemeIndex{-1};     // -1 = follow global themeIndex, 0..5 = dedicated theme
    std::atomic<int> captureThemeIndex{-1};   // -1 = follow global themeIndex, 0..5 = dedicated theme (CaptureOverlay + PinManager)
    std::atomic<int> presenterThemeIndex{-1}; // -1 = follow global themeIndex, 0..5 = dedicated theme (Spotlight + KeyCast)
    // Fullscreen workbench mode (default true for spacious extensible studio; toggleable via titlebar or F11).
    std::atomic<bool> workbenchFullscreen{true};

    // Presenter Suite (Mouse Spotlight + Live KeyCast + Floating Pins).
    std::atomic<bool>  spotlightEnabled{false};
    std::atomic<float> spotlightRadius{150.0f};   // 80 .. 320 DIP
    std::atomic<float> spotlightDimAlpha{0.62f};  // 0.35 .. 0.85
    std::atomic<bool>  keycastEnabled{false};
    std::atomic<bool>  keycastCombosOnly{false};  // Privacy mode: hide plain typing
    std::atomic<int>   keycastPosition{0};        // 0 = bottom-center, 1 = bottom-left, 2 = bottom-right
    std::atomic<int>   activePinCount{0};

    // v5.4 Feature Pack: Laser + Smart Shape + Stealth + Privacy Blur + Ghost Window.
    std::atomic<bool>  laserMode{false};          // Pen strokes glow & auto-fade in 1.2s
    std::atomic<bool>  smartShapeSnap{true};      // Auto-snap straight lines, circles & rectangles
    std::atomic<bool>  stealthMode{false};        // WDA_EXCLUDEFROMCAPTURE on Pins & AI Popups
    std::atomic<int>   activeBlurCount{0};        // Active privacy blur patches
    std::atomic<int>   activeGhostCount{0};       // Active ghost click-through windows
    std::atomic<int>   ghostOpacityPct{55};       // 25 .. 85% opacity for ghosted windows
    std::atomic<int>   ttsVoiceIndex{0};          // 0..5 voice preset (0 = auto Yaoyao/Zira)
    std::atomic<float> ttsRate{1.0f};             // 0.8 .. 1.8x speaking rate
    std::atomic<bool>  ttsSpeaking{false};        // Runtime flag: TTS currently active

    // Customizable lock-free shortcut bindings.
    std::atomic<uint32_t> zoomMods{kDefaultZoomMods};
    std::atomic<uint64_t> bindZoomReset{kDefaultZoomReset};
    std::atomic<uint64_t> bindToggleMode{kDefaultToggleMode};
    std::atomic<uint64_t> bindDrawBtn{kDefaultDrawBtn};
    std::atomic<uint64_t> bindEraserBtn{kDefaultEraserBtn};
    std::atomic<uint64_t> bindClearLines{kDefaultClearLines};
    std::atomic<uint64_t> bindScreenshot{kDefaultScreenshot};

    // Bitmask of ShortcutSlot indices that failed RegisterHotKey (occupied by OS/another app).
    std::atomic<uint32_t> hotkeyConflictMask{0};

    // True while user is recording a shortcut in Workbench (suspends hook & hotkeys cleanly).
    std::atomic<bool> recordingShortcut{false};

    // Drawing & annotation tool state managed by main thread & overlay engine.
    std::atomic<int>  annotateTool{static_cast<int>(AnnotateTool::None)};
    std::atomic<bool> isDrawing{false};
    std::atomic<bool> hasStrokes{false};
    std::atomic<uint32_t> swallowedMouseUpMask{0};

    // Screenshot selection active flag (temporarily pauses drawing/zoom hooks).
    std::atomic<bool> screenshotActive{false};

    // Zoom state shared between hook thread, zoom engine, and toast positioning.
    std::atomic<bool> isZoomed{false};
    std::atomic<float> currentMag{1.0f};
    std::atomic<int32_t> currentOffX{0};
    std::atomic<int32_t> currentOffY{0};

    // Active visible viewport clip bounds in Fixed mode.
    std::atomic<bool> clipActive{false};
    std::atomic<int32_t> clipLeft{0};
    std::atomic<int32_t> clipTop{0};
    std::atomic<int32_t> clipRight{0};
    std::atomic<int32_t> clipBottom{0};

    // App shutdown flag.
    std::atomic<bool> running{true};
};

// Custom messages for main/tray host window.
constexpr UINT WM_APP_TRAYICON       = WM_APP + 1;
constexpr UINT WM_APP_SHOW_TOAST     = WM_APP + 2;
constexpr UINT WM_APP_OPEN_WORKBENCH = WM_APP + 3;
constexpr UINT WM_APP_START_CAPTURE  = WM_APP + 4;
constexpr UINT WM_APP_SYNC_WORKBENCH = WM_APP + 5;
constexpr UINT WM_APP_CAPTURE_COPIED = WM_APP + 6; // wParam = width, lParam = height
constexpr UINT WM_APP_RELOAD_HOTKEYS = WM_APP + 7; // Re-register global hotkeys after edits
constexpr UINT WM_APP_SUSPEND_HOTKEYS = WM_APP + 8; // wParam: 1 = suspend, 0 = resume
constexpr UINT WM_APP_CAPTURE_ENDED  = WM_APP + 9; // Restores Fixed-mode ClipCursor after capture ends/cancels
constexpr UINT WM_APP_OCR_DONE       = WM_APP + 10; // lParam = heap OcrToastResult* (copied to clipboard on UI thread)
constexpr UINT WM_APP_ANNOTATE_TOOL_CHANGED = WM_APP + 11; // wParam = AnnotateTool int (posted when overlay exits tool mode via RMB)
constexpr UINT WM_APP_TTS_STATE             = WM_APP + 12; // wParam = 1 speaking / 0 stopped

// Tray menu command IDs.
constexpr UINT IDM_OPEN_WORKBENCH   = 1000;
constexpr UINT IDM_RESET_ZOOM       = 1001;
constexpr UINT IDM_CLEAR_LINES      = 1002;
constexpr UINT IDM_SCREENSHOT       = 1003;
constexpr UINT IDM_API_SETTINGS     = 1004;
constexpr UINT IDM_SMART_CLICKER    = 1007;
constexpr UINT IDM_TOGGLE_SPOTLIGHT = 1008;
constexpr UINT IDM_TOGGLE_KEYCAST   = 1009;
constexpr UINT IDM_CLOSE_ALL_PINS   = 1010;
constexpr UINT IDM_TOGGLE_PEN       = 1011;
constexpr UINT IDM_TOGGLE_ERASER    = 1012;
constexpr UINT IDM_NEW_BLUR_PATCH   = 1014;
constexpr UINT IDM_CLOSE_ALL_BLURS  = 1015;
constexpr UINT IDM_RESTORE_GHOSTS   = 1016;
constexpr UINT IDM_TOGGLE_STEALTH   = 1017;
constexpr UINT IDM_CIRCLE_ASK       = 1018;
constexpr UINT IDM_SPEAK_SELECTION  = 1019;
constexpr UINT IDM_MODE_FIXED       = 1005;
constexpr UINT IDM_MODE_FOLLOW      = 1006;
constexpr UINT IDM_AUTOSTART        = 1030;
constexpr UINT IDM_EXIT             = 1099;

// Global hotkey IDs registered via RegisterHotKey.
constexpr int HOTKEY_ZOOM_IN        = 1;
constexpr int HOTKEY_ZOOM_OUT       = 2;
constexpr int HOTKEY_ZOOM_RESET     = 3;
constexpr int HOTKEY_TOGGLE_MODE    = 4;
constexpr int HOTKEY_TOGGLE_PEN     = 5;
constexpr int HOTKEY_TOGGLE_ERASER  = 12;
constexpr int HOTKEY_CLEAR_LINES    = 6;
constexpr int HOTKEY_SCREENSHOT     = 7;
constexpr int HOTKEY_CLICKER_TOGGLE = 8;  // F6: Start/Stop SmartClicker AI
constexpr int HOTKEY_CLICKER_PICK   = 9;  // F7: Pick current cursor (X, Y) coordinate
constexpr int HOTKEY_SPOTLIGHT      = 10; // Ctrl+Shift+L: Toggle Mouse Spotlight
constexpr int HOTKEY_KEYCAST        = 11; // Ctrl+Shift+K: Toggle KeyCast HUD
constexpr int HOTKEY_ANNOTATE_EXIT  = 13; // Dynamic ESC registered ONLY while Pen/Eraser tool is active
constexpr int HOTKEY_CIRCLE_ASK     = 14; // Alt+Q: Circle to Ask (capture last stroke bounds -> DeepSeek)
constexpr int HOTKEY_BLUR_PATCH     = 16; // Ctrl+Shift+B: Spawn Privacy Blur Patch
constexpr int HOTKEY_GHOST_WINDOW   = 17; // Ctrl+Shift+T: Ghost / Restore window under cursor
constexpr int HOTKEY_SPEAK_SELECTION = 18; // Alt+R: Global selection read-aloud / stop

inline bool IsCtrlPressed() {
    return ((GetAsyncKeyState(VK_CONTROL) | GetAsyncKeyState(VK_LCONTROL) | GetAsyncKeyState(VK_RCONTROL)) & 0x8000) != 0;
}

inline bool IsShiftPressed() {
    return ((GetAsyncKeyState(VK_SHIFT) | GetAsyncKeyState(VK_LSHIFT) | GetAsyncKeyState(VK_RSHIFT)) & 0x8000) != 0;
}

inline bool IsAltPressed() {
    return ((GetAsyncKeyState(VK_MENU) | GetAsyncKeyState(VK_LMENU) | GetAsyncKeyState(VK_RMENU)) & 0x8000) != 0;
}

inline uint32_t GetCurrentModMask() {
    uint32_t m = 0;
    if (IsCtrlPressed())  m |= MOD_CONTROL;
    if (IsAltPressed())   m |= MOD_ALT;
    if (IsShiftPressed()) m |= MOD_SHIFT;
    return m;
}

inline std::wstring FormatMods(uint32_t mods) {
    std::wstring s;
    auto add = [&](const wchar_t* part) {
        if (!s.empty()) s += L" + ";
        s += part;
    };
    if (mods & MOD_CONTROL) add(L"Ctrl");
    if (mods & MOD_ALT)     add(L"Alt");
    if (mods & MOD_SHIFT)   add(L"Shift");
    return s;
}

inline std::wstring FormatVkName(uint32_t vk) {
    switch (vk) {
    case VK_XBUTTON2: return L"前侧键";
    case VK_XBUTTON1: return L"后侧键";
    case VK_MBUTTON:  return L"鼠标中键";
    case VK_SPACE:    return L"Space";
    case VK_RETURN:   return L"Enter";
    case VK_TAB:      return L"Tab";
    case VK_BACK:     return L"Backspace";
    case VK_DELETE:   return L"Del";
    case VK_INSERT:   return L"Ins";
    case VK_HOME:     return L"Home";
    case VK_END:      return L"End";
    case VK_PRIOR:    return L"PgUp";
    case VK_NEXT:     return L"PgDn";
    case VK_UP:       return L"↑";
    case VK_DOWN:     return L"↓";
    case VK_LEFT:     return L"←";
    case VK_RIGHT:    return L"→";
    case VK_SNAPSHOT: return L"PrtSc";
    case VK_OEM_3:    return L"`";
    case VK_OEM_MINUS: return L"-";
    case VK_OEM_PLUS:  return L"=";
    case VK_OEM_4:    return L"[";
    case VK_OEM_6:    return L"]";
    case VK_OEM_5:    return L"\\";
    case VK_OEM_1:    return L";";
    case VK_OEM_7:    return L"'";
    case VK_OEM_COMMA:  return L",";
    case VK_OEM_PERIOD: return L".";
    case VK_OEM_2:    return L"/";
    default: break;
    }
    if (vk >= 'A' && vk <= 'Z') {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= '0' && vk <= '9') {
        return std::wstring(1, static_cast<wchar_t>(vk));
    }
    if (vk >= VK_F1 && vk <= VK_F12) {
        return L"F" + std::to_wstring(vk - VK_F1 + 1);
    }
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) {
        return L"Num" + std::to_wstring(vk - VK_NUMPAD0);
    }
    UINT scan = MapVirtualKeyW(vk, MAPVK_VK_TO_VSC);
    wchar_t buf[32]{};
    if (scan && GetKeyNameTextW(static_cast<LONG>(scan << 16), buf, 32) > 0) {
        return std::wstring(buf);
    }
    return L"Key(" + std::to_wstring(vk) + L")";
}

inline std::wstring FormatBinding(const HotkeyBinding& b) {
    if (b.vk == 0) return L"未设置";
    std::wstring m = FormatMods(b.mods);
    std::wstring k = FormatVkName(b.vk);
    return m.empty() ? k : (m + L" + " + k);
}

inline std::wstring FormatBindingPacked(uint64_t packed) {
    return FormatBinding(UnpackBinding(packed));
}

inline std::wstring FormatZoomMods(uint32_t mods) {
    std::wstring m = FormatMods(mods);
    return m.empty() ? L"滚轮" : (m + L" + 滚轮");
}

inline int ResolveWidgetTheme(const SharedState& s, int overrideIdx) {
    if (overrideIdx >= 0 && overrideIdx < 6) return overrideIdx;
    int g = s.themeIndex.load(std::memory_order_relaxed);
    return (g >= 0 && g < 6) ? g : 0;
}

inline void ResetDefaultShortcuts(SharedState& s) {
    s.zoomMods.store(kDefaultZoomMods, std::memory_order_relaxed);
    s.bindZoomReset.store(kDefaultZoomReset, std::memory_order_relaxed);
    s.bindToggleMode.store(kDefaultToggleMode, std::memory_order_relaxed);
    s.bindDrawBtn.store(kDefaultDrawBtn, std::memory_order_relaxed);
    s.bindEraserBtn.store(kDefaultEraserBtn, std::memory_order_relaxed);
    s.bindClearLines.store(kDefaultClearLines, std::memory_order_relaxed);
    s.bindScreenshot.store(kDefaultScreenshot, std::memory_order_relaxed);
}

inline const std::wstring& GetConfigIniPath() {
    static const std::wstring s_path = []() -> std::wstring {
        wchar_t appData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
            std::wstring dir = std::wstring(appData) + L"\\SilkMark";
            CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\config.ini";
        }
        return L"SilkMark.ini";
    }();
    return s_path;
}

inline void LoadConfig(SharedState& s) {
    const std::wstring ini = GetConfigIniPath();
    const wchar_t* sec = L"Settings";
    s.panFollowMode.store(GetPrivateProfileIntW(sec, L"PanFollowMode", 0, ini.c_str()) != 0, std::memory_order_relaxed);
    s.fixedCursorClip.store(GetPrivateProfileIntW(sec, L"FixedCursorClip", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.toastEnabled.store(GetPrivateProfileIntW(sec, L"ToastEnabled", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.toastSyncTheme.store(GetPrivateProfileIntW(sec, L"ToastSyncTheme", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.popupSyncTheme.store(GetPrivateProfileIntW(sec, L"PopupSyncTheme", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.overlaySyncTheme.store(GetPrivateProfileIntW(sec, L"OverlaySyncTheme", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.workbenchFullscreen.store(GetPrivateProfileIntW(sec, L"WorkbenchFullscreen", 1, ini.c_str()) != 0, std::memory_order_relaxed);

    int themeIdx = GetPrivateProfileIntW(sec, L"ThemeIndex", 0, ini.c_str());
    if (themeIdx < 0 || themeIdx >= 6) themeIdx = 0;
    s.themeIndex.store(themeIdx, std::memory_order_relaxed);

    auto readOptTheme = [&](const wchar_t* key) -> int {
        int v = GetPrivateProfileIntW(sec, key, -1, ini.c_str());
        return (v >= 0 && v < 6) ? v : -1;
    };
    s.toastThemeIndex.store(readOptTheme(L"ToastThemeIndex"), std::memory_order_relaxed);
    s.popupThemeIndex.store(readOptTheme(L"PopupThemeIndex"), std::memory_order_relaxed);
    s.captureThemeIndex.store(readOptTheme(L"CaptureThemeIndex"), std::memory_order_relaxed);
    s.presenterThemeIndex.store(readOptTheme(L"PresenterThemeIndex"), std::memory_order_relaxed);

    int colorIdx = GetPrivateProfileIntW(sec, L"StrokeColorIndex", 0, ini.c_str());
    if (colorIdx < 0 || colorIdx >= kColorPresetCount) colorIdx = 0;
    s.strokeColorIndex.store(colorIdx, std::memory_order_relaxed);

    int width10 = GetPrivateProfileIntW(sec, L"StrokeWidth10", 40, ini.c_str());
    if (width10 < 20) width10 = 20;
    if (width10 > 80) width10 = 80;
    s.strokeWidth.store(static_cast<float>(width10) * 0.1f, std::memory_order_relaxed);

    int speed100 = GetPrivateProfileIntW(sec, L"ZoomSpeed100", 118, ini.c_str());
    if (speed100 < 108) speed100 = 108;
    if (speed100 > 132) speed100 = 132;
    s.wheelZoomFactor.store(static_cast<float>(speed100) * 0.01f, std::memory_order_relaxed);

    int maxZ = GetPrivateProfileIntW(sec, L"MaxZoom", 8, ini.c_str());
    if (maxZ < 4) maxZ = 4;
    if (maxZ > 10) maxZ = 10;
    s.maxZoom.store(static_cast<float>(maxZ), std::memory_order_relaxed);

    int spRad = GetPrivateProfileIntW(sec, L"SpotlightRadius", 150, ini.c_str());
    if (spRad < 80) spRad = 80;
    if (spRad > 320) spRad = 320;
    s.spotlightRadius.store(static_cast<float>(spRad), std::memory_order_relaxed);

    int spDim = GetPrivateProfileIntW(sec, L"SpotlightDim100", 62, ini.c_str());
    if (spDim < 35) spDim = 35;
    if (spDim > 85) spDim = 85;
    s.spotlightDimAlpha.store(static_cast<float>(spDim) * 0.01f, std::memory_order_relaxed);

    s.keycastCombosOnly.store(GetPrivateProfileIntW(sec, L"KeycastCombosOnly", 0, ini.c_str()) != 0, std::memory_order_relaxed);
    int kcPos = GetPrivateProfileIntW(sec, L"KeycastPosition", 0, ini.c_str());
    if (kcPos < 0 || kcPos > 2) kcPos = 0;
    s.keycastPosition.store(kcPos, std::memory_order_relaxed);

    s.laserMode.store(GetPrivateProfileIntW(sec, L"LaserMode", 0, ini.c_str()) != 0, std::memory_order_relaxed);
    s.smartShapeSnap.store(GetPrivateProfileIntW(sec, L"SmartShapeSnap", 1, ini.c_str()) != 0, std::memory_order_relaxed);
    s.stealthMode.store(GetPrivateProfileIntW(sec, L"StealthMode", 0, ini.c_str()) != 0, std::memory_order_relaxed);

    int ghostOp = GetPrivateProfileIntW(sec, L"GhostOpacityPct", 55, ini.c_str());
    if (ghostOp < 25) ghostOp = 25;
    if (ghostOp > 85) ghostOp = 85;
    s.ghostOpacityPct.store(ghostOp, std::memory_order_relaxed);

    int ttsVoice = GetPrivateProfileIntW(sec, L"TtsVoiceIndex", 0, ini.c_str());
    if (ttsVoice < 0 || ttsVoice > 5) ttsVoice = 0;
    s.ttsVoiceIndex.store(ttsVoice, std::memory_order_relaxed);

    int ttsRate100 = GetPrivateProfileIntW(sec, L"TtsRate100", 100, ini.c_str());
    if (ttsRate100 < 80) ttsRate100 = 80;
    if (ttsRate100 > 180) ttsRate100 = 180;
    s.ttsRate.store(static_cast<float>(ttsRate100) * 0.01f, std::memory_order_relaxed);

    // Load custom shortcuts from [Shortcuts] section.
    const wchar_t* hkSec = L"Shortcuts";
    auto readBind = [&](const wchar_t* modKey, const wchar_t* vkKey, uint64_t defPacked) -> uint64_t {
        HotkeyBinding def = UnpackBinding(defPacked);
        uint32_t mods = static_cast<uint32_t>(GetPrivateProfileIntW(hkSec, modKey, static_cast<INT>(def.mods), ini.c_str()));
        uint32_t vk   = static_cast<uint32_t>(GetPrivateProfileIntW(hkSec, vkKey,  static_cast<INT>(def.vk),   ini.c_str()));
        mods &= (MOD_CONTROL | MOD_ALT | MOD_SHIFT);
        return (vk == 0) ? defPacked : PackBinding(mods, vk);
    };

    uint32_t zm = static_cast<uint32_t>(GetPrivateProfileIntW(hkSec, L"ZoomMods", static_cast<INT>(kDefaultZoomMods), ini.c_str()));
    zm &= (MOD_CONTROL | MOD_ALT | MOD_SHIFT);
    if (zm == 0) zm = kDefaultZoomMods;
    s.zoomMods.store(zm, std::memory_order_relaxed);

    s.bindZoomReset.store(readBind(L"ZoomResetMods",   L"ZoomResetVk",   kDefaultZoomReset),  std::memory_order_relaxed);
    s.bindToggleMode.store(readBind(L"ToggleModeMods", L"ToggleModeVk",  kDefaultToggleMode), std::memory_order_relaxed);
    s.bindDrawBtn.store(readBind(L"DrawBtnMods",       L"DrawBtnVk",     kDefaultDrawBtn),    std::memory_order_relaxed);
    // Read new EraserBtn* keys, falling back seamlessly to legacy UndoStroke* keys if migrating from v5.2.
    {
        uint64_t legacyUndo = readBind(L"UndoStrokeMods", L"UndoStrokeVk", kDefaultEraserBtn);
        s.bindEraserBtn.store(readBind(L"EraserBtnMods", L"EraserBtnVk", legacyUndo), std::memory_order_relaxed);
    }
    s.bindClearLines.store(readBind(L"ClearLinesMods", L"ClearLinesVk",  kDefaultClearLines), std::memory_order_relaxed);
    s.bindScreenshot.store(readBind(L"ScreenshotMods", L"ScreenshotVk",  kDefaultScreenshot), std::memory_order_relaxed);
}

inline void SaveConfig(const SharedState& s) {
    // Write entire INI in a single atomic OS file write instead of 22 WritePrivateProfileStringW calls!
    std::string buf;
    buf.reserve(640);
    auto appendInt = [&](const char* key, int val) {
        buf += key;
        buf += '=';
        buf += std::to_string(val);
        buf += "\r\n";
    };
    auto appendBind = [&](const char* modKey, const char* vkKey, uint64_t packed) {
        HotkeyBinding b = UnpackBinding(packed);
        appendInt(modKey, static_cast<int>(b.mods));
        appendInt(vkKey,  static_cast<int>(b.vk));
    };

    buf += "[Settings]\r\n";
    appendInt("PanFollowMode",    s.panFollowMode.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("FixedCursorClip",  s.fixedCursorClip.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("ToastEnabled",     s.toastEnabled.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("ToastSyncTheme",   s.toastSyncTheme.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("PopupSyncTheme",   s.popupSyncTheme.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("OverlaySyncTheme", s.overlaySyncTheme.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("WorkbenchFullscreen", s.workbenchFullscreen.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("ThemeIndex",          s.themeIndex.load(std::memory_order_relaxed));
    appendInt("ToastThemeIndex",     s.toastThemeIndex.load(std::memory_order_relaxed));
    appendInt("PopupThemeIndex",     s.popupThemeIndex.load(std::memory_order_relaxed));
    appendInt("CaptureThemeIndex",   s.captureThemeIndex.load(std::memory_order_relaxed));
    appendInt("PresenterThemeIndex", s.presenterThemeIndex.load(std::memory_order_relaxed));
    appendInt("StrokeColorIndex", s.strokeColorIndex.load(std::memory_order_relaxed));
    appendInt("StrokeWidth10",    static_cast<int>(s.strokeWidth.load(std::memory_order_relaxed) * 10.0f + 0.5f));
    appendInt("ZoomSpeed100",     static_cast<int>(s.wheelZoomFactor.load(std::memory_order_relaxed) * 100.0f + 0.5f));
    appendInt("MaxZoom",          static_cast<int>(s.maxZoom.load(std::memory_order_relaxed) + 0.5f));
    appendInt("SpotlightRadius",  static_cast<int>(s.spotlightRadius.load(std::memory_order_relaxed) + 0.5f));
    appendInt("SpotlightDim100",  static_cast<int>(s.spotlightDimAlpha.load(std::memory_order_relaxed) * 100.0f + 0.5f));
    appendInt("KeycastCombosOnly",s.keycastCombosOnly.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("KeycastPosition",  s.keycastPosition.load(std::memory_order_relaxed));
    appendInt("LaserMode",        s.laserMode.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("SmartShapeSnap",   s.smartShapeSnap.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("StealthMode",      s.stealthMode.load(std::memory_order_relaxed) ? 1 : 0);
    appendInt("GhostOpacityPct",  s.ghostOpacityPct.load(std::memory_order_relaxed));
    appendInt("TtsVoiceIndex",    s.ttsVoiceIndex.load(std::memory_order_relaxed));
    appendInt("TtsRate100",       static_cast<int>(s.ttsRate.load(std::memory_order_relaxed) * 100.0f + 0.5f));

    buf += "\r\n[Shortcuts]\r\n";
    appendInt("ZoomMods", static_cast<int>(s.zoomMods.load(std::memory_order_relaxed)));
    appendBind("ZoomResetMods",  "ZoomResetVk",  s.bindZoomReset.load(std::memory_order_relaxed));
    appendBind("ToggleModeMods", "ToggleModeVk", s.bindToggleMode.load(std::memory_order_relaxed));
    appendBind("DrawBtnMods",    "DrawBtnVk",    s.bindDrawBtn.load(std::memory_order_relaxed));
    appendBind("EraserBtnMods",  "EraserBtnVk",  s.bindEraserBtn.load(std::memory_order_relaxed));
    appendBind("ClearLinesMods", "ClearLinesVk", s.bindClearLines.load(std::memory_order_relaxed));
    appendBind("ScreenshotMods", "ScreenshotVk", s.bindScreenshot.load(std::memory_order_relaxed));

    const std::wstring& ini = GetConfigIniPath();
    HANDLE hFile = CreateFileW(ini.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr);
        CloseHandle(hFile);
    }
}

} // namespace silk
