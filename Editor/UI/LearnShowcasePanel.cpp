#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "LearnShowcasePanel.hpp"
#include "ThemeTokens.hpp"
#include "../../Core/Version.hpp"
#include "../../Vendor/imgui/imgui.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

namespace Cogent::Editor::UI {

namespace {
const LearnDemoSpec kDemoSpecs[static_cast<int>(LearnDemoId::Count)] = {
    {
        LearnDemoId::GPUInstancing5K,
        "5,000 GPU Instanced PBR Objects",
        "RENDERING",
        "103 FPS | 16 Draws",
        "Spawns 5,000 unique PBR actors culled on multi-threaded VisibilitySystem and drawn via Double-Buffered SSBO GPU Instancing.",
        "WHAT TO TRY:\n"
        "  * Fly around with WASD + RMB to watch real-time Frustum Culling update OBJ visible count.\n"
        "  * Look at top-left HUD: 5,000 objects render in only ~16 Draw Calls total!\n"
        "  * Toggle Shadows, SSAO, TAA, and Bloom live in Engine Settings (Ctrl+,).",
        "Vulkan 1.3 | Bindless Materials | GPU Instancing SSBO"
    },
    {
        LearnDemoId::JoltPhysicsTower200,
        "200 RigidBody Physics Tower (Jolt v5.2)",
        "PHYSICS",
        "119 FPS | 0.4ms Step",
        "Constructs a 200-body dynamic physics tower + wrecking sphere running on Jolt Physics v5.2.0 lock-free 11-thread solver.",
        "WHAT TO TRY:\n"
        "  * Watch the tower collapse with zero floor tunneling and live contact telemetry in HUD.\n"
        "  * Toggle Settings -> Physics -> Show Physics Bounds to inspect color-coded Jolt colliders.\n"
        "  * Click Stop to snap every actor back cleanly to its pre-Play snapshot!",
        "Jolt Physics v5.2.0 | 11 Worker Threads | Play Snapshot"
    },
    {
        LearnDemoId::BlueprintStudioV2,
        "Interactive Blueprint Studio v2",
        "SCRIPTING",
        "42 Nodes | Transpiles to Luau",
        "Loads a live interactive node graph, verifies .bp JSON save/load, and executes BeginPlay + Tick + Physics Impulse via Luau bytecode.",
        "WHAT TO TRY:\n"
        "  * Right-click on the Blueprint canvas to open the searchable 42-node palette.\n"
        "  * Drag pin-to-pin to create Bezier wires, or Alt+Click a wire to sever it.\n"
        "  * Click 'Transpile to Luau' to inspect the generated high-speed Luau script!",
        "NodeCanvas v2 | .bp JSON IO | Blueprint-to-Luau"
    },
    {
        LearnDemoId::LuauVM1000Actors,
        "1,000 Luau Scripted Actors Stress Test",
        "SCRIPTING",
        "109 FPS | 0.8ms VM Tick",
        "Executes 999 native .luau scripts + 1 Blueprint-transpiled actor every frame inside a sandboxed O2 Luau Bytecode VM.",
        "WHAT TO TRY:\n"
        "  * Watch 1,000 actors animate smoothly in waves under 1.0 ms total script time.\n"
        "  * Open 'Script Editor (.luau)', edit code, and press Ctrl+S for instant <1 ms Hot-Reload!\n"
        "  * Inspect live LUAU telemetry line in the top-left Viewport HUD.",
        "Luau O2 Bytecode VM | <1ms Hot-Reload | Sandboxed API"
    },
    {
        LearnDemoId::AnimationStudio,
        "Animation Timeline (Dope Sheet & Curves)",
        "ANIMATION",
        "8 Tracks | CubicBezier",
        "Creates a multi-track keyframe animation clip (.canim) with EaseInOut & CubicBezier curves and plays it live on the scene actor.",
        "WHAT TO TRY:\n"
        "  * Open the docked 'Animation Timeline' panel at the bottom.\n"
        "  * Scrub the golden playhead, switch between Dope Sheet & Curve Editor.\n"
        "  * Select any actor in Viewport and press [K] to record a live keyframe!",
        ".canim JSON | Cross-Fade State Machine | [K] Keyframe"
    },
    {
        LearnDemoId::SpatialAudio3D,
        "3D Spatial Audio & Mixing Console",
        "AUDIO",
        "WASAPI 48kHz | 4 Buses",
        "Plays 1 background Music track + 3 spatial 3D SFX beacons with distance attenuation, Doppler effect, live VU meters & gold waveform viewer.",
        "WHAT TO TRY:\n"
        "  * Fly around the glowing gold audio beacons (WASD) to hear real-time 3D stereo panning.\n"
        "  * Open the docked 'Audio Mixer' panel to pull vertical gold faders & Mute/Solo buses.\n"
        "  * Select any beacon to view its 3D Min/Max audio radius gizmo rings in the Viewport!",
        "miniaudio WASAPI | 3D HRTF/Doppler | Waveform Peaks"
    },
    {
        LearnDemoId::GPUComputeVFX50K,
        "50,000 GPU Compute HDR Particles",
        "VFX",
        "101 FPS | 1 Dispatch + 1 Draw",
        "Simulates 50,000 glowing HDR particles entirely on the GPU via Vulkan Compute Shader (gravity, swirl, turbulence, floor bounce) feeding Bloom.",
        "WHAT TO TRY:\n"
        "  * Open 'VFX Studio' at the bottom and switch between Gold Sparks, Ember Fire, Arcane Portal, Heavy Smoke & Cyber Snow.\n"
        "  * Drag Gravity, Vortex Swirl, Turbulence, and Bloom Boost sliders live at 100 FPS!\n"
        "  * Click 'Attach Sel' to make the 50K emitter follow any selected 3D actor.",
        "Vulkan Compute SSBO (5.24 MB) | HDR Additive + Bloom"
    },
    {
        LearnDemoId::RealTimeCollab,
        "Real-Time Collaboration (LAN + Relay)",
        "COLLAB",
        "2.1ms Sync | CRDT LWW",
        "Runs live loopback verification of BOTH Direct LAN P2P AND Internet Relay Room (COG-8492 + password), soft-locking & 3D peer camera frustum.",
        "WHAT TO TRY:\n"
        "  * Look in the 3D Viewport to see the remote teammate's colored 3D Camera Frustum & 'Edited by' lock badge!\n"
        "  * Open 'Collab Studio' to click 'Teleport' (jump to teammate view) or send Team Chat.\n"
        "  * Start a real LAN Host or Internet Relay Room with your team using CogentRelayServer.exe.",
        "Winsock2 TCP/UDP | Lamport CRDT | Soft-Lock | Relay"
    },
    {
        LearnDemoId::BuildCookerRuntime,
        "Build Cooker (.cpak) & Auto-Optimizer",
        "BUILD",
        "2.54 MB Runtime | 291 FPS",
        "Runs the 4-stage shipping cooker (Dead-Asset Stripping, Vertex Cache ACMR, Auto-LOD0/1/2, AOT Luau Bytecode, compressed game.cpak) + Auto-Optimizer test.",
        "WHAT TO TRY:\n"
        "  * Open 'Build & Export Settings' (Tools -> Build & Export) to view live cooking metrics.\n"
        "  * Check Export_Phase11_Test/ for the standalone 2.54 MB COGENT_Runtime.exe + game.cpak!\n"
        "  * Toggle 'Auto Play Optimizer' under Tools to watch dynamic FPS budgeting in Play Mode.",
        "LZSS .cpak | AOT Luau Bytecode | Auto-LOD | Runtime"
    }
};

struct QuickGuideEntry {
    const char* title;
    const char* tag;
    const char* summary;
    const char* body;
    int actionType; // 0=Editor3D, 1=Blueprint, 2=PBR Lab, 3=Settings
};

const QuickGuideEntry kQuickGuides[] = {
    {
        "1. Viewport Navigation & Camera",
        "ESSENTIALS",
        "Master 3D camera flight, orbiting, panning, and zoom speed tuning.",
        "CONTROLS IN 3D VIEWPORT:\n"
        "  * W / A / S / D  or  Arrow Keys  -- Move forward, back, strafe left & right\n"
        "  * E / Space                      -- Fly Up (+Z)\n"
        "  * Q / C / Z                      -- Fly Down (-Z)\n"
        "  * Hold Shift                     -- Sprint 2.5x speed\n"
        "  * Right-Mouse Drag (RMB)         -- Rotate camera look (Yaw / Pitch)\n"
        "  * Middle-Mouse Drag (MMB)        -- Pan camera\n"
        "  * Mouse Wheel                    -- Dolly Zoom\n"
        "  * F11                            -- Toggle Borderless Fullscreen anytime!\n\n"
        "TIP: Adjust Camera Speed, Mouse Sensitivity, FOV (30-110 deg), and Invert Y live under Settings -> Editor.",
        0
    },
    {
        "2. Transform Gizmos, Smart Guides & Multi-Select",
        "WORKFLOW",
        "Select actors via raycast picking, Canva-style magnetic snap guides, and Surface Auto-Drop.",
        "SCENE MANIPULATION:\n"
        "  * Left-Click / Shift+Click       -- Single / Multi-Select actors\n"
        "  * Ctrl + Left-Drag               -- Marquee Box Selection\n"
        "  * [1] Move  |  [2] Rotate  |  [3] Scale -- Switch ImGuizmo mode\n"
        "  * [G]                            -- Surface Auto-Drop (snap cleanly onto surface below)\n"
        "  * [K]                            -- Record Animation Keyframe for selected actor\n"
        "  * Tab                            -- Toggle World / Local space\n"
        "  * Ctrl+D / Del / Ctrl+Z / Ctrl+Y -- Duplicate, Delete, 50-level Undo/Redo.",
        0
    },
    {
        "3. PBR Materials, CSM Shadows & HDR Bloom",
        "RENDERING",
        "Understand Cook-Torrance PBR, 3-Cascade Soft Shadows, SSAO, TAA, and ACES Tonemap.",
        "DEFERRED VULKAN PBR PIPELINE:\n"
        "  * Albedo, Metallic, Roughness, Emissive update live in Inspector with Material Preview.\n"
        "  * Directional Sun casts 3-Cascade 2048x2048 Hardware PCF soft shadows + Screen-Space contact shadows.\n"
        "  * Up to 1,024 Clustered Lights in 16x9x24 frustum clusters.\n"
        "  * ACES Filmic Tonemapping + Soft-Knee Bloom preserve HDR highlights cleanly.",
        2
    },
    {
        "4. Blueprint Studio v2 & Luau Scripting",
        "SCRIPTING",
        "Author visual node graphs OR high-speed .luau scripts — both execute on the same O2 Luau VM.",
        "UNIFIED SCRIPTING WORKFLOW:\n"
        "  * Switch between '3D Viewport', 'PlayerController.bp', and 'Script Editor (.luau)'.\n"
        "  * Right-Click Blueprint canvas for the 42-node searchable palette; Alt+Click severs wires.\n"
        "  * Click 'Transpile to Luau' to convert any Blueprint graph to pure Luau bytecode.\n"
        "  * Save a .luau file (Ctrl+S) during Play Mode for instant <1 ms Hot-Reload!",
        1
    },
    {
        "5. Universal Asset Importer & Drag-and-Drop",
        "ASSETS",
        "Drop .fbx, .gltf, .glb, .obj models and .png/.jpg textures straight from Windows Explorer.",
        "ZERO-FRICTION ASSET PIPELINE:\n"
        "  * Drag any .fbx / .glb / .gltf / .obj / .png / .jpg directly onto the COGENT window.\n"
        "  * Imported meshes auto-cache to .cmesh binary format for instant reload.\n"
        "  * Double-click assets in Content Browser to spawn or attach materials.",
        0
    },
    {
        "6. Shipping Export (.cpak & COGENT_Runtime.exe)",
        "BUILD",
        "Cook compressed game.cpak with AOT Luau bytecode, Auto-LOD, and standalone 2.54 MB Runtime.",
        "PACKAGING YOUR GAME:\n"
        "  * Open Tools -> Build & Export Settings (or Ctrl+Shift+B).\n"
        "  * Click 'Cook & Export Game' to run Dead-Asset Stripping, Vertex Cache Opt, Auto-LOD & AOT Luau compile.\n"
        "  * Distribute the output folder containing COGENT_Runtime.exe + game.cpak!",
        3
    }
};

bool MatchesCategoryFilter(const LearnDemoSpec& spec, int filterIdx) {
    if (filterIdx == 0) return true;
    if (filterIdx == 1) return std::strcmp(spec.category, "RENDERING") == 0 || std::strcmp(spec.category, "VFX") == 0;
    if (filterIdx == 2) return std::strcmp(spec.category, "PHYSICS") == 0;
    if (filterIdx == 3) return std::strcmp(spec.category, "SCRIPTING") == 0;
    if (filterIdx == 4) return std::strcmp(spec.category, "AUDIO") == 0 || std::strcmp(spec.category, "ANIMATION") == 0;
    if (filterIdx == 5) return std::strcmp(spec.category, "COLLAB") == 0 || std::strcmp(spec.category, "BUILD") == 0;
    return true;
}
} // namespace

const LearnDemoSpec& LearnShowcasePanel::GetDemoSpec(LearnDemoId id) {
    int idx = static_cast<int>(id);
    if (idx < 0 || idx >= static_cast<int>(LearnDemoId::Count)) idx = 0;
    return kDemoSpecs[idx];
}

void LearnShowcasePanel::RenderContent(
    bool embeddedInHub,
    LearnDemoId activeDemo,
    const std::function<void(LearnDemoId)>& onLaunchDemo,
    const std::function<void(int)>& onQuickGuideAction,
    const std::function<void()>& onResetToDemoScene)
{
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    // Header Row
    if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
    ImGui::TextColored(C::TextPrimary, "Learn & Live Showcase");
    if (Theme::GetFonts().heading) ImGui::PopFont();
    ImGui::SameLine();
    ImGui::TextColored(C::GoldPrimary, "  %s", COGENT_VERSION_TAG);

    if (activeDemo != LearnDemoId::None) {
        ImGui::SameLine(std::max(340.0f, ImGui::GetContentRegionAvail().x - 165.0f));
        if (Theme::SecondaryButton("Reset to Clean Scene", ImVec2(160.0f, 26.0f))) {
            if (onResetToDemoScene) onResetToDemoScene();
        }
    }
    ImGui::TextColored(C::TextSecondary,
        "Launch real interactive demos & stress tests with 1 click to explore what COGENT Engine can do.");
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    // Sub-Tab Switcher: Live Showcase Demos vs Quickstart Guides
    if (m_subTab == 0) {
        if (Theme::GoldOutlineButton("Live Demos & Stress Tests (9)", ImVec2(226.0f, 30.0f), true)) m_subTab = 0;
    } else {
        if (Theme::SecondaryButton("Live Demos & Stress Tests (9)", ImVec2(226.0f, 30.0f))) m_subTab = 0;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (m_subTab == 1) {
        if (Theme::GoldOutlineButton("Quickstart Guides & Shortcuts (6)", ImVec2(236.0f, 30.0f), true)) m_subTab = 1;
    } else {
        if (Theme::SecondaryButton("Quickstart Guides & Shortcuts (6)", ImVec2(236.0f, 30.0f))) m_subTab = 1;
    }
    ImGui::Dummy(ImVec2(0.0f, 8.0f));

    const float paneH = std::max(340.0f, ImGui::GetContentRegionAvail().y - 8.0f);

    // =========================================================================
    // SUB-TAB 0: INTERACTIVE LIVE DEMOS & STRESS-TEST SHOWCASE
    // =========================================================================
    if (m_subTab == 0) {
        // Category Filter Pills
        const char* cats[] = { "All (9)", "Render/VFX", "Physics", "Scripting", "Audio/Anim", "Collab/Build" };
        for (int c = 0; c < 6; ++c) {
            if (c > 0) ImGui::SameLine(0.0f, 6.0f);
            bool sel = (m_categoryFilter == c);
            if (sel) {
                if (Theme::GoldOutlineButton(cats[c], ImVec2(92.0f, 24.0f), true)) m_categoryFilter = c;
            } else {
                if (Theme::SecondaryButton(cats[c], ImVec2(92.0f, 24.0f))) m_categoryFilter = c;
            }
        }
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        const float listH = std::max(280.0f, ImGui::GetContentRegionAvail().y - 6.0f);

        // Left: Demo Card List
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::BeginChild("##LearnDemoList", ImVec2(325.0f, listH), true);
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            for (int i = 0; i < static_cast<int>(LearnDemoId::Count); ++i) {
                const auto& d = kDemoSpecs[i];
                if (!MatchesCategoryFilter(d, m_categoryFilter)) continue;

                bool sel = (m_selectedDemoIdx == i);
                bool runningNow = (activeDemo == d.id);
                ImVec2 r0 = ImGui::GetCursorScreenPos();
                float rw = ImGui::GetContentRegionAvail().x;
                ImVec2 r1(r0.x + rw, r0.y + 58.0f);

                ImGui::PushID(8000 + i);
                if (ImGui::InvisibleButton("##DemoRow", ImVec2(rw, 58.0f))) {
                    m_selectedDemoIdx = i;
                }
                bool hov = ImGui::IsItemHovered();
                bool dbl = hov && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                ImGui::PopID();

                if (dbl && onLaunchDemo) {
                    onLaunchDemo(d.id);
                }

                if (sel) {
                    dl->AddRectFilled(r0, r1, C::ToU32(C::GoldSubtle), 4.0f);
                    Theme::DrawGoldLeftBar(dl, r0, r1, 2.5f);
                } else if (hov) {
                    dl->AddRectFilled(r0, r1, C::ToU32(C::HoverNeutral), 4.0f);
                }

                dl->AddText(ImVec2(r0.x + 12.0f, r0.y + 8.0f),
                            sel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextPrimary), d.title);

                char metaBuf[128];
                std::snprintf(metaBuf, sizeof(metaBuf), "%s  |  %s%s",
                    d.category, d.badgeMetric, runningNow ? "  [LIVE]" : "");
                dl->AddText(ImVec2(r0.x + 12.0f, r0.y + 30.0f),
                            runningNow ? IM_COL32(118, 236, 158, 255) : C::ToU32(C::TextMuted), metaBuf);

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 16.0f);

        // Right: Selected Showcase Inspector & 1-Click Launch CTA
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::ModalBg);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
        ImGui::BeginChild("##LearnDemoDetail", ImVec2(0.0f, listH), true);
        {
            const auto& d = kDemoSpecs[std::clamp(m_selectedDemoIdx, 0, static_cast<int>(LearnDemoId::Count) - 1)];
            ImVec2 rMin = ImGui::GetWindowPos();
            ImVec2 rMax(rMin.x + ImGui::GetWindowWidth(), rMin.y + ImGui::GetWindowHeight());
            Theme::DrawHairlineGoldTop(ImGui::GetWindowDrawList(), rMin, rMax, 1.5f);

            ImGui::TextColored(C::GoldPrimary, "%s   |   %s", d.category, d.badgeMetric);
            if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
            ImGui::TextColored(C::TextPrimary, "%s", d.title);
            if (Theme::GetFonts().heading) ImGui::PopFont();
            ImGui::TextColored(C::TextSecondary, "%s", d.summary);
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            ImGui::TextColored(ImVec4(0.55f, 0.85f, 0.96f, 1.0f), "Tech Stack: %s", d.subsystemTags);
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 10.0f));

