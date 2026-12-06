#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AIPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"

namespace Cogent::Editor::UI {

AIPanelActions AIPanel::RenderImGui(
    bool* pOpen,
    Cogent::AI::AINavSystem& aiSystem,
    std::vector<GameObject>& gameObjects,
    bool& showAIDebugOverlay,
    bool& showNavGridOverlay
) {
    AIPanelActions act{};
    if (!pOpen || !*pOpen) return act;
    namespace C = Theme::Colors;

    ImGui::SetNextWindowSize(ImVec2(400, 560), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("AI Navigation & Perception Studio", pOpen)) {
        ImGui::End();
        return act;
    }

    auto& cfg = aiSystem.GetConfig();
    const auto& tel = aiSystem.GetTelemetry();

    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::GoldPrimary, "BUILT-IN OBJECT AI & ASYNC NAVGRID");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::TextColored(C::TextMuted, "Auto-Baked NavGrid + JobSystem Async A* + Funnel LOS + RVO + Vision/Hearing");
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));

    if (Theme::GoldOutlineButton("Launch 100-Agent AI Maze Stress Test (--stressai)", ImVec2(-1, 30), true)) {
        act.spawnAIStressMaze = true;
    }
    ImGui::Spacing();
    if (Theme::GoldOutlineButton("Bake NavGrid From Scene (Ground / Terrain / Walls)", ImVec2(-1, 26), false)) {
        act.bakeNavGridNow = true;
    }
    ImGui::Spacing();
    float halfW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
    if (Theme::GoldOutlineButton("+ Patrol AI Agent", ImVec2(halfW, 25), false)) {
        act.spawnPatrolAgent = true;
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (Theme::GoldOutlineButton("+ Chaser Humanoid", ImVec2(halfW, 25), false)) {
        act.spawnChaserHumanoid = true;
    }

    ImGui::Spacing();
    ImGui::Separator();

    // Live Telemetry Box
    ImGui::BeginChild("AITelemetryBox", ImVec2(0, 126), true);
    ImGui::TextColored(C::GoldPrimary, "LIVE AI & NAVGRID TELEMETRY");
    ImGui::Text("Active AI Agents: %u  |  CPU Tick: %.3f ms", tel.activeAgents, tel.lastTickMs);
    ImGui::Text("NavGrid Cells: %u  (Walk: %u | Wall: %u | Bake: %.2f ms)",
        tel.navTotalCells, tel.navWalkableCells, tel.navBlockedCells, tel.navBakeMs);
    ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
        "A* Paths Solved: %llu  |  Async Job Batches: %llu",
        static_cast<unsigned long long>(tel.pathsSolvedTotal),
        static_cast<unsigned long long>(tel.asyncJobsDispatched));
    ImGui::TextColored(ImVec4(0.32f, 0.94f, 0.62f, 1.0f),
        "Perception: Seeing=%u  |  Hearing=%u  |  Waypoints=%llu",
        tel.agentsSeeingTarget, tel.agentsHearingTarget,
        static_cast<unsigned long long>(tel.totalWaypointsReached));
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::TextColored(C::TextSecondary, "Enable Built-In AI");
    ImGui::SameLine(185.0f);
    Theme::GoldToggleSwitch("##AIEn", &cfg.enabled);

    ImGui::TextColored(C::TextSecondary, "Async JobSystem A*");
    ImGui::SameLine(185.0f);
    Theme::GoldToggleSwitch("##AIAsync", &cfg.asyncJobPathfinding);

    ImGui::TextColored(C::TextSecondary, "Show Paths & Vision FOV");
    ImGui::SameLine(185.0f);
    Theme::GoldToggleSwitch("##AIOv", &showAIDebugOverlay);

    ImGui::TextColored(C::TextSecondary, "Show NavGrid Heatmap");
    ImGui::SameLine(185.0f);
    Theme::GoldToggleSwitch("##AINav", &showNavGridOverlay);

    ImGui::Spacing();
    ImGui::PushItemWidth(-1.0f);
    ImGui::TextColored(C::TextSecondary, "NavGrid Cell Size (m)");
    Theme::GoldSliderFloat("AICell", &cfg.cellSize, 0.45f, 2.0f, "%.2f m");
    ImGui::TextColored(C::TextSecondary, "RVO Crowd Avoidance Weight");
    Theme::GoldSliderFloat("AIRVO", &cfg.rvoSeparationWeight, 0.0f, 6.0f, "%.2f");
    ImGui::TextColored(C::TextSecondary, "Repath Interval (sec)");
    Theme::GoldSliderFloat("AIRepath", &cfg.repathIntervalSec, 0.2f, 3.0f, "%.2f s");
    ImGui::PopItemWidth();

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(C::TextMuted, "Tip: Select any object in Hierarchy and toggle 'Built-In AI Agent' in Inspector to give it instant pathfinding & vision!");

    (void)gameObjects;
    ImGui::End();
    return act;
}

} // namespace Cogent::Editor::UI
