#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AvatarMappingScene.hpp"
#include "ThemeComponents.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Cogent::Editor::UI {

namespace {

namespace C  = Theme::Colors;
namespace UI = Cogent::UI;

// Draws either a solid ring (required bone) or dashed ring (optional bone) matching Unity's Avatar Config UI
void DrawAvatarSlotDot(ImDrawList* dl, ImVec2 center, float radius, bool isRequired, bool isMapped, bool isSelected) {
    ImU32 col = isMapped ? IM_COL32(34, 211, 94, 255)
                         : (isRequired ? IM_COL32(239, 68, 68, 255) : IM_COL32(130, 140, 155, 210));
    ImU32 fillBg = IM_COL32(18, 28, 24, 225);

    if (isSelected) {
        dl->AddCircle(center, radius + 4.5f, IM_COL32(245, 196, 81, 255), 24, 2.2f);
        dl->AddCircleFilled(center, radius + 3.0f, IM_COL32(245, 196, 81, 55), 24);
    }

    dl->AddCircleFilled(center, radius, fillBg, 20);
    if (isRequired) {
        dl->AddCircle(center, radius, col, 24, 2.0f);
    } else {
        // Dashed circle for optional bone
        constexpr int kDashes = 10;
        const float step = 6.2831853f / static_cast<float>(kDashes);
        for (int d = 0; d < kDashes; ++d) {
            float a0 = d * step;
            float a1 = a0 + step * 0.56f;
            dl->PathClear();
            dl->PathArcTo(center, radius, a0, a1, 4);
            dl->PathStroke(col, 0, 1.8f);
        }
    }
    if (isMapped || isRequired) {
        dl->AddCircleFilled(center, radius * 0.44f, col, 14);
    }
}

struct SilhouetteDotDef {
    HumanoidBoneSlot slot;
    float nx; // Normalized 0..1 inside silhouette canvas
    float ny;
    float r;
};

// Draws crisp Unity-style green outline humanoid silhouette (Body / Head / Left Hand / Right Hand / Legs & Feet)
void DrawSilhouetteArtwork(ImDrawList* dl, ImVec2 cMin, ImVec2 cSz, int viewMode, bool avatarValid) {
    ImU32 lineCol = avatarValid ? IM_COL32(42, 185, 78, 220) : IM_COL32(165, 92, 62, 220);
    ImU32 fillCol = avatarValid ? IM_COL32(26, 78, 42, 72)   : IM_COL32(82, 40, 32, 65);
    auto P = [&](float nx, float ny) -> ImVec2 {
        return ImVec2(cMin.x + nx * cSz.x, cMin.y + ny * cSz.y);
    };

    if (viewMode == 0) {
        // Full Body Silhouette (Unity-style anatomical contour with full feet & generous bottom margin!)
        // Head oval
        dl->AddCircleFilled(P(0.50f, 0.115f), cSz.y * 0.062f, fillCol, 28);
        dl->AddCircle(P(0.50f, 0.115f), cSz.y * 0.062f, lineCol, 28, 1.8f);

        // Torso polygon
        ImVec2 torso[8] = {
            P(0.468f, 0.180f), P(0.532f, 0.180f),
            P(0.580f, 0.220f), P(0.566f, 0.465f),
            P(0.542f, 0.510f), P(0.458f, 0.510f),
            P(0.434f, 0.465f), P(0.420f, 0.220f)
        };
        dl->AddConvexPolyFilled(torso, 8, fillCol);
        dl->AddPolyline(torso, 8, lineCol, ImDrawFlags_Closed, 1.6f);

        // Left & Right Arms (angled cleanly downward in reference posture)
        ImVec2 lArm[4] = { P(0.420f, 0.220f), P(0.388f, 0.240f), P(0.295f, 0.525f), P(0.336f, 0.540f) };
        ImVec2 rArm[4] = { P(0.580f, 0.220f), P(0.612f, 0.240f), P(0.705f, 0.525f), P(0.664f, 0.540f) };
        dl->AddConvexPolyFilled(lArm, 4, fillCol); dl->AddPolyline(lArm, 4, lineCol, ImDrawFlags_Closed, 1.5f);
        dl->AddConvexPolyFilled(rArm, 4, fillCol); dl->AddPolyline(rArm, 4, lineCol, ImDrawFlags_Closed, 1.5f);

        // Left & Right Legs + Distinct Feet/Toes Outlines (zero bottom clipping!)
        ImVec2 lLeg[4]  = { P(0.438f, 0.505f), P(0.492f, 0.510f), P(0.484f, 0.835f), P(0.426f, 0.835f) };
        ImVec2 rLeg[4]  = { P(0.508f, 0.510f), P(0.562f, 0.505f), P(0.574f, 0.835f), P(0.516f, 0.835f) };
        ImVec2 lFoot[4] = { P(0.426f, 0.835f), P(0.484f, 0.835f), P(0.480f, 0.918f), P(0.405f, 0.918f) };
        ImVec2 rFoot[4] = { P(0.516f, 0.835f), P(0.574f, 0.835f), P(0.595f, 0.918f), P(0.520f, 0.918f) };
        dl->AddConvexPolyFilled(lLeg,  4, fillCol); dl->AddPolyline(lLeg,  4, lineCol, ImDrawFlags_Closed, 1.5f);
        dl->AddConvexPolyFilled(rLeg,  4, fillCol); dl->AddPolyline(rLeg,  4, lineCol, ImDrawFlags_Closed, 1.5f);
        dl->AddConvexPolyFilled(lFoot, 4, fillCol); dl->AddPolyline(lFoot, 4, lineCol, ImDrawFlags_Closed, 1.5f);
        dl->AddConvexPolyFilled(rFoot, 4, fillCol); dl->AddPolyline(rFoot, 4, lineCol, ImDrawFlags_Closed, 1.5f);
    } else if (viewMode == 1) {
        // Head close-up silhouette
        dl->AddCircleFilled(P(0.50f, 0.44f), cSz.y * 0.27f, fillCol, 36);
        dl->AddCircle(P(0.50f, 0.44f), cSz.y * 0.27f, lineCol, 36, 2.0f);
        ImVec2 neck[4] = { P(0.41f, 0.68f), P(0.59f, 0.68f), P(0.63f, 0.88f), P(0.37f, 0.88f) };
        dl->AddConvexPolyFilled(neck, 4, fillCol);
        dl->AddPolyline(neck, 4, lineCol, ImDrawFlags_Closed, 1.8f);
    } else if (viewMode == 4) {
        // Dedicated Legs & Feet close-up silhouette (Pelvis + Thighs + Knees + Ankles + Feet/Toes)
        ImVec2 pelvis[6] = {
            P(0.38f, 0.08f), P(0.62f, 0.08f),
            P(0.64f, 0.20f), P(0.54f, 0.26f),
            P(0.46f, 0.26f), P(0.36f, 0.20f)
        };
        dl->AddConvexPolyFilled(pelvis, 6, fillCol);
        dl->AddPolyline(pelvis, 6, lineCol, ImDrawFlags_Closed, 1.8f);

        ImVec2 lThigh[4] = { P(0.37f, 0.21f), P(0.47f, 0.24f), P(0.46f, 0.51f), P(0.38f, 0.51f) };
        ImVec2 rThigh[4] = { P(0.53f, 0.24f), P(0.63f, 0.21f), P(0.62f, 0.51f), P(0.54f, 0.51f) };
        ImVec2 lShin[4]  = { P(0.38f, 0.51f), P(0.46f, 0.51f), P(0.45f, 0.77f), P(0.38f, 0.77f) };
        ImVec2 rShin[4]  = { P(0.54f, 0.51f), P(0.62f, 0.51f), P(0.62f, 0.77f), P(0.55f, 0.77f) };
        ImVec2 lFoot[4]  = { P(0.38f, 0.77f), P(0.45f, 0.77f), P(0.45f, 0.91f), P(0.32f, 0.91f) };
        ImVec2 rFoot[4]  = { P(0.55f, 0.77f), P(0.62f, 0.77f), P(0.68f, 0.91f), P(0.55f, 0.91f) };
        dl->AddConvexPolyFilled(lThigh, 4, fillCol); dl->AddPolyline(lThigh, 4, lineCol, ImDrawFlags_Closed, 1.6f);
        dl->AddConvexPolyFilled(rThigh, 4, fillCol); dl->AddPolyline(rThigh, 4, lineCol, ImDrawFlags_Closed, 1.6f);
        dl->AddConvexPolyFilled(lShin,  4, fillCol); dl->AddPolyline(lShin,  4, lineCol, ImDrawFlags_Closed, 1.6f);
        dl->AddConvexPolyFilled(rShin,  4, fillCol); dl->AddPolyline(rShin,  4, lineCol, ImDrawFlags_Closed, 1.6f);
        dl->AddConvexPolyFilled(lFoot,  4, fillCol); dl->AddPolyline(lFoot,  4, lineCol, ImDrawFlags_Closed, 1.6f);
        dl->AddConvexPolyFilled(rFoot,  4, fillCol); dl->AddPolyline(rFoot,  4, lineCol, ImDrawFlags_Closed, 1.6f);

        // Subtle Left / Right orientation cues on top corners
        dl->AddText(P(0.28f, 0.08f), IM_COL32(140, 175, 150, 200), "L");
        dl->AddText(P(0.70f, 0.08f), IM_COL32(140, 175, 150, 200), "R");
    } else {
        // Hand silhouette (mirrored for Left=2 vs Right=3)
        float dir = (viewMode == 2) ? 1.0f : -1.0f;
        auto HP = [&](float dx, float ny) -> ImVec2 {
            return P(0.50f + dx * dir, ny);
        };
        ImVec2 palm[5] = {
            HP(-0.14f, 0.84f), HP(0.14f, 0.84f), HP(0.18f, 0.52f), HP(-0.02f, 0.46f), HP(-0.18f, 0.56f)
        };
        dl->AddConvexPolyFilled(palm, 5, fillCol);
        dl->AddPolyline(palm, 5, lineCol, ImDrawFlags_Closed, 1.8f);
        // 5 Finger capsules
        const float fx[5]  = { -0.22f, -0.11f,  0.00f,  0.10f,  0.19f };
        const float fy0[5] = {  0.60f,  0.48f,  0.46f,  0.49f,  0.54f };
        const float fy1[5] = {  0.34f,  0.15f,  0.11f,  0.16f,  0.25f };
        for (int f = 0; f < 5; ++f) {
            dl->AddLine(HP(fx[f], fy0[f]), HP(fx[f] + (f == 0 ? -0.07f : 0.0f), fy1[f]), lineCol, 8.0f);
        }
    }
}

std::vector<SilhouetteDotDef> GetDotsForView(int viewMode) {
    if (viewMode == 0) {
        return {
            { HumanoidBoneSlot::Head,          0.50f, 0.130f, 8.0f },
            { HumanoidBoneSlot::Neck,          0.50f, 0.198f, 6.2f },
            { HumanoidBoneSlot::UpperChest,    0.50f, 0.268f, 6.2f },
            { HumanoidBoneSlot::Chest,         0.50f, 0.340f, 6.8f },
            { HumanoidBoneSlot::Spine,         0.50f, 0.412f, 7.2f },
            { HumanoidBoneSlot::Hips,          0.50f, 0.488f, 8.0f },
            { HumanoidBoneSlot::LeftShoulder,  0.448f, 0.222f, 5.8f },
            { HumanoidBoneSlot::LeftUpperArm,  0.398f, 0.246f, 7.2f },
            { HumanoidBoneSlot::LeftLowerArm,  0.350f, 0.388f, 7.2f },
            { HumanoidBoneSlot::LeftHand,      0.308f, 0.530f, 7.2f },
            { HumanoidBoneSlot::RightShoulder, 0.552f, 0.222f, 5.8f },
            { HumanoidBoneSlot::RightUpperArm, 0.602f, 0.246f, 7.2f },
            { HumanoidBoneSlot::RightLowerArm, 0.650f, 0.388f, 7.2f },
            { HumanoidBoneSlot::RightHand,     0.692f, 0.530f, 7.2f },
            { HumanoidBoneSlot::LeftUpperLeg,  0.460f, 0.522f, 7.2f },
            { HumanoidBoneSlot::LeftLowerLeg,  0.455f, 0.680f, 7.2f },
            { HumanoidBoneSlot::LeftFoot,      0.452f, 0.828f, 7.2f },
            { HumanoidBoneSlot::LeftToes,      0.428f, 0.896f, 5.8f },
            { HumanoidBoneSlot::RightUpperLeg, 0.540f, 0.522f, 7.2f },
            { HumanoidBoneSlot::RightLowerLeg, 0.545f, 0.680f, 7.2f },
            { HumanoidBoneSlot::RightFoot,     0.548f, 0.828f, 7.2f },
            { HumanoidBoneSlot::RightToes,     0.572f, 0.896f, 5.8f }
        };
    }
    if (viewMode == 1) {
        return {
            { HumanoidBoneSlot::Head,     0.50f, 0.44f, 10.0f },
            { HumanoidBoneSlot::Neck,     0.50f, 0.78f,  9.0f },
            { HumanoidBoneSlot::Jaw,      0.50f, 0.60f,  8.0f },
            { HumanoidBoneSlot::LeftEye,  0.40f, 0.37f,  8.0f },
            { HumanoidBoneSlot::RightEye, 0.60f, 0.37f,  8.0f }
        };
    }
    if (viewMode == 4) {
        return {
            { HumanoidBoneSlot::Hips,          0.50f, 0.145f, 9.0f },
            { HumanoidBoneSlot::LeftUpperLeg,  0.42f, 0.235f, 8.5f },
            { HumanoidBoneSlot::RightUpperLeg, 0.58f, 0.235f, 8.5f },
            { HumanoidBoneSlot::LeftLowerLeg,  0.42f, 0.505f, 8.5f },
            { HumanoidBoneSlot::RightLowerLeg, 0.58f, 0.505f, 8.5f },
            { HumanoidBoneSlot::LeftFoot,      0.415f, 0.765f, 8.5f },
            { HumanoidBoneSlot::RightFoot,     0.585f, 0.765f, 8.5f },
            { HumanoidBoneSlot::LeftToes,      0.365f, 0.880f, 7.5f },
            { HumanoidBoneSlot::RightToes,     0.635f, 0.880f, 7.5f }
        };
    }
    const bool isLeft = (viewMode == 2);
    const float dir = isLeft ? 1.0f : -1.0f;
    const int base = isLeft ? static_cast<int>(HumanoidBoneSlot::LeftThumbProximal)
                            : static_cast<int>(HumanoidBoneSlot::RightThumbProximal);
    std::vector<SilhouetteDotDef> dots;
    dots.push_back({ isLeft ? HumanoidBoneSlot::LeftHand : HumanoidBoneSlot::RightHand, 0.50f, 0.78f, 9.0f });
    const float fx[5]  = { -0.23f, -0.11f,  0.00f,  0.10f,  0.19f };
    const float fy0[5] = {  0.56f,  0.46f,  0.44f,  0.47f,  0.52f };
    const float fy1[5] = {  0.34f,  0.16f,  0.12f,  0.17f,  0.26f };
    for (int f = 0; f < 5; ++f) {
        for (int s = 0; s < 3; ++s) {
            float t = static_cast<float>(s) * 0.48f;
            float nx = 0.50f + (fx[f] + (f == 0 ? -0.06f * t : 0.0f)) * dir;
            float ny = fy0[f] + (fy1[f] - fy0[f]) * t;
            dots.push_back({ static_cast<HumanoidBoneSlot>(base + f * 3 + s), nx, ny, 6.0f });
        }
    }
    return dots;
}

} // anonymous namespace

