#include "workbench_window.h"
#include "../resources/resource.h"

#include <dwmapi.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace silk {

namespace {
constexpr wchar_t kWorkbenchClassName[] = L"SilkMark_Workbench_Class";
constexpr float kTitlebarHeight = 60.0f;
constexpr float kFooterHeight   = 54.0f;
constexpr float kSidebarMargin  = 18.0f;
constexpr float kSidebarWidth   = 232.0f;
constexpr float kCardGap        = 18.0f;
constexpr float kMaxContentW    = 1280.0f;
constexpr double kBoundsAnimDurationMs = 210.0;

inline bool PointInRectF(float x, float y, const D2D1_RECT_F& r) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

#pragma pack(push, 2)
struct GrpIconDirHeader {
    WORD idReserved;
    WORD idType;
    WORD idCount;
};
struct GrpIconDirEntry {
    BYTE  bWidth;
    BYTE  bHeight;
    BYTE  bColorCount;
    BYTE  bReserved;
    WORD  wPlanes;
    WORD  wBitCount;
    DWORD dwBytesInRes;
    WORD  nID;
};
#pragma pack(pop)
} // namespace

WorkbenchWindow::WorkbenchWindow(SharedState& state, WorkbenchCallbacks callbacks)
    : state_(state), cb_(std::move(callbacks)) {}

WorkbenchWindow::~WorkbenchWindow() {
    Shutdown();
}

const ThemePalette& WorkbenchWindow::ActiveTheme() const {
    return GetTheme(state_.themeIndex.load(std::memory_order_relaxed));
}

float WorkbenchWindow::GetDpiScale() const {
    if (hwnd_) {
        return static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    }
    return static_cast<float>(GetDpiForSystem()) / 96.0f;
}

ID2D1SolidColorBrush* WorkbenchWindow::Solid(ID2D1RenderTarget* rt, D2D1_COLOR_F color) {
    if (scratchBrushOwner_ != rt || !scratchBrush_) {
        scratchBrush_.Reset();
        scratchBrushOwner_ = rt;
        if (!rt || FAILED(rt->CreateSolidColorBrush(color, &scratchBrush_))) {
            scratchBrushOwner_ = nullptr;
            return nullptr;
        }
        return scratchBrush_.Get();
    }
    scratchBrush_->SetColor(color);
    return scratchBrush_.Get();
}

void WorkbenchWindow::DrawTextStr(ID2D1RenderTarget* rt, std::wstring_view text,
                                  IDWriteTextFormat* fmt, const D2D1_RECT_F& rect, D2D1_COLOR_F color) {
    if (!rt || !fmt || text.empty()) return;
    if (auto* br = Solid(rt, color)) {
        rt->DrawTextW(text.data(), static_cast<UINT32>(text.size()), fmt, rect, br);
    }
}

// === RESPONSIVE FULLSCREEN / WINDOWED LAYOUT METRICS ===
WorkbenchWindow::CanvasFrame WorkbenchWindow::CalcCanvasFrame(float w, float h) {
    CanvasFrame f{};
    f.viewTop    = kTitlebarHeight;
    f.viewBottom = std::max(kTitlebarHeight + 120.0f, h - kFooterHeight);

    const float sbLeft   = kSidebarMargin;
    const float sbRight  = std::min(sbLeft + kSidebarWidth, w * 0.30f);
    f.sidebarRect = D2D1::RectF(sbLeft, f.viewTop + 18.0f, sbRight, f.viewBottom - 18.0f);

    f.viewLeft  = sbRight + 18.0f;
    f.viewRight = std::max(f.viewLeft + 320.0f, w - 22.0f);
    const float availW = f.viewRight - f.viewLeft;
    const float sidePad = (availW > 900.0f) ? 32.0f : 18.0f;
    f.contentW  = std::clamp(availW - sidePad * 2.0f, 320.0f, kMaxContentW);
    f.contentX  = f.viewLeft + std::max(sidePad, (availW - f.contentW) * 0.5f);
    f.contentTop = f.viewTop + 24.0f;
    return f;
}

WorkbenchWindow::GeneralMetrics WorkbenchWindow::CalcGeneralMetrics(const CanvasFrame& f) {
    GeneralMetrics m{};
    m.headerY     = f.contentTop;
    m.colW        = (f.contentW - kCardGap) * 0.5f;
    m.leftX       = f.contentX;
    m.rightX      = f.contentX + m.colW + kCardGap;
    m.row1Y       = m.headerY + 62.0f;
    m.row1H       = 278.0f;
    m.row2Y       = m.row1Y + m.row1H + kCardGap;
    m.row2H       = 236.0f;
    m.row3Y       = m.row2Y + m.row2H + kCardGap;
    m.row3H       = 236.0f;
    m.totalBottom = m.row3Y + m.row3H + 28.0f;
    return m;
}

constexpr float kScExtGap = 18.0f;
constexpr float kScExtH   = 222.0f;
constexpr float kScSysH   = 114.0f;
constexpr float kThemeCompHdrH  = 46.0f;
constexpr float kThemeCompCardH = 214.0f;

WorkbenchWindow::ShortcutsMetrics WorkbenchWindow::CalcShortcutsMetrics(const CanvasFrame& f) {
    ShortcutsMetrics m{};
    m.headerY     = f.contentTop;
    m.listTop     = m.headerY + 62.0f;
    m.rowH        = 56.0f;
    m.listBot     = m.listTop + m.rowH * static_cast<float>(SLOT_COUNT);
    const float extY = m.listBot + kScExtGap;
    const float sysY = extY + kScExtH + kScExtGap;
    m.totalBottom = sysY + kScSysH + 28.0f;
    return m;
}

WorkbenchWindow::ThemesMetrics WorkbenchWindow::CalcThemesMetrics(const CanvasFrame& f) {
    ThemesMetrics m{};
    m.headerY     = f.contentTop;
    m.gridTop     = m.headerY + 62.0f;
    m.cardW       = (f.contentW - kCardGap * 2.0f) / 3.0f;
    m.cardH       = 166.0f;
    m.barY        = m.gridTop + m.cardH * 2.0f + kCardGap + 24.0f;
    const float compTop = m.barY + kThemeCompHdrH;
    m.totalBottom = compTop + kThemeCompCardH * 2.0f + kCardGap + 28.0f;
    return m;
}

WorkbenchWindow::SnapMetrics WorkbenchWindow::CalcSnapMetrics(const CanvasFrame& f) {
    SnapMetrics m{};
    m.headerY     = f.contentTop;
    m.colW        = (f.contentW - kCardGap) * 0.5f;
    m.leftX       = f.contentX;
    m.rightX      = f.contentX + m.colW + kCardGap;
    m.cardY       = m.headerY + 62.0f;
    m.cardH       = 388.0f;
    m.totalBottom = m.cardY + m.cardH + 28.0f;
    return m;
}

void WorkbenchWindow::LoadEmbeddedLogo(HINSTANCE hInstance) {
    const void* pngData = nullptr;
    DWORD pngSize = 0;

    if (HRSRC hGrp = FindResourceW(hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), RT_GROUP_ICON)) {
        if (HGLOBAL hGrpMem = LoadResource(hInstance, hGrp)) {
            const auto* bytes = static_cast<const uint8_t*>(LockResource(hGrpMem));
            const DWORD grpSize = SizeofResource(hInstance, hGrp);
            if (bytes && grpSize >= sizeof(GrpIconDirHeader)) {
                const auto* hdr = reinterpret_cast<const GrpIconDirHeader*>(bytes);
                const size_t avail = (grpSize - sizeof(GrpIconDirHeader)) / sizeof(GrpIconDirEntry);
                const size_t count = std::min<size_t>(hdr->idCount, avail);
                const auto* entries = reinterpret_cast<const GrpIconDirEntry*>(bytes + sizeof(GrpIconDirHeader));

                WORD bestId = 0;
                int bestScore = -1;
                for (size_t i = 0; i < count; ++i) {
                    const int dim = (entries[i].bWidth == 0) ? 256 : static_cast<int>(entries[i].bWidth);
                    int score = (dim == 128) ? 1000 : ((dim == 256) ? 900 : dim);
                    if (score > bestScore) {
                        bestScore = score;
                        bestId = entries[i].nID;
                    }
                }
                if (bestId != 0) {
                    if (HRSRC hIconRes = FindResourceW(hInstance, MAKEINTRESOURCEW(bestId), RT_ICON)) {
                        if (HGLOBAL hIconMem = LoadResource(hInstance, hIconRes)) {
                            const void* d = LockResource(hIconMem);
                            const DWORD s = SizeofResource(hInstance, hIconRes);
                            if (d && s >= 8 && std::memcmp(d, "\x89PNG\r\n\x1a\n", 8) == 0) {
                                pngData = d;
                                pngSize = s;
                            }
                        }
                    }
                }
            }
        }
    }

    if (!pngData || pngSize == 0) return;

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        return;
    }
    Microsoft::WRL::ComPtr<IWICStream> stream;
    if (FAILED(wic->CreateStream(&stream))) return;
    if (FAILED(stream->InitializeFromMemory(reinterpret_cast<WICInProcPointer>(const_cast<void*>(pngData)), pngSize))) return;

    Microsoft::WRL::ComPtr<IWICBitmapDecoder> decoder;
    if (FAILED(wic->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) return;

    Microsoft::WRL::ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(decoder->GetFrame(0, &frame))) return;

    Microsoft::WRL::ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(&conv))) return;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
        return;
    }

    UINT w = 0, h = 0;
    if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0) return;
    logoPixels_.resize(static_cast<size_t>(w) * static_cast<size_t>(h) * 4);
    if (SUCCEEDED(conv->CopyPixels(nullptr, w * 4, static_cast<UINT>(logoPixels_.size()), logoPixels_.data()))) {
        logoW_ = w;
        logoH_ = h;
    } else {
        logoPixels_.clear();
    }
}

void WorkbenchWindow::ApplyWindowBackdrop() {
    if (!hwnd_) return;
    const ThemePalette& th = ActiveTheme();

    const BOOL darkMode = th.isLight ? FALSE : TRUE;
    DwmSetWindowAttribute(hwnd_, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));

    // Full-bleed crisp edges in fullscreen; rounded corners when floating windowed.
    const DWORD cornerPref = isFullscreen_ ? 1u /* DWMWCP_DONOTROUND */ : 2u /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));

    MARGINS m{0, 0, 0, 0};
    DwmExtendFrameIntoClientArea(hwnd_, &m);
    const DWORD backdrop = 1u /* DWMSBT_NONE */;
    DwmSetWindowAttribute(hwnd_, 38 /* DWMWA_SYSTEMBACKDROP_TYPE */, &backdrop, sizeof(backdrop));

    if (th.isLiquidGlass) {
        if (!excludeFromCaptureActive_) {
            SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE);
            excludeFromCaptureActive_ = true;
            if (IsWindowVisible(hwnd_)) {
                DwmFlush();
            }
        }
        uiLayerDirty_ = true;
        if (IsWindowVisible(hwnd_) && glassRenderer_.IsReady()) {
            glassRenderer_.SetCapturePaused(false);
            if (!glassRenderer_.HasBackdrop()) {
                glassRenderer_.CaptureBackdropSync(hwnd_);
            }
            glassRenderer_.StartLiveCapture(hwnd_);
            glassRenderer_.RequestAsyncCapture();
        }
    } else {
        if (excludeFromCaptureActive_) {
            SetWindowDisplayAffinity(hwnd_, WDA_NONE);
            excludeFromCaptureActive_ = false;
        }
        glassRenderer_.DeactivateGlassMode();
        uiLayerDirty_ = true;
    }
}

RECT WorkbenchWindow::CalcTargetBounds(bool fullscreen, bool useCursorMonitor) const {
    HMONITOR hMon = nullptr;
    if (useCursorMonitor) {
        POINT pt{};
        GetCursorPos(&pt);
        hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    } else if (hwnd_) {
        hMon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
    }
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT workArea{};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    }

    int x = workArea.left;
    int y = workArea.top;
    int w = std::max<LONG>(640, workArea.right - workArea.left);
    int h = std::max<LONG>(480, workArea.bottom - workArea.top);

    if (!fullscreen) {
        const float scale = GetDpiScale();
        const int maxW = std::max(640, w - 40);
        const int maxH = std::max(480, h - 40);
        w = std::min(maxW, static_cast<int>(std::lround(windowedW_ * scale)));
        h = std::min(maxH, static_cast<int>(std::lround(windowedH_ * scale)));
        x = workArea.left + ((workArea.right - workArea.left) - w) / 2;
        y = workArea.top  + ((workArea.bottom - workArea.top) - h) / 2;
    }

    return RECT{x, y, x + w, y + h};
}

void WorkbenchWindow::ApplyWindowBounds(bool fullscreen, bool useCursorMonitor) {
    if (!hwnd_) return;
    StopBoundsAnimation();
    isFullscreen_ = fullscreen;

    const RECT target = CalcTargetBounds(fullscreen, useCursorMonitor);
    const int x = target.left;
    const int y = target.top;
    const int w = target.right - target.left;
    const int h = target.bottom - target.top;

    dragWinX_ = x;
    dragWinY_ = y;
    scrollY_ = 0.0f;
    layoutDirty_ = true;
    uiLayerDirty_ = true;

    const DWORD cornerPref = isFullscreen_ ? 1u /* DWMWCP_DONOTROUND */ : 2u /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    SetWindowPos(hwnd_, nullptr, x, y, w, h, SWP_NOZORDER | SWP_NOACTIVATE);
    if (glassRenderer_.IsReady()) {
        glassRenderer_.Resize(static_cast<UINT>(w), static_cast<UINT>(h), GetDpiScale() * 96.0f);
    }
}

void WorkbenchWindow::StopBoundsAnimation() {
    boundsAnimating_ = false;
}

void WorkbenchWindow::RunBoundsAnimation(bool targetFullscreen, bool useCursorMonitor) {
    if (!hwnd_ || boundsAnimating_) return;

    RECT startRc{};
    GetWindowRect(hwnd_, &startRc);
    const RECT targetRc = CalcTargetBounds(targetFullscreen, useCursorMonitor);
    const int startW  = std::max<LONG>(320, startRc.right  - startRc.left);
    const int startH  = std::max<LONG>(240, startRc.bottom - startRc.top);
    const int targetW = std::max<LONG>(320, targetRc.right  - targetRc.left);
    const int targetH = std::max<LONG>(240, targetRc.bottom - targetRc.top);

    isFullscreen_ = targetFullscreen;
    scrollY_ = 0.0f;

    if (startRc.left == targetRc.left && startRc.top == targetRc.top &&
        startW == targetW && startH == targetH) {
        ApplyWindowBounds(targetFullscreen, useCursorMonitor);
        return;
    }

    boundsAnimating_ = true;
    const ThemePalette& th = ActiveTheme();
    const float scale = GetDpiScale();
    const float dpi   = scale * 96.0f;

    // Keep smooth rounded corners during the morph; switch to full-bleed square at fullscreen arrival.
    const DWORD roundPref = 2u /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd_, 33, &roundPref, sizeof(roundPref));

    if (th.isLiquidGlass && glassRenderer_.IsReady()) {
        glassRenderer_.SetCapturePaused(true);
    }

    // Zero-ResizeBuffers VSync morph:
    // - Expanding (Windowed -> Fullscreen): resize SwapChain ONCE upfront to targetW x targetH & render UI ONCE,
    //   then let DXGI_SCALING_STRETCH + DWM hardware-scale smoothly on every native VSync (120/144/240 FPS)!
    // - Shrinking (Fullscreen -> Windowed): keep crisp fullscreen SwapChain during morph (zero realloc!),
    //   then resize ONCE on arrival for razor-sharp final windowed frame!
    const bool expanding = (targetW > startW || targetH > startH);
    if (expanding && glassRenderer_.IsReady()) {
        glassRenderer_.Resize(static_cast<UINT>(targetW), static_cast<UINT>(targetH), dpi);
        const float wDip = static_cast<float>(targetW) / scale;
        const float hDip = static_cast<float>(targetH) / scale;
        layoutDirty_ = true;
        if (th.isLiquidGlass) {
            if (auto* d2d = glassRenderer_.PrepareUILayerContext(dpi)) {
                RenderToRenderTarget(d2d, wDip, hDip, true, true);
                uiLayerDirty_ = false;
            }
            const auto& cards = CollectGlassCards(wDip, hDip);
            glassRenderer_.RenderGlassBackground(th, scale, startRc.left, startRc.top, mouseXpx_, mouseYpx_, cards, false);
            glassRenderer_.CompositeUILayer(dpi);
            glassRenderer_.Present();
        } else {
            if (auto* d2d = glassRenderer_.PrepareBackbufferContext(dpi)) {
                RenderToRenderTarget(d2d, wDip, hDip, false, false);
                uiLayerDirty_ = false;
                glassRenderer_.Present();
            }
        }
    }

    auto lerpInt = [](LONG a, LONG b, double e) -> int {
        return static_cast<int>(std::lround(static_cast<double>(a) + (static_cast<double>(b) - static_cast<double>(a)) * e));
    };

    LARGE_INTEGER startQpc{}, nowQpc{};
    QueryPerformanceCounter(&startQpc);
    int lastL = startRc.left, lastT = startRc.top, lastW = startW, lastH = startH;

    // Paced directly by DwmFlush() for locked native monitor refresh rate (60/120/144/165/240 Hz) — zero SetTimer 64Hz cap!
    while (boundsAnimating_ && hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
        if (FAILED(DwmFlush())) {
            Sleep(4);
        }

        QueryPerformanceCounter(&nowQpc);
        const double elapsedMs = static_cast<double>(nowQpc.QuadPart - startQpc.QuadPart) * 1000.0 /
                                 static_cast<double>(qpcFreq_);
        const double t = std::clamp(elapsedMs / kBoundsAnimDurationMs, 0.0, 1.0);
        // Ease-out quintic: ultra-fluid Apple-like launch with silky deceleration.
        const double inv = 1.0 - t;
        const double e = 1.0 - inv * inv * inv * inv * inv;

        const int l  = (t >= 1.0) ? targetRc.left   : lerpInt(startRc.left,   targetRc.left,   e);
        const int tp = (t >= 1.0) ? targetRc.top    : lerpInt(startRc.top,    targetRc.top,    e);
        const int r  = (t >= 1.0) ? targetRc.right  : lerpInt(startRc.right,  targetRc.right,  e);
        const int bt = (t >= 1.0) ? targetRc.bottom : lerpInt(startRc.bottom, targetRc.bottom, e);
        const int w  = std::max(320, r - l);
        const int h  = std::max(240, bt - tp);

        if (l != lastL || tp != lastT || w != lastW || h != lastH) {
            lastL = l; lastT = tp; lastW = w; lastH = h;
            dragWinX_ = l;
            dragWinY_ = tp;
            SetWindowPos(hwnd_, nullptr, l, tp, w, h,
                         SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
            if (th.isLiquidGlass && glassRenderer_.IsReady() && glassRenderer_.HasBackdrop()) {
                glassRenderer_.RenderGlassBackground(th, scale, l, tp, mouseXpx_, mouseYpx_,
                                                     cachedGlassCards_, false);
                glassRenderer_.CompositeUILayer(dpi);
                glassRenderer_.Present();
            }
        }

        if (t >= 1.0) {
            break;
        }

        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                boundsAnimating_ = false;
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    boundsAnimating_ = false;
    if (!hwnd_ || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
        return;
    }

    // Final exact snap: apply corner style, resize SwapChain once (if shrunk), render crisp final frame!
    dragWinX_ = targetRc.left;
    dragWinY_ = targetRc.top;
    const DWORD cornerPref = isFullscreen_ ? 1u /* DWMWCP_DONOTROUND */ : 2u /* DWMWCP_ROUND */;
    DwmSetWindowAttribute(hwnd_, 33, &cornerPref, sizeof(cornerPref));
    SetWindowPos(hwnd_, nullptr, targetRc.left, targetRc.top, targetW, targetH,
                 SWP_NOZORDER | SWP_NOACTIVATE | SWP_NOREDRAW);
    if (glassRenderer_.IsReady()) {
        glassRenderer_.Resize(static_cast<UINT>(targetW), static_cast<UINT>(targetH), dpi);
        if (th.isLiquidGlass) {
            glassRenderer_.SetCapturePaused(false);
            glassRenderer_.RequestAsyncCapture();
        }
    }
    layoutDirty_ = true;
    uiLayerDirty_ = true;
    OnPaint();
}

void WorkbenchWindow::SetFullscreen(bool fullscreen, bool useCursorMonitor, bool animate) {
    state_.workbenchFullscreen.store(fullscreen, std::memory_order_release);
    SaveConfig(state_);
    if (animate && hwnd_ && IsWindowVisible(hwnd_) && !IsIconic(hwnd_)) {
        RunBoundsAnimation(fullscreen, useCursorMonitor);
    } else {
        ApplyWindowBounds(fullscreen, useCursorMonitor);
        if (hwnd_ && IsWindowVisible(hwnd_)) {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

bool WorkbenchWindow::Initialize(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);
    qpcFreq_ = std::max<int64_t>(1, freq.QuadPart);
    LoadEmbeddedLogo(hInstance);

    hCursorArrow_ = LoadCursorW(nullptr, IDC_ARROW);
    hCursorHand_  = LoadCursorW(nullptr, IDC_HAND);

    const UINT dpi = GetDpiForSystem();
    hIconBig_ = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetricsForDpi(SM_CXICON, dpi), GetSystemMetricsForDpi(SM_CYICON, dpi), LR_DEFAULTCOLOR));
    hIconSmall_ = static_cast<HICON>(LoadImageW(
        hInstance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetricsForDpi(SM_CXSMICON, dpi), GetSystemMetricsForDpi(SM_CYSMICON, dpi), LR_DEFAULTCOLOR));

    DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())
    );

    if (dwriteFactory_) {
        auto makeFmt = [&](const wchar_t* family, DWRITE_FONT_WEIGHT weight, float size,
                           DWRITE_TEXT_ALIGNMENT align, Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) {
            dwriteFactory_->CreateTextFormat(
                family, nullptr, weight, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                size, L"zh-CN", &out
            );
            if (out) {
                out->SetTextAlignment(align);
                out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            }
        };
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_BOLD,      16.5f, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBrand_);
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_BOLD,      20.0f, DWRITE_TEXT_ALIGNMENT_LEADING, fmtPageTitle_);
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 14.5f, DWRITE_TEXT_ALIGNMENT_LEADING, fmtCardTitle_);
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_NORMAL,    12.8f, DWRITE_TEXT_ALIGNMENT_LEADING, fmtLabel_);
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_NORMAL,    11.4f, DWRITE_TEXT_ALIGNMENT_LEADING, fmtSmall_);
        makeFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.0f, DWRITE_TEXT_ALIGNMENT_CENTER,  fmtBtn_);
        makeFmt(L"Consolas",           DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.4f, DWRITE_TEXT_ALIGNMENT_CENTER,  fmtMono_);
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hIcon = hIconBig_;
    wc.hIconSm = hIconSmall_;
    wc.hCursor = hCursorArrow_;
    wc.lpszClassName = kWorkbenchClassName;
    RegisterClassExW(&wc);

    isFullscreen_ = state_.workbenchFullscreen.load(std::memory_order_relaxed);
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const int initW = std::max<LONG>(640, workArea.right - workArea.left);
    const int initH = std::max<LONG>(480, workArea.bottom - workArea.top);

    // WS_CAPTION + WM_NCCALCSIZE(0) keeps the window 100% custom borderless while unlocking
    // native Windows 10/11 DWM smooth minimize-to-taskbar & restore-from-taskbar animations!
    hwnd_ = CreateWindowExW(
        WS_EX_APPWINDOW,
        kWorkbenchClassName,
        L"SilkMark 工作台",
        WS_POPUP | WS_CAPTION | WS_MINIMIZEBOX | WS_SYSMENU,
        workArea.left, workArea.top, initW, initH,
        nullptr, nullptr, hInstance, nullptr
    );
    if (!hwnd_) return false;

    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    ApplyWindowBounds(isFullscreen_, false);
    ApplyWindowBackdrop();

    autoStartCached_ = cb_.isAutoStart ? cb_.isAutoStart() : false;
    snapCfg_ = silk::snap::LoadSnapConfig();
    InitSmartClickerDefaults();
    ShowWindow(hwnd_, SW_HIDE);
    return true;
}

