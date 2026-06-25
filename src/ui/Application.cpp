// AeroBoost - Application.cpp
#include "Application.h"

#include "imgui.h"
#include "imgui_impl_win32.h"

#include "../engine/Engine.h"
#include "../util/Logger.h"
#include "../util/SehGuard.h"
#include "../util/WinHandle.h"

// imgui_impl_win32.h intentionally keeps this declaration inside a '#if 0' block
// (to avoid dragging <windows.h> into the header). The examples instruct you to
// copy it into your own .cpp, which is what we do here.
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg,
                                                             WPARAM wParam,
                                                             LPARAM lParam);

namespace aeroboost::ui {
namespace {
constexpr wchar_t kWindowClass[] = L"AeroBoostWindowClass";
constexpr float kClearColor[4] = {0.09f, 0.10f, 0.12f, 1.0f};

// Returns the short image name (e.g. "cs2.exe") for a PID, or empty on failure.
std::string ForegroundProcessName(DWORD pid) {
    UniqueHandle handle(::OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid));
    if (!handle) {
        return {};
    }
    wchar_t buffer[MAX_PATH];
    DWORD size = MAX_PATH;
    if (!::QueryFullProcessImageNameW(handle.get(), 0, buffer, &size)) {
        return {};
    }
    std::wstring full(buffer, size);
    const auto slash = full.find_last_of(L"\\/");
    return ToUtf8(slash == std::wstring::npos ? full : full.substr(slash + 1));
}
}  // namespace

Application::Application(Engine& engine, RenderApi preferredApi)
    : engine_(engine), preferredApi_(preferredApi) {}

Application::~Application() { Shutdown(); }

int Application::Run() {
    if (!Initialize()) {
        Shutdown();
        return 1;
    }

    // Run the loop under the SEH guard (#3). If a structured exception escapes,
    // OnCrash reverts the engine before the process unwinds.
    RunGuarded(&Application::MainLoopTrampoline, this, &Application::OnCrashTrampoline,
               this);

    // Normal teardown (idempotent even if OnCrash already ran).
    engine_.DisableBoostMode();
    Shutdown();
    return 0;
}

bool Application::Initialize() {
    ImGui_ImplWin32_EnableDpiAwareness();
    const float scale = ImGui_ImplWin32_GetDpiScaleForMonitor(
        ::MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY));

    wc_ = {sizeof(wc_),       CS_CLASSDC, &Application::WndProcThunk,
           0L,                0L,         ::GetModuleHandleW(nullptr),
           nullptr,           nullptr,    nullptr,
           nullptr,           kWindowClass, nullptr};
    ::RegisterClassExW(&wc_);

    hwnd_ = ::CreateWindowExW(0, kWindowClass, L"AeroBoost", WS_OVERLAPPEDWINDOW, 100,
                              100, static_cast<int>(520 * scale),
                              static_cast<int>(640 * scale), nullptr, nullptr,
                              wc_.hInstance, this);
    if (hwnd_ == nullptr) {
        Logger::Error("UI: CreateWindow failed: {}", Logger::LastError());
        return false;
    }

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    contextCreated_ = true;
    ImGuiIO& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.IniFilename = nullptr;  // single fixed-layout window: don't persist imgui.ini
    ImGui::StyleColorsDark();
    ImGui::GetStyle().ScaleAllSizes(scale);
    ImGui::GetStyle().FontScaleDpi = scale;

    if (!ImGui_ImplWin32_Init(hwnd_)) {
        Logger::Error("UI: ImGui_ImplWin32_Init failed.");
        return false;
    }
    win32Inited_ = true;

    // Create the requested backend; fall back to the other API if it fails.
    backend_ = CreateRenderBackend(preferredApi_);
    if (!backend_ || !backend_->Init(hwnd_)) {
        const RenderApi alt =
            (preferredApi_ == RenderApi::Dx12) ? RenderApi::Dx11 : RenderApi::Dx12;
        Logger::Warn("UI: {} unavailable; falling back to {}.", ToString(preferredApi_),
                     ToString(alt));
        backend_ = CreateRenderBackend(alt);
        if (!backend_ || !backend_->Init(hwnd_)) {
            Logger::Error("UI: no Direct3D backend could be initialized.");
            return false;
        }
    }
    Logger::Info("UI: using {} renderer.", backend_->Name());

    ::ShowWindow(hwnd_, SW_SHOWDEFAULT);
    ::UpdateWindow(hwnd_);
    return true;
}

