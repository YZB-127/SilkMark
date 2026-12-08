#include "glass_toys.h"
#include "theme.h"

#include <dwmapi.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace silk::toys {

namespace {

constexpr wchar_t kBlurClassName[]  = L"SilkMark_PrivacyBlur_Class";
constexpr int kMaxBlurPatches = 12;

constexpr UINT IDM_BLUR_MODE_ACRYLIC = 4301;
constexpr UINT IDM_BLUR_MODE_MOSAIC  = 4302;
constexpr UINT IDM_BLUR_DENSITY_HIGH = 4303;
constexpr UINT IDM_BLUR_DENSITY_MED  = 4304;
constexpr UINT IDM_BLUR_CLOSE        = 4310;
constexpr UINT IDM_BLUR_CLOSE_ALL    = 4311;

// Dynamic binding for Windows 10/11 SetWindowCompositionAttribute (real-time DWM Acrylic blur).
struct ACCENT_POLICY {
    int   AccentState;
    DWORD AccentFlags;
    DWORD GradientColor; // 0xAABBGGRR
    int   AnimationId;
};
struct WINDOWCOMPOSITIONATTRIBDATA {
    int   Attrib;
    PVOID pvData;
    SIZE_T cbData;
};
using SetWcaFn = BOOL(WINAPI*)(HWND, WINDOWCOMPOSITIONATTRIBDATA*);

bool ApplyDwmAcrylicBlur(HWND hwnd, bool enable, DWORD abgrColor) {
    static SetWcaFn s_fn = reinterpret_cast<SetWcaFn>(
        GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetWindowCompositionAttribute"));
    if (!s_fn) return false;
    ACCENT_POLICY policy{};
    policy.AccentState   = enable ? 4 /* ACCENT_ENABLE_ACRYLICBLURBEHIND */ : 0 /* ACCENT_DISABLED */;
    policy.AccentFlags   = enable ? 2 : 0;
    policy.GradientColor = enable ? abgrColor : 0;
    WINDOWCOMPOSITIONATTRIBDATA data{19 /* WCA_ACCENT_POLICY */, &policy, sizeof(policy)};
    return s_fn(hwnd, &data) != FALSE;
}

} // namespace

// ============================================================================
// 1. Real-Time Frosted Glass & Mosaic Privacy Blur Patches (Ctrl+Shift+B)
// ============================================================================
struct PrivacyBlurManager::BlurPatch {
    PrivacyBlurManager* mgr = nullptr;
    HWND hwnd = nullptr;
    bool mosaicMode = false; // false = live DWM Acrylic heavy blur, true = opaque anti-deblur mosaic
    bool highDensity = true; // high frost tint vs medium frost tint
};

PrivacyBlurManager::PrivacyBlurManager() = default;

PrivacyBlurManager::~PrivacyBlurManager() {
    Shutdown();
}

bool PrivacyBlurManager::Initialize(HINSTANCE hInstance, Callbacks callbacks) {
    hInstance_ = hInstance;
    cb_ = std::move(callbacks);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = PatchWndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(nullptr, IDC_SIZEALL);
    wc.lpszClassName = kBlurClassName;
    RegisterClassExW(&wc);
    return true;
}

void PrivacyBlurManager::Shutdown() {
    CloseAll();
}

int PrivacyBlurManager::Count() const {
    return static_cast<int>(patches_.size());
}

void PrivacyBlurManager::NotifyCountChanged() {
    if (cb_.onCountChanged) cb_.onCountChanged();
}

void PrivacyBlurManager::SetBorderAccent(uint32_t rgb) {
    accentRgb_ = rgb;
    const COLORREF cr = RGB((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
    for (auto& p : patches_) {
        if (p && p->hwnd) {
            DwmSetWindowAttribute(p->hwnd, 34 /* DWMWA_BORDER_COLOR */, &cr, sizeof(cr));
            InvalidateRect(p->hwnd, nullptr, FALSE);
        }
    }
}

void PrivacyBlurManager::ApplyPatchStyle(BlurPatch* patch) {
    if (!patch || !patch->hwnd) return;
    if (patch->mosaicMode) {
        ApplyDwmAcrylicBlur(patch->hwnd, false, 0);
    } else {
        // Heavy frosted tint over live DWM Acrylic blur (0xAABBGGRR): obscures text completely at 0.00 ms CPU!
        const DWORD abgr = patch->highDensity ? 0xCC1E1410u : 0x99241812u;
        ApplyDwmAcrylicBlur(patch->hwnd, true, abgr);
    }
    InvalidateRect(patch->hwnd, nullptr, FALSE);
}

bool PrivacyBlurManager::SpawnPatchNearCursor() {
    if (!hInstance_) return false;
    if (static_cast<int>(patches_.size()) >= kMaxBlurPatches) {
        ClosePatch(patches_.front().get());
    }

    POINT pt{};
    GetCursorPos(&pt);
    const float dpi = static_cast<float>(GetDpiForSystem()) / 96.0f;
    const int w = static_cast<int>(std::lround(320.0f * dpi));
    const int h = static_cast<int>(std::lround(88.0f * dpi));

    auto patch = std::make_unique<BlurPatch>();
    patch->mgr = this;
    patch->mosaicMode = false;
    patch->highDensity = true;

    // Deliberately NO WDA_EXCLUDEFROMCAPTURE so OBS / Tencent Meeting captures the privacy mask!
    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kBlurClassName,
        L"SilkMark 隐私打码块",
        WS_POPUP,
        pt.x - w / 2, pt.y - h / 2, w, h,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd) return false;

    patch->hwnd = hwnd;
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(patch.get()));

    const DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    const COLORREF borderCol = RGB((accentRgb_ >> 16) & 0xFF, (accentRgb_ >> 8) & 0xFF, accentRgb_ & 0xFF);
    DwmSetWindowAttribute(hwnd, 34 /* DWMWA_BORDER_COLOR */, &borderCol, sizeof(borderCol));

    ApplyPatchStyle(patch.get());
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);

