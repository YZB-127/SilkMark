#include "ai_workflow.h"
#include "smart_clicker.h"

#include <winhttp.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <map>
#include <variant>

#pragma comment(lib, "winhttp.lib")

namespace silk::clicker {

namespace {

std::wstring TrimW(std::wstring s) {
    auto isSp = [](wchar_t c) { return std::iswspace(c) || c == 0x3000; };
    while (!s.empty() && isSp(s.front())) s.erase(s.begin());
    while (!s.empty() && isSp(s.back())) s.pop_back();
    return s;
}

std::string JsonEscapeUtf8(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b"; break;
        case '\f': out += "\\f"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20) {
                char buf[8]{};
                snprintf(buf, sizeof(buf), "\\u%04x", c);
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

std::wstring JsonEscapeW(const std::wstring& s) {
    return silk::snap::Utf8ToWide(JsonEscapeUtf8(silk::snap::WideToUtf8(s)));
}

// ---------------------------------------------------------------------------
// Minimal zero-dependency JSON DOM parser (UTF-8)
// ---------------------------------------------------------------------------
struct JVal;
using JArr = std::vector<JVal>;
using JObj = std::map<std::string, JVal>;

struct JVal {
    std::variant<std::nullptr_t, bool, double, std::string, JArr, JObj> v{nullptr};

    bool IsObj() const { return std::holds_alternative<JObj>(v); }
    bool IsArr() const { return std::holds_alternative<JArr>(v); }
    bool IsStr() const { return std::holds_alternative<std::string>(v); }
    bool IsNum() const { return std::holds_alternative<double>(v); }
    bool IsBool() const { return std::holds_alternative<bool>(v); }

    const JObj* AsObj() const { return std::get_if<JObj>(&v); }
    const JArr* AsArr() const { return std::get_if<JArr>(&v); }

    std::string GetStr(const std::string& def = "") const {
        if (auto* s = std::get_if<std::string>(&v)) return *s;
        return def;
    }
    double GetNum(double def = 0.0) const {
        if (auto* d = std::get_if<double>(&v)) return *d;
        return def;
    }
    bool GetBool(bool def = false) const {
        if (auto* b = std::get_if<bool>(&v)) return *b;
        return def;
    }
    const JVal* Field(const std::string& k) const {
        if (auto* o = AsObj()) {
            auto it = o->find(k);
            if (it != o->end()) return &it->second;
        }
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    bool Parse(JVal& out, std::string& err) {
        SkipWs();
        if (!ParseVal(out, err)) return false;
        SkipWs();
        return true;
    }

private:
    void SkipWs() {
        while (pos_ < s_.size() &&
               (s_[pos_] == ' ' || s_[pos_] == '\t' || s_[pos_] == '\r' || s_[pos_] == '\n')) {
            ++pos_;
        }
    }

    static void AppendUtf8(std::string& dst, uint32_t cp) {
        if (cp < 0x80) {
            dst.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            dst.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            dst.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            dst.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            dst.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }

    bool ParseHex4(uint32_t& out) {
        if (pos_ + 4 > s_.size()) return false;
        uint32_t v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = s_[pos_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        out = v;
        return true;
    }

    bool ParseString(std::string& out, std::string& err) {
        if (pos_ >= s_.size() || s_[pos_] != '"') {
            err = "Expected '\"'";
            return false;
        }
        ++pos_;
        out.clear();
        while (pos_ < s_.size()) {
            char c = s_[pos_++];
            if (c == '"') return true;
            if (c == '\\') {
                if (pos_ >= s_.size()) { err = "Unterminated escape"; return false; }
                char e = s_[pos_++];
                switch (e) {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u': {
                    uint32_t u1 = 0;
                    if (!ParseHex4(u1)) { err = "Bad \\u escape"; return false; }
                    if (u1 >= 0xD800 && u1 <= 0xDBFF && pos_ + 2 <= s_.size() &&
                        s_[pos_] == '\\' && s_[pos_ + 1] == 'u') {
                        pos_ += 2;
                        uint32_t u2 = 0;
                        if (!ParseHex4(u2)) { err = "Bad surrogate"; return false; }
                        uint32_t cp = 0x10000 + (((u1 - 0xD800) << 10) | (u2 - 0xDC00));
                        AppendUtf8(out, cp);
                    } else {
                        AppendUtf8(out, u1);
                    }
                    break;
                }
                default:
                    out.push_back(e);
                    break;
                }
            } else {
                out.push_back(c);
            }
        }
        err = "Unterminated string";
        return false;
    }

    bool ParseVal(JVal& out, std::string& err) {
        SkipWs();
        if (pos_ >= s_.size()) { err = "Unexpected EOF"; return false; }
        const char c = s_[pos_];
        if (c == '"') {
            std::string str;
            if (!ParseString(str, err)) return false;
            out.v = std::move(str);
            return true;
        }
        if (c == '{') {
            ++pos_;
            JObj obj;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == '}') {
                ++pos_;
                out.v = std::move(obj);
                return true;
            }
            while (pos_ < s_.size()) {
                SkipWs();
                std::string k;
                if (!ParseString(k, err)) return false;
                SkipWs();
                if (pos_ >= s_.size() || s_[pos_] != ':') { err = "Expected ':'"; return false; }
                ++pos_;
                JVal val;
                if (!ParseVal(val, err)) return false;
                obj[std::move(k)] = std::move(val);
                SkipWs();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == '}') { ++pos_; out.v = std::move(obj); return true; }
                err = "Expected ',' or '}'";
                return false;
            }
            err = "Unterminated object";
            return false;
        }
        if (c == '[') {
            ++pos_;
            JArr arr;
            SkipWs();
            if (pos_ < s_.size() && s_[pos_] == ']') {
                ++pos_;
                out.v = std::move(arr);
                return true;
            }
            while (pos_ < s_.size()) {
                JVal elem;
                if (!ParseVal(elem, err)) return false;
                arr.push_back(std::move(elem));
                SkipWs();
                if (pos_ < s_.size() && s_[pos_] == ',') { ++pos_; continue; }
                if (pos_ < s_.size() && s_[pos_] == ']') { ++pos_; out.v = std::move(arr); return true; }
                err = "Expected ',' or ']'";
                return false;
            }
            err = "Unterminated array";
            return false;
        }
        if (s_.compare(pos_, 4, "true") == 0)  { pos_ += 4; out.v = true; return true; }
        if (s_.compare(pos_, 5, "false") == 0) { pos_ += 5; out.v = false; return true; }
        if (s_.compare(pos_, 4, "null") == 0)  { pos_ += 4; out.v = nullptr; return true; }
        if (c == '-' || (c >= '0' && c <= '9')) {
            const char* start = s_.c_str() + pos_;
            char* endPtr = nullptr;
            double d = std::strtod(start, &endPtr);
            if (endPtr == start) { err = "Bad number"; return false; }
            pos_ = static_cast<size_t>(endPtr - s_.c_str());
            out.v = d;
            return true;
        }
        err = "Unexpected character in JSON";
        return false;
    }

    const std::string& s_;
    size_t pos_ = 0;
};

// ---------------------------------------------------------------------------
// Offline Chinese NLP extraction helpers (pure C++20, zero regex locale bugs)
// ---------------------------------------------------------------------------
bool ParseNumberAfterAnyPrefix(
    const std::wstring& text,
    const std::vector<std::wstring>& prefixes,
    const std::vector<std::wstring>& suffixes,
    double& outVal
) {
    for (const auto& pre : prefixes) {
        size_t pos = 0;
        while ((pos = text.find(pre, pos)) != std::wstring::npos) {
            size_t p = pos + pre.size();
            while (p < text.size() && std::iswspace(text[p])) ++p;
            size_t numStart = p;
            bool hasDot = false;
            while (p < text.size() && (std::iswdigit(text[p]) || (text[p] == L'.' && !hasDot))) {
                if (text[p] == L'.') hasDot = true;
                ++p;
            }
            if (p > numStart) {
                size_t sp = p;
                while (sp < text.size() && std::iswspace(text[sp])) ++sp;
                bool sufOk = suffixes.empty();
                for (const auto& suf : suffixes) {
                    if (sp + suf.size() <= text.size()) {
                        bool eq = true;
                        for (size_t k = 0; k < suf.size(); ++k) {
                            if (std::towlower(text[sp + k]) != std::towlower(suf[k])) { eq = false; break; }
                        }
                        if (eq) { sufOk = true; break; }
                    }
                }
                if (sufOk) {
                    try {
                        outVal = std::stod(text.substr(numStart, p - numStart));
                        return true;
                    } catch (...) {}
                }
            }
            pos += pre.size();
        }
    }
    return false;
}

std::vector<std::wstring> ExtractQuotedTexts(const std::wstring& text) {
    static const std::pair<wchar_t, wchar_t> kPairs[] = {
        {L'「', L'」'},
        {L'『', L'』'},
        {L'“', L'”'},
        {L'"',  L'"'},
        {L'\'', L'\''},
    };
    std::vector<std::wstring> found;
    auto pushUnique = [&](std::wstring s) {
        s = TrimW(std::move(s));
        if (s.empty()) return;
        if (std::find(found.begin(), found.end(), s) == found.end()) {
            found.push_back(std::move(s));
        }
    };

    for (size_t i = 0; i < text.size(); ++i) {
        for (const auto& [op, cl] : kPairs) {
            if (text[i] == op) {
                const size_t end = text.find(cl, i + 1);
                if (end != std::wstring::npos && end > i + 1) {
                    pushUnique(text.substr(i + 1, end - i - 1));
                    i = end;
                }
                break;
            }
        }
    }
    return found;
}

std::wstring ExtractStopKeyword(const std::wstring& text) {
    static const wchar_t* kTriggers[] = {L"出现", L"看到", L"检测到"};
    for (const wchar_t* trig : kTriggers) {
        size_t pos = text.find(trig);
        if (pos == std::wstring::npos) continue;
        size_t p = pos + wcslen(trig);
        while (p < text.size() && std::iswspace(text[p])) ++p;
        if (p >= text.size()) continue;

        // Check if quoted immediately after trigger.
        static const std::pair<wchar_t, wchar_t> kPairs[] = {
            {L'「', L'」'}, {L'『', L'』'}, {L'“', L'”'}, {L'"', L'"'}, {L'\'', L'\''}
        };
        std::wstring candidate;
        size_t after = p;
        bool wasQuoted = false;
        for (const auto& [op, cl] : kPairs) {
            if (text[p] == op) {
                const size_t end = text.find(cl, p + 1);
                if (end != std::wstring::npos) {
                    candidate = TrimW(text.substr(p + 1, end - p - 1));
                    after = end + 1;
                    wasQuoted = true;
                }
                break;
            }
        }
        if (!wasQuoted) {
            const size_t stopPos = text.find(L"停止", p);
            if (stopPos != std::wstring::npos && stopPos > p && stopPos - p <= 16) {
                candidate = TrimW(text.substr(p, stopPos - p));
                while (!candidate.empty() &&
                       (candidate.back() == L'就' || candidate.back() == L'则' || candidate.back() == L'便')) {
                    candidate.pop_back();
                }
                after = stopPos;
            }
        }
        if (!candidate.empty()) {
            const size_t stopPos = text.find(L"停止", after);
            if (stopPos != std::wstring::npos && stopPos - after <= 6) {
                return candidate;
            }
        }
    }
    return {};
}

std::vector<POINT> ExtractCoords(const std::wstring& text) {
    std::vector<POINT> coords;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] != L'(' && text[i] != L'（') continue;
        size_t p = i + 1;
        while (p < text.size() && std::iswspace(text[p])) ++p;
        size_t x0 = p;
        while (p < text.size() && std::iswdigit(text[p])) ++p;
        if (p == x0 || (p - x0) > 6) continue;
        int xVal = 0;
        try { xVal = std::stoi(text.substr(x0, p - x0)); } catch (...) { continue; }
        while (p < text.size() && std::iswspace(text[p])) ++p;
        if (p >= text.size() || (text[p] != L',' && text[p] != L'，')) continue;
        ++p;
        while (p < text.size() && std::iswspace(text[p])) ++p;
        size_t y0 = p;
        while (p < text.size() && std::iswdigit(text[p])) ++p;
        if (p == y0 || (p - y0) > 6) continue;
        int yVal = 0;
        try { yVal = std::stoi(text.substr(y0, p - y0)); } catch (...) { continue; }
        while (p < text.size() && std::iswspace(text[p])) ++p;
        if (p < text.size() && (text[p] == L')' || text[p] == L'）')) {
            coords.push_back(POINT{xVal, yVal});
            i = p;
        }
    }
    return coords;
}

