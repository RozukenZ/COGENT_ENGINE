#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <functional>
#include <string>
#include <vector>

#include "../../Core/Types.hpp"
#include "../../Resources/Model.hpp"
#include "../../Renderer/ModelPreviewPass.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Animation/IKSolver.hpp"
#include "EditModelHistory.hpp"

namespace Cogent::Editor::UI {

struct EditModelActions {
    int  detachActorIdx   = -1;
    int  detachSubMeshIdx = -1;
    bool modifiedScene    = false;
    bool pushUndo         = false;
};

// ============================================================================
// [FIX-104 / FIX-111] Character & Animation Studio Sub-Tab: "Edit Model & Pose/Auto-IK"
// Unites in one Blender-grade dedicated workspace:
//   1. Interactive 3D Vulkan Studio Viewport with Click-to-Select & Drag ANY Bone
//      using Universal Auto-IK (FABRIK + Two-Bone Pole Vector + Full-Body Pinning) or FK!
//   2. Blender-Style Action / Clip Bank (multiple independent bone-keyframed Actions,
//      Duplicate/Delete/Mirror/Save .canim + Golden Diamond Timeline Scrubber + Auto-Key!)
//   3. SubMesh Weapon/Prop Manager: Detach as Standalone Actor (parentId=-1) & Delete/Restore
// ============================================================================
class EditModelScene {
public:
    EditModelActions RenderImGui(
        bool* pOpen,
        float deltaTime,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        Cogent::Animation::AnimationController* animController,
        VkDescriptorSet modelPreviewTexture,
        const std::vector<Model>* sceneMeshes,
        const std::function<void(const std::string&, const std::string&, int)>& onToast,
        bool embedded = true
    );

    Cogent::Renderer::ModelPreviewRequest BuildPreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::vector<Model>& sceneMeshes
    ) const;

    bool IsVisibleLastFrame() const { return m_visibleLastFrame; }
    void EndFrameVisibilitySync() {
        m_visibleLastFrame = m_visibleThisFrame;
        m_visibleThisFrame = false;
    }

    // [FIX-115] Public access to Edit Model Undo/Redo history stack (for tests & external menu hooks)
    EditModelHistoryStack& GetHistory() { return m_history; }
    const EditModelHistoryStack& GetHistory() const { return m_history; }

private:
    bool m_visibleThisFrame = false;
    bool m_visibleLastFrame = false;

    // Independent Studio Camera for Edit Model / Pose Studio tab
    float     m_camYawDeg     = 0.0f;
    float     m_camPitchDeg   = 10.0f;
    float     m_camDistance   = 2.65f;
    glm::vec3 m_camTarget     = glm::vec3(0.0f, 0.0f, 0.90f);
    int       m_shadeMode     = 2;    // 0=Clay, 1=Lit, 2=Tex
    bool      m_showGrid      = true;
    int       m_lastActorId   = -1;

    // [FIX-111 / FIX-116] Interactive 3D Pose, Universal Auto-IK, Anti-Twist ROM & Reach-Overflow Cascade
    bool      m_poseModeEnabled         = true;
    bool      m_autoIkEnabled           = true;
    bool      m_anatomicalLimitsEnabled = true;  // [FIX-116] Swing-Twist Anti-Twist & Anti-Hyperextension joint limits
    bool      m_reachCascadeEnabled     = true;  // [FIX-116] Clavicle -> Spine -> Hips automatic reach-overflow cascade
    bool      m_autoKeyEnabled          = false;
    int       m_autoIkChainLen   = 3;
    float     m_autoIkWeight     = 1.0f;
    float     m_autoIkConeDeg    = 75.0f;
    int       m_selectedBoneIdx  = -1;
    bool      m_draggingBone     = false;
    glm::vec3 m_dragPlaneOrigin  = glm::vec3(0.0f);
    std::vector<int> m_lastTouchedChain;
    std::vector<Cogent::Animation::PinnedBoneTarget> m_pinnedBones;

    // SubMesh filter + Blender-Style Action/Clip Authoring state
    char  m_partFilter[64]    = "";
    char  m_newClipName[64]   = "CustomAnim_01";
    float m_newClipDuration   = 2.0f;
    float m_newClipFps        = 30.0f;
    int   m_selectedClipIdx   = 0;
    bool  m_previewPlaying    = false;
    float m_previewTime       = 0.0f;
    std::vector<glm::mat4> m_previewSkinMatrices;
    bool  m_hasPreviewPose    = false;

    // [FIX-115] 64-Level Undo/Redo History Stack with Smart Drag Coalescing
    EditModelHistoryStack m_history;
};

} // namespace Cogent::Editor::UI
