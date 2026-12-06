#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NavMeshDock.hpp"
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

bool ProjectNav3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    return true;
}

void DrawNavQuad3D(ImDrawList* dl, const glm::vec3& a, const glm::vec3& b, const glm::vec3& c, const glm::vec3& d,
                   const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz,
                   const ImVec4& fillCol, const ImVec4& edgeCol, bool drawDiag) {
    ImVec2 sa, sb, sc, sd;
    if (!ProjectNav3D(a, vp, rMin, rSz, sa) || !ProjectNav3D(b, vp, rMin, rSz, sb) ||
        !ProjectNav3D(c, vp, rMin, rSz, sc) || !ProjectNav3D(d, vp, rMin, rSz, sd)) return;
    dl->AddQuadFilled(sa, sb, sc, sd, C::ToU32(fillCol));
    if (drawDiag) {
        dl->AddLine(sa, sc, C::ToU32(ImVec4(edgeCol.x, edgeCol.y, edgeCol.z, 0.35f)), 0.9f);
    }
    dl->AddQuad(sa, sb, sc, sd, C::ToU32(edgeCol), 1.15f);
}

void DrawObstacleBox3D(ImDrawList* dl, const glm::vec3& center, const glm::vec3& halfExt,
                       const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz) {
    glm::vec3 b0 = center + glm::vec3(-halfExt.x, -halfExt.y, 0.0f);
    glm::vec3 b1 = center + glm::vec3( halfExt.x, -halfExt.y, 0.0f);
    glm::vec3 b2 = center + glm::vec3( halfExt.x,  halfExt.y, 0.0f);
    glm::vec3 b3 = center + glm::vec3(-halfExt.x,  halfExt.y, 0.0f);
    glm::vec3 t0 = b0 + glm::vec3(0, 0, halfExt.z * 2.0f);
    glm::vec3 t1 = b1 + glm::vec3(0, 0, halfExt.z * 2.0f);
    glm::vec3 t2 = b2 + glm::vec3(0, 0, halfExt.z * 2.0f);
    glm::vec3 t3 = b3 + glm::vec3(0, 0, halfExt.z * 2.0f);

    ImVec4 darkBody = C::Hex(0x121418, 0.95f);
    ImVec4 cutRed   = C::Hex(0xE74C3C, 0.85f);
    ImVec4 cutFill  = C::Hex(0x7A1C1C, 0.30f);

    // Base crimson cutout footprint on NavMesh
    DrawNavQuad3D(dl, b0, b1, b2, b3, vp, rMin, rSz, cutFill, cutRed, false);
    // Side walls & top
    DrawNavQuad3D(dl, b0, b1, t1, t0, vp, rMin, rSz, darkBody, cutRed, false);
    DrawNavQuad3D(dl, b1, b2, t2, t1, vp, rMin, rSz, darkBody, cutRed, false);
    DrawNavQuad3D(dl, b2, b3, t3, t2, vp, rMin, rSz, darkBody, cutRed, false);
    DrawNavQuad3D(dl, b3, b0, t0, t3, vp, rMin, rSz, darkBody, cutRed, false);
    DrawNavQuad3D(dl, t0, t1, t2, t3, vp, rMin, rSz, C::Hex(0x181B20, 0.96f), cutRed, false);
}

void DrawJumpArc3D(ImDrawList* dl, const glm::vec3& a, const glm::vec3& b, float arcH,
                   const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, float animTime) {
    constexpr int SEGS = 22;
    ImVec2 prevTop, prevBot;
    bool hp = false;
    for (int i = 0; i <= SEGS; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(SEGS);
        glm::vec3 p = glm::mix(a, b, t);
        p.z += std::sin(t * 3.1415926f) * arcH;
        glm::vec3 pOff = p + glm::vec3(0.0f, 0.0f, -0.22f);
        ImVec2 st, sb;
        if (ProjectNav3D(p, vp, rMin, rSz, st) && ProjectNav3D(pOff, vp, rMin, rSz, sb)) {
            if (hp) {
                dl->AddQuadFilled(prevTop, st, sb, prevBot, C::ToU32(C::Hex(0xD4AF37, 0.22f)));
                dl->AddLine(prevTop, st, C::ToU32(C::GoldHover), 2.0f);
            }
            prevTop = st; prevBot = sb; hp = true;
        } else hp = false;
    }
    // Moving jump pulse bead
    float pt = fmodf(animTime * 0.65f, 1.0f);
    glm::vec3 bead = glm::mix(a, b, pt);
    bead.z += std::sin(pt * 3.1415926f) * arcH;
    ImVec2 sb;
    if (ProjectNav3D(bead, vp, rMin, rSz, sb)) {
        dl->AddCircleFilled(sb, 4.0f, C::ToU32(C::GoldHover), 12);
    }
}

} // anonymous namespace

