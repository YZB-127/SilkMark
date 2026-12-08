#include "deepseek_translator.h"

#include <objbase.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cstring>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")

namespace silk::snap {

using Microsoft::WRL::ComPtr;

namespace {

std::string Base64Encode(const uint8_t* data, size_t len) {
    static constexpr char kTable[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    size_t i = 0;
    while (i + 3 <= len) {
        const uint32_t v = (static_cast<uint32_t>(data[i]) << 16) |
                           (static_cast<uint32_t>(data[i + 1]) << 8) |
                           static_cast<uint32_t>(data[i + 2]);
        out.push_back(kTable[(v >> 18) & 0x3F]);
        out.push_back(kTable[(v >> 12) & 0x3F]);
        out.push_back(kTable[(v >> 6) & 0x3F]);
        out.push_back(kTable[v & 0x3F]);
        i += 3;
    }
    if (i < len) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        out.push_back(kTable[(v >> 18) & 0x3F]);
        out.push_back(kTable[(v >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? kTable[(v >> 6) & 0x3F] : '=');
        out.push_back('=');
    }
    return out;
}

std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 16);
    for (unsigned char c : s) {
        switch (c) {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\b': out += "\\b";  break;
        case '\f': out += "\\f";  break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if (c < 0x20) {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                out += buf;
            } else {
                out.push_back(static_cast<char>(c));
            }
            break;
        }
    }
    return out;
}

void AppendCodepointUtf8(std::string& out, uint32_t cp) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | ((cp >> 6) & 0x1F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | ((cp >> 12) & 0x0F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0x10FFFF) {
        out.push_back(static_cast<char>(0xF0 | ((cp >> 18) & 0x07)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool ParseHex4(const std::string& s, size_t pos, uint32_t& outVal) {
    if (pos + 4 > s.size()) return false;
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) {
        char c = s[pos + i];
        v <<= 4;
        if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
        else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
        else return false;
    }
    outVal = v;
    return true;
}

// Extracts the string value of a JSON key starting after `startPos` (e.g. "content" or "message").
// Handles full JSON string escaping including UTF-16 surrogate pairs (\uD83D\uDE00).
bool ExtractJsonStringField(const std::string& json, const char* key, size_t startPos, std::string& outUtf8) {
    const std::string pattern = std::string("\"") + key + "\"";
    size_t pos = startPos;
    while ((pos = json.find(pattern, pos)) != std::string::npos) {
        size_t i = pos + pattern.size();
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
        if (i >= json.size() || json[i] != ':') {
            pos += pattern.size();
            continue;
        }
        ++i;
        while (i < json.size() && (json[i] == ' ' || json[i] == '\t' || json[i] == '\r' || json[i] == '\n')) ++i;
        if (i >= json.size()) return false;
        if (json[i] == 'n' && json.compare(i, 4, "null") == 0) {
            return false; // null field (e.g. reasoning phase where content is null)
        }
        if (json[i] != '"') {
            pos = i;
            continue;
        }
        ++i; // skip opening quote
        outUtf8.clear();
        while (i < json.size()) {
            char c = json[i++];
            if (c == '"') {
                return true;
            }
            if (c == '\\' && i < json.size()) {
                char esc = json[i++];
                switch (esc) {
                case '"':  outUtf8.push_back('"');  break;
                case '\\': outUtf8.push_back('\\'); break;
                case '/':  outUtf8.push_back('/');  break;
                case 'b':  outUtf8.push_back('\b'); break;
                case 'f':  outUtf8.push_back('\f'); break;
                case 'n':  outUtf8.push_back('\n'); break;
                case 'r':  outUtf8.push_back('\r'); break;
                case 't':  outUtf8.push_back('\t'); break;
                case 'u': {
                    uint32_t u1 = 0;
                    if (ParseHex4(json, i, u1)) {
                        i += 4;
                        if (u1 >= 0xD800 && u1 <= 0xDBFF && i + 6 <= json.size() &&
                            json[i] == '\\' && json[i + 1] == 'u') {
                            uint32_t u2 = 0;
                            if (ParseHex4(json, i + 2, u2) && u2 >= 0xDC00 && u2 <= 0xDFFF) {
                                i += 6;
                                uint32_t cp = 0x10000 + (((u1 - 0xD800) << 10) | (u2 - 0xDC00));
                                AppendCodepointUtf8(outUtf8, cp);
                                break;
                            }
                        }
                        AppendCodepointUtf8(outUtf8, u1);
                    }
                    break;
                }
                default:
                    outUtf8.push_back(esc);
                    break;
                }
            } else {
                outUtf8.push_back(c);
            }
        }
        return false;
    }
    return false;
}

bool ExtractDeltaContent(const std::string& jsonLine, std::string& outUtf8) {
    // Prefer "delta" object in SSE chunks; fall back to "message" for non-streaming responses.
    size_t deltaPos = jsonLine.find("\"delta\"");
    if (deltaPos != std::string::npos) {
        return ExtractJsonStringField(jsonLine, "content", deltaPos, outUtf8);
    }
    size_t msgPos = jsonLine.find("\"message\"");
    if (msgPos != std::string::npos) {
        return ExtractJsonStringField(jsonLine, "content", msgPos, outUtf8);
    }
    return false;
}

bool EncodeWicInternal(IWICImagingFactory* factory,
                       const uint8_t* bgraPixels, int width, int height, int strideBytes,
                       REFGUID containerFormat, bool isJpeg, float jpegQuality,
                       std::vector<uint8_t>& outBytes) {
    ComPtr<IStream> stream;
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, &stream))) return false;

    ComPtr<IWICBitmapEncoder> encoder;
    if (FAILED(factory->CreateEncoder(containerFormat, nullptr, &encoder))) return false;
    if (FAILED(encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache))) return false;

