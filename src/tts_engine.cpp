#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "tts_engine.h"
#include "rich_math_renderer.h"

#include <winhttp.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>
#include <mferror.h>
#include <mmsystem.h>
#include <shlwapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <roapi.h>
#include <robuffer.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#pragma warning(push)
#pragma warning(disable: 4996 4201 4458)
#include <windows.foundation.h>
#include <windows.foundation.collections.h>
#include <windows.storage.streams.h>
#include <windows.media.speechsynthesis.h>
#include <sapi.h>
#pragma warning(pop)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <vector>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "mfplat.lib")
#pragma comment(lib, "mfreadwrite.lib")
#pragma comment(lib, "mfuuid.lib")
#pragma comment(lib, "shlwapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "winmm.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "runtimeobject.lib")

namespace silk::tts {

using Microsoft::WRL::ComPtr;
namespace WFS = ABI::Windows::Foundation;
namespace WFC = ABI::Windows::Foundation::Collections;
namespace WSS = ABI::Windows::Storage::Streams;
namespace WMS = ABI::Windows::Media::SpeechSynthesis;

namespace {

std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int len = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), out.data(), len, nullptr, nullptr);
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
            if (c >= 0x20) out.push_back(static_cast<char>(c));
            break;
        }
    }
    return out;
}

bool ContainsCaseInsensitive(const std::wstring& hay, const std::wstring& needle) {
    if (needle.empty()) return true;
    auto it = std::search(hay.begin(), hay.end(), needle.begin(), needle.end(),
                          [](wchar_t a, wchar_t b) { return std::towlower(a) == std::towlower(b); });
    return it != hay.end();
}

