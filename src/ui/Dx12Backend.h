// AeroBoost - Dx12Backend.h
#pragma once

#include <d3d12.h>
#include <dxgi1_4.h>

#include <memory>

#include "RenderBackend.h"

namespace aeroboost::ui {

// Free-list SRV descriptor allocator required by the 1.92 DX12 backend
// (defined in the .cpp; held by pointer to keep this header light).
struct Dx12DescriptorHeapAllocator;

class Dx12Backend final : public IRenderBackend {
public:
    Dx12Backend();
    ~Dx12Backend() override;

    bool Init(HWND hwnd) override;
    void Shutdown() override;
    void NewFrame() override;
    void RenderAndPresent(const float clearColor[4]) override;
    void Resize(unsigned int width, unsigned int height) override;

    [[nodiscard]] RenderApi Api() const noexcept override { return RenderApi::Dx12; }
    [[nodiscard]] const char* Name() const noexcept override { return "Direct3D 12"; }

    static constexpr int kFramesInFlight = 2;
    static constexpr int kBackBuffers = 2;
    static constexpr int kSrvHeapSize = 64;

private:
    struct FrameContext {
        ID3D12CommandAllocator* commandAllocator = nullptr;
        UINT64 fenceValue = 0;
    };

    bool CreateDevice(HWND hwnd);
    void CreateRenderTarget();
    void CleanupRenderTarget();
    void WaitForPendingOperations();
    FrameContext* WaitForNextFrameContext();

    FrameContext frameContexts_[kFramesInFlight] = {};
    UINT frameIndex_ = 0;

    ID3D12Device* device_ = nullptr;
    ID3D12DescriptorHeap* rtvHeap_ = nullptr;
    ID3D12DescriptorHeap* srvHeap_ = nullptr;
    std::unique_ptr<Dx12DescriptorHeapAllocator> srvAlloc_;
    ID3D12CommandQueue* commandQueue_ = nullptr;
    ID3D12GraphicsCommandList* commandList_ = nullptr;
    ID3D12Fence* fence_ = nullptr;
    HANDLE fenceEvent_ = nullptr;
    UINT64 fenceLastSignaled_ = 0;
    IDXGISwapChain3* swapChain_ = nullptr;
    HANDLE swapChainWaitable_ = nullptr;
    ID3D12Resource* rtResource_[kBackBuffers] = {};
    D3D12_CPU_DESCRIPTOR_HANDLE rtDescriptor_[kBackBuffers] = {};
    bool initialized_ = false;
};

}  // namespace aeroboost::ui
