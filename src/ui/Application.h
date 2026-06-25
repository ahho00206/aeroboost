// AeroBoost - Application.h
// Owns the Win32 window, the ImGui context + Win32 platform backend, and the
// main loop. The render backend (DX11 or DX12) is pluggable. The loop runs
// inside a structured-exception guard so a crash reverts the engine first.
#pragma once

#include <Windows.h>

#include <memory>

#include "BoostUi.h"
#include "RenderBackend.h"

namespace aeroboost {

class Engine;

namespace ui {

class Application {
public:
    Application(Engine& engine, RenderApi preferredApi);
    ~Application();

    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    // Creates the window + backend and runs the (SEH-guarded) message loop.
    // Returns a process exit code.
    int Run();

    // If > 0, the loop renders this many frames then exits automatically. Used
    // by the --selftest mode to validate a backend without blocking. 0 = run
    // until the user quits.
    void SetMaxFrames(int frames) noexcept { maxFrames_ = frames; }

private:
    bool Initialize();
    void Shutdown();
    void MainLoop();
    void OnCrash(unsigned long exceptionCode);

    // Trampolines bridging the C++ methods to the C-style SehGuard callbacks.
    static void MainLoopTrampoline(void* ctx);
    static void OnCrashTrampoline(void* ctx, unsigned long code);

    LRESULT HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam,
                                         LPARAM lParam);

    Engine& engine_;
    RenderApi preferredApi_;
    std::unique_ptr<IRenderBackend> backend_;
    BoostUi ui_;

    HWND hwnd_ = nullptr;
    WNDCLASSEXW wc_ = {};
    UINT resizeWidth_ = 0;
    UINT resizeHeight_ = 0;
    DWORD targetPid_ = 0;        // last foreground app that wasn't AeroBoost (the game)
    std::string targetName_;     // its image name, for display + protection
    int maxFrames_ = 0;
    int frameCount_ = 0;
    bool done_ = false;
    bool contextCreated_ = false;
    bool win32Inited_ = false;
};

}  // namespace ui
}  // namespace aeroboost
