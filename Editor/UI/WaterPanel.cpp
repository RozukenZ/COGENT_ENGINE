#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "WaterPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"

namespace Cogent::Editor::UI {

WaterPanelActions WaterPanel::RenderImGui(
    bool* pOpen,
    Cogent::Physics::WaterSystem& waterSystem,
    std::vector<GameObject>& gameObjects)
{
    namespace C = Theme::Colors;
    WaterPanelActions act{};

    ImGui::SetNextWindowSize(ImVec2(360.0f, 490.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Water Physics Studio", pOpen)) {
        ImGui::End();
        return act;
    }

    auto& cfg = waterSystem.GetConfig();
    const auto& st = waterSystem.GetStats();

    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::GoldPrimary, "BUILT-IN WATER PHYSICS & BUOYANCY");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::TextColored(C::TextMuted, "4-Wave Gerstner + 8-Point Archimedes Hull Buoyancy + Auto Splash VFX/Audio!");
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0, 4));

    ImGui::TextColored(C::TextSecondary, "Enable Water Physics");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WatEn", &cfg.enabled);

    ImGui::TextColored(C::TextSecondary, "Auto Splash GPU VFX");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WatVfx", &cfg.autoSplashVFX);

    ImGui::TextColored(C::TextSecondary, "Auto Splash 3D Audio");
    ImGui::SameLine(160.0f);
    Theme::GoldToggleSwitch("##WatAud", &cfg.autoSplashAudio);

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::TextColored(C::TextSecondary, "Ocean / River Presets");
    if (ImGui::SmallButton("Calm Pool"))    waterSystem.applyPresetToScene(0, gameObjects);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Lake"))         waterSystem.applyPresetToScene(1, gameObjects);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Ocean Swell"))  waterSystem.applyPresetToScene(2, gameObjects);
    ImGui::SameLine(0, 4);
    if (ImGui::SmallButton("Stormy Sea"))   waterSystem.applyPresetToScene(3, gameObjects);

    ImGui::Dummy(ImVec2(0, 4));
    ImGui::PushItemWidth(-1.0f);
    ImGui::TextColored(C::TextSecondary, "Global Wave Amplitude Scale");
    Theme::GoldSliderFloat("WatWaveScl", &cfg.globalWaveScale, 0.0f, 3.0f, "%.2fx");

    ImGui::TextColored(C::TextSecondary, "Global Buoyancy Lift Scale");
    Theme::GoldSliderFloat("WatBuoyScl", &cfg.globalBuoyancyScale, 0.2f, 2.5f, "%.2fx");

    ImGui::TextColored(C::TextSecondary, "Min Splash Impact Speed (m/s)");
    Theme::GoldSliderFloat("WatSplSpd", &cfg.minSplashSpeed, 0.2f, 6.0f, "%.2f m/s");
    ImGui::PopItemWidth();

    ImGui::Dummy(ImVec2(0, 8));
    if (Theme::GoldOutlineButton("Launch Water Buoyancy & Splash Lab", ImVec2(-1.0f, 30.0f), true)) {
        act.spawnWaterLabScene = true;
    }
    ImGui::Dummy(ImVec2(0, 4));
    if (Theme::SecondaryButton("+ Spawn Water Volume Pool", ImVec2(-1.0f, 24.0f))) {
        act.spawnWaterPool = true;
    }

    ImGui::Dummy(ImVec2(0, 8));
    ImGui::Separator();
    ImGui::TextColored(C::GoldHover, "LIVE HYDRODYNAMICS TELEMETRY");
    ImGui::TextColored(C::TextPrimary, "Water Volumes   : %u (Max Wave %.2f m)", st.waterVolumeCount, st.maxWaveHeight);
    ImGui::TextColored(C::GoldPrimary, "Submerged Bodies: %u (Float: %u | Sink: %u)", st.submergedBodies, st.floatingBodies, st.sinkingBodies);
    ImGui::TextColored(C::TextSecondary, "Auto Splashes   : %llu | Tick: %.3f ms",
        static_cast<unsigned long long>(st.totalSplashes), st.tickMs);

    ImGui::End();
    return act;
}

} // namespace Cogent::Editor::UI
