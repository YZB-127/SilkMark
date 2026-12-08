#include "translation_popup.h"
#include "theme.h"

#include <dwmapi.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "dwmapi.lib")

namespace silk::snap {

namespace {

constexpr wchar_t kPopupClassName[] = L"SilkSnap_TranslationPopup_Class";
constexpr UINT WM_APP_STREAM_DELTA  = WM_APP + 201;
constexpr UINT WM_APP_STREAM_DONE   = WM_APP + 202;
constexpr UINT_PTR kAnimTimerId     = 7001;

inline bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

inline D2D1_COLOR_F Hex(uint32_t rgb, float a = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a
    );
}

std::wstring BuildAskSystemPrompt(bool deepMode) {
    std::wstring p =
        L"你是 SilkMark「画圈即问」金牌学科助教与桌面视觉专家。用户刚刚在屏幕上圈选了一块区域（可能是理工科习题、数学公式推导、代码报错、外文段落、图表或软件界面）。\n"
        L"请像一位思路极清、讲题到位的金牌学长一样，用自然、有条理、高信息密度的中文作答，并严格遵守以下铁律：\n\n"
        L"1. **先完整验算，再下结论**：必须先逐步演算并核对每一小题，确认无误后再在结尾汇总最终答案；严禁未算完先抢答导致前后自相矛盾或中途「修正结论」。\n"
        L"2. **分场景结构化排版（使用标准 Markdown）**：\n"
        L"   - 若为数学 / 信号与系统 / 物理 / 理工科计算或证明题：\n"
        L"     • 用 `### 核心判定依据` 简明点出本题用到的定义、定理或判别准则；\n"
        L"     • 用 `### 分步详细推导` 对每一小题（如 `(1)`、`(2)`）单独分节，完整写出设变量、代入、展开、化简、对比的每一步，明确点出关键项为何相等或为何多出交叉项/常数项导致不成立，绝不跳步；\n"
        L"     • 用 `### 最终结论与避坑点` 收尾：用 `> **最终答案**：...` 引用块高亮明确结论，并附 1 句直击要害的易错点或一句话秒杀技巧。\n"
        L"   - 若为代码 / 报错：先用 `### 根因定位` 直击本质原因，再用 `### 修复方案` 给出可直接复制的 ``` 代码块与简要原理解释。\n"
        L"   - 若为外文 / 图表 / 文档：先提炼核心要点，再给出地道中文翻译与关键术语拆解。\n"
        L"3. **数学公式格式铁律（极其重要）**：\n"
        L"   - 必须使用标准 LaTeX 语法：行内公式用 `$...$`，关键方程与多步推导用独立块级公式 `$$...$$` 单独成行；\n"
        L"   - 严禁使用 `e^(-t)`、`∫₀ᵗ`、`sinx*f(x)`、`x1(0)`、`y1(t)+y2(t)` 这类纯文本/混排机器写法！统一写标准 LaTeX，如 `$e^{-t}$`、`$\\int_0^t \\sin x \\cdot f(x)\\,\\mathrm{d}x$`、`$x_1(0)$`、`$\\frac{a}{b}$`、`$\\neq$`；\n"
        L"   - 重点词句用 `**加粗**`，分点利落，不要写无意义的客套开场白。";
    if (deepMode) {
        p += L"\n\n【当前已开启「深度详析」模式】\n"
             L"请给出教材/考研压轴级超详尽手把手推导：完整检验每一个必要条件（如分解性、零输入线性、零状态线性、齐次性、可加性或全响应叠加原理），把每一步代数展开与合并都写全，并额外补充「为什么容易看走眼」和「考场快速口算判别法」。";
    }
    return p;
}

std::wstring BuildAskUserPrompt(bool deepMode) {
    if (deepMode) {
        return L"请对用户画圈选出的这块屏幕内容进行【深度详析】：先完整逐条验证推导，把每一步公式用标准 LaTeX（行内 $...$、块级 $$...$$）展开写清楚，最后高亮给出最终结论与秒杀技巧。";
    }
    return L"请仔细分析用户画圈选出的这块屏幕内容：先按步骤把关键推导/思路写完整，公式统一使用标准 LaTeX（行内 $...$、关键方程独立 $$...$$），最后高亮总结最终结论与避坑要点。";
}

} // namespace

TranslationPopup::~TranslationPopup() {
    Shutdown();
}

bool TranslationPopup::Initialize(HINSTANCE hInstance) {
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

    hCursorArrow_ = LoadCursorW(nullptr, IDC_ARROW);
    hCursorHand_  = LoadCursorW(nullptr, IDC_HAND);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = hCursorArrow_;
    wc.lpszClassName = kPopupClassName;
    RegisterClassExW(&wc);
    return true;
}

void TranslationPopup::Shutdown() {
    Close(false);
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
}

void TranslationPopup::ReleaseRenderResources() {
    richDoc_.Clear();
    bodyLayout_.Reset();
    btnFmt_.Reset();
    bodyFmt_.Reset();
    fontCtrlFmt_.Reset();
    metaFmt_.Reset();
    titleFmt_.Reset();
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
    backW_ = 0;
    backH_ = 0;
}

void TranslationPopup::EnsureBackBuffer(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (backDC_ && backBmp_ && backW_ == w && backH_ == h) return;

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

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* backBits = nullptr;
    HDC screenDC = GetDC(nullptr);
    backDC_ = CreateCompatibleDC(screenDC);
    backBmp_ = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &backBits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (backDC_ && backBmp_ && backBits) {
        backOldBmp_ = SelectObject(backDC_, backBmp_);
        backW_ = w;
        backH_ = h;
    }
}

void TranslationPopup::Close(bool notifyCallback) {
    translator_.Cancel();
    if (hwnd_) {
        KillTimer(hwnd_, kAnimTimerId);
        if (GetCapture() == hwnd_) ReleaseCapture();
        HWND h = hwnd_;
        hwnd_ = nullptr;
        DestroyWindow(h);
    }
    ReleaseRenderResources();
    crop_.bgraPixels.clear();
    crop_.bgraPixels.shrink_to_fit();
    translatedText_.clear();
    errorText_.clear();
    dragging_ = false;
    mouseTracking_ = false;

    auto onClosed = std::move(callbacks_.onClosed);
    callbacks_ = {};
    if (notifyCallback && onClosed) {
        onClosed();
    }
}

