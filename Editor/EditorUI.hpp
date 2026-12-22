#pragma once

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"
#include <vulkan/vulkan.h>
#include <functional> // [FIX] Required for callback
#include <GLFW/glfw3.h>
#include <string>
#include <vector>
#include <mutex>
#include <filesystem>
#include "../Core/Types.hpp"
#include "../Core/InputActionSystem.hpp"
#include "../Core/CVarSystem.hpp"
#include "../Core/Version.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"
#include "../Resources/AssetRegistry.hpp"
#include "Tools/AutoPositioning.hpp"
#include "UI/UIContext.hpp"
#include "UI/PropertyInspector.hpp"
#include "UI/NodeCanvas.hpp"
#include "UI/ScriptEditorPanel.hpp"
#include "UI/AnimationPanel.hpp"
#include "UI/AudioPanel.hpp"
#include "UI/VFXPanel.hpp"
#include "UI/CollabPanel.hpp"
#include "UI/LearnShowcasePanel.hpp"
#include "UI/TerrainPanel.hpp"
#include "UI/WindPanel.hpp"
#include "UI/WaterPanel.hpp"
#include "UI/SkeletonPanel.hpp"
#include "UI/AIPanel.hpp"
#include "UI/NAIPanel.hpp"
#include "UI/SkeletonImportDock.hpp"
#include "UI/AvatarMappingScene.hpp"
#include "UI/EditModelScene.hpp"
#include "UI/AeroWaterDock.hpp"
#include "UI/NavMeshDock.hpp"
#include "UI/AnimStateMachineScene.hpp"
#include "UI/AnimBehaviorSyncScene.hpp"
#include "UI/ShaderStudioPanel.hpp"
#include "UI/ViewportUIRenderer.hpp"
#include "UI/ThemeTokens.hpp"
#include "UI/ViewportInputState.hpp"
#include "UI/ThemeComponents.hpp"
#include "../Renderer/RayTracing/ReflectionPass.hpp"
#include "../Geometry/SmartSurfaceStitcher.hpp"
#include "../Optimization/PlayAutoOptimizer.hpp"
#include "../Tools/BuildCooker.hpp"

class Model; // [FIX-15] Forward declaration for CPU mesh vertices in Aero & Water Physics Lab

enum class AppState {
    LOADING,
    PROJECT_MENU,
    EDITOR
};

// [UI OVERHAUL - v0.9.5-beta] 6 Anti-Clutter Workspace Modes (Top Bar Switcher)
enum class WorkspaceMode : int {
    Scene         = 0,
    World         = 1,
    RigAnim       = 2,
    BlueprintCode = 3,
    AiMl          = 4,
    AudioVfx      = 5
};

class EditorUI {
public:
    void Init(GLFWwindow* window, VkInstance instance, VkPhysicalDevice physicalDevice, 
              VkDevice device, uint32_t queueFamily, VkQueue queue, 
              VkRenderPass renderPass, uint32_t minImageCount);

    // [New] Check if Scene View is focused/hovered for Input
    bool isSceneViewFocused = false;
    bool isSceneViewHovered = false;
    bool isPlaying = false; // Play/Stop toggle so demo animation never fights Gizmo in Edit mode
    bool isPlayPaused() const { return isPaused; }
    size_t visibleObjectCount = 0; // Live VisibilitySystem frustum culling count
    uint32_t lastDrawCallCount = 0;
    uint32_t lastGbufferDrawCalls = 0;
    uint32_t lastShadowDrawCalls = 0;
    bool requestSpawnStress5k = false;

    // [PHASE 4] Real Physics (Jolt Physics v5.2.0) Telemetry & Stress Trigger
    bool     requestSpawnStressPhys = false;
    uint32_t lastPhysicsBodyCount   = 0;
    uint32_t lastPhysicsDynamicCount = 0;
    float    lastPhysicsStepMs      = 0.0f;
    uint64_t lastPhysicsCollisions  = 0;

