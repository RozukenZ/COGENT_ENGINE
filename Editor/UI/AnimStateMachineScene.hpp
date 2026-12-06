#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "imgui.h"
#include "../../Animation/AnimationClip.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Scene #12 — Animation Node Graph & State Machine (Mode: Rig & Anim — Ref #12)
// 3-Column + Bottom Transport: Parameters/Clips | State Machine Canvas | 3D Preview & Blend Curves
// ============================================================================
class AnimStateMachineScene {
public:
    AnimStateMachineScene();

    void RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Animation::AnimationController* animController,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

private:
    struct StateNode {
        int id = 0;
        std::string name;
        ImVec2 pos{ 0.0f, 0.0f };
        ImVec2 size{ 156.0f, 54.0f };
        bool isEntry = false;
        bool isBlendSpace = false;
    };

    struct TransitionEdge {
        int fromIdx = 0;
        int toIdx   = 1;
        std::string conditionLabel;
        float blendTime  = 0.25f;
        int   curveType  = 1; // 0=EaseOut, 1=EaseInOut, 2=Linear
    };

    std::vector<StateNode>      m_states;
    std::vector<TransitionEdge> m_transitions;

    // Live State Machine Parameters (Ref #12!)
    float m_paramSpeed         = 3.4f;
    bool  m_paramIsGrounded    = true;
    float m_attackTimer        = 0.0f;
    int   m_activeStateIdx     = 2; // Locomotion BlendSpace
    int   m_selectedStateIdx   = 2;
    int   m_selectedTransIdx   = 1;
    int   m_selectedClipIdx    = 1;

    // Canvas Navigation & Playback
    ImVec2 m_scroll{ 20.0f, 20.0f };
    float  m_zoom              = 1.0f;
    bool   m_showDotGrid       = true;
    bool   m_isPlaying         = true;
    bool   m_loopPlayback      = true;
    float  m_playSpeed         = 1.0f;
    float  m_animPhase         = 0.375f; // Frame 45 / 120
    int    m_totalFrames       = 120;
};

} // namespace Cogent::Editor::UI
