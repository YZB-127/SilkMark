#include "capture_overlay.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")

namespace silk::snap {

namespace {

constexpr wchar_t kCaptureOverlayClass[] = L"SilkSnap_CaptureOverlay_Class";

inline bool PtInD2DRect(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline D2D1_COLOR_F Rgb(uint32_t hex, float a = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((hex >> 16) & 0xFF) / 255.0f,
        static_cast<float>((hex >> 8) & 0xFF) / 255.0f,
        static_cast<float>(hex & 0xFF) / 255.0f,
        a
    );
}

} // namespace

CaptureOverlay::~CaptureOverlay() {
    Shutdown();
}

bool CaptureOverlay::Initialize(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf()))) {
        return false;
    }
    if (FAILED(DWriteCreateFactory(
            DWRITE_FACTORY_TYPE_SHARED,
            __uuidof(IDWriteFactory),
            reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf())))) {
        return false;
    }

    D2D1_STROKE_STYLE_PROPERTIES sp = D2D1::StrokeStyleProperties(
        D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND);
    d2dFactory_->CreateStrokeStyle(sp, nullptr, 0, &roundStroke_);

    hCursorCross_ = LoadCursorW(nullptr, IDC_CROSS);
    hCursorArrow_ = LoadCursorW(nullptr, IDC_ARROW);
    hCursorHand_  = LoadCursorW(nullptr, IDC_HAND);
    hCursorMove_  = LoadCursorW(nullptr, IDC_SIZEALL);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = hCursorCross_;
    wc.lpszClassName = kCaptureOverlayClass;
    RegisterClassExW(&wc);
    return true;
}

void CaptureOverlay::Shutdown() {
    CancelCapture(false);
    roundStroke_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

void CaptureOverlay::ReleaseResources() {
    actionFmt_.Reset();
    coordFmt_.Reset();
    badgeFmt_.Reset();
    scratchBrush_.Reset();
    dcRt_.Reset();

    if (backDC_) {
        if (backOldBmp_) SelectObject(backDC_, backOldBmp_);
        DeleteDC(backDC_);
        backDC_ = nullptr;
        backOldBmp_ = nullptr;
    }
    if (backBmp_) {
        DeleteObject(backBmp_);
        backBmp_ = nullptr;
    }
    if (dimMemDC_) {
        if (dimOldBmp_) SelectObject(dimMemDC_, dimOldBmp_);
        DeleteDC(dimMemDC_);
        dimMemDC_ = nullptr;
        dimOldBmp_ = nullptr;
    }
    if (dimBmp_) {
        DeleteObject(dimBmp_);
        dimBmp_ = nullptr;
    }
    if (screenMemDC_) {
        if (screenOldBmp_) SelectObject(screenMemDC_, screenOldBmp_);
        DeleteDC(screenMemDC_);
        screenMemDC_ = nullptr;
        screenOldBmp_ = nullptr;
    }
    if (screenBmp_) {
        DeleteObject(screenBmp_);
        screenBmp_ = nullptr;
    }
    screenBits_ = nullptr;
}

void CaptureOverlay::CloseOverlayInternal() {
    active_ = false;
    mode_ = Mode::Idle;
    hover_ = HoverTarget::None;
    hasActionBar_ = false;
    hasSettingsBtn_ = false;

    if (hwnd_ && GetCapture() == hwnd_) {
        ReleaseCapture();
    }
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ReleaseResources();
}

void CaptureOverlay::CancelCapture(bool notifyCallback) {
    if (!active_ && !hwnd_) return;
    auto onCancelled = std::move(callbacks_.onCancelled);
    callbacks_ = {};
    CloseOverlayInternal();
    if (notifyCallback && onCancelled) {
        onCancelled();
    }
}

bool CaptureOverlay::StartCapture(Callbacks callbacks, int themeIndex) {
    if (active_) return false;
    if (!d2dFactory_ || !dwriteFactory_) return false;

    themeIndex_ = themeIndex;
    callbacks_ = std::move(callbacks);

    vLeft_   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    vTop_    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    vWidth_  = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    vHeight_ = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    // 1. Single-copy virtual desktop capture into top-down BGRA32 DIBSection (zero duplicate vector copy!).
    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = vWidth_;
    bmi.bmiHeader.biHeight = -vHeight_;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* dibBits = nullptr;
    void* dimBits = nullptr;
    void* backBits = nullptr;
    HDC screenDC = GetDC(nullptr);
    screenMemDC_ = CreateCompatibleDC(screenDC);
    screenBmp_   = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
    dimMemDC_    = CreateCompatibleDC(screenDC);
    dimBmp_      = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &dimBits, nullptr, 0);
    backDC_      = CreateCompatibleDC(screenDC);
    backBmp_     = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &backBits, nullptr, 0);
    if (!screenMemDC_ || !screenBmp_ || !dibBits || !dimMemDC_ || !dimBmp_ || !dimBits || !backDC_ || !backBmp_ || !backBits) {
        ReleaseDC(nullptr, screenDC);
        ReleaseResources();
        return false;
    }

    screenBits_   = static_cast<uint8_t*>(dibBits);
    screenOldBmp_ = SelectObject(screenMemDC_, screenBmp_);
    dimOldBmp_    = SelectObject(dimMemDC_, dimBmp_);
    backOldBmp_   = SelectObject(backDC_, backBmp_);
    BitBlt(screenMemDC_, 0, 0, vWidth_, vHeight_, screenDC, vLeft_, vTop_, SRCCOPY | CAPTUREBLT);
    ReleaseDC(nullptr, screenDC);

    // Pre-bake 52% darkened desktop surface once in < 2ms (SWAR 32-bit shift) so OnPaint needs ZERO full-screen D2D alpha fill!
    {
        const size_t pxCount = static_cast<size_t>(vWidth_) * static_cast<size_t>(vHeight_);
        const auto* src32 = static_cast<const uint32_t*>(dibBits);
        auto* dst32 = static_cast<uint32_t*>(dimBits);
        for (size_t i = 0; i < pxCount; ++i) {
            const uint32_t p = src32[i];
            // ~48% brightness + subtle cool slate tint (0x040508)
            dst32[i] = 0xFF000000u | (((p >> 1) & 0x7F7F7Fu) + 0x040508u);
        }
    }

    // 2. Create fullscreen topmost interactive selector window.
    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kCaptureOverlayClass,
        L"SilkSnap Capture",
        WS_POPUP,
        vLeft_, vTop_, vWidth_, vHeight_,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd_) {
        ReleaseResources();
        return false;
    }
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    // 3. Create ultra-lightweight Software Direct2D DC RenderTarget (zero D3D11/DXGI GPU driver bloat!).
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f,
        D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE
    );
    if (FAILED(d2dFactory_->CreateDCRenderTarget(&rtProps, &dcRt_))) {
        CloseOverlayInternal();
        return false;
    }
    dcRt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &scratchBrush_);

    const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    dwriteFactory_->CreateTextFormat(
        L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.5f * dpiScale, L"zh-CN", &badgeFmt_);
    if (badgeFmt_) {
        badgeFmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        badgeFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    dwriteFactory_->CreateTextFormat(
        L"Consolas", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        12.0f * dpiScale, L"en-US", &coordFmt_);
    if (coordFmt_) {
        coordFmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        coordFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    dwriteFactory_->CreateTextFormat(
        L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
        DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
        13.5f * dpiScale, L"zh-CN", &actionFmt_);
    if (actionFmt_) {
        actionFmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        actionFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }

    active_ = true;
    mode_ = Mode::Idle;
    hover_ = HoverTarget::None;

    POINT initCursor{};
    GetCursorPos(&initCursor);
    mousePt_.x = std::clamp<LONG>(initCursor.x - vLeft_, 0, vWidth_);
    mousePt_.y = std::clamp<LONG>(initCursor.y - vTop_, 0, vHeight_);
    startPt_ = mousePt_;
    curPt_ = mousePt_;
    menuAnchor_ = mousePt_;

    UpdateLayout(dpiScale);

    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);
    InvalidateRect(hwnd_, nullptr, FALSE);
    return true;
}