void WorkbenchWindow::Shutdown() {
    ShutdownSmartClickerEngines();
    CancelRecording();
    ReleaseRenderTarget();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    if (hIconBig_)   { DestroyIcon(hIconBig_);   hIconBig_ = nullptr; }
    if (hIconSmall_) { DestroyIcon(hIconSmall_); hIconSmall_ = nullptr; }
    logoPixels_.clear();
    logoPixels_.shrink_to_fit();
    fmtMono_.Reset();
    fmtBtn_.Reset();
    fmtSmall_.Reset();
    fmtLabel_.Reset();
    fmtCardTitle_.Reset();
    fmtPageTitle_.Reset();
    fmtBrand_.Reset();
    dwriteFactory_.Reset();
}

void WorkbenchWindow::ReleaseRenderTarget() {
    scratchBrush_.Reset();
    scratchBrushOwner_ = nullptr;
    logoBitmap_.Reset();
    logoBitmapOwner_ = nullptr;
    visionPreviewBmp_.Reset();
    visionPreviewBmpOwner_ = nullptr;
    uploadedPreviewGen_ = 0;
    glassRenderer_.Shutdown();
}

void WorkbenchWindow::OnMinimizedToTaskbar() {
    StopBoundsAnimation();
    CancelRecording();
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    isDraggingWindow_ = false;
    pendingDetachDrag_ = false;
    mouseTracking_ = false;
    draggingSlider_ = ControlId::None;
    hoveredId_ = ControlId::None;
    wasMinimizedToTaskbar_ = true;
    // Keep SwapChain intact so Windows DWM plays silky minimize/restore animations & live taskbar preview,
    // while pausing the async capture thread (INFINITE sleep -> 0% CPU!).
    if (glassRenderer_.IsReady()) {
        glassRenderer_.SetCapturePaused(true);
    }
}

void WorkbenchWindow::Show() {
    if (!hwnd_) return;
    StopBoundsAnimation();
    wasMinimizedToTaskbar_ = false;
    isFullscreen_ = state_.workbenchFullscreen.load(std::memory_order_relaxed);
    if (IsIconic(hwnd_)) {
        ShowWindow(hwnd_, SW_RESTORE);
    }
    ApplyWindowBounds(isFullscreen_, true);

    autoStartCached_ = cb_.isAutoStart ? cb_.isAutoStart() : false;
    snapCfg_ = silk::snap::LoadSnapConfig();
    uiLayerDirty_ = true;
    layoutDirty_ = true;
    ApplyWindowBackdrop();
    ShowWindow(hwnd_, SW_SHOWNORMAL);
    if (ActiveTheme().isLiquidGlass && glassRenderer_.IsReady()) {
        glassRenderer_.SetCapturePaused(false);
        glassRenderer_.CaptureBackdropSync(hwnd_);
        glassRenderer_.StartLiveCapture(hwnd_);
    }
    SetForegroundWindow(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::BringToFront() {
    if (!hwnd_) return;
    if (!IsWindowVisible(hwnd_) || IsIconic(hwnd_)) {
        Show();
        return;
    }
    SetForegroundWindow(hwnd_);
}

void WorkbenchWindow::HideToTray() {
    if (!hwnd_) return;
    StopBoundsAnimation();
    wasMinimizedToTaskbar_ = false;
    if (excludeFromCaptureActive_) {
        SetWindowDisplayAffinity(hwnd_, WDA_NONE);
        excludeFromCaptureActive_ = false;
    }
    CancelRecording();
    if (GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    isDraggingWindow_ = false;
    pendingDetachDrag_ = false;
    mouseTracking_ = false;
    draggingSlider_ = ControlId::None;
    hoveredId_ = ControlId::None;
    ShowWindow(hwnd_, SW_HIDE);
    ReleaseRenderTarget();
}

void WorkbenchWindow::Refresh() {
    autoStartCached_ = cb_.isAutoStart ? cb_.isAutoStart() : false;
    snapCfg_ = silk::snap::LoadSnapConfig();
    uiLayerDirty_ = true;
    if (hwnd_ && IsWindowVisible(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

bool WorkbenchWindow::IsVisible() const {
    return hwnd_ && IsWindowVisible(hwnd_);
}

// === LIVE SHORTCUT RECORDING ===
void WorkbenchWindow::BeginRecording(int slot) {
    if (slot < 0 || slot >= SLOT_COUNT) return;
    recordingSlot_ = slot;
    recordingPeakMods_ = 0;
    uiLayerDirty_ = true;
    state_.recordingShortcut.store(true, std::memory_order_release);
    if (cb_.onRecordingChanged) cb_.onRecordingChanged(true);
    if (hwnd_) {
        SetFocus(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void WorkbenchWindow::CancelRecording() {
    if (recordingSlot_ < 0) return;
    recordingSlot_ = -1;
    recordingPeakMods_ = 0;
    uiLayerDirty_ = true;
    state_.recordingShortcut.store(false, std::memory_order_release);
    if (cb_.onRecordingChanged) cb_.onRecordingChanged(false);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::CommitZoomMods(uint32_t mods) {
    if (mods == 0) return;
    state_.zoomMods.store(mods, std::memory_order_release);
    SaveConfig(state_);
    recordingSlot_ = -1;
    recordingPeakMods_ = 0;
    uiLayerDirty_ = true;
    state_.recordingShortcut.store(false, std::memory_order_release);
    if (cb_.onRecordingChanged) cb_.onRecordingChanged(false);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::CommitRecordedBinding(uint32_t mods, uint32_t vk) {
    if (recordingSlot_ < 0 || vk == 0) return;
    const uint64_t packed = PackBinding(mods, vk);
    switch (recordingSlot_) {
    case SLOT_ZOOM_RESET:  state_.bindZoomReset.store(packed, std::memory_order_release);  break;
    case SLOT_TOGGLE_MODE: state_.bindToggleMode.store(packed, std::memory_order_release); break;
    case SLOT_DRAW_BTN:    state_.bindDrawBtn.store(packed, std::memory_order_release);    break;
    case SLOT_ERASER_BTN:  state_.bindEraserBtn.store(packed, std::memory_order_release);  break;
    case SLOT_CLEAR_LINES: state_.bindClearLines.store(packed, std::memory_order_release); break;
    case SLOT_SCREENSHOT:  state_.bindScreenshot.store(packed, std::memory_order_release); break;
    default: break;
    }
    SaveConfig(state_);
    recordingSlot_ = -1;
    recordingPeakMods_ = 0;
    uiLayerDirty_ = true;
    state_.recordingShortcut.store(false, std::memory_order_release);
    if (cb_.onRecordingChanged) cb_.onRecordingChanged(false);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void WorkbenchWindow::HandleRecordKeyDown(uint32_t vk) {
    if (recordingSlot_ < 0) return;
    const uint32_t curMods = GetCurrentModMask();
    if (vk == VK_ESCAPE && curMods == 0) {
        CancelRecording();
        return;
    }
    if (recordingSlot_ == SLOT_ZOOM_MODS) {
        recordingPeakMods_ |= curMods;
        uiLayerDirty_ = true;
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    if (IsModifierVk(vk)) {
        uiLayerDirty_ = true;
        if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }
    CommitRecordedBinding(curMods, vk);
}

void WorkbenchWindow::HandleRecordKeyUp(uint32_t vk) {
    if (recordingSlot_ < 0) return;
    if (recordingSlot_ == SLOT_ZOOM_MODS) {
        const uint32_t curMods = GetCurrentModMask();
        if (curMods == 0 && recordingPeakMods_ != 0) {
            CommitZoomMods(recordingPeakMods_);
        } else if (hwnd_) {
            uiLayerDirty_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
        return;
    }
    if (IsModifierVk(vk) && hwnd_) {
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void WorkbenchWindow::HandleRecordMouseBtn(uint32_t mvk) {
    if (recordingSlot_ < 0 || !IsMouseVk(mvk)) return;
    if (recordingSlot_ == SLOT_ZOOM_MODS) return;
    const uint32_t curMods = GetCurrentModMask();
    CommitRecordedBinding(curMods, mvk);
}

// === UNIFIED LAYOUT, SCROLL CLAMPING & GLASS CARD CACHE ===
void WorkbenchWindow::EnsureLayout(float w, float h) {
    if (!layoutDirty_ && layoutPage_ == activePage_ &&
        std::fabs(layoutW_ - w) < 0.01f && std::fabs(layoutH_ - h) < 0.01f &&
        std::fabs(layoutScrollY_ - scrollY_) < 0.01f) {
        return;
    }

    const CanvasFrame f = CalcCanvasFrame(w, h);
    float totalBottom = f.contentTop + 400.0f;
    if (activePage_ == 0) {
        totalBottom = CalcGeneralMetrics(f).totalBottom;
    } else if (activePage_ == 1) {
        totalBottom = f.contentTop + 478.0f;
    } else if (activePage_ == 2) {
        totalBottom = f.contentTop + 560.0f;
    } else if (activePage_ == 3) {
        totalBottom = CalcSnapMetrics(f).totalBottom;
    } else if (activePage_ == 4) {
        totalBottom = CalcThemesMetrics(f).totalBottom;
    } else {
        totalBottom = CalcShortcutsMetrics(f).totalBottom;
    }
    maxScrollY_ = std::max(0.0f, totalBottom - f.viewBottom);
    scrollY_    = std::clamp(scrollY_, 0.0f, maxScrollY_);

    layoutDirty_   = false;
    layoutW_       = w;
    layoutH_       = h;
    layoutPage_    = activePage_;
    layoutScrollY_ = scrollY_;

    hitRects_.clear();
    cachedGlassCards_.clear();

    // 1. Fixed Titlebar Controls (standard Windows order: [—] [❐/□] [×]).
    hitRects_.push_back({ControlId::BtnClose,            D2D1::RectF(w - 46.0f,  15.0f, w - 16.0f,  45.0f)});
    hitRects_.push_back({ControlId::BtnToggleFullscreen, D2D1::RectF(w - 82.0f,  15.0f, w - 52.0f,  45.0f)});
    hitRects_.push_back({ControlId::BtnMinimize,         D2D1::RectF(w - 118.0f, 15.0f, w - 88.0f,  45.0f)});
    hitRects_.push_back({ControlId::BtnQuickCapture,     D2D1::RectF(w - 246.0f, 15.0f, w - 128.0f, 45.0f)});

    // 2. Fixed Left Extensible 2-Group Sidebar Glass Dock & Nav Items.
    cachedGlassCards_.push_back({f.sidebarRect.left, f.sidebarRect.top, f.sidebarRect.right, f.sidebarRect.bottom, 14.0f});
    {
        const float navL = f.sidebarRect.left + 12.0f;
        const float navR = f.sidebarRect.right - 12.0f;
        const float navH = 48.0f;
        const float navGap = 6.0f;
        // Group 1: 核心能力 (Pages 0..2)
        const float grp1Start = f.sidebarRect.top + 34.0f;
        hitRects_.push_back({ControlId::TabGeneral,      D2D1::RectF(navL, grp1Start + 0.0f * (navH + navGap), navR, grp1Start + 0.0f * (navH + navGap) + navH)});
        hitRects_.push_back({ControlId::TabCaptureHub,   D2D1::RectF(navL, grp1Start + 1.0f * (navH + navGap), navR, grp1Start + 1.0f * (navH + navGap) + navH)});
        hitRects_.push_back({ControlId::TabSmartClicker, D2D1::RectF(navL, grp1Start + 2.0f * (navH + navGap), navR, grp1Start + 2.0f * (navH + navGap) + navH)});
        // Group 2: 全局配置 (Pages 3..5)
        const float grp2Start = f.sidebarRect.top + 232.0f;
        hitRects_.push_back({ControlId::TabAiEngine,     D2D1::RectF(navL, grp2Start + 0.0f * (navH + navGap), navR, grp2Start + 0.0f * (navH + navGap) + navH)});
        hitRects_.push_back({ControlId::TabThemes,       D2D1::RectF(navL, grp2Start + 1.0f * (navH + navGap), navR, grp2Start + 1.0f * (navH + navGap) + navH)});
        hitRects_.push_back({ControlId::TabShortcuts,    D2D1::RectF(navL, grp2Start + 2.0f * (navH + navGap), navR, grp2Start + 2.0f * (navH + navGap) + navH)});
    }

    // Helper: shift scrollable content rect into viewport screen coordinates & clip to [viewTop, viewBottom].
    auto addScrolledHit = [&](ControlId id, D2D1_RECT_F r) {
        r.top    -= scrollY_;
        r.bottom -= scrollY_;
        if (r.bottom <= f.viewTop || r.top >= f.viewBottom) return;
        r.top    = std::max(r.top, f.viewTop);
        r.bottom = std::min(r.bottom, f.viewBottom);
        hitRects_.push_back({id, r});
    };
    auto addScrolledGlassCard = [&](float l, float t, float r, float b, float rad) {
        t -= scrollY_;
        b -= scrollY_;
        if (b <= f.viewTop + 2.0f || t >= f.viewBottom - 2.0f) return;
        cachedGlassCards_.push_back({l, std::max(t, f.viewTop), r, std::min(b, f.viewBottom), rad});
    };

    // 3. Scrollable Main Canvas Controls & HLSL Glass Cards (Pages 0..5).
    if (activePage_ == 0) {
        // PAGE 0: 屏幕演示 (Row 1: 丝滑缩放 + 屏幕标注 | Row 2: 鼠标聚光灯 + 按键回显 | Row 3: 实时隐私打码块 + 任意窗口幽灵穿透)
        const GeneralMetrics m = CalcGeneralMetrics(f);
        addScrolledGlassCard(m.leftX,  m.row1Y, m.leftX  + m.colW, m.row1Y + m.row1H, 14.0f);
        addScrolledGlassCard(m.rightX, m.row1Y, m.rightX + m.colW, m.row1Y + m.row1H, 14.0f);
        addScrolledGlassCard(m.leftX,  m.row2Y, m.leftX  + m.colW, m.row2Y + m.row2H, 14.0f);
        addScrolledGlassCard(m.rightX, m.row2Y, m.rightX + m.colW, m.row2Y + m.row2H, 14.0f);
        addScrolledGlassCard(m.leftX,  m.row3Y, m.leftX  + m.colW, m.row3Y + m.row3H, 14.0f);
        addScrolledGlassCard(m.rightX, m.row3Y, m.rightX + m.colW, m.row3Y + m.row3H, 14.0f);

        // Header quick actions: Reset Zoom & Clear Lines
        addScrolledHit(ControlId::BtnResetZoom,  D2D1::RectF(f.contentX + f.contentW - 200.0f, m.headerY + 8.0f, f.contentX + f.contentW - 104.0f, m.headerY + 40.0f));
        addScrolledHit(ControlId::BtnClearLines, D2D1::RectF(f.contentX + f.contentW - 96.0f,  m.headerY + 8.0f, f.contentX + f.contentW,          m.headerY + 40.0f));

        // Card 1: Zoom controls
        {
            const float cx = m.leftX + 20.0f;
            const float cw = m.colW - 40.0f;
            const float segY = m.row1Y + 56.0f;
            const float halfSeg = (cw - 8.0f) * 0.5f;
            addScrolledHit(ControlId::SegModeFixed,  D2D1::RectF(cx, segY, cx + halfSeg, segY + 38.0f));
            addScrolledHit(ControlId::SegModeFollow, D2D1::RectF(cx + halfSeg + 8.0f, segY, cx + cw, segY + 38.0f));

            sliderZoomTrack_ = D2D1::RectF(cx, m.row1Y + 136.0f, cx + cw, m.row1Y + 143.0f);
            addScrolledHit(ControlId::SliderZoomSpeed, D2D1::RectF(cx - 4.0f, m.row1Y + 122.0f, cx + cw + 4.0f, m.row1Y + 156.0f));

            const float togY = m.row1Y + 176.0f;
            addScrolledHit(ControlId::ToggleFixedClip, D2D1::RectF(cx + cw - 46.0f, togY, cx + cw, togY + 24.0f));
        }

        // Card 2: Annotation controls
        {
            const float cx = m.rightX + 20.0f;
            const float cw = m.colW - 40.0f;
            const float swY = m.row1Y + 60.0f;
            for (int i = 0; i < kColorPresetCount; ++i) {
                float sx = cx + static_cast<float>(i) * 36.0f;
                addScrolledHit(
                    static_cast<ControlId>(static_cast<int>(ControlId::SwatchColor0) + i),
                    D2D1::RectF(sx, swY, sx + 26.0f, swY + 26.0f)
                );
            }
            previewCurveBox_ = D2D1::RectF(cx + 190.0f, m.row1Y + 54.0f, cx + cw, m.row1Y + 94.0f);

            sliderWidthTrack_ = D2D1::RectF(cx, m.row1Y + 132.0f, cx + cw, m.row1Y + 139.0f);
            addScrolledHit(ControlId::SliderStrokeWidth, D2D1::RectF(cx - 4.0f, m.row1Y + 118.0f, cx + cw + 4.0f, m.row1Y + 152.0f));

            const float halfSeg = (cw - 8.0f) * 0.5f;
            const float modeRowY = m.row1Y + 156.0f;
            addScrolledHit(ControlId::ToggleLaserMode,  D2D1::RectF(cx, modeRowY, cx + halfSeg, modeRowY + 30.0f));
            addScrolledHit(ControlId::ToggleSmartShape, D2D1::RectF(cx + halfSeg + 8.0f, modeRowY, cx + cw, modeRowY + 30.0f));

            const float btnY = m.row1Y + 196.0f;
            addScrolledHit(ControlId::SegBtnX2, D2D1::RectF(cx, btnY, cx + halfSeg, btnY + 36.0f));
            addScrolledHit(ControlId::SegBtnX1, D2D1::RectF(cx + halfSeg + 8.0f, btnY, cx + cw, btnY + 36.0f));
        }

        // Row 2 (Card 3: 鼠标聚光灯 | Card 4: 按键实时回显)
        LayoutPresenterCardsInGeneral(f, m);
    } else if (activePage_ == 1) {
        // PAGE 1: 截屏与贴图
        const float capBottom = LayoutCaptureHubPage(f);
        maxScrollY_ = std::max(0.0f, capBottom - f.viewBottom);
        if (scrollY_ > maxScrollY_) {
            scrollY_ = maxScrollY_;
            layoutScrollY_ = scrollY_;
        }
    } else if (activePage_ == 2) {
        // PAGE 2: 智点 AI
        const float clkBottom = LayoutSmartClickerPage(f);
        maxScrollY_ = std::max(0.0f, clkBottom - f.viewBottom);
        if (scrollY_ > maxScrollY_) {
            scrollY_ = maxScrollY_;
            layoutScrollY_ = scrollY_;
        }
    } else if (activePage_ == 3) {
        // PAGE 3: AI 引擎 (Unified DeepSeek/OpenAI API Hub)
        const SnapMetrics m = CalcSnapMetrics(f);
        addScrolledGlassCard(m.leftX,  m.cardY, m.leftX  + m.colW, m.cardY + m.cardH, 14.0f);
        addScrolledGlassCard(m.rightX, m.cardY, m.rightX + m.colW, m.cardY + m.cardH, 14.0f);

        {
            const float cx = m.leftX + 20.0f;
            const float cw = m.colW - 40.0f;
            const float togY = m.cardY + 234.0f;
            addScrolledHit(ControlId::ToggleSnapThinking, D2D1::RectF(cx + cw - 46.0f, togY, cx + cw, togY + 24.0f));
            const float btnY = m.cardY + m.cardH - 58.0f;
            addScrolledHit(ControlId::BtnSnapApiConfig, D2D1::RectF(cx, btnY, cx + cw, btnY + 38.0f));
        }
        {
            const float cx = m.rightX + 20.0f;
            const float cw = m.colW - 40.0f;
            const float btnY = m.cardY + m.cardH - 58.0f;
            const float halfW = (cw - 12.0f) * 0.5f;
            addScrolledHit(ControlId::BtnAiJumpCapture, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f));
            addScrolledHit(ControlId::BtnAiJumpClicker, D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f));
        }
    } else if (activePage_ == 4) {
        // PAGE 4: 外观与皮肤 (6 Global Themes + 4 Interactive Per-Widget Visual Preview Cards)
        const ThemesMetrics m = CalcThemesMetrics(f);
        for (int i = 0; i < kThemeCount; ++i) {
            const float cx = f.contentX + static_cast<float>(i % 3) * (m.cardW + kCardGap);
            const float cy = m.gridTop  + static_cast<float>(i / 3) * (m.cardH + kCardGap);
            addScrolledGlassCard(cx, cy, cx + m.cardW, cy + m.cardH, 14.0f);
            addScrolledHit(
                static_cast<ControlId>(static_cast<int>(ControlId::ThemeCard0) + i),
                D2D1::RectF(cx, cy, cx + m.cardW, cy + m.cardH)
            );
        }

        // Section 2 header inline toggle: Global Toast Enable switch
        addScrolledHit(ControlId::ToggleToast,
                       D2D1::RectF(f.contentX + f.contentW - 46.0f, m.barY + 10.0f, f.contentX + f.contentW, m.barY + 34.0f));

        // 2x2 Per-Widget Visual Preview Cards
        const float compTop  = m.barY + kThemeCompHdrH;
        const float compColW = (f.contentW - kCardGap) * 0.5f;
        const ControlId previewBtns[4] = {
            ControlId::BtnPreviewPopup,
            ControlId::BtnPreviewToast,
            ControlId::BtnPreviewCapture,
            ControlId::BtnPreviewKeycast,
        };
        const ControlId baseIds[4] = {
            ControlId::WidgetPopupThemeFollow,
            ControlId::WidgetToastThemeFollow,
            ControlId::WidgetCaptureThemeFollow,
            ControlId::WidgetPresenterThemeFollow,
        };
        for (int wIdx = 0; wIdx < 4; ++wIdx) {
            const float cx = f.contentX + static_cast<float>(wIdx % 2) * (compColW + kCardGap);
            const float cy = compTop    + static_cast<float>(wIdx / 2) * (kThemeCompCardH + kCardGap);
            addScrolledGlassCard(cx, cy, cx + compColW, cy + kThemeCompCardH, 14.0f);

            // Top-right live demo button
            addScrolledHit(previewBtns[wIdx], D2D1::RectF(cx + compColW - 94.0f, cy + 12.0f, cx + compColW - 14.0f, cy + 36.0f));

            // Bottom theme selector bar: [跟随全局] pill + 6 dual-tone theme swatch dots
            const float barTop = cy + 174.0f;
            addScrolledHit(baseIds[wIdx], D2D1::RectF(cx + 14.0f, barTop, cx + 80.0f, barTop + 26.0f));
            for (int t = 0; t < kThemeCount; ++t) {
                const float dx = cx + 88.0f + static_cast<float>(t) * 28.0f;
                addScrolledHit(
                    static_cast<ControlId>(static_cast<int>(baseIds[wIdx]) + 1 + t),
                    D2D1::RectF(dx, barTop + 1.0f, dx + 24.0f, barTop + 25.0f)
                );
            }
        }
    } else {
        // PAGE 5: 快捷键与系统 (7 Recordable Hotkeys + 6 Extension Hotkeys + System Behavior)
        const ShortcutsMetrics m = CalcShortcutsMetrics(f);
        const float extY = m.listBot + kScExtGap;
        const float sysY = extY + kScExtH + kScExtGap;
        addScrolledGlassCard(f.contentX, m.listTop, f.contentX + f.contentW, m.listBot,        14.0f);
        addScrolledGlassCard(f.contentX, extY,      f.contentX + f.contentW, extY + kScExtH,   14.0f);
        addScrolledGlassCard(f.contentX, sysY,      f.contentX + f.contentW, sysY + kScSysH,   14.0f);

        addScrolledHit(ControlId::BtnResetShortcuts, D2D1::RectF(f.contentX + f.contentW - 116.0f, m.headerY + 8.0f, f.contentX + f.contentW, m.headerY + 40.0f));
        for (int i = 0; i < SLOT_COUNT; ++i) {
            const float ry = m.listTop + static_cast<float>(i) * m.rowH;
            const float btnY = ry + (m.rowH - 34.0f) * 0.5f;
            addScrolledHit(
                static_cast<ControlId>(static_cast<int>(ControlId::KeySlot0) + i),
                D2D1::RectF(f.contentX + f.contentW - 20.0f - 216.0f, btnY, f.contentX + f.contentW - 20.0f, btnY + 34.0f)
            );
        }

        // Card 3: System & Startup toggles
        const float colGap = 28.0f;
        const float colW   = (f.contentW - 40.0f - colGap) * 0.5f;
        const float col1R  = f.contentX + 20.0f + colW;
        const float col2R  = f.contentX + f.contentW - 20.0f;
        const float togY   = sysY + 62.0f;
        addScrolledHit(ControlId::ToggleAutoStart,         D2D1::RectF(col1R - 46.0f, togY, col1R, togY + 24.0f));
        addScrolledHit(ControlId::ToggleDefaultFullscreen, D2D1::RectF(col2R - 46.0f, togY, col2R, togY + 24.0f));
    }

    // 4. Fixed Footer Buttons.
    const float fy = h - kFooterHeight + 11.0f;
    hitRects_.push_back({ControlId::BtnQuitApp, D2D1::RectF(w - 108.0f, fy, w - 20.0f, fy + 32.0f)});
}

WorkbenchWindow::ControlId WorkbenchWindow::HitTest(float xDip, float yDip) const {
    for (const auto& hr : hitRects_) {
        if (PointInRectF(xDip, yDip, hr.rect)) {
            return hr.id;
        }
    }
    return ControlId::None;
}

const std::vector<GlassCardDesc>& WorkbenchWindow::CollectGlassCards(float w, float h) {
    EnsureLayout(w, h);
    return cachedGlassCards_;
}

// === LIQUID GLASS & THEME DRAWING PRIMITIVES ===
void WorkbenchWindow::DrawGlassSurface(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float radius,
                                       const ThemePalette& th, D2D1_COLOR_F fillOverride, bool useFillOverride) {
    if (glassPassActive_ && th.isLiquidGlass && !useFillOverride) {
        return;
    }

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, radius, radius);
    rt->FillRoundedRectangle(rr, Solid(rt, useFillOverride ? fillOverride : ThemeRgb(th.cardRgb, th.cardAlpha)));

    if (th.isLiquidGlass) {
        D2D1_GRADIENT_STOP sheenStops[2] = {
            {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, th.isLight ? 0.55f : 0.14f)},
            {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.0f)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> sheenCol;
        rt->CreateGradientStopCollection(sheenStops, 2, &sheenCol);
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> sheenBr;
        rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({r.left, r.top}, {r.left, r.top + 30.0f}),
            sheenCol.Get(), &sheenBr
        );
        rt->FillRoundedRectangle(rr, sheenBr.Get());

        D2D1_GRADIENT_STOP rimStops[3] = {
            {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, th.isLight ? 0.95f : 0.42f)},
            {0.5f, D2D1::ColorF(0.65f, 0.85f, 1.0f, th.isLight ? 0.35f : 0.12f)},
            {1.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, th.isLight ? 0.72f : 0.26f)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> rimCol;
        rt->CreateGradientStopCollection(rimStops, 3, &rimCol);
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> rimBr;
        rt->CreateLinearGradientBrush(
            D2D1::LinearGradientBrushProperties({r.left, r.top}, {r.right, r.bottom}),
            rimCol.Get(), &rimBr
        );
        rt->DrawRoundedRectangle(rr, rimBr.Get(), 1.15f);
    } else {
        rt->DrawRoundedRectangle(rr, Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha)), 1.0f);
    }
}

void WorkbenchWindow::DrawCard(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view title,
                               std::wstring_view badgeText, D2D1_COLOR_F accent, const ThemePalette& th) {
    DrawGlassSurface(rt, r, 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);

    D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(r.left + 20.0f, r.top + 20.0f, r.left + 24.5f, r.top + 36.0f), 2.2f, 2.2f);
    rt->FillRoundedRectangle(pill, Solid(rt, accent));

    DrawTextStr(rt, title, fmtCardTitle_.Get(),
                D2D1::RectF(r.left + 34.0f, r.top + 15.0f, r.right - 136.0f, r.top + 41.0f),
                ThemeRgb(th.textPrimary));

    if (!badgeText.empty() && fmtMono_) {
        float estW = 24.0f;
        for (wchar_t ch : badgeText) {
            estW += (ch > 0x7F) ? 12.6f : 7.4f;
        }
        const float bw = std::clamp(estW, 66.0f, (r.right - r.left) * 0.50f);
        D2D1_RECT_F br = D2D1::RectF(r.right - 20.0f - bw, r.top + 17.0f, r.right - 20.0f, r.top + 39.0f);
        D2D1_ROUNDED_RECT brr = D2D1::RoundedRect(br, 6.5f, 6.5f);
        rt->FillRoundedRectangle(brr, Solid(rt, D2D1::ColorF(accent.r, accent.g, accent.b, th.isLight ? 0.12f : 0.16f)));
        rt->DrawRoundedRectangle(brr, Solid(rt, D2D1::ColorF(accent.r, accent.g, accent.b, th.isLight ? 0.32f : 0.34f)), 1.0f);
        DrawTextStr(rt, badgeText, fmtMono_.Get(), br, accent);
    }
}

void WorkbenchWindow::DrawToggle(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, bool on, bool hovered,
                                 D2D1_COLOR_F onColor, const ThemePalette& th) {
    const float h = r.bottom - r.top;
    const float rad = h * 0.5f;
    D2D1_COLOR_F offCol = th.isLight
        ? ThemeRgb(hovered ? 0x94A3B8 : 0xCBD5E1, 0.90f)
        : ThemeRgb(hovered ? 0x3A4760 : 0x262F42, th.isLiquidGlass ? 0.65f : 1.0f);
    D2D1_COLOR_F trackCol = on
        ? D2D1::ColorF(onColor.r, onColor.g, onColor.b, hovered ? 1.0f : 0.88f)
        : offCol;

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, rad, rad);
    rt->FillRoundedRectangle(rr, Solid(rt, trackCol));
    rt->DrawRoundedRectangle(rr, Solid(rt, D2D1::ColorF(1, 1, 1, on ? 0.25f : (th.isLight ? 0.50f : 0.14f))), 1.0f);

    const float thumbR = rad - 3.2f;
    const float thumbX = on ? (r.right - rad) : (r.left + rad);
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(thumbX, r.top + rad), thumbR, thumbR), Solid(rt, ThemeRgb(0xFFFFFF)));
}

void WorkbenchWindow::DrawSlider(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, float normVal, bool active,
                                 D2D1_COLOR_F accent, const ThemePalette& th) {
    normVal = std::clamp(normVal, 0.0f, 1.0f);
    const float h = r.bottom - r.top;
    const float rad = h * 0.5f;
    const float cy = (r.top + r.bottom) * 0.5f;
    const float fillX = r.left + (r.right - r.left) * normVal;

    rt->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), Solid(rt, ThemeRgb(th.trackRgb, th.trackAlpha)));
    if (fillX > r.left + 1.0f) {
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(r.left, r.top, fillX, r.bottom), rad, rad), Solid(rt, accent));
    }
    const float thumbR = active ? 8.5f : 7.5f;
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, cy), thumbR + 4.0f, thumbR + 4.0f),
                    Solid(rt, D2D1::ColorF(accent.r, accent.g, accent.b, active ? 0.35f : 0.18f)));
    rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, cy), thumbR, thumbR), Solid(rt, ThemeRgb(0xFFFFFF)));
    rt->DrawEllipse(D2D1::Ellipse(D2D1::Point2F(fillX, cy), thumbR, thumbR), Solid(rt, accent), 1.8f);
}

