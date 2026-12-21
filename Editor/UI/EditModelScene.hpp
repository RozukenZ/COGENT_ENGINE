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

namespace Cogent::Editor::UI {

struct EditModelActions {
    int  detachActorIdx   = -1;
    int  detachSubMeshIdx = -1;
    bool modifiedScene    = false;
    bool pushUndo         = false;
};

// ============================================================================
// [FIX-104] Character & Animation Studio Sub-Tab: "Edit Model"
// Unites in one dedicated workspace:
//   1. Isolated Live 3D Model Preview (ModelPreviewPass, Clay/Lit/Tex + Grid)
//   2. SubMesh Weapon/Prop Manager: Detach as Standalone Actor (parentId=-1)
//      & Delete Part / Restore Part / Restore All
//   3. Unified Animation Apply & Authoring (1-Click Apply Clip, + New Clip,
//      Batch Import Anims / Folder, Play Preview & Reset T-Pose)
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

private:
    bool m_visibleThisFrame = false;
    bool m_visibleLastFrame = false;

    // Independent Studio Camera for Edit Model tab
    float     m_camYawDeg     = 0.0f;
    float     m_camPitchDeg   = 10.0f;
    float     m_camDistance   = 2.65f;
    glm::vec3 m_camTarget     = glm::vec3(0.0f, 0.0f, 0.90f);
    int       m_shadeMode     = 2;    // 0=Clay, 1=Lit, 2=Tex
    bool      m_showGrid      = true;
    int       m_lastActorId   = -1;

    // SubMesh filter + Animation Authoring state
    char  m_partFilter[64]    = "";
    char  m_newClipName[64]   = "CustomAnim_01";
    float m_newClipDuration   = 2.0f;
    float m_newClipFps        = 30.0f;
    int   m_selectedClipIdx   = 0;
    bool  m_previewPlaying    = false;
    float m_previewTime       = 0.0f;
    std::vector<glm::mat4> m_previewSkinMatrices;
    bool  m_hasPreviewPose    = false;
};

} // namespace Cogent::Editor::UI
