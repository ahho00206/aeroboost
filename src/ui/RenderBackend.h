// AeroBoost - RenderBackend.h
// Abstraction over the ImGui renderer backend so the same UI runs on either
// Direct3D 11 or Direct3D 12, selectable at runtime.
//
// The Win32 *platform* backend (imgui_impl_win32) and the ImGui context are
// owned by Application; a render backend owns only the device/swap chain and the
// matching imgui_impl_dx11 / imgui_impl_dx12 renderer.
#pragma once

#include <Windows.h>

#include <memory>

namespace aeroboost::ui {

enum class RenderApi { Dx11, Dx12 };

[[nodiscard]] const char* ToString(RenderApi api) noexcept;

class IRenderBackend {
public:
    virtual ~IRenderBackend() = default;

    // Creates the graphics device + swap chain for hwnd and initializes the
    // ImGui renderer backend. Returns false on any failure.
    virtual bool Init(HWND hwnd) = 0;

    // Shuts down the ImGui renderer backend and releases all GPU resources.
    virtual void Shutdown() = 0;

    // Begins a frame for the renderer backend (ImGui_ImplDXxx_NewFrame()).
    virtual void NewFrame() = 0;

    // Clears the back buffer, renders the current ImGui draw data, and presents.
    // ImGui::Render() must have been called already this frame.
    virtual void RenderAndPresent(const float clearColor[4]) = 0;

    // Recreates the back buffer(s) after the window size changed.
    virtual void Resize(unsigned int width, unsigned int height) = 0;

    [[nodiscard]] virtual RenderApi Api() const noexcept = 0;
    [[nodiscard]] virtual const char* Name() const noexcept = 0;
};

// Creates a backend of the requested API. Returns nullptr if the type is
// unknown; Init() may still fail (e.g. DX12 unsupported) and is reported there.
[[nodiscard]] std::unique_ptr<IRenderBackend> CreateRenderBackend(RenderApi api);

}  // namespace aeroboost::ui