std::string StripMarkdownFences(std::string raw) {
    auto trimA = [](std::string s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n'))
            s.erase(s.begin());
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n'))
            s.pop_back();
        return s;
    };
    raw = trimA(std::move(raw));
    if (raw.rfind("```", 0) == 0) {
        size_t nl = raw.find('\n');
        if (nl != std::string::npos) raw.erase(0, nl + 1);
        size_t endFence = raw.rfind("```");
        if (endFence != std::string::npos) raw.erase(endFence);
        raw = trimA(std::move(raw));
    }
    return raw;
}

bool HttpPostJsonWinHttp(
    const std::wstring& fullUrl,
    const std::wstring& apiKey,
    const std::string& bodyUtf8,
    std::string& outResponse,
    std::wstring& outError
) {
    URL_COMPONENTSW uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[1024]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = 1024;
    if (!WinHttpCrackUrl(fullUrl.c_str(), static_cast<DWORD>(fullUrl.size()), 0, &uc)) {
        outError = L"API URL 格式无效";
        return false;
    }

    HINTERNET hSession = WinHttpOpen(L"SilkMark/4.0",
                                     WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                     WINHTTP_NO_PROXY_NAME,
                                     WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) { outError = L"WinHTTP 初始化失败"; return false; }

    WinHttpSetTimeouts(hSession, 8000, 10000, 15000, 22000);
    HINTERNET hConnect = WinHttpConnect(hSession, hostBuf, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        outError = L"无法连接 API 服务器";
        return false;
    }

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, L"POST", pathBuf, nullptr,
                                            WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        outError = L"创建 HTTP 请求失败";
        return false;
    }

    std::wstring headers = L"Content-Type: application/json\r\nAuthorization: Bearer " + apiKey + L"\r\n";
    BOOL ok = WinHttpSendRequest(hRequest, headers.c_str(), static_cast<DWORD>(headers.size()),
                                 const_cast<char*>(bodyUtf8.data()),
                                 static_cast<DWORD>(bodyUtf8.size()),
                                 static_cast<DWORD>(bodyUtf8.size()), 0);
    if (ok) ok = WinHttpReceiveResponse(hRequest, nullptr);

    DWORD statusCode = 0;
    DWORD scSize = sizeof(statusCode);
    if (ok) {
        WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &scSize, WINHTTP_NO_HEADER_INDEX);
        outResponse.clear();
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hRequest, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0) break;
            chunk.resize(read);
            outResponse += chunk;
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);

    if (!ok) {
        outError = L"网络请求超时或失败";
        return false;
    }
    if (statusCode < 200 || statusCode >= 300) {
        wchar_t buf[64]{};
        swprintf_s(buf, L"HTTP %lu", statusCode);
        outError = buf;
        return false;
    }
    return true;
}

} // namespace

