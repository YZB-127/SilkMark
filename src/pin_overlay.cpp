#include "pin_overlay.h"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace silk::pin {

namespace {

constexpr wchar_t kPinClassName[] = L"SilkMark_PinOverlay_Class";
constexpr int kMaxPins = 24;

constexpr UINT IDM_PIN_COPY       = 4101;
constexpr UINT IDM_PIN_OCR        = 4102;
constexpr UINT IDM_PIN_RESET      = 4103;
constexpr UINT IDM_PIN_STEALTH    = 4104;
constexpr UINT IDM_PIN_OP_100     = 4110;
constexpr UINT IDM_PIN_OP_85      = 4111;
constexpr UINT IDM_PIN_OP_65      = 4112;
constexpr UINT IDM_PIN_OP_40      = 4113;
constexpr UINT IDM_PIN_CLOSE      = 4120;
constexpr UINT IDM_PIN_CLOSE_ALL  = 4121;

} // namespace

struct PinManager::PinItem {
    PinManager* manager = nullptr;
    HWND hwnd = nullptr;
    std::vector<uint8_t> bgra; // Top-down 32bpp BGRA (original resolution)
    int srcW = 0;
    int srcH = 0;
    float scale = 1.0f;
    uint8_t opacity = 255; // 64 .. 255
    bool stealth = false;  // WDA_EXCLUDEFROMCAPTURE (invisible in screen share / OBS)

    bool dragging = false;
    POINT dragStartCursor{};
    POINT dragStartWin{};
};

PinManager::PinManager() = default;

PinManager::~PinManager() {
    Shutdown();
}

bool PinManager::Initialize(HINSTANCE hInstance, Callbacks callbacks) {
    hInstance_ = hInstance;
    cb_ = std::move(callbacks);
    hCursorMove_ = LoadCursorW(nullptr, IDC_SIZEALL);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = PinWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = hCursorMove_;
    wc.lpszClassName = kPinClassName;
    RegisterClassExW(&wc);
    return true;
}

void PinManager::Shutdown() {
    CloseAll();
}

int PinManager::Count() const {
    return static_cast<int>(pins_.size());
}

void PinManager::NotifyCountChanged() {
    if (cb_.onCountChanged) cb_.onCountChanged();
}

void PinManager::SetBorderAccent(uint32_t rgb) {
    borderAccentRgb_ = rgb;
    const COLORREF cr = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    for (auto& p : pins_) {
        if (p && p->hwnd) {
            DwmSetWindowAttribute(p->hwnd, 34 /* DWMWA_BORDER_COLOR */, &cr, sizeof(cr));
            InvalidateRect(p->hwnd, nullptr, FALSE);
        }
    }
}

void PinManager::ApplyPinStealth(PinItem* item) {
    if (!item || !item->hwnd) return;
    SetWindowDisplayAffinity(item->hwnd, item->stealth ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
    InvalidateRect(item->hwnd, nullptr, FALSE);
}

void PinManager::SetGlobalStealth(bool stealth) {
    globalStealth_ = stealth;
    for (auto& p : pins_) {
        if (p) {
            p->stealth = stealth;
            ApplyPinStealth(p.get());
        }
    }
}

bool PinManager::CreatePin(silk::snap::CropPayload&& payload) {
    if (!hInstance_ || payload.width <= 0 || payload.height <= 0 || payload.bgraPixels.empty()) {
        return false;
    }
    if (static_cast<int>(pins_.size()) >= kMaxPins) {
        ClosePin(pins_.front().get());
    }

    auto item = std::make_unique<PinItem>();
    item->manager = this;
    item->srcW = payload.width;
    item->srcH = payload.height;
    item->bgra = std::move(payload.bgraPixels);
    for (size_t i = 3; i < item->bgra.size(); i += 4) {
        item->bgra[i] = 255;
    }
    item->scale = 1.0f;
    item->opacity = 255;
    item->stealth = globalStealth_;

    const int x = payload.screenRect.left;
    const int y = payload.screenRect.top;
    const int w = std::max(24, item->srcW);
    const int h = std::max(24, item->srcH);

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED,
        kPinClassName,
        L"SilkMark 贴图",
        WS_POPUP,
        x, y, w, h,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd) return false;

    item->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(item.get()));

    const DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    const COLORREF borderCol = RGB((borderAccentRgb_ >> 16) & 0xFF, (borderAccentRgb_ >> 8) & 0xFF, borderAccentRgb_ & 0xFF);
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));

    ApplyPinOpacity(item.get());
    ApplyPinStealth(item.get());
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);

    pins_.push_back(std::move(item));
    NotifyCountChanged();

    if (cb_.onToast) {
        wchar_t sub[96]{};
        swprintf_s(sub, L"%d × %d · 滚轮缩放 · Ctrl+滚轮透明 · 双击关闭", w, h);
        cb_.onToast(L"已贴图到桌面", sub, 0x38BDF8);
    }
    return true;
}

