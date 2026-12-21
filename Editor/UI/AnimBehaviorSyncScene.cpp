#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AnimBehaviorSyncScene.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

namespace {

bool ProjSync3DDepth(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out, float& outDepth) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    outDepth = ndc.z;
    return true;
}

bool ProjSync3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    float dummy = 0.0f;
    return ProjSync3DDepth(pt, vp, rMin, rSz, out, dummy);
}

ImVec2 EvalCubicBez(const ImVec2& p0, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, float t) {
    float u = 1.0f - t;
    float b0 = u * u * u;
    float b1 = 3.0f * u * u * t;
    float b2 = 3.0f * u * t * t;
    float b3 = t * t * t;
    return ImVec2(
        b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
        b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y
    );
}

// [FIX-18 / FIX-40] Draws Bezier Parent -> Child edge + Event-Driven Finite Signal Pulse
// Pulse ONLY travels along a wire when `pulseT` is in (0, 1) (triggered on condition PASS / branch activation — NEVER loops forever!)
void DrawBTSignalWire(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const ImVec4& col,
                      bool isActiveBranch, bool animatePulse, float pulseT, float /*phaseOffset*/) {
    float midY = (a.y + b.y) * 0.5f;
    ImVec2 cp1(a.x, midY), cp2(b.x, midY);

    if (isActiveBranch && animatePulse) {
        ImVec4 glow(col.x, col.y, col.z, 0.28f);
        dl->AddBezierCubic(a, cp1, cp2, b, C::ToU32(glow), 5.2f);
    }
    dl->AddBezierCubic(a, cp1, cp2, b, C::ToU32(col), (isActiveBranch && animatePulse) ? 2.4f : 1.5f);
    dl->AddTriangleFilled(b, ImVec2(b.x - 4.5f, b.y - 7.5f), ImVec2(b.x + 4.5f, b.y - 7.5f), C::ToU32(col));

    /* [OLD CODE - Looped glowing beads continuously every frame even when nothing triggered!]
    if (isActiveBranch && animatePulse) {
        for (int k = 0; k < 2; ++k) {
            float t = fmodf(pulseClock * 0.85f + phaseOffset + static_cast<float>(k) * 0.50f, 1.0f);
            ImVec2 pt = EvalCubicBez(a, cp1, cp2, b, t);
            dl->AddCircleFilled(pt, 6.5f, C::ToU32(ImVec4(col.x, col.y, col.z, 0.28f)), 12);
            dl->AddCircleFilled(pt, 3.3f, C::ToU32(C::GoldHover), 12);
        }
    }
    */
    // [FIX-40] Single finite directional signal pulse traveling Parent -> Child ONLY when condition/branch actually fires!
    if (animatePulse && pulseT > 0.0f && pulseT < 1.0f) {
        ImVec2 pt = EvalCubicBez(a, cp1, cp2, b, pulseT);
        dl->AddCircleFilled(pt, 7.0f, C::ToU32(ImVec4(col.x, col.y, col.z, 0.34f)), 12);
        dl->AddCircleFilled(pt, 3.6f, C::ToU32(C::GoldHover), 12);
    }
}

bool IsCharacterOrPlayerActor(const GameObject& obj) {
    if (!obj.visible) return false;
    if (obj.tag == "Player" || obj.tag == "Character") return true;
    if (obj.skeleton.enabled || obj.animator.enabled) return true;
    return false;
}

struct LiveBTLayoutNode {
    std::string title;
    std::string kind;
    std::string linkedState;
    int         parentIdx   = -1;
    int         status      = 0; // 0=Idle, 1=Running/Active, 2=Success, 3=Failed
    bool        onActivePath = false;
    ImVec2      center{ 0.0f, 0.0f };
    int         customIndex = -1;
};

void FlattenRealNAIBT(const Cogent::AI::BTNode* node, int parentIdx, std::vector<LiveBTLayoutNode>& out) {
    if (!node) return;
    int myIdx = static_cast<int>(out.size());
    LiveBTLayoutNode ln{};
    ln.title     = node->name;
    ln.kind      = node->nodeType;
    ln.parentIdx = parentIdx;
    if (node->lastStatus == Cogent::AI::NodeStatus::RUNNING)      ln.status = 1;
    else if (node->lastStatus == Cogent::AI::NodeStatus::SUCCESS) ln.status = 2;
    else if (node->lastStatus == Cogent::AI::NodeStatus::FAILURE) ln.status = 3;
    ln.onActivePath = (ln.status == 1 || ln.status == 2);
    out.push_back(std::move(ln));
    for (const auto& ch : node->GetChildren()) {
        FlattenRealNAIBT(ch.get(), myIdx, out);
    }
}

} // anonymous namespace

void AnimBehaviorSyncScene::EnsureDefaultTreeForActor(const GameObject& obj) {
    if (!m_customTree.empty() && m_boundActorId == obj.id) return;
    m_boundActorId = obj.id;
    m_customTree.clear();
    m_nextBtId = 10;

    m_customTree.push_back({ 1, "Root Selector", "Selector",  "", -1 });
    m_customTree.push_back({ 2, "Locomotion",    "Sequence",  "",  0 });

    // Populate action leaves directly from the character's REAL AnimatorController states if attached!
    if (obj.animator.enabled && obj.animator.controller && !obj.animator.controller->states.empty()) {
        const auto& states = obj.animator.controller->states;
        size_t count = std::min<size_t>(states.size(), 4);
        for (size_t i = 0; i < count; ++i) {
            m_customTree.push_back({ m_nextBtId++, "Play: " + states[i].name, "PlayAnim", states[i].name, 1 });
        }
    } else {
        m_customTree.push_back({ 3, "Idle Pose",     "PlayAnim", "Idle", 1 });
        m_customTree.push_back({ 4, "Move / Patrol", "MoveTo",   "Walk", 1 });
        m_customTree.push_back({ 5, "Action / Wave", "PlayAnim", "Wave", 0 });
    }
    m_activeLeafIdx   = std::min<int>(2, static_cast<int>(m_customTree.size()) - 1);
    m_selectedNodeIdx = m_activeLeafIdx;
}

// ============================================================================
// [FIX-106] Dedicated 3D Vulkan Character Preview Request (Lit Clay Shaded / Textured)
// ============================================================================
Cogent::Renderer::ModelPreviewRequest AnimBehaviorSyncScene::BuildPreviewRequest(
    const std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::vector<Model>& sceneMeshes) const
{
    Cogent::Renderer::ModelPreviewRequest req{};
    if (!m_visibleLastFrame) return req;

    int activeCharIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        IsCharacterOrPlayerActor(gameObjects[static_cast<size_t>(selectedObjectIndex)])) {
        activeCharIdx = selectedObjectIndex;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (IsCharacterOrPlayerActor(gameObjects[static_cast<size_t>(i)])) {
                if (gameObjects[static_cast<size_t>(i)].id == m_boundActorId || activeCharIdx < 0) {
                    activeCharIdx = i;
                    if (gameObjects[static_cast<size_t>(i)].id == m_boundActorId) break;
                }
            }
        }
    }
    if (activeCharIdx < 0) return req;
    const auto& actor = gameObjects[static_cast<size_t>(activeCharIdx)];
    if (actor.meshID < 0 || actor.meshID >= static_cast<int>(sceneMeshes.size())) return req;

    const auto& mesh = sceneMeshes[static_cast<size_t>(actor.meshID)];
    const float zOff = -mesh.getLocalAabbMin().z;

    const float yawR   = glm::radians(m_camYawDeg);
    const float pitchR = glm::radians(std::clamp(m_camPitchDeg, -50.0f, 70.0f));
    const float dist   = std::clamp(m_camDistance, 0.55f, 12.0f);
    const glm::vec3 camPos = m_camTarget + glm::vec3(
        std::sin(yawR) * std::cos(pitchR) * dist,
       -std::cos(yawR) * std::cos(pitchR) * dist,
        std::sin(pitchR) * dist);

    glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0.0f, 0.0f, 1.0f));
    glm::mat4 proj = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 50.0f);
    proj[1][1] *= -1.0f;

    req.active        = true;
    req.actorIndex    = activeCharIdx;
    req.showMesh      = true;
    req.showFloorGrid = true;
    req.shadeMode     = ResolvePreviewPassShadeMode(m_shadingMode); // 0=Shaded -> 1 (Lit Grey Clay)!
    req.cameraPos     = camPos;
    req.viewMatrix    = view;
    req.projMatrix    = proj;
    req.modelZOffset  = zOff;
    if (actor.skeleton.enabled && !actor.skeleton.skinMatrices.empty()) {
        req.useSkinning  = true;
        req.skinMatrices = &actor.skeleton.skinMatrices;
    }
    return req;
}

void AnimBehaviorSyncScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Animation::AnimationController* animController,
    const std::vector<Model>* sceneMeshes,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    bool isGamePlaying,
    const std::function<void()>& onRequestImport,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    bool embedded,
    VkDescriptorSet modelPreviewTexture)
{
    if (!embedded && (!pOpen || !*pOpen)) return;
    m_visibleThisFrame = true;

    float dt = std::clamp(deltaTime, 0.001f, 0.05f);
    const bool animateSignals = isGamePlaying || m_livePreviewRun;
    if (animateSignals) {
        m_pulseClock += dt;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##AnimBTEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Anim & Behavior Tree Sync", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // [FIX-18] Scan scene strictly for REAL Player/Character-tagged or Rigged/Animated actors!
    std::vector<int> charIndices;
    for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
        if (IsCharacterOrPlayerActor(gameObjects[i])) {
            charIndices.push_back(i);
        }
    }

    // =========================================================================
    // HONEST EMPTY STATE — ZERO fake Warrior_AI stick-figure or fake BT nodes!
    // =========================================================================
    if (charIndices.empty()) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetCursorScreenPos();
        ImVec2 wMax(wMin.x + totalW, wMin.y + totalH);
        dl->AddRectFilled(wMin, wMax, C::ToU32(C::BgCanvas));

        float cardW = std::min(460.0f, totalW - 40.0f);
        float cardH = 178.0f;
        ImVec2 cMin(wMin.x + (totalW - cardW) * 0.5f, wMin.y + (totalH - cardH) * 0.5f);
        ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
        dl->AddRectFilled(cMin, cMax, C::ToU32(C::Hex(0x14171D, 0.95f)), 8.0f);
        dl->AddRect(cMin, cMax, C::ToU32(C::GoldBorderSoft), 8.0f, 0, 1.2f);

        ImGui::SetCursorScreenPos(ImVec2(cMin.x + 20.0f, cMin.y + 18.0f));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(cMax.x - 20.0f);
        ImGui::TextColored(C::GoldPrimary, "No Player or Character tagged object found in scene.");
        ImGui::Dummy(ImVec2(0.0f, 5.0f));
        ImGui::TextColored(C::TextSecondary,
            "Set an actor's Tag to 'Player' or 'Character' in the Inspector (or attach a Skeleton / Animator Controller) to inspect and synchronize its live Behavior Tree.");
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0.0f, 12.0f));

        const bool hasValidSel = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()));
        if (hasValidSel) {
            std::string btnLbl = "Tag '" + gameObjects[selectedObjectIndex].name + "' as 'Player'";
            if (UI::PrimaryButton(btnLbl.c_str(), ImVec2(cardW - 40.0f, 28.0f))) {
                gameObjects[selectedObjectIndex].tag = "Player";
                if (onToast) onToast("Actor Tagged", gameObjects[selectedObjectIndex].name + " -> Tag: Player", 0);
            }
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
        }
        if (UI::OutlineButton("Import Character Rig...", ImVec2(cardW - 40.0f, 26.0f), false)) {
            if (onRequestImport) onRequestImport();
        }
        ImGui::EndGroup();

        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    // Resolve active character actor (prefer currently selected actor if tagged, else first tagged actor)
    int activeCharIdx = charIndices.front();
    for (int idx : charIndices) {
        if (gameObjects[idx].id == m_boundActorId) { activeCharIdx = idx; break; }
    }
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        IsCharacterOrPlayerActor(gameObjects[selectedObjectIndex])) {
        activeCharIdx = selectedObjectIndex;
    }
    GameObject& actor = gameObjects[activeCharIdx];
    EnsureDefaultTreeForActor(actor);

    // [FIX-33] Always ensure actor has a shared AnimatorControllerAsset holding Shared Blackboard + CustomBTGraph!
    if (!actor.animator.controller) {
        actor.animator.controller = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
        actor.animator.controller->name = actor.name + "_Animator";
    }
    auto& ctrl = *actor.animator.controller;
    ctrl.ensureDefaultBTGraph(animController);
    auto& btGraph = ctrl.btGraph;

    // Evaluate BT ONLY when actively executing (Play Mode or explicit Test Run ON)!
    // When idle in Edit Mode, clear stale active flags so wires stay calm & un-pulsed.
    if (!isGamePlaying && m_livePreviewRun) {
        ctrl.evaluateBT(dt, animController, &actor);
    } else if (!isGamePlaying && !m_livePreviewRun) {
        for (auto& n : btGraph.nodes) { n.runtimeStatus = 0; n.onActivePath = false; }
        for (auto& e : btGraph.edges) { e.activeSignal = false; }
    }
    m_signalTracker.update(btGraph, dt, animateSignals);

    // [FIX-40 / FIX-103] Shared multi-file batch helper to import 1..N animation files directly into AnimationController & bind the first to targetNode
    auto importAndBindAnimToNode = [&](Cogent::Animation::BTGraphNode& targetNode) {
        /* [OLD CODE - single-file PickAnimationFileNative]
        std::string picked = Cogent::Platform::PickAnimationFileNative(
            L"Import Animation Clip for PlayAnim Node (.fbx / .gltf / .glb / .canim)");
        if (picked.empty() || !animController) return;
        std::string importedName;
        int idx = animController->importClipFromFile(picked, &importedName);
        */
        auto pickedFiles = Cogent::Platform::PickAnimationFilesNative(
            L"Import Animation Clip(s) — Multi-Select Supported (.fbx / .gltf / .glb / .canim)", true);
        if (pickedFiles.empty() || !animController) return;
        auto br = animController->importClipsFromFiles(pickedFiles, true);
        if (br.importedCount > 0 && !br.importedNames.empty()) {
            const std::string& firstName = br.importedNames.front();
            targetNode.clipName = firstName;
            if (targetNode.title == "Play Anim" || targetNode.title == "Node") {
                targetNode.title = "Play: " + firstName;
            }
            btGraph.lastPlayedClip.clear();
            // [FIX-102] Adding/importing an animation while playing immediately halts preview & resets cleanly to T-Pose!
            if (!isGamePlaying) {
                m_livePreviewRun = false;
                if (actor.skeleton.enabled) {
                    Cogent::Animation::SkeletonSystem::ResetToBindPose(actor);
                }
            } else {
                animController->playClipByName(firstName, targetNode.blendDuration);
            }
            if (onToast) {
                std::string msg = std::to_string(br.importedCount) + " clip(s) imported; '" + firstName + "' bound (Reset to T-Pose)";
                onToast("Batch Animation Import", msg, 0);
            }
        } else if (onToast) {
            onToast("Animation Import", br.skippedCount > 0 ? "Selected clip(s) already in library" : "Import failed", 2);
        }
    };

    // Check if NAIManager has a live runtime BT for this exact actor
    auto& nai = Cogent::AI::NAIManager::Get();
    auto* liveNAIBT = nai.FindAgentTree(actor.id);

    const float topBarH   = 34.0f;
    // [OLD CODE] const float bodyH = std::max(160.0f, totalH - topBarH);
    // [OLD CODE] const float botH  = std::clamp(bodyH * 0.24f, 96.0f, 138.0f);
    // [OLD CODE] const float topH  = std::max(140.0f, bodyH - botH);
    // [FIX-38] Exact non-overlapping pixel budget for Behavior Tree & Sync (zero bottom clipping!)
    const float bodyH     = std::max(80.0f, totalH - topBarH);
    const float botH      = std::min(std::clamp(bodyH * 0.28f, 88.0f, 132.0f), bodyH * 0.45f);
    const float topH      = std::max(40.0f, bodyH - botH);
    const float topLeftW  = std::clamp(totalW * 0.34f, 220.0f, 360.0f);
    const float topRightW = std::max(220.0f, totalW - topLeftW);
    const float previewH  = std::max(40.0f, topH * 0.48f);
    const float bbH       = std::max(40.0f, topH - previewH);

    // =========================================================================
    // 0. TOP BAR: REAL TAGGED CHARACTER PICKER + LIVE SIGNAL TOGGLE
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##SyncTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        tdl->AddLine(ImVec2(tMin.x, tMin.y + topBarH - 1.0f), ImVec2(tMin.x + totalW, tMin.y + topBarH - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(8.0f, 0.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(C::TextSecondary, "Character:");
        ImGui::SameLine();
        ImGui::PushItemWidth(170.0f);
        std::string curLbl = actor.name + " [" + actor.tag + "]";
        if (ImGui::BeginCombo("##SyncCharPick", curLbl.c_str())) {
            for (int idx : charIndices) {
                std::string opt = gameObjects[idx].name + " [" + gameObjects[idx].tag + "]";
                if (ImGui::Selectable(opt.c_str(), idx == activeCharIdx)) {
                    m_boundActorId = gameObjects[idx].id;
                    EnsureDefaultTreeForActor(gameObjects[idx]);
                }
            }
            ImGui::EndCombo();
        }
        ImGui::PopItemWidth();

        ImGui::SameLine(0.0f, 10.0f);
        if (UI::OutlineButton(animateSignals ? "* Test Run ON" : "> Test Run", ImVec2(110.0f, 22.0f), animateSignals)) {
            if (!isGamePlaying) {
                m_livePreviewRun = !m_livePreviewRun;
                if (!m_livePreviewRun) m_signalTracker.update(btGraph, 0.0f, false);
            }
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(isGamePlaying
                ? "Play Mode BT execution active (signals fire only when conditions trigger)"
                : "Run/Stop BT condition test in Edit Mode (signals fire ONLY when a branch activates)");
        }

        if (!liveNAIBT) {
            ImGui::SameLine();
            if (UI::OutlineButton("+ Node", ImVec2(66.0f, 22.0f), false)) {
                m_ctxMenuCanvasPos = ImVec2(240.0f - m_panOffset.x, 160.0f - m_panOffset.y);
                ImGui::OpenPopup("##BTAddNodeMenuTop");
            }
            if (ImGui::BeginPopup("##BTAddNodeMenuTop")) {
                auto spawnHere = [&](const char* kind, const char* title) -> Cogent::Animation::BTGraphNode& {
                    auto& nn = btGraph.addNode(kind, title, m_ctxMenuCanvasPos.x, m_ctxMenuCanvasPos.y);
                    m_selectedBtNodeId = nn.id;
                    if (std::string(kind) == "PlayAnim" && animController && !animController->getClips().empty()) {
                        nn.clipName = animController->getClips()[0].name;
                    }
                    return nn;
                };
                if (ImGui::MenuItem("+ Selector"))  spawnHere("Selector",  "Selector");
                if (ImGui::MenuItem("+ Sequence"))  spawnHere("Sequence",  "Sequence");
                if (ImGui::MenuItem("+ Condition")) spawnHere("Condition", "Condition");
                ImGui::Separator();
                if (ImGui::MenuItem("+ Play Animation")) spawnHere("PlayAnim", "Play Anim");
                if (ImGui::MenuItem("+ Play Animation (Import File...)")) {
                    auto& nn = spawnHere("PlayAnim", "Play Anim");
                    importAndBindAnimToNode(nn);
                }
                if (ImGui::MenuItem("+ Move To Target")) spawnHere("MoveTo",   "Move To");
                if (ImGui::MenuItem("+ Wait"))      spawnHere("Wait",      "Wait 1.0s");
                ImGui::EndPopup();
            }
            ImGui::SameLine();
            if (UI::SecondaryButton("Auto-Layout", ImVec2(84.0f, 22.0f))) {
                btGraph.autoLayout(std::max(420.0f, topRightW - 24.0f));
                m_panOffset = ImVec2(0.0f, 0.0f);
            }
            ImGui::SameLine();
            if (UI::SecondaryButton("Reset Entry->Idle", ImVec2(114.0f, 22.0f))) {
                ctrl.resetBTGraphToDefault(animController);
                m_selectedBtNodeId = btGraph.rootNodeId;
                m_selectedBtEdgeId = 0;
                m_signalTracker.update(btGraph, 0.0f, false);
                if (onToast) onToast("Behavior Tree Reset", "Clean Entry -> Idle graph restored", 0);
            }
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 1. LEFT COLUMN: 3D CHARACTER PREVIEW (TOP) + SHARED TYPED BLACKBOARD (BOTTOM)
    // =========================================================================
    ImGui::SetCursorPos(ImVec2(0.0f, topBarH));
    ImGui::BeginGroup();
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SyncVP3D", ImVec2(topLeftW, previewH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncVPHdr", ImVec2(0.0f, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Live Character Preview");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::PushItemWidth(112.0f);
            // [OLD CODE] const char* shOpts[] = { "Shaded", "Gold Wire", "Skeleton" };
            // [FIX-106] Real 3D Vulkan Preview Modes: Shaded = Sculpted Lit Grey Clay!
            const char* shOpts[] = { "Shaded (Clay)", "Textured", "Flat Clay", "Skeleton" };
            ImGui::Combo("##SyncShd", &m_shadingMode, shOpts, 4);
            ImGui::PopItemWidth();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Auto-frame camera cleanly when switching bound character
        if (actor.id != m_lastFramedId) {
            m_lastFramedId = actor.id;
            if (sceneMeshes && actor.meshID >= 0 && static_cast<size_t>(actor.meshID) < sceneMeshes->size()) {
                const auto& m = (*sceneMeshes)[static_cast<size_t>(actor.meshID)];
                const glm::vec3 ext = m.getLocalAabbMax() - m.getLocalAabbMin();
                const float h = std::max(0.25f, ext.z);
                const float r = std::max({ 0.25f, ext.x, ext.y, h });
                m_camTarget   = glm::vec3(0.0f, 0.0f, h * 0.50f);
                m_camDistance = std::clamp(r * 1.55f, 0.75f, 8.0f);
            }
        }

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 vMin = ImGui::GetCursorScreenPos();
        ImVec2 vSz  = ImGui::GetContentRegionAvail();
        vSz.x = std::max(60.0f, vSz.x);
        vSz.y = std::max(60.0f, vSz.y);
        ImVec2 vMax(vMin.x + vSz.x, vMin.y + vSz.y);

        dl->PushClipRect(vMin, vMax, true);
        dl->AddRectFilledMultiColor(vMin, vMax,
            C::ToU32(C::Hex(0x11141A)), C::ToU32(C::Hex(0x11141A)),
            C::ToU32(C::BgCanvas), C::ToU32(C::BgCanvas));

        bool hov = ImGui::IsWindowHovered();
        ImGuiIO& io = ImGui::GetIO();
        if (hov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg  += io.MouseDelta.x * 0.45f;
                m_camPitchDeg = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.32f, -45.0f, 68.0f);
            }
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                m_camTarget.z = std::clamp(m_camTarget.z + io.MouseDelta.y * 0.004f * m_camDistance, -1.0f, 3.0f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance * (1.0f - io.MouseWheel * 0.12f), 0.55f, 12.0f);
            }
        }

        const float side = std::min(vSz.x, vSz.y);
        const ImVec2 imgMin(vMin.x + (vSz.x - side) * 0.5f, vMin.y + (vSz.y - side) * 0.5f);
        const ImVec2 imgSz(side, side);

        const float yawR = glm::radians(m_camYawDeg);
        const float pitR = glm::radians(std::clamp(m_camPitchDeg, -50.0f, 70.0f));
        const float dist = std::clamp(m_camDistance, 0.55f, 12.0f);
        const glm::vec3 camPos = m_camTarget + glm::vec3(
            std::sin(yawR) * std::cos(pitR) * dist,
           -std::cos(yawR) * std::cos(pitR) * dist,
            std::sin(pitR) * dist
        );
        const glm::mat4 view = glm::lookAt(camPos, m_camTarget, glm::vec3(0, 0, 1));
        const glm::mat4 proj = glm::perspective(glm::radians(38.0f), 1.0f, 0.05f, 50.0f);
        const glm::mat4 vp   = proj * view;

        // [FIX-106] Real 3D Vulkan Model Preview (Sculpted 3-Point Lit Grey Clay default, or Textured / Flat Clay!)
        const bool hasGpuPreview = (modelPreviewTexture != VK_NULL_HANDLE &&
                                    sceneMeshes && actor.meshID >= 0 &&
                                    static_cast<size_t>(actor.meshID) < sceneMeshes->size());
        if (hasGpuPreview) {
            ImGui::SetCursorScreenPos(imgMin);
            ImGui::Image((ImTextureID)modelPreviewTexture, imgSz);
        }

        // Optional 3D Skeleton bone overlay in Skeleton mode (3) or when actor has no mesh
        if (actor.skeleton.enabled && !actor.skeleton.bones.empty() && (m_shadingMode == 3 || !hasGpuPreview)) {
            const float zOffSk = (hasGpuPreview)
                ? -(*sceneMeshes)[static_cast<size_t>(actor.meshID)].getLocalAabbMin().z
                : 0.0f;
            for (const auto& bone : actor.skeleton.bones) {
                if (bone.parentBoneIndex < 0 || bone.parentBoneIndex >= static_cast<int>(actor.skeleton.bones.size())) continue;
                glm::vec3 pa = glm::vec3(actor.skeleton.bones[static_cast<size_t>(bone.parentBoneIndex)].currentLocalMatrix[3]) + glm::vec3(0, 0, zOffSk);
                glm::vec3 pb = glm::vec3(bone.currentLocalMatrix[3]) + glm::vec3(0, 0, zOffSk);
                ImVec2 sa, sb;
                if (ProjSync3D(pa, vp, imgMin, imgSz, sa) && ProjSync3D(pb, vp, imgMin, imgSz, sb)) {
                    dl->AddLine(sa, sb, C::ToU32(C::GoldGlow), 4.5f);
                    dl->AddLine(sa, sb, C::ToU32(C::GoldHover), 2.0f);
                    dl->AddCircleFilled(sb, 2.8f, C::ToU32(C::Success), 8);
                }
            }
        }

        /* [OLD CODE - Fix-18 CPU-projected 700 jagged triangles in flat actor.color instead of smooth sculpted grey clay!]
        if (!drewRealSkeleton) { ... dl->AddTriangleFilled(...) ... }
        */

        // Top-Left HUD: Real Actor Tag & Animator State
        char hudA[96], hudB[96];
        snprintf(hudA, sizeof(hudA), "%s  [Tag: %s]", actor.name.c_str(), actor.tag.c_str());
        const char* animStName = "(No Animator)";
        if (actor.animator.enabled && actor.animator.controller) {
            if (const auto* st = actor.animator.controller->findState(actor.animator.controller->activeStateId)) {
                animStName = st->name.c_str();
            }
        }
        snprintf(hudB, sizeof(hudB), "Animator State: %s", animStName);
        dl->AddText(ImVec2(vMin.x + 10.0f, vMin.y + 8.0f),  C::ToU32(C::GoldHover), hudA);
        dl->AddText(ImVec2(vMin.x + 10.0f, vMin.y + 24.0f), C::ToU32(C::Success), hudB);

        ImGui::SetCursorScreenPos(vMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 1B. [FIX-33] SHARED TYPED BLACKBOARD PARAMETERS (BT <-> Animator <-> Luau <-> Blueprint!)
    // =========================================================================
    ImGui::SetCursorPos(ImVec2(0.0f, topBarH + previewH));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
    ImGui::BeginChild("##SyncBlackboard", ImVec2(topLeftW, bbH), true);
    {
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldHover, "SHARED BLACKBOARD (%zu)", ctrl.parameters.size());
        if (Theme::GetFonts().semibold) ImGui::PopFont();
        ImGui::TextColored(C::TextMuted, "Luau: self:setFloat / Int / Bool / fireTrigger");

        // Add Parameter Row
        float availW = ImGui::GetContentRegionAvail().x;
        ImGui::SetNextItemWidth(std::max(60.0f, availW - 118.0f));
        ImGui::InputTextWithHint("##BBNewName", "Param name...", m_newParamName, sizeof(m_newParamName));
        ImGui::SameLine(0.0f, 4.0f);
        ImGui::SetNextItemWidth(68.0f);
        const char* pTypes[4] = { "Float", "Int", "Bool", "Trig" };
        ImGui::Combo("##BBNewType", &m_newParamType, pTypes, 4);
        ImGui::SameLine(0.0f, 4.0f);
        if (UI::PrimaryButton("+##BBAdd", ImVec2(36.0f, 22.0f))) {
            std::string nm(m_newParamName);
            if (!nm.empty()) {
                ctrl.addParameter(nm, static_cast<Cogent::Animation::AnimatorParamType>(m_newParamType));
                actor.animator.enabled = true;
            }
        }
        ImGui::Separator();

        int deleteParamIdx = -1;
        for (int pi = 0; pi < static_cast<int>(ctrl.parameters.size()); ++pi) {
            auto& p = ctrl.parameters[static_cast<size_t>(pi)];
            ImGui::PushID(7000 + pi);
            float rowW = ImGui::GetContentRegionAvail().x;
            float nameW = std::clamp(rowW * 0.34f, 64.0f, 108.0f);
            float valW  = std::max(54.0f, rowW - nameW - 64.0f);

            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextPrimary, "%.*s", 14, p.name.c_str());
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s (%s)", p.name.c_str(), Cogent::Animation::AnimatorParamTypeName(p.type));
            }
            ImGui::SameLine(nameW);

            if (p.type == Cogent::Animation::AnimatorParamType::Float) {
                ImGui::SetNextItemWidth(valW);
                UI::GoldSliderFloat("##BBF", &p.floatVal, 0.0f, 10.0f, "%.2f");
            } else if (p.type == Cogent::Animation::AnimatorParamType::Int) {
                ImGui::SetNextItemWidth(valW);
                ImGui::DragInt("##BBI", &p.intVal, 0.25f, -99, 99);
            } else if (p.type == Cogent::Animation::AnimatorParamType::Bool) {
                UI::ToggleSwitch("##BBB", &p.boolVal);
            } else {
                if (UI::OutlineButton(p.boolVal ? "ARMED" : "Fire", ImVec2(valW, 20.0f), p.boolVal)) {
                    p.boolVal = !p.boolVal;
                }
            }

            // Copy Luau bridge snippet
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton("Luau##CpLua", ImVec2(36.0f, 20.0f))) {
                std::string snip;
                if (p.type == Cogent::Animation::AnimatorParamType::Float)
                    snip = "self:setFloat(\"" + p.name + "\", 3.0)";
                else if (p.type == Cogent::Animation::AnimatorParamType::Int)
                    snip = "self:setInt(\"" + p.name + "\", 1)";
                else if (p.type == Cogent::Animation::AnimatorParamType::Bool)
                    snip = "self:setBool(\"" + p.name + "\", true)";
                else
                    snip = "self:fireTrigger(\"" + p.name + "\")";
                ImGui::SetClipboardText(snip.c_str());
                if (onToast) onToast("Copied Luau Param API", snip, 0);
            }
            ImGui::SameLine(0.0f, 3.0f);
            if (UI::SecondaryButton("x##DelP", ImVec2(20.0f, 20.0f))) deleteParamIdx = pi;
            ImGui::PopID();
        }
        if (deleteParamIdx >= 0) ctrl.deleteParameter(static_cast<size_t>(deleteParamIdx));
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();
    ImGui::EndGroup();

    // [OLD CODE] ImGui::SameLine(0.0f, 0.0f);
    ImGui::SetCursorPos(ImVec2(topLeftW, topBarH));

    // =========================================================================
    // 2. RIGHT PANE: FULL INTERACTIVE BEHAVIOR TREE GRAPH EDITOR (Fix-33!)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SyncBTPane", ImVec2(topRightW, topH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncBTHdr", ImVec2(0.0f, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::SetCursorPos(ImVec2(10.0f, 4.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Interactive Behavior Tree Editor");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            if (liveNAIBT) {
                ImGui::TextColored(C::Success, "Source: Live NAI Tree (%s)", actor.name.c_str());
            } else {
                ImGui::TextColored(C::GoldHover, "RMB Canvas: Add Node | Drag Pin: Wire | Nodes: %zu", btGraph.nodes.size());
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 bMin = ImGui::GetCursorScreenPos();
        ImVec2 bSz  = ImGui::GetContentRegionAvail();
        bSz.x = std::max(80.0f, bSz.x);
        bSz.y = std::max(80.0f, bSz.y);
        ImVec2 bMax(bMin.x + bSz.x, bMin.y + bSz.y);
        ImGuiIO& io = ImGui::GetIO();

        dl->PushClipRect(bMin, bMax, true);
        dl->AddRectFilled(bMin, bMax, C::ToU32(C::BgCanvas));

        // Subtle scrolling dot grid
        float offX = std::fmod(m_panOffset.x, 22.0f);
        float offY = std::fmod(m_panOffset.y, 22.0f);
        for (float x = offX; x < bSz.x; x += 22.0f) {
            if (x < 0.0f) continue;
            for (float y = offY; y < bSz.y; y += 22.0f) {
                if (y < 0.0f) continue;
                dl->AddRectFilled(ImVec2(bMin.x + x, bMin.y + y), ImVec2(bMin.x + x + 1.5f, bMin.y + y + 1.5f), C::ToU32(C::GridDot));
            }
        }

        const bool canvasHovered = ImGui::IsMouseHoveringRect(bMin, bMax, true) && !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId);
        if (canvasHovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
            m_panOffset.x += io.MouseDelta.x;
            m_panOffset.y += io.MouseDelta.y;
        }

        if (liveNAIBT && liveNAIBT->rootNode) {
            // Read-only Live NAIManager tree visualization
            std::vector<LiveBTLayoutNode> layoutNodes;
            FlattenRealNAIBT(liveNAIBT->rootNode.get(), -1, layoutNodes);
            std::vector<int> depths(layoutNodes.size(), 0);
            int maxDepth = 0;
            for (size_t i = 0; i < layoutNodes.size(); ++i) {
                int p = layoutNodes[i].parentIdx;
                depths[i] = (p >= 0 && p < static_cast<int>(i)) ? (depths[p] + 1) : 0;
                maxDepth = std::max(maxDepth, depths[i]);
            }
            std::vector<std::vector<int>> rows(static_cast<size_t>(maxDepth + 1));
            for (size_t i = 0; i < layoutNodes.size(); ++i) rows[depths[i]].push_back(static_cast<int>(i));
            const float nodeW = std::clamp(bSz.x * 0.22f, 114.0f, 158.0f);
            const float nodeH = 46.0f;
            for (int d = 0; d <= maxDepth; ++d) {
                float y = bMin.y + 38.0f + static_cast<float>(d) * std::min(88.0f, (bSz.y - 76.0f) / std::max(1, maxDepth));
                const auto& r = rows[d];
                for (size_t k = 0; k < r.size(); ++k) {
                    float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(std::max<size_t>(1, r.size()));
                    layoutNodes[r[k]].center = ImVec2(bMin.x + frac * bSz.x, y);
                }
            }
            for (size_t i = 0; i < layoutNodes.size(); ++i) {
                const auto& n = layoutNodes[i];
                if (n.parentIdx < 0) continue;
                const auto& par = layoutNodes[n.parentIdx];
                bool activeEdge = n.onActivePath && par.onActivePath;
                DrawBTSignalWire(dl, ImVec2(par.center.x, par.center.y + nodeH * 0.5f),
                                 ImVec2(n.center.x, n.center.y - nodeH * 0.5f),
                                 activeEdge ? C::Success : C::BorderDefault,
                                 activeEdge, animateSignals, 0.0f, 0.0f);
            }
            for (const auto& n : layoutNodes) {
                ImVec2 p0(n.center.x - nodeW * 0.5f, n.center.y - nodeH * 0.5f);
                ImVec2 p1(n.center.x + nodeW * 0.5f, n.center.y + nodeH * 0.5f);
                dl->AddRectFilled(p0, p1, C::ToU32(n.onActivePath ? C::Hex(0x143D2E, 0.96f) : C::SurfaceL2), 6.0f);
                dl->AddRect(p0, p1, C::ToU32(n.onActivePath ? C::Success : C::BorderDefault), 6.0f, 0, n.onActivePath ? 2.0f : 1.1f);
                ImFont* f = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
                ImVec2 ts = f->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, n.title.c_str());
                dl->AddText(f, 12.5f, ImVec2(p0.x + (nodeW - ts.x) * 0.5f, p0.y + 8.0f), C::ToU32(C::TextPrimary), n.title.c_str());
            }
        } else {
            // =================================================================
            // [FIX-33] FULL FREE-DRAG + FREE-WIRE CUSTOM BEHAVIOR TREE EDITOR!
            // =================================================================
            const float nodeW = 152.0f;
            const float nodeH = 54.0f;
            auto toScreen = [&](float cx, float cy) -> ImVec2 {
                return ImVec2(bMin.x + cx + m_panOffset.x, bMin.y + cy + m_panOffset.y);
            };
            auto nodeOutPin = [&](const Cogent::Animation::BTGraphNode& n) -> ImVec2 {
                ImVec2 c = toScreen(n.posX, n.posY);
                return ImVec2(c.x, c.y + nodeH * 0.5f);
            };
            auto nodeInPin = [&](const Cogent::Animation::BTGraphNode& n) -> ImVec2 {
                ImVec2 c = toScreen(n.posX, n.posY);
                return ImVec2(c.x, c.y - nodeH * 0.5f);
            };
            auto nodeCanHaveOutput = [](const std::string& kind) -> bool {
                return (kind == "Entry" || kind == "Selector" || kind == "Sequence" || kind == "Condition");
            };

            // Point-to-Bezier distance for clicking/deleting wires
            auto distToEdge = [&](const Cogent::Animation::BTGraphEdge& e, const ImVec2& mp) -> float {
                const auto* fn = btGraph.findNode(e.fromNodeId);
                const auto* tn = btGraph.findNode(e.toNodeId);
                if (!fn || !tn) return 1e9f;
                ImVec2 a = nodeOutPin(*fn);
                ImVec2 b = nodeInPin(*tn);
                float midY = (a.y + b.y) * 0.5f;
                ImVec2 cp1(a.x, midY), cp2(b.x, midY);
                float best = 1e9f;
                for (int s = 0; s <= 16; ++s) {
                    ImVec2 pt = EvalCubicBez(a, cp1, cp2, b, static_cast<float>(s) / 16.0f);
                    float d = std::hypot(mp.x - pt.x, mp.y - pt.y);
                    best = std::min(best, d);
                }
                return best;
            };

            // 1. Draw All Edges + Animated Directional Pulses
            uint32_t hoveredEdgeId = 0;
            for (size_t ei = 0; ei < btGraph.edges.size(); ++ei) {
                const auto& e = btGraph.edges[ei];
                const auto* fn = btGraph.findNode(e.fromNodeId);
                const auto* tn = btGraph.findNode(e.toNodeId);
                if (!fn || !tn) continue;
                ImVec2 pA = nodeOutPin(*fn);
                ImVec2 pB = nodeInPin(*tn);
                bool selEdge = (e.id == m_selectedBtEdgeId);
                if (canvasHovered && distToEdge(e, io.MousePos) < 9.0f) hoveredEdgeId = e.id;
                ImVec4 col = selEdge ? C::Danger : ((e.activeSignal && animateSignals) ? C::Success : ((hoveredEdgeId == e.id) ? C::GoldHover : C::BorderDefault));
                // [OLD CODE] DrawBTSignalWire(dl, pA, pB, col, e.activeSignal, animateSignals, m_pulseClock, static_cast<float>(ei) * 0.19f);
                // [FIX-40] Pass event-driven finite pulse progress (0 when idle -> zero decorative looping!)
                DrawBTSignalWire(dl, pA, pB, col, e.activeSignal, animateSignals, m_signalTracker.get(e.id), 0.0f);
            }

            // Live rubber-band wire while dragging from an Output Pin
            if (m_wiringFromNodeId != 0) {
                if (const auto* srcN = btGraph.findNode(m_wiringFromNodeId)) {
                    ImVec2 a = nodeOutPin(*srcN);
                    ImVec2 b = io.MousePos;
                    float midY = (a.y + b.y) * 0.5f;
                    dl->AddBezierCubic(a, ImVec2(a.x, midY), ImVec2(b.x, midY), b, C::ToU32(C::GoldHover), 2.4f);
                }
            }

            // 2. Draw Interactive Draggable Nodes + Input/Output Pins
            uint32_t hoveredNodeId = 0;
            uint32_t hoveredInPinNodeId = 0;
            uint32_t hoveredOutPinNodeId = 0;
            const float pinR = 6.0f;

            for (auto& n : btGraph.nodes) {
                ImVec2 c  = toScreen(n.posX, n.posY);
                ImVec2 p0(c.x - nodeW * 0.5f, c.y - nodeH * 0.5f);
                ImVec2 p1(c.x + nodeW * 0.5f, c.y + nodeH * 0.5f);
                ImVec2 inP  = nodeInPin(n);
                ImVec2 outP = nodeOutPin(n);
                const bool hasOut = nodeCanHaveOutput(n.kind);
                const bool isRoot = (n.id == btGraph.rootNodeId);
                const bool sel    = (n.id == m_selectedBtNodeId);
                const bool active = n.onActivePath && (n.runtimeStatus == 1 || n.runtimeStatus == 2);
                const bool failed = n.onActivePath && (n.runtimeStatus == 3);

                if (canvasHovered) {
                    if (!isRoot && std::hypot(io.MousePos.x - inP.x, io.MousePos.y - inP.y) <= pinR + 5.0f) {
                        hoveredInPinNodeId = n.id;
                    } else if (hasOut && std::hypot(io.MousePos.x - outP.x, io.MousePos.y - outP.y) <= pinR + 5.0f) {
                        hoveredOutPinNodeId = n.id;
                    } else if (io.MousePos.x >= p0.x && io.MousePos.x <= p1.x && io.MousePos.y >= p0.y && io.MousePos.y <= p1.y) {
                        hoveredNodeId = n.id;
                    }
                }

                // Header accent color by BT Node Kind
                ImVec4 hdrCol = C::Hex(0x3B82F6); // Selector = Blue
                if (n.kind == "Entry")          hdrCol = C::Hex(0x22C55E); // Entry = Vivid Green (matches Animator State Machine!)
                else if (n.kind == "Sequence")  hdrCol = C::Hex(0x8B5CF6); // Purple
                else if (n.kind == "Condition") hdrCol = C::Hex(0xF59E0B); // Amber
                else if (n.kind == "PlayAnim")  hdrCol = C::Hex(0x10B981); // Emerald
                else if (n.kind == "MoveTo")    hdrCol = C::Hex(0x06B6D4); // Cyan
                else if (n.kind == "Wait")      hdrCol = C::Hex(0x64748B); // Slate

                if (active && animateSignals) {
                    dl->AddRect(ImVec2(p0.x - 3.0f, p0.y - 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f),
                                C::ToU32(C::Hex(0x2ECC71, 0.30f)), 9.0f, 0, 3.5f);
                }
                ImVec4 bodyBg = active ? C::Hex(0x13382B, 0.96f) : (failed ? C::Hex(0x3B181E, 0.94f) : C::SurfaceL2);
                ImVec4 bordCol = sel ? C::GoldPrimary : (active ? C::Success : (failed ? C::Danger : C::BorderDefault));
                dl->AddRectFilled(p0, p1, C::ToU32(bodyBg), 6.0f);
                dl->AddRectFilled(p0, ImVec2(p1.x, p0.y + 18.0f), C::ToU32(ImVec4(hdrCol.x, hdrCol.y, hdrCol.z, 0.28f)), 6.0f, ImDrawFlags_RoundCornersTop);
                dl->AddRect(p0, p1, C::ToU32(bordCol), 6.0f, 0, (sel || active) ? 2.0f : 1.1f);

                // Kind tag & Title
                ImFont* f = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
                std::string hdrTag = isRoot ? ("ROOT : " + n.kind) : n.kind;
                dl->AddText(ImGui::GetFont(), 10.0f, ImVec2(p0.x + 8.0f, p0.y + 3.0f), C::ToU32(hdrCol), hdrTag.c_str());

                std::string subtitle;
                if (n.kind == "Condition") {
                    char cBuf[64];
                    if (n.condition.op == Cogent::Animation::AnimatorCompareOp::IfTrue)
                        snprintf(cBuf, sizeof(cBuf), "%s == true", n.condition.paramName.c_str());
                    else if (n.condition.op == Cogent::Animation::AnimatorCompareOp::IfFalse)
                        snprintf(cBuf, sizeof(cBuf), "%s == false", n.condition.paramName.c_str());
                    else
                        snprintf(cBuf, sizeof(cBuf), "%s %s %.1f", n.condition.paramName.c_str(),
                                 Cogent::Animation::AnimatorCompareOpSymbol(n.condition.op), n.condition.threshold);
                    subtitle = cBuf;
                } else if (n.kind == "PlayAnim" || n.kind == "MoveTo") {
                    subtitle = !n.clipName.empty() ? ("Clip: " + n.clipName) : (!n.stateName.empty() ? ("State: " + n.stateName) : "(Pick Clip)");
                } else if (n.kind == "Wait") {
                    char wBuf[32];
                    snprintf(wBuf, sizeof(wBuf), "Wait %.1fs", n.waitSeconds);
                    subtitle = wBuf;
                } else {
                    subtitle = n.title;
                }

                dl->AddText(f, 12.0f, ImVec2(p0.x + 8.0f, p0.y + 21.0f), C::ToU32(C::TextPrimary), n.title.c_str());
                dl->AddText(ImGui::GetFont(), 10.5f, ImVec2(p0.x + 8.0f, p0.y + 37.0f),
                            C::ToU32(active ? C::GoldHover : C::TextMuted), subtitle.c_str());

                // Live status pill (RUNNING / PASS / FAIL)
                if (animateSignals && n.onActivePath && n.runtimeStatus != 0) {
                    const char* badge = (n.runtimeStatus == 1) ? "RUNNING" : ((n.runtimeStatus == 2) ? "PASS" : "FAIL");
                    ImVec4 bCol = (n.runtimeStatus == 3) ? C::Danger : C::Success;
                    ImVec2 bs = f->CalcTextSizeA(9.0f, FLT_MAX, 0.0f, badge);
                    ImVec2 bp1(p1.x, p0.y + 2.0f);
                    ImVec2 bp0(bp1.x - bs.x - 8.0f, p0.y - bs.y - 3.0f);
                    dl->AddRectFilled(bp0, bp1, C::ToU32(bCol), 3.0f);
                    dl->AddText(f, 9.0f, ImVec2(bp0.x + 4.0f, bp0.y + 1.0f), C::ToU32(C::TextOnGold), badge);
                }

                // Top Input Pin
                if (!isRoot) {
                    bool hi = (hoveredInPinNodeId == n.id);
                    dl->AddCircleFilled(inP, hi ? pinR + 1.5f : pinR, C::ToU32(hi ? C::GoldHover : C::SurfaceL1), 12);
                    dl->AddCircle(inP, hi ? pinR + 1.5f : pinR, C::ToU32(hi ? C::Success : C::GoldPrimary), 12, 1.8f);
                }
                // Bottom Output Pin
                if (hasOut) {
                    bool ho = (hoveredOutPinNodeId == n.id || m_wiringFromNodeId == n.id);
                    dl->AddCircleFilled(outP, ho ? pinR + 1.5f : pinR, C::ToU32(ho ? C::GoldHover : C::GoldPrimary), 12);
                    dl->AddCircle(outP, ho ? pinR + 1.5f : pinR, C::ToU32(C::BgCanvas), 12, 1.5f);
                }
            }

            // 3. Mouse Interactions: Pin Drag Wiring, Node Dragging, Wire Selection, Delete Key, Right-Click Context Menu!
            if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (hoveredOutPinNodeId != 0) {
                    m_wiringFromNodeId = hoveredOutPinNodeId;
                    m_selectedBtNodeId = hoveredOutPinNodeId;
                    m_selectedBtEdgeId = 0;
                } else if (hoveredNodeId != 0) {
                    m_selectedBtNodeId = hoveredNodeId;
                    m_selectedBtEdgeId = 0;
                    m_draggingNodeId   = hoveredNodeId;
                    if (const auto* dn = btGraph.findNode(hoveredNodeId)) {
                        ImVec2 sc = toScreen(dn->posX, dn->posY);
                        m_dragGrabOffset = ImVec2(io.MousePos.x - sc.x, io.MousePos.y - sc.y);
                    }
                } else if (hoveredEdgeId != 0) {
                    m_selectedBtEdgeId = hoveredEdgeId;
                    m_selectedBtNodeId = 0;
                } else {
                    m_selectedBtEdgeId = 0;
                }
            }

            // Dragging node smoothly
            if (m_draggingNodeId != 0) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    if (auto* dn = btGraph.findNode(m_draggingNodeId)) {
                        dn->posX = (io.MousePos.x - m_dragGrabOffset.x) - bMin.x - m_panOffset.x;
                        dn->posY = (io.MousePos.y - m_dragGrabOffset.y) - bMin.y - m_panOffset.y;
                    }
                } else {
                    m_draggingNodeId = 0;
                }
            }

            // Dropping a dragged wire onto a target Input Pin (or target node body!)
            if (m_wiringFromNodeId != 0 && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                uint32_t targetId = (hoveredInPinNodeId != 0) ? hoveredInPinNodeId : hoveredNodeId;
                if (targetId != 0 && targetId != m_wiringFromNodeId) {
                    if (btGraph.addEdge(m_wiringFromNodeId, targetId)) {
                        if (onToast) onToast("BT Wire Connected", "Connected node #" + std::to_string(m_wiringFromNodeId) + " -> #" + std::to_string(targetId), 0);
                    } else if (onToast) {
                        onToast("Invalid Connection", "Connection would create a cycle in the Behavior Tree", 2);
                    }
                }
                m_wiringFromNodeId = 0;
            }

            // Delete key deletes selected wire or selected non-root node
            if (canvasHovered && ImGui::IsKeyPressed(ImGuiKey_Delete)) {
                if (m_selectedBtEdgeId != 0) {
                    btGraph.deleteEdge(m_selectedBtEdgeId);
                    m_selectedBtEdgeId = 0;
                } else if (m_selectedBtNodeId != 0 && m_selectedBtNodeId != btGraph.rootNodeId) {
                    btGraph.deleteNode(m_selectedBtNodeId);
                    m_selectedBtNodeId = btGraph.rootNodeId;
                }
            }

            // Right-Click Context Menu (Node / Wire / Empty Canvas Add Menu!)
            if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                m_ctxMenuCanvasPos = ImVec2(io.MousePos.x - bMin.x - m_panOffset.x, io.MousePos.y - bMin.y - m_panOffset.y);
                m_ctxNodeId = hoveredNodeId;
                m_ctxEdgeId = (hoveredNodeId == 0) ? hoveredEdgeId : 0;
                if (m_ctxNodeId != 0) m_selectedBtNodeId = m_ctxNodeId;
                if (m_ctxEdgeId != 0) m_selectedBtEdgeId = m_ctxEdgeId;
                ImGui::OpenPopup("##BTCanvasCtx");
            }

            if (ImGui::BeginPopup("##BTCanvasCtx")) {
                if (m_ctxNodeId != 0) {
                    if (auto* cn = btGraph.findNode(m_ctxNodeId)) {
                        ImGui::TextColored(C::GoldPrimary, "Node: %s (%s)", cn->title.c_str(), cn->kind.c_str());
                        ImGui::Separator();
                        if (ImGui::MenuItem("Set as Root Node")) { btGraph.rootNodeId = m_ctxNodeId; }
                        if (ImGui::MenuItem("Disconnect All Wires")) { btGraph.disconnectNode(m_ctxNodeId); }
                        ImGui::Separator();
                        if (m_ctxNodeId != btGraph.rootNodeId && ImGui::MenuItem("Delete Node")) {
                            btGraph.deleteNode(m_ctxNodeId);
                            m_selectedBtNodeId = btGraph.rootNodeId;
                        }
                    }
                } else if (m_ctxEdgeId != 0) {
                    ImGui::TextColored(C::GoldPrimary, "Wire Connection");
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete Wire")) {
                        btGraph.deleteEdge(m_ctxEdgeId);
                        m_selectedBtEdgeId = 0;
                    }
                } else {
                    ImGui::TextColored(C::GoldPrimary, "Add Behavior Tree Node");
                    ImGui::Separator();
                    auto spawnCtx = [&](const char* kind, const char* title) -> Cogent::Animation::BTGraphNode& {
                        auto& nn = btGraph.addNode(kind, title, m_ctxMenuCanvasPos.x, m_ctxMenuCanvasPos.y);
                        m_selectedBtNodeId = nn.id;
                        if (std::string(kind) == "PlayAnim" && animController && !animController->getClips().empty()) {
                            nn.clipName = animController->getClips()[0].name;
                        }
                        return nn;
                    };
                    if (ImGui::MenuItem("+ Selector (Fallback)"))          spawnCtx("Selector",  "Selector");
                    if (ImGui::MenuItem("+ Sequence (All Must Pass)"))     spawnCtx("Sequence",  "Sequence");
                    if (ImGui::MenuItem("+ Condition (Float/Int/Bool/Tr)"))spawnCtx("Condition", "Condition");
                    ImGui::Separator();
                    if (ImGui::MenuItem("+ Play Animation (Clip/State)"))  spawnCtx("PlayAnim",  "Play Anim");
                    if (ImGui::MenuItem("+ Play Animation (Import File...)")) {
                        auto& nn = spawnCtx("PlayAnim", "Play Anim");
                        importAndBindAnimToNode(nn);
                    }
                    if (ImGui::MenuItem("+ Move To Target"))               spawnCtx("MoveTo",    "Move To");
                    if (ImGui::MenuItem("+ Wait (Timer)"))                 spawnCtx("Wait",      "Wait 1.0s");
                    ImGui::Separator();
                    if (ImGui::MenuItem("Auto-Layout Tree")) {
                        btGraph.autoLayout(std::max(420.0f, bSz.x - 24.0f));
                        m_panOffset = ImVec2(0.0f, 0.0f);
                    }
                }
                ImGui::EndPopup();
            }
        }

        dl->AddText(ImVec2(bMin.x + 10.0f, bMax.y - 18.0f), C::ToU32(C::TextMuted),
            "RMB Canvas: Add Node | Drag Bottom Gold Pin -> Top Pin: Connect | MMB Drag: Pan | Del: Delete Node/Wire");

        ImGui::SetCursorScreenPos(bMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 3. BOTTOM BAR: REAL SHARED CLIP SYNC & RICH SELECTED BT NODE INSPECTOR (Fix-33!)
    // =========================================================================
    ImGui::SetCursorPos(ImVec2(0.0f, topBarH + topH));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
    ImGui::BeginChild("##SyncBottomBar", ImVec2(totalW, botH), true);
    {
        if (animController) {
            const auto& clip = animController->getActiveClip();
            float tIn  = clip.getEffectiveStart();
            float tOut = clip.getEffectiveEnd();
            float norm = std::clamp((animController->currentTime - tIn) / std::max(0.05f, tOut - tIn), 0.0f, 1.0f);
            ImGui::TextColored(C::GoldHover, "Synced Clip: %s  (%.2fs..%.2fs | %zu clips in Library)",
                               clip.name.c_str(), tIn, tOut, animController->getClips().size());
            ImGui::SameLine(std::max(360.0f, totalW - 110.0f));
            if (UI::PrimaryButton(animController->isPlaying ? "Pause Clip" : "Play Clip", ImVec2(92.0f, 20.0f))) {
                animController->isPlaying = !animController->isPlaying;
            }
            ImGui::ProgressBar(norm, ImVec2(-FLT_MIN, 10.0f));
        }

        if (!liveNAIBT) {
            auto* selNode = btGraph.findNode(m_selectedBtNodeId);
            if (!selNode && !btGraph.nodes.empty()) {
                selNode = &btGraph.nodes.front();
                m_selectedBtNodeId = selNode->id;
            }
            if (selNode) {
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                char nBuf[64] = {};
                std::strncpy(nBuf, selNode->title.c_str(), sizeof(nBuf) - 1);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(C::GoldPrimary, "[%s]", selNode->kind.c_str());
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::PushItemWidth(138.0f);
                if (ImGui::InputText("##BTNodeRen", nBuf, sizeof(nBuf))) selNode->title = nBuf;
                ImGui::PopItemWidth();

                if (selNode->kind == "PlayAnim" || selNode->kind == "MoveTo") {
                    // REAL Animation Clip Dropdown (includes cropped sub-clips from Fix-16!)
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::TextColored(C::TextMuted, "Clip:");
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::PushItemWidth(155.0f);
                    const char* curClipLbl = selNode->clipName.empty() ? "(Select Clip)" : selNode->clipName.c_str();
                    if (ImGui::BeginCombo("##BTClipDrop", curClipLbl)) {
                        if (animController) {
                            for (const auto& cl : animController->getClips()) {
                                bool isCur = (selNode->clipName == cl.name);
                                if (ImGui::Selectable(cl.name.c_str(), isCur)) {
                                    selNode->clipName = cl.name;
                                    btGraph.lastPlayedClip.clear(); // Retrigger immediately
                                }
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    // [FIX-40] Direct Import Animation (.fbx/.gltf/.glb/.canim) right on the PlayAnim node!
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::OutlineButton("Import Anim...", ImVec2(98.0f, 22.0f), true)) {
                        importAndBindAnimToNode(*selNode);
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("Import downloaded animation (.fbx, .gltf, .glb, .canim) and assign directly to this node");
                    }

                    // Optional Animator State Dropdown
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::TextColored(C::TextMuted, "State:");
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::PushItemWidth(110.0f);
                    const char* curStLbl = selNode->stateName.empty() ? "(Auto)" : selNode->stateName.c_str();
                    if (ImGui::BeginCombo("##BTStateDrop", curStLbl)) {
                        if (ImGui::Selectable("(Auto)", selNode->stateName.empty())) selNode->stateName.clear();
                        for (const auto& st : ctrl.states) {
                            if (ImGui::Selectable(st.name.c_str(), selNode->stateName == st.name)) selNode->stateName = st.name;
                        }
                        const char* builtins[4] = { "Idle", "Walk", "Run", "Wave" };
                        for (int b = 0; b < 4; ++b) {
                            if (ImGui::Selectable(builtins[b], selNode->stateName == builtins[b])) selNode->stateName = builtins[b];
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::PushItemWidth(76.0f);
                    UI::GoldSliderFloat("##BTSpd", &selNode->animSpeed, 0.2f, 2.5f, "%.1fx");
                    ImGui::PopItemWidth();
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::PushItemWidth(76.0f);
                    UI::GoldSliderFloat("##BTBld", &selNode->blendDuration, 0.0f, 1.0f, "%.2fs");
                    ImGui::PopItemWidth();
                } else if (selNode->kind == "Condition") {
                    // Shared Blackboard Parameter Dropdown + Operator + Threshold!
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::TextColored(C::TextMuted, "Param:");
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::PushItemWidth(130.0f);
                    const char* curPLbl = selNode->condition.paramName.empty() ? "(Select Param)" : selNode->condition.paramName.c_str();
                    if (ImGui::BeginCombo("##BTCondParam", curPLbl)) {
                        for (const auto& p : ctrl.parameters) {
                            if (ImGui::Selectable(p.name.c_str(), selNode->condition.paramName == p.name)) {
                                selNode->condition.paramName = p.name;
                                if (p.type == Cogent::Animation::AnimatorParamType::Bool ||
                                    p.type == Cogent::Animation::AnimatorParamType::Trigger) {
                                    selNode->condition.op = Cogent::Animation::AnimatorCompareOp::IfTrue;
                                } else {
                                    selNode->condition.op = Cogent::Animation::AnimatorCompareOp::Greater;
                                }
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    const auto* boundP = ctrl.findParameter(selNode->condition.paramName);
                    ImGui::SameLine(0.0f, 6.0f);
                    ImGui::PushItemWidth(86.0f);
                    if (boundP && (boundP->type == Cogent::Animation::AnimatorParamType::Bool ||
                                   boundP->type == Cogent::Animation::AnimatorParamType::Trigger)) {
                        int opB = (selNode->condition.op == Cogent::Animation::AnimatorCompareOp::IfFalse) ? 1 : 0;
                        const char* bOps[2] = { "== True", "== False" };
                        if (ImGui::Combo("##BTCondOpB", &opB, bOps, 2)) {
                            selNode->condition.op = (opB == 1)
                                ? Cogent::Animation::AnimatorCompareOp::IfFalse
                                : Cogent::Animation::AnimatorCompareOp::IfTrue;
                        }
                    } else {
                        int opN = std::clamp(static_cast<int>(selNode->condition.op), 0, 3);
                        const char* nOps[4] = { ">", "<", "==", "!=" };
                        if (ImGui::Combo("##BTCondOpN", &opN, nOps, 4)) {
                            selNode->condition.op = static_cast<Cogent::Animation::AnimatorCompareOp>(opN);
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::PushItemWidth(76.0f);
                        if (boundP && boundP->type == Cogent::Animation::AnimatorParamType::Int) {
                            ImGui::DragInt("##BTCondInt", &selNode->condition.intThreshold, 0.25f, -99, 99);
                            selNode->condition.threshold = static_cast<float>(selNode->condition.intThreshold);
                        } else {
                            ImGui::DragFloat("##BTCondFlt", &selNode->condition.threshold, 0.1f, -50.0f, 50.0f, "%.2f");
                        }
                        ImGui::PopItemWidth();
                    }
                    ImGui::PopItemWidth();
                } else if (selNode->kind == "Wait") {
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::TextColored(C::TextMuted, "Duration:");
                    ImGui::SameLine(0.0f, 4.0f);
                    ImGui::PushItemWidth(110.0f);
                    UI::GoldSliderFloat("##BTWaitS", &selNode->waitSeconds, 0.1f, 10.0f, "%.1f s");
                    ImGui::PopItemWidth();
                }

                if (selNode->id != btGraph.rootNodeId) {
                    ImGui::SameLine(0.0f, 8.0f);
                    if (UI::DangerButton("Delete", ImVec2(62.0f, 22.0f))) {
                        uint32_t delId = selNode->id;
                        btGraph.deleteNode(delId);
                        m_selectedBtNodeId = btGraph.rootNodeId;
                    }
                }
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
