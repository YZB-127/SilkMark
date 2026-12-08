#pragma once

#include "capture_overlay.h"
#include <windows.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace silk::pin {

// Snipaste-style always-on-top floating screenshot pin manager.
// - Zero timers & zero polling when idle (strict 0.00 ms CPU).
// - Left-drag to move, Wheel to zoom (25%~400%), Ctrl+Wheel to adjust opacity (25%~100%),
//   Double-click / Middle-click / Esc to close, Right-click context menu (Copy / Offline OCR / Reset / Opacity / Close).
class PinManager {
public:
    struct Callbacks {
        std::function<void(const std::wstring& title, const std::wstring& sub, uint32_t accentRgb)> onToast;
        std::function<void(const std::vector<uint8_t>& bgra, int w, int h)> onOcrRequest;
        std::function<void()> onCountChanged;
    };

    PinManager();
    ~PinManager();

    bool Initialize(HINSTANCE hInstance, Callbacks callbacks);
    void Shutdown();

    bool CreatePin(silk::snap::CropPayload&& payload);
    void SetBorderAccent(uint32_t rgb);
    void SetGlobalStealth(bool stealth);
    void CloseAll();
    int  Count() const;

private:
    struct PinItem;
    static LRESULT CALLBACK PinWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    void ClosePin(PinItem* item);
    void PaintPin(PinItem* item, HDC hdc);
    void ApplyPinOpacity(PinItem* item);
    void ApplyPinStealth(PinItem* item);
    void ZoomPin(PinItem* item, float factor);
    void ShowPinMenu(PinItem* item);
    void NotifyCountChanged();

    HINSTANCE hInstance_ = nullptr;
    Callbacks cb_{};
    HCURSOR hCursorMove_ = nullptr;
    uint32_t borderAccentRgb_ = 0x38BDF8;
    bool globalStealth_ = false;
    std::vector<std::unique_ptr<PinItem>> pins_;
};

} // namespace silk::pin