void WorkbenchWindow::DrawPillButton(ID2D1RenderTarget* rt, const D2D1_RECT_F& r, std::wstring_view label,
                                     bool hovered, bool primary, bool danger, D2D1_COLOR_F accent,
                                     const ThemePalette& th) {
    D2D1_COLOR_F bgCol{}, rimCol{}, txtCol{};
    if (primary) {
        float bgA = th.isLight ? (hovered ? 0.24f : 0.14f) : (hovered ? 0.34f : 0.22f);
        bgCol  = D2D1::ColorF(accent.r, accent.g, accent.b, bgA);
        rimCol = D2D1::ColorF(accent.r, accent.g, accent.b, hovered ? 0.80f : 0.52f);
        txtCol = th.isLight ? accent : ThemeRgb(0xF8FAFC);
    } else if (danger) {
        if (th.isLight) {
            bgCol  = ThemeRgb(hovered ? 0xFEE2E2 : th.btnRgb, hovered ? 0.92f : th.btnAlpha);
            rimCol = hovered ? ThemeRgb(0xEF4444, 0.55f) : ThemeRgb(th.borderRgb, th.borderAlpha);
            txtCol = hovered ? ThemeRgb(0xDC2626) : ThemeRgb(th.textMuted);
        } else {
            bgCol  = hovered ? ThemeRgb(0x3F1822, 0.88f) : ThemeRgb(th.btnRgb, th.btnAlpha);
            rimCol = hovered ? ThemeRgb(0xEF4444, 0.65f) : ThemeRgb(th.borderRgb, th.borderAlpha * 0.7f);
            txtCol = hovered ? ThemeRgb(0xFCA5A5) : ThemeRgb(th.textMuted);
        }
    } else {
        bgCol  = ThemeRgb(hovered ? th.btnHoverRgb : th.btnRgb, hovered ? th.btnHoverAlpha : th.btnAlpha);
        rimCol = ThemeRgb(th.borderRgb, hovered ? std::min(1.0f, th.borderAlpha * 1.4f) : th.borderAlpha * 0.8f);
        txtCol = ThemeRgb(hovered ? th.textPrimary : th.textMuted);
    }

    D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 9.0f, 9.0f);
    rt->FillRoundedRectangle(rr, Solid(rt, bgCol));
    rt->DrawRoundedRectangle(rr, Solid(rt, rimCol), 1.0f);
    DrawTextStr(rt, label, fmtBtn_.Get(), r, txtCol);
}

void WorkbenchWindow::DrawSegment(ID2D1RenderTarget* rt, const D2D1_RECT_F& leftR, const D2D1_RECT_F& rightR,
                                  std::wstring_view leftText, std::wstring_view rightText,
                                  bool rightSelected, ControlId hoveredId, ControlId leftId, ControlId rightId,
                                  D2D1_COLOR_F leftAccent, D2D1_COLOR_F rightAccent, const ThemePalette& th) {
    D2D1_RECT_F box = D2D1::RectF(leftR.left - 3.5f, leftR.top - 3.5f, rightR.right + 3.5f, rightR.bottom + 3.5f);
    rt->FillRoundedRectangle(D2D1::RoundedRect(box, 10.5f, 10.5f), Solid(rt, ThemeRgb(th.grooveRgb, th.grooveAlpha)));
    rt->DrawRoundedRectangle(D2D1::RoundedRect(box, 10.5f, 10.5f), Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha * 0.65f)), 1.0f);

    auto drawTab = [&](const D2D1_RECT_F& tr, std::wstring_view txt, bool selected, bool hov, D2D1_COLOR_F acc) {
        D2D1_COLOR_F bgCol{}, rimCol{}, fgCol{};
        if (selected) {
            bgCol  = D2D1::ColorF(acc.r, acc.g, acc.b, th.isLight ? 0.18f : 0.24f);
            rimCol = D2D1::ColorF(acc.r, acc.g, acc.b, th.isLight ? 0.55f : 0.65f);
            fgCol  = th.isLight ? acc : ThemeRgb(0xFFFFFF);
        } else {
            const float c = th.isLight ? 0.0f : 1.0f;
            bgCol  = D2D1::ColorF(c, c, c, hov ? 0.06f : 0.0f);
            fgCol  = ThemeRgb(hov ? th.textPrimary : th.textMuted);
        }
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(tr, 8.0f, 8.0f);
        if (selected || hov) {
            rt->FillRoundedRectangle(rr, Solid(rt, bgCol));
        }
        if (selected) {
            rt->DrawRoundedRectangle(rr, Solid(rt, rimCol), 1.0f);
        }
        DrawTextStr(rt, txt, fmtBtn_.Get(), tr, fgCol);
    };

    drawTab(leftR,  leftText,  !rightSelected, hoveredId == leftId,  leftAccent);
    drawTab(rightR, rightText, rightSelected,  hoveredId == rightId, rightAccent);
}

// === LEFT EXTENSIBLE 2-GROUP SIDEBAR ===
void WorkbenchWindow::DrawSidebar(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_RECT_F& sb = f.sidebarRect;
    DrawGlassSurface(rt, sb, 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);

    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F kPink    = ThemeRgb(0xEC4899);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);

    struct SideNav {
        ControlId id;
        int pageIdx;
        std::wstring_view title;
        std::wstring_view sub;
        D2D1_COLOR_F acc;
    };
    const SideNav coreItems[3] = {
        {ControlId::TabGeneral,      0, L"屏幕演示",   L"缩放 · 标注 · 聚光灯 · 按键", kBlue},
        {ControlId::TabCaptureHub,   1, L"截屏与贴图", L"捕获 · 贴图 · 识字 · 翻译",   kViolet},
        {ControlId::TabSmartClicker, 2, L"智点 AI",    L"连点 · 找字 · 流程 · 靶场",   kCyan},
    };
    const SideNav cfgItems[3] = {
        {ControlId::TabAiEngine,     3, L"AI 引擎",      L"API Key · 模型 · 服务共享",   kAmber},
        {ControlId::TabThemes,       4, L"外观与皮肤",   L"全局主题 · 弹窗与悬浮联动",   kGreen},
        {ControlId::TabShortcuts,    5, L"快捷键与系统", L"全量热键 · 自启 · 后台",     kPink},
    };

    const float navL = sb.left + 12.0f;
    const float navR = sb.right - 12.0f;
    const float navH = 48.0f;
    const float navGap = 6.0f;

    auto drawGroup = [&](std::wstring_view hdr, float hdrY, float startY, const SideNav items[3]) {
        DrawTextStr(rt, hdr, fmtSmall_.Get(), D2D1::RectF(sb.left + 16.0f, hdrY, sb.right - 16.0f, hdrY + 18.0f), cDim);
        for (int i = 0; i < 3; ++i) {
            const auto& it = items[i];
            const float ny = startY + static_cast<float>(i) * (navH + navGap);
            D2D1_RECT_F nr = D2D1::RectF(navL, ny, navR, ny + navH);
            D2D1_ROUNDED_RECT nrr = D2D1::RoundedRect(nr, 10.0f, 10.0f);
            const bool sel = (activePage_ == it.pageIdx);
            const bool hov = (hoveredId_ == it.id);

            if (sel) {
                rt->FillRoundedRectangle(nrr, Solid(rt, D2D1::ColorF(it.acc.r, it.acc.g, it.acc.b, th.isLight ? 0.16f : 0.22f)));
                rt->DrawRoundedRectangle(nrr, Solid(rt, D2D1::ColorF(it.acc.r, it.acc.g, it.acc.b, th.isLight ? 0.55f : 0.60f)), 1.0f);
                D2D1_ROUNDED_RECT bar = D2D1::RoundedRect(D2D1::RectF(nr.left + 6.0f, ny + 13.0f, nr.left + 9.5f, ny + navH - 13.0f), 1.8f, 1.8f);
                rt->FillRoundedRectangle(bar, Solid(rt, it.acc));
            } else if (hov) {
                const float c = th.isLight ? 0.0f : 1.0f;
                rt->FillRoundedRectangle(nrr, Solid(rt, D2D1::ColorF(c, c, c, 0.06f)));
            }

            DrawTextStr(rt, it.title, fmtCardTitle_.Get(),
                        D2D1::RectF(nr.left + 18.0f, ny + 4.0f, nr.right - 10.0f, ny + 25.0f),
                        sel ? (th.isLight ? it.acc : ThemeRgb(0xFFFFFF)) : (hov ? cPrimary : cMuted));
            DrawTextStr(rt, it.sub, fmtSmall_.Get(),
                        D2D1::RectF(nr.left + 18.0f, ny + 24.0f, nr.right - 10.0f, ny + 43.0f),
                        sel ? cMuted : cDim);
        }
    };

    drawGroup(L"核心能力", sb.top + 12.0f, sb.top + 34.0f, coreItems);
    rt->DrawLine({sb.left + 16.0f, sb.top + 200.0f}, {sb.right - 16.0f, sb.top + 200.0f},
                 Solid(rt, ThemeRgb(th.sepRgb, th.sepAlpha)), 1.0f);
    drawGroup(L"全局配置", sb.top + 210.0f, sb.top + 232.0f, cfgItems);

    // Bottom live status mini-card inside sidebar (if sidebar is tall enough to avoid overlap).
    const float sbH = sb.bottom - sb.top;
    if (sbH >= 516.0f) {
        D2D1_RECT_F stR = D2D1::RectF(sb.left + 12.0f, sb.bottom - 118.0f, sb.right - 12.0f, sb.bottom - 12.0f);
        D2D1_ROUNDED_RECT stRR = D2D1::RoundedRect(stR, 10.0f, 10.0f);
        rt->FillRoundedRectangle(stRR, Solid(rt, ThemeRgb(th.grooveRgb, th.grooveAlpha * 0.85f)));
        rt->DrawRoundedRectangle(stRR, Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha * 0.65f)), 1.0f);

        const bool follow = state_.panFollowMode.load(std::memory_order_relaxed);
        const int cIdx = std::clamp(state_.strokeColorIndex.load(std::memory_order_relaxed), 0, kColorPresetCount - 1);
        const float sw = state_.strokeWidth.load(std::memory_order_relaxed);
        const bool hasKey = !snapCfg_.apiKey.empty();
        wchar_t penBuf[48]{};
        swprintf_s(penBuf, L"画笔：%s · %.1fpx", kColorPresets[cIdx].name, sw);

        DrawTextStr(rt, L"全局状态", fmtSmall_.Get(), D2D1::RectF(stR.left + 12.0f, stR.top + 8.0f, stR.right - 12.0f, stR.top + 26.0f), cDim);

        rt->FillEllipse(D2D1::Ellipse({stR.left + 16.0f, stR.top + 40.0f}, 3.6f, 3.6f), Solid(rt, follow ? kGreen : kBlue));
        DrawTextStr(rt, follow ? L"缩放：移动模式" : L"缩放：固定模式", fmtSmall_.Get(),
                    D2D1::RectF(stR.left + 26.0f, stR.top + 30.0f, stR.right - 10.0f, stR.top + 50.0f), cPrimary);

        rt->FillEllipse(D2D1::Ellipse({stR.left + 16.0f, stR.top + 64.0f}, 3.6f, 3.6f), Solid(rt, ThemeRgb(kColorPresets[cIdx].rgb)));
        DrawTextStr(rt, penBuf, fmtSmall_.Get(),
                    D2D1::RectF(stR.left + 26.0f, stR.top + 54.0f, stR.right - 10.0f, stR.top + 74.0f), cMuted);

        rt->FillEllipse(D2D1::Ellipse({stR.left + 16.0f, stR.top + 88.0f}, 3.6f, 3.6f), Solid(rt, hasKey ? kGreen : kAmber));
        DrawTextStr(rt, hasKey ? L"AI 引擎就绪 · 0% CPU" : L"AI 未配 Key · 0% CPU", fmtSmall_.Get(),
                    D2D1::RectF(stR.left + 26.0f, stR.top + 78.0f, stR.right - 10.0f, stR.top + 98.0f), cDim);
    }
}

