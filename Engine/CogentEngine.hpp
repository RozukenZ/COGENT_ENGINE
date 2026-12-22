#pragma once

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

// Library Matematika (GLM)
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <iostream>
#include <vector>
#include <stdexcept>
#include <memory>
#include <optional>
#include <chrono>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"

// Include modul buatan kita
#include "../RayTracing/RayTracer.hpp"
#include "../RayTracing/BVHBuilder.hpp"
#include "../Renderer/GBuffer.hpp"
#include "../Resources/Model.hpp"
#include "../Renderer/RenderPipeline.hpp"
#include "../Core/Types.hpp"
#include "../Core/InputActionSystem.hpp"
#include "../Core/ObjectPool.hpp"
#include "../Core/CVarSystem.hpp"
#include "../Core/Localization.hpp"
#include "../Core/UITween.hpp"
#include "../Core/Version.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Renderer/SSAO.hpp"
#include "../Renderer/ANSR/ANSRPass.hpp"
#include "../Resources/Texture.hpp"
#include "../Core/Camera.hpp"
#include "../Core/Camera2DController.hpp"
#include "../Editor/EditorUI.hpp"
#include "../Geometry/PrimitiveMesh.hpp"
#include "../Core/Logger.hpp"

// New Systems
#include "../Core/Memory/LinearAllocator.hpp"
#include "../Renderer/Graph/RenderGraph.hpp"
#include "../Renderer/Visibility/VisibilitySystem.hpp"
#include "../Core/Threading/JobSystem.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Renderer/DeferredLightingPass.hpp"
#include "../Renderer/RayTracing/ReflectionPass.hpp"
#include "../Renderer/ShadowPass.hpp"
#include "../Renderer/ScreenSpaceShadows.hpp"
#include "../Renderer/HDRPipeline.hpp"
#include "../Renderer/ModelPreviewPass.hpp"
#include "../Renderer/VolumetricFogPass.hpp"
#include "../Renderer/HiZOcclusionPass.hpp"
#include "../Renderer/RadianceCascadesPass.hpp"
#include "../Renderer/ReSTIRPass.hpp"
#include "../RayTracing/PathTracerPass.hpp"
#include "../Renderer/SDFGIPass.hpp"
#include "../Renderer/Sprite2DPass.hpp"
#include "../Renderer/Lighting2DPass.hpp"
#include "../Renderer/TAAPass.hpp"
#include "../Renderer/InstanceBuffer.hpp"
#include "../Resources/AssetRegistry.hpp"
#include "../Resources/AssetImporter.hpp"
#include "../Physics/PhysicsWorld.hpp"
#include "../Physics/WindSystem.hpp"
#include "../Physics/WaterSystem.hpp"
#include "../Physics/Physics2D.hpp"
#include "../Physics/XPBDSolver.hpp"
#include "../Physics/FluidSolver.hpp"
#include "../Physics/VehicleController.hpp"
#include "../Gameplay/CharacterController3D.hpp"
#include "../Gameplay/GameplayAbilitySystem.hpp"
#include "../Gameplay/RPGSystems.hpp"
#include "../Geometry/SmartSurfaceStitcher.hpp"
#include "../Geometry/TerrainGenerator.hpp"
#include "../Geometry/MeshSimplifier.hpp"
#include "../Geometry/SplineSystem.hpp"
#include "../Geometry/WFCGenerator.hpp"
#include "../Geometry/MarchingCubes.hpp"
#include "../Geometry/ProceduralNoise.hpp"
#include "../Geometry/TreeGenerator.hpp"
#include "../Geometry/VoronoiFracture.hpp"
#include "../Geometry/MeshEditor.hpp"
#include "../Scene/Tilemap2D.hpp"
#include "../Scripting/BlueprintRuntime.hpp"
#include "../Scripting/Luau/LuauRuntime.hpp"
#include "../Animation/AnimationClip.hpp"
#include "../Animation/SkeletonSystem.hpp"
#include "../Animation/GeodesicVoxelBinder.hpp"
#include "../Animation/FCurveEditor.hpp"
#include "../Animation/NLASystem.hpp"
#include "../Scene/WorldPartition.hpp"
#include "../Scene/SaveGameManager.hpp"
#include "../Core/Platform/PlatformServices.hpp"
#include "../Editor/UI/ViewportInputState.hpp"
#include "../Tools/DeltaPatcher.hpp"
#include "../AI/Navigation/AINavSystem.hpp"
#include "../AI/Navigation/AdvancedNav.hpp"
#include "../AI/NAIManager.hpp"
#include "../Audio/AudioEngine.hpp"
#include "../Renderer/VFX/VFXSystem.hpp"
#include "../Network/CollabSession.hpp"
#include "../Optimization/PlayAutoOptimizer.hpp"
#include "../Tools/BuildCooker.hpp"

