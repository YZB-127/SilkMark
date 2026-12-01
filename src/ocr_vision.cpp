#include "ocr_vision.h"
#include "smart_clicker.h"

#include <robuffer.h>
#include <wincodec.h>
#include <wrl/client.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cwctype>

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace silk::clicker {

namespace {

std::wstring NormalizeForMatch(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size());
    for (wchar_t ch : s) {
        if (std::iswspace(ch) || ch == 0x3000) continue;
        out.push_back(static_cast<wchar_t>(std::towlower(ch)));
    }
    return out;
}

std::wstring TrimWide(std::wstring s) {
    auto isSp = [](wchar_t c) { return std::iswspace(c) || c == 0x3000; };
    while (!s.empty() && isSp(s.front())) s.erase(s.begin());
    while (!s.empty() && isSp(s.back())) s.pop_back();
    return s;
}

// Captures the monitor currently under the cursor (falling back to primary screen) into top-down 32bpp BGRA.
bool CapturePrimaryScreenBGRA(std::vector<uint8_t>& outBgra, int& outX, int& outY, int& outW, int& outH) {
    POINT cur{};
    GetCursorPos(&cur);
    HMONITOR hMon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        outX = mi.rcMonitor.left;
        outY = mi.rcMonitor.top;
        outW = mi.rcMonitor.right - mi.rcMonitor.left;
        outH = mi.rcMonitor.bottom - mi.rcMonitor.top;
    } else {
        outX = 0;
        outY = 0;
        outW = GetSystemMetrics(SM_CXSCREEN);
        outH = GetSystemMetrics(SM_CYSCREEN);
    }
    if (outW <= 0 || outH <= 0) return false;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = outW;
    bmi.bmiHeader.biHeight = -outH; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    if (!screenDC) return false;
    HDC memDC = CreateCompatibleDC(screenDC);
    HBITMAP dib = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    bool ok = false;
    if (memDC && dib && bits) {
        HGDIOBJ old = SelectObject(memDC, dib);
        if (BitBlt(memDC, 0, 0, outW, outH, screenDC, outX, outY, SRCCOPY | CAPTUREBLT)) {
            const size_t totalBytes = static_cast<size_t>(outW) * static_cast<size_t>(outH) * 4u;
            outBgra.resize(totalBytes);
            std::memcpy(outBgra.data(), bits, totalBytes);
            ok = true;
        }
        SelectObject(memDC, old);
    }
    if (dib) DeleteObject(dib);
    if (memDC) DeleteDC(memDC);
    ReleaseDC(nullptr, screenDC);
    return ok;
}

