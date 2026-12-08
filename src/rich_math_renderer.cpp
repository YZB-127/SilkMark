#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "rich_math_renderer.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <cwctype>
#include <memory>
#include <unordered_map>
#include <utility>

namespace silk::snap {

using Microsoft::WRL::ComPtr;

namespace {

inline D2D1_COLOR_F HexColor(uint32_t rgb, float alpha = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8)  & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        alpha
    );
}

// ============================================================================
// 1. LaTeX Symbol & Font Tables
// ============================================================================

enum class MathFontKind : uint8_t {
    MathUpright = 0, // Cambria Math regular
    MathItalic  = 1, // Cambria Math italic (variables x, y, t, f)
    MathBold    = 2, // Cambria Math bold
    TextUpright = 3, // Microsoft YaHei UI regular (for \text{中文})
    CodeMono    = 4  // Consolas
};

struct FormatCache {
    IDWriteFactory* factory = nullptr;
    std::unordered_map<uint64_t, ComPtr<IDWriteTextFormat>> cache;

    IDWriteTextFormat* Get(MathFontKind kind, float sizePx) {
        if (!factory) return nullptr;
        const int szKey = std::clamp(static_cast<int>(std::lround(sizePx * 2.0f)), 12, 240);
        const uint64_t key = (static_cast<uint64_t>(kind) << 32) | static_cast<uint64_t>(szKey);
        auto it = cache.find(key);
        if (it != cache.end()) return it->second.Get();

        const float exactSz = static_cast<float>(szKey) * 0.5f;
        const wchar_t* face = L"Cambria Math";
        DWRITE_FONT_WEIGHT weight = DWRITE_FONT_WEIGHT_NORMAL;
        DWRITE_FONT_STYLE style = DWRITE_FONT_STYLE_NORMAL;
        switch (kind) {
        case MathFontKind::MathUpright:
            face = L"Cambria Math";
            break;
        case MathFontKind::MathItalic:
            face = L"Cambria Math";
            style = DWRITE_FONT_STYLE_ITALIC;
            break;
        case MathFontKind::MathBold:
            face = L"Cambria Math";
            weight = DWRITE_FONT_WEIGHT_BOLD;
            break;
        case MathFontKind::TextUpright:
            face = L"Microsoft YaHei UI";
            break;
        case MathFontKind::CodeMono:
            face = L"Consolas";
            break;
        }

        ComPtr<IDWriteTextFormat> fmt;
        if (SUCCEEDED(factory->CreateTextFormat(
                face, nullptr, weight, style, DWRITE_FONT_STRETCH_NORMAL, exactSz, L"zh-CN", &fmt))) {
            fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
            IDWriteTextFormat* raw = fmt.Get();
            cache.emplace(key, std::move(fmt));
            return raw;
        }
        return nullptr;
    }
};

const std::unordered_map<std::wstring, std::wstring>& GetLatexSymbols() {
    static const std::unordered_map<std::wstring, std::wstring> kMap = {
        // Greek lowercase
        {L"alpha", L"\u03B1"}, {L"beta", L"\u03B2"}, {L"gamma", L"\u03B3"}, {L"delta", L"\u03B4"},
        {L"epsilon", L"\u03F5"}, {L"varepsilon", L"\u03B5"}, {L"zeta", L"\u03B6"}, {L"eta", L"\u03B7"},
        {L"theta", L"\u03B8"}, {L"vartheta", L"\u03D1"}, {L"iota", L"\u03B9"}, {L"kappa", L"\u03BA"},
        {L"lambda", L"\u03BB"}, {L"mu", L"\u03BC"}, {L"nu", L"\u03BD"}, {L"xi", L"\u03BE"},
        {L"pi", L"\u03C0"}, {L"varpi", L"\u03D6"}, {L"rho", L"\u03C1"}, {L"varrho", L"\u03F1"},
        {L"sigma", L"\u03C3"}, {L"varsigma", L"\u03C2"}, {L"tau", L"\u03C4"}, {L"upsilon", L"\u03C5"},
        {L"phi", L"\u03D5"}, {L"varphi", L"\u03C6"}, {L"chi", L"\u03C7"}, {L"psi", L"\u03C8"},
        {L"omega", L"\u03C9"},
        // Greek uppercase
        {L"Gamma", L"\u0393"}, {L"Delta", L"\u0394"}, {L"Theta", L"\u0398"}, {L"Lambda", L"\u039B"},
        {L"Xi", L"\u039E"}, {L"Pi", L"\u03A0"}, {L"Sigma", L"\u03A3"}, {L"Upsilon", L"\u03A5"},
        {L"Phi", L"\u03A6"}, {L"Psi", L"\u03A8"}, {L"Omega", L"\u03A9"},
        // Relations
        {L"neq", L"\u2260"}, {L"ne", L"\u2260"}, {L"le", L"\u2264"}, {L"leq", L"\u2264"},
        {L"leqslant", L"\u2264"}, {L"ge", L"\u2265"}, {L"geq", L"\u2265"}, {L"geqslant", L"\u2265"},
        {L"approx", L"\u2248"}, {L"equiv", L"\u2261"}, {L"sim", L"\u223C"}, {L"simeq", L"\u2243"},
        {L"cong", L"\u2245"}, {L"propto", L"\u221D"}, {L"ll", L"\u226A"}, {L"gg", L"\u226B"},
        {L"perp", L"\u22A5"}, {L"parallel", L"\u2225"}, {L"subset", L"\u2282"}, {L"subseteq", L"\u2286"},
        {L"supset", L"\u2283"}, {L"supseteq", L"\u2287"}, {L"in", L"\u2208"}, {L"notin", L"\u2209"},
        {L"ni", L"\u220B"}, {L"mid", L"\u2223"},
        // Binary operators
        {L"cdot", L"\u00B7"}, {L"times", L"\u00D7"}, {L"div", L"\u00F7"}, {L"pm", L"\u00B1"},
        {L"mp", L"\u2213"}, {L"ast", L"\u2217"}, {L"star", L"\u22C6"}, {L"circ", L"\u2218"},
        {L"bullet", L"\u2022"}, {L"oplus", L"\u2295"}, {L"otimes", L"\u2297"}, {L"cup", L"\u222A"},
        {L"cap", L"\u2229"}, {L"setminus", L"\u2216"}, {L"wedge", L"\u2227"}, {L"vee", L"\u2228"},
        // Misc symbols
        {L"neg", L"\u00AC"}, {L"lnot", L"\u00AC"}, {L"partial", L"\u2202"}, {L"nabla", L"\u2207"},
        {L"infty", L"\u221E"}, {L"forall", L"\u2200"}, {L"exists", L"\u2203"}, {L"nexists", L"\u2204"},
        {L"emptyset", L"\u2205"}, {L"varnothing", L"\u2205"}, {L"therefore", L"\u2234"}, {L"because", L"\u2235"},
        {L"angle", L"\u2220"}, {L"triangle", L"\u25B3"}, {L"degree", L"\u00B0"}, {L"prime", L"\u2032"},
        {L"dots", L"\u2026"}, {L"ldots", L"\u2026"}, {L"cdots", L"\u22EF"}, {L"vdots", L"\u22EE"},
        {L"ddots", L"\u22F1"}, {L"hbar", L"\u210F"}, {L"ell", L"\u2113"}, {L"Re", L"\u211C"},
        {L"Im", L"\u2111"}, {L"aleph", L"\u2135"}, {L"wp", L"\u2118"},
        // Arrows
        {L"to", L"\u2192"}, {L"rightarrow", L"\u2192"}, {L"longrightarrow", L"\u27F6"},
        {L"leftarrow", L"\u2190"}, {L"longleftarrow", L"\u27F5"},
        {L"leftrightarrow", L"\u2194"}, {L"longleftrightarrow", L"\u27F7"},
        {L"Rightarrow", L"\u21D2"}, {L"implies", L"\u21D2"}, {L"Longrightarrow", L"\u27F9"},
        {L"Leftarrow", L"\u21D0"}, {L"Leftrightarrow", L"\u21D4"}, {L"iff", L"\u21D4"},
        {L"Longleftrightarrow", L"\u27FA"}, {L"mapsto", L"\u21A6"},
        {L"uparrow", L"\u2191"}, {L"downarrow", L"\u2193"},
        // Delimiter commands
        {L"langle", L"\u27E8"}, {L"rangle", L"\u27E9"}, {L"lfloor", L"\u230A"}, {L"rfloor", L"\u230B"},
        {L"lceil", L"\u2308"}, {L"rceil", L"\u2309"}, {L"vert", L"|"}, {L"Vert", L"\u2016"},
        {L"|", L"\u2016"}, {L"{", L"{"}, {L"}", L"}"}, {L"%", L"%"}, {L"&", L"&"}, {L"#", L"#"}, {L"_", L"_"}
    };
    return kMap;
}

bool IsStandardMathFunction(const std::wstring& cmd) {
    static const std::unordered_map<std::wstring, int> kFuncs = {
        {L"sin", 1}, {L"cos", 1}, {L"tan", 1}, {L"cot", 1}, {L"sec", 1}, {L"csc", 1},
        {L"arcsin", 1}, {L"arccos", 1}, {L"arctan", 1}, {L"sinh", 1}, {L"cosh", 1}, {L"tanh", 1},
        {L"ln", 1}, {L"log", 1}, {L"lg", 1}, {L"exp", 1}, {L"max", 1}, {L"min", 1},
        {L"sup", 1}, {L"inf", 1}, {L"det", 1}, {L"dim", 1}, {L"ker", 1}, {L"gcd", 1},
        {L"arg", 1}, {L"deg", 1}, {L"mod", 1}, {L"sgn", 1}, {L"rank", 1}, {L"tr", 1},
        {L"Sa", 1}, {L"sinc", 1}, {L"rect", 1}
    };
    return kFuncs.find(cmd) != kFuncs.end();
}

bool IsBinarySpacingOp(const std::wstring& s) {
    if (s.size() != 1) return false;
    const wchar_t c = s[0];
    return c == L'+' || c == L'\u2212' || c == L'=' || c == L'<' || c == L'>' ||
           c == L'\u2260' || c == L'\u2264' || c == L'\u2265' || c == L'\u2248' ||
           c == L'\u2261' || c == L'\u223C' || c == L'\u00B7' || c == L'\u00D7' ||
           c == L'\u00F7' || c == L'\u00B1' || c == L'\u2213' || c == L'\u2192' ||
           c == L'\u21D2' || c == L'\u21D4' || c == L'\u2208' || c == L'\u2209' ||
           c == L'\u2282' || c == L'\u2286' || c == L'\u222A' || c == L'\u2229';
}

