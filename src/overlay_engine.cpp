#include "overlay_engine.h"

#include <dwmapi.h>
#include <wincodec.h>
#include <windowsx.h>
#include <algorithm>
#include <cmath>
#include <cstring>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "windowscodecs.lib")

namespace silk {

namespace {
constexpr wchar_t kOverlayClassName[] = L"SilkMark_DCompOverlay_Class";
constexpr float kMinPointDistSq = 4.0f;   // 2.0px minimum distance to filter high-DPI jitter
constexpr ULONGLONG kTrimDelayMs = 15000; // Trim GPU working set 15s after clearing
constexpr ULONGLONG kLaserFadeMs = 1200;  // Smooth 1.2s neon laser fade-out duration
constexpr float kEraserBaseRadiusDip = 13.0f;
constexpr UINT WM_APP_OVERLAY_TEMP_HIDE = WM_APP + 31;

inline float DistSqPointToSegment(D2D1_POINT_2F p, D2D1_POINT_2F a, D2D1_POINT_2F b) {
    const float abx = b.x - a.x;
    const float aby = b.y - a.y;
    const float apx = p.x - a.x;
    const float apy = p.y - a.y;
    const float abLenSq = abx * abx + aby * aby;
    if (abLenSq <= 1e-6f) {
        return apx * apx + apy * apy;
    }
    const float t = std::clamp((apx * abx + apy * aby) / abLenSq, 0.0f, 1.0f);
    const float cx = a.x + t * abx - p.x;
    const float cy = a.y + t * aby - p.y;
    return cx * cx + cy * cy;
}

inline float Cross2D(D2D1_POINT_2F o, D2D1_POINT_2F a, D2D1_POINT_2F b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}

inline bool SegmentsIntersect(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_POINT_2F c, D2D1_POINT_2F d) {
    const float d1 = Cross2D(a, b, c);
    const float d2 = Cross2D(a, b, d);
    const float d3 = Cross2D(c, d, a);
    const float d4 = Cross2D(c, d, b);
    return ((d1 > 0.0f && d2 < 0.0f) || (d1 < 0.0f && d2 > 0.0f)) &&
           ((d3 > 0.0f && d4 < 0.0f) || (d3 < 0.0f && d4 > 0.0f));
}

inline float DistSqSegmentToSegment(D2D1_POINT_2F a, D2D1_POINT_2F b, D2D1_POINT_2F c, D2D1_POINT_2F d) {
    if (SegmentsIntersect(a, b, c, d)) return 0.0f;
    float best = DistSqPointToSegment(a, c, d);
    best = std::min(best, DistSqPointToSegment(b, c, d));
    best = std::min(best, DistSqPointToSegment(c, a, b));
    best = std::min(best, DistSqPointToSegment(d, a, b));
    return best;
}

inline D2D1_COLOR_F RgbColorF(uint32_t rgb, float a = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a
    );
}

// Create a crisp 32-bit premultiplied ARGB HCURSOR from a Direct2D drawing callback.
template <typename DrawFn>
HCURSOR CreateVectorCursor(int sizePx, int hotX, int hotY, DrawFn&& drawFn) {
    if (sizePx < 16) sizePx = 32;
    if (sizePx > 128) sizePx = 128;

    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic)))) {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<IWICBitmap> wicBmp;
    if (FAILED(wic->CreateBitmap(
            static_cast<UINT>(sizePx),
            static_cast<UINT>(sizePx),
            GUID_WICPixelFormat32bppPBGRA,
            WICBitmapCacheOnDemand,
            &wicBmp))) {
        return nullptr;
    }

    Microsoft::WRL::ComPtr<ID2D1Factory> factory;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, factory.GetAddressOf()))) {
        return nullptr;
    }

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f
    );
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt;
    if (FAILED(factory->CreateWicBitmapRenderTarget(wicBmp.Get(), rtProps, &rt))) {
        return nullptr;
    }

    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));
    const float scale = static_cast<float>(sizePx) / 32.0f;
    rt->SetTransform(D2D1::Matrix3x2F::Scale(scale, scale));
    drawFn(rt.Get(), factory.Get());
    rt->SetTransform(D2D1::Matrix3x2F::Identity());
    if (FAILED(rt->EndDraw())) {
        return nullptr;
    }

    BITMAPV5HEADER bi{};
    bi.bV5Size        = sizeof(BITMAPV5HEADER);
    bi.bV5Width       = sizePx;
    bi.bV5Height      = -sizePx; // Top-down DIB
    bi.bV5Planes      = 1;
    bi.bV5BitCount    = 32;
    bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask     = 0x00FF0000;
    bi.bV5GreenMask   = 0x0000FF00;
    bi.bV5BlueMask    = 0x000000FF;
    bi.bV5AlphaMask   = 0xFF000000;

    void* dibBits = nullptr;
    HDC screenDc = GetDC(nullptr);
    HBITMAP hColor = CreateDIBSection(
        screenDc,
        reinterpret_cast<const BITMAPINFO*>(&bi),
        DIB_RGB_COLORS,
        &dibBits,
        nullptr,
        0
    );
    ReleaseDC(nullptr, screenDc);
    if (!hColor || !dibBits) {
        if (hColor) DeleteObject(hColor);
        return nullptr;
    }

    const UINT stride = static_cast<UINT>(sizePx) * 4u;
    const UINT totalBytes = stride * static_cast<UINT>(sizePx);
    if (FAILED(wicBmp->CopyPixels(nullptr, stride, totalBytes, static_cast<BYTE*>(dibBits)))) {
        DeleteObject(hColor);
        return nullptr;
    }

    // All-zero monochrome AND mask: Windows blends using the 32-bit alpha channel in hColor.
    const size_t maskRowBytes = ((static_cast<size_t>(sizePx) + 15u) / 16u) * 2u;
    std::vector<uint8_t> maskBits(maskRowBytes * static_cast<size_t>(sizePx), 0u);
    HBITMAP hMask = CreateBitmap(sizePx, sizePx, 1, 1, maskBits.data());
    if (!hMask) {
        DeleteObject(hColor);
        return nullptr;
    }

    ICONINFO ii{};
    ii.fIcon    = FALSE; // Cursor
    ii.xHotspot = static_cast<DWORD>(std::clamp(hotX, 0, sizePx - 1));
    ii.yHotspot = static_cast<DWORD>(std::clamp(hotY, 0, sizePx - 1));
    ii.hbmMask  = hMask;
    ii.hbmColor = hColor;

    HCURSOR hCur = CreateIconIndirect(&ii);
    DeleteObject(hColor);
    DeleteObject(hMask);
    return hCur;
}

} // namespace

OverlayEngine::OverlayEngine(SharedState& state) : state_(state) {
    pendingCmds_.reserve(256);
    localCmds_.reserve(256);
}

OverlayEngine::~OverlayEngine() {
    Stop();
}

bool OverlayEngine::Start(HINSTANCE hInstance, HWND notifyHwnd) {
    notifyHwnd_ = notifyHwnd;
    wakeEvent_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    if (!wakeEvent_) return false;

    stopRequested_.store(false, std::memory_order_relaxed);
    initDone_.store(false, std::memory_order_relaxed);
    initSuccess_.store(false, std::memory_order_relaxed);

    worker_ = std::thread(&OverlayEngine::ThreadMain, this, hInstance);

    initDone_.wait(false, std::memory_order_acquire);
    return initSuccess_.load(std::memory_order_acquire);
}