    patches_.push_back(std::move(patch));
    NotifyCountChanged();

    if (cb_.onToast) {
        cb_.onToast(L"已创建隐私打码块", L"拖动移动 · 边缘拉伸尺寸 · 右键切马赛克 · 双击关闭", accentRgb_);
    }
    return true;
}

void PrivacyBlurManager::ClosePatch(BlurPatch* patch) {
    if (!patch) return;
    HWND h = patch->hwnd;
    patch->hwnd = nullptr;
    if (h && IsWindow(h)) {
        DestroyWindow(h);
    }
    auto it = std::find_if(patches_.begin(), patches_.end(),
                           [patch](const std::unique_ptr<BlurPatch>& p) { return p.get() == patch; });
    if (it != patches_.end()) {
        patches_.erase(it);
    }
    NotifyCountChanged();
}

void PrivacyBlurManager::CloseAll() {
    auto list = std::move(patches_);
    patches_.clear();
    for (auto& p : list) {
        if (p && p->hwnd && IsWindow(p->hwnd)) {
            HWND h = p->hwnd;
            p->hwnd = nullptr;
            DestroyWindow(h);
        }
    }
    NotifyCountChanged();
}

void PrivacyBlurManager::PaintPatch(BlurPatch* patch, HDC hdc) {
    if (!patch || !patch->hwnd) return;
    RECT rc{};
    GetClientRect(patch->hwnd, &rc);
    const int cw = std::max<LONG>(1, rc.right - rc.left);
    const int ch = std::max<LONG>(1, rc.bottom - rc.top);

    if (patch->mosaicMode) {
        // High-security opaque geometric pixel mosaic pattern (immune to AI deblurring!).
        const int cell = 12;
        static constexpr COLORREF kPalette[6] = {
            RGB(24, 32, 48), RGB(30, 41, 59), RGB(38, 52, 74),
            RGB(20, 28, 42), RGB(44, 58, 82), RGB(28, 37, 54)
        };
        for (int y = 0; y < ch; y += cell) {
            for (int x = 0; x < cw; x += cell) {
                const uint32_t hVal = static_cast<uint32_t>((x / cell) * 73856093u ^ (y / cell) * 19349663u);
                HBRUSH br = CreateSolidBrush(kPalette[hVal % 6u]);
                RECT cr{x, y, std::min(cw, x + cell), std::min(ch, y + cell)};
                FillRect(hdc, &cr, br);
                DeleteObject(br);
            }
        }
    } else {
        // Clear to transparent black so DWM Acrylic live blur shines cleanly through with 0 CPU cost!
        HBRUSH blackBr = static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH));
        FillRect(hdc, &rc, blackBr);
    }

    // Subtle frosted border & tiny corner resize grip + minimalist privacy badge
    const COLORREF accCr = RGB((accentRgb_ >> 16) & 0xFF, (accentRgb_ >> 8) & 0xFF, accentRgb_ & 0xFF);
    HPEN pen = CreatePen(PS_SOLID, 1, accCr);
    HGDIOBJ oldPen = SelectObject(hdc, pen);
    HGDIOBJ oldBr = SelectObject(hdc, GetStockObject(HOLLOW_BRUSH));
    Rectangle(hdc, 0, 0, cw, ch);

    // Subtle diagonal grip strokes in bottom-right corner
    if (cw >= 40 && ch >= 28) {
        MoveToEx(hdc, cw - 12, ch - 3, nullptr); LineTo(hdc, cw - 3, ch - 12);
        MoveToEx(hdc, cw - 7,  ch - 3, nullptr); LineTo(hdc, cw - 3, ch - 7);
    }
    SelectObject(hdc, oldBr);
    SelectObject(hdc, oldPen);
    DeleteObject(pen);

    if (cw >= 130 && ch >= 32) {
        SetBkMode(hdc, TRANSPARENT);
        SetTextColor(hdc, RGB(226, 232, 240));
        HFONT fnt = CreateFontW(-13, 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                                DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                                CLEARTYPE_QUALITY, DEFAULT_PITCH, L"Microsoft YaHei UI");
        HGDIOBJ oldFnt = SelectObject(hdc, fnt);
        const wchar_t* lbl = patch->mosaicMode ? L"🔒 强力马赛克遮挡" : L"🔒 实时隐私毛玻璃";
        DrawTextW(hdc, lbl, -1, &rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        SelectObject(hdc, oldFnt);
        DeleteObject(fnt);
    }
}

