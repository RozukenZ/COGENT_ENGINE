#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "WindPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"

namespace Cogent::Editor::UI {

WindPanelActions WindPanel::RenderImGui(
    bool* pOpen,
    Cogent::Physics::WindSystem& windSystem)
{
    namespace C = Theme::Colors;
    WindPanelActions act{};

    ImGui::SetNextWindowSize(ImVec2(360.0f, 540.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Wind & Aerodynamics Studio", pOpen)) {
        ImGui::End();
        return act;
    }

    auto& cfg = windSystem.GetConfig();
    const auto& st = windSystem.GetStats();

    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::GoldPrimary, "CAMERA-RAY BINARY WIND & AERODYNAMICS");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::TextColored(C::TextMuted, "Off-camera flora/hair/dust sleep as 16B binary records (0ms render/anim)!");
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));

    ImGui::TextColored(C::TextSecondary, "Enable Wind Physics");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WndEn", &cfg.enabled);

    ImGui::TextColored(C::TextSecondary, "Camera-Ray Binary Sleep");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WndBinSleep", &cfg.cameraRayBinarySleep);

    ImGui::TextColored(C::TextSecondary, "Wind Tunnel Visuals");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WndVis", &cfg.showWindVisuals);

    ImGui::TextColored(C::TextSecondary, "Live Preview in Edit Mode");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WndEditPrev", &cfg.animateInEditMode);

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::TextColored(C::TextSecondary, "Quick Wind Presets");
    if (ImGui::SmallButton("Calm"))        windSystem.applyPreset(0);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Forest"))      windSystem.applyPreset(1);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Gale"))        windSystem.applyPreset(2);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Hurricane"))   windSystem.applyPreset(3);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Wind Tunnel")) windSystem.applyPreset(4);

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::PushItemWidth(-1.0f);
    ImGui::TextColored(C::TextSecondary, "Wind Direction Azimuth (deg)");
    Theme::GoldSliderFloat("WndAzim", &cfg.azimuthDeg, -180.0f, 180.0f, "%.0f deg");

    ImGui::TextColored(C::TextSecondary, "Wind Pitch / Updraft (deg)");
    Theme::GoldSliderFloat("WndPitch", &cfg.pitchDeg, -45.0f, 45.0f, "%.0f deg");

    ImGui::TextColored(C::TextSecondary, "Base Wind Speed (m/s)");
    Theme::GoldSliderFloat("WndSpeed", &cfg.baseSpeed, 0.0f, 50.0f, "%.1f m/s");

    ImGui::TextColored(C::TextSecondary, "Gust Strength");
    Theme::GoldSliderFloat("WndGust", &cfg.gustStrength, 0.0f, 1.5f, "%.2f");

    ImGui::TextColored(C::TextSecondary, "Turbulence / Vortex");
    Theme::GoldSliderFloat("WndTurb", &cfg.turbulence, 0.0f, 1.5f, "%.2f");

    ImGui::TextColored(C::TextSecondary, "Camera Visibility Wake Range (m)");
    Theme::GoldSliderFloat("WndWakeR", &cfg.cameraWakeRange, 10.0f, 150.0f, "%.0f m");
    ImGui::PopItemWidth();

    ImGui::Dummy(ImVec2(0, 8));
    if (Theme::GoldOutlineButton("Launch Wind Tunnel + 2,000 Binary Flora", ImVec2(-1.0f, 30.0f), true)) {
        act.spawnWindTunnelScene = true;
    }
    ImGui::Dummy(ImVec2(0, 4));
    if (Theme::SecondaryButton("Reset Flora to Rest Pose", ImVec2(-1.0f, 24.0f))) {
        act.restoreRestRequested = true;
    }

    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Separator();
    ImGui::TextColored(C::GoldHover, "LIVE CAMERA-RAY BINARY SLEEP TELEMETRY");
    ImGui::TextColored(C::TextPrimary, "Total Wind Objects : %u", st.totalWindActors);
    ImGui::TextColored(C::GoldPrimary, "Awake (In Cam Ray) : %u (Rendered & Animated)", st.awakeByCamRay);
    ImGui::TextColored(C::TextSecondary, "Sleeping Binary    : %u (%.2f KB @ 16B/obj, 0ms render)",
        st.sleepingBinary, static_cast<float>(st.binaryBytesUsed) / 1024.0f);
    ImGui::TextColored(C::TextMuted, "Speed: %.1f m/s | MaxDrag: %.1fN | MaxLift: %.1fN | Tick: %.3f ms",
        st.currentWindSpeed, st.maxDragNewtons, st.maxLiftNewtons, st.tickMs);

    ImGui::End();
    return act;
}

} // namespace Cogent::Editor::UI