void PinManager::ClosePin(PinItem* item) {
    if (!item) return;
    if (item->hwnd) {
        if (GetCapture() == item->hwnd) ReleaseCapture();
        SetWindowLongPtrW(item->hwnd, GWLP_USERDATA, 0);
        DestroyWindow(item->hwnd);
        item->hwnd = nullptr;
    }
    auto it = std::find_if(pins_.begin(), pins_.end(),
                           [item](const std::unique_ptr<PinItem>& p) { return p.get() == item; });
    if (it != pins_.end()) {
        pins_.erase(it);
    }
    NotifyCountChanged();
}

void PinManager::CloseAll() {
    auto copy = std::move(pins_);
    pins_.clear();
    for (auto& item : copy) {
        if (item && item->hwnd) {
            if (GetCapture() == item->hwnd) ReleaseCapture();
            SetWindowLongPtrW(item->hwnd, GWLP_USERDATA, 0);
            DestroyWindow(item->hwnd);
            item->hwnd = nullptr;
        }
    }
    if (!copy.empty()) {
        NotifyCountChanged();
    }
}

void PinManager::ApplyPinOpacity(PinItem* item) {
    if (!item || !item->hwnd) return;
    SetLayeredWindowAttributes(item->hwnd, 0, item->opacity, LWA_ALPHA);
}

void PinManager::ZoomPin(PinItem* item, float factor) {
    if (!item || !item->hwnd) return;
    const float nextScale = std::clamp(item->scale * factor, 0.25f, 4.0f);
    if (std::fabs(nextScale - item->scale) < 0.005f) return;

    RECT wr{};
    GetWindowRect(item->hwnd, &wr);
    const int cx = (wr.left + wr.right) / 2;
    const int cy = (wr.top + wr.bottom) / 2;

    item->scale = nextScale;
    const int nw = std::max(32, static_cast<int>(std::lround(item->srcW * item->scale)));
    const int nh = std::max(32, static_cast<int>(std::lround(item->srcH * item->scale)));
    SetWindowPos(item->hwnd, HWND_TOPMOST, cx - nw / 2, cy - nh / 2, nw, nh, SWP_NOACTIVATE);
    InvalidateRect(item->hwnd, nullptr, FALSE);
}

void PinManager::PaintPin(PinItem* item, HDC hdc) {
    if (!item || item->bgra.empty()) return;
    RECT rc{};
    GetClientRect(item->hwnd, &rc);
    const int cw = std::max<LONG>(1, rc.right - rc.left);
    const int ch = std::max<LONG>(1, rc.bottom - rc.top);

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = item->srcW;
    bmi.bmiHeader.biHeight = -item->srcH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    if (cw == item->srcW && ch == item->srcH) {
        SetStretchBltMode(hdc, COLORONCOLOR);
    } else {
        SetStretchBltMode(hdc, HALFTONE);
        SetBrushOrgEx(hdc, 0, 0, nullptr);
    }
    StretchDIBits(
        hdc,
        0, 0, cw, ch,
        0, 0, item->srcW, item->srcH,
        item->bgra.data(), &bmi, DIB_RGB_COLORS, SRCCOPY
    );

    // Subtle 1px crisp accent frame (cyan highlight when stealth mode is active).
    const uint32_t frameRgb = item->stealth ? 0x06B6D4u : borderAccentRgb_;
    HPEN pen = CreatePen(PS_SOLID, item->stealth ? 2 : 1, RGB((frameRgb >> 16) & 0xFF, (frameRgb >> 8) & 0xFF, frameRgb & 0xFF));
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBrush = SelectObject(hdc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(hdc, 0, 0, cw, ch);
    SelectObject(hdc, oldBrush);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);
}