WorkflowPlan OfflineParseInstruction(const std::wstring& prompt) {
    const std::wstring text = TrimW(prompt);
    WorkflowPlan plan{};
    plan.name = text.size() > 18 ? (text.substr(0, 18) + L"...") : (text.empty() ? L"新建流程" : text);
    plan.source = L"本地离线智能解析器";

    // Repeat count
    double repVal = 1.0;
    if (ParseNumberAfterAnyPrefix(text,
                                  {L"重复", L"循环", L"一共", L"共执行", L"执行"},
                                  {L"次", L"轮", L"遍"}, repVal)) {
        plan.repeat = std::max(1, static_cast<int>(std::lround(repVal)));
    }

    // Stop keyword
    plan.stopIfText = ExtractStopKeyword(text);

    // Humanize
    plan.humanize = (text.find(L"机械") == std::wstring::npos && text.find(L"关闭拟人") == std::wstring::npos);

    // Interval extraction
    double intervalSec = 0.8;
    double msVal = 0.0;
    double secVal = 0.0;
    if (ParseNumberAfterAnyPrefix(text, {L"每隔", L"间隔", L"等待", L"等"}, {L"毫秒", L"ms"}, msVal)) {
        intervalSec = std::max(0.05, msVal / 1000.0);
    } else if (ParseNumberAfterAnyPrefix(text, {L"每隔", L"间隔", L"等待", L"等"}, {L"秒"}, secVal)) {
        intervalSec = std::max(0.05, secVal);
    }

    // Quoted targets (excluding stop keyword)
    std::vector<std::wstring> quoted;
    for (auto& q : ExtractQuotedTexts(text)) {
        if (q != plan.stopIfText) quoted.push_back(std::move(q));
    }

    const std::vector<POINT> coords = ExtractCoords(text);
    const bool rightBtn = (text.find(L"右键") != std::wstring::npos);
    const bool dblClick = (text.find(L"双击") != std::wstring::npos);

    double cpsVal = 0.0;
    const bool hasCps = ParseNumberAfterAnyPrefix(text, {L"每秒点击", L"每秒点", L"每秒"}, {L"次"}, cpsVal) && cpsVal > 0.0;
    double burstVal = 0.0;
    const bool hasBurst = ParseNumberAfterAnyPrefix(text, {L"连点", L"连续点击", L"点击当前位置"}, {L"次"}, burstVal) && burstVal > 0.0;

    if (!quoted.empty()) {
        for (const auto& kw : quoted) {
            WorkflowStep st{};
            st.action = StepAction::ClickText;
            st.text = kw;
            st.rightButton = rightBtn;
            st.desc = L"AI 视觉识别并点击「" + kw + L"」";
            plan.steps.push_back(std::move(st));

            if (intervalSec > 0.0) {
                WorkflowStep wt{};
                wt.action = StepAction::Wait;
                wt.seconds = std::round(intervalSec * 100.0) / 100.0;
                wchar_t dbuf[64]{};
                swprintf_s(dbuf, L"等待 %.2f 秒", wt.seconds);
                wt.desc = dbuf;
                plan.steps.push_back(std::move(wt));
            }
        }
    } else if (!coords.empty()) {
        for (const auto& pt : coords) {
            WorkflowStep st{};
            st.action = StepAction::ClickPos;
            st.x = pt.x;
            st.y = pt.y;
            st.rightButton = rightBtn;
            st.doubleClick = dblClick;
            wchar_t dbuf[64]{};
            swprintf_s(dbuf, L"点击坐标 (%ld, %ld)", pt.x, pt.y);
            st.desc = dbuf;
            plan.steps.push_back(std::move(st));

            WorkflowStep wt{};
            wt.action = StepAction::Wait;
            wt.seconds = std::round(intervalSec * 100.0) / 100.0;
            swprintf_s(dbuf, L"等待 %.2f 秒", wt.seconds);
            wt.desc = dbuf;
            plan.steps.push_back(std::move(wt));
        }
    } else {
        int cnt = hasBurst ? static_cast<int>(std::lround(burstVal))
                           : (plan.repeat > 1 ? plan.repeat : 10);
        if (!hasBurst && plan.repeat > 1) {
            plan.repeat = 1;
        }
        int ivMs = hasCps ? static_cast<int>(std::lround(1000.0 / cpsVal))
                          : static_cast<int>(std::lround(intervalSec * 1000.0));
        ivMs = std::max(30, ivMs);

        WorkflowStep st{};
        st.action = StepAction::ClickHere;
        st.count = std::max(1, cnt);
        st.intervalMs = ivMs;
        st.rightButton = rightBtn;
        wchar_t dbuf[96]{};
        swprintf_s(dbuf, L"在当前位置连点 %d 次（间隔 %dms）", st.count, st.intervalMs);
        st.desc = dbuf;
        plan.steps.push_back(std::move(st));
    }

    return plan;
}

