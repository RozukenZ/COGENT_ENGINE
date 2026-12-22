#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ShaderStudioPanel.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include "../../Renderer/RayTracing/ReflectionPass.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

void ShaderStudioPanel::RenderImGui(
    bool* pOpen,
    Cogent::Renderer::SceneShaderStyle& style,
    int* viewportShadingMode,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    Cogent::Core::EngineSettings* engineSettings,
    const std::function<bool(const std::vector<char>&, const std::string&)>& onApplyCustomSpirv,
    const std::function<void()>& onRevertCustomShader,
    bool isCustomShaderLive)
{
    if (!pOpen || !*pOpen) return;

    if (!m_libraryLoaded) {
        m_customLib.loadFromDirectory("Assets/Shaders/Custom");
        m_libraryLoaded = true;
    }

    ImGui::SetNextWindowSizeConstraints(ImVec2(560.0f, 360.0f), ImVec2(FLT_MAX, FLT_MAX));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);

    if (!ImGui::Begin("Shader & LookDev Studio", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float totalH = ImGui::GetContentRegionAvail().y;
    const float rightW = (totalW > 620.0f) ? std::clamp(totalW * 0.34f, 275.0f, 355.0f) : std::max(240.0f, totalW * 0.48f);
    const float leftW  = std::max(160.0f, totalW - rightW);

    // =========================================================================
    // 1. LEFT PANE: VISUAL NODE GRAPH  |  CUSTOM GLSL SHADER CREATOR (FIX-110)
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##ShaderGraphCanvas", ImVec2(leftW, totalH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Top 2-Mode Tab Strip (Visual Node Graph | Custom GLSL Studio)
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 5.0f));
        ImGui::BeginChild("##ShdLeftTabs", ImVec2(leftW, 34.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImGui::SetCursorPos(ImVec2(8.0f, 5.0f));
            if (UI::OutlineButton("Visual Node Graph", ImVec2(148.0f, 24.0f), m_leftTab == 0)) m_leftTab = 0;
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("Custom GLSL Studio", ImVec2(158.0f, 24.0f), m_leftTab == 1)) {
                m_leftTab = 1;
                if (m_customLib.getEntries().empty()) {
                    m_customLib.createFromTemplate("HoloShield_Custom", 2);
                }
                if (m_customLib.getActiveShaderIndex() < 0 && !m_customLib.getEntries().empty()) {
                    m_customLib.setActiveShaderIndex(0);
                }
            }
            if (isCustomShaderLive) {
                ImGui::SameLine(0.0f, 10.0f);
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(C::Success, "CUSTOM SHADER LIVE");
                ImGui::SameLine(0.0f, 8.0f);
                if (UI::SecondaryButton("Revert Built-in", ImVec2(108.0f, 22.0f))) {
                    if (onRevertCustomShader) onRevertCustomShader();
                    if (onToast) onToast("Shader Reverted", "Restored built-in Deferred PBR pipeline", 0);
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();

        const float bodyH = std::max(120.0f, totalH - 34.0f);
        if (m_leftTab == 1) {
            // -----------------------------------------------------------------
            // [FIX-110] CUSTOM USER GLSL SHADER CREATOR, TEMPLATES & HOT-RELOAD
            // -----------------------------------------------------------------
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 6.0f));
            ImGui::BeginChild("##CustomShaderStudioBody", ImVec2(leftW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                // Row 1: Create New Shader From Starter Template
                ImGui::TextColored(C::GoldPrimary, "New Shader:");
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetNextItemWidth(std::clamp(leftW * 0.24f, 110.0f, 190.0f));
                ImGui::InputTextWithHint("##NewShdNm", "Shader name...", m_newShaderName, sizeof(m_newShaderName));
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetNextItemWidth(std::clamp(leftW * 0.30f, 130.0f, 210.0f));
                if (ImGui::BeginCombo("##NewShdTpl", Cogent::Renderer::CustomShaderLibrary::GetTemplateName(m_selectedTemplate))) {
                    for (int ti = 0; ti < Cogent::Renderer::CustomShaderLibrary::kTemplateCount; ++ti) {
                        bool sel = (m_selectedTemplate == ti);
                        if (ImGui::Selectable(Cogent::Renderer::CustomShaderLibrary::GetTemplateName(ti), sel)) {
                            m_selectedTemplate = ti;
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", Cogent::Renderer::CustomShaderLibrary::GetTemplateDescription(ti));
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::PrimaryButton("+ Create", ImVec2(82.0f, 22.0f))) {
                    int idx = m_customLib.createFromTemplate(m_newShaderName, m_selectedTemplate);
                    if (idx >= 0) {
                        m_loadedEditIdx = -1; // Force reload code buffer
                        if (onToast) onToast("Custom Shader Created", m_customLib.getEntries()[static_cast<size_t>(idx)].name, 0);
                    }
                }
                ImGui::Separator();

                const float splitH = std::max(100.0f, bodyH - 42.0f);
                const float libW   = std::clamp(leftW * 0.26f, 145.0f, 210.0f);
                const float editW  = std::max(140.0f, leftW - libW - 22.0f);

                // Left Column: User Custom Shader Library
                ImGui::BeginChild("##CustomShdLib", ImVec2(libW, splitH), true);
                {
                    ImGui::TextColored(C::GoldHover, "My Shaders (%zu)", m_customLib.getEntries().size());
                    ImGui::Separator();
                    int actIdx = m_customLib.getActiveShaderIndex();
                    auto& entries = m_customLib.getEntries();
                    for (int i = 0; i < static_cast<int>(entries.size()); ++i) {
                        ImGui::PushID(i);
                        bool sel = (i == actIdx);
                        if (ImGui::Selectable(entries[static_cast<size_t>(i)].name.c_str(), sel)) {
                            m_customLib.setActiveShaderIndex(i);
                            m_loadedEditIdx = -1;
                        }
                        ImGui::PopID();
                    }
                    ImGui::Dummy(ImVec2(0.0f, 8.0f));
                    ImGui::Separator();
                    const bool validSel = (actIdx >= 0 && actIdx < static_cast<int>(entries.size()));
                    ImGui::BeginDisabled(!validSel);
                    if (UI::SecondaryButton("Duplicate", ImVec2(-FLT_MIN, 22.0f))) {
                        int dup = m_customLib.duplicateShader(actIdx);
                        if (dup >= 0) m_loadedEditIdx = -1;
                    }
                    if (UI::SecondaryButton("Delete", ImVec2(-FLT_MIN, 22.0f))) {
                        m_customLib.deleteShader(actIdx);
                        m_loadedEditIdx = -1;
                    }
                    ImGui::EndDisabled();
                }
                ImGui::EndChild();

                ImGui::SameLine(0.0f, 6.0f);

                // Right Column: Live GLSL Code Editor + Compile & Hot-Reload
                ImGui::BeginChild("##CustomShdEditor", ImVec2(editW, splitH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                {
                    auto& entries = m_customLib.getEntries();
                    int actIdx = m_customLib.getActiveShaderIndex();
                    if (actIdx >= 0 && actIdx < static_cast<int>(entries.size())) {
                        auto& entry = entries[static_cast<size_t>(actIdx)];
                        if (m_loadedEditIdx != actIdx) {
                            snprintf(m_codeEditBuf, sizeof(m_codeEditBuf), "%s", entry.userCode.c_str());
                            m_loadedEditIdx = actIdx;
                        }

                        // Action toolbar
                        if (UI::PrimaryButton("Compile & Hot-Reload", ImVec2(168.0f, 24.0f))) {
                            entry.userCode = std::string(m_codeEditBuf);
                            m_customLib.saveShader(actIdx);
                            auto cres = Cogent::Renderer::CustomShaderLibrary::CompileUserSnippetToSPIRV(entry.userCode, entry.name);
                            entry.compiledOk     = cres.ok;
                            entry.lastCompileLog = cres.compilerLog;
                            entry.lastSpirvBytes = cres.spirvBytes.size();
                            m_lastCompileSuccess = cres.ok;
                            m_lastCompileStatus  = cres.compilerLog;
                            if (cres.ok && onApplyCustomSpirv) {
                                bool applied = onApplyCustomSpirv(cres.spirvBytes, entry.name);
                                if (applied && onToast) {
                                    onToast("Custom Shader Live", entry.name + " (" + std::to_string(cres.spirvBytes.size()) + " B SPIR-V)", 0);
                                } else if (!applied && onToast) {
                                    onToast("Pipeline Swap Failed", "Vulkan rejected custom SPIR-V", 1);
                                }
                            } else if (!cres.ok && onToast) {
                                onToast("GLSL Compile Error", "Check diagnostics below (engine safe)", 1);
                            }
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        if (UI::SecondaryButton("Save .glsl", ImVec2(80.0f, 24.0f))) {
                            entry.userCode = std::string(m_codeEditBuf);
                            if (m_customLib.saveShader(actIdx) && onToast) {
                                onToast("Shader Saved", entry.filePath, 0);
                            }
                        }
                        ImGui::SameLine(0.0f, 6.0f);
                        if (UI::SecondaryButton("Reset Template", ImVec2(108.0f, 24.0f))) {
                            entry.userCode = Cogent::Renderer::CustomShaderLibrary::GetTemplateSnippet(entry.templateId);
                            snprintf(m_codeEditBuf, sizeof(m_codeEditBuf), "%s", entry.userCode.c_str());
                        }

                        const float logH  = 64.0f;
                        const float codeH = std::max(80.0f, splitH - 34.0f - logH - 8.0f);
                        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
                        if (ImGui::InputTextMultiline("##CustomGLSLCode", m_codeEditBuf, sizeof(m_codeEditBuf),
                                                      ImVec2(editW - 4.0f, codeH), ImGuiInputTextFlags_AllowTabInput)) {
                            entry.userCode = std::string(m_codeEditBuf);
                        }
                        if (Theme::GetFonts().mono) ImGui::PopFont();

                        // Live Compiler Output / Diagnostics Console
                        ImGui::BeginChild("##ShdCompLog", ImVec2(editW - 4.0f, logH), true);
                        if (m_lastCompileStatus.empty()) {
                            ImGui::TextColored(C::TextMuted, "Ready. Edit EvaluateCustomShader(SurfaceInput s) & click Compile & Hot-Reload.");
                        } else {
                            ImGui::TextColored(m_lastCompileSuccess ? C::Success : C::Danger, "%s", m_lastCompileStatus.c_str());
                        }
                        ImGui::EndChild();
                    } else {
                        ImGui::TextColored(C::TextMuted, "Click '+ Create' above to create your own custom GLSL shader from a template.");
                    }
                }
                ImGui::EndChild();
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        } else {
            // -----------------------------------------------------------------
            // VISUAL NODE-FLOW SHADER GRAPH (Existing interactive graph!)
            // -----------------------------------------------------------------
            ImGui::BeginChild("##ShaderGraphInner", ImVec2(leftW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 cMin = ImGui::GetCursorScreenPos();
        ImVec2 cSz  = ImGui::GetContentRegionAvail();
        cSz.x = std::max(80.0f, cSz.x);
        cSz.y = std::max(80.0f, cSz.y);
        ImVec2 cMax(cMin.x + cSz.x, cMin.y + cSz.y);
        dl->PushClipRect(cMin, cMax, true);

        // Background + Dot Grid
        dl->AddRectFilled(cMin, cMax, C::ToU32(C::Hex(0x0E1015)));
        if (m_showGrid) {
            float step = std::max(14.0f, 24.0f * m_graphZoom);
            float ox = std::fmod(m_graphPan.x, step);
            float oy = std::fmod(m_graphPan.y, step);
            ImU32 dotCol = C::ToU32(C::Hex(0x262B36));
            for (float gx = ox; gx < cSz.x; gx += step) {
                for (float gy = oy; gy < cSz.y; gy += step) {
                    dl->AddRectFilled(ImVec2(cMin.x + gx, cMin.y + gy), ImVec2(cMin.x + gx + 1.5f, cMin.y + gy + 1.5f), dotCol);
                }
            }
        }

        // Pan (MMB or RMB drag) & Zoom (Wheel)
        ImGuiIO& io = ImGui::GetIO();
        bool canvasHov = ImGui::IsWindowHovered() &&
            io.MousePos.x >= cMin.x && io.MousePos.x <= cMax.x &&
            io.MousePos.y >= cMin.y && io.MousePos.y <= cMax.y;
        if (canvasHov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
                m_graphPan.x += io.MouseDelta.x;
                m_graphPan.y += io.MouseDelta.y;
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                m_graphZoom = std::clamp(m_graphZoom + io.MouseWheel * 0.1f, 0.65f, 1.50f);
            }
        }

        auto toScreen = [&](float gx, float gy) -> ImVec2 {
            return ImVec2(cMin.x + m_graphPan.x + gx * m_graphZoom, cMin.y + m_graphPan.y + gy * m_graphZoom);
        };

        struct GraphNode {
            const char* title;
            const char* subtitle;
            ImVec2      pos;
            ImVec2      size;
            ImVec4      accent;
            bool        active;
        };

        char litSub[64];
        snprintf(litSub, sizeof(litSub), "%s", Cogent::Renderer::SceneShaderStyle::ShaderModelLabel(style.shaderPreset));
        const bool isSuperReal = (style.shaderPreset == static_cast<int>(Cogent::Renderer::SceneShaderPreset::SuperRealistic));
        char rimSub[64];
        if (isSuperReal) snprintf(rimSub, sizeof(rimSub), "Coat %.2f | SSS %.2f", style.clearCoatStrength, style.sssWrapStrength);
        else             snprintf(rimSub, sizeof(rimSub), "Rim %.2f | Spec %.2f", style.rimStrength, style.hairSpecStrength);
        char outSub[64];
        if (style.outlineEnabled) snprintf(outSub, sizeof(outSub), "ACTIVE (%.2f px)", style.outlineWidth);
        else                      snprintf(outSub, sizeof(outSub), "BYPASSED (Off)");
        char grdSub[64];
        snprintf(grdSub, sizeof(grdSub), "Sat %.2f | Con %.2f", style.colorSaturation, style.colorContrast);

        GraphNode nodes[5] = {
            { "1. GBuffer Inputs",      "Albedo / Normal / Depth / SSAO", ImVec2( 16.0f, 110.0f), ImVec2(172.0f,  98.0f), C::InfoCyan,    true },
            { "2. Lighting Model",      litSub,                           ImVec2(226.0f,  52.0f), ImVec2(188.0f, 126.0f), C::GoldPrimary, true },
            { isSuperReal ? "3. Clear Coat & SSS" : "3. Rim & Highlights",
              rimSub, ImVec2(226.0f, 212.0f), ImVec2(188.0f,  94.0f),
              C::Hex(0xE879F9), isSuperReal ? (style.clearCoatStrength > 0.01f || style.sssWrapStrength > 0.01f) : (style.rimStrength > 0.01f || style.hairSpecStrength > 0.01f) },
            { "4. Edge Outline Pass",   outSub,                           ImVec2(458.0f, 110.0f), ImVec2(178.0f,  98.0f), style.outlineEnabled ? C::Success : C::TextMuted, style.outlineEnabled },
            { "5. Grade & HDR Output",  grdSub,                           ImVec2(674.0f, 110.0f), ImVec2(174.0f,  98.0f), C::GoldHover,   true }
        };

        // Helper to draw live bezier data-flow wires
        const float pulseT = static_cast<float>(std::fmod(ImGui::GetTime() * 0.65, 1.0));
        auto drawWire = [&](ImVec2 p0, ImVec2 p1, const ImVec4& col, bool activeFlow) {
            float dx = std::max(36.0f * m_graphZoom, std::abs(p1.x - p0.x) * 0.45f);
            ImVec2 c1(p0.x + dx, p0.y);
            ImVec2 c2(p1.x - dx, p1.y);
            ImVec4 wCol = activeFlow ? col : ImVec4(col.x, col.y, col.z, 0.30f);
            dl->AddBezierCubic(p0, c1, c2, p1, C::ToU32(wCol), activeFlow ? 2.4f : 1.5f);
            if (activeFlow) {
                // Subtle traveling signal bead showing live GPU pipeline flow
                float u = pulseT;
                float iu = 1.0f - u;
                ImVec2 pt(
                    iu*iu*iu*p0.x + 3*iu*iu*u*c1.x + 3*iu*u*u*c2.x + u*u*u*p1.x,
                    iu*iu*iu*p0.y + 3*iu*iu*u*c1.y + 3*iu*u*u*c2.y + u*u*u*p1.y);
                dl->AddCircleFilled(pt, 3.2f * m_graphZoom, C::ToU32(C::GoldHover), 10);
            }
        };

        auto outPin = [&](int idx, float yFrac) -> ImVec2 {
            return toScreen(nodes[idx].pos.x + nodes[idx].size.x, nodes[idx].pos.y + nodes[idx].size.y * yFrac);
        };
        auto inPin = [&](int idx, float yFrac) -> ImVec2 {
            return toScreen(nodes[idx].pos.x, nodes[idx].pos.y + nodes[idx].size.y * yFrac);
        };

        // Draw Pipeline Connections: GBuffer -> Lighting, GBuffer -> Rim/Hair, Lighting -> Outline, Rim -> Outline, Outline -> Output
        drawWire(outPin(0, 0.38f), inPin(1, 0.45f), C::InfoCyan, true);
        drawWire(outPin(0, 0.72f), inPin(2, 0.50f), C::Hex(0xE879F9), nodes[2].active);
        drawWire(outPin(1, 0.52f), inPin(3, 0.38f), C::GoldPrimary, true);
        drawWire(outPin(2, 0.50f), inPin(3, 0.72f), C::Hex(0xE879F9), nodes[2].active);
        drawWire(outPin(3, 0.52f), inPin(4, 0.52f), style.outlineEnabled ? C::Success : C::GoldPrimary, true);

        // Render Nodes
        for (int ni = 0; ni < 5; ++ni) {
            const auto& nd = nodes[ni];
            ImVec2 nMin = toScreen(nd.pos.x, nd.pos.y);
            ImVec2 nMax = toScreen(nd.pos.x + nd.size.x, nd.pos.y + nd.size.y);
            float hdrH = 24.0f * m_graphZoom;
            bool isSel = (m_selectedNodeIdx == ni);

            // Node card drop shadow & body
            dl->AddRectFilled(ImVec2(nMin.x + 3, nMin.y + 4), ImVec2(nMax.x + 3, nMax.y + 4), IM_COL32(0, 0, 0, 110), 6.0f);
            dl->AddRectFilled(nMin, nMax, C::ToU32(C::SurfaceL1), 6.0f);
            dl->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + hdrH),
                C::ToU32(ImVec4(nd.accent.x * 0.25f, nd.accent.y * 0.25f, nd.accent.z * 0.25f, 0.95f)), 6.0f, ImDrawFlags_RoundCornersTop);
            dl->AddRect(nMin, nMax, C::ToU32(isSel ? C::GoldPrimary : C::BorderDefault), 6.0f, 0, isSel ? 2.0f : 1.0f);

            // Input & Output pins
            if (ni > 0) dl->AddCircleFilled(inPin(ni, 0.50f), 4.5f * m_graphZoom, C::ToU32(nd.accent), 10);
            if (ni < 4) dl->AddCircleFilled(outPin(ni, 0.50f), 4.5f * m_graphZoom, C::ToU32(nd.accent), 10);

            // Text
            dl->AddText(ImVec2(nMin.x + 8.0f * m_graphZoom, nMin.y + 5.0f * m_graphZoom), C::ToU32(C::TextPrimary), nd.title);
            dl->AddText(ImVec2(nMin.x + 8.0f * m_graphZoom, nMin.y + hdrH + 8.0f * m_graphZoom), C::ToU32(nd.active ? nd.accent : C::TextMuted), nd.subtitle);

            // Live Cel-Ramp / Shadow-Tint Preview Swatch Bar inside Node 2 ("Lighting Model")!
            if (ni == 1) {
                ImVec2 barMin(nMin.x + 8.0f * m_graphZoom, nMax.y - 26.0f * m_graphZoom);
                ImVec2 barMax(nMax.x - 8.0f * m_graphZoom, nMax.y - 10.0f * m_graphZoom);
                const int segs = 20;
                float segW = (barMax.x - barMin.x) / static_cast<float>(segs);
                for (int s = 0; s < segs; ++s) {
                    float t = static_cast<float>(s) / static_cast<float>(segs - 1);
                    float ramp = t;
                    if (style.shaderPreset == 2 || style.shaderPreset == 4 || style.shaderPreset == 5) {
                        float sc = std::clamp(t - style.celThreshold, 0.0f, 1.0f) * static_cast<float>(style.celBands);
                        float bi = std::floor(sc);
                        float fr = sc - bi;
                        float sm = std::clamp(style.celSmoothness * static_cast<float>(style.celBands), 0.01f, 0.49f);
                        float bf = std::clamp((fr - (0.5f - sm)) / std::max(2.0f * sm, 0.001f), 0.0f, 1.0f);
                        ramp = std::clamp((bi + bf) / static_cast<float>(style.celBands), 0.0f, 1.0f);
                    }
                    ImVec4 col(
                        style.shadowTint[0] + (1.0f - style.shadowTint[0]) * ramp,
                        style.shadowTint[1] + (1.0f - style.shadowTint[1]) * ramp,
                        style.shadowTint[2] + (1.0f - style.shadowTint[2]) * ramp, 1.0f);
                    dl->AddRectFilled(ImVec2(barMin.x + s * segW, barMin.y), ImVec2(barMin.x + (s + 1) * segW + 0.5f, barMax.y), C::ToU32(col));
                }
                dl->AddRect(barMin, barMax, C::ToU32(C::BorderDefault), 2.0f);
            }

            // Click selection on node
            if (canvasHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left) &&
                io.MousePos.x >= nMin.x && io.MousePos.x <= nMax.x &&
                io.MousePos.y >= nMin.y && io.MousePos.y <= nMax.y) {
                m_selectedNodeIdx = ni;
            }
        }

        // Top-Left Status Badge
        dl->AddRectFilled(ImVec2(cMin.x + 8.0f, cMin.y + 8.0f), ImVec2(cMin.x + 258.0f, cMin.y + 42.0f), C::ToU32(C::Hex(0x0B0C0E, 0.80f)), 4.0f);
        dl->AddText(ImVec2(cMin.x + 14.0f, cMin.y + 11.0f), C::ToU32(C::TextMuted), "SCENE SHADER PIPELINE GRAPH (LIVE GPU)");
        dl->AddText(ImVec2(cMin.x + 14.0f, cMin.y + 25.0f), C::ToU32(C::GoldHover), style.styleName.c_str());

        // Bottom-Right Quick View Fit Controls
        ImGui::SetCursorScreenPos(ImVec2(cMax.x - 118.0f, cMax.y - 30.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
        if (UI::OutlineButton("Grid", ImVec2(44.0f, 22.0f), m_showGrid)) m_showGrid = !m_showGrid;
        ImGui::SameLine();
        if (UI::SecondaryButton("Fit View", ImVec2(62.0f, 22.0f))) {
            m_graphPan = ImVec2(24.0f, 36.0f);
            m_graphZoom = std::clamp((cSz.x - 40.0f) / 860.0f, 0.65f, 1.15f);
        }
        ImGui::PopStyleVar();

        dl->PopClipRect();
            }
            ImGui::EndChild();
        } // end if (m_leftTab == 1) else Visual Node Graph
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 2. RIGHT PANE: LOOKDEV GALLERY, .CSHADER SAVE/LOAD & LIVE PARAMETERS
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##ShaderStudioRight", ImVec2(rightW, totalH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        UI::StudioHeader(UI::Icons::Light, "Shader & LookDev");

        // Save / Load .cshader Presets
        {
            const float halfW = std::max(64.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
            if (UI::OutlineButton("Save .cshader...", ImVec2(halfW, 24.0f), true)) {
                std::string path = Cogent::Platform::PickShaderPresetFileNative(true);
                if (!path.empty()) {
                    if (style.saveToFile(path)) {
                        m_lastFilePath = path;
                        if (onToast) onToast("Shader Saved", std::filesystem::path(path).filename().string(), 0);
                    } else if (onToast) {
                        onToast("Save Failed", "Could not write .cshader file", 1);
                    }
                }
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("Load .cshader...", ImVec2(halfW, 24.0f), false)) {
                std::string path = Cogent::Platform::PickShaderPresetFileNative(false);
                if (!path.empty()) {
                    if (style.loadFromFile(path)) {
                        m_lastFilePath = path;
                        if (viewportShadingMode && *viewportShadingMode != 2) *viewportShadingMode = 2;
                        if (onToast) onToast("Shader Loaded", style.styleName, 0);
                    } else if (onToast) {
                        onToast("Load Failed", "Invalid .cshader file", 1);
                    }
                }
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
        }

        // Scrollable Studio Parameter Groups
        UI::BeginStickyScrollBody("##ShaderStudioScroll", 46.0f);
        {
            // 1. 1-Click LookDev Preset Gallery (7 Unity/URP-inspired Game Visual Styles)
            if (UI::StudioGroupBegin("ShdGallery", "1-Click LookDev Preset Gallery", true)) {
                const float colW = std::max(80.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                for (int gi = 0; gi < Cogent::Renderer::SceneShaderStyle::GalleryPresetCount(); ++gi) {
                    if (gi % 2 == 1) ImGui::SameLine(0.0f, 6.0f);
                    bool active = (style.styleName == Cogent::Renderer::SceneShaderStyle::GalleryPresetName(gi));
                    if (UI::OutlineButton(Cogent::Renderer::SceneShaderStyle::GalleryPresetName(gi), ImVec2(colW, 24.0f), active)) {
                        style.applyGalleryPreset(gi);
                        m_selectedGalleryIdx = gi;
                        if (viewportShadingMode && *viewportShadingMode != 2) *viewportShadingMode = 2;
                        if (onToast) onToast("Shader Style Applied", style.styleName, 0);
                    }
                }
            }
            UI::StudioGroupEnd();

            // 1B. [FIX-110] Ray Tracing & Reflection Light Bounce Controls
            if (engineSettings && UI::StudioGroupBegin("ShdRTBounces", "Ray Tracing & Light Bounces", true)) {
                if (UI::BeginPropertyTable("##ShdRTTbl")) {
                    UI::PropertyRow("Ray Tracing");
                    UI::ToggleSwitch("##ShdRTOn", &engineSettings->rayTracing);

                    UI::PropertyRow("Refl Bounces");
                    if (UI::GoldSliderInt("ShdRTReflB", &engineSettings->rtReflectionBounces, 1, 4, "%d bounce(s)")) {
                        Cogent::Renderer::RT::ReflectionPass::ReflectionMaxBounces() = engineSettings->rtReflectionBounces;
                        engineSettings->Save("engine_settings.cfg");
                    }

                    UI::PropertyRow("Path Tracing");
                    if (UI::ToggleSwitch("##ShdPTOn", &engineSettings->enablePathTracing)) {
                        engineSettings->debugViewMode = engineSettings->enablePathTracing ? 10 : 0;
                    }

                    UI::PropertyRow("PT Bounces");
                    if (UI::GoldSliderInt("ShdPTBnc", &engineSettings->pathTraceMaxBounces, 1, 8, "%d bounce(s)")) {
                        engineSettings->Save("engine_settings.cfg");
                    }

                    UI::PropertyRow("GI Bounces");
                    if (UI::GoldSliderInt("ShdGIBnc", &engineSettings->giDiffuseBounces, 1, 4, "%d bounce(s)")) {
                        engineSettings->Save("engine_settings.cfg");
                    }
                    UI::EndPropertyTable();
                }
                const int totalCost = engineSettings->rtReflectionBounces + (engineSettings->enablePathTracing ? engineSettings->pathTraceMaxBounces : 0);
                const char* tier = (totalCost <= 2) ? "Low-Spec Friendly" : ((totalCost <= 5) ? "Balanced" : "High / Cinematic");
                ImGui::TextColored(C::TextMuted, "Light Bounce Profile: %s (Refl=%d, PT=%d, GI=%d)",
                    tier, engineSettings->rtReflectionBounces, engineSettings->pathTraceMaxBounces, engineSettings->giDiffuseBounces);
            }
            if (engineSettings) UI::StudioGroupEnd();

            // 2. Core Lighting Model
            if (UI::StudioGroupBegin("ShdModel", "Lighting Model", true)) {
                if (UI::BeginPropertyTable("##ShdModTbl")) {
                    /* [OLD CODE - Fix-46 used game-specific model names]
                    const char* modelOpts[5] = {
                        "Realistic AAA PBR", "Anime Cel-Toon (HSR)", "Studio MatCap", "Ghibli Painterly", "Retro PS1 Dither"
                    };
                    */
                    const char* modelOpts[6] = {
                        "Realistic (Standard PBR)",
                        "Super Realistic (Cinematic)",
                        "Animation / Toon",
                        "Studio Clay / MatCap",
                        "Painterly / Illustration",
                        "Retro / Low-Bit"
                    };
                    UI::PropertyRow("Model");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::Combo("##ShdModCmb", &style.shaderPreset, modelOpts, 6)) {
                        style.styleName = std::string("Custom ") + modelOpts[std::clamp(style.shaderPreset, 0, 5)];
                        if (style.shaderPreset == 1 && style.clearCoatStrength < 0.01f && style.sssWrapStrength < 0.01f) {
                            style.clearCoatStrength = 0.65f;
                            style.sssWrapStrength   = 0.30f;
                        }
                        if (viewportShadingMode && *viewportShadingMode != 2) *viewportShadingMode = 2;
                    }
                    if (style.shaderPreset == 1) {
                        // [FIX-52] Super Realistic Cinematic PBR controls (Disney Clear Coat + Dielectric SSS Wrap)
                        UI::PropertyRow("Clear Coat");
                        UI::GoldSliderFloat("ShdCC", &style.clearCoatStrength, 0.0f, 1.5f, "%.2f");
                        UI::PropertyRow("SSS Wrap");
                        UI::GoldSliderFloat("ShdSSS", &style.sssWrapStrength, 0.0f, 1.0f, "%.2f");
                    } else if (style.shaderPreset == 2 || style.shaderPreset == 4 || style.shaderPreset == 5) {
                        UI::PropertyRow("Cel Bands");
                        UI::GoldSliderInt("ShdBands", &style.celBands, 2, 6, "%d bands");
                        UI::PropertyRow("Threshold");
                        UI::GoldSliderFloat("ShdThr", &style.celThreshold, -0.45f, 0.45f, "%.2f");
                        UI::PropertyRow("Smoothness");
                        UI::GoldSliderFloat("ShdSm", &style.celSmoothness, 0.005f, 0.35f, "%.3f");
                    }
                    if (style.shaderPreset >= 2) {
                        UI::PropertyRow("Shadow Tint");
                        ImGui::ColorEdit3("##ShdTint", style.shadowTint, ImGuiColorEditFlags_NoInputs);
                    }
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            // 3. Rim Light & Stylized Highlights
            if (UI::StudioGroupBegin("ShdRimHair", "Rim & Stylized Highlights", m_selectedNodeIdx == 2 || style.shaderPreset == 2)) {
                if (UI::BeginPropertyTable("##ShdRimTbl")) {
                    if (style.shaderPreset != 1) {
                        UI::PropertyRow("Soft Shadow");
                        UI::GoldSliderFloat("ShdFaceSm", &style.faceShadowSmooth, 0.0f, 1.0f, "%.2f");
                        UI::PropertyRow("Spec Ring");
                        UI::GoldSliderFloat("ShdHairSp", &style.hairSpecStrength, 0.0f, 2.0f, "%.2f");
                    }
                    UI::PropertyRow("Rim Power");
                    UI::GoldSliderFloat("ShdRimPow", &style.rimPower, 1.0f, 10.0f, "%.1f");
                    UI::PropertyRow("Rim Strength");
                    UI::GoldSliderFloat("ShdRimStr", &style.rimStrength, 0.0f, 2.0f, "%.2f");
                    UI::PropertyRow("Rim Color");
                    ImGui::ColorEdit3("##ShdRimCol", style.rimColor, ImGuiColorEditFlags_NoInputs);
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            // 4. Shimmer-Free Depth + Normal Edge Outline Pass
            if (UI::StudioGroupBegin("ShdOutline", "Edge Outline Pass", m_selectedNodeIdx == 3 || style.outlineEnabled)) {
                if (UI::BeginPropertyTable("##ShdOutTbl")) {
                    UI::PropertyRow("Enable");
                    UI::ToggleSwitch("##ShdOutOn", &style.outlineEnabled);
                    if (style.outlineEnabled) {
                        UI::PropertyRow("Width (px)");
                        UI::GoldSliderFloat("ShdOutW", &style.outlineWidth, 0.4f, 3.5f, "%.2f px");
                        UI::PropertyRow("Ink Color");
                        ImGui::ColorEdit3("##ShdOutCol", style.outlineColor, ImGuiColorEditFlags_NoInputs);
                    }
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();

            // 5. Final Color Grading
            if (UI::StudioGroupBegin("ShdGrade", "Color Grading", m_selectedNodeIdx == 4)) {
                if (UI::BeginPropertyTable("##ShdGrdTbl")) {
                    UI::PropertyRow("Saturation");
                    UI::GoldSliderFloat("ShdSat", &style.colorSaturation, 0.0f, 2.0f, "%.2f");
                    UI::PropertyRow("Contrast");
                    UI::GoldSliderFloat("ShdCon", &style.colorContrast, 0.5f, 1.8f, "%.2f");
                    UI::EndPropertyTable();
                }
            }
            UI::StudioGroupEnd();
        }
        UI::EndStickyScrollBodyAndBeginFooter();

        // Sticky Gold Primary Footer CTA
        if (UI::StudioStickyFooterCTA("Reset to Realistic PBR")) {
            style.applyGalleryPreset(0);
            m_selectedGalleryIdx = 0;
            if (onToast) onToast("Shader Reset", "Restored Realistic (Standard PBR)", 0);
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