// === PAGE 0: 屏幕演示 (Zoom + Annotate + Spotlight + KeyCast) ===
void WorkbenchWindow::DrawGeneralPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kRed     = ThemeRgb(th.accentDanger);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);

    const GeneralMetrics m = CalcGeneralMetrics(f);

    DrawTextStr(rt, L"屏幕演示", fmtPageTitle_.Get(), D2D1::RectF(f.contentX, m.headerY, f.contentX + 260.0f, m.headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"丝滑缩放、多色红线标注、鼠标聚光灯与实时按键回显（演示与录屏讲解工具箱）", fmtSmall_.Get(),
                D2D1::RectF(f.contentX, m.headerY + 30.0f, f.contentX + f.contentW - 212.0f, m.headerY + 50.0f), cMuted);

    DrawPillButton(rt, D2D1::RectF(f.contentX + f.contentW - 200.0f, m.headerY + 8.0f, f.contentX + f.contentW - 104.0f, m.headerY + 40.0f),
                   L"重置缩放", hoveredId_ == ControlId::BtnResetZoom, false, false, kBlue, th);
    DrawPillButton(rt, D2D1::RectF(f.contentX + f.contentW - 96.0f, m.headerY + 8.0f, f.contentX + f.contentW, m.headerY + 40.0f),
                   L"清除线条", hoveredId_ == ControlId::BtnClearLines, false, false, kRed, th);

    const bool followMode = state_.panFollowMode.load(std::memory_order_relaxed);
    const bool fixedClip  = state_.fixedCursorClip.load(std::memory_order_relaxed);
    const float zoomFactor = state_.wheelZoomFactor.load(std::memory_order_relaxed);
    const float strokeW = state_.strokeWidth.load(std::memory_order_relaxed);
    const int colorIdx = std::clamp(state_.strokeColorIndex.load(std::memory_order_relaxed), 0, kColorPresetCount - 1);
    const HotkeyBinding drawB = UnpackBinding(state_.bindDrawBtn.load(std::memory_order_relaxed));
    const bool backIsDraw = (drawB.vk == VK_XBUTTON1);

    // --- CARD 1: 丝滑缩放 ---
    std::wstring zoomBadge = FormatZoomMods(state_.zoomMods.load(std::memory_order_relaxed));
    DrawCard(rt, D2D1::RectF(m.leftX, m.row1Y, m.leftX + m.colW, m.row1Y + m.row1H), L"丝滑缩放", zoomBadge, kBlue, th);
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;
        const float halfSeg = (cw - 8.0f) * 0.5f;
        DrawSegment(rt,
            D2D1::RectF(cx, m.row1Y + 56.0f, cx + halfSeg, m.row1Y + 94.0f),
            D2D1::RectF(cx + halfSeg + 8.0f, m.row1Y + 56.0f, cx + cw, m.row1Y + 94.0f),
            L"固定模式", L"移动模式",
            followMode, hoveredId_, ControlId::SegModeFixed, ControlId::SegModeFollow,
            kBlue, kGreen, th
        );

        wchar_t spdBuf[32]{};
        swprintf_s(spdBuf, L"%.2f× / 格", zoomFactor);
        DrawTextStr(rt, L"滚轮缩放灵敏度", fmtLabel_.Get(), D2D1::RectF(cx, m.row1Y + 106.0f, cx + 180.0f, m.row1Y + 128.0f), cMuted);
        if (fmtMono_) {
            fmtMono_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            DrawTextStr(rt, spdBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 100.0f, m.row1Y + 106.0f, cx + cw, m.row1Y + 128.0f), cPrimary);
            fmtMono_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        float zNorm = (zoomFactor - 1.08f) / (1.32f - 1.08f);
        DrawSlider(rt, sliderZoomTrack_, zNorm,
                   draggingSlider_ == ControlId::SliderZoomSpeed || hoveredId_ == ControlId::SliderZoomSpeed, kBlue, th);

        DrawTextStr(rt, L"固定模式下锁定鼠标在放大视野内", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row1Y + 174.0f, cx + cw - 58.0f, m.row1Y + 202.0f), cMuted);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, m.row1Y + 176.0f, cx + cw, m.row1Y + 200.0f),
                   fixedClip, hoveredId_ == ControlId::ToggleFixedClip, kBlue, th);

        DrawTextStr(rt, L"按住修饰键滚轮缩放 · 中键或复位热键恢复 100%", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.row1Y + 216.0f, cx + cw, m.row1Y + 238.0f), ThemeRgb(th.textDim));
        DrawTextStr(rt, L"支持固定视野防光标逃逸，或边缘平滑跟手平移", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.row1Y + 238.0f, cx + cw, m.row1Y + 260.0f), ThemeRgb(th.textDim));
    }

    // --- CARD 2: 屏幕标注 ---
    const D2D1_COLOR_F activeInk = ThemeRgb(kColorPresets[colorIdx].rgb);
    std::wstring drawLabel = FormatBinding(drawB) + L" 画笔";
    DrawCard(rt, D2D1::RectF(m.rightX, m.row1Y, m.rightX + m.colW, m.row1Y + m.row1H), L"屏幕标注", drawLabel, activeInk, th);
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;

        const float swY = m.row1Y + 60.0f;
        for (int i = 0; i < kColorPresetCount; ++i) {
            const float sx = cx + static_cast<float>(i) * 36.0f;
            const D2D1_COLOR_F c = ThemeRgb(kColorPresets[i].rgb);
            const bool selected = (i == colorIdx);
            const bool hov = (hoveredId_ == static_cast<ControlId>(static_cast<int>(ControlId::SwatchColor0) + i));
            D2D1_POINT_2F center{sx + 13.0f, swY + 13.0f};
            if (selected || hov) {
                rt->DrawEllipse(D2D1::Ellipse(center, 12.5f, 12.5f),
                                Solid(rt, ThemeRgb(th.textPrimary, selected ? 0.90f : 0.35f)), selected ? 2.0f : 1.2f);
            }
            rt->FillEllipse(D2D1::Ellipse(center, 9.0f, 9.0f), Solid(rt, c));
        }

        // Live Bezier stroke preview
        if (previewCurveBox_.right > previewCurveBox_.left + 32.0f) {
            rt->FillRoundedRectangle(D2D1::RoundedRect(previewCurveBox_, 9.0f, 9.0f), Solid(rt, ThemeRgb(th.grooveRgb, th.grooveAlpha)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(previewCurveBox_, 9.0f, 9.0f), Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha * 0.7f)), 1.0f);

            Microsoft::WRL::ComPtr<ID2D1Factory> rtFac;
            rt->GetFactory(&rtFac);
            ID2D1StrokeStyle* strokeStyle = (rt == static_cast<ID2D1RenderTarget*>(glassRenderer_.GetD2DContext()))
                ? glassRenderer_.GetRoundStrokeStyle()
                : nullptr;
            Microsoft::WRL::ComPtr<ID2D1StrokeStyle> fallbackStroke;
            if (!strokeStyle && rtFac) {
                D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
                    D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
                    D2D1_LINE_JOIN_ROUND, 10.0f
                );
                rtFac->CreateStrokeStyle(&sp, nullptr, 0, &fallbackStroke);
                strokeStyle = fallbackStroke.Get();
            }
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> curve;
            if (rtFac && SUCCEEDED(rtFac->CreatePathGeometry(&curve))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(curve->Open(&sink))) {
                    const float pl = previewCurveBox_.left + 14.0f;
                    const float pr = previewCurveBox_.right - 14.0f;
                    const float pm = (pl + pr) * 0.5f;
                    const float py = (previewCurveBox_.top + previewCurveBox_.bottom) * 0.5f;
                    sink->BeginFigure({pl, py + 5.0f}, D2D1_FIGURE_BEGIN_HOLLOW);
                    sink->AddBezier(D2D1::BezierSegment({pl + (pm - pl) * 0.6f, py - 14.0f},
                                                        {pm + (pr - pm) * 0.4f, py + 14.0f},
                                                        {pr, py - 5.0f}));
                    sink->EndFigure(D2D1_FIGURE_END_OPEN);
                    sink->Close();
                    rt->DrawGeometry(curve.Get(), Solid(rt, D2D1::ColorF(activeInk.r, activeInk.g, activeInk.b, 0.25f)), strokeW + 3.0f, strokeStyle);
                    rt->DrawGeometry(curve.Get(), Solid(rt, activeInk), strokeW, strokeStyle);
                }
            }
        }

        wchar_t wBuf[32]{};
        swprintf_s(wBuf, L"%.1f px", strokeW);
        DrawTextStr(rt, L"线条粗细（支持同屏多色独立标注）", fmtLabel_.Get(), D2D1::RectF(cx, m.row1Y + 102.0f, cx + cw - 90.0f, m.row1Y + 124.0f), cMuted);
        if (fmtMono_) {
            fmtMono_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            DrawTextStr(rt, wBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 86.0f, m.row1Y + 102.0f, cx + cw, m.row1Y + 124.0f), cPrimary);
            fmtMono_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        }
        float wNorm = (strokeW - 2.0f) / (8.0f - 2.0f);
        DrawSlider(rt, sliderWidthTrack_, wNorm,
                   draggingSlider_ == ControlId::SliderStrokeWidth || hoveredId_ == ControlId::SliderStrokeWidth, activeInk, th);

        const float halfSeg = (cw - 8.0f) * 0.5f;
        const bool laserOn = state_.laserMode.load(std::memory_order_relaxed);
        const bool snapOn  = state_.smartShapeSnap.load(std::memory_order_relaxed);
        const float modeRowY = m.row1Y + 156.0f;
        DrawPillButton(rt, D2D1::RectF(cx, modeRowY, cx + halfSeg, modeRowY + 30.0f),
                       laserOn ? L"✦ 激光笔残影：开" : L"✦ 激光笔残影：关",
                       hoveredId_ == ControlId::ToggleLaserMode, laserOn, false, ThemeRgb(0xEC4899), th);
        DrawPillButton(rt, D2D1::RectF(cx + halfSeg + 8.0f, modeRowY, cx + cw, modeRowY + 30.0f),
                       snapOn ? L"◇ 图形吸附：开" : L"◇ 图形吸附：关",
                       hoveredId_ == ControlId::ToggleSmartShape, snapOn, false, kGreen, th);

        DrawSegment(rt,
            D2D1::RectF(cx, m.row1Y + 196.0f, cx + halfSeg, m.row1Y + 232.0f),
            D2D1::RectF(cx + halfSeg + 8.0f, m.row1Y + 196.0f, cx + cw, m.row1Y + 232.0f),
            L"前画笔 / 后橡皮", L"后画笔 / 前橡皮",
            backIsDraw, hoveredId_, ControlId::SegBtnX2, ControlId::SegBtnX1,
            activeInk, activeInk, th
        );
        DrawTextStr(rt, L"左键划线/擦整笔 · Alt+Q 画圈即问 DeepSeek · 右键 / Esc 退出", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.row1Y + 242.0f, cx + cw, m.row1Y + 264.0f), ThemeRgb(th.textDim));
    }

    // --- ROW 2 (CARD 3 & CARD 4): 鼠标聚光灯 + 按键实时回显 ---
    DrawPresenterCardsInGeneral(rt, m, th);
}

// === PAGE 5: 快捷键与系统 (All Custom Hotkeys + Extension Hotkeys + System Behavior) ===
void WorkbenchWindow::DrawShortcutsPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kRed     = ThemeRgb(th.accentDanger);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F kPink    = ThemeRgb(0xEC4899);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);

    const ShortcutsMetrics m = CalcShortcutsMetrics(f);

    DrawTextStr(rt, L"快捷键与系统", fmtPageTitle_.Get(), D2D1::RectF(f.contentX, m.headerY, f.contentX + 260.0f, m.headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"集中管理全部可录制热键、扩展模块固定快捷键与开机后台行为（按 Esc 取消录制）",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, m.headerY + 30.0f, f.contentX + f.contentW - 130.0f, m.headerY + 50.0f), cMuted);
    DrawPillButton(rt, D2D1::RectF(f.contentX + f.contentW - 116.0f, m.headerY + 8.0f, f.contentX + f.contentW, m.headerY + 40.0f),
                   L"恢复默认", hoveredId_ == ControlId::BtnResetShortcuts, false, false, kBlue, th);

    D2D1_RECT_F listRect = D2D1::RectF(f.contentX, m.listTop, f.contentX + f.contentW, m.listBot);
    DrawGlassSurface(rt, listRect, 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);

    struct SlotMeta { std::wstring_view title; std::wstring_view desc; D2D1_COLOR_F accent; };
    const SlotMeta metas[SLOT_COUNT] = {
        {L"缩放修饰键",      L"按住并滚动鼠标滚轮丝滑缩放视野（配合中键可复位）", kBlue},
        {L"重置缩放 (100%)", L"一键丝滑恢复桌面至 100% 原始比例",                 kBlue},
        {L"固定 / 移动切换", L"切换放大后画面锁定不动或边缘平滑平移",             kGreen},
        {L"切换画笔模式",    L"按一下光标变画笔，按住左键划线（再按 / 右键 / Esc 退出）", kRed},
        {L"切换橡皮擦模式",  L"按一下光标变橡皮擦，按住左键擦除整笔（PPT 风格）", kPink},
        {L"清除全部线条",    L"瞬间清空屏幕上所有已画标注线条",                   kRed},
        {L"四合一极速截屏",  L"冻结屏幕框选，弹出捕获 / 贴图 / 离线识字 / AI 翻译操作条", kViolet},
    };

    const uint32_t conflicts = state_.hotkeyConflictMask.load(std::memory_order_acquire);
    const D2D1_COLOR_F rowHovCol = D2D1::ColorF(th.isLight ? 0.0f : 1.0f, th.isLight ? 0.0f : 1.0f,
                                                th.isLight ? 0.0f : 1.0f, 0.03f);
    const D2D1_COLOR_F recRowCol = D2D1::ColorF(kBlue.r, kBlue.g, kBlue.b, 0.09f);
    const D2D1_COLOR_F rowDivCol = ThemeRgb(th.sepRgb, th.sepAlpha);

    auto getSlotText = [&](int slot) -> std::wstring {
        if (recordingSlot_ == slot) {
            if (slot == SLOT_ZOOM_MODS) {
                uint32_t mm = GetCurrentModMask() | recordingPeakMods_;
                return mm ? (FormatMods(mm) + L" + 松开确认") : L"按住修饰键后松开...";
            }
            uint32_t mm = GetCurrentModMask();
            return mm ? (FormatMods(mm) + L" + ...") : L"按下按键或鼠标侧键...";
        }
        switch (slot) {
        case SLOT_ZOOM_MODS:   return FormatZoomMods(state_.zoomMods.load(std::memory_order_relaxed));
        case SLOT_ZOOM_RESET:  return FormatBindingPacked(state_.bindZoomReset.load(std::memory_order_relaxed));
        case SLOT_TOGGLE_MODE: return FormatBindingPacked(state_.bindToggleMode.load(std::memory_order_relaxed));
        case SLOT_DRAW_BTN:    return FormatBindingPacked(state_.bindDrawBtn.load(std::memory_order_relaxed));
        case SLOT_ERASER_BTN:  return FormatBindingPacked(state_.bindEraserBtn.load(std::memory_order_relaxed));
        case SLOT_CLEAR_LINES: return FormatBindingPacked(state_.bindClearLines.load(std::memory_order_relaxed));
        case SLOT_SCREENSHOT:  return FormatBindingPacked(state_.bindScreenshot.load(std::memory_order_relaxed));
        default: return L"未设置";
        }
    };

    for (int i = 0; i < SLOT_COUNT; ++i) {
        const float ry = m.listTop + static_cast<float>(i) * m.rowH;
        const float cy = ry + m.rowH * 0.5f;
        const ControlId cid = static_cast<ControlId>(static_cast<int>(ControlId::KeySlot0) + i);
        const bool isRec = (recordingSlot_ == i);
        const bool isHov = (hoveredId_ == cid);
        const bool hasConflict = (conflicts & (1u << i)) != 0;

        if (isRec) {
            rt->FillRectangle(D2D1::RectF(f.contentX + 1.0f, ry + 1.0f, f.contentX + f.contentW - 1.0f, ry + m.rowH - 1.0f), Solid(rt, recRowCol));
        } else if (isHov) {
            rt->FillRectangle(D2D1::RectF(f.contentX + 1.0f, ry + 1.0f, f.contentX + f.contentW - 1.0f, ry + m.rowH - 1.0f), Solid(rt, rowHovCol));
        }
        if (i > 0) {
            rt->DrawLine({f.contentX + 20.0f, ry}, {f.contentX + f.contentW - 20.0f, ry}, Solid(rt, rowDivCol), 1.0f);
        }

        rt->FillEllipse(D2D1::Ellipse({f.contentX + 24.0f, cy}, 4.0f, 4.0f), Solid(rt, metas[i].accent));

        DrawTextStr(rt, metas[i].title, fmtLabel_.Get(), D2D1::RectF(f.contentX + 40.0f, ry + 8.0f, f.contentX + 240.0f, ry + 28.0f), cPrimary);
        DrawTextStr(rt, metas[i].desc,  fmtSmall_.Get(), D2D1::RectF(f.contentX + 40.0f, ry + 28.0f, f.contentX + f.contentW - 310.0f, ry + m.rowH - 6.0f), cDim);

        const float btnY = ry + (m.rowH - 34.0f) * 0.5f;
        D2D1_RECT_F keyR = D2D1::RectF(f.contentX + f.contentW - 20.0f - 216.0f, btnY, f.contentX + f.contentW - 20.0f, btnY + 34.0f);

        if (hasConflict && !isRec && fmtSmall_) {
            D2D1_RECT_F wr = D2D1::RectF(keyR.left - 72.0f, btnY + 5.0f, keyR.left - 10.0f, btnY + 29.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(wr, 5.5f, 5.5f), Solid(rt, ThemeRgb(0xF59E0B, 0.16f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(wr, 5.5f, 5.5f), Solid(rt, ThemeRgb(0xF59E0B, 0.45f)), 1.0f);
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextStr(rt, L"被占用", fmtSmall_.Get(), wr, kAmber);
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }

        D2D1_COLOR_F kBg{}, kRim{}, kTxt{};
        if (isRec) {
            kBg  = D2D1::ColorF(kBlue.r, kBlue.g, kBlue.b, 0.20f);
            kRim = kBlue;
            kTxt = th.isLight ? kBlue : ThemeRgb(0x7DD3FC);
        } else if (isHov) {
            kBg  = ThemeRgb(th.btnHoverRgb, th.btnHoverAlpha);
            kRim = D2D1::ColorF(metas[i].accent.r, metas[i].accent.g, metas[i].accent.b, 0.70f);
            kTxt = cPrimary;
        } else {
            kBg  = ThemeRgb(th.keycapRgb, th.keycapAlpha);
            kRim = ThemeRgb(th.borderRgb, th.borderAlpha * 0.85f);
            kTxt = cPrimary;
        }

        D2D1_ROUNDED_RECT krr = D2D1::RoundedRect(keyR, 8.0f, 8.0f);
        rt->FillRoundedRectangle(krr, Solid(rt, kBg));
        rt->DrawRoundedRectangle(krr, Solid(rt, kRim), isRec ? 1.6f : 1.0f);

        std::wstring keyLabel = getSlotText(i);
        DrawTextStr(rt, keyLabel, fmtMono_.Get(), keyR, kTxt);
    }

    // --- CARD 2: 扩展模块全局热键一览 (10 Fixed System / Module Hotkeys) ---
    const float extY = m.listBot + kScExtGap;
    DrawCard(rt, D2D1::RectF(f.contentX, extY, f.contentX + f.contentW, extY + kScExtH),
             L"扩展模块全局热键一览", L"全局生效", kCyan, th);
    {
        struct ExtKey { std::wstring_view key; std::wstring_view desc; D2D1_COLOR_F col; };
        const ExtKey exts[10] = {
            {L"F6",               L"智点 AI：启动 / 停止智能连点",         kCyan},
            {L"Ctrl + Shift + L", L"屏幕演示：开启 / 关闭鼠标聚光灯",      kPink},
            {L"F7",               L"智点 AI：拾取当前鼠标屏幕坐标",        kCyan},
            {L"Ctrl + Shift + K", L"屏幕演示：开启 / 关闭按键实时回显",    kBlue},
            {L"Alt + Q",          L"画圈即问：截取最后一笔圈选区问 DeepSeek", kAmber},
            {L"Alt + R",          L"全局划词朗读：朗读选中文字 / 再按停止", kCyan},
            {L"Ctrl + Shift + B", L"隐私打码块：新建实时毛玻璃 / 马赛克遮挡", kViolet},
            {L"Ctrl + Shift + T", L"幽灵穿透：鼠标下任意窗口置顶穿透 / 还原", kViolet},
            {L"ESC",              L"全局急停：退出画笔/橡皮 · 中止连点脚本 · 退出截屏贴图", kRed},
            {L"F11",              L"工作台窗口：全屏模式 ↔ 悬浮窗口切换",  kGreen},
        };
        const D2D1_COLOR_F kbdBgCol  = ThemeRgb(th.keycapRgb, th.keycapAlpha);
        const D2D1_COLOR_F kbdRimCol = ThemeRgb(th.borderRgb, th.borderAlpha * 0.80f);
        const float colGap = 24.0f;
        const float colW   = (f.contentW - 40.0f - colGap) * 0.5f;
        const float capW   = std::min(144.0f, colW * 0.40f);
        for (int i = 0; i < 10; ++i) {
            const int col = i % 2;
            const int row = i / 2;
            const float x = f.contentX + 20.0f + static_cast<float>(col) * (colW + colGap);
            const float y = extY + 54.0f + static_cast<float>(row) * 32.0f;
            D2D1_RECT_F kr = D2D1::RectF(x, y, x + capW, y + 25.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(kr, 6.0f, 6.0f), Solid(rt, kbdBgCol));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(kr, 6.0f, 6.0f), Solid(rt, kbdRimCol), 1.0f);
            DrawTextStr(rt, exts[i].key,  fmtMono_.Get(),  kr, exts[i].col);
            DrawTextStr(rt, exts[i].desc, fmtSmall_.Get(), D2D1::RectF(x + capW + 12.0f, y, x + colW, y + 25.0f), cMuted);
        }
    }

    // --- CARD 3: 系统与启动行为 ---
    const float sysY = extY + kScExtH + kScExtGap;
    DrawCard(rt, D2D1::RectF(f.contentX, sysY, f.contentX + f.contentW, sysY + kScSysH),
             L"系统与后台行为", L"托盘 0% CPU", kGreen, th);
    {
        const float colGap = 28.0f;
        const float colW   = (f.contentW - 40.0f - colGap) * 0.5f;
        const float col1X  = f.contentX + 20.0f;
        const float col2X  = col1X + colW + colGap;
        const float togY   = sysY + 62.0f;

        DrawTextStr(rt, L"开机自动静默启动至系统托盘", fmtLabel_.Get(),
                    D2D1::RectF(col1X, sysY + 52.0f, col1X + colW - 58.0f, sysY + 74.0f), cPrimary);
        DrawTextStr(rt, L"不弹主窗口、不占显存，按热键随时呼出", fmtSmall_.Get(),
                    D2D1::RectF(col1X, sysY + 74.0f, col1X + colW - 58.0f, sysY + 96.0f), cDim);
        DrawToggle(rt, D2D1::RectF(col1X + colW - 46.0f, togY, col1X + colW, togY + 24.0f),
                   autoStartCached_, hoveredId_ == ControlId::ToggleAutoStart, kGreen, th);

        DrawTextStr(rt, L"工作台默认以全屏模式展开", fmtLabel_.Get(),
                    D2D1::RectF(col2X, sysY + 52.0f, col2X + colW - 58.0f, sysY + 74.0f), cPrimary);
        DrawTextStr(rt, L"关闭则以可拖拽悬浮窗打开（随时支持 F11 切换）", fmtSmall_.Get(),
                    D2D1::RectF(col2X, sysY + 74.0f, col2X + colW - 58.0f, sysY + 96.0f), cDim);
        DrawToggle(rt, D2D1::RectF(col2X + colW - 46.0f, togY, col2X + colW, togY + 24.0f),
                   isFullscreen_, hoveredId_ == ControlId::ToggleDefaultFullscreen, kBlue, th);
    }
}