std::wstring WorkflowPlanToJson(const WorkflowPlan& plan) {
    std::wstring out;
    out.reserve(1024);
    out += L"{\n";
    out += L"  \"name\": \"" + JsonEscapeW(plan.name) + L"\",\n";
    out += L"  \"repeat\": " + std::to_wstring(std::max(1, plan.repeat)) + L",\n";
    out += L"  \"humanize\": " + std::wstring(plan.humanize ? L"true" : L"false") + L",\n";
    out += L"  \"stop_if_text\": \"" + JsonEscapeW(plan.stopIfText) + L"\",\n";
    if (!plan.source.empty()) {
        out += L"  \"_source\": \"" + JsonEscapeW(plan.source) + L"\",\n";
    }
    out += L"  \"steps\": [\n";
    for (size_t i = 0; i < plan.steps.size(); ++i) {
        const auto& s = plan.steps[i];
        out += L"    {";
        switch (s.action) {
        case StepAction::Wait: {
            wchar_t nb[32]{};
            swprintf_s(nb, L"%.2f", s.seconds);
            out += L"\"action\": \"wait\", \"seconds\": ";
            out += nb;
            break;
        }
        case StepAction::ClickText:
            out += L"\"action\": \"click_text\", \"text\": \"" + JsonEscapeW(s.text) +
                   L"\", \"button\": \"" + (s.rightButton ? L"right" : L"left") + L"\"";
            break;
        case StepAction::ClickPos:
            out += L"\"action\": \"click_pos\", \"x\": " + std::to_wstring(s.x) +
                   L", \"y\": " + std::to_wstring(s.y) +
                   L", \"button\": \"" + (s.rightButton ? L"right" : L"left") +
                   L"\", \"click_type\": \"" + (s.doubleClick ? L"double" : L"single") + L"\"";
            break;
        case StepAction::ClickHere:
            out += L"\"action\": \"click_here\", \"count\": " + std::to_wstring(s.count) +
                   L", \"interval_ms\": " + std::to_wstring(s.intervalMs) +
                   L", \"button\": \"" + (s.rightButton ? L"right" : L"left") + L"\"";
            break;
        }
        if (!s.desc.empty()) {
            out += L", \"desc\": \"" + JsonEscapeW(s.desc) + L"\"";
        }
        out += L"}";
        if (i + 1 < plan.steps.size()) out += L",";
        out += L"\n";
    }
    out += L"  ]\n";
    out += L"}";
    return out;
}

