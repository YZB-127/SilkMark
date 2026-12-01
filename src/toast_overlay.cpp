#include "toast_overlay.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace silk {

namespace {
constexpr wchar_t kToastClassName[] = L"SilkMark_ToastPopup_Class";
constexpr UINT_PTR kToastTimerId    = 7701;
constexpr UINT kToastFrameMs        = 16;   // ~60fps smooth slide & fade
constexpr ULONGLONG kFadeInMs       = 150;
constexpr ULONGLONG kHoldMs         = 1250;
constexpr ULONGLONG kFadeOutMs      = 220;
constexpr ULONGLONG kTotalMs        = kFadeInMs + kHoldMs + kFadeOutMs;

// Sleek compact HUD card dimensions + smooth shadow halo padding (DIPs).
constexpr float kCardWidthDip   = 188.0f;
constexpr float kCardHeightDip  = 54.0f;
constexpr float kShadowPadDip   = 14.0f;
constexpr float kMarginDip      = 16.0f;
constexpr float kSlideDistDip   = 10.0f;
} // namespace

ToastOverlay::ToastOverlay(SharedState& state) : state_(state) {}

ToastOverlay::~ToastOverlay() {
    Shutdown();
}

bool ToastOverlay::Initialize(HINSTANCE hInstance) {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf());
    DWriteCreateFactory(
        DWRITE_FACTORY_TYPE_SHARED,
        __uuidof(IDWriteFactory),
        reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())
    );
    CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&wicFactory_)
    );

    if (d2dFactory_) {
        D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_CAP_STYLE_ROUND,
            D2D1_LINE_JOIN_ROUND,
            10.0f
        );
        d2dFactory_->CreateStrokeStyle(&sp, nullptr, 0, &roundStroke_);
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kToastClassName;
    RegisterClassExW(&wc);

    DWORD exStyle = WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TRANSPARENT |
                    WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW;

    hwnd_ = CreateWindowExW(
        exStyle,
        kToastClassName,
        L"SilkMark Toast",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr,
        nullptr,
        hInstance,
        nullptr
    );
    if (!hwnd_) return false;

    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    ShowWindow(hwnd_, SW_HIDE);

    // Pre-warm Direct2D + DirectWrite font pipeline once at startup (before WH_MOUSE_LL is installed)
    // so the very first trigger renders in < 0.5ms with zero hook latency.
    const int warmW = static_cast<int>(kCardWidthDip + kShadowPadDip * 2.0f);
    const int warmH = static_cast<int>(kCardHeightDip + kShadowPadDip * 2.0f);
    RenderToastBitmap(ToastKind::FixedMode, L"固定模式", L"画面锁定 · 光标限域", warmW, warmH, 1.0f);
    return true;
}