// === PAGE 4: 外观与皮肤 (6 Global Themes + 4 Interactive Per-Widget Visual Preview Studio) ===
void WorkbenchWindow::DrawThemesPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kPink    = ThemeRgb(0xEC4899);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);
    const int currentThemeIdx   = std::clamp(state_.themeIndex.load(std::memory_order_relaxed), 0, kThemeCount - 1);

    const ThemesMetrics m = CalcThemesMetrics(f);

    DrawTextStr(rt, L"外观与皮肤", fmtPageTitle_.Get(), D2D1::RectF(f.contentX, m.headerY, f.contentX + 280.0f, m.headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"6 套精选皮肤统一 DXGI 翻转交换链秒切，下方支持为每个悬浮小组件单独指定皮肤并实时所见即所得预览",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, m.headerY + 30.0f, f.contentX + f.contentW, m.headerY + 50.0f), cMuted);

    // --- SECTION 1: 6 GLOBAL THEME GALLERY CARDS ---
    for (int i = 0; i < kThemeCount; ++i) {
        const ThemePalette& p = kThemes[i];
        const float cx = f.contentX + static_cast<float>(i % 3) * (m.cardW + kCardGap);
        const float cy = m.gridTop  + static_cast<float>(i / 3) * (m.cardH + kCardGap);
        const ControlId cid = static_cast<ControlId>(static_cast<int>(ControlId::ThemeCard0) + i);
        const bool selected = (i == currentThemeIdx);
        const bool hovered  = (hoveredId_ == cid);

        D2D1_RECT_F cr = D2D1::RectF(cx, cy, cx + m.cardW, cy + m.cardH);
        DrawGlassSurface(rt, cr, 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);

        if (selected || hovered) {
            D2D1_COLOR_F acc = ThemeRgb(p.accentPrimary);
            rt->DrawRoundedRectangle(D2D1::RoundedRect(cr, 14.0f, 14.0f),
                                     Solid(rt, D2D1::ColorF(acc.r, acc.g, acc.b, selected ? 0.92f : 0.45f)),
                                     selected ? 2.0f : 1.2f);
        }

        // Rich Live Preview Thumbnail inside top 98 DIP of the card.
        D2D1_RECT_F pvR = D2D1::RectF(cx + 10.0f, cy + 10.0f, cx + m.cardW - 10.0f, cy + 108.0f);
        D2D1_ROUNDED_RECT pvRR = D2D1::RoundedRect(pvR, 10.0f, 10.0f);

        D2D1_GRADIENT_STOP pvStops[2] = {
            {0.0f, ThemeRgb(p.bgTopRgb, 1.0f)},
            {1.0f, ThemeRgb(p.bgBotRgb, 1.0f)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> pvStopCol;
        rt->CreateGradientStopCollection(pvStops, 2, &pvStopCol);
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> pvBg;
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({pvR.left, pvR.top}, {pvR.right, pvR.bottom}),
                                      pvStopCol.Get(), &pvBg);
        rt->FillRoundedRectangle(pvRR, pvBg.Get());

        rt->PushAxisAlignedClip(pvR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        {
            D2D1_GRADIENT_STOP orb1[2] = {
                {0.0f, ThemeRgb(p.accentPrimary, p.isLiquidGlass ? 0.55f : 0.25f)},
                {1.0f, ThemeRgb(p.accentPrimary, 0.0f)}
            };
            D2D1_GRADIENT_STOP orb2[2] = {
                {0.0f, ThemeRgb(p.accentCapture, p.isLiquidGlass ? 0.45f : 0.20f)},
                {1.0f, ThemeRgb(p.accentCapture, 0.0f)}
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> oc1, oc2;
            rt->CreateGradientStopCollection(orb1, 2, &oc1);
            rt->CreateGradientStopCollection(orb2, 2, &oc2);
            Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> ob1, ob2;
            rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({pvR.left + 44, pvR.top + 24}, {0, 0}, 86, 62), oc1.Get(), &ob1);
            rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({pvR.right - 34, pvR.bottom - 16}, {0, 0}, 78, 56), oc2.Get(), &ob2);
            rt->FillRectangle(pvR, ob1.Get());
            rt->FillRectangle(pvR, ob2.Get());

            const D2D1_COLOR_F mcFill = ThemeRgb(p.cardRgb, p.isLiquidGlass ? (p.isLight ? 0.65f : 0.16f) : 0.95f);
            const D2D1_COLOR_F mcRimCol = D2D1::ColorF(1, 1, 1, p.isLiquidGlass ? 0.48f : 0.14f);

            D2D1_RECT_F miniSb = D2D1::RectF(pvR.left + 10, pvR.top + 24, pvR.left + 52, pvR.bottom - 9);
            rt->FillRoundedRectangle(D2D1::RoundedRect(miniSb, 6.0f, 6.0f), Solid(rt, mcFill));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(miniSb, 6.0f, 6.0f), Solid(rt, mcRimCol), 0.9f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniSb.left + 6, miniSb.top + 9, miniSb.right - 6, miniSb.top + 17), 3.0f, 3.0f),
                                     Solid(rt, ThemeRgb(p.accentPrimary, 0.70f)));
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniSb.left + 6, miniSb.top + 23, miniSb.right - 10, miniSb.top + 29), 2.5f, 2.5f),
                                     Solid(rt, mcRimCol));

            D2D1_RECT_F miniCard = D2D1::RectF(pvR.left + 60, pvR.top + 24, pvR.right - 10, pvR.bottom - 9);
            rt->FillRoundedRectangle(D2D1::RoundedRect(miniCard, 7.0f, 7.0f), Solid(rt, mcFill));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(miniCard, 7.0f, 7.0f), Solid(rt, mcRimCol), 1.0f);

            rt->FillEllipse(D2D1::Ellipse({pvR.left + 16, pvR.top + 12}, 3.0f, 3.0f), Solid(rt, ThemeRgb(p.accentDanger)));
            rt->FillEllipse(D2D1::Ellipse({pvR.left + 26, pvR.top + 12}, 3.0f, 3.0f), Solid(rt, ThemeRgb(p.accentSuccess)));
            rt->FillEllipse(D2D1::Ellipse({pvR.left + 36, pvR.top + 12}, 3.0f, 3.0f), Solid(rt, ThemeRgb(p.accentPrimary)));

            const float barMax = std::max(30.0f, (miniCard.right - miniCard.left) - 48.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniCard.left + 10, miniCard.top + 13, miniCard.left + 10 + barMax * 0.65f, miniCard.top + 19), 3.0f, 3.0f),
                                     Solid(rt, ThemeRgb(p.accentPrimary, 0.85f)));
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniCard.left + 10, miniCard.top + 28, miniCard.left + 10 + barMax * 0.90f, miniCard.top + 33), 2.5f, 2.5f),
                                     Solid(rt, mcRimCol));
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniCard.left + 10, miniCard.top + 42, miniCard.left + 10 + barMax * 0.50f, miniCard.top + 47), 2.5f, 2.5f),
                                     Solid(rt, mcRimCol));
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(miniCard.right - 34, miniCard.top + 13, miniCard.right - 10, miniCard.top + 27), 7.0f, 7.0f),
                                     Solid(rt, ThemeRgb(p.accentSuccess)));

            if (p.isLiquidGlass && fmtSmall_) {
                D2D1_RECT_F tagR = D2D1::RectF(pvR.right - 72.0f, pvR.top + 6.0f, pvR.right - 8.0f, pvR.top + 22.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(tagR, 5.0f, 5.0f),
                                         Solid(rt, D2D1::ColorF(p.isLight ? 1.0f : 0.04f, p.isLight ? 1.0f : 0.08f, p.isLight ? 1.0f : 0.16f, 0.72f)));
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextStr(rt, L"真折射色散", fmtSmall_.Get(), tagR, ThemeRgb(p.accentPrimary));
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        }
        rt->PopAxisAlignedClip();

        rt->DrawRoundedRectangle(pvRR, Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha * 0.8f)), 0.9f);

        DrawTextStr(rt, p.name, fmtCardTitle_.Get(), D2D1::RectF(cx + 14.0f, cy + 114.0f, cx + m.cardW - 64.0f, cy + 137.0f), cPrimary);
        DrawTextStr(rt, p.tag,  fmtSmall_.Get(),     D2D1::RectF(cx + 14.0f, cy + 137.0f, cx + m.cardW - 14.0f, cy + 158.0f), cDim);

        if (selected && fmtSmall_) {
            D2D1_COLOR_F acc = ThemeRgb(p.accentPrimary);
            D2D1_RECT_F ar = D2D1::RectF(cx + m.cardW - 58.0f, cy + 116.0f, cx + m.cardW - 12.0f, cy + 136.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(ar, 5.5f, 5.5f), Solid(rt, D2D1::ColorF(acc.r, acc.g, acc.b, 0.18f)));
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextStr(rt, L"使用中", fmtSmall_.Get(), ar, acc);
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }

    // --- SECTION 2: 悬浮组件外观工坊与实时预览 (2x2 Live WYSIWYG Preview Cards) ---
    DrawTextStr(rt, L"悬浮组件独立皮肤与实时预览", fmtBrand_.Get(),
                D2D1::RectF(f.contentX, m.barY, f.contentX + 320.0f, m.barY + 24.0f), cPrimary);
    DrawTextStr(rt, L"每个小组件均可「跟随全局」或点击色点单独换肤，画布即时所见即所得，点击右上角按钮可实景弹出体验",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, m.barY + 23.0f, f.contentX + f.contentW - 210.0f, m.barY + 42.0f), cMuted);

    // Right inline Toast master switch in section header
    const bool toastOn = state_.toastEnabled.load(std::memory_order_relaxed);
    if (fmtSmall_) {
        fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
        DrawTextStr(rt, L"右下角 Toast 提示总开关", fmtSmall_.Get(),
                    D2D1::RectF(f.contentX + f.contentW - 205.0f, m.barY + 10.0f, f.contentX + f.contentW - 56.0f, m.barY + 34.0f), cMuted);
        fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    }
    DrawToggle(rt, D2D1::RectF(f.contentX + f.contentW - 46.0f, m.barY + 10.0f, f.contentX + f.contentW, m.barY + 34.0f),
               toastOn, hoveredId_ == ControlId::ToggleToast, kGreen, th);

    static constexpr std::wstring_view kShortNames[6] = {
        L"深空玻璃", L"冰川玻璃", L"暗夜黑曜", L"星云霓虹", L"翠影森岚", L"晨雾极简"
    };

    const float compTop  = m.barY + kThemeCompHdrH;
    const float compColW = (f.contentW - kCardGap) * 0.5f;

    struct WidgetSpec {
        std::wstring_view title;
        std::wstring_view demoLabel;
        D2D1_COLOR_F      acc;
        ControlId         demoBtnId;
        ControlId         baseThemeId;
        int               overrideIdx;
    };
    const WidgetSpec widgets[4] = {
        {L"AI 翻译弹窗",        L"实景预览", kViolet, ControlId::BtnPreviewPopup,   ControlId::WidgetPopupThemeFollow,     state_.popupThemeIndex.load(std::memory_order_relaxed)},
        {L"右下角 Toast 提示",  L"试弹提示", kBlue,   ControlId::BtnPreviewToast,   ControlId::WidgetToastThemeFollow,     state_.toastThemeIndex.load(std::memory_order_relaxed)},
        {L"截屏条与悬浮贴图",    L"体验截屏", kCyan,   ControlId::BtnPreviewCapture, ControlId::WidgetCaptureThemeFollow,   state_.captureThemeIndex.load(std::memory_order_relaxed)},
        {L"聚光灯与按键回显",    L"试弹按键", kPink,   ControlId::BtnPreviewKeycast, ControlId::WidgetPresenterThemeFollow, state_.presenterThemeIndex.load(std::memory_order_relaxed)},
    };

    auto drawStageWallpaper = [&](const D2D1_RECT_F& stR) {
        D2D1_ROUNDED_RECT stRR = D2D1::RoundedRect(stR, 10.0f, 10.0f);
        D2D1_GRADIENT_STOP wpStops[2] = {
            {0.0f, ThemeRgb(0x0E1526, 1.0f)},
            {1.0f, ThemeRgb(0x18253E, 1.0f)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> wpCol;
        rt->CreateGradientStopCollection(wpStops, 2, &wpCol);
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> wpBr;
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({stR.left, stR.top}, {stR.right, stR.bottom}), wpCol.Get(), &wpBr);
        rt->FillRoundedRectangle(stRR, wpBr.Get());

        // Subtle wallpaper ambient glow + faint background document silhouette for realistic depth
        D2D1_GRADIENT_STOP g1[2] = {{0.0f, ThemeRgb(0x38BDF8, 0.16f)}, {1.0f, ThemeRgb(0x38BDF8, 0.0f)}};
        D2D1_GRADIENT_STOP g2[2] = {{0.0f, ThemeRgb(0xA78BFA, 0.15f)}, {1.0f, ThemeRgb(0xA78BFA, 0.0f)}};
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> c1, c2;
        rt->CreateGradientStopCollection(g1, 2, &c1);
        rt->CreateGradientStopCollection(g2, 2, &c2);
        Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> b1, b2;
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({stR.left + 60.0f, stR.top + 28.0f}, {0, 0}, 110.0f, 70.0f), c1.Get(), &b1);
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({stR.right - 56.0f, stR.bottom - 24.0f}, {0, 0}, 110.0f, 70.0f), c2.Get(), &b2);
        rt->FillRectangle(stR, b1.Get());
        rt->FillRectangle(stR, b2.Get());

        // Faint mocked desktop code/article lines behind the floating widget
        for (int ln = 0; ln < 4; ++ln) {
            const float ly = stR.top + 18.0f + static_cast<float>(ln) * 20.0f;
            const float lw = (ln % 2 == 0) ? 110.0f : 82.0f;
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(stR.left + 16.0f, ly, stR.left + 16.0f + lw, ly + 5.0f), 2.5f, 2.5f),
                                     Solid(rt, D2D1::ColorF(1, 1, 1, 0.06f)));
        }
    };

    for (int wIdx = 0; wIdx < 4; ++wIdx) {
        const auto& ws = widgets[wIdx];
        const float cx = f.contentX + static_cast<float>(wIdx % 2) * (compColW + kCardGap);
        const float cy = compTop    + static_cast<float>(wIdx / 2) * (kThemeCompCardH + kCardGap);
        const int resolvedIdx = ResolveWidgetTheme(state_, ws.overrideIdx);
        const ThemePalette& p = GetTheme(resolvedIdx);

        // Outer glass card
        D2D1_RECT_F cardR = D2D1::RectF(cx, cy, cx + compColW, cy + kThemeCompCardH);
        DrawGlassSurface(rt, cardR, 14.0f, th, D2D1::ColorF(0, 0, 0, 0), false);

        // Header: accent pill + title + live demo button
        rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(cx + 14.0f, cy + 16.0f, cx + 17.5f, cy + 32.0f), 1.8f, 1.8f),
                                 Solid(rt, ws.acc));
        DrawTextStr(rt, ws.title, fmtCardTitle_.Get(),
                    D2D1::RectF(cx + 26.0f, cy + 12.0f, cx + compColW - 102.0f, cy + 36.0f), cPrimary);
        DrawPillButton(rt, D2D1::RectF(cx + compColW - 94.0f, cy + 12.0f, cx + compColW - 14.0f, cy + 36.0f),
                       ws.demoLabel, hoveredId_ == ws.demoBtnId, false, false, ws.acc, th);

        // --- LIVE WYSIWYG PREVIEW STAGE ---
        D2D1_RECT_F stR = D2D1::RectF(cx + 14.0f, cy + 44.0f, cx + compColW - 14.0f, cy + 164.0f);
        const float stW = stR.right - stR.left;
        const float stMidX = (stR.left + stR.right) * 0.5f;

        rt->PushAxisAlignedClip(stR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        drawStageWallpaper(stR);

        if (wIdx == 0) {
            // === CARD 0 LIVE PREVIEW: AI 翻译弹窗 (TranslationPopup) ===
            const float popW = std::min(316.0f, stW - 24.0f);
            const float popH = 100.0f;
            const float pl = stMidX - popW * 0.5f;
            const float pt = stR.top + 10.0f;
            D2D1_RECT_F popR = D2D1::RectF(pl, pt, pl + popW, pt + popH);

            const D2D1_COLOR_F bodyBg = p.isLight ? ThemeRgb(0xF4F7FC) : ThemeRgb(p.bgBotRgb);
            const D2D1_COLOR_F barBg  = p.isLight ? ThemeRgb(0xE8EFF8) : ThemeRgb(p.bgTopRgb);
            const D2D1_COLOR_F rimCol = p.isLight ? ThemeRgb(p.borderRgb, 0.90f) : ThemeRgb(p.accentPrimary, 0.85f);
            const D2D1_COLOR_F txtPri = ThemeRgb(p.textPrimary);
            const D2D1_COLOR_F txtMut = ThemeRgb(p.textMuted);
            const D2D1_COLOR_F accPri = ThemeRgb(p.accentPrimary);
            const D2D1_COLOR_F accCap = ThemeRgb(p.accentCapture);
            const D2D1_COLOR_F accSuc = ThemeRgb(p.accentSuccess);

            // Soft drop shadow
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pl + 2.0f, pt + 4.0f, pl + popW + 2.0f, pt + popH + 4.0f), 9.0f, 9.0f),
                                     Solid(rt, D2D1::ColorF(0, 0, 0, 0.42f)));
            // Popup body + header/footer strips
            rt->FillRoundedRectangle(D2D1::RoundedRect(popR, 8.0f, 8.0f), Solid(rt, bodyBg));
            rt->PushAxisAlignedClip(popR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            rt->FillRectangle(D2D1::RectF(pl, pt, pl + popW, pt + 24.0f), Solid(rt, barBg));
            rt->FillRectangle(D2D1::RectF(pl, pt + popH - 24.0f, pl + popW, pt + popH), Solid(rt, barBg));
            rt->DrawLine({pl, pt + 24.0f}, {pl + popW, pt + 24.0f}, Solid(rt, ThemeRgb(p.sepRgb, 0.65f)), 0.8f);
            rt->DrawLine({pl, pt + popH - 24.0f}, {pl + popW, pt + popH - 24.0f}, Solid(rt, ThemeRgb(p.sepRgb, 0.65f)), 0.8f);
            rt->PopAxisAlignedClip();
            rt->DrawRoundedRectangle(D2D1::RoundedRect(popR, 8.0f, 8.0f), Solid(rt, rimCol), 1.3f);

            // Header items: dot + DeepSeek + model pill + [A- 16 A+] + 置顶
            rt->FillEllipse(D2D1::Ellipse({pl + 12.0f, pt + 12.0f}, 3.2f, 3.2f), Solid(rt, accSuc));
            DrawTextStr(rt, L"DeepSeek 翻译", fmtSmall_.Get(), D2D1::RectF(pl + 20.0f, pt + 2.0f, pl + 110.0f, pt + 22.0f), txtPri);

            D2D1_RECT_F mdlR = D2D1::RectF(pl + 104.0f, pt + 5.0f, pl + 150.0f, pt + 19.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(mdlR, 4.0f, 4.0f), Solid(rt, D2D1::ColorF(accCap.r, accCap.g, accCap.b, 0.20f)));
            if (fmtSmall_) {
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextStr(rt, L"flash", fmtSmall_.Get(), mdlR, accCap);
            }

            D2D1_RECT_F fntR = D2D1::RectF(pl + popW - 104.0f, pt + 5.0f, pl + popW - 44.0f, pt + 19.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(fntR, 4.0f, 4.0f), Solid(rt, ThemeRgb(p.btnRgb, p.isLight ? 0.9f : 0.7f)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(fntR, 4.0f, 4.0f), Solid(rt, ThemeRgb(p.borderRgb, 0.55f)), 0.8f);
            DrawTextStr(rt, L"A- 16 A+", fmtSmall_.Get(), fntR, txtPri);

            D2D1_RECT_F pinR = D2D1::RectF(pl + popW - 38.0f, pt + 5.0f, pl + popW - 8.0f, pt + 19.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(pinR, 4.0f, 4.0f), Solid(rt, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.22f)));
            DrawTextStr(rt, L"置顶", fmtSmall_.Get(), pinR, accPri);
            if (fmtSmall_) fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

            // Body sample translation text
            DrawTextStr(rt, L"SilkMark 实时流式译文与词汇解析预览", fmtSmall_.Get(),
                        D2D1::RectF(pl + 12.0f, pt + 30.0f, pl + popW - 12.0f, pt + 50.0f), txtPri);
            DrawTextStr(rt, L"• WYSIWYG — 所见即所得，深浅色毫秒联动", fmtSmall_.Get(),
                        D2D1::RectF(pl + 12.0f, pt + 51.0f, pl + popW - 12.0f, pt + 70.0f), txtMut);

            // Footer 3 miniature action buttons
            const wchar_t* fLbls[3] = {L"复制译文", L"复制截图", L"重新截屏"};
            const D2D1_COLOR_F fCols[3] = {accSuc, accPri, accCap};
            const float fBtnW = (popW - 36.0f) / 3.0f;
            if (fmtSmall_) fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            for (int b = 0; b < 3; ++b) {
                const float bx = pl + 10.0f + static_cast<float>(b) * (fBtnW + 8.0f);
                D2D1_RECT_F br = D2D1::RectF(bx, pt + popH - 20.0f, bx + fBtnW, pt + popH - 4.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(br, 4.5f, 4.5f),
                                         Solid(rt, D2D1::ColorF(fCols[b].r, fCols[b].g, fCols[b].b, 0.16f)));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(br, 4.5f, 4.5f),
                                         Solid(rt, D2D1::ColorF(fCols[b].r, fCols[b].g, fCols[b].b, 0.45f)), 0.7f);
                DrawTextStr(rt, fLbls[b], fmtSmall_.Get(), br, fCols[b]);
            }
            if (fmtSmall_) fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

        } else if (wIdx == 1) {
            // === CARD 1 LIVE PREVIEW: 右下角 Toast 提示 (ToastOverlay) ===
            // Simulated Windows taskbar along bottom of stage
            D2D1_RECT_F tbR = D2D1::RectF(stR.left, stR.bottom - 18.0f, stR.right, stR.bottom);
            rt->FillRectangle(tbR, Solid(rt, D2D1::ColorF(0.05f, 0.08f, 0.14f, 0.85f)));
            rt->DrawLine({stR.left, tbR.top}, {stR.right, tbR.top}, Solid(rt, D2D1::ColorF(1, 1, 1, 0.10f)), 0.8f);
            for (int ic = 0; ic < 4; ++ic) {
                const float ix = stMidX - 30.0f + static_cast<float>(ic) * 16.0f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(ix, tbR.top + 4.0f, ix + 10.0f, tbR.bottom - 4.0f), 2.5f, 2.5f),
                                         Solid(rt, D2D1::ColorF(1, 1, 1, ic == 1 ? 0.55f : 0.22f)));
            }

            // Floating Toast card anchored cleanly above bottom-right of taskbar
            const float tw = std::min(238.0f, stW - 36.0f);
            const float thH = 58.0f;
            const float tl = stR.right - tw - 16.0f;
            const float tt = tbR.top - thH - 12.0f;
            D2D1_RECT_F tR = D2D1::RectF(tl, tt, tl + tw, tt + thH);
            const float dimMul = toastOn ? 1.0f : 0.42f;

            // Shadow
            rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(tl + 2.0f, tt + 4.0f, tl + tw + 2.0f, tt + thH + 4.0f), 11.0f, 11.0f),
                                     Solid(rt, D2D1::ColorF(0, 0, 0, 0.42f * dimMul)));

            // Exact ToastOverlay vertical theme gradient
            D2D1_COLOR_F topCol = p.isLight
                ? ThemeRgb(0xFFFFFF, (p.isLiquidGlass ? 0.88f : 0.96f) * dimMul)
                : ThemeRgb(p.isLiquidGlass ? 0x1A2438 : p.bgTopRgb, (p.isLiquidGlass ? 0.86f : 0.95f) * dimMul);
            D2D1_COLOR_F botCol = p.isLight
                ? ThemeRgb(0xEEF4FC, (p.isLiquidGlass ? 0.90f : 0.98f) * dimMul)
                : ThemeRgb(p.bgBotRgb, (p.isLiquidGlass ? 0.92f : 0.98f) * dimMul);
            D2D1_GRADIENT_STOP tStops[2] = {{0.0f, topCol}, {1.0f, botCol}};
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> tStopCol;
            rt->CreateGradientStopCollection(tStops, 2, &tStopCol);
            Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> tBg;
            rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({tl, tt}, {tl, tt + thH}), tStopCol.Get(), &tBg);
            rt->FillRoundedRectangle(D2D1::RoundedRect(tR, 11.0f, 11.0f), tBg.Get());

            // Ambient radial glow behind icon badge
            const D2D1_COLOR_F acc = ThemeRgb(p.accentSuccess, dimMul);
            D2D1_GRADIENT_STOP glStops[2] = {
                {0.0f, D2D1::ColorF(acc.r, acc.g, acc.b, p.isLight ? 0.16f : 0.24f)},
                {1.0f, D2D1::ColorF(acc.r, acc.g, acc.b, 0.0f)}
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> glCol;
            rt->CreateGradientStopCollection(glStops, 2, &glCol);
            Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> glBr;
            rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({tl + 28.0f, tt + thH * 0.5f}, {0, 0}, 44.0f, 32.0f), glCol.Get(), &glBr);
            rt->PushAxisAlignedClip(tR, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            rt->FillRectangle(tR, glBr.Get());
            rt->PopAxisAlignedClip();

            // Rim + left accent indicator + icon badge + text
            rt->DrawRoundedRectangle(D2D1::RoundedRect(tR, 11.0f, 11.0f),
                                     Solid(rt, ThemeRgb(p.isLight ? p.borderRgb : p.accentPrimary, 0.55f * dimMul)), 1.1f);
            D2D1_RECT_F icoR = D2D1::RectF(tl + 12.0f, tt + 13.0f, tl + 44.0f, tt + 45.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(icoR, 8.5f, 8.5f), Solid(rt, D2D1::ColorF(acc.r, acc.g, acc.b, 0.18f * dimMul)));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(icoR, 8.5f, 8.5f), Solid(rt, D2D1::ColorF(acc.r, acc.g, acc.b, 0.55f * dimMul)), 1.0f);
            rt->FillEllipse(D2D1::Ellipse({tl + 28.0f, tt + 29.0f}, 5.5f, 5.5f), Solid(rt, acc));

            DrawTextStr(rt, L"移动模式", fmtCardTitle_.Get(),
                        D2D1::RectF(tl + 54.0f, tt + 10.0f, tl + tw - 12.0f, tt + 31.0f), ThemeRgb(p.textPrimary, dimMul));
            DrawTextStr(rt, L"边缘平滑平移 · 皮肤实时联动", fmtSmall_.Get(),
                        D2D1::RectF(tl + 54.0f, tt + 31.0f, tl + tw - 12.0f, tt + 50.0f), ThemeRgb(p.textMuted, dimMul));

            if (!toastOn && fmtSmall_) {
                D2D1_RECT_F muteR = D2D1::RectF(stR.left + 12.0f, stR.top + 10.0f, stR.left + 98.0f, stR.top + 30.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(muteR, 6.0f, 6.0f), Solid(rt, ThemeRgb(0xF59E0B, 0.20f)));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(muteR, 6.0f, 6.0f), Solid(rt, ThemeRgb(0xF59E0B, 0.55f)), 0.9f);
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextStr(rt, L"已静默隐藏", fmtSmall_.Get(), muteR, kAmber);
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }

        } else if (wIdx == 2) {
            // === CARD 2 LIVE PREVIEW: 四合一截屏动作条 & Snipaste 悬浮贴图 ===
            const D2D1_COLOR_F accPri = ThemeRgb(p.accentPrimary);
            const D2D1_COLOR_F accSuc = ThemeRgb(p.accentSuccess);
            const D2D1_COLOR_F accCap = ThemeRgb(p.accentCapture);
            const D2D1_COLOR_F barBg  = p.isLight ? ThemeRgb(0xF6F9FE, 0.96f) : ThemeRgb(p.bgTopRgb, 0.95f);
            const D2D1_COLOR_F barRim = p.isLight ? ThemeRgb(p.borderRgb, 0.85f) : ThemeRgb(p.accentPrimary, 0.65f);

            // Left area: Dimmed capture selection box + 4-button floating action bar
            const float selL = stR.left + 16.0f;
            const float selT = stR.top + 16.0f;
            const float selW = std::min(182.0f, stW * 0.54f);
            const float selH = 54.0f;
            D2D1_RECT_F selR = D2D1::RectF(selL, selT, selL + selW, selT + selH);

            // Lightened selected region + crisp accent border + 4 corner handles
            rt->FillRectangle(selR, Solid(rt, D2D1::ColorF(1, 1, 1, 0.11f)));
            rt->DrawRectangle(selR, Solid(rt, accPri), 1.6f);
            const D2D1_POINT_2F corners[4] = {{selR.left, selR.top}, {selR.right, selR.top}, {selR.left, selR.bottom}, {selR.right, selR.bottom}};
            for (const auto& pt : corners) {
                rt->FillRectangle(D2D1::RectF(pt.x - 3.0f, pt.y - 3.0f, pt.x + 3.0f, pt.y + 3.0f), Solid(rt, ThemeRgb(0xFFFFFF)));
                rt->DrawRectangle(D2D1::RectF(pt.x - 3.0f, pt.y - 3.0f, pt.x + 3.0f, pt.y + 3.0f), Solid(rt, accPri), 1.0f);
            }
            // Coordinate pill on top-left of selection
            D2D1_RECT_F dimR = D2D1::RectF(selL + 6.0f, selT + 6.0f, selL + 78.0f, selT + 22.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(dimR, 4.0f, 4.0f), Solid(rt, barBg));
            if (fmtSmall_) {
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextStr(rt, L"860 × 520", fmtSmall_.Get(), dimR, ThemeRgb(p.textPrimary));
            }

            // 4-Action Floating Bar right below selection
            D2D1_RECT_F actBar = D2D1::RectF(selL, selR.bottom + 8.0f, selL + selW, selR.bottom + 34.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(actBar, 7.0f, 7.0f), Solid(rt, barBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(actBar, 7.0f, 7.0f), Solid(rt, barRim), 1.0f);

            const wchar_t* acts[4] = {L"捕获", L"贴图", L"识字", L"翻译"};
            const D2D1_COLOR_F actCols[4] = {accSuc, accPri, kCyan, accCap};
            const float abW = (selW - 14.0f) / 4.0f;
            for (int a = 0; a < 4; ++a) {
                const float ax = actBar.left + 4.0f + static_cast<float>(a) * (abW + 2.0f);
                D2D1_RECT_F ar = D2D1::RectF(ax, actBar.top + 4.0f, ax + abW, actBar.bottom - 4.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(ar, 4.5f, 4.5f), Solid(rt, D2D1::ColorF(actCols[a].r, actCols[a].g, actCols[a].b, 0.20f)));
                DrawTextStr(rt, acts[a], fmtSmall_.Get(), ar, actCols[a]);
            }

            // Right area: Floating Snipaste-style Pin Card with glowing accent DWM border
            const float pinL = selR.right + 16.0f;
            const float pinR = stR.right - 16.0f;
            if (pinR - pinL > 72.0f) {
                D2D1_RECT_F pCard = D2D1::RectF(pinL, stR.top + 18.0f, pinR, stR.bottom - 18.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pCard.left + 3.0f, pCard.top + 5.0f, pCard.right + 3.0f, pCard.bottom + 5.0f), 9.0f, 9.0f),
                                         Solid(rt, D2D1::ColorF(0, 0, 0, 0.45f)));
                rt->FillRoundedRectangle(D2D1::RoundedRect(pCard, 8.0f, 8.0f), Solid(rt, p.isLight ? ThemeRgb(0xF8FAFC) : ThemeRgb(0x162033)));
                // Mini content lines inside pinned screenshot
                const float pw = pCard.right - pCard.left - 20.0f;
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pCard.left + 10.0f, pCard.top + 30.0f, pCard.left + 10.0f + pw * 0.85f, pCard.top + 37.0f), 3.0f, 3.0f),
                                         Solid(rt, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.55f)));
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pCard.left + 10.0f, pCard.top + 44.0f, pCard.left + 10.0f + pw * 0.65f, pCard.top + 50.0f), 3.0f, 3.0f),
                                         Solid(rt, ThemeRgb(p.textMuted, 0.35f)));
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(pCard.left + 10.0f, pCard.top + 56.0f, pCard.left + 10.0f + pw * 0.90f, pCard.top + 62.0f), 3.0f, 3.0f),
                                         Solid(rt, ThemeRgb(p.textMuted, 0.25f)));
                // Glowing Pin border + badge
                rt->DrawRoundedRectangle(D2D1::RoundedRect(pCard, 8.0f, 8.0f), Solid(rt, accPri), 1.8f);
                D2D1_RECT_F badgeR = D2D1::RectF(pCard.left + 8.0f, pCard.top + 7.0f, pCard.left + 64.0f, pCard.top + 23.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(badgeR, 4.5f, 4.5f), Solid(rt, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.22f)));
                DrawTextStr(rt, L"置顶贴图", fmtSmall_.Get(), badgeR, accPri);
            }
            if (fmtSmall_) fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);

        } else {
            // === CARD 3 LIVE PREVIEW: 聚光灯 Spotlight & 按键实时回显 KeyCast ===
            const D2D1_COLOR_F accPri = ThemeRgb(p.accentPrimary);
            // Dimmed spotlight veil over stage
            rt->FillRectangle(stR, Solid(rt, D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.45f)));

            // Illuminated Spotlight radial circle + glowing accent ring
            const D2D1_POINT_2F spC{stR.left + stW * 0.28f, stR.top + 48.0f};
            D2D1_GRADIENT_STOP spStops[3] = {
                {0.0f, D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.24f)},
                {0.78f, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.16f)},
                {1.0f, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.0f)}
            };
            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> spCol;
            rt->CreateGradientStopCollection(spStops, 3, &spCol);
            Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> spBr;
            rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(spC, {0, 0}, 42.0f, 42.0f), spCol.Get(), &spBr);
            rt->FillEllipse(D2D1::Ellipse(spC, 42.0f, 42.0f), spBr.Get());
            rt->DrawEllipse(D2D1::Ellipse(spC, 31.0f, 31.0f), Solid(rt, D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.85f)), 2.0f);

            // Crisp miniature arrow cursor inside Spotlight circle
            Microsoft::WRL::ComPtr<ID2D1Factory> rtFac;
            rt->GetFactory(&rtFac);
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> curGeo;
            if (rtFac && SUCCEEDED(rtFac->CreatePathGeometry(&curGeo))) {
                Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
                if (SUCCEEDED(curGeo->Open(&sink))) {
                    sink->BeginFigure({spC.x - 4.0f, spC.y - 7.0f}, D2D1_FIGURE_BEGIN_FILLED);
                    sink->AddLine({spC.x - 4.0f, spC.y + 8.0f});
                    sink->AddLine({spC.x + 0.5f, spC.y + 4.0f});
                    sink->AddLine({spC.x + 6.5f, spC.y + 4.0f});
                    sink->EndFigure(D2D1_FIGURE_END_CLOSED);
                    sink->Close();
                    rt->FillGeometry(curGeo.Get(), Solid(rt, ThemeRgb(0xFFFFFF)));
                    rt->DrawGeometry(curGeo.Get(), Solid(rt, ThemeRgb(0x0F172A)), 1.0f);
                }
            }

            // Floating KeyCast Frosted Keycap Capsules (Ctrl + Shift + K)
            const D2D1_COLOR_F kcBg  = p.isLight ? ThemeRgb(0xF8FAFC, 0.94f) : ThemeRgb(p.bgTopRgb, 0.92f);
            const D2D1_COLOR_F kcRim = D2D1::ColorF(accPri.r, accPri.g, accPri.b, 0.78f);
            const D2D1_COLOR_F kcTxt = ThemeRgb(p.textPrimary);

            const wchar_t* keys[3] = {L"Ctrl", L"Shift", L"K"};
            const float kw[3] = {52.0f, 58.0f, 34.0f};
            const float totalKw = kw[0] + kw[1] + kw[2] + 24.0f;
            float kx = std::max(stR.left + stW * 0.44f, stR.right - totalKw - 18.0f);
            const float ky = stR.bottom - 44.0f;

            for (int k = 0; k < 3; ++k) {
                D2D1_RECT_F kr = D2D1::RectF(kx, ky, kx + kw[k], ky + 30.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(D2D1::RectF(kr.left + 1.5f, kr.top + 3.0f, kr.right + 1.5f, kr.bottom + 3.0f), 8.0f, 8.0f),
                                         Solid(rt, D2D1::ColorF(0, 0, 0, 0.42f)));
                rt->FillRoundedRectangle(D2D1::RoundedRect(kr, 7.5f, 7.5f), Solid(rt, kcBg));
                rt->DrawRoundedRectangle(D2D1::RoundedRect(kr, 7.5f, 7.5f), Solid(rt, kcRim), 1.3f);
                DrawTextStr(rt, keys[k], fmtMono_.Get(), kr, kcTxt);
                kx += kw[k];
                if (k < 2) {
                    DrawTextStr(rt, L"+", fmtMono_.Get(), D2D1::RectF(kx, ky, kx + 12.0f, ky + 30.0f), accPri);
                    kx += 12.0f;
                }
            }
        }

        rt->PopAxisAlignedClip();
        rt->DrawRoundedRectangle(D2D1::RoundedRect(stR, 10.0f, 10.0f),
                                 Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha * 0.85f)), 1.0f);

        // --- BOTTOM PER-WIDGET THEME PICKER BAR ---
        const float barTop = cy + 174.0f;
        const bool isFollow = (ws.overrideIdx < 0);
        D2D1_RECT_F folR = D2D1::RectF(cx + 14.0f, barTop, cx + 80.0f, barTop + 26.0f);
        const bool folHov = (hoveredId_ == ws.baseThemeId);
        rt->FillRoundedRectangle(D2D1::RoundedRect(folR, 7.0f, 7.0f),
                                 Solid(rt, isFollow
                                     ? D2D1::ColorF(ws.acc.r, ws.acc.g, ws.acc.b, th.isLight ? 0.18f : 0.24f)
                                     : ThemeRgb(folHov ? th.btnHoverRgb : th.grooveRgb, folHov ? th.btnHoverAlpha : th.grooveAlpha)));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(folR, 7.0f, 7.0f),
                                 Solid(rt, isFollow ? ws.acc : ThemeRgb(th.borderRgb, th.borderAlpha * 0.80f)),
                                 isFollow ? 1.3f : 0.9f);
        if (fmtSmall_) {
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            DrawTextStr(rt, L"跟随全局", fmtSmall_.Get(), folR, isFollow ? (th.isLight ? ws.acc : ThemeRgb(0xFFFFFF)) : cMuted);
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }

        // 6 Dual-Tone Circular Theme Swatch Dots
        for (int t = 0; t < kThemeCount; ++t) {
            const float dx = cx + 88.0f + static_cast<float>(t) * 28.0f;
            const D2D1_POINT_2F dotC{dx + 12.0f, barTop + 13.0f};
            const ControlId dotId = static_cast<ControlId>(static_cast<int>(ws.baseThemeId) + 1 + t);
            const bool dotSel = (ws.overrideIdx == t);
            const bool dotHov = (hoveredId_ == dotId);
            const ThemePalette& tp = kThemes[t];
            const D2D1_COLOR_F tAcc = ThemeRgb(tp.accentPrimary);

            if (dotSel || dotHov) {
                rt->DrawEllipse(D2D1::Ellipse(dotC, 11.2f, 11.2f),
                                Solid(rt, dotSel ? tAcc : ThemeRgb(th.textPrimary, 0.45f)), dotSel ? 1.8f : 1.1f);
            }
            rt->FillEllipse(D2D1::Ellipse(dotC, 8.2f, 8.2f), Solid(rt, ThemeRgb(tp.bgTopRgb)));
            rt->FillEllipse(D2D1::Ellipse({dotC.x + 2.2f, dotC.y + 2.2f}, 3.6f, 3.6f), Solid(rt, tAcc));
            rt->DrawEllipse(D2D1::Ellipse(dotC, 8.2f, 8.2f),
                            Solid(rt, ThemeRgb(tp.isLight ? 0x94A3B8 : 0xFFFFFF, tp.isLight ? 0.65f : 0.25f)), 0.9f);
        }

        // Right-aligned active skin status label
        std::wstring statusTxt = isFollow
            ? (std::wstring(L"跟随 · ") + std::wstring(kShortNames[resolvedIdx]))
            : (std::wstring(L"独立 · ") + std::wstring(kShortNames[resolvedIdx]));
        if (fmtSmall_) {
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_TRAILING);
            DrawTextStr(rt, statusTxt, fmtSmall_.Get(),
                        D2D1::RectF(cx + 258.0f, barTop, cx + compColW - 14.0f, barTop + 26.0f),
                        isFollow ? cDim : ws.acc);
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        }
    }
}

