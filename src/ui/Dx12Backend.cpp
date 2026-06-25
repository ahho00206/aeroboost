// AeroBoost - Dx12Backend.cpp
// Adapted from Dear ImGui's examples/example_win32_directx12.
#include "Dx12Backend.h"

#include "imgui.h"
#include "imgui_impl_dx12.h"

#include "../util/Logger.h"

namespace aeroboost::ui {

// Simple free-list based SRV descriptor allocator (mirrors the official example;
// the 1.92 DX12 backend allocates more than one descriptor for dynamic fonts).
struct Dx12DescriptorHeapAllocator {
    ID3D12DescriptorHeap* heap = nullptr;
    D3D12_DESCRIPTOR_HEAP_TYPE heapType = D3D12_DESCRIPTOR_HEAP_TYPE_NUM_TYPES;
    D3D12_CPU_DESCRIPTOR_HANDLE heapStartCpu{};
    D3D12_GPU_DESCRIPTOR_HANDLE heapStartGpu{};
    UINT heapHandleIncrement = 0;
    ImVector<int> freeIndices;

    void Create(ID3D12Device* device, ID3D12DescriptorHeap* h) {
        heap = h;
        const D3D12_DESCRIPTOR_HEAP_DESC desc = h->GetDesc();
        heapType = desc.Type;
        heapStartCpu = heap->GetCPUDescriptorHandleForHeapStart();
        heapStartGpu = heap->GetGPUDescriptorHandleForHeapStart();
        heapHandleIncrement = device->GetDescriptorHandleIncrementSize(heapType);
        freeIndices.reserve(static_cast<int>(desc.NumDescriptors));
        for (int n = static_cast<int>(desc.NumDescriptors); n > 0; n--) {
            freeIndices.push_back(n - 1);
        }
    }
    void Alloc(D3D12_CPU_DESCRIPTOR_HANDLE* outCpu, D3D12_GPU_DESCRIPTOR_HANDLE* outGpu) {
        IM_ASSERT(freeIndices.Size > 0);
        const int idx = freeIndices.back();
        freeIndices.pop_back();
        outCpu->ptr = heapStartCpu.ptr + (SIZE_T)idx * heapHandleIncrement;
        outGpu->ptr = heapStartGpu.ptr + (UINT64)idx * heapHandleIncrement;
    }
    void Free(D3D12_CPU_DESCRIPTOR_HANDLE cpu, D3D12_GPU_DESCRIPTOR_HANDLE) {
        const int idx = static_cast<int>((cpu.ptr - heapStartCpu.ptr) / heapHandleIncrement);
        freeIndices.push_back(idx);
    }
};

Dx12Backend::Dx12Backend()
    : srvAlloc_(std::make_unique<Dx12DescriptorHeapAllocator>()) {}

Dx12Backend::~Dx12Backend() { Shutdown(); }

bool Dx12Backend::Init(HWND hwnd) {
    if (!CreateDevice(hwnd)) {
        Logger::Error("DX12: device/swap-chain creation failed.");
        Shutdown();
        return false;
    }

    ImGui_ImplDX12_InitInfo init = {};
    init.Device = device_;
    init.CommandQueue = commandQueue_;
    init.NumFramesInFlight = kFramesInFlight;
    init.RTVFormat = DXGI_FORMAT_R8G8B8A8_UNORM;
    init.DSVFormat = DXGI_FORMAT_UNKNOWN;
    init.SrvDescriptorHeap = srvHeap_;
    init.UserData = srvAlloc_.get();
    init.SrvDescriptorAllocFn = [](ImGui_ImplDX12_InitInfo* info,
                                   D3D12_CPU_DESCRIPTOR_HANDLE* cpu,
                                   D3D12_GPU_DESCRIPTOR_HANDLE* gpu) {
        static_cast<Dx12DescriptorHeapAllocator*>(info->UserData)->Alloc(cpu, gpu);
    };
    init.SrvDescriptorFreeFn = [](ImGui_ImplDX12_InitInfo* info,
                                  D3D12_CPU_DESCRIPTOR_HANDLE cpu,
                                  D3D12_GPU_DESCRIPTOR_HANDLE gpu) {
        static_cast<Dx12DescriptorHeapAllocator*>(info->UserData)->Free(cpu, gpu);
    };
    if (!ImGui_ImplDX12_Init(&init)) {
        Logger::Error("DX12: ImGui_ImplDX12_Init failed.");
        Shutdown();
        return false;
    }
    initialized_ = true;
    Logger::Info("DX12: renderer initialized.");
    return true;
}

void Dx12Backend::Shutdown() {
    if (device_ != nullptr) {
        WaitForPendingOperations();
    }
    if (initialized_) {
        ImGui_ImplDX12_Shutdown();
        initialized_ = false;
    }
    CleanupRenderTarget();
    if (swapChain_) { swapChain_->SetFullscreenState(false, nullptr); swapChain_->Release(); swapChain_ = nullptr; }
    if (swapChainWaitable_) { ::CloseHandle(swapChainWaitable_); swapChainWaitable_ = nullptr; }
    for (auto& fc : frameContexts_) {
        if (fc.commandAllocator) { fc.commandAllocator->Release(); fc.commandAllocator = nullptr; }
    }
    if (commandQueue_) { commandQueue_->Release(); commandQueue_ = nullptr; }
    if (commandList_) { commandList_->Release(); commandList_ = nullptr; }
    if (rtvHeap_) { rtvHeap_->Release(); rtvHeap_ = nullptr; }
    if (srvHeap_) { srvHeap_->Release(); srvHeap_ = nullptr; }
    if (fence_) { fence_->Release(); fence_ = nullptr; }
    if (fenceEvent_) { ::CloseHandle(fenceEvent_); fenceEvent_ = nullptr; }
    if (device_) { device_->Release(); device_ = nullptr; }
}

void Dx12Backend::NewFrame() { ImGui_ImplDX12_NewFrame(); }

void Dx12Backend::RenderAndPresent(const float clearColor[4]) {
    FrameContext* frameCtx = WaitForNextFrameContext();
    const UINT backBufferIdx = swapChain_->GetCurrentBackBufferIndex();
    frameCtx->commandAllocator->Reset();

    D3D12_RESOURCE_BARRIER barrier = {};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Flags = D3D12_RESOURCE_BARRIER_FLAG_NONE;
    barrier.Transition.pResource = rtResource_[backBufferIdx];
    barrier.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_PRESENT;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_RENDER_TARGET;
    commandList_->Reset(frameCtx->commandAllocator, nullptr);
    commandList_->ResourceBarrier(1, &barrier);

    commandList_->ClearRenderTargetView(rtDescriptor_[backBufferIdx], clearColor, 0, nullptr);
    commandList_->OMSetRenderTargets(1, &rtDescriptor_[backBufferIdx], FALSE, nullptr);
    commandList_->SetDescriptorHeaps(1, &srvHeap_);
    ImGui_ImplDX12_RenderDrawData(ImGui::GetDrawData(), commandList_);

    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_PRESENT;
    commandList_->ResourceBarrier(1, &barrier);
    commandList_->Close();

    ID3D12CommandList* lists[] = {commandList_};
    commandQueue_->ExecuteCommandLists(1, lists);

    commandQueue_->Signal(fence_, ++fenceLastSignaled_);
    frameCtx->fenceValue = fenceLastSignaled_;

    swapChain_->Present(1, 0);  // present with vsync
    frameIndex_++;
}

void Dx12Backend::Resize(unsigned int width, unsigned int height) {
    if (device_ == nullptr || width == 0 || height == 0) {
        return;
    }
    WaitForPendingOperations();
    CleanupRenderTarget();
    DXGI_SWAP_CHAIN_DESC1 desc = {};
    swapChain_->GetDesc1(&desc);
    swapChain_->ResizeBuffers(0, width, height, desc.Format, desc.Flags);
    CreateRenderTarget();
}

bool Dx12Backend::CreateDevice(HWND hwnd) {
    DXGI_SWAP_CHAIN_DESC1 sd = {};
    sd.BufferCount = kBackBuffers;
    sd.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    sd.Flags = DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
    sd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    sd.SampleDesc.Count = 1;
    sd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_DISCARD;
    sd.AlphaMode = DXGI_ALPHA_MODE_UNSPECIFIED;
    sd.Scaling = DXGI_SCALING_STRETCH;

    if (D3D12CreateDevice(nullptr, D3D_FEATURE_LEVEL_11_0, IID_PPV_ARGS(&device_)) != S_OK) {
        return false;
    }

    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_RTV;
        desc.NumDescriptors = kBackBuffers;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_NONE;
        desc.NodeMask = 1;
        if (device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&rtvHeap_)) != S_OK) {
            return false;
        }
        const SIZE_T rtvSize =
            device_->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_RTV);
        D3D12_CPU_DESCRIPTOR_HANDLE handle = rtvHeap_->GetCPUDescriptorHandleForHeapStart();
        for (UINT i = 0; i < kBackBuffers; i++) {
            rtDescriptor_[i] = handle;
            handle.ptr += rtvSize;
        }
    }

    {
        D3D12_DESCRIPTOR_HEAP_DESC desc = {};
        desc.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV;
        desc.NumDescriptors = kSrvHeapSize;
        desc.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
        if (device_->CreateDescriptorHeap(&desc, IID_PPV_ARGS(&srvHeap_)) != S_OK) {
            return false;
        }
        srvAlloc_->Create(device_, srvHeap_);
    }

    {
        D3D12_COMMAND_QUEUE_DESC desc = {};
        desc.Type = D3D12_COMMAND_LIST_TYPE_DIRECT;
        desc.Flags = D3D12_COMMAND_QUEUE_FLAG_NONE;
        desc.NodeMask = 1;
        if (device_->CreateCommandQueue(&desc, IID_PPV_ARGS(&commandQueue_)) != S_OK) {
            return false;
        }
    }

    for (auto& fc : frameContexts_) {
        if (device_->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT,
                                            IID_PPV_ARGS(&fc.commandAllocator)) != S_OK) {
            return false;
        }
    }

    if (device_->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT,
                                   frameContexts_[0].commandAllocator, nullptr,
                                   IID_PPV_ARGS(&commandList_)) != S_OK ||
        commandList_->Close() != S_OK) {
        return false;
    }

    if (device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence_)) != S_OK) {
        return false;
    }
    fenceEvent_ = ::CreateEvent(nullptr, FALSE, FALSE, nullptr);
    if (fenceEvent_ == nullptr) {
        return false;
    }

    {
        IDXGIFactory4* factory = nullptr;
        IDXGISwapChain1* swapChain1 = nullptr;
        if (CreateDXGIFactory1(IID_PPV_ARGS(&factory)) != S_OK) {
            return false;
        }
        if (factory->CreateSwapChainForHwnd(commandQueue_, hwnd, &sd, nullptr, nullptr,
                                            &swapChain1) != S_OK) {
            factory->Release();
            return false;
        }
        if (swapChain1->QueryInterface(IID_PPV_ARGS(&swapChain_)) != S_OK) {
            swapChain1->Release();
            factory->Release();
            return false;
        }
        swapChain1->Release();
        factory->Release();
        swapChain_->SetMaximumFrameLatency(kBackBuffers);
        swapChainWaitable_ = swapChain_->GetFrameLatencyWaitableObject();
    }

    CreateRenderTarget();
    return true;
}