void PinManager::ShowPinMenu(PinItem* item) {
    if (!item || !item->hwnd) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING, IDM_PIN_COPY,  L"复制图片 (Ctrl+C)");
    AppendMenuW(menu, MF_STRING, IDM_PIN_OCR,   L"离线 OCR 识字并复制 (O)");
    AppendMenuW(menu, MF_STRING | (item->stealth ? MF_CHECKED : 0), IDM_PIN_STEALTH, L"防录屏 / 防共享隐身 (S)");
    AppendMenuW(menu, MF_STRING, IDM_PIN_RESET, L"重置 100% 原始尺寸");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (item->opacity >= 245 ? MF_CHECKED : 0), IDM_PIN_OP_100, L"不透明度 100%");
    AppendMenuW(menu, MF_STRING | (item->opacity >= 200 && item->opacity < 245 ? MF_CHECKED : 0), IDM_PIN_OP_85, L"不透明度 85%");
    AppendMenuW(menu, MF_STRING | (item->opacity >= 145 && item->opacity < 200 ? MF_CHECKED : 0), IDM_PIN_OP_65, L"不透明度 65%");
    AppendMenuW(menu, MF_STRING | (item->opacity < 145 ? MF_CHECKED : 0), IDM_PIN_OP_40, L"不透明度 40%");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_PIN_CLOSE, L"关闭此贴图 (双击 / Esc)");
    if (pins_.size() > 1) {
        AppendMenuW(menu, MF_STRING, IDM_PIN_CLOSE_ALL, L"关闭全部贴图");
    }

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(item->hwnd);
    const UINT cmd = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, item->hwnd, nullptr));
    DestroyMenu(menu);

    // Guard against item being closed externally (e.g. CloseAll from tray/workbench) during nested menu loop!
    const bool stillAlive = std::any_of(pins_.begin(), pins_.end(),
                                        [item](const std::unique_ptr<PinItem>& p) { return p.get() == item; });
    if (!stillAlive) return;

    switch (cmd) {
    case IDM_PIN_COPY:
        if (silk::snap::CaptureOverlay::CopyBgraToClipboard(
                item->hwnd, item->bgra.data(), item->srcW, item->srcH, item->srcW * 4) && cb_.onToast) {
            wchar_t sub[64]{};
            swprintf_s(sub, L"%d × %d 位图已复制", item->srcW, item->srcH);
            cb_.onToast(L"贴图已复制", sub, 0x10B981);
        }
        break;
    case IDM_PIN_OCR:
        if (cb_.onOcrRequest) {
            cb_.onOcrRequest(item->bgra, item->srcW, item->srcH);
        }
        break;
    case IDM_PIN_STEALTH:
        item->stealth = !item->stealth;
        ApplyPinStealth(item);
        if (cb_.onToast) {
            cb_.onToast(item->stealth ? L"贴图已进入防录屏隐身" : L"贴图已取消防录屏隐身",
                        item->stealth ? L"共享屏幕 / OBS 录屏中将完全不可见" : L"恢复正常屏幕捕获可见",
                        item->stealth ? 0x06B6D4u : 0x94A3B8u);
        }
        break;
    case IDM_PIN_RESET:
        item->scale = 1.0f;
        item->opacity = 255;
        ApplyPinOpacity(item);
        {
            RECT wr{};
            GetWindowRect(item->hwnd, &wr);
            SetWindowPos(item->hwnd, HWND_TOPMOST, wr.left, wr.top, item->srcW, item->srcH, SWP_NOACTIVATE);
            InvalidateRect(item->hwnd, nullptr, FALSE);
        }
        break;
    case IDM_PIN_OP_100: item->opacity = 255; ApplyPinOpacity(item); break;
    case IDM_PIN_OP_85:  item->opacity = 217; ApplyPinOpacity(item); break;
    case IDM_PIN_OP_65:  item->opacity = 166; ApplyPinOpacity(item); break;
    case IDM_PIN_OP_40:  item->opacity = 102; ApplyPinOpacity(item); break;
    case IDM_PIN_CLOSE:
        ClosePin(item);
        break;
    case IDM_PIN_CLOSE_ALL:
        CloseAll();
        break;
    default:
        break;
    }
}