// === PAGE 3: AI 引擎 (Unified DeepSeek / OpenAI API Hub shared by Snap & SmartClicker) ===
void WorkbenchWindow::DrawSnapPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);

    const SnapMetrics m = CalcSnapMetrics(f);

    DrawTextStr(rt, L"AI 引擎", fmtPageTitle_.Get(), D2D1::RectF(f.contentX, m.headerY, f.contentX + 260.0f, m.headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"集中管理 DeepSeek / OpenAI 兼容 API Key 与模型参数，一次配置全工作台所有 AI 能力自动共享",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, m.headerY + 30.0f, f.contentX + f.contentW, m.headerY + 50.0f), cMuted);

    const bool hasKey = !snapCfg_.apiKey.empty();
    const D2D1_COLOR_F kbdBgCol  = ThemeRgb(th.keycapRgb, th.keycapAlpha);
    const D2D1_COLOR_F kbdRimCol = ThemeRgb(th.borderRgb, th.borderAlpha * 0.75f);

    // --- LEFT CARD: 统一云端 API 配置 ---
    DrawCard(rt, D2D1::RectF(m.leftX, m.cardY, m.leftX + m.colW, m.cardY + m.cardH),
             L"DeepSeek / OpenAI 接口配置", hasKey ? L"已就绪" : L"未配置 Key", hasKey ? kGreen : kAmber, th);
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;

        std::wstring maskedKey = L"未设置（点击下方按钮填写，或设置 DEEPSEEK_API_KEY）";
        if (hasKey) {
            if (snapCfg_.apiKey.size() > 8) {
                maskedKey = snapCfg_.apiKey.substr(0, 4) + L"••••••••" + snapCfg_.apiKey.substr(snapCfg_.apiKey.size() - 4);
            } else {
                maskedKey = L"••••••••（已配置）";
            }
        }

        struct InfoRow { std::wstring_view label; std::wstring val; };
        const InfoRow infos[3] = {
            {L"API Key（所有 AI 模块共用）", maskedKey},
            {L"Base URL（支持任意 OpenAI 兼容中转）", snapCfg_.baseUrl.empty() ? L"https://api.deepseek.com" : snapCfg_.baseUrl},
            {L"默认模型名称", snapCfg_.model.empty() ? L"deepseek-flash" : snapCfg_.model},
        };

        for (int i = 0; i < 3; ++i) {
            const float ry = m.cardY + 56.0f + static_cast<float>(i) * 56.0f;
            DrawTextStr(rt, infos[i].label, fmtSmall_.Get(), D2D1::RectF(cx, ry, cx + cw, ry + 18.0f), cDim);
            D2D1_RECT_F boxR = D2D1::RectF(cx, ry + 20.0f, cx + cw, ry + 48.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(boxR, 7.0f, 7.0f), Solid(rt, kbdBgCol));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(boxR, 7.0f, 7.0f), Solid(rt, kbdRimCol), 1.0f);
            DrawTextStr(rt, infos[i].val, fmtSmall_.Get(),
                        D2D1::RectF(boxR.left + 12.0f, boxR.top, boxR.right - 12.0f, boxR.bottom),
                        (i == 0 && !hasKey) ? kAmber : cPrimary);
        }

        const float togY = m.cardY + 234.0f;
        DrawTextStr(rt, L"开启深度思考模式（关闭时翻译首字与规划最快）", fmtLabel_.Get(),
                    D2D1::RectF(cx, togY - 2.0f, cx + cw - 58.0f, togY + 26.0f), cMuted);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, togY, cx + cw, togY + 24.0f),
                   snapCfg_.enableThinking, hoveredId_ == ControlId::ToggleSnapThinking, kAmber, th);

        DrawTextStr(rt, L"配置文件保存在 SilkMark.exe 同目录 deepseek.ini，仅本地读取不上传。", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.cardY + 276.0f, cx + cw, m.cardY + 312.0f), cDim);

        const float btnY = m.cardY + m.cardH - 58.0f;
        DrawPillButton(rt, D2D1::RectF(cx, btnY, cx + cw, btnY + 38.0f),
                       L"⚙ 编辑 API Key 与模型参数...",
                       hoveredId_ == ControlId::BtnSnapApiConfig, true, false, kAmber, th);
    }

    // --- RIGHT CARD: 已接入此引擎的功能模块 ---
    DrawCard(rt, D2D1::RectF(m.rightX, m.cardY, m.rightX + m.colW, m.cardY + m.cardH),
             L"已接入此引擎的功能模块", L"2 云端 + 1 离线", kBlue, th);
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;

        struct Consumer {
            std::wstring_view name;
            std::wstring_view tag;
            std::wstring_view desc;
            D2D1_COLOR_F col;
        };
        const Consumer items[3] = {
            {L"截屏 AI 流式翻译",        hasKey ? L"共享云端 · 就绪" : L"需配置 Key",
             L"框选屏幕英文/外文后秒出流式译文与重点词汇，支持弹窗调字号与换肤。", kViolet},
            {L"智点 AI 一句话脚本规划",  hasKey ? L"共享云端 · 就绪" : L"离线规则降级",
             L"自然语言生成 JSON 自动化步骤；未配 Key 时自动启用本地中文规则解析器。", kCyan},
            {L"Windows 原生离线识字 OCR", L"100% 本地免费",
             L"内置 WinRT Windows.Media.Ocr + 1.5× 放大，无网络、无 Key 即可使用。", kGreen},
        };

        for (int i = 0; i < 3; ++i) {
            const float ry = m.cardY + 58.0f + static_cast<float>(i) * 86.0f;
            D2D1_RECT_F boxR = D2D1::RectF(cx, ry, cx + cw, ry + 74.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(boxR, 10.0f, 10.0f), Solid(rt, kbdBgCol));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(boxR, 10.0f, 10.0f), Solid(rt, kbdRimCol), 1.0f);

            rt->FillEllipse(D2D1::Ellipse({boxR.left + 16.0f, boxR.top + 22.0f}, 4.0f, 4.0f), Solid(rt, items[i].col));
            DrawTextStr(rt, items[i].name, fmtCardTitle_.Get(),
                        D2D1::RectF(boxR.left + 28.0f, boxR.top + 10.0f, boxR.right - 122.0f, boxR.top + 32.0f), cPrimary);

            if (fmtSmall_) {
                D2D1_RECT_F tagR = D2D1::RectF(boxR.right - 116.0f, boxR.top + 11.0f, boxR.right - 10.0f, boxR.top + 31.0f);
                rt->FillRoundedRectangle(D2D1::RoundedRect(tagR, 5.5f, 5.5f),
                                         Solid(rt, D2D1::ColorF(items[i].col.r, items[i].col.g, items[i].col.b, 0.16f)));
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                DrawTextStr(rt, items[i].tag, fmtSmall_.Get(), tagR, items[i].col);
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }

            DrawTextStr(rt, items[i].desc, fmtSmall_.Get(),
                        D2D1::RectF(boxR.left + 14.0f, boxR.top + 36.0f, boxR.right - 14.0f, boxR.bottom - 8.0f), cMuted);
        }

        const float btnY = m.cardY + m.cardH - 58.0f;
        const float halfW = (cw - 12.0f) * 0.5f;
        DrawPillButton(rt, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f),
                       L"前往「截屏与贴图」→", hoveredId_ == ControlId::BtnAiJumpCapture, false, false, kViolet, th);
        DrawPillButton(rt, D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f),
                       L"前往「智点 AI」→", hoveredId_ == ControlId::BtnAiJumpClicker, false, false, kCyan, th);
    }
}

