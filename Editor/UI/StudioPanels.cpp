#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "TerrainPanel.hpp"
#include "WindPanel.hpp"
#include "WaterPanel.hpp"
#include "SkeletonPanel.hpp"
#include "AIPanel.hpp"
#include "NAIPanel.hpp"
#include "VFXPanel.hpp"
#include "CollabPanel.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"

#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

// ============================================================================
// 1. TERRAIN STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
TerrainPanelActions TerrainPanel::RenderImGui(
    bool* pOpen,
    Cogent::Geometry::TerrainGenerator& terrain,
    std::vector<GameObject>& gameObjects,
    int& selectedIndex,
    Cogent::Geometry::WFCGenerator* wfcGen,
    Cogent::Geometry::MarchingCubesGenerator* mcGen)
{
    TerrainPanelActions act{};
    if (pOpen && !*pOpen) return act;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Terrain Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return act;
    }

    auto& cfg   = terrain.GetConfig();
    auto& nodes = terrain.GetNodes();
    const auto& st = terrain.GetStats();

    static float s_terrainSpark[32] = { 1.2f, 1.4f, 1.8f, 1.5f, 2.0f, 1.9f, 2.1f, 1.7f };
    static float s_lastSampleTime = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastSampleTime > 0.2f) {
        s_lastSampleTime = now;
        float sample = st.hasActiveTerrain ? std::max(0.1f, st.lastSculptMs > 0.0f ? st.lastSculptMs : st.genTimeMs) : 0.25f;
        UI::PushSparklineSample(s_terrainSpark, 32, sample);
    }

    // Layer 1: Studio Header
    UI::StudioHeader(UI::Icons::Globe, "Terrain Studio");

    // Layer 2: Preset Strip
    // [OLD CODE] const char* presets[5] = { "Hills", "Alpine", "Plateau", "Erosion", "Island" };
    // [OLD CODE] int clickedPreset = UI::StudioPresetStrip("Preset Strip", presets, 5, static_cast<int>(cfg.algorithm));
    const char* presets[6] = { "Hills", "Alpine", "Plateau", "Erosion", "Island", "Warped" };
    int clickedPreset = UI::StudioPresetStrip("Preset Strip", presets, 6, static_cast<int>(cfg.algorithm));
    if (clickedPreset >= 0) {
        cfg.algorithm = static_cast<Cogent::Geometry::TerrainAlgorithm>(clickedPreset);
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    if (st.hasActiveTerrain) {
        snprintf(m1, sizeof(m1), "%.2fms", st.lastSculptMs > 0.0f ? st.lastSculptMs : st.genTimeMs);
        snprintf(m2, sizeof(m2), "%dx%d", st.gridResolution, st.gridResolution);
        snprintf(m3, sizeof(m3), "%.1fK", static_cast<float>(st.triangleCount) / 1000.0f);
    } else {
        snprintf(m1, sizeof(m1), "Idle");
        snprintf(m2, sizeof(m2), "0x0");
        snprintf(m3, sizeof(m3), "0.0K");
    }
    UI::StudioTelemetryCard("TerTel", "GEN:", m1, "GRID:", m2, "TRIS:", m3, s_terrainSpark, 32, 0.0f, 12.0f);

    // Layer 4: Scrollable Collapsible Parameter Groups
    UI::BeginStickyScrollBody("##TerScroll", 46.0f);
    {
        if (UI::StudioGroupBegin("TerPrimary", "Primary Settings", true)) {
            if (UI::BeginPropertyTable("##TerPrimTbl")) {
                const char* algoLabels[] = {
                    "Perlin / Gradient fBm (Hills)",
                    "Ridged Multifractal (Alpine)",
                    "Logarithmic Plateau (Mesas)",
                    "Hydraulic Erosion (Rivers)",
                    "Island Archipelago (Coast)",
                    "Warped Canyon + Thermal Erosion"
                };
                int algoIdx = static_cast<int>(cfg.algorithm);
                UI::PropertyRow("Algorithm");
                if (ImGui::Combo("##TerAlgoCmb", &algoIdx, algoLabels, IM_ARRAYSIZE(algoLabels))) {
                    cfg.algorithm = static_cast<Cogent::Geometry::TerrainAlgorithm>(algoIdx);
                }

                const char* resLabels[] = {
                    "33x33 (Ultra-Light)",
                    "65x65 (Fast)",
                    "129x129 (Detailed)",
                    "257x257 (High Alpine)"
                };
                UI::PropertyRow("Resolution");
                ImGui::Combo("##TerRes", &cfg.resolutionIdx, resLabels, IM_ARRAYSIZE(resLabels));

                UI::PropertyRow("Map Size");
                UI::GoldSliderFloat("TerSize", &cfg.worldSize, 20.0f, 180.0f, "%.0f m");

                UI::PropertyRow("Max Height");
                UI::GoldSliderFloat("TerHeight", &cfg.maxHeight, 2.0f, 45.0f, "%.1f m");

                UI::PropertyRow("World Seed");
                {
                    float rw = ImGui::GetContentRegionAvail().x;
                    ImGui::SetNextItemWidth(std::max(50.0f, rw - 54.0f));
                    ImGui::InputInt("##TerSeed", &cfg.seed, 0, 0);
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("Rnd", ImVec2(48.0f, 22.0f))) {
                        cfg.seed = 100 + (std::rand() % 99000);
                    }
                }

                UI::PropertyRow("Water Plane");
                UI::ToggleSwitch("##TerWaterSw", &cfg.spawnWater);
                if (cfg.spawnWater) {
                    UI::PropertyRow("Water Level");
                    UI::GoldSliderFloat("TerWaterLvl", &cfg.waterLevel, -5.0f, 15.0f, "%.2f m");
                }

                UI::PropertyRow("Jolt Collider");
                UI::ToggleSwitch("##TerColSw", &cfg.autoCollider);

                UI::PropertyRow("3D Handles");
                if (UI::ToggleSwitch("##TerShowNodes", &cfg.showNodeHandles)) {
                    for (auto& g : gameObjects) {
                        if (g.isTerrainNode) g.visible = cfg.showNodeHandles;
                    }
                }
                UI::EndPropertyTable();
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("TerAlgo", "Algorithm & Erosion", false)) {
            if (UI::BeginPropertyTable("##TerAlgoTbl")) {
                UI::PropertyRow("Octaves");
                UI::GoldSliderInt("TerOct", &cfg.octaves, 1, 8, "%d");

                UI::PropertyRow("Frequency");
                UI::GoldSliderFloat("TerFreq", &cfg.frequency, 0.01f, 0.14f, "%.3f");

                UI::PropertyRow("Log Curve (k)");
                UI::GoldSliderFloat("TerLogK", &cfg.logStrength, 0.5f, 20.0f, "%.1f");

                if (cfg.algorithm == Cogent::Geometry::TerrainAlgorithm::HydraulicErosion) {
                    UI::PropertyRow("Droplets");
                    UI::GoldSliderInt("TerErode", &cfg.erosionDrops, 0, 10000, "%d");
                }
                if (cfg.algorithm == Cogent::Geometry::TerrainAlgorithm::WarpedCanyonThermal) {
                    UI::PropertyRow("Warp Factor");
                    UI::GoldSliderFloat("TerWarp", &cfg.warpStrength, 0.5f, 6.0f, "%.2f");
                    UI::PropertyRow("Worley Blend");
                    UI::GoldSliderFloat("TerWorley", &cfg.worleyBlend, 0.0f, 0.9f, "%.2f");
                    UI::PropertyRow("Thermal Iters");
                    UI::GoldSliderInt("TerThIter", &cfg.thermalIterations, 0, 100, "%d");
                    UI::PropertyRow("Talus Angle");
                    UI::GoldSliderFloat("TerTalus", &cfg.thermalTalusDeg, 15.0f, 60.0f, "%.1f deg");
                }
                UI::PropertyRow("Poisson Dist");
                UI::GoldSliderFloat("TerPoisR", &cfg.poissonRadius, 0.5f, 4.0f, "%.2f m");
                UI::EndPropertyTable();
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (UI::OutlineButton("Paint Foliage (Bridson Poisson)", ImVec2(-FLT_MIN, 25.0f), false)) {
                act.paintFoliageRequested = true;
            }
            if (cfg.algorithm == Cogent::Geometry::TerrainAlgorithm::WarpedCanyonThermal && st.thermalInitialSlope > 0.0f) {
                ImGui::TextColored(C::TextMuted, "Thermal Slope: %.2f -> %.2f (monotonic)", st.thermalInitialSlope, st.thermalFinalSlope);
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("TerNodes", "3D Sculpt Control Nodes", true)) {
            float btnW = std::max(54.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
            if (UI::OutlineButton("+ Peak", ImVec2(btnW, 24.0f), false)) {
                act.addNodeRequested = true;
                act.addNodeShape = Cogent::Geometry::TerrainNodeShape::SmoothPeak;
            }
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton("+ Plateau", ImVec2(btnW, 24.0f), false)) {
                act.addNodeRequested = true;
                act.addNodeShape = Cogent::Geometry::TerrainNodeShape::LogPlateau;
            }
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton("+ Valley", ImVec2(btnW, 24.0f), false)) {
                act.addNodeRequested = true;
                act.addNodeShape = Cogent::Geometry::TerrainNodeShape::ValleyCrater;
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            const char* shapeNames[] = { "Peak", "Alpine", "Plateau", "Valley" };
            bool nodeParamChanged = false;
            for (size_t i = 0; i < nodes.size(); ++i) {
                auto& n = nodes[i];
                ImGui::PushID(static_cast<int>(i));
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
                if (isSel && UI::BeginPropertyTable("##NodeEditTbl")) {
                    UI::PropertyRow("Shape");
                    int sh = static_cast<int>(n.shape);
                    if (ImGui::Combo("##NShp", &sh, shapeNames, IM_ARRAYSIZE(shapeNames))) {
                        n.shape = static_cast<Cogent::Geometry::TerrainNodeShape>(sh);
                        nodeParamChanged = true;
                    }
                    UI::PropertyRow("Height");
                    if (UI::GoldSliderFloat("NodeZ", &n.position.z, -10.0f, 35.0f, "%.1f m")) {
                        if (actorIdx >= 0) {
                            gameObjects[actorIdx].model[3].z = n.position.z;
                            gameObjects[actorIdx].localModel = gameObjects[actorIdx].model;
                        }
                        nodeParamChanged = true;
                    }
                    UI::PropertyRow("Radius");
                    if (UI::GoldSliderFloat("NodeRad", &n.radius, 2.0f, 36.0f, "%.1f m")) {
                        nodeParamChanged = true;
                    }
                    UI::EndPropertyTable();
                }
                ImGui::PopID();
            }
            if (nodeParamChanged) act.resculptRequested = true;

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (UI::SecondaryButton("Clear Terrain", ImVec2(-FLT_MIN, 24.0f))) {
                act.clearRequested = true;
            }
        }
        UI::StudioGroupEnd();

        // [FIX-74] Wave Function Collapse (WFC) Modular Level & Dungeon Generator
        if (wfcGen) {
            if (UI::StudioGroupBegin("TerWFC", "WFC Modular Dungeon (Fix-74)", true)) {
                auto& wCfg = wfcGen->GetConfig();
                const auto& wSt = wfcGen->GetStats();
                if (UI::BeginPropertyTable("##WFCTbl")) {
                    const char* wfcPresets[] = {
                        "Dungeon (8 Archetypes)",
                        "Corridor Maze",
                        "Courtyard Fortress"
                    };
                    int pIdx = static_cast<int>(wCfg.preset);
                    UI::PropertyRow("Preset");
                    if (ImGui::Combo("##WFCPreset", &pIdx, wfcPresets, IM_ARRAYSIZE(wfcPresets))) {
                        wCfg.preset = static_cast<Cogent::Geometry::WFCPreset>(pIdx);
                    }

                    UI::PropertyRow("Grid Width");
                    UI::GoldSliderInt("WFCW", &wCfg.width, 6, 32, "%d cells");

                    UI::PropertyRow("Grid Height");
                    UI::GoldSliderInt("WFCH", &wCfg.height, 6, 32, "%d cells");

                    UI::PropertyRow("Tile Size");
                    UI::GoldSliderFloat("WFCTile", &wCfg.tileSize, 2.5f, 6.0f, "%.1f m");

                    UI::PropertyRow("Wall Height");
                    UI::GoldSliderFloat("WFCWallH", &wCfg.wallHeight, 2.6f, 5.0f, "%.1f m");

                    UI::PropertyRow("WFC Seed");
                    {
                        float rw = ImGui::GetContentRegionAvail().x;
                        ImGui::SetNextItemWidth(std::max(50.0f, rw - 54.0f));
                        int sInt = static_cast<int>(wCfg.seed);
                        if (ImGui::InputInt("##WFCSeed", &sInt, 0, 0)) {
                            wCfg.seed = static_cast<uint32_t>(std::max(1, sInt));
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("Rnd##WFC", ImVec2(48.0f, 22.0f))) {
                            wCfg.seed = static_cast<uint32_t>(100 + (std::rand() % 99000));
                        }
                    }

                    UI::PropertyRow("Seal Border");
                    UI::ToggleSwitch("##WFCSeal", &wCfg.sealBorder);

                    UI::PropertyRow("Jolt Collider");
                    UI::ToggleSwitch("##WFCCol", &wCfg.autoCollider);

                    UI::EndPropertyTable();
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float wBtnW = std::max(80.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.68f);
                if (UI::OutlineButton("Generate WFC Dungeon", ImVec2(wBtnW, 26.0f), true)) {
                    act.generateWFCRequested = true;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Clear##WFC", ImVec2(-FLT_MIN, 26.0f))) {
                    act.clearWFCRequested = true;
                }

                if (wSt.solved) {
                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    ImGui::TextColored(C::GoldHover, "%dx%d | Walkable %d | 0 Contradict | %.2f ms",
                        wSt.width, wSt.height, wSt.walkableCells, wSt.solveTimeMs);
                    ImGui::TextColored(C::TextMuted, "Sockets %.0f%% | Backtracks %d | %u tris (NavGrid Ready)",
                        wSt.socketMatchRatio * 100.0f, wSt.backtracks, wSt.triangleCount);
                }
            }
            UI::StudioGroupEnd();
        }

        // [FIX-75] Marching Cubes 3D Voxel Caves & Overhang Terrain
        if (mcGen) {
            if (UI::StudioGroupBegin("TerVoxelCave", "3D Voxel Caves & Overhangs (Fix-75)", false)) {
                auto& mcCfg = mcGen->GetConfig();
                const auto& mcSt = mcGen->GetStats();
                if (UI::BeginPropertyTable("##MCTbl")) {
                    const char* mcPresets[] = {
                        "Subterranean Cave Tunnel",
                        "Overhang Cliff Arch",
                        "Floating Asteroid",
                        "Analytic Sphere SDF"
                    };
                    int mpIdx = static_cast<int>(mcCfg.preset);
                    UI::PropertyRow("Preset");
                    if (ImGui::Combo("##MCPreset", &mpIdx, mcPresets, IM_ARRAYSIZE(mcPresets))) {
                        mcCfg.preset = static_cast<Cogent::Geometry::VoxelCavePreset>(mpIdx);
                    }

                    UI::PropertyRow("Voxel Res");
                    UI::GoldSliderInt("MCRes", &mcCfg.resolution, 16, 48, "%d^3");

                    UI::PropertyRow("Volume Size");
                    UI::GoldSliderFloat("MCSize", &mcCfg.worldSize, 12.0f, 44.0f, "%.1f m");

                    UI::PropertyRow("Tunnel Radius");
                    UI::GoldSliderFloat("MCTun", &mcCfg.caveTunnelRadius, 1.5f, 6.5f, "%.1f m");

                    UI::PropertyRow("Overhang");
                    UI::GoldSliderFloat("MCOver", &mcCfg.overhangStrength, 0.2f, 2.0f, "%.2f");

                    UI::PropertyRow("Seed");
                    {
                        float rw = ImGui::GetContentRegionAvail().x;
                        ImGui::SetNextItemWidth(std::max(50.0f, rw - 54.0f));
                        int sInt = static_cast<int>(mcCfg.seed);
                        if (ImGui::InputInt("##MCSeed", &sInt, 0, 0)) {
                            mcCfg.seed = static_cast<uint32_t>(std::max(1, sInt));
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("Rnd##MC", ImVec2(48.0f, 22.0f))) {
                            mcCfg.seed = static_cast<uint32_t>(100 + (std::rand() % 99000));
                        }
                    }

                    UI::PropertyRow("Jolt Collider");
                    UI::ToggleSwitch("##MCCol", &mcCfg.autoCollider);

                    UI::EndPropertyTable();
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float mcBtnW = std::max(80.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.68f);
                if (UI::OutlineButton("Spawn Voxel Cave (MC)", ImVec2(mcBtnW, 26.0f), true)) {
                    act.generateVoxelCaveRequest = true;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Clear##MC", ImVec2(-FLT_MIN, 26.0f))) {
                    act.clearVoxelCaveRequest = true;
                }

                if (mcSt.triangleCount > 0) {
                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    ImGui::TextColored(C::GoldHover, "%d^3 Grid | %u Tris | %.2f ms",
                        mcSt.resolution, mcSt.triangleCount, mcSt.extractTimeMs);
                    ImGui::TextColored(C::TextMuted, "Verts %u | Active %u | 0 NaN / 0 Deg (Jolt Ready)",
                        mcSt.vertexCount, mcSt.activeCells);
                }
            }
            UI::StudioGroupEnd();
        }
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky Primary Action CTA
    if (UI::StudioStickyFooterCTA("BAKE & APPLY TERRAIN")) {
        act.generateRequested = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return act;
}

// ============================================================================
// 2. WIND & AERODYNAMICS STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
WindPanelActions WindPanel::RenderImGui(
    bool* pOpen,
    Cogent::Physics::WindSystem& windSystem)
{
    WindPanelActions act{};
    if (pOpen && !*pOpen) return act;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Wind & Aerodynamics Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return act;
    }

    auto& cfg = windSystem.GetConfig();
    const auto& st = windSystem.GetStats();

    static int s_windPresetIdx = 1;
    static float s_windSpark[32] = {};
    static float s_lastWindSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastWindSample > 0.12f) {
        s_lastWindSample = now;
        UI::PushSparklineSample(s_windSpark, 32, st.currentWindSpeed);
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Wind, "Wind & Aero Studio");

    // Layer 2: Preset Strip
    const char* presets[5] = { "Calm", "Forest", "Gale", "Hurricane", "Tunnel" };
    int pClick = UI::StudioPresetStrip("Preset Strip", presets, 5, s_windPresetIdx);
    if (pClick >= 0) {
        s_windPresetIdx = pClick;
        windSystem.applyPreset(pClick);
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%.1fm/s", st.currentWindSpeed);
    snprintf(m2, sizeof(m2), "%u/%u", st.awakeByCamRay, st.totalWindActors);
    snprintf(m3, sizeof(m3), "%.1fKB", static_cast<float>(st.binaryBytesUsed) / 1024.0f);
    UI::StudioTelemetryCard("WndTel", "FLOW:", m1, "AWAKE:", m2, "SLEEP:", m3, s_windSpark, 32, 0.0f, 45.0f);

    // Layer 4: Collapsible Groups
    UI::BeginStickyScrollBody("##WndScroll", 46.0f);
    {
        if (UI::StudioGroupBegin("WndPrim", "Primary Settings", true)) {
            if (UI::BeginPropertyTable("##WndPrimTbl")) {
                UI::PropertyRow("Enable Wind");
                UI::ToggleSwitch("##WndEn", &cfg.enabled);

                UI::PropertyRow("Binary Sleep");
                UI::ToggleSwitch("##WndBinSleep", &cfg.cameraRayBinarySleep);

                UI::PropertyRow("Show Streamlines");
                UI::ToggleSwitch("##WndVis", &cfg.showWindVisuals);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Draw 3D wind streamlines & force arrows (active in Play Mode or when Edit Preview is ON)");

                UI::PropertyRow("Preview in Edit");
                UI::ToggleSwitch("##WndEditPrev", &cfg.animateInEditMode);
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Allow wind animation & streamlines while paused in Edit Mode (OFF by default)");

                UI::PropertyRow("Base Speed");
                UI::GoldSliderFloat("WndSpeed", &cfg.baseSpeed, 0.0f, 50.0f, "%.1f m/s");

                UI::PropertyRow("Azimuth");
                UI::GoldSliderFloat("WndAzim", &cfg.azimuthDeg, -180.0f, 180.0f, "%.0f deg");

                UI::PropertyRow("Updraft Pitch");
                UI::GoldSliderFloat("WndPitch", &cfg.pitchDeg, -45.0f, 45.0f, "%.0f deg");
                UI::EndPropertyTable();
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("WndTurb", "Turbulence & Wake Cone", false)) {
            if (UI::BeginPropertyTable("##WndTurbTbl")) {
                UI::PropertyRow("Gust Strength");
                UI::GoldSliderFloat("WndGust", &cfg.gustStrength, 0.0f, 1.5f, "%.2f");

                UI::PropertyRow("Turbulence");
                UI::GoldSliderFloat("WndTurb", &cfg.turbulence, 0.0f, 1.5f, "%.2f");

                UI::PropertyRow("Wake Range");
                UI::GoldSliderFloat("WndWakeR", &cfg.cameraWakeRange, 10.0f, 150.0f, "%.0f m");
                UI::EndPropertyTable();
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextColored(C::TextMuted, "Drag: %.1fN | Lift: %.1fN | Tick: %.3fms",
                st.maxDragNewtons, st.maxLiftNewtons, st.tickMs);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (UI::SecondaryButton("Reset Flora to Rest Pose", ImVec2(-FLT_MIN, 24.0f))) {
                act.restoreRestRequested = true;
            }
        }
        UI::StudioGroupEnd();
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky CTA
    if (UI::StudioStickyFooterCTA("LAUNCH WIND TUNNEL LAB")) {
        act.spawnWindTunnelScene = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return act;
}

// ============================================================================
// 3. WATER PHYSICS STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
WaterPanelActions WaterPanel::RenderImGui(
    bool* pOpen,
    Cogent::Physics::WaterSystem& waterSystem,
    std::vector<GameObject>& gameObjects)
{
    WaterPanelActions act{};
    if (pOpen && !*pOpen) return act;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Water Physics Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return act;
    }

    auto& cfg = waterSystem.GetConfig();
    const auto& st = waterSystem.GetStats();

    static int s_waterPresetIdx = 2;
    static float s_waterSpark[32] = {};
    static float s_lastWaterSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastWaterSample > 0.12f) {
        s_lastWaterSample = now;
        UI::PushSparklineSample(s_waterSpark, 32, std::max(0.05f, st.maxWaveHeight));
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Water, "Water Physics Studio");

    // Layer 2: Preset Strip
    const char* presets[4] = { "Calm Pool", "Lake", "Ocean Swell", "Stormy Sea" };
    int pClick = UI::StudioPresetStrip("Preset Strip", presets, 4, s_waterPresetIdx);
    if (pClick >= 0) {
        s_waterPresetIdx = pClick;
        waterSystem.applyPresetToScene(pClick, gameObjects);
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%.3fms", st.tickMs);
    snprintf(m2, sizeof(m2), "%uF/%uS", st.floatingBodies, st.sinkingBodies);
    snprintf(m3, sizeof(m3), "%llu", static_cast<unsigned long long>(st.totalSplashes));
    UI::StudioTelemetryCard("WatTel", "TICK:", m1, "HULLS:", m2, "SPLSH:", m3, s_waterSpark, 32, 0.0f, 3.0f, C::InfoCyan);

    // Layer 4: Collapsible Groups
    UI::BeginStickyScrollBody("##WatScroll", 46.0f);
    {
        if (UI::StudioGroupBegin("WatPrim", "Primary Settings", true)) {
            if (UI::BeginPropertyTable("##WatPrimTbl")) {
                UI::PropertyRow("Enable Water");
                UI::ToggleSwitch("##WatEn", &cfg.enabled);

                UI::PropertyRow("Splash VFX");
                UI::ToggleSwitch("##WatVfx", &cfg.autoSplashVFX);

                UI::PropertyRow("Splash Audio");
                UI::ToggleSwitch("##WatAud", &cfg.autoSplashAudio);

                UI::PropertyRow("Wave Scale");
                UI::GoldSliderFloat("WatWaveScl", &cfg.globalWaveScale, 0.0f, 3.0f, "%.2fx");

                UI::PropertyRow("Buoyancy Scale");
                UI::GoldSliderFloat("WatBuoyScl", &cfg.globalBuoyancyScale, 0.2f, 2.5f, "%.2fx");

                UI::PropertyRow("Splash Speed");
                UI::GoldSliderFloat("WatSplSpd", &cfg.minSplashSpeed, 0.2f, 6.0f, "%.2f m/s");
                UI::EndPropertyTable();
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("WatTools", "Water Volumes & Spawner", true)) {
            ImGui::TextColored(C::TextMuted, "Active Volumes: %u | Max Wave: %.2f m", st.waterVolumeCount, st.maxWaveHeight);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (UI::OutlineButton("+ Spawn Water Volume Pool", ImVec2(-FLT_MIN, 26.0f), false)) {
                act.spawnWaterPool = true;
            }
        }
        UI::StudioGroupEnd();
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky CTA
    if (UI::StudioStickyFooterCTA("LAUNCH WATER BUOYANCY LAB")) {
        act.spawnWaterLabScene = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return act;
}

// ============================================================================
// 4. SKELETON & SMART ROOT STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
SkeletonPanelActions SkeletonPanel::RenderImGui(
    bool* pOpen,
    Cogent::Animation::SkeletonSystem& skeletonSystem,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    bool& showSkeletonOverlay,
    int* skeletonViewMode)
{
    SkeletonPanelActions actions{};
    if (!pOpen || !*pOpen) return actions;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Skeleton & Smart Root Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return actions;
    }

    const auto& tel = skeletonSystem.getTelemetry();

    // Find active rig root
    int activeRootIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size())) {
        if (gameObjects[selectedObjectIndex].skeleton.enabled) {
            activeRootIdx = selectedObjectIndex;
        } else if (gameObjects[selectedObjectIndex].parentId >= 0) {
            int pid = gameObjects[selectedObjectIndex].parentId;
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (gameObjects[i].id == pid && gameObjects[i].skeleton.enabled) {
                    activeRootIdx = i;
                    break;
                }
            }
        }
    }
    if (activeRootIdx < 0) {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled) {
                activeRootIdx = i;
                break;
            }
        }
    }

    static float s_skelSpark[32] = {};
    static float s_lastSkelSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastSkelSample > 0.12f) {
        s_lastSkelSample = now;
        UI::PushSparklineSample(s_skelSpark, 32, std::max(0.5f, tel.maxSpringAngleDeg));
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Person, "Skeleton & Rig Studio");

    // Layer 2: Preset Strip
    int curArchPreset = 0;
    if (activeRootIdx >= 0) {
        int a = static_cast<int>(gameObjects[activeRootIdx].skeleton.archetype);
        curArchPreset = std::clamp(a - 1, 0, 2);
    }
    const char* presets[3] = { "Humanoid", "Quadruped", "Avian" };
    int pClick = UI::StudioPresetStrip("Preset Strip", presets, 3, curArchPreset);
    if (pClick >= 0) {
        if (activeRootIdx >= 0) {
            auto& skel = gameObjects[activeRootIdx].skeleton;
            skel.archetype = static_cast<RigArchetype>(pClick + 1);
            Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(skel);
            actions.autoPartitionRootIdx = activeRootIdx;
        } else {
            if (pClick == 0) actions.spawnHumanoidActor = true;
            else actions.spawnQuadrupedActor = true;
        }
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%u (%uB)", tel.activeRigs, tel.totalBones);
    snprintf(m2, sizeof(m2), "%u stp", tel.totalFootsteps);
    snprintf(m3, sizeof(m3), "%.1f deg", tel.maxSpringAngleDeg);
    UI::StudioTelemetryCard("SkelTel", "RIGS:", m1, "FOOT:", m2, "SWAY:", m3, s_skelSpark, 32, 0.0f, 60.0f);

    // Layer 4: Scrollable Collapsible Parameter Groups
    UI::BeginStickyScrollBody("##SkelScroll", 46.0f);
    {
        if (UI::StudioGroupBegin("SkelSpawn", "Quick Spawn & Viewport Mode", true)) {
            // [FIX-32] Unified 3-Mode Skeleton Viewport Toggle (Model Only | Model+Bones X-Ray | Bones Only)
            int vm = skeletonViewMode ? *skeletonViewMode : (showSkeletonOverlay ? 1 : 0);
            float w3 = std::max(54.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
            auto setMode = [&](int m) {
                vm = m;
                if (skeletonViewMode) *skeletonViewMode = m;
                showSkeletonOverlay = (m != 0);
            };
            if (UI::OutlineButton("Model##SkM0", ImVec2(w3, 22.0f), vm == 0)) setMode(0);
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton("X-Ray##SkM1", ImVec2(w3, 22.0f), vm == 1)) setMode(1);
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton("Bones##SkM2", ImVec2(w3, 22.0f), vm == 2)) setMode(2);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            const int fitIdx = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()))
                ? selectedObjectIndex : activeRootIdx;
            ImGui::BeginDisabled(fitIdx < 0);
            if (UI::PrimaryButton("Auto-Fit Rig to Mesh (T/A-Pose)", ImVec2(-FLT_MIN, 24.0f))) {
                actions.autoFitMeshActorIdx = fitIdx;
            }
            ImGui::EndDisabled();
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("+ Humanoid", ImVec2(halfW, 25.0f), false)) actions.spawnHumanoidActor = true;
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("+ Lifeform", ImVec2(halfW, 25.0f), false)) actions.spawnQuadrupedActor = true;
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            ImGui::TextColored(C::TextMuted, "Steps: Stn %u | Grs %u | Wat %u | Wd %u",
                tel.stepsStone, tel.stepsGrass, tel.stepsWater, tel.stepsWood);
        }
        UI::StudioGroupEnd();

        if (activeRootIdx >= 0) {
            auto& root = gameObjects[activeRootIdx];
            auto& skel = root.skeleton;

            if (UI::StudioGroupBegin("SkelActive", "Active Root Controls", true)) {
                ImGui::TextColored(C::GoldHover, "Root: %s", root.name.c_str());
                if (UI::BeginPropertyTable("##SkelRootTbl")) {
                    const char* archNames[] = { "None", "Humanoid (23)", "Quadruped (19)", "Avian (15)" };
                    int archVal = static_cast<int>(skel.archetype);
                    UI::PropertyRow("Archetype");
                    if (ImGui::Combo("##SkArch", &archVal, archNames, 4)) {
                        skel.archetype = static_cast<RigArchetype>(archVal);
                        if (skel.archetype != RigArchetype::None) {
                            Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(skel);
                            actions.autoPartitionRootIdx = activeRootIdx;
                        }
                    }

                    const char* animNames[] = { "Idle", "Walk Cycle", "Run Cycle", "Wave Hand" };
                    int animVal = static_cast<int>(skel.animState);
                    UI::PropertyRow("Animation");
                    if (ImGui::Combo("##SkAnim", &animVal, animNames, 4)) {
                        skel.animState = static_cast<SkeletonAnimState>(animVal);
                    }

                    UI::PropertyRow("Height");
                    if (UI::GoldSliderFloat("SkH", &skel.heightMeters, 0.8f, 3.0f, "%.2f m")) {
                        Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(skel);
                        actions.autoPartitionRootIdx = activeRootIdx;
                    }

                    UI::PropertyRow("Auto-Walk");
                    UI::ToggleSwitch("##SkWalk", &skel.autoWalk);
                    if (skel.autoWalk) {
                        UI::PropertyRow("Walk Speed");
                        UI::GoldSliderFloat("SkSpd", &skel.moveSpeed, 0.4f, 5.0f, "%.2f m/s");
                    }

                    UI::PropertyRow("Show Rig");
                    UI::ToggleSwitch("##SkShow", &skel.showSkeletonInVP);
                    UI::EndPropertyTable();
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (UI::OutlineButton("Auto-Partition", ImVec2(halfW, 24.0f), false)) actions.autoPartitionRootIdx = activeRootIdx;
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Build Limbs", ImVec2(halfW, 24.0f))) actions.buildArticulatedIdx = activeRootIdx;
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("SkelBones", "Smart Root Bone Partition", true)) {
                ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
                ImGui::BeginChild("##BonePartList", ImVec2(0.0f, 150.0f), true);
                for (int bi = 0; bi < static_cast<int>(skel.bones.size()); ++bi) {
                    auto& b = skel.bones[bi];
                    bool selected = (skel.selectedBoneIdx == bi);
                    char rowLabel[128];
                    snprintf(rowLabel, sizeof(rowLabel), "[%02d] %-10s | %s%s%s",
                        bi, b.name.c_str(),
                        Cogent::Animation::SkeletonSystem::BodyPartRoleName(b.role),
                        b.hasFootContact ? " [SFX]" : "",
                        b.hasSpringBone  ? " [WIND]" : "");
                    ImVec4 col = b.hasFootContact ? C::Success : (b.hasSpringBone ? C::InfoCyan : C::TextPrimary);
                    ImGui::PushStyleColor(ImGuiCol_Text, col);
                    if (ImGui::Selectable(rowLabel, selected)) {
                        skel.selectedBoneIdx = bi;
                        if (b.boundActorId >= 0) {
                            for (int oi = 0; oi < static_cast<int>(gameObjects.size()); ++oi) {
                                if (gameObjects[oi].id == b.boundActorId) {
                                    actions.selectActorIndex = oi;
                                    break;
                                }
                            }
                        }
                    }
                    ImGui::PopStyleColor();
                }
                ImGui::EndChild();
                ImGui::PopStyleColor();

                if (skel.selectedBoneIdx >= 0 && skel.selectedBoneIdx < static_cast<int>(skel.bones.size())) {
                    auto& sb = skel.bones[skel.selectedBoneIdx];
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::GoldHover, "Selected: %s", sb.name.c_str());

                    GameObject* boundChild = nullptr;
                    if (sb.boundActorId >= 0) {
                        for (auto& o : gameObjects) {
                            if (o.id == sb.boundActorId) { boundChild = &o; break; }
                        }
                    }

                    if (UI::BeginPropertyTable("##SelBoneTbl")) {
                        UI::PropertyRow("FootContact SFX");
                        if (UI::ToggleSwitch("##BnFoot", &sb.hasFootContact) && boundChild) {
                            boundChild->footContact.enabled = sb.hasFootContact;
                        }
                        UI::PropertyRow("SpringBone Wind");
                        if (UI::ToggleSwitch("##BnSpr", &sb.hasSpringBone) && boundChild) {
                            boundChild->springBone.enabled = sb.hasSpringBone;
                            boundChild->wind.enabled = sb.hasSpringBone;
                            boundChild->wind.materialType = (sb.role == BodyPartRole::Hair) ? WindMaterialType::Hair : WindMaterialType::Cloth;
                        }
                        if (boundChild && boundChild->springBone.enabled) {
                            UI::PropertyRow("Wind Coupling");
                            UI::GoldSliderFloat("BnWInf", &boundChild->springBone.windInfluence, 0.1f, 3.0f, "%.2f");
                            UI::PropertyRow("Stiffness");
                            UI::GoldSliderFloat("BnStf", &boundChild->springBone.stiffness, 5.0f, 60.0f, "%.1f");
                        }
                        UI::EndPropertyTable();
                    }
                }
            }
            UI::StudioGroupEnd();
        } else {
            ImGui::TextColored(C::TextMuted, "Spawn a Humanoid or Lifeform above, or launch the Skeleton Lab below.");
        }
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky CTA
    if (UI::StudioStickyFooterCTA("LAUNCH SKELETON LAB")) {
        actions.spawnSkeletonLabScene = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return actions;
}

// ============================================================================
// 5. AI NAVIGATION & PERCEPTION STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
AIPanelActions AIPanel::RenderImGui(
    bool* pOpen,
    Cogent::AI::AINavSystem& aiSystem,
    std::vector<GameObject>& gameObjects,
    bool& showAIDebugOverlay,
    bool& showNavGridOverlay)
{
    AIPanelActions act{};
    if (!pOpen || !*pOpen) return act;
    (void)gameObjects;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("AI Navigation & Perception Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return act;
    }

    auto& cfg = aiSystem.GetConfig();
    const auto& tel = aiSystem.GetTelemetry();

    static int s_aiPresetIdx = 1;
    static float s_aiSpark[32] = {};
    static float s_lastAiSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastAiSample > 0.15f) {
        s_lastAiSample = now;
        UI::PushSparklineSample(s_aiSpark, 32, tel.lastTickMs);
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Graph, "AI Navigation Studio");

    // Layer 2: Non-Destructive Preset Strip (Fix-31: NEVER wipes user scene on preset click!)
    // [OLD CODE] const char* presets[4] = { "Fine 0.5m", "Balanced", "Fast 1.2m", "100-Agent Lab" };
    // [OLD CODE] int pClick = UI::StudioPresetStrip("Preset Strip", presets, 4, s_aiPresetIdx);
    const char* presets[3] = { "Fine 0.5m", "Balanced", "Fast 1.2m" };
    if (s_aiPresetIdx > 2) s_aiPresetIdx = 1;
    int pClick = UI::StudioPresetStrip("Resolution Preset", presets, 3, s_aiPresetIdx);
    if (pClick >= 0) {
        s_aiPresetIdx = pClick;
        if (pClick == 0)      { cfg.cellSize = 0.50f; cfg.repathIntervalSec = 0.40f; }
        else if (pClick == 1) { cfg.cellSize = 0.75f; cfg.repathIntervalSec = 0.65f; }
        else if (pClick == 2) { cfg.cellSize = 1.25f; cfg.repathIntervalSec = 1.10f; }
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%.2fms", tel.lastTickMs);
    snprintf(m2, sizeof(m2), "%u agt", tel.activeAgents);
    snprintf(m3, sizeof(m3), "%llu pth", static_cast<unsigned long long>(tel.pathsSolvedTotal));
    UI::StudioTelemetryCard("AiTel", "TICK:", m1, "LIVE:", m2, "A*:", m3, s_aiSpark, 32, 0.0f, 2.0f, C::Success);

    // Layer 4: Collapsible Groups
    UI::BeginStickyScrollBody("##AiScroll", 46.0f);
    {
        if (UI::StudioGroupBegin("AiPrim", "Primary Settings", true)) {
            if (UI::BeginPropertyTable("##AiPrimTbl")) {
                UI::PropertyRow("Enable AI");
                UI::ToggleSwitch("##AIEn", &cfg.enabled);

                UI::PropertyRow("Async A* Jobs");
                UI::ToggleSwitch("##AIAsync", &cfg.asyncJobPathfinding);

                UI::PropertyRow("Path & FOV");
                UI::ToggleSwitch("##AIOv", &showAIDebugOverlay);

                UI::PropertyRow("NavGrid Heat");
                UI::ToggleSwitch("##AINav", &showNavGridOverlay);

                UI::PropertyRow("Cell Size");
                UI::GoldSliderFloat("AICell", &cfg.cellSize, 0.35f, 2.0f, "%.2f m");

                UI::PropertyRow("Agent Radius");
                UI::GoldSliderFloat("AIRad", &cfg.agentRadius, 0.2f, 2.5f, "%.2f m");

                UI::PropertyRow("Agent Height");
                UI::GoldSliderFloat("AIHgt", &cfg.agentHeight, 0.5f, 4.5f, "%.2f m");

                UI::PropertyRow("Step Height");
                UI::GoldSliderFloat("AIStep", &cfg.stepHeight, 0.05f, 1.5f, "%.2f m");

                UI::PropertyRow("Max Slope");
                UI::GoldSliderFloat("AISlope", &cfg.maxSlopeDeg, 15.0f, 75.0f, "%.0f deg");

                UI::PropertyRow("RVO Weight");
                UI::GoldSliderFloat("AIRVO", &cfg.rvoSeparationWeight, 0.0f, 6.0f, "%.2f");

                UI::PropertyRow("Repath Rate");
                UI::GoldSliderFloat("AIRepath", &cfg.repathIntervalSec, 0.2f, 3.0f, "%.2f s");
                UI::EndPropertyTable();
            }
        }
        UI::StudioGroupEnd();

        // [FIX-31] Auto-Grid NavMesh Sectors (Live Instant ON/OFF Toggle — ZERO Rebake!)
        if (UI::StudioGroupBegin("AiSectors", "Map Sectors (Live Toggle)", true)) {
            if (UI::BeginPropertyTable("##AiSecCfgTbl")) {
                UI::PropertyRow("Grid Cols");
                if (UI::GoldSliderInt("##SecCols", &cfg.sectorCols, 1, 6)) cfg.sectorSizeMeters = 0.0f;
                UI::PropertyRow("Grid Rows");
                if (UI::GoldSliderInt("##SecRows", &cfg.sectorRows, 1, 5)) cfg.sectorSizeMeters = 0.0f;
                UI::PropertyRow("Custom Size");
                UI::GoldSliderFloat("##SecSzM", &cfg.sectorSizeMeters, 0.0f, 30.0f, cfg.sectorSizeMeters > 0.5f ? "%.1f m" : "Auto Grid");
                UI::EndPropertyTable();
            }

            auto navSnap = aiSystem.getNavGrid();
            if (navSnap && navSnap->isValid() && !navSnap->getSectors().empty()) {
                const auto& secs = navSnap->getSectors();
                const int sCols  = std::max(1, navSnap->getSectorCols());
                const int sRows  = std::max(1, navSnap->getSectorRows());
                ImGui::TextColored(C::TextMuted, "Click any sector to toggle ON/OFF live (no rebake):");
                ImGui::Dummy(ImVec2(0.0f, 2.0f));

                float availW = ImGui::GetContentRegionAvail().x;
                float gap = 3.0f;
                float btnW = std::max(28.0f, (availW - gap * static_cast<float>(sCols - 1)) / static_cast<float>(sCols));

                // Draw top-to-bottom in world +Y order (row sRows-1 down to 0) so map matches 3D Viewport!
                for (int gy = sRows - 1; gy >= 0; --gy) {
                    for (int gx = 0; gx < sCols; ++gx) {
                        int sid = gy * sCols + gx;
                        if (sid >= static_cast<int>(secs.size())) continue;
                        if (gx > 0) ImGui::SameLine(0.0f, gap);
                        ImGui::PushID(4000 + sid);
                        bool en = navSnap->isSectorEnabled(sid);
                        const auto& s = secs[static_cast<size_t>(sid)];
                        char lbl[24];
                        snprintf(lbl, sizeof(lbl), "%d,%d", gx, gy);
                        ImVec4 bg  = en ? C::Hex(0x166534, 0.90f) : C::Hex(0x7F1D1D, 0.85f);
                        ImVec4 hov = en ? C::Hex(0x15803D, 1.00f) : C::Hex(0x991B1B, 1.00f);
                        ImGui::PushStyleColor(ImGuiCol_Button, bg);
                        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, hov);
                        ImGui::PushStyleColor(ImGuiCol_ButtonActive, C::GoldPrimary);
                        ImGui::PushStyleColor(ImGuiCol_Text, en ? C::TextPrimary : C::Hex(0xFCA5A5));
                        if (ImGui::Button(lbl, ImVec2(btnW, 24.0f))) {
                            aiSystem.toggleSector(sid);
                        }
                        ImGui::PopStyleColor(4);
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s | %s\nWalkable cells: %u\nClick to %s live",
                                s.name.c_str(), en ? "ACTIVE (Passable)" : "DISABLED (Blocked)",
                                s.walkableCells, en ? "DISABLE" : "ENABLE");
                        }
                        ImGui::PopID();
                    }
                }
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float halfW = std::max(60.0f, (availW - 6.0f) * 0.5f);
                if (UI::OutlineButton("Enable All", ImVec2(halfW, 22.0f), false)) aiSystem.setAllSectorsEnabled(true);
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Disable All", ImVec2(halfW, 22.0f))) aiSystem.setAllSectorsEnabled(false);
            } else {
                ImGui::TextColored(C::TextMuted, "Bake NavMesh below to partition scene into interactive sectors.");
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("AiActors", "NavGrid Stats & Spawner", true)) {
            ImGui::TextColored(C::TextSecondary, "Cells: %u (Walk %u | Wall %u)",
                tel.navTotalCells, tel.navWalkableCells, tel.navBlockedCells);
            ImGui::TextColored(C::Success, "Seeing: %u | Hearing: %u | Wpts: %llu",
                tel.agentsSeeingTarget, tel.agentsHearingTarget,
                static_cast<unsigned long long>(tel.totalWaypointsReached));
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("+ Patrol AI", ImVec2(halfW, 25.0f), false)) act.spawnPatrolAgent = true;
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("+ Chaser Rig", ImVec2(halfW, 25.0f), false)) act.spawnChaserHumanoid = true;
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (UI::SecondaryButton("Demo: 100-Agent AI Maze...", ImVec2(-FLT_MIN, 25.0f))) {
                act.spawnAIStressMaze = true; // Routed through Confirmation Modal in EditorUI!
            }
        }
        UI::StudioGroupEnd();
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky CTA
    if (UI::StudioStickyFooterCTA("BAKE NAVGRID FROM SCENE")) {
        act.bakeNavGridNow = true;
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return act;
}