    ComPtr<IWICBitmapFrameEncode> frame;
    ComPtr<IPropertyBag2> props;
    if (FAILED(encoder->CreateNewFrame(&frame, &props))) return false;

    if (isJpeg && props) {
        PROPBAG2 opt{};
        opt.pstrName = const_cast<LPOLESTR>(L"ImageQuality");
        VARIANT var{};
        VariantInit(&var);
        var.vt = VT_R4;
        var.fltVal = jpegQuality;
        props->Write(1, &opt, &var);
    }

    if (FAILED(frame->Initialize(props.Get()))) return false;
    if (FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height)))) return false;

    // Convert opaque BGRA32 -> BGR24 for smaller, universal PNG/JPEG output.
    std::vector<uint8_t> bgr24(static_cast<size_t>(width) * static_cast<size_t>(height) * 3);
    const size_t dstStride = static_cast<size_t>(width) * 3;
    for (int y = 0; y < height; ++y) {
        const uint8_t* srcRow = bgraPixels + static_cast<size_t>(y) * static_cast<size_t>(strideBytes);
        uint8_t* dstRow = bgr24.data() + static_cast<size_t>(y) * dstStride;
        for (int x = 0; x < width; ++x) {
            dstRow[x * 3 + 0] = srcRow[x * 4 + 0];
            dstRow[x * 3 + 1] = srcRow[x * 4 + 1];
            dstRow[x * 3 + 2] = srcRow[x * 4 + 2];
        }
    }

    WICPixelFormatGUID pixFmt = GUID_WICPixelFormat24bppBGR;
    if (FAILED(frame->SetPixelFormat(&pixFmt))) return false;
    if (FAILED(frame->WritePixels(static_cast<UINT>(height),
                                  static_cast<UINT>(dstStride),
                                  static_cast<UINT>(bgr24.size()),
                                  bgr24.data()))) {
        return false;
    }
    if (FAILED(frame->Commit())) return false;
    if (FAILED(encoder->Commit())) return false;

    HGLOBAL hMem = nullptr;
    if (FAILED(GetHGlobalFromStream(stream.Get(), &hMem)) || !hMem) return false;
    STATSTG stat{};
    if (FAILED(stream->Stat(&stat, STATFLAG_NONAME))) return false;
    const size_t size = static_cast<size_t>(stat.cbSize.QuadPart);
    const void* ptr = GlobalLock(hMem);
    if (!ptr) return false;
    outBytes.resize(size);
    std::memcpy(outBytes.data(), ptr, size);
    GlobalUnlock(hMem);
    return !outBytes.empty();
}

std::wstring BuildEndpointUrl(const std::wstring& baseUrl) {
    std::wstring url = baseUrl;
    while (!url.empty() && url.back() == L'/') url.pop_back();
    if (url.empty()) url = L"https://api.deepseek.com";
    const std::wstring suffix = L"/chat/completions";
    if (url.size() < suffix.size() || url.compare(url.size() - suffix.size(), suffix.size(), suffix) != 0) {
        url += suffix;
    }
    return url;
}

