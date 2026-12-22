#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AeroWaterDock.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include "../../Physics/FluidSolver.hpp"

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

bool Proj3DDepth(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out, float& outDepth) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    outDepth = ndc.z;
    return true;
}

bool Proj3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    float dummy = 0.0f;
    return Proj3DDepth(pt, vp, rMin, rSz, out, dummy);
}

// [FIX-15] Smooth Green (#2ECC71) -> Orange (#F39C12) -> Red (#E74C3C) Surface Pressure Heatmap
ImVec4 PressureHeatmapColor(float t, float alpha = 0.90f) {
    t = std::clamp(t, 0.0f, 1.0f);
    ImVec4 cGreen  = C::Hex(0x2ECC71, alpha);
    ImVec4 cOrange = C::Hex(0xF39C12, alpha);
    ImVec4 cRed    = C::Hex(0xE74C3C, alpha);
    if (t < 0.5f) {
        float u = t * 2.0f;
        return ImVec4(
            cGreen.x + (cOrange.x - cGreen.x) * u,
            cGreen.y + (cOrange.y - cGreen.y) * u,
            cGreen.z + (cOrange.z - cGreen.z) * u,
            alpha
        );
    }
    float u = (t - 0.5f) * 2.0f;
    return ImVec4(
        cOrange.x + (cRed.x - cOrange.x) * u,
        cOrange.y + (cRed.y - cOrange.y) * u,
        cOrange.z + (cRed.z - cOrange.z) * u,
        alpha
    );
}

void Draw3DArrowLabeled(ImDrawList* dl, const glm::vec3& a, const glm::vec3& b, const glm::mat4& vp,
                        const ImVec2& rMin, const ImVec2& rSz, const ImVec4& col, const char* label, float thickness = 2.6f) {
    ImVec2 sa, sb;
    if (!Proj3D(a, vp, rMin, rSz, sa) || !Proj3D(b, vp, rMin, rSz, sb)) return;
    ImU32 ucol = C::ToU32(col);
    dl->AddLine(sa, sb, ucol, thickness);
    ImVec2 d(sb.x - sa.x, sb.y - sa.y);
    float len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len > 6.0f) {
        ImVec2 u(d.x / len, d.y / len);
        ImVec2 n(-u.y, u.x);
        ImVec2 tip = sb;
        ImVec2 p1(sb.x - u.x * 9.0f + n.x * 4.5f, sb.y - u.y * 9.0f + n.y * 4.5f);
        ImVec2 p2(sb.x - u.x * 9.0f - n.x * 4.5f, sb.y - u.y * 9.0f - n.y * 4.5f);
        dl->AddTriangleFilled(tip, p1, p2, ucol);
    }
    if (label && label[0]) {
        dl->AddText(ImVec2(sb.x + 6.0f, sb.y - 7.0f), ucol, label);
    }
}

bool IsAnalyzablePhysicsObject(const GameObject& obj) {
    if (!obj.visible || obj.isLight || obj.meshID < 0) return false;
    if (obj.meshID == MESH_PLANE || obj.surface.tag == SurfaceTagType::Ground) return false;
    if (obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water) return false;
    if (obj.vfx.enabled) return false;
    return true;
}

} // anonymous namespace

// ============================================================================
// [FIX-105] Dedicated 3D Vulkan Character Preview Request for Physics Lab
// ============================================================================
Cogent::Renderer::ModelPreviewRequest AeroWaterDock::BuildPreviewRequest(
    const std::vector<GameObject>& gameObjects,
    int selectedIndex,
    const std::vector<Model>& sceneMeshes) const
{
    Cogent::Renderer::ModelPreviewRequest req{};
    if (!m_visibleLastFrame) return req;

    int targetIdx = -1;
    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
        IsAnalyzablePhysicsObject(gameObjects[static_cast<size_t>(selectedIndex)])) {
        targetIdx = selectedIndex;
    } else {
        // Fallback to first rigged character or analyzable 3D model so Lab always shows a real model when present
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (IsAnalyzablePhysicsObject(gameObjects[static_cast<size_t>(i)]) && gameObjects[static_cast<size_t>(i)].skeleton.enabled) {
                targetIdx = i; break;
            }
        }
        if (targetIdx < 0) {
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (IsAnalyzablePhysicsObject(gameObjects[static_cast<size_t>(i)])) { targetIdx = i; break; }
            }
        }
    }
    if (targetIdx < 0) return req;

    const auto& obj = gameObjects[static_cast<size_t>(targetIdx)];
    if (obj.meshID < 0 || obj.meshID >= static_cast<int>(sceneMeshes.size())) return req;

    const auto& mesh = sceneMeshes[static_cast<size_t>(obj.meshID)];
    const glm::vec3 bMin = mesh.getLocalAabbMin();
    const float zOff = -bMin.z;

    const float yawR   = glm::radians(m_camYawDeg + m_modelTurntableYawDeg);
    const float pitchR = glm::radians(std::clamp(m_camPitchDeg, -60.0f, 75.0f));
    const float dist   = std::clamp(m_camDistance, 0.55f, 14.0f);
    glm::vec3 camOffset(
        std::sin(yawR) * std::cos(pitchR) * dist,
       -std::cos(yawR) * std::cos(pitchR) * dist,
        std::sin(pitchR) * dist);
    glm::vec3 camPos = m_camTarget + camOffset;

    glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
    glm::mat4 proj = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 60.0f);
    proj[1][1] *= -1.0f;

    req.active        = true;
    req.actorIndex    = targetIdx;
    req.showMesh      = true;
    req.showFloorGrid = m_showGrid;
    req.shadeMode     = m_shadeMode;
    req.cameraPos     = camPos;
    req.viewMatrix    = view;
    req.projMatrix    = proj;
    req.modelZOffset  = zOff;
    if (m_hasPreviewPose && !m_previewSkinMatrices.empty()) {
        req.useSkinning  = true;
        req.skinMatrices = &m_previewSkinMatrices;
    } else if (obj.skeleton.enabled && !obj.skeleton.skinMatrices.empty()) {
        req.useSkinning  = true;
        req.skinMatrices = &obj.skeleton.skinMatrices;
    }
    return req;
}