void Application::MainLoop() {
    while (!done_) {
        MSG msg;
        while (::PeekMessageW(&msg, nullptr, 0u, 0u, PM_REMOVE)) {
            ::TranslateMessage(&msg);
            ::DispatchMessageW(&msg);
            if (msg.message == WM_QUIT) {
                done_ = true;
            }
        }
        if (done_) {
            break;
        }
        // Track the foreground app so that, when the user activates Boost, the
        // game they were just playing (not AeroBoost) is protected. Done every
        // frame, including while AeroBoost is in the background behind the game.
        if (HWND fg = ::GetForegroundWindow()) {
            DWORD fgPid = 0;
            ::GetWindowThreadProcessId(fg, &fgPid);
            if (fgPid != 0 && fgPid != ::GetCurrentProcessId()) {
                targetPid_ = fgPid;
                targetName_ = ForegroundProcessName(fgPid);
            }
        }
        // In interactive mode, idle while minimized. The self-test (maxFrames_>0)
        // must keep rendering so it terminates deterministically.
        if (maxFrames_ == 0 && ::IsIconic(hwnd_)) {
            ::Sleep(10);
            continue;
        }
        if (resizeWidth_ != 0 && resizeHeight_ != 0) {
            backend_->Resize(resizeWidth_, resizeHeight_);
            resizeWidth_ = resizeHeight_ = 0;
        }

        backend_->NewFrame();
        ImGui_ImplWin32_NewFrame();
        ImGui::NewFrame();

        ui_.Draw(engine_, backend_->Name(), targetPid_, targetName_);
        if (ui_.QuitRequested()) {
            done_ = true;
        }

        ImGui::Render();
        backend_->RenderAndPresent(kClearColor);

        if (maxFrames_ > 0 && ++frameCount_ >= maxFrames_) {
            Logger::Info("UI: self-test rendered {} frame(s) on {}; exiting.",
                         frameCount_, backend_->Name());
            done_ = true;
        }
    }
}

void Application::OnCrash(unsigned long exceptionCode) {
    Logger::Error(
        "FATAL: structured exception {:#010x} in the boosted session. Reverting all "
        "system changes before exit...",
        exceptionCode);
    engine_.DisableBoostMode();
}

void Application::MainLoopTrampoline(void* ctx) {
    static_cast<Application*>(ctx)->MainLoop();
}

void Application::OnCrashTrampoline(void* ctx, unsigned long code) {
    static_cast<Application*>(ctx)->OnCrash(code);
}

void Application::Shutdown() {
    if (backend_) {
        backend_->Shutdown();
        backend_.reset();
    }
    if (win32Inited_) {
        ImGui_ImplWin32_Shutdown();
        win32Inited_ = false;
    }
    if (contextCreated_) {
        ImGui::DestroyContext();
        contextCreated_ = false;
    }
    if (hwnd_) {
        ::DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    ::UnregisterClassW(kWindowClass, ::GetModuleHandleW(nullptr));
}

LRESULT Application::HandleMessage(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (ImGui_ImplWin32_WndProcHandler(hwnd, msg, wParam, lParam)) {
        return true;
    }
    switch (msg) {
        case WM_SIZE:
            if (wParam != SIZE_MINIMIZED) {
                resizeWidth_ = static_cast<UINT>(LOWORD(lParam));
                resizeHeight_ = static_cast<UINT>(HIWORD(lParam));
            }
            return 0;
        case WM_SYSCOMMAND:
            if ((wParam & 0xfff0) == SC_KEYMENU) {  // disable ALT app menu
                return 0;
            }
            break;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

LRESULT CALLBACK Application::WndProcThunk(HWND hwnd, UINT msg, WPARAM wParam,
                                           LPARAM lParam) {
    Application* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        self = static_cast<Application*>(cs->lpCreateParams);
        ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<Application*>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    if (self != nullptr) {
        return self->HandleMessage(hwnd, msg, wParam, lParam);
    }
    return ::DefWindowProcW(hwnd, msg, wParam, lParam);
}

}  // namespace aeroboost::ui
