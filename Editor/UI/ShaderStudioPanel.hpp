#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <imgui.h>
#include "../../Renderer/ShaderStyleConfig.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-46 / FIX-52] Global Universal Scene Shader & LookDev Studio
// 2-Pane Responsive Studio: Interactive Visual Node-Flow Graph | LookDev Presets & Live Controls
// Supports 6 Global Shader Models (Realistic PBR / Super Realistic / Animation Toon / Studio Clay / Painterly / Retro) + Edge Outlines + .cshader Save/Load
// ============================================================================
class ShaderStudioPanel {
public:
    void RenderImGui(
        bool* pOpen,
        Cogent::Renderer::SceneShaderStyle& style,
        int* viewportShadingMode = nullptr,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

private:
    int    m_selectedGalleryIdx = 0; // 0..6 LookDev Gallery selection highlight
    int    m_selectedNodeIdx    = 1; // 0=GBuffer, 1=LightingModel, 2=RimHair, 3=Outline, 4=Output
    ImVec2 m_graphPan           = ImVec2(24.0f, 36.0f);
    float  m_graphZoom          = 1.0f;
    bool   m_showGrid           = true;
    std::string m_lastFilePath;
};

} // namespace Cogent::Editor::UI