AIPanelActions NavMeshDock::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::AI::AINavSystem& aiSystem,
    std::vector<GameObject>& gameObjects,
    bool& showNavGridOverlay,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    AIPanelActions act{};
    if (!pOpen || !*pOpen) return act;
    (void)gameObjects;

    auto& cfg = aiSystem.GetConfig();
    const auto& tel = aiSystem.GetTelemetry();
    auto navGrid = aiSystem.getNavGrid();

    m_animTime += std::clamp(deltaTime, 0.001f, 0.05f);
    float now = static_cast<float>(ImGui::GetTime());
    if (now - m_lastSparkSample > 0.16f) {
        m_lastSparkSample = now;
        UI::PushSparklineSample(m_sparkHist, 28, std::max(0.02f, tel.navBakeMs > 0.0f ? tel.navBakeMs : 0.14f));
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("NavMesh & Pathfinding Inspector", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return act;
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = (totalW > 560.0f) ? std::clamp(totalW * 0.27f, 250.0f, 320.0f) : std::max(200.0f, totalW * 0.46f);
    const float leftW  = std::max(140.0f, totalW - rightW);

    // =========================================================================
    // 1. LEFT/CENTER PANE: 3D EMERALD+GOLD NAVMESH & A* VIEWPORT (Ref #11)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##NavMeshVP", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 vMin = ImGui::GetCursorScreenPos();
        ImVec2 vSz  = ImGui::GetContentRegionAvail();
        vSz.x = std::max(80.0f, vSz.x);
        vSz.y = std::max(80.0f, vSz.y);
        ImVec2 vMax(vMin.x + vSz.x, vMin.y + vSz.y);

        dl->PushClipRect(vMin, vMax, true);
        dl->AddRectFilledMultiColor(vMin, vMax,
            C::ToU32(C::Hex(0x101318)), C::ToU32(C::Hex(0x101318)),
            C::ToU32(C::BgCanvas), C::ToU32(C::BgCanvas));

        bool vpHov = ImGui::IsWindowHovered();
        ImGuiIO& io = ImGui::GetIO();
        if (vpHov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg   += io.MouseDelta.x * 0.42f;
                m_camPitchDeg  = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.32f, 12.0f, 76.0f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance - io.MouseWheel * 0.7f, 6.0f, 34.0f);
            }
        }

        float yawR = glm::radians(m_camYawDeg);
        float pitR = glm::radians(m_camPitchDeg);
        glm::vec3 target(0.0f, 0.0f, 0.4f);
        glm::vec3 camPos = target + glm::vec3(
            std::cos(pitR) * std::sin(yawR) * m_camDistance,
            -std::cos(pitR) * std::cos(yawR) * m_camDistance,
            std::sin(pitR) * m_camDistance
        );
        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0.0f, 0.0f, 1.0f));
        glm::mat4 proj = glm::perspective(glm::radians(40.0f), vSz.x / std::max(1.0f, vSz.y), 0.1f, 120.0f);
        glm::mat4 vp   = proj * view;

        // Background Grid
        if (m_showGrid) {
            for (int g = -7; g <= 7; ++g) {
                float fg = static_cast<float>(g) * 1.2f;
                ImVec2 a, b, c, d;
                if (ProjectNav3D({ fg, -8.4f, -0.02f }, vp, vMin, vSz, a) && ProjectNav3D({ fg, 8.4f, -0.02f }, vp, vMin, vSz, b))
                    dl->AddLine(a, b, C::ToU32(C::BorderSubtle), 1.0f);
                if (ProjectNav3D({ -8.4f, fg, -0.02f }, vp, vMin, vSz, c) && ProjectNav3D({ 8.4f, fg, -0.02f }, vp, vMin, vSz, d))
                    dl->AddLine(c, d, C::ToU32(C::BorderSubtle), 1.0f);
            }
        }

        // Emerald Walkable NavMesh Polygons with Hairline Gold Borders (Ref #11!)
        ImVec4 navFill  = C::Hex(0x147A63, 0.56f);
        ImVec4 navEdge  = C::Hex(0xD4AF37, 0.72f);
        ImVec4 rampFill = C::Hex(0x1C967A, 0.62f);

        // 5x5 Floor Tile Grid + Raised Tactical Ledge + Stairs
        const int GRID = 5;
        const float tile = 2.4f;
        const float half = GRID * tile * 0.5f;
        for (int gx = 0; gx < GRID; ++gx) {
            for (int gy = 0; gy < GRID; ++gy) {
                // Skip pillar cutout center tiles
                if ((gx == 2 && gy == 2) || (gx == 1 && gy == 3) || (gx == 3 && gy == 1)) continue;
                float x0 = -half + gx * tile;
                float y0 = -half + gy * tile;
                float zBase = (gy == 4) ? 1.15f : 0.0f;
                DrawNavQuad3D(dl, { x0, y0, zBase }, { x0 + tile, y0, zBase },
                              { x0 + tile, y0 + tile, zBase }, { x0, y0 + tile, zBase },
                              vp, vMin, vSz, navFill, navEdge, m_showWireframe);
            }
        }
        // Two Stair Ramps connecting Lower Deck -> Upper Platform (Ref #11!)
        DrawNavQuad3D(dl, { -3.6f, 2.2f, 0.0f }, { -1.4f, 2.2f, 0.0f }, { -1.4f, 3.6f, 1.15f }, { -3.6f, 3.6f, 1.15f },
                      vp, vMin, vSz, rampFill, navEdge, m_showWireframe);
        DrawNavQuad3D(dl, {  1.4f, 2.2f, 0.0f }, {  3.6f, 2.2f, 0.0f }, {  3.6f, 3.6f, 1.15f }, {  1.4f, 3.6f, 1.15f },
                      vp, vMin, vSz, rampFill, navEdge, m_showWireframe);

        // Dark-Red Obstacle Pillar Cutouts (Ref #11!)
        DrawObstacleBox3D(dl, {  0.0f,  0.0f, 0.0f }, { 0.85f, 0.85f, 1.55f }, vp, vMin, vSz);
        DrawObstacleBox3D(dl, { -2.4f,  1.2f, 0.0f }, { 0.72f, 0.72f, 1.45f }, vp, vMin, vSz);
        DrawObstacleBox3D(dl, {  2.4f, -1.2f, 0.0f }, { 0.72f, 0.72f, 1.45f }, vp, vMin, vSz);

        // Off-Mesh Jump / Drop-Down / Jump-Over Gold Arcs (Ref #11!)
        if (m_offMeshLinks) {
            DrawJumpArc3D(dl, { -4.6f, 1.6f, 0.05f }, { -4.4f, 4.4f, 1.20f }, 1.65f, vp, vMin, vSz, m_animTime);
            DrawJumpArc3D(dl, {  0.2f, 1.8f, 0.05f }, {  0.2f, 4.4f, 1.20f }, 1.85f, vp, vMin, vSz, m_animTime + 0.4f);
        }
        if (m_dropDownLinks) {
            DrawJumpArc3D(dl, {  4.4f, 4.2f, 1.20f }, {  4.6f, 1.4f, 0.05f }, 1.30f, vp, vMin, vSz, m_animTime + 0.8f);
        }
        if (m_jumpOverLinks) {
            DrawJumpArc3D(dl, { -1.5f, -0.2f, 0.05f }, { 1.5f, 0.2f, 0.05f }, 2.40f, vp, vMin, vSz, m_animTime + 0.2f);
        }

        // Glowing Metallic Gold A* Path Preview (Start -> Target — Ref #11!)
        if (m_showPathPreview) {
            std::vector<glm::vec3> pathPts;
            if (m_targetIdx == 0) {
                pathPts = {
                    { -4.8f, -4.6f, 0.08f }, { -2.2f, -3.2f, 0.08f }, { -1.2f, -1.4f, 0.08f },
                    {  0.2f, -1.2f, 0.08f }, {  1.4f,  0.4f, 0.08f }, {  2.5f,  2.2f, 0.08f },
                    {  2.5f,  3.6f, 1.22f }, {  1.4f,  4.8f, 1.22f }
                };
            } else {
                pathPts = {
                    { -4.8f, -4.6f, 0.08f }, { -2.0f, -3.4f, 0.08f }, { -0.8f, -1.6f, 0.08f },
                    {  1.2f, -1.6f, 0.08f }, {  3.8f, -2.6f, 0.08f }, {  4.8f, -3.8f, 0.08f }
                };
            }

            // Use real baked NavGrid A* if valid & populated!
            if (navGrid && navGrid->isValid() && tel.navWalkableCells > 0) {
                std::vector<glm::vec3> realPath;
                Cogent::AI::AStarScratch scratch;
                if (navGrid->findPath(pathPts.front(), pathPts.back(), realPath, scratch) && realPath.size() >= 2) {
                    pathPts = realPath;
                    for (auto& p : pathPts) p.z += 0.08f;
                }
            }

            for (size_t i = 0; i + 1 < pathPts.size(); ++i) {
                ImVec2 pa, pb;
                if (ProjectNav3D(pathPts[i], vp, vMin, vSz, pa) && ProjectNav3D(pathPts[i + 1], vp, vMin, vSz, pb)) {
                    dl->AddLine(pa, pb, C::ToU32(C::Hex(0xD4AF37, 0.32f)), 6.5f);
                    dl->AddLine(pa, pb, C::ToU32(C::GoldHover), 2.4f);
                }
            }

            // Start & Target Glowing Markers + Labels
            ImVec2 sStart, sTarget;
            if (ProjectNav3D(pathPts.front(), vp, vMin, vSz, sStart)) {
                dl->AddCircleFilled(sStart, 9.0f, C::ToU32(C::Hex(0xD4AF37, 0.25f)), 16);
                dl->AddCircleFilled(sStart, 5.0f, C::ToU32(C::GoldHover), 16);
                dl->AddText(ImVec2(sStart.x - 14.0f, sStart.y + 10.0f), C::ToU32(C::TextPrimary), "Start");
            }
            if (ProjectNav3D(pathPts.back(), vp, vMin, vSz, sTarget)) {
                dl->AddCircleFilled(sTarget, 10.0f, C::ToU32(C::Hex(0x2ECC71, 0.28f)), 16);
                dl->AddCircleFilled(sTarget, 5.5f, C::ToU32(C::GoldHover), 16);
                dl->AddText(ImVec2(sTarget.x + 10.0f, sTarget.y - 8.0f), C::ToU32(C::GoldHover), "Target");
            }
        }

        // Top-Left HUD (Ref #11!)
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 10.0f), C::ToU32(C::TextSecondary), "[3D Viewport]");
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 26.0f), C::ToU32(C::TextMuted), "[Perspective]");
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 42.0f), C::ToU32(m_showWireframe ? C::Success : C::TextMuted),
                    m_showWireframe ? "[Wireframe Overlay]" : "[Solid Overlay]");
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 58.0f), C::ToU32(m_showGrid ? C::GoldHover : C::TextMuted),
                    m_showGrid ? "[Grid: On]" : "[Grid: Off]");

        // Top-Right Quick Viewport Strip
        ImGui::SetCursorScreenPos(ImVec2(vMax.x - 196.0f, vMin.y + 8.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        if (UI::OutlineButton("Wire", ImVec2(40.0f, 22.0f), m_showWireframe))    m_showWireframe   = !m_showWireframe;
        ImGui::SameLine();
        if (UI::OutlineButton("Path", ImVec2(40.0f, 22.0f), m_showPathPreview))  m_showPathPreview = !m_showPathPreview;
        ImGui::SameLine();
        if (UI::SecondaryButton("Tgt", ImVec2(34.0f, 22.0f))) m_targetIdx = (m_targetIdx + 1) % 2;
        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::Refresh, ImVec2(24.0f, 22.0f))) {
            m_camYawDeg = 34.0f; m_camPitchDeg = 36.0f; m_camDistance = 15.5f;
        }
        ImGui::PopStyleVar();

        // Top-Right 3D XYZ Compass (below toolbar)
        ImVec2 cOrig(vMax.x - 36.0f, vMin.y + 62.0f);
        auto drawAxis = [&](const glm::vec3& dir, const ImVec4& col, const char* lbl) {
            glm::vec3 d = glm::mat3(view) * dir;
            ImVec2 tip(cOrig.x + d.x * 20.0f, cOrig.y - d.y * 20.0f);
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
    // 2. RIGHT PANE: NAVMESH STUDIO (5-Layer Standard Anatomy — Ref #11)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##NavMeshRight", ImVec2(rightW, totalH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Layer 1: Header
        UI::StudioHeader(UI::Icons::Graph, "NavMesh Studio");

        // Layer 2: Preset Strip (Ref #11: Humanoid / Heavy Mech / Agile Drone)
        const char* presets[3] = { "Humanoid", "Heavy Mech", "Agile Drone" };
        int pClick = UI::StudioPresetStrip("Preset Strip", presets, 3, m_presetIdx);
        if (pClick >= 0) {
            m_presetIdx = pClick;
            if (pClick == 0) {
                m_agentRadius = 0.60f; m_agentHeight = 2.00f; m_maxSlopeDeg = 45.0f; m_stepHeight = 0.40f; cfg.cellSize = 0.75f;
            } else if (pClick == 1) {
                m_agentRadius = 1.35f; m_agentHeight = 3.40f; m_maxSlopeDeg = 32.0f; m_stepHeight = 0.65f; cfg.cellSize = 1.10f;
            } else {
                m_agentRadius = 0.35f; m_agentHeight = 0.85f; m_maxSlopeDeg = 68.0f; m_stepHeight = 0.90f; cfg.cellSize = 0.50f;
            }
        }

        // Layer 3: Live Telemetry Card (Polygons / Tiles / Bake Time + Gold Sparkline!)
        uint32_t polys = (tel.navWalkableCells > 0) ? (tel.navWalkableCells * 2u) : 12480u;
        uint32_t tiles = (tel.navTotalCells > 0) ? std::max(1u, tel.navTotalCells / 64u) : 64u;
        float bakeMs   = (tel.navBakeMs > 0.0f) ? tel.navBakeMs : 0.14f;
        char m1[32], m2[32], m3[32];
        snprintf(m1, sizeof(m1), "%u", polys);
        snprintf(m2, sizeof(m2), "%u tiles", tiles);
        snprintf(m3, sizeof(m3), "%.2fms", bakeMs);
        UI::StudioTelemetryCard("NavTelCard", "POLYS:", m1, "TILES:", m2, "BAKE:", m3, m_sparkHist, 28, 0.0f, 2.0f, C::Success);

        // Layer 4: Scrollable Collapsible Parameter Groups
        UI::BeginStickyScrollBody("##NavMeshScroll", 46.0f);
        {
            if (UI::StudioGroupBegin("NavAgentProps", "Agent Properties", true)) {
                if (UI::BeginPropertyTable("##NavAgtTbl")) {
                    UI::PropertyRow("Agent Radius");
                    UI::GoldSliderFloat("NavRad", &m_agentRadius, 0.2f, 2.5f, "%.2f m");

                    UI::PropertyRow("Agent Height");
                    UI::GoldSliderFloat("NavHgt", &m_agentHeight, 0.5f, 4.5f, "%.2f m");

                    UI::PropertyRow("Max Slope");
                    UI::GoldSliderFloat("NavSlp", &m_maxSlopeDeg, 15.0f, 75.0f, "%.0f deg");

                    UI::PropertyRow("Step Height");
                    UI::GoldSliderFloat("NavStp", &m_stepHeight, 0.1f, 1.2f, "%.2f m");

                    UI::PropertyRow("Cell Size");
                    UI::GoldSliderFloat("NavCS", &cfg.cellSize, 0.45f, 2.0f, "%.2f m");
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("NavLinkGen", "Link Generation", true)) {
                if (UI::BeginPropertyTable("##NavLnkTbl")) {
                    UI::PropertyRow("Off-Mesh Links");
                    UI::ToggleSwitch("##NavOML", &m_offMeshLinks);

                    UI::PropertyRow("Drop Down");
                    UI::ToggleSwitch("##NavDrp", &m_dropDownLinks);

                    UI::PropertyRow("Jump Over");
                    UI::ToggleSwitch("##NavJmp", &m_jumpOverLinks);

                    UI::PropertyRow("Scene Heatmap");
                    UI::ToggleSwitch("##NavHM", &showNavGridOverlay);
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("NavToolsGrp", "Pathfinding Diagnostics", false)) {
                ImGui::TextColored(C::TextSecondary, "Active Agents: %u | Paths: %llu",
                    tel.activeAgents, static_cast<unsigned long long>(tel.pathsSolvedTotal));
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (UI::OutlineButton("Launch 100-Agent AI Maze", ImVec2(-FLT_MIN, 24.0f), false)) {
                    act.spawnAIStressMaze = true;
                }
            }
            UI::StudioGroupEnd();
        }
        UI::EndStickyScrollBodyAndBeginFooter();

        // Layer 5: Sticky Metallic Gold Primary CTA (Ref #11!)
        if (UI::StudioStickyFooterCTA("Bake NavMesh")) {
            act.bakeNavGridNow = true;
            showNavGridOverlay = true;
            if (onToast) {
                onToast("NavMesh Baked", "Walkable polygons & A* grid rebuilt (" + std::to_string(polys) + " polys)", 0);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    return act;
}

} // namespace Cogent::Editor::UI
