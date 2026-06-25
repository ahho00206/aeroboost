// AeroBoost - Dx11Backend.cpp
// Adapted from Dear ImGui's examples/example_win32_directx11.
#include "Dx11Backend.h"

#include "imgui.h"
#include "imgui_impl_dx11.h"

#include "../util/Logger.h"

namespace aeroboost::ui {

Dx11Backend::~Dx11Backend() { Shutdown(); }

bool Dx11Backend::Init(HWND hwnd) {
    if (!CreateDevice(hwnd)) {
        Logger::Error("DX11: device/swap-chain creation failed.");
        return false;
    }
    if (!ImGui_ImplDX11_Init(device_, context_)) {
        Logger::Error("DX11: ImGui_ImplDX11_Init failed.");
        return false;
    }
    initialized_ = true;
    Logger::Info("DX11: renderer initialized.");
    return true;
}

void Dx11Backend::Shutdown() {
    if (initialized_) {
        ImGui_ImplDX11_Shutdown();
        initialized_ = false;
    }
    CleanupRenderTarget();
    if (swapChain_) { swapChain_->Release(); swapChain_ = nullptr; }
    if (context_) { context_->Release(); context_ = nullptr; }
    if (device_) { device_->Release(); device_ = nullptr; }
}

void Dx11Backend::NewFrame() { ImGui_ImplDX11_NewFrame(); }

void Dx11Backend::RenderAndPresent(const float clearColor[4]) {
    context_->OMSetRenderTargets(1, &rtv_, nullptr);
    context_->ClearRenderTargetView(rtv_, clearColor);
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
    swapChain_->Present(1, 0);  // present with vsync
}

void Dx11Backend::Resize(unsigned int width, unsigned int height) {
    if (device_ == nullptr || width == 0 || height == 0) {
        return;
    }
    CleanupRenderTarget();
    swapChain_->ResizeBuffers(0, width, height, DXGI_FORMAT_UNKNOWN, 0);
    CreateRenderTarget();
}

bool Dx11Backend::CreateDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC sd = {};
    sd.BufferCount = 2;
    sd.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.BufferDesc.RefreshRate.Numerator = 60;
    sd.BufferDesc.RefreshRate.Denominator = 1;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.OutputWindow = hwnd;
    sd.SampleDesc.Count = 1;
    sd.Windowed = TRUE;
    sd.SwapEffect = DXGI_SWAP_EFFECT_DISCARD;

    const D3D_FEATURE_LEVEL levels[] = {D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL obtained = D3D_FEATURE_LEVEL_11_0;
    HRESULT hr = D3D11CreateDeviceAndSwapChain(
        nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
        &sd, &swapChain_, &device_, &obtained, &context_);
    if (hr == DXGI_ERROR_UNSUPPORTED) {  // fall back to WARP software renderer
        hr = D3D11CreateDeviceAndSwapChain(
            nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0, levels, 2, D3D11_SDK_VERSION,
            &sd, &swapChain_, &device_, &obtained, &context_);
    }
    if (FAILED(hr)) {
        return false;
    }
    CreateRenderTarget();
    return true;
}

void Dx11Backend::CreateRenderTarget() {
    ID3D11Texture2D* backBuffer = nullptr;
    if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(&backBuffer))) && backBuffer) {
        device_->CreateRenderTargetView(backBuffer, nullptr, &rtv_);
        backBuffer->Release();
    }
}

void Dx11Backend::CleanupRenderTarget() {
    if (rtv_) { rtv_->Release(); rtv_ = nullptr; }
}

}  // namespace aeroboost::ui
