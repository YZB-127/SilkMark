#include "presenter_overlay.h"
#include "theme.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "d2d1.lib")
#pragma comment(lib, "dcomp.lib")
#pragma comment(lib, "dwrite.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "user32.lib")

namespace silk::presenter {

namespace {

constexpr wchar_t kSpotlightClass[] = L"SilkMark_Spotlight_Class";
constexpr wchar_t kKeycastClass[]   = L"SilkMark_Keycast_Class";
constexpr UINT_PTR kKeycastTimer    = 6201;
constexpr UINT WM_APP_KEYCAST_KEY   = WM_APP + 310;

inline D2D1_COLOR_F HexCol(uint32_t rgb, float a = 1.0f) {
    return D2D1::ColorF(
        static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
        static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
        static_cast<float>(rgb & 0xFF) / 255.0f,
        a
    );
}

inline bool IsSpecialOrFnVk(uint32_t vk) {
    if (vk >= VK_F1 && vk <= VK_F24) return true;
    switch (vk) {
    case VK_RETURN: case VK_ESCAPE: case VK_TAB: case VK_BACK:
    case VK_DELETE: case VK_INSERT: case VK_HOME: case VK_END:
    case VK_PRIOR:  case VK_NEXT:   case VK_UP:   case VK_DOWN:
    case VK_LEFT:   case VK_RIGHT:  case VK_SNAPSHOT: case VK_SPACE:
        return true;
    default:
        return false;
    }
}

std::wstring FormatKeycastVk(uint32_t vk) {
    switch (vk) {
    case VK_RETURN:   return L"Enter";
    case VK_ESCAPE:   return L"Esc";
    case VK_TAB:      return L"Tab";
    case VK_BACK:     return L"Backspace";
    case VK_SPACE:    return L"Space";
    case VK_DELETE:   return L"Del";
    case VK_INSERT:   return L"Ins";
    case VK_HOME:     return L"Home";
    case VK_END:      return L"End";
    case VK_PRIOR:    return L"PgUp";
    case VK_NEXT:     return L"PgDn";
    case VK_UP:       return L"↑";
    case VK_DOWN:     return L"↓";
    case VK_LEFT:     return L"←";
    case VK_RIGHT:    return L"→";
    case VK_SNAPSHOT: return L"PrtSc";
    case VK_OEM_PLUS:   return L"+";
    case VK_OEM_MINUS:  return L"-";
    case VK_OEM_3:      return L"`";
    case VK_OEM_4:      return L"[";
    case VK_OEM_6:      return L"]";
    case VK_OEM_5:      return L"\\";
    case VK_OEM_1:      return L";";
    case VK_OEM_7:      return L"'";
    case VK_OEM_COMMA:  return L",";
    case VK_OEM_PERIOD: return L".";
    case VK_OEM_2:      return L"/";
    default: break;
    }
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= '0' && vk <= '9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return L"Num" + std::to_wstring(vk - VK_NUMPAD0);
    return {};
}

} // namespace

// ===========================================================================
// SpotlightOverlay (Direct3D 11 + Direct2D + DirectComposition VSync Engine)
// ===========================================================================
SpotlightOverlay::SpotlightOverlay(SharedState& state) : state_(state) {}

SpotlightOverlay::~SpotlightOverlay() {
    Shutdown();
}

bool SpotlightOverlay::Initialize(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kSpotlightClass;
    RegisterClassExW(&wc);
    return true;
}

void SpotlightOverlay::Shutdown() {
    SetEnabled(false);
}

void SpotlightOverlay::SetEnabled(bool enabled) {
    const bool prev = enabled_.exchange(enabled, std::memory_order_acq_rel);
    if (prev == enabled) return;
    state_.spotlightEnabled.store(enabled, std::memory_order_release);

    if (enabled) {
        if (worker_.joinable()) {
            worker_.join();
        }
        if (wakeEvent_) {
            CloseHandle(wakeEvent_);
            wakeEvent_ = nullptr;
        }
        wakeEvent_ = CreateEventW(nullptr, FALSE, TRUE, nullptr);
        stopRequested_.store(false, std::memory_order_release);
        paramsDirty_.store(true, std::memory_order_release);
        displayChanged_.store(false, std::memory_order_release);
        worker_ = std::thread(&SpotlightOverlay::ThreadMain, this);
    } else {
        stopRequested_.store(true, std::memory_order_release);
        if (wakeEvent_) {
            SetEvent(wakeEvent_);
        }
        if (worker_.joinable()) {
            worker_.join();
        }
        if (wakeEvent_) {
            CloseHandle(wakeEvent_);
            wakeEvent_ = nullptr;
        }
    }
}

void SpotlightOverlay::NotifyCursorMoved(int /*screenX*/, int /*screenY*/) {
    if (!enabled_.load(std::memory_order_relaxed)) return;
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

void SpotlightOverlay::RefreshParams() {
    if (!enabled_.load(std::memory_order_relaxed)) return;
    paramsDirty_.store(true, std::memory_order_release);
    if (wakeEvent_) {
        SetEvent(wakeEvent_);
    }
}

LRESULT CALLBACK SpotlightOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<SpotlightOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_MOUSEACTIVATE:
        return MA_NOACTIVATE;
    case WM_NCHITTEST:
        return HTTRANSPARENT;
    case WM_ERASEBKGND:
        return 1;
    case WM_DISPLAYCHANGE:
        if (self) {
            self->displayChanged_.store(true, std::memory_order_release);
            if (self->wakeEvent_) SetEvent(self->wakeEvent_);
        }
        return 0;
    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void SpotlightOverlay::ThreadMain() {
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
    const HRESULT hrCo = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    int vLeft   = GetSystemMetrics(SM_XVIRTUALSCREEN);
    int vTop    = GetSystemMetrics(SM_YVIRTUALSCREEN);
    int vWidth  = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    int vHeight = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));

