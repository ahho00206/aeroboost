// AeroBoost - BoostUi.cpp
#include "BoostUi.h"

#include "imgui.h"

#include "../util/Logger.h"

namespace aeroboost::ui {

void BoostUi::Draw(Engine& engine, const char* backendName, DWORD targetPid,
                   const std::string& targetName) {
    const ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->WorkPos);
    ImGui::SetNextWindowSize(vp->WorkSize);
    ImGui::Begin("AeroBoost", nullptr,
                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoBringToFrontOnFocus);

    ImGui::Text("AeroBoost - Hardware Optimization Utility");
    ImGui::SameLine();
    ImGui::TextDisabled("|  Renderer: %s", backendName);
    ImGui::Separator();

    const bool admin = Engine::IsRunningAsAdministrator();
    const bool boostActive = engine.BoostActive();

    if (!admin) {
        // TC-05: prominent, non-crashing warning; Boost button stays disabled.
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.45f, 0.45f, 1.0f));
        ImGui::TextWrapped(
            "Administrator privileges are required. Boost Mode is disabled. "
            "Close AeroBoost and relaunch it as administrator.");
        ImGui::PopStyleColor();
        ImGui::Separator();
    }

    ImGui::SeparatorText("Modules");
    ImGui::BeginDisabled(boostActive);  // lock configuration while Boost is active
    ImGui::Checkbox("Suspend background processes", &config_.suspendProcesses);
    ImGui::Checkbox("Optimize memory (trim working sets)", &config_.optimizeMemory);
    ImGui::Checkbox("Kernel latency (timer + power plan)", &config_.kernelLatency);
    ImGui::Checkbox("Disable Nagle's algorithm (network)", &config_.tweakNetwork);

    ImGui::SeparatorText("Timer resolution");
    const char* timerItems[] = {"0.5 ms (if supported)", "1.0 ms"};
    ImGui::SetNextItemWidth(220.0f);
    ImGui::Combo("##timer", &timerChoice_, timerItems, IM_ARRAYSIZE(timerItems));
    config_.timerResolutionMs = (timerChoice_ == 0) ? 0.5 : 1.0;
    ImGui::EndDisabled();

    ImGui::SeparatorText("Protected game");
    if (targetPid != 0 && !targetName.empty()) {
        ImGui::Text("Will keep running: %s (pid %lu) + its child processes",
                    targetName.c_str(), targetPid);
    } else {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(1.0f, 0.72f, 0.30f, 1.0f));
        ImGui::TextWrapped(
            "No foreground app detected yet. Focus your game once (alt-tab to it), "
            "then return here before activating so AeroBoost knows not to suspend it.");
        ImGui::PopStyleColor();
    }

    ImGui::Spacing();
    if (!boostActive) {
        ImGui::BeginDisabled(!admin);
        if (ImGui::Button("ACTIVATE  BOOST  MODE", ImVec2(-1.0f, 44.0f))) {
            // Protect the game we were last focused on (and its process tree).
            config_.protectedPids.clear();
            if (targetPid != 0) {
                config_.protectedPids.push_back(targetPid);
            }
            engine.EnableBoostMode(config_);
        }
        ImGui::EndDisabled();
    } else {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.70f, 0.20f, 0.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.85f, 0.25f, 0.25f, 1.0f));
        if (ImGui::Button("DEACTIVATE  /  RESTORE", ImVec2(-1.0f, 44.0f))) {
            engine.DisableBoostMode();
        }
        ImGui::PopStyleColor(2);
    }

    ImGui::Spacing();
    ImGui::SeparatorText("Status");
    ImGui::Text("Boost Mode:           %s", boostActive ? "ACTIVE" : "idle");
    ImGui::Text("Suspended processes:  %zu", engine.processes().SuspendedCount());
    const double res = engine.latency().CurrentTimerResolutionMs();
    if (res > 0.0) {
        ImGui::Text("Timer resolution:     %.3f ms", res);
    }
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::Text("UI performance:       %.1f FPS (%.2f ms/frame)", io.Framerate,
                1000.0f / io.Framerate);

    ImGui::Spacing();
    if (ImGui::Button("Quit")) {
        quitRequested_ = true;
    }

    ImGui::Separator();
    DrawLogPanel();

    ImGui::End();
}

void BoostUi::DrawLogPanel() {
    ImGui::SeparatorText("Diagnostic log");
    ImGui::Checkbox("Auto-scroll", &autoScrollLog_);
    ImGui::BeginChild("logscroll", ImVec2(0.0f, 0.0f), ImGuiChildFlags_Borders);
    for (const std::string& line : Logger::Snapshot()) {
        ImGui::TextUnformatted(line.c_str());
    }
    if (autoScrollLog_ && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    ImGui::EndChild();
}

}  // namespace aeroboost::ui