void OverlayEngine::Stop() {
    stopRequested_.store(true, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
    if (hwnd_) {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    if (wakeEvent_) {
        CloseHandle(wakeEvent_);
        wakeEvent_ = nullptr;
    }
}

void OverlayEngine::PushCommand(const DrawCommand& cmd) {
    AcquireSRWLockExclusive(&cmdLock_);
    pendingCmds_.push_back(cmd);
    ReleaseSRWLockExclusive(&cmdLock_);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void OverlayEngine::SetToolMode(AnnotateTool tool) {
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::SetToolMode;
    cmd.tool = tool;
    PushCommand(cmd);
}

void OverlayEngine::BeginStroke(int screenX, int screenY) {
    int colorIdx = state_.strokeColorIndex.load(std::memory_order_relaxed);
    if (colorIdx < 0 || colorIdx >= kColorPresetCount) colorIdx = 0;
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::BeginStroke;
    cmd.x = static_cast<float>(screenX);
    cmd.y = static_cast<float>(screenY);
    cmd.width = state_.strokeWidth.load(std::memory_order_relaxed);
    cmd.colorRgb = kColorPresets[colorIdx].rgb;
    PushCommand(cmd);
}

void OverlayEngine::AddPoint(int screenX, int screenY) {
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::AddPoint;
    cmd.x = static_cast<float>(screenX);
    cmd.y = static_cast<float>(screenY);
    PushCommand(cmd);
}

void OverlayEngine::EndStroke() {
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::EndStroke;
    PushCommand(cmd);
}

void OverlayEngine::UndoLastStroke() {
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::UndoLast;
    PushCommand(cmd);
}

void OverlayEngine::ClearAll() {
    DrawCommand cmd{};
    cmd.type = DrawCommand::Type::ClearAll;
    PushCommand(cmd);
}

bool OverlayEngine::GetLastStrokeScreenRect(RECT& outRect) {
    AcquireSRWLockShared(&boundsLock_);
    const bool valid = hasLastStrokeRect_;
    const RECT rc = lastStrokeScreenRect_;
    ReleaseSRWLockShared(&boundsLock_);
    if (!valid) return false;
    outRect = rc;
    return (outRect.right - outRect.left >= 20) && (outRect.bottom - outRect.top >= 20);
}

void OverlayEngine::SetTempHidden(bool hidden) {
    if (hwnd_ && IsWindow(hwnd_)) {
        SendMessageW(hwnd_, WM_APP_OVERLAY_TEMP_HIDE, hidden ? 1 : 0, 0);
    }
}

HCURSOR OverlayEngine::BuildPenCursor(int sizePx, uint32_t inkRgb) {
    const int hotX = static_cast<int>(std::lround(3.0f * static_cast<float>(sizePx) / 32.0f));
    const int hotY = static_cast<int>(std::lround(29.0f * static_cast<float>(sizePx) / 32.0f));

    return CreateVectorCursor(sizePx, hotX, hotY, [inkRgb](ID2D1RenderTarget* rt, ID2D1Factory* fac) {
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStyle;
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f
        );
        fac->CreateStrokeStyle(&sp, nullptr, 0, &roundStyle);

        auto makePoly = [&](const D2D1_POINT_2F* pts, size_t count) -> Microsoft::WRL::ComPtr<ID2D1PathGeometry> {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> g;
            if (FAILED(fac->CreatePathGeometry(&g))) return nullptr;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (FAILED(g->Open(&sink))) return nullptr;
            sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
            for (size_t i = 1; i < count; ++i) sink->AddLine(pts[i]);
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            return g;
        };

        // Full angled stylus silhouette pointing to bottom-left tip (3.0, 29.0)
        const D2D1_POINT_2F fullPts[5] = {
            {3.0f, 29.0f},
            {6.6f, 20.6f},
            {21.6f, 5.6f},
            {26.4f, 10.4f},
            {11.4f, 25.4f}
        };
        const D2D1_POINT_2F nibPts[3] = {
            {3.0f, 29.0f},
            {6.6f, 20.6f},
            {11.4f, 25.4f}
        };
        const D2D1_POINT_2F collarPts[4] = {
            {6.6f, 20.6f},
            {9.5f, 17.7f},
            {14.3f, 22.5f},
            {11.4f, 25.4f}
        };
        const D2D1_POINT_2F capPts[4] = {
            {19.4f, 7.8f},
            {21.6f, 5.6f},
            {26.4f, 10.4f},
            {24.2f, 12.6f}
        };

        auto fullGeo   = makePoly(fullPts, 5);
        auto nibGeo    = makePoly(nibPts, 3);
        auto collarGeo = makePoly(collarPts, 4);
        auto capGeo    = makePoly(capPts, 4);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brWhite, brDark, brBarrel, brInk, brSilver, brSheen;
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f), &brWhite);
        rt->CreateSolidColorBrush(RgbColorF(0x0F172A, 0.96f), &brDark);
        rt->CreateSolidColorBrush(RgbColorF(0x1E293B, 1.0f), &brBarrel);
        rt->CreateSolidColorBrush(RgbColorF(inkRgb, 1.0f), &brInk);
        rt->CreateSolidColorBrush(RgbColorF(0xE2E8F0, 1.0f), &brSilver);
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.42f), &brSheen);

        if (fullGeo) {
            // Crisp white halo so pen stands out on both pure dark & pure light backgrounds
            rt->DrawGeometry(fullGeo.Get(), brWhite.Get(), 3.0f, roundStyle.Get());
            rt->FillGeometry(fullGeo.Get(), brBarrel.Get());
        }
        if (nibGeo)    rt->FillGeometry(nibGeo.Get(), brSilver.Get());
        if (collarGeo) rt->FillGeometry(collarGeo.Get(), brInk.Get());
        if (capGeo)    rt->FillGeometry(capGeo.Get(), brInk.Get());

        // Subtle metallic sheen along top barrel edge
        rt->DrawLine({9.2f, 20.0f}, {21.2f, 8.0f}, brSheen.Get(), 1.3f, roundStyle.Get());

        // Crisp dark outline
        if (fullGeo) {
            rt->DrawGeometry(fullGeo.Get(), brDark.Get(), 1.15f, roundStyle.Get());
        }

        // Exact ink dot at the nib hotspot (3.0, 29.0) so drawing start point is razor-accurate
        rt->FillEllipse(D2D1::Ellipse({3.0f, 29.0f}, 2.4f, 2.4f), brWhite.Get());
        rt->FillEllipse(D2D1::Ellipse({3.0f, 29.0f}, 1.55f, 1.55f), brInk.Get());
    });
}

