#pragma once

#include "app_state.h"
#include <windows.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace silk::toys {

// 1. Real-Time Frosted Glass & Mosaic Privacy Blur Patches (Ctrl+Shift+B):
//    - Native Windows 11 DWM Acrylic real-time heavy blur (0.00 ms CPU, 100% captured by OBS/Tencent Meeting!).
//    - Draggable, 8-way edge/corner resizable, switchable between Live Frosted Blur & Anti-Deblur Mosaic.
class PrivacyBlurManager {
public:
    struct Callbacks {
        std::function<void(const std::wstring& title, const std::wstring& sub, uint32_t accentRgb)> onToast;
        std::function<void()> onCountChanged;
    };

    PrivacyBlurManager();
    ~PrivacyBlurManager();

    bool Initialize(HINSTANCE hInstance, Callbacks callbacks);
    void Shutdown();

    bool SpawnPatchNearCursor();
    void SetBorderAccent(uint32_t rgb);
    void CloseAll();
    int  Count() const;

private:
    struct BlurPatch;
    static LRESULT CALLBACK PatchWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void ClosePatch(BlurPatch* patch);
    void ApplyPatchStyle(BlurPatch* patch);
    void PaintPatch(BlurPatch* patch, HDC hdc);
    void ShowPatchMenu(BlurPatch* patch);
    void NotifyCountChanged();

    HINSTANCE hInstance_ = nullptr;
    Callbacks cb_{};
    uint32_t accentRgb_ = 0x38BDF8;
    std::vector<std::unique_ptr<BlurPatch>> patches_;
};

// 3. Any-Window Ghost Click-Through Manager (Ctrl+Shift+T):
//    - Turns any third-party top-level window under the cursor into topmost, translucent, click-through HUD.
//    - Pressing Ctrl+Shift+T again over the ghosted window restores its exact original style & opacity.
//    - Deterministically restores ALL ghosted windows on Shutdown() so no app is ever left stuck.
class GhostWindowManager {
public:
    struct Callbacks {
        std::function<void(const std::wstring& title, const std::wstring& sub, uint32_t accentRgb)> onToast;
        std::function<void()> onCountChanged;
    };

    GhostWindowManager() = default;
    ~GhostWindowManager();

    void Initialize(Callbacks callbacks);
    void Shutdown();

    void ToggleWindowUnderCursor(int opacityPct);
    void ApplyOpacityPct(int opacityPct);
    void RestoreAll(bool showToast = true);
    int  Count();

private:
    struct GhostEntry {
        HWND hwnd = nullptr;
        LONG_PTR origExStyle = 0;
        bool origTopmost = false;
        bool hadLayered = false;
        COLORREF origKey = 0;
        BYTE origAlpha = 255;
        DWORD origFlags = 0;
        std::wstring title;
    };

    void PruneDeadWindows();
    void RestoreEntry(const GhostEntry& e);
    void NotifyCountChanged();

    Callbacks cb_{};
    std::vector<GhostEntry> ghosts_;
};

} // namespace silk::toys