    // [PHASE 5] Interactive Blueprint Studio v2 Accessors
    Cogent::Editor::UI::NodeCanvas&       GetNodeCanvas()       { return nodeCanvas; }
    const Cogent::Editor::UI::NodeCanvas& GetNodeCanvas() const { return nodeCanvas; }

    // [PHASE 6] Luau High-Performance Scripting Engine + Script Editor Accessors & Telemetry
    Cogent::Editor::UI::ScriptEditorPanel& GetScriptEditor() { return scriptEditor; }
    bool     requestSpawnStressLuau = false;
    size_t   lastLuauActorCount     = 0;
    float    lastLuauTickMs         = 0.0f;
    uint64_t lastLuauErrorCount     = 0;

    // [PHASE 7] Animation Screen & Keyframing Studio Controller Bridge
    Cogent::Animation::AnimationController* animationController = nullptr;

    // [PHASE 8] miniaudio 3D Spatial Audio Engine Bridge
    Cogent::Audio::AudioEngine* audioEngine = nullptr;

    // [PHASE 9] Vulkan Compute GPU VFX System Bridge & Stress Trigger
    Cogent::Renderer::VFX::VFXSystem* vfxSystem = nullptr;
    bool requestSpawnStressVFX = false;

    // [PHASE 10] Real-Time Collaboration (LAN P2P + Internet Relay Server) Bridge
    Cogent::Network::CollabSession* collabSession = nullptr;
    bool requestRunCollabSelfTest = false;
    bool isDraggingGizmo() const { return gizmoWasUsing; }
    int  getActiveCenterTab() const { return activeCenterTab; }

    // [PHASE 11] Automatic Play Optimizer & Full Build/Export Cooker (.cpak + COGENT_Runtime.exe)
    Cogent::Optimization::PlayAutoOptimizer* playAutoOptimizer = nullptr;
    bool requestBuildAndExport = false;
    bool requestRunBuildSelfTest = false;
    bool requestQuickSave = false; // [FIX-97] Atomic QuickSave (Slot 0)
    bool requestQuickLoad = false; // [FIX-97] Verified QuickLoad (Slot 0)
    bool photoModeActive  = false; // [FIX-98] In-Game Photo Mode (F12)
    bool requestTogglePhotoMode   = false;
    bool requestCaptureScreenshot = false;
    std::string lastScreenshotPath;
    Cogent::Tools::BuildCookReport lastBuildReport;

    // [PHASE A - v0.4.1] Interactive Learn & Live Showcase Launcher
    Cogent::Editor::UI::LearnDemoId pendingLearnDemoLaunch = Cogent::Editor::UI::LearnDemoId::None;
    Cogent::Editor::UI::LearnDemoId activeLearnDemo        = Cogent::Editor::UI::LearnDemoId::None;
    bool requestResetLearnDemo  = false;
    bool showLearnShowcaseModal = false;

    // [PHASE B - v0.4.2] Multi-Type Lighting Studio Stress Test Trigger
    bool requestSpawnStressLights = false;

    // [PHASE C - v0.5.0] Universal Low-Spec Ray-Traced Reflection Telemetry & Stress Test Trigger
    bool requestSpawnStressRT = false;
    Cogent::Renderer::RT::ReflectionTelemetry rtTelemetry{};

    // [PHASE D - v0.5.1] Smart Surface Tag Auto-Stitch, Hidden-Face Culling & Auto-Collider Controls
    bool requestRebuildSurfaces = false;
    bool requestUnstitchSurfaces = false;
    bool requestSpawnStressSurface = false;
    Cogent::Geometry::SurfaceStitchStats surfaceStats{};

    // [PHASE E - v0.6.0] Procedural & Node-Sculptable Terrain Studio Bridge
    Cogent::Geometry::TerrainGenerator*       terrainGenerator = nullptr;
    Cogent::Geometry::WFCGenerator*           wfcGenerator     = nullptr; // [FIX-74] WFC Modular Level & Dungeon Generator
    Cogent::Geometry::MarchingCubesGenerator* marchingCubes    = nullptr; // [FIX-75] Marching Cubes 3D Voxel Caves & Overhangs
    Cogent::Editor::UI::TerrainPanelActions pendingTerrainActions{};
    bool requestSpawnStressTerrain = false;

