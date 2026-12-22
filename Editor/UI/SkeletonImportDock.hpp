#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include <vulkan/vulkan.h>
#include <imgui.h>
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Core/Camera.hpp"
#include "../../Core/Types.hpp"
#include "../../Renderer/ModelPreviewPass.hpp"
#include "../../Resources/AssetRegistry.hpp"
#include "../../Resources/Model.hpp"
#include "SkeletonPanel.hpp"

namespace Cogent::Editor::UI {

// ============================================================================
// Dock #9 — Model Import & Skeleton Inspector (Mode: Rig & Anim — Ref #9)
// 3-Pane Responsive Dock: Skeleton Hierarchy | Live 3D Vulkan Model Viewport | 5-Layer Import Studio
// ============================================================================
class SkeletonImportDock {
public:
    SkeletonPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Animation::SkeletonSystem& skeletonSystem,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        Cogent::Resources::AssetRegistry* assetRegistry,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        int* skeletonViewMode = nullptr,
        bool embedded = false,
        VkDescriptorSet sceneTexture = VK_NULL_HANDLE,
        Camera* camera = nullptr,
        ImVec2 sceneViewportSize = ImVec2(1280.0f, 720.0f),
        bool* showGrid = nullptr,
        int* viewportShadingMode = nullptr,
        Cogent::Animation::AnimationController* animController = nullptr,
        float deltaTime = 0.016f,
        VkDescriptorSet isolatedPreviewTexture = VK_NULL_HANDLE,
        const std::vector<Model>* sceneMeshes = nullptr
    );

    // [FIX-49] Builds dedicated offscreen 1-model preview request (0 draw calls when Studio closed!)
    Cogent::Renderer::ModelPreviewRequest BuildPreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        const std::vector<Model>& sceneMeshes
    ) const;

    // [FIX-49] Force-mark visibility for headless/automated self-test verification
    void ForceStudioVisibleForTest(bool visible) { m_studioVisibleLastFrame = visible; }

    // [FIX-42 / FIX-48] Studio-scoped direct animation preview tick (ONLY runs when Studio is visibly rendered!)
    void TickDirectPreview(
        float deltaTime,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        Cogent::Animation::AnimationController* animController
    );

    // [FIX-48] Strict Edit-Mode Isolation: automatically stops preview & restores Bind Pose
    // whenever Studio is not visible or global Play Mode takes over!
    void EnforceEditModeIsolation(bool isGamePlaying, std::vector<GameObject>& gameObjects);
    void StopPreview(std::vector<GameObject>& gameObjects);
    void SelectClipForPreview(int clipIdx, float startTime = 0.0f, std::vector<GameObject>* gameObjectsToReset = nullptr);
    void StartPreview();
    bool IsPreviewPlaying() const { return m_previewPlaying; }
    bool HasIsolatedPose() const { return m_hasIsolatedPose; }
    bool IsStudioVisibleLastFrame() const { return m_studioVisibleLastFrame; }
    int  GetPreviewActorIndex() const { return m_previewActorIdx; }
    const std::vector<glm::mat4>& GetPreviewSkinMatrices() const { return m_previewSkinMatrices; }

    // Triggered by Content Browser / Asset Importer when inspecting a model
    void OpenForAsset(const std::string& assetName) {
        m_inspectedAssetName = assetName;
    }

private:
    std::string m_inspectedAssetName = "Hero_Humanoid.fbx";
    char  m_boneSearch[64]     = "";
    int   m_boneFilterMode     = 0;     // 0=All, 1=FootContact, 2=SpringBone
    int   m_presetIdx          = 0;     // 0=Humanoid, 1=Quadruped, 2=Mechanical
    int   m_selectedBoneIdx    = 1;     // Default Pelvis
    bool  m_showMeshOverlay    = true;
    bool  m_showBonesOverlay   = true;
    bool  m_showFloorGrid      = true;
    bool  m_showGizmoRing      = true;

    // [FIX-49] Independent Dedicated Studio Preview Camera (never moves main 3D Viewport camera!)
    float     m_camYawDeg           = 0.0f;    // 0 deg = facing character front (-Y -> +Y)
    float     m_camPitchDeg         = 10.0f;
    float     m_camDistance         = 2.85f;
    glm::vec3 m_studioTarget        = glm::vec3(0.0f, 0.0f, 0.92f);
    int       m_studioShadeMode     = 2;       // 0=Clay, 1=Lit, 2=Tex (independent of main viewport!)
    bool      m_studioShowGrid      = true;    // Independent Studio floor grid toggle
    int       m_lastAutoFrameId     = -1;      // Auto-frames Studio camera when selected actor changes
    float     m_lastModelZOffset    = 0.0f;    // Places model feet cleanly on Z=0 studio floor
    int       m_lastPreviewActorIdx = -1;      // Resolved single target actor rendered in isolation

    // Import & Rigging Parameters
    float m_boneRotOffset[3]   = { 0.0f, 0.0f, 0.0f };
    int   m_maxSkinInfluences  = 4;
    float m_skinWeightThresh   = 0.01f;
    bool  m_autoNormalizeW     = true;
    int   m_retargetProfile    = 0;     // 0=COGENT Humanoid, 1=Mixamo, 2=UE Mannequin, 3=Quadruped
    float m_importScale        = 1.0f;
    bool  m_convertZUp         = true;
    bool  m_generateLODs       = true;
    int   m_lodCount           = 4;
    bool  m_stress150Bones     = false;

    // Per-bone UI visibility & lock masks (supports up to 256 bones)
    bool  m_boneHidden[256]    = {};
    bool  m_boneLocked[256]    = {};

    // [FIX-42 / FIX-48] Zero-Condition Direct Animation Tester State (Strict Studio-Only Isolation!)
    int   m_previewClipIdx          = -1;
    bool  m_previewPlaying          = false;
    bool  m_previewLoop             = true;
    bool  m_previewLockRoot         = true;
    float m_previewSpeed            = 1.0f;
    float m_previewTime             = 0.0f;
    bool  m_previewPoseDirty        = false;
    int   m_lastTickedFrame         = -1;
    bool  m_studioVisibleThisFrame  = false; // [FIX-48] Set true ONLY while SkeletonImportDock::RenderImGui is visibly open
    bool  m_studioVisibleLastFrame  = false; // [FIX-48]
    bool  m_previewAppliedToScene   = false; // [FIX-48] Tracks whether scene actor currently carries a temporary Studio preview pose
    int   m_previewActorIdx         = -1;    // [FIX-48] Actor index currently previewed inside Studio
    std::vector<glm::mat4> m_previewSkinMatrices; // [FIX-48 / FIX-49] Isolated Studio skin palette (feeds ModelPreviewPass!)
    std::vector<glm::vec3> m_previewBoneLocalPos; // [FIX-49] Isolated animated bone positions for Studio 3D overlay
    bool                   m_hasIsolatedPose = false;
    Cogent::Animation::BoneRetargetStats m_lastRetargetStats{};
    // [FIX-112] Persistent isolated preview actor so 120 Hz Cosserat Hair & Coupled Cloth Physics
    // carry real Verlet velocity & attachment inertia continuously during imported animations in Studio!
    GameObject             m_studioPreviewActor{};
    int                    m_studioPreviewActorId = -1;
    float                  m_studioSimTime        = 0.0f;
    float                  m_studioLastDeflectDeg = 0.0f;
    bool                   m_studioLiveBonePhysics = true;
};

} // namespace Cogent::Editor::UI