AeroWaterDockActions AeroWaterDock::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Physics::WindSystem& windSystem,
    Cogent::Physics::WaterSystem& waterSystem,
    std::vector<GameObject>& gameObjects,
    int selectedIndex,
    const std::vector<Model>* sceneMeshes,
    bool& showAeroPressureOverlay,
    float gravityZ,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    bool embedded,
    VkDescriptorSet modelPreviewTexture,
    Cogent::Animation::AnimationController* animController)
{
    AeroWaterDockActions act{};
    // [OLD CODE] if (!pOpen || !*pOpen) return act;
    if (!embedded && (!pOpen || !*pOpen)) return act; // [FIX-43] embedded mode ignores standalone open flag
    m_visibleThisFrame = true;

    auto& wCfg  = windSystem.GetConfig();
    auto& wtCfg = waterSystem.GetConfig();
    const auto& wSt  = windSystem.GetStats();
    const auto& wtSt = waterSystem.GetStats();

    const float clampedDt = std::clamp(deltaTime, 0.001f, 0.05f);
    if (m_simRunning) {
        m_simTime += clampedDt;
    }
    if (m_autoSpinModel) {
        m_modelTurntableYawDeg += clampedDt * 42.0f;
        if (m_modelTurntableYawDeg > 180.0f) m_modelTurntableYawDeg -= 360.0f;
    }

    GameObject* selObj = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                          IsAnalyzablePhysicsObject(gameObjects[selectedIndex]))
                             ? &gameObjects[selectedIndex]
                             : nullptr;
    if (!selObj) {
        for (auto& g : gameObjects) {
            if (IsAnalyzablePhysicsObject(g) && g.skeleton.enabled) { selObj = &g; break; }
        }
    }

    // [FIX-105] Auto-frame studio camera & initialize isolated physics actor copy when switching target model
    const int curActorId = selObj ? selObj->id : -1;
    if (curActorId != m_lastActorId) {
        m_lastActorId = curActorId;
        m_isolatedActorId = -1;
        m_hasPreviewPose = false;
        m_previewSkinMatrices.clear();
        m_lastBoneDeflectDeg = 0.0f;
        if (selObj && sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size())) {
            const auto& m = (*sceneMeshes)[static_cast<size_t>(selObj->meshID)];
            const glm::vec3 ext = m.getLocalAabbMax() - m.getLocalAabbMin();
            const float h = std::max(0.25f, ext.z);
            const float r = std::max({ 0.25f, ext.x, ext.y, h });
            m_camTarget   = glm::vec3(0.0f, 0.0f, h * 0.50f);
            m_camDistance = std::clamp(r * 1.65f, 0.85f, 8.5f);
        }
    }

    // [FIX-105] Live Animation Playback + 120 Hz Hair/Cloth/Skirt Bone Physics driven by Wind/Water Direction!
    if (selObj && selObj->skeleton.enabled && !selObj->skeleton.bones.empty()) {
        if (m_isolatedActorId != selObj->id ||
            m_isolatedPhysicsActor.skeleton.bones.size() != selObj->skeleton.bones.size()) {
            m_isolatedPhysicsActor = *selObj;
            m_isolatedPhysicsActor.model = glm::mat4(1.0f);
            m_isolatedActorId = selObj->id;
            // Ensure hair/cloth/skirt/ribbon tags exist so physics immediately responds!
            bool anyTagged = false;
            for (const auto& b : m_isolatedPhysicsActor.skeleton.bones) {
                if (b.physicsTag != BonePhysicsTag::None) { anyTagged = true; break; }
            }
            if (!anyTagged) {
                Cogent::Animation::SkeletonSystem::AutoTagPhysicsBones(m_isolatedPhysicsActor.skeleton);
            }
            Cogent::Animation::SkeletonSystem::ResetToBindPose(m_isolatedPhysicsActor);
        } else {
            // [FIX-114] Keep soft-tissue toggles/sliders & bone tags synced live without resetting 120 Hz velocity!
            m_isolatedPhysicsActor.skeleton.enableBonePhysics     = selObj->skeleton.enableBonePhysics;
            m_isolatedPhysicsActor.skeleton.physicsFeelPreset     = selObj->skeleton.physicsFeelPreset;
            m_isolatedPhysicsActor.skeleton.physicsIntensity      = selObj->skeleton.physicsIntensity;
            m_isolatedPhysicsActor.skeleton.enableChestSoftTissue = selObj->skeleton.enableChestSoftTissue;
            m_isolatedPhysicsActor.skeleton.enableThighSoftTissue = selObj->skeleton.enableThighSoftTissue;
            m_isolatedPhysicsActor.skeleton.softTissueSoftness    = selObj->skeleton.softTissueSoftness;
            m_isolatedPhysicsActor.skeleton.softTissueDamping     = selObj->skeleton.softTissueDamping;
            m_isolatedPhysicsActor.skeleton.softTissueMaxTravelMm = selObj->skeleton.softTissueMaxTravelMm;
            for (size_t bi = 0; bi < selObj->skeleton.bones.size(); ++bi) {
                m_isolatedPhysicsActor.skeleton.bones[bi].physicsTag = selObj->skeleton.bones[bi].physicsTag;
            }
        }

        bool evaluatedClip = false;
        if (m_animPlaying && animController) {
            auto& clips = animController->getClips();
            if (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()) &&
                clips[static_cast<size_t>(m_selectedClipIdx)].hasBoneTracks()) {
                const auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
                const float tStart = c.getEffectiveStart();
                const float tEnd   = std::max(tStart + 0.05f, c.getEffectiveEnd());
                m_animTime += clampedDt;
                if (m_animTime > tEnd) m_animTime = tStart + std::fmod(m_animTime - tStart, tEnd - tStart);
                Cogent::Animation::SkeletonSystem::EvaluateBoneClip(m_isolatedPhysicsActor, c, m_animTime, true, 1.0f, nullptr);
                evaluatedClip = true;
            } else {
                m_animPlaying = false;
            }
        }
        if (!evaluatedClip) {
            Cogent::Animation::SkeletonSystem::ResetToBindPose(m_isolatedPhysicsActor);
        } else {
            // [FIX-114] Keep soft-tissue toggles/sliders & bone tags synced live without resetting 120 Hz velocity!
            m_isolatedPhysicsActor.skeleton.enableBonePhysics     = selObj->skeleton.enableBonePhysics;
            m_isolatedPhysicsActor.skeleton.physicsFeelPreset     = selObj->skeleton.physicsFeelPreset;
            m_isolatedPhysicsActor.skeleton.physicsIntensity      = selObj->skeleton.physicsIntensity;
            m_isolatedPhysicsActor.skeleton.enableChestSoftTissue = selObj->skeleton.enableChestSoftTissue;
            m_isolatedPhysicsActor.skeleton.enableThighSoftTissue = selObj->skeleton.enableThighSoftTissue;
            m_isolatedPhysicsActor.skeleton.softTissueSoftness    = selObj->skeleton.softTissueSoftness;
            m_isolatedPhysicsActor.skeleton.softTissueDamping     = selObj->skeleton.softTissueDamping;
            m_isolatedPhysicsActor.skeleton.softTissueMaxTravelMm = selObj->skeleton.softTissueMaxTravelMm;
            for (size_t bi = 0; bi < selObj->skeleton.bones.size(); ++bi) {
                m_isolatedPhysicsActor.skeleton.bones[bi].physicsTag = selObj->skeleton.bones[bi].physicsTag;
            }
        }

        if (m_liveBonePhysics && m_simRunning) {
            // Rotate effective flow vector by -m_modelTurntableYawDeg so rotating the model visibly changes wind/water impact on hair & cloth!
            Cogent::Physics::WindSystem labWind;
            labWind.GetConfig() = wCfg;
            labWind.GetConfig().enabled = true;
            if (m_activeTab == 1) {
                labWind.GetConfig().azimuthDeg = wtCfg.flowAzimuthDeg - m_modelTurntableYawDeg;
                labWind.GetConfig().pitchDeg   = 0.0f;
                labWind.GetConfig().baseSpeed  = std::max(1.5f, wtCfg.flowSpeed * 4.5f);
            } else {
                labWind.GetConfig().azimuthDeg = wCfg.azimuthDeg - m_modelTurntableYawDeg;
            }
            Cogent::Animation::SoftTissueStats stStats{};
            Cogent::Animation::SkeletonSystem::StepSpringBoneXPBD(
                m_isolatedPhysicsActor, clampedDt, &labWind, m_simTime, &m_lastBoneDeflectDeg, nullptr, &stStats);
            m_lastChestDispMm = stStats.maxChestDispMm;
            m_lastThighDispMm = stStats.maxThighDispMm;
        } else {
            m_lastBoneDeflectDeg = 0.0f;
            m_lastChestDispMm    = 0.0f;
            m_lastThighDispMm    = 0.0f;
        }
        m_previewSkinMatrices = m_isolatedPhysicsActor.skeleton.skinMatrices;
        m_hasPreviewPose = !m_previewSkinMatrices.empty();
    } else {
        m_hasPreviewPose = false;
        m_lastBoneDeflectDeg = 0.0f;
    }

    // [FIX-15 / FIX-105] Real Physical Quantities for the Selected/Imported Object (Wind OR Water Current Direction!)
    const float gMag      = std::abs(gravityZ);
    const float speedMs   = std::max(0.0f, wCfg.baseSpeed);
    const glm::vec3 baseFlowDir = (m_activeTab == 1)
        ? wtCfg.getFlowDirection()
        : ((glm::length(windSystem.getBaseWindDirection()) > 1e-4f)
            ? glm::normalize(windSystem.getBaseWindDirection())
            : glm::vec3(1.0f, 0.0f, 0.0f));
    // Apply relative turntable yaw so force vectors & streamlines physically rotate relative to the model!
    const float relYawR   = glm::radians(-m_modelTurntableYawDeg);
    const glm::mat3 relR  = glm::mat3(glm::rotate(glm::mat4(1.0f), relYawR, glm::vec3(0.0f, 0.0f, 1.0f)));
    const glm::vec3 wDir  = glm::normalize(relR * baseFlowDir);
    const float rhoFluid  = (m_activeTab == 1) ? 1000.0f : std::max(0.1f, m_airDensity);
    const float flowSpeed = (m_activeTab == 1) ? std::max(0.1f, wtCfg.flowSpeed) : speedMs;
    const float qPa       = 0.5f * rhoFluid * flowSpeed * flowSpeed; // Dynamic stagnation pressure (Pa)
    constexpr float kMaxPressureRefPa = 850.0f;

    float objMass     = 0.0f;
    float objGravN    = 0.0f;
    float objDragN    = 0.0f;
    float objBuoyN    = 0.0f;
    float objCd       = 0.0f;
    float objArea     = 0.0f;
    float objVol      = 0.0f;
    float peakFacePa  = 0.0f;
    size_t meshVerts  = 0;
    size_t meshTris   = 0;
    bool hasWaterVol  = false;
    for (const auto& o : gameObjects) {
        if (o.visible && (o.waterVolume.enabled || o.surface.tag == SurfaceTagType::Water)) { hasWaterVol = true; break; }
    }

    if (selObj) {
        float sx = std::max(0.05f, glm::length(glm::vec3(selObj->model[0])));
        float sy = std::max(0.05f, glm::length(glm::vec3(selObj->model[1])));
        float sz = std::max(0.05f, glm::length(glm::vec3(selObj->model[2])));
        objMass   = std::max(0.05f, selObj->physics.mass);
        objCd     = std::max(0.05f, selObj->wind.dragCoeff);
        objArea   = std::max(0.04f, (selObj->wind.enabled && selObj->wind.surfaceArea > 0.01f) ? selObj->wind.surfaceArea : (sx * sz));
        objVol    = sx * sy * sz;
        objGravN  = objMass * gMag * std::max(0.0f, selObj->physics.gravityFactor);
        objDragN  = qPa * objCd * objArea;
        float subRatio = selObj->buoyancy.inWater
            ? std::max(0.1f, selObj->buoyancy.submergedRatio)
            : ((m_activeTab == 1 || hasWaterVol) ? 0.5f : 0.0f);
        objBuoyN  = subRatio * 1000.0f * gMag * objVol * std::max(0.1f, selObj->buoyancy.buoyancyFactor * wtCfg.globalBuoyancyScale)
                  + qPa * std::max(0.0f, selObj->wind.liftCoeff) * objArea;
        peakFacePa = qPa;

        if (sceneMeshes && selObj->meshID >= 0 && static_cast<size_t>(selObj->meshID) < sceneMeshes->size()) {
            const auto& m = (*sceneMeshes)[static_cast<size_t>(selObj->meshID)];
            meshVerts = m.getVertices().size();
            meshTris  = m.getIndices().size() / 3;
        }
    }

    float now = static_cast<float>(ImGui::GetTime());
    if (now - m_lastSparkTime > 0.10f) {
        m_lastSparkTime = now;
        UI::PushSparklineSample(m_sparkHistory, 36, selObj ? std::min(2000.0f, peakFacePa) : 0.0f);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    // [OLD CODE] if (!ImGui::Begin("Aero & Water Interaction Lab", pOpen, ...)) { ImGui::End(); ... }
    // [FIX-43] Embedded (child of Character & Animation Studio) OR standalone window
    const bool winOpened = embedded
        ? ImGui::BeginChild("##AeroWaterEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Aero & Water Interaction Lab", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!winOpened) {
        if (embedded) ImGui::EndChild(); else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return act;
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = (totalW > 560.0f) ? std::clamp(totalW * 0.28f, 260.0f, 330.0f) : std::max(210.0f, totalW * 0.48f);
    const float leftW  = std::max(140.0f, totalW - rightW);

    // =========================================================================
    // 1. LEFT/CENTER PANE: 3D AERODYNAMICS & WATER SIMULATION VIEWPORT (Ref #10)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##AeroWaterVP", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 vMin = ImGui::GetCursorScreenPos();
        ImVec2 vSz  = ImGui::GetContentRegionAvail();
        vSz.x = std::max(80.0f, vSz.x);
        vSz.y = std::max(80.0f, vSz.y);
        ImVec2 vMax(vMin.x + vSz.x, vMin.y + vSz.y);

        dl->PushClipRect(vMin, vMax, true);
        dl->AddRectFilledMultiColor(vMin, vMax,
            C::ToU32(C::Hex(0x0D1015)), C::ToU32(C::Hex(0x0D1015)),
            C::ToU32(C::Hex(0x131820)), C::ToU32(C::Hex(0x131820)));

        bool vpHov = ImGui::IsWindowHovered();
        ImGuiIO& io = ImGui::GetIO();
        if (vpHov && !ImGui::IsAnyItemHovered()) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg   += io.MouseDelta.x * 0.45f;
                m_camPitchDeg  = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.32f, -55.0f, 72.0f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                m_camTarget.z = std::clamp(m_camTarget.z + io.MouseDelta.y * 0.004f * m_camDistance, -1.0f, 3.5f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance * (1.0f - io.MouseWheel * 0.12f), 0.55f, 14.0f);
            }
        }

        // [FIX-105] Exact 1:1 Studio Perspective Camera matching ModelPreviewPass so streamlines & force arrows align on the real character!
        const float side = std::min(vSz.x, vSz.y);
        const ImVec2 imgMin(vMin.x + (vSz.x - side) * 0.5f, vMin.y + (vSz.y - side) * 0.5f);
        const ImVec2 imgSz(side, side);
        const float effYawR = glm::radians(m_camYawDeg + m_modelTurntableYawDeg);
        const float pitR    = glm::radians(std::clamp(m_camPitchDeg, -60.0f, 75.0f));
        const float dist    = std::clamp(m_camDistance, 0.55f, 14.0f);
        glm::vec3 target = m_camTarget;
        glm::vec3 camPos = target + glm::vec3(
            std::sin(effYawR) * std::cos(pitR) * dist,
           -std::cos(effYawR) * std::cos(pitR) * dist,
            std::sin(pitR) * dist
        );
        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0.0f, 0.0f, 1.0f));
        glm::mat4 proj = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 60.0f);
        glm::mat4 vp   = proj * view;

        // [FIX-105] Render REAL 3D Vulkan Textured/Lit/Clay Character Model (ModelPreviewPass)!
        if (selObj && modelPreviewTexture != VK_NULL_HANDLE) {
            ImGui::SetCursorScreenPos(imgMin);
            ImGui::Image((ImTextureID)modelPreviewTexture, imgSz);
        }

        // [FIX-15] Real Selected / Imported 3D Object Surface Pressure Heatmap Lab (ZERO fake hydrofoil!)
        if (!selObj) {
            // Subtle floor reference grid only
            for (int g = -5; g <= 5; ++g) {
                float fg = static_cast<float>(g) * 0.6f;
                ImVec2 a, b, c, d;
                if (Proj3D({ fg, -3.0f, -0.6f }, vp, vMin, vSz, a) && Proj3D({ fg, 3.0f, -0.6f }, vp, vMin, vSz, b))
                    dl->AddLine(a, b, C::ToU32(C::BorderSubtle), 1.0f);
                if (Proj3D({ -3.0f, fg, -0.6f }, vp, vMin, vSz, c) && Proj3D({ 3.0f, fg, -0.6f }, vp, vMin, vSz, d))
                    dl->AddLine(c, d, C::ToU32(C::BorderSubtle), 1.0f);
            }

            float cardW = std::min(430.0f, vSz.x - 40.0f);
            float cardH = 124.0f;
            ImVec2 cMin(vMin.x + (vSz.x - cardW) * 0.5f, vMin.y + (vSz.y - cardH) * 0.5f);
            ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
            dl->AddRectFilled(cMin, cMax, C::ToU32(C::Hex(0x14171D, 0.94f)), 8.0f);
            dl->AddRect(cMin, cMax, C::ToU32(C::GoldBorderSoft), 8.0f, 0, 1.2f);

            ImGui::SetCursorScreenPos(ImVec2(cMin.x + 18.0f, cMin.y + 18.0f));
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(cMax.x - 18.0f);
            ImGui::TextColored(C::GoldPrimary, "No 3D Object Selected");
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextColored(C::TextSecondary,
                "Select any 3D object or imported mesh (.obj/.gltf/.glb/.fbx) in Scene Hierarchy or 3D Viewport to inspect Gravity (-9.81 m/s^2), Wind & Water Surface Pressure (Green / Orange / Red).");
            ImGui::PopTextWrapPos();
            ImGui::EndGroup();
        } else {
            // 1. Optional Gerstner Water Reference Plane (only in Water tab or when WaterVolume exists)
            if (m_activeTab == 1 || hasWaterVol) {
                float waveAmp = std::clamp(wtCfg.globalWaveScale * 0.08f, 0.01f, 0.25f);
                for (int iy = -4; iy <= 4; ++iy) {
                    float y = static_cast<float>(iy) * 0.55f;
                    ImVec2 prevPt;
                    bool hp = false;
                    for (int ix = -5; ix <= 5; ++ix) {
                        float x = static_cast<float>(ix) * 0.55f;
                        float phase = glm::dot(glm::vec2(x, y), glm::vec2(wDir.x, wDir.y)) * 1.6f - m_simTime * (1.8f + flowSpeed * 0.35f);
                        float wz = 0.04f + waveAmp * std::sin(phase) * std::cos((x - y) * 0.8f);
                        ImVec2 pt;
                        if (Proj3D({ x, y, wz }, vp, imgMin, imgSz, pt)) {
                            if (hp) dl->AddLine(prevPt, pt, C::ToU32(C::Hex(0x38BDF8, 0.42f)), 1.1f);
                            prevPt = pt; hp = true;
                        } else hp = false;
                    }
                }
            }

            // 2. [FIX-105] Optional Translucent Pressure Heatmap Overlay (OFF by default so real Vulkan character shines!)
            if (m_showHeatmapOverlay || modelPreviewTexture == VK_NULL_HANDLE) {
                const Model* mdl = (sceneMeshes && selObj->meshID >= 0 && static_cast<size_t>(selObj->meshID) < sceneMeshes->size())
                                       ? &(*sceneMeshes)[static_cast<size_t>(selObj->meshID)]
                                       : nullptr;
                glm::vec3 lMin(-0.5f), lMax(0.5f);
                if (mdl && !mdl->getVertices().empty()) {
                    lMin = mdl->getLocalAabbMin();
                    lMax = mdl->getLocalAabbMax();
                }
                const float zOffMdl = -lMin.z;
                auto toPreviewPos = [&](const glm::vec3& localPos) -> glm::vec3 {
                    return localPos + glm::vec3(0.0f, 0.0f, zOffMdl);
                };

                m_triBuffer.clear();
                if (mdl && !mdl->getVertices().empty() && mdl->getIndices().size() >= 3) {
                    const auto& verts = mdl->getVertices();
                    const auto& inds  = mdl->getIndices();
                    size_t totalTris = inds.size() / 3;
                    size_t triStep = std::max<size_t>(1, totalTris / 720);
                    m_triBuffer.reserve(std::min<size_t>(totalTris, 760));
                    for (size_t t = 0; t < totalTris; t += triStep) {
                        uint32_t i0 = inds[t * 3 + 0], i1 = inds[t * 3 + 1], i2 = inds[t * 3 + 2];
                        if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) continue;
                        glm::vec3 p0 = toPreviewPos(verts[i0].pos);
                        glm::vec3 p1 = toPreviewPos(verts[i1].pos);
                        glm::vec3 p2 = toPreviewPos(verts[i2].pos);
                        glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
                        float fnLen = glm::length(fn);
                        if (fnLen < 1e-6f) continue;
                        fn /= fnLen;
                        float ndot = glm::dot(fn, -wDir);
                        float localPa = qPa * (std::max(0.0f, ndot) + 0.14f * (1.0f - std::abs(ndot)));
                        float pRatio  = std::clamp(localPa / kMaxPressureRefPa, 0.0f, 1.0f);
                        ImVec2 s0, s1, s2;
                        float d0 = 0.0f, d1 = 0.0f, d2 = 0.0f;
                        if (!Proj3DDepth(p0, vp, imgMin, imgSz, s0, d0) ||
                            !Proj3DDepth(p1, vp, imgMin, imgSz, s1, d1) ||
                            !Proj3DDepth(p2, vp, imgMin, imgSz, s2, d2)) continue;
                        m_triBuffer.push_back({ s0.x, s0.y, s1.x, s1.y, s2.x, s2.y, (d0 + d1 + d2) * 0.3333f, pRatio });
                    }
                    std::sort(m_triBuffer.begin(), m_triBuffer.end(), [](const ProjectedPressureTri& a, const ProjectedPressureTri& b) {
                        return a.depth > b.depth;
                    });
                    const float triAlpha = (modelPreviewTexture != VK_NULL_HANDLE) ? 0.36f : 0.85f;
                    for (const auto& t : m_triBuffer) {
                        dl->AddTriangleFilled(ImVec2(t.ax, t.ay), ImVec2(t.bx, t.by), ImVec2(t.cx, t.cy),
                            C::ToU32(PressureHeatmapColor(t.pressureRatio, triAlpha)));
                    }
                }
            }

            // 4. Animated Wind/Water Streamlines aligned 1:1 over the Real 3D Vulkan Character!
            if (flowSpeed > 0.15f) {
                glm::vec3 sideVec = glm::cross(wDir, glm::vec3(0.0f, 0.0f, 1.0f));
                if (glm::length(sideVec) < 0.01f) sideVec = glm::vec3(0.0f, 1.0f, 0.0f);
                else sideVec = glm::normalize(sideVec);
                float flowRate = std::max(0.6f, flowSpeed * 0.18f);
                for (int lane = -3; lane <= 3; ++lane) {
                    float lat = static_cast<float>(lane) * 0.28f;
                    float zOff = m_camTarget.z + static_cast<float>((lane + 3) % 3 - 1) * 0.34f;
                    ImVec2 prev;
                    bool hp = false;
                    constexpr int PTS = 18;
                    for (int k = 0; k <= PTS; ++k) {
                        float u = static_cast<float>(k) / static_cast<float>(PTS);
                        float along = -1.75f + u * 3.5f;
                        float deflect = std::exp(-(along * along) * 1.4f) * std::exp(-(lat * lat) * 1.6f);
                        glm::vec3 pt = glm::vec3(0.0f, 0.0f, zOff)
                                     + wDir * along
                                     + sideVec * (lat + deflect * (lat >= 0.0f ? 0.38f : -0.38f))
                                     + glm::vec3(0.0f, 0.0f, deflect * 0.22f + wCfg.turbulence * 0.05f * std::sin(along * 3.0f - m_simTime * flowRate));
                        ImVec2 sp;
                        if (Proj3D(pt, vp, imgMin, imgSz, sp)) {
                            if (hp) {
                                float pulse = 0.4f + 0.6f * std::sin(u * 9.0f - m_simTime * flowRate * 1.8f + static_cast<float>(lane));
                                ImVec4 sCol = (m_activeTab == 1)
                                    ? C::Hex(0x38BDF8, pulse > 0.72f ? 0.88f : 0.38f)
                                    : C::Hex(0xD4AF37, pulse > 0.72f ? 0.88f : 0.38f);
                                dl->AddLine(prev, sp, C::ToU32(sCol), pulse > 0.72f ? 2.0f : 1.15f);
                            }
                            prev = sp; hp = true;
                        } else hp = false;
                    }
                }
            }

            // 5. Three REAL 3D Force Vectors from Character Center of Mass (Gravity -Z, Wind/Current Flow, Buoyancy/Lift +Z)
            glm::vec3 com(0.0f, 0.0f, m_camTarget.z);
            char lblGrav[48], lblDrag[48], lblBuoy[48];
            snprintf(lblGrav, sizeof(lblGrav), "Gravity %.1f N", objGravN);
            snprintf(lblDrag, sizeof(lblDrag), m_activeTab == 1 ? "Flow %.1f N" : "Wind %.1f N", objDragN);
            snprintf(lblBuoy, sizeof(lblBuoy), "Buoy/Lift %.1f N", objBuoyN);

            float gLen = std::clamp(0.45f + objGravN * 0.010f, 0.45f, 1.05f);
            float dLen = std::clamp(0.55f + objDragN * 0.004f, 0.55f, 1.35f);
            float bLen = std::clamp(0.45f + objBuoyN * 0.002f, 0.45f, 1.05f);

            Draw3DArrowLabeled(dl, com, com + glm::vec3(0.0f, 0.0f, -gLen), vp, imgMin, imgSz, C::Danger, lblGrav, 2.5f);
            if (objDragN > 0.05f) {
                Draw3DArrowLabeled(dl, com, com + wDir * dLen, vp, imgMin, imgSz,
                    m_activeTab == 1 ? C::InfoCyan : C::Warning, lblDrag, 2.8f);
            }
            if (objBuoyN > 0.05f) {
                Draw3DArrowLabeled(dl, com, com + glm::vec3(0.0f, 0.0f, bLen), vp, imgMin, imgSz, C::Success, lblBuoy, 2.4f);
            }

            // 6. Top-Right Floating Viewport Toolbar (Grid | Clay/Lit/Tex | Heatmap | 360 Spin | Reset)
            const float tbW = 310.0f;
            ImGui::SetCursorScreenPos(ImVec2(std::max(vMin.x + 8.0f, vMax.x - tbW - 10.0f), vMin.y + 10.0f));
            const char* shLbl = (m_shadeMode == 0) ? "Clay" : ((m_shadeMode == 1) ? "Lit" : "Tex");
            if (UI::OutlineButton(m_showGrid ? "Grid" : "NoGrid", ImVec2(50.0f, 22.0f), m_showGrid)) m_showGrid = !m_showGrid;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton(shLbl, ImVec2(44.0f, 22.0f), m_shadeMode == 2)) m_shadeMode = (m_shadeMode + 1) % 3;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton("Heatmap", ImVec2(64.0f, 22.0f), m_showHeatmapOverlay)) m_showHeatmapOverlay = !m_showHeatmapOverlay;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton(m_autoSpinModel ? "Spin:ON" : "Spin", ImVec2(58.0f, 22.0f), m_autoSpinModel)) m_autoSpinModel = !m_autoSpinModel;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton("Reset", ImVec2(52.0f, 22.0f))) {
                m_camYawDeg = -28.0f; m_camPitchDeg = 14.0f; m_modelTurntableYawDeg = 0.0f; m_autoSpinModel = false; m_lastActorId = -1;
            }

            // 7. Bottom-Right Surface Pressure Heatmap Legend (Green -> Orange -> Red, Pascals)
            float legW = 196.0f, legH = 44.0f;
            ImVec2 legMin(vMax.x - legW - 12.0f, vMax.y - legH - 10.0f);
            ImVec2 legMax(legMin.x + legW, legMin.y + legH);
            dl->AddRectFilled(legMin, legMax, C::ToU32(C::Hex(0x11141A, 0.88f)), 5.0f);
            dl->AddRect(legMin, legMax, C::ToU32(C::BorderDefault), 5.0f, 0, 1.0f);
            char legHdr[64];
            snprintf(legHdr, sizeof(legHdr), "Pressure (Peak %.0f Pa)", peakFacePa);
            dl->AddText(ImVec2(legMin.x + 8.0f, legMin.y + 4.0f), C::ToU32(C::TextSecondary), legHdr);
            float barX0 = legMin.x + 8.0f, barX1 = legMax.x - 8.0f, barMid = (barX0 + barX1) * 0.5f;
            float barY0 = legMin.y + 20.0f, barY1 = legMin.y + 28.0f;
            dl->AddRectFilledMultiColor(ImVec2(barX0, barY0), ImVec2(barMid, barY1),
                C::ToU32(C::Hex(0x2ECC71)), C::ToU32(C::Hex(0xF39C12)),
                C::ToU32(C::Hex(0xF39C12)), C::ToU32(C::Hex(0x2ECC71)));
            dl->AddRectFilledMultiColor(ImVec2(barMid, barY0), ImVec2(barX1, barY1),
                C::ToU32(C::Hex(0xF39C12)), C::ToU32(C::Hex(0xE74C3C)),
                C::ToU32(C::Hex(0xE74C3C)), C::ToU32(C::Hex(0xF39C12)));
            dl->AddText(ImVec2(barX0, barY1 + 1.0f), C::ToU32(C::Success), "Low");
            dl->AddText(ImVec2(barMid - 12.0f, barY1 + 1.0f), C::ToU32(C::Warning), "Med");
            dl->AddText(ImVec2(barX1 - 26.0f, barY1 + 1.0f), C::ToU32(C::Danger), "High");
        }

