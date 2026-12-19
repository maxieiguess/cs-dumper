#include "Overlay.hpp"

#include <dwmapi.h>

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <vector>

#include <imgui.h>
#include <imgui_impl_dx11.h>
#include <imgui_impl_win32.h>

extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

namespace li {
namespace {
constexpr wchar_t kClassName[] = L"LithiumOverlayWindow";
}

LRESULT CALLBACK Overlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) return TRUE;
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

Overlay::Overlay() {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kClassName;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return;

    hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TRANSPARENT,
                            kClassName, L"lithium", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, wc.hInstance, nullptr);
    if (!hwnd_) return;
    SetLayeredWindowAttributes(hwnd_, 0, 255, LWA_ALPHA);
    const MARGINS margins{-1, -1, -1, -1};
    DwmExtendFrameIntoClientArea(hwnd_, &margins);

    // Sized to the primary monitor first so the swap chain has a valid size.
    width_ = static_cast<UINT>(GetSystemMetrics(SM_CXSCREEN));
    height_ = static_cast<UINT>(GetSystemMetrics(SM_CYSCREEN));
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, static_cast<int>(width_), static_cast<int>(height_), SWP_NOACTIVATE);

    if (!CreateDevice()) return;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::GetIO().IniFilename = nullptr;
    if (!ImGui_ImplWin32_Init(hwnd_)) return;
    if (!ImGui_ImplDX11_Init(device_.Get(), context_.Get())) {
        ImGui_ImplWin32_Shutdown();
        return;
    }
    imguiReady_ = true;
    ok_ = true;
}

Overlay::~Overlay() {
    if (imguiReady_) {
        ImGui_ImplDX11_Shutdown();
        ImGui_ImplWin32_Shutdown();
    }
    if (ImGui::GetCurrentContext()) ImGui::DestroyContext();
    ReleaseTarget();
    swapChain_.Reset();
    context_.Reset();
    device_.Reset();
    if (timer_) CloseHandle(timer_);
    if (hwnd_) DestroyWindow(hwnd_);
    UnregisterClassW(kClassName, GetModuleHandleW(nullptr));
}

bool Overlay::CreateDevice() {
    DXGI_SWAP_CHAIN_DESC sd{};
    sd.BufferCount = 2;
    sd.BufferDesc.Width = width_;
    sd.BufferDesc.Height = height_;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate = {60, 1};
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd_;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL got{};
    HRESULT hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2,
                                               D3D11_SDK_VERSION, &sd, &swapChain_, &device_, &got, &context_);
    if (FAILED(hr)) {
        hr = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
                                           &sd, &swapChain_, &device_, &got, &context_);
    }
    if (FAILED(hr)) return false;
    {   // one queued frame at most keeps the overlay animations in step with what the screen shows
        Microsoft::WRL::ComPtr<IDXGIDevice1> dxgi;
        if (SUCCEEDED(device_.As(&dxgi))) {
            dxgi->SetMaximumFrameLatency(1);
            dxgi->SetGPUThreadPriority(7);  // keep the overlay's GPU work from queueing behind the game's
        }
    }
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
    QueryPerformanceFrequency(&qpcFreq_);
    frameTicks_ = qpcFreq_.QuadPart / 60;
    CreateTarget();
    return target_ != nullptr;
}

void Overlay::CreateTarget() {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> back;
    if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
        device_->CreateRenderTargetView(back.Get(), nullptr, &target_);
    }
}

void Overlay::ReleaseTarget() { target_.Reset(); }

void Overlay::Resize(UINT w, UINT h) {
    if (w == 0 || h == 0 || !swapChain_) return;
    ReleaseTarget();
    swapChain_->ResizeBuffers(0, w, h, DXGI_FORMAT_UNKNOWN, 0);
    width_ = w;
    height_ = h;
    CreateTarget();
}

bool Overlay::PumpMessages() {
    MSG msg;
    while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
        if (msg.message == WM_QUIT) return false;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return true;
}

