#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "VFXPanel.hpp"
#include "ThemeTokens.hpp"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cstdio>

namespace Cogent::Editor::UI {

using namespace Cogent::Renderer::VFX;

void VFXPanel::RenderImGui(
    VFXSystem& vfxSystem,
    const std::vector<GameObject>& gameObjects,
    int selectedIndex
) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("VFX Studio", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    auto& cfg = vfxSystem.getConfig();
    const float topBarH = 36.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // --- 1. TOP VFX STUDIO BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##VFXTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(12.0f, 8.0f));
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldPrimary, "GPU VFX STUDIO");
        if (Theme::GetFonts().semibold) ImGui::PopFont();

        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(C::TextMuted, "Vulkan Compute SSBO  |  Active: %u / %u  |  1 Dispatch + 1 Draw",
            vfxSystem.getActiveParticleCount(), MAX_VFX_PARTICLES);

        float rX = std::max(ImGui::GetCursorPosX() + 12.0f, totalW - 336.0f);
        ImGui::SetCursorPos(ImVec2(rX, 6.0f));
        if (cfg.enabled) {
            if (Theme::GoldCTAButton("VFX: ON", ImVec2(76.0f, 24.0f))) cfg.enabled = false;
        } else {
            if (Theme::GoldOutlineButton("VFX: OFF", ImVec2(76.0f, 24.0f), false)) { cfg.enabled = true; vfxSystem.requestBurst(); }
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::GoldOutlineButton("Burst!", ImVec2(64.0f, 24.0f), false)) {
            cfg.enabled = true;
            vfxSystem.requestBurst();
            if (onNotify) onNotify("GPU VFX Burst", std::to_string(cfg.particleCount) + " HDR particles emitted", 0);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Stress 50K", ImVec2(86.0f, 24.0f))) {
            vfxSystem.applyPreset(VFXPresetId::GoldSparks, false);
            cfg.particleCount = 50000;
            cfg.enabled = true;
            vfxSystem.requestBurst();
            if (onNotify) onNotify("GPU VFX 50K Stress", "50,000 Vulkan Compute particles active!", 0);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Attach Sel", ImVec2(80.0f, 24.0f))) {
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                cfg.attachedActorIdx = selectedIndex;
                cfg.emitterPos = glm::vec3(gameObjects[selectedIndex].model[3]);
                cfg.enabled = true;
                if (onNotify) onNotify("VFX Emitter Attached", "Following " + gameObjects[selectedIndex].name, 0);
            } else {
                cfg.attachedActorIdx = -1;
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float bodyH = std::max(70.0f, totalH - topBarH);
    const float leftW = std::min(210.0f, totalW * 0.28f);
    const float rightW = std::max(160.0f, totalW - leftW);

    // --- 2. LEFT: 5 STUDIO VFX PRESETS ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##VFXPresets", ImVec2(leftW, bodyH), true);
    {
        ImGui::TextColored(C::GoldHover, "VFX PRESETS");
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 4));

        struct PresetDesc { VFXPresetId id; const char* name; const char* sub; };
        const PresetDesc presets[5] = {
            { VFXPresetId::GoldSparks,   "Gold Sparks",   "HDR metallic swirl + bounce" },
            { VFXPresetId::EmberFire,    "Ember Fire",    "Buoyant flame + turbulence" },
            { VFXPresetId::ArcanePortal, "Arcane Portal", "Cyan/violet vortex ring" },
            { VFXPresetId::HeavySmoke,   "Heavy Smoke",   "Drifting volumetric puffs" },
            { VFXPresetId::CyberSnow,    "Cyber Snow",    "Wide ambient crystal fall" }
        };