// SIMD-accelerated WIC HighQualityCubic resize (with pure-C++ bilinear fallback) for crisp OCR upscaling & preview.
void DownscaleBgra(
    const uint8_t* src,
    int srcW,
    int srcH,
    int dstW,
    int dstH,
    std::vector<uint8_t>& dst
) {
    dst.resize(static_cast<size_t>(dstW) * static_cast<size_t>(dstH) * 4u);

    // Fast SIMD path via built-in Windows Imaging Component (WIC) HighQualityCubic scaler.
    Microsoft::WRL::ComPtr<IWICImagingFactory> wic;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&wic))) && wic) {
        Microsoft::WRL::ComPtr<IWICBitmap> srcBmp;
        const UINT srcStride = static_cast<UINT>(srcW) * 4u;
        const UINT srcBytes  = srcStride * static_cast<UINT>(srcH);
        if (SUCCEEDED(wic->CreateBitmapFromMemory(
                static_cast<UINT>(srcW), static_cast<UINT>(srcH),
                GUID_WICPixelFormat32bppBGRA, srcStride, srcBytes,
                const_cast<BYTE*>(src), &srcBmp)) && srcBmp) {
            Microsoft::WRL::ComPtr<IWICBitmapScaler> scaler;
            if (SUCCEEDED(wic->CreateBitmapScaler(&scaler)) && scaler &&
                SUCCEEDED(scaler->Initialize(srcBmp.Get(), static_cast<UINT>(dstW), static_cast<UINT>(dstH),
                                             WICBitmapInterpolationModeCubic))) {
                const UINT dstStride = static_cast<UINT>(dstW) * 4u;
                if (SUCCEEDED(scaler->CopyPixels(nullptr, dstStride, static_cast<UINT>(dst.size()), dst.data()))) {
                    for (size_t i = 3; i < dst.size(); i += 4) dst[i] = 255;
                    return;
                }
            }
        }
    }

    // Pure-C++ bilinear fallback
    const float sxScale = static_cast<float>(srcW) / static_cast<float>(dstW);
    const float syScale = static_cast<float>(srcH) / static_cast<float>(dstH);
    for (int y = 0; y < dstH; ++y) {
        const float fy = (static_cast<float>(y) + 0.5f) * syScale - 0.5f;
        const int y0 = std::clamp(static_cast<int>(std::floor(fy)), 0, srcH - 1);
        const int y1 = std::min(y0 + 1, srcH - 1);
        const float wy = std::clamp(fy - static_cast<float>(y0), 0.0f, 1.0f);
        const uint8_t* row0 = src + static_cast<size_t>(y0) * static_cast<size_t>(srcW) * 4u;
        const uint8_t* row1 = src + static_cast<size_t>(y1) * static_cast<size_t>(srcW) * 4u;
        uint8_t* outRow = dst.data() + static_cast<size_t>(y) * static_cast<size_t>(dstW) * 4u;

        for (int x = 0; x < dstW; ++x) {
            const float fx = (static_cast<float>(x) + 0.5f) * sxScale - 0.5f;
            const int x0 = std::clamp(static_cast<int>(std::floor(fx)), 0, srcW - 1);
            const int x1 = std::min(x0 + 1, srcW - 1);
            const float wx = std::clamp(fx - static_cast<float>(x0), 0.0f, 1.0f);

            const uint8_t* p00 = row0 + x0 * 4;
            const uint8_t* p10 = row0 + x1 * 4;
            const uint8_t* p01 = row1 + x0 * 4;
            const uint8_t* p11 = row1 + x1 * 4;

            for (int c = 0; c < 3; ++c) {
                const float top = static_cast<float>(p00[c]) * (1.0f - wx) + static_cast<float>(p10[c]) * wx;
                const float bot = static_cast<float>(p01[c]) * (1.0f - wx) + static_cast<float>(p11[c]) * wx;
                outRow[x * 4 + c] = static_cast<uint8_t>(std::clamp(top * (1.0f - wy) + bot * wy + 0.5f, 0.0f, 255.0f));
            }
            outRow[x * 4 + 3] = 255;
        }
    }
}

winrt::Windows::Media::Ocr::OcrEngine CreateBestWinRtOcrEngine() {
    using namespace winrt::Windows::Globalization;
    using namespace winrt::Windows::Media::Ocr;

    // 1. Prefer Simplified Chinese (recognizes both Chinese and English cleanly!).
    try {
        Language zh(L"zh-Hans-CN");
        if (OcrEngine::IsLanguageSupported(zh)) {
            if (auto eng = OcrEngine::TryCreateFromLanguage(zh)) {
                return eng;
            }
        }
    } catch (...) {}

    // 2. User profile languages.
    try {
        if (auto eng = OcrEngine::TryCreateFromUserProfileLanguages()) {
            return eng;
        }
    } catch (...) {}

    // 3. Fallback to English or first available installed OCR language.
    try {
        Language en(L"en-US");
        if (OcrEngine::IsLanguageSupported(en)) {
            if (auto eng = OcrEngine::TryCreateFromLanguage(en)) {
                return eng;
            }
        }
        auto langs = OcrEngine::AvailableRecognizerLanguages();
        for (const auto& l : langs) {
            if (auto eng = OcrEngine::TryCreateFromLanguage(l)) {
                return eng;
            }
        }
    } catch (...) {}

    return nullptr;
}

} // namespace

VisionEngine::~VisionEngine() {
    Stop(L"关闭程序");
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard<std::mutex> lk(engineMutex_);
    if (cachedOcrEngineAbi_) {
        winrt::Windows::Media::Ocr::OcrEngine tmp{nullptr};
        winrt::attach_abi(tmp, cachedOcrEngineAbi_);
        cachedOcrEngineAbi_ = nullptr;
    }
}