std::wstring MapBlackboardBold(const std::wstring& in) {
    std::wstring out;
    for (wchar_t c : in) {
        switch (c) {
        case L'R': out += L"\u211D"; break;
        case L'N': out += L"\u2115"; break;
        case L'Z': out += L"\u2124"; break;
        case L'C': out += L"\u2102"; break;
        case L'Q': out += L"\u211A"; break;
        case L'P': out += L"\u2119"; break;
        case L'H': out += L"\u210D"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

// ============================================================================
// 2. LaTeX 2D Math AST & Parser
// ============================================================================

struct MathNode {
    enum class Kind : uint8_t {
        Row,
        Token,   // text run (var/num/op/func/text)
        Space,   // em fraction horizontal space
        SupSub,  // base ^ sup _ sub
        Frac,    // num / den
        Sqrt,    // sqrt[idx]{body}
        BigOp,   // \int, \sum, \prod, \lim with optional sub/sup
        Delim,   // \left( body \right)
        Accent,  // \bar, \hat, \vec, \overline, \dot, \ddot, \tilde
        Matrix   // rows x cols (cases / pmatrix / bmatrix / aligned)
    };

    Kind kind = Kind::Row;
    std::wstring text;
    MathFontKind fontKind = MathFontKind::MathUpright;
    bool isOperator = false;
    bool isFunction = false;
    bool stackedLimits = false; // true for \sum, \prod, \lim in display mode
    float spaceEm = 0.0f;
    std::wstring leftDelim;
    std::wstring rightDelim;

    std::vector<std::unique_ptr<MathNode>> children;
    std::unique_ptr<MathNode> a; // base / num / body
    std::unique_ptr<MathNode> b; // sup / den / index
    std::unique_ptr<MathNode> c; // sub
    std::vector<std::vector<std::unique_ptr<MathNode>>> grid;
};

class LatexParser {
public:
    explicit LatexParser(std::wstring_view src) : src_(src) {}

    std::unique_ptr<MathNode> ParseAll() {
        return ParseSequence(L"", false);
    }

private:
    std::wstring_view src_;
    size_t pos_ = 0;

    bool Eof() const { return pos_ >= src_.size(); }
    wchar_t Peek(size_t offset = 0) const {
        return (pos_ + offset < src_.size()) ? src_[pos_ + offset] : L'\0';
    }
    wchar_t Get() { return Eof() ? L'\0' : src_[pos_++]; }

    void SkipWhitespace() {
        while (!Eof() && std::iswspace(Peek())) ++pos_;
    }

    std::wstring ReadCommandName() {
        std::wstring cmd;
        if (Eof()) return cmd;
        wchar_t c = Get();
        cmd.push_back(c);
        if (std::iswalpha(c)) {
            while (!Eof() && std::iswalpha(Peek())) {
                cmd.push_back(Get());
            }
        }
        return cmd;
    }

    std::wstring ReadRawBracedText() {
        SkipWhitespace();
        if (Peek() != L'{') {
            if (Eof()) return {};
            return std::wstring(1, Get());
        }
        Get(); // '{'
        std::wstring out;
        int depth = 1;
        while (!Eof() && depth > 0) {
            wchar_t c = Get();
            if (c == L'{') { ++depth; out.push_back(c); }
            else if (c == L'}') { --depth; if (depth > 0) out.push_back(c); }
            else out.push_back(c);
        }
        return out;
    }

    std::wstring ReadDelimToken() {
        SkipWhitespace();
        if (Eof()) return L".";
        if (Peek() == L'\\') {
            Get();
            std::wstring cmd = ReadCommandName();
            if (cmd == L"{") return L"{";
            if (cmd == L"}") return L"}";
            if (cmd == L"|" || cmd == L"Vert") return L"\u2016";
            if (cmd == L"vert") return L"|";
            if (cmd == L"langle") return L"\u27E8";
            if (cmd == L"rangle") return L"\u27E9";
            if (cmd == L"lfloor") return L"\u230A";
            if (cmd == L"rfloor") return L"\u230B";
            if (cmd == L"lceil") return L"\u2308";
            if (cmd == L"rceil") return L"\u2309";
            return cmd;
        }
        return std::wstring(1, Get());
    }

    std::unique_ptr<MathNode> ParseGroupOrAtom() {
        SkipWhitespace();
        if (Eof()) return std::make_unique<MathNode>();
        if (Peek() == L'{') {
            Get();
            auto node = ParseSequence(L"}", false);
            if (Peek() == L'}') Get();
            return node;
        }
        return ParseAtom();
    }

    std::unique_ptr<MathNode> ParseSequence(const std::wstring& stopAt, bool stopOnRightCmd) {
        auto row = std::make_unique<MathNode>();
        row->kind = MathNode::Kind::Row;

        while (!Eof()) {
            SkipWhitespace();
            if (Eof()) break;
            if (!stopAt.empty() && stopAt.find(Peek()) != std::wstring::npos) break;

            // Check stop tokens: \right, \end, \\, &
            if (Peek() == L'\\') {
                if (stopOnRightCmd && src_.substr(pos_).starts_with(L"\\right") &&
                    (pos_ + 6 >= src_.size() || !std::iswalpha(src_[pos_ + 6]))) {
                    break;
                }
                if (stopAt == L"ENV" &&
                    (src_.substr(pos_).starts_with(L"\\end{") ||
                     src_.substr(pos_).starts_with(L"\\\\"))) {
                    break;
                }
            }
            if (stopAt == L"ENV" && Peek() == L'&') break;

            auto atom = ParseAtom();
            if (!atom) continue;

            // Attach trailing superscripts / subscripts (in any order: _ ^ or ^ _)
            std::unique_ptr<MathNode> sup;
            std::unique_ptr<MathNode> sub;
            for (int k = 0; k < 2; ++k) {
                SkipWhitespace();
                if (!Eof() && Peek() == L'^' && !sup) {
                    Get();
                    sup = ParseGroupOrAtom();
                } else if (!Eof() && Peek() == L'_' && !sub) {
                    Get();
                    sub = ParseGroupOrAtom();
                } else if (!Eof() && Peek() == L'\'') {
                    // Handle prime notation f'(t), y''(t)
                    std::wstring primes;
                    while (!Eof() && Peek() == L'\'') { Get(); primes += L"\u2032"; }
                    auto pNode = std::make_unique<MathNode>();
                    pNode->kind = MathNode::Kind::Token;
                    pNode->text = primes;
                    pNode->fontKind = MathFontKind::MathUpright;
                    if (!sup) {
                        sup = std::move(pNode);
                    } else {
                        auto comb = std::make_unique<MathNode>();
                        comb->kind = MathNode::Kind::Row;
                        comb->children.push_back(std::move(sup));
                        comb->children.push_back(std::move(pNode));
                        sup = std::move(comb);
                    }
                } else {
                    break;
                }
            }

            if (sup || sub) {
                if (atom->kind == MathNode::Kind::BigOp) {
                    atom->b = std::move(sup);
                    atom->c = std::move(sub);
                    row->children.push_back(std::move(atom));
                } else {
                    auto ss = std::make_unique<MathNode>();
                    ss->kind = MathNode::Kind::SupSub;
                    ss->a = std::move(atom);
                    ss->b = std::move(sup);
                    ss->c = std::move(sub);
                    row->children.push_back(std::move(ss));
                }
            } else {
                row->children.push_back(std::move(atom));
            }
        }

        if (row->children.size() == 1) {
            return std::move(row->children[0]);
        }
        return row;
    }

    std::unique_ptr<MathNode> ParseAtom() {
        SkipWhitespace();
        if (Eof()) return nullptr;

        wchar_t ch = Peek();
        if (ch == L'{') {
            Get();
            auto g = ParseSequence(L"}", false);
            if (Peek() == L'}') Get();
            return g;
        }
        if (ch == L'}') {
            Get(); // unmatched closing brace safety
            return nullptr;
        }

        if (ch == L'\\') {
            Get();
            std::wstring cmd = ReadCommandName();
            return ParseCommand(cmd);
        }

        // Numbers: group consecutive digits + decimal point
        if (std::iswdigit(ch)) {
            std::wstring num;
            while (!Eof() && (std::iswdigit(Peek()) ||
                              (Peek() == L'.' && pos_ + 1 < src_.size() && std::iswdigit(src_[pos_ + 1])))) {
                num.push_back(Get());
            }
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = std::move(num);
            n->fontKind = MathFontKind::MathUpright;
            return n;
        }

        // ASCII letters: italic math variables (one char at a time so x_1 or f(t) attach cleanly)
        if ((ch >= L'A' && ch <= L'Z') || (ch >= L'a' && ch <= L'z')) {
            Get();
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = std::wstring(1, ch);
            n->fontKind = MathFontKind::MathItalic;
            return n;
        }

        // Non-ASCII CJK text inside math mode
        if (ch >= 0x2E80 && ch <= 0x9FFF) {
            std::wstring cjk;
            while (!Eof() && Peek() >= 0x2E80 && Peek() <= 0x9FFF) {
                cjk.push_back(Get());
            }
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = std::move(cjk);
            n->fontKind = MathFontKind::TextUpright;
            return n;
        }

        // Punctuation / operators
        Get();
        auto n = std::make_unique<MathNode>();
        n->kind = MathNode::Kind::Token;
        n->fontKind = MathFontKind::MathUpright;
        if (ch == L'-') {
            n->text = L"\u2212"; // true mathematical minus sign
            n->isOperator = true;
        } else if (ch == L'*') {
            n->text = L"\u00B7";
            n->isOperator = true;
        } else {
            n->text = std::wstring(1, ch);
            n->isOperator = IsBinarySpacingOp(n->text);
        }
        return n;
    }

    std::unique_ptr<MathNode> ParseCommand(const std::wstring& cmd) {
        if (cmd.empty()) return nullptr;

        // Spacing commands
        if (cmd == L",")      { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 0.18f; return s; }
        if (cmd == L":")      { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 0.24f; return s; }
        if (cmd == L";")      { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 0.30f; return s; }
        if (cmd == L" ")      { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 0.32f; return s; }
        if (cmd == L"!")      { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = -0.14f; return s; }
        if (cmd == L"quad")   { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 0.90f; return s; }
        if (cmd == L"qquad")  { auto s = std::make_unique<MathNode>(); s->kind = MathNode::Kind::Space; s->spaceEm = 1.60f; return s; }

        // Style/layout hints that can be safely ignored
        if (cmd == L"limits" || cmd == L"nolimits" || cmd == L"displaystyle" ||
            cmd == L"textstyle" || cmd == L"scriptstyle" || cmd == L"big" ||
            cmd == L"Big" || cmd == L"bigg" || cmd == L"Bigg" ||
            cmd == L"bigl" || cmd == L"bigr" || cmd == L"Bigl" || cmd == L"Bigr") {
            return nullptr;
        }

        // Fractions
        if (cmd == L"frac" || cmd == L"dfrac" || cmd == L"tfrac" || cmd == L"cfrac") {
            auto f = std::make_unique<MathNode>();
            f->kind = MathNode::Kind::Frac;
            f->a = ParseGroupOrAtom();
            f->b = ParseGroupOrAtom();
            return f;
        }

        // Square roots / nth roots
        if (cmd == L"sqrt") {
            auto r = std::make_unique<MathNode>();
            r->kind = MathNode::Kind::Sqrt;
            SkipWhitespace();
            if (Peek() == L'[') {
                Get();
                r->b = ParseSequence(L"]", false);
                if (Peek() == L']') Get();
            }
            r->a = ParseGroupOrAtom();
            return r;
        }

        // Big operators
        if (cmd == L"int" || cmd == L"iint" || cmd == L"iiint" || cmd == L"oint" ||
            cmd == L"sum" || cmd == L"prod" || cmd == L"bigcup" || cmd == L"bigcap" || cmd == L"lim") {
            auto bo = std::make_unique<MathNode>();
            bo->kind = MathNode::Kind::BigOp;
            if (cmd == L"int")         { bo->text = L"\u222B"; bo->stackedLimits = false; }
            else if (cmd == L"iint")   { bo->text = L"\u222C"; bo->stackedLimits = false; }
            else if (cmd == L"iiint")  { bo->text = L"\u222D"; bo->stackedLimits = false; }
            else if (cmd == L"oint")   { bo->text = L"\u222E"; bo->stackedLimits = false; }
            else if (cmd == L"sum")    { bo->text = L"\u2211"; bo->stackedLimits = true; }
            else if (cmd == L"prod")   { bo->text = L"\u220F"; bo->stackedLimits = true; }
            else if (cmd == L"bigcup") { bo->text = L"\u22C3"; bo->stackedLimits = true; }
            else if (cmd == L"bigcap") { bo->text = L"\u22C2"; bo->stackedLimits = true; }
            else if (cmd == L"lim")    { bo->text = L"lim";    bo->stackedLimits = true; bo->isFunction = true; }
            return bo;
        }

        // Stretchy delimiters: \left ... \right
        if (cmd == L"left") {
            auto d = std::make_unique<MathNode>();
            d->kind = MathNode::Kind::Delim;
            d->leftDelim = ReadDelimToken();
            d->a = ParseSequence(L"", true);
            if (src_.substr(pos_).starts_with(L"\\right")) {
                pos_ += 6;
                d->rightDelim = ReadDelimToken();
            } else {
                d->rightDelim = L".";
            }
            return d;
        }

        // Environments: \begin{cases|pmatrix|bmatrix|vmatrix|aligned|align*}
        if (cmd == L"begin") {
            std::wstring env = ReadRawBracedText();
            auto m = std::make_unique<MathNode>();
            m->kind = MathNode::Kind::Matrix;
            if (env == L"cases")                              { m->leftDelim = L"{"; m->rightDelim = L"."; }
            else if (env == L"pmatrix")                       { m->leftDelim = L"("; m->rightDelim = L")"; }
            else if (env == L"bmatrix")                       { m->leftDelim = L"["; m->rightDelim = L"]"; }
            else if (env == L"vmatrix")                       { m->leftDelim = L"|"; m->rightDelim = L"|"; }
            else if (env == L"Bmatrix")                       { m->leftDelim = L"{"; m->rightDelim = L"}"; }
            else                                              { m->leftDelim = L"."; m->rightDelim = L"."; }

            std::vector<std::unique_ptr<MathNode>> curRow;
            while (!Eof()) {
                auto cell = ParseSequence(L"ENV", false);
                curRow.push_back(std::move(cell));
                SkipWhitespace();
                if (Peek() == L'&') {
                    Get();
                    continue;
                }
                if (src_.substr(pos_).starts_with(L"\\\\")) {
                    pos_ += 2;
                    // Optional [spacing] after row break
                    SkipWhitespace();
                    if (Peek() == L'[') {
                        while (!Eof() && Get() != L']') {}
                    }
                    m->grid.push_back(std::move(curRow));
                    curRow.clear();
                    continue;
                }
                if (src_.substr(pos_).starts_with(L"\\end{")) {
                    pos_ += 4;
                    ReadRawBracedText();
                    break;
                }
                break;
            }
            if (!curRow.empty()) {
                m->grid.push_back(std::move(curRow));
            }
            return m;
        }

        // Accents
        if (cmd == L"bar" || cmd == L"overline" || cmd == L"hat" || cmd == L"widehat" ||
            cmd == L"vec" || cmd == L"dot" || cmd == L"ddot" || cmd == L"tilde" ||
            cmd == L"widetilde" || cmd == L"underline") {
            auto ac = std::make_unique<MathNode>();
            ac->kind = MathNode::Kind::Accent;
            ac->text = cmd;
            ac->a = ParseGroupOrAtom();
            return ac;
        }

        // Text / font wrappers
        if (cmd == L"text" || cmd == L"textrm" || cmd == L"mbox" || cmd == L"hbox") {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = ReadRawBracedText();
            n->fontKind = MathFontKind::TextUpright;
            return n;
        }
        if (cmd == L"mathrm" || cmd == L"operatorname" || cmd == L"rm") {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = ReadRawBracedText();
            n->fontKind = MathFontKind::MathUpright;
            n->isFunction = (cmd == L"operatorname");
            return n;
        }
        if (cmd == L"mathbf" || cmd == L"boldsymbol" || cmd == L"textbf" || cmd == L"bf") {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = ReadRawBracedText();
            n->fontKind = MathFontKind::MathBold;
            return n;
        }
        if (cmd == L"mathbb") {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = MapBlackboardBold(ReadRawBracedText());
            n->fontKind = MathFontKind::MathUpright;
            return n;
        }
        if (cmd == L"mathcal" || cmd == L"mathit") {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = ReadRawBracedText();
            n->fontKind = MathFontKind::MathItalic;
            return n;
        }

        // Standard upright math functions (\sin, \cos, \ln, ...)
        if (IsStandardMathFunction(cmd)) {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = cmd;
            n->fontKind = MathFontKind::MathUpright;
            n->isFunction = true;
            return n;
        }

        // Symbol table lookup
        const auto& syms = GetLatexSymbols();
        if (auto it = syms.find(cmd); it != syms.end()) {
            auto n = std::make_unique<MathNode>();
            n->kind = MathNode::Kind::Token;
            n->text = it->second;
            n->fontKind = MathFontKind::MathUpright;
            n->isOperator = IsBinarySpacingOp(n->text);
            return n;
        }

        // Unknown command: render text gracefully without raw backslash if alphabetic
        auto n = std::make_unique<MathNode>();
        n->kind = MathNode::Kind::Token;
        n->text = cmd;
        n->fontKind = MathFontKind::MathUpright;
        return n;
    }
};

// ============================================================================
// 3. 2D Math Box Layout & Rendering (Direct2D + DirectWrite)
// ============================================================================

struct MathBox {
    enum class Kind : uint8_t {
        Run,
        Group,
        Line,   // fraction bar / overline / underline
        Radical // square root hook + vinculum
    };

    struct Child {
        float x = 0.0f;
        float y = 0.0f; // baseline offset relative to parent baseline (down = +)
        std::unique_ptr<MathBox> box;
    };

    Kind kind = Kind::Group;
    float width = 0.0f;
    float ascent = 0.0f;  // height above baseline (>= 0)
    float descent = 0.0f; // depth below baseline (>= 0)

    // Run data
    ComPtr<IDWriteTextLayout> layout;
    float layoutBaseline = 0.0f;
    float scaleY = 1.0f; // > 1 for stretchy delimiters
    float scaleX = 1.0f;

    // Line / Radical geometry
    float x1 = 0.0f, y1 = 0.0f, x2 = 0.0f, y2 = 0.0f;
    float strokeW = 1.0f;
    float radHookW = 0.0f;
    float radTopY = 0.0f;
    float radBotY = 0.0f;

    std::vector<Child> children;

    void Draw(ID2D1RenderTarget* rt, ID2D1SolidColorBrush* brush, float baseX, float baseY) const {
        if (!rt || !brush) return;
        switch (kind) {
        case Kind::Run:
            if (layout) {
                if (std::fabs(scaleY - 1.0f) > 0.02f || std::fabs(scaleX - 1.0f) > 0.02f) {
                    D2D1_MATRIX_3X2_F prev{};
                    rt->GetTransform(&prev);
                    // Stretch around the box's vertical center
                    const float midY = baseY - (ascent - descent) * 0.5f;
                    D2D1_MATRIX_3X2_F xf =
                        D2D1::Matrix3x2F::Scale(scaleX, scaleY, D2D1::Point2F(baseX, midY)) * prev;
                    rt->SetTransform(xf);
                    rt->DrawTextLayout(D2D1::Point2F(baseX, baseY - layoutBaseline), layout.Get(), brush);
                    rt->SetTransform(prev);
                } else {
                    rt->DrawTextLayout(D2D1::Point2F(baseX, baseY - layoutBaseline), layout.Get(), brush);
                }
            }
            break;

        case Kind::Line:
            rt->DrawLine(D2D1::Point2F(baseX + x1, baseY + y1),
                         D2D1::Point2F(baseX + x2, baseY + y2),
                         brush, strokeW);
            break;

        case Kind::Radical: {
            const float hw = radHookW;
            const float topY = baseY + radTopY;
            const float botY = baseY + radBotY;
            const float midY = topY + (botY - topY) * 0.58f;
            const float p0x = baseX + hw * 0.06f;
            const float p1x = baseX + hw * 0.28f;
            const float p2x = baseX + hw * 0.50f;
            const float p3x = baseX + hw * 0.96f;
            rt->DrawLine(D2D1::Point2F(p0x, midY), D2D1::Point2F(p1x, midY - strokeW * 1.4f), brush, strokeW);
            rt->DrawLine(D2D1::Point2F(p1x, midY - strokeW * 1.4f), D2D1::Point2F(p2x, botY), brush, strokeW * 1.35f);
            rt->DrawLine(D2D1::Point2F(p2x, botY), D2D1::Point2F(p3x, topY), brush, strokeW);
            rt->DrawLine(D2D1::Point2F(p3x, topY), D2D1::Point2F(baseX + width, topY), brush, strokeW);
            for (const auto& ch : children) {
                if (ch.box) ch.box->Draw(rt, brush, baseX + ch.x, baseY + ch.y);
            }
            break;
        }

        case Kind::Group:
            for (const auto& ch : children) {
                if (ch.box) ch.box->Draw(rt, brush, baseX + ch.x, baseY + ch.y);
            }
            break;
        }
    }
};

std::unique_ptr<MathBox> MeasureTextRun(FormatCache& fc, const std::wstring& text,
                                        MathFontKind kind, float sizePx,
                                        float extraAscentRatio = 0.78f,
                                        float extraDescentRatio = 0.24f) {
    auto box = std::make_unique<MathBox>();
    box->kind = MathBox::Kind::Run;
    if (text.empty() || !fc.factory) {
        box->ascent = sizePx * 0.72f;
        box->descent = sizePx * 0.20f;
        return box;
    }

    IDWriteTextFormat* fmt = fc.Get(kind, sizePx);
    if (!fmt) return box;

    if (SUCCEEDED(fc.factory->CreateTextLayout(
            text.c_str(), static_cast<UINT32>(text.size()), fmt, 4096.0f, 4096.0f, &box->layout))) {
        DWRITE_TEXT_METRICS tm{};
        DWRITE_LINE_METRICS lm{};
        UINT32 lineCount = 0;
        box->layout->GetMetrics(&tm);
        box->layout->GetLineMetrics(&lm, 1, &lineCount);
        box->width = std::max(tm.widthIncludingTrailingWhitespace, tm.width);
        // Add tiny italic right-bearing padding so italic 'f' or 't' never clips into next token
        if (kind == MathFontKind::MathItalic) {
            box->width += sizePx * 0.08f;
        }
        box->layoutBaseline = (lineCount > 0) ? lm.baseline : (sizePx * 0.80f);
        box->ascent = sizePx * extraAscentRatio;
        box->descent = sizePx * extraDescentRatio;
    }
    return box;
}

std::unique_ptr<MathBox> LayoutMathNode(FormatCache& fc, const MathNode* node,
                                        float fontSize, bool displayMode) {
    auto emptyBox = [&]() {
        auto b = std::make_unique<MathBox>();
        b->ascent = fontSize * 0.72f;
        b->descent = fontSize * 0.20f;
        return b;
    };
    if (!node) return emptyBox();

    const float axisY = -fontSize * 0.30f; // vertical center of '=', '-', fraction bars
    const float ruleThick = std::max(1.0f, fontSize * 0.068f);

    switch (node->kind) {
    case MathNode::Kind::Space: {
        auto b = std::make_unique<MathBox>();
        b->width = std::max(0.0f, node->spaceEm * fontSize);
        b->ascent = fontSize * 0.50f;
        b->descent = fontSize * 0.10f;
        return b;
    }

    case MathNode::Kind::Token: {
        auto run = MeasureTextRun(fc, node->text, node->fontKind, fontSize);
        float padL = 0.0f;
        float padR = 0.0f;
        if (node->isOperator) {
            padL = fontSize * 0.16f;
            padR = fontSize * 0.16f;
        } else if (node->isFunction) {
            padL = fontSize * 0.06f;
            padR = fontSize * 0.16f;
        } else if (node->text == L"," || node->text == L";") {
            padR = fontSize * 0.16f;
        }
        if (padL > 0.0f || padR > 0.0f) {
            auto grp = std::make_unique<MathBox>();
            grp->width = padL + run->width + padR;
            grp->ascent = run->ascent;
            grp->descent = run->descent;
            grp->children.push_back({padL, 0.0f, std::move(run)});
            return grp;
        }
        return run;
    }

    case MathNode::Kind::Row: {
        auto grp = std::make_unique<MathBox>();
        float curX = 0.0f;
        float maxAsc = fontSize * 0.74f;
        float maxDesc = fontSize * 0.22f;
        for (size_t i = 0; i < node->children.size(); ++i) {
            const MathNode* ch = node->children[i].get();
            if (ch && ch->kind == MathNode::Kind::Space && ch->spaceEm < 0.0f) {
                curX = std::max(0.0f, curX + ch->spaceEm * fontSize);
                continue;
            }
            auto cb = LayoutMathNode(fc, ch, fontSize, displayMode);
            maxAsc = std::max(maxAsc, cb->ascent);
            maxDesc = std::max(maxDesc, cb->descent);
            const float cw = cb->width;
            grp->children.push_back({curX, 0.0f, std::move(cb)});
            curX += cw;
        }
        grp->width = curX;
        grp->ascent = maxAsc;
        grp->descent = maxDesc;
        return grp;
    }

    case MathNode::Kind::SupSub: {
        auto base = LayoutMathNode(fc, node->a.get(), fontSize, displayMode);
        const float scriptSz = std::max(9.0f, fontSize * 0.68f);
        auto sup = node->b ? LayoutMathNode(fc, node->b.get(), scriptSz, false) : nullptr;
        auto sub = node->c ? LayoutMathNode(fc, node->c.get(), scriptSz, false) : nullptr;

        auto grp = std::make_unique<MathBox>();
        const float baseW = base->width;
        const float baseAsc = base->ascent;
        const float baseDesc = base->descent;
        grp->ascent = baseAsc;
        grp->descent = baseDesc;
        grp->children.push_back({0.0f, 0.0f, std::move(base)});

        float scriptW = 0.0f;
        const float scriptX = baseW + fontSize * 0.02f;
        if (sup) {
            const float supY = -std::max(baseAsc * 0.46f, fontSize * 0.35f) - sup->descent * 0.22f;
            grp->ascent = std::max(grp->ascent, -supY + sup->ascent);
            scriptW = std::max(scriptW, sup->width);
            grp->children.push_back({scriptX, supY, std::move(sup)});
        }
        if (sub) {
            const float subY = fontSize * 0.22f + sub->ascent * 0.08f;
            grp->descent = std::max(grp->descent, subY + sub->descent);
            scriptW = std::max(scriptW, sub->width);
            grp->children.push_back({scriptX, subY, std::move(sub)});
        }
        grp->width = scriptX + scriptW + fontSize * 0.03f;
        return grp;
    }

    case MathNode::Kind::Frac: {
        const float childSz = std::max(10.0f, fontSize * (displayMode ? 0.90f : 0.76f));
        auto num = LayoutMathNode(fc, node->a.get(), childSz, false);
        auto den = LayoutMathNode(fc, node->b.get(), childSz, false);

        const float hPad = fontSize * 0.16f;
        const float barW = std::max(num->width, den->width) + hPad * 2.0f;
        const float vGap = fontSize * (displayMode ? 0.14f : 0.10f);

        const float numBaseY = axisY - vGap - num->descent;
        const float denBaseY = axisY + vGap + den->ascent;

        auto grp = std::make_unique<MathBox>();
        const float sideMargin = fontSize * 0.10f;
        grp->width = barW + sideMargin * 2.0f;
        grp->ascent = std::max(fontSize * 0.80f, -numBaseY + num->ascent);
        grp->descent = std::max(fontSize * 0.24f, denBaseY + den->descent);

        const float numX = sideMargin + (barW - num->width) * 0.5f;
        const float denX = sideMargin + (barW - den->width) * 0.5f;
        grp->children.push_back({numX, numBaseY, std::move(num)});
        grp->children.push_back({denX, denBaseY, std::move(den)});

        auto bar = std::make_unique<MathBox>();
        bar->kind = MathBox::Kind::Line;
        bar->x1 = sideMargin;
        bar->y1 = axisY;
        bar->x2 = sideMargin + barW;
        bar->y2 = axisY;
        bar->strokeW = ruleThick;
        grp->children.push_back({0.0f, 0.0f, std::move(bar)});
        return grp;
    }

    case MathNode::Kind::Sqrt: {
        auto body = LayoutMathNode(fc, node->a.get(), fontSize, displayMode);
        const float idxSz = std::max(8.5f, fontSize * 0.56f);
        auto idx = node->b ? LayoutMathNode(fc, node->b.get(), idxSz, false) : nullptr;

        const float topPad = fontSize * 0.16f;
        const float hookW = fontSize * 0.58f;
        const float leadX = idx ? std::max(0.0f, idx->width - hookW * 0.35f) : 0.0f;
        const float rightPad = fontSize * 0.12f;

        auto rad = std::make_unique<MathBox>();
        rad->kind = MathBox::Kind::Radical;
        rad->strokeW = ruleThick;
        rad->radHookW = hookW;
        rad->radTopY = -(body->ascent + topPad);
        rad->radBotY = body->descent + fontSize * 0.06f;
        rad->ascent = body->ascent + topPad + ruleThick;
        rad->descent = body->descent + fontSize * 0.08f;
        rad->width = hookW + body->width + rightPad;
        rad->children.push_back({hookW + fontSize * 0.05f, 0.0f, std::move(body)});

        if (!idx) return rad;

        auto grp = std::make_unique<MathBox>();
        grp->width = leadX + rad->width;
        grp->ascent = std::max(rad->ascent, fontSize * 0.50f + idx->ascent);
        grp->descent = rad->descent;
        grp->children.push_back({0.0f, -fontSize * 0.38f, std::move(idx)});
        grp->children.push_back({leadX, 0.0f, std::move(rad)});
        return grp;
    }

    case MathNode::Kind::BigOp: {
        const bool isLim = node->isFunction;
        const float opScale = isLim ? 1.0f : (displayMode ? 1.58f : 1.24f);
        const float opSz = fontSize * opScale;
        auto opBox = MeasureTextRun(fc, node->text, MathFontKind::MathUpright, opSz,
                                    isLim ? 0.78f : 0.76f, isLim ? 0.24f : 0.36f);
        // Center big symbol vertically on the math axis
        const float opCenterShift = isLim ? 0.0f : (axisY + (opBox->ascent - opBox->descent) * 0.5f);

        const float limSz = std::max(9.0f, fontSize * 0.66f);
        auto sup = node->b ? LayoutMathNode(fc, node->b.get(), limSz, false) : nullptr;
        auto sub = node->c ? LayoutMathNode(fc, node->c.get(), limSz, false) : nullptr;

        auto grp = std::make_unique<MathBox>();
        const float opW = opBox->width;
        const float opAsc = opBox->ascent - opCenterShift;
        const float opDesc = opBox->descent + opCenterShift;

        if (node->stackedLimits && displayMode) {
            // Stack limits directly above & below (\sum, \prod, \lim in display mode)
            float colW = opW;
            if (sup) colW = std::max(colW, sup->width);
            if (sub) colW = std::max(colW, sub->width);
            const float padL = fontSize * 0.10f;
            const float padR = fontSize * 0.18f;
            grp->width = padL + colW + padR;
            grp->ascent = opAsc;
            grp->descent = opDesc;

            grp->children.push_back({padL + (colW - opW) * 0.5f, opCenterShift, std::move(opBox)});
            if (sup) {
                const float sy = -opAsc - fontSize * 0.10f - sup->descent;
                grp->ascent = std::max(grp->ascent, -sy + sup->ascent);
                grp->children.push_back({padL + (colW - sup->width) * 0.5f, sy, std::move(sup)});
            }
            if (sub) {
                const float sy = opDesc + fontSize * 0.10f + sub->ascent;
                grp->descent = std::max(grp->descent, sy + sub->descent);
                grp->children.push_back({padL + (colW - sub->width) * 0.5f, sy, std::move(sub)});
            }
            return grp;
        }

        // Side limits (\int_0^t in display & inline, or \sum in inline)
        const float padL = fontSize * 0.08f;
        const float limX = padL + opW + fontSize * 0.02f;
        grp->ascent = opAsc;
        grp->descent = opDesc;
        grp->children.push_back({padL, opCenterShift, std::move(opBox)});

        float limW = 0.0f;
        if (sup) {
            const float sy = -opAsc * 0.72f - sup->descent * 0.25f;
            grp->ascent = std::max(grp->ascent, -sy + sup->ascent);
            limW = std::max(limW, sup->width);
            grp->children.push_back({limX + fontSize * 0.06f, sy, std::move(sup)});
        }
        if (sub) {
            const float sy = opDesc * 0.74f + sub->ascent * 0.25f;
            grp->descent = std::max(grp->descent, sy + sub->descent);
            limW = std::max(limW, sub->width);
            grp->children.push_back({limX - fontSize * 0.04f, sy, std::move(sub)});
        }
        grp->width = limX + limW + fontSize * 0.16f;
        return grp;
    }

    case MathNode::Kind::Delim: {
        auto body = LayoutMathNode(fc, node->a.get(), fontSize, displayMode);
        const float totalH = body->ascent + body->descent;
        const float baseH = fontSize * 1.05f;
        const float stretch = std::clamp(totalH / std::max(1.0f, baseH), 1.0f, 3.6f);

        auto makeDelim = [&](const std::wstring& sym) -> std::unique_ptr<MathBox> {
            if (sym.empty() || sym == L".") return nullptr;
            auto d = MeasureTextRun(fc, sym, MathFontKind::MathUpright, fontSize);
            d->scaleY = stretch;
            d->scaleX = 1.0f + (stretch - 1.0f) * 0.14f;
            d->width *= d->scaleX;
            d->ascent = body->ascent;
            d->descent = body->descent;
            return d;
        };

        auto ld = makeDelim(node->leftDelim);
        auto rd = makeDelim(node->rightDelim);

        auto grp = std::make_unique<MathBox>();
        float curX = 0.0f;
        if (ld) {
            const float w = ld->width;
            grp->children.push_back({curX, 0.0f, std::move(ld)});
            curX += w + fontSize * 0.06f;
        }
        const float bw = body->width;
        grp->ascent = body->ascent;
        grp->descent = body->descent;
        grp->children.push_back({curX, 0.0f, std::move(body)});
        curX += bw;
        if (rd) {
            curX += fontSize * 0.06f;
            const float w = rd->width;
            grp->children.push_back({curX, 0.0f, std::move(rd)});
            curX += w;
        }
        grp->width = curX;
        return grp;
    }

    case MathNode::Kind::Accent: {
        auto body = LayoutMathNode(fc, node->a.get(), fontSize, displayMode);
        auto grp = std::make_unique<MathBox>();
        grp->width = body->width;
        grp->ascent = body->ascent;
        grp->descent = body->descent;

        if (node->text == L"bar" || node->text == L"overline") {
            const float y = -(body->ascent + fontSize * 0.10f);
            auto ln = std::make_unique<MathBox>();
            ln->kind = MathBox::Kind::Line;
            ln->x1 = 0.0f; ln->y1 = y; ln->x2 = body->width; ln->y2 = y;
            ln->strokeW = ruleThick;
            grp->ascent = body->ascent + fontSize * 0.16f;
            grp->children.push_back({0.0f, 0.0f, std::move(body)});
            grp->children.push_back({0.0f, 0.0f, std::move(ln)});
        } else if (node->text == L"underline") {
            const float y = body->descent + fontSize * 0.10f;
            auto ln = std::make_unique<MathBox>();
            ln->kind = MathBox::Kind::Line;
            ln->x1 = 0.0f; ln->y1 = y; ln->x2 = body->width; ln->y2 = y;
            ln->strokeW = ruleThick;
            grp->descent = body->descent + fontSize * 0.16f;
            grp->children.push_back({0.0f, 0.0f, std::move(body)});
            grp->children.push_back({0.0f, 0.0f, std::move(ln)});
        } else {
            std::wstring mark = L"\u02C6";
            if (node->text == L"vec")       mark = L"\u2192";
            else if (node->text == L"dot")  mark = L"\u02D9";
            else if (node->text == L"ddot") mark = L"\u00A8";
            else if (node->text == L"tilde" || node->text == L"widetilde") mark = L"\u02DC";
            auto mb = MeasureTextRun(fc, mark, MathFontKind::MathUpright, fontSize * 0.78f);
            const float mx = (body->width - mb->width) * 0.5f;
            const float my = -(body->ascent * 0.62f);
            grp->ascent = std::max(grp->ascent, -my + mb->ascent * 0.7f);
            grp->children.push_back({0.0f, 0.0f, std::move(body)});
            grp->children.push_back({mx, my, std::move(mb)});
        }
        return grp;
    }

    case MathNode::Kind::Matrix: {
        const size_t nRows = node->grid.size();
        if (nRows == 0) return emptyBox();
        size_t nCols = 0;
        for (const auto& r : node->grid) nCols = std::max(nCols, r.size());

        std::vector<std::vector<std::unique_ptr<MathBox>>> boxes(nRows);
        std::vector<float> colW(nCols, 0.0f);
        std::vector<float> rowAsc(nRows, fontSize * 0.75f);
        std::vector<float> rowDesc(nRows, fontSize * 0.25f);

        for (size_t r = 0; r < nRows; ++r) {
            boxes[r].resize(nCols);
            for (size_t c = 0; c < node->grid[r].size(); ++c) {
                auto cb = LayoutMathNode(fc, node->grid[r][c].get(), fontSize, false);
                colW[c] = std::max(colW[c], cb->width);
                rowAsc[r] = std::max(rowAsc[r], cb->ascent);
                rowDesc[r] = std::max(rowDesc[r], cb->descent);
                boxes[r][c] = std::move(cb);
            }
        }

        const float colGap = fontSize * 0.75f;
        const float rowGap = fontSize * 0.36f;
        float totalW = 0.0f;
        for (size_t c = 0; c < nCols; ++c) {
            totalW += colW[c];
            if (c + 1 < nCols) totalW += colGap;
        }
        float totalH = 0.0f;
        for (size_t r = 0; r < nRows; ++r) {
            totalH += rowAsc[r] + rowDesc[r];
            if (r + 1 < nRows) totalH += rowGap;
        }

        auto inner = std::make_unique<MathBox>();
        inner->width = totalW;
        inner->ascent = totalH * 0.5f - axisY;
        inner->descent = totalH * 0.5f + axisY;

        float curTop = -inner->ascent;
        for (size_t r = 0; r < nRows; ++r) {
            const float rowBaseY = curTop + rowAsc[r];
            float curX = 0.0f;
            for (size_t c = 0; c < nCols; ++c) {
                if (boxes[r][c]) {
                    inner->children.push_back({curX, rowBaseY, std::move(boxes[r][c])});
                }
                curX += colW[c] + colGap;
            }
            curTop += rowAsc[r] + rowDesc[r] + rowGap;
        }

        if ((node->leftDelim.empty() || node->leftDelim == L".") &&
            (node->rightDelim.empty() || node->rightDelim == L".")) {
            return inner;
        }

        // Wrap matrix in stretchy delimiters
        const float stretch = std::clamp(totalH / std::max(1.0f, fontSize * 1.05f), 1.0f, 4.5f);
        auto grp = std::make_unique<MathBox>();
        float x = 0.0f;
        if (!node->leftDelim.empty() && node->leftDelim != L".") {
            auto ld = MeasureTextRun(fc, node->leftDelim, MathFontKind::MathUpright, fontSize);
            ld->scaleY = stretch;
            ld->scaleX = 1.0f + (stretch - 1.0f) * 0.14f;
            ld->width *= ld->scaleX;
            ld->ascent = inner->ascent;
            ld->descent = inner->descent;
            const float lw = ld->width;
            grp->children.push_back({x, 0.0f, std::move(ld)});
            x += lw + fontSize * 0.12f;
        }
        grp->ascent = inner->ascent;
        grp->descent = inner->descent;
        grp->children.push_back({x, 0.0f, std::move(inner)});
        x += totalW;
        if (!node->rightDelim.empty() && node->rightDelim != L".") {
            x += fontSize * 0.12f;
            auto rd = MeasureTextRun(fc, node->rightDelim, MathFontKind::MathUpright, fontSize);
            rd->scaleY = stretch;
            rd->scaleX = 1.0f + (stretch - 1.0f) * 0.14f;
            rd->width *= rd->scaleX;
            rd->ascent = inner->ascent;
            rd->descent = inner->descent;
            const float rw = rd->width;
            grp->children.push_back({x, 0.0f, std::move(rd)});
            x += rw;
        }
        grp->width = x;
        return grp;
    }
    }
    return emptyBox();
}

// ============================================================================
// 4. DirectWrite IDWriteInlineObject for Seamless Inline 2D Math
// ============================================================================

class MathInlineObject final : public IDWriteInlineObject {
public:
    MathInlineObject(std::unique_ptr<MathBox> box, std::shared_ptr<RichRenderEnv> env, float padX)
        : box_(std::move(box)), env_(std::move(env)), padX_(padX) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (!ppvObject) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IDWriteInlineObject)) {
            *ppvObject = static_cast<IDWriteInlineObject*>(this);
            AddRef();
            return S_OK;
        }
        *ppvObject = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(refCount_.fetch_add(1, std::memory_order_relaxed) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const LONG r = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    HRESULT STDMETHODCALLTYPE Draw(void* /*clientDrawingContext*/,
                                   IDWriteTextRenderer* /*renderer*/,
                                   FLOAT originX,
                                   FLOAT originY,
                                   BOOL /*isSideways*/,
                                   BOOL /*isRightToLeft*/,
                                   IUnknown* /*clientDrawingEffect*/) override {
        if (!box_ || !env_ || !env_->rt || !env_->brush) return S_OK;
        const D2D1_COLOR_F prevCol = env_->brush->GetColor();
        env_->brush->SetColor(HexColor(env_->theme.mathColor, 1.0f));
        box_->Draw(env_->rt, env_->brush, originX + padX_, originY + box_->ascent);
        env_->brush->SetColor(prevCol);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetMetrics(DWRITE_INLINE_OBJECT_METRICS* metrics) override {
        if (!metrics) return E_POINTER;
        if (!box_) {
            *metrics = {};
            return S_OK;
        }
        metrics->width = box_->width + padX_ * 2.0f;
        metrics->height = box_->ascent + box_->descent;
        metrics->baseline = box_->ascent;
        metrics->supportsSideways = FALSE;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetOverhangMetrics(DWRITE_OVERHANG_METRICS* overhangs) override {
        if (!overhangs) return E_POINTER;
        overhangs->left = 0.0f;
        overhangs->top = 0.0f;
        overhangs->right = 0.0f;
        overhangs->bottom = 0.0f;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetBreakConditions(DWRITE_BREAK_CONDITION* before,
                                                 DWRITE_BREAK_CONDITION* after) override {
        if (before) *before = DWRITE_BREAK_CONDITION_NEUTRAL;
        if (after)  *after  = DWRITE_BREAK_CONDITION_NEUTRAL;
        return S_OK;
    }

private:
    std::atomic<LONG> refCount_{1};
    std::unique_ptr<MathBox> box_;
    std::shared_ptr<RichRenderEnv> env_;
    float padX_ = 2.0f;
};

// ============================================================================
// 5. Inline Markdown + $Math$ Parser -> Rich IDWriteTextLayout
// ============================================================================

struct CodeSpanRect {
    D2D1_RECT_F rect{};
};

struct RichTextBlock {
    ComPtr<IDWriteTextLayout> layout;
    std::vector<ComPtr<MathInlineObject>> inlineObjects;
    std::vector<CodeSpanRect> codeSpans;
    float height = 0.0f;
};

// Heuristic: check if a '$' opens valid inline math (avoid treating currency like "$100" alone as broken math).
bool FindClosingDollar(std::wstring_view s, size_t openPos, size_t& outClose) {
    if (openPos + 1 >= s.size()) return false;
    // Do not open if immediately followed by whitespace
    if (std::iswspace(s[openPos + 1])) return false;
    for (size_t i = openPos + 1; i < s.size(); ++i) {
        if (s[i] == L'\\' && i + 1 < s.size()) {
            ++i;
            continue;
        }
        if (s[i] == L'$') {
            if (i > openPos + 1 && !std::iswspace(s[i - 1])) {
                outClose = i;
                return true;
            }
            return false;
        }
    }
    return false;
}

RichTextBlock BuildRichParagraphLayout(IDWriteFactory* factory,
                                       FormatCache& fc,
                                       std::shared_ptr<RichRenderEnv> env,
                                       std::wstring_view raw,
                                       float maxW,
                                       float fontSizePx,
                                       DWRITE_FONT_WEIGHT baseWeight,
                                       float lineHeightMult) {
    RichTextBlock res;
    if (!factory) return res;

    struct SpanStyle {
        UINT32 start = 0;
        UINT32 length = 0;
        bool bold = false;
        bool italic = false;
        bool code = false;
    };
    struct MathSlot {
        UINT32 pos = 0;
        std::wstring latex;
    };

    std::wstring plain;
    plain.reserve(raw.size());
    std::vector<SpanStyle> styles;
    std::vector<MathSlot> maths;

    size_t i = 0;
    while (i < raw.size()) {
        // 1. Inline LaTeX \( ... \)
        if (raw[i] == L'\\' && i + 1 < raw.size() && raw[i + 1] == L'(') {
            size_t close = raw.find(L"\\)", i + 2);
            if (close != std::wstring_view::npos) {
                const UINT32 pos = static_cast<UINT32>(plain.size());
                plain.push_back(L'\uFFFC');
                maths.push_back({pos, std::wstring(raw.substr(i + 2, close - (i + 2)))});
                i = close + 2;
                continue;
            }
        }

        // 2. Inline LaTeX $ ... $ (not $$)
        if (raw[i] == L'$' && !(i + 1 < raw.size() && raw[i + 1] == L'$')) {
            size_t close = 0;
            if (FindClosingDollar(raw, i, close)) {
                const UINT32 pos = static_cast<UINT32>(plain.size());
                plain.push_back(L'\uFFFC');
                maths.push_back({pos, std::wstring(raw.substr(i + 1, close - (i + 1)))});
                i = close + 1;
                continue;
            }
        }

        // 3. Inline code `...`
        if (raw[i] == L'`') {
            size_t close = raw.find(L'`', i + 1);
            if (close != std::wstring_view::npos && close > i + 1) {
                const UINT32 start = static_cast<UINT32>(plain.size());
                plain.append(raw.substr(i + 1, close - (i + 1)));
                styles.push_back({start, static_cast<UINT32>(plain.size()) - start, false, false, true});
                i = close + 1;
                continue;
            }
        }

        // 4. Bold **...**
        if (raw[i] == L'*' && i + 1 < raw.size() && raw[i + 1] == L'*') {
            size_t close = raw.find(L"**", i + 2);
            if (close != std::wstring_view::npos && close > i + 2) {
                const UINT32 start = static_cast<UINT32>(plain.size());
                // Recursively scan inside bold for inline $math$!
                std::wstring_view inner = raw.substr(i + 2, close - (i + 2));
                size_t j = 0;
                while (j < inner.size()) {
                    if (inner[j] == L'$') {
                        size_t mc = 0;
                        if (FindClosingDollar(inner, j, mc)) {
                            const UINT32 mp = static_cast<UINT32>(plain.size());
                            plain.push_back(L'\uFFFC');
                            maths.push_back({mp, std::wstring(inner.substr(j + 1, mc - (j + 1)))});
                            j = mc + 1;
                            continue;
                        }
                    }
                    if (inner[j] == L'\\' && j + 1 < inner.size() && inner[j + 1] == L'(') {
                        size_t mc = inner.find(L"\\)", j + 2);
                        if (mc != std::wstring_view::npos) {
                            const UINT32 mp = static_cast<UINT32>(plain.size());
                            plain.push_back(L'\uFFFC');
                            maths.push_back({mp, std::wstring(inner.substr(j + 2, mc - (j + 2)))});
                            j = mc + 2;
                            continue;
                        }
                    }
                    plain.push_back(inner[j++]);
                }
                const UINT32 len = static_cast<UINT32>(plain.size()) - start;
                if (len > 0) styles.push_back({start, len, true, false, false});
                i = close + 2;
                continue;
            }
        }

        plain.push_back(raw[i++]);
    }

    if (plain.empty()) plain = L" ";

    ComPtr<IDWriteTextFormat> fmt;
    if (FAILED(factory->CreateTextFormat(
            L"Microsoft YaHei UI", nullptr, baseWeight, DWRITE_FONT_STYLE_NORMAL,
            DWRITE_FONT_STRETCH_NORMAL, fontSizePx, L"zh-CN", &fmt))) {
        return res;
    }
    fmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
    fmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    fmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_NEAR);
    fmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, lineHeightMult, 1.06f);

    if (FAILED(factory->CreateTextLayout(
            plain.c_str(), static_cast<UINT32>(plain.size()), fmt.Get(),
            std::max(60.0f, maxW), 8192.0f, &res.layout))) {
        return res;
    }

    for (const auto& st : styles) {
        if (st.length == 0) continue;
        DWRITE_TEXT_RANGE tr{st.start, st.length};
        if (st.bold) {
            res.layout->SetFontWeight(DWRITE_FONT_WEIGHT_BOLD, tr);
        }
        if (st.italic) {
            res.layout->SetFontStyle(DWRITE_FONT_STYLE_ITALIC, tr);
        }
        if (st.code) {
            res.layout->SetFontFamilyName(L"Consolas", tr);
            res.layout->SetFontSize(fontSizePx * 0.92f, tr);
        }
    }

    const float inlineMathSz = fontSizePx * 1.05f;
    for (const auto& ms : maths) {
        LatexParser parser(ms.latex);
        auto ast = parser.ParseAll();
        auto mbox = LayoutMathNode(fc, ast.get(), inlineMathSz, false);
        ComPtr<MathInlineObject> inlineObj;
        inlineObj.Attach(new MathInlineObject(std::move(mbox), env, fontSizePx * 0.14f));
        res.layout->SetInlineObject(inlineObj.Get(), DWRITE_TEXT_RANGE{ms.pos, 1});
        res.inlineObjects.push_back(std::move(inlineObj));
    }

    // Pre-compute background pill rects for inline `code` spans
    for (const auto& st : styles) {
        if (!st.code || st.length == 0) continue;
        UINT32 count = 0;
        res.layout->HitTestTextRange(st.start, st.length, 0.0f, 0.0f, nullptr, 0, &count);
        if (count > 0) {
            std::vector<DWRITE_HIT_TEST_METRICS> hms(count);
            if (SUCCEEDED(res.layout->HitTestTextRange(st.start, st.length, 0.0f, 0.0f, hms.data(), count, &count))) {
                for (UINT32 k = 0; k < count; ++k) {
                    const auto& h = hms[k];
                    res.codeSpans.push_back({D2D1::RectF(
                        h.left - 3.0f, h.top + 1.0f,
                        h.left + h.width + 3.0f, h.top + h.height - 1.0f
                    )});
                }
            }
        }
    }

    DWRITE_TEXT_METRICS tm{};
    if (SUCCEEDED(res.layout->GetMetrics(&tm))) {
        res.height = std::max(fontSizePx * 1.2f, tm.height);
    }
    return res;
}

// ============================================================================
// 6. Block-level Markdown Document Representation
// ============================================================================

struct DocBlock {
    enum class Kind : uint8_t {
        Heading,
        Paragraph,
        BulletItem,
        OrderedItem,
        Blockquote,
        DisplayMath,
        CodeBlock,
        Divider
    };

    Kind kind = Kind::Paragraph;
    int level = 0;            // heading level 1..3
    std::wstring badgeText;   // ordered list number "1", code language "cpp"
    float y = 0.0f;
    float height = 0.0f;
    float innerX = 0.0f;
    float innerY = 0.0f;

    RichTextBlock richText;
    ComPtr<IDWriteTextLayout> rawLayout;   // for code block body
    ComPtr<IDWriteTextLayout> badgeLayout; // for ordered list index pill / code language pill
    std::unique_ptr<MathBox> mathBox;
    float mathScale = 1.0f;
};

std::wstring TrimView(std::wstring_view sv) {
    size_t a = 0;
    while (a < sv.size() && (sv[a] == L' ' || sv[a] == L'\t' || sv[a] == L'\r')) ++a;
    size_t b = sv.size();
    while (b > a && (sv[b - 1] == L' ' || sv[b - 1] == L'\t' || sv[b - 1] == L'\r')) --b;
    return std::wstring(sv.substr(a, b - a));
}

bool IsDividerLine(const std::wstring& t) {
    if (t.size() < 3) return false;
    wchar_t c = t[0];
    if (c != L'-' && c != L'*' && c != L'_') return false;
    for (wchar_t ch : t) {
        if (ch != c && ch != L' ') return false;
    }
    return true;
}

bool ParseOrderedPrefix(const std::wstring& line, std::wstring& outNum, std::wstring& outRest) {
    size_t i = 0;
    while (i < line.size() && std::iswdigit(line[i]) && i < 3) ++i;
    if (i == 0 || i + 1 >= line.size()) return false;
    if ((line[i] == L'.' || line[i] == L')' || line[i] == L'、') &&
        (line[i + 1] == L' ' || line[i] == L'、')) {
        outNum = line.substr(0, i);
        size_t restStart = i + 1;
        while (restStart < line.size() && line[restStart] == L' ') ++restStart;
        outRest = line.substr(restStart);
        return true;
    }
    return false;
}

std::vector<std::wstring> SplitLines(const std::wstring& text) {
    std::vector<std::wstring> lines;
    size_t start = 0;
    while (start <= text.size()) {
        size_t nl = text.find(L'\n', start);
        if (nl == std::wstring::npos) {
            std::wstring s = text.substr(start);
            if (!s.empty() && s.back() == L'\r') s.pop_back();
            lines.push_back(std::move(s));
            break;
        }
        std::wstring s = text.substr(start, nl - start);
        if (!s.empty() && s.back() == L'\r') s.pop_back();
        lines.push_back(std::move(s));
        start = nl + 1;
    }
    return lines;
}

// Convert LaTeX fragment to clean readable Unicode text for "复制文本"
std::wstring LatexToReadableUnicode(std::wstring_view src) {
    std::wstring out;
    out.reserve(src.size());
    const auto& syms = GetLatexSymbols();

    auto toSup = [](wchar_t c) -> wchar_t {
        switch (c) {
        case L'0': return L'\u2070'; case L'1': return L'\u00B9'; case L'2': return L'\u00B2';
        case L'3': return L'\u00B3'; case L'4': return L'\u2074'; case L'5': return L'\u2075';
        case L'6': return L'\u2076'; case L'7': return L'\u2077'; case L'8': return L'\u2078';
        case L'9': return L'\u2079'; case L'+': return L'\u207A'; case L'-': return L'\u207B';
        case L't': return L'\u1D57'; case L'n': return L'\u207F'; case L'i': return L'\u2071';
        default: return 0;
        }
    };
    auto toSub = [](wchar_t c) -> wchar_t {
        switch (c) {
        case L'0': return L'\u2080'; case L'1': return L'\u2081'; case L'2': return L'\u2082';
        case L'3': return L'\u2083'; case L'4': return L'\u2084'; case L'5': return L'\u2085';
        case L'6': return L'\u2086'; case L'7': return L'\u2087'; case L'8': return L'\u2088';
        case L'9': return L'\u2089'; case L'+': return L'\u208A'; case L'-': return L'\u208B';
        default: return 0;
        }
    };

    auto readGroup = [&](size_t& idx) -> std::wstring {
        while (idx < src.size() && std::iswspace(src[idx])) ++idx;
        if (idx >= src.size()) return {};
        if (src[idx] == L'{') {
            ++idx;
            std::wstring g;
            int depth = 1;
            while (idx < src.size() && depth > 0) {
                if (src[idx] == L'{') { ++depth; g.push_back(src[idx++]); }
                else if (src[idx] == L'}') { --depth; if (depth > 0) g.push_back(src[idx]); ++idx; }
                else g.push_back(src[idx++]);
            }
            return g;
        }
        return std::wstring(1, src[idx++]);
    };

    size_t i = 0;
    while (i < src.size()) {
        wchar_t c = src[i];
        if (c == L'\\') {
            ++i;
            if (i >= src.size()) break;
            std::wstring cmd;
            cmd.push_back(src[i++]);
            if (std::iswalpha(cmd[0])) {
                while (i < src.size() && std::iswalpha(src[i])) cmd.push_back(src[i++]);
            }
            if (cmd == L"frac" || cmd == L"dfrac" || cmd == L"tfrac") {
                std::wstring num = LatexToReadableUnicode(readGroup(i));
                std::wstring den = LatexToReadableUnicode(readGroup(i));
                out += L"(" + num + L")/(" + den + L")";
            } else if (cmd == L"sqrt") {
                std::wstring body = LatexToReadableUnicode(readGroup(i));
                out += L"\u221A(" + body + L")";
            } else if (cmd == L"text" || cmd == L"mathrm" || cmd == L"mathbf" || cmd == L"operatorname") {
                out += readGroup(i);
            } else if (cmd == L"mathbb") {
                out += MapBlackboardBold(readGroup(i));
            } else if (cmd == L"int")   { out += L"\u222B"; }
            else if (cmd == L"sum")     { out += L"\u2211"; }
            else if (cmd == L"prod")    { out += L"\u220F"; }
            else if (cmd == L"left" || cmd == L"right" || cmd == L"limits" || cmd == L"nolimits") {
                // skip
            } else if (cmd == L"," || cmd == L";" || cmd == L":" || cmd == L" " || cmd == L"quad" || cmd == L"qquad") {
                out.push_back(L' ');
            } else if (cmd == L"!") {
                // skip
            } else if (IsStandardMathFunction(cmd) || cmd == L"lim") {
                out += cmd;
            } else if (auto it = syms.find(cmd); it != syms.end()) {
                out += it->second;
            } else {
                out += cmd;
            }
            continue;
        }
        if (c == L'^' || c == L'_') {
            ++i;
            std::wstring g = LatexToReadableUnicode(readGroup(i));
            bool allMapped = !g.empty();
            std::wstring mapped;
            for (wchar_t gc : g) {
                wchar_t m = (c == L'^') ? toSup(gc) : toSub(gc);
                if (!m) { allMapped = false; break; }
                mapped.push_back(m);
            }
            if (allMapped) out += mapped;
            else out += (c == L'^' ? L"^(" : L"_(") + g + L")";
            continue;
        }
        if (c == L'{' || c == L'}') { ++i; continue; }
        if (c == L'-') { out.push_back(L'\u2212'); ++i; continue; }
        out.push_back(c);
        ++i;
    }
    return out;
}

} // namespace

// ============================================================================
// 7. RichMathDocument Implementation
// ============================================================================

struct RichMathDocument::Impl {
    std::shared_ptr<RichRenderEnv> env = std::make_shared<RichRenderEnv>();
    std::vector<DocBlock> blocks;
    float widthPx = 400.0f;
    float baseFontPx = 16.0f;
    float dpiScale = 1.0f;
};

RichMathDocument::RichMathDocument() : impl_(std::make_unique<Impl>()) {}
RichMathDocument::~RichMathDocument() = default;

void RichMathDocument::Clear() {
    if (impl_) {
        impl_->blocks.clear();
    }
    totalHeight_ = 0.0f;
}

float RichMathDocument::Layout(IDWriteFactory* dwriteFactory,
                               const std::wstring& markdownText,
                               float widthPx,
                               float baseFontPt,
                               float dpiScale,
                               const RichMathTheme& theme) {
    impl_->blocks.clear();
    impl_->widthPx = std::max(140.0f, widthPx);
    impl_->dpiScale = std::max(0.75f, dpiScale);
    impl_->baseFontPx = baseFontPt * impl_->dpiScale;
    impl_->env->theme = theme;
    impl_->env->dpiScale = impl_->dpiScale;
    totalHeight_ = 0.0f;

    if (!dwriteFactory) return 0.0f;

    FormatCache fc;
    fc.factory = dwriteFactory;

    const float s = impl_->dpiScale;
    const float basePx = impl_->baseFontPx;
    const float docW = impl_->widthPx;
    const auto lines = SplitLines(markdownText);

    float curY = 0.0f;
    auto addGap = [&](float g) {
        if (!impl_->blocks.empty()) curY += g;
    };

    size_t i = 0;
    while (i < lines.size()) {
        const std::wstring trimmed = TrimView(lines[i]);
        if (trimmed.empty()) {
            ++i;
            continue;
        }

        // 1. Fenced code block ```
        if (trimmed.starts_with(L"```")) {
            std::wstring lang = TrimView(trimmed.substr(3));
            ++i;
            std::wstring code;
            while (i < lines.size()) {
                if (TrimView(lines[i]).starts_with(L"```")) {
                    ++i;
                    break;
                }
                if (!code.empty()) code.push_back(L'\n');
                code += lines[i++];
            }
            if (code.empty()) code = L" ";

            addGap(8.0f * s);
            DocBlock blk;
            blk.kind = DocBlock::Kind::CodeBlock;
            blk.badgeText = lang;
            blk.y = curY;

            const float padX = 12.0f * s;
            const float padTop = lang.empty() ? (10.0f * s) : (26.0f * s);
            const float padBot = 10.0f * s;
            const float codeSz = std::max(11.0f * s, basePx * 0.86f);
            ComPtr<IDWriteTextFormat> cfmt;
            if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                    L"Consolas", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL,
                    DWRITE_FONT_STRETCH_NORMAL, codeSz, L"zh-CN", &cfmt))) {
                cfmt->SetWordWrapping(DWRITE_WORD_WRAPPING_WRAP);
                cfmt->SetLineSpacing(DWRITE_LINE_SPACING_METHOD_PROPORTIONAL, 1.38f, 1.05f);
                dwriteFactory->CreateTextLayout(
                    code.c_str(), static_cast<UINT32>(code.size()), cfmt.Get(),
                    std::max(80.0f, docW - padX * 2.0f), 4096.0f, &blk.rawLayout);
            }
            float codeH = 24.0f * s;
            if (blk.rawLayout) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(blk.rawLayout->GetMetrics(&tm))) {
                    codeH = std::max(20.0f * s, tm.height);
                }
            }
            blk.innerX = padX;
            blk.innerY = padTop;
            blk.height = padTop + codeH + padBot;
            if (!lang.empty()) {
                ComPtr<IDWriteTextFormat> lfmt;
                if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                        L"Consolas", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL,
                        DWRITE_FONT_STRETCH_NORMAL, std::max(10.0f * s, basePx * 0.72f), L"en-US", &lfmt))) {
                    dwriteFactory->CreateTextLayout(lang.c_str(), static_cast<UINT32>(lang.size()),
                                                    lfmt.Get(), 160.0f * s, 20.0f * s, &blk.badgeLayout);
                }
            }
            curY += blk.height;
            impl_->blocks.push_back(std::move(blk));
            continue;
        }

        // 2. Display Math block: $$ ... $$ or \[ ... \]
        if (trimmed.starts_with(L"$$") || trimmed.starts_with(L"\\[")) {
            const bool isDollar = trimmed.starts_with(L"$$");
            const std::wstring closeTok = isDollar ? L"$$" : L"\\]";
            std::wstring latex;

            const std::wstring afterOpen = TrimView(trimmed.substr(2));
            size_t sameLineClose = afterOpen.rfind(closeTok);
            if (!afterOpen.empty() && sameLineClose != std::wstring::npos &&
                sameLineClose == afterOpen.size() - 2) {
                latex = TrimView(afterOpen.substr(0, sameLineClose));
                ++i;
            } else {
                if (!afterOpen.empty()) latex = afterOpen;
                ++i;
                while (i < lines.size()) {
                    std::wstring lt = TrimView(lines[i]);
                    size_t cp = lt.find(closeTok);
                    if (cp != std::wstring::npos) {
                        std::wstring before = TrimView(lt.substr(0, cp));
                        if (!before.empty()) {
                            if (!latex.empty()) latex += L" ";
                            latex += before;
                        }
                        ++i;
                        break;
                    }
                    if (!lt.empty()) {
                        if (!latex.empty()) latex += L" ";
                        latex += lt;
                    }
                    ++i;
                }
            }

            if (!latex.empty()) {
                addGap(8.0f * s);
                DocBlock blk;
                blk.kind = DocBlock::Kind::DisplayMath;
                blk.y = curY;

                const float mathSz = basePx * 1.12f;
                LatexParser parser(latex);
                auto ast = parser.ParseAll();
                blk.mathBox = LayoutMathNode(fc, ast.get(), mathSz, true);

                const float padX = 14.0f * s;
                const float padY = 12.0f * s;
                const float availW = std::max(80.0f, docW - padX * 2.0f);
                blk.mathScale = 1.0f;
                if (blk.mathBox && blk.mathBox->width > availW && blk.mathBox->width > 1.0f) {
                    blk.mathScale = std::clamp(availW / blk.mathBox->width, 0.62f, 1.0f);
                }
                const float boxW = blk.mathBox ? (blk.mathBox->width * blk.mathScale) : 0.0f;
                const float boxH = blk.mathBox ? ((blk.mathBox->ascent + blk.mathBox->descent) * blk.mathScale) : (24.0f * s);
                blk.innerX = std::max(padX, (docW - boxW) * 0.5f);
                blk.innerY = padY;
                blk.height = padY * 2.0f + boxH;
                curY += blk.height;
                impl_->blocks.push_back(std::move(blk));
            }
            continue;
        }

        // 3. Horizontal rule ---
        if (IsDividerLine(trimmed)) {
            addGap(8.0f * s);
            DocBlock blk;
            blk.kind = DocBlock::Kind::Divider;
            blk.y = curY;
            blk.height = 10.0f * s;
            curY += blk.height;
            impl_->blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // 4. Headings # / ## / ###
        if (trimmed[0] == L'#') {
            int lvl = 0;
            while (lvl < 4 && static_cast<size_t>(lvl) < trimmed.size() && trimmed[lvl] == L'#') ++lvl;
            if (static_cast<size_t>(lvl) < trimmed.size() && trimmed[lvl] == L' ') {
                const std::wstring hText = TrimView(trimmed.substr(lvl + 1));
                addGap(impl_->blocks.empty() ? 0.0f : (13.0f * s));

                DocBlock blk;
                blk.kind = DocBlock::Kind::Heading;
                blk.level = std::clamp(lvl, 1, 3);
                blk.y = curY;

                const float scale = (blk.level == 1) ? 1.20f : (blk.level == 2 ? 1.12f : 1.05f);
                const float leftBarOff = (blk.level >= 2) ? (10.0f * s) : 0.0f;
                blk.innerX = leftBarOff;
                blk.innerY = 0.0f;
                blk.richText = BuildRichParagraphLayout(
                    dwriteFactory, fc, impl_->env, hText,
                    docW - leftBarOff, basePx * scale, DWRITE_FONT_WEIGHT_BOLD, 1.32f);
                blk.height = blk.richText.height + (blk.level == 1 ? 6.0f * s : 2.0f * s);
                curY += blk.height;
                impl_->blocks.push_back(std::move(blk));
                ++i;
                continue;
            }
        }

        // 5. Blockquote > ...
        if (trimmed[0] == L'>') {
            std::wstring qText;
            while (i < lines.size()) {
                std::wstring lt = TrimView(lines[i]);
                if (lt.empty() || lt[0] != L'>') break;
                std::wstring content = TrimView(lt.substr(1));
                if (!qText.empty()) qText.push_back(L'\n');
                qText += content;
                ++i;
            }
            addGap(8.0f * s);
            DocBlock blk;
            blk.kind = DocBlock::Kind::Blockquote;
            blk.y = curY;
            const float padL = 16.0f * s;
            const float padR = 12.0f * s;
            const float padY = 10.0f * s;
            blk.innerX = padL;
            blk.innerY = padY;
            blk.richText = BuildRichParagraphLayout(
                dwriteFactory, fc, impl_->env, qText,
                docW - padL - padR, basePx, DWRITE_FONT_WEIGHT_NORMAL, 1.46f);
            blk.height = blk.richText.height + padY * 2.0f;
            curY += blk.height;
            impl_->blocks.push_back(std::move(blk));
            continue;
        }

        // 6. Bullet List Item (- / * / •)
        if ((trimmed.starts_with(L"- ") || trimmed.starts_with(L"* ") || trimmed.starts_with(L"\u2022 ")) &&
            trimmed.size() > 2) {
            const std::wstring itemText = TrimView(trimmed.substr(2));
            addGap(5.0f * s);
            DocBlock blk;
            blk.kind = DocBlock::Kind::BulletItem;
            blk.y = curY;
            const float indent = 18.0f * s;
            blk.innerX = indent;
            blk.innerY = 0.0f;
            blk.richText = BuildRichParagraphLayout(
                dwriteFactory, fc, impl_->env, itemText,
                docW - indent, basePx, DWRITE_FONT_WEIGHT_NORMAL, 1.46f);
            blk.height = blk.richText.height;
            curY += blk.height;
            impl_->blocks.push_back(std::move(blk));
            ++i;
            continue;
        }

        // 7. Ordered List Item (1. / 2. / 1、)
        {
            std::wstring numBadge, rest;
            if (ParseOrderedPrefix(trimmed, numBadge, rest)) {
                addGap(6.0f * s);
                DocBlock blk;
                blk.kind = DocBlock::Kind::OrderedItem;
                blk.badgeText = numBadge;
                blk.y = curY;
                const float indent = 26.0f * s;
                blk.innerX = indent;
                blk.innerY = 0.0f;
                blk.richText = BuildRichParagraphLayout(
                    dwriteFactory, fc, impl_->env, rest,
                    docW - indent, basePx, DWRITE_FONT_WEIGHT_NORMAL, 1.46f);
                blk.height = blk.richText.height;
                {
                    ComPtr<IDWriteTextFormat> nfmt;
                    if (SUCCEEDED(dwriteFactory->CreateTextFormat(
                            L"Consolas", nullptr, DWRITE_FONT_WEIGHT_BOLD, DWRITE_FONT_STYLE_NORMAL,
                            DWRITE_FONT_STRETCH_NORMAL, std::max(10.0f * s, basePx * 0.74f), L"en-US", &nfmt))) {
                        nfmt->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                        nfmt->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
                        dwriteFactory->CreateTextLayout(numBadge.c_str(), static_cast<UINT32>(numBadge.size()),
                                                        nfmt.Get(), 18.0f * s, 18.0f * s, &blk.badgeLayout);
                    }
                }
                curY += blk.height;
                impl_->blocks.push_back(std::move(blk));
                ++i;
                continue;
            }
        }

        // 8. Standard Paragraph (merge consecutive plain lines unless next line starts a new block)
        std::wstring para = trimmed;
        ++i;
        while (i < lines.size()) {
            std::wstring nxt = TrimView(lines[i]);
            if (nxt.empty() || nxt.starts_with(L"#") || nxt.starts_with(L">") ||
                nxt.starts_with(L"$$") || nxt.starts_with(L"\\[") || nxt.starts_with(L"```") ||
                nxt.starts_with(L"- ") || nxt.starts_with(L"* ") || nxt.starts_with(L"\u2022 ") ||
                IsDividerLine(nxt)) {
                break;
            }
            std::wstring dummyN, dummyR;
            if (ParseOrderedPrefix(nxt, dummyN, dummyR)) break;
            para.push_back(L'\n');
            para += nxt;
            ++i;
        }

        addGap(7.0f * s);
        DocBlock blk;
        blk.kind = DocBlock::Kind::Paragraph;
        blk.y = curY;
        blk.innerX = 0.0f;
        blk.innerY = 0.0f;
        blk.richText = BuildRichParagraphLayout(
            dwriteFactory, fc, impl_->env, para,
            docW, basePx, DWRITE_FONT_WEIGHT_NORMAL, 1.48f);
        blk.height = blk.richText.height;
        curY += blk.height;
        impl_->blocks.push_back(std::move(blk));
    }

    totalHeight_ = std::max(28.0f * s, curY + 4.0f * s);
    return totalHeight_;
}