        for (const auto& p : presets) {
            bool active = (cfg.presetId == static_cast<int>(p.id));
            if (Theme::GoldOutlineButton(p.name, ImVec2(-1.0f, 26.0f), active)) {
                vfxSystem.applyPreset(p.id, false);
                cfg.enabled = true;
                vfxSystem.requestBurst();
                if (onNotify) onNotify("VFX Preset Applied", p.name, 0);
            }
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.sub);
            ImGui::Dummy(ImVec2(0, 3));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // --- 3. RIGHT: LIVE GPU COMPUTE PARAMETER INSPECTOR (3-Column Grid) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 8.0f));
    ImGui::BeginChild("##VFXParams", ImVec2(rightW, bodyH), false);
    {
        if (ImGui::BeginTable("##VFXTable", 3, ImGuiTableFlags_SizingStretchSame)) {
            ImGui::TableNextRow();

            // Column 1: Emission & Shape
            ImGui::TableSetColumnIndex(0);
            ImGui::TextColored(C::GoldHover, "EMISSION & SHAPE");
            ImGui::PushItemWidth(-1.0f);
            int pCount = static_cast<int>(cfg.particleCount);
            if (ImGui::SliderInt("##VfxCnt", &pCount, 256, static_cast<int>(MAX_VFX_PARTICLES), "%d particles")) {
                cfg.particleCount = static_cast<uint32_t>(std::clamp(pCount, 256, static_cast<int>(MAX_VFX_PARTICLES)));
            }
            if (cfg.attachedActorIdx >= 0 && cfg.attachedActorIdx < static_cast<int>(gameObjects.size())) {
                ImGui::TextColored(C::GoldPrimary, "Following: %s", gameObjects[cfg.attachedActorIdx].name.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Detach")) cfg.attachedActorIdx = -1;
            } else {
                ImGui::DragFloat3("Origin##VfxPos", glm::value_ptr(cfg.emitterPos), 0.1f, -50.0f, 50.0f, "%.1f");
            }
            Theme::GoldSliderFloat("EmitRadius", &cfg.emitRadius, 0.05f, 8.0f, "Radius %.2fm");
            Theme::GoldSliderFloat("StartSize",  &cfg.startSize,  0.01f, 0.80f, "StartSz %.3f");
            Theme::GoldSliderFloat("EndSize",    &cfg.endSize,    0.005f, 1.00f, "EndSz %.3f");
            ImGui::PopItemWidth();

            // Column 2: GPU Forces & Motion
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(C::GoldHover, "GPU FORCES & TURBULENCE");
            ImGui::PushItemWidth(-1.0f);
            ImGui::DragFloat3("Vel##VfxVel", glm::value_ptr(cfg.baseVelocity), 0.1f, -20.0f, 20.0f, "%.1f");
            Theme::GoldSliderFloat("Spread",     &cfg.velocitySpread, 0.0f, 12.0f, "Spread %.2f");
            Theme::GoldSliderFloat("GravityZ",   &cfg.gravityZ,      -20.0f, 10.0f, "GravZ %.2f");
            Theme::GoldSliderFloat("Swirl",      &cfg.swirlStrength, -12.0f, 12.0f, "Swirl %.2f");
            Theme::GoldSliderFloat("Turbulence", &cfg.turbulence,     0.0f, 8.0f, "Turb %.2f");
            Theme::GoldSliderFloat("Bounce",     &cfg.floorBounce,    0.0f, 0.95f, "Bounce %.2f");
            ImGui::PopItemWidth();

            // Column 3: HDR Color & Lifetime
            ImGui::TableSetColumnIndex(2);
            ImGui::TextColored(C::GoldHover, "HDR BLOOM & LIFETIME");
            ImGui::PushItemWidth(-1.0f);
            ImGui::ColorEdit3("Start##VfxC0", glm::value_ptr(cfg.colorStart));
            ImGui::ColorEdit3("End##VfxC1",   glm::value_ptr(cfg.colorEnd));
            Theme::GoldSliderFloat("BloomBoost", &cfg.hdrBloomBoost, 0.2f, 10.0f, "HDR x%.2f");
            Theme::GoldSliderFloat("MinLife",    &cfg.minLife,       0.15f, 6.0f, "MinLife %.2fs");
            Theme::GoldSliderFloat("MaxLife",    &cfg.maxLife,       0.25f, 8.0f, "MaxLife %.2fs");
            ImGui::PopItemWidth();

            ImGui::EndTable();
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