void Dx12Backend::CreateRenderTarget() {
    for (UINT i = 0; i < kBackBuffers; i++) {
        ID3D12Resource* backBuffer = nullptr;
        swapChain_->GetBuffer(i, IID_PPV_ARGS(&backBuffer));
        device_->CreateRenderTargetView(backBuffer, nullptr, rtDescriptor_[i]);
        rtResource_[i] = backBuffer;
    }
}

void Dx12Backend::CleanupRenderTarget() {
    for (auto& res : rtResource_) {
        if (res) { res->Release(); res = nullptr; }
    }
}

void Dx12Backend::WaitForPendingOperations() {
    if (commandQueue_ == nullptr || fence_ == nullptr) {
        return;
    }
    commandQueue_->Signal(fence_, ++fenceLastSignaled_);
    fence_->SetEventOnCompletion(fenceLastSignaled_, fenceEvent_);
    ::WaitForSingleObject(fenceEvent_, INFINITE);
}

Dx12Backend::FrameContext* Dx12Backend::WaitForNextFrameContext() {
    FrameContext* frameCtx = &frameContexts_[frameIndex_ % kFramesInFlight];
    if (fence_->GetCompletedValue() < frameCtx->fenceValue) {
        fence_->SetEventOnCompletion(frameCtx->fenceValue, fenceEvent_);
        HANDLE objects[] = {swapChainWaitable_, fenceEvent_};
        ::WaitForMultipleObjects(2, objects, TRUE, INFINITE);
    } else {
        ::WaitForSingleObject(swapChainWaitable_, INFINITE);
    }
    return frameCtx;
}

}  // namespace aeroboost::ui