Cogent::Renderer::ModelPreviewRequest AvatarMappingScene::BuildLockedTPosePreviewRequest(
    const std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::vector<Model>& sceneMeshes) const
{
    Cogent::Renderer::ModelPreviewRequest req{};
    req.active = m_visibleLastFrame;
    if (!req.active) return req;

    int targetIdx = m_lastTargetActorIdx;
    if (targetIdx < 0 || targetIdx >= static_cast<int>(gameObjects.size()) || gameObjects[targetIdx].meshID < 0) {
        if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
            gameObjects[selectedObjectIndex].meshID >= 0) {
            targetIdx = selectedObjectIndex;
        } else {
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (gameObjects[i].skeleton.enabled && gameObjects[i].meshID >= 0) { targetIdx = i; break; }
            }
        }
    }

    float zOff = 0.0f;
    if (targetIdx >= 0 && gameObjects[targetIdx].meshID >= 0 &&
        gameObjects[targetIdx].meshID < static_cast<int>(sceneMeshes.size())) {
        zOff = -sceneMeshes[gameObjects[targetIdx].meshID].getLocalAabbMin().z;
    }

    const float yawRad   = glm::radians(m_camYawDeg);
    const float pitchRad = glm::radians(m_camPitchDeg);
    const glm::vec3 camPos = m_camTarget + glm::vec3(
        std::cos(pitchRad) * std::sin(yawRad) * m_camDistance,
        -std::cos(pitchRad) * std::cos(yawRad) * m_camDistance,
        std::sin(pitchRad) * m_camDistance
    );
    glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
    glm::mat4 proj = glm::perspective(glm::radians(40.0f), 1.0f, 0.05f, 60.0f);
    proj[1][1] *= -1.0f;

    req.actorIndex    = targetIdx;
    req.showMesh      = true;
    req.showFloorGrid = m_showGrid;
    req.shadeMode     = m_shadeMode;
    req.cameraPos     = camPos;
    req.viewMatrix    = view;
    req.projMatrix    = proj;
    req.modelZOffset  = zOff;
    req.useSkinning   = !m_calibSkinMatrices.empty();
    req.skinMatrices  = req.useSkinning ? &m_calibSkinMatrices : nullptr;
    return req;
}