void ToastOverlay::Shutdown() {
    HideImmediate();
    if (memDC_) {
        if (oldBmp_) SelectObject(memDC_, oldBmp_);
        DeleteDC(memDC_);
        memDC_ = nullptr;
        oldBmp_ = nullptr;
    }
    if (dibBmp_) {
        DeleteObject(dibBmp_);
        dibBmp_ = nullptr;
        dibBits_ = nullptr;
    }
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    roundStroke_.Reset();
    wicFactory_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

LRESULT CALLBACK ToastOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<ToastOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_TIMER:
        if (wParam == kToastTimerId && self) {
            self->OnAnimationTick();
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void ToastOverlay::DrawToastIcon(ID2D1RenderTarget* rt, ToastKind kind, float cx, float cy,
                                 float scale, ID2D1Brush* strokeBrush) {
    const float sw = std::max(1.2f, 1.75f * scale);

    if (kind == ToastKind::FixedMode) {
        // Minimalist padlock icon (固定模式).
        D2D1_ROUNDED_RECT body = D2D1::RoundedRect(
            D2D1::RectF(cx - 5.8f * scale, cy - 1.0f * scale, cx + 5.8f * scale, cy + 7.0f * scale),
            2.2f * scale, 2.2f * scale
        );
        rt->DrawRoundedRectangle(body, strokeBrush, sw, roundStroke_.Get());

        Microsoft::WRL::ComPtr<ID2D1PathGeometry> shackle;
        if (SUCCEEDED(d2dFactory_->CreatePathGeometry(&shackle))) {
            Microsoft::WRL::ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(shackle->Open(&sink))) {
                const float r = 3.5f * scale;
                sink->BeginFigure(D2D1::Point2F(cx - r, cy - 1.0f * scale), D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddLine(D2D1::Point2F(cx - r, cy - 3.6f * scale));
                sink->AddArc(D2D1::ArcSegment(
                    D2D1::Point2F(cx + r, cy - 3.6f * scale),
                    D2D1::SizeF(r, r),
                    0.0f,
                    D2D1_SWEEP_DIRECTION_CLOCKWISE,
                    D2D1_ARC_SIZE_SMALL
                ));
                sink->AddLine(D2D1::Point2F(cx + r, cy - 1.0f * scale));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                rt->DrawGeometry(shackle.Get(), strokeBrush, sw, roundStroke_.Get());
            }
        }
        rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(cx, cy + 3.0f * scale), 1.3f * scale, 1.3f * scale), strokeBrush);
    } else if (kind == ToastKind::FollowMode) {
        // Minimalist 4-way pan arrows icon (移动模式).
        const float arm = 6.8f * scale;
        const float tip = 2.4f * scale;

        rt->DrawLine(D2D1::Point2F(cx - arm, cy), D2D1::Point2F(cx + arm, cy), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx, cy - arm), D2D1::Point2F(cx, cy + arm), strokeBrush, sw, roundStroke_.Get());

        rt->DrawLine(D2D1::Point2F(cx + arm - tip, cy - tip), D2D1::Point2F(cx + arm, cy), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx + arm - tip, cy + tip), D2D1::Point2F(cx + arm, cy), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx - arm + tip, cy - tip), D2D1::Point2F(cx - arm, cy), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx - arm + tip, cy + tip), D2D1::Point2F(cx - arm, cy), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx - tip, cy - arm + tip), D2D1::Point2F(cx, cy - arm), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx + tip, cy - arm + tip), D2D1::Point2F(cx, cy - arm), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx - tip, cy + arm - tip), D2D1::Point2F(cx, cy + arm), strokeBrush, sw, roundStroke_.Get());
        rt->DrawLine(D2D1::Point2F(cx + tip, cy + arm - tip), D2D1::Point2F(cx, cy + arm), strokeBrush, sw, roundStroke_.Get());
    } else {
        // Crisp clipboard check icon (截屏已复制).
        const float bw = 5.6f * scale;
        const float bh = 6.6f * scale;
        D2D1_ROUNDED_RECT board = D2D1::RoundedRect(
            D2D1::RectF(cx - bw, cy - bh + 1.5f * scale, cx + bw, cy + bh),
            2.2f * scale, 2.2f * scale
        );
        rt->DrawRoundedRectangle(board, strokeBrush, sw, roundStroke_.Get());
        // Top clip bar
        rt->DrawLine(
            D2D1::Point2F(cx - 2.6f * scale, cy - bh + 1.5f * scale),
            D2D1::Point2F(cx + 2.6f * scale, cy - bh + 1.5f * scale),
            strokeBrush, sw * 1.35f, roundStroke_.Get()
        );
        // Checkmark inside
        rt->DrawLine(
            D2D1::Point2F(cx - 2.7f * scale, cy + 1.2f * scale),
            D2D1::Point2F(cx - 0.6f * scale, cy + 3.4f * scale),
            strokeBrush, sw, roundStroke_.Get()
        );
        rt->DrawLine(
            D2D1::Point2F(cx - 0.6f * scale, cy + 3.4f * scale),
            D2D1::Point2F(cx + 3.1f * scale, cy - 1.2f * scale),
            strokeBrush, sw, roundStroke_.Get()
        );
    }
}