HCURSOR OverlayEngine::BuildEraserCursor(int sizePx) {
    // Hotspot right at the bottom-left pink erasing corner of the tilted PPT block eraser
    const int hotX = static_cast<int>(std::lround(7.5f * static_cast<float>(sizePx) / 32.0f));
    const int hotY = static_cast<int>(std::lround(24.5f * static_cast<float>(sizePx) / 32.0f));

    return CreateVectorCursor(sizePx, hotX, hotY, [](ID2D1RenderTarget* rt, ID2D1Factory* fac) {
        Microsoft::WRL::ComPtr<ID2D1StrokeStyle> roundStyle;
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND, 10.0f
        );
        fac->CreateStrokeStyle(&sp, nullptr, 0, &roundStyle);

        // Parametric 45-degree tilted block eraser basis (PPT-style classic pink + white sleeve)
        constexpr float cx = 16.0f;
        constexpr float cy = 15.5f;
        constexpr float kInvSqrt2 = 0.70710678f;
        auto pt = [](float s, float t) -> D2D1_POINT_2F {
            return {
                cx + (s + t) * kInvSqrt2,
                cy + (-s + t) * kInvSqrt2
            };
        };

        auto makeQuad = [&](float s0, float s1, float t0, float t1) -> Microsoft::WRL::ComPtr<ID2D1PathGeometry> {
            Microsoft::WRL::ComPtr<ID2D1PathGeometry> g;
            if (FAILED(fac->CreatePathGeometry(&g))) return nullptr;
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (FAILED(g->Open(&sink))) return nullptr;
            sink->BeginFigure(pt(s0, t0), D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine(pt(s1, t0));
            sink->AddLine(pt(s1, t1));
            sink->AddLine(pt(s0, t1));
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            return g;
        };

        // Full outer eraser body (with subtle 3D bottom thickness lip)
        auto outerGeo   = makeQuad(-10.5f, 10.5f, -5.8f, 6.8f);
        auto pinkTopGeo = makeQuad(-10.5f, -0.5f, -5.8f, 4.4f);
        auto pinkSideGeo= makeQuad(-10.5f, -0.5f,  4.4f, 6.8f);
        auto bandGeo    = makeQuad(-0.5f,   1.6f, -5.8f, 6.8f);
        auto sleeveTop  = makeQuad(1.6f,   10.5f, -5.8f, 4.4f);
        auto sleeveSide = makeQuad(1.6f,   10.5f,  4.4f, 6.8f);

        Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> brWhite, brDark, brPink, brPinkDeep, brBand, brSleeve, brSleeveSide, brSheen;
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.96f), &brWhite);
        rt->CreateSolidColorBrush(RgbColorF(0x0F172A, 0.95f), &brDark);
        rt->CreateSolidColorBrush(RgbColorF(0xFB7185, 1.0f), &brPink);
        rt->CreateSolidColorBrush(RgbColorF(0xE11D48, 1.0f), &brPinkDeep);
        rt->CreateSolidColorBrush(RgbColorF(0x38BDF8, 1.0f), &brBand);
        rt->CreateSolidColorBrush(RgbColorF(0xF8FAFC, 1.0f), &brSleeve);
        rt->CreateSolidColorBrush(RgbColorF(0xCBD5E1, 1.0f), &brSleeveSide);
        rt->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.55f), &brSheen);

        // Crisp white halo around entire eraser for high contrast on dark & light slides
        if (outerGeo) {
            rt->DrawGeometry(outerGeo.Get(), brWhite.Get(), 3.2f, roundStyle.Get());
        }

        if (pinkTopGeo)  rt->FillGeometry(pinkTopGeo.Get(), brPink.Get());
        if (pinkSideGeo) rt->FillGeometry(pinkSideGeo.Get(), brPinkDeep.Get());
        if (sleeveTop)   rt->FillGeometry(sleeveTop.Get(), brSleeve.Get());
        if (sleeveSide)  rt->FillGeometry(sleeveSide.Get(), brSleeveSide.Get());
        if (bandGeo)     rt->FillGeometry(bandGeo.Get(), brBand.Get());

        // Top bevel specular line & subtle ground rub line beneath erasing edge
        rt->DrawLine(pt(-9.0f, -4.0f), pt(9.0f, -4.0f), brSheen.Get(), 1.1f, roundStyle.Get());
        rt->DrawLine(pt(-10.5f, 4.4f), pt(10.5f, 4.4f), brDark.Get(), 0.7f, roundStyle.Get());

        if (outerGeo) {
            rt->DrawGeometry(outerGeo.Get(), brDark.Get(), 1.25f, roundStyle.Get());
        }
    });
}

void OverlayEngine::EnsureCursors() {
    const UINT dpi = hwnd_ ? GetDpiForWindow(hwnd_) : GetDpiForSystem();
    const int curSize = std::clamp(GetSystemMetricsForDpi(SM_CXCURSOR, dpi), 32, 64);

    int colorIdx = state_.strokeColorIndex.load(std::memory_order_relaxed);
    if (colorIdx < 0 || colorIdx >= kColorPresetCount) colorIdx = 0;
    const uint32_t inkRgb = kColorPresets[colorIdx].rgb;

    if (!penCursor_ || penCursorRgb_ != inkRgb || penCursorSize_ != curSize) {
        if (penCursor_) {
            DestroyIcon(penCursor_);
            penCursor_ = nullptr;
        }
        penCursor_ = BuildPenCursor(curSize, inkRgb);
        penCursorRgb_ = inkRgb;
        penCursorSize_ = curSize;
    }

    if (!eraserCursor_ || eraserCursorSize_ != curSize) {
        if (eraserCursor_) {
            DestroyIcon(eraserCursor_);
            eraserCursor_ = nullptr;
        }
        eraserCursor_ = BuildEraserCursor(curSize);
        eraserCursorSize_ = curSize;
    }
}

void OverlayEngine::DestroyCursors() {
    if (penCursor_) {
        DestroyIcon(penCursor_);
        penCursor_ = nullptr;
    }
    if (eraserCursor_) {
        DestroyIcon(eraserCursor_);
        eraserCursor_ = nullptr;
    }
    penCursorSize_ = 0;
    eraserCursorSize_ = 0;
    penCursorRgb_ = 0xFFFFFFFFu;
}

void OverlayEngine::UpdateLastStrokeBoundsCache(const Stroke& s) {
    if (s.points.empty()) return;
    const int pad = 18;
    const int vL = virtualLeft_;
    const int vT = virtualTop_;
    const int vR = virtualLeft_ + virtualWidth_;
    const int vB = virtualTop_ + virtualHeight_;

    RECT rc{};
    rc.left   = std::clamp<int>(static_cast<int>(std::floor(s.bounds.left))   + vL - pad, vL, vR - 1);
    rc.top    = std::clamp<int>(static_cast<int>(std::floor(s.bounds.top))    + vT - pad, vT, vB - 1);
    rc.right  = std::clamp<int>(static_cast<int>(std::ceil(s.bounds.right))   + vL + pad, static_cast<int>(rc.left) + 1, vR);
    rc.bottom = std::clamp<int>(static_cast<int>(std::ceil(s.bounds.bottom))  + vT + pad, static_cast<int>(rc.top) + 1, vB);

    AcquireSRWLockExclusive(&boundsLock_);
    lastStrokeScreenRect_ = rc;
    hasLastStrokeRect_ = true;
    lastStrokeRectTick_ = GetTickCount64();
    ReleaseSRWLockExclusive(&boundsLock_);
}