bool ParseWorkflowPlanJson(const std::wstring& jsonText, WorkflowPlan& outPlan, std::wstring& outError) {
    const std::string utf8 = StripMarkdownFences(silk::snap::WideToUtf8(jsonText));
    JVal root;
    std::string perr;
    JsonParser parser(utf8);
    if (!parser.Parse(root, perr) || !root.IsObj()) {
        outError = L"JSON 解析失败: " + silk::snap::Utf8ToWide(perr);
        return false;
    }

    const JVal* stepsVal = root.Field("steps");
    if (!stepsVal || !stepsVal->IsArr() || stepsVal->AsArr()->empty()) {
        outError = L"脚本缺少有效的 steps 数组";
        return false;
    }

    WorkflowPlan p{};
    if (auto* v = root.Field("name")) p.name = silk::snap::Utf8ToWide(v->GetStr("未命名流程"));
    else p.name = L"未命名流程";
    if (auto* v = root.Field("repeat")) p.repeat = std::max(1, static_cast<int>(std::lround(v->GetNum(1.0))));
    if (auto* v = root.Field("humanize")) p.humanize = v->GetBool(true);
    if (auto* v = root.Field("stop_if_text")) p.stopIfText = silk::snap::Utf8ToWide(v->GetStr());
    if (auto* v = root.Field("_source")) p.source = silk::snap::Utf8ToWide(v->GetStr());

    for (const auto& sv : *stepsVal->AsArr()) {
        if (!sv.IsObj()) continue;
        const std::string act = sv.Field("action") ? sv.Field("action")->GetStr() : "";
        WorkflowStep st{};
        if (auto* d = sv.Field("desc")) st.desc = silk::snap::Utf8ToWide(d->GetStr());
        if (auto* b = sv.Field("button")) st.rightButton = (b->GetStr() == "right");
        if (auto* ct = sv.Field("click_type")) st.doubleClick = (ct->GetStr() == "double");

        if (act == "wait") {
            st.action = StepAction::Wait;
            st.seconds = std::max(0.05, sv.Field("seconds") ? sv.Field("seconds")->GetNum(1.0) : 1.0);
        } else if (act == "click_text") {
            st.action = StepAction::ClickText;
            st.text = sv.Field("text") ? silk::snap::Utf8ToWide(sv.Field("text")->GetStr()) : L"";
        } else if (act == "click_pos") {
            st.action = StepAction::ClickPos;
            st.x = static_cast<int>(std::lround(sv.Field("x") ? sv.Field("x")->GetNum(500.0) : 500.0));
            st.y = static_cast<int>(std::lround(sv.Field("y") ? sv.Field("y")->GetNum(500.0) : 500.0));
        } else if (act == "click_here") {
            st.action = StepAction::ClickHere;
            st.count = std::max(1, static_cast<int>(std::lround(sv.Field("count") ? sv.Field("count")->GetNum(5.0) : 5.0)));
            st.intervalMs = std::max(20, static_cast<int>(std::lround(sv.Field("interval_ms") ? sv.Field("interval_ms")->GetNum(150.0) : 150.0)));
        } else {
            continue;
        }
        p.steps.push_back(std::move(st));
    }

    if (p.steps.empty()) {
        outError = L"steps 中未包含任何受支持的动作（wait/click_text/click_pos/click_here）";
        return false;
    }

    outPlan = std::move(p);
    return true;
}

