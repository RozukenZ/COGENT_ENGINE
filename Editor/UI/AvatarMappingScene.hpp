#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
#include <imgui.h>

#include "../../Core/Types.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Renderer/ModelPreviewPass.hpp"
#include "../../Resources/Model.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-50] Unity-Style Humanoid Avatar Mapping & Locked T-Pose Calibration Scene
// - Interactive Silhouette Diagram (Body | Head | Left Hand | Right Hand)
// - Solid Green (Required) vs Dashed Green (Optional) vs Red (Missing) Dots
// - Mapping & Muscles/Settings Sub-Tabs + Universal Auto-Map + Enforce T-Pose
// - Strictly Locked to T-Pose Calibration Mode (animations NEVER run here!)
// ============================================================================
class AvatarMappingScene {
public:
    void RenderImGui(
        bool* pOpen,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        VkDescriptorSet isolatedPreviewTexture,
        const std::vector<Model>* sceneMeshes,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        bool embedded = true
    );

    void EndFrameVisibilityCheck() {
        m_visibleLastFrame = m_visibleThisFrame;
        m_visibleThisFrame = false;
    }

    bool IsVisibleLastFrame() const { return m_visibleLastFrame; }

    // Builds strictly LOCKED T-Pose calibration request for ModelPreviewPass (0 animation clips!)
    Cogent::Renderer::ModelPreviewRequest BuildLockedTPosePreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::vector<Model>& sceneMeshes
    ) const;

private:
    int       m_subTab            = 0;     // 0=Mapping, 1=Muscles & Settings
    int       m_silhouetteView    = 0;     // 0=Body, 1=Head, 2=Left Hand, 3=Right Hand, 4=Legs & Feet
    int       m_bodySlotFilter    = 0;     // 0=All, 1=Torso, 2=Arms, 3=Legs
    int       m_selectedSlot      = 0;     // Active HumanoidBoneSlot index (0..54)
    bool      m_visibleThisFrame  = false;
    bool      m_visibleLastFrame  = false;

    // Independent Locked T-Pose Studio Camera
    float     m_camYawDeg         = 0.0f;
    float     m_camPitchDeg       = 8.0f;
    float     m_camDistance       = 2.85f;
    glm::vec3 m_camTarget         = glm::vec3(0.0f, 0.0f, 0.92f);
    int       m_shadeMode         = 2;     // 0=Clay, 1=Lit, 2=Tex
    bool      m_showGrid          = true;
    bool      m_showBonesOverlay  = true;
    int       m_lastAutoFrameId   = -1;
    int       m_lastTargetActorIdx = -1;

    // Isolated Calibration Pose Buffers (never mutates main scene actors!)
    std::vector<glm::mat4> m_calibSkinMatrices;
    std::vector<glm::vec3> m_calibBoneLocalPos;
};

} // namespace Cogent::Editor::UI