std::string BuildChatPayloadJson(const DeepSeekConfig& cfg,
                                 const std::string& b64Image,
                                 const std::string& mimeType,
                                 bool includeThinkingField,
                                 const std::wstring& userPromptOverride) {
    const std::string model = WideToUtf8(cfg.model.empty() ? L"deepseek-flash" : cfg.model);
    const std::string sysPrompt = WideToUtf8(cfg.systemPrompt.empty() ? GetDefaultSystemPrompt() : cfg.systemPrompt);
    const std::string usrPrompt = userPromptOverride.empty()
        ? std::string("请识别并翻译这张截图中的内容：")
        : WideToUtf8(userPromptOverride);

    std::string body;
    body.reserve(b64Image.size() + 1024);
    body += "{";
    body += "\"model\":\"" + JsonEscape(model) + "\",";
    body += "\"stream\":true,";
    body += "\"temperature\":0.2,";
    if (includeThinkingField) {
        body += std::string("\"thinking\":{\"type\":\"") + (cfg.enableThinking ? "enabled" : "disabled") + "\"},";
    }
    body += "\"messages\":[";
    body += "{\"role\":\"system\",\"content\":\"" + JsonEscape(sysPrompt) + "\"},";
    body += "{\"role\":\"user\",\"content\":[";
    body += "{\"type\":\"text\",\"text\":\"" + JsonEscape(usrPrompt) + "\"},";
    body += "{\"type\":\"image_url\",\"image_url\":{\"url\":\"data:" + mimeType + ";base64," + b64Image + "\",\"detail\":\"high\"}}";
    body += "]}]}";
    return body;
}

std::wstring FormatWinHttpError(DWORD err) {
    switch (err) {
    case ERROR_WINHTTP_TIMEOUT:
        return L"连接 DeepSeek API 超时，请检查网络或代理设置。";
    case ERROR_WINHTTP_NAME_NOT_RESOLVED:
        return L"无法解析 API 域名，请检查网络连接与 Base URL。";
    case ERROR_WINHTTP_CANNOT_CONNECT:
        return L"无法连接到 API 服务器，请检查网络或中转地址。";
    case ERROR_WINHTTP_SECURE_FAILURE:
        return L"HTTPS/TLS 安全连接失败，请检查系统时间或网络代理。";
    default:
        return L"网络请求失败（WinHTTP 错误码：" + std::to_wstring(err) + L"）。";
    }
}

std::wstring FormatHttpStatusError(DWORD status, const std::string& rawBody) {
    std::string apiMsg;
    ExtractJsonStringField(rawBody, "message", 0, apiMsg);
    const std::wstring detail = apiMsg.empty() ? L"" : (L"\n详情：" + Utf8ToWide(apiMsg));
    switch (status) {
    case 401:
        return L"API Key 无效或已过期（HTTP 401），请点击右上角 ⚙ 检查密钥。" + detail;
    case 402:
        return L"DeepSeek 账户余额不足（HTTP 402），请充值后重试。" + detail;
    case 404:
        return L"接口或模型不存在（HTTP 404），请检查 Base URL 与模型名称（如 deepseek-flash）。" + detail;
    case 429:
        return L"请求频率超限（HTTP 429），请稍后再试。" + detail;
    case 500:
    case 502:
    case 503:
        return L"DeepSeek 服务端暂时繁忙（HTTP " + std::to_wstring(status) + L"），请稍后重试。" + detail;
    default:
        return L"API 返回错误（HTTP " + std::to_wstring(status) + L"）。" + detail;
    }
}

} // namespace

DeepSeekTranslator::~DeepSeekTranslator() {
    Cancel();
}

bool DeepSeekTranslator::EncodeBgraToImage(const uint8_t* bgraPixels, int width, int height, int strideBytes,
                                           std::vector<uint8_t>& outBytes, std::string& outMime) {
    if (!bgraPixels || width <= 0 || height <= 0 || strideBytes < width * 4) return false;

    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool needUninit = SUCCEEDED(hrCo);

    bool ok = false;
    {
        ComPtr<IWICImagingFactory> factory;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&factory)))) {
            // Lossless PNG first for razor-sharp small English text.
            if (EncodeWicInternal(factory.Get(), bgraPixels, width, height, strideBytes,
                                  GUID_ContainerFormatPng, false, 1.0f, outBytes)) {
                outMime = "image/png";
                ok = true;
                // If PNG is very large (> 1.2 MB, e.g., huge photo area), switch to compact JPEG 0.88.
                if (outBytes.size() > 1200 * 1024) {
                    std::vector<uint8_t> jpgBytes;
                    if (EncodeWicInternal(factory.Get(), bgraPixels, width, height, strideBytes,
                                          GUID_ContainerFormatJpeg, true, 0.88f, jpgBytes) &&
                        jpgBytes.size() < outBytes.size()) {
                        outBytes.swap(jpgBytes);
                        outMime = "image/jpeg";
                    }
                }
            }
        }
    }

    if (needUninit) CoUninitialize();
    return ok;
}