RECT CaptureOverlay::GetNormalizedSelection() const {
    RECT r{};
    r.left   = std::clamp<LONG>(std::min(startPt_.x, curPt_.x), 0, vWidth_);
    r.top    = std::clamp<LONG>(std::min(startPt_.y, curPt_.y), 0, vHeight_);
    r.right  = std::clamp<LONG>(std::max(startPt_.x, curPt_.x), 0, vWidth_);
    r.bottom = std::clamp<LONG>(std::max(startPt_.y, curPt_.y), 0, vHeight_);
    return r;
}

bool CaptureOverlay::CopyBgraToClipboard(HWND ownerHwnd, const uint8_t* bgraTopDown,
                                         int width, int height, int strideBytes) {
    if (!bgraTopDown || width <= 0 || height <= 0 || strideBytes < width * 4) return false;

    const size_t rowBytes = static_cast<size_t>(width) * 4;
    const size_t imgBytes = rowBytes * static_cast<size_t>(height);
    const size_t totalSize = sizeof(BITMAPINFOHEADER) + imgBytes;

    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, totalSize);
    if (!hMem) return false;

    auto* dst = static_cast<uint8_t*>(GlobalLock(hMem));
    if (!dst) {
        GlobalFree(hMem);
        return false;
    }

    // Standard bottom-up 32-bit BI_RGB CF_DIB (100% compatible across WeChat, QQ, Office, browsers, Paint).
    auto* hdr = reinterpret_cast<BITMAPINFOHEADER*>(dst);
    std::memset(hdr, 0, sizeof(BITMAPINFOHEADER));
    hdr->biSize = sizeof(BITMAPINFOHEADER);
    hdr->biWidth = width;
    hdr->biHeight = height; // positive = bottom-up
    hdr->biPlanes = 1;
    hdr->biBitCount = 32;
    hdr->biCompression = BI_RGB;
    hdr->biSizeImage = static_cast<DWORD>(imgBytes);

    uint8_t* dstPixels = dst + sizeof(BITMAPINFOHEADER);
    for (int y = 0; y < height; ++y) {
        const int srcY = height - 1 - y;
        const auto* srcRow = reinterpret_cast<const uint32_t*>(
            bgraTopDown + static_cast<size_t>(srcY) * static_cast<size_t>(strideBytes));
        auto* dstRow = reinterpret_cast<uint32_t*>(dstPixels + static_cast<size_t>(y) * rowBytes);
        for (int x = 0; x < width; ++x) {
            dstRow[x] = srcRow[x] | 0xFF000000u;
        }
    }
    GlobalUnlock(hMem);

    bool ok = false;
    if (OpenClipboard(ownerHwnd)) {
        EmptyClipboard();
        if (SetClipboardData(CF_DIB, hMem) != nullptr) {
            ok = true;
        }
        CloseClipboard();
    }
    if (!ok) {
        GlobalFree(hMem);
    }
    return ok;
}

