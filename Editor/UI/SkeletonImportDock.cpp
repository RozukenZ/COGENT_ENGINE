#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SkeletonImportDock.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/GeodesicVoxelBinder.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

namespace {

std::string LowerStr(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

struct PreviewBone {
    std::string name;
    int parentIdx = -1;
    glm::vec3 pos{ 0.0f };
    bool footContact = false;
    bool springBone  = false;
    int depth = 0;
    BonePhysicsTag physicsTag = BonePhysicsTag::None; // [FIX-44]
};

// [FIX-44] Distinct per-tag colors for Hierarchy & Viewport Gizmos (Cyan=Hair, Magenta=Cloth/Skirt, Gold=Ribbon, Green=Collider)
ImVec4 PhysicsTagColor(BonePhysicsTag tag, const ImVec4& fallback) {
    switch (tag) {
        case BonePhysicsTag::Hair:     return C::Hex(0x38BDF8); // Cyan
        case BonePhysicsTag::Cloth:    return C::Hex(0xE879F9); // Magenta
        case BonePhysicsTag::Skirt:    return C::Hex(0xEC4899); // Pink-Magenta
        case BonePhysicsTag::Ribbon:   return C::Hex(0xFACC15); // Bright Gold
        case BonePhysicsTag::SoftBody:  return C::Hex(0xFB923C); // Coral Orange (Chest/Bust)
        case BonePhysicsTag::Collider:  return C::Hex(0x22C55E); // Emerald Green
        case BonePhysicsTag::SoftThigh: return C::Hex(0xF43F5E); // Rose Pink (Thigh/Hip)
        default:                       return fallback;
    }
}

void BuildPreviewSkeleton(int presetIdx, bool stress150, std::vector<PreviewBone>& out) {
    out.clear();
    if (presetIdx == 0) {
        // Humanoid Reference Skeleton (Z-Up)
        out.push_back({ "Root",         -1, {  0.00f,  0.00f, 0.00f }, false, false, 0 });
        out.push_back({ "Pelvis",        0, {  0.00f,  0.00f, 0.94f }, false, false, 1 });
        out.push_back({ "Spine_01",      1, {  0.00f,  0.00f, 1.12f }, false, false, 2 });
        out.push_back({ "Spine_02",      2, {  0.00f,  0.00f, 1.32f }, false, false, 3 });
        out.push_back({ "Neck",          3, {  0.00f,  0.00f, 1.48f }, false, false, 4 });
        out.push_back({ "Head",          4, {  0.00f,  0.00f, 1.66f }, false, false, 5 });
        out.push_back({ "Hair_Back",     5, {  0.00f, -0.14f, 1.60f }, false, true,  6 });
        out.push_back({ "L_Clavicle",    3, { -0.10f,  0.00f, 1.42f }, false, false, 4 });
        out.push_back({ "L_UpperArm",    7, { -0.24f,  0.00f, 1.38f }, false, false, 5 });
        out.push_back({ "L_Forearm",     8, { -0.48f,  0.00f, 1.18f }, false, false, 6 });
        out.push_back({ "L_Hand",        9, { -0.68f,  0.00f, 1.00f }, false, false, 7 });
        out.push_back({ "R_Clavicle",    3, {  0.10f,  0.00f, 1.42f }, false, false, 4 });
        out.push_back({ "R_UpperArm",   11, {  0.24f,  0.00f, 1.38f }, false, false, 5 });
        out.push_back({ "R_Forearm",    12, {  0.48f,  0.00f, 1.18f }, false, false, 6 });
        out.push_back({ "R_Hand",       13, {  0.68f,  0.00f, 1.00f }, false, false, 7 });
        out.push_back({ "L_Thigh",       1, { -0.11f,  0.00f, 0.88f }, false, false, 2 });
        out.push_back({ "L_Calf",       15, { -0.13f,  0.02f, 0.48f }, false, false, 3 });
        out.push_back({ "L_Foot",       16, { -0.14f,  0.05f, 0.06f }, true,  false, 4 });
        out.push_back({ "R_Thigh",       1, {  0.11f,  0.00f, 0.88f }, false, false, 2 });
        out.push_back({ "R_Calf",       18, {  0.13f,  0.02f, 0.48f }, false, false, 3 });
        out.push_back({ "R_Foot",       19, {  0.14f,  0.05f, 0.06f }, true,  false, 4 });
        out.push_back({ "Cape_Mid",      3, {  0.00f, -0.16f, 1.05f }, false, true,  4 });
        out.push_back({ "Cape_Tip",     21, {  0.00f, -0.24f, 0.62f }, false, true,  5 });
    } else if (presetIdx == 1) {
        // Quadruped Lifeform Skeleton
        out.push_back({ "Root",         -1, {  0.00f,  0.00f, 0.00f }, false, false, 0 });
        out.push_back({ "Pelvis",        0, {  0.00f, -0.45f, 0.78f }, false, false, 1 });
        out.push_back({ "Spine_Mid",     1, {  0.00f,  0.00f, 0.82f }, false, false, 2 });
        out.push_back({ "Chest",         2, {  0.00f,  0.42f, 0.84f }, false, false, 3 });
        out.push_back({ "Neck",          3, {  0.00f,  0.65f, 1.02f }, false, false, 4 });
        out.push_back({ "Head",          4, {  0.00f,  0.84f, 1.10f }, false, false, 5 });
        out.push_back({ "Tail_01",       1, {  0.00f, -0.72f, 0.80f }, false, true,  2 });
        out.push_back({ "Tail_02",       6, {  0.00f, -1.02f, 0.72f }, false, true,  3 });
        out.push_back({ "FL_Leg",        3, { -0.22f,  0.38f, 0.44f }, false, false, 4 });
        out.push_back({ "FL_Paw",        8, { -0.22f,  0.40f, 0.05f }, true,  false, 5 });
        out.push_back({ "FR_Leg",        3, {  0.22f,  0.38f, 0.44f }, false, false, 4 });
        out.push_back({ "FR_Paw",       10, {  0.22f,  0.40f, 0.05f }, true,  false, 5 });
        out.push_back({ "BL_Leg",        1, { -0.22f, -0.42f, 0.44f }, false, false, 2 });
        out.push_back({ "BL_Paw",       12, { -0.22f, -0.45f, 0.05f }, true,  false, 3 });
        out.push_back({ "BR_Leg",        1, {  0.22f, -0.42f, 0.44f }, false, false, 2 });
        out.push_back({ "BR_Paw",       14, {  0.22f, -0.45f, 0.05f }, true,  false, 3 });
    } else {
        // Mechanical Walker / Exosuit Rig
        out.push_back({ "Chassis_Root", -1, {  0.00f,  0.00f, 0.00f }, false, false, 0 });
        out.push_back({ "Core_Turbine",  0, {  0.00f,  0.00f, 1.08f }, false, false, 1 });
        out.push_back({ "Sensor_Turret", 1, {  0.00f,  0.08f, 1.56f }, false, false, 2 });
        out.push_back({ "L_Arm_Mount",   1, { -0.42f,  0.00f, 1.30f }, false, false, 2 });
        out.push_back({ "L_Cannon",      3, { -0.66f,  0.26f, 1.12f }, false, false, 3 });
        out.push_back({ "R_Arm_Mount",   1, {  0.42f,  0.00f, 1.30f }, false, false, 2 });
        out.push_back({ "R_Cannon",      5, {  0.66f,  0.26f, 1.12f }, false, false, 3 });
        out.push_back({ "L_Hydraulic",   1, { -0.26f, -0.08f, 0.56f }, false, false, 2 });
        out.push_back({ "L_MechFoot",    7, { -0.28f,  0.08f, 0.06f }, true,  false, 3 });
        out.push_back({ "R_Hydraulic",   1, {  0.26f, -0.08f, 0.56f }, false, false, 2 });
        out.push_back({ "R_MechFoot",    9, {  0.28f,  0.08f, 0.06f }, true,  false, 3 });
    }

    if (stress150) {
        int baseCnt = static_cast<int>(out.size());
        for (int i = baseCnt; i < 156; ++i) {
            int par = (i % 2 == 0) ? std::min(10, baseCnt - 1) : std::min(14, baseCnt - 1);
            float ang = static_cast<float>(i) * 0.35f;
            char bn[32];
            snprintf(bn, sizeof(bn), "SubJoint_%03d", i);
            glm::vec3 off(std::cos(ang) * 0.08f, std::sin(ang) * 0.08f, -0.02f * static_cast<float>(i % 5));
            out.push_back({ bn, par, out[par].pos + off, false, (i % 11 == 0), 6 });
        }
    }
}

bool ProjectPoint3D(const glm::vec3& worldPt, const glm::mat4& vpMat, const ImVec2& rMin, const ImVec2& rSz, ImVec2& outScreen) {
    glm::vec4 clip = vpMat * glm::vec4(worldPt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    outScreen.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    outScreen.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    return true;
}

} // anonymous namespace

void SkeletonImportDock::StopPreview(std::vector<GameObject>& gameObjects) {
    m_previewPlaying   = false;
    m_previewPoseDirty = false;
    m_previewTime      = 0.0f;
    m_lastRetargetStats = {};
    m_previewSkinMatrices.clear();
    m_previewBoneLocalPos.clear();
    m_hasIsolatedPose = false;
    if (m_previewAppliedToScene) {
        if (m_previewActorIdx >= 0 && m_previewActorIdx < static_cast<int>(gameObjects.size()) &&
            gameObjects[m_previewActorIdx].skeleton.enabled) {
            Cogent::Animation::SkeletonSystem::ResetToBindPose(gameObjects[m_previewActorIdx]);
        } else {
            for (auto& obj : gameObjects) {
                if (obj.skeleton.enabled) Cogent::Animation::SkeletonSystem::ResetToBindPose(obj);
            }
        }
        m_previewAppliedToScene = false;
    }
    m_previewActorIdx = -1;
}

void SkeletonImportDock::SelectClipForPreview(int clipIdx, float startTime, std::vector<GameObject>* gameObjectsToReset) {
    /* [OLD CODE - Fix-48 only cleared m_previewPlaying without wiping m_previewSkinMatrices/m_hasIsolatedPose or resetting actor to T-Pose!]
    m_previewClipIdx   = clipIdx;
    m_previewTime      = startTime;
    m_previewPlaying   = false;
    m_previewPoseDirty = false;
    */
    // [FIX-102] Importing/adding a new animation while playing IMMEDIATELY stops playback & resets cleanly to T-Pose / Bind Pose!
    if (gameObjectsToReset) {
        StopPreview(*gameObjectsToReset);
        for (auto& obj : *gameObjectsToReset) {
            if (obj.skeleton.enabled) Cogent::Animation::SkeletonSystem::ResetToBindPose(obj);
        }
    } else {
        m_previewPlaying   = false;
        m_previewPoseDirty = false;
        m_lastRetargetStats = {};
        m_previewSkinMatrices.clear();
        m_previewBoneLocalPos.clear();
        m_hasIsolatedPose = false;
    }
    m_previewClipIdx = clipIdx;
    m_previewTime    = startTime;
}

void SkeletonImportDock::StartPreview() {
    if (m_previewClipIdx >= 0) {
        m_previewPlaying   = true;
        m_previewPoseDirty = true;
    }
}

void SkeletonImportDock::EnforceEditModeIsolation(bool isGamePlaying, std::vector<GameObject>& gameObjects) {
    m_studioVisibleLastFrame = m_studioVisibleThisFrame;
    if (isGamePlaying) {
        // Yield cleanly to Play Mode Animator / Behavior Tree / Timeline without resetting Play Mode pose
        m_previewPlaying        = false;
        m_previewPoseDirty      = false;
        m_previewAppliedToScene = false;
        m_previewSkinMatrices.clear();
    } else if (!m_studioVisibleThisFrame && (m_previewPlaying || m_previewAppliedToScene)) {
        // [FIX-48] User left Skeleton & Animation Studio (back to 3D Viewport or closed tab) ->
        // immediately stop Studio preview and restore clean Bind Pose so Edit Mode stays 100% calm!
        StopPreview(gameObjects);
    }
    m_studioVisibleThisFrame = false;
}

void SkeletonImportDock::TickDirectPreview(
    float deltaTime,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    Cogent::Animation::AnimationController* animController)
{
    if (!animController) return;
    // [FIX-48] Never tick preview unless Skeleton & Animation Studio is visibly active this frame!
    if (!m_studioVisibleThisFrame) return;
    int curFrame = ImGui::GetFrameCount();
    if (m_lastTickedFrame == curFrame && !m_previewPoseDirty) return;

    auto& clips = animController->getClips();
    if (m_previewClipIdx < 0 || m_previewClipIdx >= static_cast<int>(clips.size())) {
        m_previewPlaying   = false;
        m_previewPoseDirty = false;
        return;
    }
    const auto& clip = clips[m_previewClipIdx];
    if (!clip.hasBoneTracks()) {
        m_previewPoseDirty = false;
        return;
    }

    int activeRootIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].skeleton.enabled) {
        activeRootIdx = selectedObjectIndex;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled) { activeRootIdx = i; break; }
        }
    }
    if (activeRootIdx < 0) return;

    // [FIX-48] If target actor changed while previewing, cleanly reset previous actor back to Bind Pose
    if (m_previewAppliedToScene && m_previewActorIdx >= 0 && m_previewActorIdx != activeRootIdx &&
        m_previewActorIdx < static_cast<int>(gameObjects.size()) && gameObjects[m_previewActorIdx].skeleton.enabled) {
        Cogent::Animation::SkeletonSystem::ResetToBindPose(gameObjects[m_previewActorIdx]);
    }
    m_previewActorIdx = activeRootIdx;

    const float tStart = clip.getEffectiveStart();
    const float tEnd   = clip.getEffectiveEnd();
    const float tSpan  = std::max(0.05f, tEnd - tStart);

    if (m_previewPlaying && m_lastTickedFrame != curFrame) {
        m_previewTime += std::max(0.0f, deltaTime) * std::clamp(m_previewSpeed, 0.1f, 2.0f);
        if (m_previewTime > tEnd) {
            if (m_previewLoop) {
                m_previewTime = tStart + std::fmod(m_previewTime - tStart, tSpan);
            } else {
                m_previewTime = tEnd;
                m_previewPlaying = false;
            }
        }
    }
    m_lastTickedFrame = curFrame;

    if (m_previewPlaying || m_previewPoseDirty) {
        m_previewTime = std::clamp(m_previewTime, tStart, tEnd);
        const auto& srcActor = gameObjects[activeRootIdx];
        const bool needReinit = (m_studioPreviewActorId != srcActor.id) ||
                                (m_studioPreviewActor.skeleton.bones.size() != srcActor.skeleton.bones.size());
        if (needReinit) {
            m_studioPreviewActor = srcActor;
            m_studioPreviewActor.model = glm::mat4(1.0f);
            m_studioPreviewActorId = srcActor.id;
            m_studioSimTime = 0.0f;
            bool anyTagged = false;
            for (const auto& b : m_studioPreviewActor.skeleton.bones) {
                if (b.physicsTag != BonePhysicsTag::None) { anyTagged = true; break; }
            }
            if (!anyTagged) {
                Cogent::Animation::SkeletonSystem::AutoTagPhysicsBones(m_studioPreviewActor.skeleton);
            }
            Cogent::Animation::SkeletonSystem::ResetBonePhysicsState(m_studioPreviewActor);
        } else {
            // Sync user-edited physics parameters/tags from scene actor while preserving live Verlet state!
            m_studioPreviewActor.skeleton.enableBonePhysics     = srcActor.skeleton.enableBonePhysics;
            m_studioPreviewActor.skeleton.physicsFeelPreset     = srcActor.skeleton.physicsFeelPreset;
            m_studioPreviewActor.skeleton.physicsIntensity      = srcActor.skeleton.physicsIntensity;
            m_studioPreviewActor.skeleton.enableChestSoftTissue = srcActor.skeleton.enableChestSoftTissue;
            m_studioPreviewActor.skeleton.enableThighSoftTissue = srcActor.skeleton.enableThighSoftTissue;
            m_studioPreviewActor.skeleton.softTissueSoftness    = srcActor.skeleton.softTissueSoftness;
            m_studioPreviewActor.skeleton.softTissueDamping     = srcActor.skeleton.softTissueDamping;
            m_studioPreviewActor.skeleton.softTissueMaxTravelMm = srcActor.skeleton.softTissueMaxTravelMm;
            for (size_t bi = 0; bi < srcActor.skeleton.bones.size(); ++bi) {
                const auto& sb = srcActor.skeleton.bones[bi];
                auto& db       = m_studioPreviewActor.skeleton.bones[bi];
                db.physicsTag        = sb.physicsTag;
                db.physStiffness     = sb.physStiffness;
                db.physDamping       = sb.physDamping;
                db.physWindDrag      = sb.physWindDrag;
                db.physGravityWeight = sb.physGravityWeight;
                db.physColliderRad   = sb.physColliderRad;
            }
        }

        // [FIX-49 / FIX-112] Evaluate clip on persistent isolated actor (main 3D Viewport stays calm!)
        Cogent::Animation::SkeletonSystem::EvaluateBoneClip(
            m_studioPreviewActor, clip, m_previewTime, m_previewLockRoot, 1.0f, &m_lastRetargetStats);

        // [FIX-112] Always-Live 120 Hz Cosserat Hair & Coupled XPBD Cloth/Scarf Simulation during animation!
        if (m_previewPlaying && m_studioLiveBonePhysics && m_studioPreviewActor.skeleton.enableBonePhysics) {
            const float simDt = std::clamp(deltaTime, 0.001f, 0.05f);
            m_studioSimTime += simDt;
            Cogent::Animation::SkeletonSystem::StepSpringBoneXPBD(
                m_studioPreviewActor, simDt, nullptr, m_studioSimTime, &m_studioLastDeflectDeg);
        } else if (!m_previewPlaying) {
            m_studioLastDeflectDeg = 0.0f;
        }

        m_previewSkinMatrices = m_studioPreviewActor.skeleton.skinMatrices;
        m_previewBoneLocalPos.resize(m_studioPreviewActor.skeleton.bones.size());
        for (size_t bi = 0; bi < m_studioPreviewActor.skeleton.bones.size(); ++bi) {
            m_previewBoneLocalPos[bi] = glm::vec3(m_studioPreviewActor.skeleton.bones[bi].currentLocalMatrix[3]);
        }
        m_hasIsolatedPose  = true;
        m_previewPoseDirty = false;
    }
}