void AvatarMappingScene::RenderImGui(
    bool* pOpen,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    VkDescriptorSet isolatedPreviewTexture,
    const std::vector<Model>* sceneMeshes,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    bool embedded)
{
    if (!embedded && (!pOpen || !*pOpen)) return;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##AvatarMapEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Humanoid Avatar & T-Pose Calibration", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    m_visibleThisFrame = true;

    // Resolve target rigged actor (prefer selected rigged actor, fallback to first rigged actor)
    int targetIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].skeleton.enabled) {
        targetIdx = selectedObjectIndex;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled) { targetIdx = i; break; }
        }
    }
    m_lastTargetActorIdx = targetIdx;

    if (targetIdx >= 0 && !gameObjects[targetIdx].skeleton.humanoidAvatar.configured &&
        !gameObjects[targetIdx].skeleton.bones.empty()) {
        Cogent::Animation::SkeletonSystem::AutoMapHumanoidAvatar(gameObjects[targetIdx].skeleton);
    }

    // Always evaluate STRICTLY LOCKED T-Pose Calibration Pose into isolated preview buffers (0 animation playback!)
    if (targetIdx >= 0) {
        Cogent::Animation::SkeletonSystem::EvaluateAvatarCalibrationPose(
            gameObjects[targetIdx], (m_subTab == 1), m_calibSkinMatrices, m_calibBoneLocalPos);
    } else {
        m_calibSkinMatrices.clear();
        m_calibBoneLocalPos.clear();
    }

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = std::clamp(totalW * 0.42f, 330.0f, 440.0f);
    const float leftW  = std::max(180.0f, totalW - rightW);

    // =========================================================================
    // 1. LEFT PANE: LOCKED T-POSE ISOLATED 3D MODEL PREVIEW STAGE
    // =========================================================================
    ImGui::BeginChild("##AvatarTPoseVP", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 vMin = ImGui::GetCursorScreenPos();
        ImVec2 vSz  = ImGui::GetContentRegionAvail();
        vSz.x = std::max(80.0f, vSz.x);
        vSz.y = std::max(80.0f, vSz.y);
        ImVec2 vMax(vMin.x + vSz.x, vMin.y + vSz.y);
        dl->PushClipRect(vMin, vMax, true);
        dl->AddRectFilled(vMin, vMax, C::ToU32(C::Hex(0x111318)));

        float modelZOffset = 0.0f;
        float modelHeight  = 1.80f;
        if (targetIdx >= 0) {
            const auto& act = gameObjects[targetIdx];
            if (sceneMeshes && act.meshID >= 0 && act.meshID < static_cast<int>(sceneMeshes->size())) {
                glm::vec3 bMin = (*sceneMeshes)[act.meshID].getLocalAabbMin();
                glm::vec3 bMax = (*sceneMeshes)[act.meshID].getLocalAabbMax();
                modelZOffset = -bMin.z;
                modelHeight  = std::clamp(bMax.z - bMin.z, 0.4f, 6.0f);
            }
            if (m_lastAutoFrameId != act.id) {
                m_lastAutoFrameId = act.id;
                m_camTarget   = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
                m_camDistance = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
                m_camYawDeg   = 0.0f;
                m_camPitchDeg = 8.0f;
            }
        }

        const float tbW = 196.0f;
        ImVec2 tbMin(vMax.x - tbW - 8.0f, vMin.y + 8.0f);
        ImVec2 tbMax(vMax.x - 8.0f, vMin.y + 34.0f);
        ImGuiIO& io = ImGui::GetIO();
        bool overTb = (io.MousePos.x >= tbMin.x && io.MousePos.x <= tbMax.x &&
                       io.MousePos.y >= tbMin.y && io.MousePos.y <= tbMax.y);
        bool vpHov  = ImGui::IsWindowHovered() && !overTb;

        ImVec2 uv0(0.0f, 0.0f), uv1(1.0f, 1.0f);
        float vpAspect = vSz.x / std::max(1.0f, vSz.y);
        if (1.0f > vpAspect) {
            uv0.x = 0.5f - vpAspect * 0.5f;
            uv1.x = 0.5f + vpAspect * 0.5f;
        } else if (vpAspect > 1.0f) {
            float keep = 1.0f / vpAspect;
            uv0.y = 0.5f - keep * 0.5f;
            uv1.y = 0.5f + keep * 0.5f;
        }

        if (isolatedPreviewTexture != VK_NULL_HANDLE) {
            dl->AddImage((ImTextureID)isolatedPreviewTexture, vMin, vMax, uv0, uv1);
        }

        if (vpHov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg  -= io.MouseDelta.x * 0.45f;
                m_camPitchDeg = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.35f, -75.0f, 80.0f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                float yr = glm::radians(m_camYawDeg);
                glm::vec3 rightDir(std::cos(yr), std::sin(yr), 0.0f);
                float ps = m_camDistance * 0.0022f;
                m_camTarget -= rightDir * (io.MouseDelta.x * ps);
                m_camTarget.z += io.MouseDelta.y * ps;
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance * std::pow(0.88f, io.MouseWheel), 0.45f, 18.0f);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_F)) {
                m_camTarget   = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
                m_camDistance = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
                m_camYawDeg   = 0.0f;
                m_camPitchDeg = 8.0f;
            }
        }

        // 3D Bone Overlay locked to Calibration T-Pose (highlights currently selected Avatar Slot!)
        if (m_showBonesOverlay && targetIdx >= 0 && !m_calibBoneLocalPos.empty()) {
            float yr = glm::radians(m_camYawDeg), pr = glm::radians(m_camPitchDeg);
            glm::vec3 camPos = m_camTarget + glm::vec3(
                std::cos(pr) * std::sin(yr) * m_camDistance,
                -std::cos(pr) * std::cos(yr) * m_camDistance,
                std::sin(pr) * m_camDistance);
            glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
            glm::mat4 proj = glm::perspective(glm::radians(40.0f), 1.0f, 0.05f, 60.0f);
            proj[1][1] *= -1.0f;
            glm::mat4 vpMat = proj * view;

            auto projPt = [&](const glm::vec3& sp, ImVec2& out) -> bool {
                glm::vec4 clip = vpMat * glm::vec4(sp, 1.0f);
                if (clip.w <= 0.05f) return false;
                glm::vec3 ndc = glm::vec3(clip) / clip.w;
                float tx = ndc.x * 0.5f + 0.5f;
                float ty = ndc.y * 0.5f + 0.5f;
                out.x = vMin.x + ((tx - uv0.x) / std::max(0.001f, uv1.x - uv0.x)) * vSz.x;
                out.y = vMin.y + ((ty - uv0.y) / std::max(0.001f, uv1.y - uv0.y)) * vSz.y;
                return (out.x >= vMin.x - 30.0f && out.x <= vMax.x + 30.0f && out.y >= vMin.y - 30.0f && out.y <= vMax.y + 30.0f);
            };

            const auto& skel = gameObjects[targetIdx].skeleton;
            const int selBone = (m_selectedSlot >= 0 && m_selectedSlot < kHumanoidSlotCount)
                ? skel.humanoidAvatar.boneIndices[m_selectedSlot] : -1;

            for (size_t i = 0; i < skel.bones.size() && i < m_calibBoneLocalPos.size(); ++i) {
                ImVec2 pb;
                if (!projPt(m_calibBoneLocalPos[i] + glm::vec3(0.0f, 0.0f, modelZOffset), pb)) continue;
                int par = skel.bones[i].parentBoneIndex;
                if (par >= 0 && par < static_cast<int>(m_calibBoneLocalPos.size())) {
                    ImVec2 pa;
                    if (projPt(m_calibBoneLocalPos[par] + glm::vec3(0.0f, 0.0f, modelZOffset), pa)) {
                        bool hi = (static_cast<int>(i) == selBone || par == selBone);
                        dl->AddLine(pa, pb, hi ? IM_COL32(34, 211, 94, 240) : IM_COL32(212, 175, 55, 130), hi ? 2.6f : 1.4f);
                    }
                }
                bool isSel = (static_cast<int>(i) == selBone);
                if (isSel) {
                    dl->AddCircle(pb, 11.0f, IM_COL32(245, 196, 81, 255), 20, 2.0f);
                    dl->AddCircleFilled(pb, 5.5f, IM_COL32(34, 211, 94, 255), 14);
                } else {
                    dl->AddCircleFilled(pb, 2.8f, IM_COL32(212, 175, 55, 190), 10);
                }
            }
        }

        // Top-Left Locked T-Pose Calibration Badge (dynamically sized to never clip text!)
        const char* modeLbl  = (m_subTab == 0) ? "LOCKED T-POSE CALIBRATION MODE" : "AVATAR MUSCLES PREVIEW MODE";
        const char* actorLbl = (targetIdx >= 0) ? gameObjects[targetIdx].name.c_str() : "Select a Rigged Character";
        const float badgeW   = std::min(vSz.x - 160.0f,
            std::max(230.0f, std::max(ImGui::CalcTextSize(modeLbl).x, ImGui::CalcTextSize(actorLbl).x) + 22.0f));
        dl->AddRectFilled(ImVec2(vMin.x + 8.0f, vMin.y + 8.0f), ImVec2(vMin.x + 8.0f + badgeW, vMin.y + 46.0f),
                          C::ToU32(C::Hex(0x0B0C0E, 0.80f)), 4.0f);
        dl->AddText(ImVec2(vMin.x + 14.0f, vMin.y + 11.0f), IM_COL32(34, 211, 94, 255), modeLbl);
        dl->AddText(ImVec2(vMin.x + 14.0f, vMin.y + 27.0f), C::ToU32(C::GoldHover), actorLbl);

        // Top-Right Compact Studio Controls
        dl->AddRectFilled(ImVec2(tbMin.x - 4.0f, tbMin.y - 3.0f), ImVec2(tbMax.x + 4.0f, tbMax.y + 3.0f), C::ToU32(C::Hex(0x0E1014, 0.80f)), 5.0f);
        ImGui::SetCursorScreenPos(tbMin);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        if (UI::OutlineButton(UI::Icons::Magnet, ImVec2(26.0f, 24.0f), m_showGrid)) m_showGrid = !m_showGrid;
        ImGui::SameLine();
        const char* shLbls[3] = { "Clay", "Lit", "Tex" };
        if (UI::OutlineButton(shLbls[std::clamp(m_shadeMode, 0, 2)], ImVec2(48.0f, 24.0f), m_shadeMode != 2)) {
            m_shadeMode = (m_shadeMode + 1) % 3;
        }
        ImGui::SameLine();
        if (UI::OutlineButton(UI::Icons::Pin, ImVec2(26.0f, 24.0f), m_showBonesOverlay)) m_showBonesOverlay = !m_showBonesOverlay;
        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::Refresh, ImVec2(26.0f, 24.0f))) {
            m_camTarget   = glm::vec3(0.0f, 0.0f, modelHeight * 0.52f);
            m_camDistance = std::clamp(modelHeight * 1.65f, 1.2f, 12.0f);
            m_camYawDeg   = 0.0f;
            m_camPitchDeg = 8.0f;
        }
        ImGui::PopStyleVar();
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 2. RIGHT PANE: UNITY-STYLE AVATAR INSPECTOR (Mapping | Muscles & Settings)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##AvatarInspector", ImVec2(rightW, totalH), true, ImGuiWindowFlags_NoScrollbar);
    {
        if (targetIdx < 0) {
            ImGui::TextColored(C::Warning, "No rigged character found in scene.");
            ImGui::TextWrapped("Import a rigged .fbx/.glb character or add a Skeleton Rig component to configure its Universal Humanoid Avatar & T-Pose.");
        } else {
            auto& actor = gameObjects[targetIdx];
            auto& skel  = actor.skeleton;
            auto& av    = skel.humanoidAvatar;

            int reqOk = 0, totalOk = 0;
            bool avatarValid = Cogent::Animation::SkeletonSystem::ValidateHumanoidAvatar(skel, &reqOk, &totalOk);

            // Header: Avatar Title + Required Validation Pill
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "%s Avatar", actor.name.c_str());
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine();
            ImGui::TextColored(avatarValid ? C::Success : C::Danger, "(%d/15 Req | %d Total)", reqOk, totalOk);

            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            // Segmented Unity Top Tabs: [ Mapping ] [ Muscles & Settings ]
            const float tabW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
            if (m_subTab == 0 ? UI::PrimaryButton("Mapping", ImVec2(tabW, 24.0f))
                              : UI::OutlineButton("Mapping", ImVec2(tabW, 24.0f), false)) {
                m_subTab = 0;
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (m_subTab == 1 ? UI::PrimaryButton("Muscles & Settings", ImVec2(tabW, 24.0f))
                              : UI::OutlineButton("Muscles & Settings", ImVec2(tabW, 24.0f), false)) {
                m_subTab = 1;
            }

            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            if (m_subTab == 0) {
                // --- A. INTERACTIVE UNITY-STYLE SILHOUETTE DIAGRAM ---
                const float silH = std::clamp(totalH * 0.34f, 195.0f, 275.0f);
                ImVec2 sMin = ImGui::GetCursorScreenPos();
                ImVec2 sSz(ImGui::GetContentRegionAvail().x, silH);
                ImVec2 sMax(sMin.x + sSz.x, sMin.y + sSz.y);

                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(sMin, sMax, IM_COL32(28, 30, 35, 255), 5.0f);
                dl->AddRect(sMin, sMax, C::ToU32(C::BorderDefault), 5.0f);

                DrawSilhouetteArtwork(dl, sMin, sSz, m_silhouetteView, avatarValid);

                auto dots = GetDotsForView(m_silhouetteView);
                ImGuiIO& io = ImGui::GetIO();
                for (const auto& d : dots) {
                    int sIdx = static_cast<int>(d.slot);
                    ImVec2 ctr(sMin.x + d.nx * sSz.x, sMin.y + d.ny * sSz.y);
                    bool mapped = (av.boneIndices[sIdx] >= 0 && av.boneIndices[sIdx] < static_cast<int>(skel.bones.size()));
                    bool req    = IsRequiredHumanoidSlot(d.slot);
                    bool sel    = (m_selectedSlot == sIdx);
                    DrawAvatarSlotDot(dl, ctr, d.r, req, mapped, sel);

                    float dx = io.MousePos.x - ctr.x;
                    float dy = io.MousePos.y - ctr.y;
                    if (ImGui::IsWindowHovered() && (dx * dx + dy * dy <= (d.r + 4.0f) * (d.r + 4.0f))) {
                        const char* bNm = mapped ? skel.bones[av.boneIndices[sIdx]].name.c_str() : "(Unmapped)";
                        ImGui::SetTooltip("%s (%s)\nBone: %s", HumanoidSlotName(d.slot), req ? "Required" : "Optional", bNm);
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            m_selectedSlot = sIdx;
                            // Auto-reveal leg/arm/torso filter if user clicked a dot on Full Body view
                            if (m_silhouetteView == 0) {
                                if (sIdx >= static_cast<int>(HumanoidBoneSlot::LeftUpperLeg) &&
                                    sIdx <= static_cast<int>(HumanoidBoneSlot::RightToes) &&
                                    m_bodySlotFilter != 0 && m_bodySlotFilter != 3) {
                                    m_bodySlotFilter = 3;
                                } else if (sIdx >= static_cast<int>(HumanoidBoneSlot::LeftShoulder) &&
                                           sIdx <= static_cast<int>(HumanoidBoneSlot::RightHand) &&
                                           m_bodySlotFilter != 0 && m_bodySlotFilter != 2) {
                                    m_bodySlotFilter = 2;
                                }
                            }
                        }
                    }
                }

                // Bottom-Left View Switcher Buttons: Body | Head | Left Hand | Right Hand | Legs & Feet
                /* [OLD CODE - Fix-50: only 4 buttons without dedicated Legs & Feet view]
                const char* viewBtns[4] = { "Body", "Head", "Left Hand", "Right Hand" };
                for (int vb = 0; vb < 4; ++vb) {
                    ImGui::SetCursorScreenPos(ImVec2(sMin.x + 8.0f, sMax.y - (4 - vb) * 23.0f - 6.0f));
                    if (m_silhouetteView == vb
                        ? UI::PrimaryButton(viewBtns[vb], ImVec2(82.0f, 20.0f))
                        : UI::SecondaryButton(viewBtns[vb], ImVec2(82.0f, 20.0f))) {
                        m_silhouetteView = vb;
                    }
                }
                */
                const char* viewBtns[5] = { "Body", "Head", "Left Hand", "Right Hand", "Legs & Feet" };
                for (int vb = 0; vb < 5; ++vb) {
                    ImGui::SetCursorScreenPos(ImVec2(sMin.x + 8.0f, sMax.y - (5 - vb) * 21.0f - 5.0f));
                    if (m_silhouetteView == vb
                        ? UI::PrimaryButton(viewBtns[vb], ImVec2(86.0f, 19.0f))
                        : UI::SecondaryButton(viewBtns[vb], ImVec2(86.0f, 19.0f))) {
                        m_silhouetteView = vb;
                    }
                }

                // Advance cursor cleanly below silhouette box
                ImGui::SetCursorScreenPos(ImVec2(sMin.x, sMax.y + 4.0f));
                ImGui::Dummy(ImVec2(1.0f, 0.0f));

                // Legend Row
                ImGui::TextColored(C::Success, "o"); ImGui::SameLine(0.0f, 4.0f);
                ImGui::TextColored(C::TextMuted, "Optional Bone");
                ImGui::SameLine(0.0f, 14.0f);
                ImGui::TextColored(C::Success, "*"); ImGui::SameLine(0.0f, 4.0f);
                ImGui::TextColored(C::TextMuted, "Required Bone");

                // --- B. ACTION BAR: Auto-Map | Enforce T-Pose | Reset | Clear ---
                const float btn4W = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.25f;
                if (UI::OutlineButton("Auto-Map", ImVec2(btn4W, 23.0f), true)) {
                    int cnt = Cogent::Animation::SkeletonSystem::AutoMapHumanoidAvatar(skel);
                    if (onToast) onToast("Avatar Auto-Mapped", "Mapped " + std::to_string(cnt) + " universal humanoid slots", 0);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::PrimaryButton("Enforce T-Pose", ImVec2(btn4W * 1.25f, 23.0f))) {
                    float errDeg = 0.0f;
                    bool ok = Cogent::Animation::SkeletonSystem::EnforceTPose(skel, &errDeg);
                    if (onToast) {
                        char msg[128];
                        snprintf(msg, sizeof(msg), ok ? "Arms aligned to horizontal T-Pose (err %.2f deg)" : "Map Left/Right UpperArm first!", errDeg);
                        onToast(ok ? "T-Pose Enforced" : "Enforce T-Pose", msg, ok ? 0 : 2);
                    }
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::SecondaryButton("Reset", ImVec2(btn4W * 0.85f, 23.0f))) {
                    Cogent::Animation::SkeletonSystem::ResetAvatarCalibrationPose(skel);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::SecondaryButton("Clear", ImVec2(btn4W * 0.85f, 23.0f))) {
                    av.boneIndices.fill(-1);
                    av.configured = true;
                }

                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                // --- C. MANUAL T-POSE ROTATION ADJUST FOR SELECTED SLOT ---
                if (m_selectedSlot >= 0 && m_selectedSlot < kHumanoidSlotCount) {
                    HumanoidBoneSlot selEnum = static_cast<HumanoidBoneSlot>(m_selectedSlot);
                    int mappedBi = av.boneIndices[m_selectedSlot];
                    ImGui::TextColored(C::GoldHover, "T-Pose Adjust: %s", HumanoidSlotName(selEnum));
                    ImGui::SameLine();
                    ImGui::TextColored(C::TextMuted, "(%s)", (mappedBi >= 0 && mappedBi < static_cast<int>(skel.bones.size()))
                        ? skel.bones[mappedBi].name.c_str() : "Unmapped");

                    ImGui::BeginDisabled(mappedBi < 0);
                    float* eul = &av.tposeEulerOffsetsDeg[m_selectedSlot].x;
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::DragFloat3("##TPoseAdjXYZ", eul, 0.5f, -180.0f, 180.0f, "%.1f deg")) {
                        av.tposeCorrectionQuat[m_selectedSlot] = glm::normalize(glm::quat(glm::radians(av.tposeEulerOffsetsDeg[m_selectedSlot])));
                        av.tposeEnforced = true;
                    }
                    ImGui::EndDisabled();
                }

                ImGui::Separator();

                // Quick section filter chips in Body View so Arms and Legs are 1-click accessible (never buried!)
                if (m_silhouetteView == 0) {
                    const char* filtLbls[4] = { "All", "Torso", "Arms", "Legs" };
                    const float chipW = (ImGui::GetContentRegionAvail().x - 12.0f) * 0.25f;
                    for (int fi = 0; fi < 4; ++fi) {
                        if (fi > 0) ImGui::SameLine(0.0f, 4.0f);
                        if (m_bodySlotFilter == fi
                            ? UI::PrimaryButton(filtLbls[fi], ImVec2(chipW, 20.0f))
                            : UI::SecondaryButton(filtLbls[fi], ImVec2(chipW, 20.0f))) {
                            m_bodySlotFilter = fi;
                        }
                    }
                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                }

                // --- D. SCROLLABLE SLOT MAPPING TABLE (Unity-style rows, always visible scrollbar!) ---
                ImGui::BeginChild("##AvatarSlotList", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
                auto drawSlotRow = [&](HumanoidBoneSlot slot) {
                    int sIdx = static_cast<int>(slot);
                    int curB = av.boneIndices[sIdx];
                    bool mapped = (curB >= 0 && curB < static_cast<int>(skel.bones.size()));
                    bool req    = IsRequiredHumanoidSlot(slot);

                    ImGui::PushID(sIdx);
                    ImVec2 rMin = ImGui::GetCursorScreenPos();
                    ImDrawList* rdl = ImGui::GetWindowDrawList();
                    DrawAvatarSlotDot(rdl, ImVec2(rMin.x + 8.0f, rMin.y + 10.0f), 5.5f, req, mapped, m_selectedSlot == sIdx);
                    ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 20.0f);
                    if (ImGui::Selectable(HumanoidSlotName(slot), m_selectedSlot == sIdx, 0, ImVec2(118.0f, 20.0f))) {
                        m_selectedSlot = sIdx;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    const char* curLbl = mapped ? skel.bones[curB].name.c_str() : "None (Bone)";
                    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - 24.0f));
                    if (ImGui::BeginCombo("##BonePick", curLbl)) {
                        if (ImGui::Selectable("None (Unmapped)", !mapped)) {
                            av.boneIndices[sIdx] = -1;
                        }
                        for (int bi = 0; bi < static_cast<int>(skel.bones.size()); ++bi) {
                            if (ImGui::Selectable(skel.bones[bi].name.c_str(), bi == curB)) {
                                av.boneIndices[sIdx] = bi;
                                av.configured = true;
                                m_selectedSlot = sIdx;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::SameLine(0.0f, 3.0f);
                    if (UI::SecondaryButton("x", ImVec2(19.0f, 19.0f))) {
                        av.boneIndices[sIdx] = -1;
                    }
                    ImGui::PopID();
                };

                if (m_silhouetteView == 0) {
                    if ((m_bodySlotFilter == 0 || m_bodySlotFilter == 1) &&
                        ImGui::CollapsingHeader("Body", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::Hips);
                        drawSlotRow(HumanoidBoneSlot::Spine);
                        drawSlotRow(HumanoidBoneSlot::Chest);
                        drawSlotRow(HumanoidBoneSlot::UpperChest);
                        drawSlotRow(HumanoidBoneSlot::Neck);
                        drawSlotRow(HumanoidBoneSlot::Head);
                    }
                    if ((m_bodySlotFilter == 0 || m_bodySlotFilter == 2) &&
                        ImGui::CollapsingHeader("Left Arm", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::LeftShoulder);
                        drawSlotRow(HumanoidBoneSlot::LeftUpperArm);
                        drawSlotRow(HumanoidBoneSlot::LeftLowerArm);
                        drawSlotRow(HumanoidBoneSlot::LeftHand);
                    }
                    if ((m_bodySlotFilter == 0 || m_bodySlotFilter == 2) &&
                        ImGui::CollapsingHeader("Right Arm", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::RightShoulder);
                        drawSlotRow(HumanoidBoneSlot::RightUpperArm);
                        drawSlotRow(HumanoidBoneSlot::RightLowerArm);
                        drawSlotRow(HumanoidBoneSlot::RightHand);
                    }
                    if ((m_bodySlotFilter == 0 || m_bodySlotFilter == 3) &&
                        ImGui::CollapsingHeader("Left Leg", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::LeftUpperLeg);
                        drawSlotRow(HumanoidBoneSlot::LeftLowerLeg);
                        drawSlotRow(HumanoidBoneSlot::LeftFoot);
                        drawSlotRow(HumanoidBoneSlot::LeftToes);
                    }
                    if ((m_bodySlotFilter == 0 || m_bodySlotFilter == 3) &&
                        ImGui::CollapsingHeader("Right Leg", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::RightUpperLeg);
                        drawSlotRow(HumanoidBoneSlot::RightLowerLeg);
                        drawSlotRow(HumanoidBoneSlot::RightFoot);
                        drawSlotRow(HumanoidBoneSlot::RightToes);
                    }
                } else if (m_silhouetteView == 1) {
                    if (ImGui::CollapsingHeader("Head & Facial Bones", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::Neck);
                        drawSlotRow(HumanoidBoneSlot::Head);
                        drawSlotRow(HumanoidBoneSlot::Jaw);
                        drawSlotRow(HumanoidBoneSlot::LeftEye);
                        drawSlotRow(HumanoidBoneSlot::RightEye);
                    }
                } else if (m_silhouetteView == 4) {
                    if (ImGui::CollapsingHeader("Left Leg & Foot", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::LeftUpperLeg);
                        drawSlotRow(HumanoidBoneSlot::LeftLowerLeg);
                        drawSlotRow(HumanoidBoneSlot::LeftFoot);
                        drawSlotRow(HumanoidBoneSlot::LeftToes);
                    }
                    if (ImGui::CollapsingHeader("Right Leg & Foot", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::RightUpperLeg);
                        drawSlotRow(HumanoidBoneSlot::RightLowerLeg);
                        drawSlotRow(HumanoidBoneSlot::RightFoot);
                        drawSlotRow(HumanoidBoneSlot::RightToes);
                    }
                    if (ImGui::CollapsingHeader("Pelvis Anchor", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(HumanoidBoneSlot::Hips);
                    }
                } else {
                    const bool isL = (m_silhouetteView == 2);
                    const int base = isL ? static_cast<int>(HumanoidBoneSlot::LeftThumbProximal)
                                         : static_cast<int>(HumanoidBoneSlot::RightThumbProximal);
                    if (ImGui::CollapsingHeader(isL ? "Left Hand Fingers" : "Right Hand Fingers", ImGuiTreeNodeFlags_DefaultOpen)) {
                        drawSlotRow(isL ? HumanoidBoneSlot::LeftHand : HumanoidBoneSlot::RightHand);
                        for (int k = 0; k < 15; ++k) {
                            drawSlotRow(static_cast<HumanoidBoneSlot>(base + k));
                        }
                    }
                }
                ImGui::EndChild();
            } else {
                // --- MUSCLES & SETTINGS SUB-TAB (Live Joint Verification!) ---
                ImGui::TextColored(C::TextMuted, "Drag muscle sliders to verify that every mapped joint bends cleanly:");
                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                if (UI::BeginPropertyTable("##MuscleTbl")) {
                    UI::PropertyRow("Spine Front-Back");
                    UI::GoldSliderFloat("MSpine", &av.muscleSpineFrontBack, -1.0f, 1.0f, "%.2f");
                    UI::PropertyRow("Head Turn");
                    UI::GoldSliderFloat("MHead", &av.muscleHeadNodTurn, -1.0f, 1.0f, "%.2f");
                    UI::PropertyRow("Arms Down-Up");
                    UI::GoldSliderFloat("MArms", &av.muscleArmsDownUp, -1.0f, 1.0f, "%.2f");
                    UI::PropertyRow("Legs Open-Close");
                    UI::GoldSliderFloat("MLegs", &av.muscleLegsOpenClose, -1.0f, 1.0f, "%.2f");
                    UI::PropertyRow("Fingers Curl");
                    UI::GoldSliderFloat("MFingers", &av.muscleFingersCurl, -1.0f, 1.0f, "%.2f");
                    UI::EndPropertyTable();
                }
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                if (UI::OutlineButton("Reset All Muscles to Neutral T-Pose", ImVec2(-FLT_MIN, 26.0f), true)) {
                    av.muscleSpineFrontBack = 0.0f;
                    av.muscleHeadNodTurn    = 0.0f;
                    av.muscleArmsDownUp     = 0.0f;
                    av.muscleLegsOpenClose  = 0.0f;
                    av.muscleFingersCurl    = 0.0f;
                }
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                ImGui::TextColored(C::TextMuted, "Status: %s", av.tposeEnforced ? "T-Pose Calibrated & Active for Retargeting" : "Default Bind Reference");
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
}

} // namespace Cogent::Editor::UI
