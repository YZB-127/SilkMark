#include "snap_config.h"

#include <dwmapi.h>
#include <shlobj.h>
#include <algorithm>
#include <sstream>
#include <vector>

#pragma comment(lib, "dwmapi.lib")
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

namespace silk::snap {

std::string WideToUtf8(const std::wstring& ws) {
    if (ws.empty()) return {};
    const int len = WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), nullptr, 0, nullptr, nullptr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    WideCharToMultiByte(CP_UTF8, 0, ws.data(), static_cast<int>(ws.size()), out.data(), len, nullptr, nullptr);
    return out;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int len = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (len <= 0) return {};
    std::wstring out(static_cast<size_t>(len), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), len);
    return out;
}

std::wstring GetDefaultSystemPrompt() {
    return L"你是一位专为英语学习者打造的极速精准翻译助手。请识别截图中的文字并直接给出清晰结果，不要任何开场白或废话：\n"
           L"1. 若截图中为英文单词或短语（≤4词）：输出【音标/词性】、核心中文释义、以及1条简短实用例句。\n"
           L"2. 若截图中为英文句子或段落：先给出自然地道的中文翻译；随后空一行，在「重点词汇」下精选1~5个关键生词或地道搭配（格式：单词/短语 — 简明中文释义）。\n"
           L"3. 若截图中为中文则译为地道英文；其他语种译为中文。\n"
           L"4. 保持纯文本清晰排版，不使用Markdown星号或表格。";
}

namespace {

std::wstring TrimWide(std::wstring s) {
    auto isSpace = [](wchar_t c) { return c == L' ' || c == L'\t' || c == L'\r' || c == L'\n'; };
    while (!s.empty() && isSpace(s.front())) s.erase(s.begin());
    while (!s.empty() && isSpace(s.back())) s.pop_back();
    return s;
}

std::string TrimAscii(std::string s) {
    auto isSpace = [](unsigned char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.front()))) s.erase(s.begin());
    while (!s.empty() && isSpace(static_cast<unsigned char>(s.back()))) s.pop_back();
    return s;
}

std::string EscapeIniValue(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (c == '\n') out += "\\n";
        else if (c == '\r') continue;
        else if (c == '\\') out += "\\\\";
        else out += c;
    }
    return out;
}

std::string UnescapeIniValue(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            if (s[i + 1] == 'n') { out += '\n'; ++i; continue; }
            if (s[i + 1] == '\\') { out += '\\'; ++i; continue; }
        }
        out += s[i];
    }
    return out;
}

std::wstring ReadEnvVar(const wchar_t* name) {
    DWORD needed = GetEnvironmentVariableW(name, nullptr, 0);
    if (needed == 0) return {};
    std::wstring val(needed, L'\0');
    DWORD written = GetEnvironmentVariableW(name, val.data(), needed);
    if (written == 0) return {};
    val.resize(written);
    return TrimWide(val);
}

} // namespace

const std::wstring& GetConfigPath() {
    static const std::wstring s_path = []() -> std::wstring {
        // 1. Check portable silksnap.ini beside SilkMark.exe first.
        wchar_t exePath[MAX_PATH]{};
        if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
            std::wstring dir(exePath);
            size_t slash = dir.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                std::wstring portable = dir.substr(0, slash + 1) + L"silksnap.ini";
                if (GetFileAttributesW(portable.c_str()) != INVALID_FILE_ATTRIBUTES) {
                    return portable;
                }
            }
        }
        // 2. Store DeepSeek API settings cleanly alongside SilkMark's config.ini in %APPDATA%\SilkMark\deepseek.ini.
        wchar_t appData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
            std::wstring dir = std::wstring(appData) + L"\\SilkMark";
            CreateDirectoryW(dir.c_str(), nullptr);
            return dir + L"\\deepseek.ini";
        }
        return L"deepseek.ini";
    }();
    return s_path;
}

