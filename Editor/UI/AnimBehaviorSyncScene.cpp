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

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

namespace {

bool ProjSync3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    return true;
}

void DrawDiamondKey(ImDrawList* dl, const ImVec2& c, float r, ImU32 fill, ImU32 border) {
    ImVec2 pts[4] = {
        ImVec2(c.x, c.y - r), ImVec2(c.x + r, c.y),
        ImVec2(c.x, c.y + r), ImVec2(c.x - r, c.y)
    };
    dl->AddConvexPolyFilled(pts, 4, fill);
    dl->AddPolyline(pts, 4, border, ImDrawFlags_Closed, 1.0f);
}

void DrawBTArrowDown(ImDrawList* dl, const ImVec2& a, const ImVec2& b, const ImVec4& col) {
    float midY = (a.y + b.y) * 0.5f;
    ImVec2 cp1(a.x, midY), cp2(b.x, midY);
    dl->AddBezierCubic(a, cp1, cp2, b, C::ToU32(col), 1.8f);
    dl->AddTriangleFilled(b, ImVec2(b.x - 4.0f, b.y - 7.0f), ImVec2(b.x + 4.0f, b.y - 7.0f), C::ToU32(col));
}

} // anonymous namespace

void AnimBehaviorSyncScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (!pOpen || !*pOpen) return;
    (void)gameObjects;
    (void)selectedObjectIndex;
    (void)onToast;

    float dt = std::clamp(deltaTime, 0.001f, 0.05f);
    if (m_isPlaying && !m_draggingPlayhead) {
        m_currentFrame += dt * m_fps;
        if (m_currentFrame > m_totalFrames) {
            m_currentFrame = m_loop ? fmodf(m_currentFrame, m_totalFrames) : m_totalFrames;
        }
    }

    const bool attackActive   = (m_currentFrame >= 0.0f && m_currentFrame < 90.0f);
    const bool trailActive    = (m_currentFrame >= 36.0f && m_currentFrame <= 89.0f) && m_trackVisible[2];
    const bool hitboxActive   = (m_currentFrame >= 32.0f && m_currentFrame <= 58.0f);
    const float slashProgress = std::clamp((m_currentFrame - 20.0f) / 68.0f, 0.0f, 1.0f);

    // Inspect live NAI agent name if available
    auto& nai = Cogent::AI::NAIManager::Get();
    std::string btOwnerName = "Warrior_AI";
    if (!nai.GetAgentTrees().empty()) {
        btOwnerName = nai.GetAgentTrees().begin()->second.actorName;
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
    const float topH    = std::max(140.0f, totalH * 0.62f);
    const float botH    = std::max(120.0f, totalH - topH);
    const float topLeftW  = std::max(160.0f, totalW * 0.50f);
    const float topRightW = std::max(160.0f, totalW - topLeftW);

    // =========================================================================
    // 1. TOP-LEFT: 3D ANIMATION VIEWPORT (Warrior Sword Slash + Gold Trail — Ref #13)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##SyncVP3D", ImVec2(topLeftW, topH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Mini Viewport Header Bar
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncVPHdr", ImVec2(0.0f, 26.0f), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "3D Animation Viewport");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::PushItemWidth(104.0f);
            const char* shOpts[] = { "Lit PBR", "Gold Skeleton", "Wireframe" };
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
            C::ToU32(C::Hex(0x12151C)), C::ToU32(C::Hex(0x12151C)),
            C::ToU32(C::BgCanvas), C::ToU32(C::BgCanvas));

        bool hov = ImGui::IsWindowHovered();
        ImGuiIO& io = ImGui::GetIO();
        if (hov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg  += io.MouseDelta.x * 0.42f;
                m_camPitchDeg = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.32f, -20.0f, 65.0f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance - io.MouseWheel * 0.25f, 1.8f, 8.5f);
            }
        }

        float yawR = glm::radians(m_camYawDeg);
        float pitR = glm::radians(m_camPitchDeg);
        glm::vec3 target(0.0f, 0.0f, 0.92f);
        glm::vec3 camPos = target + glm::vec3(
            std::cos(pitR) * std::sin(yawR) * m_camDistance,
            -std::cos(pitR) * std::cos(yawR) * m_camDistance,
            std::sin(pitR) * m_camDistance
        );
        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0, 0, 1));
        glm::mat4 proj = glm::perspective(glm::radians(40.0f), vSz.x / std::max(1.0f, vSz.y), 0.1f, 50.0f);
        glm::mat4 vp   = proj * view;

        // 3D Floor Grid
        for (int g = -5; g <= 5; ++g) {
            float fg = static_cast<float>(g) * 0.55f;
            ImVec2 a, b, c, d;
            if (ProjSync3D({ fg, -2.75f, 0.0f }, vp, vMin, vSz, a) && ProjSync3D({ fg, 2.75f, 0.0f }, vp, vMin, vSz, b))
                dl->AddLine(a, b, C::ToU32(C::BorderSubtle), 1.0f);
            if (ProjSync3D({ -2.75f, fg, 0.0f }, vp, vMin, vSz, c) && ProjSync3D({ 2.75f, fg, 0.0f }, vp, vMin, vSz, d))
                dl->AddLine(c, d, C::ToU32(C::BorderSubtle), 1.0f);
        }

        // Frame-Synchronized Warrior Combat Slash Pose (0..120)
        float twist   = std::sin(slashProgress * 3.1415926f) * 1.15f - 0.45f;
        float rootAdv = m_trackVisible[0] ? (slashProgress * 0.35f) : 0.0f;
        float spineRot = m_trackVisible[1] ? twist : 0.0f;

        glm::vec3 pelvis(rootAdv * 0.25f, 0.0f, 0.88f);
        glm::vec3 chest(rootAdv * 0.35f, 0.08f, 1.32f);
        glm::vec3 head(rootAdv * 0.38f, 0.12f, 1.62f);
        glm::vec3 lFoot(-0.34f + rootAdv * 0.1f, -0.18f, 0.05f);
        glm::vec3 rFoot( 0.38f + rootAdv * 0.3f,  0.22f, 0.05f);
        glm::vec3 lKnee(-0.22f + rootAdv * 0.1f, -0.06f, 0.48f);
        glm::vec3 rKnee( 0.24f + rootAdv * 0.25f, 0.14f, 0.48f);

        float armAngle = -1.65f + slashProgress * 3.25f;
        glm::vec3 rShoulder = chest + glm::vec3(std::cos(spineRot) * 0.22f, std::sin(spineRot) * 0.22f, -0.04f);
        glm::vec3 lShoulder = chest - glm::vec3(std::cos(spineRot) * 0.22f, std::sin(spineRot) * 0.22f,  0.04f);
        glm::vec3 rHand = rShoulder + glm::vec3(std::cos(armAngle) * 0.62f, std::sin(armAngle) * 0.62f, 0.12f * std::sin(armAngle));
        glm::vec3 lHand = lShoulder + glm::vec3(0.18f, 0.26f, -0.18f);
        glm::vec3 swordTip = rHand + glm::vec3(std::cos(armAngle) * 1.18f, std::sin(armAngle) * 1.18f, 0.08f * std::cos(armAngle));

        // Sweeping Luminous Metallic Gold Sword Trail Arc (Ref #13 Signature!)
        if (trailActive) {
            constexpr int ARC_STEPS = 28;
            ImVec2 prevTip, prevBase;
            bool hp = false;
            float startA = std::max(-1.65f, armAngle - 2.15f);
            for (int k = 0; k <= ARC_STEPS; ++k) {
                float u = static_cast<float>(k) / static_cast<float>(ARC_STEPS);
                float a = startA + u * (armAngle - startA);
                glm::vec3 bPt = rShoulder + glm::vec3(std::cos(a) * 0.68f, std::sin(a) * 0.68f, 0.10f * std::sin(a));
                glm::vec3 tPt = bPt + glm::vec3(std::cos(a) * 1.22f, std::sin(a) * 1.22f, 0.08f * std::cos(a));
                ImVec2 st, sb;
                if (ProjSync3D(tPt, vp, vMin, vSz, st) && ProjSync3D(bPt, vp, vMin, vSz, sb)) {
                    if (hp) {
                        ImVec4 ribbon = hitboxActive ? C::Hex(0xE5C76B, u * 0.34f) : C::Hex(0xD4AF37, u * 0.22f);
                        ImVec4 rim    = hitboxActive ? C::Hex(0xF0F2F5, u * 0.85f) : C::Hex(0xE5C76B, u * 0.72f);
                        dl->AddQuadFilled(prevBase, sb, st, prevTip, C::ToU32(ribbon));
                        dl->AddLine(prevTip, st, C::ToU32(rim), 2.2f);
                    }
                    prevTip = st; prevBase = sb; hp = true;
                } else hp = false;
            }
        }

        // Warrior Silhouette + Armor Limbs
        auto drawLimb = [&](const glm::vec3& a, const glm::vec3& b, float w) {
            ImVec2 sa, sb;
            if (ProjSync3D(a, vp, vMin, vSz, sa) && ProjSync3D(b, vp, vMin, vSz, sb)) {
                if (m_shadingMode == 0) {
                    dl->AddLine(sa, sb, C::ToU32(C::Hex(0x303642)), w + 4.0f);
                    dl->AddLine(sa, sb, C::ToU32(C::Hex(0x6D7584)), w * 0.55f);
                } else if (m_shadingMode == 1) {
                    dl->AddLine(sa, sb, C::ToU32(C::GoldPrimary), w);
                } else {
                    dl->AddLine(sa, sb, C::ToU32(C::InfoCyan), 1.6f);
                }
            }
        };
        drawLimb(pelvis, chest, 8.0f);
        drawLimb(chest, head, 4.5f);
        drawLimb(pelvis, lKnee, 5.5f); drawLimb(lKnee, lFoot, 4.5f);
        drawLimb(pelvis, rKnee, 5.5f); drawLimb(rKnee, rFoot, 4.5f);
        drawLimb(chest, lShoulder, 5.0f); drawLimb(lShoulder, lHand, 4.2f);
        drawLimb(chest, rShoulder, 5.0f); drawLimb(rShoulder, rHand, 4.2f);

        // Head helmet
        ImVec2 hp;
        if (ProjSync3D(head, vp, vMin, vSz, hp)) {
            dl->AddCircleFilled(hp, 10.5f, C::ToU32(m_shadingMode == 1 ? C::GoldPrimary : C::SurfaceL2), 18);
            dl->AddCircle(hp, 10.5f, C::ToU32(C::GoldHover), 18, 1.3f);
        }

        // Glowing Metallic Gold Sword Blade
        ImVec2 sh, st;
        if (ProjSync3D(rHand, vp, vMin, vSz, sh) && ProjSync3D(swordTip, vp, vMin, vSz, st)) {
            dl->AddLine(sh, st, C::ToU32(hitboxActive ? C::Hex(0x2ECC71, 0.35f) : C::GoldGlow), 9.0f);
            dl->AddLine(sh, st, C::ToU32(C::GoldHover), 3.4f);
            dl->AddLine(sh, st, C::ToU32(C::TextPrimary), 1.2f);
        }

        // Top-Left HUD
        float liveFps = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 60.0f;
        char fBuf[64];
        snprintf(fBuf, sizeof(fBuf), "%.0f FPS  |  Frame: %03d", liveFps, static_cast<int>(std::round(m_currentFrame)));
        dl->AddText(ImVec2(vMin.x + 10.0f, vMin.y + 8.0f),  C::ToU32(C::TextSecondary), fBuf);
        dl->AddText(ImVec2(vMin.x + 10.0f, vMin.y + 24.0f), C::ToU32(hitboxActive ? C::Success : C::TextMuted),
                    hitboxActive ? "HITBOX: ACTIVE" : "Local Axis (Z-Up)");

        // Bottom-Left 3D Axis Compass
        ImVec2 cOrig(vMin.x + 30.0f, vMax.y - 28.0f);
        auto drawAxis = [&](const glm::vec3& dir, const ImVec4& col, const char* lbl) {
            glm::vec3 d = glm::mat3(view) * dir;
            ImVec2 tip(cOrig.x + d.x * 18.0f, cOrig.y - d.y * 18.0f);
            dl->AddLine(cOrig, tip, C::ToU32(col), 1.6f);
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
    // 2. TOP-RIGHT: BEHAVIOR TREE LIVE SYNC (Emerald SYNCED Node + Minimap — Ref #13)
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
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::GoldHover, "Behavior Tree: %s", btOwnerName.c_str());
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

        // Dot Grid
        for (float x = 14.0f; x < bSz.x; x += 22.0f)
            for (float y = 14.0f; y < bSz.y; y += 22.0f)
                dl->AddRectFilled(ImVec2(bMin.x + x, bMin.y + y), ImVec2(bMin.x + x + 1.5f, bMin.y + y + 1.5f), C::ToU32(C::GridDot));

        // Responsive Centered 4-Node Combat Behavior Tree Layout (Ref #13!)
        float cx = bMin.x + bSz.x * 0.48f;
        float nodeW = std::clamp(bSz.x * 0.28f, 118.0f, 168.0f);
        float nodeH = 44.0f;
        float y1 = bMin.y + bSz.y * 0.14f;
        float y2 = bMin.y + bSz.y * 0.40f;
        float y3 = bMin.y + bSz.y * 0.68f;
        float xL = cx - nodeW * 0.68f;
        float xR = cx + nodeW * 0.68f;

        ImVec2 selMin(cx - nodeW * 0.5f, y1), selMax(cx + nodeW * 0.5f, y1 + nodeH);
        ImVec2 incMin(cx - nodeW * 0.5f, y2), incMax(cx + nodeW * 0.5f, y2 + nodeH);
        ImVec2 atkMin(xL - nodeW * 0.5f, y3), atkMax(xL + nodeW * 0.5f, y3 + nodeH);
        ImVec2 cdMin (xR - nodeW * 0.5f, y3), cdMax (xR + nodeW * 0.5f, y3 + nodeH);

        // Edges
        DrawBTArrowDown(dl, ImVec2(cx, selMax.y), ImVec2(cx, incMin.y), C::TextSecondary);
        DrawBTArrowDown(dl, ImVec2(cx, incMax.y), ImVec2(xL, atkMin.y), attackActive ? C::Success : C::BorderDefault);
        DrawBTArrowDown(dl, ImVec2(cx, incMax.y), ImVec2(xR, cdMin.y),  !attackActive ? C::Warning : C::BorderDefault);

        auto drawBTBox = [&](const ImVec2& p0, const ImVec2& p1, const char* title, const char* badge,
                             const ImVec4& fill, const ImVec4& bdr, bool glow) {
            if (glow) {
                dl->AddRect(ImVec2(p0.x - 3.0f, p0.y - 3.0f), ImVec2(p1.x + 3.0f, p1.y + 3.0f),
                            C::ToU32(ImVec4(bdr.x, bdr.y, bdr.z, 0.28f)), 9.0f, 0, 4.0f);
            }
            dl->AddRectFilled(p0, p1, C::ToU32(fill), 6.0f);
            dl->AddRect(p0, p1, C::ToU32(bdr), 6.0f, 0, glow ? 2.0f : 1.1f);

            ImFont* f = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
            ImVec2 ts = f->CalcTextSizeA(13.0f, FLT_MAX, 0.0f, title);
            dl->AddText(f, 13.0f, ImVec2(p0.x + ((p1.x - p0.x) - ts.x) * 0.5f, p0.y + ((p1.y - p0.y) - ts.y) * 0.5f),
                        C::ToU32(C::TextPrimary), title);

            if (badge && badge[0]) {
                ImVec2 bs = f->CalcTextSizeA(10.0f, FLT_MAX, 0.0f, badge);
                ImVec2 bp1(p1.x, p0.y + 2.0f);
                ImVec2 bp0(bp1.x - bs.x - 10.0f, p0.y - bs.y - 4.0f);
                dl->AddRectFilled(bp0, bp1, C::ToU32(bdr), 3.0f);
                dl->AddText(f, 10.0f, ImVec2(bp0.x + 5.0f, bp0.y + 1.0f), C::ToU32(C::TextOnGold), badge);
            }
        };

        drawBTBox(selMin, selMax, "Selector",       nullptr,  C::SurfaceL2, C::BorderDefault, false);
        drawBTBox(incMin, incMax, "InCombat",       nullptr,  C::SurfaceL2, C::TextSecondary, false);
        drawBTBox(atkMin, atkMax, "PlayAttackAnim", attackActive ? "SYNCED" : nullptr,
                  attackActive ? C::Hex(0x143D2E, 0.96f) : C::SurfaceL2,
                  attackActive ? C::Success : C::BorderDefault, attackActive);
        drawBTBox(cdMin,  cdMax,  "Cooldown",       !attackActive ? "ACTIVE" : nullptr,
                  !attackActive ? C::Hex(0x453512, 0.96f) : C::Hex(0x2F2510, 0.86f),
                  !attackActive ? C::Warning : C::GoldPrimary, !attackActive);

        // Bottom-Right Minimap (Ref #13!)
        if (bSz.x > 260.0f && bSz.y > 160.0f) {
            float mmW = 112.0f, mmH = 72.0f;
            ImVec2 mMin(bMax.x - mmW - 10.0f, bMax.y - mmH - 10.0f);
            ImVec2 mMax(mMin.x + mmW, mMin.y + mmH);
            dl->AddRectFilled(mMin, mMax, C::ToU32(C::Hex(0x14171D, 0.92f)), 5.0f);
            dl->AddRect(mMin, mMax, C::ToU32(C::BorderDefault), 5.0f);

            float mx = mMin.x + mmW * 0.5f;
            dl->AddRectFilled(ImVec2(mx - 14, mMin.y + 10), ImVec2(mx + 14, mMin.y + 20), C::ToU32(C::BorderDefault), 2.0f);
            dl->AddRectFilled(ImVec2(mx - 14, mMin.y + 28), ImVec2(mx + 14, mMin.y + 38), C::ToU32(C::TextSecondary), 2.0f);
            dl->AddRectFilled(ImVec2(mx - 36, mMin.y + 48), ImVec2(mx - 6,  mMin.y + 58), C::ToU32(attackActive ? C::Success : C::SurfaceL2), 2.0f);
            dl->AddRectFilled(ImVec2(mx + 6,  mMin.y + 48), ImVec2(mx + 36, mMin.y + 58), C::ToU32(!attackActive ? C::Warning : C::GoldPrimary), 2.0f);
        }

        ImGui::SetCursorScreenPos(bMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 3. BOTTOM FULL-WIDTH: ANIMATION & EVENT KEYFRAME TIMELINE (Ref #13)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##SyncTimelinePanel", ImVec2(totalW, botH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const float tlHdrH = 30.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##SyncTLBar", ImVec2(0.0f, tlHdrH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImGui::SetCursorPos(ImVec2(10.0f, 4.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Animation & Event Timeline");
            if (Theme::GetFonts().semibold) ImGui::PopFont();

            ImGui::SameLine(0.0f, 14.0f);
            if (UI::PrimaryButton(m_isPlaying ? UI::Icons::Pause : UI::Icons::Play, ImVec2(26.0f, 21.0f))) m_isPlaying = !m_isPlaying;
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton(UI::Icons::StepPrev, ImVec2(24.0f, 21.0f))) { m_isPlaying = false; m_currentFrame = std::max(0.0f, m_currentFrame - 1.0f); }
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::SecondaryButton(UI::Icons::StepNext, ImVec2(24.0f, 21.0f))) { m_isPlaying = false; m_currentFrame = std::min(m_totalFrames, m_currentFrame + 1.0f); }
            ImGui::SameLine(0.0f, 4.0f);
            if (UI::OutlineButton(UI::Icons::Refresh, ImVec2(24.0f, 21.0f), m_loop)) m_loop = !m_loop;

            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::GoldHover, "Frame: %03d / %.0f", static_cast<int>(std::round(m_currentFrame)), m_totalFrames);

            float zoomW = 110.0f;
            float rx = totalW - zoomW - 60.0f;
            if (rx > ImGui::GetCursorPosX() + 14.0f) {
                ImGui::SameLine(rx);
                ImGui::TextColored(C::TextMuted, "Zoom");
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::PushItemWidth(zoomW);
                UI::GoldSliderFloat("SyncZm", &m_timelineZoom, 0.7f, 2.0f, "%.1fx");
                ImGui::PopItemWidth();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const float tlBodyH = std::max(60.0f, botH - tlHdrH);
        const float trLeftW = std::clamp(totalW * 0.18f, 154.0f, 210.0f);
        const float trRightW = std::max(100.0f, totalW - trLeftW);
        const float rulerH  = 22.0f;
        const float rowH    = std::max(22.0f, (tlBodyH - rulerH - 6.0f) / 5.0f);

        const char* trackNames[5] = { "Root_Motion", "Spine_Rot", "Weapon_Trail", "Anim_Notify_Event", "Events" };
        const char* trackIcons[5] = { UI::Icons::Move, UI::Icons::Rotate, UI::Icons::Sparkle, UI::Icons::Warning, UI::Icons::Pin };

        // Left Track Headers
        ImGui::BeginChild("##SyncTracksL", ImVec2(trLeftW, tlBodyH), true, ImGuiWindowFlags_NoScrollbar);
        {
            ImGui::Dummy(ImVec2(0.0f, rulerH - 2.0f));
            ImGui::Separator();
            for (int ti = 0; ti < 5; ++ti) {
                ImGui::PushID(ti);
                ImVec2 rMin = ImGui::GetCursorScreenPos();
                ImVec2 rMax(rMin.x + trLeftW, rMin.y + rowH);
                ImDrawList* ldl = ImGui::GetWindowDrawList();
                if (ti == m_selectedTrackIdx) {
                    ldl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle));
                    ldl->AddRectFilled(rMin, ImVec2(rMin.x + 2.5f, rMax.y), C::ToU32(C::GoldPrimary));
                }
                ImGui::SetCursorScreenPos(ImVec2(rMin.x + 8.0f, rMin.y + 3.0f));
                ImGui::TextColored(ti == 2 ? C::GoldHover : (ti == 3 ? C::Danger : C::TextSecondary), "%s", trackIcons[ti]);
                ImGui::SameLine(0.0f, 6.0f);
                if (ImGui::Selectable(trackNames[ti], ti == m_selectedTrackIdx, 0, ImVec2(trLeftW - 58.0f, rowH - 4.0f))) {
                    m_selectedTrackIdx = ti;
                }
                ImGui::SetCursorScreenPos(ImVec2(rMax.x - 28.0f, rMin.y + 2.0f));
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                ImGui::PushStyleColor(ImGuiCol_Text, m_trackVisible[ti] ? C::TextSecondary : C::TextMuted);
                if (ImGui::Button(UI::Icons::Eye, ImVec2(20.0f, 18.0f))) m_trackVisible[ti] = !m_trackVisible[ti];
                ImGui::PopStyleColor(3);
                ImGui::SetCursorScreenPos(ImVec2(rMin.x, rMax.y));
                ImGui::Dummy(ImVec2(1.0f, 0.0f));
                ImGui::PopID();
            }
        }
        ImGui::EndChild();

        ImGui::SameLine(0.0f, 0.0f);

        // Right Keyframe & Event Timeline Grid
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::BeginChild("##SyncTracksR", ImVec2(trRightW, tlBodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 tMin = ImGui::GetCursorScreenPos();
            ImVec2 tSz  = ImGui::GetContentRegionAvail();
            tSz.x = std::max(80.0f, tSz.x);
            tSz.y = std::max(60.0f, tSz.y);
            ImVec2 tMax(tMin.x + tSz.x, tMin.y + tSz.y);

            const float padL = 12.0f, padR = 16.0f;
            const float usableW = std::max(40.0f, (tSz.x - padL - padR) * m_timelineZoom);
            auto f2x = [&](float f) -> float {
                return tMin.x + padL + (std::clamp(f, 0.0f, m_totalFrames) / m_totalFrames) * usableW;
            };
            auto x2f = [&](float x) -> float {
                return std::clamp(((x - (tMin.x + padL)) / usableW) * m_totalFrames, 0.0f, m_totalFrames);
            };

            dl->PushClipRect(tMin, tMax, true);
            dl->AddRectFilled(tMin, tMax, C::ToU32(C::BgCanvas));

            // Frame Ruler
            ImVec2 rMax(tMax.x, tMin.y + rulerH);
            dl->AddRectFilled(tMin, rMax, C::ToU32(C::SurfaceL1));
            dl->AddLine(ImVec2(tMin.x, rMax.y), ImVec2(tMax.x, rMax.y), C::ToU32(C::BorderDefault), 1.0f);

            for (int f = 0; f <= static_cast<int>(m_totalFrames); f += 10) {
                float x = f2x(static_cast<float>(f));
                dl->AddLine(ImVec2(x, rMax.y - 7.0f), ImVec2(x, rMax.y), C::ToU32(C::TextMuted), 1.0f);
                dl->AddLine(ImVec2(x, rMax.y), ImVec2(x, tMax.y), C::ToU32(C::BorderSubtle), 1.0f);
                char fl[12]; snprintf(fl, sizeof(fl), "%d", f);
                dl->AddText(ImVec2(x + 3.0f, tMin.y + 3.0f), C::ToU32(C::TextSecondary), fl);
            }

            // Ruler Scrubbing
            ImVec2 mp = ImGui::GetMousePos();
            bool hovTL = ImGui::IsWindowHovered();
            if (hovTL && mp.y >= tMin.y && mp.y <= rMax.y && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                m_draggingPlayhead = true;
                m_isPlaying = false;
            }
            if (m_draggingPlayhead) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) m_currentFrame = x2f(mp.x);
                else m_draggingPlayhead = false;
            }

            // Track Lanes
            for (int ti = 0; ti < 5; ++ti) {
                float y0 = rMax.y + static_cast<float>(ti) * rowH;
                float y1 = y0 + rowH;
                float cy = (y0 + y1) * 0.5f;
                if (ti % 2 == 1) dl->AddRectFilled(ImVec2(tMin.x, y0), ImVec2(tMax.x, y1), C::ToU32(C::SurfaceL1));
                dl->AddLine(ImVec2(tMin.x, y1), ImVec2(tMax.x, y1), C::ToU32(C::BorderSubtle), 1.0f);

                if (ti == 0 && m_trackVisible[0]) {
                    // Root_Motion: Gold Diamond Keyframes
                    for (int f = 0; f <= 90; f += 10) {
                        DrawDiamondKey(dl, ImVec2(f2x(static_cast<float>(f)), cy), 4.5f, C::ToU32(C::GoldPrimary), C::ToU32(C::BgCanvas));
                    }
                } else if (ti == 1 && m_trackVisible[1]) {
                    // Spine_Rot: Cyan Duration Bar 20..90
                    ImVec2 b0(f2x(20.0f), y0 + 4.0f), b1(f2x(90.0f), y1 - 4.0f);
                    dl->AddRectFilled(b0, b1, C::ToU32(C::Hex(0x165F6B, 0.72f)), 3.0f);
                    dl->AddRect(b0, b1, C::ToU32(C::InfoCyan), 3.0f);
                } else if (ti == 2 && m_trackVisible[2]) {
                    // Weapon_Trail: Gold Duration Bar 36..89
                    ImVec2 b0(f2x(36.0f), y0 + 4.0f), b1(f2x(89.0f), y1 - 4.0f);
                    dl->AddRectFilled(b0, b1, C::ToU32(C::Hex(0x8C6B1A, 0.70f)), 3.0f);
                    dl->AddRect(b0, b1, C::ToU32(C::GoldPrimary), 3.0f);
                } else if (ti == 3 && m_trackVisible[3]) {
                    // Anim_Notify_Event: Diamonds
                    const float nFrames[3] = { 0.0f, 45.0f, 90.0f };
                    for (float nf : nFrames) {
                        DrawDiamondKey(dl, ImVec2(f2x(nf), cy), 4.5f, C::ToU32(C::GoldHover), C::ToU32(C::BgCanvas));
                    }
                } else if (ti == 4 && m_trackVisible[4]) {
                    // Events Track: Clickable Event Markers (SFX_Swing / Hitbox_On / Hitbox_VFX — Ref #13!)
                    struct EvDef { float frame; const char* name; ImVec4 col; };
                    const EvDef evs[4] = {
                        { 20.0f, "SFX_Swing",  C::Danger   },
                        { 32.0f, "Hitbox_On",  C::InfoCyan },
                        { 45.0f, "Hitbox_On",  C::Success  },
                        { 58.0f, "Hitbox_VFX", C::Success  }
                    };
                    for (int ei = 0; ei < 4; ++ei) {
                        float ex = f2x(evs[ei].frame);
                        ImVec2 ts = ImGui::CalcTextSize(evs[ei].name);
                        ImVec2 m0(ex, y0 + 3.0f), m1(ex + ts.x + 12.0f, y1 - 3.0f);
                        dl->AddRectFilled(m0, m1, C::ToU32(C::SurfaceL2), 3.0f);
                        dl->AddRectFilled(m0, ImVec2(m0.x + 3.5f, m1.y), C::ToU32(evs[ei].col), 2.0f);
                        dl->AddRect(m0, m1, C::ToU32(C::BorderDefault), 3.0f);
                        dl->AddText(ImVec2(m0.x + 7.0f, cy - ts.y * 0.5f), C::ToU32(C::TextPrimary), evs[ei].name);

                        ImGui::PushID(400 + ei);
                        ImGui::SetCursorScreenPos(m0);
                        if (ImGui::InvisibleButton("##EvHit", ImVec2(m1.x - m0.x, m1.y - m0.y))) {
                            m_currentFrame = evs[ei].frame;
                            m_isPlaying = false;
                        }
                        ImGui::PopID();
                    }
                }
            }

            // Glowing Vertical Metallic Gold Playhead (Ref #13!)
            float phX = f2x(m_currentFrame);
            dl->AddLine(ImVec2(phX, tMin.y + 8.0f), ImVec2(phX, tMax.y), C::ToU32(C::Hex(0xD4AF37, 0.28f)), 6.0f);
            dl->AddLine(ImVec2(phX, tMin.y + 8.0f), ImVec2(phX, tMax.y), C::ToU32(C::GoldHover), 1.8f);
            dl->AddRectFilled(ImVec2(phX - 5.0f, tMin.y + 2.0f), ImVec2(phX + 5.0f, tMin.y + 16.0f), C::ToU32(C::GoldHover), 2.0f);

            ImGui::SetCursorScreenPos(tMin);
            ImGui::Dummy(ImVec2(1.0f, 1.0f));
            dl->PopClipRect();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