void OverlayEngine::TrySnapStrokeToShape(Stroke& s) {
    if (!state_.smartShapeSnap.load(std::memory_order_relaxed)) return;
    const auto& pts = s.points;
    if (pts.size() < 6) return;

    const float w = s.bounds.right - s.bounds.left;
    const float h = s.bounds.bottom - s.bounds.top;
    const float diag = std::hypot(w, h);
    if (diag < 36.0f) return;

    const D2D1_POINT_2F p0 = pts.front();
    const D2D1_POINT_2F p1 = pts.back();
    const float chord = std::hypot(p1.x - p0.x, p1.y - p0.y);

    float pathLen = 0.0f;
    for (size_t i = 1; i < pts.size(); ++i) {
        pathLen += std::hypot(pts[i].x - pts[i - 1].x, pts[i].y - pts[i - 1].y);
    }
    if (pathLen < 36.0f) return;

    // 1. Straight Line Snap: path length closely matches chord & minimal perpendicular deviation.
    if (chord >= 40.0f && (pathLen / chord) <= 1.12f) {
        const float maxAllowedDev = std::max(8.0f, chord * 0.06f);
        const float maxDevSq = maxAllowedDev * maxAllowedDev;
        bool isLine = true;
        for (const auto& pt : pts) {
            if (DistSqPointToSegment(pt, p0, p1) > maxDevSq) {
                isLine = false;
                break;
            }
        }
        if (isLine) {
            s.points = {p0, p1};
            s.bounds = D2D1::RectF(
                std::min(p0.x, p1.x), std::min(p0.y, p1.y),
                std::max(p0.x, p1.x), std::max(p0.y, p1.y));
            s.shapeKind = Stroke::ShapeKind::Line;
            return;
        }
    }

    // Closed shapes: start & end endpoints must meet within a generous hand-drawn closure threshold.
    const bool isClosed = (chord <= std::max(44.0f, diag * 0.36f)) && (w >= 28.0f) && (h >= 28.0f);
    if (!isClosed || pts.size() < 14) return;

    // 2. Circle / Ellipse Snap: normalized radial distance around bounding-box center stays near 1.0.
    const float cx = (s.bounds.left + s.bounds.right) * 0.5f;
    const float cy = (s.bounds.top + s.bounds.bottom) * 0.5f;
    const float rx = w * 0.5f;
    const float ry = h * 0.5f;
    {
        float sumErr = 0.0f;
        float maxErr = 0.0f;
        for (const auto& pt : pts) {
            const float nx = (pt.x - cx) / rx;
            const float ny = (pt.y - cy) / ry;
            const float err = std::fabs(std::hypot(nx, ny) - 1.0f);
            sumErr += err;
            maxErr = std::max(maxErr, err);
        }
        const float meanErr = sumErr / static_cast<float>(pts.size());
        if (meanErr <= 0.17f && maxErr <= 0.40f) {
            float finalRx = rx;
            float finalRy = ry;
            const float aspect = rx / ry;
            if (aspect >= 0.80f && aspect <= 1.25f) {
                const float r = (rx + ry) * 0.5f;
                finalRx = r;
                finalRy = r;
            }
            constexpr int kSegs = 48;
            constexpr float kTwoPi = 6.28318530718f;
            s.points.clear();
            s.points.reserve(kSegs + 1);
            for (int i = 0; i <= kSegs; ++i) {
                const float ang = kTwoPi * static_cast<float>(i) / static_cast<float>(kSegs);
                s.points.push_back({cx + finalRx * std::cos(ang), cy + finalRy * std::sin(ang)});
            }
            s.bounds = D2D1::RectF(cx - finalRx, cy - finalRy, cx + finalRx, cy + finalRy);
            s.shapeKind = Stroke::ShapeKind::Ellipse;
            return;
        }
    }

    // 3. Rectangle Snap: points hug the 4 axis-aligned edges of the bounding box with full 4-side coverage.
    {
        const float tol = std::max(12.0f, std::min(w, h) * 0.16f);
        size_t onEdgeCount = 0;
        int sideHits[4] = {0, 0, 0, 0};
        for (const auto& pt : pts) {
            const float dL = std::fabs(pt.x - s.bounds.left);
            const float dR = std::fabs(pt.x - s.bounds.right);
            const float dT = std::fabs(pt.y - s.bounds.top);
            const float dB = std::fabs(pt.y - s.bounds.bottom);
            const float best = std::min({dL, dR, dT, dB});
            if (best <= tol) {
                ++onEdgeCount;
                if (best == dL) ++sideHits[0];
                else if (best == dR) ++sideHits[1];
                else if (best == dT) ++sideHits[2];
                else ++sideHits[3];
            }
        }
        const float ratio = static_cast<float>(onEdgeCount) / static_cast<float>(pts.size());
        if (ratio >= 0.82f && sideHits[0] >= 2 && sideHits[1] >= 2 && sideHits[2] >= 2 && sideHits[3] >= 2) {
            const float L = s.bounds.left;
            const float T = s.bounds.top;
            const float R = s.bounds.right;
            const float B = s.bounds.bottom;
            s.points = {{L, T}, {R, T}, {R, B}, {L, B}, {L, T}};
            s.shapeKind = Stroke::ShapeKind::Rect;
            return;
        }
    }
}

bool OverlayEngine::HasActiveLaserStrokes() const {
    for (const auto& s : completedStrokes_) {
        if (s.isLaser) return true;
    }
    return false;
}

void OverlayEngine::PruneExpiredLaserStrokes(ULONGLONG nowTick) {
    bool removedAny = false;
    for (size_t i = completedStrokes_.size(); i > 0; --i) {
        const auto& s = completedStrokes_[i - 1];
        if (s.isLaser && s.finishTick > 0 && (nowTick - s.finishTick) >= kLaserFadeMs) {
            completedStrokes_.erase(completedStrokes_.begin() + static_cast<ptrdiff_t>(i - 1));
            removedAny = true;
        }
    }
    if (removedAny) {
        const bool anyLeft = !completedStrokes_.empty() || hasActiveStroke_;
        state_.hasStrokes.store(anyLeft, std::memory_order_release);
        if (!anyLeft && toolMode_ == AnnotateTool::None) {
            if (overlayVisible_) {
                if (graphicsReady_) {
                    d2dContext_->BeginDraw();
                    d2dContext_->Clear(D2D1::ColorF(0, 0, 0, 0));
                    d2dContext_->EndDraw();
                    swapChain_->Present(0, 0);
                }
                ShowWindow(hwnd_, SW_HIDE);
                overlayVisible_ = false;
            }
            needsRender_ = false;
            needsTrim_ = true;
            lastClearTick_ = nowTick;
        } else {
            needsRender_ = true;
        }
    }
}

void OverlayEngine::StartLocalStroke(float lx, float ly, float width, uint32_t colorRgb) {
    if (hasActiveStroke_ && !activeStroke_.points.empty()) {
        FinishActiveStroke();
    }
    activeStroke_ = Stroke{};
    activeStroke_.width = width;
    activeStroke_.colorRgb = colorRgb;
    activeStroke_.isLaser = state_.laserMode.load(std::memory_order_relaxed);
    activeStroke_.finishTick = 0;
    activeStroke_.shapeKind = Stroke::ShapeKind::Freehand;
    activeStroke_.bounds = D2D1::RectF(lx, ly, lx, ly);
    activeStroke_.points.reserve(128);
    activeStroke_.points.push_back({lx, ly});
    hasActiveStroke_ = true;
    state_.isDrawing.store(true, std::memory_order_relaxed);
    state_.hasStrokes.store(true, std::memory_order_release);
    needsRender_ = true;
    needsTrim_ = false;
}

