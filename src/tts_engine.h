#pragma once

#include <windows.h>
#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace silk::tts {

struct VoicePreset {
    const wchar_t* label;      // Display name in Workbench
    const wchar_t* shortName;  // Short badge label
    const wchar_t* matchHint;  // Substring match against WinRT VoiceInformation::DisplayName (empty = auto)
    bool preferEnglish;
};

inline constexpr int kVoicePresetCount = 6;
inline constexpr VoicePreset kVoicePresets[kVoicePresetCount] = {
    {L"智能自动（瑶瑶 / Zira）", L"自动",  L"",       false},
    {L"瑶瑶 · 自然中文女声",     L"瑶瑶",  L"Yaoyao", false},
    {L"康康 · 沉稳中文男声",     L"康康",  L"Kangkang", false},
    {L"慧慧 · 经典中文女声",     L"慧慧",  L"Huihui", false},
    {L"Zira · 美式英文女声",     L"Zira",  L"Zira",   true },
    {L"Mark · 美式英文男声",     L"Mark",  L"Mark",   true },
};

// Optional official OpenAI-compatible cloud TTS config (POST <baseUrl>/audio/speech).
// Loaded from %APPDATA%\SilkMark\tts.ini if user configures an official TTS provider (e.g. OpenAI / SiliconFlow).
struct CloudTtsConfig {
    std::wstring apiKey;
    std::wstring baseUrl = L"https://api.openai.com/v1";
    std::wstring model   = L"tts-1";
    std::wstring voice   = L"alloy";
};

// Pure native C++20 Dual-Engine Text-to-Speech (TTS) Engine (100% official Windows APIs, 0 3rd-party DLLs):
// - Primary (when configured): Official OpenAI-compatible POST /v1/audio/speech + Media Foundation in-memory MP3 decode + waveOut.
// - Default / Offline: Official Windows 11 WinRT Windows.Media.SpeechSynthesis.SpeechSynthesizer (OneCore voices:
//   Yaoyao, Kangkang, Huihui, Zira, David, Mark, plus any installed Win11 Natural Voices) -> WAV stream -> waveOut,
//   with deterministic SAPI5 (ISpVoice) fallback.
// - Instant < 5 ms Stop() interruption via generation counter + waveOutReset.
// - Strictly 0.00 ms CPU and 0 active worker threads when idle.
class TtsEngine {
public:
    struct Callbacks {
        std::function<void(bool speaking, const std::wstring& engineLabel)> onStateChanged;
    };

    TtsEngine() = default;
    ~TtsEngine();

    TtsEngine(const TtsEngine&) = delete;
    TtsEngine& operator=(const TtsEngine&) = delete;

    void Initialize(Callbacks cb);
    void Shutdown();

    // Speaks text asynchronously. Automatically cancels any ongoing speech first.
    // rate: 0.8f .. 1.8f (1.0f = normal)
    // voicePresetIndex: 0 .. kVoicePresetCount-1
    void Speak(const std::wstring& rawText, float rate = 1.0f, int voicePresetIndex = 0);

    // Immediately stops any ongoing synthesis or audio playback.
    void Stop();

    bool IsSpeaking() const { return speaking_.load(std::memory_order_acquire); }
    std::wstring LastEngineLabel() const;

    // Diagnostic helper: synthesizes one utterance via official WinRT SpeechSynthesizer into WAV bytes.
    static bool SynthesizeWinRtWav(const std::wstring& text,
                                   float rate,
                                   const std::wstring& voiceMatchHint,
                                   bool preferEnglish,
                                   std::vector<uint8_t>& outWav,
                                   std::wstring& outVoiceUsed);

private:
    void WorkerMain(uint64_t myGen, std::wstring cleanText, float rate, int voiceIdx);
    bool SynthesizeCloudMp3(const CloudTtsConfig& cfg, const std::wstring& text, float rate,
                            uint64_t myGen, std::string& outMp3);
    bool PlayEncodedAudioBuffer(const uint8_t* data, size_t size, uint64_t myGen);
    bool PlayPcmBuffer(const WAVEFORMATEX* wfx, const uint8_t* pcm, size_t pcmBytes, uint64_t myGen);
    bool SpeakOfflineSapi(const std::wstring& text, float rate, bool preferEnglish, uint64_t myGen);
    void NotifyState(bool speaking, const std::wstring& engineLabel);

    Callbacks cb_{};
    std::mutex threadMu_;
    std::thread worker_;
    std::atomic<uint64_t> gen_{0};
    std::atomic<bool> speaking_{false};

    mutable std::mutex activeAudioMu_;
    void* activeWaveOut_ = nullptr;
    void* activeSapiVoice_ = nullptr;
    std::wstring lastEngineLabel_;
};

} // namespace silk::tts
