// AeroBoost - Dx11Backend.h
#pragma once

#include <d3d11.h>

#include "RenderBackend.h"

namespace aeroboost::ui {

class Dx11Backend final : public IRenderBackend {
public:
    ~Dx11Backend() override;

    bool Init(HWND hwnd) override;
    void Shutdown() override;
    void NewFrame() override;
    void RenderAndPresent(const float clearColor[4]) override;
    void Resize(unsigned int width, unsigned int height) override;

    [[nodiscard]] RenderApi Api() const noexcept override { return RenderApi::Dx11; }
    [[nodiscard]] const char* Name() const noexcept override { return "Direct3D 11"; }

private:
    bool CreateDevice(HWND hwnd);
    void CreateRenderTarget();
    void CleanupRenderTarget();

    ID3D11Device* device_ = nullptr;
    ID3D11DeviceContext* context_ = nullptr;
    IDXGISwapChain* swapChain_ = nullptr;
    ID3D11RenderTargetView* rtv_ = nullptr;
    bool initialized_ = false;
};

}  // namespace aeroboost::ui