bool IsMostlyEnglish(const std::wstring& s) {
    int cjk = 0;
    int latin = 0;
    for (wchar_t c : s) {
        if (c >= 0x4E00 && c <= 0x9FFF) ++cjk;
        else if ((c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z')) ++latin;
    }
    return (cjk == 0 && latin >= 2) || (latin > cjk * 5 && cjk < 3);
}

std::wstring PrepareSpeakableText(const std::wstring& rawText) {
    std::wstring s = silk::snap::RichMathDocument::ToReadablePlainText(rawText);
    const bool enOnly = IsMostlyEnglish(s);

    std::wstring out;
    out.reserve(s.size() + 32);
    for (size_t i = 0; i < s.size(); ++i) {
        wchar_t c = s[i];
        if (c == L'─' || c == L'═' || c == L'•' || c == L'▪') {
            if (!out.empty() && out.back() != L' ' && out.back() != L'\n') out.push_back(L' ');
            continue;
        }
        if (!enOnly) {
            switch (c) {
            case L'\u2260': out += L"不等于"; continue;
            case L'\u2264': out += L"小于等于"; continue;
            case L'\u2265': out += L"大于等于"; continue;
            case L'\u2248': out += L"约等于"; continue;
            case L'\u222B': out += L"积分"; continue;
            case L'\u2211': out += L"求和"; continue;
            case L'\u221A': out += L"根号"; continue;
            case L'\u221E': out += L"无穷"; continue;
            case L'\u00B1': out += L"正负"; continue;
            case L'\u00D7': out += L"乘"; continue;
            case L'\u00F7': out += L"除以"; continue;
            case L'\u21D2': out += L"推得"; continue;
            case L'\u2192': out += L"趋于"; continue;
            case L'\u2212': out += L"减"; continue;
            default: break;
            }
        }
        if (c == L'\r') continue;
        if (c == L'\t') c = L' ';
        out.push_back(c);
    }

    size_t a = 0;
    while (a < out.size() && std::iswspace(out[a])) ++a;
    size_t b = out.size();
    while (b > a && std::iswspace(out[b - 1])) --b;
    return out.substr(a, b - a);
}

std::vector<std::wstring> SplitIntoSpeechChunks(const std::wstring& text, size_t targetLen = 160) {
    std::vector<std::wstring> chunks;
    size_t start = 0;
    while (start < text.size()) {
        while (start < text.size() && std::iswspace(text[start])) ++start;
        if (start >= text.size()) break;

        if (text.size() - start <= targetLen + 50) {
            chunks.push_back(text.substr(start));
            break;
        }

        size_t bestCut = std::wstring::npos;
        const size_t maxEnd = std::min(text.size(), start + targetLen + 70);
        for (size_t i = start + 24; i < maxEnd; ++i) {
            wchar_t c = text[i];
            if (c == L'。' || c == L'！' || c == L'？' || c == L'；' || c == L'\n' ||
                ((c == L'.' || c == L'!' || c == L'?') && (i + 1 >= text.size() || std::iswspace(text[i + 1])))) {
                bestCut = i + 1;
                if (i - start >= targetLen * 2 / 3) break;
            }
        }
        if (bestCut == std::wstring::npos) {
            for (size_t i = start + targetLen; i > start + 24; --i) {
                wchar_t c = text[i];
                if (c == L'，' || c == L',' || c == L'、' || c == L' ') {
                    bestCut = i + 1;
                    break;
                }
            }
        }
        if (bestCut == std::wstring::npos) {
            bestCut = std::min(text.size(), start + targetLen);
        }

        std::wstring piece = text.substr(start, bestCut - start);
        while (!piece.empty() && std::iswspace(piece.back())) piece.pop_back();
        if (!piece.empty()) chunks.push_back(std::move(piece));
        start = bestCut;
    }
    return chunks;
}

CloudTtsConfig LoadOptionalCloudTtsConfig() {
    CloudTtsConfig cfg{};
    PWSTR appData = nullptr;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &appData)) && appData) {
        std::wstring ini = std::wstring(appData) + L"\\SilkMark\\tts.ini";
        CoTaskMemFree(appData);
        wchar_t buf[512]{};
        if (GetPrivateProfileStringW(L"CloudTTS", L"ApiKey", L"", buf, 512, ini.c_str()) > 0) {
            cfg.apiKey = buf;
        }
        if (GetPrivateProfileStringW(L"CloudTTS", L"BaseUrl", L"", buf, 512, ini.c_str()) > 0) {
            cfg.baseUrl = buf;
        }
        if (GetPrivateProfileStringW(L"CloudTTS", L"Model", L"", buf, 512, ini.c_str()) > 0) {
            cfg.model = buf;
        }
        if (GetPrivateProfileStringW(L"CloudTTS", L"Voice", L"", buf, 512, ini.c_str()) > 0) {
            cfg.voice = buf;
        }
    }
    return cfg;
}

// Fast RIFF/WAV parser (extracts PCM WAVEFORMATEX + data slice from WinRT SpeechSynthesisStream).
bool ParseWavBuffer(const std::vector<uint8_t>& wav, WAVEFORMATEX& outWfx,
                    const uint8_t*& outPcm, size_t& outPcmLen) {
    outWfx = {};
    outPcm = nullptr;
    outPcmLen = 0;
    if (wav.size() < 44) return false;
    if (std::memcmp(wav.data(), "RIFF", 4) != 0 || std::memcmp(wav.data() + 8, "WAVE", 4) != 0) {
        return false;
    }

    bool gotFmt = false;
    size_t pos = 12;
    while (pos + 8 <= wav.size()) {
        const char* id = reinterpret_cast<const char*>(wav.data() + pos);
        uint32_t sz = 0;
        std::memcpy(&sz, wav.data() + pos + 4, 4);
        pos += 8;
        if (pos + sz > wav.size()) sz = static_cast<uint32_t>(wav.size() - pos);

        if (std::memcmp(id, "fmt ", 4) == 0 && sz >= 16) {
            std::memcpy(&outWfx, wav.data() + pos, std::min<size_t>(sz, sizeof(WAVEFORMATEX)));
            outWfx.cbSize = 0;
            gotFmt = (outWfx.wFormatTag == WAVE_FORMAT_PCM);
        } else if (std::memcmp(id, "data", 4) == 0 && sz > 0) {
            outPcm = wav.data() + pos;
            outPcmLen = sz;
        }
        pos += sz + (sz & 1u);
    }
    return gotFmt && outPcm != nullptr && outPcmLen > 0;
}