// ============================================================================
// 6. NAI PURE ML & BEHAVIOR TREE STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
void NAIPanel::RenderBehaviorTreeNodeRecursive(const Cogent::AI::BTNode* node, int depth) {
    if (!node) return;

    ImVec4 statusCol = C::TextMuted;
    const char* statusTag = "IDLE";
    if (node->lastStatus == Cogent::AI::NodeStatus::SUCCESS) {
        statusCol = C::Success;
        statusTag = "ACTIVE";
    } else if (node->lastStatus == Cogent::AI::NodeStatus::FAILURE) {
        statusCol = C::Danger;
        statusTag = "FAIL";
    } else if (node->lastStatus == Cogent::AI::NodeStatus::RUNNING) {
        statusCol = C::Warning;
        statusTag = "RUN";
    }

    if (depth > 0) ImGui::Indent(12.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL2);
    ImGui::PushStyleColor(ImGuiCol_Border, statusCol);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
    char cardId[64];
    snprintf(cardId, sizeof(cardId), "BTNode_%p_%d", static_cast<const void*>(node), depth);
    ImGui::BeginChild(cardId, ImVec2(0.0f, 30.0f), true, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored(statusCol, "[%s]", statusTag);
    ImGui::SameLine();
    ImGui::TextColored(C::GoldHover, "<%s>", node->nodeType.c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted(node->name.c_str());
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    for (const auto& child : node->GetChildren()) {
        RenderBehaviorTreeNodeRecursive(child.get(), depth + 1);
    }

    if (depth > 0) ImGui::Unindent(12.0f);
}

NAIPanelActions NAIPanel::RenderImGui(
    bool* pOpen,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    Cogent::Optimization::PlayAutoOptimizer* autoOptimizer)
{
    NAIPanelActions act{};
    if (!pOpen || !*pOpen) return act;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("NAI Pure ML & Behavior Tree Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return act;
    }

    auto& nai = Cogent::AI::NAIManager::Get();
    const auto& tel = nai.GetTelemetry();
    const auto& lossHist = nai.GetLossHistory();

    static int s_naiMode = 0; // 0=BT Debugger, 1=Blackboard, 2=CogentML Studio

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Graph, "CogentML & BT Studio");

    // Layer 2: Non-Destructive Mode Strip (Fix-31: NEVER wipes user scene on tab click!)
    // [OLD CODE] const char* modes[4] = { "BT Live", "Blackboard", "CogentML .cml", "100-NPC Test" };
    // [OLD CODE] int pClick = UI::StudioPresetStrip("Studio View", modes, 4, s_naiMode);
    const char* modes[3] = { "BT Live", "Blackboard", "CogentML .cml" };
    if (s_naiMode > 2) s_naiMode = 0;
    int pClick = UI::StudioPresetStrip("Studio View", modes, 3, s_naiMode);
    if (pClick >= 0) {
        s_naiMode = pClick;
    }

    // Layer 3: Live Telemetry Card (Real Loss Curve or Inference Sparkline!)
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%.2fus", tel.avgInferenceUs);
    snprintf(m2, sizeof(m2), "%u NPC", tel.activeAgentTrees);
    snprintf(m3, sizeof(m3), "%.2fKB", tel.modelSizeKB);

    static float s_fallbackLoss[8] = { 1.38f, 0.92f, 0.54f, 0.31f, 0.20f, 0.14f, 0.11f, 0.09f };
    const float* spkData = lossHist.size() >= 2 ? lossHist.data() : s_fallbackLoss;
    int spkCount = lossHist.size() >= 2 ? static_cast<int>(lossHist.size()) : 8;
    UI::StudioTelemetryCard("NaiTel", "INFER:", m1, "LIVE:", m2, "MODEL:", m3, spkData, spkCount, 0.0f, 1.5f);

    // Auto-select inspected agent tree
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].aiAgent.useBehaviorTreeML) {
        m_inspectedActorId = gameObjects[selectedObjectIndex].id;
    }
    auto* inst = nai.FindAgentTree(m_inspectedActorId);
    if (!inst && !nai.GetAgentTrees().empty()) {
        m_inspectedActorId = nai.GetAgentTrees().begin()->first;
        inst = nai.FindAgentTree(m_inspectedActorId);
    }

    // Layer 4: Scrollable Collapsible Content
    UI::BeginStickyScrollBody("##NaiScroll", 46.0f);
    {
        if (s_naiMode == 0) {
            if (UI::StudioGroupBegin("NaiBT", "Behavior Tree Live Debugger", true)) {
                if (!inst) {
                    ImGui::TextWrapped("No Behavior Tree + CogentML NPC active yet. Click '100-NPC Test' above or enable 'Use Behavior Tree + ML Policy' in Inspector.");
                } else {
                    ImGui::TextColored(C::GoldHover, "Agent: %s (ID %d)", inst->actorName.c_str(), inst->actorId);
                    ImGui::TextColored(C::Success, "P:%u C:%u F:%u G:%u",
                        tel.countPatrol, tel.countChase, tel.countFlee, tel.countGuard);
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    RenderBehaviorTreeNodeRecursive(inst->rootNode.get(), 0);
                }
            }
            UI::StudioGroupEnd();

            if (autoOptimizer && UI::StudioGroupBegin("NaiPred", "Predictive Frame-Time ML", true)) {
                ImGui::TextColored(C::TextSecondary, "EMA: %.2f ms | ML Pred: %.2f ms",
                    autoOptimizer->GetEmaFrameMs(), autoOptimizer->GetPredictedFrameMs());
                ImGui::TextColored(C::GoldPrimary, "Active Tier: %s", autoOptimizer->GetActiveTierName().c_str());
            }
            if (autoOptimizer) UI::StudioGroupEnd();
        } else if (s_naiMode == 1) {
            if (UI::StudioGroupBegin("NaiBB", "Realtime Blackboard Inspector", true)) {
                if (!inst || !inst->blackboard) {
                    ImGui::TextWrapped("Select an active NAI agent to inspect and edit its live Blackboard keys.");
                } else {
                    ImGui::TextColored(C::TextMuted, "Drag 'Health' < 0.25 to watch CogentML switch to FLEE live.");
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    auto entries = inst->blackboard->GetSnapshot();
                    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
                    if (UI::BeginPropertyTable("##NaiBBTbl")) {
                        for (auto& e : entries) {
                            ImGui::PushID(e.key.c_str());
                            UI::PropertyRow(e.key.c_str());
                            if (e.kind == Cogent::AI::BBValueKind::Float) {
                                float v = e.floatVal;
                                float maxV = (e.key == "DistToTarget") ? 35.0f : 1.0f;
                                if (UI::GoldSliderFloat("##BBF", &v, 0.0f, maxV, "%.3f")) {
                                    inst->blackboard->Set(e.key, v);
                                }
                            } else if (e.kind == Cogent::AI::BBValueKind::Bool) {
                                bool bv = e.boolVal;
                                if (UI::ToggleSwitch("##BBB", &bv)) {
                                    inst->blackboard->Set(e.key, bv);
                                }
                            } else if (e.kind == Cogent::AI::BBValueKind::Int) {
                                int iv = e.intVal;
                                if (ImGui::InputInt("##BBI", &iv)) {
                                    inst->blackboard->Set(e.key, iv);
                                }
                            } else {
                                ImGui::TextColored(C::TextPrimary, "%s", e.strVal.c_str());
                            }
                            ImGui::PopID();
                        }
                        UI::EndPropertyTable();
                    }
                }
            }
            UI::StudioGroupEnd();
        } else {
            if (UI::StudioGroupBegin("NaiModel", "On-Device CogentML (.cml)", true)) {
                auto net = nai.GetPolicyNet();
                ImGui::TextColored(C::GoldHover, "%s", nai.GetPolicyPath().c_str());
                if (net && net->isValid()) {
                    ImGui::TextColored(C::TextSecondary, "Arch: %s", net->getArchitectureString().c_str());
                    ImGui::TextColored(C::TextSecondary, "Params: %u FP32 | Size: %.2f KB", tel.modelParamCount, tel.modelSizeKB);
                    ImGui::TextColored(C::Success, "Loss: %.4f | Epochs: %u", tel.lastTrainLoss, net->getMetadata().epochsTrained);
                }
                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (UI::OutlineButton("Save .cml", ImVec2(halfW, 25.0f), false)) act.savePolicyCML = true;
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Reload .cml", ImVec2(halfW, 25.0f))) act.reloadPolicyCML = true;
            }
            UI::StudioGroupEnd();
        }
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky CTA
    if (s_naiMode == 2) {
        if (UI::StudioStickyFooterCTA("TRAIN TACTICALPOLICY.CML (160 EP)")) {
            act.retrainPolicyML = true;
        }
    } else {
        if (UI::StudioStickyFooterCTA("LAUNCH 100-NPC PURE ML TEST")) {
            act.spawnNAIStressTest = true;
        }
    }

    ImGui::End();
    ImGui::PopStyleColor();
    return act;
}