    // WS_EX_NOREDIRECTIONBITMAP + DirectComposition: zero GDI redirection bitmap, zero PCIe copy!
    const DWORD exStyle = WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED |
                          WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW | WS_EX_NOREDIRECTIONBITMAP;
    HWND hwnd = CreateWindowExW(
        exStyle,
        kSpotlightClass,
        L"SilkMark Spotlight",
        WS_POPUP,
        vLeft, vTop, vWidth, vHeight,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (!hwnd) {
        enabled_.store(false, std::memory_order_release);
        state_.spotlightEnabled.store(false, std::memory_order_release);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return;
    }

    SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    SetLayeredWindowAttributes(hwnd, 0, 255, LWA_ALPHA);

    Microsoft::WRL::ComPtr<ID3D11Device>           d3dDevice;
    Microsoft::WRL::ComPtr<IDXGIDevice>            dxgiDevice;
    Microsoft::WRL::ComPtr<ID2D1Factory1>          d2dFactory;
    Microsoft::WRL::ComPtr<ID2D1Device>            d2dDevice;
    Microsoft::WRL::ComPtr<ID2D1DeviceContext>     d2dContext;
    Microsoft::WRL::ComPtr<IDXGISwapChain1>        swapChain;
    Microsoft::WRL::ComPtr<ID2D1Bitmap1>           targetBitmap;
    Microsoft::WRL::ComPtr<IDCompositionDevice>    dcompDevice;
    Microsoft::WRL::ComPtr<IDCompositionTarget>    dcompTarget;
    Microsoft::WRL::ComPtr<IDCompositionVisual>    dcompVisual;
    Microsoft::WRL::ComPtr<ID2D1RadialGradientBrush> radialBrush;

    float cachedRInner = -1.0f;
    float cachedROuter = -1.0f;
    float cachedDimA   = -1.0f;
    uint32_t cachedRimHex = 0xFFFFFFFFu;

    auto releaseGpu = [&]() {
        radialBrush.Reset();
        if (d2dContext) d2dContext->SetTarget(nullptr);
        targetBitmap.Reset();
        dcompVisual.Reset();
        dcompTarget.Reset();
        dcompDevice.Reset();
        swapChain.Reset();
        d2dContext.Reset();
        d2dDevice.Reset();
        d2dFactory.Reset();
        dxgiDevice.Reset();
        d3dDevice.Reset();
        cachedRInner = -1.0f;
    };

    auto bindSwapChainSurface = [&]() -> bool {
        if (d2dContext) d2dContext->SetTarget(nullptr);
        targetBitmap.Reset();
        Microsoft::WRL::ComPtr<IDXGISurface> surface;
        if (FAILED(swapChain->GetBuffer(0, IID_PPV_ARGS(&surface)))) return false;
        D2D1_BITMAP_PROPERTIES1 bp = D2D1::BitmapProperties1(
            D2D1_BITMAP_OPTIONS_TARGET | D2D1_BITMAP_OPTIONS_CANNOT_DRAW,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f
        );
        if (FAILED(d2dContext->CreateBitmapFromDxgiSurface(surface.Get(), &bp, &targetBitmap))) return false;
        d2dContext->SetTarget(targetBitmap.Get());
        d2dContext->SetUnitMode(D2D1_UNIT_MODE_PIXELS);
        d2dContext->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        return true;
    };

    auto initGpu = [&]() -> bool {
        releaseGpu();
        const UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        const D3D_FEATURE_LEVEL fls[] = {
            D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_1, D3D_FEATURE_LEVEL_10_0
        };
        HRESULT hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags,
                                       fls, ARRAYSIZE(fls), D3D11_SDK_VERSION, &d3dDevice, nullptr, nullptr);
        if (FAILED(hr)) {
            hr = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags,
                                   fls, ARRAYSIZE(fls), D3D11_SDK_VERSION, &d3dDevice, nullptr, nullptr);
            if (FAILED(hr)) return false;
        }
        if (FAILED(d3dDevice.As(&dxgiDevice))) return false;