#if 0 // [OLD CODE - Hardcoded fake 2D hydrofoil aircraft silhouette & synthetic ripples]
        float waveAmp = std::clamp(wtCfg.globalWaveScale * 0.14f, 0.01f, 0.50f);
        auto sampleWaveZ = [&](float x, float y) -> float {
            return waveAmp * (std::sin(x * 1.15f - m_simTime * 2.4f) * 0.65f +
                              std::cos(y * 1.45f - m_simTime * 1.9f) * 0.35f);
        };

        // A. Animated Gerstner Water Surface Mesh Lines
        for (int iy = -6; iy <= 6; ++iy) {
            float y = static_cast<float>(iy) * 0.72f;
            ImVec2 prevPt;
            bool hasPrev = false;
            for (int ix = -8; ix <= 8; ++ix) {
                float x = static_cast<float>(ix) * 0.65f;
                ImVec2 pt;
                if (Proj3D({ x, y, sampleWaveZ(x, y) }, vp, vMin, vSz, pt)) {
                    if (hasPrev) {
                        dl->AddLine(prevPt, pt, C::ToU32(C::Hex(0x2A3945, 0.48f)), 1.0f);
                    }
                    prevPt = pt;
                    hasPrev = true;
                } else hasPrev = false;
            }
        }

        // B. Concentric Hydrofoil Water Displacement Rings (Gold + Cyan, Ref #10!)
        auto drawRippleRings = [&](float cx, float cy) {
            for (int r = 1; r <= 6; ++r) {
                float phase = fmodf(m_simTime * (0.9f + speedMs * 0.04f) + static_cast<float>(r) * 0.32f, 1.92f);
                float rad = 0.25f + phase * 1.15f;
                float alpha = std::clamp(1.0f - phase / 1.92f, 0.0f, 1.0f);
                ImVec4 ringCol = (r % 2 == 0) ? C::Hex(0xD4AF37, alpha * 0.55f) : C::Hex(0x38BDF8, alpha * 0.50f);
                ImVec2 prev;
                bool hp = false;
                constexpr int SEGS = 28;
                for (int s = 0; s <= SEGS; ++s) {
                    float a = (static_cast<float>(s) / static_cast<float>(SEGS)) * 6.283185f;
                    float rx = cx + std::cos(a) * rad;
                    float ry = cy + std::sin(a) * rad * 0.85f;
                    ImVec2 p;
                    if (Proj3D({ rx, ry, sampleWaveZ(rx, ry) + 0.02f }, vp, vMin, vSz, p)) {
                        if (hp) dl->AddLine(prev, p, C::ToU32(ringCol), 1.3f);
                        prev = p; hp = true;
                    } else hp = false;
                }
            }
        };
        drawRippleRings(-0.95f, 0.0f);
        drawRippleRings( 0.85f, 0.35f);

        // C. Sleek 3D Hydrofoil Craft Silhouette (Bobbing dynamically with waves & buoyancy!)
        float heaveZ = 0.72f + sampleWaveZ(0.0f, 0.0f) * 0.45f + (wtCfg.globalBuoyancyScale - 1.0f) * 0.16f;
        float pitchBob = 0.05f * std::sin(m_simTime * 2.1f);
        auto craftPt = [&](float x, float y, float z) -> glm::vec3 {
            float cz = z + heaveZ + x * pitchBob;
            return glm::vec3(x, y, cz);
        };

        // Hull fuselage spine + wings + hydrofoil struts
        const glm::vec3 nose   = craftPt(-1.95f,  0.00f,  0.12f);
        const glm::vec3 cabinF = craftPt(-0.65f,  0.00f,  0.52f);
        const glm::vec3 cabinB = craftPt( 0.75f,  0.00f,  0.42f);
        const glm::vec3 tail   = craftPt( 1.95f,  0.00f,  0.22f);
        const glm::vec3 keelF  = craftPt(-1.10f,  0.00f, -0.10f);
        const glm::vec3 keelB  = craftPt( 1.25f,  0.00f,  0.02f);
        const glm::vec3 wingL  = craftPt( 0.20f, -2.05f,  0.18f);
        const glm::vec3 wingR  = craftPt( 0.20f,  2.05f,  0.18f);
        const glm::vec3 wingRootF = craftPt(-0.45f, 0.00f, 0.18f);
        const glm::vec3 wingRootB = craftPt( 0.65f, 0.00f, 0.18f);
        const glm::vec3 vTailTop  = craftPt( 1.85f, 0.00f, 0.92f);
        const glm::vec3 strutF    = glm::vec3(-0.95f,  0.00f, sampleWaveZ(-0.95f, 0.0f) - 0.12f);
        const glm::vec3 strutB    = glm::vec3( 0.85f,  0.35f, sampleWaveZ( 0.85f, 0.35f) - 0.12f);

        auto drawTri3D = [&](const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const ImVec4& fill, const ImVec4& edge) {
            ImVec2 sa, sb, sc;
            if (Proj3D(a, vp, vMin, vSz, sa) && Proj3D(b, vp, vMin, vSz, sb) && Proj3D(c, vp, vMin, vSz, sc)) {
                dl->AddTriangleFilled(sa, sb, sc, C::ToU32(fill));
                dl->AddTriangle(sa, sb, sc, C::ToU32(edge), 1.2f);
            }
        };

        ImVec4 hullFill = C::Hex(0x232832, 0.88f);
        ImVec4 wingFill = C::Hex(0x1C212A, 0.85f);
        ImVec4 hullEdge = C::Hex(0x8B929E, 0.72f);

        // Struts
        ImVec2 sA, sB;
        if (Proj3D(keelF, vp, vMin, vSz, sA) && Proj3D(strutF, vp, vMin, vSz, sB)) dl->AddLine(sA, sB, C::ToU32(C::TextSecondary), 4.0f);
        if (Proj3D(keelB, vp, vMin, vSz, sA) && Proj3D(strutB, vp, vMin, vSz, sB)) dl->AddLine(sA, sB, C::ToU32(C::TextSecondary), 4.0f);

        // Wings & Hull
        drawTri3D(wingRootF, wingRootB, wingL, wingFill, hullEdge);
        drawTri3D(wingRootF, wingRootB, wingR, wingFill, hullEdge);
        drawTri3D(nose, cabinF, keelF, hullFill, hullEdge);
        drawTri3D(cabinF, cabinB, keelF, hullFill, hullEdge);
        drawTri3D(cabinB, keelB, keelF, hullFill, hullEdge);
        drawTri3D(cabinB, tail, keelB, hullFill, hullEdge);
        drawTri3D(cabinB, tail, vTailTop, wingFill, C::GoldBorderSoft);

        // D. Animated Metallic Gold Aerodynamic Streamlines (Ref #10 Signature!)
        float flowRate = std::max(0.4f, speedMs * 0.14f);
        for (int lineIdx = 0; lineIdx < 11; ++lineIdx) {
            float laneFrac = (static_cast<float>(lineIdx) / 10.0f) - 0.5f;
            float baseY = laneFrac * 2.6f;
            float baseZ = heaveZ + 0.15f + (std::abs(laneFrac) * 0.35f) + static_cast<float>(lineIdx % 3) * 0.14f;

            ImVec2 prev;
            bool hp = false;
            constexpr int PTS = 28;
            for (int k = 0; k <= PTS; ++k) {
                float u = static_cast<float>(k) / static_cast<float>(PTS);
                float x = -3.4f + u * 6.8f;
                // Smooth airfoil deflection around hull center x=0
                float bump = std::exp(-(x * x) * 0.45f) * std::exp(-(baseY * baseY) * 0.45f);
                float z = baseZ + bump * 0.62f + wCfg.turbulence * 0.10f * std::sin(x * 2.2f - m_simTime * flowRate + static_cast<float>(lineIdx));
                float y = baseY + bump * (baseY >= 0.0f ? 0.25f : -0.25f);

                ImVec2 sp;
                if (Proj3D({ x, y, z }, vp, vMin, vSz, sp)) {
                    if (hp) {
                        float pulse = 0.45f + 0.55f * std::sin(u * 10.0f - m_simTime * flowRate * 1.4f + static_cast<float>(lineIdx));
                        ImVec4 sCol = (pulse > 0.78f) ? C::Hex(0xE5C76B, 0.85f) : C::Hex(0xD4AF37, 0.42f);
                        dl->AddLine(prev, sp, C::ToU32(sCol), pulse > 0.78f ? 1.8f : 1.2f);
                    }
                    prev = sp; hp = true;
                } else hp = false;
            }
        }

        // E. Live 3D Buoyancy (Cyan/Emerald Up) & Aerodynamic Drag/Lift (Gold) Vectors (Ref #10!)
        float buoyVecLen = std::clamp(wtCfg.globalBuoyancyScale * 0.72f, 0.25f, 1.45f);
        float dragVecLen = std::clamp(speedMs * 0.025f, 0.25f, 1.40f);
        Draw3DArrow(dl, strutF, strutF + glm::vec3(0.0f, 0.0f, buoyVecLen), vp, vMin, vSz, C::InfoCyan, 2.6f);
        Draw3DArrow(dl, strutB, strutB + glm::vec3(0.0f, 0.0f, buoyVecLen), vp, vMin, vSz, C::InfoCyan, 2.6f);
        Draw3DArrow(dl, cabinF, cabinF + glm::vec3(0.0f, 0.0f, std::clamp(liftKN * 0.04f, 0.25f, 1.2f)), vp, vMin, vSz, C::GoldHover, 2.6f);
        Draw3DArrow(dl, keelB,  keelB  + glm::vec3(dragVecLen, 0.0f, 0.0f), vp, vMin, vSz, C::GoldPrimary, 2.2f);