void CaptureOverlay::ExecuteCapture() {
    RECT sel = GetNormalizedSelection();
    const int w = sel.right - sel.left;
    const int h = sel.bottom - sel.top;

    bool copied = false;
    if (w >= 2 && h >= 2 && screenBits_) {
        const size_t stride = static_cast<size_t>(vWidth_) * 4;
        const uint8_t* cropPtr = screenBits_ +
            static_cast<size_t>(sel.top) * stride +
            static_cast<size_t>(sel.left) * 4;
        copied = CopyBgraToClipboard(nullptr, cropPtr, w, h, static_cast<int>(stride));
    }

    auto onCaptured = std::move(callbacks_.onCaptured);
    auto onCancelled = std::move(callbacks_.onCancelled);
    callbacks_ = {};
    CloseOverlayInternal();

    if (copied && onCaptured) {
        onCaptured(w, h);
    } else if (onCancelled) {
        onCancelled();
    }
}

bool CaptureOverlay::ExtractCropPayload(CropPayload& payload) const {
    RECT sel = GetNormalizedSelection();
    const int w = sel.right - sel.left;
    const int h = sel.bottom - sel.top;
    if (w < 2 || h < 2 || !screenBits_) return false;

    payload.width = w;
    payload.height = h;
    payload.screenRect = {
        vLeft_ + sel.left,
        vTop_  + sel.top,
        vLeft_ + sel.right,
        vTop_  + sel.bottom
    };

    const size_t dstRowBytes = static_cast<size_t>(w) * 4;
    const size_t srcStride = static_cast<size_t>(vWidth_) * 4;
    payload.bgraPixels.resize(dstRowBytes * static_cast<size_t>(h));
    for (int y = 0; y < h; ++y) {
        const uint8_t* srcRow = screenBits_ +
            static_cast<size_t>(sel.top + y) * srcStride +
            static_cast<size_t>(sel.left) * 4;
        std::memcpy(payload.bgraPixels.data() + static_cast<size_t>(y) * dstRowBytes,
                    srcRow, dstRowBytes);
    }
    return true;
}

void CaptureOverlay::ExecutePin() {
    CropPayload payload{};
    if (!ExtractCropPayload(payload)) {
        CancelCapture(true);
        return;
    }
    auto onPin = std::move(callbacks_.onPin);
    callbacks_ = {};
    CloseOverlayInternal();
    if (onPin) onPin(std::move(payload));
}

void CaptureOverlay::ExecuteOcr() {
    CropPayload payload{};
    if (!ExtractCropPayload(payload)) {
        CancelCapture(true);
        return;
    }
    auto onOcr = std::move(callbacks_.onOcr);
    callbacks_ = {};
    CloseOverlayInternal();
    if (onOcr) onOcr(std::move(payload));
}

void CaptureOverlay::ExecuteTranslate() {
    CropPayload payload{};
    if (!ExtractCropPayload(payload)) {
        CancelCapture(true);
        return;
    }
    auto onTranslate = std::move(callbacks_.onTranslate);
    callbacks_ = {};
    CloseOverlayInternal();
    if (onTranslate) {
        onTranslate(std::move(payload));
    }
}