void PrivacyBlurManager::ShowPatchMenu(BlurPatch* patch) {
    if (!patch || !patch->hwnd) return;
    HMENU menu = CreatePopupMenu();
    if (!menu) return;

    AppendMenuW(menu, MF_STRING | (!patch->mosaicMode ? MF_CHECKED : 0), IDM_BLUR_MODE_ACRYLIC, L"实时液态毛玻璃模式");
    AppendMenuW(menu, MF_STRING | (patch->mosaicMode  ? MF_CHECKED : 0), IDM_BLUR_MODE_MOSAIC,  L"强力像素马赛克遮挡（防还原）");
    if (!patch->mosaicMode) {
        AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
        AppendMenuW(menu, MF_STRING | (patch->highDensity  ? MF_CHECKED : 0), IDM_BLUR_DENSITY_HIGH, L"重度磨砂浓度（推荐）");
        AppendMenuW(menu, MF_STRING | (!patch->highDensity ? MF_CHECKED : 0), IDM_BLUR_DENSITY_MED,  L"中度磨砂浓度");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_BLUR_CLOSE, L"关闭此打码块 (双击 / Esc)");
    if (patches_.size() > 1) {
        AppendMenuW(menu, MF_STRING, IDM_BLUR_CLOSE_ALL, L"关闭全部打码块");
    }

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(patch->hwnd);
    const UINT cmd = static_cast<UINT>(
        TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, patch->hwnd, nullptr));
    DestroyMenu(menu);

    const bool alive = std::any_of(patches_.begin(), patches_.end(),
                                   [patch](const std::unique_ptr<BlurPatch>& p) { return p.get() == patch; });
    if (!alive) return;

    switch (cmd) {
    case IDM_BLUR_MODE_ACRYLIC: patch->mosaicMode = false; ApplyPatchStyle(patch); break;
    case IDM_BLUR_MODE_MOSAIC:  patch->mosaicMode = true;  ApplyPatchStyle(patch); break;
    case IDM_BLUR_DENSITY_HIGH: patch->highDensity = true; ApplyPatchStyle(patch); break;
    case IDM_BLUR_DENSITY_MED:  patch->highDensity = false; ApplyPatchStyle(patch); break;
    case IDM_BLUR_CLOSE:        ClosePatch(patch); break;
    case IDM_BLUR_CLOSE_ALL:    CloseAll(); break;
    default: break;
    }
}

