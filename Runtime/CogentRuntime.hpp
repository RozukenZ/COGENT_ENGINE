#pragma once

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>

#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"
#include "../Core/CPakArchive.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Graphics/ShaderSystem.hpp"
#include "../Core/Graphics/PipelineCache.hpp"
#include "../Renderer/GBuffer.hpp"
#include "../Renderer/RenderPipeline.hpp"
#include "../Renderer/DeferredLightingPass.hpp"
#include "../Renderer/RayTracing/ReflectionPass.hpp"
#include "../Renderer/ShadowPass.hpp"
#include "../Renderer/ScreenSpaceShadows.hpp"
#include "../Renderer/SSAO.hpp"
#include "../Renderer/TAAPass.hpp"
#include "../Renderer/HDRPipeline.hpp"
#include "../Renderer/Lighting/LightCulling.hpp"
#include "../Renderer/Visibility/VisibilitySystem.hpp"
#include "../Renderer/InstanceBuffer.hpp"
#include "../Renderer/VFX/VFXSystem.hpp"
#include "../Resources/Model.hpp"
#include "../Resources/Texture.hpp"
#include "../Resources/AssetRegistry.hpp"
#include "../Physics/PhysicsWorld.hpp"
#include "../Physics/WindSystem.hpp"
#include "../Physics/WaterSystem.hpp"
#include "../Animation/SkeletonSystem.hpp"
#include "../AI/Navigation/AINavSystem.hpp"
#include "../AI/NAIManager.hpp"
#include "../Geometry/SmartSurfaceStitcher.hpp"
#include "../Audio/AudioEngine.hpp"
#include "../Optimization/PlayAutoOptimizer.hpp"

struct lua_State;

namespace Cogent::Runtime {

// Standalone Zero-Editor Shipping Game Runtime (COGENT_Runtime.exe)
// Loads compressed game.cpak, executes AOT Luau binary bytecode (Luau.VM only),
// Jolt Physics v5.2.0, miniaudio 3D, GPU Compute VFX & Vulkan Deferred PBR -> direct Blit!
class CogentRuntime {
public:
    CogentRuntime(const std::string& pakPath, float benchSeconds = 0.0f, bool headlessUncapped = false);
    ~CogentRuntime();

    void run();

private:
    void initWindow();
    void initVulkan();
    void initResources();
    void loadPackageOrDefaultScene();
    void initAotLuauVM();
    void tickAotLuauVM(float dt, float totalTime);
    void shutdownAotLuauVM();

    void createSurface();
    void createSwapchain();
    void createDescriptorSetLayouts();
    void createUniformBuffers();
    void createDescriptorPoolsAndSets();
    void createCommandPoolAndBuffers();
    void createSyncObjects();

    void buildInstanceBatches(uint32_t frameIndex);
    void updateInstanceDescriptor(uint32_t frameIndex);
    void updateUniformBuffer(uint32_t frameIndex);
    void recordCommandBuffer(VkCommandBuffer cmd, uint32_t imageIndex);
    void drawFrame();
    void mainLoop();
    void cleanup();

    static void framebufferResizeCallback(GLFWwindow* w, int width, int height);

    std::string m_pakPath;
    float       m_benchSeconds = 0.0f;
    bool        m_uncappedVSync = false;

    GLFWwindow* m_window = nullptr;
    uint32_t    m_width  = 1600;
    uint32_t    m_height = 900;
    bool        m_framebufferResized = false;

    GraphicsDevice m_graphicsDevice; // Validation layers OFF in shipping runtime!
    VkSurfaceKHR   m_surface = VK_NULL_HANDLE;

    VkSwapchainKHR       m_swapchain = VK_NULL_HANDLE;
    VkFormat             m_swapchainFormat = VK_FORMAT_B8G8R8A8_SRGB;
    VkExtent2D           m_swapchainExtent{ 1600, 900 };
    std::vector<VkImage> m_swapchainImages;

    static constexpr uint32_t MAX_FRAMES_IN_FLIGHT = 2;
    uint32_t m_currentFrame = 0;

