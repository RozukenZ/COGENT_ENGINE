#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AnimBehaviorSyncScene.hpp"
#include "ThemeComponents.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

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

// [FIX-18] Draws Bezier Parent -> Child edge + Animated Directional Signal Pulses ONLY on active executing branches!
void DrawBTSignalWire(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const ImVec4& col,
                      bool isActiveBranch, bool animatePulse, float pulseClock, float phaseOffset) {
    float midY = (a.y + b.y) * 0.5f;
    ImVec2 cp1(a.x, midY), cp2(b.x, midY);

    if (isActiveBranch) {
        ImVec4 glow(col.x, col.y, col.z, 0.30f);
        dl->AddBezierCubic(a, cp1, cp2, b, C::ToU32(glow), 5.6f);
    }
    dl->AddBezierCubic(a, cp1, cp2, b, C::ToU32(col), isActiveBranch ? 2.4f : 1.5f);
    dl->AddTriangleFilled(b, ImVec2(b.x - 4.5f, b.y - 7.5f), ImVec2(b.x + 4.5f, b.y - 7.5f), C::ToU32(col));

    // Directional glowing pulse beads flowing from Parent -> Child when executing!
    if (isActiveBranch && animatePulse) {
        for (int k = 0; k < 2; ++k) {
            float t = fmodf(pulseClock * 0.85f + phaseOffset + static_cast<float>(k) * 0.50f, 1.0f);
            ImVec2 pt = EvalCubicBez(a, cp1, cp2, b, t);
            dl->AddCircleFilled(pt, 6.5f, C::ToU32(ImVec4(col.x, col.y, col.z, 0.28f)), 12);
            dl->AddCircleFilled(pt, 3.3f, C::ToU32(C::GoldHover), 12);
        }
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

void AnimBehaviorSyncScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Animation::AnimationController* animController,
    const std::vector<Model>* sceneMeshes,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    bool isGamePlaying,
    const std::function<void()>& onRequestImport,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (!pOpen || !*pOpen) return;

    float dt = std::clamp(deltaTime, 0.001f, 0.05f);
    const bool animateSignals = isGamePlaying || m_livePreviewRun;
    if (animateSignals) {
        m_pulseClock += dt;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Anim & Behavior Tree Sync", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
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

        ImGui::End();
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

    // Check if NAIManager has a live runtime BT for this exact actor
    auto& nai = Cogent::AI::NAIManager::Get();
    auto* liveNAIBT = nai.FindAgentTree(actor.id);

    const float topBarH   = 34.0f;
    const float bodyH     = std::max(140.0f, totalH - topBarH);
    const float topH      = std::max(130.0f, bodyH * 0.72f);
    const float botH      = std::max(84.0f, bodyH - topH);
    const float topLeftW  = std::max(160.0f, totalW * 0.44f);
    const float topRightW = std::max(180.0f, totalW - topLeftW);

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
        if (UI::OutlineButton(animateSignals ? "* Live Signal ON" : "o Signal Preview", ImVec2(124.0f, 22.0f), animateSignals)) {
            if (!isGamePlaying) m_livePreviewRun = !m_livePreviewRun;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(isGamePlaying ? "Live Play Mode BT execution active" : "Toggle live BT signal preview in Edit Mode");
        }

        if (!liveNAIBT) {
            ImGui::SameLine();
            if (UI::SecondaryButton("+ Action Node", ImVec2(98.0f, 22.0f))) {
                int parIdx = (m_selectedNodeIdx >= 0 && m_selectedNodeIdx < static_cast<int>(m_customTree.size()) &&
                              (m_customTree[m_selectedNodeIdx].kind == "Selector" || m_customTree[m_selectedNodeIdx].kind == "Sequence"))
                                 ? m_selectedNodeIdx
                                 : 1;
                std::string stLink;
                if (actor.animator.enabled && actor.animator.controller && !actor.animator.controller->states.empty()) {
                    stLink = actor.animator.controller->states.back().name;
                }
                m_customTree.push_back({ m_nextBtId++, "Action_" + std::to_string(m_customTree.size()), "PlayAnim", stLink, parIdx });
                m_activeLeafIdx = static_cast<int>(m_customTree.size()) - 1;
                m_selectedNodeIdx = m_activeLeafIdx;
            }
        }
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 1. TOP-LEFT: REAL CHARACTER MESH / SKELETON 3D PREVIEW (ZERO fake warrior!)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SyncVP3D", ImVec2(topLeftW, topH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncVPHdr", ImVec2(0.0f, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Live Character Preview");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::PushItemWidth(98.0f);
            const char* shOpts[] = { "Shaded", "Gold Wire", "Skeleton" };
            ImGui::Combo("##SyncShd", &m_shadingMode, shOpts, 3);
            ImGui::PopItemWidth();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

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
                m_camYawDeg  += io.MouseDelta.x * 0.42f;
                m_camPitchDeg = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.32f, -15.0f, 65.0f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance - io.MouseWheel * 0.25f, 1.8f, 9.0f);
            }
        }

        float yawR = glm::radians(m_camYawDeg);
        float pitR = glm::radians(m_camPitchDeg);
        glm::vec3 target(0.0f, 0.0f, 0.55f);
        glm::vec3 camPos = target + glm::vec3(
            std::cos(pitR) * std::sin(yawR) * m_camDistance,
            -std::cos(pitR) * std::cos(yawR) * m_camDistance,
            std::sin(pitR) * m_camDistance
        );
        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0, 0, 1));
        glm::mat4 proj = glm::perspective(glm::radians(40.0f), vSz.x / std::max(1.0f, vSz.y), 0.1f, 50.0f);
        glm::mat4 vp   = proj * view;

        // Clean floor reference grid
        for (int g = -4; g <= 4; ++g) {
            float fg = static_cast<float>(g) * 0.5f;
            ImVec2 a, b, c, d;
            if (ProjSync3D({ fg, -2.0f, 0.0f }, vp, vMin, vSz, a) && ProjSync3D({ fg, 2.0f, 0.0f }, vp, vMin, vSz, b))
                dl->AddLine(a, b, C::ToU32(C::BorderSubtle), 1.0f);
            if (ProjSync3D({ -2.0f, fg, 0.0f }, vp, vMin, vSz, c) && ProjSync3D({ 2.0f, fg, 0.0f }, vp, vMin, vSz, d))
                dl->AddLine(c, d, C::ToU32(C::BorderSubtle), 1.0f);
        }

        // Project REAL Skeleton bones if actor has a Skeleton rig, OR REAL CPU mesh triangles from sceneMeshes!
        bool drewRealSkeleton = false;
        if (actor.skeleton.enabled && !actor.skeleton.bones.empty() && (m_shadingMode == 2 || actor.meshID == MESH_EMPTY)) {
            drewRealSkeleton = true;
            glm::vec3 rootW = glm::vec3(actor.model[3]);
            float invH = 1.6f / std::max(0.4f, actor.skeleton.heightMeters);
            for (const auto& bone : actor.skeleton.bones) {
                if (bone.parentBoneIndex < 0 || bone.parentBoneIndex >= static_cast<int>(actor.skeleton.bones.size())) continue;
                glm::vec3 pa = (actor.skeleton.bones[bone.parentBoneIndex].worldPos - rootW) * invH;
                glm::vec3 pb = (bone.worldPos - rootW) * invH;
                ImVec2 sa, sb;
                if (ProjSync3D(pa, vp, vMin, vSz, sa) && ProjSync3D(pb, vp, vMin, vSz, sb)) {
                    dl->AddLine(sa, sb, C::ToU32(C::GoldGlow), 6.0f);
                    dl->AddLine(sa, sb, C::ToU32(C::GoldHover), 2.6f);
                    dl->AddCircleFilled(sb, 3.2f, C::ToU32(C::Success), 10);
                }
            }
        }

        if (!drewRealSkeleton) {
            const Model* mdl = (sceneMeshes && actor.meshID >= 0 && static_cast<size_t>(actor.meshID) < sceneMeshes->size())
                                   ? &(*sceneMeshes)[static_cast<size_t>(actor.meshID)]
                                   : nullptr;
            glm::vec3 axX(actor.model[0]), axY(actor.model[1]), axZ(actor.model[2]);
            float sx = std::max(0.05f, glm::length(axX));
            float sy = std::max(0.05f, glm::length(axY));
            float sz = std::max(0.05f, glm::length(axZ));
            glm::mat3 rotMat(axX / sx, axY / sy, axZ / sz);
            glm::vec3 lMin = (mdl && !mdl->getVertices().empty()) ? mdl->getLocalAabbMin() : glm::vec3(-0.5f);
            glm::vec3 lMax = (mdl && !mdl->getVertices().empty()) ? mdl->getLocalAabbMax() : glm::vec3( 0.5f);
            glm::vec3 lCtr = (lMin + lMax) * 0.5f;
            glm::vec3 wExt = (lMax - lMin) * glm::vec3(sx, sy, sz);
            float maxExt   = std::max(0.1f, std::max(wExt.x, std::max(wExt.y, wExt.z)));
            float normS    = 1.45f / maxExt;
            auto toPrev = [&](const glm::vec3& lp) -> glm::vec3 {
                return rotMat * ((lp - lCtr) * glm::vec3(sx, sy, sz) * normS) + glm::vec3(0.0f, 0.0f, 0.72f);
            };

            m_previewTris.clear();
            if (mdl && !mdl->getVertices().empty() && mdl->getIndices().size() >= 3) {
                const auto& verts = mdl->getVertices();
                const auto& inds  = mdl->getIndices();
                size_t totalT = inds.size() / 3;
                size_t step   = std::max<size_t>(1, totalT / 700);
                glm::vec3 lightDir = glm::normalize(glm::vec3(0.55f, -0.45f, 0.75f));
                for (size_t t = 0; t < totalT; t += step) {
                    uint32_t i0 = inds[t * 3 + 0], i1 = inds[t * 3 + 1], i2 = inds[t * 3 + 2];
                    if (i0 >= verts.size() || i1 >= verts.size() || i2 >= verts.size()) continue;
                    glm::vec3 p0 = toPrev(verts[i0].pos), p1 = toPrev(verts[i1].pos), p2 = toPrev(verts[i2].pos);
                    glm::vec3 fn = glm::cross(p1 - p0, p2 - p0);
                    float fl = glm::length(fn);
                    if (fl < 1e-6f) continue;
                    float ndl = std::clamp(0.28f + 0.72f * std::max(0.0f, glm::dot(fn / fl, lightDir)), 0.25f, 1.0f);
                    ImVec2 s0, s1, s2; float d0 = 0, d1 = 0, d2 = 0;
                    if (ProjSync3DDepth(p0, vp, vMin, vSz, s0, d0) &&
                        ProjSync3DDepth(p1, vp, vMin, vSz, s1, d1) &&
                        ProjSync3DDepth(p2, vp, vMin, vSz, s2, d2)) {
                        m_previewTris.push_back({ s0.x, s0.y, s1.x, s1.y, s2.x, s2.y, (d0 + d1 + d2) * 0.3333f, ndl });
                    }
                }
            }
            std::sort(m_previewTris.begin(), m_previewTris.end(), [](const PreviewTri& a, const PreviewTri& b) {
                return a.depth > b.depth;
            });
            for (const auto& t : m_previewTris) {
                ImVec2 pa(t.ax, t.ay), pb(t.bx, t.by), pc(t.cx, t.cy);
                if (m_shadingMode == 0) {
                    ImVec4 col(actor.color.r * t.shade, actor.color.g * t.shade, actor.color.b * t.shade, 0.92f);
                    dl->AddTriangleFilled(pa, pb, pc, C::ToU32(col));
                    dl->AddTriangle(pa, pb, pc, C::ToU32(C::Hex(0x0B0E14, 0.30f)), 0.8f);
                } else {
                    dl->AddTriangle(pa, pb, pc, C::ToU32(C::GoldPrimary), 1.1f);
                }
            }
        }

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

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 2. TOP-RIGHT: REAL BEHAVIOR TREE GRAPH + ANIMATED SIGNAL CONNECTIONS!
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SyncBTPane", ImVec2(topRightW, topH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncBTHdr", ImVec2(0.0f, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::SetCursorPos(ImVec2(10.0f, 4.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Behavior Tree Sync");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextColored(liveNAIBT ? C::Success : C::GoldHover,
                liveNAIBT ? "Source: Live NAI Tree (%s)" : "Source: Custom Character BT (%s)", actor.name.c_str());
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 bMin = ImGui::GetCursorScreenPos();
        ImVec2 bSz  = ImGui::GetContentRegionAvail();
        bSz.x = std::max(80.0f, bSz.x);
        bSz.y = std::max(80.0f, bSz.y);
        ImVec2 bMax(bMin.x + bSz.x, bMin.y + bSz.y);

        dl->PushClipRect(bMin, bMax, true);
        dl->AddRectFilled(bMin, bMax, C::ToU32(C::BgCanvas));

        for (float x = 14.0f; x < bSz.x; x += 22.0f)
            for (float y = 14.0f; y < bSz.y; y += 22.0f)
                dl->AddRectFilled(ImVec2(bMin.x + x, bMin.y + y), ImVec2(bMin.x + x + 1.5f, bMin.y + y + 1.5f), C::ToU32(C::GridDot));

        // Build flattened node list (either real NAIManager tree or editable Character BT!)
        std::vector<LiveBTLayoutNode> layoutNodes;
        if (liveNAIBT && liveNAIBT->rootNode) {
            FlattenRealNAIBT(liveNAIBT->rootNode.get(), -1, layoutNodes);
        } else {
            // Sync active path from active leaf back up to root
            std::vector<bool> activeMask(m_customTree.size(), false);
            int cur = std::clamp(m_activeLeafIdx, 0, std::max(0, static_cast<int>(m_customTree.size()) - 1));
            while (cur >= 0 && cur < static_cast<int>(m_customTree.size())) {
                activeMask[cur] = true;
                cur = m_customTree[cur].parentIdx;
            }
            for (int i = 0; i < static_cast<int>(m_customTree.size()); ++i) {
                LiveBTLayoutNode ln{};
                ln.title        = m_customTree[i].title;
                ln.kind         = m_customTree[i].kind;
                ln.linkedState  = m_customTree[i].linkedState;
                ln.parentIdx    = m_customTree[i].parentIdx;
                ln.onActivePath = activeMask[i];
                ln.status       = activeMask[i] ? (animateSignals ? 1 : 2) : 0;
                ln.customIndex  = i;
                layoutNodes.push_back(std::move(ln));
            }
        }

        // Compute clean top-down layered layout (depth 0 = root, depth 1, depth 2...)
        std::vector<int> depths(layoutNodes.size(), 0);
        int maxDepth = 0;
        for (size_t i = 0; i < layoutNodes.size(); ++i) {
            int p = layoutNodes[i].parentIdx;
            depths[i] = (p >= 0 && p < static_cast<int>(i)) ? (depths[p] + 1) : 0;
            maxDepth = std::max(maxDepth, depths[i]);
        }
        std::vector<std::vector<int>> rows(static_cast<size_t>(maxDepth + 1));
        for (size_t i = 0; i < layoutNodes.size(); ++i) rows[depths[i]].push_back(static_cast<int>(i));

        const float nodeW = std::clamp(bSz.x * 0.24f, 114.0f, 158.0f);
        const float nodeH = 44.0f;
        for (int d = 0; d <= maxDepth; ++d) {
            float y = bMin.y + 38.0f + static_cast<float>(d) * std::min(88.0f, (bSz.y - 76.0f) / std::max(1, maxDepth));
            const auto& r = rows[d];
            for (size_t k = 0; k < r.size(); ++k) {
                float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(std::max<size_t>(1, r.size()));
                layoutNodes[r[k]].center = ImVec2(bMin.x + frac * bSz.x, y);
            }
        }

        // 1. Draw Animated Signal Connections (Parent -> Child)
        for (size_t i = 0; i < layoutNodes.size(); ++i) {
            const auto& n = layoutNodes[i];
            if (n.parentIdx < 0 || n.parentIdx >= static_cast<int>(layoutNodes.size())) continue;
            const auto& par = layoutNodes[n.parentIdx];
            ImVec2 pA(par.center.x, par.center.y + nodeH * 0.5f);
            ImVec2 pB(n.center.x,   n.center.y   - nodeH * 0.5f);
            bool activeEdge = n.onActivePath && par.onActivePath;
            ImVec4 edgeCol = activeEdge ? C::Success : C::BorderDefault;
            DrawBTSignalWire(dl, pA, pB, edgeCol, activeEdge, animateSignals, m_pulseClock, static_cast<float>(i) * 0.17f);
        }

        // 2. Draw Interactive BT Nodes (Click leaf to switch active branch & trigger real Animator state!)
        for (size_t i = 0; i < layoutNodes.size(); ++i) {
            const auto& n = layoutNodes[i];
            ImVec2 p0(n.center.x - nodeW * 0.5f, n.center.y - nodeH * 0.5f);
            ImVec2 p1(n.center.x + nodeW * 0.5f, n.center.y + nodeH * 0.5f);
            bool active = n.onActivePath;
            bool sel    = (n.customIndex >= 0 && n.customIndex == m_selectedNodeIdx);

            if (active && animateSignals) {
                dl->AddRect(ImVec2(p0.x - 3.0f, p0.y - 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f),
                            C::ToU32(C::Hex(0x2ECC71, 0.28f)), 9.0f, 0, 3.5f);
            }
            dl->AddRectFilled(p0, p1, C::ToU32(active ? C::Hex(0x143D2E, 0.96f) : C::SurfaceL2), 6.0f);
            dl->AddRect(p0, p1, C::ToU32(active ? C::Success : (sel ? C::GoldPrimary : C::BorderDefault)),
                        6.0f, 0, active ? 2.0f : 1.1f);

            ImFont* f = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
            ImVec2 ts = f->CalcTextSizeA(12.5f, FLT_MAX, 0.0f, n.title.c_str());
            dl->AddText(f, 12.5f, ImVec2(p0.x + (nodeW - ts.x) * 0.5f, p0.y + 8.0f), C::ToU32(C::TextPrimary), n.title.c_str());
            char kBuf[48];
            snprintf(kBuf, sizeof(kBuf), "<%s>", n.kind.c_str());
            ImVec2 ks = ImGui::GetFont()->CalcTextSizeA(10.0f, FLT_MAX, 0.0f, kBuf);
            dl->AddText(ImGui::GetFont(), 10.0f, ImVec2(p0.x + (nodeW - ks.x) * 0.5f, p0.y + 25.0f),
                        C::ToU32(active ? C::GoldHover : C::TextMuted), kBuf);

            if (active && animateSignals) {
                const char* badge = (n.status == 1) ? "RUNNING" : "SYNCED";
                ImVec2 bs = f->CalcTextSizeA(9.5f, FLT_MAX, 0.0f, badge);
                ImVec2 bp1(p1.x, p0.y + 2.0f);
                ImVec2 bp0(bp1.x - bs.x - 8.0f, p0.y - bs.y - 3.0f);
                dl->AddRectFilled(bp0, bp1, C::ToU32(C::Success), 3.0f);
                dl->AddText(f, 9.5f, ImVec2(bp0.x + 4.0f, bp0.y + 1.0f), C::ToU32(C::TextOnGold), badge);
            }

            if (n.customIndex >= 0) {
                ImGui::PushID(static_cast<int>(i) + 40000);
                ImGui::SetCursorScreenPos(p0);
                if (ImGui::InvisibleButton("##BTNodeBtn", ImVec2(nodeW, nodeH))) {
                    m_selectedNodeIdx = n.customIndex;
                    m_activeLeafIdx   = n.customIndex;
                    // Immediately synchronize linked Animator state / clip / Skeleton on click!
                    if (!n.linkedState.empty()) {
                        if (actor.animator.enabled && actor.animator.controller) {
                            for (const auto& st : actor.animator.controller->states) {
                                if (st.name == n.linkedState) {
                                    actor.animator.controller->activeStateId = st.id;
                                    actor.animator.controller->applyStateToRuntime(st, 0.20f, animController, &actor);
                                    break;
                                }
                            }
                        }
                        if (animController) animController->playClipByName(n.linkedState, 0.20f);
                        if (actor.skeleton.enabled) {
                            if (n.linkedState == "Walk")      actor.skeleton.animState = SkeletonAnimState::Walk;
                            else if (n.linkedState == "Run")  actor.skeleton.animState = SkeletonAnimState::Run;
                            else if (n.linkedState == "Wave") actor.skeleton.animState = SkeletonAnimState::Wave;
                            else                              actor.skeleton.animState = SkeletonAnimState::Idle;
                        }
                        if (onToast) onToast("BT -> Animator Sync", actor.name + " triggered '" + n.linkedState + "'", 0);
                    }
                }
                ImGui::PopID();
            }
        }

        dl->AddText(ImVec2(bMin.x + 10.0f, bMax.y - 18.0f), C::ToU32(C::TextMuted),
            animateSignals
                ? "Active branch pulses live | Click any node to test branch & trigger Animator sync"
                : "Click 'Signal Preview' or press Play to watch directional execution pulses");

        ImGui::SetCursorScreenPos(bMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 3. BOTTOM BAR: REAL SHARED ANIMATION CLIP SYNC & SELECTED BT NODE EDITOR
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 6.0f));
    ImGui::BeginChild("##SyncBottomBar", ImVec2(totalW, botH), true);
    {
        if (animController) {
            const auto& clip = animController->getActiveClip();
            float tIn  = clip.getEffectiveStart();
            float tOut = clip.getEffectiveEnd();
            float norm = std::clamp((animController->currentTime - tIn) / std::max(0.05f, tOut - tIn), 0.0f, 1.0f);
            ImGui::TextColored(C::GoldHover, "Synced Clip: %s  (Range %.2fs .. %.2fs | %zu tracks)",
                               clip.name.c_str(), tIn, tOut, clip.tracks.size());
            ImGui::SameLine(std::max(320.0f, totalW - 210.0f));
            if (UI::PrimaryButton(animController->isPlaying ? "Pause Clip" : "Play Clip", ImVec2(88.0f, 20.0f))) {
                animController->isPlaying = !animController->isPlaying;
            }
            ImGui::ProgressBar(norm, ImVec2(-FLT_MIN, 12.0f));
        }

        if (!liveNAIBT && m_selectedNodeIdx >= 0 && m_selectedNodeIdx < static_cast<int>(m_customTree.size())) {
            auto& sn = m_customTree[m_selectedNodeIdx];
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            char nBuf[64] = {};
            std::strncpy(nBuf, sn.title.c_str(), sizeof(nBuf) - 1);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextSecondary, "Selected BT Node:");
            ImGui::SameLine();
            ImGui::PushItemWidth(150.0f);
            if (ImGui::InputText("##BTNodeRen", nBuf, sizeof(nBuf))) sn.title = nBuf;
            ImGui::PopItemWidth();
            ImGui::SameLine();
            char lkBuf[64] = {};
            std::strncpy(lkBuf, sn.linkedState.c_str(), sizeof(lkBuf) - 1);
            ImGui::TextColored(C::TextMuted, "Linked State/Clip:");
            ImGui::SameLine();
            ImGui::PushItemWidth(140.0f);
            if (ImGui::InputText("##BTNodeLk", lkBuf, sizeof(lkBuf))) sn.linkedState = lkBuf;
            ImGui::PopItemWidth();
            if (m_selectedNodeIdx > 0) {
                ImGui::SameLine();
                if (UI::DangerButton("Delete Node", ImVec2(94.0f, 22.0f))) {
                    int delIdx = m_selectedNodeIdx;
                    m_customTree.erase(m_customTree.begin() + delIdx);
                    for (auto& cn : m_customTree) {
                        if (cn.parentIdx == delIdx) cn.parentIdx = 0;
                        else if (cn.parentIdx > delIdx) cn.parentIdx--;
                    }
                    m_selectedNodeIdx = 0;
                    m_activeLeafIdx = std::min(m_activeLeafIdx, std::max(0, static_cast<int>(m_customTree.size()) - 1));
                }
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