    // [PHASE F - v0.7.0] Camera-Ray Visibility Binary Wind & Aerodynamics Bridge
    Cogent::Physics::WindSystem* windSystem = nullptr;
    const std::vector<Model>* sceneMeshes   = nullptr; // [FIX-15] Live CPU mesh access for Aero/Water pressure lab
    Cogent::Editor::UI::WindPanelActions pendingWindActions{};
    bool requestSpawnStressWind = false;

    // [PHASE G - v0.7.1] Built-In Water Physics (Gerstner Waves, Multi-Point Buoyancy & Auto-Splash)
    Cogent::Physics::WaterSystem* waterSystem = nullptr;
    Cogent::Editor::UI::WaterPanelActions pendingWaterActions{};
    bool requestSpawnStressWater = false;

    // [PHASE H - v0.8.0] Humanoid/Lifeform Skeleton, Smart Root Auto-Partition, FootContact & SpringBone Wind
    Cogent::Animation::SkeletonSystem* skeletonSystem = nullptr;
    Cogent::Editor::UI::SkeletonPanelActions pendingSkeletonActions{};
    bool requestSpawnStressSkeleton = false;

    // [PHASE I - v0.9.0] Built-In Object AI (Async NavGrid A* Pathfinding, RVO & Perception)
    Cogent::AI::AINavSystem* aiNavSystem = nullptr;
    Cogent::Editor::UI::AIPanelActions pendingAIActions{};
    bool requestSpawnStressAI = false;

    // [PHASE J - v1.0.0-RC] Pure Built-In ML Engine (CogentML .cml) + Visual Behavior Tree & Blackboard
    Cogent::Editor::UI::NAIPanelActions pendingNAIActions{};
    bool requestSpawnStressNAI = false;

    // [PHASE 2] Universal Asset Importer & Registry Bridge
    Cogent::Resources::AssetRegistry* assetRegistry = nullptr;
    std::vector<std::string> pendingImportPaths;
    bool requestResolveSceneAssets = false;
    bool requestSaveScene          = false; // [FIX-120] Full-fidelity COGENT_SCENE_V2 save trigger
    bool requestLoadScene          = false; // [FIX-120] Full-fidelity COGENT_SCENE_V2 load + rehydration trigger
    const std::string& GetSceneFilePath() const { return sceneFilePath; }
    void SetSceneFilePath(const std::string& path) { if (!path.empty()) sceneFilePath = path; }
    bool IsSceneDirty() const { return sceneDirty; }
    void SetSceneDirty(bool dirty) { sceneDirty = dirty; }
    void NotifyToast(const std::string& title, const std::string& detail = "", int kind = 0) {
        PushToast(title, detail, kind);
    }
    // [FASE UI-7] Automated Multi-Resolution & 6-Workspace UI Stress Test (--testui)
    void EnableUIStressTest(GLFWwindow* win);
    void TickUIStressTest(float deltaTime);

    // Live Engine Settings (shared with CogentEngine — persisted in engine_settings.cfg)
    Cogent::Core::EngineSettings settings;

    void Update(AppState& currentState, ProjectMode& projectMode, bool& showCursor, float& deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture = VK_NULL_HANDLE, std::function<void(int)> onSpawn = nullptr, glm::vec2* outSceneSize = nullptr, glm::vec2 textureSize = {0,0});
    void Draw(VkCommandBuffer commandBuffer);
    void Cleanup(VkDevice device);
    static std::string StripDuplicateNameSuffix(const std::string& rawName);
    static std::string MakeUniqueActorName(const std::string& rawName, const std::vector<GameObject>& objects);