    VkCommandPool m_commandPool = VK_NULL_HANDLE;
    std::array<VkCommandBuffer, MAX_FRAMES_IN_FLIGHT> m_commandBuffers{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkSemaphore, MAX_FRAMES_IN_FLIGHT>     m_imageAvailable{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::vector<VkSemaphore>                          m_renderFinished;
    std::array<VkFence, MAX_FRAMES_IN_FLIGHT>         m_inFlightFences{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::vector<VkFence>                              m_imagesInFlight;

    // Vulkan Deferred PBR + Compute VFX Pipeline (Zero ImGui!)
    GBuffer                                        m_gBuffer;
    RenderPipeline                                 m_gBufferPipeline;
    std::unique_ptr<PipelineCache>                 m_pipelineCache;
    std::unique_ptr<Cogent::Graphics::ShaderSystem> m_shaderSystem;
    std::unique_ptr<ShadowPass>                    m_shadowPass;
    std::unique_ptr<ScreenSpaceShadows>            m_sssPass;
    std::unique_ptr<Cogent::Renderer::SSAO>        m_ssao;
    std::unique_ptr<LightCulling>                  m_lightCulling;
    std::unique_ptr<Cogent::Renderer::RT::ReflectionPass> m_reflectionPass;
    std::unique_ptr<DeferredLightingPass>          m_deferredLighting;
    std::unique_ptr<Cogent::Renderer::TAAPass>     m_taaPass;
    std::unique_ptr<Cogent::Renderer::HDRPipeline> m_hdrPipeline;
    std::unique_ptr<Cogent::Renderer::VFX::VFXSystem> m_vfxSystem;
    std::unique_ptr<Cogent::Renderer::VisibilitySystem> m_visibility;

    VkDescriptorSetLayout m_cameraLayout  = VK_NULL_HANDLE;
    VkDescriptorPool      m_cameraPool    = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_cameraSets{ VK_NULL_HANDLE, VK_NULL_HANDLE };

    VkDescriptorSetLayout m_texInstLayout = VK_NULL_HANDLE;
    VkDescriptorPool      m_texInstPool   = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, MAX_FRAMES_IN_FLIGHT> m_texInstSets{ VK_NULL_HANDLE, VK_NULL_HANDLE };

    std::array<VkBuffer, MAX_FRAMES_IN_FLIGHT>       m_uboBuffers{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory, MAX_FRAMES_IN_FLIGHT> m_uboMemory{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*, MAX_FRAMES_IN_FLIGHT>          m_uboMapped{ nullptr, nullptr };

    std::array<std::unique_ptr<Cogent::Renderer::InstanceBuffer>, MAX_FRAMES_IN_FLIGHT> m_instanceBuffers;
    std::vector<GPUInstanceData> m_instanceScratch;
    std::vector<DrawBatch>       m_gbufferBatches;
    std::vector<DrawBatch>       m_shadowBatches;

    Texture                           m_whiteTexture;
    VkSampler                         m_textureSampler = VK_NULL_HANDLE;
    Cogent::Resources::AssetRegistry  m_assetRegistry;
    std::vector<Model>                m_meshes;

    // Gameplay, Physics, Audio, AOT Bytecode VM & PlayAutoOptimizer
    Cogent::Tools::CPakArchive                 m_pak;
    Cogent::Core::EngineSettings               m_settings;
    Cogent::Optimization::PlayAutoOptimizer    m_autoOptimizer;
    std::unique_ptr<Cogent::Physics::PhysicsWorld> m_physics;
    Cogent::Physics::WindSystem                    m_windSystem;
    Cogent::Physics::WaterSystem                   m_waterSystem;
    Cogent::Animation::SkeletonSystem              m_skeletonSystem;
    Cogent::AI::AINavSystem                        m_aiNavSystem;
    Cogent::Geometry::SmartSurfaceStitcher         m_surfaceStitcher;
    Cogent::Audio::AudioEngine                 m_audio;

    struct AotActorScript {
        uint64_t    actorUuid = 0;
        int         tickRef   = -1;
        std::string chunkName;
    };
    lua_State*                  m_luaState = nullptr;
    std::vector<AotActorScript> m_aotScripts;

    std::vector<GameObject>        m_gameObjects;
    std::vector<const GameObject*> m_visibleObjects;
    Camera                         m_camera;
    glm::vec4                      m_bgColor{ 0.12f, 0.12f, 0.14f, 1.0f };
    glm::mat4                      m_prevView{ 1.0f };
    glm::mat4                      m_prevProj{ 1.0f };
    std::string                    m_projectTitle = "COGENT Game Runtime";

    bool     m_vfxEnabled       = false;
    uint32_t m_vfxParticleCount = 0;
    int      m_vfxPresetIndex   = 0;

    float    m_deltaTime        = 0.016f;
    uint64_t m_frameCounter     = 0;
    uint32_t m_lastDrawCalls    = 0;
};

} // namespace Cogent::Runtime
