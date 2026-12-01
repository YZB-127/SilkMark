#pragma once

#include <windows.h>
#include <string>

namespace silk::snap {

inline constexpr wchar_t kAppName[]    = L"SilkSnap";
inline constexpr wchar_t kAppVersion[] = L"v1.0";

inline constexpr float kDefaultPopupFontSize = 16.0f;
inline constexpr float kMinPopupFontSize     = 12.0f;
inline constexpr float kMaxPopupFontSize     = 28.0f;

struct DeepSeekConfig {
    std::wstring apiKey;
    std::wstring baseUrl        = L"https://api.deepseek.com";
    std::wstring model          = L"deepseek-flash";
    bool         enableThinking = false;
    float        popupFontSize  = kDefaultPopupFontSize;
    std::wstring systemPrompt;
};

// Default system prompt crafted specifically for fast, high-clarity English learning.
std::wstring GetDefaultSystemPrompt();

// Returns the active config.ini path (%APPDATA%\SilkSnap\config.ini, or local silksnap.ini if present).
const std::wstring& GetConfigPath();

// Loads DeepSeek configuration from INI (and falls back to DEEPSEEK_API_KEY env var if INI apiKey is empty).
DeepSeekConfig LoadSnapConfig();

// Saves DeepSeek configuration atomically in a single UTF-8 file write.
bool SaveSnapConfig(const DeepSeekConfig& cfg);

// Opens a lightweight native Win32 modal dialog for configuring DeepSeek API Key / Base URL / Model.
// Returns true if the user clicked Save (and persists the updated config).
bool OpenApiSettingsDialog(HWND parentHwnd, DeepSeekConfig& cfg);

// UTF-8 <-> UTF-16 helpers shared across modules.
std::string  WideToUtf8(const std::wstring& ws);
std::wstring Utf8ToWide(const std::string& s);

} // namespace silk::snap