WorkflowPlan GenerateWorkflow(
    const std::wstring& prompt,
    const silk::snap::DeepSeekConfig& apiCfg,
    std::wstring& outStatusNote
) {
    if (!apiCfg.apiKey.empty()) {
        static const wchar_t* kSysPrompt =
            L"你是 SilkMark 智点 AI 的自动化流程规划专家。"
            L"请把用户的中文自然语言指令严格转换为一个 JSON 对象，不要输出任何额外说明或 Markdown 代码块。\n"
            L"JSON 结构：\n"
            L"{\"name\":\"任务名称\",\"repeat\":1,\"humanize\":true,\"stop_if_text\":\"\",\"steps\":["
            L"{\"action\":\"wait\",\"seconds\":1.0,\"desc\":\"等待1秒\"},"
            L"{\"action\":\"click_text\",\"text\":\"目标文字\",\"button\":\"left\",\"desc\":\"查找并点击文字\"},"
            L"{\"action\":\"click_pos\",\"x\":500,\"y\":500,\"button\":\"left\",\"click_type\":\"single\",\"desc\":\"点击指定坐标\"},"
            L"{\"action\":\"click_here\",\"count\":5,\"interval_ms\":200,\"button\":\"left\",\"desc\":\"当前位置连点\"}"
            L"]}\n"
            L"规则：action 只能是 wait/click_text/click_pos/click_here；出现重复N次设repeat为N；出现XX就停止设stop_if_text为XX。";

        std::wstring base = apiCfg.baseUrl.empty() ? L"https://api.deepseek.com" : apiCfg.baseUrl;
        while (!base.empty() && base.back() == L'/') base.pop_back();
        std::wstring endpoint = base;
        if (endpoint.find(L"/chat/completions") == std::wstring::npos) {
            if (endpoint.size() >= 3 && endpoint.substr(endpoint.size() - 3) == L"/v1") {
                endpoint += L"/chat/completions";
            } else {
                endpoint += L"/v1/chat/completions";
            }
        }
        const std::wstring model = apiCfg.model.empty() ? L"deepseek-flash" : apiCfg.model;

        std::string reqBody;
        reqBody.reserve(2048);
        reqBody += "{\"model\":\"" + JsonEscapeUtf8(silk::snap::WideToUtf8(model)) + "\",";
        reqBody += "\"temperature\":0.2,\"stream\":false,\"messages\":[";
        reqBody += "{\"role\":\"system\",\"content\":\"" + JsonEscapeUtf8(silk::snap::WideToUtf8(kSysPrompt)) + "\"},";
        reqBody += "{\"role\":\"user\",\"content\":\"" + JsonEscapeUtf8(silk::snap::WideToUtf8(prompt)) + "\"}]}";

        std::string respText;
        std::wstring httpErr;
        if (HttpPostJsonWinHttp(endpoint, apiCfg.apiKey, reqBody, respText, httpErr)) {
            JVal respDom;
            std::string perr;
            JsonParser jp(respText);
            if (jp.Parse(respDom, perr)) {
                const JVal* choices = respDom.Field("choices");
                if (choices && choices->IsArr() && !choices->AsArr()->empty()) {
                    const JVal* msg = (*choices->AsArr())[0].Field("message");
                    const JVal* content = msg ? msg->Field("content") : nullptr;
                    if (content && content->IsStr()) {
                        WorkflowPlan parsed{};
                        std::wstring jErr;
                        if (ParseWorkflowPlanJson(silk::snap::Utf8ToWide(content->GetStr()), parsed, jErr)) {
                            parsed.source = L"云端大模型 (" + model + L")";
                            outStatusNote = L"已通过 " + model + L" 生成结构化流程";
                            return parsed;
                        }
                        httpErr = jErr;
                    }
                }
            } else {
                httpErr = L"响应 JSON 异常";
            }
        }

        WorkflowPlan fallback = OfflineParseInstruction(prompt);
        outStatusNote = L"云端模型调用失败（" + httpErr + L"），已自动切换至内置离线智能解析";
        return fallback;
    }

    WorkflowPlan offline = OfflineParseInstruction(prompt);
    outStatusNote = L"未配置 API Key，已使用内置离线智能解析器生成流程（点击右上角可配置 DeepSeek）";
    return offline;
}