Cogent::Renderer::ModelPreviewRequest SkeletonImportDock::BuildPreviewRequest(
    const std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::vector<Model>& sceneMeshes) const
{
    Cogent::Renderer::ModelPreviewRequest req{};
    req.active = m_studioVisibleLastFrame;
    if (!req.active) return req;

    // Resolve single focus actor (prefer selected rigged/mesh actor, fallback to first rigged actor, else selected actor)
    int targetIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].meshID >= 0) {
        targetIdx = selectedObjectIndex;
    } else if (m_lastPreviewActorIdx >= 0 && m_lastPreviewActorIdx < static_cast<int>(gameObjects.size()) &&
               gameObjects[m_lastPreviewActorIdx].meshID >= 0) {
        targetIdx = m_lastPreviewActorIdx;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled && gameObjects[i].meshID >= 0) { targetIdx = i; break; }
        }
    }

    float zOff = 0.0f;
    if (targetIdx >= 0) {
        const auto& act = gameObjects[targetIdx];
        if (act.meshID >= 0 && act.meshID < static_cast<int>(sceneMeshes.size())) {
            zOff = -sceneMeshes[act.meshID].getLocalAabbMin().z;
        }
    }

    const float yawRad   = glm::radians(m_camYawDeg);
    const float pitchRad = glm::radians(m_camPitchDeg);
    const glm::vec3 camPos = m_studioTarget + glm::vec3(
        std::cos(pitchRad) * std::sin(yawRad) * m_camDistance,
        -std::cos(pitchRad) * std::cos(yawRad) * m_camDistance,
        std::sin(pitchRad) * m_camDistance
    );
    glm::mat4 view = glm::lookAt(camPos, m_studioTarget, glm::vec3(0.0f, 0.0f, 1.0f));
    glm::mat4 proj = glm::perspective(glm::radians(40.0f), 1.0f, 0.05f, 60.0f);
    proj[1][1] *= -1.0f; // Vulkan NDC Y-down

    req.actorIndex    = targetIdx;
    req.showMesh      = m_showMeshOverlay;
    req.showFloorGrid = m_studioShowGrid;
    req.shadeMode     = m_studioShadeMode;
    req.cameraPos     = camPos;
    req.viewMatrix    = view;
    req.projMatrix    = proj;
    req.modelZOffset  = zOff;
    req.useSkinning   = (m_hasIsolatedPose && !m_previewSkinMatrices.empty() && targetIdx == m_previewActorIdx);
    req.skinMatrices  = req.useSkinning ? &m_previewSkinMatrices : nullptr;
    return req;
}

