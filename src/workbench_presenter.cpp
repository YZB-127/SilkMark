#include "workbench_window.h"
#include "tts_engine.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace silk {

namespace {
constexpr float kHubGap = 18.0f;
} // namespace

// ===========================================================================
// PAGE 0 ROW 2: Spotlight & KeyCast cards unified inside「屏幕演示」department
// ===========================================================================
void WorkbenchWindow::LayoutPresenterCardsInGeneral(const CanvasFrame& f, const GeneralMetrics& m) {
    auto addHit = [&](ControlId id, D2D1_RECT_F r) {
        r.top    -= scrollY_;
        r.bottom -= scrollY_;
        if (r.bottom <= f.viewTop || r.top >= f.viewBottom) return;
        r.top    = std::max(r.top, f.viewTop);
        r.bottom = std::min(r.bottom, f.viewBottom);
        hitRects_.push_back({id, r});
    };

    // Card 3 (Left Row 2): Mouse Spotlight
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;
        addHit(ControlId::PresToggleSpotlight, D2D1::RectF(cx + cw - 46.0f, m.row2Y + 56.0f, cx + cw, m.row2Y + 80.0f));

        presSliderRadiusTrack_ = D2D1::RectF(cx, m.row2Y + 124.0f, cx + cw, m.row2Y + 131.0f);
        addHit(ControlId::PresSliderSpotRadius, D2D1::RectF(cx - 4.0f, m.row2Y + 110.0f, cx + cw + 4.0f, m.row2Y + 144.0f));

        presSliderDimTrack_ = D2D1::RectF(cx, m.row2Y + 188.0f, cx + cw, m.row2Y + 195.0f);
        addHit(ControlId::PresSliderSpotDim, D2D1::RectF(cx - 4.0f, m.row2Y + 174.0f, cx + cw + 4.0f, m.row2Y + 208.0f));
    }

    // Card 4 (Right Row 2): Live KeyCast HUD
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;
        addHit(ControlId::PresToggleKeycast,        D2D1::RectF(cx + cw - 46.0f, m.row2Y + 56.0f, cx + cw, m.row2Y + 80.0f));
        addHit(ControlId::PresToggleKeycastPrivacy, D2D1::RectF(cx + cw - 46.0f, m.row2Y + 96.0f, cx + cw, m.row2Y + 120.0f));

        const float segY = m.row2Y + 136.0f;
        const float segW = (cw - 12.0f) / 3.0f;
        addHit(ControlId::PresSegKcLeft,   D2D1::RectF(cx, segY, cx + segW, segY + 32.0f));
        addHit(ControlId::PresSegKcCenter, D2D1::RectF(cx + segW + 6.0f, segY, cx + segW * 2.0f + 6.0f, segY + 32.0f));
        addHit(ControlId::PresSegKcRight,  D2D1::RectF(cx + segW * 2.0f + 12.0f, segY, cx + cw, segY + 32.0f));

        addHit(ControlId::PresBtnKeycastDemo, D2D1::RectF(cx, m.row2Y + 182.0f, cx + cw, m.row2Y + 216.0f));
    }

    // Card 5 (Left Row 3): Real-Time Privacy Blur Patches
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;
        const float halfW = (cw - 10.0f) * 0.5f;
        addHit(ControlId::ToyBtnSpawnBlur,  D2D1::RectF(cx, m.row3Y + 132.0f, cx + halfW, m.row3Y + 170.0f));
        addHit(ControlId::ToyBtnClearBlurs, D2D1::RectF(cx + halfW + 10.0f, m.row3Y + 132.0f, cx + cw, m.row3Y + 170.0f));
    }

    // Card 6 (Right Row 3): Ghost Click-Through Windows
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;
        toySliderGhostOpacityTrack_ = D2D1::RectF(cx, m.row3Y + 114.0f, cx + cw, m.row3Y + 121.0f);
        addHit(ControlId::ToySliderGhostOpacity, D2D1::RectF(cx - 4.0f, m.row3Y + 100.0f, cx + cw + 4.0f, m.row3Y + 134.0f));

        addHit(ControlId::ToyBtnRestoreGhosts, D2D1::RectF(cx, m.row3Y + 158.0f, cx + cw, m.row3Y + 196.0f));
    }
}