        // Minimize DXGI frame queue latency (1 frame max) so Spotlight tracks cursor with razor-sharp immediacy!
        Microsoft::WRL::ComPtr<IDXGIDevice1> dxgiDev1;
        if (SUCCEEDED(d3dDevice.As(&dxgiDev1))) {
            dxgiDev1->SetMaximumFrameLatency(1);
        }

        D2D1_FACTORY_OPTIONS fopts{};
        if (FAILED(D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, __uuidof(ID2D1Factory1), &fopts, &d2dFactory))) return false;
        if (FAILED(d2dFactory->CreateDevice(dxgiDevice.Get(), &d2dDevice))) return false;
        if (FAILED(d2dDevice->CreateDeviceContext(D2D1_DEVICE_CONTEXT_OPTIONS_NONE, &d2dContext))) return false;

        Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
        Microsoft::WRL::ComPtr<IDXGIFactory2> dxgiFactory;
        if (FAILED(dxgiDevice->GetAdapter(&adapter))) return false;
        if (FAILED(adapter->GetParent(IID_PPV_ARGS(&dxgiFactory)))) return false;

        DXGI_SWAP_CHAIN_DESC1 scd{};
        scd.Width = static_cast<UINT>(vWidth);
        scd.Height = static_cast<UINT>(vHeight);
        scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        scd.SampleDesc.Count = 1;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        scd.BufferCount = 2;
        scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
        scd.AlphaMode = DXGI_ALPHA_MODE_PREMULTIPLIED;
        if (FAILED(dxgiFactory->CreateSwapChainForComposition(d3dDevice.Get(), &scd, nullptr, &swapChain))) return false;

        if (!bindSwapChainSurface()) return false;

        if (FAILED(DCompositionCreateDevice(dxgiDevice.Get(), IID_PPV_ARGS(&dcompDevice)))) return false;
        if (FAILED(dcompDevice->CreateTargetForHwnd(hwnd, TRUE, &dcompTarget))) return false;
        if (FAILED(dcompDevice->CreateVisual(&dcompVisual))) return false;
        if (FAILED(dcompVisual->SetContent(swapChain.Get()))) return false;
        if (FAILED(dcompTarget->SetRoot(dcompVisual.Get()))) return false;
        if (FAILED(dcompDevice->Commit())) return false;
        return true;
    };

    if (!initGpu()) {
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
        DestroyWindow(hwnd);
        enabled_.store(false, std::memory_order_release);
        state_.spotlightEnabled.store(false, std::memory_order_release);
        if (SUCCEEDED(hrCo)) CoUninitialize();
        return;
    }

    auto renderFrame = [&](int cx, int cy, bool vsync) -> bool {
        if (!d2dContext || !swapChain) return false;

        POINT screenPt{cx + vLeft, cy + vTop};
        // Position check for accurate per-monitor DPI scaling
        const float dpiScale = static_cast<float>(GetDpiForWindow(hwnd)) / 96.0f;
        (void)screenPt;

        const float rInner = std::clamp(state_.spotlightRadius.load(std::memory_order_relaxed), 70.0f, 360.0f) * dpiScale;
        const float feather = std::max(20.0f * dpiScale, rInner * 0.24f);
        const float rOuter = rInner + feather;
        const float ringW = std::max(2.6f * dpiScale, 3.0f);
        const float dimA = std::clamp(state_.spotlightDimAlpha.load(std::memory_order_relaxed), 0.25f, 0.88f);
        const int presThemeIdx = ResolveWidgetTheme(state_, state_.presenterThemeIndex.load(std::memory_order_relaxed));
        const uint32_t rimHex = GetTheme(presThemeIdx).accentPrimary;

        // Rebuild radial gradient brush ONLY when spotlight parameters or theme change (0 COM allocs during cursor move!).
        if (!radialBrush ||
            std::fabs(rInner - cachedRInner) > 0.2f ||
            std::fabs(rOuter - cachedROuter) > 0.2f ||
            std::fabs(dimA - cachedDimA) > 0.003f ||
            rimHex != cachedRimHex) {

            radialBrush.Reset();
            const D2D1_COLOR_F rimZero = HexCol(rimHex, 0.0f);
            const D2D1_COLOR_F rimGlow = HexCol(rimHex, 0.62f);

            const float sHoleEnd  = std::clamp((rInner - ringW) / rOuter, 0.0f, 0.94f);
            const float sRingPeak = std::clamp((rInner - ringW * 0.30f) / rOuter, sHoleEnd + 0.005f, 0.96f);
            const float sRingOut  = std::clamp((rInner + ringW * 0.45f) / rOuter, sRingPeak + 0.005f, 0.98f);
            const float sMid      = std::clamp((rInner + feather * 0.50f) / rOuter, sRingOut + 0.005f, 0.995f);

            const D2D1_GRADIENT_STOP stops[6] = {
                {0.0f,      rimZero},
                {sHoleEnd,  rimZero},
                {sRingPeak, rimGlow},
                {sRingOut,  D2D1::ColorF(0.0f, 0.0f, 0.0f, dimA * 0.24f)},
                {sMid,      D2D1::ColorF(0.0f, 0.0f, 0.0f, dimA * 0.68f)},
                {1.0f,      D2D1::ColorF(0.0f, 0.0f, 0.0f, dimA)},
            };

            Microsoft::WRL::ComPtr<ID2D1GradientStopCollection> stopCol;
            if (FAILED(d2dContext->CreateGradientStopCollection(
                    stops, ARRAYSIZE(stops), D2D1_GAMMA_2_2, D2D1_EXTEND_MODE_CLAMP, &stopCol))) {
                return false;
            }
            if (FAILED(d2dContext->CreateRadialGradientBrush(
                    D2D1::RadialGradientBrushProperties({0.0f, 0.0f}, {0.0f, 0.0f}, rOuter, rOuter),
                    stopCol.Get(), &radialBrush))) {
                return false;
            }

            cachedRInner = rInner;
            cachedROuter = rOuter;
            cachedDimA   = dimA;
            cachedRimHex = rimHex;
        }

        const D2D1_POINT_2F center{static_cast<float>(cx), static_cast<float>(cy)};
        radialBrush->SetCenter(center);

        d2dContext->BeginDraw();
        d2dContext->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, dimA));
        // PRIMITIVE_BLEND_COPY overwrites the cleared alpha inside the ellipse with our transparent hole + glow + feather!
        d2dContext->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_COPY);
        d2dContext->FillEllipse(D2D1::Ellipse(center, rOuter, rOuter), radialBrush.Get());
        d2dContext->SetPrimitiveBlend(D2D1_PRIMITIVE_BLEND_SOURCE_OVER);
        const HRESULT hrDraw = d2dContext->EndDraw();
        if (hrDraw == D2DERR_RECREATE_TARGET) {
            return false;
        }

        const HRESULT hrPres = swapChain->Present(vsync ? 1u : 0u, 0u);
        if (hrPres == DXGI_ERROR_DEVICE_REMOVED || hrPres == DXGI_ERROR_DEVICE_RESET) {
            return false;
        }
        return SUCCEEDED(hrDraw) && SUCCEEDED(hrPres);
    };

    // Present initial frame immediately before showing window so there is zero flash.
    POINT initPt{};
    GetCursorPos(&initPt);
    int lastCx = initPt.x - vLeft;
    int lastCy = initPt.y - vTop;
    paramsDirty_.store(false, std::memory_order_relaxed);
    renderFrame(lastCx, lastCy, false);
    ShowWindow(hwnd, SW_SHOWNOACTIVATE);

    auto pumpMessages = [&]() {
        MSG msg{};
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    };

    while (!stopRequested_.load(std::memory_order_acquire)) {
        pumpMessages();

        // Sleep INFINITE (0.00% CPU!) until mouse moves, parameters change, display resizes, or stop requested.
        MsgWaitForMultipleObjects(1, &wakeEvent_, FALSE, INFINITE, QS_ALLINPUT);
        if (stopRequested_.load(std::memory_order_acquire)) break;

        // Inner VSync tracking loop: runs at full monitor refresh rate (120/144/240Hz) while cursor is moving,
        // and immediately exits back to INFINITE sleep the instant cursor becomes stationary!
        while (!stopRequested_.load(std::memory_order_acquire)) {
            pumpMessages();

            if (displayChanged_.exchange(false, std::memory_order_acq_rel)) {
                const int nl = GetSystemMetrics(SM_XVIRTUALSCREEN);
                const int nt = GetSystemMetrics(SM_YVIRTUALSCREEN);
                const int nw = std::max(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
                const int nh = std::max(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
                if (nl != vLeft || nt != vTop || nw != vWidth || nh != vHeight) {
                    vLeft = nl; vTop = nt; vWidth = nw; vHeight = nh;
                    SetWindowPos(hwnd, HWND_TOPMOST, vLeft, vTop, vWidth, vHeight, SWP_NOACTIVATE);
                    if (swapChain) {
                        if (d2dContext) d2dContext->SetTarget(nullptr);
                        targetBitmap.Reset();
                        if (FAILED(swapChain->ResizeBuffers(0, static_cast<UINT>(vWidth), static_cast<UINT>(vHeight),
                                                            DXGI_FORMAT_UNKNOWN, 0)) ||
                            !bindSwapChainSurface()) {
                            initGpu();
                        }
                        if (dcompDevice) dcompDevice->Commit();
                    }
                    paramsDirty_.store(true, std::memory_order_release);
                }
            }

            POINT cur{};
            GetCursorPos(&cur);
            const int cx = cur.x - vLeft;
            const int cy = cur.y - vTop;
            const bool dirty = paramsDirty_.exchange(false, std::memory_order_acq_rel);

            if (!dirty && cx == lastCx && cy == lastCy) {
                break; // Stationary -> return to 0.00% CPU sleep!
            }

            if (!renderFrame(cx, cy, true /* VSync locked! */)) {
                if (!initGpu()) {
                    Sleep(16);
                    break;
                }
                paramsDirty_.store(true, std::memory_order_release);
                continue;
            }
            lastCx = cx;
            lastCy = cy;
        }
    }

    ShowWindow(hwnd, SW_HIDE);
    releaseGpu();
    SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
    DestroyWindow(hwnd);
    if (SUCCEEDED(hrCo)) CoUninitialize();
}

// ===========================================================================
// KeycastOverlay
// ===========================================================================
KeycastOverlay* KeycastOverlay::s_instance_ = nullptr;

KeycastOverlay::KeycastOverlay(SharedState& state) : state_(state) {}

KeycastOverlay::~KeycastOverlay() {
    Shutdown();
}

bool KeycastOverlay::Initialize(HINSTANCE hInstance) {
    hInstance_ = hInstance;
    s_instance_ = this;
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2dFactory_.GetAddressOf());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory),
                        reinterpret_cast<IUnknown**>(dwriteFactory_.GetAddressOf()));

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.lpszClassName = kKeycastClass;
    RegisterClassExW(&wc);
    return true;
}

