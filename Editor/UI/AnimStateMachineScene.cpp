#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AnimStateMachineScene.hpp"
#include "ThemeComponents.hpp"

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

float EvalBlendCurve(int curveType, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (curveType == 0) { // Ease Out (Fast start, soft settle)
        return 1.0f - (1.0f - t) * (1.0f - t);
    }
    if (curveType == 1) { // Ease In/Out (Smooth S-curve)
        return t * t * (3.0f - 2.0f * t);
    }
    return t; // Linear
}

void DrawBlendCurveCard(const char* id, int curveType, bool active, float w, float h, bool& clicked) {
    ImGui::PushID(id);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1(p0.x + w, p0.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(p0, p1, C::ToU32(C::BgCanvas), 4.0f);
    dl->AddRect(p0, p1, C::ToU32(active ? C::GoldPrimary : C::BorderDefault), 4.0f, 0, active ? 1.4f : 1.0f);

    constexpr int SEGS = 20;
    ImVec2 prev;
    for (int i = 0; i <= SEGS; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(SEGS);
        float v = EvalBlendCurve(curveType, u);
        ImVec2 pt(p0.x + 4.0f + u * (w - 8.0f), p1.y - 4.0f - v * (h - 8.0f));
        if (i > 0) {
            dl->AddQuadFilled(prev, pt, ImVec2(pt.x, p1.y - 3.0f), ImVec2(prev.x, p1.y - 3.0f),
                              C::ToU32(active ? C::Hex(0xD4AF37, 0.28f) : C::Hex(0xD4AF37, 0.14f)));
            dl->AddLine(prev, pt, C::ToU32(active ? C::GoldHover : C::GoldPrimary), active ? 1.8f : 1.3f);
        }
        prev = pt;
    }

    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##CurveHit", ImVec2(w, h))) clicked = true;
    ImGui::PopID();
}

bool ProjAnim3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    return true;
}

} // anonymous namespace

AnimStateMachineScene::AnimStateMachineScene() {
    m_states = {
        { 0, "Entry",                 ImVec2( 46.0f, 186.0f), ImVec2( 66.0f, 66.0f), true,  false },
        { 1, "Idle",                  ImVec2(198.0f, 192.0f), ImVec2(114.0f, 54.0f), false, false },
        { 2, "Locomotion BlendSpace", ImVec2(398.0f, 182.0f), ImVec2(168.0f, 74.0f), false, true  },
        { 3, "Jump_Start",            ImVec2(688.0f,  96.0f), ImVec2(148.0f, 54.0f), false, false },
        { 4, "Combat_Slash",          ImVec2(688.0f, 272.0f), ImVec2(148.0f, 54.0f), false, false }
    };
    m_transitions = {
        { 0, 1, "Default",              0.10f, 2 },
        { 1, 2, "Speed > 0",            0.25f, 1 },
        { 2, 3, "IsGrounded == False",  0.15f, 0 },
        { 2, 4, "AttackTrigger == True",0.12f, 0 }
    };
}

void AnimStateMachineScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Animation::AnimationController* animController,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (!pOpen || !*pOpen) return;

    float dt = std::clamp(deltaTime, 0.001f, 0.05f);
    if (m_attackTimer > 0.0f) m_attackTimer = std::max(0.0f, m_attackTimer - dt);

    // Evaluate Live State Machine Transitions (Ref #12!)
    if (m_attackTimer > 0.0f) {
        m_activeStateIdx = 4; // Combat_Slash
    } else if (!m_paramIsGrounded) {
        m_activeStateIdx = 3; // Jump_Start
    } else if (m_paramSpeed > 0.05f) {
        m_activeStateIdx = 2; // Locomotion BlendSpace
    } else {
        m_activeStateIdx = 1; // Idle
    }

    if (m_isPlaying) {
        float rate = (m_activeStateIdx == 2) ? (0.45f + m_paramSpeed * 0.14f) : 0.60f;
        m_animPhase += dt * m_playSpeed * rate * 0.45f;
        if (m_animPhase > 1.0f) m_animPhase = m_loopPlayback ? fmodf(m_animPhase, 1.0f) : 1.0f;
    }

    // Live Sync to Active Scene Skeleton Rig if present!
    int activeRigIdx = -1;
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].skeleton.enabled) {
        activeRigIdx = selectedObjectIndex;
    } else {
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].skeleton.enabled) { activeRigIdx = i; break; }
        }
    }
    if (activeRigIdx >= 0) {
        auto& sk = gameObjects[activeRigIdx].skeleton;
        if (m_activeStateIdx == 1)      sk.animState = SkeletonAnimState::Idle;
        else if (m_activeStateIdx == 4) sk.animState = SkeletonAnimState::Wave;
        else if (m_paramSpeed > 3.2f)   sk.animState = SkeletonAnimState::Run;
        else                            sk.animState = SkeletonAnimState::Walk;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Animation State Machine", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;
    const float bottomBarH = 34.0f;
    const float bodyH      = std::max(120.0f, totalH - bottomBarH);
    const float leftW      = (totalW > 740.0f) ? std::clamp(totalW * 0.20f, 195.0f, 245.0f) : 0.0f;
    const float rightW     = (totalW > 540.0f) ? std::clamp(totalW * 0.25f, 236.0f, 296.0f) : std::max(190.0f, totalW * 0.42f);
    const float midW       = std::max(140.0f, totalW - leftW - rightW);

    // =========================================================================
    // 1. LEFT PANE: ANIMATION PARAMETERS + ANIMATION CLIPS (Ref #12)
    // =========================================================================
    if (leftW > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##ASMLeft", ImVec2(leftW, bodyH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            float halfH = (bodyH - 22.0f) * 0.5f;

            // Top: Animation Parameters
            ImGui::BeginChild("##ASMParams", ImVec2(0.0f, halfH), false);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Animation Parameters");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                if (UI::BeginPropertyTable("##ASMParamTbl")) {
                    UI::PropertyRow("Speed");
                    UI::GoldSliderFloat("ASMSpd", &m_paramSpeed, 0.0f, 8.0f, "%.1f");

                    UI::PropertyRow("IsGrounded");
                    UI::ToggleSwitch("##ASMGnd", &m_paramIsGrounded);

                    UI::PropertyRow("AttackTrigger");
                    if (UI::OutlineButton("Fire!", ImVec2(-FLT_MIN, 22.0f), m_attackTimer > 0.0f)) {
                        m_attackTimer = 1.15f;
                        if (onToast) onToast("State Trigger Fired", "Transition -> Combat_Slash", 0);
                    }
                    UI::EndPropertyTable();
                }

                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                ImGui::TextColored(C::TextMuted, "Active State:");
                UI::DrawBadge(m_states[m_activeStateIdx].name.c_str(), C::Success);
            }
            ImGui::EndChild();

            ImGui::Separator();

            // Bottom: Animation Clips
            ImGui::BeginChild("##ASMClips", ImVec2(0.0f, 0.0f), false);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Animation Clips");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                const char* defaultClips[4] = { "Idle_Base", "Run_Forward_01", "Jump_Launch_02", "Sword_Slash_03" };
                for (int ci = 0; ci < 4; ++ci) {
                    bool sel = (m_selectedClipIdx == ci);
                    if (sel) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                    if (ImGui::Selectable((std::string(UI::Icons::Layers) + "  " + defaultClips[ci]).c_str(), sel)) {
                        m_selectedClipIdx = ci;
                        if (ci == 0) { m_paramSpeed = 0.0f; m_paramIsGrounded = true; }
                        else if (ci == 1) { m_paramSpeed = 3.8f; m_paramIsGrounded = true; }
                        else if (ci == 2) { m_paramIsGrounded = false; }
                        else if (ci == 3) { m_attackTimer = 1.25f; }
                    }
                    if (sel) ImGui::PopStyleColor();
                }
                if (animController) {
                    const auto& clips = animController->getClips();
                    if (!clips.empty()) {
                        ImGui::Separator();
                        for (size_t k = 0; k < clips.size(); ++k) {
                            ImGui::TextColored(C::TextSecondary, "%s  %s", UI::Icons::Play, clips[k].name.c_str());
                        }
                    }
                }
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    }

    // =========================================================================
    // 2. CENTER PANE: ANIMATION NODE GRAPH & STATE MACHINE CANVAS (Ref #12)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##ASMCanvas", ImVec2(midW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 cMin = ImGui::GetCursorScreenPos();
        ImVec2 cSz  = ImGui::GetContentRegionAvail();
        cSz.x = std::max(80.0f, cSz.x);
        cSz.y = std::max(80.0f, cSz.y);
        ImVec2 cMax(cMin.x + cSz.x, cMin.y + cSz.y);

        ImGuiIO& io = ImGui::GetIO();
        bool hov = ImGui::IsWindowHovered();

        auto w2s = [&](ImVec2 w) -> ImVec2 {
            return ImVec2(cMin.x + m_scroll.x + w.x * m_zoom, cMin.y + m_scroll.y + w.y * m_zoom);
        };

        dl->PushClipRect(cMin, cMax, true);
        dl->AddRectFilled(cMin, cMax, C::ToU32(C::BgCanvas));

        // Dot Grid
        if (m_showDotGrid) {
            float step = std::max(10.0f, 22.0f * m_zoom);
            float sx = fmodf(m_scroll.x, step); if (sx < 0.0f) sx += step;
            float sy = fmodf(m_scroll.y, step); if (sy < 0.0f) sy += step;
            ImU32 dCol = C::ToU32(C::GridDot);
            for (float x = sx; x < cSz.x; x += step)
                for (float y = sy; y < cSz.y; y += step)
                    dl->AddRectFilled(ImVec2(cMin.x + x, cMin.y + y), ImVec2(cMin.x + x + 1.5f, cMin.y + y + 1.5f), dCol);
        }

        // Pan & Zoom
        if (hov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                m_scroll.x += io.MouseDelta.x;
                m_scroll.y += io.MouseDelta.y;
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                float factor = (io.MouseWheel > 0.0f) ? 1.10f : 0.91f;
                m_zoom = std::clamp(m_zoom * factor, 0.5f, 1.8f);
            }
        }

        // Top Title Overlay
        dl->AddText(ImVec2(cMin.x + 12.0f, cMin.y + 8.0f), C::ToU32(C::TextSecondary), "Animation Node Graph & State Machine");

        // A. Draw Gold Transition Arrows + Gold Condition Pills (Ref #12!)
        for (int ti = 0; ti < static_cast<int>(m_transitions.size()); ++ti) {
            const auto& tr = m_transitions[ti];
            const auto& a  = m_states[tr.fromIdx];
            const auto& b  = m_states[tr.toIdx];

            ImVec2 p0 = w2s(ImVec2(a.pos.x + a.size.x, a.pos.y + a.size.y * 0.5f));
            ImVec2 p3 = w2s(ImVec2(b.pos.x, b.pos.y + b.size.y * 0.5f));
            float dist = std::max(36.0f * m_zoom, std::abs(p3.x - p0.x) * 0.45f);
            ImVec2 p1(p0.x + dist, p0.y);
            ImVec2 p2(p3.x - dist, p3.y);

            bool selT = (ti == m_selectedTransIdx);
            bool hotT = (tr.toIdx == m_activeStateIdx);
            ImVec4 lCol = (selT || hotT) ? C::GoldHover : C::GoldPrimary;
            if (selT || hotT) {
                dl->AddBezierCubic(p0, p1, p2, p3, C::ToU32(C::GoldGlow), 5.5f * m_zoom);
            }
            dl->AddBezierCubic(p0, p1, p2, p3, C::ToU32(lCol), 2.1f * m_zoom);

            // Arrowhead at p3
            ImVec2 arr0 = p3;
            ImVec2 arr1(p3.x - 9.0f * m_zoom, p3.y - 4.5f * m_zoom);
            ImVec2 arr2(p3.x - 9.0f * m_zoom, p3.y + 4.5f * m_zoom);
            dl->AddTriangleFilled(arr0, arr1, arr2, C::ToU32(lCol));

            // Condition Pill Label at Bezier Midpoint (Clickable!)
            if (ti > 0) {
                ImVec2 mid(0.125f * p0.x + 0.375f * p1.x + 0.375f * p2.x + 0.125f * p3.x,
                           0.125f * p0.y + 0.375f * p1.y + 0.375f * p2.y + 0.125f * p3.y - 16.0f * m_zoom);
                float fsz = std::clamp(11.0f * m_zoom, 8.0f, 15.0f);
                ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fsz, FLT_MAX, 0.0f, tr.conditionLabel.c_str());
                ImVec2 bMin(mid.x - ts.x * 0.5f - 8.0f * m_zoom, mid.y - ts.y * 0.5f - 3.0f * m_zoom);
                ImVec2 bMax(mid.x + ts.x * 0.5f + 8.0f * m_zoom, mid.y + ts.y * 0.5f + 3.0f * m_zoom);
                dl->AddRectFilled(bMin, bMax, C::ToU32(selT ? C::Hex(0x4A3A16, 0.96f) : C::Hex(0x2A2314, 0.92f)), 10.0f * m_zoom);
                dl->AddRect(bMin, bMax, C::ToU32(selT ? C::GoldHover : C::GoldPrimary), 10.0f * m_zoom, 0, selT ? 1.5f : 1.0f);
                dl->AddText(ImGui::GetFont(), fsz, ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f),
                            C::ToU32(C::TextPrimary), tr.conditionLabel.c_str());

                ImGui::PushID(1000 + ti);
                ImGui::SetCursorScreenPos(bMin);
                if (ImGui::InvisibleButton("##TransHit", ImVec2(bMax.x - bMin.x, bMax.y - bMin.y))) {
                    m_selectedTransIdx = ti;
                }
                ImGui::PopID();
            }
        }

        // B. Draw Draggable State Machine Nodes (Ref #12 Emerald Active Glow!)
        for (int si = 0; si < static_cast<int>(m_states.size()); ++si) {
            auto& st = m_states[si];
            ImVec2 nMin = w2s(st.pos);
            ImVec2 nMax = w2s(ImVec2(st.pos.x + st.size.x, st.pos.y + st.size.y));
            bool active = (si == m_activeStateIdx);
            bool sel    = (si == m_selectedStateIdx);
            float rad   = st.isEntry ? (st.size.y * 0.5f * m_zoom) : (st.isBlendSpace ? 9.0f * m_zoom : 24.0f * m_zoom);

            // Drop shadow
            dl->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f),
                              C::ToU32(C::Hex(0x000000, 0.55f)), rad);

            // Body fill
            ImVec4 bodyCol = active ? C::Hex(0x132F25, 0.96f) : C::SurfaceL2;
            dl->AddRectFilled(nMin, nMax, C::ToU32(bodyCol), rad);

            // Border + Active Emerald Glow (Ref #12!)
            if (active) {
                dl->AddRect(ImVec2(nMin.x - 4.0f, nMin.y - 4.0f), ImVec2(nMax.x + 4.0f, nMax.y + 4.0f),
                            C::ToU32(C::Hex(0x2ECC71, 0.25f)), rad + 3.0f, 0, 4.5f);
                dl->AddRect(nMin, nMax, C::ToU32(C::Success), rad, 0, 2.0f);
            } else if (sel) {
                dl->AddRect(nMin, nMax, C::ToU32(C::GoldPrimary), rad, 0, 1.5f);
            } else {
                dl->AddRect(nMin, nMax, C::ToU32(C::BorderDefault), rad, 0, 1.1f);
            }

            // Centered State Name
            ImFont* nf = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
            float fsz = std::clamp(13.0f * m_zoom, 8.5f, 18.0f);
            ImVec2 ts = nf->CalcTextSizeA(fsz, FLT_MAX, 0.0f, st.name.c_str());
            float ty = active ? (nMin.y + (nMax.y - nMin.y) * 0.36f - ts.y * 0.5f)
                              : (nMin.y + (nMax.y - nMin.y) * 0.5f - ts.y * 0.5f);
            dl->AddText(nf, fsz, ImVec2(nMin.x + ((nMax.x - nMin.x) - ts.x) * 0.5f, ty),
                        C::ToU32(C::TextPrimary), st.name.c_str());

            // Live Playback Progress Bar inside Active State Node (Ref #12!)
            if (active) {
                float pbPad = 14.0f * m_zoom;
                float pbY   = nMax.y - 12.0f * m_zoom;
                float pbW   = std::max(16.0f, (nMax.x - nMin.x) - pbPad * 2.0f);
                dl->AddRectFilled(ImVec2(nMin.x + pbPad, pbY), ImVec2(nMin.x + pbPad + pbW, pbY + 4.5f * m_zoom),
                                  C::ToU32(C::BgCanvas), 2.0f);
                dl->AddRectFilled(ImVec2(nMin.x + pbPad, pbY), ImVec2(nMin.x + pbPad + pbW * m_animPhase, pbY + 4.5f * m_zoom),
                                  C::ToU32(C::Success), 2.0f);
            }

            // Click & Drag State Node
            ImGui::PushID(2000 + si);
            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##ASMNodeHit", ImVec2(nMax.x - nMin.x, nMax.y - nMin.y));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                m_selectedStateIdx = si;
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
                st.pos.x += io.MouseDelta.x / m_zoom;
                st.pos.y += io.MouseDelta.y / m_zoom;
            }
            ImGui::PopID();
        }

        // Bottom-Right Canvas Controls (Grid | - | + | Fit — Ref #12!)
        ImGui::SetCursorScreenPos(ImVec2(cMax.x - 126.0f, cMax.y - 34.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        if (UI::OutlineButton(UI::Icons::Magnet, ImVec2(26.0f, 24.0f), m_showDotGrid)) m_showDotGrid = !m_showDotGrid;
        ImGui::SameLine();
        if (UI::SecondaryButton("-", ImVec2(24.0f, 24.0f))) m_zoom = std::clamp(m_zoom * 0.88f, 0.5f, 1.8f);
        ImGui::SameLine();
        if (UI::SecondaryButton("+", ImVec2(24.0f, 24.0f))) m_zoom = std::clamp(m_zoom * 1.12f, 0.5f, 1.8f);
        ImGui::SameLine();
        if (UI::SecondaryButton("Fit", ImVec2(34.0f, 24.0f))) { m_zoom = 1.0f; m_scroll = ImVec2(20.0f, 20.0f); }
        ImGui::PopStyleVar();

        ImGui::SetCursorScreenPos(cMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 3. RIGHT PANE: 3D CHARACTER ANIMATION PREVIEW + TRANSITION & BLEND INSPECTOR
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    ImGui::BeginChild("##ASMRight", ImVec2(rightW, bodyH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        float prevH = std::max(140.0f, bodyH * 0.48f);

        // Top: 3D Character Animation Preview Mini-Viewport (Ref #12!)
        ImGui::BeginChild("##ASMPrevCard", ImVec2(0.0f, prevH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "3D Character Preview");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::TextColored(C::TextMuted, "Preview Speed: %.1fx  |  %s", m_playSpeed, m_states[m_activeStateIdx].name.c_str());

            float vpH = std::max(60.0f, ImGui::GetContentRegionAvail().y - 36.0f);
            ImVec2 pMin = ImGui::GetCursorScreenPos();
            ImVec2 pSz(ImGui::GetContentRegionAvail().x, vpH);
            ImVec2 pMax(pMin.x + pSz.x, pMin.y + pSz.y);
            ImDrawList* dl = ImGui::GetWindowDrawList();

            dl->PushClipRect(pMin, pMax, true);
            dl->AddRectFilled(pMin, pMax, C::ToU32(C::BgCanvas), 4.0f);
            dl->AddRect(pMin, pMax, C::ToU32(C::BorderSubtle), 4.0f);

            // Animated 3D Running/Idle/Jump/Slash Skeleton Preview!
            glm::mat4 view = glm::lookAt(glm::vec3(1.8f, -2.5f, 1.25f), glm::vec3(0.0f, 0.0f, 0.92f), glm::vec3(0, 0, 1));
            glm::mat4 proj = glm::perspective(glm::radians(38.0f), pSz.x / std::max(1.0f, pSz.y), 0.1f, 30.0f);
            glm::mat4 vp   = proj * view;

            float cyc = m_animPhase * 6.283185f;
            float stride = (m_activeStateIdx == 2) ? (0.35f + m_paramSpeed * 0.05f) : ((m_activeStateIdx == 1) ? 0.04f : 0.22f);
            float hopZ   = (m_activeStateIdx == 3) ? (0.28f + 0.22f * std::abs(std::sin(cyc))) : std::abs(std::sin(cyc)) * (m_activeStateIdx == 2 ? 0.09f : 0.015f);
            float slashA = (m_activeStateIdx == 4) ? std::sin(cyc * 2.0f) * 0.75f : 0.0f;

            glm::vec3 pelvis(0.0f, 0.0f, 0.92f + hopZ);
            glm::vec3 chest(0.0f, 0.06f * stride, 1.34f + hopZ);
            glm::vec3 head(0.0f, 0.08f * stride, 1.66f + hopZ);
            glm::vec3 lHand(-0.24f,  std::sin(cyc) * stride + slashA, 1.02f + hopZ + std::abs(slashA) * 0.35f);
            glm::vec3 rHand( 0.24f, -std::sin(cyc) * stride - slashA * 0.4f, 1.02f + hopZ);
            glm::vec3 lFoot(-0.13f, -std::sin(cyc) * stride * 1.2f, 0.08f + hopZ + std::max(0.0f, -std::cos(cyc)) * stride * 0.35f);
            glm::vec3 rFoot( 0.13f,  std::sin(cyc) * stride * 1.2f, 0.08f + hopZ + std::max(0.0f,  std::cos(cyc)) * stride * 0.35f);

            // Floor cross
            ImVec2 f0, f1;
            if (ProjAnim3D({ -1.1f, 0, 0 }, vp, pMin, pSz, f0) && ProjAnim3D({ 1.1f, 0, 0 }, vp, pMin, pSz, f1))
                dl->AddLine(f0, f1, C::ToU32(C::BorderDefault), 1.0f);
            if (ProjAnim3D({ 0, -1.1f, 0 }, vp, pMin, pSz, f0) && ProjAnim3D({ 0, 1.1f, 0 }, vp, pMin, pSz, f1))
                dl->AddLine(f0, f1, C::ToU32(C::BorderDefault), 1.0f);

            auto limb = [&](const glm::vec3& a, const glm::vec3& b, float w, const ImVec4& col) {
                ImVec2 sa, sb;
                if (ProjAnim3D(a, vp, pMin, pSz, sa) && ProjAnim3D(b, vp, pMin, pSz, sb)) {
                    dl->AddLine(sa, sb, C::ToU32(C::Hex(0xD4AF37, 0.22f)), w + 4.0f);
                    dl->AddLine(sa, sb, C::ToU32(col), w);
                }
            };
            limb(pelvis, chest, 5.0f, C::GoldPrimary);
            limb(chest, head,   3.5f, C::GoldHover);
            limb(chest, lHand,  3.2f, m_activeStateIdx == 4 ? C::Success : C::GoldPrimary);
            limb(chest, rHand,  3.2f, C::GoldPrimary);
            limb(pelvis, lFoot, 3.8f, C::GoldHover);
            limb(pelvis, rFoot, 3.8f, C::GoldPrimary);
            ImVec2 hp;
            if (ProjAnim3D(head, vp, pMin, pSz, hp)) {
                dl->AddCircleFilled(hp, 8.0f, C::ToU32(C::SurfaceL2), 16);
                dl->AddCircle(hp, 8.0f, C::ToU32(C::GoldHover), 16, 1.5f);
            }

            dl->PopClipRect();
            ImGui::Dummy(ImVec2(pSz.x, vpH + 4.0f));

            // Mini Transport Row
            float cx = (ImGui::GetContentRegionAvail().x - 94.0f) * 0.5f;
            if (cx > 0.0f) ImGui::SetCursorPosX(ImGui::GetCursorPosX() + cx);
            if (UI::SecondaryButton(UI::Icons::StepPrev, ImVec2(28.0f, 22.0f))) m_animPhase = std::max(0.0f, m_animPhase - 0.05f);
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::PrimaryButton(m_isPlaying ? UI::Icons::Pause : UI::Icons::Play, ImVec2(30.0f, 22.0f))) m_isPlaying = !m_isPlaying;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton(UI::Icons::StepNext, ImVec2(28.0f, 22.0f))) m_animPhase = fmodf(m_animPhase + 0.05f, 1.0f);
        }
        ImGui::EndChild();

        ImGui::Dummy(ImVec2(0.0f, 4.0f));

        // Bottom: Transition & Blend Inspector with 3 Visual Blend Curves (Ref #12!)
        ImGui::BeginChild("##ASMBlendCard", ImVec2(0.0f, 0.0f), true);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Transition & Blend Inspector");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            auto& tr = m_transitions[std::clamp(m_selectedTransIdx, 0, static_cast<int>(m_transitions.size()) - 1)];
            ImGui::TextColored(C::GoldHover, "%s -> %s",
                m_states[tr.fromIdx].name.c_str(), m_states[tr.toIdx].name.c_str());
            ImGui::Dummy(ImVec2(0.0f, 3.0f));

            if (UI::BeginPropertyTable("##ASMBlendTbl1")) {
                UI::PropertyRow("Blend Time");
                UI::GoldSliderFloat("ASMBT", &tr.blendTime, 0.05f, 1.50f, "%.2f s");
                UI::EndPropertyTable();
            }

            // 3 Visual Interactive Blend Curve Cards side-by-side (Ref #12 Signature!)
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            float cardW = std::max(44.0f, (ImGui::GetContentRegionAvail().x - 10.0f) / 3.0f);
            for (int c = 0; c < 3; ++c) {
                if (c > 0) ImGui::SameLine(0.0f, 5.0f);
                bool clicked = false;
                char cid[24];
                snprintf(cid, sizeof(cid), "BC_%d", c);
                DrawBlendCurveCard(cid, c, tr.curveType == c, cardW, 42.0f, clicked);
                if (clicked) tr.curveType = c;
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            if (UI::BeginPropertyTable("##ASMBlendTbl2")) {
                const char* cNames[] = { "Ease Out", "Ease In/Out", "Linear" };
                UI::PropertyRow("Blend Curve");
                ImGui::Combo("##ASMCrv", &tr.curveType, cNames, 3);

                UI::PropertyRow("Play Speed");
                UI::GoldSliderFloat("ASMPS", &m_playSpeed, 0.1f, 3.0f, "%.1fx");
                UI::EndPropertyTable();
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // =========================================================================
    // 4. BOTTOM PLAYBACK SCRUB BAR (Ref #12)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##ASMBotBar", ImVec2(totalW, bottomBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        ImVec2 bMin = ImGui::GetWindowPos();
        bdl->AddLine(bMin, ImVec2(bMin.x + totalW, bMin.y), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
        if (UI::PrimaryButton(m_isPlaying ? UI::Icons::Pause : UI::Icons::Play, ImVec2(28.0f, 23.0f))) m_isPlaying = !m_isPlaying;
        ImGui::SameLine(0.0f, 4.0f);
        if (UI::SecondaryButton(UI::Icons::Stop, ImVec2(26.0f, 23.0f))) { m_isPlaying = false; m_animPhase = 0.0f; }
        ImGui::SameLine(0.0f, 4.0f);
        if (UI::OutlineButton(UI::Icons::Refresh, ImVec2(26.0f, 23.0f), m_loopPlayback)) m_loopPlayback = !m_loopPlayback;

        ImGui::SameLine(0.0f, 10.0f);
        int curFrame = static_cast<int>(std::round(m_animPhase * static_cast<float>(m_totalFrames)));
        ImGui::TextColored(C::GoldHover, "Frame: %03d / %d", curFrame, m_totalFrames);

        ImGui::SameLine(0.0f, 12.0f);
        float scrubW = std::max(80.0f, totalW - ImGui::GetCursorPosX() - 78.0f);
        ImGui::SetNextItemWidth(scrubW);
        UI::GoldSliderFloat("ASMScrub", &m_animPhase, 0.0f, 1.0f, "");

        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(C::TextMuted, "30 FPS");
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