// ---------------------------------------------------------------------------
// WorkflowExecutor
// ---------------------------------------------------------------------------
WorkflowExecutor::~WorkflowExecutor() {
    Stop(L"关闭程序");
    if (worker_.joinable()) {
        worker_.join();
    }
}

bool WorkflowExecutor::Start(const WorkflowPlan& plan, Callbacks cb) {
    if (running_.load(std::memory_order_acquire)) return false;
    if (worker_.joinable()) worker_.join();
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        cb_ = std::move(cb);
        stopReasonOverride_.clear();
    }
    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    worker_ = std::thread(&WorkflowExecutor::RunWorker, this, plan);
    return true;
}

void WorkflowExecutor::Stop(const std::wstring& reason) {
    if (!running_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (stopReasonOverride_.empty()) {
            stopReasonOverride_ = reason;
        }
    }
    stopRequested_.store(true, std::memory_order_release);
}

bool WorkflowExecutor::WaitInterruptibleMs(double ms, std::wstring& outReason) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(static_cast<int64_t>(std::max(10.0, ms)));
    while (std::chrono::steady_clock::now() < deadline) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            outReason = L"用户手动停止";
            return true;
        }
        if (IsEscapeKeyDown()) {
            outReason = L"按下 ESC 紧急急停";
            return true;
        }
        if (IsCornerFailsafeTriggered()) {
            outReason = L"触发左上角安全急停";
            return true;
        }
        const auto rem = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now()).count();
        if (rem <= 0) break;
        Sleep(static_cast<DWORD>(std::min<int64_t>(rem, 15)));
    }
    return false;
}