    // [FIX-48] Strict Edit-Mode Animation Isolation helpers
    void StopAllAnimationPreviews(std::vector<GameObject>& gameObjects) {
        skeletonImportDock.StopPreview(gameObjects);
        animStateMachineScene.StopPreview();
        animBehaviorSyncScene.StopPreview();
        for (auto& obj : gameObjects) {
            if (obj.skeleton.enabled) {
                Cogent::Animation::SkeletonSystem::ResetToBindPose(obj);
            }
        }
    }
    // [FIX-49 / FIX-50] Dedicated Isolated 3D Model Preview Texture & Request Builder
    // When Avatar & T-Pose tab is active, locks strictly to T-Pose Calibration Pose (0 animation clips!)
    // [FIX-101] Collapsible Multi-Camera Live Vulkan PiP Drawer (384x216, 0ms GPU cost when minimized or 0 VCams!)
    VkDescriptorSet cameraPipTexture = VK_NULL_HANDLE;
    Cogent::Editor::UI::CameraPipDrawerState cameraPipState;

    struct CameraPipRenderRequest {
        bool      active     = false;
        int       camIndex   = -1;
        glm::vec3 cameraPos  = glm::vec3(0.0f);
        glm::mat4 viewMatrix = glm::mat4(1.0f);
        glm::mat4 projMatrix = glm::mat4(1.0f);
    };

    CameraPipRenderRequest BuildCameraPipRequest(const std::vector<GameObject>& gameObjects) {
        CameraPipRenderRequest req{};
        if (isPlaying || cameraPipState.minimized) return req;

        std::vector<int> vcamIds;
        std::vector<int> vcamIndices;
        for (size_t i = 0; i < gameObjects.size(); ++i) {
            if (gameObjects[i].visible && gameObjects[i].virtualCamera.enabled) {
                vcamIds.push_back(gameObjects[i].id);
                vcamIndices.push_back(static_cast<int>(i));
            }
        }
        const int pick = cameraPipState.resolveActiveIndex(vcamIds);
        if (pick < 0 || pick >= static_cast<int>(vcamIndices.size())) return req;

        const int camIdx = vcamIndices[static_cast<size_t>(pick)];
        const auto& camObj = gameObjects[static_cast<size_t>(camIdx)];

        // [FIX-109] Share exact CameraBrain::EvaluateSingleVCamPose math so Live PiP matches pressing "Look" (<1e-5)!
        const auto pose = Cogent::Core::CameraBrain::EvaluateSingleVCamPose(camObj, gameObjects, nullptr, nullptr, 0.0f);
        const float yawR   = glm::radians(pose.yawDeg);
        const float pitchR = glm::radians(pose.pitchDeg);
        glm::vec3 fwd(
            std::cos(pitchR) * std::cos(yawR),
            std::cos(pitchR) * std::sin(yawR),
            std::sin(pitchR));
        if (glm::length(fwd) < 1e-4f) fwd = glm::vec3(0.0f, 1.0f, 0.0f);
        else fwd = glm::normalize(fwd);

        glm::vec3 up(0.0f, 0.0f, 1.0f);
        if (std::abs(glm::dot(fwd, up)) > 0.98f) up = glm::vec3(0.0f, 1.0f, 0.0f);

        req.active     = true;
        req.camIndex   = camIdx;
        req.cameraPos  = pose.position;
        req.viewMatrix = glm::lookAt(pose.position, pose.position + fwd, up);
        req.projMatrix = glm::perspective(glm::radians(std::clamp(pose.fovDeg, 15.0f, 120.0f)), 16.0f / 9.0f, 0.1f, 150.0f);
        req.projMatrix[1][1] *= -1.0f;
        return req;
    }