void WorkbenchWindow::DrawPresenterCardsInGeneral(ID2D1RenderTarget* rt, const GeneralMetrics& m, const ThemePalette& th) {
    const D2D1_COLOR_F kPink    = ThemeRgb(0xEC4899);
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F boxBg    = ThemeRgb(th.grooveRgb, th.grooveAlpha);
    const D2D1_COLOR_F boxRim   = ThemeRgb(th.borderRgb, th.borderAlpha * 0.85f);

    const bool spotOn   = state_.spotlightEnabled.load(std::memory_order_relaxed);
    const float spotRad = state_.spotlightRadius.load(std::memory_order_relaxed);
    const float spotDim = state_.spotlightDimAlpha.load(std::memory_order_relaxed);
    const bool kcOn     = state_.keycastEnabled.load(std::memory_order_relaxed);
    const bool kcPriv   = state_.keycastCombosOnly.load(std::memory_order_relaxed);
    const int  kcPos    = state_.keycastPosition.load(std::memory_order_relaxed);

    // --- CARD 3: 鼠标聚光灯 ---
    DrawCard(rt, D2D1::RectF(m.leftX, m.row2Y, m.leftX + m.colW, m.row2Y + m.row2H),
             L"鼠标聚光灯（Spotlight）", L"Ctrl + Shift + L", kPink, th);
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;

        DrawTextStr(rt, L"开启鼠标聚光灯（柔和压暗周围，聚焦讲解区域）", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row2Y + 54.0f, cx + cw - 58.0f, m.row2Y + 82.0f), cPrimary);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, m.row2Y + 56.0f, cx + cw, m.row2Y + 80.0f),
                   spotOn, hoveredId_ == ControlId::PresToggleSpotlight, kPink, th);

        wchar_t radBuf[32]{};
        swprintf_s(radBuf, L"%.0f px", static_cast<double>(spotRad));
        DrawTextStr(rt, L"光圈半径", fmtLabel_.Get(), D2D1::RectF(cx, m.row2Y + 96.0f, cx + 140.0f, m.row2Y + 118.0f), cMuted);
        DrawTextStr(rt, radBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 72.0f, m.row2Y + 96.0f, cx + cw, m.row2Y + 118.0f), cPrimary);
        DrawSlider(rt, presSliderRadiusTrack_, std::clamp((spotRad - 80.0f) / (320.0f - 80.0f), 0.0f, 1.0f),
                   hoveredId_ == ControlId::PresSliderSpotRadius || draggingSlider_ == ControlId::PresSliderSpotRadius, kPink, th);

        wchar_t dimBuf[32]{};
        swprintf_s(dimBuf, L"%.0f%%", static_cast<double>(spotDim * 100.0f));
        DrawTextStr(rt, L"背景暗度", fmtLabel_.Get(), D2D1::RectF(cx, m.row2Y + 160.0f, cx + 140.0f, m.row2Y + 182.0f), cMuted);
        DrawTextStr(rt, dimBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 72.0f, m.row2Y + 160.0f, cx + cw, m.row2Y + 182.0f), cPrimary);
        DrawSlider(rt, presSliderDimTrack_, std::clamp((spotDim - 0.35f) / (0.85f - 0.35f), 0.0f, 1.0f),
                   hoveredId_ == ControlId::PresSliderSpotDim || draggingSlider_ == ControlId::PresSliderSpotDim, kViolet, th);
    }

    // --- CARD 4: 按键实时回显 ---
    DrawCard(rt, D2D1::RectF(m.rightX, m.row2Y, m.rightX + m.colW, m.row2Y + m.row2H),
             L"按键实时回显（KeyCast）", L"Ctrl + Shift + K", kBlue, th);
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;

        DrawTextStr(rt, L"开启按键胶囊回显（录屏与教学实时显示按键）", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row2Y + 54.0f, cx + cw - 58.0f, m.row2Y + 82.0f), cPrimary);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, m.row2Y + 56.0f, cx + cw, m.row2Y + 80.0f),
                   kcOn, hoveredId_ == ControlId::PresToggleKeycast, kBlue, th);

        DrawTextStr(rt, L"隐私保护：仅显示组合键与功能键（隐藏打字）", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row2Y + 94.0f, cx + cw - 58.0f, m.row2Y + 122.0f), cMuted);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, m.row2Y + 96.0f, cx + cw, m.row2Y + 120.0f),
                   kcPriv, hoveredId_ == ControlId::PresToggleKeycastPrivacy, kGreen, th);

        const float segY = m.row2Y + 136.0f;
        const float segW = (cw - 12.0f) / 3.0f;
        struct PosItem { ControlId id; int val; std::wstring_view lbl; };
        const PosItem posItems[3] = {
            {ControlId::PresSegKcLeft,   1, L"底部居左"},
            {ControlId::PresSegKcCenter, 0, L"底部居中"},
            {ControlId::PresSegKcRight,  2, L"底部居右"},
        };
        for (int i = 0; i < 3; ++i) {
            const float sx = cx + static_cast<float>(i) * (segW + 6.0f);
            D2D1_RECT_F sr = D2D1::RectF(sx, segY, sx + segW, segY + 32.0f);
            const bool sel = (kcPos == posItems[i].val);
            const bool hov = (hoveredId_ == posItems[i].id);
            D2D1_ROUNDED_RECT srr = D2D1::RoundedRect(sr, 7.5f, 7.5f);
            if (sel) {
                rt->FillRoundedRectangle(srr, Solid(rt, D2D1::ColorF(kBlue.r, kBlue.g, kBlue.b, th.isLight ? 0.18f : 0.24f)));
                rt->DrawRoundedRectangle(srr, Solid(rt, D2D1::ColorF(kBlue.r, kBlue.g, kBlue.b, 0.72f)), 1.1f);
            } else {
                rt->FillRoundedRectangle(srr, Solid(rt, boxBg));
                rt->DrawRoundedRectangle(srr, Solid(rt, hov ? kBlue : boxRim), 1.0f);
            }
            DrawTextStr(rt, posItems[i].lbl, fmtBtn_.Get(), sr, sel ? (th.isLight ? kBlue : ThemeRgb(0xFFFFFF)) : cMuted);
        }

        DrawPillButton(rt, D2D1::RectF(cx, m.row2Y + 182.0f, cx + cw, m.row2Y + 216.0f),
                       L"✨ 测试弹出按键回显胶囊", hoveredId_ == ControlId::PresBtnKeycastDemo, false, false, kBlue, th);
    }

    // --- CARD 5: 实时毛玻璃隐私打码块 (Row 3 Left) ---
    const D2D1_COLOR_F kCyan = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kRed  = ThemeRgb(th.accentDanger);
    const int blurCnt  = state_.activeBlurCount.load(std::memory_order_relaxed);
    const int ghostCnt = state_.activeGhostCount.load(std::memory_order_relaxed);
    const int ghostOp  = state_.ghostOpacityPct.load(std::memory_order_relaxed);

    DrawCard(rt, D2D1::RectF(m.leftX, m.row3Y, m.leftX + m.colW, m.row3Y + m.row3H),
             L"实时毛玻璃隐私打码块", L"Ctrl + Shift + B", kCyan, th);
    {
        const float cx = m.leftX + 20.0f;
        const float cw = m.colW - 40.0f;
        const float halfW = (cw - 10.0f) * 0.5f;

        DrawTextStr(rt, L"共享屏幕 / 录屏实时遮挡聊天、密码或 API Key（OBS 完整生效）", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row3Y + 54.0f, cx + cw, m.row3Y + 80.0f), cPrimary);
        DrawTextStr(rt, L"左键拖动定位 · 拖四边/四角自由缩放 · 双击切防还原马赛克 · 右键关闭", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.row3Y + 84.0f, cx + cw, m.row3Y + 116.0f), cMuted);

        DrawPillButton(rt, D2D1::RectF(cx, m.row3Y + 132.0f, cx + halfW, m.row3Y + 170.0f),
                       L"+ 新建毛玻璃打码块", hoveredId_ == ControlId::ToyBtnSpawnBlur, true, false, kCyan, th);

        wchar_t clrLbl[48]{};
        if (blurCnt > 0) swprintf_s(clrLbl, L"关闭全部打码块 (%d)", blurCnt);
        else wcscpy_s(clrLbl, L"当前无打码块");
        DrawPillButton(rt, D2D1::RectF(cx + halfW + 10.0f, m.row3Y + 132.0f, cx + cw, m.row3Y + 170.0f),
                       clrLbl, hoveredId_ == ControlId::ToyBtnClearBlurs, false, blurCnt > 0, blurCnt > 0 ? kRed : cMuted, th);

        DrawTextStr(rt, L"底层采用 Win11 原生 DWM Acrylic 实时模糊（0% CPU 零负担）", fmtSmall_.Get(),
                    D2D1::RectF(cx, m.row3Y + 186.0f, cx + cw, m.row3Y + 212.0f), cMuted);
    }

    // --- CARD 6: 任意窗口幽灵穿透 (Row 3 Right) ---
    DrawCard(rt, D2D1::RectF(m.rightX, m.row3Y, m.rightX + m.colW, m.row3Y + m.row3H),
             L"任意窗口幽灵穿透", L"Ctrl + Shift + T", kViolet, th);
    {
        const float cx = m.rightX + 20.0f;
        const float cw = m.colW - 40.0f;

        DrawTextStr(rt, L"鼠标指向任意窗口按热键置顶半透明并点击穿透，再按即还原", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row3Y + 54.0f, cx + cw, m.row3Y + 80.0f), cPrimary);

        wchar_t opBuf[32]{};
        swprintf_s(opBuf, L"%d%%", ghostOp);
        DrawTextStr(rt, L"幽灵穿透窗口不透明度", fmtLabel_.Get(),
                    D2D1::RectF(cx, m.row3Y + 86.0f, cx + cw - 66.0f, m.row3Y + 108.0f), cMuted);
        DrawTextStr(rt, opBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 62.0f, m.row3Y + 86.0f, cx + cw, m.row3Y + 108.0f), cPrimary);
        DrawSlider(rt, toySliderGhostOpacityTrack_, std::clamp(static_cast<float>(ghostOp - 25) / 60.0f, 0.0f, 1.0f),
                   hoveredId_ == ControlId::ToySliderGhostOpacity || draggingSlider_ == ControlId::ToySliderGhostOpacity, kViolet, th);

        wchar_t ghLbl[64]{};
        if (ghostCnt > 0) swprintf_s(ghLbl, L"一键还原全部幽灵窗口 (%d 个)", ghostCnt);
        else wcscpy_s(ghLbl, L"当前无幽灵穿透窗口（退出软件自动全部还原）");
        DrawPillButton(rt, D2D1::RectF(cx, m.row3Y + 158.0f, cx + cw, m.row3Y + 196.0f),
                       ghLbl, hoveredId_ == ControlId::ToyBtnRestoreGhosts, false, ghostCnt > 0, ghostCnt > 0 ? kGreen : cMuted, th);
    }
}