LRESULT CALLBACK PinManager::PinWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* item = reinterpret_cast<PinItem*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!item || !item->manager) return DefWindowProcW(hwnd, msg, wParam, lParam);
    PinManager* mgr = item->manager;

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        mgr->PaintPin(item, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN:
        SetFocus(hwnd);
        GetCursorPos(&item->dragStartCursor);
        {
            RECT wr{};
            GetWindowRect(hwnd, &wr);
            item->dragStartWin = {wr.left, wr.top};
        }
        item->dragging = true;
        SetCapture(hwnd);
        return 0;

    case WM_MOUSEMOVE:
        if (item->dragging) {
            POINT cur{};
            GetCursorPos(&cur);
            const int nx = item->dragStartWin.x + (cur.x - item->dragStartCursor.x);
            const int ny = item->dragStartWin.y + (cur.y - item->dragStartCursor.y);
            SetWindowPos(hwnd, HWND_TOPMOST, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (item->dragging) {
            item->dragging = false;
            if (GetCapture() == hwnd) ReleaseCapture();
        }
        return 0;

    case WM_CAPTURECHANGED:
        item->dragging = false;
        return 0;

    case WM_LBUTTONDBLCLK:
    case WM_MBUTTONDOWN:
        mgr->ClosePin(item);
        return 0;

    case WM_RBUTTONUP:
        mgr->ShowPinMenu(item);
        return 0;

    case WM_MOUSEWHEEL: {
        const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
        const bool modOp = ((GET_KEYSTATE_WPARAM(wParam) & (MK_CONTROL | MK_SHIFT)) != 0);
        if (modOp) {
            const int nextOp = std::clamp<int>(static_cast<int>(item->opacity) + (delta > 0 ? 18 : -18), 64, 255);
            item->opacity = static_cast<uint8_t>(nextOp);
            mgr->ApplyPinOpacity(item);
        } else {
            mgr->ZoomPin(item, delta > 0 ? 1.10f : (1.0f / 1.10f));
        }
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            mgr->ClosePin(item);
            return 0;
        }
        if (wParam == 'C' && (GetKeyState(VK_CONTROL) & 0x8000)) {
            if (silk::snap::CaptureOverlay::CopyBgraToClipboard(
                    hwnd, item->bgra.data(), item->srcW, item->srcH, item->srcW * 4) && mgr->cb_.onToast) {
                wchar_t sub[64]{};
                swprintf_s(sub, L"%d × %d 位图已复制", item->srcW, item->srcH);
                mgr->cb_.onToast(L"贴图已复制", sub, 0x10B981);
            }
            return 0;
        }
        if (wParam == 'O') {
            if (mgr->cb_.onOcrRequest) {
                mgr->cb_.onOcrRequest(item->bgra, item->srcW, item->srcH);
            }
            return 0;
        }
        if (wParam == 'S') {
            item->stealth = !item->stealth;
            mgr->ApplyPinStealth(item);
            if (mgr->cb_.onToast) {
                mgr->cb_.onToast(item->stealth ? L"贴图已进入防录屏隐身" : L"贴图已取消防录屏隐身",
                                 item->stealth ? L"共享屏幕 / OBS 录屏中将完全不可见" : L"恢复正常屏幕捕获可见",
                                 item->stealth ? 0x06B6D4u : 0x94A3B8u);
            }
            return 0;
        }
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace silk::pin