    VkDescriptorSet modelPreviewTexture = VK_NULL_HANDLE;
    Cogent::Renderer::ModelPreviewRequest BuildModelPreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedIndex,
        const std::vector<Model>& meshes) const
    {
        if (avatarMappingScene.IsVisibleLastFrame()) {
            return avatarMappingScene.BuildLockedTPosePreviewRequest(gameObjects, selectedIndex, meshes);
        }
        if (editModelScene.IsVisibleLastFrame()) {
            return editModelScene.BuildPreviewRequest(gameObjects, selectedIndex, meshes);
        }
        if (aeroWaterDock.IsVisibleLastFrame()) {
            return aeroWaterDock.BuildPreviewRequest(gameObjects, selectedIndex, meshes);
        }
        if (animBehaviorSyncScene.IsVisibleLastFrame()) {
            return animBehaviorSyncScene.BuildPreviewRequest(gameObjects, selectedIndex, meshes);
        }
        return skeletonImportDock.BuildPreviewRequest(gameObjects, selectedIndex, meshes);
    }

    Cogent::Editor::UI::SkeletonImportDock&    GetSkeletonImportDock()    { return skeletonImportDock; }
    Cogent::Editor::UI::AeroWaterDock&         GetAeroWaterDock()         { return aeroWaterDock; }
    Cogent::Editor::UI::AnimStateMachineScene& GetAnimStateMachineScene() { return animStateMachineScene; }
    Cogent::Editor::UI::AnimBehaviorSyncScene& GetAnimBehaviorSyncScene() { return animBehaviorSyncScene; }
    float                                      pendingCameraShakeTrauma   = 0.0f; // [FIX-59] Inspector shake impulse trigger
    float                                      pendingHitstopSec          = 0.0f; // [FIX-81] Inspector 60ms Hitstop test trigger
    int                                        pendingGenerateLodActorIdx = -1;   // [FIX-61] Inspector QEM Auto LOD generator trigger
    int                                        pendingFractureActorIdx    = -1;   // [FIX-86] Inspector Voronoi 3D Fracture trigger
    int                                        pendingFractureCellCount   = 16;   // [FIX-86] Voronoi cell count (8..32)
    int                                        pendingDetachSubMeshActorIdx = -1; // [FIX-104] Edit Model / Hierarchy SubMesh Detach as Standalone Actor
    int                                        pendingDetachSubMeshIndex    = -1; // [FIX-104] SubMesh slot to extract into independent root actor
    int                                        pendingRebuildSplineActorIdx = -1; // [FIX-61] Inspector Spline Mesh rebuild trigger
    bool                                       pendingPaintFoliagePatch   = false;// [FIX-61] Inspector Instanced Foliage cluster scatter trigger
    // [FIX-62] Enhanced Input Mapping & Reusable Prefab (.cprefab) Actions
    Cogent::Core::InputActionSystem*           inputActions                = nullptr;
    Cogent::Core::CVarSystem*                  cvarSystem                  = nullptr; // [FIX-64] Live Console CVar Registry
    int                                        pendingSavePrefabActorIdx   = -1;
    int                                        pendingCookBinaryAssetActorIdx = -1; // [FIX-65] Cook .cmesh/.crig/.canim binary asset
    int                                        pendingApplyPrefabActorIdx  = -1;
    int                                        pendingRevertPrefabActorIdx = -1;
    bool                                       pendingInstantiatePrefab    = false;
    int                                        rebindingActionIdx          = -1;
    // [FIX-110] Deferred Atomic Custom GLSL Fragment Shader Hot-Reload State
    std::vector<char>                          pendingCustomShaderSpirv;
    std::string                                pendingCustomShaderName;
    bool                                       pendingRevertCustomShader   = false;
    bool                                       isCustomShaderActive        = false;
    

