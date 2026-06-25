// AeroBoost - RenderBackend.cpp
#include "RenderBackend.h"

#include "Dx11Backend.h"
#include "Dx12Backend.h"

namespace aeroboost::ui {

const char* ToString(RenderApi api) noexcept {
    switch (api) {
        case RenderApi::Dx11: return "Direct3D 11";
        case RenderApi::Dx12: return "Direct3D 12";
    }
    return "Unknown";
}

std::unique_ptr<IRenderBackend> CreateRenderBackend(RenderApi api) {
    switch (api) {
        case RenderApi::Dx11: return std::make_unique<Dx11Backend>();
        case RenderApi::Dx12: return std::make_unique<Dx12Backend>();
    }
    return nullptr;
}

}  // namespace aeroboost::ui
