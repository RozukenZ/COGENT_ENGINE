#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include "imgui.h"
#include "../../AI/NAIManager.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Core/Types.hpp"
#include "../../Resources/Model.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Scene #13 — Real Player/Character-Tagged Behavior Tree Sync (Fix-18)
// - Honest Empty State when no Player/Character/Rigged actor exists in scene
// - Real Selected/Tagged Character Mesh & Skeleton 3D Preview
// - Live Behavior Tree Graph synced to AnimatorController / NAIManager with
//   Directional Glowing Signal Pulses traveling along Active Node Connections!
// ============================================================================
class AnimBehaviorSyncScene {
public:
    void RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Animation::AnimationController* animController,
        const std::vector<Model>* sceneMeshes,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        bool isGamePlaying,
        const std::function<void()>& onRequestImport = nullptr,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        bool embedded = false
    );

    // [FIX-48] Strict Edit-Mode Isolation controls
    void StopPreview() { m_livePreviewRun = false; }
    bool IsPreviewPlaying() const { return m_livePreviewRun; }

private:
    struct CustomBTNode {
        uint32_t    id          = 0;
        std::string title;
        std::string kind;        // "Selector", "Sequence", "Condition", "PlayAnim", "MoveTo", "Wait"
        std::string linkedState; // Optional AnimatorController state or clip name to trigger!
        int         parentIdx   = -1;
    };

    struct PreviewTri {
        float ax, ay, bx, by, cx, cy;
        float depth;
        float shade;
    };

    int                        m_boundActorId    = -1;
    int                        m_activeLeafIdx   = 2;
    int                        m_selectedNodeIdx = 2;
    // [OLD CODE] bool m_livePreviewRun = true; // Decorative constant pulsing even when idle!
    bool                       m_livePreviewRun  = false; // [FIX-40] Off by default: signals ONLY fire when Play Mode / Test Run / Condition triggers!
    float                      m_pulseClock      = 0.0f;
    Cogent::Animation::BTSignalTracker m_signalTracker; // [FIX-40] Event-driven rising-edge finite signal pulses!
    int                        m_shadingMode     = 0; // 0=Shaded, 1=Gold Wire, 2=Skeleton
    float                      m_camYawDeg       = 28.0f;
    float                      m_camPitchDeg     = 18.0f;
    float                      m_camDistance     = 3.4f;
    uint32_t                   m_nextBtId        = 10;
    std::vector<CustomBTNode>  m_customTree;
    std::vector<PreviewTri>    m_previewTris;

    // [FIX-33] Interactive Free-Wiring BT Graph Editor & Shared Typed Blackboard State
    uint32_t                   m_selectedBtNodeId = 0;
    uint32_t                   m_selectedBtEdgeId = 0;
    uint32_t                   m_draggingNodeId   = 0;
    ImVec2                     m_dragGrabOffset{ 0.0f, 0.0f };
    uint32_t                   m_wiringFromNodeId = 0;
    ImVec2                     m_panOffset{ 0.0f, 0.0f };
    ImVec2                     m_ctxMenuCanvasPos{ 240.0f, 160.0f };
    uint32_t                   m_ctxNodeId        = 0;
    uint32_t                   m_ctxEdgeId        = 0;
    char                       m_newParamName[48] = "NewParam";
    int                        m_newParamType     = 0; // 0=Float, 1=Int, 2=Bool, 3=Trigger

    void EnsureDefaultTreeForActor(const GameObject& obj);
};

} // namespace Cogent::Editor::UI