void OverlayEngine::AddLocalPoint(float lx, float ly) {
    if (!hasActiveStroke_) return;
    if (!activeStroke_.points.empty()) {
        const auto& prev = activeStroke_.points.back();
        const float dx = lx - prev.x;
        const float dy = ly - prev.y;
        if (dx * dx + dy * dy < kMinPointDistSq) {
            return;
        }
    }
    activeStroke_.points.push_back({lx, ly});
    activeStroke_.bounds.left   = std::min(activeStroke_.bounds.left, lx);
    activeStroke_.bounds.top    = std::min(activeStroke_.bounds.top, ly);
    activeStroke_.bounds.right  = std::max(activeStroke_.bounds.right, lx);
    activeStroke_.bounds.bottom = std::max(activeStroke_.bounds.bottom, ly);
    needsRender_ = true;
}

void OverlayEngine::FinishActiveStroke() {
    state_.isDrawing.store(false, std::memory_order_relaxed);
    if (hasActiveStroke_ && !activeStroke_.points.empty()) {
        UpdateLastStrokeBoundsCache(activeStroke_);
        TrySnapStrokeToShape(activeStroke_);
        if (activeStroke_.isLaser) {
            activeStroke_.finishTick = GetTickCount64();
        }
        if (graphicsReady_ && activeStroke_.points.size() >= 2) {
            activeStroke_.bakedGeometry = BuildSmoothGeometry(activeStroke_.points, activeStroke_.shapeKind);
        }
        completedStrokes_.push_back(std::move(activeStroke_));
        activeStroke_ = Stroke{};
        hasActiveStroke_ = false;
        state_.hasStrokes.store(!completedStrokes_.empty(), std::memory_order_release);
        needsRender_ = true;
    } else {
        activeStroke_ = Stroke{};
        hasActiveStroke_ = false;
    }
}

void OverlayEngine::EraseAlongSegment(D2D1_POINT_2F a, D2D1_POINT_2F b) {
    if (completedStrokes_.empty()) return;

    const float dpiScale = hwnd_ ? (static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f) : 1.0f;
    const float eraserR  = kEraserBaseRadiusDip * dpiScale;
    const float segMinX  = std::min(a.x, b.x);
    const float segMinY  = std::min(a.y, b.y);
    const float segMaxX  = std::max(a.x, b.x);
    const float segMaxY  = std::max(a.y, b.y);

    bool erasedAny = false;
    for (size_t idx = completedStrokes_.size(); idx > 0; --idx) {
        const Stroke& s = completedStrokes_[idx - 1];
        if (s.points.empty()) continue;

        const float hitR = eraserR + s.width * dpiScale * 0.5f;
        // Fast AABB rejection
        if (s.bounds.right + hitR < segMinX || s.bounds.left - hitR > segMaxX ||
            s.bounds.bottom + hitR < segMinY || s.bounds.top - hitR > segMaxY) {
            continue;
        }

        const float hitRSq = hitR * hitR;
        bool hit = false;
        if (s.points.size() == 1) {
            hit = (DistSqPointToSegment(s.points[0], a, b) <= hitRSq);
        } else {
            for (size_t i = 0; i + 1 < s.points.size(); ++i) {
                if (DistSqSegmentToSegment(a, b, s.points[i], s.points[i + 1]) <= hitRSq) {
                    hit = true;
                    break;
                }
            }
        }

        if (hit) {
            completedStrokes_.erase(completedStrokes_.begin() + static_cast<ptrdiff_t>(idx - 1));
            erasedAny = true;
        }
    }

    if (erasedAny) {
        state_.hasStrokes.store(!completedStrokes_.empty() || hasActiveStroke_, std::memory_order_release);
        needsRender_ = true;
    }
}

void OverlayEngine::ApplyToolMode(AnnotateTool next) {
    // Finish any in-progress stroke or erase drag cleanly before switching modes.
    if (hwnd_ && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    if (hasActiveStroke_) {
        FinishActiveStroke();
    }
    isErasing_ = false;

    toolMode_ = next;
    state_.annotateTool.store(static_cast<int>(next), std::memory_order_release);

    if (!hwnd_) return;

    LONG_PTR exStyle = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (next != AnnotateTool::None) {
        EnsureCursors();
        if (exStyle & WS_EX_TRANSPARENT) {
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle & ~WS_EX_TRANSPARENT);
        }
        needsTrim_ = false;
        if (!tempHidden_) {
            if (!overlayVisible_) {
                needsRender_ = true;
                RenderFrame();
            }
            SetWindowPos(
                hwnd_,
                HWND_TOPMOST,
                virtualLeft_,
                virtualTop_,
                virtualWidth_,
                virtualHeight_,
                SWP_SHOWWINDOW | SWP_NOACTIVATE | SWP_FRAMECHANGED
            );
            overlayVisible_ = true;
        }

        HCURSOR cur = (next == AnnotateTool::Pen) ? penCursor_ : eraserCursor_;
        if (cur) {
            SetCursor(cur);
        }
        // Force Windows to immediately re-run WM_NCHITTEST + WM_SETCURSOR without moving the mouse.
        POINT pt{};
        if (GetCursorPos(&pt)) {
            SetCursorPos(pt.x, pt.y);
        }
    } else {
        if (!(exStyle & WS_EX_TRANSPARENT)) {
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, exStyle | WS_EX_TRANSPARENT);
        }

        if (completedStrokes_.empty() && !hasActiveStroke_) {
            state_.hasStrokes.store(false, std::memory_order_release);
            if (overlayVisible_) {
                if (graphicsReady_) {
                    d2dContext_->BeginDraw();
                    d2dContext_->Clear(D2D1::ColorF(0, 0, 0, 0));
                    d2dContext_->EndDraw();
                    swapChain_->Present(0, 0);
                }
                ShowWindow(hwnd_, SW_HIDE);
                overlayVisible_ = false;
            }
            needsRender_ = false;
            needsTrim_ = true;
            lastClearTick_ = GetTickCount64();
        } else {
            SetWindowPos(
                hwnd_,
                HWND_TOPMOST,
                0, 0, 0, 0,
                SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED
            );
        }

        // Restore underlying window cursor immediately.
        POINT pt{};
        if (GetCursorPos(&pt)) {
            SetCursorPos(pt.x, pt.y);
        }
    }
}