template <typename TAsyncOp, typename TResult>
bool WaitForWinRtAsync(TAsyncOp* op, TResult** outResult, DWORD timeoutMs = 8000) {
    if (!op) return false;
    ComPtr<ABI::Windows::Foundation::IAsyncInfo> info;
    if (FAILED(op->QueryInterface(IID_PPV_ARGS(&info))) || !info) return false;

    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    AsyncStatus status = AsyncStatus::Started;
    while (SUCCEEDED(info->get_Status(&status)) && status == AsyncStatus::Started) {
        if (GetTickCount64() >= deadline) {
            info->Cancel();
            return false;
        }
        Sleep(5);
    }
    if (status != AsyncStatus::Completed) return false;
    return SUCCEEDED(op->GetResults(outResult)) && (*outResult != nullptr);
}

struct ScopedWinHttp {
    HINTERNET h = nullptr;
    ~ScopedWinHttp() { if (h) WinHttpCloseHandle(h); }
    ScopedWinHttp() = default;
    explicit ScopedWinHttp(HINTERNET handle) : h(handle) {}
    ScopedWinHttp(const ScopedWinHttp&) = delete;
    ScopedWinHttp& operator=(const ScopedWinHttp&) = delete;
};

} // namespace

// ============================================================================
// Official Windows 11 WinRT SpeechSynthesizer (OneCore Voices -> WAV buffer)
// ============================================================================

