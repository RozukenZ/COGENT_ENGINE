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
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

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
    bool                       m_livePreviewRun  = false;
    float                      m_pulseClock      = 0.0f;
    int                        m_shadingMode     = 0; // 0=Shaded, 1=Gold Wire, 2=Skeleton
    float                      m_camYawDeg       = 28.0f;
    float                      m_camPitchDeg     = 18.0f;
    float                      m_camDistance     = 3.4f;
    uint32_t                   m_nextBtId        = 10;
    std::vector<CustomBTNode>  m_customTree;
    std::vector<PreviewTri>    m_previewTris;

    void EnsureDefaultTreeForActor(const GameObject& obj);
};

} // namespace Cogent::Editor::UI