LRESULT CALLBACK OverlayEngine::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<OverlayEngine*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;

    case WM_NCHITTEST:
        if (self && self->toolMode_ != AnnotateTool::None) {
            return HTCLIENT;
        }
        return HTTRANSPARENT;

    case WM_SETCURSOR:
        if (self && self->toolMode_ != AnnotateTool::None && LOWORD(lParam) == HTCLIENT) {
            self->EnsureCursors();
            HCURSOR cur = (self->toolMode_ == AnnotateTool::Pen) ? self->penCursor_ : self->eraserCursor_;
            SetCursor(cur ? cur : LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDOWN:
        if (self && self->toolMode_ != AnnotateTool::None) {
            const float lx = static_cast<float>(GET_X_LPARAM(lParam));
            const float ly = static_cast<float>(GET_Y_LPARAM(lParam));
            if (self->toolMode_ == AnnotateTool::Pen) {
                SetCapture(hwnd);
                int colorIdx = self->state_.strokeColorIndex.load(std::memory_order_relaxed);
                if (colorIdx < 0 || colorIdx >= kColorPresetCount) colorIdx = 0;
                const float sw = self->state_.strokeWidth.load(std::memory_order_relaxed);
                self->StartLocalStroke(lx, ly, sw, kColorPresets[colorIdx].rgb);
            } else if (self->toolMode_ == AnnotateTool::Eraser) {
                SetCapture(hwnd);
                self->isErasing_ = true;
                self->lastErasePt_ = {lx, ly};
                self->EraseAlongSegment({lx, ly}, {lx, ly});
            }
            return 0;
        }
        return 0;

    case WM_MOUSEMOVE:
        if (self && self->toolMode_ != AnnotateTool::None) {
            const float lx = static_cast<float>(GET_X_LPARAM(lParam));
            const float ly = static_cast<float>(GET_Y_LPARAM(lParam));
            if (self->toolMode_ == AnnotateTool::Pen && self->hasActiveStroke_) {
                self->AddLocalPoint(lx, ly);
            } else if (self->toolMode_ == AnnotateTool::Eraser && self->isErasing_) {
                const D2D1_POINT_2F curPt{lx, ly};
                self->EraseAlongSegment(self->lastErasePt_, curPt);
                self->lastErasePt_ = curPt;
            }
            return 0;
        }
        return 0;

    case WM_LBUTTONUP:
        if (self) {
            if (GetCapture() == hwnd) {
                ReleaseCapture();
            }
            if (self->hasActiveStroke_) {
                self->FinishActiveStroke();
            }
            self->isErasing_ = false;
        }
        return 0;

    case WM_CAPTURECHANGED:
        if (self) {
            if (self->hasActiveStroke_) {
                self->FinishActiveStroke();
            }
            self->isErasing_ = false;
        }
        return 0;

    case WM_RBUTTONUP:
        if (self && self->toolMode_ != AnnotateTool::None) {
            self->ApplyToolMode(AnnotateTool::None);
            if (self->notifyHwnd_ && IsWindow(self->notifyHwnd_)) {
                PostMessageW(self->notifyHwnd_, WM_APP_ANNOTATE_TOOL_CHANGED,
                             static_cast<WPARAM>(AnnotateTool::None), 0);
            }
            return 0;
        }
        return 0;

    case WM_APP_OVERLAY_TEMP_HIDE:
        if (self) {
            const bool hide = (wParam != 0);
            self->tempHidden_ = hide;
            if (hide) {
                if (self->overlayVisible_) {
                    ShowWindow(hwnd, SW_HIDE);
                }
            } else {
                if (self->overlayVisible_) {
                    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
                }
            }
        }
        return 0;

    case WM_DISPLAYCHANGE:
        if (self) {
            self->ResizeToVirtualScreen();
        }
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool OverlayEngine::CreateOverlayWindow(HINSTANCE hInstance) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kOverlayClassName;
    RegisterClassExW(&wc);

    virtualLeft_   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    virtualTop_    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    virtualWidth_  = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    virtualHeight_ = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (virtualWidth_ <= 0) virtualWidth_ = 1920;
    if (virtualHeight_ <= 0) virtualHeight_ = 1080;

    // WS_EX_NOREDIRECTIONBITMAP + DirectComposition: zero GDI redirection overhead.
    // WS_EX_LAYERED | WS_EX_TRANSPARENT: OS-level click-through when toolMode_ == None;
    // toggling WS_EX_TRANSPARENT off during Pen/Eraser mode intercepts mouse & shows custom cursor cleanly.
    // WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW: always on top, never steals focus/taskbar.
    DWORD exStyle = WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED |
                    WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP;

    hwnd_ = CreateWindowExW(
        exStyle,
        kOverlayClassName,
        L"SilkMark Overlay",
        WS_POPUP,
        virtualLeft_,
        virtualTop_,
        virtualWidth_,
        virtualHeight_,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );
    if (!hwnd_) return false;

    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    // Uniform alpha 255 keeps DComp content visible while supporting both click-through & interactive hit-test.
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    // Start hidden until the user enters Pen/Eraser mode or draws a line -> 0 GPU/CPU overhead at idle.
    ShowWindow(hwnd_, SW_HIDE);
    overlayVisible_ = false;
    return true;
}

bool OverlayEngine::EnsureGraphicsInitialized() {
    if (graphicsReady_) return true;

    HRESULT hr = S_OK;

    // 1. Create D3D11 device (BGRA support required for Direct2D).
    UINT creationFlags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0
    };
    hr = D3D11CreateDevice(
        nullptr,
        D3D_DRIVER_TYPE_HARDWARE,
        nullptr,
        creationFlags,
        featureLevels,
        ARRAYSIZE(featureLevels),
        D3D11_SDK_VERSION,
        &d3dDevice_,
        nullptr,
        nullptr
    );
    if (FAILED(hr)) {
        hr = D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_WARP,
            nullptr,
            creationFlags,
            featureLevels,
            ARRAYSIZE(featureLevels),
            D3D11_SDK_VERSION,
            &d3dDevice_,
            nullptr,
            nullptr
        );
        if (FAILED(hr)) return false;
    }

    hr = d3dDevice_.As(&dxgiDevice_);
    if (FAILED(hr)) return false;

    // 2. Create Direct2D Factory, Device, DeviceContext.
    D2D1_FACTORY_OPTIONS options{};
    hr = D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &options, &d2dFactory_);
    if (FAILED(hr)) return false;

    hr = d2dFactory_->CreateDevice(dxgiDevice_.Get(), &d2dDevice_);
    if (FAILED(hr)) return false;

    hr = d2dDevice_->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext_);
    if (FAILED(hr)) return false;

    // 3. Create SwapChainForComposition with premultiplied alpha transparency.
    Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory;
    hr = CreateDXGIFactory2(0, IID_PPV_ARGS(&dxgiFactory));
    if (FAILED(hr)) return false;

    DXGI_SWAP_CHAIN_DESC1 scDesc{};
    scDesc.Width = static_cast<UINT>(virtualWidth_);
    scDesc.Height = static_cast<UINT>(virtualHeight_);
    scDesc.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scDesc.SampleDesc.Count = 1;
    scDesc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scDesc.BufferCount = 2;
    scDesc.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
    scDesc.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;

    hr = dxgiFactory->CreateSwapChainForComposition(d3dDevice_.Get(), &scDesc, nullptr, &swapChain_);
    if (FAILED(hr)) return false;

    // 4. Bind SwapChain backbuffer as Direct2D render target.
    Microsoft::WRL::ComPtr<IDXGISurface> surface;
    hr = swapChain_->GetBuffer(0, IID_PPV_ARGS(&surface));
    if (FAILED(hr)) return false;

    D2D1_BITMAP_PROPERTIES1 bmpProps = D2D1::BitmapProperties1(
        D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f
    );
    hr = d2dContext_->CreateBitmapFromDxgiSurface(surface.Get(), &bmpProps, &targetBitmap_);
    if (FAILED(hr)) return false;

    d2dContext_->SetTarget(targetBitmap_.Get());
    d2dContext_->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
    d2dContext_->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

    // 5. Bind SwapChain to HWND via DirectComposition.
    hr = DCompositionCreateDevice(dxgiDevice_.Get(), IID_PPV_ARGS(&dcompDevice_));
    if (FAILED(hr)) return false;

    hr = dcompDevice_->CreateTargetForHwnd(hwnd_, TRUE, &dcompTarget_);
    if (FAILED(hr)) return false;

    hr = dcompDevice_->CreateVisual(&dcompVisual_);
    if (FAILED(hr)) return false;

    hr = dcompVisual_->SetContent(swapChain_.Get());
    if (FAILED(hr)) return false;

    hr = dcompTarget_->SetRoot(dcompVisual_.Get());
    if (FAILED(hr)) return false;

    hr = dcompDevice_->Commit();
    if (FAILED(hr)) return false;

    // 6. Create brushes and round-cap stroke style for crisp vivid strokes.
    hr = d2dContext_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.14f, 0.14f, 0.95f), &redBrush_);
    if (FAILED(hr)) return false;

    hr = d2dContext_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 0.08f, 0.08f, 0.22f), &glowBrush_);
    if (FAILED(hr)) return false;

    D2D1_STROKE_STYLE_PROPERTIES strokeProps = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_CAP_STYLE_ROUND,
        D2D1_LINE_JOIN_ROUND,
        10.0f
    );
    hr = d2dFactory_->CreateStrokeStyle(&strokeProps, nullptr, 0, &roundStrokeStyle_);
    if (FAILED(hr)) return false;

    graphicsReady_ = true;
    return true;
}

