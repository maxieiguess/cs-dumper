#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

namespace li {

// Transparent topmost layered window + D3D11 swap chain + ImGui backends. All resources are RAII.
class Overlay {
public:
    Overlay();
    ~Overlay();
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    bool Ok() const { return ok_; }
    // Pumps messages. Returns false after WM_QUIT.
    bool PumpMessages();
    // Places the overlay over `target` (a screen-space RECT) or hides it when `visible` is false.
    void Place(const RECT& target, bool visible);
    // Click-through is off while the menu is open.
    void SetInteractive(bool interactive, HWND returnFocusTo);
    void BeginFrame();
    // When capturePath is set, the rendered frame is also written as a BMP (composited over grey).
    void EndFrame(const wchar_t* capturePath = nullptr);
    SIZE Size() const { return {static_cast<LONG>(width_), static_cast<LONG>(height_)}; }

    HWND Hwnd() const { return hwnd_; }
    ID3D11Device* Device() const { return device_.Get(); }

private:
    static LRESULT CALLBACK WndProc(HWND, UINT, WPARAM, LPARAM);
    bool CreateDevice();
    void CreateTarget();
    void ReleaseTarget();
    void Resize(UINT w, UINT h);
    void Pace();  // frame limiter: one frame per display refresh without blocking inside Present

    HWND hwnd_ = nullptr;
    bool ok_ = false;
    bool imguiReady_ = false;
    bool interactive_ = false;
    bool shown_ = false;
    UINT width_ = 0;
    UINT height_ = 0;
    HANDLE timer_ = nullptr;
    LARGE_INTEGER qpcFreq_{};
    LARGE_INTEGER nextFrame_{};
    LONGLONG frameTicks_ = 0;
    LONGLONG lastRateCheck_ = 0;
    Microsoft::WRL::ComPtr<ID3D11Device> device_;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> context_;
    Microsoft::WRL::ComPtr<IDXGISwapChain> swapChain_;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> target_;
};

}  // namespace li
