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
#include "../../Resources/AssetRegistry.hpp"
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
        float deltaTime = 0.016f
    );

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
    void SelectClipForPreview(int clipIdx, float startTime = 0.0f);
    void StartPreview();
    bool IsPreviewPlaying() const { return m_previewPlaying; }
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

    // Preview Orbit Camera
    float m_camYawDeg          = 24.0f;
    float m_camPitchDeg        = 12.0f;
    float m_camDistance        = 3.4f;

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
    std::vector<glm::mat4> m_previewSkinMatrices; // [FIX-48] Isolated Studio skin palette (also feeds Fix-49 ModelPreviewPass!)
    Cogent::Animation::BoneRetargetStats m_lastRetargetStats{};
};

} // namespace Cogent::Editor::UI