void KeycastOverlay::Shutdown() {
    SetEnabled(false);
    DestroyOverlayWindow();
    fmtBadge_.Reset();
    fmtKey_.Reset();
    brush_.Reset();
    dcRt_.Reset();
    dwriteFactory_.Reset();
    d2dFactory_.Reset();
    if (s_instance_ == this) s_instance_ = nullptr;
}

void KeycastOverlay::SetEnabled(bool enabled) {
    if (enabled_ == enabled) return;
    enabled_ = enabled;
    state_.keycastEnabled.store(enabled, std::memory_order_release);

    if (enabled_) {
        EnsureOverlayWindow();
        if (!kbdHook_) {
            kbdHook_ = SetWindowsHookExW(WH_KEYBOARD_LL, LowLevelKeyboardProc, hInstance_, 0);
        }
    } else {
        if (kbdHook_) {
            UnhookWindowsHookEx(kbdHook_);
            kbdHook_ = nullptr;
        }
        pills_.clear();
        if (hwnd_ && timerRunning_) {
            KillTimer(hwnd_, kKeycastTimer);
            timerRunning_ = false;
        }
        DestroyOverlayWindow();
    }
}

void KeycastOverlay::PushDemoKey(const std::wstring& label) {
    EnsureOverlayWindow();
    PushKeyLabel(label);
}