void OverlayEngine::ReleaseSwapChainResources() {
    if (d2dContext_) {
        d2dContext_->SetTarget(nullptr);
    }
    targetBitmap_.Reset();
    swapChain_.Reset();
}

void OverlayEngine::ReleaseDeviceResources() {
    for (auto& s : completedStrokes_) {
        s.bakedGeometry.Reset();
    }
    activeStroke_.bakedGeometry.Reset();

    roundStrokeStyle_.Reset();
    glowBrush_.Reset();
    redBrush_.Reset();
    dcompVisual_.Reset();
    dcompTarget_.Reset();
    dcompDevice_.Reset();
    ReleaseSwapChainResources();
    d2dContext_.Reset();
    d2dDevice_.Reset();
    d2dFactory_.Reset();
    dxgiDevice_.Reset();
    d3dDevice_.Reset();
    graphicsReady_ = false;
}

void OverlayEngine::ReleaseAllGraphics() {
    completedStrokes_.clear();
    activeStroke_.points.clear();
    hasActiveStroke_ = false;
    isErasing_ = false;
    ReleaseDeviceResources();
    DestroyCursors();
}

void OverlayEngine::ResizeToVirtualScreen() {
    int newLeft   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int newTop    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int newWidth  = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    int newHeight = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (newWidth <= 0 || newHeight <= 0) return;

    if (newLeft == virtualLeft_ && newTop == virtualTop_ &&
        newWidth == virtualWidth_ && newHeight == virtualHeight_) {
        return;
    }

    virtualLeft_   = newLeft;
    virtualTop_    = newTop;
    virtualWidth_  = newWidth;
    virtualHeight_ = newHeight;

    if (hwnd_) {
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            virtualLeft_,
            virtualTop_,
            virtualWidth_,
            virtualHeight_,
            SWP_NOACTIVATE | SWP_NOZORDER
        );
    }

    if (graphicsReady_) {
        ReleaseDeviceResources();
        if (overlayVisible_) {
            needsRender_ = true;
        }
    }
}

Microsoft::WRL::ComPtr<ID2D1PathGeometry> OverlayEngine::BuildSmoothGeometry(
    const std::vector<D2D1_POINT_2F>& pts, Stroke::ShapeKind kind) {
    if (!d2dFactory_ || pts.size() < 2) return nullptr;

    Microsoft::WRL::ComPtr<ID2D1PathGeometry> geom;
    if (FAILED(d2dFactory_->CreatePathGeometry(&geom))) return nullptr;

    Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
    if (FAILED(geom->Open(&sink))) return nullptr;

    sink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
    if (pts.size() == 2 || kind == Stroke::ShapeKind::Line || kind == Stroke::ShapeKind::Rect ||
        kind == Stroke::ShapeKind::Ellipse) {
        for (size_t i = 1; i < pts.size(); ++i) {
            sink->AddLine(pts[i]);
        }
        sink->EndFigure((kind == Stroke::ShapeKind::Rect || kind == Stroke::ShapeKind::Ellipse)
                            ? D2D1_FIGURE_END_CLOSED
                            : D2D1_FIGURE_END_OPEN);
    } else {
        // Quadratic Bezier smoothing through midpoints for silky-smooth hand-drawn curves.
        D2D1_POINT_2F firstMid = {
            (pts[0].x + pts[1].x) * 0.5f,
            (pts[0].y + pts[1].y) * 0.5f
        };
        sink->AddLine(firstMid);

        for (size_t i = 1; i + 1 < pts.size(); ++i) {
            D2D1_POINT_2F mid = {
                (pts[i].x + pts[i + 1].x) * 0.5f,
                (pts[i].y + pts[i + 1].y) * 0.5f
            };
            sink->AddQuadraticBezier(D2D1::QuadraticBezierSegment(pts[i], mid));
        }
        sink->AddLine(pts.back());
        sink->EndFigure(D2D1_FIGURE_END_OPEN);
    }
    sink->Close();
    return geom;
}

void OverlayEngine::ProcessCommands() {
    localCmds_.clear();
    AcquireSRWLockExclusive(&cmdLock_);
    localCmds_.swap(pendingCmds_);
    ReleaseSRWLockExclusive(&cmdLock_);

    if (localCmds_.empty()) return;

    for (const auto& cmd : localCmds_) {
        switch (cmd.type) {
        case DrawCommand::Type::SetToolMode:
            ApplyToolMode(cmd.tool);
            break;

        case DrawCommand::Type::BeginStroke:
            StartLocalStroke(
                cmd.x - static_cast<float>(virtualLeft_),
                cmd.y - static_cast<float>(virtualTop_),
                cmd.width,
                cmd.colorRgb
            );
            break;

        case DrawCommand::Type::AddPoint:
            AddLocalPoint(
                cmd.x - static_cast<float>(virtualLeft_),
                cmd.y - static_cast<float>(virtualTop_)
            );
            break;

        case DrawCommand::Type::EndStroke:
            FinishActiveStroke();
            break;

        case DrawCommand::Type::UndoLast: {
            if (hasActiveStroke_) {
                activeStroke_.points.clear();
                activeStroke_.bakedGeometry.Reset();
                hasActiveStroke_ = false;
                state_.isDrawing.store(false, std::memory_order_relaxed);
            } else if (!completedStrokes_.empty()) {
                completedStrokes_.pop_back();
            }

            if (completedStrokes_.empty() && !hasActiveStroke_) {
                state_.hasStrokes.store(false, std::memory_order_release);
                if (toolMode_ == AnnotateTool::None) {
                    if (overlayVisible_) {
                        if (graphicsReady_) {
                            d2dContext_->BeginDraw();
                            d2dContext_->Clear(D2D1::ColorF(0, 0, 0, 0));
                            d2dContext_->EndDraw();
                            swapChain_->Present(0, 0);
                        }
                        ShowWindow(hwnd_, SW_HIDE);
                        overlayVisible_ = false;
                    }
                    needsRender_ = false;
                    needsTrim_ = true;
                    lastClearTick_ = GetTickCount64();
                } else {
                    needsRender_ = true;
                }
            } else {
                state_.hasStrokes.store(true, std::memory_order_release);
                needsRender_ = true;
            }
            break;
        }
        case DrawCommand::Type::ClearAll: {
            completedStrokes_.clear();
            activeStroke_.points.clear();
            activeStroke_.bakedGeometry.Reset();
            hasActiveStroke_ = false;
            isErasing_ = false;
            state_.isDrawing.store(false, std::memory_order_relaxed);
            state_.hasStrokes.store(false, std::memory_order_release);

            if (toolMode_ == AnnotateTool::None) {
                if (overlayVisible_) {
                    if (graphicsReady_) {
                        // Clear backbuffer before hiding so no stale frame flashes on next show.
                        d2dContext_->BeginDraw();
                        d2dContext_->Clear(D2D1::ColorF(0, 0, 0, 0));
                        d2dContext_->EndDraw();
                        swapChain_->Present(0, 0);
                    }
                    ShowWindow(hwnd_, SW_HIDE);
                    overlayVisible_ = false;
                }
                needsRender_ = false;
                needsTrim_ = true;
                lastClearTick_ = GetTickCount64();
            } else {
                // Keep interactive overlay alive (e.g. Pen stays ready to draw fresh lines).
                needsRender_ = true;
            }
            break;
        }
        }
    }
}