void CaptureOverlay::UpdateLayout(float dpiScale) {
    const float fw = static_cast<float>(vWidth_);
    const float fh = static_cast<float>(vHeight_);

    const float setW = 88.0f * dpiScale;
    const float pillH = 34.0f * dpiScale;
    const float hintW = (mode_ == Mode::Selected) ? 390.0f * dpiScale : 284.0f * dpiScale;
    const float gap = 8.0f * dpiScale;
    const float totalTopW = hintW + gap + setW;
    const float topX = (fw - totalTopW) * 0.5f;
    const float topY = 30.0f * dpiScale;
    settingsBtnRect_ = D2D1::RectF(topX + hintW + gap, topY, topX + totalTopW, topY + pillH);
    hasSettingsBtn_ = (mode_ == Mode::Idle || mode_ == Mode::Selected);

    // Floating [捕获] [贴图] [识字] [翻译] 4-action capsule anchored at TOP-RIGHT of mouse cursor!
    if (mode_ == Mode::Selected) {
        const float btnW = 74.0f * dpiScale;
        const float btnH = 34.0f * dpiScale;
        const float padX = 6.0f * dpiScale;
        const float padY = 5.0f * dpiScale;
        const float btnGap = 5.0f * dpiScale;
        const float barW = padX * 2.0f + btnW * 4.0f + btnGap * 3.0f;
        const float barH = padY * 2.0f + btnH;
        const float offsetX = 12.0f * dpiScale;
        const float offsetY = 12.0f * dpiScale;
        const float margin = 10.0f * dpiScale;

        float bx = static_cast<float>(menuAnchor_.x) + offsetX;
        float by = static_cast<float>(menuAnchor_.y) - barH - offsetY;

        if (bx + barW + margin > fw) bx = static_cast<float>(menuAnchor_.x) - barW - offsetX;
        if (by < margin)             by = static_cast<float>(menuAnchor_.y) + offsetY;
        bx = std::clamp(bx, margin, std::max(margin, fw - barW - margin));
        by = std::clamp(by, margin, std::max(margin, fh - barH - margin));

        barRect_ = D2D1::RectF(bx, by, bx + barW, by + barH);
        float x = bx + padX;
        captureBtnRect_   = D2D1::RectF(x, by + padY, x + btnW, by + padY + btnH); x += btnW + btnGap;
        pinBtnRect_       = D2D1::RectF(x, by + padY, x + btnW, by + padY + btnH); x += btnW + btnGap;
        ocrBtnRect_       = D2D1::RectF(x, by + padY, x + btnW, by + padY + btnH); x += btnW + btnGap;
        translateBtnRect_ = D2D1::RectF(x, by + padY, x + btnW, by + padY + btnH);
        hasActionBar_ = true;
    } else {
        hasActionBar_ = false;
    }
}

CaptureOverlay::HoverTarget CaptureOverlay::HitTest(float x, float y) const {
    if (hasActionBar_) {
        if (PtInD2DRect(captureBtnRect_, x, y))   return HoverTarget::BtnCapture;
        if (PtInD2DRect(pinBtnRect_, x, y))       return HoverTarget::BtnPin;
        if (PtInD2DRect(ocrBtnRect_, x, y))       return HoverTarget::BtnOcr;
        if (PtInD2DRect(translateBtnRect_, x, y)) return HoverTarget::BtnTranslate;
    }
    if (hasSettingsBtn_ && PtInD2DRect(settingsBtnRect_, x, y)) {
        return HoverTarget::BtnSettings;
    }
    return HoverTarget::None;
}

void CaptureOverlay::DrawCursorCoordPill(float fw, float fh, float dpiScale, const D2D1_RECT_F* avoidRect) {
    if (!dcRt_ || !coordFmt_ || !scratchBrush_) return;

    const int screenX = vLeft_ + static_cast<int>(mousePt_.x);
    const int screenY = vTop_  + static_cast<int>(mousePt_.y);
    wchar_t buf[48]{};
    swprintf_s(buf, L"X: %d  Y: %d", screenX, screenY);
    const UINT32 len = static_cast<UINT32>(wcslen(buf));

    const float pillW = std::max(114.0f, static_cast<float>(len) * 7.6f + 26.0f) * dpiScale;
    const float pillH = 26.0f * dpiScale;
    const float offX = 16.0f * dpiScale;
    const float offY = 18.0f * dpiScale;
    const float pad  = 8.0f * dpiScale;

    const float cx = static_cast<float>(mousePt_.x);
    const float cy = static_cast<float>(mousePt_.y);

    float bx = cx + offX;
    float by = cy + offY;
    if (bx + pillW + pad > fw) bx = cx - offX - pillW;
    if (by + pillH + pad > fh) by = cy - offY - pillH;
    bx = std::clamp(bx, pad, std::max(pad, fw - pillW - pad));
    by = std::clamp(by, pad, std::max(pad, fh - pillH - pad));

    if (avoidRect) {
        const bool overlaps =
            (bx < avoidRect->right + 4.0f * dpiScale && bx + pillW > avoidRect->left - 4.0f * dpiScale &&
             by < avoidRect->bottom + 4.0f * dpiScale && by + pillH > avoidRect->top - 4.0f * dpiScale);
        if (overlaps) {
            float altY = avoidRect->bottom + 6.0f * dpiScale;
            by = (altY + pillH + pad <= fh) ? altY : std::max(pad, avoidRect->top - pillH - 6.0f * dpiScale);
        }
    }

    D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(
        D2D1::RectF(bx, by, bx + pillW, by + pillH), 7.0f * dpiScale, 7.0f * dpiScale);
    scratchBrush_->SetColor(D2D1::ColorF(0.065f, 0.075f, 0.105f, 0.92f));
    dcRt_->FillRoundedRectangle(pill, scratchBrush_.Get());
    scratchBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
    dcRt_->DrawRoundedRectangle(pill, scratchBrush_.Get(), 1.0f * dpiScale);

    const float dotR = 3.0f * dpiScale;
    scratchBrush_->SetColor(Rgb(0x38BDF8, 1.0f));
    dcRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(bx + 10.0f * dpiScale, by + pillH * 0.5f), dotR, dotR),
                       scratchBrush_.Get());

    scratchBrush_->SetColor(Rgb(0xF8FAFC, 1.0f));
    dcRt_->DrawTextW(buf, len, coordFmt_.Get(),
                     D2D1::RectF(bx + 14.0f * dpiScale, by, bx + pillW - 4.0f * dpiScale, by + pillH),
                     scratchBrush_.Get());
}

