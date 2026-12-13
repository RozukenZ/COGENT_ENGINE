#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "imgui.h"
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Scene #12 — Unity-Style Fully Custom Animation Controller (Fix-17)
// 100% Custom States, Custom Float/Int/Bool/Trigger Parameters, Transitions,
// Conditions, Blend Curves, Shared Clip Library, Live 3D Sync & .canimctrl I/O
// ============================================================================
class AnimStateMachineScene {
public:
    AnimStateMachineScene() = default;

    void RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Animation::AnimationController* animController,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        bool embedded = false
    );

    // [FIX-48] Strict Edit-Mode Isolation controls
    void StopPreview() { m_isPlaying = false; }
    bool IsPreviewPlaying() const { return m_isPlaying; }

private:
#if 0 // [OLD CODE - Hardcoded 5 states & 3 fixed parameters]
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
        int   curveType  = 1;
    };
    std::vector<StateNode>      m_states;
    std::vector<TransitionEdge> m_transitions;
    float m_paramSpeed         = 3.4f;
    bool  m_paramIsGrounded    = true;
    float m_attackTimer        = 0.0f;
    int   m_activeStateIdx     = 2;
    int   m_selectedStateIdx   = 2;
    int   m_selectedTransIdx   = 1;
    int   m_selectedClipIdx    = 1;
#endif

    // Selection & Interactive Transition Wiring State (ID-based — safe on delete!)
    uint32_t m_selectedStateId     = 0;
    uint32_t m_selectedTransId     = 0;
    uint32_t m_makingTransFromId   = 0; // Non-zero while interactively connecting a new transition arrow
    uint32_t m_ctxStateId          = 0;
    ImVec2   m_ctxSpawnPos         = { 240.0f, 160.0f };
    int      m_lastBoundActorId    = -1;

    // New Parameter / New State UI buffers
    char     m_newParamName[48]    = "MoveSpeed";
    int      m_newParamTypeIdx     = 0; // 0=Float, 1=Int, 2=Bool, 3=Trigger

    // Canvas Navigation & Live Preview Controls
    ImVec2   m_scroll{ 24.0f, 24.0f };
    float    m_zoom                = 1.0f;
    bool     m_showDotGrid         = true;
    // [OLD CODE - Fix-17 defaulted Animator State Machine to auto-play in Edit Mode!]
    // bool     m_isPlaying           = true;
    bool     m_isPlaying           = false; // [FIX-48] Strict Edit-Mode Isolation: starts OFF until user clicks Play!
    float    m_playSpeed           = 1.0f;
};

} // namespace Cogent::Editor::UI