void TranslationPopup::PositionNearRect(const RECT& targetRect, int winW, int winH) {
    POINT center{
        (targetRect.left + targetRect.right) / 2,
        (targetRect.top + targetRect.bottom) / 2
    };
    HMONITOR hMon = MonitorFromPoint(center, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{};
    if (GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }

    const int gap = static_cast<int>(12.0f * dpiScale_);
    int x = targetRect.left;
    int y = targetRect.bottom + gap;

    if (y + winH > work.bottom - gap) {
        if (targetRect.right + gap + winW <= work.right - gap) {
            x = targetRect.right + gap;
            y = targetRect.top;
        } else if (targetRect.top - gap - winH >= work.top + gap) {
            x = targetRect.left;
            y = targetRect.top - gap - winH;
        } else {
            x = work.left + (work.right - work.left - winW) / 2;
            y = work.top + (work.bottom - work.top - winH) / 2;
        }
    }

    x = std::clamp<int>(x, work.left + gap, std::max<int>(work.left + gap, work.right - winW - gap));
    y = std::clamp<int>(y, work.top + gap, std::max<int>(work.top + gap, work.bottom - winH - gap));

    SetWindowPos(hwnd_, pinned_ ? HWND_TOPMOST : HWND_NOTOPMOST, x, y, winW, winH, SWP_NOACTIVATE);
}

void TranslationPopup::SetThemeIndex(int themeIndex) {
    themeIndex_ = themeIndex;
    if (hwnd_) {
        uint32_t borderRgb = 0x4C5880u;
        if (themeIndex_ >= 0) {
            const auto& th = silk::GetTheme(themeIndex_);
            borderRgb = th.isLight ? th.borderRgb : th.accentPrimary;
        }
        const COLORREF borderColor = RGB((borderRgb >> 16) & 0xFF, (borderRgb >> 8) & 0xFF, borderRgb & 0xFF);
        DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TranslationPopup::SetStealthMode(bool stealth) {
    stealth_ = stealth;
    if (hwnd_) {
        SetWindowDisplayAffinity(hwnd_, stealth_ ? WDA_EXCLUDEFROMCAPTURE : WDA_NONE);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TranslationPopup::RefreshSpeakState() {
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TranslationPopup::ShowAndAsk(CropPayload&& payload, DeepSeekConfig cfg, Callbacks callbacks,
                                  int themeIndex, bool stealth) {
    cfg.systemPrompt = BuildAskSystemPrompt(false);
    ShowAndTranslate(std::move(payload), std::move(cfg), std::move(callbacks), themeIndex, stealth,
                     L"画圈即问", BuildAskUserPrompt(false));
}

void TranslationPopup::ShowAndTranslate(CropPayload&& payload, DeepSeekConfig cfg, Callbacks callbacks,
                                        int themeIndex, bool stealth,
                                        std::wstring customTitle, std::wstring customUserPrompt) {
    Close(false);

    themeIndex_ = themeIndex;
    stealth_ = stealth;
    isAskMode_ = (!customTitle.empty() && customTitle == L"画圈即问");
    deepExplainActive_ = false;
    wideMode_ = false;
    userSized_ = false;
    headerTitle_ = customTitle.empty() ? L"DeepSeek 翻译" : std::move(customTitle);
    userPromptOverride_ = std::move(customUserPrompt);
    crop_ = std::move(payload);
    cfg_ = std::move(cfg);
    cfg_.popupFontSize = std::clamp(cfg_.popupFontSize, kMinPopupFontSize, kMaxPopupFontSize);
    callbacks_ = std::move(callbacks);
    pinned_ = true;
    scrollY_ = 0.0f;
    animFrame_ = 0;
    copyFeedbackUntil_ = 0;
    mouseTracking_ = false;

    dpiScale_ = static_cast<float>(GetDpiForSystem()) / 96.0f;
    winW_ = ComputePreferredWidth();
    winH_ = static_cast<int>(260.0f * dpiScale_);
    maxWinH_ = ComputeMaxHeight();

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kPopupClassName,
        isAskMode_ ? L"SilkMark — 画圈即问" : L"SilkMark — DeepSeek 翻译",
        WS_POPUP,
        0, 0, winW_, winH_,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd_) return;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    dpiScale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    winW_ = ComputePreferredWidth();
    winH_ = static_cast<int>(260.0f * dpiScale_);
    maxWinH_ = ComputeMaxHeight();

    const DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    uint32_t borderRgb = 0x4C5880u;
    if (themeIndex_ >= 0) {
        const auto& th = silk::GetTheme(themeIndex_);
        borderRgb = th.isLight ? th.borderRgb : th.accentPrimary;
    }
    const COLORREF borderColor = RGB((borderRgb >> 16) & 0xFF, (borderRgb >> 8) & 0xFF, borderRgb & 0xFF);
    DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
    if (stealth_) {
        SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE);
    }

    PositionNearRect(crop_.screenRect, winW_, winH_);

    // Software Direct2D DC RenderTarget -> zero D3D11/DXGI driver overhead (~8 MB RAM total!).
    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f,
        D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE
    );
    if (FAILED(d2dFactory_->CreateDCRenderTarget(&rtProps, &dcRt_))) {
        Close(true);
        return;
    }
    dcRt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &scratchBrush_);

    auto mkFmt = [&](const wchar_t* face, DWRITE_FONT_WEIGHT w, float pt,
                     DWRITE_TEXT_ALIGNMENT ha, DWRITE_PARAGRAPH_ALIGNMENT va,
                     Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) {
        dwriteFactory_->CreateTextFormat(face, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, pt * dpiScale_, L"zh-CN", &out);
        if (out) {
            out->SetTextAlignment(ha);
            out->SetParagraphAlignment(va);
        }
    };

    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5f,
          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, titleFmt_);
    mkFmt(L"Consolas", DWRITE_FONT_WEIGHT_NORMAL, 11.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, metaFmt_);
    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, fontCtrlFmt_);
    RebuildBodyFont();
    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, btnFmt_);

    ShowWindow(hwnd_, SW_SHOW);
    SetForegroundWindow(hwnd_);
    SetFocus(hwnd_);

    StartTranslationJob();
}

void TranslationPopup::ShowPreview(DeepSeekConfig cfg, Callbacks callbacks, int themeIndex, bool stealth) {
    Close(false);

    themeIndex_ = themeIndex;
    stealth_ = stealth;
    isAskMode_ = false;
    deepExplainActive_ = false;
    wideMode_ = false;
    userSized_ = false;
    headerTitle_ = L"DeepSeek 翻译";
    userPromptOverride_.clear();
    cfg_ = std::move(cfg);
    cfg_.popupFontSize = std::clamp(cfg_.popupFontSize, kMinPopupFontSize, kMaxPopupFontSize);
    if (cfg_.model.empty()) cfg_.model = L"deepseek-flash";
    callbacks_ = std::move(callbacks);
    pinned_ = true;
    scrollY_ = 0.0f;
    animFrame_ = 0;
    copyFeedbackUntil_ = 0;
    mouseTracking_ = false;

    POINT cur{};
    GetCursorPos(&cur);
    HMONITOR hMon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(hMon, &mi)) {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &mi.rcWork, 0);
    }

    dpiScale_ = static_cast<float>(GetDpiForSystem()) / 96.0f;
    winW_ = ComputePreferredWidth();
    winH_ = static_cast<int>(290.0f * dpiScale_);
    maxWinH_ = std::min(static_cast<int>(640.0f * dpiScale_),
                        std::max(static_cast<int>(320.0f * dpiScale_),
                                 static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) * 0.76f)));

    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        kPopupClassName,
        L"SilkMark — 翻译小窗外观预览",
        WS_POPUP,
        0, 0, winW_, winH_,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd_) return;
    SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));

    dpiScale_ = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    winW_ = ComputePreferredWidth();
    maxWinH_ = std::min(static_cast<int>(640.0f * dpiScale_),
                        std::max(static_cast<int>(320.0f * dpiScale_),
                                 static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) * 0.76f)));

    const DWORD cornerPref = 2; // DWMWCP_ROUND
    DwmSetWindowAttribute(hwnd_, 33 /* DWMWA_WINDOW_CORNER_PREFERENCE */, &cornerPref, sizeof(cornerPref));
    uint32_t borderRgb = 0x4C5880u;
    if (themeIndex_ >= 0) {
        const auto& th = silk::GetTheme(themeIndex_);
        borderRgb = th.isLight ? th.borderRgb : th.accentPrimary;
    }
    const COLORREF borderColor = RGB((borderRgb >> 16) & 0xFF, (borderRgb >> 8) & 0xFF, borderRgb & 0xFF);
    DwmSetWindowAttribute(hwnd_, 34 /* DWMWA_BORDER_COLOR */, &borderColor, sizeof(borderColor));
    if (stealth_) {
        SetWindowDisplayAffinity(hwnd_, WDA_EXCLUDEFROMCAPTURE);
    }

    // Anchor cleanly near the right-center of the active work area so user can keep clicking swatches on the workbench!
    const int margin = static_cast<int>(36.0f * dpiScale_);
    crop_.screenRect = {
        mi.rcWork.right - winW_ - margin,
        mi.rcWork.top + static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) * 0.24f),
        mi.rcWork.right - margin,
        mi.rcWork.top + static_cast<int>((mi.rcWork.bottom - mi.rcWork.top) * 0.24f) + 20
    };
    PositionNearRect(crop_.screenRect, winW_, winH_);

    D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
        D2D1_RENDER_TARGET_TYPE_SOFTWARE,
        D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
        96.0f, 96.0f,
        D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE
    );
    if (FAILED(d2dFactory_->CreateDCRenderTarget(&rtProps, &dcRt_))) {
        Close(true);
        return;
    }
    dcRt_->CreateSolidColorBrush(D2D1::ColorF(1.0f, 1.0f, 1.0f, 1.0f), &scratchBrush_);

    auto mkFmt = [&](const wchar_t* face, DWRITE_FONT_WEIGHT w, float pt,
                     DWRITE_TEXT_ALIGNMENT ha, DWRITE_PARAGRAPH_ALIGNMENT va,
                     Microsoft::WRL::ComPtr<IDWriteTextFormat>& out) {
        dwriteFactory_->CreateTextFormat(face, nullptr, w, DWRITE_FONT_STYLE_NORMAL,
                                         DWRITE_FONT_STRETCH_NORMAL, pt * dpiScale_, L"zh-CN", &out);
        if (out) {
            out->SetTextAlignment(ha);
            out->SetParagraphAlignment(va);
        }
    };

    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 13.5f,
          DWRITE_TEXT_ALIGNMENT_LEADING, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, titleFmt_);
    mkFmt(L"Consolas", DWRITE_FONT_WEIGHT_NORMAL, 11.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, metaFmt_);
    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 11.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, fontCtrlFmt_);
    RebuildBodyFont();
    mkFmt(L"Microsoft YaHei UI", DWRITE_FONT_WEIGHT_SEMI_BOLD, 12.2f,
          DWRITE_TEXT_ALIGNMENT_CENTER, DWRITE_PARAGRAPH_ALIGNMENT_CENTER, btnFmt_);

    status_ = Status::Done;
    elapsedMs_ = 420;
    translatedText_ =
        L"### 实时富文本 & 数学公式预览\n"
        L"本窗口原生内置 **Markdown + LaTeX 2D 公式排版引擎**（零 WebView2 / 零外部依赖），支持拖拽四边缩放、顶栏一键 **宽屏**、**防录屏隐身** 与 `A-/A+` 调字号：\n"
        L"$$y(t) = e^{-t} x(0) + \\int_0^t \\sin x \\cdot f(x)\\,\\mathrm{d}x$$\n"
        L"- 行内公式自动对齐基线：设激励放大为 $k \\cdot f(t)$，分式 $\\frac{a+b}{2}$ 与下标 $x_1(0)$ 清晰自然。\n"
        L"> **结论**：复制按钮同时支持「复制文本」与「复制 MD（含原始 LaTeX）」。";

    UpdateLayoutAndText();
    ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    InvalidateRect(hwnd_, nullptr, FALSE);
}