void DeepSeekTranslator::RegisterActiveHandles(HINTERNET hSession, HINTERNET hConnect, HINTERNET hRequest) {
    std::lock_guard<std::mutex> lk(handleMutex_);
    activeSession_ = hSession;
    activeConnect_ = hConnect;
    activeRequest_ = hRequest;
}

void DeepSeekTranslator::ClearActiveHandles() {
    HINTERNET req = nullptr, conn = nullptr, sess = nullptr;
    {
        std::lock_guard<std::mutex> lk(handleMutex_);
        req = activeRequest_; activeRequest_ = nullptr;
        conn = activeConnect_; activeConnect_ = nullptr;
        sess = activeSession_; activeSession_ = nullptr;
    }
    if (req)  WinHttpCloseHandle(req);
    if (conn) WinHttpCloseHandle(conn);
    if (sess) WinHttpCloseHandle(sess);
}

void DeepSeekTranslator::Cancel() {
    cancelFlag_.store(true, std::memory_order_release);
    ClearActiveHandles();
    if (worker_.joinable()) {
        worker_.join();
    }
    running_.store(false, std::memory_order_release);
}

DeepSeekTranslator::HttpResult DeepSeekTranslator::ExecuteRequest(
    const DeepSeekConfig& cfg,
    const std::string& payloadJson,
    bool allowThinkingRetry,
    const Callbacks& callbacks) {

    HttpResult res{};
    const std::wstring fullUrl = BuildEndpointUrl(cfg.baseUrl);

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t hostBuf[256]{};
    wchar_t pathBuf[1024]{};
    uc.lpszHostName = hostBuf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(hostBuf));
    uc.lpszUrlPath = pathBuf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(pathBuf));

    if (!WinHttpCrackUrl(fullUrl.c_str(), static_cast<DWORD>(fullUrl.size()), 0, &uc)) {
        res.errorMsg = L"API Base URL 格式无效：" + fullUrl;
        return res;
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    const std::wstring path = (uc.dwUrlPathLength > 0)
        ? std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength)
        : L"/chat/completions";
    const bool isHttps = (uc.nScheme == INTERNET_SCHEME_HTTPS);

    HINTERNET hSession = WinHttpOpen(
        L"SilkMark/3.3",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) {
        res.errorMsg = FormatWinHttpError(GetLastError());
        return res;
    }

    // Generous receive timeout (45s) while keeping connect crisp (12s).
    WinHttpSetTimeouts(hSession, 10000, 12000, 15000, 45000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), uc.nPort, 0);
    if (!hConnect) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hSession);
        res.errorMsg = FormatWinHttpError(err);
        return res;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        L"POST",
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        isHttps ? WINHTTP_FLAG_SECURE : 0
    );
    if (!hRequest) {
        DWORD err = GetLastError();
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        res.errorMsg = FormatWinHttpError(err);
        return res;
    }

    RegisterActiveHandles(hSession, hConnect, hRequest);
    if (cancelFlag_.load(std::memory_order_acquire)) {
        ClearActiveHandles();
        return res;
    }

    const std::wstring headers =
        L"Content-Type: application/json\r\n"
        L"Accept: text/event-stream, application/json\r\n"
        L"Authorization: Bearer " + cfg.apiKey + L"\r\n";

    if (!WinHttpSendRequest(
            hRequest,
            headers.c_str(),
            static_cast<DWORD>(headers.size()),
            const_cast<char*>(payloadJson.data()),
            static_cast<DWORD>(payloadJson.size()),
            static_cast<DWORD>(payloadJson.size()),
            0)) {
        DWORD err = GetLastError();
        ClearActiveHandles();
        if (!cancelFlag_.load(std::memory_order_acquire)) {
            res.errorMsg = FormatWinHttpError(err);
        }
        return res;
    }

    if (!WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD err = GetLastError();
        ClearActiveHandles();
        if (!cancelFlag_.load(std::memory_order_acquire)) {
            res.errorMsg = FormatWinHttpError(err);
        }
        return res;
    }

    DWORD statusCode = 0;
    DWORD statusSize = sizeof(statusCode);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &statusCode, &statusSize, WINHTTP_NO_HEADER_INDEX);
    res.statusCode = statusCode;

    std::string rawAccum;
    std::string lineBuf;
    bool gotAnyDelta = false;
    bool streamDone = false;

    char chunk[4096];
    while (!cancelFlag_.load(std::memory_order_acquire) && !streamDone) {
        DWORD bytesRead = 0;
        if (!WinHttpReadData(hRequest, chunk, sizeof(chunk), &bytesRead)) {
            if (!cancelFlag_.load(std::memory_order_acquire)) {
                DWORD err = GetLastError();
                if (!gotAnyDelta) {
                    res.errorMsg = FormatWinHttpError(err);
                }
            }
            break;
        }
        if (bytesRead == 0) break;

        if (statusCode != 200) {
            if (rawAccum.size() < 16384) {
                rawAccum.append(chunk, bytesRead);
            }
            continue;
        }

        // Accumulate into line parser for real-time SSE streaming.
        lineBuf.append(chunk, bytesRead);
        if (rawAccum.size() < 65536 && !gotAnyDelta) {
            rawAccum.append(chunk, bytesRead);
        }

        size_t nl = 0;
        while ((nl = lineBuf.find('\n')) != std::string::npos) {
            std::string line = lineBuf.substr(0, nl);
            lineBuf.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();

            if (line.rfind("data:", 0) == 0) {
                std::string data = line.substr(5);
                while (!data.empty() && data.front() == ' ') data.erase(data.begin());
                if (data == "[DONE]") {
                    streamDone = true;
                    break;
                }
                std::string deltaUtf8;
                if (ExtractDeltaContent(data, deltaUtf8) && !deltaUtf8.empty()) {
                    gotAnyDelta = true;
                    if (callbacks.onDelta) {
                        callbacks.onDelta(Utf8ToWide(deltaUtf8));
                    }
                }
            }
        }
    }

    ClearActiveHandles();

    if (cancelFlag_.load(std::memory_order_acquire)) {
        return res;
    }

    if (statusCode != 200) {
        if (allowThinkingRetry && statusCode == 400 &&
            (rawAccum.find("thinking") != std::string::npos ||
             rawAccum.find("extra_body") != std::string::npos ||
             rawAccum.find("Unrecognized") != std::string::npos ||
             rawAccum.find("unknown") != std::string::npos)) {
            res.shouldRetryWithoutThinking = true;
            return res;
        }
        res.errorMsg = FormatHttpStatusError(statusCode, rawAccum);
        return res;
    }

    // Fallback: some OpenAI-compatible relays ignore stream:true and return a single JSON object.
    if (!gotAnyDelta && !rawAccum.empty()) {
        std::string fullUtf8;
        if (ExtractDeltaContent(rawAccum, fullUtf8) && !fullUtf8.empty()) {
            gotAnyDelta = true;
            if (callbacks.onDelta) {
                callbacks.onDelta(Utf8ToWide(fullUtf8));
            }
        }
    }

    if (gotAnyDelta) {
        res.ok = true;
    } else if (res.errorMsg.empty()) {
        res.errorMsg = L"模型未返回有效翻译内容，请检查所选模型是否支持视觉输入（推荐 deepseek-flash）。";
    }
    return res;
}

