#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SkeletonPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"
#include <cstdio>

namespace Cogent::Editor::UI {

SkeletonPanelActions SkeletonPanel::RenderImGui(
    bool* pOpen,
    Cogent::Animation::SkeletonSystem& skeletonSystem,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    bool& showSkeletonOverlay
) {
    SkeletonPanelActions actions{};
    if (!pOpen || !*pOpen) return actions;

    ImGui::SetNextWindowSize(ImVec2(420, 620), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Skeleton & Smart Root Studio", pOpen)) {
        ImGui::End();
        return actions;
    }

    const auto& tel = skeletonSystem.getTelemetry();
    namespace C = Theme::Colors;

    // Header Card
    ImGui::TextColored(C::GoldPrimary, "HUMANOID / LIFEFORM SKELETON & SMART ROOT");
    ImGui::TextColored(C::TextMuted, "Auto-partition body parts, 3D clickable rig, FootContact SFX & SpringBone Wind");
    ImGui::Separator();

    // Quick Lab & Spawner Actions
    if (Theme::GoldOutlineButton("Launch Skeleton Lab (Stone->Grass->Water)", ImVec2(-1, 30), true)) {
        actions.spawnSkeletonLabScene = true;
    }
    ImGui::Spacing();
    float halfW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
    if (Theme::GoldOutlineButton("+ Spawn Humanoid", ImVec2(halfW, 26), false)) {
        actions.spawnHumanoidActor = true;
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (Theme::GoldOutlineButton("+ Spawn Lifeform", ImVec2(halfW, 26), false)) {
        actions.spawnQuadrupedActor = true;
    }

    ImGui::Spacing();
    ImGui::Checkbox("Show 3D Skeleton Bones in Viewport (Click Joint to Edit)", &showSkeletonOverlay);

    // Live Telemetry Box
    ImGui::Spacing();
    ImGui::BeginChild("SkelTelemetryBox", ImVec2(0, 86), true);
    ImGui::TextColored(C::GoldPrimary, "LIVE RIG & CONTACT TELEMETRY");
    ImGui::Text("Rigs: %u  |  Bones: %u  |  Solver Tick: %.3f ms", tel.activeRigs, tel.totalBones, tel.lastTickMs);
    ImGui::TextColored(ImVec4(0.28f, 0.90f, 0.58f, 1.0f),
        "Footsteps (%u): Stone %u | Grass %u | Water %u | Wood %u",
        tel.totalFootsteps, tel.stepsStone, tel.stepsGrass, tel.stepsWater, tel.stepsWood);
    ImGui::TextColored(ImVec4(0.35f, 0.82f, 1.00f, 1.0f),
        "SpringBones (Wind): %u  |  Max Sway: %.1f deg",
        tel.activeSpringBones, tel.maxSpringAngleDeg);
    ImGui::EndChild();

    ImGui::Spacing();
    ImGui::Separator();

    // Find active rig root (either selected actor, its parent, or first rigged actor in scene)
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

    if (activeRootIdx < 0) {
        ImGui::Spacing();
        ImGui::TextWrapped("No active Humanoid/Lifeform rig in scene yet. Spawn one above or enable Skeleton Root on any actor in the Inspector.");
        ImGui::End();
        return actions;
    }

    auto& root = gameObjects[activeRootIdx];
    auto& skel = root.skeleton;

    ImGui::TextColored(C::GoldPrimary, "ACTIVE ROOT: %s", root.name.c_str());

    // Archetype & Animation controls
    const char* archNames[] = { "None", "Humanoid (23 Bones)", "Lifeform Quadruped (19)", "Lifeform Avian (15)" };
    int archVal = static_cast<int>(skel.archetype);
    if (ImGui::Combo("Archetype Tag", &archVal, archNames, 4)) {
        skel.archetype = static_cast<RigArchetype>(archVal);
        if (skel.archetype != RigArchetype::None) {
            Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(skel);
            actions.autoPartitionRootIdx = activeRootIdx;
        }
    }

    const char* animNames[] = { "Idle (Breathing)", "Walk Cycle", "Run Cycle", "Wave Hand" };
    int animVal = static_cast<int>(skel.animState);
    if (ImGui::Combo("Animation State", &animVal, animNames, 4)) {
        skel.animState = static_cast<SkeletonAnimState>(animVal);
    }

    if (ImGui::SliderFloat("Height (m)", &skel.heightMeters, 0.8f, 3.0f, "%.2f m")) {
        Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(skel);
        actions.autoPartitionRootIdx = activeRootIdx;
    }
    ImGui::Checkbox("Auto-Walk Patrol in Play Mode", &skel.autoWalk);
    if (skel.autoWalk) {
        ImGui::SliderFloat("Walk Speed (m/s)", &skel.moveSpeed, 0.4f, 5.0f, "%.2f");
    }
    ImGui::Checkbox("Show This Skeleton in 3D Viewport", &skel.showSkeletonInVP);

    ImGui::Spacing();
    if (Theme::GoldOutlineButton("Smart Root Auto-Partition Children", ImVec2(halfW, 25), false)) {
        actions.autoPartitionRootIdx = activeRootIdx;
    }
    ImGui::SameLine(0.0f, 6.0f);
    if (Theme::GoldOutlineButton("Build Articulated Limbs", ImVec2(halfW, 25), false)) {
        actions.buildArticulatedIdx = activeRootIdx;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(C::GoldPrimary, "SMART ROOT BONE PARTITION (%zu Bones)", skel.bones.size());
    ImGui::TextColored(C::TextMuted, "Click any bone here or in the 3D Viewport to toggle FootContact / SpringBone Wind:");

    ImGui::BeginChild("BonePartitionList", ImVec2(0, 175), true);
    for (int bi = 0; bi < static_cast<int>(skel.bones.size()); ++bi) {
        auto& b = skel.bones[bi];
        bool selected = (skel.selectedBoneIdx == bi);

        char rowLabel[128];
        snprintf(rowLabel, sizeof(rowLabel), "[%02d] %-12s | %-13s%s%s",
            bi, b.name.c_str(),
            Cogent::Animation::SkeletonSystem::BodyPartRoleName(b.role),
            b.hasFootContact ? " [FOOT SFX]" : "",
            b.hasSpringBone  ? " [WIND]" : "");

        if (b.hasFootContact) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.32f, 0.94f, 0.62f, 1.0f));
        else if (b.hasSpringBone) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.40f, 0.85f, 1.00f, 1.0f));
        else ImGui::PushStyleColor(ImGuiCol_Text, C::TextPrimary);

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