bool WorkbenchWindow::HandlePresenterSlider(ControlId id, float xDip) {
    if (id == ControlId::PresSliderSpotRadius) {
        const float norm = std::clamp((xDip - presSliderRadiusTrack_.left) /
                                      std::max(1.0f, presSliderRadiusTrack_.right - presSliderRadiusTrack_.left), 0.0f, 1.0f);
        const float val = std::round((80.0f + norm * (320.0f - 80.0f)) / 5.0f) * 5.0f;
        state_.spotlightRadius.store(val, std::memory_order_relaxed);
        if (cb_.onSpotlightParamsChanged) cb_.onSpotlightParamsChanged();
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (id == ControlId::PresSliderSpotDim) {
        const float norm = std::clamp((xDip - presSliderDimTrack_.left) /
                                      std::max(1.0f, presSliderDimTrack_.right - presSliderDimTrack_.left), 0.0f, 1.0f);
        const float val = std::round((0.35f + norm * (0.85f - 0.35f)) * 100.0f) * 0.01f;
        state_.spotlightDimAlpha.store(val, std::memory_order_relaxed);
        if (cb_.onSpotlightParamsChanged) cb_.onSpotlightParamsChanged();
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (id == ControlId::ToySliderGhostOpacity) {
        const float norm = std::clamp((xDip - toySliderGhostOpacityTrack_.left) /
                                      std::max(1.0f, toySliderGhostOpacityTrack_.right - toySliderGhostOpacityTrack_.left), 0.0f, 1.0f);
        const int pct = std::clamp(static_cast<int>(std::lround(25.0f + norm * 60.0f)), 25, 85);
        state_.ghostOpacityPct.store(pct, std::memory_order_relaxed);
        if (cb_.onGhostOpacityChanged) cb_.onGhostOpacityChanged(pct);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    return false;
}

bool WorkbenchWindow::HandlePresenterClick(ControlId id, float xDip) {
    switch (id) {
    case ControlId::PresToggleSpotlight: {
        const bool next = !state_.spotlightEnabled.load(std::memory_order_relaxed);
        state_.spotlightEnabled.store(next, std::memory_order_release);
        if (cb_.onSpotlightToggled) cb_.onSpotlightToggled(next);
        return true;
    }
    case ControlId::PresSliderSpotRadius:
    case ControlId::PresSliderSpotDim:
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandlePresenterSlider(id, xDip);
        return false;

    case ControlId::PresToggleKeycast: {
        const bool next = !state_.keycastEnabled.load(std::memory_order_relaxed);
        state_.keycastEnabled.store(next, std::memory_order_release);
        if (cb_.onKeycastToggled) cb_.onKeycastToggled(next);
        return true;
    }
    case ControlId::PresToggleKeycastPrivacy: {
        const bool next = !state_.keycastCombosOnly.load(std::memory_order_relaxed);
        state_.keycastCombosOnly.store(next, std::memory_order_release);
        SaveConfig(state_);
        return true;
    }
    case ControlId::PresSegKcCenter:
        state_.keycastPosition.store(0, std::memory_order_release);
        SaveConfig(state_);
        return true;
    case ControlId::PresSegKcLeft:
        state_.keycastPosition.store(1, std::memory_order_release);
        SaveConfig(state_);
        return true;
    case ControlId::PresSegKcRight:
        state_.keycastPosition.store(2, std::memory_order_release);
        SaveConfig(state_);
        return true;

    case ControlId::PresBtnKeycastDemo:
        if (cb_.onKeycastDemo) cb_.onKeycastDemo();
        return true;

    case ControlId::ToySliderGhostOpacity:
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandlePresenterSlider(id, xDip);
        return false;

    case ControlId::ToyBtnSpawnBlur:
        if (cb_.onSpawnBlurPatch) cb_.onSpawnBlurPatch();
        return true;

    case ControlId::ToyBtnClearBlurs:
        if (cb_.onCloseAllBlurs) cb_.onCloseAllBlurs();
        return true;

    case ControlId::ToyBtnRestoreGhosts:
        if (cb_.onRestoreAllGhosts) cb_.onRestoreAllGhosts();
        return true;

    default:
        return false;
    }
}

// ===========================================================================
// PAGE 1: 截屏与贴图 (Capture + Pin + Offline OCR + Translation Popup Settings)
// ===========================================================================
float WorkbenchWindow::LayoutCaptureHubPage(const CanvasFrame& f) {
    auto addHit = [&](ControlId id, D2D1_RECT_F r) {
        r.top    -= scrollY_;
        r.bottom -= scrollY_;
        if (r.bottom <= f.viewTop || r.top >= f.viewBottom) return;
        r.top    = std::max(r.top, f.viewTop);
        r.bottom = std::min(r.bottom, f.viewBottom);
        hitRects_.push_back({id, r});
    };
    auto addCard = [&](float l, float t, float r, float b, float rad) {
        t -= scrollY_;
        b -= scrollY_;
        if (b <= f.viewTop + 2.0f || t >= f.viewBottom - 2.0f) return;
        cachedGlassCards_.push_back({l, std::max(t, f.viewTop), r, std::min(b, f.viewBottom), rad});
    };

    const float headerY = f.contentTop;
    const float cardY   = headerY + 62.0f;
    const float cardH   = 388.0f;
    const float colW    = (f.contentW - kHubGap) * 0.5f;
    const float leftX   = f.contentX;
    const float rightX  = f.contentX + colW + kHubGap;

    addCard(leftX,  cardY, leftX  + colW, cardY + cardH, 14.0f);
    addCard(rightX, cardY, rightX + colW, cardY + cardH, 14.0f);

    const float ttsY = cardY + cardH + kHubGap;
    const float ttsH = 192.0f;
    addCard(f.contentX, ttsY, f.contentX + f.contentW, ttsY + ttsH, 14.0f);

    // Left card: Start Capture + Close All Pins
    {
        const float cx = leftX + 20.0f;
        const float cw = colW - 40.0f;
        const float btnY = cardY + cardH - 58.0f;
        const float halfW = (cw - 12.0f) * 0.5f;
        addHit(ControlId::CapBtnStartCapture, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f));
        addHit(ControlId::CapBtnCloseAllPins, D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f));
    }

    // Right card: Popup font slider + Jump to AI Engine + Jump to Hotkey
    {
        const float cx = rightX + 20.0f;
        const float cw = colW - 40.0f;
        capSliderPopupFontTrack_ = D2D1::RectF(cx, cardY + 100.0f, cx + cw, cardY + 107.0f);
        addHit(ControlId::CapSliderPopupFont, D2D1::RectF(cx - 4.0f, cardY + 86.0f, cx + cw + 4.0f, cardY + 120.0f));

        addHit(ControlId::CapToggleStealth, D2D1::RectF(cx + cw - 46.0f, cardY + 258.0f, cx + cw, cardY + 282.0f));

        const float btnY = cardY + cardH - 58.0f;
        const float halfW = (cw - 12.0f) * 0.5f;
        addHit(ControlId::CapBtnJumpAiEngine, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f));
        addHit(ControlId::CapBtnJumpHotkey,   D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f));
    }

    // Row 2 full-width card: Global Selection Read-Aloud (Alt + R)
    {
        const float innerX = f.contentX + 20.0f;
        const float innerW = f.contentW - 40.0f;
        const float splitGap = 28.0f;
        const float leftW = innerW * 0.56f;
        const float rightX2 = innerX + leftW + splitGap;
        const float rightW2 = innerW - leftW - splitGap;

        // 6 voice preset pills in 2 rows x 3 cols
        const float pillGapX = 8.0f;
        const float pillGapY = 8.0f;
        const float pillW = (leftW - pillGapX * 2.0f) / 3.0f;
        const float pillH = 34.0f;
        const float gridTop = ttsY + 96.0f;
        const ControlId voiceIds[6] = {
            ControlId::CapTtsVoice0, ControlId::CapTtsVoice1, ControlId::CapTtsVoice2,
            ControlId::CapTtsVoice3, ControlId::CapTtsVoice4, ControlId::CapTtsVoice5
        };
        for (int i = 0; i < 6; ++i) {
            const int r = i / 3;
            const int c = i % 3;
            const float px = innerX + static_cast<float>(c) * (pillW + pillGapX);
            const float py = gridTop + static_cast<float>(r) * (pillH + pillGapY);
            addHit(voiceIds[i], D2D1::RectF(px, py, px + pillW, py + pillH));
        }

        capSliderTtsRateTrack_ = D2D1::RectF(rightX2, ttsY + 114.0f, rightX2 + rightW2, ttsY + 121.0f);
        addHit(ControlId::CapSliderTtsRate, D2D1::RectF(rightX2 - 4.0f, ttsY + 100.0f, rightX2 + rightW2 + 4.0f, ttsY + 134.0f));

        addHit(ControlId::CapBtnTtsTest, D2D1::RectF(rightX2, ttsY + 136.0f, rightX2 + rightW2, ttsY + 172.0f));
    }

    return ttsY + ttsH + 28.0f;
}