namespace {

bool ParseSnapConfigFile(const std::wstring& path, DeepSeekConfig& cfg) {
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) return false;
    bool loaded = false;
    LARGE_INTEGER fsize{};
    if (GetFileSizeEx(hFile, &fsize) && fsize.QuadPart > 0 && fsize.QuadPart < 256 * 1024) {
        std::string content(static_cast<size_t>(fsize.QuadPart), '\0');
        DWORD readBytes = 0;
        if (ReadFile(hFile, content.data(), static_cast<DWORD>(content.size()), &readBytes, nullptr)) {
            content.resize(readBytes);
            if (content.size() >= 3 &&
                static_cast<unsigned char>(content[0]) == 0xEF &&
                static_cast<unsigned char>(content[1]) == 0xBB &&
                static_cast<unsigned char>(content[2]) == 0xBF) {
                content.erase(0, 3);
            }
            std::istringstream iss(content);
            std::string line;
            std::string section;
            while (std::getline(iss, line)) {
                line = TrimAscii(line);
                if (line.empty() || line[0] == ';' || line[0] == '#') continue;
                if (line.front() == '[' && line.back() == ']') {
                    section = TrimAscii(line.substr(1, line.size() - 2));
                    continue;
                }
                const size_t eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string key = TrimAscii(line.substr(0, eq));
                const std::string val = TrimAscii(line.substr(eq + 1));
                if (section == "DeepSeek" || section.empty()) {
                    if (key == "ApiKey") {
                        cfg.apiKey = TrimWide(Utf8ToWide(val));
                    } else if (key == "BaseUrl" && !val.empty()) {
                        cfg.baseUrl = TrimWide(Utf8ToWide(val));
                    } else if (key == "Model" && !val.empty()) {
                        cfg.model = TrimWide(Utf8ToWide(val));
                    } else if (key == "EnableThinking") {
                        cfg.enableThinking = (val == "1" || val == "true" || val == "True");
                    } else if (key == "PopupFontSize" && !val.empty()) {
                        try {
                            cfg.popupFontSize = std::clamp(std::stof(val), kMinPopupFontSize, kMaxPopupFontSize);
                        } catch (...) {}
                    } else if (key == "SystemPrompt" && !val.empty()) {
                        cfg.systemPrompt = Utf8ToWide(UnescapeIniValue(val));
                    }
                }
            }
            loaded = true;
        }
    }
    CloseHandle(hFile);
    return loaded;
}

} // namespace

DeepSeekConfig LoadSnapConfig() {
    DeepSeekConfig cfg;
    cfg.systemPrompt = GetDefaultSystemPrompt();

    if (!ParseSnapConfigFile(GetConfigPath(), cfg)) {
        // Seamless auto-migration: if user previously configured standalone SilkSnap, inherit its API key & URL!
        wchar_t appData[MAX_PATH]{};
        if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
            std::wstring legacy = std::wstring(appData) + L"\\SilkSnap\\config.ini";
            ParseSnapConfigFile(legacy, cfg);
        }
    }

    if (cfg.apiKey.empty()) {
        cfg.apiKey = ReadEnvVar(L"DEEPSEEK_API_KEY");
    }
    if (cfg.baseUrl.empty()) {
        cfg.baseUrl = L"https://api.deepseek.com";
    }
    if (cfg.model.empty()) {
        cfg.model = L"deepseek-flash";
    }
    cfg.popupFontSize = std::clamp(cfg.popupFontSize, kMinPopupFontSize, kMaxPopupFontSize);
    return cfg;
}