// === MASTER RENDER ===
bool WorkbenchWindow::RenderToRenderTarget(ID2D1RenderTarget* rt, float w, float h,
                                           bool glassPassActive, bool clearTransparent) {
    if (!rt) return false;
    glassPassActive_ = glassPassActive;
    EnsureLayout(w, h);

    const CanvasFrame f = CalcCanvasFrame(w, h);
    const ThemePalette& th = ActiveTheme();
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kRed     = ThemeRgb(th.accentDanger);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);

    rt->BeginDraw();
    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);
    rt->SetTransform(D2D1::Matrix3x2F::Identity());

    if (!glassPassActive) {
        D2D1_GRADIENT_STOP bgStops[2] = {
            {0.0f, ThemeRgb(th.bgTopRgb, th.bgTopAlpha)},
            {1.0f, ThemeRgb(th.bgBotRgb, th.bgBotAlpha)}
        };
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> bgCol;
        rt->CreateGradientStopCollection(bgStops, 2, &bgCol);
        Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> bgBrush;
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {0, h}), bgCol.Get(), &bgBrush);

        D2D1_GRADIENT_STOP g1[2] = {{0.0f, ThemeRgb(th.glow1Rgb, th.glow1Alpha)}, {1.0f, ThemeRgb(th.glow1Rgb, 0.0f)}};
        D2D1_GRADIENT_STOP g2[2] = {{0.0f, ThemeRgb(th.glow2Rgb, th.glow2Alpha)}, {1.0f, ThemeRgb(th.glow2Rgb, 0.0f)}};
        Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> gc1, gc2;
        rt->CreateGradientStopCollection(g1, 2, &gc1);
        rt->CreateGradientStopCollection(g2, 2, &gc2);
        Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> glow1, glow2;
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({140, 40}, {0, 0}, 440, 260), gc1.Get(), &glow1);
        rt->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties({w - 140, 40}, {0, 0}, 420, 260), gc2.Get(), &glow2);

        rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
        rt->FillRectangle(D2D1::RectF(0, 0, w, h), bgBrush.Get());
        if (glow1) rt->FillRectangle(D2D1::RectF(0, 0, w, h), glow1.Get());
        if (glow2) rt->FillRectangle(D2D1::RectF(0, 0, w, h), glow2.Get());
    } else if (clearTransparent) {
        rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    }

    // === TITLEBAR ===
    if (!logoPixels_.empty() && logoW_ > 0 && logoH_ > 0) {
        Microsoft::WRL::ComPtr<ID2D1Bitmap> drawBmp;
        if (rt == logoBitmapOwner_ && logoBitmap_) {
            drawBmp = logoBitmap_;
        } else {
            D2D1_BITMAP_PROPERTIES bp = D2D1::BitmapProperties(
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
                96.0f, 96.0f
            );
            if (SUCCEEDED(rt->CreateBitmap(D2D1::SizeU(logoW_, logoH_), logoPixels_.data(), logoW_ * 4, bp, &drawBmp))) {
                if (rt == static_cast<ID2D1RenderTarget*>(glassRenderer_.GetD2DContext())) {
                    logoBitmap_ = drawBmp;
                    logoBitmapOwner_ = rt;
                }
            }
        }
        if (drawBmp) {
            rt->DrawBitmap(drawBmp.Get(), D2D1::RectF(20, 14, 52, 46), 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }
    }

    DrawTextStr(rt, L"SilkMark", fmtBrand_.Get(), D2D1::RectF(60, 14, 144, 46), cPrimary);

    if (fmtMono_) {
        D2D1_ROUNDED_RECT verR = D2D1::RoundedRect(D2D1::RectF(146, 20, 190, 40), 5.5f, 5.5f);
        rt->FillRoundedRectangle(verR, Solid(rt, ThemeRgb(th.btnRgb, th.btnAlpha)));
        DrawTextStr(rt, kAppVersion, fmtMono_.Get(), D2D1::RectF(146, 20, 190, 40), cMuted);
    }

    DrawTextStr(rt, isFullscreen_ ? L"·  全屏工作台（F11 / 双击顶栏切换窗口）" : L"·  悬浮工作台（拖拽空白处移动 · F11 全屏）",
                fmtSmall_.Get(), D2D1::RectF(204.0f, 14.0f, w - 260.0f, 46.0f), cDim);

    std::wstring quickCapTxt = L"截屏 " + FormatBindingPacked(state_.bindScreenshot.load(std::memory_order_relaxed));
    if (quickCapTxt.size() > 13) quickCapTxt = L"立即截屏";
    DrawPillButton(rt, D2D1::RectF(w - 246.0f, 15.0f, w - 128.0f, 45.0f), quickCapTxt,
                   hoveredId_ == ControlId::BtnQuickCapture, true, false, kViolet, th);
    DrawPillButton(rt, D2D1::RectF(w - 118.0f, 15.0f, w - 88.0f, 45.0f), L"—",
                   hoveredId_ == ControlId::BtnMinimize, false, false, kBlue, th);
    DrawPillButton(rt, D2D1::RectF(w - 82.0f, 15.0f, w - 52.0f, 45.0f), isFullscreen_ ? L"❐" : L"□",
                   hoveredId_ == ControlId::BtnToggleFullscreen, false, false, kBlue, th);
    DrawPillButton(rt, D2D1::RectF(w - 46.0f, 15.0f, w - 16.0f, 45.0f), L"×",
                   hoveredId_ == ControlId::BtnClose, false, true, kRed, th);

    rt->DrawLine({0, kTitlebarHeight}, {w, kTitlebarHeight}, Solid(rt, ThemeRgb(th.sepRgb, th.sepAlpha)), 1.0f);

    // === LEFT EXTENSIBLE SIDEBAR ===
    DrawSidebar(rt, f, th);

    // === SCROLLABLE RIGHT MAIN CANVAS ===
    rt->PushAxisAlignedClip(D2D1::RectF(f.viewLeft - 6.0f, f.viewTop, w, f.viewBottom), D2D1_ANTIALIAS_MODE_ALIASED);
    if (scrollY_ > 0.01f) {
        rt->SetTransform(D2D1::Matrix3x2F::Translation(0.0f, -scrollY_));
    }
    if (activePage_ == 0) {
        DrawGeneralPage(rt, f, th);
    } else if (activePage_ == 1) {
        DrawCaptureHubPage(rt, f, th);
    } else if (activePage_ == 2) {
        DrawSmartClickerPage(rt, f, th);
    } else if (activePage_ == 3) {
        DrawSnapPage(rt, f, th);
    } else if (activePage_ == 4) {
        DrawThemesPage(rt, f, th);
    } else {
        DrawShortcutsPage(rt, f, th);
    }
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    rt->PopAxisAlignedClip();

    // Sleek vertical scrollbar thumb when content exceeds viewport height.
    if (maxScrollY_ > 1.0f) {
        const float trackTop = f.viewTop + 12.0f;
        const float trackBot = f.viewBottom - 12.0f;
        const float trackH   = std::max(40.0f, trackBot - trackTop);
        const float viewH    = f.viewBottom - f.viewTop;
        const float ratio    = std::clamp(viewH / (viewH + maxScrollY_), 0.15f, 0.90f);
        const float thumbH   = trackH * ratio;
        const float thumbY   = trackTop + (trackH - thumbH) * (scrollY_ / maxScrollY_);
        D2D1_ROUNDED_RECT sbThumb = D2D1::RoundedRect(D2D1::RectF(w - 10.0f, thumbY, w - 4.0f, thumbY + thumbH), 3.0f, 3.0f);
        rt->FillRoundedRectangle(sbThumb, Solid(rt, ThemeRgb(th.textMuted, 0.35f)));
    }

    // === FOOTER BAR ===
    const float footerTop = h - kFooterHeight;
    rt->DrawLine({0, footerTop}, {w, footerTop}, Solid(rt, ThemeRgb(th.sepRgb, th.sepAlpha)), 1.0f);
    std::wstring_view foot = (activePage_ == 3)
        ? L"统一 AI 引擎一次配置，截屏翻译与智点 AI 实时共享 · 配置文件仅本地读写 · 最小化后 0% CPU"
        : (activePage_ == 4
            ? L"6 套主题统一 DXGI 翻转交换链秒切，支持联动同步全部弹窗与演示浮层 · 隐藏至托盘立即释放显存（0% CPU）"
            : (activePage_ == 5
                ? L"所有快捷键与自启设置实时生效并自动保存 · — 最小化至任务栏 · × 或 Esc 隐藏到托盘（0% CPU）"
                : L"全屏可扩展工作区 · — 最小化至任务栏 · × 或 Esc 隐藏至托盘（均立即释放显存、保持 0% CPU）"));
    DrawTextStr(rt, foot, fmtSmall_.Get(), D2D1::RectF(20.0f, footerTop, w - 130.0f, h), cDim);

    const float fy = footerTop + 11.0f;
    DrawPillButton(rt, D2D1::RectF(w - 108.0f, fy, w - 20.0f, fy + 32.0f), L"彻底退出",
                   hoveredId_ == ControlId::BtnQuitApp, false, true, kRed, th);

    if (!glassPassActive && !isFullscreen_) {
        rt->DrawRectangle(D2D1::RectF(0.5f, 0.5f, w - 0.5f, h - 0.5f),
                          Solid(rt, ThemeRgb(th.borderRgb, th.borderAlpha)), 1.0f);
    }

    HRESULT hr = rt->EndDraw();
    glassPassActive_ = false;
    return SUCCEEDED(hr);
}