int TranslationPopup::ComputePreferredWidth() const {
    const float fontDelta = (cfg_.popupFontSize - kDefaultPopupFontSize) * 18.0f;
    float baseDip = isAskMode_ ? (600.0f + fontDelta) : (528.0f + fontDelta);
    if (wideMode_) {
        baseDip = std::max(baseDip, 780.0f);
    }
    baseDip = std::clamp(baseDip, 496.0f, wideMode_ ? 920.0f : 720.0f);
    int targetW = static_cast<int>(std::round(baseDip * dpiScale_));

    RECT work{};
    HMONITOR hMon = hwnd_
        ? MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(POINT{(crop_.screenRect.left + crop_.screenRect.right) / 2,
                                 (crop_.screenRect.top + crop_.screenRect.bottom) / 2},
                           MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }
    const int maxW = std::max(static_cast<int>(480.0f * dpiScale_),
                              static_cast<int>((work.right - work.left) * (wideMode_ ? 0.90f : 0.85f)));
    return std::min(targetW, maxW);
}

int TranslationPopup::ComputeMaxHeight() const {
    RECT work{};
    HMONITOR hMon = hwnd_
        ? MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST)
        : MonitorFromPoint(POINT{(crop_.screenRect.left + crop_.screenRect.right) / 2,
                                 (crop_.screenRect.top + crop_.screenRect.bottom) / 2},
                           MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }
    const int workH = std::max(360, static_cast<int>(work.bottom - work.top));
    const float capDip = wideMode_ ? 860.0f : (isAskMode_ ? 720.0f : 640.0f);
    const float ratio  = wideMode_ ? 0.84f  : (isAskMode_ ? 0.80f  : 0.76f);
    return std::min(static_cast<int>(capDip * dpiScale_),
                    std::max(static_cast<int>(320.0f * dpiScale_),
                             static_cast<int>(workH * ratio)));
}

void TranslationPopup::ToggleWideMode() {
    wideMode_ = !wideMode_;
    userSized_ = false;
    maxWinH_ = ComputeMaxHeight();
    UpdateLayoutAndText(false);
    if (hwnd_) InvalidateRect(hwnd_, nullptr, FALSE);
}

void TranslationPopup::TriggerDeepExplain() {
    if (crop_.bgraPixels.empty()) return;
    deepExplainActive_ = true;
    cfg_.enableThinking = true;
    cfg_.systemPrompt = BuildAskSystemPrompt(true);
    userPromptOverride_ = BuildAskUserPrompt(true);
    headerTitle_ = L"画圈即问 · 详析";
    if (!wideMode_ && !userSized_) {
        wideMode_ = true;
        maxWinH_ = ComputeMaxHeight();
    }
    StartTranslationJob();
}

RichMathTheme TranslationPopup::BuildRichTheme(bool isErrorState) const {
    RichMathTheme rt{};
    if (themeIndex_ >= 0) {
        const auto& th = silk::GetTheme(themeIndex_);
        rt.isLight       = th.isLight;
        rt.textPrimary   = isErrorState ? (th.isLight ? 0xDC2626u : 0xFDA4AFu) : th.textPrimary;
        rt.textHeading   = isErrorState ? rt.textPrimary : th.textPrimary;
        rt.textMuted     = th.textMuted;
        rt.accentPrimary = th.accentPrimary;
        rt.accentSecond  = th.accentCapture;
        rt.accentSuccess = th.accentSuccess;
        rt.mathColor     = th.isLight ? 0x0F172Au : 0xF8FAFCu;
        rt.codeColor     = th.isLight ? 0x0369A1u : 0x7DD3FCu;
        rt.cardBg        = th.isLight ? 0xEEF4FCu : th.cardRgb;
        rt.codeBg        = th.isLight ? 0xE2E8F0u : 0x0A0F1Cu;
        rt.quoteBg       = th.isLight ? 0xECFDF5u : 0x10252Bu;
        rt.borderRgb     = th.sepRgb;
    } else {
        rt.isLight       = false;
        rt.textPrimary   = isErrorState ? 0xFDA4AFu : 0xE2E8F0u;
        rt.textHeading   = isErrorState ? 0xFDA4AFu : 0xF8FAFCu;
        rt.textMuted     = 0x94A3B8u;
        rt.accentPrimary = 0x38BDF8u;
        rt.accentSecond  = 0xA78BFAu;
        rt.accentSuccess = 0x34D399u;
        rt.mathColor     = 0xF8FAFCu;
        rt.codeColor     = 0x7DD3FCu;
        rt.cardBg        = 0x161F33u;
        rt.codeBg        = 0x0A0F1Cu;
        rt.quoteBg       = 0x11252Cu;
        rt.borderRgb     = 0xFFFFFFu;
    }
    return rt;
}

void TranslationPopup::RebuildBodyFont() {
    if (!dwriteFactory_) return;
    bodyFmt_.Reset();
    const float clampedPt = std::clamp(cfg_.popupFontSize, kMinPopupFontSize, kMaxPopupFontSize);
    dwriteFactory_->CreateTextFormat(
        L"Microsoft YaHei UI",
        nullptr,
        DWRITE_FONT_WEIGHT_NORMAL,
        DWRITE_FONT_STYLE_NORMAL,
        DWRITE_FONT_STRETCH_NORMAL,
        clampedPt * dpiScale_,
        L"zh-CN",
        &bodyFmt_
    );
    if (bodyFmt_) {
        bodyFmt_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
        bodyFmt_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
        bodyFmt_->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
        bodyFmt_->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, 1.42f, 1.06f);
    }
}