bool ToastOverlay::RenderToastBitmap(ToastKind kind, const std::wstring& title, const std::wstring& sub,
                                     int canvasW, int canvasH, float scale) {
    if (!d2dFactory_ || !dwriteFactory_ || !wicFactory_) return false;
    if (canvasW <= 0 || canvasH <= 0) return false;

    Microsoft::WRL::ComPtr<IWICBitmap> wicBmp;
    HRESULT hr = wicFactory_->CreateBitmap(
        static_cast<UINT>(canvasW),
        static_cast<UINT>(canvasH),
        GUID_WICPixelFormat32bppPBGRA,
        WICBitmapCacheOnLoad,
        &wicBmp
    );
    if (FAILED(hr)) return false;

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
        96.0f,
        96.0f
    );
    Microsoft::WRL::ComPtr<ID2D1RenderTarget> rt;
    hr = d2dFactory_->CreateWicBitmapRenderTarget(wicBmp.Get(), rtProps, &rt);
    if (FAILED(hr)) return false;

    rt->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    rt->SetTextAntialiasMode(D2D1_TEXT_ANTIALIAS_MODE_GRAYSCALE);

    // Card rectangle centered inside the shadow canvas.
    const float pad = kShadowPadDip * scale;
    const float cardL = pad;
    const float cardT = pad - 2.0f * scale;
    const float cardR = static_cast<float>(canvasW) - pad;
    const float cardB = static_cast<float>(canvasH) - pad - 2.0f * scale;
    const float cardH = cardB - cardT;
    const float radius = std::max(4.0f, 12.0f * scale);

    D2D1_ROUNDED_RECT cardRect = D2D1::RoundedRect(
        D2D1::RectF(cardL, cardT, cardR, cardB),
        radius, radius
    );

    const int resolvedToastTheme = ResolveWidgetTheme(state_, state_.toastThemeIndex.load(std::memory_order_relaxed));
    const ThemePalette& th = GetTheme(resolvedToastTheme);

    // Theme accent colors:
    D2D1_COLOR_F accent = ThemeRgb(th.accentPrimary);
    if (kind == ToastKind::FollowMode) {
        accent = ThemeRgb(th.accentSuccess);
    } else if (kind == ToastKind::CaptureCopied) {
        accent = ThemeRgb(th.accentCapture);
    } else if (kind == ToastKind::InfoAccent) {
        accent = ThemeRgb(customAccentRgb_);
    }

    // 1. Glass / theme vertical background gradient.
    D2D1_COLOR_F topCol = th.isLight
        ? ThemeRgb(0xFFFFFF, th.isLiquidGlass ? 0.86f : 0.96f)
        : ThemeRgb(th.isLiquidGlass ? 0x1A2438 : th.bgTopRgb, th.isLiquidGlass ? 0.82f : 0.95f);
    D2D1_COLOR_F botCol = th.isLight
        ? ThemeRgb(0xEEF4FC, th.isLiquidGlass ? 0.88f : 0.98f)
        : ThemeRgb(th.bgBotRgb, th.isLiquidGlass ? 0.88f : 0.97f);
    D2D1_GRADIENT_STOP bgStops[2] = {
        {0.0f, topCol},
        {1.0f, botCol}
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> bgStopCol;
    rt->CreateGradientStopCollection(bgStops, 2, &bgStopCol);
    Microsoft::WRL::ComPtr<ID2D1LinearGradientBrush> bgGradBrush;
    rt->CreateLinearGradientBrush(
        D2D1::LinearGradientBrushProperties(D2D1::Point2F(cardL, cardT), D2D1::Point2F(cardL, cardB)),
        bgStopCol.Get(),
        &bgGradBrush
    );

    // 2. Subtle ambient radial glow behind left icon badge.
    const float iconCX = cardL + 28.0f * scale;
    const float iconCY = cardT + cardH * 0.5f;
    D2D1_GRADIENT_STOP glowStops[2] = {
        {0.0f, D2D1::ColorF(accent.r, accent.g, accent.b, th.isLight ? 0.14f : 0.20f)},
        {1.0f, D2D1::ColorF(accent.r, accent.g, accent.b, 0.0f)}
    };
    Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> glowStopCol;
    rt->CreateGradientStopCollection(glowStops, 2, &glowStopCol);
    Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> ambientGlowBrush;
    rt->CreateRadialGradientBrush(
        D2D1::RadialGradientBrushProperties(D2D1::Point2F(iconCX, iconCY), D2D1::Point2F(0, 0),
                                            56.0f * scale, 42.0f * scale),
        glowStopCol.Get(),
        &ambientGlowBrush
    );

    // 3. Solid brushes adapted cleanly to active theme.
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> accentBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> badgeBgBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> badgeBorderBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> rimBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> topHighlightBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> titleBrush;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> subBrush;

    rt->CreateSolidColorBrush(accent, &accentBrush);
    rt->CreateSolidColorBrush(D2D1::ColorF(accent.r, accent.g, accent.b, th.isLight ? 0.12f : 0.15f), &badgeBgBrush);
    rt->CreateSolidColorBrush(D2D1::ColorF(accent.r, accent.g, accent.b, th.isLight ? 0.34f : 0.32f), &badgeBorderBrush);
    rt->CreateSolidColorBrush(
        th.isLight ? D2D1::ColorF(0.06f, 0.09f, 0.16f, 0.14f)
                   : D2D1::ColorF(1.0f, 1.0f, 1.0f, th.isLiquidGlass ? 0.28f : 0.14f),
        &rimBrush
    );
    rt->CreateSolidColorBrush(
        D2D1::ColorF(1.0f, 1.0f, 1.0f, th.isLiquidGlass ? 0.32f : 0.12f),
        &topHighlightBrush
    );
    rt->CreateSolidColorBrush(ThemeRgb(th.textPrimary), &titleBrush);
    rt->CreateSolidColorBrush(ThemeRgb(th.textMuted), &subBrush);

    // 4. Typography (Microsoft YaHei UI SemiBold + Regular).
    Microsoft::WRL::ComPtr<IDWriteTextFormat> titleFmt;
    Microsoft::WRL::ComPtr<IDWriteTextFormat> subFmt;
    dwriteFactory_->CreateTextFormat(
        L"Microsoft YaHei UI",
        nullptr,
        DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        std::max(8.0f, 14.5f * scale),
        L"zh-CN",
        &titleFmt
    );
    dwriteFactory_->CreateTextFormat(
        L"Microsoft YaHei UI",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        std::max(6.5f, 10.5f * scale),
        L"zh-CN",
        &subFmt
    );
    if (!titleFmt || !subFmt) return false;

    rt->BeginDraw();
    rt->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    // A. Smooth 12-step Gaussian-like soft drop shadow (reuses a single brush across all 12 steps!).
    constexpr int kShadowSteps = 12;
    Microsoft::WRL::ComPtr<ID2D1SolidColorBrush> shBrush;
    rt->CreateSolidColorBrush(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.01f), &shBrush);
    if (shBrush) {
        for (int i = kShadowSteps; i >= 1; --i) {
            const float t = static_cast<float>(i) / static_cast<float>(kShadowSteps);
            const float spread = t * 10.0f * scale;
            const float dy = (1.0f + t * 5.0f) * scale;
            const float falloff = (1.0f - t) * (1.0f - t);
            const float alpha = 0.008f + 0.026f * falloff;
            shBrush->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, alpha));
            D2D1_ROUNDED_RECT shRect = D2D1::RoundedRect(
                D2D1::RectF(cardL - spread * 0.65f, cardT - spread * 0.30f + dy,
                            cardR + spread * 0.65f, cardB + spread * 0.65f + dy),
                radius + spread * 0.45f,
                radius + spread * 0.45f
            );
            rt->FillRoundedRectangle(shRect, shBrush.Get());
        }
    }

    // B. Dark glass gradient card body.
    rt->FillRoundedRectangle(cardRect, bgGradBrush.Get());

    // C. Soft ambient accent glow clipped inside the card.
    rt->PushAxisAlignedClip(D2D1::RectF(cardL, cardT, cardR, cardB), D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    if (ambientGlowBrush) {
        rt->FillRoundedRectangle(cardRect, ambientGlowBrush.Get());
    }
    rt->PopAxisAlignedClip();

    // D. Slim glowing pill accent indicator along the left inner edge.
    const float pillW = std::max(2.0f, 2.8f * scale);
    const float pillH = 22.0f * scale;
    D2D1_ROUNDED_RECT accentPill = D2D1::RoundedRect(
        D2D1::RectF(cardL + 5.0f * scale, iconCY - pillH * 0.5f,
                    cardL + 5.0f * scale + pillW, iconCY + pillH * 0.5f),
        pillW * 0.5f, pillW * 0.5f
    );
    rt->FillRoundedRectangle(accentPill, accentBrush.Get());

    // E. Frosted squircle icon badge + crisp vector mode icon.
    const float badgeHalf = 14.5f * scale;
    const float badgeCX = cardL + 30.5f * scale;
    D2D1_ROUNDED_RECT badgeRect = D2D1::RoundedRect(
        D2D1::RectF(badgeCX - badgeHalf, iconCY - badgeHalf,
                    badgeCX + badgeHalf, iconCY + badgeHalf),
        8.0f * scale, 8.0f * scale
    );
    rt->FillRoundedRectangle(badgeRect, badgeBgBrush.Get());
    rt->DrawRoundedRectangle(badgeRect, badgeBorderBrush.Get(), std::max(0.8f, 1.0f * scale));
    DrawToastIcon(rt.Get(), kind, badgeCX, iconCY, scale, accentBrush.Get());

    // F. Crisp hairline glass rim + subtle top specular highlight.
    rt->DrawRoundedRectangle(cardRect, rimBrush.Get(), std::max(0.8f, 1.0f * scale));
    rt->DrawLine(
        D2D1::Point2F(cardL + radius, cardT + 0.8f * scale),
        D2D1::Point2F(cardR - radius, cardT + 0.8f * scale),
        topHighlightBrush.Get(),
        std::max(0.7f, 0.9f * scale)
    );

    // G. Refined balanced two-line text layout.
    const float textL = badgeCX + badgeHalf + 11.5f * scale;
    const float textR = cardR - 12.0f * scale;
    D2D1_RECT_F titleRect = D2D1::RectF(textL, cardT + 9.0f * scale, textR, cardT + 29.5f * scale);
    D2D1_RECT_F subRect   = D2D1::RectF(textL, cardT + 29.5f * scale, textR, cardB - 7.0f * scale);

    rt->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), titleFmt.Get(), titleRect, titleBrush.Get());
    rt->DrawTextW(sub.c_str(), static_cast<UINT32>(sub.size()), subFmt.Get(), subRect, subBrush.Get());

    hr = rt->EndDraw();
    if (FAILED(hr)) return false;

    // Copy rendered premultiplied pixels into our reusable GDI 32-bit DIB section.
    if (bmpWidth_ != canvasW || bmpHeight_ != canvasH || !dibBmp_) {
        if (memDC_) {
            if (oldBmp_) SelectObject(memDC_, oldBmp_);
            DeleteDC(memDC_);
            memDC_ = nullptr;
            oldBmp_ = nullptr;
        }
        if (dibBmp_) {
            DeleteObject(dibBmp_);
            dibBmp_ = nullptr;
            dibBits_ = nullptr;
        }

        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = canvasW;
        bmi.bmiHeader.biHeight = -canvasH; // top-down
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;

        HDC screenDC = GetDC(nullptr);
        memDC_ = CreateCompatibleDC(screenDC);
        dibBmp_ = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
        ReleaseDC(nullptr, screenDC);

        if (!memDC_ || !dibBmp_ || !dibBits_) return false;
        oldBmp_ = SelectObject(memDC_, dibBmp_);
        bmpWidth_ = canvasW;
        bmpHeight_ = canvasH;
    }

    WICRect lockRect{0, 0, canvasW, canvasH};
    hr = wicBmp->CopyPixels(&lockRect, static_cast<UINT>(canvasW * 4), static_cast<UINT>(canvasW * canvasH * 4),
                            static_cast<BYTE*>(dibBits_));
    return SUCCEEDED(hr);
}