LRESULT CALLBACK KeycastOverlay::LowLevelKeyboardProc(int nCode, WPARAM wParam, LPARAM lParam) {
    if (nCode == HC_ACTION && s_instance_ && s_instance_->enabled_ &&
        (wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN)) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
        if (kb && !(kb->flags & LLKHF_INJECTED) && s_instance_->hwnd_) {
            PostMessageW(s_instance_->hwnd_, WM_APP_KEYCAST_KEY, kb->vkCode, kb->scanCode);
        }
    }
    return CallNextHookEx(nullptr, nCode, wParam, lParam);
}

void KeycastOverlay::HandleKeyEvent(uint32_t vk, uint32_t /*scanCode*/) {
    if (!enabled_ || state_.recordingShortcut.load(std::memory_order_acquire)) return;
    if (IsModifierVk(vk)) return; // Show modifiers together with their target key!

    const bool ctrl  = IsCtrlPressed();
    const bool alt   = IsAltPressed();
    const bool shift = IsShiftPressed();
    const bool win   = ((GetAsyncKeyState(VK_LWIN) | GetAsyncKeyState(VK_RWIN)) & 0x8000) != 0;
    const bool hasCombo = ctrl || alt || win || (shift && IsSpecialOrFnVk(vk));
    const bool isSpecial = IsSpecialOrFnVk(vk);

    if (state_.keycastCombosOnly.load(std::memory_order_relaxed) && !hasCombo && !isSpecial) {
        return; // Privacy mode: hide plain typing!
    }

    const std::wstring keyName = FormatKeycastVk(vk);
    if (keyName.empty()) return;

    std::wstring label;
    auto add = [&](const wchar_t* part) {
        if (!label.empty()) label += L" + ";
        label += part;
    };
    if (ctrl)  add(L"Ctrl");
    if (win)   add(L"Win");
    if (alt)   add(L"Alt");
    if (shift && (hasCombo || isSpecial)) add(L"Shift");
    add(keyName.c_str());

    PushKeyLabel(label);
}

