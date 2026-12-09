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
#include "../../Resources/Model.hpp"

namespace Cogent::Editor::UI {

struct AeroWaterDockActions {
    bool launchWindTunnelScene = false;
    bool launchWaterLabScene   = false;
    bool spawnWaterPool        = false;
    bool applyAndTestInScene   = false; // [FIX-15] Enables RigidBody+Wind/Buoyancy on selected object & starts Play Mode!
};

// ============================================================================
// Dock #10 — Aerodynamics & Water/Fluid Interaction Lab (Mode: World — Ref #10)
// [FIX-15] Real Selected / Imported 3D Object Lab + Green->Orange->Red Surface Pressure Heatmap
// ============================================================================
class AeroWaterDock {
public:
    AeroWaterDockActions RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Physics::WindSystem& windSystem,
        Cogent::Physics::WaterSystem& waterSystem,
        std::vector<GameObject>& gameObjects,
        int selectedIndex,
        const std::vector<Model>* sceneMeshes,
        bool& showAeroPressureOverlay,
        float gravityZ,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        bool embedded = false // [FIX-43] true = rendered as child inside Character & Animation Studio (Tab 4)
    );

private:
    struct ProjectedPressureTri {
        float ax, ay, bx, by, cx, cy;
        float depth;
        float pressureRatio; // 0 = Green (low), 0.5 = Orange (med), 1.0 = Red (high stagnation)
    };

    int   m_activeTab        = 0;     // 0 = Aero & Wind, 1 = Water & Buoyancy
    int   m_presetIdx        = 0;     // 0=Calm Breeze, 1=Gale Wind, 2=Storm Surge, 3=High-Speed Tunnel
    bool  m_simRunning       = true;
    float m_simTime          = 0.0f;

    // Interactive Preview Camera
    float m_camYawDeg        = -36.0f;
    float m_camPitchDeg      = 18.0f;
    float m_camDistance      = 4.2f;

    // Combined Aero + Hydro Simulation Parameters
    float m_airDensity       = 1.225f;
    float m_waterDrag        = 0.42f;
    float m_sparkHistory[36] = {};
    float m_lastSparkTime    = -1.0f;

    // Reusable per-frame triangle sort buffer (0 heap allocations in steady state!)
    std::vector<ProjectedPressureTri> m_triBuffer;
};

} // namespace Cogent::Editor::UI