void ToastOverlay::ApplyLayeredFrame(BYTE alpha, int offsetY) {
    if (!hwnd_ || !memDC_ || bmpWidth_ <= 0 || bmpHeight_ <= 0) return;

    POINT ptDst{basePosX_, basePosY_ + offsetY};
    SIZE szWnd{bmpWidth_, bmpHeight_};
    POINT ptSrc{0, 0};

    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.BlendFlags = 0;
    bf.SourceConstantAlpha = alpha;
    bf.AlphaFormat = AC_SRC_ALPHA;

    UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &szWnd, memDC_, &ptSrc, 0, &bf, ULW_ALPHA);
}

void ToastOverlay::ShowModeToast(bool followMode) {
    if (!state_.toastEnabled.load(std::memory_order_relaxed)) return;
    if (followMode) {
        ShowToastInternal(ToastKind::FollowMode, L"移动模式", L"边缘触控 · 自由平移");
    } else {
        ShowToastInternal(ToastKind::FixedMode, L"固定模式", L"画面锁定 · 光标限域");
    }
}

void ToastOverlay::ShowCaptureToast(int widthPx, int heightPx) {
    if (!state_.toastEnabled.load(std::memory_order_relaxed)) return;
    std::wstring sub = std::to_wstring(widthPx) + L" × " + std::to_wstring(heightPx) + L" · 已复制";
    ShowToastInternal(ToastKind::CaptureCopied, L"截屏已复制", sub);
}