std::vector<std::wstring> VisionEngine::SplitKeywords(const std::wstring& raw) {
    std::vector<std::wstring> out;
    std::wstring cur;
    auto flush = [&]() {
        std::wstring t = TrimWide(cur);
        if (!t.empty()) out.push_back(std::move(t));
        cur.clear();
    };
    for (wchar_t ch : raw) {
        if (ch == L',' || ch == L'，' || ch == L';' || ch == L'；' || ch == L'\n') {
            flush();
        } else {
            cur.push_back(ch);
        }
    }
    flush();
    return out;
}

OcrMatch VisionEngine::FindMatchingItem(
    const std::vector<OcrItem>& items,
    const std::vector<std::wstring>& keywords
) {
    OcrMatch best{};
    std::vector<std::wstring> cleanKeys;
    cleanKeys.reserve(keywords.size());
    for (const auto& kw : keywords) {
        std::wstring nk = NormalizeForMatch(kw);
        if (!nk.empty()) cleanKeys.push_back(std::move(nk));
    }
    if (cleanKeys.empty()) return best;

    for (int idx = 0; idx < static_cast<int>(items.size()); ++idx) {
        const auto& item = items[static_cast<size_t>(idx)];

        // Build normalized concatenated string across words with exact per-word character ranges.
        struct SpanMap {
            size_t startChar;
            size_t endChar;
            RECT   rc;
        };
        std::wstring normLine;
        std::vector<SpanMap> spans;
        spans.reserve(item.words.size());
        for (const auto& w : item.words) {
            const std::wstring nw = NormalizeForMatch(w.text);
            if (nw.empty()) continue;
            const size_t st = normLine.size();
            normLine += nw;
            spans.push_back(SpanMap{st, normLine.size(), w.screenRect});
        }
        if (normLine.empty()) {
            normLine = NormalizeForMatch(item.text);
        }

        for (const auto& key : cleanKeys) {
            const size_t pos = normLine.find(key);
            if (pos == std::wstring::npos) continue;
            const size_t endPos = pos + key.size();

            // Union ONLY the words that overlap [pos, endPos) so clicking targets the exact button!
            bool hasRect = false;
            RECT hitRect{};
            for (const auto& sp : spans) {
                if (sp.endChar > pos && sp.startChar < endPos) {
                    if (!hasRect) {
                        hitRect = sp.rc;
                        hasRect = true;
                    } else {
                        hitRect.left   = std::min(hitRect.left,   sp.rc.left);
                        hitRect.top    = std::min(hitRect.top,    sp.rc.top);
                        hitRect.right  = std::max(hitRect.right,  sp.rc.right);
                        hitRect.bottom = std::max(hitRect.bottom, sp.rc.bottom);
                    }
                }
            }
            if (!hasRect) {
                hitRect = item.screenRect;
            }
            best.found = true;
            best.itemIndex = idx;
            best.matchedText = item.text;
            best.screenRect = hitRect;
            best.center = POINT{
                (hitRect.left + hitRect.right) / 2,
                (hitRect.top + hitRect.bottom) / 2
            };
            return best;
        }
    }
    return best;
}

bool VisionEngine::ScanScreen(
    const std::vector<std::wstring>& highlightKeywords,
    bool buildPreview,
    std::shared_ptr<VisionPreview>& outPreview,
    std::wstring& outError
) {
    std::vector<uint8_t> rawBgra;
    int originX = 0, originY = 0, capW = 0, capH = 0;
    if (!CapturePrimaryScreenBGRA(rawBgra, originX, originY, capW, capH)) {
        outError = L"屏幕捕获失败（若当前处于锁屏或 UAC 界面，解锁后即可正常识别）";
        return false;
    }
    return RecognizeBgraBuffer(
        rawBgra.data(), capW, capH, originX, originY,
        highlightKeywords, buildPreview, outPreview, outError
    );
}

