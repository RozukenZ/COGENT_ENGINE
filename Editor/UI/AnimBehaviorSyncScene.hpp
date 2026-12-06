#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "imgui.h"
#include "../../AI/NAIManager.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Scene #13 — Animation Preview + Behavior Tree Live Sync + Event Keyframe Timeline
// Mode: Rig & Anim / AI & ML — Ref #13 (3-Panel Frame-by-Frame Synchronized Scene!)
// ============================================================================
class AnimBehaviorSyncScene {
public:
    void RenderImGui(
        bool* pOpen,
        float deltaTime,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

private:
    float m_currentFrame      = 45.0f;
    float m_totalFrames       = 120.0f;
    float m_fps               = 30.0f;
    bool  m_isPlaying         = true;
    bool  m_loop              = true;
    float m_timelineZoom      = 1.0f;
    int   m_shadingMode       = 0;     // 0=Lit PBR, 1=Gold Skeleton, 2=Wireframe
    bool  m_draggingPlayhead  = false;
    bool  m_trackVisible[5]   = { true, true, true, true, true };
    int   m_selectedTrackIdx  = 2;     // Weapon_Trail

    // Interactive 3D Preview Orbit Camera
    float m_camYawDeg         = 22.0f;
    float m_camPitchDeg       = 14.0f;
    float m_camDistance       = 3.7f;
};

} // namespace Cogent::Editor::UI