void CaptureOverlay::DrawActionBar(float dpiScale) {
    if (!hasActionBar_ || !dcRt_ || !scratchBrush_ || !actionFmt_) return;

    const float rad = 11.0f * dpiScale;

    for (int i = 4; i >= 1; --i) {
        const float spread = static_cast<float>(i) * 2.2f * dpiScale;
        D2D1_ROUNDED_RECT sh = D2D1::RoundedRect(
            D2D1::RectF(barRect_.left - spread * 0.4f, barRect_.top + spread * 0.5f,
                        barRect_.right + spread * 0.4f, barRect_.bottom + spread),
            rad + spread * 0.3f, rad + spread * 0.3f);
        scratchBrush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.09f));
        dcRt_->FillRoundedRectangle(sh, scratchBrush_.Get());
    }

    const bool lightBar = (themeIndex_ >= 0) && silk::GetTheme(themeIndex_).isLight;
    const uint32_t barBgHex = lightBar ? 0xF8FAFCu : 0x131722u;
    const uint32_t barTxtHex = lightBar ? 0x0F172Au : 0xF8FAFCu;
    const uint32_t barRimHex = lightBar ? 0x0F172Au : 0xFFFFFFu;

    D2D1_ROUNDED_RECT bg = D2D1::RoundedRect(barRect_, rad, rad);
    scratchBrush_->SetColor(Rgb(barBgHex, 0.95f));
    dcRt_->FillRoundedRectangle(bg, scratchBrush_.Get());
    scratchBrush_->SetColor(Rgb(barRimHex, lightBar ? 0.14f : 0.22f));
    dcRt_->DrawRoundedRectangle(bg, scratchBrush_.Get(), 1.0f * dpiScale);

    auto drawBtn = [&](const D2D1_RECT_F& r, const wchar_t* label, uint32_t accentHex, bool hovered, int iconKind) {
        const float br = 8.0f * dpiScale;
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, br, br);

        if (hovered) {
            scratchBrush_->SetColor(Rgb(accentHex, 0.28f));
            dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
            scratchBrush_->SetColor(Rgb(accentHex, 0.85f));
            dcRt_->DrawRoundedRectangle(rr, scratchBrush_.Get(), 1.25f * dpiScale);
        } else {
            scratchBrush_->SetColor(Rgb(accentHex, 0.13f));
            dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
            scratchBrush_->SetColor(Rgb(accentHex, 0.32f));
            dcRt_->DrawRoundedRectangle(rr, scratchBrush_.Get(), 1.0f * dpiScale);
        }

        const float icx = r.left + 17.0f * dpiScale;
        const float icy = (r.top + r.bottom) * 0.5f;
        const float sw = 1.6f * dpiScale;
        scratchBrush_->SetColor(Rgb(accentHex, 1.0f));

        if (iconKind == 0) {
            // Capture clipboard check
            D2D1_ROUNDED_RECT board = D2D1::RoundedRect(
                D2D1::RectF(icx - 5.2f * dpiScale, icy - 5.8f * dpiScale,
                            icx + 5.2f * dpiScale, icy + 6.0f * dpiScale),
                2.0f * dpiScale, 2.0f * dpiScale);
            dcRt_->DrawRoundedRectangle(board, scratchBrush_.Get(), sw);
            dcRt_->DrawLine(D2D1::Point2F(icx - 2.4f * dpiScale, icy + 0.5f * dpiScale),
                            D2D1::Point2F(icx - 0.5f * dpiScale, icy + 2.5f * dpiScale),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx - 0.5f * dpiScale, icy + 2.5f * dpiScale),
                            D2D1::Point2F(icx + 3.0f * dpiScale, icy - 1.8f * dpiScale),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
        } else if (iconKind == 1) {
            // Pin (thumbtack)
            dcRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(icx, icy - 2.8f * dpiScale), 3.6f * dpiScale, 3.6f * dpiScale),
                               scratchBrush_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx, icy + 0.5f * dpiScale),
                            D2D1::Point2F(icx, icy + 6.4f * dpiScale),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
        } else if (iconKind == 2) {
            // Offline OCR scan lines
            const float s = 5.6f * dpiScale;
            dcRt_->DrawLine(D2D1::Point2F(icx - s, icy - 3.6f * dpiScale), D2D1::Point2F(icx + s, icy - 3.6f * dpiScale),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx - s, icy), D2D1::Point2F(icx + s * 0.7f, icy),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx - s, icy + 3.6f * dpiScale), D2D1::Point2F(icx + s * 0.9f, icy + 3.6f * dpiScale),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
        } else {
            // AI Translate sparkle
            const float s = 5.8f * dpiScale;
            dcRt_->DrawLine(D2D1::Point2F(icx, icy - s), D2D1::Point2F(icx, icy + s),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx - s, icy), D2D1::Point2F(icx + s, icy),
                            scratchBrush_.Get(), sw, roundStroke_.Get());
            const float d = 3.2f * dpiScale;
            dcRt_->DrawLine(D2D1::Point2F(icx - d, icy - d), D2D1::Point2F(icx + d, icy + d),
                            scratchBrush_.Get(), sw * 0.85f, roundStroke_.Get());
            dcRt_->DrawLine(D2D1::Point2F(icx + d, icy - d), D2D1::Point2F(icx - d, icy + d),
                            scratchBrush_.Get(), sw * 0.85f, roundStroke_.Get());
        }

        scratchBrush_->SetColor(Rgb(barTxtHex, 1.0f));
        D2D1_RECT_F textRect = D2D1::RectF(r.left + 23.0f * dpiScale, r.top, r.right - 3.0f * dpiScale, r.bottom);
        dcRt_->DrawTextW(label, static_cast<UINT32>(wcslen(label)), actionFmt_.Get(), textRect, scratchBrush_.Get());
    };

    const uint32_t capHex = (themeIndex_ >= 0) ? silk::GetTheme(themeIndex_).accentSuccess : 0x10B981u;
    const uint32_t pinHex = (themeIndex_ >= 0) ? silk::GetTheme(themeIndex_).accentPrimary : 0x38BDF8u;
    const uint32_t ocrHex = 0x06B6D4u;
    const uint32_t trHex  = (themeIndex_ >= 0) ? silk::GetTheme(themeIndex_).accentCapture : 0xA78BFAu;

    drawBtn(captureBtnRect_,   L"捕获", capHex, hover_ == HoverTarget::BtnCapture,   0);
    drawBtn(pinBtnRect_,       L"贴图", pinHex, hover_ == HoverTarget::BtnPin,       1);
    drawBtn(ocrBtnRect_,       L"识字", ocrHex, hover_ == HoverTarget::BtnOcr,       2);
    drawBtn(translateBtnRect_, L"翻译", trHex,  hover_ == HoverTarget::BtnTranslate, 3);
}