    // Selected Bone Quick Component Attacher!
    if (skel.selectedBoneIdx >= 0 && skel.selectedBoneIdx < static_cast<int>(skel.bones.size())) {
        auto& sb = skel.bones[skel.selectedBoneIdx];
        ImGui::Spacing();
        ImGui::TextColored(C::GoldPrimary, "SELECTED BONE: %s (%s)",
            sb.name.c_str(), Cogent::Animation::SkeletonSystem::BodyPartRoleName(sb.role));

        GameObject* boundChild = nullptr;
        if (sb.boundActorId >= 0) {
            for (auto& o : gameObjects) {
                if (o.id == sb.boundActorId) { boundChild = &o; break; }
            }
        }

        if (ImGui::Checkbox("Attach FootContact Sound Detector (Ground/Grass/Water/Wood)", &sb.hasFootContact)) {
            if (boundChild) boundChild->footContact.enabled = sb.hasFootContact;
        }
        if (ImGui::Checkbox("Attach SpringBone Hair/Cloth Wind Physics", &sb.hasSpringBone)) {
            if (boundChild) {
                boundChild->springBone.enabled = sb.hasSpringBone;
                boundChild->wind.enabled = sb.hasSpringBone;
                boundChild->wind.materialType = (sb.role == BodyPartRole::Hair) ? WindMaterialType::Hair : WindMaterialType::Cloth;
            }
        }
        if (boundChild && boundChild->springBone.enabled) {
            ImGui::SliderFloat("Wind Coupling", &boundChild->springBone.windInfluence, 0.1f, 3.0f, "%.2f");
            ImGui::SliderFloat("Spring Stiffness", &boundChild->springBone.stiffness, 5.0f, 60.0f, "%.1f");
        }
    }

    ImGui::End();
    return actions;
}

} // namespace Cogent::Editor::UI