bool SaveSnapConfig(const DeepSeekConfig& cfg) {
    std::string buf;
    buf.reserve(1024);
    buf += "[DeepSeek]\r\n";
    buf += "ApiKey=" + WideToUtf8(TrimWide(cfg.apiKey)) + "\r\n";
    buf += "BaseUrl=" + WideToUtf8(TrimWide(cfg.baseUrl.empty() ? L"https://api.deepseek.com" : cfg.baseUrl)) + "\r\n";
    buf += "Model=" + WideToUtf8(TrimWide(cfg.model.empty() ? L"deepseek-flash" : cfg.model)) + "\r\n";
    buf += std::string("EnableThinking=") + (cfg.enableThinking ? "1" : "0") + "\r\n";
    const int fontPt = static_cast<int>(std::clamp(cfg.popupFontSize, kMinPopupFontSize, kMaxPopupFontSize) + 0.5f);
    buf += "PopupFontSize=" + std::to_string(fontPt) + "\r\n";
    if (!cfg.systemPrompt.empty() && cfg.systemPrompt != GetDefaultSystemPrompt()) {
        buf += "SystemPrompt=" + EscapeIniValue(WideToUtf8(cfg.systemPrompt)) + "\r\n";
    }

    const std::wstring& path = GetConfigPath();
    HANDLE hFile = CreateFileW(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                               CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (hFile == INVALID_HANDLE_VALUE) {
        return false;
    }
    DWORD written = 0;
    const BOOL ok = WriteFile(hFile, buf.data(), static_cast<DWORD>(buf.size()), &written, nullptr);
    CloseHandle(hFile);
    return ok != FALSE && written == buf.size();
}

// ---------------------------------------------------------------------------
// Native lightweight Win32 API Settings Dialog (zero extra DLLs)
// ---------------------------------------------------------------------------
namespace {

constexpr wchar_t kSettingsDlgClass[] = L"SilkSnap_ApiSettings_Dlg";
constexpr int IDC_EDIT_APIKEY   = 201;
constexpr int IDC_BTN_SHOWKEY   = 202;
constexpr int IDC_EDIT_BASEURL  = 203;
constexpr int IDC_COMBO_MODEL   = 204;
constexpr int IDC_CHK_THINKING  = 205;
constexpr int IDC_BTN_SAVE      = 206;
constexpr int IDC_BTN_CANCEL    = 207;

struct SettingsDlgState {
    DeepSeekConfig* cfg = nullptr;
    bool saved = false;
    bool closed = false;
    bool keyVisible = false;
    HFONT hFont = nullptr;
    HFONT hBoldFont = nullptr;
    HBRUSH hBgBrush = nullptr;
    HBRUSH hEditBrush = nullptr;
    HWND hEditKey = nullptr;
    HWND hBtnShow = nullptr;
    HWND hEditUrl = nullptr;
    HWND hComboModel = nullptr;
    HWND hChkThink = nullptr;
};

std::wstring GetWindowTextStr(HWND hwnd) {
    const int len = GetWindowTextLengthW(hwnd);
    if (len <= 0) return {};
    std::wstring s(static_cast<size_t>(len + 1), L'\0');
    const int copied = GetWindowTextW(hwnd, s.data(), len + 1);
    s.resize(static_cast<size_t>(std::max(0, copied)));
    return TrimWide(s);
}

LRESULT CALLBACK SettingsDlgProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<SettingsDlgState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_CTLCOLORSTATIC: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(226, 232, 240));
        SetBkColor(hdc, RGB(19, 23, 34));
        return reinterpret_cast<INT_PTR>(st ? st->hBgBrush : GetStockObject(BLACK_BRUSH));
    }
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: {
        HDC hdc = reinterpret_cast<HDC>(wParam);
        SetTextColor(hdc, RGB(248, 250, 252));
        SetBkColor(hdc, RGB(30, 36, 52));
        return reinterpret_cast<INT_PTR>(st ? st->hEditBrush : GetStockObject(BLACK_BRUSH));
    }
    case WM_COMMAND: {
        if (!st) break;
        const int id = LOWORD(wParam);
        if (id == IDC_BTN_SHOWKEY) {
            st->keyVisible = !st->keyVisible;
            SendMessageW(st->hEditKey, EM_SETPASSWORDCHAR, st->keyVisible ? 0 : L'•', 0);
            SetWindowTextW(st->hBtnShow, st->keyVisible ? L"隐藏" : L"显示");
            InvalidateRect(st->hEditKey, nullptr, TRUE);
            return 0;
        }
        if (id == IDC_BTN_SAVE || id == IDOK) {
            st->cfg->apiKey = GetWindowTextStr(st->hEditKey);
            st->cfg->baseUrl = GetWindowTextStr(st->hEditUrl);
            if (st->cfg->baseUrl.empty()) st->cfg->baseUrl = L"https://api.deepseek.com";
            st->cfg->model = GetWindowTextStr(st->hComboModel);
            if (st->cfg->model.empty()) st->cfg->model = L"deepseek-flash";
            st->cfg->enableThinking = (SendMessageW(st->hChkThink, BM_GETCHECK, 0, 0) == BST_CHECKED);
            SaveSnapConfig(*st->cfg);
            st->saved = true;
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        if (id == IDC_BTN_CANCEL || id == IDCANCEL) {
            st->closed = true;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    }
    case WM_CLOSE:
        if (st) st->closed = true;
        DestroyWindow(hwnd);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace

bool OpenApiSettingsDialog(HWND parentHwnd, DeepSeekConfig& cfg) {
    HINSTANCE hInst = GetModuleHandleW(nullptr);
    static bool s_registered = false;
    if (!s_registered) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = SettingsDlgProc;
        wc.hInstance = hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = CreateSolidBrush(RGB(19, 23, 34));
        wc.lpszClassName = kSettingsDlgClass;
        RegisterClassExW(&wc);
        s_registered = true;
    }

    const UINT dpi = parentHwnd ? GetDpiForWindow(parentHwnd) : GetDpiForSystem();
    auto S = [dpi](int v) -> int { return MulDiv(v, static_cast<int>(dpi), 96); };

    const int dlgW = S(470);
    const int dlgH = S(325);

    RECT work{};
    POINT pt{};
    GetCursorPos(&pt);
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else {
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    }
    const int posX = work.left + (work.right - work.left - dlgW) / 2;
    const int posY = work.top + (work.bottom - work.top - dlgH) / 2;

    HWND hwnd = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_DLGMODALFRAME,
        kSettingsDlgClass,
        L"SilkMark — DeepSeek Flash 1017 API 设置",
        WS_POPUP | WS_CAPTION | WS_SYSMENU,
        posX, posY, dlgW, dlgH,
        parentHwnd, nullptr, hInst, nullptr
    );
    if (!hwnd) return false;

    BOOL darkMode = TRUE;
    DwmSetWindowAttribute(hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &darkMode, sizeof(darkMode));

    SettingsDlgState st{};
    st.cfg = &cfg;
    st.hBgBrush = CreateSolidBrush(RGB(19, 23, 34));
    st.hEditBrush = CreateSolidBrush(RGB(30, 36, 52));
    st.hFont = CreateFontW(-S(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                           DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                           CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    st.hBoldFont = CreateFontW(-S(15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
                               DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
                               CLEARTYPE_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Microsoft YaHei UI");
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&st));

    RECT cr{};
    GetClientRect(hwnd, &cr);
    const int cw = cr.right - cr.left;
    const int margin = S(20);
    const int fullW = cw - margin * 2;

    auto addCtrl = [&](const wchar_t* cls, const wchar_t* text, DWORD style, DWORD exStyle,
                       int x, int y, int w, int h, int id, HFONT font = nullptr) -> HWND {
        HWND c = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                 x, y, w, h, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst, nullptr);
        if (c) SendMessageW(c, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : st.hFont), TRUE);
        return c;
    };

    int y = S(16);
    addCtrl(L"STATIC", L"DeepSeek API Key（兼容环境变量 DEEPSEEK_API_KEY）", 0, 0, margin, y, fullW, S(20), 0, st.hBoldFont);
    y += S(24);
    const int showBtnW = S(58);
    st.hEditKey = addCtrl(L"EDIT", cfg.apiKey.c_str(), ES_AUTOHSCROLL | ES_PASSWORD | WS_TABSTOP | WS_BORDER,
                          0, margin, y, fullW - showBtnW - S(8), S(28), IDC_EDIT_APIKEY);
    SendMessageW(st.hEditKey, EM_SETPASSWORDCHAR, L'•', 0);
    st.hBtnShow = addCtrl(L"BUTTON", L"显示", BS_PUSHBUTTON | WS_TABSTOP,
                          0, margin + fullW - showBtnW, y, showBtnW, S(28), IDC_BTN_SHOWKEY);

    y += S(40);
    addCtrl(L"STATIC", L"API Base URL（官方或兼容中转地址）", 0, 0, margin, y, fullW, S(20), 0, st.hBoldFont);
    y += S(24);
    st.hEditUrl = addCtrl(L"EDIT", cfg.baseUrl.c_str(), ES_AUTOHSCROLL | WS_TABSTOP | WS_BORDER,
                          0, margin, y, fullW, S(28), IDC_EDIT_BASEURL);

    y += S(40);
    addCtrl(L"STATIC", L"模型名称（DeepSeek-V4.1-Flash-1017 官方默认 deepseek-flash）", 0, 0, margin, y, fullW, S(20), 0, st.hBoldFont);
    y += S(24);
    st.hComboModel = addCtrl(L"COMBOBOX", L"", CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL | WS_TABSTOP,
                             0, margin, y, fullW, S(140), IDC_COMBO_MODEL);
    SendMessageW(st.hComboModel, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"deepseek-flash"));
    SendMessageW(st.hComboModel, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"deepseek-flash-1017"));
    SendMessageW(st.hComboModel, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"deepseek-v4-flash"));
    SetWindowTextW(st.hComboModel, cfg.model.c_str());

    y += S(38);
    st.hChkThink = addCtrl(L"BUTTON", L"开启深度思考模式（关闭时翻译响应最快，推荐关闭）",
                           BS_AUTOCHECKBOX | WS_TABSTOP, 0, margin, y, fullW, S(22), IDC_CHK_THINKING);
    SendMessageW(st.hChkThink, BM_SETCHECK, cfg.enableThinking ? BST_CHECKED : BST_UNCHECKED, 0);

    const int btnW = S(92);
    const int btnH = S(32);
    const int btnY = cr.bottom - margin - btnH;
    addCtrl(L"BUTTON", L"保存设置", BS_DEFPUSHBUTTON | WS_TABSTOP,
            0, cw - margin - btnW * 2 - S(10), btnY, btnW, btnH, IDC_BTN_SAVE, st.hBoldFont);
    addCtrl(L"BUTTON", L"取消", BS_PUSHBUTTON | WS_TABSTOP,
            0, cw - margin - btnW, btnY, btnW, btnH, IDC_BTN_CANCEL);

    if (parentHwnd) EnableWindow(parentHwnd, FALSE);
    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(st.hEditKey);

    MSG msg{};
    while (!st.closed) {
        const BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
        if (gm <= 0) {
            if (gm == 0) PostQuitMessage(static_cast<int>(msg.wParam));
            DestroyWindow(hwnd);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_ESCAPE) {
            st.closed = true;
            DestroyWindow(hwnd);
            break;
        }
        if (msg.message == WM_KEYDOWN && msg.wParam == VK_RETURN) {
            SendMessageW(hwnd, WM_COMMAND, IDC_BTN_SAVE, 0);
            continue;
        }
        if (!IsDialogMessageW(hwnd, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (parentHwnd) {
        EnableWindow(parentHwnd, TRUE);
        SetForegroundWindow(parentHwnd);
    }

    if (st.hFont) DeleteObject(st.hFont);
    if (st.hBoldFont) DeleteObject(st.hBoldFont);
    if (st.hBgBrush) DeleteObject(st.hBgBrush);
    if (st.hEditBrush) DeleteObject(st.hEditBrush);

    return st.saved;
}

} // namespace silk::snap