bool VisionEngine::RecognizeBgraBuffer(
    const uint8_t* rawBgra,
    int capW,
    int capH,
    int originX,
    int originY,
    const std::vector<std::wstring>& highlightKeywords,
    bool buildPreview,
    std::shared_ptr<VisionPreview>& outPreview,
    std::wstring& outError
) {
    if (!rawBgra || capW <= 0 || capH <= 0) {
        outError = L"输入图像无效";
        return false;
    }
    const auto t0 = std::chrono::steady_clock::now();

    // Ensure WinRT apartment is initialized on the calling worker thread.
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {}

    auto preview = std::make_shared<VisionPreview>();
    preview->srcOriginX = originX;
    preview->srcOriginY = originY;
    preview->srcWidth   = capW;
    preview->srcHeight  = capH;

    try {
        using namespace winrt::Windows::Graphics::Imaging;
        using namespace winrt::Windows::Media::Ocr;
        using namespace winrt::Windows::Storage::Streams;

        OcrEngine engine{nullptr};
        {
            std::lock_guard<std::mutex> lk(engineMutex_);
            if (!cachedOcrEngineAbi_) {
                OcrEngine created = CreateBestWinRtOcrEngine();
                if (created) {
                    cachedOcrEngineAbi_ = winrt::detach_abi(created);
                }
            }
            if (cachedOcrEngineAbi_) {
                winrt::copy_from_abi(engine, cachedOcrEngineAbi_);
            }
        }
        if (!engine) {
            outError = L"当前 Windows 系统未安装任何离线 OCR 语言包（请在系统设置中安装中文或英文语言包）";
            return false;
        }

        // Respect OcrEngine::MaxImageDimension() (typically 4096px) AND upscale 1080p/2K screens (~1.5x)
        // so small 12-16px Chinese UI labels reach >=20-24px for dramatically higher WinRT OCR accuracy!
        const int maxDim = static_cast<int>(OcrEngine::MaxImageDimension());
        const int safeCap = (maxDim > 0) ? std::min(maxDim, 3840) : 3840;
        int ocrW = capW;
        int ocrH = capH;
        const uint8_t* ocrPixels = rawBgra;
        std::vector<uint8_t> scaledForOcr;
        float invScaleX = 1.0f;
        float invScaleY = 1.0f;

        float targetScale = 1.0f;
        const int curMax = std::max(capW, capH);
        if (curMax > safeCap) {
            targetScale = static_cast<float>(safeCap) / static_cast<float>(curMax);
        } else if (curMax <= 2600) {
            targetScale = std::min(1.5f, static_cast<float>(safeCap) / static_cast<float>(curMax));
        }

        if (std::fabs(targetScale - 1.0f) > 0.02f) {
            ocrW = std::max(1, static_cast<int>(std::floor(capW * targetScale)));
            ocrH = std::max(1, static_cast<int>(std::floor(capH * targetScale)));
            DownscaleBgra(rawBgra, capW, capH, ocrW, ocrH, scaledForOcr);
            ocrPixels = scaledForOcr.data();
            invScaleX = static_cast<float>(capW) / static_cast<float>(ocrW);
            invScaleY = static_cast<float>(capH) / static_cast<float>(ocrH);
        }

        const uint32_t byteLen = static_cast<uint32_t>(static_cast<size_t>(ocrW) * static_cast<size_t>(ocrH) * 4u);
        Buffer buf(byteLen);
        buf.Length(byteLen);
        auto byteAccess = buf.as<::Windows::Storage::Streams::IBufferByteAccess>();
        uint8_t* dest = nullptr;
        winrt::check_hresult(byteAccess->Buffer(&dest));
        std::memcpy(dest, ocrPixels, byteLen);

        SoftwareBitmap sb = SoftwareBitmap::CreateCopyFromBuffer(
            buf, BitmapPixelFormat::Bgra8, ocrW, ocrH, BitmapAlphaMode::Ignore);

        OcrResult result = engine.RecognizeAsync(sb).get();
        auto lines = result.Lines();
        preview->items.reserve(lines.Size());

        for (const auto& line : lines) {
            OcrItem item{};
            item.rawText = line.Text().c_str();

            bool hasBounds = false;
            RECT lineRect{};
            auto words = line.Words();
            item.words.reserve(words.Size());

            std::wstring compactText;
            for (const auto& w : words) {
                const auto br = w.BoundingRect();
                RECT wr{};
                wr.left   = originX + static_cast<int>(std::floor(br.X * invScaleX));
                wr.top    = originY + static_cast<int>(std::floor(br.Y * invScaleY));
                wr.right  = originX + static_cast<int>(std::ceil((br.X + br.Width) * invScaleX));
                wr.bottom = originY + static_cast<int>(std::ceil((br.Y + br.Height) * invScaleY));

                std::wstring wt = w.Text().c_str();
                if (!compactText.empty()) {
                    // Keep space only between ASCII alphanumeric words, merge Chinese chars cleanly.
                    const wchar_t prev = compactText.back();
                    const wchar_t next = wt.empty() ? L' ' : wt.front();
                    if (prev < 128 && next < 128 && std::iswalnum(prev) && std::iswalnum(next)) {
                        compactText.push_back(L' ');
                    }
                }
                compactText += wt;
                item.words.push_back(OcrWordSpan{std::move(wt), wr});

                if (!hasBounds) {
                    lineRect = wr;
                    hasBounds = true;
                } else {
                    lineRect.left   = std::min(lineRect.left,   wr.left);
                    lineRect.top    = std::min(lineRect.top,    wr.top);
                    lineRect.right  = std::max(lineRect.right,  wr.right);
                    lineRect.bottom = std::max(lineRect.bottom, wr.bottom);
                }
            }
            if (!hasBounds) continue;

            item.text = compactText.empty() ? item.rawText : compactText;
            item.screenRect = lineRect;
            item.center = POINT{
                (lineRect.left + lineRect.right) / 2,
                (lineRect.top + lineRect.bottom) / 2
            };
            preview->items.push_back(std::move(item));
        }
    } catch (const winrt::hresult_error& ex) {
        outError = std::wstring(L"WinRT OCR 识别失败: ") + ex.message().c_str();
        return false;
    } catch (...) {
        outError = L"WinRT OCR 识别发生未知异常";
        return false;
    }

    if (!highlightKeywords.empty()) {
        preview->match = FindMatchingItem(preview->items, highlightKeywords);
    }

    if (buildPreview) {
        const int maxPreviewW = 880;
        int pw = capW;
        int ph = capH;
        if (pw > maxPreviewW) {
            ph = std::max(1, static_cast<int>(std::lround(static_cast<double>(capH) * maxPreviewW / capW)));
            pw = maxPreviewW;
        }
        preview->imgW = pw;
        preview->imgH = ph;
        if (pw == capW && ph == capH) {
            const size_t nbytes = static_cast<size_t>(capW) * static_cast<size_t>(capH) * 4u;
            preview->bgraPixels.assign(rawBgra, rawBgra + nbytes);
            for (size_t i = 3; i < preview->bgraPixels.size(); i += 4) {
                preview->bgraPixels[i] = 255;
            }
        } else {
            DownscaleBgra(rawBgra, capW, capH, pw, ph, preview->bgraPixels);
        }
    }

    const auto t1 = std::chrono::steady_clock::now();
    preview->elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    outPreview = std::move(preview);
    return true;
}