SkeletonPanelActions SkeletonImportDock::RenderImGui(
    bool* pOpen,
    Cogent::Animation::SkeletonSystem& skeletonSystem,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    Cogent::Resources::AssetRegistry* assetRegistry,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    int* skeletonViewMode,
    bool embedded,
    VkDescriptorSet sceneTexture,
    Camera* camera,
    ImVec2 sceneViewportSize,
    bool* showGrid,
    int* viewportShadingMode,
    Cogent::Animation::AnimationController* animController,
    float deltaTime,
    VkDescriptorSet isolatedPreviewTexture,
    const std::vector<Model>* sceneMeshes)
{
    SkeletonPanelActions actions{};
    if (!embedded && (!pOpen || !*pOpen)) return actions;

    // [FIX-32] Sync dock preview flags from unified 3-mode Viewport skeleton toggle (0=Model Only, 1=Model+Bones, 2=Bones Only)
    if (skeletonViewMode) {
        m_showMeshOverlay  = (*skeletonViewMode != 2);
        m_showBonesOverlay = (*skeletonViewMode != 0);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##SkelImportEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Model Import & Skeleton Inspector", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return actions;
    }

    // [FIX-48] Mark Studio visibly active THIS frame ONLY after Begin/BeginChild succeeded (not collapsed/hidden!)
    m_studioVisibleThisFrame = true;
    // [FIX-42 / FIX-48] Evaluate direct rig preview ONLY while Studio is visibly open & user explicitly clicked Play/Scrub!
    TickDirectPreview(deltaTime, gameObjects, selectedObjectIndex, animController);

    // Resolve active rigged actor in scene if available
    int activeRootIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].skeleton.enabled) {
        activeRootIdx = selectedObjectIndex;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled) { activeRootIdx = i; break; }
        }
    }

    // Build bone list from active scene rig OR preview preset
    std::vector<PreviewBone> bones;
    if (activeRootIdx >= 0 && !gameObjects[activeRootIdx].skeleton.bones.empty() && !m_stress150Bones) {
        const auto& skel = gameObjects[activeRootIdx].skeleton;
        glm::vec3 rootOrigin = glm::vec3(gameObjects[activeRootIdx].model[3]);
        bones.reserve(skel.bones.size());
        for (size_t i = 0; i < skel.bones.size(); ++i) {
            const auto& b = skel.bones[i];
            int d = 0;
            int p = b.parentBoneIndex;
            while (p >= 0 && d < 12) { d++; p = (p < static_cast<int>(skel.bones.size())) ? skel.bones[p].parentBoneIndex : -1; }
            bones.push_back({ b.name, b.parentBoneIndex, b.worldPos - rootOrigin, b.hasFootContact, b.hasSpringBone, d, b.physicsTag });
        }
        m_selectedBoneIdx = std::clamp(skel.selectedBoneIdx >= 0 ? skel.selectedBoneIdx : m_selectedBoneIdx,
                                       0, static_cast<int>(bones.size()) - 1);
    } else {
        BuildPreviewSkeleton(m_presetIdx, m_stress150Bones, bones);
        m_selectedBoneIdx = std::clamp(m_selectedBoneIdx, 0, std::max(0, static_cast<int>(bones.size()) - 1));
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;
    const float leftW  = (totalW > 680.0f) ? std::clamp(totalW * 0.22f, 195.0f, 250.0f) : 0.0f;
    const float rightW = (totalW > 520.0f) ? std::clamp(totalW * 0.26f, 240.0f, 300.0f) : std::max(200.0f, totalW * 0.45f);
    const float midW   = std::max(140.0f, totalW - leftW - rightW);

    // =========================================================================
    // 1. LEFT PANE: SKELETON HIERARCHY (Ref #9 — Eye/Lock + Gold Selection)
    // =========================================================================
    if (leftW > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##SkelImpLeft", ImVec2(leftW, totalH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Skeleton Hierarchy");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Dummy(ImVec2(0.0f, 3.0f));

            float availX = ImGui::GetContentRegionAvail().x;
            ImGui::SetNextItemWidth(std::max(60.0f, availX - 30.0f));
            ImGui::InputTextWithHint("##BoneSearch", "Search bones...", m_boneSearch, sizeof(m_boneSearch));
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton(UI::Icons::Filter, ImVec2(26.0f, 22.0f), m_boneFilterMode != 0)) {
                m_boneFilterMode = (m_boneFilterMode + 1) % 3;
            }
            if (ImGui::IsItemHovered()) {
                const char* fNames[] = { "Filter: All Bones", "Filter: FootContact", "Filter: SpringBone" };
                ImGui::SetTooltip("%s (Click to cycle)", fNames[m_boneFilterMode]);
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::Separator();

            // [FIX-51] Drop target banner to quickly Unparent any dragged bone (make Root)
            if (activeRootIdx >= 0 && !m_stress150Bones) {
                const ImGuiPayload* dragPay = ImGui::GetDragDropPayload();
                const bool draggingBone = (dragPay && dragPay->IsDataType("COGENT_STUDIO_BONE"));
                ImGui::PushStyleColor(ImGuiCol_Button, draggingBone ? C::GoldSubtle : C::SurfaceL2);
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C::GoldSubtle);
                ImGui::PushStyleColor(ImGuiCol_Text, draggingBone ? C::GoldHover : C::TextMuted);
                ImGui::Button("Drop Bone Here to Unparent (Root)##StudioUnparentDrop", ImVec2(-FLT_MIN, 20.0f));
                ImGui::PopStyleColor(3);
                if (ImGui::BeginDragDropTarget()) {
                    if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload("COGENT_STUDIO_BONE")) {
                        int dragBoneIdx = *static_cast<const int*>(pay->Data);
                        auto& rootObj = gameObjects[activeRootIdx];
                        if (dragBoneIdx >= 0 && dragBoneIdx < static_cast<int>(rootObj.skeleton.bones.size())) {
                            std::string bName = rootObj.skeleton.bones[dragBoneIdx].name;
                            if (Cogent::Animation::SkeletonSystem::UnparentBone(rootObj.skeleton, dragBoneIdx)) {
                                if (onToast) onToast("Bone Unparented", "Made '" + bName + "' a Root bone (world pose preserved)", 0);
                            } else if (onToast) {
                                onToast("Unparent Skipped", "'" + bName + "' is already a Root bone", 2);
                            }
                        }
                    }
                    ImGui::EndDragDropTarget();
                }
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
            }

            std::string q = LowerStr(m_boneSearch);
            ImGui::BeginChild("##BoneTreeScroll", ImVec2(0.0f, 0.0f), false);
            for (int i = 0; i < static_cast<int>(bones.size()); ++i) {
                const auto& b = bones[i];
                if (m_boneFilterMode == 1 && !b.footContact) continue;
                if (m_boneFilterMode == 2 && !b.springBone)  continue;
                if (!q.empty() && LowerStr(b.name).find(q) == std::string::npos) continue;

                ImGui::PushID(i);
                bool sel = (i == m_selectedBoneIdx);
                ImVec2 rowMin = ImGui::GetCursorScreenPos();
                float rowW = ImGui::GetContentRegionAvail().x;
                float rowH = 24.0f;
                ImVec2 rowMax(rowMin.x + rowW, rowMin.y + rowH);
                ImDrawList* dl = ImGui::GetWindowDrawList();
                bool rowHovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(rowMin, rowMax, true);

                // [FIX-37] Full-row seamless gold selection & neutral hover (zero grey inner box!)
                if (sel) {
                    dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::GoldSubtle), 3.0f);
                    dl->AddRect(rowMin, rowMax, C::ToU32(C::GoldPrimary), 3.0f, 0, 1.0f);
                } else if (rowHovered) {
                    dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::HoverNeutral), 3.0f);
                }

                float ind = std::min(56.0f, static_cast<float>(b.depth) * 10.0f);
                ImGui::SetCursorScreenPos(ImVec2(rowMin.x + 6.0f + ind, rowMin.y + 3.0f));

                ImVec4 txtCol = sel ? C::GoldHover
                              : (b.physicsTag != BonePhysicsTag::None ? PhysicsTagColor(b.physicsTag, C::TextPrimary)
                              : (b.footContact ? C::Success
                              : (b.springBone  ? C::InfoCyan : C::TextPrimary)));
                /* [OLD CODE - Missing transparent ImGuiCol_Header override caused ugly dark grey box inside gold highlight]
                ImGui::PushStyleColor(ImGuiCol_Text, txtCol);
                if (ImGui::Selectable((std::string(UI::Icons::Pin) + " " + b.name + "##BN").c_str(), sel, 0, ImVec2(std::max(40.0f, rowW - ind - 52.0f), rowH - 4.0f))) {
                ...
                ImGui::PopStyleColor();
                */
                ImGui::PushStyleColor(ImGuiCol_Text, txtCol);
                ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_HeaderHovered, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
                float labelW = std::max(40.0f, rowW - ind - 52.0f);
                ImGui::PushClipRect(ImVec2(rowMin.x + 4.0f + ind, rowMin.y), ImVec2(rowMax.x - 45.0f, rowMax.y), true);
                if (ImGui::Selectable((std::string(UI::Icons::Pin) + " " + b.name + "##BN").c_str(), sel, 0, ImVec2(labelW, rowH - 4.0f))) {
                    m_selectedBoneIdx = i;
                    if (activeRootIdx >= 0 && i < static_cast<int>(gameObjects[activeRootIdx].skeleton.bones.size())) {
                        gameObjects[activeRootIdx].skeleton.selectedBoneIdx = i;
                    }
                }
                // [FIX-51] Bone Drag-and-Drop Reparent & RMB Unparent inside Studio Skeleton Hierarchy
                if (activeRootIdx >= 0 && !m_stress150Bones && i < static_cast<int>(gameObjects[activeRootIdx].skeleton.bones.size())) {
                    if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                        ImGui::SetDragDropPayload("COGENT_STUDIO_BONE", &i, sizeof(int));
                        ImGui::TextColored(C::GoldHover, "Reparent Bone: %s", b.name.c_str());
                        ImGui::EndDragDropSource();
                    }
                    if (ImGui::BeginDragDropTarget()) {
                        if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload("COGENT_STUDIO_BONE")) {
                            int dragBoneIdx = *static_cast<const int*>(pay->Data);
                            auto& rootObj = gameObjects[activeRootIdx];
                            if (dragBoneIdx >= 0 && dragBoneIdx < static_cast<int>(rootObj.skeleton.bones.size())) {
                                std::string childName = rootObj.skeleton.bones[dragBoneIdx].name;
                                if (Cogent::Animation::SkeletonSystem::ReparentBone(rootObj.skeleton, dragBoneIdx, i)) {
                                    if (onToast) onToast("Bone Reparented", "Attached '" + childName + "' -> '" + b.name + "'", 0);
                                } else if (onToast) {
                                    onToast("Reparent Blocked", "Cannot parent '" + childName + "' under itself or a descendant", 2);
                                }
                            }
                        }
                        ImGui::EndDragDropTarget();
                    }
                    if (ImGui::BeginPopupContextItem("##StudioBoneCtx")) {
                        ImGui::TextColored(C::GoldHover, "Bone: %s", b.name.c_str());
                        ImGui::Separator();
                        bool isRootBone = (b.parentIdx < 0);
                        if (ImGui::MenuItem("Unparent Bone (Make Root)", nullptr, false, !isRootBone)) {
                            auto& rootObj = gameObjects[activeRootIdx];
                            if (Cogent::Animation::SkeletonSystem::UnparentBone(rootObj.skeleton, i)) {
                                if (onToast) onToast("Bone Unparented", "Made '" + b.name + "' a Root bone", 0);
                            }
                        }
                        ImGui::EndPopup();
                    }
                }
                ImGui::PopClipRect();
                ImGui::PopStyleColor(4);

                // Inline Eye (Visibility) & Lock buttons (Ref #9!)
                int maskIdx = i % 256;
                ImGui::SetCursorScreenPos(ImVec2(rowMax.x - 42.0f, rowMin.y + 2.0f));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C::HoverNeutral);
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Text, m_boneHidden[maskIdx] ? C::TextMuted : C::TextSecondary);
                if (ImGui::Button(UI::Icons::Eye, ImVec2(19.0f, 20.0f))) m_boneHidden[maskIdx] = !m_boneHidden[maskIdx];
                ImGui::PopStyleColor();
                ImGui::SameLine(0.0f, 1.0f);
                ImGui::PushStyleColor(ImGuiCol_Text, m_boneLocked[maskIdx] ? C::GoldPrimary : C::TextMuted);
                if (ImGui::Button(m_boneLocked[maskIdx] ? UI::Icons::Lock : UI::Icons::Unlock, ImVec2(19.0f, 20.0f))) {
                    m_boneLocked[maskIdx] = !m_boneLocked[maskIdx];
                }
                ImGui::PopStyleColor(4);

                ImGui::SetCursorScreenPos(ImVec2(rowMin.x, rowMax.y + 1.0f));
                ImGui::Dummy(ImVec2(1.0f, 0.0f));
                ImGui::PopID();
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    }

    // =========================================================================
    // 2. CENTER PANE: LIVE 3D VULKAN MODEL + SKELETON PREVIEW VIEWPORT (Fix-39!)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SkelImpViewport", ImVec2(midW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 vMin = ImGui::GetCursorScreenPos();
        ImVec2 vSz  = ImGui::GetContentRegionAvail();
        vSz.x = std::max(80.0f, vSz.x);
        vSz.y = std::max(80.0f, vSz.y);
        ImVec2 vMax(vMin.x + vSz.x, vMin.y + vSz.y);

        dl->PushClipRect(vMin, vMax, true);
        dl->AddRectFilledMultiColor(vMin, vMax,
            C::ToU32(C::Hex(0x111318)), C::ToU32(C::Hex(0x111318)),
            C::ToU32(C::BgCanvas), C::ToU32(C::BgCanvas));

        // [FIX-49] Prefer Dedicated Isolated 3D Model Preview Stage (ONLY renders 1 selected model, zero main-scene clutter!)
        const bool useIsolatedStage = (isolatedPreviewTexture != VK_NULL_HANDLE);
        const bool useLiveVulkan3D  = useIsolatedStage || (sceneTexture != VK_NULL_HANDLE && camera != nullptr);
        const float toolbarW = 226.0f;
        ImVec2 tbMin(vMax.x - toolbarW - 8.0f, vMin.y + 8.0f);
        ImVec2 tbMax(vMax.x - 8.0f, vMin.y + 34.0f);
        ImGuiIO& io = ImGui::GetIO();
        bool overToolbar = (io.MousePos.x >= tbMin.x && io.MousePos.x <= tbMax.x &&
                            io.MousePos.y >= tbMin.y && io.MousePos.y <= tbMax.y);
        bool vpHov = ImGui::IsWindowHovered() && !overToolbar;

        // Resolve single isolated target model & auto-frame Studio camera on selection change
        glm::vec3 actorFocus(0.0f, 0.0f, 0.92f);
        int focusActorIdx = -1;
        if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
            gameObjects[selectedObjectIndex].meshID >= 0) {
            focusActorIdx = selectedObjectIndex;
        } else if (activeRootIdx >= 0 && gameObjects[activeRootIdx].meshID >= 0) {
            focusActorIdx = activeRootIdx;
        } else if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size())) {
            focusActorIdx = selectedObjectIndex;
        }
        m_lastPreviewActorIdx = focusActorIdx;

        float modelZOffset = 0.0f;
        float modelHeight  = 1.80f;
        if (focusActorIdx >= 0) {
            const auto& fo = gameObjects[focusActorIdx];
            if (!fo.name.empty()) m_inspectedAssetName = fo.name;
            if (sceneMeshes && fo.meshID >= 0 && fo.meshID < static_cast<int>(sceneMeshes->size())) {
                glm::vec3 bMin = (*sceneMeshes)[fo.meshID].getLocalAabbMin();
                glm::vec3 bMax = (*sceneMeshes)[fo.meshID].getLocalAabbMax();
                modelZOffset = -bMin.z;
                modelHeight  = std::clamp(bMax.z - bMin.z, 0.35f, 6.0f);
            } else if (fo.skeleton.enabled) {
                modelHeight = std::clamp(fo.skeleton.heightMeters, 0.4f, 4.5f);
            }
            if (m_lastAutoFrameId != fo.id) {
                m_lastAutoFrameId = fo.id;
                m_studioTarget    = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
                m_camDistance     = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
                m_camYawDeg       = 0.0f;
                m_camPitchDeg     = 10.0f;
            }
            actorFocus = glm::vec3(fo.model[3]) + glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
        } else {
            m_inspectedAssetName = "No Model Selected";
        }
        m_lastModelZOffset = modelZOffset;

        glm::mat4 view(1.0f);
        glm::mat4 proj(1.0f);
        ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);

        if (useIsolatedStage) {
            // [FIX-49] Dedicated 768x768 Isolated Offscreen Studio Texture (1:1 aspect-preserving center crop!)
            float vpAspect = vSz.x / std::max(1.0f, vSz.y);
            if (1.0f > vpAspect) {
                uv0.x = 0.5f - vpAspect * 0.5f;
                uv1.x = 0.5f + vpAspect * 0.5f;
            } else if (vpAspect > 1.0f) {
                float keep = 1.0f / vpAspect;
                uv0.y = 0.5f - keep * 0.5f;
                uv1.y = 0.5f + keep * 0.5f;
            }
            dl->AddImage((ImTextureID)isolatedPreviewTexture, vMin, vMax, uv0, uv1);

            // Independent Studio Orbit (LMB/RMB), Pan (MMB), Zoom (Wheel), 'F' Frame — NEVER touches mainCamera!
            if (vpHov) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                    m_camYawDeg   -= io.MouseDelta.x * 0.45f;
                    m_camPitchDeg  = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.35f, -75.0f, 80.0f);
                }
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                    float yawRad = glm::radians(m_camYawDeg);
                    glm::vec3 rightDir(std::cos(yawRad), std::sin(yawRad), 0.0f);
                    float panScale = m_camDistance * 0.0022f;
                    m_studioTarget -= rightDir * (io.MouseDelta.x * panScale);
                    m_studioTarget.z += io.MouseDelta.y * panScale;
                }
                if (std::abs(io.MouseWheel) > 0.001f) {
                    m_camDistance = std::clamp(m_camDistance * std::pow(0.88f, io.MouseWheel), 0.45f, 18.0f);
                }
                if (ImGui::IsKeyPressed(ImGuiKey_F)) {
                    m_studioTarget = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
                    m_camDistance  = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
                    m_camYawDeg    = 0.0f;
                    m_camPitchDeg  = 10.0f;
                }
            }

            float yawRad   = glm::radians(m_camYawDeg);
            float pitchRad = glm::radians(m_camPitchDeg);
            glm::vec3 camPos = m_studioTarget + glm::vec3(
                std::cos(pitchRad) * std::sin(yawRad) * m_camDistance,
                -std::cos(pitchRad) * std::cos(yawRad) * m_camDistance,
                std::sin(pitchRad) * m_camDistance
            );
            view = glm::lookAt(camPos, m_studioTarget, glm::vec3(0.0f, 0.0f, 1.0f));
            proj = glm::perspective(glm::radians(40.0f), 1.0f, 0.05f, 60.0f);
            proj[1][1] *= -1.0f;
            glm::mat4 vpMat = proj * view;

            auto projectStudioPt = [&](const glm::vec3& sp, ImVec2& outScreen) -> bool {
                glm::vec4 clip = vpMat * glm::vec4(sp, 1.0f);
                if (clip.w <= 0.05f) return false;
                glm::vec3 ndc = glm::vec3(clip) / clip.w;
                float tx = ndc.x * 0.5f + 0.5f;
                float ty = ndc.y * 0.5f + 0.5f;
                float du = std::max(0.001f, uv1.x - uv0.x);
                float dv = std::max(0.001f, uv1.y - uv0.y);
                outScreen.x = vMin.x + ((tx - uv0.x) / du) * vSz.x;
                outScreen.y = vMin.y + ((ty - uv0.y) / dv) * vSz.y;
                return (outScreen.x >= vMin.x - 40.0f && outScreen.x <= vMax.x + 40.0f &&
                        outScreen.y >= vMin.y - 40.0f && outScreen.y <= vMax.y + 40.0f);
            };

            // Project 3D skeleton overlay directly onto the isolated Studio model (uses isolated animated pose when playing!)
            if (m_showBonesOverlay && activeRootIdx >= 0 && focusActorIdx == activeRootIdx) {
                const auto& liveBones = gameObjects[activeRootIdx].skeleton.bones;
                const bool useIsoBonePos = (m_hasIsolatedPose && m_previewActorIdx == activeRootIdx &&
                                            m_previewBoneLocalPos.size() == liveBones.size());
                auto getStudioBonePos = [&](int idx) -> glm::vec3 {
                    glm::vec3 bp = useIsoBonePos ? m_previewBoneLocalPos[idx]
                                                 : glm::vec3(liveBones[idx].bindWorldMatrix[3]);
                    return bp + glm::vec3(0.0f, 0.0f, modelZOffset);
                };

                for (int i = 0; i < static_cast<int>(liveBones.size()); ++i) {
                    if (m_boneHidden[i % 256]) continue;
                    ImVec2 pb;
                    if (!projectStudioPt(getStudioBonePos(i), pb)) continue;

                    int par = liveBones[i].parentBoneIndex;
                    if (par >= 0 && par < static_cast<int>(liveBones.size()) && !m_boneHidden[par % 256]) {
                        ImVec2 pa;
                        if (projectStudioPt(getStudioBonePos(par), pa)) {
                            bool isSelBone = (i == m_selectedBoneIdx || par == m_selectedBoneIdx);
                            ImVec2 dir(pb.x - pa.x, pb.y - pa.y);
                            float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
                            if (len > 3.0f) {
                                ImVec2 n(-dir.y / len, dir.x / len);
                                float w = isSelBone ? 5.2f : 3.2f;
                                ImVec2 mid(pa.x + dir.x * 0.22f, pa.y + dir.y * 0.22f);
                                ImVec2 q[4] = {
                                    pa,
                                    ImVec2(mid.x + n.x * w, mid.y + n.y * w),
                                    pb,
                                    ImVec2(mid.x - n.x * w, mid.y - n.y * w)
                                };
                                ImVec4 linkCol  = isSelBone ? C::GoldHover
                                                : PhysicsTagColor(liveBones[i].physicsTag, C::Hex(0xD4AF37, 0.72f));
                                ImVec4 linkFill = isSelBone ? C::GoldHover : ImVec4(linkCol.x, linkCol.y, linkCol.z, 0.72f);
                                dl->AddConvexPolyFilled(q, 4, C::ToU32(linkFill));
                                dl->AddPolyline(q, 4, C::ToU32(isSelBone ? C::TextPrimary : linkCol), ImDrawFlags_Closed, 1.0f);
                            }
                        }
                    }

                    bool sel = (i == m_selectedBoneIdx);
                    ImVec4 jCol = sel ? C::GoldHover
                                : (liveBones[i].physicsTag != BonePhysicsTag::None ? PhysicsTagColor(liveBones[i].physicsTag, C::GoldPrimary)
                                : (liveBones[i].hasFootContact ? C::Success
                                : (liveBones[i].hasSpringBone  ? C::InfoCyan : C::GoldPrimary)));
                    float r = sel ? 5.5f : (liveBones[i].physicsTag != BonePhysicsTag::None ? 4.4f : 3.4f);
                    if (liveBones[i].physicsTag == BonePhysicsTag::Collider) {
                        dl->AddCircle(pb, 9.0f, C::ToU32(C::Hex(0x22C55E, 0.55f)), 16, 1.2f);
                    }
                    if (sel && m_showGizmoRing) {
                        dl->AddCircle(pb, 12.0f, C::ToU32(C::GoldPrimary), 20, 1.5f);
                    }
                    dl->AddCircleFilled(pb, r, C::ToU32(jCol), 12);
                    dl->AddCircle(pb, r, C::ToU32(C::BgCanvas), 12, 1.0f);

                    if (vpHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        float dx = io.MousePos.x - pb.x;
                        float dy = io.MousePos.y - pb.y;
                        if (dx * dx + dy * dy <= 100.0f) {
                            m_selectedBoneIdx = i;
                            gameObjects[activeRootIdx].skeleton.selectedBoneIdx = i;
                        }
                    }
                }
            }
        } else if (useLiveVulkan3D) {
            // [FIX-39] Live 3D Vulkan Model Viewport (aspect-preserving centered crop -> zero distortion!)
            float sceneW = std::max(1.0f, sceneViewportSize.x);
            float sceneH = std::max(1.0f, sceneViewportSize.y);
            float sceneAspect = sceneW / sceneH;
            float vpAspect    = vSz.x / std::max(1.0f, vSz.y);

            if (sceneAspect > vpAspect && sceneAspect > 0.01f) {
                float keep = vpAspect / sceneAspect;
                uv0.x = 0.5f - keep * 0.5f;
                uv1.x = 0.5f + keep * 0.5f;
            } else if (vpAspect > sceneAspect && vpAspect > 0.01f) {
                float keep = sceneAspect / vpAspect;
                uv0.y = 0.5f - keep * 0.5f;
                uv1.y = 0.5f + keep * 0.5f;
            }

            dl->AddImage((ImTextureID)sceneTexture, vMin, vMax, uv0, uv1);

            // Live 3D Orbit (LMB/RMB drag), Pan (MMB drag), Zoom (Wheel)
            if (vpHov) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                    float dist = std::clamp(glm::length(camera->position - actorFocus), 0.7f, 18.0f);
                    camera->processMouseMovement(io.MouseDelta.x * 1.4f, -io.MouseDelta.y * 1.4f);
                    camera->Focus(actorFocus, dist);
                }
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                    camera->processPan(io.MouseDelta.x, io.MouseDelta.y);
                }
                if (std::abs(io.MouseWheel) > 0.001f) {
                    camera->processScroll(io.MouseWheel * 0.65f);
                }
            }

            view = camera->getViewMatrix();
            proj = camera->getProjectionMatrix(sceneAspect);
            glm::mat4 vpMat = proj * view;

            auto projectLiveWorld = [&](const glm::vec3& wp, ImVec2& outScreen) -> bool {
                glm::vec4 clip = vpMat * glm::vec4(wp, 1.0f);
                if (clip.w <= 0.05f) return false;
                glm::vec3 ndc = glm::vec3(clip) / clip.w;
                float tx = ndc.x * 0.5f + 0.5f;
                float ty = ndc.y * 0.5f + 0.5f; // Vulkan proj already has proj[1][1] *= -1
                float du = std::max(0.001f, uv1.x - uv0.x);
                float dv = std::max(0.001f, uv1.y - uv0.y);
                outScreen.x = vMin.x + ((tx - uv0.x) / du) * vSz.x;
                outScreen.y = vMin.y + ((ty - uv0.y) / dv) * vSz.y;
                return (outScreen.x >= vMin.x - 40.0f && outScreen.x <= vMax.x + 40.0f &&
                        outScreen.y >= vMin.y - 40.0f && outScreen.y <= vMax.y + 40.0f);
            };

            // Draw real 3D world-space skeleton bones directly locked onto the live 3D Vulkan character!
            if (m_showBonesOverlay && activeRootIdx >= 0) {
                const auto& liveBones = gameObjects[activeRootIdx].skeleton.bones;
                for (int i = 0; i < static_cast<int>(liveBones.size()); ++i) {
                    if (m_boneHidden[i % 256]) continue;
                    ImVec2 pb;
                    if (!projectLiveWorld(liveBones[i].worldPos, pb)) continue;

                    int par = liveBones[i].parentBoneIndex;
                    if (par >= 0 && par < static_cast<int>(liveBones.size()) && !m_boneHidden[par % 256]) {
                        ImVec2 pa;
                        if (projectLiveWorld(liveBones[par].worldPos, pa)) {
                            bool isSelBone = (i == m_selectedBoneIdx || par == m_selectedBoneIdx);
                            ImVec2 dir(pb.x - pa.x, pb.y - pa.y);
                            float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
                            if (len > 3.0f) {
                                ImVec2 n(-dir.y / len, dir.x / len);
                                float w = isSelBone ? 5.2f : 3.2f;
                                ImVec2 mid(pa.x + dir.x * 0.22f, pa.y + dir.y * 0.22f);
                                ImVec2 q[4] = {
                                    pa,
                                    ImVec2(mid.x + n.x * w, mid.y + n.y * w),
                                    pb,
                                    ImVec2(mid.x - n.x * w, mid.y - n.y * w)
                                };
                                ImVec4 linkCol = isSelBone ? C::GoldHover
                                               : PhysicsTagColor(liveBones[i].physicsTag, C::Hex(0xD4AF37, 0.72f));
                                ImVec4 linkFill = isSelBone ? C::GoldHover : ImVec4(linkCol.x, linkCol.y, linkCol.z, 0.72f);
                                dl->AddConvexPolyFilled(q, 4, C::ToU32(linkFill));
                                dl->AddPolyline(q, 4, C::ToU32(isSelBone ? C::TextPrimary : linkCol), ImDrawFlags_Closed, 1.0f);
                            }
                        }
                    }

                    bool sel = (i == m_selectedBoneIdx);
                    ImVec4 jCol = sel ? C::GoldHover
                                : (liveBones[i].physicsTag != BonePhysicsTag::None ? PhysicsTagColor(liveBones[i].physicsTag, C::GoldPrimary)
                                : (liveBones[i].hasFootContact ? C::Success
                                : (liveBones[i].hasSpringBone  ? C::InfoCyan : C::GoldPrimary)));
                    float r = sel ? 5.5f : (liveBones[i].physicsTag != BonePhysicsTag::None ? 4.4f : 3.4f);
                    if (liveBones[i].physicsTag == BonePhysicsTag::Collider) {
                        dl->AddCircle(pb, 9.0f, C::ToU32(C::Hex(0x22C55E, 0.55f)), 16, 1.2f);
                    }
                    if (sel && m_showGizmoRing) {
                        dl->AddCircle(pb, 12.0f, C::ToU32(C::GoldPrimary), 20, 1.5f);
                    }
                    dl->AddCircleFilled(pb, r, C::ToU32(jCol), 12);
                    dl->AddCircle(pb, r, C::ToU32(C::BgCanvas), 12, 1.0f);

                    if (vpHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        float dx = io.MousePos.x - pb.x;
                        float dy = io.MousePos.y - pb.y;
                        if (dx * dx + dy * dy <= 100.0f) {
                            m_selectedBoneIdx = i;
                            gameObjects[activeRootIdx].skeleton.selectedBoneIdx = i;
                        }
                    }
                }
            }
        } else {
            // Software Fallback Canvas (only when Vulkan sceneTexture is unavailable)
            if (vpHov) {
                if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                    m_camYawDeg   += io.MouseDelta.x * 0.45f;
                    m_camPitchDeg  = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.35f, -55.0f, 65.0f);
                }
                if (std::abs(io.MouseWheel) > 0.001f) {
                    m_camDistance = std::clamp(m_camDistance - io.MouseWheel * 0.25f, 1.4f, 8.0f);
                }
            }

            float yawRad   = glm::radians(m_camYawDeg);
            float pitchRad = glm::radians(m_camPitchDeg);
            glm::vec3 target(0.0f, 0.0f, 0.92f);
            glm::vec3 camPos = target + glm::vec3(
                std::cos(pitchRad) * std::sin(yawRad) * m_camDistance,
                -std::cos(pitchRad) * std::cos(yawRad) * m_camDistance,
                std::sin(pitchRad) * m_camDistance
            );
            view = glm::lookAt(camPos, target, glm::vec3(0.0f, 0.0f, 1.0f));
            proj = glm::perspective(glm::radians(42.0f), vSz.x / std::max(1.0f, vSz.y), 0.1f, 50.0f);
            glm::mat4 vpMat = proj * view;

            if (m_showFloorGrid) {
                for (int g = -5; g <= 5; ++g) {
                    float fg = static_cast<float>(g) * 0.45f;
                    ImVec2 a, b, c, d;
                    ImU32 col = (g == 0) ? C::ToU32(C::BorderDefault) : C::ToU32(C::BorderSubtle);
                    if (ProjectPoint3D({ fg, -2.25f, 0.0f }, vpMat, vMin, vSz, a) &&
                        ProjectPoint3D({ fg,  2.25f, 0.0f }, vpMat, vMin, vSz, b)) {
                        dl->AddLine(a, b, col, 1.0f);
                    }
                    if (ProjectPoint3D({ -2.25f, fg, 0.0f }, vpMat, vMin, vSz, c) &&
                        ProjectPoint3D({  2.25f, fg, 0.0f }, vpMat, vMin, vSz, d)) {
                        dl->AddLine(c, d, col, 1.0f);
                    }
                }
            }

            if (m_showBonesOverlay) {
                for (int i = 0; i < static_cast<int>(bones.size()); ++i) {
                    if (m_boneHidden[i % 256]) continue;
                    ImVec2 pb;
                    if (!ProjectPoint3D(bones[i].pos * m_importScale, vpMat, vMin, vSz, pb)) continue;
                    dl->AddCircleFilled(pb, 4.0f, C::ToU32(C::GoldPrimary), 12);
                }
            }
        }

        // Top-Left Label Pill (subtle translucent backdrop for legibility over real 3D model)
        dl->AddRectFilled(ImVec2(vMin.x + 8.0f, vMin.y + 8.0f), ImVec2(vMin.x + 196.0f, vMin.y + 44.0f), C::ToU32(C::Hex(0x0B0C0E, 0.76f)), 4.0f);
        dl->AddText(ImVec2(vMin.x + 14.0f, vMin.y + 11.0f), C::ToU32(C::TextMuted),
            useIsolatedStage ? "ISOLATED 3D MODEL STUDIO" : (useLiveVulkan3D ? "LIVE 3D MODEL VIEWPORT" : "3D VIEWPORT"));
        dl->AddText(ImVec2(vMin.x + 14.0f, vMin.y + 26.0f), C::ToU32(C::GoldHover), m_inspectedAssetName.c_str());

        // Top-Right Quick Viewport Controls (Grid | Clay/Lit/Tex Shading Toggle | Bones | Mesh | Gizmo | Frame)
        dl->AddRectFilled(ImVec2(tbMin.x - 4.0f, tbMin.y - 3.0f), ImVec2(tbMax.x + 4.0f, tbMax.y + 3.0f), C::ToU32(C::Hex(0x0E1014, 0.80f)), 5.0f);
        dl->AddRect(ImVec2(tbMin.x - 4.0f, tbMin.y - 3.0f), ImVec2(tbMax.x + 4.0f, tbMax.y + 3.0f), C::ToU32(C::BorderDefault), 5.0f);
        ImGui::SetCursorScreenPos(tbMin);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        bool gridOn = useIsolatedStage ? m_studioShowGrid : (showGrid ? *showGrid : m_showFloorGrid);
        if (UI::OutlineButton(UI::Icons::Magnet, ImVec2(26.0f, 24.0f), gridOn)) {
            if (useIsolatedStage) {
                m_studioShowGrid = !m_studioShowGrid;
            } else {
                if (showGrid) *showGrid = !*showGrid;
                m_showFloorGrid = !m_showFloorGrid;
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle Studio 3D Floor Grid");
        ImGui::SameLine();

        // [FIX-39 / FIX-49] Independent Studio Shading Toggle: Clay (Unlit Grey) | Lit (3-Point Studio Grey) | Tex (Full PBR)
        {
            int curShade = useIsolatedStage ? std::clamp(m_studioShadeMode, 0, 2)
                                            : (viewportShadingMode ? std::clamp(*viewportShadingMode, 0, 2) : 2);
            const char* shadeLbls[3] = { "Clay", "Lit", "Tex" };
            const bool isClayOverride = (curShade != 2);
            if (isClayOverride
                ? UI::OutlineButton(shadeLbls[curShade], ImVec2(48.0f, 24.0f), true)
                : UI::SecondaryButton(shadeLbls[curShade], ImVec2(48.0f, 24.0f))) {
                if (useIsolatedStage) m_studioShadeMode = (curShade + 1) % 3;
                else if (viewportShadingMode) *viewportShadingMode = (curShade + 1) % 3;
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                ImGui::OpenPopup("##SkelShadePop");
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Studio Model Shading (Left-Click cycle / Right-Click choose):\n  Clay : Neutral Sculpt Grey (Unlit)\n  Lit  : Grey Clay + 3-Point Studio Lights\n  Tex  : Full Imported Textures + 3-Point Studio PBR");
            }
            if (ImGui::BeginPopup("##SkelShadePop")) {
                ImGui::TextColored(C::GoldPrimary, "Studio Model Shading");
                ImGui::Separator();
                if (ImGui::Selectable("Clay (Grey Only - Unlit)", curShade == 0)) {
                    if (useIsolatedStage) m_studioShadeMode = 0; else if (viewportShadingMode) *viewportShadingMode = 0;
                }
                if (ImGui::Selectable("Lit Clay (Grey + 3-Point Studio Lights)", curShade == 1)) {
                    if (useIsolatedStage) m_studioShadeMode = 1; else if (viewportShadingMode) *viewportShadingMode = 1;
                }
                if (ImGui::Selectable("Textured PBR (Full Textures)", curShade == 2)) {
                    if (useIsolatedStage) m_studioShadeMode = 2; else if (viewportShadingMode) *viewportShadingMode = 2;
                }
                ImGui::EndPopup();
            }
        }
        ImGui::SameLine();
        if (UI::OutlineButton(UI::Icons::Pin,    ImVec2(26.0f, 24.0f), m_showBonesOverlay)) {
            m_showBonesOverlay = !m_showBonesOverlay;
            if (skeletonViewMode) *skeletonViewMode = m_showBonesOverlay ? (m_showMeshOverlay ? 1 : 2) : 0;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle 3D Skeleton Bones Overlay");
        ImGui::SameLine();
        if (UI::OutlineButton(UI::Icons::Cube,   ImVec2(26.0f, 24.0f), m_showMeshOverlay)) {
            m_showMeshOverlay = !m_showMeshOverlay;
            if (skeletonViewMode) *skeletonViewMode = m_showMeshOverlay ? (m_showBonesOverlay ? 1 : 0) : 2;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle Mesh Visibility (Bones Only Mode)");
        ImGui::SameLine();
        if (UI::OutlineButton(UI::Icons::Rotate, ImVec2(26.0f, 24.0f), m_showGizmoRing))    m_showGizmoRing    = !m_showGizmoRing;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle Selected Bone Gizmo Ring");
        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::Refresh, ImVec2(26.0f, 24.0f))) {
            if (useIsolatedStage) {
                m_studioTarget = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
                m_camDistance  = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
                m_camYawDeg    = 0.0f;
                m_camPitchDeg  = 10.0f;
            } else if (camera) {
                camera->yaw = 90.0f;
                camera->pitch = -8.0f;
                camera->processMouseMovement(0.0f, 0.0f);
                camera->Focus(actorFocus, 2.8f);
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Auto-Frame Model Front-Center (F)");
        ImGui::PopStyleVar();

        // Bottom-Left 3D XYZ Axis Compass
        ImVec2 cOrig(vMin.x + 34.0f, vMax.y - 34.0f);
        auto drawAxis = [&](const glm::vec3& dir, const ImVec4& col, const char* lbl) {
            glm::vec3 d = glm::mat3(view) * dir;
            ImVec2 tip(cOrig.x + d.x * 22.0f, cOrig.y - d.y * 22.0f);
            dl->AddLine(cOrig, tip, C::ToU32(col), 1.8f);
            dl->AddText(ImVec2(tip.x + 2.0f, tip.y - 6.0f), C::ToU32(col), lbl);
        };
        drawAxis({ 1, 0, 0 }, C::Danger,   "X");
        drawAxis({ 0, 1, 0 }, C::Success,  "Y");
        drawAxis({ 0, 0, 1 }, C::InfoCyan, "Z");

        // [FIX-51] Visual Drop Hint Overlay when dragging an Actor from Scene Hierarchy!
        if (const ImGuiPayload* activePay = ImGui::GetDragDropPayload()) {
            if (activePay->IsDataType("COGENT_HIERARCHY_ACTOR")) {
                dl->AddRectFilled(vMin, vMax, C::ToU32(C::Hex(0xD4AF37, 0.14f)));
                dl->AddRect(ImVec2(vMin.x + 6.0f, vMin.y + 6.0f), ImVec2(vMax.x - 6.0f, vMax.y - 6.0f),
                    C::ToU32(C::GoldPrimary), 6.0f, 0, 2.0f);
                const char* hint = "Drop Actor Here to Attach & Inspect Rig";
                ImVec2 ts = ImGui::CalcTextSize(hint);
                ImVec2 cPos((vMin.x + vMax.x - ts.x) * 0.5f, (vMin.y + vMax.y - ts.y) * 0.5f);
                dl->AddRectFilled(ImVec2(cPos.x - 12.0f, cPos.y - 6.0f), ImVec2(cPos.x + ts.x + 12.0f, cPos.y + ts.y + 6.0f),
                    C::ToU32(C::Hex(0x0B0C0E, 0.88f)), 5.0f);
                dl->AddText(cPos, C::ToU32(C::GoldHover), hint);
            }
        }

        ImGui::SetCursorScreenPos(vMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    // [FIX-51] Accept Scene Hierarchy Actor Drop directly onto Studio Viewport to auto-attach rig & focus!
    if (ImGui::BeginDragDropTarget()) {
        if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload("COGENT_HIERARCHY_ACTOR")) {
            int droppedIdx = *static_cast<const int*>(pay->Data);
            if (droppedIdx >= 0 && droppedIdx < static_cast<int>(gameObjects.size())) {
                auto& dropObj = gameObjects[droppedIdx];
                bool hadRig = dropObj.skeleton.enabled && !dropObj.skeleton.bones.empty();
                int boneCnt = hadRig ? static_cast<int>(dropObj.skeleton.bones.size())
                                     : Cogent::Animation::SkeletonSystem::AttachRigFromMesh(dropObj, sceneMeshes);
                actions.selectActorIndex = droppedIdx;
                m_inspectedAssetName = dropObj.name;
                m_lastAutoFrameId = -1; // Re-frame Studio camera on dropped model
                if (onToast) {
                    onToast(hadRig ? "Actor Focused in Studio" : "Rig Attached from Hierarchy",
                        dropObj.name + " (" + std::to_string(boneCnt) + " bones)", 0);
                }
            }
        }
        ImGui::EndDragDropTarget();
    }
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 3. RIGHT PANE: SKELETON & IMPORT STUDIO (5-Layer Standard Anatomy — Ref #9)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##SkelImpRight", ImVec2(rightW, totalH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Layer 1: Studio Header
        UI::StudioHeader(UI::Icons::Person, "Skeleton & Import Studio");

        // [FIX-04] Quick Native OS Model / Folder Import for instant Auto-Bone testing!
        {
            float halfBtnW = std::max(72.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("Import Model...", ImVec2(halfBtnW, 24.0f), true)) {
                auto files = Cogent::Platform::PickFilesNative(L"Select 3D Model / Rig (.fbx, .gltf, .glb, .blend, .obj)", true, true);
                if (!files.empty()) {
                    actions.requestImportPaths = std::move(files);
                    actions.enableAutoBoneForImport = true;
                    m_inspectedAssetName = std::filesystem::path(actions.requestImportPaths.front()).filename().string();
                    if (onToast) onToast("Importing Rig", "Queued " + std::to_string(actions.requestImportPaths.size()) + " model(s) with Auto-Bone", 0);
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("Import Folder...", ImVec2(halfBtnW, 24.0f), false)) {
                std::string folder = Cogent::Platform::PickFolderNative(L"Select Folder Containing 3D Models / Rigs");
                if (!folder.empty()) {
                    auto files = Cogent::Platform::ScanFolderForAssets(folder, true, true);
                    if (!files.empty()) {
                        actions.requestImportPaths = std::move(files);
                        actions.enableAutoBoneForImport = true;
                        m_inspectedAssetName = std::filesystem::path(actions.requestImportPaths.front()).filename().string();
                        if (onToast) onToast("Importing Folder", "Found " + std::to_string(actions.requestImportPaths.size()) + " 3D model(s) for Auto-Bone", 0);
                    } else if (onToast) {
                        onToast("No 3D Models Found", "No .fbx/.gltf/.glb/.blend/.obj in selected folder", 2);
                    }
                }
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
        }

        // Layer 2: Preset Strip
        const char* presets[3] = { "Humanoid", "Quadruped", "Mechanical" };
        int pClick = UI::StudioPresetStrip("Preset Strip", presets, 3, m_presetIdx);
        if (pClick >= 0) {
            m_presetIdx = pClick;
            m_selectedBoneIdx = 0;
        }

        // Layer 3: Live Telemetry Card (Bones / Tris / LODs)
        static float s_impSpark[24] = { 0.4f, 0.42f, 0.39f, 0.41f, 0.38f, 0.44f, 0.40f, 0.37f, 0.41f, 0.39f, 0.36f, 0.38f,
                                        0.40f, 0.39f, 0.37f, 0.38f, 0.35f, 0.36f, 0.39f, 0.37f, 0.36f, 0.38f, 0.35f, 0.37f };
        char m1[32], m2[32], m3[32];
        snprintf(m1, sizeof(m1), "%zu", bones.size());
        snprintf(m2, sizeof(m2), m_stress150Bones ? "84.2K" : "42.5K");
        snprintf(m3, sizeof(m3), "%d", m_generateLODs ? m_lodCount : 1);
        UI::StudioTelemetryCard("SkelImpTel", "BONES:", m1, "TRIS:", m2, "LODS:", m3, s_impSpark, 24, 0.0f, 1.0f);

        // Layer 4: Scrollable Collapsible Parameter Groups
        UI::BeginStickyScrollBody("##SkelImpScroll", 46.0f);
        {
            if (UI::StudioGroupBegin("ImpViewMode", "Viewport Rig Display (Fix-32)", true)) {
                int vm = skeletonViewMode ? *skeletonViewMode : (m_showMeshOverlay ? (m_showBonesOverlay ? 1 : 0) : 2);
                const float w3 = std::max(54.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
                auto modeBtn = [&](const char* lbl, int targetMode) {
                    if (UI::OutlineButton(lbl, ImVec2(w3, 22.0f), vm == targetMode)) {
                        vm = targetMode;
                        if (skeletonViewMode) *skeletonViewMode = targetMode;
                        m_showMeshOverlay  = (targetMode != 2);
                        m_showBonesOverlay = (targetMode != 0);
                    }
                };
                modeBtn("Model", 0);
                ImGui::SameLine(0.0f, 4.0f);
                modeBtn("X-Ray", 1);
                ImGui::SameLine(0.0f, 4.0f);
                modeBtn("Bones", 2);

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                const int fitTargetIdx = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()))
                    ? selectedObjectIndex : activeRootIdx;
                ImGui::BeginDisabled(fitTargetIdx < 0);
                if (UI::PrimaryButton("Auto-Fit Rig to Mesh (T/A-Pose)", ImVec2(-FLT_MIN, 24.0f))) {
                    actions.autoFitMeshActorIdx = fitTargetIdx;
                }
                if (UI::OutlineButton("Auto-Weight (Geodesic Voxel 64^3)", ImVec2(-FLT_MIN, 24.0f), true)) {
                    actions.geodesicBindActorIdx = fitTargetIdx;
                }
                ImGui::EndDisabled();

                // [FIX-93] Dual Quaternion Skinning, Interactive Weight Brush & Armature Extrude/Subdivide/Mirror
                if (activeRootIdx >= 0 && !gameObjects[activeRootIdx].skeleton.bones.empty()) {
                    auto& skel = gameObjects[activeRootIdx].skeleton;
                    static int sBrushMode = 0;
                    static float sBrushRad = 0.25f;
                    static float sBrushStr = 0.50f;
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    if (UI::BeginPropertyTable("##SkelGvbTbl")) {
                        UI::PropertyRow("Dual Quat (DQS)");
                        UI::ToggleSwitch("##SkelDqsT", &skel.useDualQuatSkinning);
                        const char* bModes[4] = { "Add", "Subtract", "Blur", "Replace" };
                        UI::PropertyRow("Weight Brush");
                        ImGui::Combo("##WBrushM", &sBrushMode, bModes, 4);
                        UI::PropertyRow("Brush Radius");
                        UI::GoldSliderFloat("##WBrushR", &sBrushRad, 0.05f, 1.50f, "%.2f m");
                        UI::PropertyRow("Brush Strength");
                        UI::GoldSliderFloat("##WBrushS", &sBrushStr, 0.05f, 1.00f, "%.2f");
                        UI::EndPropertyTable();
                    }
                    if (UI::SecondaryButton("Paint Selected Bone Weights##WBP", ImVec2(-FLT_MIN, 22.0f))) {
                        actions.weightPaintActorIdx = activeRootIdx;
                        actions.weightPaintBoneIdx  = std::max(0, m_selectedBoneIdx);
                        actions.weightBrushRadius   = sBrushRad;
                        actions.weightBrushStrength = sBrushStr;
                        actions.weightBrushMode     = sBrushMode;
                    }
                    const float thirdW = std::max(50.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
                    if (UI::SecondaryButton("Extrude##ArmEx", ImVec2(thirdW, 22.0f))) {
                        int nb = Cogent::Animation::ArmatureAuthoring::ExtrudeBone(skel, m_selectedBoneIdx, glm::vec3(0.0f, 0.0f, 0.20f), "");
                        m_selectedBoneIdx = nb;
                        if (onToast) onToast("Armature Extrude", "Created child bone #" + std::to_string(nb), 0);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("Subdiv##ArmSub", ImVec2(thirdW, 22.0f))) {
                        int mb = Cogent::Animation::ArmatureAuthoring::SubdivideBone(skel, m_selectedBoneIdx);
                        if (mb >= 0 && onToast) onToast("Armature Subdivide", "Inserted mid-bone #" + std::to_string(mb), 0);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("X-Mirror##ArmMir", ImVec2(thirdW, 22.0f))) {
                        int mc = Cogent::Animation::ArmatureAuthoring::MirrorBonesX(skel);
                        if (onToast) onToast("Armature X-Mirror", "Mirrored " + std::to_string(mc) + " (.L -> .R) bones", 0);
                    }
                }
            }
            UI::StudioGroupEnd();

            // [FIX-42] Zero-Condition Direct Animation Tester inside Skeleton & Auto-Rig
            if (animController && UI::StudioGroupBegin("ImpAnimTester", "Animation Tester (Preview)", true)) {
                auto& clips = animController->getClips();

                // Auto-select the most recent clip that has bone tracks if none selected yet
                if (m_previewClipIdx < 0 || m_previewClipIdx >= static_cast<int>(clips.size())) {
                    m_previewClipIdx = -1;
                    for (int ci = static_cast<int>(clips.size()) - 1; ci >= 0; --ci) {
                        if (clips[ci].hasBoneTracks()) { m_previewClipIdx = ci; break; }
                    }
                    if (m_previewClipIdx < 0 && !clips.empty()) m_previewClipIdx = 0;
                }

                // 1. [FIX-103] Batch Multi-File & Folder Animation Importer (select 1..N .fbx/.glb/.canim at once!)
                /* [OLD CODE - Fix-42 single-file picker forced users to import Mixamo animations one by one!]
                if (UI::OutlineButton("Import Animation (.fbx/.glb)...", ImVec2(-FLT_MIN, 24.0f), true)) {
                    std::string animPath = Cogent::Platform::PickAnimationFileNative(
                        L"Import Skeletal Animation (.fbx, .gltf, .glb, .canim)");
                    ...
                }
                */
                auto finalizeBatchImport = [&](const Cogent::Animation::AnimationController::BatchImportResult& br, const char* srcLabel) {
                    if (br.importedCount > 0 && br.firstAddedIdx >= 0 && br.firstAddedIdx < static_cast<int>(clips.size())) {
                        // [FIX-48 / FIX-102] Immediate T-Pose Reset if currently playing + never auto-play on import!
                        SelectClipForPreview(br.firstAddedIdx, clips[br.firstAddedIdx].getEffectiveStart(), &gameObjects);
                        if (activeRootIdx >= 0 && activeRootIdx < static_cast<int>(gameObjects.size()) &&
                            gameObjects[activeRootIdx].skeleton.enabled) {
                            Cogent::Animation::SkeletonSystem::ResetToBindPose(gameObjects[activeRootIdx]);
                        }
                        if (onToast) {
                            std::string msg = std::to_string(br.importedCount) + " clip(s) imported";
                            if (br.skippedCount > 0) msg += ", " + std::to_string(br.skippedCount) + " skipped";
                            if (br.failedCount > 0)  msg += ", " + std::to_string(br.failedCount) + " failed";
                            msg += " (Reset to T-Pose)";
                            onToast(srcLabel, msg, 0);
                        }
                    } else if (onToast) {
                        if (br.skippedCount > 0) {
                            onToast(srcLabel, "All " + std::to_string(br.skippedCount) + " selected animation(s) already imported.", 2);
                        } else {
                            onToast("Import Failed", "No valid animation clips found.", 1);
                        }
                    }
                };
                {
                    const float halfImpW = std::max(64.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    if (UI::OutlineButton("Import Anims...", ImVec2(halfImpW, 24.0f), true)) {
                        auto animPaths = Cogent::Platform::PickAnimationFilesNative(
                            L"Import Animation Clip(s) — Multi-Select Supported (.fbx, .gltf, .glb, .canim)", true);
                        if (!animPaths.empty()) {
                            auto br = animController->importClipsFromFiles(animPaths, true);
                            finalizeBatchImport(br, "Batch Animations Imported");
                        }
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Select multiple .fbx / .gltf / .glb / .canim files at once (Ctrl/Shift-Click)");
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::OutlineButton("Import Folder...", ImVec2(halfImpW, 24.0f), false)) {
                        std::string folder = Cogent::Platform::PickFolderNative(
                            L"Select Folder Containing Animation Clips (.fbx, .gltf, .glb, .canim)");
                        if (!folder.empty()) {
                            auto br = animController->importClipsFromFolder(folder, true, true);
                            finalizeBatchImport(br, "Folder Animations Imported");
                        }
                    }
                    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Recursively import all animations from a folder into the Clip Library");
                }

                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                // 2. Clip Selector Dropdown
                const char* curClipLbl = (m_previewClipIdx >= 0 && m_previewClipIdx < static_cast<int>(clips.size()))
                    ? clips[m_previewClipIdx].name.c_str() : "(No Clip)";
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##SkelAnimClip", curClipLbl)) {
                    for (int ci = 0; ci < static_cast<int>(clips.size()); ++ci) {
                        char lbl[160];
                        if (clips[ci].hasBoneTracks()) {
                            snprintf(lbl, sizeof(lbl), "%s [%zu bones, %.1fs]##SC%d",
                                clips[ci].name.c_str(), clips[ci].boneTracks.size(), clips[ci].getEffectiveDuration(), ci);
                        } else {
                            snprintf(lbl, sizeof(lbl), "%s [0 bones]##SC%d", clips[ci].name.c_str(), ci);
                        }
                        if (ImGui::Selectable(lbl, ci == m_previewClipIdx)) {
                            // [OLD CODE] m_previewPoseDirty = true; // Mutated Edit Mode pose on dropdown select!
                            // [FIX-48] Changing dropdown selection stays calm in Bind Pose unless already playing
                            m_previewClipIdx   = ci;
                            m_previewTime      = clips[ci].getEffectiveStart();
                            m_previewPoseDirty = m_previewPlaying;
                        }
                    }
                    ImGui::EndCombo();
                }

                const bool hasValidBoneClip = (m_previewClipIdx >= 0 && m_previewClipIdx < static_cast<int>(clips.size()) &&
                                               clips[m_previewClipIdx].hasBoneTracks());
                const bool canPreview = (activeRootIdx >= 0 && hasValidBoneClip);

                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                // 3. Zero-Condition Transport: Play/Pause + Stop/Reset T-Pose
                const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                ImGui::BeginDisabled(!canPreview);
                if (m_previewPlaying) {
                    if (UI::PrimaryButton("Pause", ImVec2(halfW, 24.0f))) {
                        m_previewPlaying = false;
                    }
                } else {
                    if (UI::OutlineButton("Play Preview", ImVec2(halfW, 24.0f), true)) {
                        const auto& c = clips[m_previewClipIdx];
                        if (m_previewTime >= c.getEffectiveEnd() - 0.01f) m_previewTime = c.getEffectiveStart();
                        m_previewPlaying   = true;
                        m_previewPoseDirty = true;
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::BeginDisabled(activeRootIdx < 0);
                if (UI::SecondaryButton("Stop / T-Pose", ImVec2(halfW, 24.0f))) {
                    StopPreview(gameObjects);
                    if (activeRootIdx >= 0) {
                        Cogent::Animation::SkeletonSystem::ResetToBindPose(gameObjects[activeRootIdx]);
                    }
                }
                ImGui::EndDisabled();

                // [FIX-48] Clear Playback State Badge (Edit Mode calm vs Studio Preview active)
                if (m_previewPlaying) {
                    ImGui::TextColored(C::GoldHover, "STATE: STUDIO PREVIEW PLAYING");
                } else {
                    ImGui::TextColored(C::TextMuted, "STATE: EDIT MODE (IDLE / BIND POSE)");
                }

                // 4. Scrub Timeline Slider + Speed / Loop / Lock Root Motion
                if (hasValidBoneClip) {
                    const auto& c = clips[m_previewClipIdx];
                    float tStart = c.getEffectiveStart();
                    float tEnd   = std::max(tStart + 0.05f, c.getEffectiveEnd());
                    m_previewTime = std::clamp(m_previewTime, tStart, tEnd);

                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    char timeFmt[48];
                    snprintf(timeFmt, sizeof(timeFmt), "%.2fs / %.2fs", m_previewTime, tEnd);
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (UI::GoldSliderFloat("SkelScrub", &m_previewTime, tStart, tEnd, timeFmt)) {
                        m_previewPoseDirty = true;
                        if (activeRootIdx >= 0) {
                            m_previewActorIdx = activeRootIdx;
                            // [FIX-49] Scrub into isolated preview pose copy (main 3D Viewport stays calm!)
                            GameObject isolatedCopy = gameObjects[activeRootIdx];
                            isolatedCopy.model = glm::mat4(1.0f);
                            Cogent::Animation::SkeletonSystem::EvaluateBoneClip(
                                isolatedCopy, c, m_previewTime, m_previewLockRoot, 1.0f, &m_lastRetargetStats);
                            m_previewSkinMatrices = std::move(isolatedCopy.skeleton.skinMatrices);
                            m_previewBoneLocalPos.resize(isolatedCopy.skeleton.bones.size());
                            for (size_t bi = 0; bi < isolatedCopy.skeleton.bones.size(); ++bi) {
                                m_previewBoneLocalPos[bi] = glm::vec3(isolatedCopy.skeleton.bones[bi].currentLocalMatrix[3]);
                            }
                            m_hasIsolatedPose = true;
                        }
                    }

                    if (UI::BeginPropertyTable("##SkelAnimTestTbl")) {
                        UI::PropertyRow("Speed");
                        UI::GoldSliderFloat("SkelSpd", &m_previewSpeed, 0.1f, 2.0f, "%.2fx");
                        UI::PropertyRow("Loop");
                        UI::ToggleSwitch("##SkelLoop", &m_previewLoop);
                        UI::PropertyRow("Lock Root");
                        if (UI::ToggleSwitch("##SkelLockRoot", &m_previewLockRoot)) {
                            m_previewPoseDirty = true;
                        }
                        UI::PropertyRow("Live Hair/Cloth");
                        if (UI::ToggleSwitch("##SkelLivePhys", &m_studioLiveBonePhysics)) {
                            m_studioPreviewActorId = -1;
                        }
                        UI::EndPropertyTable();
                    }
                    if (m_studioLiveBonePhysics && m_previewPlaying && m_studioLastDeflectDeg > 0.1f) {
                        ImGui::TextColored(C::InfoCyan, "120Hz Hair/Cloth Live: %.1f deg swing", m_studioLastDeflectDeg);
                    }

                    // Live Retarget Match Telemetry
                    if (m_lastRetargetStats.matchedBones > 0) {
                        ImGui::TextColored(C::Success, "Matched: %d/%d tracks (Exact:%d Retarget:%d)",
                            m_lastRetargetStats.matchedBones, m_lastRetargetStats.totalClipTracks,
                            m_lastRetargetStats.exactMatches, m_lastRetargetStats.retargetedMatches);
                    } else if (activeRootIdx >= 0) {
                        ImGui::TextColored(C::TextMuted, "Ready: %zu bone tracks (click Play Preview)", c.boneTracks.size());
                    } else {
                        ImGui::TextColored(C::Warning, "Select a rigged character to preview.");
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "Import .fbx / .glb animation to test live on rig.");
                }
            }
            if (animController) UI::StudioGroupEnd();

            // [FIX-44] Per-Bone Physics Tagging (Hair / Cloth / Skirt / Ribbon / SoftBody / Collider) + 120 Hz XPBD Controls
            if (UI::StudioGroupBegin("ImpBonePhysics", "Bone Physics Tag (Fix-44)", true)) {
                if (activeRootIdx >= 0 && !gameObjects[activeRootIdx].skeleton.bones.empty()) {
                    auto& skel = gameObjects[activeRootIdx].skeleton;
                    const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);

                    if (UI::OutlineButton("Auto-Tag Rig", ImVec2(halfW, 24.0f), true)) {
                        int nTagged = Cogent::Animation::SkeletonSystem::AutoTagPhysicsBones(skel);
                        if (onToast) onToast("Bone Physics Auto-Tag",
                            "Tagged " + std::to_string(nTagged) + " Hair/Cloth/Skirt/Ribbon/Collider bones", 0);
                    }
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::OutlineButton(skel.previewPhysicsInEdit ? "Sim: LIVE" : "Sim: Edit Off",
                                          ImVec2(halfW, 24.0f), skel.previewPhysicsInEdit)) {
                        skel.previewPhysicsInEdit = !skel.previewPhysicsInEdit;
                        if (!skel.previewPhysicsInEdit) {
                            Cogent::Animation::SkeletonSystem::ResetBonePhysicsState(gameObjects[activeRootIdx]);
                        }
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Preview 120 Hz Hair/Cloth/Skirt physics live in Edit Mode");
                    }

                    // [FIX-119] Relaxed / Natural / Dynamic / Off Feel Presets + Master Intensity Slider
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    if (UI::BeginPropertyTable("##SkelSoftTissueTbl")) {
                        const char* feelLabels[4] = { "Off (Pure Anim)", "Relaxed (Default)", "Natural", "Dynamic" };
                        int feelIdx = std::clamp(static_cast<int>(skel.physicsFeelPreset), 0, 3);
                        UI::PropertyRow("Physics Feel");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##SKFeelPreset", &feelIdx, feelLabels, 4)) {
                            Cogent::Animation::SkeletonSystem::ApplyPhysicsFeelPreset(
                                skel, static_cast<PhysicsFeelPreset>(feelIdx));
                        }
                        UI::PropertyRow("Intensity");
                        float pct = skel.physicsIntensity * 100.0f;
                        if (UI::GoldSliderFloat("SKPhysInt", &pct, 0.0f, 100.0f, "%.0f%%")) {
                            skel.physicsIntensity = std::clamp(pct * 0.01f, 0.0f, 1.0f);
                            skel.enableBonePhysics = (skel.physicsIntensity > 0.005f);
                            if (!skel.enableBonePhysics) skel.physicsFeelPreset = PhysicsFeelPreset::Off;
                            else if (skel.physicsFeelPreset == PhysicsFeelPreset::Off) skel.physicsFeelPreset = PhysicsFeelPreset::Relaxed;
                        }
                        UI::PropertyRow("Chest Soft-Tissue");
                        UI::ToggleSwitch("##SKChestST", &skel.enableChestSoftTissue);
                        UI::PropertyRow("Thigh Soft-Tissue");
                        UI::ToggleSwitch("##SKThighST", &skel.enableThighSoftTissue);
                        UI::PropertyRow("Softness");
                        UI::GoldSliderFloat("SKSTSoft", &skel.softTissueSoftness, 0.25f, 2.00f, "%.2fx");
                        UI::PropertyRow("ST Damping");
                        UI::GoldSliderFloat("SKSTDamp", &skel.softTissueDamping, 0.40f, 2.00f, "%.2fx");
                        UI::PropertyRow("Max Travel");
                        UI::GoldSliderFloat("SKSTTrav", &skel.softTissueMaxTravelMm, 4.0f, 28.0f, "%.1f mm");
                        UI::EndPropertyTable();
                    }

                    if (m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(skel.bones.size())) {
                        auto& sb = skel.bones[static_cast<size_t>(m_selectedBoneIdx)];
                        ImGui::Dummy(ImVec2(0.0f, 3.0f));
                        ImGui::TextColored(PhysicsTagColor(sb.physicsTag, C::GoldHover),
                            "Bone: %s [%s]", sb.name.c_str(),
                            Cogent::Animation::SkeletonSystem::BonePhysicsTagName(sb.physicsTag));

                        const char* tagLabels[8] = {
                            "None (Rigid)", "Hair (Cyan)", "Cloth (Magenta)",
                            "Skirt (Magenta)", "Ribbon (Gold)", "SoftBody (Chest/Orange)",
                            "Collider (Green)", "SoftThigh (Thigh/Rose)"
                        };
                        int tagIdx = std::clamp(static_cast<int>(sb.physicsTag), 0, 7);
                        if (UI::BeginPropertyTable("##BonePhysTagTbl")) {
                            UI::PropertyRow("Physics Tag");
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::Combo("##BPPhysTag", &tagIdx, tagLabels, 8)) {
                                Cogent::Animation::SkeletonSystem::ApplyPhysicsTagPreset(
                                    sb, static_cast<BonePhysicsTag>(tagIdx));
                            }
                            if (sb.physicsTag == BonePhysicsTag::Collider) {
                                UI::PropertyRow("Col. Radius");
                                UI::GoldSliderFloat("BPCRad", &sb.physColliderRad, 0.02f, 0.35f, "%.3fm");
                            } else if (sb.physicsTag != BonePhysicsTag::None) {
                                UI::PropertyRow("Stiffness");
                                UI::GoldSliderFloat("BPStiff", &sb.physStiffness, 0.05f, 1.50f, "%.2f");
                                UI::PropertyRow("Damping");
                                UI::GoldSliderFloat("BPDamp", &sb.physDamping, 0.02f, 0.90f, "%.2f");
                                UI::PropertyRow("Wind Drag");
                                UI::GoldSliderFloat("BPWind", &sb.physWindDrag, 0.00f, 3.00f, "%.2f");
                                UI::PropertyRow("Gravity");
                                UI::GoldSliderFloat("BPGrav", &sb.physGravityWeight, 0.00f, 2.00f, "%.2f");
                            }
                            UI::EndPropertyTable();
                        }

                        if (UI::SecondaryButton("Apply Tag to Child Chain", ImVec2(-FLT_MIN, 22.0f))) {
                            int cnt = Cogent::Animation::SkeletonSystem::ApplyPhysicsTagToChain(
                                skel, m_selectedBoneIdx, sb.physicsTag);
                            if (onToast) onToast("Physics Chain Updated",
                                "Applied " + std::string(Cogent::Animation::SkeletonSystem::BonePhysicsTagName(sb.physicsTag))
                                + " to " + std::to_string(cnt) + " bone(s) in chain", 0);
                        }
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "Select a rigged character to assign bone physics tags.");
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("ImpBoneXform", "Bone Transform", false)) {
                if (m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(bones.size())) {
                    ImGui::TextColored(C::GoldHover, "Joint: %s", bones[m_selectedBoneIdx].name.c_str());
                }
                if (UI::BeginPropertyTable("##ImpBoneTbl")) {
                    UI::PropertyRow("X");
                    UI::GoldSliderFloat("BX", &m_boneRotOffset[0], -180.0f, 180.0f, "%.0f");
                    UI::PropertyRow("Y");
                    UI::GoldSliderFloat("BY", &m_boneRotOffset[1], -180.0f, 180.0f, "%.0f");
                    UI::PropertyRow("Z");
                    UI::GoldSliderFloat("BZ", &m_boneRotOffset[2], -180.0f, 180.0f, "%.0f");
                    UI::EndPropertyTable();
                }
                if (UI::SecondaryButton("Reset Bone Transform", ImVec2(-FLT_MIN, 22.0f))) {
                    m_boneRotOffset[0] = m_boneRotOffset[1] = m_boneRotOffset[2] = 0.0f;
                }
                // [FIX-51] One-click Unparent Selected Bone (Make Root, preserves world pose)
                if (activeRootIdx >= 0 && !m_stress150Bones &&
                    m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(gameObjects[activeRootIdx].skeleton.bones.size())) {
                    auto& selBone = gameObjects[activeRootIdx].skeleton.bones[m_selectedBoneIdx];
                    bool isRoot = (selBone.parentBoneIndex < 0);
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    ImGui::BeginDisabled(isRoot);
                    if (UI::OutlineButton("Unparent Selected Bone (Make Root)", ImVec2(-FLT_MIN, 22.0f), false)) {
                        std::string bName = selBone.name;
                        if (Cogent::Animation::SkeletonSystem::UnparentBone(gameObjects[activeRootIdx].skeleton, m_selectedBoneIdx)) {
                            if (onToast) onToast("Bone Unparented", "Made '" + bName + "' a Root bone", 0);
                        }
                    }
                    ImGui::EndDisabled();
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("ImpSkinW", "Skin Weights", false)) {
                if (UI::BeginPropertyTable("##ImpSkinTbl")) {
                    UI::PropertyRow("Max Inf.");
                    UI::GoldSliderInt("MaxInf", &m_maxSkinInfluences, 1, 8, "%d bones");
                    UI::PropertyRow("Threshold");
                    UI::GoldSliderFloat("WThresh", &m_skinWeightThresh, 0.001f, 0.1f, "%.3f");
                    UI::PropertyRow("Normalize");
                    UI::ToggleSwitch("##NormW", &m_autoNormalizeW);
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("ImpRetarget", "Retargeting", false)) {
                if (UI::BeginPropertyTable("##ImpRetTbl")) {
                    // [OLD CODE] const char* retProfiles[] = { "COGENT Humanoid", "Mixamo", "UE Mannequin", "Quadruped" };
                    const char* retProfiles[] = { "Universal Humanoid (Auto)", "Generic Biped", "Quadruped", "Custom Avatar" };
                    UI::PropertyRow("Profile");
                    ImGui::Combo("##RetProf", &m_retargetProfile, retProfiles, 4);
                    UI::PropertyRow("150-Bone Stress");
                    UI::ToggleSwitch("##Str150", &m_stress150Bones);
                    UI::EndPropertyTable();
                }
                if (activeRootIdx >= 0 && UI::OutlineButton("Auto-Partition Smart Root", ImVec2(-FLT_MIN, 24.0f), false)) {
                    actions.autoPartitionRootIdx = activeRootIdx;
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("ImpScaleGrp", "Import Scale", true)) {
                if (UI::BeginPropertyTable("##ImpScaleTbl")) {
                    UI::PropertyRow("Scale");
                    UI::GoldSliderFloat("ImpScl", &m_importScale, 0.1f, 5.0f, "%.2f");
                    UI::PropertyRow("Convert Z-Up");
                    UI::ToggleSwitch("##ConvZ", &m_convertZUp);
                    UI::PropertyRow("Auto LODs");
                    UI::ToggleSwitch("##AutoLOD", &m_generateLODs);
                    if (m_generateLODs) {
                        UI::PropertyRow("LOD Count");
                        UI::GoldSliderInt("LODCnt", &m_lodCount, 1, 6, "%d");
                    }
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();
        }
        UI::EndStickyScrollBodyAndBeginFooter();

        // Layer 5: Sticky Metallic Gold Primary Action CTA (Ref #9 + Fix-32 Mesh-Fitted Auto-Rig!)
        if (UI::StudioStickyFooterCTA("Apply & Fit Rig")) {
            const int targetIdx = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()))
                ? selectedObjectIndex : activeRootIdx;
            if (targetIdx >= 0) {
                auto& obj = gameObjects[targetIdx];
                obj.skeleton.enabled = true;
                obj.skeleton.archetype = (m_presetIdx == 1) ? RigArchetype::LifeformQuadruped : RigArchetype::Humanoid;
                obj.skeleton.showSkeletonInVP = true;
                if (m_presetIdx == 0 && obj.meshID >= 0 && obj.meshID != MESH_EMPTY) {
                    actions.autoFitMeshActorIdx = targetIdx;
                } else {
                    obj.skeleton.heightMeters = std::clamp(1.75f * m_importScale, 0.8f, 3.0f);
                    Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(obj.skeleton);
                    actions.autoPartitionRootIdx = targetIdx;
                }
            } else {
                if (m_presetIdx == 1) actions.spawnQuadrupedActor = true;
                else actions.spawnHumanoidActor = true;
            }
            (void)assetRegistry;
            (void)skeletonSystem;
            if (onToast) {
                onToast("Skeleton Fitted", m_inspectedAssetName + " (" + std::to_string(bones.size()) + " bones)", 0);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    if (embedded) ImGui::EndChild();
    else ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    return actions;
}

} // namespace Cogent::Editor::UI
