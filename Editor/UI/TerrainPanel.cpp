#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "TerrainPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"
#include <algorithm>
#include <cstdlib>

namespace Cogent::Editor::UI {

TerrainPanelActions TerrainPanel::RenderImGui(
    bool* pOpen,
    Cogent::Geometry::TerrainGenerator& terrain,
    std::vector<GameObject>& gameObjects,
    int& selectedIndex)
{
    namespace C = Theme::Colors;
    TerrainPanelActions act{};

    ImGui::SetNextWindowSize(ImVec2(370.0f, 600.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Terrain Studio", pOpen)) {
        ImGui::End();
        return act;
    }

    auto& cfg   = terrain.GetConfig();
    auto& nodes = terrain.GetNodes();
    const auto& st = terrain.GetStats();

    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::GoldPrimary, "PROCEDURAL & NODE-SCULPTABLE MAP GENERATOR");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::TextColored(C::TextMuted, "Set initial mountain detail, generate via algorithms/log, then pull 3D Nodes live!");
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));

    // 1. Algorithm & Initial Detail Resolution
    ImGui::PushItemWidth(-1.0f);
    const char* algoLabels[] = {
        "Perlin / Gradient fBm (Rolling Hills)",
        "Ridged Multifractal (Alpine Mountains)",
        "Logarithmic Plateau (Mesas & Canyons)",
        "Hydraulic Erosion (Carved River Valleys)",
        "Island Archipelago (Volcanic Coast)"
    };
    int algoIdx = static_cast<int>(cfg.algorithm);
    ImGui::TextColored(C::TextSecondary, "Generation Algorithm");
    if (ImGui::Combo("##TerAlgo", &algoIdx, algoLabels, IM_ARRAYSIZE(algoLabels))) {
        cfg.algorithm = static_cast<Cogent::Geometry::TerrainAlgorithm>(algoIdx);
    }

    const char* resLabels[] = {
        "33 x 33  (2,048 Tris - Ultra-Light iGPU)",
        "65 x 65  (8,192 Tris - Low / Fast)",
        "129 x 129 (32,768 Tris - Medium Detailed)",
        "257 x 257 (131,072 Tris - High Alpine)"
    };
    ImGui::TextColored(C::TextSecondary, "Initial Mountain Detail (Resolution)");
    ImGui::Combo("##TerRes", &cfg.resolutionIdx, resLabels, IM_ARRAYSIZE(resLabels));

    ImGui::TextColored(C::TextSecondary, "Map Size (m)");
    Theme::GoldSliderFloat("TerSize", &cfg.worldSize, 20.0f, 180.0f, "%.0f m");

    ImGui::TextColored(C::TextSecondary, "Max Mountain Height (m)");
    Theme::GoldSliderFloat("TerHeight", &cfg.maxHeight, 2.0f, 45.0f, "%.1f m");

    ImGui::TextColored(C::TextSecondary, "World Seed");
    ImGui::InputInt("##TerSeed", &cfg.seed);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Random")) {
        cfg.seed = 100 + (std::rand() % 99000);
    }

    if (ImGui::CollapsingHeader("Algorithm & Logarithmic Parameters")) {
        ImGui::TextColored(C::TextSecondary, "Octaves (Detail Layers)");
        ImGui::SliderInt("##TerOct", &cfg.octaves, 1, 8);
        ImGui::TextColored(C::TextSecondary, "Noise Frequency");
        Theme::GoldSliderFloat("TerFreq", &cfg.frequency, 0.01f, 0.14f, "%.3f");
        ImGui::TextColored(C::TextSecondary, "Logarithmic Curve Factor (k)");
        Theme::GoldSliderFloat("TerLogK", &cfg.logStrength, 0.5f, 20.0f, "%.1f");
        if (cfg.algorithm == Cogent::Geometry::TerrainAlgorithm::HydraulicErosion) {
            ImGui::TextColored(C::TextSecondary, "Hydraulic Erosion Droplets");
            ImGui::SliderInt("##TerErode", &cfg.erosionDrops, 0, 10000);
        }
    }

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::TextColored(C::TextSecondary, "Auto Reflective Water");
    ImGui::SameLine(155.0f);
    Theme::GoldToggleSwitch("##TerWaterSw", &cfg.spawnWater);
    if (cfg.spawnWater) {
        ImGui::TextColored(C::TextSecondary, "Water Level (m)");
        Theme::GoldSliderFloat("TerWaterLvl", &cfg.waterLevel, -5.0f, 15.0f, "%.2f m");
    }

    ImGui::TextColored(C::TextSecondary, "Auto Jolt Mesh Collider");
    ImGui::SameLine(155.0f);
    Theme::GoldToggleSwitch("##TerColSw", &cfg.autoCollider);

    ImGui::TextColored(C::TextSecondary, "Show 3D Sculpt Handles");
    ImGui::SameLine(155.0f);
    if (Theme::GoldToggleSwitch("##TerShowNodes", &cfg.showNodeHandles)) {
        for (auto& g : gameObjects) {
            if (g.isTerrainNode) g.visible = cfg.showNodeHandles;
        }
    }
    ImGui::PopItemWidth();

    ImGui::Dummy(ImVec2(0, 6));
    if (Theme::GoldOutlineButton("Generate Terrain Map", ImVec2(-1.0f, 30.0f), true)) {
        act.generateRequested = true;
    }
    ImGui::Dummy(ImVec2(0, 4));
    if (Theme::SecondaryButton("Clear Terrain", ImVec2(-1.0f, 24.0f))) {
        act.clearRequested = true;
    }

    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Separator();

    // 2. Custom 3D Draggable Mountain / Valley Control Nodes
    if (ImGui::CollapsingHeader("3D Sculpt Control Nodes (Drag in Viewport!)", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextColored(C::TextMuted, "Click any node below to attach [1] Move Gizmo and pull mountains live!");
        if (ImGui::SmallButton("+ Mountain Peak")) {
            act.addNodeRequested = true;
            act.addNodeShape = Cogent::Geometry::TerrainNodeShape::SmoothPeak;
        }
        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("+ Log Plateau")) {
            act.addNodeRequested = true;
            act.addNodeShape = Cogent::Geometry::TerrainNodeShape::LogPlateau;
        }
        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("+ Valley")) {
            act.addNodeRequested = true;
            act.addNodeShape = Cogent::Geometry::TerrainNodeShape::ValleyCrater;
        }

        ImGui::Dummy(ImVec2(0, 4));
        const char* shapeNames[] = { "Peak", "Alpine", "Plateau", "Valley" };
        bool nodeParamChanged = false;
        for (size_t i = 0; i < nodes.size(); ++i) {
            auto& n = nodes[i];
            ImGui::PushID(static_cast<int>(i));
            // Find actor index in gameObjects
            int actorIdx = -1;
            for (size_t k = 0; k < gameObjects.size(); ++k) {
                if (gameObjects[k].isTerrainNode && gameObjects[k].terrainNodeIndex == static_cast<int>(i)) {
                    actorIdx = static_cast<int>(k);
                    break;
                }
            }
            bool isSel = (actorIdx >= 0 && actorIdx == selectedIndex);
            if (ImGui::Selectable((n.name + " (Z=" + std::to_string(static_cast<int>(n.position.z)) + "m)").c_str(), isSel)) {
                if (actorIdx >= 0) act.selectActorIndex = actorIdx;
            }
            if (isSel) {
                ImGui::Indent(8.0f);
                ImGui::PushItemWidth(-1.0f);
                int sh = static_cast<int>(n.shape);
                if (ImGui::Combo("Shape", &sh, shapeNames, IM_ARRAYSIZE(shapeNames))) {
                    n.shape = static_cast<Cogent::Geometry::TerrainNodeShape>(sh);
                    nodeParamChanged = true;
                }
                if (Theme::GoldSliderFloat("NodeZ", &n.position.z, -10.0f, 35.0f, "Height %.1f m")) {
                    if (actorIdx >= 0) {
                        gameObjects[actorIdx].model[3].z = n.position.z;
                        gameObjects[actorIdx].localModel = gameObjects[actorIdx].model;
                    }
                    nodeParamChanged = true;
                }
                if (Theme::GoldSliderFloat("NodeRad", &n.radius, 2.0f, 36.0f, "Radius %.1f m")) {
                    nodeParamChanged = true;
                }
                ImGui::PopItemWidth();
                ImGui::Unindent(8.0f);
            }
            ImGui::PopID();
        }
        if (nodeParamChanged) {
            act.resculptRequested = true;
        }
    }

    ImGui::Dummy(ImVec2(0, 6));
    ImGui::Separator();
    if (st.hasActiveTerrain) {
        ImGui::TextColored(C::GoldHover, "Grid: %dx%d | Tris: %u | Nodes: %u",
            st.gridResolution, st.gridResolution, st.triangleCount, st.nodeCount);
        ImGui::TextColored(C::TextMuted, "Height: [%.1f..%.1fm] | Gen: %.2f ms | Sculpt: %.2f ms",
            st.minHeight, st.maxHeight, st.genTimeMs, st.lastSculptMs);
    } else {
        ImGui::TextColored(C::TextMuted, "No active terrain in scene. Click 'Generate Terrain Map'.");
    }

    ImGui::End();
    return act;
}

} // namespace Cogent::Editor::UI