void WorkbenchWindow::DrawCaptureHubPage(ID2D1RenderTarget* rt, const CanvasFrame& f, const ThemePalette& th) {
    const D2D1_COLOR_F kBlue    = ThemeRgb(th.accentPrimary);
    const D2D1_COLOR_F kGreen   = ThemeRgb(th.accentSuccess);
    const D2D1_COLOR_F kRed     = ThemeRgb(th.accentDanger);
    const D2D1_COLOR_F kViolet  = ThemeRgb(th.accentCapture);
    const D2D1_COLOR_F kCyan    = ThemeRgb(0x06B6D4);
    const D2D1_COLOR_F kAmber   = ThemeRgb(0xF59E0B);
    const D2D1_COLOR_F cPrimary = ThemeRgb(th.textPrimary);
    const D2D1_COLOR_F cMuted   = ThemeRgb(th.textMuted);
    const D2D1_COLOR_F cDim     = ThemeRgb(th.textDim);
    const D2D1_COLOR_F boxBg    = ThemeRgb(th.keycapRgb, th.keycapAlpha);
    const D2D1_COLOR_F boxRim   = ThemeRgb(th.borderRgb, th.borderAlpha * 0.80f);

    const float headerY = f.contentTop;
    const float cardY   = headerY + 62.0f;
    const float cardH   = 388.0f;
    const float colW    = (f.contentW - kHubGap) * 0.5f;
    const float leftX   = f.contentX;
    const float rightX  = f.contentX + colW + kHubGap;

    DrawTextStr(rt, L"截屏与桌面贴图", fmtPageTitle_.Get(),
                D2D1::RectF(f.contentX, headerY, f.contentX + 300.0f, headerY + 30.0f), cPrimary);
    DrawTextStr(rt, L"四合一极速截屏（捕获 · Snipaste 风格悬浮贴图 · WinRT 离线识字 · DeepSeek 流式翻译）",
                fmtSmall_.Get(), D2D1::RectF(f.contentX, headerY + 30.0f, f.contentX + f.contentW, headerY + 50.0f), cMuted);

    const int pinCnt = state_.activePinCount.load(std::memory_order_relaxed);
    std::wstring scBadge = FormatBindingPacked(state_.bindScreenshot.load(std::memory_order_relaxed));

    // --- LEFT CARD: 四合一截屏与桌面贴图 ---
    wchar_t pinBadge[48]{};
    swprintf_s(pinBadge, L"桌面贴图：%d 张", pinCnt);
    DrawCard(rt, D2D1::RectF(leftX, cardY, leftX + colW, cardY + cardH),
             L"四合一截屏与悬浮贴图", pinBadge, kViolet, th);
    {
        const float cx = leftX + 20.0f;
        const float cw = colW - 40.0f;

        struct ModeRow { std::wstring_view key; std::wstring_view desc; D2D1_COLOR_F col; };
        const ModeRow rows[5] = {
            {L"C / Enter",     L"捕获：仅复制 CF_DIB 位图到剪贴板，绝不落盘",             kGreen},
            {L"P · 贴图",      L"置顶悬浮图 · 滚轮缩放 · S 键防录屏隐身 · 右键 OCR",       kBlue},
            {L"O · 离线识字",  L"Windows 原生 WinRT 离线中英文 OCR，无网秒复制文字",       kCyan},
            {L"T · AI 翻译",   L"释放全屏缓存并流式输出译文与重点词汇（复用 AI 引擎）",    kViolet},
            {L"Alt+Q · 画圈问", L"用画笔圈出任意报错/公式/外文，按 Alt+Q 直接问 DeepSeek", kAmber},
        };

        const float capW = std::min(132.0f, cw * 0.34f);
        for (int i = 0; i < 5; ++i) {
            const float ry = cardY + 58.0f + static_cast<float>(i) * 48.0f;
            D2D1_RECT_F kr = D2D1::RectF(cx, ry, cx + capW, ry + 30.0f);
            rt->FillRoundedRectangle(D2D1::RoundedRect(kr, 6.5f, 6.5f), Solid(rt, boxBg));
            rt->DrawRoundedRectangle(D2D1::RoundedRect(kr, 6.5f, 6.5f), Solid(rt, boxRim), 1.0f);
            DrawTextStr(rt, rows[i].key,  fmtMono_.Get(),  kr, rows[i].col);
            DrawTextStr(rt, rows[i].desc, fmtSmall_.Get(), D2D1::RectF(cx + capW + 14.0f, ry, cx + cw, ry + 30.0f), cMuted);
        }

        const float btnY = cardY + cardH - 58.0f;
        const float halfW = (cw - 12.0f) * 0.5f;
        std::wstring capLbl = L"立即截屏 (" + scBadge + L")";
        DrawPillButton(rt, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f),
                       capLbl, hoveredId_ == ControlId::CapBtnStartCapture, true, false, kViolet, th);
        DrawPillButton(rt, D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f),
                       pinCnt > 0 ? L"关闭全部桌面贴图" : L"当前无活跃贴图",
                       hoveredId_ == ControlId::CapBtnCloseAllPins, false, pinCnt > 0, pinCnt > 0 ? kRed : cDim, th);
    }

    // --- RIGHT CARD: 翻译弹窗偏好与引擎联动 ---
    const bool hasKey = !snapCfg_.apiKey.empty();
    DrawCard(rt, D2D1::RectF(rightX, cardY, rightX + colW, cardY + cardH),
             L"翻译弹窗与识字偏好", hasKey ? L"AI 引擎已就绪" : L"未配置 API Key", hasKey ? kGreen : kAmber, th);
    {
        const float cx = rightX + 20.0f;
        const float cw = colW - 40.0f;

        // 1. Translation Popup Default Font Size Slider (12..28, synced with deepseek.ini PopupFontSize!)
        const float pt = std::clamp(snapCfg_.popupFontSize, silk::snap::kMinPopupFontSize, silk::snap::kMaxPopupFontSize);
        wchar_t ptBuf[24]{};
        swprintf_s(ptBuf, L"%.0f px", static_cast<double>(pt));
        DrawTextStr(rt, L"翻译小窗默认正文字号（小窗顶栏 A-/A+ 同步保存）", fmtLabel_.Get(),
                    D2D1::RectF(cx, cardY + 62.0f, cx + cw - 76.0f, cardY + 86.0f), cPrimary);
        DrawTextStr(rt, ptBuf, fmtMono_.Get(), D2D1::RectF(cx + cw - 72.0f, cardY + 62.0f, cx + cw, cardY + 86.0f), kViolet);
        const float ptNorm = (pt - silk::snap::kMinPopupFontSize) /
                             (silk::snap::kMaxPopupFontSize - silk::snap::kMinPopupFontSize);
        DrawSlider(rt, capSliderPopupFontTrack_, std::clamp(ptNorm, 0.0f, 1.0f),
                   hoveredId_ == ControlId::CapSliderPopupFont || draggingSlider_ == ControlId::CapSliderPopupFont, kViolet, th);

        // 2. Active AI Engine Summary Box (links cleanly to centralized Page 3 AI 引擎!)
        D2D1_RECT_F infoBox = D2D1::RectF(cx, cardY + 132.0f, cx + cw, cardY + 234.0f);
        rt->FillRoundedRectangle(D2D1::RoundedRect(infoBox, 10.0f, 10.0f), Solid(rt, boxBg));
        rt->DrawRoundedRectangle(D2D1::RoundedRect(infoBox, 10.0f, 10.0f), Solid(rt, boxRim), 1.0f);

        DrawTextStr(rt, L"共享 AI 翻译引擎状态（由左侧「AI 引擎」统一管理）", fmtSmall_.Get(),
                    D2D1::RectF(infoBox.left + 14.0f, infoBox.top + 10.0f, infoBox.right - 14.0f, infoBox.top + 30.0f), cDim);

        std::wstring modelStr = L"当前模型：" + (snapCfg_.model.empty() ? L"deepseek-flash" : snapCfg_.model) +
                                (snapCfg_.enableThinking ? L"  ·  深度思考：开" : L"  ·  极速模式（关闭思考）");
        DrawTextStr(rt, modelStr, fmtLabel_.Get(),
                    D2D1::RectF(infoBox.left + 14.0f, infoBox.top + 38.0f, infoBox.right - 14.0f, infoBox.top + 64.0f), cPrimary);

        const int popOvr = state_.popupThemeIndex.load(std::memory_order_relaxed);
        const int popEff = ResolveWidgetTheme(state_, popOvr);
        std::wstring themeNote = (popOvr < 0)
            ? (std::wstring(L"外观皮肤：跟随全局主题（") + std::wstring(GetTheme(popEff).name) + L" · 可在「外观与皮肤」独立预览调色）")
            : (std::wstring(L"外观皮肤：独立指定（") + std::wstring(GetTheme(popEff).name) + L" · 可在「外观与皮肤」实时预览切换）");
        DrawTextStr(rt, themeNote, fmtSmall_.Get(),
                    D2D1::RectF(infoBox.left + 14.0f, infoBox.top + 68.0f, infoBox.right - 14.0f, infoBox.top + 92.0f), cMuted);

        // 3. Anti-Capture Stealth Mode Switch (WDA_EXCLUDEFROMCAPTURE on Pins & AI Popups)
        const bool stealthOn = state_.stealthMode.load(std::memory_order_relaxed);
        DrawTextStr(rt, L"防共享 / 防录屏隐身（贴图与翻译窗对会议/OBS 不可见）", fmtLabel_.Get(),
                    D2D1::RectF(cx, cardY + 256.0f, cx + cw - 56.0f, cardY + 284.0f), cPrimary);
        DrawToggle(rt, D2D1::RectF(cx + cw - 46.0f, cardY + 258.0f, cx + cw, cardY + 282.0f),
                   stealthOn, hoveredId_ == ControlId::CapToggleStealth, kCyan, th);
        DrawTextStr(rt, L"翻译小窗顶栏与贴图右键亦可随时单独切换隐身状态，演讲看提词/翻译绝不穿帮。", fmtSmall_.Get(),
                    D2D1::RectF(cx, cardY + 290.0f, cx + cw, cardY + 314.0f), cDim);

        const float btnY = cardY + cardH - 58.0f;
        const float halfW = (cw - 12.0f) * 0.5f;
        DrawPillButton(rt, D2D1::RectF(cx, btnY, cx + halfW, btnY + 38.0f),
                       L"前往「AI 引擎」配置 →", hoveredId_ == ControlId::CapBtnJumpAiEngine, true, false, kAmber, th);
        DrawPillButton(rt, D2D1::RectF(cx + halfW + 12.0f, btnY, cx + cw, btnY + 38.0f),
                       L"修改截屏快捷键 →", hoveredId_ == ControlId::CapBtnJumpHotkey, false, false, kBlue, th);
    }

    // --- ROW 2 FULL-WIDTH CARD: 全局划词朗读 (Alt + R) ---
    const float ttsY = cardY + cardH + kHubGap;
    const float ttsH = 192.0f;
    const bool ttsSpeaking = state_.ttsSpeaking.load(std::memory_order_relaxed);
    const int  ttsVoice    = std::clamp(state_.ttsVoiceIndex.load(std::memory_order_relaxed), 0, silk::tts::kVoicePresetCount - 1);
    const float ttsRate    = std::clamp(state_.ttsRate.load(std::memory_order_relaxed), 0.8f, 1.8f);

    DrawCard(rt, D2D1::RectF(f.contentX, ttsY, f.contentX + f.contentW, ttsY + ttsH),
             L"全局划词朗读（Alt + R）",
             ttsSpeaking ? L"🔊 正在朗读中" : L"Win11 原生离线语音 · 0% 闲置占用",
             ttsSpeaking ? kGreen : kCyan, th);
    {
        const float innerX = f.contentX + 20.0f;
        const float innerW = f.contentW - 40.0f;
        const float splitGap = 28.0f;
        const float leftW = innerW * 0.56f;
        const float rightX2 = innerX + leftW + splitGap;
        const float rightW2 = innerW - leftW - splitGap;

        DrawTextStr(rt, L"任意软件内鼠标选中文字，按 Alt + R 立即朗读（自动保护原剪贴板），再按 Alt + R 秒停；翻译/画圈窗顶栏亦可一键朗读。",
                    fmtSmall_.Get(), D2D1::RectF(innerX, ttsY + 52.0f, innerX + innerW, ttsY + 74.0f), cMuted);

        DrawTextStr(rt, L"朗读音色（自动识别 Win11 已安装的官方自然语音包）", fmtSmall_.Get(),
                    D2D1::RectF(innerX, ttsY + 74.0f, innerX + leftW, ttsY + 92.0f), cDim);

        const float pillGapX = 8.0f;
        const float pillGapY = 8.0f;
        const float pillW = (leftW - pillGapX * 2.0f) / 3.0f;
        const float pillH = 34.0f;
        const float gridTop = ttsY + 96.0f;
        const ControlId voiceIds[6] = {
            ControlId::CapTtsVoice0, ControlId::CapTtsVoice1, ControlId::CapTtsVoice2,
            ControlId::CapTtsVoice3, ControlId::CapTtsVoice4, ControlId::CapTtsVoice5
        };
        const wchar_t* shortLabels[6] = {
            L"✦ 智能自动", L"瑶瑶 · 女声", L"康康 · 男声",
            L"慧慧 · 经典", L"Zira · 美音", L"Mark · 男声"
        };
        for (int i = 0; i < 6; ++i) {
            const int r = i / 3;
            const int c = i % 3;
            const float px = innerX + static_cast<float>(c) * (pillW + pillGapX);
            const float py = gridTop + static_cast<float>(r) * (pillH + pillGapY);
            D2D1_RECT_F pr = D2D1::RectF(px, py, px + pillW, py + pillH);
            const bool sel = (ttsVoice == i);
            const bool hov = (hoveredId_ == voiceIds[i]);
            D2D1_ROUNDED_RECT prr = D2D1::RoundedRect(pr, 8.0f, 8.0f);
            if (sel) {
                rt->FillRoundedRectangle(prr, Solid(rt, D2D1::ColorF(kCyan.r, kCyan.g, kCyan.b, th.isLight ? 0.16f : 0.22f)));
                rt->DrawRoundedRectangle(prr, Solid(rt, D2D1::ColorF(kCyan.r, kCyan.g, kCyan.b, 0.78f)), 1.2f);
            } else {
                rt->FillRoundedRectangle(prr, Solid(rt, boxBg));
                rt->DrawRoundedRectangle(prr, Solid(rt, hov ? kCyan : boxRim), 1.0f);
            }
            DrawTextStr(rt, shortLabels[i], fmtBtn_.Get(), pr,
                        sel ? (th.isLight ? kCyan : ThemeRgb(0xFFFFFF)) : cMuted);
        }

        wchar_t rBuf[24]{};
        swprintf_s(rBuf, L"%.1f×", static_cast<double>(ttsRate));
        DrawTextStr(rt, L"朗读语速", fmtLabel_.Get(), D2D1::RectF(rightX2, ttsY + 86.0f, rightX2 + 120.0f, ttsY + 108.0f), cPrimary);
        DrawTextStr(rt, rBuf, fmtMono_.Get(), D2D1::RectF(rightX2 + rightW2 - 64.0f, ttsY + 86.0f, rightX2 + rightW2, ttsY + 108.0f), kCyan);
        DrawSlider(rt, capSliderTtsRateTrack_, std::clamp((ttsRate - 0.8f) / 1.0f, 0.0f, 1.0f),
                   hoveredId_ == ControlId::CapSliderTtsRate || draggingSlider_ == ControlId::CapSliderTtsRate, kCyan, th);

        DrawPillButton(rt, D2D1::RectF(rightX2, ttsY + 136.0f, rightX2 + rightW2, ttsY + 172.0f),
                       ttsSpeaking ? L"⏹ 立即停止朗读 (Alt + R)" : L"🔊 试听当前音色与语速",
                       hoveredId_ == ControlId::CapBtnTtsTest, !ttsSpeaking, ttsSpeaking,
                       ttsSpeaking ? kRed : kCyan, th);
    }
}

