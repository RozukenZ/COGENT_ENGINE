#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "EditModelScene.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

namespace {
std::string LowerCopyStr(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}
} // namespace

Cogent::Renderer::ModelPreviewRequest EditModelScene::BuildPreviewRequest(
    const std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::vector<Model>& sceneMeshes) const
{
    Cogent::Renderer::ModelPreviewRequest req{};
    if (!m_visibleLastFrame) return req;
    if (selectedObjectIndex < 0 || selectedObjectIndex >= static_cast<int>(gameObjects.size())) return req;
    const auto& obj = gameObjects[static_cast<size_t>(selectedObjectIndex)];
    if (obj.meshID < 0 || obj.meshID >= static_cast<int>(sceneMeshes.size())) return req;

    const auto& mesh = sceneMeshes[static_cast<size_t>(obj.meshID)];
    const glm::vec3 bMin = mesh.getLocalAabbMin();
    const float zOff = -bMin.z;

    const float yawR   = glm::radians(m_camYawDeg);
    const float pitchR = glm::radians(std::clamp(m_camPitchDeg, -80.0f, 80.0f));
    const float dist   = std::clamp(m_camDistance, 0.45f, 14.0f);
    glm::vec3 camOffset(
        std::sin(yawR) * std::cos(pitchR) * dist,
       -std::cos(yawR) * std::cos(pitchR) * dist,
        std::sin(pitchR) * dist);
    glm::vec3 camPos = m_camTarget + camOffset;

    glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
    glm::mat4 proj = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 60.0f);
    proj[1][1] *= -1.0f;

    req.active        = true;
    req.actorIndex    = selectedObjectIndex;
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