bool TtsEngine::SynthesizeWinRtWav(const std::wstring& text,
                                   float rate,
                                   const std::wstring& voiceMatchHint,
                                   bool preferEnglish,
                                   std::vector<uint8_t>& outWav,
                                   std::wstring& outVoiceUsed) {
    outWav.clear();
    outVoiceUsed.clear();
    if (text.empty()) return false;

    const HRESULT roHr = RoInitialize(RO_INIT_MULTITHREADED);
    const bool didRoInit = SUCCEEDED(roHr);

    bool ok = false;
    {
        using Microsoft::WRL::Wrappers::HStringReference;
        ComPtr<WMS::ISpeechSynthesizer> synth;
        HStringReference className(RuntimeClass_Windows_Media_SpeechSynthesis_SpeechSynthesizer);
        if (SUCCEEDED(RoActivateInstance(className.Get(), reinterpret_cast<IInspectable**>(synth.GetAddressOf()))) && synth) {
            // Enumerate official Win11 OneCore / Natural voices via IInstalledVoicesStatic.
            ComPtr<WMS::IInstalledVoicesStatic> statics;
            if (SUCCEEDED(RoGetActivationFactory(className.Get(), IID_PPV_ARGS(&statics))) && statics) {
                ComPtr<WFC::IVectorView<WMS::VoiceInformation*>> allVoices;
                if (SUCCEEDED(statics->get_AllVoices(&allVoices)) && allVoices) {
                    UINT32 count = 0;
                    allVoices->get_Size(&count);

                    ComPtr<WMS::IVoiceInformation> bestExact;
                    ComPtr<WMS::IVoiceInformation> bestNaturalLang;
                    ComPtr<WMS::IVoiceInformation> bestFallbackLang;
                    std::wstring bestExactName, bestNaturalName, bestFallbackName;

                    for (UINT32 i = 0; i < count; ++i) {
                        ComPtr<WMS::IVoiceInformation> vi;
                        if (FAILED(allVoices->GetAt(i, &vi)) || !vi) continue;

                        HSTRING hName = nullptr, hLang = nullptr;
                        vi->get_DisplayName(&hName);
                        vi->get_Language(&hLang);
                        std::wstring name = hName ? WindowsGetStringRawBuffer(hName, nullptr) : L"";
                        std::wstring lang = hLang ? WindowsGetStringRawBuffer(hLang, nullptr) : L"";
                        if (hName) WindowsDeleteString(hName);
                        if (hLang) WindowsDeleteString(hLang);

                        if (!voiceMatchHint.empty() && ContainsCaseInsensitive(name, voiceMatchHint)) {
                            bestExact = vi;
                            bestExactName = name;
                            break;
                        }

                        const bool langMatch = preferEnglish
                            ? ContainsCaseInsensitive(lang, L"en-")
                            : ContainsCaseInsensitive(lang, L"zh-");
                        if (langMatch) {
                            // Prefer installed Windows 11 Natural Voices (Xiaoxiao/Yunxi/Jenny), then Yaoyao/Zira.
                            if (!bestNaturalLang &&
                                (ContainsCaseInsensitive(name, L"Natural") ||
                                 ContainsCaseInsensitive(name, L"Xiaoxiao") ||
                                 ContainsCaseInsensitive(name, L"Yaoyao") ||
                                 ContainsCaseInsensitive(name, L"Zira"))) {
                                bestNaturalLang = vi;
                                bestNaturalName = name;
                            }
                            if (!bestFallbackLang) {
                                bestFallbackLang = vi;
                                bestFallbackName = name;
                            }
                        }
                    }

                    ComPtr<WMS::IVoiceInformation> chosen = bestExact ? bestExact : (bestNaturalLang ? bestNaturalLang : bestFallbackLang);
                    outVoiceUsed = bestExact ? bestExactName : (bestNaturalLang ? bestNaturalName : bestFallbackName);
                    if (chosen) {
                        synth->put_Voice(chosen.Get());
                    }
                }
            }

            // Apply speaking rate via ISpeechSynthesizer2::get_Options (available on Win10 1803+ / Win11).
            ComPtr<WMS::ISpeechSynthesizer2> synth2;
            if (SUCCEEDED(synth.As(&synth2)) && synth2) {
                ComPtr<WMS::ISpeechSynthesizerOptions> opts;
                if (SUCCEEDED(synth2->get_Options(&opts)) && opts) {
                    ComPtr<WMS::ISpeechSynthesizerOptions2> opts2;
                    if (SUCCEEDED(opts.As(&opts2)) && opts2) {
                        opts2->put_SpeakingRate(std::clamp(static_cast<double>(rate), 0.5, 2.0));
                    }
                }
            }

            HSTRING hText = nullptr;
            if (SUCCEEDED(WindowsCreateString(text.c_str(), static_cast<UINT32>(text.size()), &hText))) {
                ComPtr<WFS::IAsyncOperation<WMS::SpeechSynthesisStream*>> synthOp;
                if (SUCCEEDED(synth->SynthesizeTextToStreamAsync(hText, &synthOp)) && synthOp) {
                    ComPtr<WMS::ISpeechSynthesisStream> synthStream;
                    if (WaitForWinRtAsync(synthOp.Get(), synthStream.GetAddressOf(), 8000) && synthStream) {
                        ComPtr<WSS::IRandomAccessStream> ras;
                        ComPtr<WSS::IInputStream> inp;
                        if (SUCCEEDED(synthStream.As(&ras)) && SUCCEEDED(synthStream.As(&inp)) && ras && inp) {
                            UINT64 totalSize = 0;
                            ras->get_Size(&totalSize);
                            if (totalSize > 44 && totalSize < 64ULL * 1024ULL * 1024ULL) {
                                ComPtr<WSS::IBufferFactory> bufFac;
                                HStringReference bufClass(RuntimeClass_Windows_Storage_Streams_Buffer);
                                if (SUCCEEDED(RoGetActivationFactory(bufClass.Get(), IID_PPV_ARGS(&bufFac))) && bufFac) {
                                    ComPtr<WSS::IBuffer> buf;
                                    if (SUCCEEDED(bufFac->Create(static_cast<UINT32>(totalSize), &buf)) && buf) {
                                        ComPtr<WFS::IAsyncOperationWithProgress<WSS::IBuffer*, UINT32>> readOp;
                                        if (SUCCEEDED(inp->ReadAsync(buf.Get(), static_cast<UINT32>(totalSize),
                                                                     WSS::InputStreamOptions_None, &readOp)) && readOp) {
                                            ComPtr<WSS::IBuffer> filled;
                                            if (WaitForWinRtAsync(readOp.Get(), filled.GetAddressOf(), 5000) && filled) {
                                                UINT32 actualLen = 0;
                                                filled->get_Length(&actualLen);
                                                ComPtr<Windows::Storage::Streams::IBufferByteAccess> byteAccess;
                                                if (actualLen > 44 && SUCCEEDED(filled.As(&byteAccess)) && byteAccess) {
                                                    BYTE* raw = nullptr;
                                                    if (SUCCEEDED(byteAccess->Buffer(&raw)) && raw) {
                                                        outWav.assign(raw, raw + actualLen);
                                                        ok = true;
                                                    }
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
                WindowsDeleteString(hText);
            }
        }
    }

    if (didRoInit) RoUninitialize();
    return ok;
}

// ============================================================================
// Optional Official Cloud TTS (OpenAI-compatible POST /v1/audio/speech)
// ============================================================================

bool TtsEngine::SynthesizeCloudMp3(const CloudTtsConfig& cfg, const std::wstring& text, float rate,
                                   uint64_t myGen, std::string& outMp3) {
    outMp3.clear();
    if (cfg.apiKey.empty() || cfg.baseUrl.empty() || text.empty()) return false;
    if (gen_.load(std::memory_order_acquire) != myGen) return false;

    std::wstring endpoint = cfg.baseUrl;
    while (!endpoint.empty() && endpoint.back() == L'/') endpoint.pop_back();
    endpoint += L"/audio/speech";

    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256]{};
    wchar_t path[512]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 512;
    if (!WinHttpCrackUrl(endpoint.c_str(), static_cast<DWORD>(endpoint.size()), 0, &uc)) {
        return false;
    }

    ScopedWinHttp hSession(WinHttpOpen(L"SilkMark/5.4", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                       WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0));
    if (!hSession.h) return false;
    WinHttpSetTimeouts(hSession.h, 5000, 5000, 8000, 12000);

    ScopedWinHttp hConnect(WinHttpConnect(hSession.h, host, uc.nPort, 0));
    if (!hConnect.h) return false;

    const DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    ScopedWinHttp hReq(WinHttpOpenRequest(hConnect.h, L"POST", path, nullptr,
                                          WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!hReq.h) return false;

    char spdBuf[16]{};
    snprintf(spdBuf, sizeof(spdBuf), "%.2f", static_cast<double>(std::clamp(rate, 0.5f, 2.0f)));
    const std::string body =
        "{\"model\":\"" + JsonEscape(WideToUtf8(cfg.model)) +
        "\",\"input\":\"" + JsonEscape(WideToUtf8(text)) +
        "\",\"voice\":\"" + JsonEscape(WideToUtf8(cfg.voice)) +
        "\",\"response_format\":\"mp3\",\"speed\":" + spdBuf + "}";

    const std::wstring hdrs =
        L"Content-Type: application/json\r\n"
        L"Authorization: Bearer " + cfg.apiKey + L"\r\n";

    if (!WinHttpSendRequest(hReq.h, hdrs.c_str(), static_cast<DWORD>(hdrs.size()),
                            const_cast<char*>(body.data()), static_cast<DWORD>(body.size()),
                            static_cast<DWORD>(body.size()), 0) ||
        !WinHttpReceiveResponse(hReq.h, nullptr)) {
        return false;
    }

    DWORD status = 0, sz = sizeof(status);
    WinHttpQueryHeaders(hReq.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &sz, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) return false;

    std::vector<char> chunk(16384);
    DWORD avail = 0;
    while (WinHttpQueryDataAvailable(hReq.h, &avail) && avail > 0) {
        if (gen_.load(std::memory_order_acquire) != myGen) return false;
        const DWORD toRead = std::min<DWORD>(avail, static_cast<DWORD>(chunk.size()));
        DWORD got = 0;
        if (!WinHttpReadData(hReq.h, chunk.data(), toRead, &got) || got == 0) break;
        outMp3.append(chunk.data(), got);
    }
    return !outMp3.empty();
}

// ============================================================================
// TtsEngine Lifecycle & Playback
// ============================================================================

TtsEngine::~TtsEngine() {
    Shutdown();
}

void TtsEngine::Initialize(Callbacks cb) {
    cb_ = std::move(cb);
}

void TtsEngine::Shutdown() {
    Stop();
    std::lock_guard<std::mutex> lk(threadMu_);
    if (worker_.joinable()) {
        worker_.join();
    }
}

std::wstring TtsEngine::LastEngineLabel() const {
    std::lock_guard<std::mutex> lk(activeAudioMu_);
    return lastEngineLabel_;
}

void TtsEngine::NotifyState(bool speaking, const std::wstring& engineLabel) {
    speaking_.store(speaking, std::memory_order_release);
    if (!engineLabel.empty()) {
        std::lock_guard<std::mutex> lk(activeAudioMu_);
        lastEngineLabel_ = engineLabel;
    }
    if (cb_.onStateChanged) {
        cb_.onStateChanged(speaking, engineLabel);
    }
}

void TtsEngine::Stop() {
    gen_.fetch_add(1, std::memory_order_acq_rel);
    {
        std::lock_guard<std::mutex> lk(activeAudioMu_);
        if (activeWaveOut_) {
            waveOutReset(reinterpret_cast<HWAVEOUT>(activeWaveOut_));
        }
        if (activeSapiVoice_) {
            auto* voice = reinterpret_cast<ISpVoice*>(activeSapiVoice_);
            voice->Speak(L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
        }
    }
    if (speaking_.exchange(false, std::memory_order_acq_rel)) {
        if (cb_.onStateChanged) {
            cb_.onStateChanged(false, L"");
        }
    }
}

void TtsEngine::Speak(const std::wstring& rawText, float rate, int voicePresetIndex) {
    const std::wstring clean = PrepareSpeakableText(rawText);
    if (clean.empty()) return;

    Stop();

    const uint64_t myGen = gen_.fetch_add(1, std::memory_order_acq_rel) + 1;
    const float clampedRate = std::clamp(rate, 0.8f, 1.8f);
    const int clampedVoice = std::clamp(voicePresetIndex, 0, kVoicePresetCount - 1);

    std::lock_guard<std::mutex> lk(threadMu_);
    if (worker_.joinable()) {
        worker_.join();
    }
    speaking_.store(true, std::memory_order_release);
    worker_ = std::thread(&TtsEngine::WorkerMain, this, myGen, clean, clampedRate, clampedVoice);
}

bool TtsEngine::PlayPcmBuffer(const WAVEFORMATEX* wfx, const uint8_t* pcm, size_t pcmBytes, uint64_t myGen) {
    if (!wfx || !pcm || pcmBytes == 0 || gen_.load(std::memory_order_acquire) != myGen) return false;

    HANDLE hEvt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    HWAVEOUT hWave = nullptr;
    bool playedOk = false;
    if (hEvt && waveOutOpen(&hWave, WAVE_MAPPER, wfx,
                            reinterpret_cast<DWORD_PTR>(hEvt), 0, CALLBACK_EVENT) == MMSYSERR_NOERROR) {
        {
            std::lock_guard<std::mutex> lk(activeAudioMu_);
            activeWaveOut_ = hWave;
        }

        WAVEHDR hdr{};
        hdr.lpData = reinterpret_cast<LPSTR>(const_cast<uint8_t*>(pcm));
        hdr.dwBufferLength = static_cast<DWORD>(pcmBytes);
        if (waveOutPrepareHeader(hWave, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
            if (waveOutWrite(hWave, &hdr, sizeof(hdr)) == MMSYSERR_NOERROR) {
                playedOk = true;
                while (!(hdr.dwFlags & WHDR_DONE)) {
                    if (gen_.load(std::memory_order_acquire) != myGen) {
                        waveOutReset(hWave);
                        break;
                    }
                    WaitForSingleObject(hEvt, 25);
                }
            }
            waveOutUnprepareHeader(hWave, &hdr, sizeof(hdr));
        }

        {
            std::lock_guard<std::mutex> lk(activeAudioMu_);
            if (activeWaveOut_ == hWave) activeWaveOut_ = nullptr;
        }
        waveOutClose(hWave);
    }
    if (hEvt) CloseHandle(hEvt);
    return playedOk;
}

bool TtsEngine::PlayEncodedAudioBuffer(const uint8_t* data, size_t size, uint64_t myGen) {
    if (!data || size == 0 || gen_.load(std::memory_order_acquire) != myGen) return false;
    if (FAILED(MFStartup(MF_VERSION, MFSTARTUP_LITE))) return false;

    bool ok = false;
    {
        ComPtr<IStream> memStream;
        memStream.Attach(SHCreateMemStream(data, static_cast<UINT>(size)));
        ComPtr<IMFByteStream> mfStream;
        ComPtr<IMFSourceReader> reader;
        if (memStream &&
            SUCCEEDED(MFCreateMFByteStreamOnStream(memStream.Get(), &mfStream)) &&
            SUCCEEDED(MFCreateSourceReaderFromByteStream(mfStream.Get(), nullptr, &reader))) {

            ComPtr<IMFMediaType> reqType;
            if (SUCCEEDED(MFCreateMediaType(&reqType))) {
                reqType->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Audio);
                reqType->SetGUID(MF_MT_SUBTYPE, MFAudioFormat_PCM);
                reader->SetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
                                            nullptr, reqType.Get());
            }

            ComPtr<IMFMediaType> actualType;
            if (SUCCEEDED(reader->GetCurrentMediaType(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
                                                      &actualType))) {
                WAVEFORMATEX* pWfx = nullptr;
                UINT32 wfxSz = 0;
                if (SUCCEEDED(MFCreateWaveFormatExFromMFMediaType(actualType.Get(), &pWfx, &wfxSz)) && pWfx) {
                    std::vector<uint8_t> pcm;
                    pcm.reserve(size * 6);
                    while (gen_.load(std::memory_order_acquire) == myGen) {
                        DWORD flags = 0;
                        ComPtr<IMFSample> sample;
                        HRESULT hr = reader->ReadSample(static_cast<DWORD>(MF_SOURCE_READER_FIRST_AUDIO_STREAM),
                                                        0, nullptr, &flags, nullptr, &sample);
                        if (FAILED(hr) || (flags & MF_SOURCE_READERF_ENDOFSTREAM)) break;
                        if (!sample) continue;
                        ComPtr<IMFMediaBuffer> buf;
                        if (SUCCEEDED(sample->ConvertToContiguousBuffer(&buf)) && buf) {
                            BYTE* ptr = nullptr;
                            DWORD curLen = 0;
                            if (SUCCEEDED(buf->Lock(&ptr, nullptr, &curLen)) && ptr && curLen > 0) {
                                pcm.insert(pcm.end(), ptr, ptr + curLen);
                                buf->Unlock();
                            }
                        }
                    }
                    if (!pcm.empty()) {
                        ok = PlayPcmBuffer(pWfx, pcm.data(), pcm.size(), myGen);
                    }
                    CoTaskMemFree(pWfx);
                }
            }
        }
    }

    MFShutdown();
    return ok;
}

bool TtsEngine::SpeakOfflineSapi(const std::wstring& text, float rate, bool preferEnglish, uint64_t myGen) {
    if (text.empty() || gen_.load(std::memory_order_acquire) != myGen) return false;

    ComPtr<ISpVoice> voice;
    if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&voice))) || !voice) {
        return false;
    }

    ComPtr<ISpObjectTokenCategory> cat;
    if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(&cat))) && cat) {
        if (SUCCEEDED(cat->SetId(SPCAT_VOICES, FALSE))) {
            ComPtr<IEnumSpObjectTokens> en;
            const wchar_t* attr = preferEnglish ? L"Language=409" : L"Language=804";
            if (SUCCEEDED(cat->EnumTokens(attr, nullptr, &en)) && en) {
                ComPtr<ISpObjectToken> tok;
                ULONG fetched = 0;
                if (SUCCEEDED(en->Next(1, &tok, &fetched)) && fetched == 1 && tok) {
                    voice->SetVoice(tok.Get());
                }
            }
        }
    }

    const long sapiRate = std::clamp(static_cast<long>(std::lround((rate - 1.0f) * 8.0f)), -4L, 8L);
    voice->SetRate(sapiRate);

    {
        std::lock_guard<std::mutex> lk(activeAudioMu_);
        activeSapiVoice_ = voice.Get();
    }

    bool ok = false;
    if (SUCCEEDED(voice->Speak(text.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr))) {
        ok = true;
        while (gen_.load(std::memory_order_acquire) == myGen) {
            if (voice->WaitUntilDone(35) == S_OK) break;
        }
        if (gen_.load(std::memory_order_acquire) != myGen) {
            voice->Speak(L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
        }
    }

    {
        std::lock_guard<std::mutex> lk(activeAudioMu_);
        if (activeSapiVoice_ == voice.Get()) activeSapiVoice_ = nullptr;
    }
    return ok;
}

void TtsEngine::WorkerMain(uint64_t myGen, std::wstring cleanText, float rate, int voiceIdx) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    const VoicePreset& preset = kVoicePresets[std::clamp(voiceIdx, 0, kVoicePresetCount - 1)];
    const bool preferEn = (voiceIdx == 0) ? IsMostlyEnglish(cleanText) : preset.preferEnglish;
    const std::wstring hint = preset.matchHint;

    const CloudTtsConfig cloudCfg = LoadOptionalCloudTtsConfig();
    const auto chunks = SplitIntoSpeechChunks(cleanText, 160);

    bool notified = false;
    bool cloudFailed = cloudCfg.apiKey.empty();

    for (size_t i = 0; i < chunks.size(); ++i) {
        if (gen_.load(std::memory_order_acquire) != myGen) break;

        // 1. Optional official Cloud TTS (/v1/audio/speech) when configured by user
        if (!cloudFailed) {
            std::string mp3;
            if (SynthesizeCloudMp3(cloudCfg, chunks[i], rate, myGen, mp3)) {
                if (!notified) {
                    NotifyState(true, L"云端神经语音 · " + cloudCfg.voice);
                    notified = true;
                }
                if (PlayEncodedAudioBuffer(reinterpret_cast<const uint8_t*>(mp3.data()), mp3.size(), myGen)) {
                    continue;
                }
            }
            cloudFailed = true;
        }

        // 2. Default official Windows 11 WinRT SpeechSynthesizer (OneCore / Natural Voices)
        std::vector<uint8_t> wav;
        std::wstring usedVoice;
        if (SynthesizeWinRtWav(chunks[i], rate, hint, preferEn, wav, usedVoice)) {
            if (!notified) {
                std::wstring tag = usedVoice.empty() ? L"Win11 系统语音" : (L"Win11 · " + usedVoice);
                NotifyState(true, tag);
                notified = true;
            }
            WAVEFORMATEX wfx{};
            const uint8_t* pcm = nullptr;
            size_t pcmLen = 0;
            if (ParseWavBuffer(wav, wfx, pcm, pcmLen)) {
                PlayPcmBuffer(&wfx, pcm, pcmLen, myGen);
                continue;
            }
        }

        // 3. Deterministic SAPI5 fallback
        if (gen_.load(std::memory_order_acquire) == myGen) {
            if (!notified) {
                NotifyState(true, L"离线语音 (SAPI5)");
                notified = true;
            }
            std::wstring rest;
            for (size_t j = i; j < chunks.size(); ++j) {
                if (!rest.empty()) rest.push_back(L'\n');
                rest += chunks[j];
            }
            SpeakOfflineSapi(rest, rate, preferEn, myGen);
            break;
        }
    }

    if (gen_.load(std::memory_order_acquire) == myGen) {
        NotifyState(false, L"");
    }

    CoUninitialize();
}

} // namespace silk::tts
