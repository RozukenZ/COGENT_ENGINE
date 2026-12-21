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
    const glm::vec3 bMax = mesh.getLocalAabbMax();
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
        m_lastActorId    = curActorId;
        m_previewPlaying = false;
        m_hasPreviewPose = false;
        m_previewSkinMatrices.clear();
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

    // Advance isolated animation preview if playing in Edit Model tab
    if (m_previewPlaying && selObj && selObj->skeleton.enabled && animController) {
        auto& clips = animController->getClips();
        if (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()) &&
            clips[static_cast<size_t>(m_selectedClipIdx)].hasBoneTracks()) {
            const auto& c = clips[static_cast<size_t>(m_selectedClipIdx)];
            const float tStart = c.getEffectiveStart();
            const float tEnd   = std::max(tStart + 0.05f, c.getEffectiveEnd());
            m_previewTime += std::max(0.0f, deltaTime);
            if (m_previewTime > tEnd) m_previewTime = tStart + std::fmod(m_previewTime - tStart, tEnd - tStart);
            GameObject isoCopy = *selObj;
            isoCopy.model = glm::mat4(1.0f);
            Cogent::Animation::SkeletonSystem::EvaluateBoneClip(isoCopy, c, m_previewTime, true, 1.0f, nullptr);
            m_previewSkinMatrices = std::move(isoCopy.skeleton.skinMatrices);
            m_hasPreviewPose = true;
        } else {
            m_previewPlaying = false;
        }
    }

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = std::clamp(totalW * 0.44f, 296.0f, 440.0f);
    const float leftW  = std::max(180.0f, totalW - rightW);

    // =========================================================================
    // LEFT PANE: ISOLATED 3D MODEL PREVIEW (Shared ModelPreviewPass)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::Hex(0x0D0F13));
    ImGui::BeginChild("##EditModelLeftVP", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const ImVec2 vpMin = ImGui::GetCursorScreenPos();
        const ImVec2 vpSz(leftW, totalH);
        const ImVec2 vpMax(vpMin.x + vpSz.x, vpMin.y + vpSz.y);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        const bool hasMesh = (selObj && sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size()));
        if (hasMesh && modelPreviewTexture != VK_NULL_HANDLE) {
            // Preserve 1:1 aspect ratio centered cleanly in viewport pane
            const float side = std::min(vpSz.x, vpSz.y);
            const ImVec2 iMin(vpMin.x + (vpSz.x - side) * 0.5f, vpMin.y + (vpSz.y - side) * 0.5f);
            dl->AddRectFilled(vpMin, vpMax, IM_COL32(15, 17, 22, 255));
            ImGui::SetCursorScreenPos(iMin);
            ImGui::Image((ImTextureID)modelPreviewTexture, ImVec2(side, side));
        } else {
            dl->AddRectFilled(vpMin, vpMax, IM_COL32(15, 17, 22, 255));
            const char* hint = selObj
                ? "Selected actor has no 3D mesh."
                : "Select a Character or 3D Model in Scene Hierarchy to edit parts & animations.";
            ImVec2 ts = ImGui::CalcTextSize(hint);
            dl->AddText(ImVec2(vpMin.x + (vpSz.x - ts.x) * 0.5f, vpMin.y + (vpSz.y - ts.y) * 0.5f),
                C::ToU32(C::TextMuted), hint);
        }

        // Orbit / Zoom / Pan interaction on preview canvas
        ImGui::SetCursorScreenPos(vpMin);
        ImGui::InvisibleButton("##EditModelOrbit", vpSz);
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            m_camYawDeg   += d.x * 0.45f;
            m_camPitchDeg  = std::clamp(m_camPitchDeg + d.y * 0.35f, -75.0f, 75.0f);
        }
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
            ImVec2 d = ImGui::GetIO().MouseDelta;
            m_camTarget.z = std::clamp(m_camTarget.z + d.y * 0.004f * m_camDistance, -2.0f, 4.0f);
        }
        if (ImGui::IsItemHovered()) {
            float w = ImGui::GetIO().MouseWheel;
            if (w != 0.0f) m_camDistance = std::clamp(m_camDistance * (1.0f - w * 0.12f), 0.45f, 14.0f);
        }

        // Top-left info pill
        ImGui::SetCursorScreenPos(ImVec2(vpMin.x + 10.0f, vpMin.y + 10.0f));
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.06f, 0.07f, 0.09f, 0.84f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 4.0f));
        if (ImGui::BeginChild("##EditModelBadge", ImVec2(226.0f, 40.0f), true, ImGuiWindowFlags_NoScrollbar)) {
            ImGui::TextColored(C::GoldPrimary, "EDIT MODEL STAGE");
            ImGui::TextColored(C::TextSecondary, "%s", selObj ? selObj->name.c_str() : "(None)");
        }
        ImGui::EndChild();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();

        // Top-right shade & grid toolbar
        ImGui::SetCursorScreenPos(ImVec2(vpMax.x - 196.0f, vpMin.y + 10.0f));
        const char* shadeLbl = (m_shadeMode == 0) ? "Clay" : ((m_shadeMode == 1) ? "Lit" : "Tex");
        if (UI::OutlineButton(m_showGrid ? "Grid:ON" : "Grid", ImVec2(58.0f, 24.0f), m_showGrid)) m_showGrid = !m_showGrid;
        ImGui::SameLine(0.0f, 4.0f);
        if (UI::OutlineButton(shadeLbl, ImVec2(48.0f, 24.0f), m_shadeMode == 2)) m_shadeMode = (m_shadeMode + 1) % 3;
        ImGui::SameLine(0.0f, 4.0f);
        if (UI::SecondaryButton("Reset Cam", ImVec2(72.0f, 24.0f))) {
            m_camYawDeg = 0.0f; m_camPitchDeg = 10.0f; m_lastActorId = -1;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // RIGHT PANE: MODEL PARTS (DETACH / DELETE) + ANIMATION APPLY & AUTHORING
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##EditModelRightPane", ImVec2(rightW, totalH), true);
    {
        UI::StudioHeader(UI::Icons::Cube, "Edit Model & Parts");

        if (!selObj) {
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::TextColored(C::TextMuted, "Select a 3D model or character in Scene Hierarchy.");
        } else {
            // -----------------------------------------------------------------
            // CARD 1: SUBMESH PARTS — DETACH AS STANDALONE ACTOR / DELETE PART
            // -----------------------------------------------------------------
            if (UI::StudioGroupBegin("EMPartsGrp", "Model Parts / SubMeshes (Detach or Delete)", true)) {
                const Model* model = (sceneMeshes && selObj->meshID >= 0 && selObj->meshID < static_cast<int>(sceneMeshes->size()))
                    ? &(*sceneMeshes)[static_cast<size_t>(selObj->meshID)] : nullptr;

                if (!model || model->getSubMeshes().empty()) {
                    ImGui::TextColored(C::TextMuted, "This actor is a single-mesh primitive (0 sub-parts).");
                    ImGui::TextColored(C::TextMuted, "Import an FBX/glTF character to detach weapons/props.");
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
                            actions.pushUndo = true;
                            selObj->subMeshRemoved.assign(subs.size(), 0u);
                            selObj->subMeshVisible.assign(subs.size(), 1u);
                            actions.modifiedScene = true;
                            if (onToast) onToast("Parts Restored", "All " + std::to_string(subs.size()) + " parts visible on " + selObj->name, 0);
                        }
                    }

                    if (subs.size() > 6) {
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        ImGui::InputTextWithHint("##EMPartSearch", "Filter parts (e.g. weapon, hair, dress)...", m_partFilter, sizeof(m_partFilter));
                    }
                    const std::string qLow = (subs.size() > 6) ? LowerCopyStr(m_partFilter) : std::string{};

                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                    const float listH = std::min(220.0f, std::max(88.0f, static_cast<float>(subs.size()) * 32.0f + 8.0f));
                    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::Hex(0x101318));
                    ImGui::BeginChild("##EMPartsList", ImVec2(-FLT_MIN, listH), true);
                    for (size_t si = 0; si < subs.size(); ++si) {
                        const auto& sub = subs[si];
                        std::string pName = sub.name.empty() ? ("Part_" + std::to_string(si)) : sub.name;
                        if (!qLow.empty() && LowerCopyStr(pName).find(qLow) == std::string::npos) continue;

                        const bool isRem = selObj->isSubMeshRemoved(si);
                        const bool isVis = !isRem && selObj->isSubMeshVisible(si);

                        ImGui::PushID(static_cast<int>(si) + 7000);
                        // Eye toggle
                        ImGui::BeginDisabled(isRem);
                        if (ImGui::SmallButton(isVis ? UI::Icons::Eye : "-")) {
                            selObj->setSubMeshVisible(si, subs.size(), !isVis);
                            actions.modifiedScene = true;
                        }
                        ImGui::EndDisabled();
                        ImGui::SameLine(0.0f, 5.0f);

                        // Part name + triangle count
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
                                actions.pushUndo = true;
                                selObj->setSubMeshRemoved(si, subs.size(), false);
                                selObj->setSubMeshVisible(si, subs.size(), true);
                                actions.modifiedScene = true;
                            }
                        } else {
                            if (UI::OutlineButton("Detach", ImVec2(56.0f, 20.0f), true)) {
                                actions.detachActorIdx   = selectedObjectIndex;
                                actions.detachSubMeshIdx = static_cast<int>(si);
                            }
                            if (ImGui::IsItemHovered()) {
                                ImGui::SetTooltip("Detach '%s' as an independent standalone Actor (parentId = -1) and hide on this model", pName.c_str());
                            }
                            ImGui::SameLine(0.0f, 4.0f);
                            if (UI::SecondaryButton("Delete", ImVec2(54.0f, 20.0f))) {
                                actions.pushUndo = true;
                                selObj->setSubMeshRemoved(si, subs.size(), true);
                                actions.modifiedScene = true;
                                if (onToast) onToast("Part Deleted", pName + " removed from " + selObj->name + " (click Restore to undo)", 0);
                            }
                            if (ImGui::IsItemHovered()) {
                                ImGui::SetTooltip("Remove '%s' from this model (undoable via Restore)", pName.c_str());
                            }
                        }
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    ImGui::PopStyleColor();
                }
            }
            UI::StudioGroupEnd();

            // -----------------------------------------------------------------
            // CARD 2: UNIFIED ANIMATION APPLY & AUTHORING PANEL
            // -----------------------------------------------------------------
            if (animController && UI::StudioGroupBegin("EMAnimAuthorGrp", "Animation Apply & Authoring", true)) {
                auto& clips = animController->getClips();
                if (m_selectedClipIdx < 0 || m_selectedClipIdx >= static_cast<int>(clips.size())) {
                    m_selectedClipIdx = clips.empty() ? -1 : 0;
                }

                // 1. Batch Multi-File & Folder Import right inside Edit Model
                {
                    const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    if (UI::OutlineButton("Import Anims...", ImVec2(halfW, 23.0f), true)) {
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
                    if (UI::OutlineButton("Import Folder...", ImVec2(halfW, 23.0f), false)) {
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

                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                // 2. Select Clip + 1-Click Apply to Actor + Play/T-Pose Preview
                const char* curLbl = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()))
                    ? clips[static_cast<size_t>(m_selectedClipIdx)].name.c_str() : "(No Clip)";
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::BeginCombo("##EMClipSel", curLbl)) {
                    for (int ci = 0; ci < static_cast<int>(clips.size()); ++ci) {
                        char opt[128];
                        snprintf(opt, sizeof(opt), "%s [%.1fs, %zu tracks]##EMc%d",
                            clips[static_cast<size_t>(ci)].name.c_str(),
                            clips[static_cast<size_t>(ci)].getEffectiveDuration(),
                            clips[static_cast<size_t>(ci)].boneTracks.size(), ci);
                        if (ImGui::Selectable(opt, ci == m_selectedClipIdx)) {
                            m_selectedClipIdx = ci;
                            m_previewTime     = clips[static_cast<size_t>(ci)].getEffectiveStart();
                        }
                    }
                    ImGui::EndCombo();
                }

                const bool hasClip = (m_selectedClipIdx >= 0 && m_selectedClipIdx < static_cast<int>(clips.size()));
                ImGui::BeginDisabled(!hasClip);
                if (UI::PrimaryButton("Apply Clip to Actor (Default State)", ImVec2(-FLT_MIN, 25.0f))) {
                    const std::string clipName = clips[static_cast<size_t>(m_selectedClipIdx)].name;
                    selObj->animator.enabled = true;
                    if (!selObj->animator.controller) {
                        auto ctrl = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
                        ctrl->name = selObj->name + "_Animator";
                        ctrl->addState("Idle", 200.0f, 160.0f, clipName);
                        selObj->animator.controller = ctrl;
                    } else {
                        auto& ctrl = *selObj->animator.controller;
                        if (auto* defSt = ctrl.findState(ctrl.defaultStateId)) {
                            defSt->clipName = clipName;
                        } else if (!ctrl.states.empty()) {
                            ctrl.states.front().clipName = clipName;
                        } else {
                            ctrl.addState("Idle", 200.0f, 160.0f, clipName);
                        }
                    }
                    animController->setActiveClipIndex(m_selectedClipIdx);
                    actions.modifiedScene = true;
                    if (onToast) onToast("Animation Applied", clipName + " assigned to " + selObj->name + " (Animator Ready)", 0);
                }
                ImGui::EndDisabled();

                // Preview Play / Reset T-Pose row
                {
                    const float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    const bool canPrev = hasClip && selObj->skeleton.enabled &&
                                         clips[static_cast<size_t>(m_selectedClipIdx)].hasBoneTracks();
                    ImGui::BeginDisabled(!canPrev);
                    if (UI::OutlineButton(m_previewPlaying ? "Pause Preview" : "Play Preview", ImVec2(halfW, 23.0f), m_previewPlaying)) {
                        m_previewPlaying = !m_previewPlaying;
                    }
                    ImGui::EndDisabled();
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::SecondaryButton("Reset T-Pose", ImVec2(halfW, 23.0f))) {
                        m_previewPlaying = false;
                        m_hasPreviewPose = false;
                        m_previewSkinMatrices.clear();
                        if (selObj->skeleton.enabled) Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                    }
                }

                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                // 3. Author / Create New Keyframe Animation Clip
                ImGui::TextColored(C::GoldHover, "Create New Animation Clip");
                if (UI::BeginPropertyTable("##EMNewClipTbl")) {
                    UI::PropertyRow("Clip Name");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputText("##EMNewClipNm", m_newClipName, sizeof(m_newClipName));
                    UI::PropertyRow("Duration");
                    UI::GoldSliderFloat("EMNewDur", &m_newClipDuration, 0.25f, 30.0f, "%.2f s");
                    UI::PropertyRow("FPS");
                    UI::GoldSliderFloat("EMNewFps", &m_newClipFps, 12.0f, 60.0f, "%.0f fps");
                    UI::EndPropertyTable();
                }
                if (UI::OutlineButton("+ Create & Select New Clip", ImVec2(-FLT_MIN, 24.0f), true)) {
                    std::string baseName = (m_newClipName[0] != '\0') ? std::string(m_newClipName) : "NewAnimClip";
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
                    clips.push_back(std::move(nc));
                    m_selectedClipIdx = static_cast<int>(clips.size()) - 1;
                    animController->setActiveClipIndex(m_selectedClipIdx);
                    actions.modifiedScene = true;
                    if (onToast) onToast("New Clip Created", "'" + uniqueName + "' ready for keyframing in Timeline!", 0);
                }
            }
            if (animController) UI::StudioGroupEnd();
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
