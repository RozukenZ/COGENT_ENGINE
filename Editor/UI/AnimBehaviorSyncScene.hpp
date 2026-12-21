#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <functional>
#include <string>
#include <vector>
#include "imgui.h"
#include "../../AI/NAIManager.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Core/Types.hpp"
#include "../../Renderer/ModelPreviewPass.hpp"
#include "../../Resources/Model.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Scene #13 — Real Player/Character-Tagged Behavior Tree Sync (Fix-18 / Fix-106)
// - Honest Empty State when no Player/Character/Rigged actor exists in scene
// - [FIX-106] Real 3D Vulkan Character Preview (ModelPreviewPass: Lit Clay Shaded default / Textured / Flat Clay / Skeleton!)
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
        bool embedded = false,
        VkDescriptorSet modelPreviewTexture = VK_NULL_HANDLE // [FIX-106] Real 3D Vulkan Clay/Textured Preview!
    );

    // [FIX-106] Maps Sync UI shading mode (0=Shaded Clay, 1=Textured, 2=Flat Clay, 3=Skeleton) -> ModelPreviewPass shadeMode
    static int ResolvePreviewPassShadeMode(int uiMode) noexcept {
        switch (uiMode) {
            case 1:  return 2; // Textured PBR (3-point lit)
            case 2:  return 0; // Flat Neutral Clay
            case 0:            // Shaded (Lit Studio Grey Clay — default!)
            case 3:            // Skeleton overlay over Lit Grey Clay
            default: return 1; // 3-Point Studio Lit Grey Clay
        }
    }

    // [FIX-106] Builds dedicated 3D Vulkan preview request for Behavior Tree & Sync (0 ms GPU when hidden!)
    Cogent::Renderer::ModelPreviewRequest BuildPreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::vector<Model>& sceneMeshes
    ) const;

    bool IsVisibleLastFrame() const { return m_visibleLastFrame; }
    void ForceVisibleForTest(bool v) { m_visibleLastFrame = v; }
    void EndFrameVisibilitySync() {
        m_visibleLastFrame = m_visibleThisFrame;
        m_visibleThisFrame = false;
    }
    int  GetShadingMode() const { return m_shadingMode; }
    void SetShadingMode(int m) { m_shadingMode = m; }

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

    bool                       m_visibleThisFrame = false;
    bool                       m_visibleLastFrame = false;
    int                        m_boundActorId    = -1;
    int                        m_activeLeafIdx   = 2;
    int                        m_selectedNodeIdx = 2;
    // [OLD CODE] bool m_livePreviewRun = true; // Decorative constant pulsing even when idle!
    bool                       m_livePreviewRun  = false; // [FIX-40] Off by default: signals ONLY fire when Play Mode / Test Run / Condition triggers!
    float                      m_pulseClock      = 0.0f;
    Cogent::Animation::BTSignalTracker m_signalTracker; // [FIX-40] Event-driven rising-edge finite signal pulses!
    int                        m_shadingMode     = 0; // [FIX-106] 0=Shaded (Lit Clay Grey), 1=Textured, 2=Flat Clay, 3=Skeleton
    float                      m_camYawDeg       = 20.0f;
    float                      m_camPitchDeg     = 14.0f;
    float                      m_camDistance     = 2.85f;
    glm::vec3                  m_camTarget       = glm::vec3(0.0f, 0.0f, 0.90f);
    int                        m_lastFramedId    = -1;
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