void ToastOverlay::ShowInfoToast(const std::wstring& title, const std::wstring& sub, uint32_t accentRgb) {
    if (!state_.toastEnabled.load(std::memory_order_relaxed)) return;
    customAccentRgb_ = accentRgb;
    ShowToastInternal(ToastKind::InfoAccent, title, sub);
}

void ToastOverlay::ShowToastInternal(ToastKind kind, const std::wstring& title, const std::wstring& sub) {
    if (!hwnd_) return;

    // Resolve active monitor work area (follows cursor on multi-monitor setups!).
    POINT cursorPt{};
    GetCursorPos(&cursorPt);
    HMONITOR hMon = MonitorFromPoint(cursorPt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT workArea{};
    RECT monRect{};
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        workArea = mi.rcWork;
        monRect  = mi.rcMonitor;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        monRect = RECT{0, 0, std::max(1, GetSystemMetrics(SM_CXSCREEN)), std::max(1, GetSystemMetrics(SM_CYSCREEN))};
    }

    const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;

    // Account for active fullscreen magnification so the toast ALWAYS lands in the
    // visible bottom-right corner of the physical screen at a consistent readable size!
    const float mag = std::max(1.0f, state_.currentMag.load(std::memory_order_acquire));
    const float effectiveScale = dpiScale / mag;

    const float cardW = (kind == ToastKind::InfoAccent) ? 236.0f : kCardWidthDip;
    const float totalWDip = cardW + kShadowPadDip * 2.0f;
    const float totalHDip = kCardHeightDip + kShadowPadDip * 2.0f;

    const int wPx = std::max(110, static_cast<int>(std::lround(totalWDip * effectiveScale)));
    const int hPx = std::max(36,  static_cast<int>(std::lround(totalHDip * effectiveScale)));
    const int marginPx = std::max(4, static_cast<int>(std::lround((kMarginDip - kShadowPadDip) * effectiveScale)));
    slideDistPx_ = std::max(3, static_cast<int>(std::lround(kSlideDistDip * effectiveScale)));

    if (mag <= 1.01f) {
        basePosX_ = workArea.right - wPx - marginPx;
        basePosY_ = workArea.bottom - hPx - marginPx;
    } else {
        const float offX = static_cast<float>(state_.currentOffX.load(std::memory_order_relaxed));
        const float offY = static_cast<float>(state_.currentOffY.load(std::memory_order_relaxed));
        const float monW = static_cast<float>(std::max<LONG>(1, monRect.right - monRect.left));
        const float workH = static_cast<float>(std::max<LONG>(1, workArea.bottom - monRect.top));
        const float visRight  = offX + monW / mag;
        const float visBottom = offY + workH / mag;
        basePosX_ = static_cast<int>(std::lround(visRight)) - wPx - marginPx;
        basePosY_ = static_cast<int>(std::lround(visBottom)) - hPx - marginPx;
    }

    if (!RenderToastBitmap(kind, title, sub, wPx, hPx, effectiveScale)) {
        return;
    }

    showStartTick_ = GetTickCount64();
    if (!visible_) {
        SetWindowPos(hwnd_, HWND_TOPMOST, basePosX_, basePosY_ + slideDistPx_, wPx, hPx,
                     SWP_SHOWWINDOW | SWP_NOACTIVATE);
        ApplyLayeredFrame(35, slideDistPx_);
        visible_ = true;
        phase_ = AnimPhase::FadeIn;
        SetTimer(hwnd_, kToastTimerId, kToastFrameMs, nullptr);
    } else {
        SetWindowPos(hwnd_, HWND_TOPMOST, basePosX_, basePosY_, wPx, hPx, SWP_NOACTIVATE);
        ApplyLayeredFrame(255, 0);
        showStartTick_ = GetTickCount64() - kFadeInMs;
        phase_ = AnimPhase::Hold;
        SetTimer(hwnd_, kToastTimerId, static_cast<UINT>(kHoldMs), nullptr);
    }
}

