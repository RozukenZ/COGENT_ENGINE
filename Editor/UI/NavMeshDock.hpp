#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "../../AI/Navigation/AINavSystem.hpp"
#include "../../Core/Types.hpp"
#include "AIPanel.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Dock #11 — NavMesh Visualization & Pathfinding Inspector (Mode: AI & ML — Ref #11)
// 2-Pane Responsive Dock: 3D Emerald+Gold NavMesh Viewport | 5-Layer NavMesh Studio
// ============================================================================
class NavMeshDock {
public:
    AIPanelActions RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::AI::AINavSystem& aiSystem,
        std::vector<GameObject>& gameObjects,
        bool& showNavGridOverlay,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

private:
    int   m_presetIdx        = 0;     // 0=Humanoid, 1=Heavy Mech, 2=Agile Drone
    float m_agentRadius      = 0.60f;
    float m_agentHeight      = 2.00f;
    float m_maxSlopeDeg      = 45.0f;
    float m_stepHeight       = 0.40f;

    bool  m_offMeshLinks     = true;
    bool  m_dropDownLinks    = true;
    bool  m_jumpOverLinks    = false;

    // Viewport Overlay Toggles
    bool  m_showWireframe    = true;
    bool  m_showGrid         = true;
    bool  m_showPathPreview  = true;

    // Interactive Orbit Camera
    float m_camYawDeg        = 34.0f;
    float m_camPitchDeg      = 36.0f;
    float m_camDistance      = 15.5f;

    // Interactive A* Start / Target selector (cycles waypoints or uses live NavGrid!)
    int   m_targetIdx        = 0;
    float m_animTime         = 0.0f;
    float m_sparkHist[28]    = {};
    float m_lastSparkSample  = -1.0f;

    // [FIX-14 + FIX-31] Reusable zero-allocation A* preview cache synced to real baked NavGrid version & live sector mask
    Cogent::AI::AStarScratch m_previewScratch;
    std::vector<glm::vec3>   m_cachedPreviewPath;
    uint32_t                 m_cachedBakeVersion = 0;
    uint32_t                 m_cachedSectorMask  = 0xFFFFFFFFu;
    int                      m_cachedTargetIdx   = -1;
};

} // namespace Cogent::Editor::UI
