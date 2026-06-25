// AeroBoost - BoostUi.h
// Draws the ImGui control panel and drives the engine from user input.
#pragma once

#include "../engine/Engine.h"

namespace aeroboost::ui {

class BoostUi {
public:
    // Builds all widgets for one frame. `backendName` (e.g. "Direct3D 12") is
    // shown in the header so the active renderer is visible.
    void Draw(Engine& engine, const char* backendName);

    [[nodiscard]] bool QuitRequested() const noexcept { return quitRequested_; }

private:
    void DrawLogPanel();

    BoostConfig config_;        // mirrors the on-screen checkboxes
    int timerChoice_ = 0;        // 0 => 0.5 ms, 1 => 1.0 ms
    bool autoScrollLog_ = true;
    bool quitRequested_ = false;
};

}  // namespace aeroboost::ui
