// SilkMark v2.8 Precompiled HLSL Shader Suite (Shader Model 5.0)
// Compiled at build time via fxc.exe into C++ bytecode headers (zero d3dcompiler_47.dll dependency!).

struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};

// Fullscreen triangle vertex shader (no vertex buffer needed).
VSOut VSMain(uint id : SV_VertexID) {
    VSOut o;
    o.uv  = float2((id << 1) & 2, id & 2);
    o.pos = float4(o.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return o;
}

// === PASS 1 & 2: Hardware-Bilinear Optimized 5-Tap Separable Gaussian Blur ===
// Mathematically equivalent to 9-tap Gaussian using linear sampler tap-combining (-44% texture fetches).
Texture2D    gBlurSrc  : register(t0);
SamplerState gLinSamp  : register(s0);

cbuffer BlurCB : register(b0) {
    float2 texelDir; // (1/w, 0) for H-pass, (0, 1/h) for V-pass
    float  radius;
    float  _blurPad;
};

float4 BlurPSMain(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    static const float w0  = 0.227027027;
    static const float w12 = 0.316216216;
    static const float w34 = 0.070270270;
    static const float o12 = 1.384615385;
    static const float o34 = 3.230769231;

    float2 d1 = texelDir * (o12 * radius);
    float2 d2 = texelDir * (o34 * radius);

    float3 sum = gBlurSrc.SampleLevel(gLinSamp, uv, 0.0).rgb * w0;
    sum += (gBlurSrc.SampleLevel(gLinSamp, uv + d1, 0.0).rgb +
            gBlurSrc.SampleLevel(gLinSamp, uv - d1, 0.0).rgb) * w12;
    sum += (gBlurSrc.SampleLevel(gLinSamp, uv + d2, 0.0).rgb +
            gBlurSrc.SampleLevel(gLinSamp, uv - d2, 0.0).rgb) * w34;
    return float4(sum, 1.0);
}

// === PASS 3: Apple Liquid Glass Optical Refraction + RGB Dispersion Shader ===
Texture2D gRawTex  : register(t0);
Texture2D gBlurTex : register(t1);

cbuffer GlassCB : register(b0) {
    float2 winSize;        // window physical pixels
    float2 invCapSize;     // 1.0 / captured desktop physical pixels
    float2 winOffset;      // window top-left relative to captured desktop origin (px)
    float2 mousePos;       // mouse position in physical pixels (window-local)
    float  dpiScale;
    float  isLight;        // 0.0 = Deep Space Liquid Glass, 1.0 = Glacier Light Liquid Glass
    int    cardCount;
    float  winCornerRad;   // 0.0 in fullscreen, 12.0 * dpiScale when windowed
    float4 tintTop;        // rgb, alpha
    float4 tintBot;        // rgb, alpha
    float4 accent1;        // primary accent rgb
    float4 accent2;        // secondary accent rgb
    float4 cards[16];      // (left, top, right, bottom) in window physical pixels
    float4 cardRadii[4];   // up to 16 radii packed into four float4s
};

// Signed Distance Field for a continuous rounded rectangle.
float sdRoundedBox(float2 p, float2 halfSize, float r) {
    float2 q = abs(p) - halfSize + float2(r, r);
    return length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - r;
}

// Exact analytical 2D outward normal of rounded box SDF (replaces 4-tap finite differences).
float2 sdRoundedBoxNormal(float2 p, float2 halfSize, float r) {
    float2 s = float2(p.x < 0.0 ? -1.0 : 1.0, p.y < 0.0 ? -1.0 : 1.0);
    float2 q = abs(p) - halfSize + float2(r, r);
    if (q.x > 0.0 || q.y > 0.0) {
        float2 m = max(q, 0.0);
        return s * (m / max(length(m), 1e-5));
    }
    return (q.x > q.y) ? float2(s.x, 0.0) : float2(0.0, s.y);
}

// Apple-style vibrancy chroma boost so refracted background colors glow like liquid crystal.
float3 boostVibrancy(float3 col, float amount) {
    float luma = dot(col, float3(0.2126, 0.7152, 0.0722));
    return saturate(lerp(float3(luma, luma, luma), col, amount));
}

// Sample full-desktop background directly using live window offset (zero BitBlt during drag!).
float3 sampleGlassBackdrop(float2 pxPos, float sharpness) {
    float2 uv = clamp((pxPos + winOffset) * invCapSize, float2(0.001, 0.001), float2(0.999, 0.999));
    float3 bCol = gBlurTex.SampleLevel(gLinSamp, uv, 0.0).rgb;
    float3 rCol = gRawTex.SampleLevel(gLinSamp, uv, 0.0).rgb;
    return lerp(bCol, rCol, sharpness);
}

// Physically-based Snell's Law curved bevel refraction + 3-wavelength RGB chromatic dispersion.
// Fast-paths the flat interior (~85% of pixels) to 1 backdrop sample instead of 3 (bit-exact!).
float3 refractGlass(float2 pxPos, float dist, float2 pLocal, float2 halfSize, float radius,
                    float bevelPx, float strengthPx, float dispersionPx, float baseSharpness,
                    out float2 normalOut, out float fresnelOut, out float bevelMaskOut) {
    float t = saturate(-dist / max(bevelPx, 1.0));
    float3 result;
    if (t >= 0.9995) {
        normalOut    = float2(0.0, -1.0);
        fresnelOut   = 0.0;
        bevelMaskOut = 0.0;
        result       = sampleGlassBackdrop(pxPos, baseSharpness);
    } else {
        float2 normal2D = sdRoundedBoxNormal(pLocal, halfSize, radius);
        normalOut = normal2D;

        float domeSlope = pow(1.0 - t, 1.65);
        bevelMaskOut = domeSlope;

        float3 N3 = normalize(float3(normal2D * domeSlope * 1.45,
                                     max(0.18, sqrt(max(0.001, 1.0 - domeSlope * domeSlope * 0.78)))));
        float3 V = float3(0.0, 0.0, 1.0);
        fresnelOut = pow(1.0 - saturate(dot(N3, V)), 2.6);

        // Exact Snell's law displacement for R / G / B wavelengths (IOR 1.43 / 1.50 / 1.58).
        float3 refrR = refract(-V, N3, 1.0 / 1.43);
        float3 refrG = refract(-V, N3, 1.0 / 1.50);
        float3 refrB = refract(-V, N3, 1.0 / 1.58);

        float2 offR = refrR.xy * strengthPx + normal2D * (domeSlope * dispersionPx);
        float2 offG = refrG.xy * strengthPx;
        float2 offB = refrB.xy * strengthPx - normal2D * (domeSlope * dispersionPx);

        float sharp = saturate(baseSharpness + domeSlope * 0.58);

        float r = sampleGlassBackdrop(pxPos + offR, sharp).r;
        float g = sampleGlassBackdrop(pxPos + offG, sharp).g;
        float b = sampleGlassBackdrop(pxPos + offB, sharp).b;
        result = float3(r, g, b);
    }
    return result;
}

float4 GlassPSMain(float4 svPos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 px = svPos.xy;
    float2 halfWin = winSize * 0.5;
    float2 pWin = px - halfWin;
    float winR = winCornerRad;
    bool lightTheme = (isLight > 0.5);

    // === 1. OUTER WINDOW LIQUID GLASS SLAB ===
    float dWin = sdRoundedBox(pWin, halfWin, winR);
    float2 nWin = float2(0.0, -1.0);
    float winFresnel = 0.0, winBevel = 0.0;
    float3 glassCol = refractGlass(
        px, dWin, pWin, halfWin, winR,
        30.0 * dpiScale,
        26.0 * dpiScale,
        4.2 * dpiScale,
        0.08,
        nWin, winFresnel, winBevel
    );

    glassCol = boostVibrancy(glassCol, lightTheme ? 1.24 : 1.32);

    float3 bodyTint = lerp(tintTop.rgb, tintBot.rgb, uv.y);
    float bodyAlpha = lerp(tintTop.a, tintBot.a, uv.y);
    float3 col = lerp(glassCol, bodyTint, bodyAlpha);

    float dGlow1 = length((px - float2(95.0 * dpiScale, 25.0 * dpiScale)) / float2(290.0 * dpiScale, 190.0 * dpiScale));
    float dGlow2 = length((px - float2(winSize.x - 95.0 * dpiScale, 25.0 * dpiScale)) / float2(270.0 * dpiScale, 190.0 * dpiScale));
    float g1 = saturate(1.0 - dGlow1);
    float g2 = saturate(1.0 - dGlow2);
    col += accent1.rgb * (g1 * g1 * (lightTheme ? 0.12 : 0.14));
    col += accent2.rgb * (g2 * g2 * (lightTheme ? 0.09 : 0.11));

    static const float2 keyLight = float2(-0.622495, -0.782624); // normalize(-0.62, -0.78)
    static const float3 rimTint  = float3(0.9125, 0.972, 1.0);   // lerp(1, (0.75,0.92,1), 0.35)

    if (winBevel > 0.0) {
        float winSpec = pow(saturate(dot(nWin, keyLight)), 2.0) * 0.85 +
                        pow(saturate(dot(nWin, -keyLight)), 2.6) * 0.42;
        float winRimLine = smoothstep(-2.4 * dpiScale, -0.3 * dpiScale, dWin) * step(dWin, 0.5);
        float mouseProxWin = saturate(1.0 - length(px - mousePos) / (260.0 * dpiScale));
        col += rimTint * (winRimLine * (0.24 + winSpec * 0.65 + mouseProxWin * 0.35) * (lightTheme ? 0.90 : 0.62));
        col += rimTint * (winFresnel * winBevel * (lightTheme ? 0.20 : 0.15));
    }

    // === 2. PER-CARD FLOATING SECONDARY LIQUID GLASS LENSES ===
    float shPad = 22.0 * dpiScale;
    [loop]
    for (int i = 0; i < cardCount; ++i) {
        float4 cr = cards[i];
        // Fast AABB reject skips distant cards completely.
        if (px.x < cr.x - shPad || px.x > cr.z + shPad ||
            px.y < cr.y - shPad || px.y > cr.w + shPad) {
            continue;
        }

        float2 cCenter = (cr.xy + cr.zw) * 0.5;
        float2 cHalf   = (cr.zw - cr.xy) * 0.5;
        float  cRadius = cardRadii[i >> 2][i & 3];

        float2 pCard = px - cCenter;
        float  dCard = sdRoundedBox(pCard, cHalf, cRadius);

        if (dCard > 0.0 && dCard < shPad) {
            float sh = 1.0 - (dCard / shPad);
            float dyBias = saturate((pCard.y / max(cHalf.y, 1.0)) * 0.45 + 0.72);
            col *= (1.0 - sh * sh * dyBias * (lightTheme ? 0.22 : 0.48));
        } else if (dCard <= 0.0) {
            float2 nCard = float2(0.0, -1.0);
            float cFresnel = 0.0, cBevel = 0.0;

            float3 cardRefr = refractGlass(
                px, dCard, pCard, cHalf, cRadius,
                20.0 * dpiScale,
                26.0 * dpiScale,
                4.8 * dpiScale,
                0.22,
                nCard, cFresnel, cBevel
            );
            cardRefr = boostVibrancy(cardRefr, lightTheme ? 1.24 : 1.40);

            float3 cardCol;
            if (lightTheme) {
                cardCol = lerp(cardRefr, float3(1.0, 1.0, 1.0), 0.60);
            } else {
                cardCol = lerp(cardRefr, float3(0.04, 0.06, 0.11), 0.54);
                cardCol += float3(0.06, 0.08, 0.12);
            }

            float topRel = saturate((px.y - cr.y) / (44.0 * dpiScale));
            float topSheen = pow(1.0 - topRel, 2.2) * (lightTheme ? 0.42 : 0.14);
            cardCol += float3(1.0, 1.0, 1.0) * topSheen;

            if (cBevel > 0.0) {
                cardCol += rimTint * (cFresnel * cBevel * (lightTheme ? 0.36 : 0.24));

                float rimBand = smoothstep(-3.0 * dpiScale, -1.0 * dpiScale, dCard);
                if (rimBand > 0.0) {
                    float cSpec = pow(saturate(dot(nCard, keyLight)), 1.35) * 1.15 +
                                  pow(saturate(dot(nCard, -keyLight)), 1.9) * 0.72;
                    float mouseGlow = pow(saturate(1.0 - length(px - mousePos) / (220.0 * dpiScale)), 1.8);
                    float outerHair = smoothstep(-1.3 * dpiScale, -0.2 * dpiScale, dCard);

                    float3 prismRim = float3(
                        0.96 + 0.04 * (-nCard.x),
                        0.98 + 0.02 * nCard.y,
                        1.0
                    );
                    float rimAmt = rimBand * (0.36 + cSpec * 0.75 + mouseGlow * 0.55);
                    cardCol = lerp(cardCol, prismRim, saturate(rimAmt * (lightTheme ? 0.96 : 0.72)));
                    if (lightTheme) {
                        cardCol = lerp(cardCol, float3(0.35, 0.48, 0.72), outerHair * 0.24);
                    }
                }
            }

            float aa = saturate(-dCard * 1.8);
            col = lerp(col, cardCol, aa);
            if (dCard < -1.0) {
                break; // Cards are disjoint; no other card can affect this interior pixel.
            }
        }
    }

    return float4(saturate(col), 1.0);
}
