#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "../../Core/Types.hpp"
#include "../../Physics/WaterSystem.hpp"
#include "../../Physics/WindSystem.hpp"

namespace Cogent::Editor::UI {

struct AeroWaterDockActions {
    bool launchWindTunnelScene = false;
    bool launchWaterLabScene   = false;
    bool spawnWaterPool        = false;
};

// ============================================================================
// Dock #10 — Aerodynamics & Water/Fluid Interaction Lab (Mode: World — Ref #10)
// 2-Pane Responsive Dock: 3D Flow Simulation Viewport | 5-Layer Aero/Water Studio
// ============================================================================
class AeroWaterDock {
public:
    AeroWaterDockActions RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Physics::WindSystem& windSystem,
        Cogent::Physics::WaterSystem& waterSystem,
        std::vector<GameObject>& gameObjects,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

private:
    int   m_activeTab        = 0;     // 0 = Aero & Wind, 1 = Water & Buoyancy
    int   m_presetIdx        = 3;     // 0=Calm Sea, 1=Storm Surge, 2=High-G Flight, 3=Hydrofoil
    bool  m_simRunning       = true;
    float m_simTime          = 0.0f;

    // Interactive Preview Camera
    float m_camYawDeg        = -36.0f;
    float m_camPitchDeg      = 17.0f;
    float m_camDistance      = 6.4f;

    // Combined Aero + Hydro Simulation Parameters
    float m_airDensity       = 1.225f;
    float m_waterDrag        = 0.42f;
    float m_sparkHistory[36] = {};
    float m_lastSparkTime    = -1.0f;
};

} // namespace Cogent::Editor::UI
