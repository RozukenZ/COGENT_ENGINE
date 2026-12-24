#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include "ViewportInputState.hpp"
#include "../../Vendor/ImGuizmo/ImGuizmo.h"
#include <glm/gtc/type_ptr.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstdio>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

// ============================================================================
// 3D VIEWPORT PANEL (Reference Image #3 & #4 — Full ImGuizmo, Picking, Camera,
// Floating Quick-Overlay Bar, SrgbToLinear HUD, Axis Compass & All 3D Overlays!)
// ============================================================================
void EditorUI::RenderViewportPanel(
    bool showCursor,
    float deltaTime,
    Camera& camera,
    ObjectPushConstant& selectedObject,
    std::vector<GameObject>& gameObjects,
    int& selectedIndex,
    VkDescriptorSet sceneTexture,
    std::function<void(int)> onSpawn,
    glm::vec2* outSceneSize,
    glm::vec2 textureSize
) {
    (void)textureSize;
    ImGuizmo::OPERATION currentGizmoOperation = static_cast<ImGuizmo::OPERATION>(editorGizmoOp);
    ImGuizmo::MODE      currentGizmoMode      = static_cast<ImGuizmo::MODE>(editorGizmoMode);

    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 200.0f), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    // [OLD CODE] ImGuiWindowFlags_NoMove prevented user from freely moving/re-docking/tabbing the 3D Viewport like Unity!
    // ImGui::Begin("3D Viewport", nullptr,
    //              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
    //              ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove);
    ImGui::Begin("3D Viewport", nullptr,
                 ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
                 ImGuiWindowFlags_NoBackground);
    ImGui::PopStyleVar(); // [FIX-99] Restore default WindowPadding so popups & tooltips inside Viewport never clip their borders!

    if (ImGui::IsWindowFocused()) activeCenterTab = 0;

    isSceneViewFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    isSceneViewHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    if (isSceneViewHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
        ImGui::SetWindowFocus();
        isSceneViewFocused = true;
    }

    SyncMultiSelection(selectedIndex, gameObjects.size());

    // Keyboard shortcuts when Viewport focused/hovered
    if ((isSceneViewHovered || isSceneViewFocused) && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl) {
        if (ImGui::IsKeyPressed(ImGuiKey_1)) { currentGizmoOperation = ImGuizmo::TRANSLATE; editorGizmoOp = static_cast<int>(currentGizmoOperation); }
        if (ImGui::IsKeyPressed(ImGuiKey_2)) { currentGizmoOperation = ImGuizmo::ROTATE;    editorGizmoOp = static_cast<int>(currentGizmoOperation); }
        if (ImGui::IsKeyPressed(ImGuiKey_3)) { currentGizmoOperation = ImGuizmo::SCALE;     editorGizmoOp = static_cast<int>(currentGizmoOperation); }
        if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
            currentGizmoMode = (currentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
            editorGizmoMode = static_cast<int>(currentGizmoMode);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_G) && !selectedIndices.empty()) {
            PushUndoState(gameObjects);
            if (Cogent::Editor::Tools::AutoPositioning::DropToSurface(selectedIndices, gameObjects)) {
                if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                    selectedObject.model = gameObjects[selectedIndex].model;
                }
                sceneDirty = true;
                PushToast("Surface Auto-Drop (G)", "Aligned cleanly to surface below", 0);
            }
        }
        if (ImGui::IsKeyPressed(ImGuiKey_K) && animationController && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            int cnt = animationController->recordActorTransformAndColor(gameObjects[selectedIndex], animationController->currentTime, true, true, true, false);
            PushToast("Keyframe Recorded (K)", gameObjects[selectedIndex].name + " (" + std::to_string(cnt) + " tracks)", 0);
        }
    }

    // Dynamic framebuffer size & aspect ratio update (Resize / Maximized / F11 safe!)
    ImVec2 windowSize = ImGui::GetContentRegionAvail();
    if (outSceneSize) {
        outSceneSize->x = std::max(1.0f, windowSize.x);
        outSceneSize->y = std::max(1.0f, windowSize.y);
    }

    ImVec2 imgMin = ImGui::GetCursorScreenPos();
    ImVec2 imgSize = windowSize;

    if (sceneTexture && imgSize.x > 1.0f && imgSize.y > 1.0f) {
        ImVec2 imgMax(imgMin.x + imgSize.x, imgMin.y + imgSize.y);
        ImGui::GetWindowDrawList()->AddImage((ImTextureID)sceneTexture, imgMin, imgMax, ImVec2(0, 0), ImVec2(1, 1));
    } else {
        ImGui::SetCursorPos(ImVec2(16.0f, 16.0f));
        ImGui::TextColored(C::TextMuted, "Initializing 3D Vulkan Render Target...");
    }

    bool overFloatingOverlay = false;
    ImVec2 mouseScreen = ImGui::GetMousePos();

    // 1. Top-Left Telemetry HUD (100% SrgbToLinear!) + Top-Right Quick Overlay Bar + Axis Compass
    if (imgSize.x > 200.0f && imgSize.y > 120.0f) {
        ImDrawList* vdl = ImGui::GetWindowDrawList();

        if (settings.showViewportHud) {
            float fpsHud = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 0.0f;
            float msHud  = deltaTime * 1000.0f;
            ImVec2 hudMin(imgMin.x + 12.0f, imgMin.y + 12.0f);
            bool showPhysHud = (lastPhysicsBodyCount > 0);
            bool showLuauHud = (lastLuauActorCount > 0);
            uint32_t vfxCnt  = (vfxSystem) ? vfxSystem->getActiveParticleCount() : 0u;
            bool showVfxHud  = (vfxCnt > 0);
            bool showNetHud  = (collabSession && collabSession->IsConnected());
            bool showOptHud  = (playAutoOptimizer && playAutoOptimizer->IsEnabled() && isPlaying);
            float hudH = 80.0f + (showPhysHud ? 17.0f : 0.0f) + (showLuauHud ? 17.0f : 0.0f) +
                         (showVfxHud ? 17.0f : 0.0f) + (showNetHud ? 17.0f : 0.0f) + (showOptHud ? 17.0f : 0.0f);
            ImVec2 hudMax(hudMin.x + 186.0f, hudMin.y + hudH);
            vdl->AddRectFilled(hudMin, hudMax, C::ToU32(C::Hex(0x0B0C0E, 0.78f)), 5.0f);
            vdl->AddRect(hudMin, hudMax, C::ToU32(C::BorderDefault), 5.0f);

            ImFont* mf = Theme::GetFonts().mono ? Theme::GetFonts().mono : ImGui::GetFont();
            char buf[64];
            snprintf(buf, sizeof(buf), "FPS  : %.0f", fpsHud);
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 8.0f),  C::ToU32(C::GoldHover), buf);
            snprintf(buf, sizeof(buf), "MS   : %.2f", msHud);
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 25.0f), C::ToU32(C::TextSecondary), buf);
            snprintf(buf, sizeof(buf), "OBJ  : %zu / %zu", visibleObjectCount, gameObjects.size());
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 42.0f), C::ToU32(C::TextSecondary), buf);
            snprintf(buf, sizeof(buf), "DRAW : %u (%u+%u)", lastDrawCallCount, lastGbufferDrawCalls, lastShadowDrawCalls);
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 59.0f), C::ToU32(C::GoldPrimary), buf);

            float ny = hudMin.y + 76.0f;
            if (showPhysHud) {
                snprintf(buf, sizeof(buf), "JOLT : %u (%.2fms)", lastPhysicsBodyCount, lastPhysicsStepMs);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, ny), C::ToU32(C::InfoCyan), buf);
                ny += 17.0f;
            }
            if (showLuauHud) {
                snprintf(buf, sizeof(buf), "LUAU : %zu (%.2fms)", lastLuauActorCount, lastLuauTickMs);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, ny), C::ToU32(C::Success), buf);
                ny += 17.0f;
            }
            if (showVfxHud) {
                snprintf(buf, sizeof(buf), "VFX  : %u GPU", vfxCnt);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, ny), C::ToU32(C::Warning), buf);
                ny += 17.0f;
            }
            if (showNetHud) {
                auto ns = collabSession->GetStats();
                snprintf(buf, sizeof(buf), "NET  : %dp %.1fms", collabSession->GetOnlinePeerCount(), ns.rttMs);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, ny), C::ToU32(C::Success), buf);
                ny += 17.0f;
            }
            if (showOptHud) {
                snprintf(buf, sizeof(buf), "OPT  : %s", playAutoOptimizer->GetActiveTierName().c_str());
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, ny), C::ToU32(C::GoldHover), buf);
            }
        }

        // Top-Right Compact Viewport Overlay Toggle Strip (Grid | Clay/Lit/Tex | ViewMode | Shader | RT | Rig | AI | Layers | Cam)
        if (imgSize.x > 580.0f) {
            // [OLD CODE] float pillW = 396.0f;
            float pillW = 476.0f;
            float pillH = 28.0f;
            ImVec2 q0(imgMin.x + imgSize.x - pillW - 76.0f, imgMin.y + 12.0f);
            ImVec2 q1(q0.x + pillW, q0.y + pillH);
            if (mouseScreen.x >= q0.x && mouseScreen.x <= q1.x && mouseScreen.y >= q0.y && mouseScreen.y <= q1.y) {
                overFloatingOverlay = true;
            }
            vdl->AddRectFilled(q0, q1, C::ToU32(C::Hex(0x0E1014, 0.84f)), 5.0f);
            vdl->AddRect(q0, q1, C::ToU32(C::BorderDefault), 5.0f);

            ImGui::SetCursorScreenPos(ImVec2(q0.x + 6.0f, q0.y + 3.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
            auto qTog = [&](const char* lbl, bool* flag, const char* tip) {
                if (*flag ? Cogent::UI::OutlineButton(lbl, ImVec2(38.0f, 22.0f), true)
                          : Cogent::UI::SecondaryButton(lbl, ImVec2(38.0f, 22.0f))) {
                    *flag = !(*flag);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tip);
            };
            qTog("Grid", &settings.showInfiniteGrid, "Toggle Infinite Grid");
            ImGui::SameLine();
            // [FIX-39] Viewport Model Shading Toggle right next to Grid (Flat Clay / Lit Clay / Textured PBR)
            {
                const char* shadeLbls[3] = { "Clay", "Lit", "Tex" };
                const int sm = std::clamp(settings.viewportShadingMode, 0, 2);
                const bool isClay = (sm != 2);
                if (isClay
                    ? Cogent::UI::OutlineButton(shadeLbls[sm], ImVec2(46.0f, 22.0f), true)
                    : Cogent::UI::SecondaryButton(shadeLbls[sm], ImVec2(46.0f, 22.0f))) {
                    settings.viewportShadingMode = (sm + 1) % 3;
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    ImGui::OpenPopup("##VPShadeModePop");
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Viewport Shading Mode (Left-Click cycle / Right-Click select):\n  Clay : Solid Grey Only (Unlit)\n  Lit  : Grey Clay + Lights & Shadows\n  Tex  : Full Imported Textures & PBR");
                }
                if (ImGui::BeginPopup("##VPShadeModePop")) {
                    ImGui::TextColored(C::GoldPrimary, "Viewport Model Shading");
                    ImGui::Separator();
                    if (ImGui::Selectable("Clay (Grey Only - Unlit)", sm == 0))            settings.viewportShadingMode = 0;
                    if (ImGui::Selectable("Lit Clay (Grey + Lights & Shadows)", sm == 1))  settings.viewportShadingMode = 1;
                    if (ImGui::Selectable("Textured PBR (Full Textures)", sm == 2))        settings.viewportShadingMode = 2;
                    ImGui::EndPopup();
                }
            }
            ImGui::SameLine();
            // [FIX-46] Quick Scene Shader & LookDev Studio Button (LMB opens Studio, RMB quick 1-click preset switch!)
            {
                const bool stylized = settings.shaderStyle.isCustomStylizedActive();
                if ((stylized || settings.panelShaderStudio)
                    ? Cogent::UI::OutlineButton("Shader", ImVec2(54.0f, 22.0f), true)
                    : Cogent::UI::SecondaryButton("Shader", ImVec2(54.0f, 22.0f))) {
                    settings.panelShaderStudio = true;
                    ImGui::SetWindowFocus("Shader & LookDev Studio");
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    ImGui::OpenPopup("##VPShaderStylePop");
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Scene Shader & LookDev Studio (Active: %s)\nLeft-Click: Open Shader Studio | Right-Click: Quick Preset",
                        settings.shaderStyle.styleName.c_str());
                }
                if (ImGui::BeginPopup("##VPShaderStylePop")) {
                    ImGui::TextColored(C::GoldPrimary, "Quick Scene Shader Preset");
                    ImGui::Separator();
                    for (int gi = 0; gi < Cogent::Renderer::SceneShaderStyle::GalleryPresetCount(); ++gi) {
                        const char* pName = Cogent::Renderer::SceneShaderStyle::GalleryPresetName(gi);
                        if (ImGui::Selectable(pName, settings.shaderStyle.styleName == pName)) {
                            settings.shaderStyle.applyGalleryPreset(gi);
                            settings.viewportShadingMode = 2;
                        }
                    }
                    ImGui::Separator();
                    if (ImGui::Selectable("Open Shader & LookDev Studio...")) {
                        settings.panelShaderStudio = true;
                        ImGui::SetWindowFocus("Shader & LookDev Studio");
                    }
                    ImGui::EndPopup();
                }
            }
            ImGui::SameLine();
            // [FIX-64 + FIX-72] Industry-Standard Viewport Debug View Modes + Progressive Path Tracer (0..10)
            {
                static const char* kViewModeShort[11] = {
                    "View:Lit", "Unlit", "Wireframe", "Overdraw", "Complex",
                    "Normals", "Roughness", "Metallic", "Depth", "SSAO", "PathTrace"
                };
                static const char* kViewModeFull[11] = {
                    "Lit (Default PBR + Shadows + GI)",
                    "Unlit (Pure Albedo)",
                    "Wireframe (VK_POLYGON_MODE_LINE)",
                    "Overdraw Heatmap",
                    "Shader Complexity Heatmap",
                    "G-Buffer: World Normals",
                    "G-Buffer: Roughness",
                    "G-Buffer: Metallic",
                    "G-Buffer: Linear Depth",
                    "G-Buffer: Screen Space AO (SSAO)",
                    "Path Trace (Progressive)"
                };
                const int dvm = std::clamp(settings.debugViewMode, 0, 10);
                const bool isDbg = (dvm != 0);
                if (isDbg
                    ? Cogent::UI::OutlineButton(kViewModeShort[dvm], ImVec2(78.0f, 22.0f), true)
                    : Cogent::UI::SecondaryButton(kViewModeShort[dvm], ImVec2(78.0f, 22.0f))) {
                    ImGui::OpenPopup("##VPDebugViewPop");
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Viewport View Mode (Active: %s)", kViewModeFull[dvm]);
                }
                if (ImGui::BeginPopup("##VPDebugViewPop")) {
                    ImGui::TextColored(C::GoldPrimary, "Viewport View Modes");
                    ImGui::Separator();
                    for (int vi = 0; vi < 11; ++vi) {
                        if (vi == 5 || vi == 10) ImGui::Separator();
                        if (ImGui::Selectable(kViewModeFull[vi], dvm == vi)) {
                            settings.debugViewMode     = vi;
                            settings.enablePathTracing = (vi == 10);
                            if (cvarSystem) {
                                cvarSystem->syncInt("r.viewmode", vi);
                                cvarSystem->syncBool("r.wireframe", vi == 2);
                                cvarSystem->syncBool("r.pathtrace", vi == 10);
                            }
                        }
                    }
                    ImGui::EndPopup();
                }
            }
            ImGui::SameLine();
            qTog("RT", &settings.rayTracing, "Toggle Universal Low-Spec RT");
            ImGui::SameLine();
            // [OLD CODE] qTog("Rig", &settings.showSkeletonOverlay, "Toggle 3D Skeleton Bones");
            // [FIX-32] Unified 3-Mode Skeleton Viewport Toggle (0=Model Only, 1=Model+Bones X-Ray, 2=Bones Only)
            {
                const char* rigModeLbls[3] = { "Rig:Off", "Rig:XRay", "Rig:Bone" };
                const int vm = std::clamp(settings.skeletonViewMode, 0, 2);
                const bool active = (vm != 0);
                bool clicked = active
                    ? Cogent::UI::OutlineButton(rigModeLbls[vm], ImVec2(64.0f, 22.0f), true)
                    : Cogent::UI::SecondaryButton(rigModeLbls[vm], ImVec2(64.0f, 22.0f));
                if (clicked) {
                    settings.skeletonViewMode = (vm + 1) % 3;
                    settings.showSkeletonOverlay = (settings.skeletonViewMode != 0);
                }
                if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                    ImGui::OpenPopup("##VPRigModePop");
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("Skeleton View Mode (Left-Click cycle / Right-Click select):\n  Model Only | Model + Bones (X-Ray) | Bones Only");
                }
                if (ImGui::BeginPopup("##VPRigModePop")) {
                    ImGui::TextColored(C::GoldPrimary, "Skeleton View Mode");
                    ImGui::Separator();
                    if (ImGui::Selectable("Model Only (Hide Bones)", vm == 0))            { settings.skeletonViewMode = 0; settings.showSkeletonOverlay = false; }
                    if (ImGui::Selectable("Model + Bones (X-Ray)", vm == 1))              { settings.skeletonViewMode = 1; settings.showSkeletonOverlay = true; }
                    if (ImGui::Selectable("Bones Only (Hide Rigged Mesh)", vm == 2))      { settings.skeletonViewMode = 2; settings.showSkeletonOverlay = true; }
                    ImGui::EndPopup();
                }
            }
            ImGui::SameLine();
            qTog("AI", &settings.showAIDebugOverlay, "Toggle AI Paths & Vision FOV");
            ImGui::SameLine();
            const bool layerFiltered = (settings.viewportCullingMask != 0xFFFFFFFFu || settings.layerLockMask != 0u || settings.soloLayerIndex >= 0);
            if (layerFiltered ? Cogent::UI::OutlineButton("Layers", ImVec2(58.0f, 22.0f), true)
                              : Cogent::UI::SecondaryButton("Layers", ImVec2(58.0f, 22.0f))) {
                ImGui::OpenPopup("##VPLayersPop");
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Custom Layer Manager (%d active) — Show/Hide, Solo, Lock, Color & Create Layers", settings.GetActiveLayerCount());
            ImGui::SameLine();
            if (Cogent::UI::SecondaryButton(Icons::Camera, ImVec2(36.0f, 22.0f))) {
                ImGui::OpenPopup("##VPCamPop");
            }
            ImGui::PopStyleVar();

            {
                ImVec2 vpW = ImGui::GetMainViewport()->WorkSize;
                const float lPopW = 348.0f;
                const float lPopH = std::clamp(vpW.y * 0.58f, 340.0f, 440.0f);
                ImGui::SetNextWindowSize(ImVec2(lPopW, lPopH), ImGuiCond_Always);
                ImGui::SetNextWindowSizeConstraints(ImVec2(332.0f, 320.0f), ImVec2(420.0f, std::max(360.0f, vpW.y * 0.78f)));
            }
            if (ImGui::BeginPopup("##VPLayersPop", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                ImGui::TextColored(C::GoldPrimary, "Custom Layer Manager (%d / %d)", settings.GetActiveLayerCount(), Cogent::Core::EngineSettings::MAX_LAYERS);
                ImGui::Separator();

                // Quick Bulk Controls
                if (Cogent::UI::SecondaryButton("All", ImVec2(46.0f, 22.0f))) {
                    settings.ClearSoloLayer();
                    settings.viewportCullingMask = 0xFFFFFFFFu;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (Cogent::UI::SecondaryButton("None", ImVec2(52.0f, 22.0f))) {
                    settings.ClearSoloLayer();
                    settings.viewportCullingMask = 0u;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (Cogent::UI::SecondaryButton("Unlock", ImVec2(58.0f, 22.0f))) {
                    settings.layerLockMask = 0u;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (Cogent::UI::SecondaryButton("Collision Matrix...", ImVec2(-FLT_MIN, 22.0f))) {
                    showSettings = true;
                    selectedSettingsTab = 4;
                    ImGui::CloseCurrentPopup();
                }

                // [FIX-108] Inline "+ Add Custom Layer" Creator directly in Viewport Layers Popover!
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                static char vpNewLayerBuf[48] = "";
                static float vpNewLayerCol[3] = { 0.95f, 0.79f, 0.30f };
                ImGui::ColorEdit3("##VPNewLayCol", vpNewLayerCol, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::SetNextItemWidth(std::max(110.0f, ImGui::GetContentRegionAvail().x - 66.0f));
                bool enterAdd = ImGui::InputTextWithHint("##VPNewLayName", "New custom layer...", vpNewLayerBuf, sizeof(vpNewLayerBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine(0.0f, 4.0f);
                std::string candClean = Cogent::Core::EngineSettings::TrimTag(vpNewLayerBuf);
                const bool canAdd = !candClean.empty() && (settings.FindLayerByName(candClean) < 0);
                ImGui::BeginDisabled(!canAdd);
                bool clickAdd = Cogent::UI::PrimaryButton("+ Add", ImVec2(58.0f, 22.0f));
                ImGui::EndDisabled();
                if ((clickAdd || (enterAdd && canAdd)) && canAdd) {
                    const uint32_t r8 = static_cast<uint32_t>(std::clamp(vpNewLayerCol[0] * 255.0f, 0.0f, 255.0f));
                    const uint32_t g8 = static_cast<uint32_t>(std::clamp(vpNewLayerCol[1] * 255.0f, 0.0f, 255.0f));
                    const uint32_t b8 = static_cast<uint32_t>(std::clamp(vpNewLayerCol[2] * 255.0f, 0.0f, 255.0f));
                    const uint32_t packed = (r8 << 16) | (g8 << 8) | b8;
                    std::string createdName;
                    const int newSlot = settings.AddCustomLayer(candClean, packed, &createdName);
                    if (newSlot >= 0) {
                        vpNewLayerBuf[0] = '\0';
                        settings.Save("engine_settings.cfg");
                        PushToast("Custom Layer Added", "L" + std::to_string(newSlot) + ": " + createdName, 0);
                    }
                }
                ImGui::Separator();

                // Scrollable Custom & Built-in Layers List (fixed explicit height — zero shrink!)
                const float vpLayListH = std::max(180.0f, ImGui::GetWindowHeight() - 128.0f);
                ImGui::BeginChild("##VPLayerScrollList", ImVec2(0.0f, vpLayListH), false);
                int layerToDelete = -1;
                for (int li = 0; li < Cogent::Core::EngineSettings::MAX_LAYERS; ++li) {
                    const uint8_t uli = static_cast<uint8_t>(li);
                    if (!settings.IsLayerDefined(uli)) continue;

                    ImGui::PushID(li);
                    const uint32_t hex = settings.GetLayerColor(uli);
                    float lc[3] = {
                        static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
                        static_cast<float>((hex >>  8) & 0xFFu) / 255.0f,
                        static_cast<float>((hex      ) & 0xFFu) / 255.0f
                    };
                    if (ImGui::ColorEdit3("##LC", lc, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                        const uint32_t nr = static_cast<uint32_t>(std::clamp(lc[0] * 255.0f, 0.0f, 255.0f));
                        const uint32_t ng = static_cast<uint32_t>(std::clamp(lc[1] * 255.0f, 0.0f, 255.0f));
                        const uint32_t nb = static_cast<uint32_t>(std::clamp(lc[2] * 255.0f, 0.0f, 255.0f));
                        settings.SetLayerColor(uli, (nr << 16) | (ng << 8) | nb);
                        settings.Save("engine_settings.cfg");
                    }
                    ImGui::SameLine(0.0f, 4.0f);

                    bool vis = settings.IsLayerVisible(uli);
                    if (ImGui::Checkbox("##Vis", &vis)) {
                        settings.SetLayerVisible(uli, vis);
                    }
                    ImGui::SameLine(0.0f, 4.0f);

                    const std::string disp = settings.GetLayerDisplayName(uli);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextUnformatted(disp.c_str());

                    // Right-aligned quick action buttons: [S] Solo | [L] Lock | [Set] Assign | [x] Delete (8..31)
                    const float rightBtnsW = (li >= 8) ? 104.0f : 82.0f;
                    const float rx = ImGui::GetWindowContentRegionMax().x - rightBtnsW;
                    if (rx > ImGui::GetCursorPosX()) ImGui::SameLine(rx);
                    else ImGui::SameLine(0.0f, 4.0f);

                    const bool isSolo = (settings.soloLayerIndex == li);
                    if (isSolo) ImGui::PushStyleColor(ImGuiCol_Button, C::GoldPrimary);
                    if (ImGui::SmallButton("S")) settings.ToggleSoloLayer(uli);
                    if (isSolo) ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Solo Layer (isolate visibility)");

                    ImGui::SameLine(0.0f, 2.0f);
                    const bool isLck = settings.IsLayerLocked(uli);
                    if (isLck) ImGui::PushStyleColor(ImGuiCol_Button, C::Danger);
                    if (ImGui::SmallButton("L")) {
                        settings.SetLayerLocked(uli, !isLck);
                        settings.Save("engine_settings.cfg");
                    }
                    if (isLck) ImGui::PopStyleColor();
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Lock Layer (prevent gizmo edits)");

                    ImGui::SameLine(0.0f, 2.0f);
                    const bool hasSel = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()));
                    ImGui::BeginDisabled(!hasSel);
                    if (ImGui::SmallButton("Set")) {
                        if (!selectedIndices.empty()) {
                            for (int si : selectedIndices) {
                                if (si >= 0 && si < static_cast<int>(gameObjects.size())) gameObjects[static_cast<size_t>(si)].layer = uli;
                            }
                        } else if (hasSel) {
                            gameObjects[static_cast<size_t>(selectedIndex)].layer = uli;
                        }
                        sceneDirty = true;
                        PushToast("Layer Assigned", disp, 0);
                    }
                    ImGui::EndDisabled();
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Assign selected actor(s) to this layer");

                    if (li >= 8) {
                        ImGui::SameLine(0.0f, 2.0f);
                        ImGui::PushStyleColor(ImGuiCol_Text, C::Danger);
                        if (ImGui::SmallButton("x")) layerToDelete = li;
                        ImGui::PopStyleColor();
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delete custom layer (moves actors to 0: Default)");
                    }
                    ImGui::PopID();
                }
                ImGui::EndChild();

                if (layerToDelete >= 8) {
                    const uint8_t delIdx = static_cast<uint8_t>(layerToDelete);
                    const std::string delName = settings.GetLayerName(delIdx);
                    if (settings.RemoveCustomLayer(delIdx)) {
                        for (auto& o : gameObjects) {
                            if (o.layer == delIdx) o.layer = Cogent::Core::EngineSettings::LAYER_DEFAULT;
                        }
                        settings.Save("engine_settings.cfg");
                        sceneDirty = true;
                        PushToast("Custom Layer Removed", delName + " -> actors moved to Default", 2);
                    }
                }
                ImGui::EndPopup();
            }

            if (ImGui::BeginPopup("##VPCamPop")) {
                ImGui::TextColored(C::GoldPrimary, "Viewport Camera");
                ImGui::Separator();
                ImGui::PushItemWidth(150.0f);
                Cogent::UI::GoldSliderFloat("Speed", &settings.cameraSpeed, 1.0f, 25.0f, "%.1f m/s");
                Cogent::UI::GoldSliderFloat("FOV", &settings.cameraFov, 30.0f, 105.0f, "%.0f deg");
                ImGui::PopItemWidth();
                Cogent::UI::ToggleSwitch("##VPPhysB", &settings.showPhysicsBounds);
                ImGui::SameLine(); ImGui::TextColored(C::TextSecondary, "Physics Colliders");
                Cogent::UI::ToggleSwitch("##VPNavG", &settings.showNavGridOverlay);
                ImGui::SameLine(); ImGui::TextColored(C::TextSecondary, "NavGrid Heatmap");
                ImGui::EndPopup();
            }
        }

        // Minimal 3D XYZ Axis Compass (Top-Right, 100% SrgbToLinear!)
        if (settings.showAxisCompass) {
            ImVec2 compassC(imgMin.x + imgSize.x - 38.0f, imgMin.y + 38.0f);
            vdl->AddCircleFilled(compassC, 24.0f, C::ToU32(C::Hex(0x0B0C0E, 0.72f)), 24);
            vdl->AddCircle(compassC, 24.0f, C::ToU32(C::BorderDefault), 24, 1.0f);
            glm::mat3 rotView(camera.getViewMatrix());
            auto drawAxis = [&](glm::vec3 worldAxis, ImVec4 col, const char* lbl) {
                glm::vec3 v = rotView * worldAxis;
                ImVec2 endPt(compassC.x + v.x * 16.0f, compassC.y - v.y * 16.0f);
                ImU32 u = C::ToU32(col);
                vdl->AddLine(compassC, endPt, u, 1.8f);
                vdl->AddCircleFilled(endPt, 2.8f, u, 12);
                vdl->AddText(ImVec2(endPt.x + 3.0f, endPt.y - 6.0f), u, lbl);
            };
            drawAxis(glm::vec3(1, 0, 0), C::Danger,   "X");
            drawAxis(glm::vec3(0, 1, 0), C::Success,  "Y");
            drawAxis(glm::vec3(0, 0, 1), C::InfoCyan, "Z");
        }

        // Active Learn Showcase Banner (Top-Center)
        if (activeLearnDemo != Cogent::Editor::UI::LearnDemoId::None && imgSize.x > 460.0f) {
            const auto& spec = Cogent::Editor::UI::LearnShowcasePanel::GetDemoSpec(activeLearnDemo);
            char bannerTxt[160];
            snprintf(bannerTxt, sizeof(bannerTxt), "SHOWCASE: %s  |  %s", spec.title, spec.badgeMetric);
            ImVec2 tsz = ImGui::CalcTextSize(bannerTxt);
            float bx = imgMin.x + (imgSize.x - tsz.x) * 0.5f;
            float by = imgMin.y + 46.0f;
            vdl->AddRectFilled(ImVec2(bx - 10.0f, by), ImVec2(bx + tsz.x + 10.0f, by + tsz.y + 8.0f), C::ToU32(C::Hex(0x14130E, 0.88f)), 5.0f);
            vdl->AddRect(ImVec2(bx - 10.0f, by), ImVec2(bx + tsz.x + 10.0f, by + tsz.y + 8.0f), C::ToU32(C::GoldPrimary), 5.0f);
            vdl->AddText(ImVec2(bx, by + 4.0f), C::ToU32(C::GoldHover), bannerTxt);
        }
    }

    // 2. ImGuizmo Manipulation + Smart Magnetic Guides (100% preserved!)
    ImVec2 viewportOrigin = imgMin;
    bool gizmoActive = false;
    bool remoteLockedSelected = (collabSession && collabSession->IsConnected() &&
                                 selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                                 collabSession->IsActorLockedByRemote(gameObjects[selectedIndex].uuid));

    const bool selectedIsUIWidget = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                                     gameObjects[selectedIndex].hasUIWidget);
    const bool selectedLayerLocked = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                                      settings.IsLayerLocked(gameObjects[selectedIndex].layer));
    if (showCursor && !remoteLockedSelected && !selectedIsUIWidget && !selectedLayerLocked && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
        ImGuizmo::SetOrthographic(camera.isOrthographic);
        ImGuizmo::SetDrawlist();
        ImGuizmo::Enable(true);
        ImGuizmo::SetRect(viewportOrigin.x, viewportOrigin.y, imgSize.x, imgSize.y);

        float aspect = imgSize.x / imgSize.y;
        glm::mat4 viewMatrix = camera.getViewMatrix();
        glm::mat4 projectionMatrix = camera.isOrthographic
            ? glm::ortho(-camera.orthographicSize * aspect, camera.orthographicSize * aspect,
                         -camera.orthographicSize, camera.orthographicSize, -100.0f, 100.0f)
            : glm::perspective(glm::radians(camera.fovDegrees), aspect, 0.1f, 100.0f);

        float snapStep = (currentGizmoOperation == ImGuizmo::ROTATE) ? 15.0f : settings.gizmoSnapStep;
        float snapVec[3] = { snapStep, snapStep, snapStep };
        glm::vec3 preManipPos = glm::vec3(selectedObject.model[3]);
        bool manipulated = ImGuizmo::Manipulate(
            glm::value_ptr(viewMatrix), glm::value_ptr(projectionMatrix),
            currentGizmoOperation, currentGizmoMode,
            glm::value_ptr(selectedObject.model), nullptr,
            settings.gizmoSnap ? snapVec : nullptr
        );
        if (manipulated) {
            sceneDirty = true;
            if (currentGizmoOperation == ImGuizmo::TRANSLATE && settings.smartGuidesEnabled) {
                lastSnapResult = Cogent::Editor::Tools::AutoPositioning::EvaluateMagneticSnap(
                    selectedIndex, selectedIndices, gameObjects, selectedObject.model,
                    settings.smartGuideThreshold, ImGui::GetIO().KeyAlt);
            } else {
                lastSnapResult = {};
            }
            // [FIX-07] Sync snapped active actor transform & AABB immediately so magnetic lock box & next-frame guides stay 100% accurate!
            {
                glm::vec3 snappedDelta = glm::vec3(selectedObject.model[3]) - glm::vec3(gameObjects[selectedIndex].model[3]);
                gameObjects[selectedIndex].model = selectedObject.model;
                gameObjects[selectedIndex].localModel = selectedObject.model;
                if (currentGizmoOperation == ImGuizmo::TRANSLATE) {
                    gameObjects[selectedIndex].aabbMin += snappedDelta;
                    gameObjects[selectedIndex].aabbMax += snappedDelta;
                }
            }
            if (currentGizmoOperation == ImGuizmo::TRANSLATE && selectedIndices.size() > 1) {
                glm::vec3 groupDelta = glm::vec3(selectedObject.model[3]) - preManipPos;
                for (int sIdx : selectedIndices) {
                    if (sIdx == selectedIndex || sIdx < 0 || sIdx >= static_cast<int>(gameObjects.size())) continue;
                    gameObjects[sIdx].model[3].x += groupDelta.x;
                    gameObjects[sIdx].model[3].y += groupDelta.y;
                    gameObjects[sIdx].model[3].z += groupDelta.z;
                    gameObjects[sIdx].localModel = gameObjects[sIdx].model;
                    gameObjects[sIdx].aabbMin += groupDelta;
                    gameObjects[sIdx].aabbMax += groupDelta;
                }
            }
        }
        bool usingNow = ImGuizmo::IsUsing();
        if (usingNow && !gizmoWasUsing) PushUndoState(gameObjects);
        if (!usingNow) lastSnapResult = {};
        gizmoWasUsing = usingNow;
        gizmoActive = ImGuizmo::IsOver() || ImGuizmo::IsUsing();
    } else {
        lastSnapResult = {};
    }

    // 3. All 3D Engine Visual Overlays (Smart Guides, Physics, Audio, Collab, Lights, Wind, Skeleton, AI)
    if (imgSize.x > 16.0f && imgSize.y > 16.0f) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        Cogent::Editor::Tools::AutoPositioning::DrawViewportOverlays(dl, lastSnapResult, selectedIndices, gameObjects, camera, viewportOrigin, imgSize);
        if (settings.showPhysicsBounds) {
            Cogent::Editor::Tools::AutoPositioning::DrawPhysicsDebugBounds(dl, gameObjects, camera, viewportOrigin, imgSize);
        }
        if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && gameObjects[selectedIndex].audio.enabled) {
            Cogent::Editor::Tools::AutoPositioning::DrawAudioSourceGizmo(dl, gameObjects[selectedIndex], camera, viewportOrigin, imgSize);
        }
        if (collabSession && collabSession->IsConnected()) {
            Cogent::Editor::Tools::AutoPositioning::DrawCollaboratorPresence(dl, collabSession->GetPeers(), collabSession->GetActiveLocks(), gameObjects, camera, viewportOrigin, imgSize);
        }
        Cogent::Editor::Tools::AutoPositioning::DrawLightGizmos(dl, gameObjects, selectedIndex, camera, viewportOrigin, imgSize);
        // [FIX-101] Always render 3D Virtual Camera Icons, Frustum Wireframe & Center Sightline Raycast (even when unselected!)
        {
            int clickedCamIdx = -1;
            Cogent::Editor::Tools::AutoPositioning::DrawVirtualCameraGizmos(
                dl, gameObjects, selectedIndex, camera, viewportOrigin, imgSize,
                (!overFloatingOverlay && !gizmoActive) ? &clickedCamIdx : nullptr);
            if (clickedCamIdx >= 0 && clickedCamIdx < static_cast<int>(gameObjects.size())) {
                selectedIndex = clickedCamIdx;
                selectedIndices.clear();
                selectedIndices.push_back(clickedCamIdx);
                cameraPipState.selectedCamActorId = gameObjects[static_cast<size_t>(clickedCamIdx)].id;
                overFloatingOverlay = true;
            }
        }
        // [OLD CODE] Drew moving wind streamlines continuously in Edit Mode even when NOT playing!
        // if (windSystem && windSystem->GetConfig().enabled && windSystem->GetConfig().showWindVisuals) {
        if (windSystem && windSystem->GetConfig().enabled && windSystem->GetConfig().showWindVisuals &&
            (isPlaying || windSystem->GetConfig().animateInEditMode)) {
            Cogent::Editor::Tools::AutoPositioning::DrawWindVisuals(dl, gameObjects, windSystem->getBaseWindDirection(),
                windSystem->GetStats().currentWindSpeed, static_cast<float>(glfwGetTime()), camera, viewportOrigin, imgSize);
        }
        // [FIX-15] Real Selected Object Surface Pressure Heatmap (Green->Orange->Red) & Gravity/Wind/Buoyancy Vectors in 3D Viewport
        if (settings.showAeroPressureOverlay && windSystem && waterSystem &&
            selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            const auto& selObj = gameObjects[selectedIndex];
            if (selObj.visible && !selObj.isLight && selObj.meshID >= 0 && selObj.meshID != MESH_PLANE &&
                selObj.surface.tag != SurfaceTagType::Ground && !selObj.waterVolume.enabled && !selObj.vfx.enabled) {
                Cogent::Editor::Tools::AutoPositioning::DrawAeroPressureOverlay(
                    dl, selObj, windSystem->getBaseWindDirection(), windSystem->GetConfig().baseSpeed,
                    1.225f, settings.gravity[2], waterSystem->GetConfig().globalBuoyancyScale,
                    camera, viewportOrigin, imgSize);
            }
        }
        // [FIX-32] Unified 3-Mode Skeleton Viewport Toggle (show bones in X-Ray [1] and Bones Only [2])
        settings.showSkeletonOverlay = (settings.skeletonViewMode != 0);
        if (settings.skeletonViewMode != 0) {
            int clickedRoot = -1, clickedBone = -1;
            Cogent::Editor::Tools::AutoPositioning::DrawSkeletonVisuals(dl, gameObjects, selectedIndex, camera, viewportOrigin, imgSize, &clickedRoot, &clickedBone);
            if (clickedRoot >= 0 && clickedRoot < static_cast<int>(gameObjects.size()) && clickedBone >= 0) {
                gameObjects[clickedRoot].skeleton.selectedBoneIdx = clickedBone;
                selectedIndex = clickedRoot;
                settings.panelSkeleton = true;
            }
        }
        if ((settings.showAIDebugOverlay || settings.showNavGridOverlay) && aiNavSystem) {
            auto navSnap = aiNavSystem->getNavGrid();
            Cogent::Editor::Tools::AutoPositioning::DrawAIVisuals(dl, gameObjects, navSnap.get(), settings.showNavGridOverlay, selectedIndex, camera, viewportOrigin, imgSize);
        }
        // [FIX-53 / FIX-83] In-Game Retained UI Designer, Layout Groups, 9-Slice, World-Space UI & Runtime Tester
        const float uiAspect = (imgSize.y > 1.0f) ? (imgSize.x / imgSize.y) : (16.0f / 9.0f);
        const glm::mat4 uiViewMat = camera.getViewMatrix();
        const glm::mat4 uiProjMat = camera.isOrthographic
            ? glm::ortho(-camera.orthographicSize * uiAspect, camera.orthographicSize * uiAspect,
                         -camera.orthographicSize, camera.orthographicSize, -100.0f, 100.0f)
            : glm::perspective(glm::radians(camera.fovDegrees), uiAspect, 0.1f, 200.0f);
        auto uiRes = viewportUIRenderer.RenderAndInteract(
            dl, gameObjects, selectedIndex, selectedIndices,
            isPlaying, isSceneViewHovered && !overFloatingOverlay,
            viewportOrigin, imgSize,
            [&]() { PushUndoState(gameObjects); },
            [&](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
            &uiViewMat, &uiProjMat);
        if (uiRes.consumedMouse) {
            overFloatingOverlay = true;
            gizmoActive = true;
        }
        if (uiRes.modifiedLayout) {
            sceneDirty = true;
        }
    }

    // 4. [FIX-99] Camera Look (RMB), Pan (MMB), Zoom (Wheel) & Hold-vs-Click Context Menu Tracker
    /* [OLD CODE - Dear ImGui IsMouseDragging(RMB) always returns false on the release frame, so holding/dragging RMB ALWAYS opened SpawnContextV2!]
    static bool rmbCameraActive = false;
    if (isSceneViewHovered && !overFloatingOverlay && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) rmbCameraActive = true;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) rmbCameraActive = false;
    if (rmbCameraActive) {
        ImVec2 delta = ImGui::GetIO().MouseDelta;
        if (delta.x != 0.0f || delta.y != 0.0f) camera.processMouseMovement(delta.x, -delta.y);
    }
    */
    static bool rmbCameraActive = false;
    static Cogent::Editor::UI::ViewportRmbContextTracker rmbContextTracker;
    const bool rmbAllowedStart = showCursor && isSceneViewHovered && !overFloatingOverlay && !gizmoActive;
    if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
        rmbCameraActive = rmbAllowedStart;
        rmbContextTracker.onPress(mouseScreen.x, mouseScreen.y, rmbAllowedStart);
    }
    if (rmbCameraActive && ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        const ImVec2 delta = ImGui::GetIO().MouseDelta;
        const bool flyKeyHeld =
            ImGui::IsKeyDown(ImGuiKey_W) || ImGui::IsKeyDown(ImGuiKey_A) ||
            ImGui::IsKeyDown(ImGuiKey_S) || ImGui::IsKeyDown(ImGuiKey_D) ||
            ImGui::IsKeyDown(ImGuiKey_Q) || ImGui::IsKeyDown(ImGuiKey_E) ||
            ImGui::IsKeyDown(ImGuiKey_UpArrow) || ImGui::IsKeyDown(ImGuiKey_DownArrow) ||
            ImGui::IsKeyDown(ImGuiKey_LeftArrow) || ImGui::IsKeyDown(ImGuiKey_RightArrow);
        rmbContextTracker.onHeld(deltaTime, mouseScreen.x, mouseScreen.y, delta.x, delta.y, flyKeyHeld);
        if (delta.x != 0.0f || delta.y != 0.0f) {
            camera.processMouseMovement(delta.x, -delta.y);
        }
    }
    bool openRmbSpawnMenu = false;
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Right)) {
        rmbCameraActive = false;
        openRmbSpawnMenu = rmbContextTracker.onRelease(
            showCursor && ImGui::IsWindowHovered(),
            overFloatingOverlay,
            gizmoActive);
    } else if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
        rmbCameraActive = false;
    }
    if (isSceneViewHovered && !gizmoActive && !overFloatingOverlay) {
        if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
            ImVec2 delta = ImGui::GetIO().MouseDelta;
            camera.processPan(delta.x, delta.y);
        }
        float wheel = ImGui::GetIO().MouseWheel;
        if (wheel != 0.0f) camera.processScroll(wheel);
    }

    // 5. Marquee Box Select (Ctrl+LMB) & Raycast Mouse Picking
    if (showCursor && !gizmoActive && !overFloatingOverlay && ImGui::IsWindowHovered() && imgSize.x > 1.0f && imgSize.y > 1.0f) {
        if (ImGui::GetIO().KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            marqueeSelecting = true;
            marqueeStart = mouseScreen;
            marqueeEnd = marqueeStart;
        }
    }
    if (marqueeSelecting) {
        marqueeEnd = mouseScreen;
        ImVec2 rMin((std::min)(marqueeStart.x, marqueeEnd.x), (std::min)(marqueeStart.y, marqueeEnd.y));
        ImVec2 rMax((std::max)(marqueeStart.x, marqueeEnd.x), (std::max)(marqueeStart.y, marqueeEnd.y));
        ImDrawList* mdl = ImGui::GetWindowDrawList();
        mdl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 2.0f);
        mdl->AddRect(rMin, rMax, C::ToU32(C::GoldPrimary), 2.0f, 0, 1.5f);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            marqueeSelecting = false;
            glm::mat4 vpMat = camera.getProjectionMatrix(imgSize.x / imgSize.y) * camera.getViewMatrix();
            std::vector<int> boxSel;
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (!gameObjects[i].visible) continue;
                glm::vec3 sz = gameObjects[i].aabbMax - gameObjects[i].aabbMin;
                if (sz.x > 12.0f && sz.y > 12.0f && sz.z < 0.25f) continue;
                ImVec2 sp;
                if (Cogent::Editor::Tools::AutoPositioning::ProjectWorldToViewport((gameObjects[i].aabbMin + gameObjects[i].aabbMax) * 0.5f, vpMat, viewportOrigin, imgSize, sp)) {
                    if (sp.x >= rMin.x && sp.x <= rMax.x && sp.y >= rMin.y && sp.y <= rMax.y) boxSel.push_back(i);
                }
            }
            if (!boxSel.empty()) {
                selectedIndices = boxSel;
                selectedIndex = boxSel.back();
                PushToast("Marquee Selected", std::to_string(boxSel.size()) + " actors", 0);
            }
        }
    }

    if (showCursor && !gizmoActive && !overFloatingOverlay && !marqueeSelecting && !ImGui::GetIO().KeyCtrl &&
        ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
        float localX = mouseScreen.x - viewportOrigin.x;
        float localY = mouseScreen.y - viewportOrigin.y;
        if (localX >= 0.0f && localX <= imgSize.x && localY >= 0.0f && localY <= imgSize.y) {
            float ndcX = (localX / imgSize.x) * 2.0f - 1.0f;
            float ndcY = (localY / imgSize.y) * 2.0f - 1.0f;
            glm::mat4 invVP = glm::inverse(camera.getProjectionMatrix(imgSize.x / imgSize.y) * camera.getViewMatrix());
            glm::vec4 nearW = invVP * glm::vec4(ndcX, ndcY, 0.0f, 1.0f); nearW /= nearW.w;
            glm::vec4 farW  = invVP * glm::vec4(ndcX, ndcY, 1.0f, 1.0f); farW  /= farW.w;
            int hitIdx = PickObjectByRay(glm::vec3(nearW), glm::normalize(glm::vec3(farW - nearW)), gameObjects);
            if (ImGui::GetIO().KeyShift && hitIdx >= 0) ToggleMultiSelect(hitIdx, selectedIndex);
            else {
                selectedIndex = hitIdx;
                selectedIndices.clear();
                if (hitIdx >= 0) selectedIndices.push_back(hitIdx);
            }
        }
    }

    // 5B. [FIX-101] Collapsible Multi-Camera Real-Time Vulkan PiP Drawer (bottom-right, 0ms GPU when minimized!)
    /* [OLD CODE - FIX-59 only showed a static text telemetry card when a VCam was actively selected, no live preview & no multi-camera drawer]
    if (!isPlaying && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedIndex].virtualCamera.enabled && imgSize.x > 360.0f && imgSize.y > 220.0f) {
        auto& vcObj = gameObjects[selectedIndex];
        auto& vc    = vcObj.virtualCamera;
        const float pipW = 246.0f;
        const float pipH = 92.0f;
        ImVec2 pipPos(viewportOrigin.x + imgSize.x - pipW - 14.0f, viewportOrigin.y + imgSize.y - pipH - 14.0f);
        ImGui::SetCursorScreenPos(pipPos);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.08f, 0.09f, 0.11f, 0.90f));
        ImGui::PushStyleColor(ImGuiCol_Border, vc.previewInEdit ? C::GoldPrimary : C::BorderDefault);
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 7.0f));
        if (ImGui::BeginChild("##VCamPiPOverlay", ImVec2(pipW, pipH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows)) overFloatingOverlay = true;
            ImGui::TextColored(C::GoldPrimary, "VCAM PREVIEW  |  Prio %d", vc.priority);
            ImGui::TextColored(C::TextSecondary, "%.0fmm  f/%.1f  |  FOV %.1f deg",
                vc.focalLengthMm, vc.apertureFStop, vc.computeVerticalFovDeg());
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
            if (Cogent::UI::OutlineButton(vc.previewInEdit ? "Exit Live Preview" : "Preview Through Camera", ImVec2(-FLT_MIN, 24.0f), vc.previewInEdit)) {
                vc.previewInEdit = !vc.previewInEdit;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }
    */
    if (!isPlaying && imgSize.x > 360.0f && imgSize.y > 240.0f) {
        std::vector<int> vcamIds;
        std::vector<int> vcamIndices;
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[static_cast<size_t>(i)].visible && gameObjects[static_cast<size_t>(i)].virtualCamera.enabled) {
                vcamIds.push_back(gameObjects[static_cast<size_t>(i)].id);
                vcamIndices.push_back(i);
            }
        }
        const int activePick = cameraPipState.resolveActiveIndex(vcamIds);
        if (activePick >= 0 && activePick < static_cast<int>(vcamIndices.size())) {
            const int activeCamIdx = vcamIndices[static_cast<size_t>(activePick)];
            auto& vcObj = gameObjects[static_cast<size_t>(activeCamIdx)];
            auto& vc    = vcObj.virtualCamera;

            if (cameraPipState.minimized) {
                // Single-line bottom-right pull-bar: drag upward (dy <= -8px) OR click to pop back up!
                const float pullW = 244.0f;
                const float pullH = 22.0f;
                const ImVec2 pullPos(viewportOrigin.x + imgSize.x - pullW - 14.0f,
                                     viewportOrigin.y + imgSize.y - pullH - 4.0f);
                ImGui::SetCursorScreenPos(pullPos);
                ImGui::InvisibleButton("##VCamPipPullBar", ImVec2(pullW, pullH));
                const bool barHovered = ImGui::IsItemHovered();
                const bool barActive  = ImGui::IsItemActive();
                if (barHovered || barActive) {
                    overFloatingOverlay = true;
                    ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
                }
                ImDrawList* pdl = ImGui::GetWindowDrawList();
                const ImVec2 pMax(pullPos.x + pullW, pullPos.y + pullH);
                pdl->AddRectFilled(pullPos, pMax,
                    barHovered || barActive ? IM_COL32(28, 31, 38, 240) : IM_COL32(18, 20, 25, 228),
                    6.0f, ImDrawFlags_RoundCornersTop);
                pdl->AddRect(pullPos, pMax,
                    barHovered || barActive ? C::ToU32(C::GoldPrimary) : C::ToU32(C::GoldBorderSoft),
                    6.0f, ImDrawFlags_RoundCornersTop, 1.0f);
                // Center sleek gold drag-handle bar
                pdl->AddRectFilled(
                    ImVec2(pullPos.x + pullW * 0.5f - 22.0f, pullPos.y + 3.0f),
                    ImVec2(pullPos.x + pullW * 0.5f + 22.0f, pullPos.y + 6.0f),
                    C::ToU32(C::GoldPrimary), 2.0f);
                char pullLabel[96];
                snprintf(pullLabel, sizeof(pullLabel), "%s  (%d/%d)  ^ Drag up",
                    vcObj.name.c_str(), activePick + 1, static_cast<int>(vcamIndices.size()));
                pdl->AddText(ImVec2(pullPos.x + 10.0f, pullPos.y + 7.5f),
                    barHovered ? C::ToU32(C::GoldPrimary) : C::ToU32(C::TextSecondary), pullLabel);

                cameraPipState.updatePullBar(
                    barActive && ImGui::IsMouseDown(ImGuiMouseButton_Left),
                    ImGui::GetIO().MouseDelta.y,
                    ImGui::IsItemClicked(ImGuiMouseButton_Left));
            } else {
                // Expanded Real-Time Vulkan Multi-Camera PiP Drawer
                const float pipW = 332.0f;
                const float pipH = 236.0f;
                const ImVec2 pipPos(viewportOrigin.x + imgSize.x - pipW - 14.0f,
                                    viewportOrigin.y + imgSize.y - pipH - 14.0f);
                ImGui::SetCursorScreenPos(pipPos);
                ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.07f, 0.08f, 0.10f, 0.94f));
                ImGui::PushStyleColor(ImGuiCol_Border, vc.previewInEdit ? C::GoldPrimary : C::GoldBorderSoft);
                ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
                ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
                if (ImGui::BeginChild("##VCamPiPOverlay", ImVec2(pipW, pipH), true,
                                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                    if (ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows | ImGuiHoveredFlags_AllowWhenBlockedByPopup)) {
                        overFloatingOverlay = true;
                    }

                    // Header: Multi-Camera Selector Dropdown + Look-Through + Minimize Button
                    ImGui::SetNextItemWidth(174.0f);
                    char curLabel[96];
                    snprintf(curLabel, sizeof(curLabel), "%s (%d/%d)",
                        vcObj.name.c_str(), activePick + 1, static_cast<int>(vcamIndices.size()));
                    if (ImGui::BeginCombo("##PipCamCombo", curLabel, ImGuiComboFlags_HeightSmall)) {
                        overFloatingOverlay = true;
                        for (size_t ci = 0; ci < vcamIndices.size(); ++ci) {
                            const int idx = vcamIndices[ci];
                            const auto& cObj = gameObjects[static_cast<size_t>(idx)];
                            const bool isCur = (static_cast<int>(ci) == activePick);
                            char optLbl[112];
                            snprintf(optLbl, sizeof(optLbl), "%s  [P%d]##pipcam_%d",
                                cObj.name.c_str(), cObj.virtualCamera.priority, cObj.id);
                            if (ImGui::Selectable(optLbl, isCur)) {
                                cameraPipState.selectedCamActorId = cObj.id;
                                selectedIndex = idx;
                                selectedIndices.clear();
                                selectedIndices.push_back(idx);
                            }
                            if (isCur) ImGui::SetItemDefaultFocus();
                        }
                        ImGui::EndCombo();
                    }

                    ImGui::SameLine(0.0f, 5.0f);
                    if (Cogent::UI::OutlineButton(vc.previewInEdit ? "Exit" : "Look", ImVec2(56.0f, 22.0f), vc.previewInEdit)) {
                        const bool nextPreview = !vc.previewInEdit;
                        for (auto& g : gameObjects) {
                            if (g.virtualCamera.enabled) g.virtualCamera.previewInEdit = false;
                        }
                        vc.previewInEdit = nextPreview;
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Switch main 3D Viewport to look through this camera");

                    ImGui::SameLine(0.0f, 5.0f);
                    if (Cogent::UI::OutlineButton("Sel", ImVec2(40.0f, 22.0f), selectedIndex == activeCamIdx)) {
                        selectedIndex = activeCamIdx;
                        selectedIndices.clear();
                        selectedIndices.push_back(activeCamIdx);
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select camera in Hierarchy & Inspector");

                    ImGui::SameLine(0.0f, 5.0f);
                    if (Cogent::UI::OutlineButton("_", ImVec2(24.0f, 22.0f), false)) {
                        cameraPipState.minimize();
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Minimize PiP to bottom pull-bar (0 ms GPU cost)");

                    // Live Vulkan 16:9 Render Target Area
                    const float previewW = pipW - 16.0f;
                    const float previewH = 176.0f;
                    const ImVec2 imgMin = ImGui::GetCursorScreenPos();
                    const ImVec2 imgMax(imgMin.x + previewW, imgMin.y + previewH);
                    if (cameraPipTexture != VK_NULL_HANDLE) {
                        ImGui::Image((ImTextureID)cameraPipTexture, ImVec2(previewW, previewH));
                    } else {
                        ImGui::Dummy(ImVec2(previewW, previewH));
                        ImGui::GetWindowDrawList()->AddRectFilled(imgMin, imgMax, IM_COL32(16, 18, 22, 255), 4.0f);
                    }
                    if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                        selectedIndex = activeCamIdx;
                        selectedIndices.clear();
                        selectedIndices.push_back(activeCamIdx);
                    }

                    // Viewfinder brackets + subtle Rule-of-Thirds guides
                    ImDrawList* vdl = ImGui::GetWindowDrawList();
                    vdl->AddRect(imgMin, imgMax, C::ToU32(C::BorderDefault), 3.0f, 0, 1.0f);
                    const ImU32 guideCol = IM_COL32(255, 255, 255, 26);
                    vdl->AddLine(ImVec2(imgMin.x + previewW / 3.0f, imgMin.y), ImVec2(imgMin.x + previewW / 3.0f, imgMax.y), guideCol, 1.0f);
                    vdl->AddLine(ImVec2(imgMin.x + previewW * 2.0f / 3.0f, imgMin.y), ImVec2(imgMin.x + previewW * 2.0f / 3.0f, imgMax.y), guideCol, 1.0f);
                    vdl->AddLine(ImVec2(imgMin.x, imgMin.y + previewH / 3.0f), ImVec2(imgMax.x, imgMin.y + previewH / 3.0f), guideCol, 1.0f);
                    vdl->AddLine(ImVec2(imgMin.x, imgMin.y + previewH * 2.0f / 3.0f), ImVec2(imgMax.x, imgMin.y + previewH * 2.0f / 3.0f), guideCol, 1.0f);

                    // Top-left live dot + lens telemetry footer
                    vdl->AddCircleFilled(ImVec2(imgMin.x + 11.0f, imgMin.y + 11.0f), 3.5f,
                        vc.previewInEdit ? IM_COL32(238, 72, 72, 240) : C::ToU32(C::GoldPrimary));
                    vdl->AddText(ImVec2(imgMin.x + 19.0f, imgMin.y + 4.0f), IM_COL32(235, 238, 245, 220),
                        vc.previewInEdit ? "LIVE MAIN" : "LIVE PIP");

                    ImGui::Spacing();
                    if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                    ImGui::TextColored(C::TextSecondary, "%.0fmm  f/%.1f  |  FOV %.1f deg  |  Prio %d",
                        vc.focalLengthMm, vc.apertureFStop, vc.computeVerticalFovDeg(), vc.priority);
                    if (Theme::GetFonts().caption) ImGui::PopFont();
                }
                ImGui::EndChild();
                ImGui::PopStyleVar(2);
                ImGui::PopStyleColor(2);
            }
        }
    }

    // 6. [FIX-99] Right-Click Viewport Spawn Context Menu (Short Click Only + Redesigned Obsidian-Gold Styling!)
    /* [OLD CODE - Opened even after holding/dragging RMB & inherited Viewport WindowPadding(0,0) clipping bottom border!]
    if (showCursor && !overFloatingOverlay && ImGui::IsMouseReleased(ImGuiMouseButton_Right) &&
        ImGui::IsWindowHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f)) {
        ImGui::OpenPopup("SpawnContextV2");
    }
    ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    if (ImGui::BeginPopup("SpawnContextV2")) {
    */
    if (openRmbSpawnMenu) {
        ImGui::OpenPopup("SpawnContextV2");
    }
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 6.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_PopupRounding, 8.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_PopupBorderSize, 1.0f);
    ImGui::PushStyleColor(ImGuiCol_PopupBg, C::SurfaceL1);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, C::GoldSubtle);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, C::GoldTintStrong);
    ImGui::PushStyleColor(ImGuiCol_Separator, C::BorderDefault);
    ImGui::SetNextWindowSizeConstraints(ImVec2(248.0f, 0.0f), ImVec2(340.0f, 640.0f));
    if (ImGui::BeginPopup("SpawnContextV2")) {
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldPrimary, "%s  ADD ACTOR", Icons::Plus);
        if (Theme::GetFonts().semibold) ImGui::PopFont();
        if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
        ImGui::TextColored(C::TextMuted, "Spawn primitive, system, or import asset");
        if (Theme::GetFonts().caption) ImGui::PopFont();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (onSpawn) {
            if (ImGui::BeginMenu((std::string(Icons::Cube) + "  3D & 2D Primitives").c_str())) {
                if (ImGui::MenuItem("Cube"))                            { PushUndoState(gameObjects); onSpawn(MESH_CUBE);        sceneDirty = true; }
                if (ImGui::MenuItem("Sphere"))                          { PushUndoState(gameObjects); onSpawn(MESH_SPHERE);      sceneDirty = true; }
                if (ImGui::MenuItem("Capsule"))                         { PushUndoState(gameObjects); onSpawn(MESH_CAPSULE);     sceneDirty = true; }
                if (ImGui::MenuItem("Cylinder"))                        { PushUndoState(gameObjects); onSpawn(MESH_CYLINDER);    sceneDirty = true; }
                if (ImGui::MenuItem("Plane"))                           { PushUndoState(gameObjects); onSpawn(MESH_PLANE);       sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("2D Sprite / Flipbook"))            { PushUndoState(gameObjects); onSpawn(SPAWN_SPRITE_2D);  sceneDirty = true; }
                if (ImGui::MenuItem("2D Tilemap (47-Tile Auto-Tile)"))  { PushUndoState(gameObjects); onSpawn(SPAWN_TILEMAP_2D); sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("Empty Actor"))                     { PushUndoState(gameObjects); onSpawn(MESH_EMPTY);       sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Light) + "  Lighting").c_str())) {
                if (ImGui::MenuItem("Directional Light (Sun)"))         { PushUndoState(gameObjects); onSpawn(SPAWN_LIGHT_DIRECTIONAL); sceneDirty = true; }
                if (ImGui::MenuItem("Point Light"))                     { PushUndoState(gameObjects); onSpawn(SPAWN_LIGHT_POINT);       sceneDirty = true; }
                if (ImGui::MenuItem("Spot Light"))                      { PushUndoState(gameObjects); onSpawn(SPAWN_LIGHT_SPOT);        sceneDirty = true; }
                if (ImGui::MenuItem("Area Light"))                      { PushUndoState(gameObjects); onSpawn(SPAWN_LIGHT_AREA);        sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("2D Light (Visibility Shadows)"))   { PushUndoState(gameObjects); onSpawn(SPAWN_LIGHT_2D);          sceneDirty = true; }
                if (ImGui::MenuItem("2D Shadow Caster Wall"))           { PushUndoState(gameObjects); onSpawn(SPAWN_SHADOW_CASTER_2D);  sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Globe) + "  Environment & Physics").c_str())) {
                if (ImGui::MenuItem("Water Volume (Buoyancy + RT)"))    { PushUndoState(gameObjects); onSpawn(SPAWN_WATER_VOLUME);     sceneDirty = true; }
                if (ImGui::MenuItem("Post-Process Volume (AAA Stack)")) { PushUndoState(gameObjects); onSpawn(SPAWN_POST_PROCESS_VOL); sceneDirty = true; }
                if (ImGui::MenuItem("Spline Path / Road Mesh"))         { PushUndoState(gameObjects); onSpawn(SPAWN_SPLINE_ACTOR);     sceneDirty = true; }
                if (ImGui::MenuItem("Instanced Foliage Patch (24x)"))   { PushUndoState(gameObjects); onSpawn(SPAWN_FOLIAGE_PATCH);    sceneDirty = true; }
                if (ImGui::MenuItem("WFC Modular Dungeon (16x16)"))     { PushUndoState(gameObjects); onSpawn(SPAWN_WFC_DUNGEON);      sceneDirty = true; }
                if (ImGui::MenuItem("Voxel Cave (Marching Cubes)"))     { PushUndoState(gameObjects); onSpawn(SPAWN_VOXEL_CAVE);       sceneDirty = true; }
                if (ImGui::MenuItem("Procedural Tree"))                 { PushUndoState(gameObjects); onSpawn(SPAWN_PROCEDURAL_TREE);  sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("XPBD Cloth / Flag (16x16)"))       { PushUndoState(gameObjects); onSpawn(SPAWN_XPBD_CLOTH);       sceneDirty = true; }
                if (ImGui::MenuItem("XPBD Soft Body Cube (Tet)"))       { PushUndoState(gameObjects); onSpawn(SPAWN_XPBD_SOFTBODY);    sceneDirty = true; }
                if (ImGui::MenuItem("3D Vehicle Preset (Pacejka)"))     { PushUndoState(gameObjects); onSpawn(SPAWN_VEHICLE_3D);       sceneDirty = true; }
                if (ImGui::MenuItem("3D Parkour Character + Stairs"))   { PushUndoState(gameObjects); onSpawn(SPAWN_CHAR_3D_PARKOUR);  sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Camera) + "  Camera").c_str())) {
                if (ImGui::MenuItem("Virtual Camera (Cinemachine)"))    { PushUndoState(gameObjects); onSpawn(SPAWN_VIRTUAL_CAMERA); sceneDirty = true; }
                if (ImGui::MenuItem("2D Pixel-Perfect Camera"))         { PushUndoState(gameObjects); onSpawn(SPAWN_CAMERA_2D);      sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Sparkle) + "  Effects & VFX").c_str())) {
                if (ImGui::MenuItem("VFX Particle Emitter (GPU)"))      { PushUndoState(gameObjects); onSpawn(SPAWN_VFX_EMITTER);    sceneDirty = true; }
                if (ImGui::MenuItem("Deferred Decal Box"))              { PushUndoState(gameObjects); onSpawn(SPAWN_DEFERRED_DECAL); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Audio) + "  Audio").c_str())) {
                if (ImGui::MenuItem("Audio Reverb Zone (Schroeder DSP)")) { PushUndoState(gameObjects); onSpawn(SPAWN_AUDIO_REVERB_ZONE); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu((std::string(Icons::Template) + "  UI Canvas & Widgets").c_str())) {
                if (ImGui::MenuItem("UI Canvas"))                       { PushUndoState(gameObjects); onSpawn(SPAWN_UI_CANVAS);   sceneDirty = true; }
                if (ImGui::MenuItem("UI Text"))                         { PushUndoState(gameObjects); onSpawn(SPAWN_UI_TEXT);     sceneDirty = true; }
                if (ImGui::MenuItem("UI Button"))                       { PushUndoState(gameObjects); onSpawn(SPAWN_UI_BUTTON);   sceneDirty = true; }
                if (ImGui::MenuItem("UI Shape / Panel"))                { PushUndoState(gameObjects); onSpawn(SPAWN_UI_SHAPE);    sceneDirty = true; }
                if (ImGui::MenuItem("UI Image"))                        { PushUndoState(gameObjects); onSpawn(SPAWN_UI_IMAGE);    sceneDirty = true; }
                if (ImGui::MenuItem("UI Progress Bar"))                 { PushUndoState(gameObjects); onSpawn(SPAWN_UI_PROGRESS); sceneDirty = true; }
                ImGui::EndMenu();
            }
        }
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        if (ImGui::MenuItem((std::string(Icons::FolderOpen) + "  Import 3D Model (.fbx / .gltf / .blend / .obj)...").c_str())) {
            showAssetImporterModal = true;
        }
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(5);
    ImGui::PopStyleVar(4);

    ImGui::End();
}
