cmake_minimum_required(VERSION 3.20)
project(AeroBoost VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# When ON (default, per spec) the executable embeds a requireAdministrator
# manifest. Turn OFF for non-elevated test runs:  -DAEROBOOST_REQUIRE_ADMIN=OFF
option(AEROBOOST_REQUIRE_ADMIN "Embed requireAdministrator manifest" ON)

# ---------------------------------------------------------------------------
# Dear ImGui (docking branch, v1.92.9 WIP) — core + Win32 platform backend +
# both the DX11 and DX12 renderer backends, built as a static library.
# ---------------------------------------------------------------------------
include(FetchContent)
FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG        64a3e726a8d9c84843ea386addb962acd5708dbd
)
FetchContent_MakeAvailable(imgui)

add_library(imgui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/imgui_demo.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_win32.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx11.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_dx12.cpp
)
target_include_directories(imgui PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
)
target_compile_definitions(imgui PUBLIC UNICODE _UNICODE)

# ---------------------------------------------------------------------------
# AeroBoost executable
# ---------------------------------------------------------------------------
add_executable(aeroboost
    src/main.cpp
    src/engine/Engine.cpp
    src/util/Logger.cpp
    src/util/SehGuard.cpp
    src/ui/RenderBackend.cpp
    src/ui/Dx11Backend.cpp
    src/ui/Dx12Backend.cpp
    src/ui/BoostUi.cpp
    src/ui/Application.cpp
)

target_include_directories(aeroboost PRIVATE src)
target_compile_definitions(aeroboost PRIVATE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)

if(MSVC)
    target_compile_options(aeroboost PRIVATE /W4 /permissive- /EHsc /utf-8)
endif()

target_link_libraries(aeroboost PRIVATE
    imgui
    Advapi32 Winmm PowrProf Psapi          # engine
    d3d11 d3d12 dxgi d3dcompiler dwmapi      # renderer backends
)

if(AEROBOOST_REQUIRE_ADMIN)
    # CMake passes .manifest sources to the MSVC manifest tool for embedding.
    target_sources(aeroboost PRIVATE app/app.manifest)
    if(MSVC)
        # Stop the linker emitting its own (asInvoker) UAC fragment, which would
        # collide with our manifest's requireAdministrator during mt.exe merge.
        target_link_options(aeroboost PRIVATE /MANIFESTUAC:NO)
    endif()
endif()