private:
    void ApplyModernDarkTheme();
    void RenderLoadingScreen(AppState& currentState);
    void RenderProjectHub(AppState& currentState, ProjectMode& projectMode, bool& showCursor);
    void RenderEditorWorkspace(bool showCursor, float deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize = nullptr, glm::vec2 textureSize = {0,0});
    void RenderHierarchy(std::vector<GameObject>& objects, int& selectedIndex, Camera& camera, std::function<void(int)> onSpawn);
    void RenderHierarchyNode(std::vector<GameObject>& objects, int index, int& selectedIndex, Camera& camera);
    void PushUndoState(const std::vector<GameObject>& objects);
    void Undo(std::vector<GameObject>& objects, int& selectedIndex);
    void Redo(std::vector<GameObject>& objects, int& selectedIndex);
    int PickObjectByRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir, const std::vector<GameObject>& objects) const;
    void RenderConsole(); // [New]
    void RenderContentBrowser(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn);
    void RenderFolderBrowserModal(); 
    void RenderSettingsPanel(); // [New] for Engine Settings (floating modal)
    void RenderSettingsContent(bool embeddedInHub); // Shared 10-tab Engine Settings body
    void RenderBuildExportModal();
    void RenderAssetImporterModal();
    void RenderUnsavedChangesModal();
    void RenderNewProjectModal(AppState& currentState, ProjectMode& projectMode, bool& showCursor);
    void RenderCommandPaletteOverlay(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn);
    void RenderWorkspaceTopBarAndMenu(float deltaTime, Camera& camera, std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn);
    void RenderActionToolbar(Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex);
    void RenderBottomStatusBar(float deltaTime, const std::vector<GameObject>& gameObjects);
    void RebuildWorkspaceDockLayout(ImGuiID dockspaceId, WorkspaceMode mode);
    void ApplyWorkspaceFocus(WorkspaceMode mode); // [FIX-03] Non-destructive workspace focus (preserves custom user dock layout!)
    void RenderViewportPanel(bool showCursor, float deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize, glm::vec2 textureSize);
    void RenderInspectorPanel(ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex);
    void RenderToasts(float deltaTime);
    void PushToast(const std::string& title, const std::string& detail = "", int kind = 0, float progress = -1.0f);
    void LoadBlueprintPreset(int presetIdx);
    void SaveProjectsList() const;
    void LoadProjectsList();
    void SyncMultiSelection(int selectedIndex, size_t objectCount);
    void ToggleMultiSelect(int idx, int& selectedIndex);
    bool IsActorSelected(int idx, int selectedIndex) const;
    int  DuplicateActorInPlace(std::vector<GameObject>& gameObjects, int sourceIdx, int& selectedIndex, ObjectPushConstant& selectedObject);

    VkDescriptorPool imguiPool = VK_NULL_HANDLE;
    float loadingProgress = 0.0f;
    
    // Console State
    // [FIX-06] Structured Console Entries (Game/Script, Editor, System channels)
    struct ConsoleEntry {
        uint8_t     channel = 2; // 0=Game/Script, 1=Editor, 2=System
        uint8_t     level   = 0; // 0=Info, 1=Warn, 2=Error/Fatal
        std::string timestamp;
        std::string message;
    };
    std::vector<ConsoleEntry> structuredConsoleLogs;
    std::vector<std::string> consoleLogs;
    std::mutex consoleLogsMutex;
    bool firstRun = true; // For Docking Layout
    
    // Hierarchy State
    char hierarchySearchBuffer[128] = "";
    int  pendingHierarchyDupIndex    = -1; // [FIX-19] Deferred in-place duplicate from Hierarchy RMB menu
    int  pendingHierarchyDeleteIndex = -1; // [FIX-19] Deferred delete from Hierarchy RMB menu
    int  hierarchyRenamingIndex      = -1; // [FIX-19] Inline rename target in Hierarchy (RMB Rename / F2)
    char hierarchyRenameBuffer[128]  = "";
    int  copiedActorId               = -1; // [FIX-20] Clipboard actor ID for Ctrl+C / Ctrl+V
    bool pendingPasteCopiedActor     = false; // [FIX-20] Deferred Edit->Paste trigger

    // [FIX-45] Unity-Style Expandable Character Hierarchy Selection & Bone Socket Attachment
    int  selectedSubMeshActorId      = -1;
    int  selectedSubMeshIndex        = -1;
    int  selectedBoneActorId         = -1;
    int  selectedBoneIndex           = -1;
    int  pendingAttachBoneActorIdx   = -1;
    int  pendingAttachBoneIdx        = -1;
    int  pendingAttachSpawnPreset    = MESH_CUBE;
    char hierarchyBoneSearch[64]     = "";
    
    // Project Hub State
    bool showNewProjectModal = false; // Hanya flag visual
    bool openNewProjectPopup = false; // Trigger untuk OpenPopup
    char projectNameBuffer[128] = "MyNewGame";
    char hubSearchBuffer[128] = "";
    bool showHeroBanner = true;
    int selectedProjectCard = 0;
    int selectedHubTab = 0; 
    int selectedLearnGuide = 0;
    int selectedMarketplaceCategory = 0;
    bool marketplaceInstalled[6] = { false, false, false, false, false, false };
    std::vector<Cogent::Core::ProjectEntry> userProjects;
    int newProjectCategory = 0;   // 0=3D Games, 1=2D Games, 2=Open World, 3=Blueprint Starter
    int newProjectTemplate = 1;   // 0=First Person, 1=Third Person, 2=Isometric RPG, 3=Blank Scene
    int newProjectRenderer = 0;   // 0=Deferred Vulkan, 1=Forward+ Vulkan
    int newProjectPhysics  = 0;   // 0=Windows x64, 1=Linux x64, 2=Android

    // Scene Editor / Viewport Tab & Content Browser UI State
    WorkspaceMode activeWorkspace = WorkspaceMode::Scene;
    // [OLD CODE] bool workspaceLayoutDirty = true;
    bool workspaceLayoutDirty = false; // [FIX-03] True triggers non-destructive ApplyWorkspaceFocus; use settings.requestResetLayout to reset dock tree!
    int editorGizmoOp = 7;        // ImGuizmo::TRANSLATE (shared across Toolbar & 3D Viewport!)
    int editorGizmoMode = 1;      // ImGuizmo::WORLD
    int activeCenterTab = 0;      // 0 = 3D Viewport, 1 = Blueprint Graph (PlayerController.bp)
    bool isPaused = false;
    char contentSearchBuffer[128] = "";
    int selectedContentFolder = 0;
    int selectedContentAsset = -1;

    // [PHASE 3] Multi-Selection, Marquee Box & Canva Smart Guides State
    std::vector<int> selectedIndices;
    bool marqueeSelecting = false;
    ImVec2 marqueeStart = { 0.0f, 0.0f };
    ImVec2 marqueeEnd   = { 0.0f, 0.0f };
    Cogent::Editor::Tools::SnapResult lastSnapResult;

    // Additional Standardized Modals (Reference #5)
    bool showBuildExportModal = false;
    bool showAssetImporterModal = false;
    bool showUnsavedChangesModal = false;
    bool pendingExitAfterSavePrompt = false;
    // [FIX-31] Non-destructive confirmation guard before launching Demo / Stress scenes that replace current scene
    bool showConfirmReplaceSceneModal = false;
    int  pendingDemoReplaceAction = 0; // 1 = 100-Agent AI Maze, 2 = 100-NPC Pure ML + BT
    // [FIX-34] Unified Character & Animation Studio Hub State
    int  characterStudioTab          = 0;     // 0=Skeleton & Auto-Rig, 1=Animator State Machine, 2=Behavior Tree & AI Sync
    bool characterStudioShowTimeline = true;  // Integrated collapsible bottom Timeline drawer!
    bool sceneDirty = false;
    int  buildPlatformIdx = 0;
    bool buildCompressTex = true;
    bool buildGenMipmaps = true;
    bool buildStripDebug = true;
    int  buildTargetQuality = 2;
    int  buildApiIdx = 0;
    float buildProgress = 0.87f;

    // Toast Notification Queue (Reference #6)
    struct EditorToast {
        std::string title;
        std::string detail;
        int kind = 0;          // 0=Success, 1=Progress, 2=Warning
        float progress = -1.0f;
        float lifetime = 3.5f;
        float age = 0.0f;
    };
    std::vector<EditorToast> toasts;
    
    // File Browser State
    bool showFolderBrowser = false; // Flag visual
    bool openFolderPopup = false;   // Trigger untuk OpenPopup
    std::string currentPath = ".";  // [FIX] Default ke folder project biar aman
    std::string selectedPath = "."; // [FIX] Default ke folder project biar aman

    // Settings State
    bool showSettings = false;
    int selectedSettingsTab = 0;
    bool requestReturnToHub = false;
    
    // Config State (Graphics)
    int config_RendererAPI = 0; // 0 = Vulkan
    int config_GPUSelection = 0; // 0 = Auto
    bool config_Fullscreen = false;
    bool config_VSync = true;
    bool config_RayTracing = true;
    bool config_GlobalIllumination = true;
    bool config_FrameGen = false;
    int config_TextureQuality = 2; // High
    float config_RenderScale = 1.0f;

    // Phase 3, 5, 6, 7, 8 & 9 Modules
    Cogent::Editor::UI::PropertyInspector propertyInspector;
    Cogent::Editor::UI::NodeCanvas nodeCanvas;
    Cogent::Editor::UI::ScriptEditorPanel scriptEditor;
    Cogent::Editor::UI::AnimationPanel animationPanel;
    Cogent::Editor::UI::AudioPanel audioPanel;
    Cogent::Editor::UI::VFXPanel vfxPanel;
    Cogent::Editor::UI::CollabPanel collabPanel;
    Cogent::Editor::UI::LearnShowcasePanel learnPanel;
    Cogent::Editor::UI::TerrainPanel terrainPanel;
    Cogent::Editor::UI::WindPanel windPanel;
    Cogent::Editor::UI::WaterPanel waterPanel;
    Cogent::Editor::UI::SkeletonPanel skeletonPanel;
    Cogent::Editor::UI::AIPanel aiPanel;
    Cogent::Editor::UI::NAIPanel naiPanel;
    Cogent::Editor::UI::SkeletonImportDock skeletonImportDock;
    Cogent::Editor::UI::AvatarMappingScene avatarMappingScene; // [FIX-50] Unity-Style Avatar Mapping & Locked T-Pose Scene
    Cogent::Editor::UI::EditModelScene editModelScene;         // [FIX-104] Character Studio Sub-Tab: Edit Model (Detach/Delete Parts + Anim Authoring)
    Cogent::Editor::UI::AeroWaterDock aeroWaterDock;
    Cogent::Editor::UI::NavMeshDock navMeshDock;
    Cogent::Editor::UI::AnimStateMachineScene animStateMachineScene;
    Cogent::Editor::UI::AnimBehaviorSyncScene animBehaviorSyncScene;
    Cogent::Editor::UI::ShaderStudioPanel shaderStudioPanel; // [FIX-46 / FIX-110] Scene Shader, Custom GLSL & RT Bounces Studio
    Cogent::Editor::UI::ViewportUIRenderer viewportUIRenderer; // [FIX-53] In-Game UI Designer & Runtime UI Tester
    bool showCommandPalette = false;

    // [FASE UI-7] Automated --testui Stress Runner State
    bool        uiStressActive   = false;
    GLFWwindow* uiStressWindow   = nullptr;
    int         uiStressStage    = -1;
    float       uiStressElapsed  = 0.0f;
    uint32_t    uiStressFrames   = 0;
    float       uiStressMinFps   = 9999.0f;
    double      uiStressFpsSum   = 0.0;

    // Undo / Redo Scene Snapshot Stack
    std::vector<std::vector<GameObject>> undoStack;
    std::vector<std::vector<GameObject>> redoStack;
    bool gizmoWasUsing = false;
    std::string sceneFilePath = "scene.cogent";

public:
    // Scene Settings
    glm::vec4 sceneBackgroundColor = glm::vec4(0.12f, 0.12f, 0.14f, 1.0f); // Default dark grey
};