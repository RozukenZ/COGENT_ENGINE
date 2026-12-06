#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AeroWaterDock.hpp"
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

bool Proj3D(const glm::vec3& pt, const glm::mat4& vp, const ImVec2& rMin, const ImVec2& rSz, ImVec2& out) {
    glm::vec4 clip = vp * glm::vec4(pt, 1.0f);
    if (clip.w <= 0.001f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    out.x = rMin.x + (ndc.x * 0.5f + 0.5f) * rSz.x;
    out.y = rMin.y + (0.5f - ndc.y * 0.5f) * rSz.y;
    return true;
}

void Draw3DArrow(ImDrawList* dl, const glm::vec3& a, const glm::vec3& b, const glm::mat4& vp,
                 const ImVec2& rMin, const ImVec2& rSz, const ImVec4& col, float thickness = 2.4f) {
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
        ImVec2 p1(sb.x - u.x * 8.0f + n.x * 4.5f, sb.y - u.y * 8.0f + n.y * 4.5f);
        ImVec2 p2(sb.x - u.x * 8.0f - n.x * 4.5f, sb.y - u.y * 8.0f - n.y * 4.5f);
        dl->AddTriangleFilled(tip, p1, p2, ucol);
    }
}

} // anonymous namespace

AeroWaterDockActions AeroWaterDock::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Physics::WindSystem& windSystem,
    Cogent::Physics::WaterSystem& waterSystem,
    std::vector<GameObject>& gameObjects,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    AeroWaterDockActions act{};
    if (!pOpen || !*pOpen) return act;

    auto& wCfg  = windSystem.GetConfig();
    auto& wtCfg = waterSystem.GetConfig();
    const auto& wSt  = windSystem.GetStats();
    const auto& wtSt = waterSystem.GetStats();

    if (m_simRunning) {
        m_simTime += std::clamp(deltaTime, 0.001f, 0.05f);
    }

    // Live combined aero + hydrodynamic metrics
    float speedMs  = std::max(0.1f, wCfg.baseSpeed);
    float dragCd   = std::clamp(0.14f + 0.08f * m_waterDrag + 0.10f * wCfg.turbulence, 0.08f, 1.45f);
    float liftKN   = 0.5f * m_airDensity * speedMs * speedMs * 0.0115f * std::max(0.2f, wtCfg.globalBuoyancyScale);
    float buoyPct  = std::clamp(58.0f + wtCfg.globalBuoyancyScale * 34.0f - wtCfg.globalWaveScale * 4.0f, 10.0f, 100.0f);

    float now = static_cast<float>(ImGui::GetTime());
    if (now - m_lastSparkTime > 0.10f) {
        m_lastSparkTime = now;
        float jitter = m_simRunning ? (0.4f * std::sin(m_simTime * 3.7f) + 0.25f * std::cos(m_simTime * 7.1f)) : 0.0f;
        UI::PushSparklineSample(m_sparkHistory, 36, std::max(0.1f, liftKN + jitter));
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Aero & Water Interaction Lab", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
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
        if (vpHov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_camYawDeg   += io.MouseDelta.x * 0.40f;
                m_camPitchDeg  = std::clamp(m_camPitchDeg + io.MouseDelta.y * 0.30f, 4.0f, 68.0f);
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_camDistance = std::clamp(m_camDistance - io.MouseWheel * 0.35f, 3.0f, 14.0f);
            }
        }

        // Perspective Camera (Z-Up)
        float yawR = glm::radians(m_camYawDeg);
        float pitR = glm::radians(m_camPitchDeg);
        glm::vec3 target(0.0f, 0.0f, 0.45f);
        glm::vec3 camPos = target + glm::vec3(
            std::cos(pitR) * std::sin(yawR) * m_camDistance,
            -std::cos(pitR) * std::cos(yawR) * m_camDistance,
            std::sin(pitR) * m_camDistance
        );
        glm::mat4 view = glm::lookAt(camPos, target, glm::vec3(0.0f, 0.0f, 1.0f));
        glm::mat4 proj = glm::perspective(glm::radians(40.0f), vSz.x / std::max(1.0f, vSz.y), 0.1f, 80.0f);
        glm::mat4 vp   = proj * view;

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

        // Top-Left HUD (Ref #10!)
        float fps = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 60.0f;
        char hud1[64], hud2[64], hud3[64];
        snprintf(hud1, sizeof(hud1), "3D VIEW: Perspective");
        snprintf(hud2, sizeof(hud2), "CAM: Free  |  SIM: %s", m_simRunning ? "ACTIVE" : "PAUSED");
        snprintf(hud3, sizeof(hud3), "FPS: %.0f  |  FLOW: %.1f m/s", fps, speedMs);
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 10.0f), C::ToU32(C::TextSecondary), hud1);
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 26.0f), C::ToU32(m_simRunning ? C::Success : C::TextMuted), hud2);
        dl->AddText(ImVec2(vMin.x + 12.0f, vMin.y + 42.0f), C::ToU32(C::GoldHover), hud3);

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

        // Layer 3: Live Telemetry Card (Drag Cd / Lift kN / Buoyancy % + Gold Sparkline!)
        char m1[32], m2[32], m3[32];
        snprintf(m1, sizeof(m1), "%.2f Cd", dragCd);
        snprintf(m2, sizeof(m2), "%.1f kN", liftKN);
        snprintf(m3, sizeof(m3), "%.0f%%",  buoyPct);
        UI::StudioTelemetryCard("AWLabTel", "DRAG:", m1, "LIFT:", m2, "BUOY:", m3, m_sparkHistory, 36, 0.0f, 32.0f);

        // Layer 4: Scrollable Collapsible Parameter Groups
        UI::BeginStickyScrollBody("##AWLabScroll", 46.0f);
        {
            if (m_activeTab == 0) {
                if (UI::StudioGroupBegin("AWAeroGrp", "Aerodynamics & Wind", true)) {
                    if (UI::BeginPropertyTable("##AWAeroTbl")) {
                        UI::PropertyRow("Wind Velocity");
                        UI::GoldSliderFloat("AWVel", &wCfg.baseSpeed, 0.0f, 60.0f, "%.1f m/s");

                        UI::PropertyRow("Air Density");
                        UI::GoldSliderFloat("AWDens", &m_airDensity, 0.5f, 2.5f, "%.2f");

                        UI::PropertyRow("Azimuth");
                        UI::GoldSliderFloat("AWAz", &wCfg.azimuthDeg, -180.0f, 180.0f, "%.0f deg");

                        UI::PropertyRow("Turbulence");
                        UI::GoldSliderFloat("AWTurb", &wCfg.turbulence, 0.0f, 1.5f, "%.2f");

                        UI::PropertyRow("Binary Sleep");
                        UI::ToggleSwitch("##AWBin", &wCfg.cameraRayBinarySleep);

                        UI::PropertyRow("3D Streamlines");
                        UI::ToggleSwitch("##AWVis", &wCfg.showWindVisuals);
                        UI::EndPropertyTable();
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

        // Layer 5: Sticky Metallic Gold Primary Action CTA (Ref #10!)
        if (UI::StudioStickyFooterCTA(m_simRunning ? "PAUSE FLOW SIMULATION" : "RUN FLOW SIMULATION")) {
            m_simRunning = !m_simRunning;
            if (m_simRunning) {
                wCfg.enabled = true;
                wtCfg.enabled = true;
                if (onToast) onToast("Flow Simulation Active", "Aerodynamic streamlines & Gerstner buoyancy live", 0);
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
