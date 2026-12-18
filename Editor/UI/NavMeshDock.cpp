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

#if 0 // [OLD CODE - Legacy hardcoded jump-arc helper]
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
#endif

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

    auto& cfg = aiSystem.GetConfig();
    const auto& tel = aiSystem.GetTelemetry();
    auto navGrid = aiSystem.getNavGrid();
    const bool hasBakedNav = (navGrid && navGrid->isValid() && navGrid->getStats().totalCells > 0);
    m_agentRadius = cfg.agentRadius;

    m_animTime += std::clamp(deltaTime, 0.001f, 0.05f);
    float now = static_cast<float>(ImGui::GetTime());
    if (now - m_lastSparkSample > 0.16f) {
        m_lastSparkSample = now;
        UI::PushSparklineSample(m_sparkHist, 28, hasBakedNav ? std::max(0.01f, tel.navBakeMs) : 0.0f);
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

        // [FIX-14] Real Scene-Baked NavMesh Inspector (ZERO hardcoded 5x5 fake arena!)
        if (!hasBakedNav) {
            m_cachedPreviewPath.clear();
            m_cachedBakeVersion = 0;

            // Honest Empty State Card centered in Viewport
            float cardW = std::min(420.0f, vSz.x - 40.0f);
            float cardH = 148.0f;
            ImVec2 cMin(vMin.x + (vSz.x - cardW) * 0.5f, vMin.y + (vSz.y - cardH) * 0.5f);
            ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
            dl->AddRectFilled(cMin, cMax, C::ToU32(C::Hex(0x14171D, 0.94f)), 8.0f);
            dl->AddRect(cMin, cMax, C::ToU32(C::GoldBorderSoft), 8.0f, 0, 1.2f);

            ImGui::SetCursorScreenPos(ImVec2(cMin.x + 18.0f, cMin.y + 18.0f));
            ImGui::BeginGroup();
            ImGui::PushTextWrapPos(cMax.x - 18.0f);
            ImGui::TextColored(C::GoldPrimary, "No NavMesh Baked for Current Scene");
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextColored(C::TextSecondary,
                "Place your ground & obstacle objects in the 3D Viewport, then click 'Bake NavMesh' to generate real walkable/blocked navigation cells.");
            ImGui::PopTextWrapPos();
            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (UI::PrimaryButton("Bake NavMesh Now", ImVec2(cardW - 36.0f, 28.0f))) {
                act.bakeNavGridNow = true;
                showNavGridOverlay = true;
            }
            ImGui::EndGroup();
        } else {
            // Render REAL baked NavGrid cells from aiSystem.getNavGrid()!
            const int gw = navGrid->getWidth();
            const int gh = navGrid->getHeight();
            const float cs = navGrid->getCellSize();
            const glm::vec2 orig = navGrid->getOriginXY();
            const auto& cells = navGrid->getCells();
            const int stride = (gw * gh > 2200) ? 2 : 1;
            const float drawCs = cs * static_cast<float>(stride);

            ImVec4 walkFill    = C::Hex(0x147A63, 0.54f);
            ImVec4 walkEdge    = C::Hex(0xD4AF37, m_showWireframe ? 0.42f : 0.14f);
            ImVec4 waterFill   = C::Hex(0x1C6EA4, 0.60f);
            ImVec4 waterEdge   = C::Hex(0x38BDF8, 0.65f);
            ImVec4 roadFill    = C::Hex(0xB48A18, 0.56f);
            ImVec4 roadEdge    = C::Hex(0xFACC15, 0.72f);
            ImVec4 jumpFill    = C::Hex(0xC25E12, 0.58f);
            ImVec4 jumpEdge    = C::Hex(0xFB923C, 0.78f);
            ImVec4 hazardFill  = C::Hex(0x7E22CE, 0.64f);
            ImVec4 hazardEdge  = C::Hex(0xFACC15, 0.85f);
            ImVec4 customAFill = C::Hex(0x0D9488, 0.58f);
            ImVec4 customAEdge = C::Hex(0x2DD4BF, 0.75f);
            ImVec4 customBFill = C::Hex(0xBE185D, 0.58f);
            ImVec4 customBEdge = C::Hex(0xF472B6, 0.75f);
            ImVec4 blockFill   = C::Hex(0xA62626, 0.58f);
            ImVec4 blockEdge   = C::Hex(0xE74C3C, 0.85f);

            // Fit camera gracefully to real baked grid span (skip outer empty void cells!)
            for (int cy = 1; cy < gh - 1; cy += stride) {
                for (int cx = 1; cx < gw - 1; cx += stride) {
                    const auto& cell = cells[static_cast<size_t>(cy) * gw + cx];
                    if (!cell.hasSupport) continue; // Void outside solid floors is never rendered as walkable or wall
                    float x0 = orig.x + static_cast<float>(cx) * cs;
                    float y0 = orig.y + static_cast<float>(cy) * cs;
                    float z0 = cell.heightZ;
                    const bool secEnabled = navGrid->isSectorEnabled(cell.sectorId);
                    if (!cell.walkable) {
                        DrawNavQuad3D(dl,
                            { x0, y0, z0 + 0.04f }, { x0 + drawCs, y0, z0 + 0.04f },
                            { x0 + drawCs, y0 + drawCs, z0 + 0.04f }, { x0, y0 + drawCs, z0 + 0.04f },
                            vp, vMin, vSz, blockFill, blockEdge, false);
                    } else if (!secEnabled) {
                        // [FIX-31] Disabled sector cell shaded dark crimson/slate
                        DrawNavQuad3D(dl,
                            { x0, y0, z0 + 0.03f }, { x0 + drawCs, y0, z0 + 0.03f },
                            { x0 + drawCs, y0 + drawCs, z0 + 0.03f }, { x0, y0 + drawCs, z0 + 0.03f },
                            vp, vMin, vSz, C::Hex(0x475569, 0.42f), C::Hex(0xEF4444, 0.65f), false);
                    } else {
                        ImVec4 fCol = walkFill;
                        ImVec4 eCol = walkEdge;
                        bool wire   = false;
                        auto area   = static_cast<NavAreaType>(cell.areaId);
                        if (cell.isWater || area == NavAreaType::Water)      { fCol = waterFill;   eCol = waterEdge;   wire = m_showWireframe; }
                        else if (area == NavAreaType::Road)                  { fCol = roadFill;    eCol = roadEdge;    }
                        else if (area == NavAreaType::Jump)                  { fCol = jumpFill;    eCol = jumpEdge;    }
                        else if (area == NavAreaType::Hazard)                { fCol = hazardFill;  eCol = hazardEdge;  }
                        else if (area == NavAreaType::CustomA)               { fCol = customAFill; eCol = customAEdge; }
                        else if (area == NavAreaType::CustomB)               { fCol = customBFill; eCol = customBEdge; }
                        DrawNavQuad3D(dl,
                            { x0, y0, z0 + 0.02f }, { x0 + drawCs, y0, z0 + 0.02f },
                            { x0 + drawCs, y0 + drawCs, z0 + 0.02f }, { x0, y0 + drawCs, z0 + 0.02f },
                            vp, vMin, vSz, fCol, eCol, wire);
                    }
                }
            }

            // [FIX-31] Draw Auto-Grid Sector Boundaries, S[x,y] Labels, and Disabled Red X Overlays!
            for (const auto& sec : navGrid->getSectors()) {
                if (sec.supportCells == 0) continue;
                const bool en = navGrid->isSectorEnabled(sec.id);
                const float z = 0.08f;
                ImVec2 p0, p1, p2, p3, pc;
                bool ok0 = ProjectNav3D({ sec.worldMin.x, sec.worldMin.y, z }, vp, vMin, vSz, p0);
                bool ok1 = ProjectNav3D({ sec.worldMax.x, sec.worldMin.y, z }, vp, vMin, vSz, p1);
                bool ok2 = ProjectNav3D({ sec.worldMax.x, sec.worldMax.y, z }, vp, vMin, vSz, p2);
                bool ok3 = ProjectNav3D({ sec.worldMin.x, sec.worldMax.y, z }, vp, vMin, vSz, p3);
                if (ok0 && ok1 && ok2 && ok3) {
                    ImU32 bCol = en ? C::ToU32(C::Hex(0x22C55E, 0.72f)) : C::ToU32(C::Hex(0xEF4444, 0.92f));
                    dl->AddQuad(p0, p1, p2, p3, bCol, en ? 1.4f : 2.2f);
                    if (!en) {
                        dl->AddLine(p0, p2, C::ToU32(C::Hex(0xEF4444, 0.85f)), 2.0f);
                        dl->AddLine(p1, p3, C::ToU32(C::Hex(0xEF4444, 0.85f)), 2.0f);
                    }
                }
                glm::vec2 mid = 0.5f * (sec.worldMin + sec.worldMax);
                if (ProjectNav3D({ mid.x, mid.y, z + 0.1f }, vp, vMin, vSz, pc)) {
                    std::string tag = en ? sec.name : (sec.name + " OFF");
                    ImVec2 ts = ImGui::CalcTextSize(tag.c_str());
                    dl->AddRectFilled(ImVec2(pc.x - ts.x * 0.5f - 3.0f, pc.y - ts.y * 0.5f - 1.0f),
                                      ImVec2(pc.x + ts.x * 0.5f + 3.0f, pc.y + ts.y * 0.5f + 1.0f),
                                      C::ToU32(C::Hex(0x0B0E14, 0.78f)), 3.0f);
                    dl->AddText(ImVec2(pc.x - ts.x * 0.5f, pc.y - ts.y * 0.5f),
                                en ? C::ToU32(C::Hex(0x86EFAC)) : C::ToU32(C::Hex(0xFCA5A5)), tag.c_str());
                }
            }

            // Render REAL static obstacle boxes from the user's current scene!
            for (const auto& obj : gameObjects) {
                if (!obj.visible || obj.isLight || obj.meshID == MESH_EMPTY || obj.meshID == MESH_PLANE || obj.vfx.enabled) continue;
                if (obj.aiAgent.enabled || obj.aiAgent.isAITarget || obj.skeleton.enabled || obj.bodyPartRole != BodyPartRole::None) continue;
                if (obj.isTerrainMesh || obj.isTerrainNode || obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water) continue;
                if (obj.surface.tag == SurfaceTagType::Ground) continue;
                bool isStaticOrUnphys = (!obj.physics.enabled || (obj.physics.motionType == PhysicsMotionType::Static && !obj.physics.isSensor));
                if (!isStaticOrUnphys && obj.surface.tag != SurfaceTagType::Wall) continue;

                glm::vec3 pos = glm::vec3(obj.model[3]);
                float sx = glm::length(glm::vec3(obj.model[0])) * 0.5f;
                float sy = glm::length(glm::vec3(obj.model[1])) * 0.5f;
                float sz = glm::length(glm::vec3(obj.model[2])) * 0.5f;
                float botZ = pos.z - sz;
                float topZ = pos.z + sz;
                // [FIX-30] Match Recast stepHeight / agentHeight / NavAreaType wall cutoff!
                bool explicitNonWall = (obj.navArea != NavAreaType::Auto && obj.navArea != NavAreaType::NotWalkable);
                if (explicitNonWall) continue;
                bool explicitWall = (obj.navArea == NavAreaType::NotWalkable || obj.surface.tag == SurfaceTagType::Wall);
                if (!explicitWall && (topZ <= cfg.stepHeight || botZ >= cfg.agentHeight)) continue;
                DrawObstacleBox3D(dl, { pos.x, pos.y, std::max(0.0f, botZ) }, { sx, sy, sz }, vp, vMin, vSz);
            }

            // Render REAL active AI agents & their real A* paths if present
            int drawnRealAgentPaths = 0;
            for (const auto& obj : gameObjects) {
                if (!obj.visible || !obj.aiAgent.enabled) continue;
                glm::vec3 ap = glm::vec3(obj.model[3]);
                ImVec2 sAg;
                if (ProjectNav3D({ ap.x, ap.y, ap.z + 0.25f }, vp, vMin, vSz, sAg)) {
                    dl->AddCircleFilled(sAg, 4.2f, C::ToU32(C::GoldHover), 10);
                }
                if (m_showPathPreview && obj.aiAgent.currentPath.size() >= 2 && drawnRealAgentPaths < 24) {
                    drawnRealAgentPaths++;
                    const auto& path = obj.aiAgent.currentPath;
                    for (size_t i = 0; i + 1 < path.size(); ++i) {
                        ImVec2 pa, pb;
                        if (ProjectNav3D(path[i] + glm::vec3(0, 0, 0.12f), vp, vMin, vSz, pa) &&
                            ProjectNav3D(path[i + 1] + glm::vec3(0, 0, 0.12f), vp, vMin, vSz, pb)) {
                            dl->AddLine(pa, pb, C::ToU32(C::Hex(0xD4AF37, 0.30f)), 5.0f);
                            dl->AddLine(pa, pb, C::ToU32(C::GoldHover), 2.0f);
                        }
                    }
                }
            }

            // If no AI agents have active paths yet, compute a REAL A* test path on the user's baked NavGrid!
            if (m_showPathPreview && drawnRealAgentPaths == 0 && navGrid->getStats().walkableCells > 4) {
                uint32_t bakeVer = navGrid->getStats().bakeVersion;
                uint32_t secMask = navGrid->getGlobalSectorMask();
                if (m_cachedBakeVersion != bakeVer || m_cachedSectorMask != secMask || m_cachedTargetIdx != m_targetIdx) {
                    m_cachedBakeVersion = bakeVer;
                    m_cachedSectorMask  = secMask;
                    m_cachedTargetIdx   = m_targetIdx;
                    m_cachedPreviewPath.clear();
                    glm::vec3 sPt = navGrid->sampleWalkablePoint(17u + static_cast<uint32_t>(m_targetIdx * 31));
                    glm::vec3 ePt = navGrid->sampleWalkablePoint(73u + static_cast<uint32_t>(m_targetIdx * 53));
                    if (navGrid->findPath(sPt, ePt, m_cachedPreviewPath, m_previewScratch)) {
                        for (auto& p : m_cachedPreviewPath) p.z += 0.12f;
                    }
                }
                if (m_cachedPreviewPath.size() >= 2) {
                    for (size_t i = 0; i + 1 < m_cachedPreviewPath.size(); ++i) {
                        ImVec2 pa, pb;
                        if (ProjectNav3D(m_cachedPreviewPath[i], vp, vMin, vSz, pa) &&
                            ProjectNav3D(m_cachedPreviewPath[i + 1], vp, vMin, vSz, pb)) {
                            dl->AddLine(pa, pb, C::ToU32(C::Hex(0xD4AF37, 0.32f)), 6.0f);
                            dl->AddLine(pa, pb, C::ToU32(C::GoldHover), 2.2f);
                        }
                    }
                    ImVec2 sStart, sTarget;
                    if (ProjectNav3D(m_cachedPreviewPath.front(), vp, vMin, vSz, sStart)) {
                        dl->AddCircleFilled(sStart, 8.0f, C::ToU32(C::Hex(0xD4AF37, 0.25f)), 16);
                        dl->AddCircleFilled(sStart, 4.5f, C::ToU32(C::GoldHover), 16);
                        dl->AddText(ImVec2(sStart.x - 14.0f, sStart.y + 8.0f), C::ToU32(C::TextPrimary), "A* Start");
                    }
                    if (ProjectNav3D(m_cachedPreviewPath.back(), vp, vMin, vSz, sTarget)) {
                        dl->AddCircleFilled(sTarget, 9.0f, C::ToU32(C::Hex(0x2ECC71, 0.28f)), 16);
                        dl->AddCircleFilled(sTarget, 5.0f, C::ToU32(C::Success), 16);
                        dl->AddText(ImVec2(sTarget.x + 8.0f, sTarget.y - 8.0f), C::ToU32(C::GoldHover), "A* Goal");
                    }
                }
            }
        }

#if 0 // [OLD CODE - Fake hardcoded 5x5 arena, 2 stair ramps, 3 pillars & synthetic A* path]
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
#endif

        // Top-Left HUD (Real Status — Fix-14)
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 10.0f), C::ToU32(C::TextSecondary), "[Scene NavMesh Inspector]");
        if (hasBakedNav) {
            char gridHud[96];
            snprintf(gridHud, sizeof(gridHud), "[Baked: %dx%d | Walk: %u | Blocked: %u]",
                     navGrid->getWidth(), navGrid->getHeight(),
                     navGrid->getStats().walkableCells, navGrid->getStats().blockedCells);
            dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 26.0f), C::ToU32(C::Success), gridHud);
        } else {
            dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 26.0f), C::ToU32(C::Warning), "[Status: Not Baked]");
        }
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
                cfg.agentRadius = 0.45f; cfg.agentHeight = 2.00f; cfg.maxSlopeDeg = 45.0f; cfg.stepHeight = 0.40f; cfg.cellSize = 0.75f;
            } else if (pClick == 1) {
                cfg.agentRadius = 1.15f; cfg.agentHeight = 3.40f; cfg.maxSlopeDeg = 32.0f; cfg.stepHeight = 0.65f; cfg.cellSize = 1.10f;
            } else {
                cfg.agentRadius = 0.30f; cfg.agentHeight = 0.85f; cfg.maxSlopeDeg = 68.0f; cfg.stepHeight = 0.90f; cfg.cellSize = 0.50f;
            }
            m_agentRadius = cfg.agentRadius; m_agentHeight = cfg.agentHeight;
            m_maxSlopeDeg = cfg.maxSlopeDeg; m_stepHeight  = cfg.stepHeight;
        }

        // Layer 3: Live Telemetry Card (Real Scene-Baked Stats Only — Fix-14!)
        // [OLD CODE] uint32_t polys = (tel.navWalkableCells > 0) ? (tel.navWalkableCells * 2u) : 12480u;
        // [OLD CODE] uint32_t tiles = (tel.navTotalCells > 0) ? std::max(1u, tel.navTotalCells / 64u) : 64u;
        // [OLD CODE] float bakeMs   = (tel.navBakeMs > 0.0f) ? tel.navBakeMs : 0.14f;
        uint32_t walkable = hasBakedNav ? tel.navWalkableCells : 0u;
        uint32_t blocked  = hasBakedNav ? tel.navBlockedCells  : 0u;
        float bakeMs      = hasBakedNav ? tel.navBakeMs        : 0.0f;
        char m1[32], m2[32], m3[32];
        snprintf(m1, sizeof(m1), "%u", walkable);
        snprintf(m2, sizeof(m2), "%u blk", blocked);
        snprintf(m3, sizeof(m3), "%.2fms", bakeMs);
        UI::StudioTelemetryCard("NavTelCard", "WALK:", m1, "OBS:", m2, "BAKE:", m3, m_sparkHist, 28, 0.0f, 2.0f,
                                hasBakedNav ? C::Success : C::TextMuted);

        // Layer 4: Scrollable Collapsible Parameter Groups
        UI::BeginStickyScrollBody("##NavMeshScroll", 78.0f);
        {
            if (UI::StudioGroupBegin("NavAgentProps", "Agent Properties (Recast)", true)) {
                if (UI::BeginPropertyTable("##NavAgtTbl")) {
                    // [FIX-30] Sliders bound directly to live AINavConfig (no dead local-only UI vars!)
                    UI::PropertyRow("Agent Radius");
                    if (UI::GoldSliderFloat("NavRad", &cfg.agentRadius, 0.2f, 2.5f, "%.2f m")) {
                        m_agentRadius = cfg.agentRadius;
                    }

                    UI::PropertyRow("Agent Height");
                    if (UI::GoldSliderFloat("NavHgt", &cfg.agentHeight, 0.5f, 4.5f, "%.2f m")) {
                        m_agentHeight = cfg.agentHeight;
                    }

                    UI::PropertyRow("Max Slope");
                    if (UI::GoldSliderFloat("NavSlp", &cfg.maxSlopeDeg, 15.0f, 75.0f, "%.0f deg")) {
                        m_maxSlopeDeg = cfg.maxSlopeDeg;
                    }

                    UI::PropertyRow("Step Height");
                    if (UI::GoldSliderFloat("NavStp", &cfg.stepHeight, 0.05f, 1.5f, "%.2f m")) {
                        m_stepHeight = cfg.stepHeight;
                    }

                    UI::PropertyRow("Cell Size");
                    UI::GoldSliderFloat("NavCS", &cfg.cellSize, 0.35f, 2.0f, "%.2f m");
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
                    UI::PropertyRow("Jump Point Search (JPS)");
                    UI::ToggleSwitch("##NavJPS", &cfg.useJPS);
                    UI::PropertyRow("RTS Flow Field (1k+)");
                    UI::ToggleSwitch("##NavFF", &cfg.useFlowField);
                    UI::PropertyRow("Squad Attack Tokens");
                    ImGui::SliderInt("##NavSqT", &cfg.maxSquadAttackTokens, 1, 8, "%d max");
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            // [FIX-31] Interactive Auto-Grid Map Sectors right inside NavMesh Studio
            if (UI::StudioGroupBegin("NavSectorsGrp", "Map Sectors (Live Toggle)", true)) {
                if (hasBakedNav && !navGrid->getSectors().empty()) {
                    const auto& secs = navGrid->getSectors();
                    const int sCols = std::max(1, navGrid->getSectorCols());
                    const int sRows = std::max(1, navGrid->getSectorRows());
                    float availW = ImGui::GetContentRegionAvail().x;
                    float gap = 3.0f;
                    float btnW = std::max(28.0f, (availW - gap * static_cast<float>(sCols - 1)) / static_cast<float>(sCols));
                    for (int gy = sRows - 1; gy >= 0; --gy) {
                        for (int gx = 0; gx < sCols; ++gx) {
                            int sid = gy * sCols + gx;
                            if (sid >= static_cast<int>(secs.size())) continue;
                            if (gx > 0) ImGui::SameLine(0.0f, gap);
                            ImGui::PushID(5000 + sid);
                            bool en = navGrid->isSectorEnabled(sid);
                            char lbl[20];
                            snprintf(lbl, sizeof(lbl), "%d,%d", gx, gy);
                            ImGui::PushStyleColor(ImGuiCol_Button, en ? C::Hex(0x166534, 0.90f) : C::Hex(0x7F1D1D, 0.85f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, en ? C::Hex(0x15803D, 1.00f) : C::Hex(0x991B1B, 1.00f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonActive, C::GoldPrimary);
                            if (ImGui::Button(lbl, ImVec2(btnW, 22.0f))) {
                                aiSystem.toggleSector(sid);
                            }
                            ImGui::PopStyleColor(3);
                            ImGui::PopID();
                        }
                    }
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    float halfW = std::max(60.0f, (availW - 6.0f) * 0.5f);
                    if (UI::OutlineButton("All ON##NMSecOn", ImVec2(halfW, 20.0f), false)) aiSystem.setAllSectorsEnabled(true);
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::SecondaryButton("All OFF##NMSecOff", ImVec2(halfW, 20.0f))) aiSystem.setAllSectorsEnabled(false);
                } else {
                    ImGui::TextColored(C::TextMuted, "Bake NavMesh first to toggle sectors.");
                }
            }
            UI::StudioGroupEnd();

            if (UI::StudioGroupBegin("NavToolsGrp", "Pathfinding Diagnostics", false)) {
                ImGui::TextColored(C::TextSecondary, "Active Agents: %u | Paths: %llu",
                    tel.activeAgents, static_cast<unsigned long long>(tel.pathsSolvedTotal));
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (UI::OutlineButton("Demo: 100-Agent AI Maze...", ImVec2(-FLT_MIN, 24.0f), false)) {
                    act.spawnAIStressMaze = true; // Routed through Confirmation Modal!
                }
            }
            UI::StudioGroupEnd();
        }
        UI::EndStickyScrollBodyAndBeginFooter();

        // Layer 5: Sticky Metallic Gold Primary CTA + Clear NavMesh (Fix-14!)
        if (UI::StudioStickyFooterCTA("Bake NavMesh")) {
            act.bakeNavGridNow = true;
            showNavGridOverlay = true;
            if (onToast) {
                onToast("Baking NavMesh...", "Rasterizing current scene ground, water & obstacle geometry", 0);
            }
        }
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::BeginDisabled(!hasBakedNav);
        if (UI::DangerButton("Clear NavMesh", ImVec2(-FLT_MIN, 24.0f))) {
            act.clearNavGridNow = true;
            showNavGridOverlay = false;
            m_cachedPreviewPath.clear();
        }
        ImGui::EndDisabled();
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