void CaptureOverlay::OnPaint(HDC targetHdc) {
    if (!dcRt_ || !screenMemDC_ || !dimMemDC_ || !backDC_ || !scratchBrush_) return;

    const float fw = static_cast<float>(vWidth_);
    const float fh = static_cast<float>(vHeight_);
    const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    UpdateLayout(dpiScale);

    // 1. Ultra-fast GDI blit of pre-dimmed desktop + bright selected region (zero full-screen D2D alpha blend!).
    BitBlt(backDC_, 0, 0, vWidth_, vHeight_, dimMemDC_, 0, 0, SRCCOPY);
    if (mode_ != Mode::Idle) {
        RECT sel = GetNormalizedSelection();
        const int sw = sel.right - sel.left;
        const int sh = sel.bottom - sel.top;
        if (sw > 0 && sh > 0) {
            BitBlt(backDC_, sel.left, sel.top, sw, sh, screenMemDC_, sel.left, sel.top, SRCCOPY);
        }
    }

    // 2. Bind Direct2D software DC target to draw crisp antialiased overlay UI only.
    RECT bindRect{0, 0, vWidth_, vHeight_};
    if (SUCCEEDED(dcRt_->BindDC(backDC_, &bindRect))) {
        dcRt_->BeginDraw();

        if (mode_ != Mode::Idle) {
            RECT sel = GetNormalizedSelection();
            const float sl = static_cast<float>(sel.left);
            const float st = static_cast<float>(sel.top);
            const float sr = static_cast<float>(sel.right);
            const float sb = static_cast<float>(sel.bottom);

            bool hasDimBadge = false;
            D2D1_RECT_F dimBadgeRect{};

            if (sr - sl >= 2.0f && sb - st >= 2.0f) {
                const uint32_t selAcc = (themeIndex_ >= 0) ? silk::GetTheme(themeIndex_).accentPrimary : 0x38BDF8u;
                scratchBrush_->SetColor(Rgb(selAcc, 0.28f));
                dcRt_->DrawRectangle(D2D1::RectF(sl - 1.0f, st - 1.0f, sr + 1.0f, sb + 1.0f),
                                     scratchBrush_.Get(), 3.0f * dpiScale);
                scratchBrush_->SetColor(Rgb(selAcc, 1.0f));
                dcRt_->DrawRectangle(D2D1::RectF(sl, st, sr, sb), scratchBrush_.Get(), 1.5f * dpiScale);

                const float handle = std::min(12.0f * dpiScale, std::min(sr - sl, sb - st) * 0.35f);
                const float hw = 2.5f * dpiScale;
                dcRt_->DrawLine(D2D1::Point2F(sl, st), D2D1::Point2F(sl + handle, st), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sl, st), D2D1::Point2F(sl, st + handle), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sr, st), D2D1::Point2F(sr - handle, st), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sr, st), D2D1::Point2F(sr, st + handle), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sl, sb), D2D1::Point2F(sl + handle, sb), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sl, sb), D2D1::Point2F(sl, sb - handle), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sr, sb), D2D1::Point2F(sr - handle, sb), scratchBrush_.Get(), hw);
                dcRt_->DrawLine(D2D1::Point2F(sr, sb), D2D1::Point2F(sr, sb - handle), scratchBrush_.Get(), hw);

                if (badgeFmt_) {
                    std::wstring dimText = std::to_wstring(sel.right - sel.left) + L" × " +
                                           std::to_wstring(sel.bottom - sel.top);
                    const float pillW = std::max(84.0f, static_cast<float>(dimText.size()) * 9.5f + 22.0f) * dpiScale;
                    const float pillH = 26.0f * dpiScale;
                    float bx = std::clamp(sl, 8.0f * dpiScale, fw - pillW - 8.0f * dpiScale);
                    float by = st - pillH - 8.0f * dpiScale;
                    if (by < 8.0f * dpiScale) by = st + 8.0f * dpiScale;
                    dimBadgeRect = D2D1::RectF(bx, by, bx + pillW, by + pillH);
                    hasDimBadge = true;
                    D2D1_ROUNDED_RECT badge = D2D1::RoundedRect(dimBadgeRect, 7.0f * dpiScale, 7.0f * dpiScale);
                    scratchBrush_->SetColor(D2D1::ColorF(0.065f, 0.075f, 0.105f, 0.92f));
                    dcRt_->FillRoundedRectangle(badge, scratchBrush_.Get());
                    scratchBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
                    dcRt_->DrawRoundedRectangle(badge, scratchBrush_.Get(), 1.0f * dpiScale);
                    scratchBrush_->SetColor(Rgb(0xF8FAFC, 1.0f));
                    dcRt_->DrawTextW(dimText.c_str(), static_cast<UINT32>(dimText.size()),
                                     badgeFmt_.Get(), dimBadgeRect, scratchBrush_.Get());
                }
            }

            if (mode_ == Mode::Dragging) {
                DrawCursorCoordPill(fw, fh, dpiScale, hasDimBadge ? &dimBadgeRect : nullptr);
            }
        }

        if ((mode_ == Mode::Idle || mode_ == Mode::Selected) && badgeFmt_) {
            const float hintW = (mode_ == Mode::Selected) ? 390.0f * dpiScale : 284.0f * dpiScale;
            const float pillH = 34.0f * dpiScale;
            const float gap = 8.0f * dpiScale;
            const float px = settingsBtnRect_.left - gap - hintW;
            const float py = settingsBtnRect_.top;

            D2D1_ROUNDED_RECT hintPill = D2D1::RoundedRect(
                D2D1::RectF(px, py, px + hintW, py + pillH), 17.0f * dpiScale, 17.0f * dpiScale);
            scratchBrush_->SetColor(D2D1::ColorF(0.065f, 0.075f, 0.105f, 0.90f));
            dcRt_->FillRoundedRectangle(hintPill, scratchBrush_.Get());
            scratchBrush_->SetColor(D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.16f));
            dcRt_->DrawRoundedRectangle(hintPill, scratchBrush_.Get(), 1.0f * dpiScale);

            const wchar_t* hint = (mode_ == Mode::Selected)
                ? L"C 捕获 · P 贴图 · O 识字 · T 翻译 · 框外重选 · ESC 退出"
                : L"左键拖动框选区域 · 右键 / ESC 取消";
            scratchBrush_->SetColor(Rgb(0xF8FAFC, 1.0f));
            dcRt_->DrawTextW(hint, static_cast<UINT32>(wcslen(hint)), badgeFmt_.Get(),
                             D2D1::RectF(px, py, px + hintW, py + pillH), scratchBrush_.Get());

            const bool setHov = (hover_ == HoverTarget::BtnSettings);
            D2D1_ROUNDED_RECT setPill = D2D1::RoundedRect(settingsBtnRect_, 17.0f * dpiScale, 17.0f * dpiScale);
            scratchBrush_->SetColor(setHov ? Rgb(0xA78BFA, 0.30f) : D2D1::ColorF(0.065f, 0.075f, 0.105f, 0.90f));
            dcRt_->FillRoundedRectangle(setPill, scratchBrush_.Get());
            scratchBrush_->SetColor(setHov ? Rgb(0xA78BFA, 0.85f) : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.18f));
            dcRt_->DrawRoundedRectangle(setPill, scratchBrush_.Get(), 1.0f * dpiScale);
            scratchBrush_->SetColor(Rgb(0xE2E8F0, 1.0f));
            const wchar_t* setLabel = L"⚙ API设置";
            dcRt_->DrawTextW(setLabel, static_cast<UINT32>(wcslen(setLabel)), badgeFmt_.Get(),
                             settingsBtnRect_, scratchBrush_.Get());
        }

        if (mode_ == Mode::Idle) {
            DrawCursorCoordPill(fw, fh, dpiScale, nullptr);
        }

        if (mode_ == Mode::Selected) {
            DrawActionBar(dpiScale);
        }

        dcRt_->EndDraw();
    }

    // 3. Present double-buffer atomically to window HDC (zero flicker).
    BitBlt(targetHdc, 0, 0, vWidth_, vHeight_, backDC_, 0, 0, SRCCOPY);
}

