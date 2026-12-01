#pragma once

#include <d2d1.h>
#include <cstdint>

namespace silk {

struct ThemePalette {
    const wchar_t* name;
    const wchar_t* tag;       // Short style subtitle
    bool isLight;             // Light text-on-dark vs dark text-on-light
    bool isLiquidGlass;       // Enables real-time D3D11 HLSL optical refraction + RGB chromatic dispersion

    // Canvas background gradient (translucent alpha when isLiquidGlass == true)
    uint32_t bgTopRgb;
    float    bgTopAlpha;
    uint32_t bgBotRgb;
    float    bgBotAlpha;

    // Ambient corner glows
    uint32_t glow1Rgb;
    float    glow1Alpha;
    uint32_t glow2Rgb;
    float    glow2Alpha;

    // Card surface & inner groove
    uint32_t cardRgb;
    float    cardAlpha;
    uint32_t grooveRgb;
    float    grooveAlpha;
    uint32_t keycapRgb;
    float    keycapAlpha;

    // Borders & dividers
    uint32_t borderRgb;
    float    borderAlpha;
    uint32_t sepRgb;
    float    sepAlpha;

    // Typography
    uint32_t textPrimary;
    uint32_t textMuted;
    uint32_t textDim;

    // Buttons & controls
    uint32_t btnRgb;
    float    btnAlpha;
    uint32_t btnHoverRgb;
    float    btnHoverAlpha;
    uint32_t trackRgb;
    float    trackAlpha;

    // Semantic accents (Zoom / Follow / Draw / Capture)
    uint32_t accentPrimary;   // Blue / Cyan
    uint32_t accentSuccess;   // Green / Mint
    uint32_t accentDanger;    // Red / Rose
    uint32_t accentCapture;   // Violet / Magenta
};

inline constexpr ThemePalette kThemes[] = {
    // 0: 液态玻璃 · 深空 (Apple Liquid Glass Dark — Real-Time HLSL Refraction + Chromatic Dispersion)
    {
        L"液态玻璃 · 深空", L"真折射色散 · 暗夜晶玻",
        false, true,
        0x0C1322, 0.36f, 0x070B16, 0.46f,
        0x38BDF8, 0.16f, 0x818CF8, 0.12f,
        0xFFFFFF, 0.085f, 0x060A14, 0.36f, 0x080D18, 0.46f,
        0xFFFFFF, 0.24f,  0xFFFFFF, 0.10f,
        0xF8FAFC, 0xD2DCEB, 0x9BB0C9,
        0xFFFFFF, 0.12f,  0xFFFFFF, 0.22f, 0xFFFFFF, 0.18f,
        0x38BDF8, 0x34D399, 0xFB7185, 0xA78BFA
    },
    // 1: 液态玻璃 · 冰川 (Apple Liquid Glass Light — Real-Time HLSL Refraction + Chromatic Dispersion)
    {
        L"液态玻璃 · 冰川", L"真折射色散 · 冰晶透亮",
        true, true,
        0xF2F7FF, 0.44f, 0xE6EFFC, 0.52f,
        0x38BDF8, 0.16f, 0xA78BFA, 0.12f,
        0xFFFFFF, 0.54f, 0xD8E3F2, 0.52f, 0xFFFFFF, 0.72f,
        0xFFFFFF, 0.85f, 0x0F172A, 0.09f,
        0x0F172A, 0x283548, 0x52637A,
        0xFFFFFF, 0.62f, 0xFFFFFF, 0.86f, 0x64748B, 0.32f,
        0x0284C7, 0x059669, 0xE11D48, 0x7C3AED
    },
    // 2: 暗夜黑曜 (Classic Obsidian Dark)
    {
        L"暗夜黑曜", L"经典深邃 · 高对比极简",
        false, false,
        0x0F1219, 1.0f, 0x0B0D13, 1.0f,
        0x38BDF8, 0.09f, 0xFF2424, 0.07f,
        0x161922, 0.96f, 0x0E1118, 1.0f, 0x0E121B, 1.0f,
        0xFFFFFF, 0.09f, 0xFFFFFF, 0.06f,
        0xF8FAFC, 0x94A3B8, 0x64748B,
        0x1D2230, 1.0f, 0x252C3D, 1.0f, 0x252B3B, 1.0f,
        0x38BDF8, 0x22C55E, 0xFF3B3B, 0xA78BFA
    },
    // 3: 星云霓虹 (Cyber Nebula)
    {
        L"星云霓虹", L"赛博紫青 · 炫彩微光",
        false, false,
        0x110C22, 1.0f, 0x0A0716, 1.0f,
        0x22D3EE, 0.14f, 0xE879F9, 0.14f,
        0x1B1433, 0.94f, 0x100B22, 1.0f, 0x130D28, 1.0f,
        0xC084FC, 0.22f, 0xC084FC, 0.10f,
        0xFAF5FF, 0xC4B5FD, 0x8B7BB8,
        0x241B42, 1.0f, 0x31255A, 1.0f, 0x2D2250, 1.0f,
        0x22D3EE, 0x34D399, 0xFB7185, 0xE879F9
    },
    // 4: 翠影森岚 (Emerald Forest)
    {
        L"翠影森岚", L"护眼墨绿 · 静谧森系",
        false, false,
        0x0A1513, 1.0f, 0x07100E, 1.0f,
        0x34D399, 0.12f, 0x2DD4BF, 0.10f,
        0x11221E, 0.95f, 0x0A1614, 1.0f, 0x0B1815, 1.0f,
        0x5EEAD4, 0.16f, 0x5EEAD4, 0.08f,
        0xECFDF5, 0x99CFC1, 0x5F9689,
        0x162C27, 1.0f, 0x1E3A33, 1.0f, 0x1C352E, 1.0f,
        0x2DD4BF, 0x34D399, 0xF87171, 0x60A5FA
    },
    // 5: 晨雾极简 (Paper Minimal Light)
    {
        L"晨雾极简", L"纯净纸感 · 日间护眼",
        true, false,
        0xF4F6FA, 1.0f, 0xEAEEF6, 1.0f,
        0x3B82F6, 0.08f, 0x8B5CF6, 0.06f,
        0xFFFFFF, 0.98f, 0xE8EDF5, 1.0f, 0xF1F5F9, 1.0f,
        0x0F172A, 0.10f, 0x0F172A, 0.07f,
        0x0F172A, 0x475569, 0x64748B,
        0xF1F5F9, 1.0f, 0xE2E8F0, 1.0f, 0xCBD5E1, 1.0f,
        0x2563EB, 0x16A34A, 0xDC2626, 0x7C3AED
    }
};

inline constexpr int kThemeCount = static_cast<int>(sizeof(kThemes) / sizeof(kThemes[0]));

inline const ThemePalette& GetTheme(int idx) {
    if (idx < 0 || idx >= kThemeCount) return kThemes[0];
    return kThemes[idx];
}

inline D2D1_COLOR_F ThemeRgb(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8)  & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        alpha
    );
}

} // namespace silk