void KeycastOverlay::PushKeyLabel(const std::wstring& label) {
    if (label.empty() || !hwnd_) return;
    const uint64_t now = GetTickCount64();

    // Collapse rapid repeats of the exact same key within 1.1 seconds into "Key ×N".
    if (!pills_.empty() && pills_.back().label == label && (now - pills_.back().updatedTick) < 1100) {
        pills_.back().repeatCount = std::min(99, pills_.back().repeatCount + 1);
        pills_.back().updatedTick = now;
    } else {
        pills_.push_back(KeyPill{label, 1, now, now, -1, 0.0f, 0.0f});
        while (pills_.size() > 4) {
            pills_.pop_front();
        }
    }

    if (!timerRunning_) {
        // 10ms interval avoids Windows rounding 16ms up to 31.25ms (2 ticks), keeping fade/slide ~64 FPS!
        SetTimer(hwnd_, kKeycastTimer, 10, nullptr);
        timerRunning_ = true;
    }
    RenderFrame();
}

void KeycastOverlay::EnsureOverlayWindow() {
    if (hwnd_ || !hInstance_) return;
    hwnd_ = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TRANSPARENT | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        kKeycastClass,
        L"SilkMark KeyCast",
        WS_POPUP,
        0, 0, 10, 10,
        nullptr, nullptr, hInstance_, nullptr
    );
    if (hwnd_) {
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(this));
    }
}