void TranslationPopup::AdjustFontSize(float newSize, bool saveConfig) {
    const float target = std::clamp(std::round(newSize), kMinPopupFontSize, kMaxPopupFontSize);
    if (std::abs(target - cfg_.popupFontSize) < 0.05f) return;

    const float oldViewH = std::max(1.0f, bodyBottom_ - bodyTop_);
    const float oldMaxScroll = std::max(0.0f, contentHeight_ - oldViewH);
    const float scrollRatio = (oldMaxScroll > 1.0f) ? (scrollY_ / oldMaxScroll) : 0.0f;

    cfg_.popupFontSize = target;
    RebuildBodyFont();
    UpdateLayoutAndText();

    const float newViewH = std::max(1.0f, bodyBottom_ - bodyTop_);
    const float newMaxScroll = std::max(0.0f, contentHeight_ - newViewH);
    scrollY_ = std::clamp(scrollRatio * newMaxScroll, 0.0f, newMaxScroll);

    if (saveConfig) {
        SaveSnapConfig(cfg_);
    }
    if (hwnd_) {
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TranslationPopup::StartTranslationJob() {
    translator_.Cancel();
    {
        std::lock_guard<std::mutex> lk(streamMutex_);
        pendingDelta_.clear();
        pendingFinish_ = false;
        pendingSuccess_ = false;
        pendingError_.clear();
        pendingElapsedMs_ = 0;
    }
    translatedText_.clear();
    errorText_.clear();
    scrollY_ = 0.0f;
    elapsedMs_ = 0;
    animFrame_ = 0;

    if (cfg_.apiKey.empty()) {
        status_ = Status::MissingApiKey;
        errorText_ = L"还没有配置 DeepSeek API Key。\n\n请点击下方按钮填写你的 DeepSeek Flash 1017 API Key（保存后立即自动开始翻译），或设置系统环境变量 DEEPSEEK_API_KEY。";
        KillTimer(hwnd_, kAnimTimerId);
        UpdateLayoutAndText();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    status_ = Status::Translating;
    SetTimer(hwnd_, kAnimTimerId, 90, nullptr);
    UpdateLayoutAndText();
    InvalidateRect(hwnd_, nullptr, FALSE);

    std::vector<uint8_t> encodedBytes;
    std::string mimeType;
    if (!DeepSeekTranslator::EncodeBgraToImage(
            crop_.bgraPixels.data(), crop_.width, crop_.height, crop_.width * 4,
            encodedBytes, mimeType)) {
        status_ = Status::Error;
        errorText_ = L"截屏图像内存编码失败，请重新框选。";
        KillTimer(hwnd_, kAnimTimerId);
        UpdateLayoutAndText();
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    HWND targetHwnd = hwnd_;
    DeepSeekTranslator::Callbacks cb{};
    cb.onDelta = [this, targetHwnd](const std::wstring& delta) {
        {
            std::lock_guard<std::mutex> lk(streamMutex_);
            pendingDelta_ += delta;
        }
        PostMessageW(targetHwnd, WM_APP_STREAM_DELTA, 0, 0);
    };
    cb.onFinished = [this, targetHwnd](bool ok, const std::wstring& err, uint32_t ms) {
        {
            std::lock_guard<std::mutex> lk(streamMutex_);
            pendingFinish_ = true;
            pendingSuccess_ = ok;
            pendingError_ = err;
            pendingElapsedMs_ = ms;
        }
        PostMessageW(targetHwnd, WM_APP_STREAM_DONE, 0, 0);
    };

    translator_.StartTranslateAsync(cfg_, std::move(encodedBytes), std::move(mimeType), std::move(cb), userPromptOverride_);
}

void TranslationPopup::HandleStreamDelta() {
    std::wstring delta;
    {
        std::lock_guard<std::mutex> lk(streamMutex_);
        delta.swap(pendingDelta_);
    }
    if (delta.empty()) return;
    translatedText_ += delta;
    UpdateLayoutAndText();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void TranslationPopup::HandleStreamFinished() {
    HandleStreamDelta();
    bool ok = false;
    std::wstring err;
    uint32_t ms = 0;
    {
        std::lock_guard<std::mutex> lk(streamMutex_);
        if (!pendingFinish_) return;
        pendingFinish_ = false;
        ok = pendingSuccess_;
        err = pendingError_;
        ms = pendingElapsedMs_;
    }

    elapsedMs_ = ms;
    if (ok) {
        status_ = Status::Done;
        while (!translatedText_.empty() && (translatedText_.front() == L'\n' || translatedText_.front() == L'\r')) {
            translatedText_.erase(translatedText_.begin());
        }
        while (!translatedText_.empty() && (translatedText_.back() == L'\n' || translatedText_.back() == L'\r')) {
            translatedText_.pop_back();
        }
    } else {
        status_ = Status::Error;
        errorText_ = err.empty() ? L"翻译请求失败，请检查网络或 API 配置。" : err;
    }

    if (copyFeedbackUntil_ == 0) {
        KillTimer(hwnd_, kAnimTimerId);
    }
    UpdateLayoutAndText();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void TranslationPopup::UpdateLayoutAndText(bool keepWindowSize) {
    if (!hwnd_ || !dwriteFactory_) return;

    maxWinH_ = ComputeMaxHeight();
    const int desiredW = (keepWindowSize || userSized_) ? winW_ : ComputePreferredWidth();
    const float padX = 18.0f * dpiScale_;
    const float headerH = 46.0f * dpiScale_;
    const float footerH = 48.0f * dpiScale_;
    const float bodyPadTop = 14.0f * dpiScale_;
    const float bodyPadBot = 14.0f * dpiScale_;
    const float textW = std::max(140.0f, static_cast<float>(desiredW) - padX * 2.0f - 10.0f * dpiScale_);

    std::wstring displayText;
    const bool isErr = (status_ == Status::MissingApiKey || status_ == Status::Error);
    if (isErr) {
        displayText = errorText_;
    } else if (!translatedText_.empty()) {
        displayText = translatedText_;
    } else {
        static constexpr const wchar_t* kDots[] = {L".", L"..", L"..."};
        const wchar_t* waitMsg = isAskMode_
            ? (deepExplainActive_ ? L"DeepSeek 正在深度推演并排版数学公式" : L"DeepSeek 正在分析圈选内容并排版解答")
            : L"DeepSeek 正在识别截图中的文字并翻译";
        displayText = std::wstring(waitMsg) + kDots[(animFrame_ / 3) % 3];
    }

    const RichMathTheme richTheme = BuildRichTheme(isErr);
    const float measuredH = std::max(
        48.0f * dpiScale_,
        richDoc_.Layout(dwriteFactory_.Get(), displayText, textW, cfg_.popupFontSize, dpiScale_, richTheme)
    );

    showConfigInline_ = (status_ == Status::MissingApiKey);
    showRetry_ = (status_ == Status::Error || status_ == Status::Done);
    showDeepExplain_ = (isAskMode_ && !crop_.bgraPixels.empty() && status_ != Status::MissingApiKey);
    const float inlineBtnExtra = showConfigInline_ ? 48.0f * dpiScale_ : 0.0f;
    contentHeight_ = measuredH + inlineBtnExtra;

    if (!keepWindowSize) {
        const int desiredH = userSized_
            ? winH_
            : std::clamp<int>(
                static_cast<int>(std::ceil(headerH + bodyPadTop + contentHeight_ + bodyPadBot + footerH)),
                static_cast<int>(220.0f * dpiScale_),
                maxWinH_
            );

        if (std::abs(desiredW - winW_) >= 2 || std::abs(desiredH - winH_) >= 6) {
            winW_ = desiredW;
            winH_ = desiredH;
            RECT wr{};
            GetWindowRect(hwnd_, &wr);
            HMONITOR hMon = MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST);
            MONITORINFO mi{};
            mi.cbSize = sizeof(mi);
            int nx = wr.left;
            int ny = wr.top;
            if (GetMonitorInfoW(hMon, &mi)) {
                const int margin = static_cast<int>(8.0f * dpiScale_);
                if (nx + winW_ > mi.rcWork.right - margin) {
                    nx = std::max<int>(mi.rcWork.left + margin, mi.rcWork.right - margin - winW_);
                }
                if (ny + winH_ > mi.rcWork.bottom - margin) {
                    ny = std::max<int>(mi.rcWork.top + margin, mi.rcWork.bottom - margin - winH_);
                }
            }
            SetWindowPos(hwnd_, nullptr, nx, ny, winW_, winH_, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }

    const float fw = static_cast<float>(winW_);
    const float fh = static_cast<float>(winH_);
    rcHeader_ = D2D1::RectF(0.0f, 0.0f, fw, headerH);

    const float iconSize = 26.0f * dpiScale_;
    const float iconY = (headerH - iconSize) * 0.5f;
    const float iconGap = 5.0f * dpiScale_;
    const float pillW = 36.0f * dpiScale_;
    float rx = fw - 12.0f * dpiScale_;
    rcClose_    = D2D1::RectF(rx - iconSize, iconY, rx, iconY + iconSize);
    rx -= (iconSize + iconGap);
    rcSettings_ = D2D1::RectF(rx - iconSize, iconY, rx, iconY + iconSize);
    rx -= (iconSize + iconGap);
    rcPin_      = D2D1::RectF(rx - pillW, iconY, rx, iconY + iconSize);
    rx -= (pillW + iconGap);
    rcStealth_  = D2D1::RectF(rx - pillW, iconY, rx, iconY + iconSize);
    rx -= (pillW + iconGap);
    rcWide_     = D2D1::RectF(rx - pillW, iconY, rx, iconY + iconSize);
    rx -= (pillW + iconGap);
    rcSpeak_    = D2D1::RectF(rx - pillW, iconY, rx, iconY + iconSize);
    rx -= (pillW + 7.0f * dpiScale_);

    // Segmented font size control: [ A- | 16 | A+ ]
    const float fcH = 26.0f * dpiScale_;
    const float fcY = (headerH - fcH) * 0.5f;
    const float fcBtnW = 26.0f * dpiScale_;
    const float fcValW = 28.0f * dpiScale_;
    const float fcTotalW = fcBtnW * 2.0f + fcValW;
    rcFontGroup_ = D2D1::RectF(rx - fcTotalW, fcY, rx, fcY + fcH);
    rcFontDec_   = D2D1::RectF(rcFontGroup_.left, fcY, rcFontGroup_.left + fcBtnW, fcY + fcH);
    rcFontVal_   = D2D1::RectF(rcFontDec_.right,  fcY, rcFontDec_.right + fcValW,  fcY + fcH);
    rcFontInc_   = D2D1::RectF(rcFontVal_.right,  fcY, rcFontGroup_.right,         fcY + fcH);

    bodyTop_ = headerH + bodyPadTop;
    bodyBottom_ = fh - footerH - bodyPadBot;
    rcBody_ = D2D1::RectF(padX, bodyTop_, fw - padX, bodyBottom_);

    const float viewH = std::max(1.0f, bodyBottom_ - bodyTop_);
    const float maxScroll = std::max(0.0f, contentHeight_ - viewH);
    scrollY_ = std::clamp(scrollY_, 0.0f, maxScroll);

    if (showConfigInline_) {
        const float bw = 188.0f * dpiScale_;
        const float bh = 34.0f * dpiScale_;
        const float by = bodyTop_ - scrollY_ + measuredH + 10.0f * dpiScale_;
        rcConfigInline_ = D2D1::RectF(padX, by, padX + bw, by + bh);
    }

    const float fbtnH = 30.0f * dpiScale_;
    const float fbtnY = fh - footerH + (footerH - fbtnH) * 0.5f;
    const float fgap = 6.0f * dpiScale_;
    float fx = padX;
    rcCopyText_  = D2D1::RectF(fx, fbtnY, fx + 74.0f * dpiScale_, fbtnY + fbtnH);
    fx += 74.0f * dpiScale_ + fgap;
    rcCopyMd_    = D2D1::RectF(fx, fbtnY, fx + 66.0f * dpiScale_, fbtnY + fbtnH);
    fx += 66.0f * dpiScale_ + fgap;
    rcCopyImage_ = D2D1::RectF(fx, fbtnY, fx + 64.0f * dpiScale_, fbtnY + fbtnH);
    fx += 64.0f * dpiScale_ + fgap;
    rcRecapture_ = D2D1::RectF(fx, fbtnY, fx + 52.0f * dpiScale_, fbtnY + fbtnH);

    float frx = fw - padX;
    const float retryW = 54.0f * dpiScale_;
    rcRetry_ = D2D1::RectF(frx - retryW, fbtnY, frx, fbtnY + fbtnH);
    if (showRetry_) {
        frx -= (retryW + fgap);
    }
    const float deepW = 76.0f * dpiScale_;
    rcDeepExplain_ = D2D1::RectF(frx - deepW, fbtnY, frx, fbtnY + fbtnH);
}

TranslationPopup::HitId TranslationPopup::HitTest(float x, float y) const {
    if (PtInRectF(rcClose_, x, y))     return HitId::BtnClose;
    if (PtInRectF(rcSettings_, x, y))  return HitId::BtnSettings;
    if (PtInRectF(rcPin_, x, y))       return HitId::BtnPin;
    if (PtInRectF(rcStealth_, x, y))   return HitId::BtnStealth;
    if (PtInRectF(rcWide_, x, y))      return HitId::BtnWide;
    if (PtInRectF(rcSpeak_, x, y))     return HitId::BtnSpeak;
    if (PtInRectF(rcFontDec_, x, y))   return HitId::BtnFontDec;
    if (PtInRectF(rcFontVal_, x, y))   return HitId::BtnFontReset;
    if (PtInRectF(rcFontInc_, x, y))   return HitId::BtnFontInc;
    if (PtInRectF(rcCopyText_, x, y))  return HitId::BtnCopyText;
    if (PtInRectF(rcCopyMd_, x, y))    return HitId::BtnCopyMd;
    if (PtInRectF(rcCopyImage_, x, y)) return HitId::BtnCopyImage;
    if (PtInRectF(rcRecapture_, x, y)) return HitId::BtnRecapture;
    if (showDeepExplain_ && PtInRectF(rcDeepExplain_, x, y)) return HitId::BtnDeepExplain;
    if (showRetry_ && PtInRectF(rcRetry_, x, y)) return HitId::BtnRetry;
    if (showConfigInline_ && PtInRectF(rcConfigInline_, x, y)) return HitId::BtnConfigInline;
    if (PtInRectF(rcHeader_, x, y))    return HitId::HeaderDrag;
    return HitId::None;
}

void TranslationPopup::CopyTextToClipboard(bool rawMarkdown) {
    if (translatedText_.empty()) return;
    const std::wstring textToCopy = rawMarkdown
        ? translatedText_
        : RichMathDocument::ToReadablePlainText(translatedText_);
    const size_t bytes = (textToCopy.size() + 1) * sizeof(wchar_t);
    HGLOBAL hMem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (!hMem) return;
    void* ptr = GlobalLock(hMem);
    if (ptr) {
        std::memcpy(ptr, textToCopy.c_str(), bytes);
        GlobalUnlock(hMem);
        if (OpenClipboard(hwnd_)) {
            EmptyClipboard();
            if (!SetClipboardData(CF_UNICODETEXT, hMem)) {
                GlobalFree(hMem);
            }
            CloseClipboard();
            copyFeedbackLabel_ = rawMarkdown ? L"✓ 已复制 MD" : L"✓ 已复制文本";
            copyFeedbackUntil_ = GetTickCount64() + 1400;
            SetTimer(hwnd_, kAnimTimerId, 90, nullptr);
            InvalidateRect(hwnd_, nullptr, FALSE);
            return;
        }
    }
    GlobalFree(hMem);
}

void TranslationPopup::CopyImageToClipboard() {
    if (crop_.bgraPixels.empty()) return;
    if (CaptureOverlay::CopyBgraToClipboard(hwnd_, crop_.bgraPixels.data(),
                                            crop_.width, crop_.height, crop_.width * 4)) {
        copyFeedbackLabel_ = L"✓ 已复制截图";
        copyFeedbackUntil_ = GetTickCount64() + 1400;
        SetTimer(hwnd_, kAnimTimerId, 90, nullptr);
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void TranslationPopup::OpenSettingsAndMaybeRetry() {
    const std::wstring oldKey = cfg_.apiKey;
    const std::wstring oldModel = cfg_.model;
    const std::wstring oldUrl = cfg_.baseUrl;
    if (OpenApiSettingsDialog(hwnd_, cfg_)) {
        if (status_ == Status::MissingApiKey || status_ == Status::Error ||
            oldKey != cfg_.apiKey || oldModel != cfg_.model || oldUrl != cfg_.baseUrl) {
            StartTranslationJob();
        } else {
            InvalidateRect(hwnd_, nullptr, FALSE);
        }
    }
}

void TranslationPopup::OnPaint(HDC targetHdc) {
    if (!dcRt_ || !scratchBrush_) return;

    EnsureBackBuffer(winW_, winH_);
    if (!backDC_) return;

    const float fw = static_cast<float>(winW_);
    const float fh = static_cast<float>(winH_);
    const float headerH = rcHeader_.bottom;
    const float footerTop = fh - 48.0f * dpiScale_;

    RECT bindRect{0, 0, winW_, winH_};
    if (FAILED(dcRt_->BindDC(backDC_, &bindRect))) return;

    // Resolve adaptive theme palette (-1 = classic DeepSeek dark, 0..5 = synced SilkMark ThemePalette).
    bool isLight = false;
    uint32_t bodyBgHex   = 0x0E1320u;
    uint32_t headerBgHex = 0x141B2Du;
    uint32_t footerBgHex = 0x111727u;
    uint32_t titleTxtHex = 0xF8FAFCu;
    uint32_t bodyTxtHex  = 0xE2E8F0u;
    uint32_t mutedTxtHex = 0x94A3B8u;
    uint32_t errTxtHex   = 0xFDA4AFu;
    uint32_t priAccHex   = 0x38BDF8u;
    uint32_t capAccHex   = 0xA78BFAu;
    uint32_t okAccHex    = 0x34D399u;
    uint32_t badAccHex   = 0xFB7185u;
    uint32_t sepHex      = 0xFFFFFFu;
    float    sepAlpha    = 0.08f;

    if (themeIndex_ >= 0) {
        const auto& th = silk::GetTheme(themeIndex_);
        isLight     = th.isLight;
        bodyBgHex   = isLight ? 0xF8FAFCu : th.bgTopRgb;
        headerBgHex = isLight ? 0xEEF3F9u : th.cardRgb;
        footerBgHex = isLight ? 0xF1F5F9u : th.bgBotRgb;
        titleTxtHex = th.textPrimary;
        bodyTxtHex  = th.textPrimary;
        mutedTxtHex = th.textMuted;
        errTxtHex   = isLight ? 0xDC2626u : 0xFDA4AFu;
        priAccHex   = th.accentPrimary;
        capAccHex   = th.accentCapture;
        okAccHex    = th.accentSuccess;
        badAccHex   = th.accentDanger;
        sepHex      = th.sepRgb;
        sepAlpha    = isLight ? 0.14f : 0.10f;
    }

    dcRt_->BeginDraw();
    dcRt_->Clear(Hex(bodyBgHex, 1.0f));

    scratchBrush_->SetColor(Hex(headerBgHex, 1.0f));
    dcRt_->FillRectangle(rcHeader_, scratchBrush_.Get());
    scratchBrush_->SetColor(Hex(footerBgHex, 1.0f));
    dcRt_->FillRectangle(D2D1::RectF(0.0f, footerTop, fw, fh), scratchBrush_.Get());

    scratchBrush_->SetColor(Hex(sepHex, sepAlpha));
    dcRt_->DrawLine(D2D1::Point2F(0.0f, headerH), D2D1::Point2F(fw, headerH), scratchBrush_.Get(), 1.0f);
    dcRt_->DrawLine(D2D1::Point2F(0.0f, footerTop), D2D1::Point2F(fw, footerTop), scratchBrush_.Get(), 1.0f);

    uint32_t dotColor = capAccHex;
    float dotAlpha = 1.0f;
    if (status_ == Status::Translating) {
        dotColor = capAccHex;
        dotAlpha = 0.55f + 0.45f * std::sin(static_cast<float>(animFrame_) * 0.45f);
    } else if (status_ == Status::Done) {
        dotColor = okAccHex;
    } else {
        dotColor = badAccHex;
    }

    const float dotX = 20.0f * dpiScale_;
    const float dotY = headerH * 0.5f;
    scratchBrush_->SetColor(Hex(dotColor, dotAlpha * 0.30f));
    dcRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), 7.0f * dpiScale_, 7.0f * dpiScale_), scratchBrush_.Get());
    scratchBrush_->SetColor(Hex(dotColor, dotAlpha));
    dcRt_->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), 3.8f * dpiScale_, 3.8f * dpiScale_), scratchBrush_.Get());

    if (titleFmt_) {
        const std::wstring& title = headerTitle_.empty() ? std::wstring(L"DeepSeek 翻译") : headerTitle_;
        scratchBrush_->SetColor(Hex(titleTxtHex, 1.0f));
        dcRt_->DrawTextW(title.c_str(), static_cast<UINT32>(title.size()), titleFmt_.Get(),
                         D2D1::RectF(34.0f * dpiScale_, 0.0f, 152.0f * dpiScale_, headerH), scratchBrush_.Get());
    }

    if (metaFmt_) {
        std::wstring meta = cfg_.model.empty() ? L"deepseek-flash" : cfg_.model;
        if (status_ == Status::Done && elapsedMs_ > 0) {
            wchar_t tbuf[32]{};
            swprintf_s(tbuf, L" · %.1fs", static_cast<double>(elapsedMs_) / 1000.0);
            meta += tbuf;
        }
        const float bx = 144.0f * dpiScale_;
        const float maxAvailW = std::max(0.0f, rcFontGroup_.left - 10.0f * dpiScale_ - bx);
        const float badgeW = std::min(maxAvailW, static_cast<float>(meta.size()) * 7.0f * dpiScale_ + 16.0f * dpiScale_);
        if (badgeW > 36.0f * dpiScale_) {
            const float badgeH = 22.0f * dpiScale_;
            const float by = (headerH - badgeH) * 0.5f;
            D2D1_ROUNDED_RECT pill = D2D1::RoundedRect(D2D1::RectF(bx, by, bx + badgeW, by + badgeH), 6.0f * dpiScale_, 6.0f * dpiScale_);
            scratchBrush_->SetColor(Hex(capAccHex, isLight ? 0.14f : 0.16f));
            dcRt_->FillRoundedRectangle(pill, scratchBrush_.Get());
            scratchBrush_->SetColor(Hex(isLight ? capAccHex : 0xC4B5FDu, 0.95f));
            dcRt_->PushAxisAlignedClip(D2D1::RectF(bx + 2.0f * dpiScale_, by, bx + badgeW - 2.0f * dpiScale_, by + badgeH),
                                       D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
            dcRt_->DrawTextW(meta.c_str(), static_cast<UINT32>(meta.size()), metaFmt_.Get(),
                             D2D1::RectF(bx, by, bx + badgeW, by + badgeH), scratchBrush_.Get());
            dcRt_->PopAxisAlignedClip();
        }
    }

    // Segmented Font Size Control: [ A- | 16 | A+ ]
    {
        const float r = 6.5f * dpiScale_;
        D2D1_ROUNDED_RECT grpRr = D2D1::RoundedRect(rcFontGroup_, r, r);
        scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.05f)
                                        : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.06f));
        dcRt_->FillRoundedRectangle(grpRr, scratchBrush_.Get());

        const bool canDec = (cfg_.popupFontSize > kMinPopupFontSize + 0.1f);
        const bool canInc = (cfg_.popupFontSize < kMaxPopupFontSize - 0.1f);
        const bool isDefaultSize = (std::abs(cfg_.popupFontSize - kDefaultPopupFontSize) < 0.1f);

        if (hover_ == HitId::BtnFontDec && canDec) {
            scratchBrush_->SetColor(Hex(capAccHex, 0.25f));
            dcRt_->FillRoundedRectangle(D2D1::RoundedRect(rcFontDec_, r, r), scratchBrush_.Get());
        } else if (hover_ == HitId::BtnFontInc && canInc) {
            scratchBrush_->SetColor(Hex(capAccHex, 0.25f));
            dcRt_->FillRoundedRectangle(D2D1::RoundedRect(rcFontInc_, r, r), scratchBrush_.Get());
        } else if (hover_ == HitId::BtnFontReset && !isDefaultSize) {
            scratchBrush_->SetColor(Hex(priAccHex, 0.22f));
            dcRt_->FillRectangle(rcFontVal_, scratchBrush_.Get());
        }

        scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.14f)
                                        : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
        dcRt_->DrawRoundedRectangle(grpRr, scratchBrush_.Get(), 1.0f);
        dcRt_->DrawLine(D2D1::Point2F(rcFontDec_.right, rcFontGroup_.top + 4.0f * dpiScale_),
                        D2D1::Point2F(rcFontDec_.right, rcFontGroup_.bottom - 4.0f * dpiScale_),
                        scratchBrush_.Get(), 1.0f);
        dcRt_->DrawLine(D2D1::Point2F(rcFontVal_.right, rcFontGroup_.top + 4.0f * dpiScale_),
                        D2D1::Point2F(rcFontVal_.right, rcFontGroup_.bottom - 4.0f * dpiScale_),
                        scratchBrush_.Get(), 1.0f);

        const uint32_t dimGlyph = isLight ? 0x94A3B8u : 0x475569u;
        const uint32_t stdGlyph = isLight ? 0x334155u : 0xCBD5E1u;
        if (fontCtrlFmt_) {
            scratchBrush_->SetColor(!canDec ? Hex(dimGlyph, 0.65f)
                                            : (hover_ == HitId::BtnFontDec ? Hex(titleTxtHex, 1.0f) : Hex(stdGlyph, 1.0f)));
            dcRt_->DrawTextW(L"A-", 2, fontCtrlFmt_.Get(), rcFontDec_, scratchBrush_.Get());

            scratchBrush_->SetColor(!canInc ? Hex(dimGlyph, 0.65f)
                                            : (hover_ == HitId::BtnFontInc ? Hex(titleTxtHex, 1.0f) : Hex(stdGlyph, 1.0f)));
            dcRt_->DrawTextW(L"A+", 2, fontCtrlFmt_.Get(), rcFontInc_, scratchBrush_.Get());
        }
        if (metaFmt_) {
            wchar_t szBuf[16]{};
            swprintf_s(szBuf, L"%d", static_cast<int>(std::round(cfg_.popupFontSize)));
            scratchBrush_->SetColor((hover_ == HitId::BtnFontReset && !isDefaultSize)
                                        ? Hex(priAccHex, 1.0f)
                                        : (isDefaultSize ? Hex(mutedTxtHex, 1.0f) : Hex(titleTxtHex, 1.0f)));
            dcRt_->DrawTextW(szBuf, static_cast<UINT32>(wcslen(szBuf)), metaFmt_.Get(), rcFontVal_, scratchBrush_.Get());
        }
    }

    auto drawHeaderBtn = [&](const D2D1_RECT_F& r, const wchar_t* sym, bool active, bool hov, uint32_t hovHex) {
        if (hov || active) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 6.0f * dpiScale_, 6.0f * dpiScale_);
            scratchBrush_->SetColor(Hex(hovHex, hov ? 0.26f : 0.16f));
            dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
        }
        scratchBrush_->SetColor(active ? Hex(priAccHex, 1.0f) : (hov ? Hex(titleTxtHex, 1.0f) : Hex(mutedTxtHex, 1.0f)));
        if (btnFmt_) {
            dcRt_->DrawTextW(sym, static_cast<UINT32>(wcslen(sym)), btnFmt_.Get(), r, scratchBrush_.Get());
        }
    };

    const bool speakingNow = (callbacks_.isSpeaking && callbacks_.isSpeaking());
    drawHeaderBtn(rcSpeak_,    speakingNow ? L"停止" : L"朗读", speakingNow, hover_ == HitId::BtnSpeak, okAccHex);
    drawHeaderBtn(rcWide_,     L"宽屏", wideMode_, hover_ == HitId::BtnWide,    capAccHex);
    drawHeaderBtn(rcStealth_,  L"隐身", stealth_,  hover_ == HitId::BtnStealth, 0x06B6D4u);
    drawHeaderBtn(rcPin_,      L"置顶", pinned_,   hover_ == HitId::BtnPin,     priAccHex);
    drawHeaderBtn(rcSettings_, L"⚙",    false,     hover_ == HitId::BtnSettings, capAccHex);
    drawHeaderBtn(rcClose_,    L"×",    false,     hover_ == HitId::BtnClose,   badAccHex);

    dcRt_->PushAxisAlignedClip(D2D1::RectF(0.0f, bodyTop_ - 2.0f * dpiScale_, fw, bodyBottom_ + 2.0f * dpiScale_),
                               D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
    {
        const bool isErr = (status_ == Status::Error || status_ == Status::MissingApiKey);
        RichMathTheme rt = BuildRichTheme(isErr);
        if (status_ == Status::Translating && translatedText_.empty()) {
            rt.textPrimary = mutedTxtHex;
            rt.textHeading = mutedTxtHex;
        }
        richDoc_.Draw(dcRt_.Get(), scratchBrush_.Get(),
                      rcBody_.left, bodyTop_ - scrollY_,
                      bodyTop_ - 4.0f * dpiScale_, bodyBottom_ + 4.0f * dpiScale_, rt);
    }

    if (showConfigInline_ && btnFmt_) {
        const bool hov = (hover_ == HitId::BtnConfigInline);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(rcConfigInline_, 8.0f * dpiScale_, 8.0f * dpiScale_);
        scratchBrush_->SetColor(Hex(capAccHex, hov ? 0.30f : 0.18f));
        dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
        scratchBrush_->SetColor(Hex(capAccHex, hov ? 0.95f : 0.65f));
        dcRt_->DrawRoundedRectangle(rr, scratchBrush_.Get(), 1.2f * dpiScale_);
        scratchBrush_->SetColor(Hex(titleTxtHex, 1.0f));
        const wchar_t* lbl = L"⚙ 配置 DeepSeek API Key";
        dcRt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), btnFmt_.Get(), rcConfigInline_, scratchBrush_.Get());
    }
    dcRt_->PopAxisAlignedClip();

    const float viewH = std::max(1.0f, bodyBottom_ - bodyTop_);
    if (contentHeight_ > viewH + 2.0f) {
        const float maxScroll = contentHeight_ - viewH;
        const float ratio = viewH / contentHeight_;
        const float thumbH = std::max(28.0f * dpiScale_, viewH * ratio);
        const float thumbY = bodyTop_ + (scrollY_ / maxScroll) * (viewH - thumbH);
        const float sbW = 4.0f * dpiScale_;
        D2D1_ROUNDED_RECT thumb = D2D1::RoundedRect(
            D2D1::RectF(fw - 8.0f * dpiScale_, thumbY, fw - 8.0f * dpiScale_ + sbW, thumbY + thumbH),
            sbW * 0.5f, sbW * 0.5f);
        scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.22f)
                                        : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.24f));
        dcRt_->FillRoundedRectangle(thumb, scratchBrush_.Get());
    }

    auto drawFooterBtn = [&](const D2D1_RECT_F& r, const wchar_t* lbl, uint32_t accent, bool hov, bool enabled) {
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 7.0f * dpiScale_, 7.0f * dpiScale_);
        if (!enabled) {
            scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.04f)
                                            : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.04f));
            dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
            scratchBrush_->SetColor(Hex(mutedTxtHex, 0.65f));
        } else {
            scratchBrush_->SetColor(Hex(accent, hov ? 0.24f : 0.13f));
            dcRt_->FillRoundedRectangle(rr, scratchBrush_.Get());
            scratchBrush_->SetColor(Hex(accent, hov ? 0.85f : 0.42f));
            dcRt_->DrawRoundedRectangle(rr, scratchBrush_.Get(), 1.0f * dpiScale_);
            scratchBrush_->SetColor(Hex(isLight ? accent : 0xF8FAFCu, 1.0f));
        }
        if (btnFmt_) {
            dcRt_->DrawTextW(lbl, static_cast<UINT32>(wcslen(lbl)), btnFmt_.Get(), r, scratchBrush_.Get());
        }
    };

    const bool hasText = !translatedText_.empty();
    const bool feedbackActive = (copyFeedbackUntil_ > GetTickCount64());
    const wchar_t* copyTxtLbl = (feedbackActive && copyFeedbackLabel_ == L"✓ 已复制文本")
        ? L"✓ 已复制" : L"复制文本";
    const wchar_t* copyMdLbl = (feedbackActive && copyFeedbackLabel_ == L"✓ 已复制 MD")
        ? L"✓ 已复制" : L"复制 MD";
    const wchar_t* copyImgLbl = (feedbackActive && copyFeedbackLabel_ == L"✓ 已复制截图")
        ? L"✓ 已复制" : L"复制图";

    drawFooterBtn(rcCopyText_,  copyTxtLbl, okAccHex,  hover_ == HitId::BtnCopyText,  hasText);
    drawFooterBtn(rcCopyMd_,    copyMdLbl,  priAccHex, hover_ == HitId::BtnCopyMd,    hasText);
    drawFooterBtn(rcCopyImage_, copyImgLbl, priAccHex, hover_ == HitId::BtnCopyImage, !crop_.bgraPixels.empty());
    drawFooterBtn(rcRecapture_, L"重截",    capAccHex, hover_ == HitId::BtnRecapture, true);
    if (showDeepExplain_) {
        const wchar_t* deepLbl = deepExplainActive_ ? L"✦ 已详析" : L"深度详析";
        drawFooterBtn(rcDeepExplain_, deepLbl, capAccHex, hover_ == HitId::BtnDeepExplain, true);
    }
    if (showRetry_) {
        drawFooterBtn(rcRetry_, L"重试", 0xF59E0Bu, hover_ == HitId::BtnRetry, true);
    }

    // Subtle bottom-right diagonal resize grip cue
    scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.24f)
                                    : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.24f));
    for (int g = 0; g < 3; ++g) {
        const float off = (4.0f + g * 3.5f) * dpiScale_;
        dcRt_->DrawLine(D2D1::Point2F(fw - off, fh - 2.0f * dpiScale_),
                        D2D1::Point2F(fw - 2.0f * dpiScale_, fh - off),
                        scratchBrush_.Get(), 1.1f * dpiScale_);
    }

    scratchBrush_->SetColor(isLight ? D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.12f)
                                    : D2D1::ColorF(1.0f, 1.0f, 1.0f, 0.14f));
    dcRt_->DrawRectangle(D2D1::RectF(0.5f, 0.5f, fw - 0.5f, fh - 0.5f), scratchBrush_.Get(), 1.0f);

    dcRt_->EndDraw();

    BitBlt(targetHdc, 0, 0, winW_, winH_, backDC_, 0, 0, SRCCOPY);
}