EditModelActions EditModelScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    Cogent::Animation::AnimationController* animController,
    VkDescriptorSet modelPreviewTexture,
    const std::vector<Model>* sceneMeshes,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    bool embedded)
{
    EditModelActions actions{};
    if (!embedded && (!pOpen || !*pOpen)) return actions;

    m_visibleThisFrame = true;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##EditModelEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Edit Model", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return actions;
    }

    GameObject* selObj = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()))
        ? &gameObjects[static_cast<size_t>(selectedObjectIndex)]
        : nullptr;

    // Auto-frame studio camera when switching actor
    const int curActorId = selObj ? selObj->id : -1;
    if (curActorId != m_lastActorId) {
        m_lastActorId     = curActorId;
        m_previewPlaying  = false;
        m_hasPreviewPose  = false;
        m_selectedBoneIdx = -1;
        m_draggingBone    = false;
        m_pinnedBones.clear();
        m_lastTouchedChain.clear();
        m_previewSkinMatrices.clear();
        m_history.clear();
        if (selObj && sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size())) {
            const auto& m = (*sceneMeshes)[static_cast<size_t>(selObj->meshID)];
            const glm::vec3 ext = m.getLocalAabbMax() - m.getLocalAabbMin();
            const float h = std::max(0.25f, ext.z);
            const float r = std::max({ 0.25f, ext.x, ext.y, h });
            m_camTarget   = glm::vec3(0.0f, 0.0f, h * 0.50f);
            m_camDistance = std::clamp(r * 1.55f, 0.75f, 8.0f);
            m_camYawDeg   = 0.0f;
            m_camPitchDeg = 10.0f;
        }
    }

    // [FIX-115] History helpers for Edit Model Studio Undo/Redo
    auto recordUndo = [&](const std::string& label) {
        if (!selObj) return;
        m_history.pushBeforeMutation(EditModelHistoryStack::Capture(
            label, *selObj, animController,
            m_selectedBoneIdx, m_selectedClipIdx, m_previewTime, m_hasPreviewPose, m_pinnedBones));
    };
    auto triggerUndo = [&]() {
        if (!selObj) return;
        std::string lbl;
        if (m_history.undo(*selObj, animController,
                           m_selectedBoneIdx, m_selectedClipIdx, m_previewTime, m_hasPreviewPose,
                           m_previewSkinMatrices, m_pinnedBones, &lbl)) {
            m_previewPlaying = false;
            actions.modifiedScene = true;
            if (onToast) onToast("Undo (Edit Model)", lbl, 0);
        }
    };
    auto triggerRedo = [&]() {
        if (!selObj) return;
        std::string lbl;
        if (m_history.redo(*selObj, animController,
                           m_selectedBoneIdx, m_selectedClipIdx, m_previewTime, m_hasPreviewPose,
                           m_previewSkinMatrices, m_pinnedBones, &lbl)) {
            m_previewPlaying = false;
            actions.modifiedScene = true;
            if (onToast) onToast("Redo (Edit Model)", lbl, 0);
        }
    };

    // [FIX-115] Global Ctrl+Z / Ctrl+Y / Ctrl+Shift+Z shortcut routing while Edit Model is active!
    if (selObj && !ImGui::GetIO().WantTextInput && ImGui::GetIO().KeyCtrl && !m_draggingBone) {
        if (ImGui::IsKeyPressed(ImGuiKey_Z, false)) {
            if (ImGui::GetIO().KeyShift) triggerRedo();
            else triggerUndo();
        } else if (ImGui::IsKeyPressed(ImGuiKey_Y, false)) {
            triggerRedo();
        }
    }

    // Helper: evaluate active Action clip at a given time directly onto selObj's skeleton!
    auto sampleActionAtTime = [&](float tSec, bool stepSecondaryPhys = false) {
        if (!selObj || !selObj->skeleton.enabled || !animController) return;
        auto& clips = animController->getClips();
        if (m_selectedClipIdx < 0 || m_selectedClipIdx >= static_cast<int>(clips.size())) return;
        const auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
        if (!c.hasBoneTracks()) return;
        const glm::mat4 savedModel = selObj->model;
        selObj->model = glm::mat4(1.0f);
        Cogent::Animation::SkeletonSystem::EvaluateBoneClip(*selObj, c, tSec, true, 1.0f, nullptr);
        if (stepSecondaryPhys && selObj->skeleton.enableBonePhysics) {
            Cogent::Animation::SkeletonSystem::StepSpringBoneXPBD(*selObj, std::clamp(deltaTime, 0.001f, 0.05f), nullptr, tSec, nullptr);
        }
        selObj->model = savedModel;
        m_previewSkinMatrices = selObj->skeleton.skinMatrices;
        m_hasPreviewPose      = true;
    };

    // Advance isolated animation preview if playing
    if (m_previewPlaying && selObj && selObj->skeleton.enabled && animController) {
        auto& clips = animController->getClips();
        if (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()) &&
            clips[static_cast<size_t>(m_selectedClipIdx)].hasBoneTracks()) {
            const auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
            const float tStart = c.getEffectiveStart();
            const float tEnd   = std::max(tStart + 0.05f, c.getEffectiveEnd());
            m_previewTime += std::max(0.0f, deltaTime);
            if (m_previewTime > tEnd) m_previewTime = tStart + std::fmod(m_previewTime - tStart, tEnd - tStart);
            sampleActionAtTime(m_previewTime, true);
        } else {
            m_previewPlaying = false;
        }
    }

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = std::clamp(totalW * 0.44f, 304.0f, 450.0f);
    const float leftW  = std::max(180.0f, totalW - rightW);

    // =========================================================================
    // LEFT PANE: INTERACTIVE 3D POSE / AUTO-IK STUDIO VIEWPORT + ACTION TIMELINE
    // =========================================================================
    const float actionBarH = (selObj && selObj->skeleton.enabled && animController) ? 74.0f : 0.0f;
    const float vpPaneH    = std::max(140.0f, totalH - actionBarH);

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::Hex(0x0D0F13));
    ImGui::BeginChild("##EditModelLeftCol", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::BeginChild("##EditModelLeftVP", ImVec2(leftW, vpPaneH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            const ImVec2 vpMin = ImGui::GetCursorScreenPos();
            const ImVec2 vpSz(leftW, vpPaneH);
            const ImVec2 vpMax(vpMin.x + vpSz.x, vpMin.y + vpSz.y);
            ImDrawList* dl = ImGui::GetWindowDrawList();

            const bool hasMesh = (selObj && sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size()));
            const float side = std::min(vpSz.x, vpSz.y);
            const ImVec2 iMin(vpMin.x + (vpSz.x - side) * 0.5f, vpMin.y + (vpSz.y - side) * 0.5f);

            if (hasMesh && modelPreviewTexture != VK_NULL_HANDLE) {
                dl->AddRectFilled(vpMin, vpMax, IM_COL32(15, 17, 22, 255));
                ImGui::SetCursorScreenPos(iMin);
                ImGui::Image((ImTextureID)modelPreviewTexture, ImVec2(side, side));
            } else {
                dl->AddRectFilled(vpMin, vpMax, IM_COL32(15, 17, 22, 255));
                const char* hint = selObj
                    ? "Selected actor has no 3D mesh."
                    : "Select a Character or 3D Model in Scene Hierarchy to pose, animate & edit parts.";
                ImVec2 ts = ImGui::CalcTextSize(hint);
                dl->AddText(ImVec2(vpMin.x + (vpSz.x - ts.x) * 0.5f, vpMin.y + (vpSz.y - ts.y) * 0.5f),
                    C::ToU32(C::TextMuted), hint);
            }

            // Compute exact matching Studio camera View/Proj & zOff for interactive 3D bone picking + Auto-IK!
            float zOff = 0.0f;
            if (hasMesh) {
                zOff = -(*sceneMeshes)[static_cast<size_t>(selObj->meshID)].getLocalAabbMin().z;
            }
            const float yawR   = glm::radians(m_camYawDeg);
            const float pitchR = glm::radians(std::clamp(m_camPitchDeg, -80.0f, 80.0f));
            const float dist   = std::clamp(m_camDistance, 0.45f, 14.0f);
            glm::vec3 camOffset(
                std::sin(yawR) * std::cos(pitchR) * dist,
               -std::cos(yawR) * std::cos(pitchR) * dist,
                std::sin(pitchR) * dist);
            glm::vec3 camPos = m_camTarget + camOffset;
            glm::vec3 camFwd = glm::normalize(m_camTarget - camPos);
            glm::mat4 view   = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
            glm::mat4 proj   = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 60.0f);
            proj[1][1] *= -1.0f;
            glm::mat4 vpMat    = proj * view;
            glm::mat4 invVpMat = glm::inverse(vpMat);

            auto projectStudioToScreen = [&](const glm::vec3& studioP, ImVec2& outScreen) -> bool {
                glm::vec4 clip = vpMat * glm::vec4(studioP, 1.0f);
                if (clip.w <= 0.05f) return false;
                glm::vec3 ndc = glm::vec3(clip) / clip.w;
                outScreen = ImVec2(iMin.x + (ndc.x * 0.5f + 0.5f) * side,
                                   iMin.y + (ndc.y * 0.5f + 0.5f) * side);
                return true;
            };

            auto unprojectToPlane = [&](ImVec2 scr, const glm::vec3& planeOrigin) -> glm::vec3 {
                float nx = ((scr.x - iMin.x) / std::max(1.0f, side)) * 2.0f - 1.0f;
                float ny = ((scr.y - iMin.y) / std::max(1.0f, side)) * 2.0f - 1.0f;
                glm::vec4 n4 = invVpMat * glm::vec4(nx, ny, 0.0f, 1.0f);
                glm::vec4 f4 = invVpMat * glm::vec4(nx, ny, 1.0f, 1.0f);
                glm::vec3 ro = glm::vec3(n4) / std::max(std::abs(n4.w), 1e-5f) * (n4.w < 0.0f ? -1.0f : 1.0f);
                glm::vec3 rf = glm::vec3(f4) / std::max(std::abs(f4.w), 1e-5f) * (f4.w < 0.0f ? -1.0f : 1.0f);
                glm::vec3 rd = glm::normalize(rf - ro);
                float denom  = glm::dot(rd, camFwd);
                if (std::abs(denom) < 1e-5f) return planeOrigin;
                float t = glm::dot(planeOrigin - ro, camFwd) / denom;
                return ro + rd * t;
            };

            // [FIX-111] Draw Interactive 3D Skeleton + Universal Auto-IK Chain Overlay & Bone Picking
            int hoveredBoneIdx = -1;
            const bool canPoseBones = (m_poseModeEnabled && selObj && selObj->skeleton.enabled && !selObj->skeleton.bones.empty());
            std::vector<int> activeChain;
            if (canPoseBones && m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(selObj->skeleton.bones.size())) {
                activeChain = Cogent::Animation::IKSolver::BuildAutoIKChain(
                    selObj->skeleton, m_selectedBoneIdx, m_autoIkChainLen, m_autoIkChainLen <= 4);
            }

            if (canPoseBones) {
                const auto& bones = selObj->skeleton.bones;
                const int nBones  = static_cast<int>(bones.size());
                const ImVec2 mousePos = ImGui::GetIO().MousePos;
                float bestDistPx = 14.0f;

                std::vector<ImVec2> projPts(static_cast<size_t>(nBones), ImVec2(-9999.0f, -9999.0f));
                std::vector<uint8_t> projOk(static_cast<size_t>(nBones), 0u);
                for (int bi = 0; bi < nBones; ++bi) {
                    glm::vec3 sp = glm::vec3(bones[static_cast<size_t>(bi)].currentLocalMatrix[3]) + glm::vec3(0.0f, 0.0f, zOff);
                    if (projectStudioToScreen(sp, projPts[static_cast<size_t>(bi)])) {
                        projOk[static_cast<size_t>(bi)] = 1u;
                        float dx = projPts[static_cast<size_t>(bi)].x - mousePos.x;
                        float dy = projPts[static_cast<size_t>(bi)].y - mousePos.y;
                        float dPx = std::sqrt(dx * dx + dy * dy);
                        if (dPx < bestDistPx) {
                            bestDistPx = dPx;
                            hoveredBoneIdx = bi;
                        }
                    }
                }

                auto inChain = [&](int bi) {
                    return std::find(activeChain.begin(), activeChain.end(), bi) != activeChain.end();
                };
                auto isPinned = [&](int bi) {
                    for (const auto& pin : m_pinnedBones) if (pin.boneIndex == bi) return true;
                    return false;
                };

                dl->PushClipRect(vpMin, vpMax, true);
                // Bone links
                for (int bi = 0; bi < nBones; ++bi) {
                    int p = bones[static_cast<size_t>(bi)].parentBoneIndex;
                    if (p < 0 || p >= nBones || !projOk[static_cast<size_t>(bi)] || !projOk[static_cast<size_t>(p)]) continue;
                    const bool chainSeg = m_autoIkEnabled && inChain(bi) && inChain(p);
                    ImU32 linkCol = chainSeg ? IM_COL32(56, 224, 255, 235) : IM_COL32(215, 222, 235, 95);
                    dl->AddLine(projPts[static_cast<size_t>(p)], projPts[static_cast<size_t>(bi)], linkCol, chainSeg ? 3.0f : 1.2f);
                }
                // Joint handles
                for (int bi = 0; bi < nBones; ++bi) {
                    if (!projOk[static_cast<size_t>(bi)]) continue;
                    const ImVec2 pt = projPts[static_cast<size_t>(bi)];
                    const bool isSel = (bi == m_selectedBoneIdx);
                    const bool isHov = (bi == hoveredBoneIdx);
                    const bool isPin = isPinned(bi);
                    const bool isCh  = m_autoIkEnabled && inChain(bi);
                    float r = isSel ? 6.5f : (isHov ? 5.5f : (isCh ? 4.5f : 3.0f));
                    ImU32 fillCol = isSel ? IM_COL32(242, 201, 76, 255)
                                  : (isCh ? IM_COL32(56, 224, 255, 225)
                                  : (isHov ? IM_COL32(255, 255, 255, 240) : IM_COL32(205, 212, 225, 130)));
                    dl->AddCircleFilled(pt, r, fillCol, 14);
                    if (isSel || isHov) dl->AddCircle(pt, r + 2.5f, IM_COL32(255, 230, 120, 240), 16, 1.6f);
                    if (isPin) dl->AddCircle(pt, r + 4.5f, IM_COL32(235, 87, 87, 255), 16, 2.2f);
                }
                // Hover / Selected bone label
                int labelBone = (hoveredBoneIdx >= 0) ? hoveredBoneIdx : m_selectedBoneIdx;
                if (labelBone >= 0 && labelBone < nBones && projOk[static_cast<size_t>(labelBone)]) {
                    ImVec2 lp = projPts[static_cast<size_t>(labelBone)];
                    dl->AddText(ImVec2(lp.x + 10.0f, lp.y - 8.0f), IM_COL32(248, 220, 118, 255),
                        bones[static_cast<size_t>(labelBone)].name.c_str());
                }
                dl->PopClipRect();
            }

            // Viewport mouse interaction: Bone Pick + Auto-IK Drag (LMB on bone) vs Orbit (LMB empty / RMB)
            ImGui::SetCursorScreenPos(vpMin);
            ImGui::InvisibleButton("##EditModelOrbit", vpSz);
            const bool vpHovered = ImGui::IsItemHovered();

            if (canPoseBones && vpHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && hoveredBoneIdx >= 0) {
                m_selectedBoneIdx = hoveredBoneIdx;
                m_draggingBone    = true;
                m_previewPlaying  = false;
                m_dragPlaneOrigin = glm::vec3(selObj->skeleton.bones[static_cast<size_t>(m_selectedBoneIdx)].currentLocalMatrix[3])
                                  + glm::vec3(0.0f, 0.0f, zOff);
                const std::string dragLbl = std::string(m_autoIkEnabled ? "Auto-IK " : "FK Rotate ") +
                    selObj->skeleton.bones[static_cast<size_t>(m_selectedBoneIdx)].name;
                m_history.beginDrag(EditModelHistoryStack::Capture(
                    dragLbl, *selObj, animController,
                    m_selectedBoneIdx, m_selectedClipIdx, m_previewTime, m_hasPreviewPose, m_pinnedBones));
            }

            if (m_draggingBone && canPoseBones && m_selectedBoneIdx >= 0 &&
                m_selectedBoneIdx < static_cast<int>(selObj->skeleton.bones.size())) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 1.0f)) {
                        GameObject poseActor = *selObj;
                        poseActor.model = glm::mat4(1.0f);
                        if (m_autoIkEnabled) {
                            glm::vec3 targetStudio = unprojectToPlane(ImGui::GetIO().MousePos, m_dragPlaneOrigin);
                            glm::vec3 targetLocal  = targetStudio - glm::vec3(0.0f, 0.0f, zOff);
                            auto ikRes = Cogent::Animation::IKSolver::SolveAutoIKForBone(
                                poseActor, m_selectedBoneIdx, targetLocal,
                                m_autoIkChainLen, m_autoIkWeight, m_autoIkConeDeg,
                                nullptr, m_pinnedBones.empty() ? nullptr : &m_pinnedBones,
                                m_anatomicalLimitsEnabled, m_reachCascadeEnabled);
                            if (ikRes.solved) {
                                m_lastTouchedChain = ikRes.chainBones;
                            }
                        } else {
                            // FK Drag Rotation around camera view axis (respecting Anti-Twist Anatomical ROM!)
                            ImVec2 md = ImGui::GetIO().MouseDelta;
                            float yawD = glm::radians(md.x * 0.65f);
                            float pitD = glm::radians(md.y * 0.65f);
                            glm::quat dq = glm::angleAxis(yawD, glm::vec3(0.0f, 0.0f, 1.0f)) *
                                           glm::angleAxis(pitD, glm::vec3(1.0f, 0.0f, 0.0f));
                            Cogent::Animation::IKSolver::ApplyFKBoneRotation(poseActor, m_selectedBoneIdx, dq, m_anatomicalLimitsEnabled);
                            m_lastTouchedChain = { m_selectedBoneIdx };
                        }
                        selObj->skeleton.bones        = poseActor.skeleton.bones;
                        selObj->skeleton.skinMatrices = poseActor.skeleton.skinMatrices;
                        m_previewSkinMatrices         = poseActor.skeleton.skinMatrices;
                        m_hasPreviewPose              = true;
                        m_history.markDragMutated();
                    }
                } else {
                    // Drag finished -> Coalesce entire multi-frame drag into 1 Undo entry (+ Auto-Key if enabled)!
                    m_draggingBone = false;
                    const bool committed = m_history.commitDrag();
                    if (committed) actions.modifiedScene = true;
                    if (committed && m_autoKeyEnabled && animController) {
                        auto& clips = animController->getClips();
                        if (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size())) {
                            clips[static_cast<size_t>(m_selectedClipIdx)].insertBonePoseKeyframe(
                                *selObj, m_previewTime, m_lastTouchedChain);
                            actions.modifiedScene = true;
                        }
                    }
                }
            } else {
                // Standard Studio Orbit / Pan / Zoom
                if (ImGui::IsItemActive() && (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f))) {
                    ImVec2 d = ImGui::GetIO().MouseDelta;
                    m_camYawDeg   += d.x * 0.45f;
                    m_camPitchDeg  = std::clamp(m_camPitchDeg + d.y * 0.35f, -75.0f, 75.0f);
                }
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                    ImVec2 d = ImGui::GetIO().MouseDelta;
                    m_camTarget.z = std::clamp(m_camTarget.z + d.y * 0.004f * m_camDistance, -2.0f, 4.0f);
                }
                if (vpHovered) {
                    float w = ImGui::GetIO().MouseWheel;
                    if (w != 0.0f) m_camDistance = std::clamp(m_camDistance * (1.0f - w * 0.12f), 0.45f, 14.0f);
                }
            }

            // Keyboard shortcuts inside Pose Studio: [I] Insert Keyframe, [P] Pin/Unpin Selected Bone
            if (canPoseBones && ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) && !ImGui::GetIO().WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_I) && animController) {
                    auto& clips = animController->getClips();
                    if (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size())) {
                        recordUndo("Insert Keyframe");
                        int kCnt = clips[static_cast<size_t>(m_selectedClipIdx)].insertBonePoseKeyframe(*selObj, m_previewTime, m_lastTouchedChain);
                        actions.modifiedScene = true;
                        if (onToast) onToast("Keyframe Inserted (I)", std::to_string(kCnt) + " bone(s) keyed at " + std::to_string(m_previewTime).substr(0, 4) + "s", 0);
                    }
                }
                if (ImGui::IsKeyPressed(ImGuiKey_P) && m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(selObj->skeleton.bones.size())) {
                    recordUndo("Pin/Unpin " + selObj->skeleton.bones[static_cast<size_t>(m_selectedBoneIdx)].name);
                    auto it = std::find_if(m_pinnedBones.begin(), m_pinnedBones.end(), [&](const auto& pin) { return pin.boneIndex == m_selectedBoneIdx; });
                    if (it != m_pinnedBones.end()) {
                        m_pinnedBones.erase(it);
                    } else {
                        Cogent::Animation::PinnedBoneTarget pt{};
                        pt.boneIndex   = m_selectedBoneIdx;
                        pt.worldPos    = glm::vec3(selObj->skeleton.bones[static_cast<size_t>(m_selectedBoneIdx)].currentLocalMatrix[3]);
                        pt.chainLength = m_autoIkChainLen;
                        m_pinnedBones.push_back(pt);
                    }
                }
            }

            // Top-left info pill
            ImGui::SetCursorScreenPos(ImVec2(vpMin.x + 10.0f, vpMin.y + 10.0f));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.07f, 0.09f, 0.86f));
            ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 4.0f));
            if (ImGui::BeginChild("##EditModelBadge", ImVec2(262.0f, 42.0f), true, ImGuiWindowFlags_NoScrollbar)) {
                ImGui::TextColored(C::GoldPrimary, m_poseModeEnabled && m_autoIkEnabled ? "POSE & AUTO-IK STAGE" : "EDIT MODEL STAGE");
                if (canPoseBones && m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(selObj->skeleton.bones.size())) {
                    ImGui::TextColored(C::InfoCyan, "Bone: %s (Drag to Pose)", selObj->skeleton.bones[static_cast<size_t>(m_selectedBoneIdx)].name.c_str());
                } else {
                    ImGui::TextColored(C::TextSecondary, "%s — Click & drag any bone", selObj ? selObj->name.c_str() : "(None)");
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor();

            // Top-right [FIX-115] Undo/Redo + Pose/Auto-IK, Shade & Grid toolbar
            const float tbX = std::max(vpMin.x + 276.0f, vpMax.x - 392.0f);
            ImGui::SetCursorScreenPos(ImVec2(tbX, vpMin.y + 10.0f));
            ImGui::BeginDisabled(!m_history.canUndo());
            if (UI::OutlineButton("Undo", ImVec2(48.0f, 24.0f), m_history.canUndo())) triggerUndo();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (m_history.canUndo()) ImGui::SetTooltip("Undo: %s (Ctrl+Z) [%zu/%zu]", m_history.nextUndoLabel().c_str(), m_history.undoCount(), EditModelHistoryStack::kMaxHistoryDepth);
                else ImGui::SetTooltip("Nothing to Undo (Ctrl+Z)");
            }
            ImGui::SameLine(0.0f, 4.0f);
            ImGui::BeginDisabled(!m_history.canRedo());
            if (UI::OutlineButton("Redo", ImVec2(48.0f, 24.0f), m_history.canRedo())) triggerRedo();
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
                if (m_history.canRedo()) ImGui::SetTooltip("Redo: %s (Ctrl+Y / Ctrl+Shift+Z) [%zu]", m_history.nextRedoLabel().c_str(), m_history.redoCount());
                else ImGui::SetTooltip("Nothing to Redo (Ctrl+Y)");
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton(m_poseModeEnabled ? "Pose:ON" : "Pose:OFF", ImVec2(68.0f, 24.0f), m_poseModeEnabled)) {
                m_poseModeEnabled = !m_poseModeEnabled;
            }
            ImGui::SameLine(0.0f, 4.0f);
            const char* shadeLbl = (m_shadeMode == 0) ? "Clay" : ((m_shadeMode == 1) ? "Lit" : "Tex");
            if (UI::OutlineButton(m_showGrid ? "Grid:ON" : "Grid", ImVec2(58.0f, 24.0f), m_showGrid)) m_showGrid = !m_showGrid;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton(shadeLbl, ImVec2(44.0f, 24.0f), m_shadeMode == 2)) m_shadeMode = (m_shadeMode + 1) % 3;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton("Reset Cam", ImVec2(72.0f, 24.0f))) {
                m_camYawDeg = 0.0f; m_camPitchDeg = 10.0f; m_lastActorId = -1;
            }
        }
        ImGui::EndChild();

        // ---------------------------------------------------------------------
        // [FIX-111] COMPACT BLENDER-STYLE ACTION TIMELINE BAR (Bottom of Left Pane)
        // ---------------------------------------------------------------------
        if (actionBarH > 0.0f) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL2);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
            ImGui::BeginChild("##ActionTimelineStrip", ImVec2(leftW, actionBarH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                auto& clips = animController->getClips();
                if (m_selectedClipIdx < 0 || m_selectedClipIdx >= static_cast<int>(clips.size())) {
                    m_selectedClipIdx = clips.empty() ? -1 : 0;
                }
                const bool hasClip = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()));
                float clipDur = hasClip ? std::max(0.1f, clips[static_cast<size_t>(m_selectedClipIdx)].duration) : 2.0f;

                // Row 1: Playback & Keyframe Authoring buttons
                ImGui::BeginDisabled(!hasClip);
                if (UI::OutlineButton(m_previewPlaying ? "Pause" : "Play", ImVec2(54.0f, 22.0f), m_previewPlaying)) {
                    m_previewPlaying = !m_previewPlaying;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::SecondaryButton("|<", ImVec2(28.0f, 22.0f))) {
                    m_previewPlaying = false;
                    m_previewTime = 0.0f;
                    sampleActionAtTime(0.0f);
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::PrimaryButton("Key Pose (I)", ImVec2(86.0f, 22.0f))) {
                    recordUndo("Insert Keyframe");
                    auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
                    int kCnt = c.insertBonePoseKeyframe(*selObj, m_previewTime);
                    actions.modifiedScene = true;
                    if (onToast) onToast("Action Keyframed", c.name + ": " + std::to_string(kCnt) + " bones @ " + std::to_string(m_previewTime).substr(0, 4) + "s", 0);
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::SecondaryButton("Del Key", ImVec2(58.0f, 22.0f))) {
                    recordUndo("Delete Keyframe");
                    clips[static_cast<size_t>(m_selectedClipIdx)].removeBoneKeyframeAt(m_previewTime);
                    actions.modifiedScene = true;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::OutlineButton(m_autoKeyEnabled ? "Auto-Key:ON" : "Auto-Key", ImVec2(84.0f, 22.0f), m_autoKeyEnabled)) {
                    m_autoKeyEnabled = !m_autoKeyEnabled;
                }
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(C::GoldHover, "%.2fs / %.2fs", m_previewTime, clipDur);
                ImGui::EndDisabled();

                // Row 2: Scrubber Slider + Golden Keyframe Diamonds
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImVec2 sPos = ImGui::GetCursorScreenPos();
                float  sW   = ImGui::GetContentRegionAvail().x;
                if (ImGui::SliderFloat("##ActScrub", &m_previewTime, 0.0f, clipDur, "")) {
                    m_previewPlaying = false;
                    sampleActionAtTime(m_previewTime);
                }
                if (hasClip) {
                    auto kTimes = clips[static_cast<size_t>(m_selectedClipIdx)].collectBoneKeyframeTimes();
                    ImDrawList* tdl = ImGui::GetWindowDrawList();
                    const float cy = sPos.y + 10.0f;
                    for (float kt : kTimes) {
                        float u = std::clamp(kt / clipDur, 0.0f, 1.0f);
                        float cx = sPos.x + 8.0f + u * std::max(1.0f, sW - 16.0f);
                        ImVec2 dPts[4] = { ImVec2(cx, cy - 5.0f), ImVec2(cx + 5.0f, cy), ImVec2(cx, cy + 5.0f), ImVec2(cx - 5.0f, cy) };
                        tdl->AddConvexPolyFilled(dPts, 4, IM_COL32(242, 201, 76, 255));
                    }
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // RIGHT PANE: BLENDER ACTION BANK + UNIVERSAL AUTO-IK + MODEL PARTS
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##EditModelRightPane", ImVec2(rightW, totalH), true);
    {
        UI::StudioHeader(UI::Icons::Person, "Pose, Auto-IK & Model");

        if (!selObj) {
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::TextColored(C::TextMuted, "Select a 3D model or character in Scene Hierarchy.");
        } else {
            // -----------------------------------------------------------------
            // CARD 1: [FIX-111] UNIVERSAL AUTO-IK FOR EVERY BONE & POSE TOOLS
            // -----------------------------------------------------------------
            if (selObj->skeleton.enabled && !selObj->skeleton.bones.empty() &&
                UI::StudioGroupBegin("EMAutoIKGrp", "Universal Auto-IK & Pose Controls", true)) {
                auto& skel = selObj->skeleton;
                if (UI::BeginPropertyTable("##EMAutoIKTbl")) {
                    UI::PropertyRow("Auto-IK Mode");
                    UI::ToggleSwitch("##EMAutoIKOn", &m_autoIkEnabled);
                    UI::PropertyRow("Anatomical Limits");
                    UI::ToggleSwitch("##EMAnatLim", &m_anatomicalLimitsEnabled);
                    UI::PropertyRow("Reach Cascade");
                    UI::ToggleSwitch("##EMReachCasc", &m_reachCascadeEnabled);
                    UI::PropertyRow("Chain Length");
                    UI::GoldSliderInt("EMIKLen", &m_autoIkChainLen, 2, 8, "%d bones");
                    UI::PropertyRow("IK Weight");
                    UI::GoldSliderFloat("EMIKW", &m_autoIkWeight, 0.0f, 1.0f, "%.2f");
                    UI::PropertyRow("Cone Limit");
                    UI::GoldSliderFloat("EMIKCone", &m_autoIkConeDeg, 15.0f, 120.0f, "%.0f deg");
                    UI::EndPropertyTable();
                }

                // Quick-Pick Limb/Bone Selector (Humanoid slots + ANY bone combo!)
                if (!skel.humanoidAvatar.configured) Cogent::Animation::SkeletonSystem::AutoMapHumanoidAvatar(skel);
                const auto& av = skel.humanoidAvatar;
                struct QuickBone { const char* lbl; ::HumanoidBoneSlot slot; };
                const QuickBone qbs[6] = {
                    { "L.Hand", ::HumanoidBoneSlot::LeftHand },
                    { "R.Hand", ::HumanoidBoneSlot::RightHand },
                    { "L.Foot", ::HumanoidBoneSlot::LeftFoot },
                    { "R.Foot", ::HumanoidBoneSlot::RightFoot },
                    { "Head",   ::HumanoidBoneSlot::Head },
                    { "Hips",   ::HumanoidBoneSlot::Hips }
                };
                const float chipW = std::max(44.0f, (ImGui::GetContentRegionAvail().x - 10.0f) / 3.0f);
                for (int qi = 0; qi < 6; ++qi) {
                    if (qi % 3 != 0) ImGui::SameLine(0.0f, 5.0f);
                    int bIdx = av.getBone(qbs[qi].slot);
                    ImGui::BeginDisabled(bIdx < 0);
                    if (UI::OutlineButton(qbs[qi].lbl, ImVec2(chipW, 21.0f), bIdx >= 0 && m_selectedBoneIdx == bIdx)) {
                        m_selectedBoneIdx = bIdx;
                    }
                    ImGui::EndDisabled();
                }

                // Pin Bone / Clear Pins / Mirror Pose L<->R / Reset T-Pose
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                const bool validBone = (m_selectedBoneIdx >= 0 && m_selectedBoneIdx < static_cast<int>(skel.bones.size()));
                ImGui::BeginDisabled(!validBone);
                if (UI::OutlineButton("Pin / Unpin Bone (P)", ImVec2(halfW, 22.0f), !m_pinnedBones.empty())) {
                    recordUndo("Pin/Unpin " + skel.bones[static_cast<size_t>(m_selectedBoneIdx)].name);
                    auto it = std::find_if(m_pinnedBones.begin(), m_pinnedBones.end(), [&](const auto& pin) { return pin.boneIndex == m_selectedBoneIdx; });
                    if (it != m_pinnedBones.end()) {
                        m_pinnedBones.erase(it);
                    } else {
                        Cogent::Animation::PinnedBoneTarget pt{};
                        pt.boneIndex   = m_selectedBoneIdx;
                        pt.worldPos    = glm::vec3(skel.bones[static_cast<size_t>(m_selectedBoneIdx)].currentLocalMatrix[3]);
                        pt.chainLength = m_autoIkChainLen;
                        m_pinnedBones.push_back(pt);
                    }
                }
                ImGui::EndDisabled();
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton(("Clear Pins (" + std::to_string(m_pinnedBones.size()) + ")").c_str(), ImVec2(halfW, 22.0f))) {
                    if (!m_pinnedBones.empty()) {
                        recordUndo("Clear Pins");
                        m_pinnedBones.clear();
                    }
                }

                if (UI::SecondaryButton("Mirror Pose L <-> R", ImVec2(halfW, 22.0f))) {
                    recordUndo("Mirror Pose L<->R");
                    GameObject poseActor = *selObj;
                    poseActor.model = glm::mat4(1.0f);
                    int pairs = Cogent::Animation::IKSolver::MirrorSkeletonPoseLR(poseActor);
                    selObj->skeleton.bones        = poseActor.skeleton.bones;
                    selObj->skeleton.skinMatrices = poseActor.skeleton.skinMatrices;
                    m_previewSkinMatrices         = poseActor.skeleton.skinMatrices;
                    m_hasPreviewPose              = true;
                    if (onToast) onToast("Pose Mirrored", "Swapped " + std::to_string(pairs) + " L/R bone pairs", 0);
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::SecondaryButton("Reset T-Pose", ImVec2(halfW, 22.0f))) {
                    recordUndo("Reset T-Pose");
                    m_previewPlaying = false;
                    m_hasPreviewPose = false;
                    m_previewSkinMatrices.clear();
                    m_pinnedBones.clear();
                    Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                }
            }
            if (selObj->skeleton.enabled && !selObj->skeleton.bones.empty()) UI::StudioGroupEnd();

            // -----------------------------------------------------------------
            // CARD 2: BLENDER-STYLE ACTION / CLIP BANK & ANIMATION AUTHORING
            // -----------------------------------------------------------------
            if (animController && UI::StudioGroupBegin("EMAnimAuthorGrp", "Action / Clip Bank (Blender Style)", true)) {
                auto& clips = animController->getClips();
                if (m_selectedClipIdx < 0 || m_selectedClipIdx >= static_cast<int>(clips.size())) {
                    m_selectedClipIdx = clips.empty() ? -1 : 0;
                }

                // 1. Batch Multi-File & Folder Import
                {
                    const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    if (UI::OutlineButton("Import Anims...", ImVec2(halfW, 22.0f), true)) {
                        auto files = Cogent::Platform::PickAnimationFilesNative(
                            L"Import Animation Clip(s) — Multi-Select Supported", true);
                        if (!files.empty()) {
                            auto br = animController->importClipsFromFiles(files, true);
                            if (br.importedCount > 0 && br.firstAddedIdx >= 0) {
                                m_selectedClipIdx = br.firstAddedIdx;
                                m_previewPlaying  = false;
                                m_hasPreviewPose  = false;
                                m_previewSkinMatrices.clear();
                                if (selObj->skeleton.enabled) Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                                if (onToast) onToast("Batch Import", std::to_string(br.importedCount) + " clip(s) added (Reset to T-Pose)", 0);
                            }
                        }
                    }
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::OutlineButton("Import Folder...", ImVec2(halfW, 22.0f), false)) {
                        std::string folder = Cogent::Platform::PickFolderNative(L"Select Animation Folder");
                        if (!folder.empty()) {
                            auto br = animController->importClipsFromFolder(folder, true, true);
                            if (br.importedCount > 0 && br.firstAddedIdx >= 0) {
                                m_selectedClipIdx = br.firstAddedIdx;
                                m_previewPlaying  = false;
                                m_hasPreviewPose  = false;
                                m_previewSkinMatrices.clear();
                                if (selObj->skeleton.enabled) Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                                if (onToast) onToast("Folder Import", std::to_string(br.importedCount) + " clip(s) added (Reset to T-Pose)", 0);
                            }
                        }
                    }
                }

                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                // 2. Active Action Selector (instant switch updates character pose!)
                const char* curLbl = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()))
                    ? clips[static_cast<size_t>(m_selectedClipIdx)].name.c_str() : "(No Action)";
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##EMClipSel", curLbl)) {
                    for (int ci = 0; ci < static_cast<int>(clips.size()); ++ci) {
                        const auto& cl = clips[static_cast<size_t>(ci)];
                        char opt[128];
                        snprintf(opt, sizeof(opt), "%s [%.1fs, %zu keys]##EMc%d",
                            cl.name.c_str(), cl.getEffectiveDuration(), cl.collectBoneKeyframeTimes().size(), ci);
                        if (ImGui::Selectable(opt, ci == m_selectedClipIdx)) {
                            m_selectedClipIdx = ci;
                            m_previewTime     = cl.getEffectiveStart();
                            m_previewPlaying  = false;
                            animController->setActiveClipIndex(ci);
                            if (cl.hasBoneTracks()) sampleActionAtTime(m_previewTime);
                        }
                    }
                    ImGui::EndCombo();
                }

                const bool hasClip = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()));
                ImGui::BeginDisabled(!hasClip);
                if (UI::PrimaryButton("Apply Action to Actor (Default State)", ImVec2(-FLT_MIN, 24.0f))) {
                    const std::string clipName = clips[static_cast<size_t>(m_selectedClipIdx)].name;
                    selObj->animator.enabled = true;
                    if (!selObj->animator.controller) {
                        auto ctrl = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
                        ctrl->name = selObj->name + "_Animator";
                        ctrl->addState("Idle", 200.0f, 160.0f, clipName);
                        selObj->animator.controller = ctrl;
                    } else {
                        auto& ctrl = *selObj->animator.controller;
                        if (auto* defSt = ctrl.findState(ctrl.defaultStateId)) defSt->clipName = clipName;
                        else if (!ctrl.states.empty()) ctrl.states.front().clipName = clipName;
                        else ctrl.addState("Idle", 200.0f, 160.0f, clipName);
                    }
                    animController->setActiveClipIndex(m_selectedClipIdx);
                    actions.modifiedScene = true;
                    if (onToast) onToast("Action Applied", clipName + " assigned to " + selObj->name, 0);
                }

                // Duplicate / Delete Action buttons
                {
                    const float thirdW = std::max(54.0f, (ImGui::GetContentRegionAvail().x - 8.0f) / 3.0f);
                    if (UI::SecondaryButton("Duplicate", ImVec2(thirdW, 21.0f))) {
                        recordUndo("Duplicate Action");
                        auto dup = clips[static_cast<size_t>(m_selectedClipIdx)];
                        dup.name += "_Copy";
                        clips.push_back(std::move(dup));
                        m_selectedClipIdx = static_cast<int>(clips.size()) - 1;
                        animController->setActiveClipIndex(m_selectedClipIdx);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("Save .canim", ImVec2(thirdW, 21.0f))) {
                        auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
                        std::string outP = "Assets/Animations/" + c.name + ".canim";
                        if (c.saveToFile(outP) && onToast) onToast("Action Saved", outP, 0);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::BeginDisabled(clips.size() <= 1);
                    if (UI::SecondaryButton("Delete", ImVec2(thirdW, 21.0f))) {
                        recordUndo("Delete Action");
                        clips.erase(clips.begin() + m_selectedClipIdx);
                        m_selectedClipIdx = std::clamp(m_selectedClipIdx, 0, static_cast<int>(clips.size()) - 1);
                        animController->setActiveClipIndex(m_selectedClipIdx);
                    }
                    ImGui::EndDisabled();
                }
                ImGui::EndDisabled();

                ImGui::Dummy(ImVec2(0.0f, 5.0f));
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                // 3. Create New Action Clip
                ImGui::TextColored(C::GoldHover, "Create New Action Clip");
                if (UI::BeginPropertyTable("##EMNewClipTbl")) {
                    UI::PropertyRow("Action Name");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputText("##EMNewClipNm", m_newClipName, sizeof(m_newClipName));
                    UI::PropertyRow("Duration");
                    UI::GoldSliderFloat("EMNewDur", &m_newClipDuration, 0.25f, 30.0f, "%.2f s");
                    UI::PropertyRow("FPS");
                    UI::GoldSliderFloat("EMNewFps", &m_newClipFps, 12.0f, 60.0f, "%.0f fps");
                    UI::EndPropertyTable();
                }
                if (UI::OutlineButton("+ Create & Select New Action", ImVec2(-FLT_MIN, 23.0f), true)) {
                    recordUndo("Create Action");
                    std::string baseName = (m_newClipName[0] != '\0') ? std::string(m_newClipName) : "NewAction";
                    std::string uniqueName = baseName;
                    for (int suffix = 2; suffix < 999; ++suffix) {
                        bool exists = false;
                        for (const auto& c : clips) if (c.name == uniqueName) { exists = true; break; }
                        if (!exists) break;
                        uniqueName = baseName + "_" + std::to_string(suffix);
                    }
                    Cogent::Animation::AnimationClip nc{};
                    nc.name     = uniqueName;
                    nc.duration = std::clamp(m_newClipDuration, 0.25f, 60.0f);
                    nc.fps      = std::clamp(m_newClipFps, 12.0f, 60.0f);
                    nc.loop     = true;
                    // Seed frame 0 bind pose if character has a skeleton so playhead immediately works!
                    if (selObj->skeleton.enabled) {
                        nc.insertBonePoseKeyframe(*selObj, 0.0f);
                    }
                    clips.push_back(std::move(nc));
                    m_selectedClipIdx = static_cast<int>(clips.size()) - 1;
                    m_previewTime     = 0.0f;
                    animController->setActiveClipIndex(m_selectedClipIdx);
                    actions.modifiedScene = true;
                    if (onToast) onToast("New Action Created", "'" + uniqueName + "' — drag any bone & press I to keyframe!", 0);
                }
            }
            if (animController) UI::StudioGroupEnd();

            // -----------------------------------------------------------------
            // CARD 3: SUBMESH PARTS — DETACH AS STANDALONE ACTOR / DELETE PART
            // -----------------------------------------------------------------
            if (UI::StudioGroupBegin("EMPartsGrp", "Model Parts / SubMeshes (Detach or Delete)", false)) {
                const Model* model = (sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size()))
                    ? &(*sceneMeshes)[static_cast<size_t>(selObj->meshID)] : nullptr;

                if (!model || model->getSubMeshes().empty()) {
                    ImGui::TextColored(C::TextMuted, "Single-mesh primitive (0 sub-parts).");
                } else {
                    const auto& subs = model->getSubMeshes();
                    size_t removedCnt = 0;
                    for (size_t si = 0; si < subs.size(); ++si) {
                        if (selObj->isSubMeshRemoved(si)) ++removedCnt;
                    }
                    ImGui::TextColored(C::TextSecondary, "Parts: %zu  |  Removed/Detached: %zu", subs.size(), removedCnt);
                    if (removedCnt > 0) {
                        ImGui::SameLine(0.0f, 8.0f);
                        if (UI::OutlineButton("Restore All", ImVec2(84.0f, 20.0f), true)) {
                            recordUndo("Restore All Parts");
                            actions.pushUndo = true;
                            selObj->subMeshRemoved.assign(subs.size(), 0u);
                            selObj->subMeshVisible.assign(subs.size(), 1u);
                            actions.modifiedScene = true;
                            if (onToast) onToast("Parts Restored", "All " + std::to_string(subs.size()) + " parts visible", 0);
                        }
                    }

                    if (subs.size() > 6) {
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputTextWithHint("##EMPartSearch", "Filter parts (weapon, hair, dress)...", m_partFilter, sizeof(m_partFilter));
                    }
                    const std::string qLow = (subs.size() > 6) ? LowerCopyStr(m_partFilter) : std::string{};

                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    const float listH = std::min(210.0f, std::max(88.0f, static_cast<float>(subs.size()) * 30.0f + 8.0f));
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::Hex(0x101318));
                    ImGui::BeginChild("##EMPartsList", ImVec2(-FLT_MIN, listH), true);
                    for (size_t si = 0; si < subs.size(); ++si) {
                        const auto& sub = subs[si];
                        std::string pName = sub.name.empty() ? ("Part_" + std::to_string(si)) : sub.name;
                        if (!qLow.empty() && LowerCopyStr(pName).find(qLow) == std::string::npos) continue;

                        const bool isRem = selObj->isSubMeshRemoved(si);
                        const bool isVis = !isRem && selObj->isSubMeshVisible(si);

                        ImGui::PushID(static_cast<int>(si) + 7000);
                        ImGui::BeginDisabled(isRem);
                        if (ImGui::SmallButton(isVis ? UI::Icons::Eye : "-")) {
                            recordUndo("Toggle Part " + pName);
                            selObj->setSubMeshVisible(si, subs.size(), !isVis);
                            actions.modifiedScene = true;
                        }
                        ImGui::EndDisabled();
                        ImGui::SameLine(0.0f, 5.0f);

                        const float availRow = ImGui::GetContentRegionAvail().x;
                        const float btnsW    = isRem ? 68.0f : 124.0f;
                        const float nameW    = std::max(60.0f, availRow - btnsW);
                        ImVec2 cursorStart   = ImGui::GetCursorPos();
                        char rowLbl[96];
                        snprintf(rowLbl, sizeof(rowLbl), "%s (%u tris)%s",
                            pName.c_str(), sub.indexCount / 3u, isRem ? " [Removed]" : "");
                        ImGui::TextColored(isRem ? C::TextMuted : (isVis ? C::TextPrimary : C::TextSecondary), "%.*s",
                            static_cast<int>(std::min<size_t>(strlen(rowLbl), static_cast<size_t>(std::max(10.0f, nameW / 6.5f)))), rowLbl);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", rowLbl);

                        ImGui::SetCursorPos(ImVec2(cursorStart.x + nameW + 4.0f, cursorStart.y - 1.0f));
                        if (isRem) {
                            if (UI::OutlineButton("Restore", ImVec2(60.0f, 20.0f), true)) {
                                recordUndo("Restore Part " + pName);
                                actions.pushUndo = true;
                                selObj->setSubMeshRemoved(si, subs.size(), false);
                                selObj->setSubMeshVisible(si, subs.size(), true);
                                actions.modifiedScene = true;
                            }
                        } else {
                            if (UI::OutlineButton("Detach", ImVec2(56.0f, 20.0f), true)) {
                                recordUndo("Detach Part " + pName);
                                actions.detachActorIdx   = selectedObjectIndex;
                                actions.detachSubMeshIdx = static_cast<int>(si);
                            }
                            ImGui::SameLine(0.0f, 4.0f);
                            if (UI::SecondaryButton("Delete", ImVec2(54.0f, 20.0f))) {
                                recordUndo("Delete Part " + pName);
                                actions.pushUndo = true;
                                selObj->setSubMeshRemoved(si, subs.size(), true);
                                actions.modifiedScene = true;
                                if (onToast) onToast("Part Deleted", pName + " removed from " + selObj->name, 0);
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
            }
            UI::StudioGroupEnd();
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
