// AeroBoost - BoostUi.h
// Draws the ImGui control panel and drives the engine from user input.
#pragma once

#include "../engine/Engine.h"

namespace aeroboost::ui {

class BoostUi {
public:
    // Builds all widgets for one frame. `backendName` (e.g. "Direct3D 12") is
    // shown in the header. `targetPid`/`targetName` identify the foreground app
    // (the game) that must be protected from suspension; 0 if none detected.
    void Draw(Engine& engine, const char* backendName, DWORD targetPid,
              const std::string& targetName);

    [[nodiscard]] bool QuitRequested() const noexcept { return quitRequested_; }

private:
    void DrawLogPanel();

    BoostConfig config_;        // mirrors the on-screen checkboxes
    int timerChoice_ = 0;        // 0 => 0.5 ms, 1 => 1.0 ms
    bool autoScrollLog_ = true;
    bool quitRequested_ = false;
};

}  // namespace aeroboost::ui