void KeycastOverlay::DestroyOverlayWindow() {
    if (hwnd_) {
        if (timerRunning_) {
            KillTimer(hwnd_, kKeycastTimer);
            timerRunning_ = false;
        }
        SetWindowLongPtrW(hwnd_, GWLP_USERDATA, 0);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    brush_.Reset();
    dcRt_.Reset();
    if (memDC_) {
        if (oldBmp_) SelectObject(memDC_, oldBmp_);
        DeleteDC(memDC_);
        memDC_ = nullptr;
        oldBmp_ = nullptr;
    }
    if (dibBmp_) {
        DeleteObject(dibBmp_);
        dibBmp_ = nullptr;
    }
    bufW_ = 0;
    bufH_ = 0;
}

void KeycastOverlay::EnsureBackBuffer(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (memDC_ && dibBmp_ && bufW_ == w && bufH_ == h) return;

    if (memDC_) {
        if (oldBmp_) SelectObject(memDC_, oldBmp_);
        DeleteDC(memDC_);
        memDC_ = nullptr;
        oldBmp_ = nullptr;
    }
    if (dibBmp_) {
        DeleteObject(dibBmp_);
        dibBmp_ = nullptr;
    }

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screenDC = GetDC(nullptr);
    memDC_ = CreateCompatibleDC(screenDC);
    dibBmp_ = CreateDIBSection(screenDC, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, screenDC);
    if (memDC_ && dibBmp_) {
        oldBmp_ = SelectObject(memDC_, dibBmp_);
        bufW_ = w;
        bufH_ = h;
    }
}

void KeycastOverlay::EnsureTextFormats(float dpi) {
    if (fmtKey_ && fmtBadge_ && std::fabs(dpi - fmtDpi_) < 0.02f) return;
    fmtKey_.Reset();
    fmtBadge_.Reset();
    fmtDpi_ = dpi;

    dwriteFactory_->CreateTextFormat(L"Consolas", nullptr, DWRITE_FONT_WEIGHT_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     17.0f * dpi, L"zh-CN", &fmtKey_);
    if (fmtKey_) {
        fmtKey_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmtKey_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
    dwriteFactory_->CreateTextFormat(L"Microsoft YaHei UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD,
                                     DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL,
                                     12.0f * dpi, L"zh-CN", &fmtBadge_);
    if (fmtBadge_) {
        fmtBadge_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
        fmtBadge_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
    }
}

void KeycastOverlay::RenderFrame() {
    if (!hwnd_ || !d2dFactory_ || !dwriteFactory_) return;

    const uint64_t now = GetTickCount64();
    constexpr uint64_t kHoldMs = 1550;
    constexpr uint64_t kFadeMs = 350;
    while (!pills_.empty() && (now - pills_.front().updatedTick) >= (kHoldMs + kFadeMs)) {
        pills_.pop_front();
    }

    if (pills_.empty()) {
        if (timerRunning_) {
            KillTimer(hwnd_, kKeycastTimer);
            timerRunning_ = false;
        }
        if (!enabled_) {
            // If triggered via PushDemoKey while disabled, release 100% of temporary window & GDI buffer!
            DestroyOverlayWindow();
        } else {
            ShowWindow(hwnd_, SW_HIDE);
        }
        return;
    }

    // Find monitor under cursor so KeyCast always follows your active display & per-monitor DPI.
    POINT cur{};
    GetCursorPos(&cur);
    HMONITOR hMon = MonitorFromPoint(cur, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    RECT work{};
    if (GetMonitorInfoW(hMon, &mi)) work = mi.rcWork;
    else SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    // Query accurate per-monitor DPI via window anchored on the target monitor.
    RECT wr{};
    GetWindowRect(hwnd_, &wr);
    if (wr.left < work.left || wr.left >= work.right || wr.top < work.top || wr.top >= work.bottom) {
        SetWindowPos(hwnd_, HWND_TOPMOST, work.left + 32, work.bottom - 100, 0, 0,
                     SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOREDRAW);
    }
    const float dpi = static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f;
    EnsureTextFormats(dpi);

    const int winW = std::min<int>(work.right - work.left - 32, static_cast<int>(std::lround(760.0f * dpi)));
    const int winH = static_cast<int>(std::lround(74.0f * dpi));

    EnsureBackBuffer(winW, winH);
    if (!memDC_) return;

    if (!dcRt_) {
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f, 96.0f,
            D2D1_RENDER_TARGET_USAGE_GDI_COMPATIBLE
        );
        if (FAILED(d2dFactory_->CreateDCRenderTarget(&props, &dcRt_))) return;
        dcRt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), &brush_);
    }

    const int presThemeIdx = ResolveWidgetTheme(state_, state_.presenterThemeIndex.load(std::memory_order_relaxed));
    const ThemePalette& th = GetTheme(presThemeIdx);
    const float pillH = 44.0f * dpi;
    const float pillGap = 10.0f * dpi;
    const float padX = 18.0f * dpi;

    struct Measured {
        std::wstring text;
        float w;
        float alpha;
        float slideY;
    };
    std::vector<Measured> items;
    items.reserve(pills_.size());
    float totalW = 0.0f;

    for (auto& p : pills_) {
        std::wstring txt = p.label;
        if (p.repeatCount > 1) {
            txt += L" ×" + std::to_wstring(p.repeatCount);
        }

        // Measure IDWriteTextLayout ONLY when repeatCount or DPI changed (0 COM allocations per animation frame!).
        if (p.measuredRepeat != p.repeatCount || std::fabs(p.measuredDpi - dpi) > 0.02f) {
            float w = static_cast<float>(txt.size()) * 10.5f * dpi + padX * 2.0f;
            Microsoft::WRL::ComPtr<IDWriteTextLayout> tl;
            if (SUCCEEDED(dwriteFactory_->CreateTextLayout(txt.c_str(), static_cast<UINT32>(txt.size()),
                                                           fmtKey_.Get(), 500.0f * dpi, pillH, &tl)) && tl) {
                DWRITE_TEXT_METRICS tm{};
                if (SUCCEEDED(tl->GetMetrics(&tm))) {
                    w = std::max(54.0f * dpi, tm.widthIncludingTrailingWhitespace + padX * 2.0f);
                }
            }
            p.cachedWidthPx = w;
            p.measuredRepeat = p.repeatCount;
            p.measuredDpi = dpi;
        }

        const uint64_t age = (now >= p.updatedTick) ? (now - p.updatedTick) : 0;
        float a = 1.0f;
        if (age > kHoldMs) {
            a = std::clamp(1.0f - static_cast<float>(age - kHoldMs) / static_cast<float>(kFadeMs), 0.0f, 1.0f);
        }
        const uint64_t bornAge = (now >= p.createdTick) ? (now - p.createdTick) : 0;
        const float popT = std::clamp(static_cast<float>(bornAge) / 110.0f, 0.0f, 1.0f);
        const float slideY = (1.0f - popT) * (1.0f - popT) * 10.0f * dpi;

        if (!items.empty()) totalW += pillGap;
        totalW += p.cachedWidthPx;
        items.push_back(Measured{std::move(txt), p.cachedWidthPx, a * popT, slideY});
    }

    RECT bindRc{0, 0, winW, winH};
    if (FAILED(dcRt_->BindDC(memDC_, &bindRc))) return;
    dcRt_->BeginDraw();
    dcRt_->Clear(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.0f));

    const int posMode = state_.keycastPosition.load(std::memory_order_relaxed); // 0=center, 1=left, 2=right
    float curX = (static_cast<float>(winW) - totalW) * 0.5f;
    if (posMode == 1) curX = 12.0f * dpi;
    else if (posMode == 2) curX = std::max(12.0f * dpi, static_cast<float>(winW) - totalW - 12.0f * dpi);

    const float baseY = (static_cast<float>(winH) - pillH) * 0.5f;
    const uint32_t bgRgb = th.isLight ? 0xF8FAFC : 0x111827;
    const uint32_t fgRgb = th.isLight ? 0x0F172A : 0xF8FAFC;

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& m = items[i];
        const bool isNewest = (i + 1 == items.size());
        const float py = baseY + m.slideY;
        D2D1_RECT_F r = D2D1::RectF(curX, py, curX + m.w, py + pillH);
        D2D1_ROUNDED_RECT rr = D2D1::RoundedRect(r, 11.0f * dpi, 11.0f * dpi);

        // Soft drop shadow
        D2D1_ROUNDED_RECT sh = D2D1::RoundedRect(
            D2D1::RectF(r.left, r.top + 3.0f * dpi, r.right, r.bottom + 4.0f * dpi),
            11.0f * dpi, 11.0f * dpi);
        brush_->SetColor(D2D1::ColorF(0.0f, 0.0f, 0.0f, 0.34f * m.alpha));
        dcRt_->FillRoundedRectangle(sh, brush_.Get());

        // Frosted keycap body
        brush_->SetColor(HexCol(bgRgb, (th.isLight ? 0.92f : 0.88f) * m.alpha));
        dcRt_->FillRoundedRectangle(rr, brush_.Get());

        // Crisp accent rim on latest keycap
        brush_->SetColor(HexCol(isNewest ? th.accentPrimary : th.borderRgb, (isNewest ? 0.90f : 0.45f) * m.alpha));
        dcRt_->DrawRoundedRectangle(rr, brush_.Get(), (isNewest ? 1.8f : 1.1f) * dpi);

        brush_->SetColor(HexCol(fgRgb, m.alpha));
        dcRt_->DrawTextW(m.text.c_str(), static_cast<UINT32>(m.text.size()), fmtKey_.Get(), r, brush_.Get());
        curX += m.w + pillGap;
    }

    dcRt_->EndDraw();

    int dstX = work.left + (work.right - work.left - winW) / 2;
    if (posMode == 1) dstX = work.left + static_cast<int>(24.0f * dpi);
    else if (posMode == 2) dstX = work.right - winW - static_cast<int>(24.0f * dpi);
    const int dstY = work.bottom - winH - static_cast<int>(26.0f * dpi);

    POINT srcPt{0, 0};
    POINT dstPt{dstX, dstY};
    SIZE sz{winW, winH};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd_, nullptr, &dstPt, &sz, memDC_, &srcPt, 0, &bf, ULW_ALPHA);
    if (!IsWindowVisible(hwnd_)) {
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
}

LRESULT CALLBACK KeycastOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* self = reinterpret_cast<KeycastOverlay*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (!self) return DefWindowProcW(hwnd, msg, wParam, lParam);
    if (msg == WM_APP_KEYCAST_KEY) {
        self->HandleKeyEvent(static_cast<uint32_t>(wParam), static_cast<uint32_t>(lParam));
        return 0;
    }
    if (msg == WM_TIMER && wParam == kKeycastTimer) {
        self->RenderFrame();
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

} // namespace silk::presenter