void Overlay::Place(const RECT& target, bool visible) {
    if (!hwnd_) return;
    if (!visible) {
        if (shown_) ShowWindow(hwnd_, SW_HIDE);
        shown_ = false;
        return;
    }
    const int w = target.right - target.left;
    const int h = target.bottom - target.top;
    if (w < 16 || h < 16) return;
    RECT cur{};
    GetWindowRect(hwnd_, &cur);
    if (!shown_ || cur.left != target.left || cur.top != target.top || cur.right - cur.left != w ||
        cur.bottom - cur.top != h) {
        SetWindowPos(hwnd_, HWND_TOPMOST, target.left, target.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
    shown_ = true;
    if (static_cast<UINT>(w) != width_ || static_cast<UINT>(h) != height_) Resize(static_cast<UINT>(w), static_cast<UINT>(h));
}

void Overlay::SetInteractive(bool interactive, HWND returnFocusTo) {
    if (!hwnd_ || interactive == interactive_) return;
    interactive_ = interactive;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if (interactive) ex &= ~(WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    else ex |= (WS_EX_TRANSPARENT | WS_EX_NOACTIVATE);
    SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex);
    SetWindowPos(hwnd_, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_FRAMECHANGED);
    if (interactive) SetForegroundWindow(hwnd_);
    else if (returnFocusTo) SetForegroundWindow(returnFocusTo);
}

void Overlay::BeginFrame() {
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();
}

namespace {
bool WriteBmp(const wchar_t* path, const std::vector<uint8_t>& bgra, UINT w, UINT h) {
    BITMAPFILEHEADER fh{};
    BITMAPINFOHEADER ih{};
    ih.biSize = sizeof(ih);
    ih.biWidth = static_cast<LONG>(w);
    ih.biHeight = -static_cast<LONG>(h);  // top-down
    ih.biPlanes = 1;
    ih.biBitCount = 32;
    ih.biCompression = BI_RGB;
    ih.biSizeImage = static_cast<DWORD>(bgra.size());
    fh.bfType = 0x4D42;
    fh.bfOffBits = sizeof(fh) + sizeof(ih);
    fh.bfSize = fh.bfOffBits + ih.biSizeImage;
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(reinterpret_cast<const char*>(&fh), sizeof(fh));
    out.write(reinterpret_cast<const char*>(&ih), sizeof(ih));
    out.write(reinterpret_cast<const char*>(bgra.data()), static_cast<std::streamsize>(bgra.size()));
    return static_cast<bool>(out);
}
}  // namespace

void Overlay::EndFrame(const wchar_t* capturePath) {
    ImGui::Render();
    const float clear[4] = {0.f, 0.f, 0.f, 0.f};
    ID3D11RenderTargetView* rtv = target_.Get();
    context_->OMSetRenderTargets(1, &rtv, nullptr);
    context_->ClearRenderTargetView(rtv, clear);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    if (capturePath) {
        Microsoft::WRL::ComPtr<ID3D11Texture2D> back;
        if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&back)))) {
            D3D11_TEXTURE2D_DESC d{};
            back->GetDesc(&d);
            d.Usage = D3D11_USAGE_STAGING;
            d.BindFlags = 0;
            d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
            d.MiscFlags = 0;
            Microsoft::WRL::ComPtr<ID3D11Texture2D> stage;
            D3D11_MAPPED_SUBRESOURCE m{};
            if (SUCCEEDED(device_->CreateTexture2D(&d, nullptr, &stage))) {
                context_->CopyResource(stage.Get(), back.Get());
                if (SUCCEEDED(context_->Map(stage.Get(), 0, D3D11_MAP_READ, 0, &m))) {
                    std::vector<uint8_t> px(static_cast<size_t>(d.Width) * d.Height * 4);
                    const uint8_t bgc[3] = {62, 58, 56};  // b, g, r of the backdrop
                    for (UINT y = 0; y < d.Height; ++y) {
                        const uint8_t* src = static_cast<const uint8_t*>(m.pData) + static_cast<size_t>(y) * m.RowPitch;
                        uint8_t* dst = px.data() + static_cast<size_t>(y) * d.Width * 4;
                        for (UINT x = 0; x < d.Width; ++x) {
                            const int a = src[x * 4 + 3];
                            const int inv = 255 - a;
                            dst[x * 4 + 0] = static_cast<uint8_t>(std::min(255, src[x * 4 + 2] + bgc[0] * inv / 255));  // b
                            dst[x * 4 + 1] = static_cast<uint8_t>(std::min(255, src[x * 4 + 1] + bgc[1] * inv / 255));  // g
                            dst[x * 4 + 2] = static_cast<uint8_t>(std::min(255, src[x * 4 + 0] + bgc[2] * inv / 255));  // r
                            dst[x * 4 + 3] = 255;
                        }
                    }
                    context_->Unmap(stage.Get(), 0);
                    WriteBmp(capturePath, px, d.Width, d.Height);
                }
            }
        }
    }
    // Not vsynced inside Present: with a game running borderless underneath, a vsynced present can wait behind the
    // game's own frames and make the overlay's animations step. Frames are paced to the display refresh instead.
    swapChain_->Present(0, 0);
    if (!capturePath) Pace();
}

void Overlay::Pace() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    if (now.QuadPart - lastRateCheck_ > 2 * qpcFreq_.QuadPart) {  // refresh rate can change (monitor, power mode)
        lastRateCheck_ = now.QuadPart;
        DWM_TIMING_INFO info{};
        info.cbSize = sizeof(info);
        if (SUCCEEDED(DwmGetCompositionTimingInfo(nullptr, &info)) && info.rateRefresh.uiDenominator > 0 && info.rateRefresh.uiNumerator > 0) {
            const double hz = static_cast<double>(info.rateRefresh.uiNumerator) / static_cast<double>(info.rateRefresh.uiDenominator);
            if (hz >= 24.0 && hz <= 500.0) frameTicks_ = static_cast<LONGLONG>(static_cast<double>(qpcFreq_.QuadPart) / hz);
        }
    }
    if (nextFrame_.QuadPart == 0) nextFrame_ = now;
    nextFrame_.QuadPart += frameTicks_;
    if (nextFrame_.QuadPart < now.QuadPart - frameTicks_) nextFrame_ = now;  // fell behind: do not burst to catch up

    const auto remainingTicks = [&] {
        LARGE_INTEGER t;
        QueryPerformanceCounter(&t);
        return nextFrame_.QuadPart - t.QuadPart;
    };
    LONGLONG left = remainingTicks();
    if (left > qpcFreq_.QuadPart / 1000 * 2 && timer_) {  // sleep through all but the last ~1.5 ms, then spin
        LARGE_INTEGER due;
        due.QuadPart = -((left - qpcFreq_.QuadPart * 3 / 2000) * 10000000LL / qpcFreq_.QuadPart);
        if (due.QuadPart < 0 && SetWaitableTimer(timer_, &due, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 20);
    }
    while (remainingTicks() > 0) YieldProcessor();
}

}  // namespace li