bool VisionEngine::StartVisionLoop(
    std::vector<std::wstring> targetKeywords,
    std::vector<std::wstring> stopKeywords,
    float intervalSec,
    bool humanize,
    int maxHits,
    LoopCallbacks cb
) {
    if (running_.load(std::memory_order_acquire)) {
        return false;
    }
    if (worker_.joinable()) {
        worker_.join();
    }
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        cb_ = std::move(cb);
        stopReasonOverride_.clear();
    }
    stopRequested_.store(false, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    worker_ = std::thread(
        &VisionEngine::WorkerLoop,
        this,
        std::move(targetKeywords),
        std::move(stopKeywords),
        intervalSec,
        humanize,
        maxHits
    );
    return true;
}

void VisionEngine::Stop(const std::wstring& reason) {
    if (!running_.load(std::memory_order_acquire)) return;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (stopReasonOverride_.empty()) {
            stopReasonOverride_ = reason;
        }
    }
    stopRequested_.store(true, std::memory_order_release);
}

bool VisionEngine::WaitInterruptibleMs(double ms, std::wstring& outReason) {
    const auto deadline = std::chrono::steady_clock::now() +
                          std::chrono::milliseconds(static_cast<int64_t>(ms));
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

void VisionEngine::WorkerLoop(
    std::vector<std::wstring> targetKeywords,
    std::vector<std::wstring> stopKeywords,
    float intervalSec,
    bool humanize,
    int maxHits
) {
    auto emitLog = [&](const std::wstring& msg) {
        std::function<void(const std::wstring&)> fn;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            fn = cb_.onLog;
        }
        if (fn) fn(msg);
    };
    auto emitPreview = [&](std::shared_ptr<VisionPreview> pv) {
        std::function<void(std::shared_ptr<VisionPreview>)> fn;
        {
            std::lock_guard<std::mutex> lk(cbMutex_);
            fn = cb_.onPreview;
        }
        if (fn) fn(std::move(pv));
    };

    auto joinKeys = [](const std::vector<std::wstring>& v) -> std::wstring {
        if (v.empty()) return L"无";
        std::wstring s;
        for (size_t i = 0; i < v.size(); ++i) {
            if (i > 0) s += L", ";
            s += v[i];
        }
        return s;
    };

    emitLog(L"[视觉启动] 离线 WinRT OCR 正在监控目标: [" + joinKeys(targetKeywords) +
            L"] | 停止词: [" + joinKeys(stopKeywords) + L"]");

    int hits = 0;
    std::wstring reason = L"任务完成";

    while (!stopRequested_.load(std::memory_order_acquire)) {
        if (IsEscapeKeyDown()) {
            reason = L"按下 ESC 紧急急停";
            break;
        }
        if (IsCornerFailsafeTriggered()) {
            reason = L"触发左上角安全急停";
            break;
        }

        std::shared_ptr<VisionPreview> pv;
        std::wstring err;
        if (!ScanScreen(targetKeywords, true, pv, err)) {
            reason = err.empty() ? L"视觉扫描失败" : err;
            emitLog(L"[视觉错误] " + reason);
            break;
        }

        // Check stop keywords first.
        if (!stopKeywords.empty()) {
            const OcrMatch stopHit = FindMatchingItem(pv->items, stopKeywords);
            if (stopHit.found) {
                pv->match = stopHit;
                pv->isStopHit = true;
                wchar_t sbuf[256]{};
                swprintf_s(sbuf, L"检测到停止词「%s」，自动停止 (%.0fms)",
                           stopHit.matchedText.c_str(), pv->elapsedMs);
                pv->summary = sbuf;
                emitPreview(pv);
                emitLog(L"[视觉停止词] " + pv->summary);
                reason = L"检测到停止词「" + stopHit.matchedText + L"」";
                break;
            }
        }

        if (pv->match.found) {
            const POINT clicked = PerformClick(
                true, pv->match.center.x, pv->match.center.y, false, false, humanize, 4.0f);
            ++hits;
            wchar_t sbuf[320]{};
            swprintf_s(sbuf, L"命中「%s」→ 点击 (%ld, %ld) | 第 %d 次 | %.0fms",
                       pv->match.matchedText.c_str(), clicked.x, clicked.y, hits, pv->elapsedMs);
            pv->summary = sbuf;
            emitPreview(pv);
            emitLog(L"[视觉命中] " + pv->summary);

            if (maxHits > 0 && hits >= maxHits) {
                wchar_t mbuf[96]{};
                swprintf_s(mbuf, L"已命中目标 %d 次", hits);
                reason = mbuf;
                break;
            }
        } else {
            wchar_t sbuf[192]{};
            swprintf_s(sbuf, L"扫描完成：识别 %zu 行文字，未命中目标 (%.0fms)",
                       pv->items.size(), pv->elapsedMs);
            pv->summary = sbuf;
            emitPreview(pv);
        }

        const double waitMs = std::max(200.0, static_cast<double>(intervalSec) * 1000.0);
        if (WaitInterruptibleMs(waitMs, reason)) {
            break;
        }
    }

    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        if (!stopReasonOverride_.empty()) {
            reason = stopReasonOverride_;
        }
    }

    running_.store(false, std::memory_order_release);
    wchar_t endBuf[256]{};
    swprintf_s(endBuf, L"[视觉结束] %s（共命中点击 %d 次）", reason.c_str(), hits);
    emitLog(endBuf);

    std::function<void(const std::wstring&)> stopFn;
    {
        std::lock_guard<std::mutex> lk(cbMutex_);
        stopFn = cb_.onStop;
    }
    if (stopFn) stopFn(reason);
}

} // namespace silk::clicker