// Forward Declarations
class Scene;
#include "../Core/Graphics/ShaderSystem.hpp"
#include "../Core/Graphics/PipelineCache.hpp"
#include "../Renderer/Lighting/LightCulling.hpp"

// QueueFamilyIndices struct is defined in GraphicsDevice.hpp

class CogentEngine {
public:
    // [OLD CODE] CogentEngine(bool startInEditor = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {});
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false, bool testWind = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false, bool testWind = false, bool testWater = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false, bool testWind = false, bool testWater = false, bool testSkeleton = false);
    // [OLD CODE] CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false, bool testWind = false, bool testWater = false, bool testSkeleton = false, bool stressAI = false);
    CogentEngine(bool startInEditor = false, bool stressTest5k = false, std::vector<std::string> initialImports = {}, bool stressTestPhys = false, bool testBlueprint = false, bool stressTestLuau = false, bool testAnimation = false, bool testAudio = false, bool stressTestVFX = false, bool testCollab = false, bool testBuild = false, bool testLearn = false, bool testLights = false, bool testRT = false, bool testSurface = false, bool testTerrain = false, bool testWind = false, bool testWater = false, bool testSkeleton = false, bool stressAI = false, bool testNAI = false);
    void enableUIStressTest() { startWithTestUI = true; currentState = AppState::EDITOR; }
    void enablePhysicsFix58Test() { startWithTestPhysics = true; currentState = AppState::EDITOR; }
    void run();