            if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
            ImGui::TextWrapped("%s", d.tryInstructions);
            if (Theme::GetFonts().mono) ImGui::PopFont();

            ImGui::Dummy(ImVec2(0.0f, 20.0f));
            if (Theme::GoldCTAButton("Launch Live Demo", ImVec2(190.0f, 36.0f))) {
                if (onLaunchDemo) onLaunchDemo(d.id);
            }
            if (!embeddedInHub && activeDemo == d.id) {
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::TextColored(ImVec4(0.46f, 0.92f, 0.58f, 1.0f), "Running live in Viewport!");
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        return;
    }

    // =========================================================================
    // SUB-TAB 1: QUICKSTART GUIDES & SHORTCUTS (Original 6 Guides Preserved!)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##LearnGuideList", ImVec2(300.0f, paneH), true);
    {
        ImDrawList* ldl = ImGui::GetWindowDrawList();
        for (int g = 0; g < IM_ARRAYSIZE(kQuickGuides); ++g) {
            bool sel = (m_selectedGuideIdx == g);
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 r1(r0.x + rw, r0.y + 52.0f);
            ImGui::PushID(g + 5000);
            if (ImGui::InvisibleButton("##GuideRow", ImVec2(rw, 52.0f))) m_selectedGuideIdx = g;
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (sel) {
                ldl->AddRectFilled(r0, r1, C::ToU32(C::GoldSubtle), 4.0f);
                Theme::DrawGoldLeftBar(ldl, r0, r1, 2.5f);
            } else if (hov) {
                ldl->AddRectFilled(r0, r1, C::ToU32(C::HoverNeutral), 4.0f);
            }
            ldl->AddText(ImVec2(r0.x + 12.0f, r0.y + 8.0f), sel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextPrimary), kQuickGuides[g].title);
            ldl->AddText(ImVec2(r0.x + 12.0f, r0.y + 28.0f), C::ToU32(C::TextMuted), kQuickGuides[g].tag);
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 16.0f);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::ModalBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(24.0f, 20.0f));
    ImGui::BeginChild("##LearnGuideReader", ImVec2(0.0f, paneH), true);
    {
        const auto& g = kQuickGuides[std::clamp(m_selectedGuideIdx, 0, static_cast<int>(IM_ARRAYSIZE(kQuickGuides)) - 1)];
        ImVec2 rMin = ImGui::GetWindowPos();
        ImVec2 rMax(rMin.x + ImGui::GetWindowWidth(), rMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(ImGui::GetWindowDrawList(), rMin, rMax, 1.5f);

        ImGui::TextColored(C::GoldPrimary, "%s", g.tag);
        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::TextPrimary, "%s", g.title);
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::TextColored(C::TextSecondary, "%s", g.summary);
        ImGui::Dummy(ImVec2(0.0f, 8.0f));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 12.0f));

        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImGui::TextWrapped("%s", g.body);
        if (Theme::GetFonts().mono) ImGui::PopFont();

        ImGui::Dummy(ImVec2(0.0f, 22.0f));
        if (Theme::GoldCTAButton("Try Now in Engine", ImVec2(170.0f, 34.0f))) {
            if (onQuickGuideAction) onQuickGuideAction(g.actionType);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
}

void LearnShowcasePanel::RenderEditorWindow(
    bool* pOpen,
    LearnDemoId activeDemo,
    const std::function<void(LearnDemoId)>& onLaunchDemo,
    const std::function<void(int)>& onQuickGuideAction,
    const std::function<void()>& onResetToDemoScene)
{
    if (!pOpen || !*pOpen) return;
    ImGui::SetNextWindowSize(ImVec2(940.0f, 580.0f), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Learn & Live Showcase", pOpen)) {
        RenderContent(false, activeDemo, onLaunchDemo, onQuickGuideAction, onResetToDemoScene);
    }
    ImGui::End();
}

} // namespace Cogent::Editor::UI