void OverlayEngine::RenderFrame() {
    if (!EnsureGraphicsInitialized()) {
        needsRender_ = false;
        return;
    }

    const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    const ULONGLONG nowTick = GetTickCount64();

    auto drawStroke = [this, dpiScale, nowTick](Stroke& s, bool bakeIfMissing) {
        if (s.points.empty()) return;

        float fadeAlpha = 1.0f;
        if (s.isLaser && s.finishTick > 0) {
            const float progress = std::clamp(
                static_cast<float>(nowTick - s.finishTick) / static_cast<float>(kLaserFadeMs),
                0.0f, 1.0f);
            const float inv = 1.0f - progress;
            fadeAlpha = inv * inv; // silky quadratic fade-out
            if (fadeAlpha <= 0.01f) return;
        }

        const float cr = static_cast<float>((s.colorRgb >> 16) & 0xFF) / 255.0f;
        const float cg = static_cast<float>((s.colorRgb >> 8)  & 0xFF) / 255.0f;
        const float cb = static_cast<float>(s.colorRgb & 0xFF) / 255.0f;
        if (redBrush_)  redBrush_->SetColor(D2D1::ColorF(cr, cg, cb, 0.95f * fadeAlpha));
        if (glowBrush_) glowBrush_->SetColor(D2D1::ColorF(cr, cg, cb, (s.isLaser ? 0.42f : 0.22f) * fadeAlpha));

        const float pxWidth = s.width * dpiScale;
        if (s.points.size() == 1) {
            D2D1_ELLIPSE dot = D2D1::Ellipse(s.points[0], pxWidth * 0.5f, pxWidth * 0.5f);
            D2D1_ELLIPSE glow = D2D1::Ellipse(s.points[0], pxWidth * 0.5f + (s.isLaser ? 4.5f : 2.0f) * dpiScale,
                                              pxWidth * 0.5f + (s.isLaser ? 4.5f : 2.0f) * dpiScale);
            d2dContext_->FillEllipse(glow, glowBrush_.Get());
            d2dContext_->FillEllipse(dot, redBrush_.Get());
            return;
        }

        Microsoft::WRL::ComPtr<ID2D1PathGeometry> geom = s.bakedGeometry;
        if (!geom) {
            geom = BuildSmoothGeometry(s.points, s.shapeKind);
            if (bakeIfMissing) {
                s.bakedGeometry = geom;
            }
        }
        if (geom) {
            const float glowExpand = (s.isLaser ? 7.5f : 3.5f) * dpiScale;
            d2dContext_->DrawGeometry(geom.Get(), glowBrush_.Get(), pxWidth + glowExpand, roundStrokeStyle_.Get());
            d2dContext_->DrawGeometry(geom.Get(), redBrush_.Get(), pxWidth, roundStrokeStyle_.Get());
            if (s.isLaser && redBrush_) {
                // Radiant white-hot inner laser core!
                redBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.92f * fadeAlpha));
                d2dContext_->DrawGeometry(geom.Get(), redBrush_.Get(), std::max(1.5f, pxWidth * 0.42f), roundStrokeStyle_.Get());
            }
        }
    };

    d2dContext_->BeginDraw();
    d2dContext_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    for (auto& stroke : completedStrokes_) {
        drawStroke(stroke, true);
    }
    if (hasActiveStroke_) {
        drawStroke(activeStroke_, false);
    }

    HRESULT hr = d2dContext_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        ReleaseDeviceResources();
        return;
    }

    // Present immediately when first revealing the overlay; VSync-paced during continuous drawing.
    hr = swapChain_->Present(overlayVisible_ ? 1 : 0, 0);
    if (hr == DXGI_ERROR_DEVICE_REMOVED || hr == DXGI_ERROR_DEVICE_RESET) {
        ReleaseDeviceResources();
        return;
    }

    if (!overlayVisible_) {
        // Show topmost without activating or disturbing active window focus!
        SetWindowPos(
            hwnd_,
            HWND_TOPMOST,
            virtualLeft_,
            virtualTop_,
            virtualWidth_,
            virtualHeight_,
            SWP_SHOWWINDOW | SWP_NOACTIVATE
        );
        overlayVisible_ = true;
    }

    needsRender_ = false;
}

void OverlayEngine::ThreadMain(HINSTANCE hInstance) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool ok = CreateOverlayWindow(hInstance);
    initSuccess_.store(ok, std::memory_order_release);
    initDone_.store(true, std::memory_order_release);
    initDone_.notify_all();
    if (!ok) {
        CoUninitialize();
        return;
    }

    while (!stopRequested_.load(std::memory_order_acquire)) {
        const bool laserAnimating = HasActiveLaserStrokes();
        if (laserAnimating) {
            PruneExpiredLaserStrokes(GetTickCount64());
        }

        // Compute wait timeout: INFINITE when completely idle, 0 while laser fading/rendering, or trim delay.
        DWORD timeout = INFINITE;
        if (needsRender_ || HasActiveLaserStrokes()) {
            timeout = 0;
        } else if (needsTrim_ && graphicsReady_ && toolMode_ == AnnotateTool::None) {
            ULONGLONG elapsed = GetTickCount64() - lastClearTick_;
            if (elapsed >= kTrimDelayMs) {
                if (dxgiDevice_) {
                    dxgiDevice_->Trim();
                }
                needsTrim_ = false;
                timeout = INFINITE;
            } else {
                timeout = static_cast<DWORD>(kTrimDelayMs - elapsed);
            }
        }

        MsgWaitForMultipleObjects(1, &wakeEvent_, FALSE, timeout, QS_ALLINPUT);
        if (stopRequested_.load(std::memory_order_acquire)) break;

        // Pump window messages (e.g., WM_LBUTTONDOWN, WM_MOUSEMOVE, WM_SETCURSOR, WM_DISPLAYCHANGE).
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) {
                stopRequested_.store(true, std::memory_order_release);
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (stopRequested_.load(std::memory_order_acquire)) break;

        ProcessCommands();

        if (HasActiveLaserStrokes()) {
            PruneExpiredLaserStrokes(GetTickCount64());
            if (HasActiveLaserStrokes()) {
                needsRender_ = true;
            }
        }

        if (needsRender_ && !tempHidden_) {
            RenderFrame();
            // After Present(1, 0) returned on VSync, immediately drain any commands accumulated during Present.
            ProcessCommands();
        }
    }

    ReleaseAllGraphics();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    CoUninitialize();
}

} // namespace silk
