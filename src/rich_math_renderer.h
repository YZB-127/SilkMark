#pragma once

#include <windows.h>
#include <d2d1.h>
#include <dwrite.h>
#include <wrl/client.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace silk::snap {

// Color palette passed to RichMathDocument during layout & paint.
struct RichMathTheme {
    bool isLight = false;
    uint32_t textPrimary   = 0xE2E8F0u;
    uint32_t textHeading   = 0xF8FAFCu;
    uint32_t textMuted     = 0x94A3B8u;
    uint32_t accentPrimary = 0x38BDF8u;
    uint32_t accentSecond  = 0xA78BFAu;
    uint32_t accentSuccess = 0x34D399u;
    uint32_t mathColor     = 0xF8FAFCu;
    uint32_t codeColor     = 0x7DD3FCu;
    uint32_t cardBg        = 0x161F33u;
    uint32_t codeBg        = 0x0B101Du;
    uint32_t quoteBg       = 0x162238u;
    uint32_t borderRgb     = 0xFFFFFFu;
};

// Active render target state bound for the duration of RichMathDocument::Draw().
struct RichRenderEnv {
    ID2D1RenderTarget* rt = nullptr;
    ID2D1SolidColorBrush* brush = nullptr;
    RichMathTheme theme{};
    float dpiScale = 1.0f;
};

// Pure native C++20 Markdown + LaTeX 2D Math Typesetting Engine (Direct2D + DirectWrite + Cambria Math).
// - Zero WebView2 / JavaScript / third-party DLL overhead.
// - Parses Markdown headings, callout blockquotes, bullet/numbered lists, fenced code blocks, dividers,
//   inline **bold**, `code`, and true 2D LaTeX formulas ($...$, $$...$$, \(...\), \[...\]).
// - 2D Math AST lays out stacked fractions (\frac), tall integrals/summations with limits (\int_0^t, \sum),
//   real raised superscripts & lowered subscripts (e^{-t}, x_1(0)), square roots (\sqrt), stretchy brackets
//   (\left...\right), cases/matrices, Greek symbols, italic variables, and upright operators.
class RichMathDocument {
public:
    RichMathDocument();
    ~RichMathDocument();

    RichMathDocument(const RichMathDocument&) = delete;
    RichMathDocument& operator=(const RichMathDocument&) = delete;

    // Rebuilds block & math layout for the given Markdown+LaTeX text.
    // Returns total measured document height in physical pixels.
    float Layout(IDWriteFactory* dwriteFactory,
                 const std::wstring& markdownText,
                 float widthPx,
                 float baseFontPt,
                 float dpiScale,
                 const RichMathTheme& theme);

    // Draws all visible blocks intersecting [clipTop, clipBottom] at (originX, originY).
    void Draw(ID2D1RenderTarget* rt,
              ID2D1SolidColorBrush* brush,
              float originX,
              float originY,
              float clipTop,
              float clipBottom,
              const RichMathTheme& theme);

    float GetTotalHeight() const { return totalHeight_; }
    void Clear();

    // Converts Markdown + LaTeX text into clean, human-readable plain text (for "复制文本").
    static std::wstring ToReadablePlainText(const std::wstring& markdownText);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    float totalHeight_ = 0.0f;
};

} // namespace silk::snap
