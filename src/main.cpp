// AeroBoost - main.cpp
// Entry point. By default launches the Dear ImGui GUI (DX11 or DX12). The
// headless console driver (--console) is retained for quick engine validation.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <thread>

#include "engine/Engine.h"
#include "ui/Application.h"
#include "util/Logger.h"
#include "util/SehGuard.h"

namespace {
using namespace aeroboost;

int RunGui(ui::RenderApi api, int maxFrames) {
    Engine engine;
    ui::Application app(engine, api);
    app.SetMaxFrames(maxFrames);
    return app.Run();
}

// SEH-guard context + trampolines for the console boost session.
struct ConsoleBoostCtx {
    Engine* engine;
    long seconds;
};
void ConsoleBoostBody(void* p) {
    auto* ctx = static_cast<ConsoleBoostCtx*>(p);
    std::printf("\nBoost Mode ACTIVE for %ld second(s)...\n", ctx->seconds);
    std::this_thread::sleep_for(std::chrono::seconds(ctx->seconds));
}
void ConsoleBoostCrash(void* p, unsigned long code) {
    auto* ctx = static_cast<ConsoleBoostCtx*>(p);
    Logger::Error("FATAL: structured exception {:#010x}; reverting...", code);
    ctx->engine->DisableBoostMode();
}

int RunConsole(int argc, char** argv) {
    std::puts("AeroBoost - Optimization Engine (console driver)\n");
    const bool admin = Engine::IsRunningAsAdministrator();
    std::printf("Administrator privileges: %s\n", admin ? "yes" : "no");

    bool boost = false;
    long seconds = 5;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--boost") == 0) {
            boost = true;
            if (i + 1 < argc) {
                char* end = nullptr;
                const long v = std::strtol(argv[i + 1], &end, 10);
                if (end != argv[i + 1]) {
                    seconds = std::clamp(v, 1L, 3600L);
                }
            }
        }
    }

    if (!boost) {
        std::puts(
            "\nUsage:\n"
            "  aeroboost --console            Show status only; makes NO changes.\n"
            "  aeroboost --console --boost N  Boost for N seconds, then revert.\n"
            "\nNo system changes were made.");
        return 0;
    }
    if (!admin) {
        // TC-05: clean message, graceful exit.
        std::puts("\nERROR: Boost Mode requires Administrator privileges.");
        return 1;
    }

    Engine engine;
    if (!engine.EnableBoostMode(/*config=*/{})) {
        std::puts("Failed to enable Boost Mode (see log).");
        return 1;
    }
    ConsoleBoostCtx ctx{&engine, seconds};
    RunGuarded(&ConsoleBoostBody, &ctx, &ConsoleBoostCrash, &ctx);
    engine.DisableBoostMode();
    std::puts("Boost Mode reverted. All processes resumed, timer restored.");
    return 0;
}
}  // namespace

int main(int argc, char** argv) {
    using namespace aeroboost;
    Logger::SetMinLevel(LogLevel::Info);

    bool console = false;
    bool selftest = false;
    ui::RenderApi api = ui::RenderApi::Dx11;  // default backend (per original spec)
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--console") == 0) {
            console = true;
        } else if (std::strcmp(argv[i], "--selftest") == 0) {
            selftest = true;
        } else if (std::strcmp(argv[i], "--dx12") == 0) {
            api = ui::RenderApi::Dx12;
        } else if (std::strcmp(argv[i], "--dx11") == 0) {
            api = ui::RenderApi::Dx11;
        }
    }

    if (console) {
        return RunConsole(argc, argv);
    }
    if (selftest) {
        Logger::SetMinLevel(LogLevel::Info);
        return RunGui(api, /*maxFrames=*/10);
    }
    return RunGui(api, /*maxFrames=*/0);
}