void WorkflowExecutor::RunWorker(WorkflowPlan plan) {
    auto emitLog = [&](const std::wstring& msg) {
        std::function<void(const std::wstring&)> fn;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            fn = cb_.onLog;
        }
        if (fn) fn(msg);
    };

    const int repeat = std::max(1, plan.repeat);
    wchar_t hdr[256]{};
    swprintf_s(hdr, L"[流程启动] %s | 共 %d 轮 | 每轮 %zu 步",
               plan.name.c_str(), repeat, plan.steps.size());
    emitLog(hdr);

    std::wstring reason = L"流程执行完毕";
    bool aborted = false;

    for (int rnd = 1; rnd <= repeat && !aborted; ++rnd) {
        if (stopRequested_.load(std::memory_order_acquire)) {
            reason = L"用户手动停止";
            break;
        }
        wchar_t rbuf[64]{};
        swprintf_s(rbuf, L"  ── 第 %d/%d 轮 ──", rnd, repeat);
        emitLog(rbuf);

        for (size_t i = 0; i < plan.steps.size() && !aborted; ++i) {
            if (stopRequested_.load(std::memory_order_acquire)) {
                reason = L"用户手动停止";
                aborted = true;
                break;
            }
            if (IsEscapeKeyDown()) {
                reason = L"按下 ESC 紧急急停";
                aborted = true;
                break;
            }
            if (IsCornerFailsafeTriggered()) {
                reason = L"触发左上角安全急停";
                aborted = true;
                break;
            }

            const auto& st = plan.steps[i];
            const int idx = static_cast<int>(i) + 1;

            if (st.action == StepAction::Wait) {
                const double sec = std::max(0.05, st.seconds);
                wchar_t lb[96]{};
                swprintf_s(lb, L"  [%d] 等待 %.2fs", idx, sec);
                emitLog(lb);
                if (WaitInterruptibleMs(sec * 1000.0, reason)) {
                    aborted = true;
                    break;
                }
            } else if (st.action == StepAction::ClickPos) {
                const POINT p = PerformClick(true, st.x, st.y, st.rightButton, st.doubleClick, plan.humanize, 3.0f);
                wchar_t lb[128]{};
                swprintf_s(lb, L"  [%d] 点击坐标 (%ld, %ld)", idx, p.x, p.y);
                emitLog(lb);
            } else if (st.action == StepAction::ClickHere) {
                const int cnt = std::max(1, st.count);
                const int ivMs = std::max(20, st.intervalMs);
                wchar_t lb[128]{};
                swprintf_s(lb, L"  [%d] 当前位置连点 %d 次 (间隔 %dms)", idx, cnt, ivMs);
                emitLog(lb);

                POINT anchor = GetCursorPosScreen();
                POINT lastSent = anchor;
                for (int c = 0; c < cnt; ++c) {
                    if (stopRequested_.load(std::memory_order_acquire)) {
                        reason = L"用户手动停止";
                        aborted = true;
                        break;
                    }
                    if (IsEscapeKeyDown()) {
                        reason = L"按下 ESC 紧急急停";
                        aborted = true;
                        break;
                    }
                    if (IsCornerFailsafeTriggered()) {
                        reason = L"触发左上角安全急停";
                        aborted = true;
                        break;
                    }
                    if (plan.humanize) {
                        const POINT cur = GetCursorPosScreen();
                        if (std::abs(cur.x - lastSent.x) > 1 || std::abs(cur.y - lastSent.y) > 1) {
                            anchor = cur;
                        }
                        lastSent = PerformClick(true, anchor.x, anchor.y, st.rightButton, false, true, 2.0f);
                    } else {
                        PerformClick(false, 0, 0, st.rightButton, false, false, 0.0f);
                    }
                    const double delayMs = ComputeNextIntervalMs(static_cast<double>(ivMs), plan.humanize);
                    if (WaitInterruptibleMs(delayMs, reason)) {
                        aborted = true;
                        break;
                    }
                }
            } else if (st.action == StepAction::ClickText) {
                wchar_t lb[256]{};
                swprintf_s(lb, L"  [%d] 离线 OCR 扫描屏幕，寻找「%s」...", idx, st.text.c_str());
                emitLog(lb);

                std::shared_ptr<VisionPreview> pv;
                std::wstring err;
                if (!vision_.ScanScreen({st.text}, false, pv, err)) {
                    emitLog(L"  [视觉错误] " + err);
                    continue;
                }
                if (!plan.stopIfText.empty()) {
                    const OcrMatch stopHit = VisionEngine::FindMatchingItem(pv->items, {plan.stopIfText});
                    if (stopHit.found) {
                        reason = L"检测到停止词「" + plan.stopIfText + L"」";
                        aborted = true;
                        break;
                    }
                }
                if (pv->match.found) {
                    const POINT p = PerformClick(
                        true, pv->match.center.x, pv->match.center.y, st.rightButton, false, plan.humanize, 4.0f);
                    swprintf_s(lb, L"  [%d] 命中「%s」→ 点击 (%ld, %ld) (%.0fms)",
                               idx, pv->match.matchedText.c_str(), p.x, p.y, pv->elapsedMs);
                    emitLog(lb);
                } else {
                    swprintf_s(lb, L"  [%d] 未找到「%s」，跳过本步 (%.0fms)",
                               idx, st.text.c_str(), pv->elapsedMs);
                    emitLog(lb);
                }
            }
        }
    }

    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (!stopReasonOverride_.empty()) {
            reason = stopReasonOverride_;
        }
    }

    running_.store(false, std::memory_order_release);
    emitLog(L"[流程结束] " + reason);

    std::function<void(const std::wstring&)> stopFn;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        stopFn = cb_.onStop;
    }
    if (stopFn) stopFn(reason);
}

} // namespace silk::clicker