LRESULT CALLBACK PrivacyBlurManager::PatchWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* patch = reinterpret_cast<BlurPatch*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!patch || !patch->mgr) return DefWindowProcW(hwnd, msg, wParam, lParam);
    PrivacyBlurManager* mgr = patch->mgr;

    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        mgr->PaintPatch(patch, hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_NCHITTEST: {
        POINT pt{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
        RECT rc{};
        GetWindowRect(hwnd, &rc);
        constexpr int g = 10;
        const bool left   = (pt.x < rc.left + g);
        const bool right  = (pt.x >= rc.right - g);
        const bool top    = (pt.y < rc.top + g);
        const bool bottom = (pt.y >= rc.bottom - g);
        if (top && left)     return HTTOPLEFT;
        if (top && right)    return HTTOPRIGHT;
        if (bottom && left)  return HTBOTTOMLEFT;
        if (bottom && right) return HTBOTTOMRIGHT;
        if (left)            return HTLEFT;
        if (right)           return HTRIGHT;
        if (top)             return HTTOP;
        if (bottom)          return HTBOTTOM;
        return HTCAPTION;
    }

    case WM_GETMINMAXINFO: {
        auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
        mmi->ptMinTrackSize.x = 64;
        mmi->ptMinTrackSize.y = 32;
        return 0;
    }

    case WM_NCLBUTTONDBLCLK:
    case WM_LBUTTONDBLCLK:
    case WM_MBUTTONUP:
    case WM_NCMBUTTONUP:
        mgr->ClosePatch(patch);
        return 0;

    case WM_NCRBUTTONUP:
    case WM_RBUTTONUP:
        mgr->ShowPatchMenu(patch);
        return 0;

    case WM_MOUSEWHEEL: {
        patch->mosaicMode = !patch->mosaicMode;
        mgr->ApplyPatchStyle(patch);
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            mgr->ClosePatch(patch);
            return 0;
        }
        if (wParam == 'M') {
            patch->mosaicMode = !patch->mosaicMode;
            mgr->ApplyPatchStyle(patch);
            return 0;
        }
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// ============================================================================
// 3. Any-Window Ghost Click-Through Manager (Ctrl+Shift+T)
// ============================================================================
GhostWindowManager::~GhostWindowManager() {
    Shutdown();
}

void GhostWindowManager::Initialize(Callbacks callbacks) {
    cb_ = std::move(callbacks);
}

void GhostWindowManager::Shutdown() {
    RestoreAll(false);
}

void GhostWindowManager::NotifyCountChanged() {
    if (cb_.onCountChanged) cb_.onCountChanged();
}

void GhostWindowManager::PruneDeadWindows() {
    const size_t before = ghosts_.size();
    ghosts_.erase(std::remove_if(ghosts_.begin(), ghosts_.end(),
                                 [](const GhostEntry& e) { return !e.hwnd || !IsWindow(e.hwnd); }),
                  ghosts_.end());
    if (ghosts_.size() != before) {
        NotifyCountChanged();
    }
}

int GhostWindowManager::Count() {
    PruneDeadWindows();
    return static_cast<int>(ghosts_.size());
}

void GhostWindowManager::RestoreEntry(const GhostEntry& e) {
    if (!e.hwnd || !IsWindow(e.hwnd)) return;
    SetWindowLongPtrW(e.hwnd, GWL_EXSTYLE, e.origExStyle);
    if (e.hadLayered && e.origFlags != 0) {
        SetLayeredWindowAttributes(e.hwnd, e.origKey, e.origAlpha, e.origFlags);
    }
    SetWindowPos(
        e.hwnd,
        e.origTopmost ? HWND_TOPMOST : HWND_NOTOPMOST,
        0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED
    );
}

void GhostWindowManager::RestoreAll(bool showToast) {
    PruneDeadWindows();
    if (ghosts_.empty()) return;
    auto list = std::move(ghosts_);
    ghosts_.clear();
    for (const auto& e : list) {
        RestoreEntry(e);
    }
    NotifyCountChanged();
    if (showToast && cb_.onToast) {
        wchar_t sub[64]{};
        swprintf_s(sub, L"已恢复 %zu 个窗口为正常交互模式", list.size());
        cb_.onToast(L"已还原全部幽灵窗口", sub, 0x22C55Eu);
    }
}

void GhostWindowManager::ApplyOpacityPct(int opacityPct) {
    PruneDeadWindows();
    const BYTE alpha = static_cast<BYTE>(std::clamp(opacityPct, 25, 85) * 255 / 100);
    for (const auto& e : ghosts_) {
        if (e.hwnd && IsWindow(e.hwnd)) {
            SetLayeredWindowAttributes(e.hwnd, 0, alpha, LWA_ALPHA);
        }
    }
}

void GhostWindowManager::ToggleWindowUnderCursor(int opacityPct) {
    PruneDeadWindows();
    POINT pt{};
    if (!GetCursorPos(&pt)) return;

    // 1. Check if cursor is inside any currently ghosted window (reverse order -> most recent first!).
    for (size_t i = ghosts_.size(); i > 0; --i) {
        const auto& e = ghosts_[i - 1];
        RECT wr{};
        if (IsWindowVisible(e.hwnd) && GetWindowRect(e.hwnd, &wr) && PtInRect(&wr, pt)) {
            GhostEntry restored = e;
            ghosts_.erase(ghosts_.begin() + static_cast<ptrdiff_t>(i - 1));
            RestoreEntry(restored);
            NotifyCountChanged();
            if (cb_.onToast) {
                std::wstring sub = restored.title.empty() ? L"窗口已恢复正常鼠标点击" : (L"已还原：" + restored.title);
                cb_.onToast(L"退出幽灵穿透", sub, 0x22C55Eu);
            }
            return;
        }
    }

    // 2. Otherwise ghost the normal top-level window under the cursor.
    HWND raw = WindowFromPoint(pt);
    HWND target = raw ? GetAncestor(raw, GA_ROOT) : nullptr;
    if (!target || !IsWindow(target)) return;

    // Never ghost SilkMark's own windows or Windows desktop/taskbar shells!
    DWORD pid = 0;
    GetWindowThreadProcessId(target, &pid);
    if (pid == GetCurrentProcessId()) return;

    wchar_t cls[96]{};
    GetClassNameW(target, cls, 96);
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 ||
        wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
        return;
    }

    // Guard against duplicate entry
    for (const auto& e : ghosts_) {
        if (e.hwnd == target) return;
    }

    GhostEntry entry{};
    entry.hwnd = target;
    entry.origExStyle = GetWindowLongPtrW(target, GWL_EXSTYLE);
    entry.origTopmost = (entry.origExStyle & WS_EX_TOPMOST) != 0;
    entry.hadLayered  = (entry.origExStyle & WS_EX_LAYERED) != 0;
    if (entry.hadLayered) {
        GetLayeredWindowAttributes(target, &entry.origKey, &entry.origAlpha, &entry.origFlags);
    }

    wchar_t titleBuf[96]{};
    GetWindowTextW(target, titleBuf, 96);
    entry.title = titleBuf;
    if (entry.title.size() > 28) {
        entry.title = entry.title.substr(0, 27) + L"…";
    }

    const LONG_PTR newEx = entry.origExStyle | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST;
    SetLastError(0);
    SetWindowLongPtrW(target, GWL_EXSTYLE, newEx);
    if (GetLastError() == ERROR_ACCESS_DENIED) {
        if (cb_.onToast) {
            cb_.onToast(L"无法幽灵化此窗口", L"目标为管理员权限窗口，请以管理员身份运行 SilkMark", 0xF59E0Bu);
        }
        return;
    }

    const BYTE alpha = static_cast<BYTE>(std::clamp(opacityPct, 25, 85) * 255 / 100);
    SetLayeredWindowAttributes(target, 0, alpha, LWA_ALPHA);
    SetWindowPos(target, HWND_TOPMOST, 0, 0, 0, 0,
                 SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);

    ghosts_.push_back(entry);
    NotifyCountChanged();

    if (cb_.onToast) {
        std::wstring sub = entry.title.empty()
            ? L"再按 Ctrl+Shift+T 还原 · 鼠标可直接穿透"
            : (entry.title + L"（再按 Ctrl+Shift+T 还原）");
        cb_.onToast(L"窗口已幽灵穿透", sub, 0xA78BFAu);
    }
}

} // namespace silk::toys