#endif

        // Top-Left HUD (Real Selected Object & Gravity/Pressure Readout — Fix-15!)
        char hud1[96], hud2[96], hud3[96];
        if (selObj) {
            snprintf(hud1, sizeof(hud1), "TARGET: %s (%zu v / %zu tris)", selObj->name.c_str(), meshVerts, meshTris);
            snprintf(hud2, sizeof(hud2), "GRAVITY: %.2f m/s^2 (%.1f N) | MASS: %.1f kg", gravityZ, objGravN, objMass);
            snprintf(hud3, sizeof(hud3), "WIND: %.1f m/s | PEAK PRESSURE: %.1f Pa", flowSpeed, peakFacePa);
        } else {
            snprintf(hud1, sizeof(hud1), "TARGET: None Selected");
            snprintf(hud2, sizeof(hud2), "WORLD GRAVITY: %.2f m/s^2", gravityZ);
            snprintf(hud3, sizeof(hud3), "WIND: %.1f m/s | SELECT AN OBJECT TO INSPECT", speedMs);
        }
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 10.0f), C::ToU32(selObj ? C::GoldHover : C::TextSecondary), hud1);
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 26.0f), C::ToU32(selObj ? C::Success : C::TextMuted), hud2);
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 42.0f), C::ToU32(C::TextSecondary), hud3);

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

        ImGui::SetCursorScreenPos(vMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 2. RIGHT PANE: AERO & WATER INTERACTION STUDIO (5-Layer Anatomy — Ref #10)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##AeroWaterRight", ImVec2(rightW, totalH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Layer 1: Header
        UI::StudioHeader(UI::Icons::Wind, "Aero & Water Lab");

        // [FIX-43] Embedded quick controls: auto-bound character target + 1-click Wind Gust test
        if (embedded) {
            if (selObj) ImGui::TextColored(C::GoldHover, "Target: %s", selObj->name.c_str());
            else        ImGui::TextColored(C::TextMuted, "Target: select a character in Hierarchy");
            if (UI::OutlineButton("Test Wind Gust", ImVec2(-FLT_MIN, 22.0f), true)) {
                wCfg.enabled         = true;
                wCfg.showWindVisuals = true;
                wCfg.animateInEditMode = true;
                wCfg.baseSpeed       = std::max(wCfg.baseSpeed, 18.0f);
                wCfg.gustStrength    = std::max(wCfg.gustStrength, 0.9f);
                if (onToast) onToast("Wind Gust", "Gust test enabled for character hair/cloth", 0);
            }
            ImGui::Dummy(ImVec2(0.0f, 3.0f));
        }

        // Sub-Tab Switcher: Aero & Wind | Water & Buoyancy (Ref #10!)
        if (UI::WorkspaceModeTab(nullptr, "Aero & Wind", m_activeTab == 0))      m_activeTab = 0;
        ImGui::SameLine(0.0f, 6.0f);
        if (UI::WorkspaceModeTab(nullptr, "Water & Buoyancy", m_activeTab == 1)) m_activeTab = 1;
        ImGui::Dummy(ImVec2(0.0f, 4.0f));

        // Layer 2: Preset Strip
        const char* presets[4] = { "Calm Sea", "Storm Surge", "High-G Flight", "Hydrofoil" };
        int pClick = UI::StudioPresetStrip("Preset Strip", presets, 4, m_presetIdx);
        if (pClick >= 0) {
            m_presetIdx = pClick;
            if (pClick == 0) { // Calm Sea
                windSystem.applyPreset(0);
                waterSystem.applyPresetToScene(0, gameObjects);
                m_airDensity = 1.22f; m_waterDrag = 0.25f; wtCfg.globalWaveScale = 0.45f; wtCfg.globalBuoyancyScale = 1.15f;
            } else if (pClick == 1) { // Storm Surge
                windSystem.applyPreset(3);
                waterSystem.applyPresetToScene(3, gameObjects);
                m_airDensity = 1.35f; m_waterDrag = 1.20f; wtCfg.globalWaveScale = 2.20f; wtCfg.globalBuoyancyScale = 1.35f;
            } else if (pClick == 2) { // High-G Flight
                windSystem.applyPreset(4);
                wCfg.baseSpeed = 48.0f; m_airDensity = 1.45f; m_waterDrag = 0.12f; wtCfg.globalWaveScale = 0.65f; wtCfg.globalBuoyancyScale = 1.60f;
            } else { // Hydrofoil
                wCfg.baseSpeed = 28.0f; wCfg.turbulence = 0.35f;
                waterSystem.applyPresetToScene(2, gameObjects);
                m_airDensity = 1.225f; m_waterDrag = 0.42f; wtCfg.globalWaveScale = 1.10f; wtCfg.globalBuoyancyScale = 1.45f;
            }
            if (onToast) onToast("Aero/Water Preset", presets[pClick], 0);
        }

        // Layer 3: Live Telemetry Card (Real Gravity / Drag / Peak Pressure — Fix-15!)
        char m1[32], m2[32], m3[32];
        if (selObj) {
            snprintf(m1, sizeof(m1), "%.1f N", objGravN);
            snprintf(m2, sizeof(m2), "%.1f N", objDragN);
            snprintf(m3, sizeof(m3), "%.0f Pa", peakFacePa);
        } else {
            snprintf(m1, sizeof(m1), "0.0 N");
            snprintf(m2, sizeof(m2), "0.0 N");
            snprintf(m3, sizeof(m3), "0 Pa");
        }
        UI::StudioTelemetryCard("AWLabTel", "GRAV:", m1, "DRAG:", m2, "PEAK:", m3, m_sparkHistory, 36, 0.0f, 1200.0f,
                                selObj ? PressureHeatmapColor(peakFacePa / kMaxPressureRefPa, 1.0f) : C::TextMuted);

        // Layer 4: Scrollable Collapsible Parameter Groups
        UI::BeginStickyScrollBody("##AWLabScroll", 50.0f);
        {
            if (selObj && UI::StudioGroupBegin("AWCharAnim", "Character Animation & 360 Rotation", true)) {
                if (UI::BeginPropertyTable("##AWRotTbl")) {
                    UI::PropertyRow("Model Yaw");
                    UI::GoldSliderFloat("AWModYaw", &m_modelTurntableYawDeg, -180.0f, 180.0f, "%.0f deg");
                    UI::PropertyRow("Auto-Spin 360");
                    UI::ToggleSwitch("##AWSpin360", &m_autoSpinModel);
                    if (selObj->skeleton.enabled) {
                        UI::PropertyRow("Hair/Cloth Phys");
                        UI::ToggleSwitch("##AWLiveBP", &m_liveBonePhysics);
                    }
                    UI::EndPropertyTable();
                }
                if (selObj->skeleton.enabled && animController) {
                    auto& clips = animController->getClips();
                    if (m_selectedClipIdx < 0 || m_selectedClipIdx >= static_cast<int>(clips.size())) {
                        m_selectedClipIdx = -1;
                        for (int ci = static_cast<int>(clips.size()) - 1; ci >= 0; --ci) {
                            if (clips[static_cast<size_t>(ci)].hasBoneTracks()) { m_selectedClipIdx = ci; break; }
                        }
                        if (m_selectedClipIdx < 0 && !clips.empty()) m_selectedClipIdx = 0;
                    }
                    const char* clLbl = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()))
                        ? clips[static_cast<size_t>(m_selectedClipIdx)].name.c_str() : "(No Clip)";
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::BeginCombo("##AWClipSel", clLbl)) {
                        for (int ci = 0; ci < static_cast<int>(clips.size()); ++ci) {
                            char opt[128];
                            snprintf(opt, sizeof(opt), "%s [%.1fs]##AWc%d",
                                clips[static_cast<size_t>(ci)].name.c_str(),
                                clips[static_cast<size_t>(ci)].getEffectiveDuration(), ci);
                            if (ImGui::Selectable(opt, ci == m_selectedClipIdx)) {
                                m_selectedClipIdx = ci;
                                m_animTime = clips[static_cast<size_t>(ci)].getEffectiveStart();
                            }
                        }
                        ImGui::EndCombo();
                    }
                    const float thirdW = std::max(54.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
                    const bool canAnim = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()) &&
                                          clips[static_cast<size_t>(m_selectedClipIdx)].hasBoneTracks());
                    ImGui::BeginDisabled(!canAnim);
                    if (UI::OutlineButton(m_animPlaying ? "Pause" : "Play", ImVec2(thirdW, 22.0f), m_animPlaying)) {
                        m_animPlaying = !m_animPlaying;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("T-Pose", ImVec2(thirdW, 22.0f))) {
                        m_animPlaying = false;
                        m_animTime = 0.0f;
                        Cogent::Animation::SkeletonSystem::ResetToBindPose(m_isolatedPhysicsActor);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::OutlineButton("Import...", ImVec2(thirdW, 22.0f), false)) {
                        auto files = Cogent::Platform::PickAnimationFilesNative(L"Import Animation(s) for Physics Lab", true);
                        if (!files.empty()) {
                            auto br = animController->importClipsFromFiles(files, true);
                            if (br.importedCount > 0 && br.firstAddedIdx >= 0) {
                                m_selectedClipIdx = br.firstAddedIdx;
                                m_animPlaying = false;
                                if (onToast) onToast("Physics Lab Import", std::to_string(br.importedCount) + " clip(s) ready", 0);
                            }
                        }
                    }
                    if (m_liveBonePhysics) {
                        int colCnt = 0, dynCnt = 0, chestCnt = 0, thighCnt = 0;
                        for (const auto& b : m_isolatedPhysicsActor.skeleton.bones) {
                            if (b.physicsTag == BonePhysicsTag::Collider) ++colCnt;
                            else if (b.physicsTag == BonePhysicsTag::SoftBody) { ++chestCnt; ++dynCnt; }
                            else if (b.physicsTag == BonePhysicsTag::SoftThigh) { ++thighCnt; ++dynCnt; }
                            else if (b.physicsTag != BonePhysicsTag::None) ++dynCnt;
                        }
                        ImGui::TextColored(C::InfoCyan, "120Hz Hair/Cloth: %.1f deg | %d Dyn | %d Body Caps",
                            m_lastBoneDeflectDeg, dynCnt, colCnt);
                        if (chestCnt > 0 || thighCnt > 0) {
                            ImGui::TextColored(C::GoldHover, "Soft-Tissue: Chest(%d) %.1fmm | Thigh(%d) %.1fmm",
                                chestCnt, m_lastChestDispMm, thighCnt, m_lastThighDispMm);
                        }
                    }
                    // [FIX-114 / FIX-119] Relaxed Physics Presets + Chest & Thigh Soft-Tissue Controls inside Physics Lab!
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    if (UI::BeginPropertyTable("##AWSoftTissueTbl")) {
                        const char* feelLabels[4] = { "Off (Pure Anim)", "Relaxed (Default)", "Natural", "Dynamic" };
                        int feelIdx = std::clamp(static_cast<int>(selObj->skeleton.physicsFeelPreset), 0, 3);
                        UI::PropertyRow("Physics Feel");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##AWFeelPreset", &feelIdx, feelLabels, 4)) {
                            Cogent::Animation::SkeletonSystem::ApplyPhysicsFeelPreset(
                                selObj->skeleton, static_cast<PhysicsFeelPreset>(feelIdx));
                        }
                        UI::PropertyRow("Intensity");
                        float pct = selObj->skeleton.physicsIntensity * 100.0f;
                        if (UI::GoldSliderFloat("AWPhysInt", &pct, 0.0f, 100.0f, "%.0f%%")) {
                            selObj->skeleton.physicsIntensity = std::clamp(pct * 0.01f, 0.0f, 1.0f);
                            selObj->skeleton.enableBonePhysics = (selObj->skeleton.physicsIntensity > 0.005f);
                            if (!selObj->skeleton.enableBonePhysics) selObj->skeleton.physicsFeelPreset = PhysicsFeelPreset::Off;
                            else if (selObj->skeleton.physicsFeelPreset == PhysicsFeelPreset::Off) selObj->skeleton.physicsFeelPreset = PhysicsFeelPreset::Relaxed;
                        }
                        UI::PropertyRow("Chest Soft-Tissue");
                        UI::ToggleSwitch("##AWChestST", &selObj->skeleton.enableChestSoftTissue);
                        UI::PropertyRow("Thigh Soft-Tissue");
                        UI::ToggleSwitch("##AWThighST", &selObj->skeleton.enableThighSoftTissue);
                        UI::PropertyRow("Softness");
                        UI::GoldSliderFloat("AWSTSoft", &selObj->skeleton.softTissueSoftness, 0.25f, 2.00f, "%.2fx");
                        UI::PropertyRow("Damping");
                        UI::GoldSliderFloat("AWSTDamp", &selObj->skeleton.softTissueDamping, 0.40f, 2.00f, "%.2fx");
                        UI::PropertyRow("Max Travel");
                        UI::GoldSliderFloat("AWSTTrav", &selObj->skeleton.softTissueMaxTravelMm, 4.0f, 28.0f, "%.1f mm");
                        UI::EndPropertyTable();
                    }
                }
            }
            if (selObj) UI::StudioGroupEnd();

            if (selObj && UI::StudioGroupBegin("AWObjProps", "Selected Object Physics", true)) {
                if (UI::BeginPropertyTable("##AWObjTbl")) {
                    UI::PropertyRow("Actor");
                    ImGui::TextColored(C::GoldHover, "%s", selObj->name.c_str());

                    UI::PropertyRow("Mass");
                    UI::GoldSliderFloat("AWObjM", &selObj->physics.mass, 0.1f, 500.0f, "%.1f kg");

                    UI::PropertyRow("Drag Coeff");
                    UI::GoldSliderFloat("AWObjCd", &selObj->wind.dragCoeff, 0.05f, 2.5f, "%.2f Cd");

                    UI::PropertyRow("3D Overlay");
                    UI::ToggleSwitch("##AWVpOv", &showAeroPressureOverlay);
                    UI::EndPropertyTable();
                }
            }
            if (selObj) UI::StudioGroupEnd();
            if (m_activeTab == 0) {
                if (UI::StudioGroupBegin("AWAeroGrp", "Aerodynamics & Wind", true)) {
                    if (UI::BeginPropertyTable("##AWAeroTbl")) {
                        UI::PropertyRow("Wind Velocity");
                        UI::GoldSliderFloat("AWVel", &wCfg.baseSpeed, 0.0f, 60.0f, "%.1f m/s");

                        UI::PropertyRow("Air Density");
                        UI::GoldSliderFloat("AWDens", &m_airDensity, 0.5f, 2.5f, "%.2f");

                        UI::PropertyRow("Azimuth");
                        UI::GoldSliderFloat("AWAz", &wCfg.azimuthDeg, -180.0f, 180.0f, "%.0f deg");

                        UI::PropertyRow("Elevation");
                        UI::GoldSliderFloat("AWPit", &wCfg.pitchDeg, -45.0f, 45.0f, "%.0f deg");

                        UI::PropertyRow("Turbulence");
                        UI::GoldSliderFloat("AWTurb", &wCfg.turbulence, 0.0f, 1.5f, "%.2f");

                        UI::PropertyRow("Binary Sleep");
                        UI::ToggleSwitch("##AWBin", &wCfg.cameraRayBinarySleep);

                        UI::PropertyRow("3D Streamlines");
                        UI::ToggleSwitch("##AWVis", &wCfg.showWindVisuals);
                        UI::EndPropertyTable();
                    }
                    // Quick 4-way Wind Direction Compass Buttons
                    {
                        const float qW = std::max(40.0f, (ImGui::GetContentRegionAvail().x - 12.0f) / 4.0f);
                        if (UI::SecondaryButton("+X##WDirPX", ImVec2(qW, 20.0f))) { wCfg.azimuthDeg = 0.0f; }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("-X##WDirNX", ImVec2(qW, 20.0f))) { wCfg.azimuthDeg = 180.0f; }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("+Y##WDirPY", ImVec2(qW, 20.0f))) { wCfg.azimuthDeg = 90.0f; }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("-Y##WDirNY", ImVec2(qW, 20.0f))) { wCfg.azimuthDeg = -90.0f; }
                    }
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::TextMuted, "Scene Wind Awake: %u | Sleep: %u (%.1f KB)",
                        wSt.awakeByCamRay, wSt.sleepingBinary, static_cast<float>(wSt.binaryBytesUsed) / 1024.0f);
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    if (UI::OutlineButton("Launch Full 3D Wind Tunnel", ImVec2(-FLT_MIN, 24.0f), false)) {
                        act.launchWindTunnelScene = true;
                    }
                }
                UI::StudioGroupEnd();

                if (UI::StudioGroupBegin("AWFluidQuick", "Fluid Coupling Quick", true)) {
                    if (UI::BeginPropertyTable("##AWFlQTbl")) {
                        UI::PropertyRow("Water Drag");
                        UI::GoldSliderFloat("AWWDrg", &m_waterDrag, 0.0f, 3.0f, "%.2f");

                        UI::PropertyRow("Wave Amplitude");
                        UI::GoldSliderFloat("AWWave", &wtCfg.globalWaveScale, 0.0f, 3.0f, "%.2fx");

                        UI::PropertyRow("Hull Buoyancy");
                        UI::GoldSliderFloat("AWBuoy", &wtCfg.globalBuoyancyScale, 0.2f, 2.5f, "%.2fx");
                        UI::EndPropertyTable();
                    }
                }
                UI::StudioGroupEnd();
            } else {
                if (UI::StudioGroupBegin("AWWatGrp", "Water & Buoyancy Physics", true)) {
                    if (UI::BeginPropertyTable("##AWWatTbl")) {
                        UI::PropertyRow("Enable Water");
                        UI::ToggleSwitch("##AWWatEn", &wtCfg.enabled);

                        UI::PropertyRow("Flow Dir");
                        bool flowDirChanged = UI::GoldSliderFloat("AWFlowAz", &wtCfg.flowAzimuthDeg, -180.0f, 180.0f, "%.0f deg");

                        UI::PropertyRow("Flow Speed");
                        bool flowSpdChanged = UI::GoldSliderFloat("AWFlowSpd", &wtCfg.flowSpeed, 0.0f, 12.0f, "%.1f m/s");
                        if (flowDirChanged || flowSpdChanged) {
                            const glm::vec3 fd = wtCfg.getFlowDirection();
                            for (auto& g : gameObjects) {
                                if (g.waterVolume.enabled) {
                                    g.waterVolume.flowVelocity = glm::vec2(fd.x, fd.y) * wtCfg.flowSpeed;
                                }
                            }
                        }

                        UI::PropertyRow("Water Drag");
                        UI::GoldSliderFloat("AWWDrg2", &m_waterDrag, 0.0f, 3.0f, "%.2f");

                        UI::PropertyRow("Wave Amplitude");
                        UI::GoldSliderFloat("AWWave2", &wtCfg.globalWaveScale, 0.0f, 3.0f, "%.2fx");

                        UI::PropertyRow("Hull Buoyancy");
                        UI::GoldSliderFloat("AWBuoy2", &wtCfg.globalBuoyancyScale, 0.2f, 2.5f, "%.2fx");

                        UI::PropertyRow("Splash Speed");
                        UI::GoldSliderFloat("AWSpl", &wtCfg.minSplashSpeed, 0.2f, 6.0f, "%.2f m/s");

                        UI::PropertyRow("Auto-Splash VFX");
                        UI::ToggleSwitch("##AWVfx", &wtCfg.autoSplashVFX);

                        UI::PropertyRow("Auto-Splash SFX");
                        UI::ToggleSwitch("##AWAud", &wtCfg.autoSplashAudio);

                        UI::PropertyRow("GPU Fluid / Ripples");
                        bool& fluidOn = Cogent::Physics::FluidSolverManager::GlobalEnabled();
                        UI::ToggleSwitch("##AWFluidPBF", &fluidOn);
                        UI::EndPropertyTable();
                    }
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::TextMuted, "Vols: %u | Float: %u | Sink: %u | Splashes: %llu",
                        wtSt.waterVolumeCount, wtSt.floatingBodies, wtSt.sinkingBodies,
                        static_cast<unsigned long long>(wtSt.totalSplashes));
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    if (UI::OutlineButton("+ Water Pool", ImVec2(halfW, 24.0f), false)) act.spawnWaterPool = true;
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::OutlineButton("Water Lab 3D", ImVec2(halfW, 24.0f), false)) act.launchWaterLabScene = true;
                }
                UI::StudioGroupEnd();
            }
        }
        UI::EndStickyScrollBodyAndBeginFooter();

        // Layer 5: Sticky Metallic Gold Primary Action CTA (Apply & Test Selected Object in Live Scene — Fix-15!)
        ImGui::BeginDisabled(!selObj);
        if (UI::StudioStickyFooterCTA("Apply & Test in Scene (Play)")) {
            act.applyAndTestInScene = true;
        }
        ImGui::EndDisabled();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    if (embedded) ImGui::EndChild(); else ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    return act;
}

} // namespace Cogent::Editor::UI