void RichMathDocument::Draw(ID2D1RenderTarget* rt,
                            ID2D1SolidColorBrush* brush,
                            float originX,
                            float originY,
                            float clipTop,
                            float clipBottom,
                            const RichMathTheme& theme) {
    if (!rt || !brush || !impl_) return;

    impl_->env->rt = rt;
    impl_->env->brush = brush;
    impl_->env->theme = theme;

    const float s = impl_->dpiScale;
    const float docW = impl_->widthPx;
    const bool isLight = theme.isLight;

    auto drawCodeSpans = [&](const RichTextBlock& rtb, float baseX, float baseY) {
        if (rtb.codeSpans.empty()) return;
        brush->SetColor(HexColor(theme.accentPrimary, isLight ? 0.13f : 0.16f));
        for (const auto& cs : rtb.codeSpans) {
            D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(
                D2D1::RectF(baseX + cs.rect.left, baseY + cs.rect.top,
                            baseX + cs.rect.right, baseY + cs.rect.bottom),
                4.0f * s, 4.0f * s);
            rt->FillRoundedRectangle(rr, brush);
        }
    };

    for (const auto& blk : impl_->blocks) {
        const float top = originY + blk.y;
        const float bot = top + blk.height;
        if (bot < clipTop - 16.0f || top > clipBottom + 16.0f) continue;

        switch (blk.kind) {
        case DocBlock::Kind::Heading: {
            if (blk.level >= 2) {
                const float barH = std::max(14.0f * s, blk.richText.height - 4.0f * s);
                D2D1_ROUNDED_RECT bar = D2D1::RoundedRect(
                    D2D1::RectF(originX, top + 2.0f * s, originX + 3.5f * s, top + 2.0f * s + barH),
                    1.8f * s, 1.8f * s);
                brush->SetColor(HexColor(blk.level == 2 ? theme.accentPrimary : theme.accentSecond, 0.95f));
                rt->FillRoundedRectangle(bar, brush);
            }
            if (blk.richText.layout) {
                drawCodeSpans(blk.richText, originX + blk.innerX, top + blk.innerY);
                brush->SetColor(HexColor(theme.textHeading, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.richText.layout.Get(), brush);
            }
            if (blk.level == 1) {
                brush->SetColor(HexColor(theme.borderRgb, isLight ? 0.14f : 0.12f));
                rt->DrawLine(D2D1::Point2F(originX, bot - 1.0f), D2D1::Point2F(originX + docW, bot - 1.0f),
                             brush, 1.0f);
            }
            break;
        }

        case DocBlock::Kind::Paragraph: {
            if (blk.richText.layout) {
                drawCodeSpans(blk.richText, originX + blk.innerX, top + blk.innerY);
                brush->SetColor(HexColor(theme.textPrimary, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.richText.layout.Get(), brush);
            }
            break;
        }

        case DocBlock::Kind::BulletItem: {
            const float dotR = 2.7f * s;
            const float dotX = originX + 7.0f * s;
            const float dotY = top + impl_->baseFontPx * 0.72f;
            brush->SetColor(HexColor(theme.accentPrimary, 0.92f));
            rt->FillEllipse(D2D1::Ellipse(D2D1::Point2F(dotX, dotY), dotR, dotR), brush);
            if (blk.richText.layout) {
                drawCodeSpans(blk.richText, originX + blk.innerX, top + blk.innerY);
                brush->SetColor(HexColor(theme.textPrimary, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.richText.layout.Get(), brush);
            }
            break;
        }

        case DocBlock::Kind::OrderedItem: {
            const float pillSz = 18.0f * s;
            const float py = top + std::max(2.0f * s, (impl_->baseFontPx * 1.46f - pillSz) * 0.5f + 1.5f * s);
            D2D1_ROUNDED_RECT pr = D2D1::RoundedRect(
                D2D1::RectF(originX, py, originX + pillSz, py + pillSz), 5.0f * s, 5.0f * s);
            brush->SetColor(HexColor(theme.accentSecond, isLight ? 0.16f : 0.22f));
            rt->FillRoundedRectangle(pr, brush);
            brush->SetColor(HexColor(theme.accentSecond, isLight ? 0.55f : 0.45f));
            rt->DrawRoundedRectangle(pr, brush, 1.0f);
            if (blk.badgeLayout) {
                brush->SetColor(HexColor(isLight ? theme.accentSecond : 0xE9D5FFu, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX, py), blk.badgeLayout.Get(), brush);
            }
            if (blk.richText.layout) {
                drawCodeSpans(blk.richText, originX + blk.innerX, top + blk.innerY);
                brush->SetColor(HexColor(theme.textPrimary, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.richText.layout.Get(), brush);
            }
            break;
        }

        case DocBlock::Kind::Blockquote: {
            D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
                D2D1::RectF(originX, top, originX + docW, bot), 8.0f * s, 8.0f * s);
            brush->SetColor(HexColor(theme.accentSuccess, isLight ? 0.10f : 0.12f));
            rt->FillRoundedRectangle(card, brush);
            brush->SetColor(HexColor(theme.accentSuccess, isLight ? 0.32f : 0.26f));
            rt->DrawRoundedRectangle(card, brush, 1.0f);

            D2D1_ROUNDED_RECT stripe = D2D1::RoundedRect(
                D2D1::RectF(originX + 1.0f, top + 4.0f * s, originX + 4.5f * s, bot - 4.0f * s),
                2.0f * s, 2.0f * s);
            brush->SetColor(HexColor(theme.accentSuccess, 0.95f));
            rt->FillRoundedRectangle(stripe, brush);

            if (blk.richText.layout) {
                drawCodeSpans(blk.richText, originX + blk.innerX, top + blk.innerY);
                brush->SetColor(HexColor(theme.textHeading, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.richText.layout.Get(), brush);
            }
            break;
        }

        case DocBlock::Kind::DisplayMath: {
            D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
                D2D1::RectF(originX, top, originX + docW, bot), 9.0f * s, 9.0f * s);
            brush->SetColor(HexColor(theme.cardBg, isLight ? 0.92f : 0.85f));
            rt->FillRoundedRectangle(card, brush);
            brush->SetColor(HexColor(theme.accentPrimary, isLight ? 0.28f : 0.22f));
            rt->DrawRoundedRectangle(card, brush, 1.0f);

            D2D1_ROUNDED_RECT accentBar = D2D1::RoundedRect(
                D2D1::RectF(originX + 1.0f, top + 6.0f * s, originX + 3.8f * s, bot - 6.0f * s),
                1.5f * s, 1.5f * s);
            brush->SetColor(HexColor(theme.accentPrimary, 0.78f));
            rt->FillRoundedRectangle(accentBar, brush);

            if (blk.mathBox) {
                brush->SetColor(HexColor(theme.mathColor, 1.0f));
                const float drawX = originX + blk.innerX;
                const float drawTop = top + blk.innerY;
                if (blk.mathScale < 0.995f) {
                    D2D1_MATRIX_3X2_F prev{};
                    rt->GetTransform(&prev);
                    D2D1_MATRIX_3X2_F xf =
                        D2D1::Matrix3x2F::Scale(blk.mathScale, blk.mathScale,
                                                D2D1::Point2F(drawX, drawTop)) * prev;
                    rt->SetTransform(xf);
                    blk.mathBox->Draw(rt, brush, drawX, drawTop + blk.mathBox->ascent);
                    rt->SetTransform(prev);
                } else {
                    blk.mathBox->Draw(rt, brush, drawX, drawTop + blk.mathBox->ascent);
                }
            }
            break;
        }

        case DocBlock::Kind::CodeBlock: {
            D2D1_ROUNDED_RECT card = D2D1::RoundedRect(
                D2D1::RectF(originX, top, originX + docW, bot), 8.0f * s, 8.0f * s);
            brush->SetColor(HexColor(theme.codeBg, 0.96f));
            rt->FillRoundedRectangle(card, brush);
            brush->SetColor(HexColor(theme.borderRgb, isLight ? 0.14f : 0.10f));
            rt->DrawRoundedRectangle(card, brush, 1.0f);
            if (blk.badgeLayout) {
                brush->SetColor(HexColor(theme.textMuted, 0.90f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + 6.0f * s),
                                   blk.badgeLayout.Get(), brush);
            }
            if (blk.rawLayout) {
                brush->SetColor(HexColor(theme.codeColor, 1.0f));
                rt->DrawTextLayout(D2D1::Point2F(originX + blk.innerX, top + blk.innerY),
                                   blk.rawLayout.Get(), brush);
            }
            break;
        }

        case DocBlock::Kind::Divider: {
            const float ly = top + blk.height * 0.5f;
            brush->SetColor(HexColor(theme.borderRgb, isLight ? 0.16f : 0.12f));
            rt->DrawLine(D2D1::Point2F(originX, ly), D2D1::Point2F(originX + docW, ly), brush, 1.0f);
            break;
        }
        }
    }

    impl_->env->rt = nullptr;
    impl_->env->brush = nullptr;
}

std::wstring RichMathDocument::ToReadablePlainText(const std::wstring& markdownText) {
    const auto lines = SplitLines(markdownText);
    std::wstring out;
    out.reserve(markdownText.size());

    auto cleanInline = [](std::wstring_view raw) -> std::wstring {
        std::wstring s;
        s.reserve(raw.size());
        size_t i = 0;
        while (i < raw.size()) {
            if (raw[i] == L'\\' && i + 1 < raw.size() && raw[i + 1] == L'(') {
                size_t c = raw.find(L"\\)", i + 2);
                if (c != std::wstring_view::npos) {
                    s += LatexToReadableUnicode(raw.substr(i + 2, c - (i + 2)));
                    i = c + 2;
                    continue;
                }
            }
            if (raw[i] == L'$' && !(i + 1 < raw.size() && raw[i + 1] == L'$')) {
                size_t c = 0;
                if (FindClosingDollar(raw, i, c)) {
                    s += LatexToReadableUnicode(raw.substr(i + 1, c - (i + 1)));
                    i = c + 1;
                    continue;
                }
            }
            if (raw[i] == L'*' && i + 1 < raw.size() && raw[i + 1] == L'*') {
                i += 2;
                continue;
            }
            if (raw[i] == L'`') {
                ++i;
                continue;
            }
            s.push_back(raw[i++]);
        }
        return s;
    };

    bool inMath = false;
    std::wstring mathBuf;
    for (size_t i = 0; i < lines.size(); ++i) {
        std::wstring t = TrimView(lines[i]);
        if (inMath) {
            size_t cp = t.find(L"$$");
            if (cp == std::wstring::npos) cp = t.find(L"\\]");
            if (cp != std::wstring::npos) {
                if (cp > 0) mathBuf += L" " + t.substr(0, cp);
                if (!out.empty()) out += L"\r\n";
                out += L"  " + LatexToReadableUnicode(mathBuf);
                mathBuf.clear();
                inMath = false;
            } else {
                mathBuf += L" " + t;
            }
            continue;
        }
        if (t.starts_with(L"$$") || t.starts_with(L"\\[")) {
            std::wstring closeTok = t.starts_with(L"$$") ? L"$$" : L"\\]";
            std::wstring rest = TrimView(t.substr(2));
            size_t cp = rest.rfind(closeTok);
            if (!rest.empty() && cp != std::wstring::npos && cp == rest.size() - 2) {
                if (!out.empty()) out += L"\r\n";
                out += L"  " + LatexToReadableUnicode(rest.substr(0, cp));
            } else {
                inMath = true;
                mathBuf = rest;
            }
            continue;
        }
        if (t.starts_with(L"```")) continue;
        if (IsDividerLine(t)) {
            if (!out.empty()) out += L"\r\n";
            out += L"──────────";
            continue;
        }
        if (!t.empty() && t[0] == L'#') {
            size_t k = 0;
            while (k < t.size() && t[k] == L'#') ++k;
            while (k < t.size() && t[k] == L' ') ++k;
            t = L"【" + t.substr(k) + L"】";
        } else if (!t.empty() && t[0] == L'>') {
            t = TrimView(t.substr(1));
        } else if (t.starts_with(L"- ") || t.starts_with(L"* ")) {
            t = L"• " + t.substr(2);
        }
        if (!out.empty()) out += L"\r\n";
        out += cleanInline(t);
    }
    return out;
}

} // namespace silk::snap