bool WorkbenchWindow::HandleCaptureHubSlider(ControlId id, float xDip) {
    if (id == ControlId::CapSliderPopupFont) {
        const float norm = std::clamp((xDip - capSliderPopupFontTrack_.left) /
                                      std::max(1.0f, capSliderPopupFontTrack_.right - capSliderPopupFontTrack_.left), 0.0f, 1.0f);
        const float pt = std::round(silk::snap::kMinPopupFontSize +
                                    norm * (silk::snap::kMaxPopupFontSize - silk::snap::kMinPopupFontSize));
        snapCfg_.popupFontSize = std::clamp(pt, silk::snap::kMinPopupFontSize, silk::snap::kMaxPopupFontSize);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    if (id == ControlId::CapSliderTtsRate) {
        const float norm = std::clamp((xDip - capSliderTtsRateTrack_.left) /
                                      std::max(1.0f, capSliderTtsRateTrack_.right - capSliderTtsRateTrack_.left), 0.0f, 1.0f);
        const float val = std::round((0.8f + norm * 1.0f) * 10.0f) * 0.1f;
        state_.ttsRate.store(std::clamp(val, 0.8f, 1.8f), std::memory_order_relaxed);
        uiLayerDirty_ = true;
        InvalidateRect(hwnd_, nullptr, FALSE);
        return true;
    }
    return false;
}

bool WorkbenchWindow::HandleCaptureHubClick(ControlId id, float xDip) {
    switch (id) {
    case ControlId::CapBtnStartCapture:
        HideToTray();
        if (cb_.onStartCapture) cb_.onStartCapture();
        return false;

    case ControlId::CapBtnCloseAllPins:
        if (cb_.onCloseAllPins) cb_.onCloseAllPins();
        return true;

    case ControlId::CapSliderPopupFont:
        snapCfg_ = silk::snap::LoadSnapConfig();
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandleCaptureHubSlider(id, xDip);
        return false;

    case ControlId::CapToggleStealth: {
        const bool next = !state_.stealthMode.load(std::memory_order_relaxed);
        state_.stealthMode.store(next, std::memory_order_release);
        if (cb_.onStealthChanged) cb_.onStealthChanged(next);
        return true;
    }

    case ControlId::CapBtnJumpAiEngine:
        activePage_ = 3; // AI 引擎
        snapCfg_ = silk::snap::LoadSnapConfig();
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        return true;

    case ControlId::CapBtnJumpHotkey:
        activePage_ = 5; // 快捷键与系统
        scrollY_ = 0.0f;
        layoutDirty_ = true;
        hoveredId_ = ControlId::None;
        return true;

    case ControlId::CapTtsVoice0:
    case ControlId::CapTtsVoice1:
    case ControlId::CapTtsVoice2:
    case ControlId::CapTtsVoice3:
    case ControlId::CapTtsVoice4:
    case ControlId::CapTtsVoice5: {
        const int idx = static_cast<int>(id) - static_cast<int>(ControlId::CapTtsVoice0);
        state_.ttsVoiceIndex.store(std::clamp(idx, 0, silk::tts::kVoicePresetCount - 1), std::memory_order_release);
        SaveConfig(state_);
        return true;
    }

    case ControlId::CapSliderTtsRate:
        draggingSlider_ = id;
        SetCapture(hwnd_);
        HandleCaptureHubSlider(id, xDip);
        return false;

    case ControlId::CapBtnTtsTest:
        if (cb_.onTtsTestToggle) cb_.onTtsTestToggle();
        return true;

    default:
        return false;
    }
}

} // namespace silk