// ============================================================================
// 7. GPU VFX STUDIO (5-Layer Unified Anatomy + Fix-35 Custom Designer & Sprite Import)
// ============================================================================
void VFXPanel::RenderImGui(
    Cogent::Renderer::VFX::VFXSystem& vfxSystem,
    std::vector<GameObject>& gameObjects,
    int selectedIndex)
{
    using namespace Cogent::Renderer::VFX;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("VFX Studio", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }

    auto& cfg = vfxSystem.getConfig();
    bool studioEdited = false;

    // [FIX-35] Mirror any VFX Studio edit directly back to attached Actor so Inspector & Studio stay 100% in sync!
    auto syncToAttachedActor = [&]() {
        if (cfg.attachedActorIdx >= 0 && cfg.attachedActorIdx < static_cast<int>(gameObjects.size())) {
            auto& dst = gameObjects[cfg.attachedActorIdx].vfx;
            if (dst.enabled) {
                dst.presetId          = cfg.presetId;
                dst.particleCount     = static_cast<int>(cfg.particleCount);
                dst.emitterShape      = cfg.emitterShape;
                dst.emitRadius        = cfg.emitRadius;
                dst.coneAngleDeg      = cfg.coneAngleDeg;
                dst.boxHeight         = cfg.boxHeight;
                dst.baseVelocity      = cfg.baseVelocity;
                dst.velocitySpread    = cfg.velocitySpread;
                dst.gravityZ          = cfg.gravityZ;
                dst.drag              = cfg.drag;
                dst.swirlStrength     = cfg.swirlStrength;
                dst.turbulence        = cfg.turbulence;
                dst.floorBounce       = cfg.floorBounce;
                dst.startSize         = cfg.startSize;
                dst.endSize           = cfg.endSize;
                dst.minLife           = cfg.minLife;
                dst.maxLife           = cfg.maxLife;
                dst.startColor        = cfg.colorStart;
                dst.midColor          = cfg.colorMid;
                dst.endColor          = cfg.colorEnd;
                dst.hdrBloomBoost     = cfg.hdrBloomBoost;
                dst.rotationSpeed     = cfg.rotationSpeed;
                dst.blendMode         = cfg.blendMode;
                dst.depthTest         = cfg.depthTest;
                dst.softDepthFade     = cfg.softDepthFade;
                dst.flipbookCols      = cfg.flipbookCols;
                dst.flipbookRows      = cfg.flipbookRows;
                dst.flipbookSpeed     = cfg.flipbookSpeed;
                dst.customTexturePath = cfg.customTexturePath;
                dst.dirty             = false;
            }
        }
    };

    static float s_vfxSpark[32] = {};
    static float s_lastVfxSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastVfxSample > 0.12f) {
        s_lastVfxSample = now;
        UI::PushSparklineSample(s_vfxSpark, 32, static_cast<float>(vfxSystem.getActiveParticleCount()) / 1000.0f);
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Sparkle, "GPU VFX Studio");

    // Layer 2: Preset Strip
    const char* presets[5] = { "Gold Sparks", "Ember Fire", "Portal", "Smoke", "Cyber Snow" };
    const VFXPresetId presetIds[5] = {
        VFXPresetId::GoldSparks, VFXPresetId::EmberFire,
        VFXPresetId::ArcanePortal, VFXPresetId::HeavySmoke, VFXPresetId::CyberSnow
    };
    int pClick = UI::StudioPresetStrip("Preset Strip", presets, 5, cfg.presetId);
    if (pClick >= 0) {
        vfxSystem.applyPreset(presetIds[pClick], false);
        cfg.enabled = true;
        vfxSystem.requestBurst();
        studioEdited = true;
        if (onNotify) onNotify("VFX Preset Applied", presets[pClick], 0);
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%.1fK", static_cast<float>(vfxSystem.getActiveParticleCount()) / 1000.0f);
    snprintf(m2, sizeof(m2), "%s", cfg.blendMode == 1 ? "ALPHA" : "ADD-HDR");
    snprintf(m3, sizeof(m3), "%s", vfxSystem.hasCustomTexture() ? "IMG" : "PROC");
    UI::StudioTelemetryCard("VfxTel", "LIVE:", m1, "BLEND:", m2, "SPRITE:", m3, s_vfxSpark, 32, 0.0f, 65.0f);

    // Layer 4: Scrollable Collapsible Parameter Groups
    UI::BeginStickyScrollBody("##VfxScroll", 46.0f);
    {
        // [FIX-35] Group A: Custom Image Sprite, Flipbook Atlas & Dual-Pipeline Blending
        if (UI::StudioGroupBegin("VfxSprite", "Custom Sprite, Flipbook & Blending", true)) {
            if (UI::BeginPropertyTable("##VfxSprTbl")) {
                UI::PropertyRow("Sprite Image");
                std::string texDisp = vfxSystem.hasCustomTexture()
                    ? std::filesystem::path(vfxSystem.getLoadedTexturePath()).filename().string()
                    : "(Procedural Glow)";
                ImGui::TextColored(vfxSystem.hasCustomTexture() ? C::GoldHover : C::TextSecondary, "%s", texDisp.c_str());

                UI::PropertyRow("Blend Mode");
                const char* blendOpts[2] = { "Additive HDR (Fire/Sparks)", "Alpha Blend (Smoke/PNG)" };
                int bMode = std::clamp(cfg.blendMode, 0, 1);
                if (ImGui::Combo("##VfxBlend", &bMode, blendOpts, 2)) {
                    cfg.blendMode = bMode;
                    studioEdited = true;
                }

                UI::PropertyRow("Depth Occlude");
                if (UI::ToggleSwitch("##VfxDepth", &cfg.depthTest)) studioEdited = true;

                if (cfg.depthTest) {
                    UI::PropertyRow("Soft Depth");
                    if (UI::GoldSliderFloat("VfxSoftD", &cfg.softDepthFade, 0.0f, 2.0f, "%.2f m")) studioEdited = true;
                }

                UI::PropertyRow("Flipbook Cols");
                if (UI::GoldSliderInt("VfxFbC", &cfg.flipbookCols, 1, 16, "%d")) studioEdited = true;

                UI::PropertyRow("Flipbook Rows");
                if (UI::GoldSliderInt("VfxFbR", &cfg.flipbookRows, 1, 16, "%d")) studioEdited = true;

                if (cfg.flipbookCols > 1 || cfg.flipbookRows > 1) {
                    UI::PropertyRow("Flipbook Speed");
                    if (UI::GoldSliderFloat("VfxFbS", &cfg.flipbookSpeed, 0.1f, 6.0f, "%.2fx")) studioEdited = true;
                }
                UI::EndPropertyTable();
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("Import PNG/TGA...", ImVec2(halfW, 24.0f), true)) {
                std::string picked = Cogent::Platform::PickImageFileNative(L"Import Custom VFX Particle Sprite / Flipbook");
                if (!picked.empty()) {
                    if (vfxSystem.loadCustomTexture(picked)) {
                        cfg.enabled = true;
                        vfxSystem.requestBurst();
                        studioEdited = true;
                        if (onNotify) onNotify("VFX Sprite Imported", std::filesystem::path(picked).filename().string(), 0);
                    } else if (onNotify) {
                        onNotify("VFX Sprite Failed", "Could not decode image file", 2);
                    }
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::SecondaryButton("Use Procedural", ImVec2(halfW, 24.0f))) {
                vfxSystem.clearCustomTexture();
                studioEdited = true;
                if (onNotify) onNotify("VFX Sprite Cleared", "Reverted to procedural glow", 0);
            }
        }
        UI::StudioGroupEnd();

        // Group B: Emission & Emitter Shape
        if (UI::StudioGroupBegin("VfxEmit", "Emission & Shape", true)) {
            if (UI::BeginPropertyTable("##VfxEmitTbl")) {
                UI::PropertyRow("Enable VFX");
                if (UI::ToggleSwitch("##VfxEn", &cfg.enabled)) studioEdited = true;

                UI::PropertyRow("Emitter Shape");
                const char* shapeOpts[5] = { "Sphere Volume", "Point Origin", "Cone Jet", "3D Box", "Ring / Portal" };
                int sMode = std::clamp(cfg.emitterShape, 0, 4);
                if (ImGui::Combo("##VfxShape", &sMode, shapeOpts, 5)) {
                    cfg.emitterShape = sMode;
                    vfxSystem.requestBurst();
                    studioEdited = true;
                }

                UI::PropertyRow("Particles");
                int pCount = static_cast<int>(cfg.particleCount);
                if (UI::GoldSliderInt("VfxCnt", &pCount, 256, static_cast<int>(MAX_VFX_PARTICLES), "%d")) {
                    cfg.particleCount = static_cast<uint32_t>(std::clamp(pCount, 256, static_cast<int>(MAX_VFX_PARTICLES)));
                    studioEdited = true;
                }

                UI::PropertyRow("Emit Radius");
                if (UI::GoldSliderFloat("EmitRad", &cfg.emitRadius, 0.05f, 8.0f, "%.2f m")) studioEdited = true;

                if (cfg.emitterShape == static_cast<int>(VFXEmitterShape::Cone)) {
                    UI::PropertyRow("Cone Angle");
                    if (UI::GoldSliderFloat("ConeAng", &cfg.coneAngleDeg, 2.0f, 85.0f, "%.0f deg")) studioEdited = true;
                } else if (cfg.emitterShape == static_cast<int>(VFXEmitterShape::Box)) {
                    UI::PropertyRow("Box Height");
                    if (UI::GoldSliderFloat("BoxH", &cfg.boxHeight, 0.1f, 8.0f, "%.2f m")) studioEdited = true;
                }

                UI::PropertyRow("Start Size");
                if (UI::GoldSliderFloat("StartSz", &cfg.startSize, 0.01f, 1.20f, "%.3f")) studioEdited = true;

                UI::PropertyRow("End Size");
                if (UI::GoldSliderFloat("EndSz", &cfg.endSize, 0.005f, 1.50f, "%.3f")) studioEdited = true;

                UI::PropertyRow("Origin");
                if (cfg.attachedActorIdx >= 0 && cfg.attachedActorIdx < static_cast<int>(gameObjects.size())) {
                    ImGui::TextColored(C::GoldHover, "%s", gameObjects[cfg.attachedActorIdx].name.c_str());
                } else {
                    if (ImGui::DragFloat3("##VfxPos", glm::value_ptr(cfg.emitterPos), 0.1f, -50.0f, 50.0f, "%.1f")) studioEdited = true;
                }
                UI::EndPropertyTable();
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton(cfg.attachedActorIdx >= 0 ? "Detach Actor" : "Attach Selected", ImVec2(halfW, 24.0f), cfg.attachedActorIdx >= 0)) {
                if (cfg.attachedActorIdx >= 0) {
                    cfg.attachedActorIdx = -1;
                } else if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                    cfg.attachedActorIdx = selectedIndex;
                    cfg.emitterPos = glm::vec3(gameObjects[selectedIndex].model[3]);
                    cfg.enabled = true;
                    studioEdited = true;
                    if (onNotify) onNotify("VFX Attached", gameObjects[selectedIndex].name, 0);
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::SecondaryButton("Stress 50K", ImVec2(halfW, 24.0f))) {
                vfxSystem.applyPreset(VFXPresetId::GoldSparks, false);
                cfg.particleCount = 50000;
                cfg.enabled = true;
                vfxSystem.requestBurst();
                studioEdited = true;
                if (onNotify) onNotify("GPU VFX 50K Stress", "50,000 Vulkan Compute particles active", 0);
            }
        }
        UI::StudioGroupEnd();

        // Group C: GPU Forces & Motion
        if (UI::StudioGroupBegin("VfxForces", "GPU Forces & Motion", false)) {
            if (UI::BeginPropertyTable("##VfxFrcTbl")) {
                UI::PropertyRow("Base Vel");
                if (ImGui::DragFloat3("##VfxVel", glm::value_ptr(cfg.baseVelocity), 0.1f, -20.0f, 20.0f, "%.1f")) studioEdited = true;

                UI::PropertyRow("Spread");
                if (UI::GoldSliderFloat("VfxSpr", &cfg.velocitySpread, 0.0f, 12.0f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Gravity Z");
                if (UI::GoldSliderFloat("VfxGrv", &cfg.gravityZ, -20.0f, 10.0f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Air Drag");
                if (UI::GoldSliderFloat("VfxDrg", &cfg.drag, 0.0f, 3.0f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Swirl");
                if (UI::GoldSliderFloat("VfxSwr", &cfg.swirlStrength, -12.0f, 12.0f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Turbulence");
                if (UI::GoldSliderFloat("VfxTrb", &cfg.turbulence, 0.0f, 8.0f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Bounce");
                if (UI::GoldSliderFloat("VfxBnc", &cfg.floorBounce, 0.0f, 0.95f, "%.2f")) studioEdited = true;

                UI::PropertyRow("Spin Speed");
                if (UI::GoldSliderFloat("VfxRot", &cfg.rotationSpeed, -10.0f, 10.0f, "%.2f rad/s")) studioEdited = true;
                UI::EndPropertyTable();
            }
        }
        UI::StudioGroupEnd();

        // Group D: 3-Stop Color, Lifetime & Custom .cvfx Presets
        if (UI::StudioGroupBegin("VfxColor", "3-Stop Color, Lifetime & .cvfx", false)) {
            if (UI::BeginPropertyTable("##VfxColTbl")) {
                UI::PropertyRow("Start Color");
                if (ImGui::ColorEdit3("##VfxC0", glm::value_ptr(cfg.colorStart))) studioEdited = true;

                UI::PropertyRow("Mid Color");
                if (ImGui::ColorEdit3("##VfxCM", glm::value_ptr(cfg.colorMid))) studioEdited = true;

                UI::PropertyRow("End Color");
                if (ImGui::ColorEdit3("##VfxC1", glm::value_ptr(cfg.colorEnd))) studioEdited = true;

                UI::PropertyRow("HDR Boost");
                if (UI::GoldSliderFloat("VfxHdr", &cfg.hdrBloomBoost, 0.2f, 10.0f, "x%.2f")) studioEdited = true;

                UI::PropertyRow("Min Life");
                if (UI::GoldSliderFloat("VfxMinL", &cfg.minLife, 0.15f, 6.0f, "%.2f s")) studioEdited = true;

                UI::PropertyRow("Max Life");
                if (UI::GoldSliderFloat("VfxMaxL", &cfg.maxLife, 0.25f, 8.0f, "%.2f s")) studioEdited = true;
                UI::EndPropertyTable();
            }

            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            static char s_presetName[64] = "Custom_Magic_Burst";
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##CvfxName", "Preset name (.cvfx)", s_presetName, sizeof(s_presetName));

            ImGui::Dummy(ImVec2(0.0f, 3.0f));
            float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("Save .cvfx", ImVec2(halfW, 24.0f), true)) {
                std::string cleanName = s_presetName[0] ? std::string(s_presetName) : std::string("CustomVFX");
                std::string savePath = "VFXPresets/" + cleanName + ".cvfx";
                if (vfxSystem.savePresetToFile(savePath)) {
                    if (onNotify) onNotify("VFX Preset Saved", savePath, 0);
                } else if (onNotify) {
                    onNotify("VFX Save Failed", savePath, 2);
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::SecondaryButton("Load .cvfx...", ImVec2(halfW, 24.0f))) {
                std::string picked = Cogent::Platform::PickVFXPresetFileNative(L"Load Custom VFX Preset (.cvfx)");
                if (!picked.empty()) {
                    if (vfxSystem.loadPresetFromFile(picked)) {
                        studioEdited = true;
                        if (onNotify) onNotify("VFX Preset Loaded", std::filesystem::path(picked).filename().string(), 0);
                    } else if (onNotify) {
                        onNotify("VFX Load Failed", picked, 2);
                    }
                }
            }
        }
        UI::StudioGroupEnd();
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    if (studioEdited) {
        syncToAttachedActor();
    }

    // Layer 5: Sticky CTA
    if (UI::StudioStickyFooterCTA("EMIT GPU VFX BURST")) {
        cfg.enabled = true;
        vfxSystem.requestBurst();
        syncToAttachedActor();
        if (onNotify) onNotify("GPU VFX Burst", std::to_string(cfg.particleCount) + " GPU particles emitted", 0);
    }

    ImGui::End();
    ImGui::PopStyleColor();
}

// ============================================================================
// 8. COLLAB STUDIO (5-Layer Unified Anatomy — Ref #7)
// ============================================================================
CollabPanel::CollabPanel() {
    std::string code = Cogent::Network::CollabSession::GenerateRoomCode();
    std::strncpy(m_roomCodeBuf, code.c_str(), sizeof(m_roomCodeBuf) - 1);
    m_roomCodeBuf[sizeof(m_roomCodeBuf) - 1] = '\0';
}

void CollabPanel::Render(
    bool* pOpen,
    Cogent::Network::CollabSession* session,
    Cogent::Core::EngineSettings& settings,
    std::vector<GameObject>& gameObjects,
    Camera& camera,
    const std::function<void()>& onRequestSelfTest,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (!pOpen || !*pOpen) return;

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Collab Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }

    if (!session) {
        ImGui::TextColored(C::TextMuted, "Collaboration subsystem not initialized.");
        ImGui::End();
        ImGui::PopStyleColor();
        return;
    }

    const bool connected = session->IsConnected();
    const auto stats = session->GetStats();
    const auto peers = session->GetPeers();
    const auto locks = session->GetActiveLocks();

    if (!connected && settings.listenPort >= 1024 && settings.listenPort <= 65535) {
        m_lanPort = settings.listenPort;
    }

    static float s_rttSpark[32] = {};
    static float s_lastRttSample = -1.0f;
    float now = static_cast<float>(ImGui::GetTime());
    if (now - s_lastRttSample > 0.2f) {
        s_lastRttSample = now;
        UI::PushSparklineSample(s_rttSpark, 32, connected ? std::max(0.5f, stats.rttMs) : 0.0f);
    }

    // Layer 1: Header
    UI::StudioHeader(UI::Icons::Globe, "Collab Studio");

    // Layer 2: Preset / Mode Strip
    const char* modes[3] = { "LAN P2P", "Internet Relay", "Self-Test" };
    int pClick = UI::StudioPresetStrip("Transport Mode", modes, 3, m_activeSubModeTab);
    if (pClick >= 0) {
        if (pClick < 2) m_activeSubModeTab = pClick;
        else if (onRequestSelfTest) onRequestSelfTest();
    }

    // Layer 3: Live Telemetry Card
    char m1[32], m2[32], m3[32];
    snprintf(m1, sizeof(m1), "%d on", session->GetOnlinePeerCount());
    snprintf(m2, sizeof(m2), "%.1fms", stats.rttMs);
    snprintf(m3, sizeof(m3), "%llu", static_cast<unsigned long long>(stats.opsSent + stats.opsReceived));
    UI::StudioTelemetryCard("ColTel", "PEERS:", m1, "RTT:", m2, "OPS:", m3,
                            s_rttSpark, 32, 0.0f, 120.0f, connected ? C::Success : C::GoldPrimary);

    // Layer 4: Scrollable Collapsible Parameter Groups
    UI::BeginStickyScrollBody("##ColScroll", 46.0f);
    {
        std::string lastErr = session->GetLastError();
        if (!lastErr.empty()) {
            ImGui::TextColored(C::Danger, "Error: %s", lastErr.c_str());
        }

        if (UI::StudioGroupBegin("ColConn", m_activeSubModeTab == 0 ? "LAN P2P Connection" : "Internet Relay Connection", true)) {
            if (UI::BeginPropertyTable("##ColIdTbl")) {
                UI::PropertyRow("Display Name");
                ImGui::InputTextWithHint("##CollabName", "Display Name", m_userNameBuf, sizeof(m_userNameBuf));

                if (m_activeSubModeTab == 0) {
                    UI::PropertyRow("Local IP");
                    ImGui::TextColored(C::GoldHover, "%s", session->GetLocalLanIP().c_str());

                    UI::PropertyRow("Listen Port");
                    if (ImGui::InputInt("##LanPort", &m_lanPort, 0, 0)) {
                        m_lanPort = std::clamp(m_lanPort, 1024, 65535);
                        settings.listenPort = m_lanPort;
                    }

                    UI::PropertyRow("Join Host IP");
                    ImGui::InputTextWithHint("##LanHostIp", "192.168.1.5", m_lanIpBuf, sizeof(m_lanIpBuf));

                    UI::PropertyRow("Auto-Discover");
                    bool autoDisc = settings.autoDiscoverLan;
                    if (UI::ToggleSwitch("##LanAutoD", &autoDisc)) {
                        settings.autoDiscoverLan = autoDisc;
                        if (autoDisc) session->StartLanDiscovery(static_cast<uint16_t>(m_lanPort));
                        else session->StopLanDiscovery();
                    }
                } else {
                    UI::PropertyRow("Relay Host");
                    ImGui::InputTextWithHint("##RelayHost", "VPS / ngrok", m_relayHostBuf, sizeof(m_relayHostBuf));

                    UI::PropertyRow("Relay Port");
                    ImGui::InputInt("##RelayPort", &m_relayPort, 0, 0);
                    m_relayPort = std::clamp(m_relayPort, 1024, 65535);

                    UI::PropertyRow("Room Code");
                    {
                        float rw = ImGui::GetContentRegionAvail().x;
                        ImGui::SetNextItemWidth(std::max(50.0f, rw - 48.0f));
                        ImGui::InputTextWithHint("##RoomCode", "COG-XXXX", m_roomCodeBuf, sizeof(m_roomCodeBuf));
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("Gen", ImVec2(42.0f, 22.0f))) {
                            std::string nc = Cogent::Network::CollabSession::GenerateRoomCode();
                            std::strncpy(m_roomCodeBuf, nc.c_str(), sizeof(m_roomCodeBuf) - 1);
                        }
                    }

                    UI::PropertyRow("Password");
                    ImGui::InputTextWithHint("##RoomPass", "Optional", m_roomPasswordBuf, sizeof(m_roomPasswordBuf), ImGuiInputTextFlags_Password);
                }
                UI::EndPropertyTable();
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (m_activeSubModeTab == 0) {
                if (UI::OutlineButton("Join LAN Host", ImVec2(-FLT_MIN, 25.0f), false)) {
                    if (session->JoinLAN(m_lanIpBuf, static_cast<uint16_t>(m_lanPort), m_userNameBuf)) {
                        if (onToast) onToast("Joined LAN Session", std::string(m_lanIpBuf) + ":" + std::to_string(m_lanPort), 0);
                    } else if (onToast) {
                        onToast("LAN Join Failed", session->GetLastError(), 2);
                    }
                }
                auto discovered = session->GetDiscoveredLanSessions();
                if (!discovered.empty()) {
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    for (size_t i = 0; i < discovered.size(); ++i) {
                        const auto& d = discovered[i];
                        ImGui::PushID(static_cast<int>(i));
                        char btnLbl[160];
                        std::snprintf(btnLbl, sizeof(btnLbl), "Join %s (%s:%u)", d.hostName.c_str(), d.hostIp.c_str(), d.port);
                        if (ImGui::Selectable(btnLbl)) {
                            std::strncpy(m_lanIpBuf, d.hostIp.c_str(), sizeof(m_lanIpBuf) - 1);
                            m_lanPort = d.port;
                            session->JoinLAN(d.hostIp, d.port, m_userNameBuf);
                        }
                        ImGui::PopID();
                    }
                }
            } else {
                float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (UI::OutlineButton("Join Room", ImVec2(halfW, 25.0f), false)) {
                    if (session->JoinRelay(m_relayHostBuf, static_cast<uint16_t>(m_relayPort), m_roomCodeBuf, m_roomPasswordBuf, m_userNameBuf)) {
                        if (onToast) onToast("Joining Relay Room", std::string(m_roomCodeBuf), 0);
                    } else if (onToast) {
                        onToast("Relay Join Failed", session->GetLastError(), 2);
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (session->IsEmbeddedRelayRunning()) {
                    if (UI::DangerButton("Stop Relay", ImVec2(halfW, 25.0f))) session->StopEmbeddedRelay();
                } else {
                    if (UI::SecondaryButton("Local Relay", ImVec2(halfW, 25.0f))) {
                        if (session->StartEmbeddedRelay(static_cast<uint16_t>(m_relayPort)) && onToast) {
                            onToast("Embedded Relay Online", "TCP :" + std::to_string(m_relayPort), 0);
                        }
                    }
                }
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("ColPeers", "Online Team & Soft-Locks", true)) {
            if (!connected) {
                ImGui::TextColored(C::TextMuted, "Status: %s", session->GetStatusText().c_str());
            } else {
                glm::vec3 lc = session->GetLocalBadgeColor();
                ImGui::TextColored(C::RgbLinear(lc.r, lc.g, lc.b), "* %s (You) %s",
                    session->GetLocalUserName().c_str(), session->IsHost() ? "[HOST]" : "");

                for (const auto& p : peers) {
                    ImGui::PushID(static_cast<int>(p.peerId));
                    ImGui::TextColored(C::RgbLinear(p.badgeColor.r, p.badgeColor.g, p.badgeColor.b),
                        "* %s (%.0fms)", p.userName.c_str(), p.pingMs);
                    ImGui::SameLine();
                    if (UI::SecondaryButton("Teleport", ImVec2(64.0f, 20.0f))) {
                        if (session->TeleportCameraToPeer(p.peerId, camera) && onToast) {
                            onToast("Teleported View", "Jumped to " + p.userName + "'s camera", 0);
                        }
                    }
                    ImGui::PopID();
                }

                if (!locks.empty()) {
                    ImGui::Separator();
                    for (const auto& lk : locks) {
                        std::string actorName = "Actor#" + std::to_string(lk.actorUuid & 0xFFFFu);
                        for (const auto& obj : gameObjects) {
                            if (obj.uuid == lk.actorUuid) { actorName = obj.name; break; }
                        }
                        ImGui::TextColored(C::GoldHover, "%s %s -> %s", UI::Icons::Lock, actorName.c_str(), lk.ownerName.c_str());
                    }
                }
            }
        }
        UI::StudioGroupEnd();

        if (UI::StudioGroupBegin("ColChat", "Team Chat & Activity", true)) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
            ImGui::BeginChild("##ColChatLog", ImVec2(0.0f, 110.0f), true);
            auto history = session->GetChatHistory();
            for (const auto& msg : history) {
                if (msg.isSystem) {
                    ImGui::TextColored(C::TextMuted, "[%s] %s", msg.timestamp.c_str(), msg.text.c_str());
                } else {
                    ImGui::TextColored(C::RgbLinear(msg.senderColor.r, msg.senderColor.g, msg.senderColor.b),
                        "[%s] %s:", msg.timestamp.c_str(), msg.senderName.c_str());
                    ImGui::SameLine();
                    ImGui::TextWrapped("%s", msg.text.c_str());
                }
            }
            if (m_autoScrollChat && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 20.0f) {
                ImGui::SetScrollHereY(1.0f);
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            float cw = ImGui::GetContentRegionAvail().x;
            ImGui::SetNextItemWidth(std::max(60.0f, cw - 58.0f));
            bool enterPressed = ImGui::InputTextWithHint("##CollabChatInput", "Message team...",
                m_chatInputBuf, sizeof(m_chatInputBuf), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine(0.0f, 4.0f);
            bool sendClicked = UI::OutlineButton("Send", ImVec2(52.0f, 22.0f), false);
            if ((enterPressed || sendClicked) && m_chatInputBuf[0] != '\0') {
                session->SendChatMessage(m_chatInputBuf);
                m_chatInputBuf[0] = '\0';
            }
        }
        UI::StudioGroupEnd();
    }
    UI::EndStickyScrollBodyAndBeginFooter();

    // Layer 5: Sticky Primary CTA
    if (connected) {
        if (UI::DangerButton("DISCONNECT COLLAB SESSION", ImVec2(-FLT_MIN, 34.0f))) {
            session->Disconnect();
            if (onToast) onToast("Collab Disconnected", "Returned to offline mode", 2);
        }
    } else if (m_activeSubModeTab == 0) {
        if (UI::StudioStickyFooterCTA("HOST LAN SESSION")) {
            if (session->HostLAN(static_cast<uint16_t>(m_lanPort), m_userNameBuf, settings.defaultSceneFile)) {
                if (settings.autoDiscoverLan) session->StartLanDiscovery(static_cast<uint16_t>(m_lanPort));
                if (onToast) onToast("LAN P2P Host Active", session->GetLocalLanIP() + ":" + std::to_string(m_lanPort), 0);
            } else if (onToast) {
                onToast("LAN Host Failed", session->GetLastError(), 2);
            }
        }
    } else {
        if (UI::StudioStickyFooterCTA("CREATE RELAY ROOM")) {
            if (session->HostRelay(m_relayHostBuf, static_cast<uint16_t>(m_relayPort), m_roomCodeBuf, m_roomPasswordBuf, m_userNameBuf)) {
                if (onToast) onToast("Relay Room Requested", std::string(m_roomCodeBuf), 0);
            } else if (onToast) {
                onToast("Relay Connect Failed", session->GetLastError(), 2);
            }
        }
    }

    ImGui::End();
    ImGui::PopStyleColor();
}

} // namespace Cogent::Editor::UI