private:
    void initWindow();
    void initVulkan();
    void initResources();
    void mainLoop();
    void cleanup();
    void drawFrame();
    void updateCamera();
    
    // Core Vulkan Helpers
    void createSurface();
    void createDescriptorSetLayout();
    void createCommandBuffer();
    void createSyncObjects();
    void createSwapchain();
    void createSwapchainImageViews();
    void recreateSwapchain();
    
    bool isDeviceSuitable(VkPhysicalDevice device);
    // QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device); // Removed, use GraphicsDevice::findQueueFamilies
    
    // Resource Helpers
    void createUniformBuffer();
    void createDescriptorPool();
    void createDescriptorSets();
    void updateUniformBuffer(uint32_t frameIndex);
    void createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, VkBuffer& buffer, VkDeviceMemory& bufferMemory);
    
    // Texture Helpers
    void createTextureSampler();
    void createTextureDescriptors();
    
    // Lighting Helpers
    void createLightingRenderPass();
    void createSwapchainFramebuffers();
    void createLightingDescriptors();
    
    // Rendering Helpers
    void buildRenderGraph();
    void recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex);
    
    // Game Logic Helpers
    void spawnObject(int meshID, glm::vec3 position);
    void updateSceneHierarchyAndAABBs();
    void applyDisplayMode(int mode);
    void applySceneTemplate(int templateId);
    void spawnStressTest5000();
    void spawnStressTestPhysics200();
    void runBlueprintPhase5SelfTest();
    void spawnStressTestLuau1000();
    void runAnimationPhase7SelfTest();
    void runAudioPhase8SelfTest();
    void spawnStressTestVFX50k();
    void runCollabPhase10SelfTest();
    void runBuildAndOptimizerPhase11SelfTest();
    void executeBuildAndExport(const std::string& outDirOverride = "");
    void resetToCleanDemoScene();
    void launchLearnDemo(Cogent::Editor::UI::LearnDemoId demoId);
    void runLearnShowcasePhaseASelfTest();
    void spawnStressTestLights();
    void spawnStressTestRT();
    void spawnStressTestSurface();
    void spawnStressTestTerrain();
    void spawnStressTestWind();
    void spawnStressTestWater();
    void spawnStressTestSkeleton();
    void spawnStressTestAI();
    void spawnStressTestNAI();
    void configureDefaultPhysics(GameObject& obj) const;
    void buildInstanceBatches(uint32_t frameIndex);
    void updateInstanceDescriptor(uint32_t frameIndex);
    void updateSkinPaletteDescriptor(uint32_t frameIndex); // [FIX-41] Binding 2 = GPU Skinning Bone Palette SSBO
    void importAssetFromFile(const std::string& filepath, bool autoSpawn = true);
    void resolveLoadedSceneAssets();
    bool saveCurrentScene(const std::string& pathOverride = ""); // [FIX-120] Full COGENT_SCENE_V2 project & scene save
    bool loadCurrentScene(const std::string& pathOverride = ""); // [FIX-120] Full COGENT_SCENE_V2 project & scene load + rehydration
    void syncSceneSahBvh(); // [FIX-68] Lazy / toggleable 16-bin SAH-BVH BLAS/TLAS sync & refit
    void syncRadianceCascadesState(); // [FIX-70] True lazy allocate (<24MB ON) / release (0MB OFF) Radiance Cascades GI
    void syncReSTIRState();           // [FIX-71] True lazy allocate (<14MB ON) / release (0MB OFF) ReSTIR DI Pass
    void syncPathTracerState();       // [FIX-72] True lazy allocate (<16MB ON) / release (0MB OFF) Progressive Path Tracer
    void syncSDFGIState();            // [FIX-73] True lazy allocate (<10MB ON) / release (0MB OFF) SVO & 3D SDFGI Pass
    
    // Static Callbacks
    static void mouse_callback(GLFWwindow* window, double xposIn, double yposIn);
    static void framebufferResizeCallback(GLFWwindow* window, int width, int height);
    static void drop_callback(GLFWwindow* window, int count, const char** paths);

    // --- Member Variables (Previously Globals) ---
    
    GLFWwindow* window;
    
    // Subsystems
    GraphicsDevice graphicsDevice; // Main Graphics Device

    // Vulkan Handles (Legacy/Direct Access) - Consider removing if GraphicsDevice covers all
    VkInstance instance = VK_NULL_HANDLE;
    // [OLD BUG] Uninitialized Vulkan handles (especially imguiPool) caused 0xc0000005 crash in cleanup():
    // VkSurfaceKHR surface;
    // VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    // VkDevice device;
    // VkQueue graphicsQueue;
    // VkQueue computeQueue;
    // VkQueue presentQueue;
    // VkCommandPool commandPool;
    // VkCommandBuffer commandBuffer;
    // VkSemaphore imageAvailableSemaphore;
    // VkSemaphore renderFinishedSemaphore;
    // VkFence inFlightFence;
    // VkSwapchainKHR swapchain;
    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue computeQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    
    // [OLD BUG] Single frame-in-flight forced full CPU-GPU lockstep stall on vkWaitForFences every frame:
    // VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    // VkSemaphore imageAvailableSemaphore = VK_NULL_HANDLE;
    // VkSemaphore renderFinishedSemaphore = VK_NULL_HANDLE;
    // VkFence inFlightFence = VK_NULL_HANDLE;
    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    uint32_t currentFrame = 0;

    VkCommandPool commandPool = VK_NULL_HANDLE;
    std::array<VkCommandBuffer, MAX_FRAMES_IN_FLIGHT> commandBuffers = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> imageAvailableSemaphores = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    // [OLD BUG] Sizing renderFinishedSemaphores to MAX_FRAMES_IN_FLIGHT (2) while swapchain has 3 images
    // triggered VUID-vkQueueSubmit-pSignalSemaphores-00067 (reusing semaphore still in use by present engine):
    // std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT> renderFinishedSemaphores = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::vector<VkSemaphore> renderFinishedSemaphores; // 1 semaphore per swapchain image (indexed by imageIndex)
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT> inFlightFences = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::vector<VkFence> imagesInFlight;
    
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    std::vector<VkImage> swapchainImages;
    VkFormat swapchainImageFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D swapchainExtent{};
    std::vector<VkImageView> swapchainImageViews;
    std::vector<VkFramebuffer> swapchainFramebuffers;
    
    // Rendering Subsystems
    GBuffer gBuffer;
    Model myModel;
    RenderPipeline gBufferPipeline;
    GridPipeline gridPipeline;
    RayTracer rayTracer;
    Cogent::RayTracing::BVHBuilder sahBvh; // [FIX-68] Real 16-bin SAH-BVH Acceleration Structure (BLAS/TLAS)
    std::unordered_map<int, uint32_t> meshToBlasId;
    std::unique_ptr<Cogent::Renderer::RT::ReflectionPass> reflectionPass;
    std::unique_ptr<Cogent::Renderer::VolumetricFogPass> volumetricFogPass; // [FIX-60] 160x90x64 Froxel Volumetric Fog & Physical Sky
    std::unique_ptr<Cogent::Renderer::HiZOcclusionPass>  hiZOcclusionPass;  // [FIX-61] Conservative Max-Depth Hi-Z Pyramid
    std::unique_ptr<Cogent::Renderer::RadianceCascadesPass> radianceCascadesPass; // [FIX-70] Lazy-Allocated Noiseless Radiance Cascades GI
    std::unique_ptr<Cogent::Renderer::ReSTIRPass>           restirPass;           // [FIX-71] Lazy-Allocated ReSTIR DI Reservoir Pass
    std::unique_ptr<Cogent::RayTracing::PathTracerPass>     pathTracerPass;       // [FIX-72] Lazy-Allocated Progressive Path Tracer
    std::unique_ptr<Cogent::Renderer::SDFGIPass>            sdfgiPass;            // [FIX-73] Lazy-Allocated SVO & 3D SDFGI Pass
    uint32_t                                                lastActiveDynamicLightCount = 0;
    std::unique_ptr<Cogent::Renderer::Sprite2DPass>      sprite2DPass;      // [FIX-64] Batched 2D & 2.5D HD-2D Sprite/Flipbook Pass
    std::unique_ptr<Cogent::Renderer::Lighting2DPass>    lighting2DPass;    // [FIX-80] 2D Visibility Polygon Lighting & Fog of War Pass
    std::unique_ptr<DeferredLightingPass> deferredLightingPass;
    std::unique_ptr<ShadowPass> shadowPass;
    std::unique_ptr<ScreenSpaceShadows> screenSpaceShadows;
    std::unique_ptr<Cogent::Renderer::SSAO> ssao;
    std::unique_ptr<Cogent::Renderer::TAAPass> taaPass;
    std::unique_ptr<Cogent::Renderer::HDRPipeline> hdrPipeline;
    std::unique_ptr<Cogent::Renderer::VFX::VFXSystem> vfxSystem;
    std::unique_ptr<Cogent::Graphics::ShaderSystem> shaderSystem;
    VkRenderPass lightingRenderPass;
    
    std::unique_ptr<PipelineCache> pipelineCache;
    std::unique_ptr<LightCulling> lightCulling;
    
    // Resources
    Texture myTexture;
    Texture whiteTexture;
    VkSampler textureSampler = VK_NULL_HANDLE;
    
    // Descriptors
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;      // UBO Camera
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    // [OLD BUG] Single descriptorSet & uniformBuffer prevented 2 frames-in-flight:
    // VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> descriptorSets = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    
    VkDescriptorSetLayout textureDescriptorLayout = VK_NULL_HANDLE;  // Set 1: Bindless Textures (0) + GPU Instance SSBO (1)
    VkDescriptorPool textureDescriptorPool = VK_NULL_HANDLE;
    // [OLD CODE] Single texture descriptor set replaced by per-frame sets carrying double-buffered InstanceSSBO:
    // VkDescriptorSet textureDescriptorSet = VK_NULL_HANDLE;
    VkDescriptorSet textureDescriptorSet = VK_NULL_HANDLE; // Alias to slot 0 for compatibility
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> textureDescriptorSets = { VK_NULL_HANDLE, VK_NULL_HANDLE };

    // [PHASE 1 & 2] Dynamic Asset/Material Registry, Imported Textures & Double-Buffered GPU Instancing SSBOs
    Cogent::Resources::AssetRegistry assetRegistry;
    std::vector<std::unique_ptr<Texture>> importedTextures;
    std::vector<std::string> pendingDroppedFiles;
    std::vector<std::string> startupImportPaths;
    std::array<std::unique_ptr<Cogent::Renderer::InstanceBuffer>, MAX_FRAMES_IN_FLIGHT> instanceBuffers;
    std::array<std::unique_ptr<Cogent::Renderer::SkinMatrixBuffer>, MAX_FRAMES_IN_FLIGHT> skinMatrixBuffers; // [FIX-41]
    std::vector<GPUInstanceData> frameInstanceScratch;
    std::vector<glm::mat4>       frameSkinScratch; // [FIX-41] Per-frame packed bone palette upload scratch
    std::vector<DrawBatch> gbufferBatches;
    std::vector<DrawBatch> shadowBatches;
    uint32_t lastGbufferDrawCalls = 0;
    uint32_t lastShadowDrawCalls = 0;
    bool startWithStress5k = false;
    bool startWithStressPhys = false;
    bool startWithTestBP = false;
    bool startWithStressLuau = false;
    bool startWithTestAnim = false;
    bool startWithTestAudio = false;
    bool startWithStressVFX = false;
    bool startWithTestCollab = false;
    bool startWithTestBuild = false;
    bool startWithTestLearn = false;
    bool startWithTestLights = false;
    bool startWithTestRT = false;
    bool startWithTestSurface = false;
    bool startWithTestTerrain = false;
    bool startWithTestWind = false;
    bool startWithTestWater = false;
    bool startWithTestSkeleton = false;
    bool startWithStressAI = false;
    bool startWithTestNAI = false;
    bool startWithTestUI = false;
    bool startWithTestPhysics = false;
    void runPhysicsFix58SelfTest();
    Cogent::Geometry::SmartSurfaceStitcher surfaceStitcher;
    Cogent::Geometry::TerrainGenerator     terrainGenerator;
    Cogent::Geometry::WFCGenerator           wfcGenerator;        // [FIX-74] WFC Modular Level & Dungeon Generator
    int                                      wfcMeshSlot = -1;
    uint64_t                                 wfcActorUuid = 0;
    bool generateWFCDungeon(bool silent = false);
    void clearWFCDungeon();
    Cogent::Geometry::MarchingCubesGenerator marchingCubes;       // [FIX-75] Marching Cubes 3D Voxel Caves & Overhangs
    int                                      voxelCaveMeshSlot = -1;
    uint64_t                                 voxelCaveActorUuid = 0;
    bool generateVoxelCave(bool silent = false);
    void clearVoxelCave();
    bool rebuildProceduralTreeActor(GameObject& obj, bool silent = false); // [FIX-77] Live L-System / Space Col. Tree Mesh Builder
    Cogent::Physics::WindSystem            windSystem;
    Cogent::Physics::WaterSystem           waterSystem;
    Cogent::Physics::Physics2DWorld        physics2DWorld; // [FIX-79] 2D Physics & Platformer Character Controller
    Cogent::Animation::SkeletonSystem      skeletonSystem;
    Cogent::AI::AINavSystem                aiNavSystem;
    glm::vec3 activeSunDirection = glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f));

    // [PHASE 4] Jolt Physics v5.2.0 World & Play-Mode Transform Snapshot
    std::unique_ptr<Cogent::Physics::PhysicsWorld> physicsWorld;
    std::vector<GameObject> playModeSnapshot;
    bool physicsSimActive = false;
    Cogent::Core::CameraBrain cameraBrain; // [FIX-59] Cinemachine Virtual Camera Brain & Physical Camera Driver
    Cogent::Core::CameraPoseOutput lastVCamPose{};
    Cogent::Core::InputActionSystem       inputActions;      // [FIX-62] Enhanced Input Actions + Gamepad + Input Buffer
    Cogent::Core::ScriptObjectPoolManager scriptPoolManager; // [FIX-62] Zero-Allocation Object Pool (C++ & Luau)
    Cogent::Core::CVarSystem              cvarSystem;        // [FIX-64] Interactive Console CVars & Commands

    // [PHASE 5, 6, 7 & 8] Blueprint + Luau VM + Animation Controller + miniaudio 3D Spatial Audio
    Cogent::Scripting::BlueprintRuntime       blueprintRuntime;
    Cogent::Scripting::LuauRuntime            luauRuntime;
    Cogent::Animation::AnimationController    animationController;
    Cogent::Audio::AudioEngine                audioEngine;
    Cogent::Network::CollabSession            collabSession;
    std::unique_ptr<Cogent::Network::CollabSession> collabTestPeer; // Optional live peer during --testcollab
    Cogent::Optimization::PlayAutoOptimizer   playAutoOptimizer;
    bool bpSelfTestLogged = false;
    bool animSelfTestLogged = false;
    bool audioSelfTestLogged = false;
    
    VkDescriptorSetLayout lightingDescriptorLayout = VK_NULL_HANDLE; // G-Buffer Input
    VkDescriptorPool lightingDescriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet lightingDescriptorSet = VK_NULL_HANDLE;
    
    // [OLD BUG] Uninitialized VkDescriptorPool imguiPool; was never created by CogentEngine (EditorUI owns its own):
    // VkDescriptorPool imguiPool;
    VkDescriptorPool imguiPool = VK_NULL_HANDLE;
    VkDescriptorSet sceneDescriptorSet = VK_NULL_HANDLE;
    
    // Uniform Buffers (double-buffered for MAX_FRAMES_IN_FLIGHT)
    // VkBuffer uniformBuffer = VK_NULL_HANDLE;
    // VkDeviceMemory uniformBufferMemory = VK_NULL_HANDLE;
    // void* uniformBufferMapped = nullptr;
    std::array<VkBuffer, MAX_FRAMES_IN_FLIGHT> uniformBuffers = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory, MAX_FRAMES_IN_FLIGHT> uniformBuffersMemory = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*, MAX_FRAMES_IN_FLIGHT> uniformBuffersMapped = { nullptr, nullptr };
    
    // Systems
    std::unique_ptr<Cogent::Memory::LinearAllocator> frameAllocator;
    std::unique_ptr<RenderGraph> renderGraph; // Fixed namespace
    std::unique_ptr<Cogent::Renderer::ModelPreviewPass> modelPreviewPass; // [FIX-49] Dedicated Isolated 3D Studio Stage
    std::unique_ptr<Cogent::Renderer::ModelPreviewPass> cameraPipPass;    // [FIX-101] Collapsible Multi-Camera PiP Live Preview (384x216, 0ms when minimized!)
    std::unique_ptr<Cogent::Renderer::VisibilitySystem> visibilitySystem;
    std::unique_ptr<Cogent::Resources::Streamer> streamer;
    
    // Scene Data
    std::vector<GameObject> gameObjects;
    std::vector<const GameObject*> visibleObjects; // Results from culling
    // Camera mainCamera; // Removed private duplicate
    
    // Game State
    AppState currentState = AppState::LOADING;
    ProjectMode projectMode = ProjectMode::MODE_3D;
    EditorUI editorUI;
    
    std::vector<Model> meshes; 
    int selectedObjectIndex = -1;
    ObjectPushConstant selectedObject{};
    
    // Input State
    bool showCursor = false;
    bool lastCtrlState = false;
    bool firstMouse = true;
    float lastX = 1920 / 2.0f;
    float lastY = 1080 / 2.0f;
    
    // Time
    float deltaTime = 0.0f;
    float lastFrame = 0.0f;
    float frameGameplayDt = 0.0f; // [FIX-81] Hitstop-modulated gameplay dt (0.0 during freeze frame)
    Cogent::Core::HitstopController hitstopController;
    glm::vec2 parallaxAnchor2D = glm::vec2(0.0f);
    
    // Viewport & Display Mode State
    glm::vec2 renderingViewportSize = {1920, 1080};
    bool framebufferResized = false;
    int  currentDisplayMode = 0; // 0=Windowed, 1=Borderless Fullscreen, 2=Exclusive Fullscreen
    int  windowedPosX = 80;
    int  windowedPosY = 60;
    int  windowedWidth = 1600;
    int  windowedHeight = 900;
    bool prevF11Pressed = false;
    std::vector<float> playVelZ; // Simple Play-mode vertical physics velocity per GameObject
    
    // [FIX-84] Per-Actor XPBD Cloth / Rope / Soft Body Solver Registry (keyed by GameObject::uuid)
    std::unordered_map<uint64_t, Cogent::Physics::XPBDSolver> xpbdSolvers;
    void stepAndSyncXPBDActors(float dt, bool isPlaying);

    // [FIX-85] Lazy-Allocated Shallow Water 2D Ripples & SPH/PBF Fluid Solver (nullptr = 0 MB / 0 ms when OFF!)
    std::unique_ptr<Cogent::Physics::FluidSolverManager> fluidSolver;
    void syncFluidSimState();

    // [FIX-86] Voronoi 3D Pre-Fracture & Structural Connectivity Debris Pool
    Cogent::Core::ObjectPool<Cogent::Geometry::DebrisRecord> debrisPool{ 256 };
    int fractureActorVoronoi(int actorIdx, int cellCount);
    // [FIX-104] Detaches a SubMesh (weapon/prop/accessory) into an independent standalone root actor (parentId = -1)
    int detachSubMeshAsStandaloneActor(int actorIdx, int subMeshIdx);

    // [FIX-87] 3D Raycast Vehicle Physics Simulators (Pacejka Magic Formula + Ackermann)
    std::unordered_map<uint64_t, Cogent::Physics::VehicleSimulator> vehicleSimulators;
    void stepVehicleActors(float dt, bool isPlaying);

    // [FIX-88] 3D Kinematic Character Controllers (Step-Up, Slope Limit, Moving Platforms, Vault) & Day-Night Cycle
    std::unordered_map<uint64_t, Cogent::Gameplay::CharacterController3D> character3DControllers;
    std::unordered_map<uint64_t, glm::vec3> prevActorPosForChar3D;
    void stepCharacter3DActors(float dt, bool isPlaying);
    void updateDayNightCycle(float dt, bool isPlaying);

    // [FIX-89] Gameplay Ability System (GAS), Combat Hurtboxes & Ballistic/Homing Projectiles
    Cogent::Gameplay::GameplayCombatManager gasCombatManager;
    void stepGASAndCombat(float dt, bool isPlaying);

    // [FIX-90] RPG Systems (Inventory, Equipment, Weighted Loot, Quest DAG & Branching Dialogue)
    Cogent::Gameplay::RPGManager rpgManager;
    void stepRPGSystems();

    // [FIX-92] In-Engine 3D Mesh Editor & Non-Destructive Modifier Stack Evaluator (Recycled GPU Slot)
    void stepMeshModifierActors();

    // [FIX-95] World Partition Cell Streaming & Floating Origin (Double-Precision Large Worlds)
    Cogent::Scene::WorldPartitionSystem worldPartition;
    bool worldPartitionWasEnabled = false;
    void stepWorldPartition();

    // [FIX-97] Local Save-Slot & Autosave Serialization Manager (Atomic Write-Then-Rename + CRC32)
    Cogent::Scene::SaveGameManager saveGameManager;

    // [FIX-98] In-Game Photo Mode (F12), Vulkan Framebuffer PNG Capture, Multi-Monitor & XInput Haptics
    Cogent::Platform::PhotoModeState photoMode;
    uint32_t lastPresentedImageIndex     = 0;
    bool     hasPresentedFrame           = false;
    bool     swapchainSupportsTransferSrc = false;
    bool     f12WasDown                  = false;
    void     togglePhotoMode();
    bool     captureScreenshotPNG(const std::string& explicitPath = "");

    // Constants
    static constexpr uint32_t WIDTH = 1920;
    static constexpr uint32_t HEIGHT = 1080;
    
public:
    // [OLD BUG] Started at (0,5,5) looking -Y (+X was on the left):
    // Camera mainCamera{glm::vec3(0.0f, 5.0f, 5.0f)}; // Pointing back at 0,0,0
    Camera mainCamera{glm::vec3(0.0f, -6.5f, 3.8f)}; // Classic 3/4 Z-up editor view looking toward origin
};