LRESULT CALLBACK TranslationPopup::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<TranslationPopup*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;

    case WM_PRINTCLIENT:
        if (self && wParam) {
            self->OnPaint(reinterpret_cast<HDC>(wParam));
            return 0;
        }
        break;

    case WM_GETMINMAXINFO:
        if (self) {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lParam);
            mmi->ptMinTrackSize.x = static_cast<LONG>(480.0f * self->dpiScale_);
            mmi->ptMinTrackSize.y = static_cast<LONG>(240.0f * self->dpiScale_);
            return 0;
        }
        break;

    case WM_NCHITTEST:
        if (self) {
            POINT pt{static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam))};
            RECT wr{};
            GetWindowRect(hwnd, &wr);
            const int b = static_cast<int>(6.0f * self->dpiScale_);
            const int c = static_cast<int>(14.0f * self->dpiScale_);
            const bool L = (pt.x < wr.left + b);
            const bool R = (pt.x >= wr.right - b);
            const bool T = (pt.y < wr.top + b);
            const bool B = (pt.y >= wr.bottom - b);
            const bool cL = (pt.x < wr.left + c);
            const bool cR = (pt.x >= wr.right - c);
            const bool cT = (pt.y < wr.top + c);
            const bool cB = (pt.y >= wr.bottom - c);
            if ((T && cL) || (L && cT)) return HTTOPLEFT;
            if ((T && cR) || (R && cT)) return HTTOPRIGHT;
            if ((B && cL) || (L && cB)) return HTBOTTOMLEFT;
            if ((B && cR) || (R && cB)) return HTBOTTOMRIGHT;
            if (L) return HTLEFT;
            if (R) return HTRIGHT;
            if (T) return HTTOP;
            if (B) return HTBOTTOM;
            return HTCLIENT;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_SIZE:
        if (self && wParam != SIZE_MINIMIZED) {
            const int nw = LOWORD(lParam);
            const int nh = HIWORD(lParam);
            if (nw > 0 && nh > 0 && (nw != self->winW_ || nh != self->winH_)) {
                self->winW_ = nw;
                self->winH_ = nh;
                self->userSized_ = true;
                self->UpdateLayoutAndText(true);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;

    case WM_SETCURSOR:
        if (self && LOWORD(lParam) == HTCLIENT) {
            const bool isBtn = (self->hover_ != HitId::None && self->hover_ != HitId::HeaderDrag);
            SetCursor(isBtn ? self->hCursorHand_ : self->hCursorArrow_);
            return TRUE;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_PAINT: {
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (self) self->OnPaint(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_TIMER:
        if (self && wParam == kAnimTimerId) {
            ++self->animFrame_;
            if (self->status_ == Status::Translating && self->translatedText_.empty()) {
                self->UpdateLayoutAndText();
            }
            if (self->copyFeedbackUntil_ != 0 && GetTickCount64() >= self->copyFeedbackUntil_) {
                self->copyFeedbackUntil_ = 0;
                if (self->status_ != Status::Translating) {
                    KillTimer(hwnd, kAnimTimerId);
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_APP_STREAM_DELTA:
        if (self) self->HandleStreamDelta();
        return 0;

    case WM_APP_STREAM_DONE:
        if (self) self->HandleStreamFinished();
        return 0;

    case WM_MOUSEWHEEL:
        if (self) {
            const int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            if ((GET_KEYSTATE_WPARAM(wParam) & MK_CONTROL) != 0) {
                self->AdjustFontSize(self->cfg_.popupFontSize + (delta > 0 ? 1.0f : -1.0f));
                return 0;
            }
            const float viewH = std::max(1.0f, self->bodyBottom_ - self->bodyTop_);
            const float maxScroll = std::max(0.0f, self->contentHeight_ - viewH);
            if (maxScroll > 0.0f) {
                self->scrollY_ = std::clamp(
                    self->scrollY_ - (static_cast<float>(delta) / 120.0f) * 44.0f * self->dpiScale_,
                    0.0f, maxScroll);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (self) {
            self->mouseTracking_ = false;
            if (self->hover_ != HitId::None) {
                self->hover_ = HitId::None;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSEMOVE:
        if (self) {
            if (!self->mouseTracking_) {
                TRACKMOUSEEVENT tme{};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                if (TrackMouseEvent(&tme)) {
                    self->mouseTracking_ = true;
                }
            }
            if (self->dragging_) {
                POINT pt{};
                GetCursorPos(&pt);
                const int nx = self->dragStartWin_.x + (pt.x - self->dragStartCursor_.x);
                const int ny = self->dragStartWin_.y + (pt.y - self->dragStartCursor_.y);
                SetWindowPos(hwnd, nullptr, nx, ny, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
                return 0;
            }
            const float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            const HitId nh = self->HitTest(x, y);
            if (nh != self->hover_) {
                self->hover_ = nh;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (self) {
            const float x = static_cast<float>(static_cast<short>(LOWORD(lParam)));
            const float y = static_cast<float>(static_cast<short>(HIWORD(lParam)));
            const HitId hit = self->HitTest(x, y);
            switch (hit) {
            case HitId::BtnClose:
                self->Close(true);
                return 0;
            case HitId::BtnFontDec:
                self->AdjustFontSize(self->cfg_.popupFontSize - 1.0f);
                return 0;
            case HitId::BtnFontReset:
                self->AdjustFontSize(kDefaultPopupFontSize);
                return 0;
            case HitId::BtnFontInc:
                self->AdjustFontSize(self->cfg_.popupFontSize + 1.0f);
                return 0;
            case HitId::BtnSpeak:
                if (self->callbacks_.onSpeakToggle && !self->translatedText_.empty()) {
                    self->callbacks_.onSpeakToggle(self->translatedText_);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            case HitId::BtnWide:
                self->ToggleWideMode();
                return 0;
            case HitId::BtnStealth:
                self->SetStealthMode(!self->stealth_);
                if (self->callbacks_.onStealthToggled) {
                    self->callbacks_.onStealthToggled(self->stealth_);
                }
                return 0;
            case HitId::BtnPin:
                self->pinned_ = !self->pinned_;
                SetWindowPos(hwnd, self->pinned_ ? HWND_TOPMOST : HWND_NOTOPMOST,
                             0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            case HitId::BtnSettings:
            case HitId::BtnConfigInline:
                self->OpenSettingsAndMaybeRetry();
                return 0;
            case HitId::BtnCopyText:
                self->CopyTextToClipboard(false);
                return 0;
            case HitId::BtnCopyMd:
                self->CopyTextToClipboard(true);
                return 0;
            case HitId::BtnCopyImage:
                self->CopyImageToClipboard();
                return 0;
            case HitId::BtnDeepExplain:
                self->TriggerDeepExplain();
                return 0;
            case HitId::BtnRetry:
                self->StartTranslationJob();
                return 0;
            case HitId::BtnRecapture: {
                auto onRecap = std::move(self->callbacks_.onRecapture);
                self->Close(false);
                if (onRecap) onRecap();
                return 0;
            }
            case HitId::HeaderDrag: {
                RECT wr{};
                GetWindowRect(hwnd, &wr);
                GetCursorPos(&self->dragStartCursor_);
                self->dragStartWin_ = {wr.left, wr.top};
                self->dragging_ = true;
                SetCapture(hwnd);
                return 0;
            }
            default:
                break;
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (self && self->dragging_) {
            self->dragging_ = false;
            if (GetCapture() == hwnd) ReleaseCapture();
        }
        return 0;

    case WM_KEYDOWN:
        if (self) {
            if (wParam == VK_ESCAPE) {
                self->Close(true);
                return 0;
            }
            const bool ctrl = (GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool shift = (GetKeyState(VK_SHIFT) & 0x8000) != 0;
            if (ctrl && wParam == 'C') {
                self->CopyTextToClipboard(shift);
                return 0;
            }
            if (ctrl && (wParam == VK_OEM_PLUS || wParam == VK_ADD)) {
                self->AdjustFontSize(self->cfg_.popupFontSize + 1.0f);
                return 0;
            }
            if (ctrl && (wParam == VK_OEM_MINUS || wParam == VK_SUBTRACT)) {
                self->AdjustFontSize(self->cfg_.popupFontSize - 1.0f);
                return 0;
            }
            if (ctrl && (wParam == '0' || wParam == VK_NUMPAD0)) {
                self->AdjustFontSize(kDefaultPopupFontSize);
                return 0;
            }
            const float viewH = std::max(1.0f, self->bodyBottom_ - self->bodyTop_);
            const float maxScroll = std::max(0.0f, self->contentHeight_ - viewH);
            if (maxScroll > 0.0f) {
                float nextScroll = self->scrollY_;
                if (wParam == VK_DOWN)       nextScroll += 44.0f * self->dpiScale_;
                else if (wParam == VK_UP)    nextScroll -= 44.0f * self->dpiScale_;
                else if (wParam == VK_NEXT)  nextScroll += viewH * 0.85f;
                else if (wParam == VK_PRIOR) nextScroll -= viewH * 0.85f;
                else if (wParam == VK_HOME)  nextScroll = 0.0f;
                else if (wParam == VK_END)   nextScroll = maxScroll;
                nextScroll = std::clamp(nextScroll, 0.0f, maxScroll);
                if (std::abs(nextScroll - self->scrollY_) > 0.5f) {
                    self->scrollY_ = nextScroll;
                    InvalidateRect(hwnd, nullptr, FALSE);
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
