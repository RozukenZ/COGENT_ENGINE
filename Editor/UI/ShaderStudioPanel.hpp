#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include <imgui.h>
#include "../../Core/EngineSettings.hpp"
#include "../../Renderer/ShaderStyleConfig.hpp"
#include "../../Renderer/CustomShaderLibrary.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-46 / FIX-52 / FIX-110] Global Universal Scene Shader & LookDev Studio
// 2-Pane Responsive Studio:
//   Left  : Visual Node-Flow Graph  |  Custom GLSL Shader Creator (6 Templates + Runtime SPIR-V Hot-Reload)
//   Right : 1-Click LookDev Presets |  Ray Tracing & Light Bounce Controls (1..4 Refl, 1..8 PT, 1..4 GI) | Parameters
// ============================================================================
class ShaderStudioPanel {
public:
    void RenderImGui(
        bool* pOpen,
        Cogent::Renderer::SceneShaderStyle& style,
        int* viewportShadingMode = nullptr,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        Cogent::Core::EngineSettings* engineSettings = nullptr,
        const std::function<bool(const std::vector<char>&, const std::string&)>& onApplyCustomSpirv = nullptr,
        const std::function<void()>& onRevertCustomShader = nullptr,
        bool isCustomShaderLive = false
    );

    Cogent::Renderer::CustomShaderLibrary& GetCustomLibrary() { return m_customLib; }

private:
    int    m_leftTab            = 0; // 0=Visual Node Graph, 1=Custom GLSL Studio
    int    m_selectedGalleryIdx = 0;
    int    m_selectedNodeIdx    = 1;
    ImVec2 m_graphPan           = ImVec2(24.0f, 36.0f);
    float  m_graphZoom          = 1.0f;
    bool   m_showGrid           = true;
    std::string m_lastFilePath;

    // [FIX-110] Custom User Shader Creator & GLSL Editor State
    Cogent::Renderer::CustomShaderLibrary m_customLib;
    bool   m_libraryLoaded      = false;
    int    m_selectedTemplate   = 2; // Default starter template: Fresnel Hologram / Energy
    char   m_newShaderName[64]  = "MyCustomShader";
    char   m_codeEditBuf[16384] = "";
    int    m_loadedEditIdx      = -1;
    std::string m_lastCompileStatus;
    bool   m_lastCompileSuccess = false;
};

} // namespace Cogent::Editor::UI