void ToastOverlay::OnAnimationTick() {
    if (!visible_) {
        KillTimer(hwnd_, kToastTimerId);
        phase_ = AnimPhase::Hidden;
        return;
    }

    const ULONGLONG elapsed = GetTickCount64() - showStartTick_;
    if (elapsed >= kTotalMs) {
        HideImmediate();
        return;
    }

    if (elapsed < kFadeInMs) {
        float t = static_cast<float>(elapsed) / static_cast<float>(kFadeInMs);
        float eased = 1.0f - (1.0f - t) * (1.0f - t) * (1.0f - t); // ease-out cubic
        BYTE alpha = static_cast<BYTE>(std::clamp(35.0f + eased * 220.0f, 0.0f, 255.0f));
        int offsetY = static_cast<int>(std::lround((1.0f - eased) * static_cast<float>(slideDistPx_)));
        ApplyLayeredFrame(alpha, offsetY);
        return;
    }

    if (elapsed < kFadeInMs + kHoldMs) {
        // Static hold phase: commit final opaque frame ONCE, then sleep until fade-out begins!
        if (phase_ != AnimPhase::Hold) {
            ApplyLayeredFrame(255, 0);
            phase_ = AnimPhase::Hold;
            const ULONGLONG remainHold = (kFadeInMs + kHoldMs) - elapsed;
            SetTimer(hwnd_, kToastTimerId, static_cast<UINT>(std::max<ULONGLONG>(16, remainHold)), nullptr);
        }
        return;
    }

    if (phase_ != AnimPhase::FadeOut) {
        phase_ = AnimPhase::FadeOut;
        SetTimer(hwnd_, kToastTimerId, kToastFrameMs, nullptr);
    }
    float t = static_cast<float>(elapsed - (kFadeInMs + kHoldMs)) / static_cast<float>(kFadeOutMs);
    float eased = (1.0f - t) * (1.0f - t); // ease-in quad
    BYTE alpha = static_cast<BYTE>(std::clamp(eased * 255.0f, 0.0f, 255.0f));
    int offsetY = static_cast<int>(std::lround(t * t * static_cast<float>(slideDistPx_) * 0.5f));
    ApplyLayeredFrame(alpha, offsetY);
}

void ToastOverlay::HideImmediate() {
    if (hwnd_) {
        KillTimer(hwnd_, kToastTimerId);
        ShowWindow(hwnd_, SW_HIDE);
    }
    visible_ = false;
    phase_ = AnimPhase::Hidden;
}

} // namespace silk