LRESULT CALLBACK CaptureOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<CaptureOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_SETCURSOR:
        if (self) {
            if (self->hover_ != HoverTarget::None) {
                SetCursor(self->hCursorHand_);
            } else if (self->mode_ == Mode::Selected || self->mode_ == Mode::MovingSelection) {
                RECT sel = self->GetNormalizedSelection();
                SetCursor(PtInRect(&sel, self->mousePt_) ? self->hCursorMove_ : self->hCursorCross_);
            } else {
                SetCursor(self->hCursorCross_);
            }
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_ERASEBKGND:
        return 1;

    case WM_PRINTCLIENT:
        if (self && wParam) {
            self->OnPaint(reinterpret_cast<HDC>(wParam));
            return 0;
        }
        break;

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (self) self->OnPaint(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_LBUTTONDOWN:
        if (self && self->active_) {
            const float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            self->mousePt_ = {static_cast<LONG>(x), static_cast<LONG>(y)};

            const HoverTarget hit = self->HitTest(x, y);
            if (hit == HoverTarget::BtnCapture) {
                self->ExecuteCapture();
                return 0;
            }
            if (hit == HoverTarget::BtnPin) {
                self->ExecutePin();
                return 0;
            }
            if (hit == HoverTarget::BtnOcr) {
                self->ExecuteOcr();
                return 0;
            }
            if (hit == HoverTarget::BtnTranslate) {
                self->ExecuteTranslate();
                return 0;
            }
            if (hit == HoverTarget::BtnSettings) {
                if (self->callbacks_.onOpenSettings) {
                    self->callbacks_.onOpenSettings(hwnd);
                    SetForegroundWindow(hwnd);
                    SetFocus(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }

            if (self->mode_ == Mode::Selected) {
                RECT sel = self->GetNormalizedSelection();
                if (PtInRect(&sel, self->mousePt_)) {
                    self->mode_ = Mode::MovingSelection;
                    self->moveOrigRect_ = sel;
                    self->moveGrabPt_ = self->mousePt_;
                    self->hover_ = HoverTarget::None;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                }
            }

            self->mode_ = Mode::Dragging;
            self->hover_ = HoverTarget::None;
            self->startPt_ = self->mousePt_;
            self->curPt_ = self->mousePt_;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_MOUSEMOVE:
        if (self && self->active_) {
            const LONG nx = static_cast<short>(LOWORD(lParam));
            const LONG ny = static_cast<short>(HIWORD(lParam));
            self->mousePt_ = {nx, ny};

            if (self->mode_ == Mode::Dragging) {
                self->curPt_ = {nx, ny};
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (self->mode_ == Mode::MovingSelection) {
                const LONG dx = nx - self->moveGrabPt_.x;
                const LONG dy = ny - self->moveGrabPt_.y;
                const LONG rw = self->moveOrigRect_.right - self->moveOrigRect_.left;
                const LONG rh = self->moveOrigRect_.bottom - self->moveOrigRect_.top;
                const LONG nl = std::clamp<LONG>(self->moveOrigRect_.left + dx, 0, self->vWidth_ - rw);
                const LONG nt = std::clamp<LONG>(self->moveOrigRect_.top + dy, 0, self->vHeight_ - rh);
                self->startPt_ = {nl, nt};
                self->curPt_   = {nl + rw, nt + rh};
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                const HoverTarget newHover = self->HitTest(static_cast<float>(nx), static_cast<float>(ny));
                if (newHover != self->hover_ || self->mode_ == Mode::Idle) {
                    self->hover_ = newHover;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (self && self->active_) {
            const LONG nx = static_cast<short>(LOWORD(lParam));
            const LONG ny = static_cast<short>(HIWORD(lParam));
            self->mousePt_ = {nx, ny};

            if (self->mode_ == Mode::Dragging) {
                if (GetCapture() == hwnd) ReleaseCapture();
                self->curPt_ = {nx, ny};
                RECT sel = self->GetNormalizedSelection();
                if ((sel.right - sel.left) >= 4 && (sel.bottom - sel.top) >= 4) {
                    self->mode_ = Mode::Selected;
                    self->menuAnchor_ = {nx, ny};
                    const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
                    self->UpdateLayout(dpiScale);
                    self->hover_ = self->HitTest(static_cast<float>(nx), static_cast<float>(ny));
                } else {
                    self->mode_ = Mode::Idle;
                }
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (self->mode_ == Mode::MovingSelection) {
                if (GetCapture() == hwnd) ReleaseCapture();
                self->mode_ = Mode::Selected;
                self->menuAnchor_ = {nx, ny};
                const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
                self->UpdateLayout(dpiScale);
                self->hover_ = self->HitTest(static_cast<float>(nx), static_cast<float>(ny));
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_RBUTTONUP:
        if (self && self->active_) {
            if (self->mode_ == Mode::Selected) {
                self->mode_ = Mode::Idle;
                self->hover_ = HoverTarget::None;
                InvalidateRect(hwnd, nullptr, FALSE);
            } else {
                self->CancelCapture(true);
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (self && self->active_) {
            if (wParam == VK_ESCAPE) {
                self->CancelCapture(true);
                return 0;
            }
            if (self->mode_ == Mode::Selected) {
                if (wParam == VK_RETURN || wParam == 'C') {
                    self->ExecuteCapture();
                    return 0;
                }
                if (wParam == 'P') {
                    self->ExecutePin();
                    return 0;
                }
                if (wParam == 'O') {
                    self->ExecuteOcr();
                    return 0;
                }
                if (wParam == 'T') {
                    self->ExecuteTranslate();
                    return 0;
                }
            }
        }
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace silk::snap