void WorkbenchWindow::OnPaint() {
    if (!hwnd_ || !IsWindowVisible(hwnd_) || IsIconic(hwnd_)) return;
    const ThemePalette& th = ActiveTheme();

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    const UINT wPx = static_cast<UINT>(std::max<LONG>(1, rc.right - rc.left));
    const UINT hPx = static_cast<UINT>(std::max<LONG>(1, rc.bottom - rc.top));
    const float scale = GetDpiScale();
    const float dpi   = scale * 96.0f;

    if (!glassRenderer_.IsReady()) {
        scratchBrush_.Reset();
        scratchBrushOwner_ = nullptr;
        logoBitmap_.Reset();
        logoBitmapOwner_ = nullptr;
        visionPreviewBmp_.Reset();
        visionPreviewBmpOwner_ = nullptr;
        uploadedPreviewGen_ = 0;
        if (!glassRenderer_.Initialize(hwnd_, wPx, hPx)) {
            return;
        }
        uiLayerDirty_ = true;
    } else {
        glassRenderer_.Resize(wPx, hPx, dpi);
    }

    const float wDip = static_cast<float>(wPx) / scale;
    const float hDip = static_cast<float>(hPx) / scale;

    bool ok = true;
    if (th.isLiquidGlass) {
        if (!glassRenderer_.HasBackdrop()) {
            glassRenderer_.SetCapturePaused(false);
            glassRenderer_.CaptureBackdropSync(hwnd_);
            glassRenderer_.StartLiveCapture(hwnd_);
        }

        if (uiLayerDirty_) {
            if (auto* d2d = glassRenderer_.PrepareUILayerContext(dpi)) {
                ok = RenderToRenderTarget(d2d, wDip, hDip, true, true);
                if (ok) uiLayerDirty_ = false;
            }
        }

        if (ok) {
            int winLeft = dragWinX_;
            int winTop  = dragWinY_;
            if (!isDraggingWindow_) {
                RECT wr{};
                GetWindowRect(hwnd_, &wr);
                winLeft = wr.left;
                winTop  = wr.top;
            }

            const auto& cards = CollectGlassCards(wDip, hDip);
            glassRenderer_.RenderGlassBackground(th, scale, winLeft, winTop, mouseXpx_, mouseYpx_, cards, isFullscreen_);
            ok = glassRenderer_.CompositeUILayer(dpi);
            if (ok) ok = glassRenderer_.Present();
        }
    } else {
        if (auto* d2d = glassRenderer_.PrepareBackbufferContext(dpi)) {
            ok = RenderToRenderTarget(d2d, wDip, hDip, false, false);
            if (ok) {
                uiLayerDirty_ = false;
                ok = glassRenderer_.Present();
            }
        }
    }

    if (!ok) {
        ReleaseRenderTarget();
        uiLayerDirty_ = true;
        if (!recoveringDevice_) {
            recoveringDevice_ = true;
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    } else {
        recoveringDevice_ = false;
    }
}

void WorkbenchWindow::HandleSliderDrag(ControlId id, float xDip) {
    if (id == ControlId::SliderZoomSpeed) {
        float norm = (xDip - sliderZoomTrack_.left) / std::max(1.0f, sliderZoomTrack_.right - sliderZoomTrack_.left);
        norm = std::clamp(norm, 0.0f, 1.0f);
        float val = 1.08f + norm * (1.32f - 1.08f);
        val = std::round(val * 100.0f) / 100.0f;
        state_.wheelZoomFactor.store(val, std::memory_order_relaxed);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else if (id == ControlId::SliderStrokeWidth) {
        float norm = (xDip - sliderWidthTrack_.left) / std::max(1.0f, sliderWidthTrack_.right - sliderWidthTrack_.left);
        norm = std::clamp(norm, 0.0f, 1.0f);
        float val = 2.0f + norm * (8.0f - 2.0f);
        val = std::round(val * 2.0f) / 2.0f;
        state_.strokeWidth.store(val, std::memory_order_relaxed);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
    } else {
        if (!HandleSmartClickerSlider(id, xDip) && !HandleCaptureHubSlider(id, xDip)) {
            HandlePresenterSlider(id, xDip);
        }
    }
}

void WorkbenchWindow::HandleClick(ControlId id, float xDip) {
    const bool isSlotClick = (static_cast<int>(id) >= static_cast<int>(ControlId::KeySlot0) &&
                              static_cast<int>(id) <= static_cast<int>(ControlId::KeySlot6));
    if (recordingSlot_ >= 0 && !isSlotClick) {
        CancelRecording();
    }

    switch (id) {
    case ControlId::TabGeneral:
        if (activePage_ == 0) return;
        activePage_ = 0;
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::TabCaptureHub:
    case ControlId::BtnAiJumpCapture:
        if (activePage_ == 1) return;
        activePage_ = 1;
        snapCfg_ = silk::snap::LoadSnapConfig();
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::TabSmartClicker:
    case ControlId::BtnAiJumpClicker:
        if (activePage_ == 2) return;
        activePage_ = 2;
        snapCfg_ = silk::snap::LoadSnapConfig();
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::TabAiEngine:
        if (activePage_ == 3) return;
        activePage_ = 3;
        snapCfg_ = silk::snap::LoadSnapConfig();
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::TabThemes:
        if (activePage_ == 4) return;
        activePage_ = 4;
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::TabShortcuts:
    case ControlId::BtnJumpShortcuts:
        if (activePage_ == 5) return;
        activePage_ = 5;
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        break;

    case ControlId::BtnSnapApiConfig:
        snapCfg_ = silk::snap::LoadSnapConfig();
        silk::snap::OpenApiSettingsDialog(hwnd_, snapCfg_);
        break;

    case ControlId::ToggleSnapThinking:
        snapCfg_ = silk::snap::LoadSnapConfig();
        snapCfg_.enableThinking = !snapCfg_.enableThinking;
        silk::snap::SaveSnapConfig(snapCfg_);
        break;

    case ControlId::BtnToggleFullscreen:
    case ControlId::ToggleDefaultFullscreen:
        SetFullscreen(!isFullscreen_, false, true);
        return;

    case ControlId::BtnMinimize:
        // Use SC_MINIMIZE on WS_CAPTION+WM_NCCALCSIZE(0) window so Windows 11 DWM plays native silky minimize animation!
        PostMessageW(hwnd_, WM_SYSCOMMAND, SC_MINIMIZE, 0);
        return;

    case ControlId::BtnClose:
        HideToTray();
        return;

    case ControlId::BtnQuitApp:
        if (cb_.onQuitApp) cb_.onQuitApp();
        return;

    case ControlId::BtnQuickCapture:
    case ControlId::BtnStartCapture:
        HideToTray();
        if (cb_.onStartCapture) cb_.onStartCapture();
        return;

    case ControlId::BtnResetZoom:
        if (cb_.onResetZoom) cb_.onResetZoom();
        return;

    case ControlId::BtnClearLines:
        if (cb_.onClearLines) cb_.onClearLines();
        return;

    case ControlId::SegModeFixed:
        state_.panFollowMode.store(false, std::memory_order_release);
        SaveConfig(state_);
        if (cb_.onModeChanged) cb_.onModeChanged(false);
        break;

    case ControlId::SegModeFollow:
        state_.panFollowMode.store(true, std::memory_order_release);
        SaveConfig(state_);
        if (cb_.onModeChanged) cb_.onModeChanged(true);
        break;

    case ControlId::ToggleFixedClip: {
        bool next = !state_.fixedCursorClip.load(std::memory_order_relaxed);
        state_.fixedCursorClip.store(next, std::memory_order_release);
        SaveConfig(state_);
        if (cb_.onModeChanged) cb_.onModeChanged(state_.panFollowMode.load(std::memory_order_relaxed));
        break;
    }

    case ControlId::SwatchColor0:
    case ControlId::SwatchColor1:
    case ControlId::SwatchColor2:
    case ControlId::SwatchColor3:
    case ControlId::SwatchColor4: {
        int idx = static_cast<int>(id) - static_cast<int>(ControlId::SwatchColor0);
        if (state_.strokeColorIndex.load(std::memory_order_relaxed) == idx) return;
        state_.strokeColorIndex.store(idx, std::memory_order_relaxed);
        SaveConfig(state_);
        break;
    }

    case ControlId::ToggleLaserMode: {
        bool next = !state_.laserMode.load(std::memory_order_relaxed);
        state_.laserMode.store(next, std::memory_order_release);
        SaveConfig(state_);
        break;
    }

    case ControlId::ToggleSmartShape: {
        bool next = !state_.smartShapeSnap.load(std::memory_order_relaxed);
        state_.smartShapeSnap.store(next, std::memory_order_release);
        SaveConfig(state_);
        break;
    }

    case ControlId::SegBtnX2:
        state_.bindDrawBtn.store(PackBinding(0, VK_XBUTTON2), std::memory_order_release);
        state_.bindEraserBtn.store(PackBinding(0, VK_XBUTTON1), std::memory_order_release);
        state_.bindClearLines.store(PackBinding(MOD_SHIFT, VK_XBUTTON2), std::memory_order_release);
        SaveConfig(state_);
        if (cb_.onShortcutsChanged) cb_.onShortcutsChanged();
        break;

    case ControlId::SegBtnX1:
        state_.bindDrawBtn.store(PackBinding(0, VK_XBUTTON1), std::memory_order_release);
        state_.bindEraserBtn.store(PackBinding(0, VK_XBUTTON2), std::memory_order_release);
        state_.bindClearLines.store(PackBinding(MOD_SHIFT, VK_XBUTTON1), std::memory_order_release);
        SaveConfig(state_);
        if (cb_.onShortcutsChanged) cb_.onShortcutsChanged();
        break;

    case ControlId::ToggleToast: {
        bool next = !state_.toastEnabled.load(std::memory_order_relaxed);
        state_.toastEnabled.store(next, std::memory_order_relaxed);
        SaveConfig(state_);
        break;
    }

    case ControlId::ToggleAutoStart:
        if (cb_.isAutoStart && cb_.setAutoStart) {
            bool next = !cb_.isAutoStart();
            cb_.setAutoStart(next);
            autoStartCached_ = next;
        }
        break;

    case ControlId::BtnResetShortcuts:
        ResetDefaultShortcuts(state_);
        SaveConfig(state_);
        if (cb_.onShortcutsChanged) cb_.onShortcutsChanged();
        break;

    case ControlId::KeySlot0:
    case ControlId::KeySlot1:
    case ControlId::KeySlot2:
    case ControlId::KeySlot3:
    case ControlId::KeySlot4:
    case ControlId::KeySlot5:
    case ControlId::KeySlot6: {
        int slot = static_cast<int>(id) - static_cast<int>(ControlId::KeySlot0);
        if (recordingSlot_ == slot) {
            CancelRecording();
        } else {
            BeginRecording(slot);
        }
        return;
    }

    case ControlId::ThemeCard0:
    case ControlId::ThemeCard1:
    case ControlId::ThemeCard2:
    case ControlId::ThemeCard3:
    case ControlId::ThemeCard4:
    case ControlId::ThemeCard5: {
        int themeIdx = static_cast<int>(id) - static_cast<int>(ControlId::ThemeCard0);
        if (state_.themeIndex.load(std::memory_order_relaxed) == themeIdx) return;
        state_.themeIndex.store(themeIdx, std::memory_order_release);
        SaveConfig(state_);
        ApplyWindowBackdrop();
        if (cb_.onThemeOrSyncChanged) cb_.onThemeOrSyncChanged();
        break;
    }

    case ControlId::BtnPreviewPopup:
        if (cb_.onPreviewPopup) cb_.onPreviewPopup();
        return;

    case ControlId::BtnPreviewToast:
        if (cb_.onPreviewToast) cb_.onPreviewToast();
        return;

    case ControlId::BtnPreviewCapture:
        HideToTray();
        if (cb_.onStartCapture) cb_.onStartCapture();
        return;

    case ControlId::BtnPreviewKeycast:
        if (cb_.onKeycastDemo) cb_.onKeycastDemo();
        return;

    case ControlId::ToggleToastSyncTheme: {
        bool next = !state_.toastSyncTheme.load(std::memory_order_relaxed);
        state_.toastSyncTheme.store(next, std::memory_order_relaxed);
        SaveConfig(state_);
        if (cb_.onThemeOrSyncChanged) cb_.onThemeOrSyncChanged();
        break;
    }

    case ControlId::TogglePopupSyncTheme: {
        bool next = !state_.popupSyncTheme.load(std::memory_order_relaxed);
        state_.popupSyncTheme.store(next, std::memory_order_relaxed);
        SaveConfig(state_);
        if (cb_.onThemeOrSyncChanged) cb_.onThemeOrSyncChanged();
        break;
    }

    case ControlId::ToggleOverlaySyncTheme: {
        bool next = !state_.overlaySyncTheme.load(std::memory_order_relaxed);
        state_.overlaySyncTheme.store(next, std::memory_order_relaxed);
        SaveConfig(state_);
        if (cb_.onThemeOrSyncChanged) cb_.onThemeOrSyncChanged();
        break;
    }

    case ControlId::SliderZoomSpeed:
    case ControlId::SliderStrokeWidth:
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandleSliderDrag(id, xDip);
        return;

    default: {
        const int idVal = static_cast<int>(id);
        const int baseVal = static_cast<int>(ControlId::WidgetPopupThemeFollow);
        if (idVal >= baseVal && idVal < baseVal + 28) {
            const int widgetIdx = (idVal - baseVal) / 7;
            const int choice    = (idVal - baseVal) % 7; // 0 = follow (-1), 1..6 = theme 0..5
            const int targetTheme = (choice == 0) ? -1 : (choice - 1);
            if (widgetIdx == 0)      state_.popupThemeIndex.store(targetTheme, std::memory_order_release);
            else if (widgetIdx == 1) state_.toastThemeIndex.store(targetTheme, std::memory_order_release);
            else if (widgetIdx == 2) state_.captureThemeIndex.store(targetTheme, std::memory_order_release);
            else                     state_.presenterThemeIndex.store(targetTheme, std::memory_order_release);
            SaveConfig(state_);
            if (cb_.onThemeOrSyncChanged) cb_.onThemeOrSyncChanged();
            break;
        }
        if (!HandleSmartClickerClick(id, xDip, lastClickYDip_) &&
            !HandleCaptureHubClick(id, xDip) &&
            !HandlePresenterClick(id, xDip)) {
            return;
        }
        break;
    }
    }

    uiLayerDirty_ = true;
    InvalidateRect(hwnd_, nullptr, FALSE);
}

LRESULT CALLBACK WorkbenchWindow::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<WorkbenchWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);

    switch (msg) {
    case WM_NCCALCSIZE:
        if (wParam == TRUE) {
            // Keep 100% full-bleed custom client area while WS_CAPTION enables native DWM minimize animations!
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_NCACTIVATE:
        return TRUE;

    case WM_NCPAINT:
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        BeginPaint(hwnd, &ps);
        self->OnPaint();
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_SIZE:
        if (wParam == SIZE_MINIMIZED) {
            self->OnMinimizedToTaskbar();
            return 0;
        }
        if (self->wasMinimizedToTaskbar_) {
            self->wasMinimizedToTaskbar_ = false;
            if (self->ActiveTheme().isLiquidGlass && self->glassRenderer_.IsReady()) {
                self->glassRenderer_.SetCapturePaused(false);
                self->glassRenderer_.RequestAsyncCapture();
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        self->layoutDirty_ = true;
        self->uiLayerDirty_ = true;
        if (!self->boundsAnimating_ && self->glassRenderer_.IsReady()) {
            self->glassRenderer_.Resize(LOWORD(lParam), HIWORD(lParam), self->GetDpiScale() * 96.0f);
        }
        return 0;

    case WM_DPICHANGED: {
        const UINT newDpi = HIWORD(wParam);
        if (self->isFullscreen_) {
            self->ApplyWindowBounds(true, false);
        } else {
            const float scale = static_cast<float>(newDpi) / 96.0f;
            const int newW = static_cast<int>(std::lround(self->windowedW_ * scale));
            const int newH = static_cast<int>(std::lround(self->windowedH_ * scale));
            const auto* suggested = reinterpret_cast<const RECT*>(lParam);
            const int nx = suggested ? suggested->left : self->dragWinX_;
            const int ny = suggested ? suggested->top  : self->dragWinY_;
            self->layoutDirty_ = true;
            self->uiLayerDirty_ = true;
            SetWindowPos(hwnd, nullptr, nx, ny, newW, newH, SWP_NOZORDER | SWP_NOACTIVATE);
            if (self->glassRenderer_.IsReady()) {
                self->glassRenderer_.Resize(static_cast<UINT>(newW), static_cast<UINT>(newH), static_cast<float>(newDpi));
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_MOVE:
        if (!self->isDraggingWindow_ && !self->boundsAnimating_ &&
            self->ActiveTheme().isLiquidGlass && IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
            self->OnPaint();
        }
        return 0;

    case kMsgGlassBackdropReady:
        if (self->ActiveTheme().isLiquidGlass && IsWindowVisible(hwnd) && !IsIconic(hwnd) &&
            self->glassRenderer_.IsReady() && !self->isDraggingWindow_ && !self->boundsAnimating_) {
            if (self->glassRenderer_.ConsumePendingBackdrop()) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case kMsgClickerUiSync:
        self->uiLayerDirty_ = true;
        self->layoutDirty_ = true;
        if (IsWindowVisible(hwnd) && !IsIconic(hwnd)) {
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSEWHEEL: {
        if (self->maxScrollY_ > 0.5f) {
            const short delta = GET_WHEEL_DELTA_WPARAM(wParam);
            const float nextScroll = std::clamp(self->scrollY_ - static_cast<float>(delta) * 0.45f, 0.0f, self->maxScrollY_);
            if (std::fabs(nextScroll - self->scrollY_) > 0.25f) {
                self->scrollY_ = nextScroll;
                self->layoutDirty_ = true;
                self->uiLayerDirty_ = true;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;
    }

    case WM_CLOSE:
        self->HideToTray();
        return 0;

    case WM_KILLFOCUS:
        if (self->recordingSlot_ >= 0) {
            self->CancelRecording();
        }
        return 0;

    case WM_NCHITTEST:
        return HTCLIENT;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            SetCursor(self->hoveredId_ != ControlId::None ? self->hCursorHand_ : self->hCursorArrow_);
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDBLCLK: {
        const float scale = self->GetDpiScale();
        const float xDip = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float yDip = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        if (yDip <= kTitlebarHeight && self->HitTest(xDip, yDip) == ControlId::None) {
            self->SetFullscreen(!self->isFullscreen_, false, true);
            return 0;
        }
        return 0;
    }

    case WM_MOUSEMOVE: {
        // 0. Tear-off drag from fullscreen titlebar seamlessly enters windowed manual drag!
        if (self->pendingDetachDrag_) {
            POINT cur{};
            GetCursorPos(&cur);
            const int dx = cur.x - self->detachStartPt_.x;
            const int dy = cur.y - self->detachStartPt_.y;
            if (dx * dx + dy * dy >= 64) {
                self->pendingDetachDrag_ = false;
                self->isFullscreen_ = false;
                self->state_.workbenchFullscreen.store(false, std::memory_order_release);
                SaveConfig(self->state_);

                const float scale = self->GetDpiScale();
                const int wPx = static_cast<int>(std::lround(self->windowedW_ * scale));
                const int hPx = static_cast<int>(std::lround(self->windowedH_ * scale));
                const int newX = cur.x - wPx / 2;
                const int newY = cur.y - static_cast<int>(std::lround(28.0f * scale));
                const DWORD cornerPref = 2u /* DWMWCP_ROUND */;
                DwmSetWindowAttribute(hwnd, 33, &cornerPref, sizeof(cornerPref));
                SetWindowPos(hwnd, nullptr, newX, newY, wPx, hPx, SWP_NOZORDER | SWP_NOACTIVATE);
                if (self->glassRenderer_.IsReady()) {
                    self->glassRenderer_.Resize(static_cast<UINT>(wPx), static_cast<UINT>(hPx), scale * 96.0f);
                }

                self->isDraggingWindow_ = true;
                self->dragOffsetX_ = cur.x - newX;
                self->dragOffsetY_ = cur.y - newY;
                self->dragWinX_ = newX;
                self->dragWinY_ = newY;
                self->lastDragPaintQpc_ = 0;
                self->layoutDirty_ = true;
                self->uiLayerDirty_ = true;
                if (self->ActiveTheme().isLiquidGlass && self->glassRenderer_.IsReady()) {
                    self->glassRenderer_.SetCapturePaused(true);
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }

        // 1. Silky zero-stall manual window drag (works identically on normal desktop & magnified zoom!).
        if (self->isDraggingWindow_) {
            POINT cur{};
            GetCursorPos(&cur);
            const int newX = cur.x - self->dragOffsetX_;
            const int newY = cur.y - self->dragOffsetY_;
            if (newX == self->dragWinX_ && newY == self->dragWinY_) {
                return 0;
            }
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const double elapsedMs = static_cast<double>(now.QuadPart - self->lastDragPaintQpc_) * 1000.0 /
                                     static_cast<double>(self->qpcFreq_);
            if (self->lastDragPaintQpc_ != 0 && elapsedMs < 3.5) {
                return 0;
            }
            self->lastDragPaintQpc_ = now.QuadPart;
            self->dragWinX_ = newX;
            self->dragWinY_ = newY;
            SetWindowPos(hwnd, nullptr, newX, newY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            if (self->ActiveTheme().isLiquidGlass) {
                self->OnPaint();
            }
            return 0;
        }

        const float scale = self->GetDpiScale();
        const float xPx = static_cast<float>(GET_X_LPARAM(lParam));
        const float yPx = static_cast<float>(GET_Y_LPARAM(lParam));
        const float xDip = xPx / scale;
        const float yDip = yPx / scale;
        self->mouseXpx_ = xPx;
        self->mouseYpx_ = yPx;

        if (self->draggingSlider_ != ControlId::None) {
            self->HandleSliderDrag(self->draggingSlider_, xDip);
            return 0;
        }

        ControlId hit = self->HitTest(xDip, yDip);
        if (hit != self->hoveredId_) {
            self->hoveredId_ = hit;
            self->uiLayerDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        } else if (self->ActiveTheme().isLiquidGlass) {
            LARGE_INTEGER now{};
            QueryPerformanceCounter(&now);
            const double elapsedMs = static_cast<double>(now.QuadPart - self->lastRimPaintQpc_) * 1000.0 /
                                     static_cast<double>(self->qpcFreq_);
            if (elapsedMs >= 6.0) {
                self->lastRimPaintQpc_ = now.QuadPart;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }

        if (!self->mouseTracking_) {
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            if (TrackMouseEvent(&tme)) {
                self->mouseTracking_ = true;
            }
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        self->mouseTracking_ = false;
        if (self->hoveredId_ != ControlId::None) {
            self->hoveredId_ = ControlId::None;
            self->uiLayerDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN: {
        const float scale = self->GetDpiScale();
        const float xDip = static_cast<float>(GET_X_LPARAM(lParam)) / scale;
        const float yDip = static_cast<float>(GET_Y_LPARAM(lParam)) / scale;
        self->lastClickYDip_ = yDip;
        ControlId hit = self->HitTest(xDip, yDip);
        if (hit != ControlId::None) {
            self->HandleClick(hit, xDip);
        } else if (self->recordingSlot_ >= 0) {
            self->CancelRecording();
        } else if (self->isFullscreen_) {
            // In fullscreen, dragging the titlebar tears off smoothly into a draggable window.
            if (yDip <= kTitlebarHeight) {
                GetCursorPos(&self->detachStartPt_);
                self->pendingDetachDrag_ = true;
                SetCapture(hwnd);
            }
        } else {
            // In windowed mode, grab titlebar or any empty area to drag smoothly (works on 1x & 1.5x~8x zoom!).
            POINT cur{};
            GetCursorPos(&cur);
            RECT wr{};
            GetWindowRect(hwnd, &wr);
            self->isDraggingWindow_ = true;
            self->dragOffsetX_ = cur.x - wr.left;
            self->dragOffsetY_ = cur.y - wr.top;
            self->dragWinX_ = wr.left;
            self->dragWinY_ = wr.top;
            self->lastDragPaintQpc_ = 0;
            SetCapture(hwnd);
            if (self->ActiveTheme().isLiquidGlass && self->glassRenderer_.IsReady()) {
                self->glassRenderer_.SetCapturePaused(true);
            }
        }
        return 0;
    }

    case WM_LBUTTONUP:
        if (self->pendingDetachDrag_) {
            self->pendingDetachDrag_ = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            return 0;
        }
        if (self->isDraggingWindow_) {
            POINT cur{};
            GetCursorPos(&cur);
            const int finalX = cur.x - self->dragOffsetX_;
            const int finalY = cur.y - self->dragOffsetY_;
            self->isDraggingWindow_ = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (finalX != self->dragWinX_ || finalY != self->dragWinY_) {
                self->dragWinX_ = finalX;
                self->dragWinY_ = finalY;
                SetWindowPos(hwnd, nullptr, finalX, finalY, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            if (self->ActiveTheme().isLiquidGlass) {
                if (self->glassRenderer_.IsReady()) {
                    self->glassRenderer_.SetCapturePaused(false);
                    self->glassRenderer_.RequestAsyncCapture();
                }
                self->OnPaint();
            }
            return 0;
        }
        if (self->draggingSlider_ != ControlId::None) {
            const ControlId finishedSlider = self->draggingSlider_;
            self->draggingSlider_ = ControlId::None;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (finishedSlider == ControlId::CapSliderPopupFont) {
                silk::snap::SaveSnapConfig(self->snapCfg_);
            }
            SaveConfig(self->state_);
            self->uiLayerDirty_ = true;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_CAPTURECHANGED:
        self->pendingDetachDrag_ = false;
        if (self->isDraggingWindow_) {
            self->isDraggingWindow_ = false;
            if (self->ActiveTheme().isLiquidGlass && self->glassRenderer_.IsReady()) {
                self->glassRenderer_.SetCapturePaused(false);
                self->glassRenderer_.RequestAsyncCapture();
            }
        }
        if (self->draggingSlider_ != ControlId::None) {
            self->draggingSlider_ = ControlId::None;
        }
        return 0;

    case WM_XBUTTONDOWN:
        if (self->recordingSlot_ >= 0) {
            const uint16_t xb = GET_XBUTTON_WPARAM(wParam);
            self->HandleRecordMouseBtn(xb == XBUTTON1 ? VK_XBUTTON1 : VK_XBUTTON2);
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_MBUTTONDOWN:
        if (self->recordingSlot_ >= 0) {
            self->HandleRecordMouseBtn(VK_MBUTTON);
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_KEYDOWN:
    case WM_SYSKEYDOWN:
        if (self->recordingSlot_ >= 0) {
            self->HandleRecordKeyDown(static_cast<uint32_t>(wParam));
            return 0;
        }
        if (wParam == VK_F11) {
            self->SetFullscreen(!self->isFullscreen_, false, true);
            return 0;
        }
        if (wParam == VK_ESCAPE) {
            if (self->IsAnySmartClickerRunning()) {
                self->StopAllSmartClickerTasks(L"按下 ESC 紧急急停");
                return 0;
            }
            self->HideToTray();
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_KEYUP:
    case WM_SYSKEYUP:
        if (self->recordingSlot_ >= 0) {
            self->HandleRecordKeyUp(static_cast<uint32_t>(wParam));
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_SYSCHAR:
        if (self->recordingSlot_ >= 0) return 0;
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

} // namespace silk