void DeepSeekTranslator::StartTranslateAsync(const DeepSeekConfig& cfg,
                                             std::vector<uint8_t> imageBytes,
                                             std::string mimeType,
                                             Callbacks callbacks,
                                             std::wstring userPromptOverride) {
    Cancel();
    cancelFlag_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    worker_ = std::thread([this, cfg, img = std::move(imageBytes), mime = std::move(mimeType),
                           cb = std::move(callbacks), usrPrompt = std::move(userPromptOverride)]() mutable {
        const auto t0 = std::chrono::steady_clock::now();

        if (cfg.apiKey.empty()) {
            running_.store(false, std::memory_order_release);
            if (!cancelFlag_.load(std::memory_order_acquire) && cb.onFinished) {
                cb.onFinished(false, L"尚未配置 DeepSeek API Key，请点击右上角 ⚙ 或下方按钮填写。", 0);
            }
            return;
        }

        const std::string b64 = Base64Encode(img.data(), img.size());
        // Free raw compressed image bytes immediately once base64 is built.
        img.clear();
        img.shrink_to_fit();

        std::string payload = BuildChatPayloadJson(cfg, b64, mime, true, usrPrompt);
        HttpResult res = ExecuteRequest(cfg, payload, true, cb);

        if (!cancelFlag_.load(std::memory_order_acquire) && res.shouldRetryWithoutThinking) {
            payload = BuildChatPayloadJson(cfg, b64, mime, false, usrPrompt);
            res = ExecuteRequest(cfg, payload, false, cb);
        }

        const auto elapsed = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count());

        running_.store(false, std::memory_order_release);
        if (!cancelFlag_.load(std::memory_order_acquire) && cb.onFinished) {
            cb.onFinished(res.ok, res.errorMsg, elapsed);
        }
    });
}

} // namespace silk::snap
