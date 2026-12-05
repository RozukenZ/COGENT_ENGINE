#pragma once

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <glm/glm.hpp>
#include <string>
#include <cstdint>
#include "../../Core/Graphics/GraphicsDevice.hpp"

namespace Cogent::Renderer::VFX {

static constexpr uint32_t MAX_VFX_PARTICLES = 65536;

enum class VFXPresetId : int {
    GoldSparks   = 0,
    EmberFire    = 1,
    ArcanePortal = 2,
    HeavySmoke   = 3,
    CyberSnow    = 4
};

struct VFXEmitterConfig {
    bool      enabled          = false;
    int       presetId         = 0;
    uint32_t  particleCount    = 8192;
    glm::vec3 emitterPos       = glm::vec3(0.0f, 0.0f, 1.2f);
    float     emitRadius       = 0.35f;
    glm::vec3 baseVelocity     = glm::vec3(0.0f, 0.0f, 3.8f);
    float     velocitySpread   = 2.6f;
    float     gravityZ         = -5.2f;
    float     drag             = 0.45f;
    float     swirlStrength    = 2.8f;
    float     turbulence       = 1.8f;
    float     floorBounce      = 0.55f;
    float     floorZ           = 0.04f;
    float     startSize        = 0.07f;
    float     endSize          = 0.015f;
    float     minLife          = 0.9f;
    float     maxLife          = 2.6f;
    glm::vec3 colorStart       = glm::vec3(1.00f, 0.84f, 0.32f);
    glm::vec3 colorEnd         = glm::vec3(0.92f, 0.36f, 0.08f);
    float     hdrBloomBoost    = 3.2f;
    int       attachedActorIdx = -1; // >= 0 follows GameObject world position automatically
};

// Matches vfx_update.comp std430 GPUParticle (80 bytes)
struct alignas(16) GPUParticle {
    glm::vec4 posLife;
    glm::vec4 velMaxLife;
    glm::vec4 colorStart;
    glm::vec4 colorEnd;
    glm::vec4 params;
};
static_assert(sizeof(GPUParticle) == 80, "GPUParticle must match GLSL std430 layout (80 bytes)");

// Matches vfx_update.comp Push Constant block (112 bytes <= 128 byte guaranteed Vulkan minimum)
struct alignas(16) VFXPushConstants {
    glm::vec4 emitterPosCount;
    glm::vec4 emitterParams;
    glm::vec4 spawnVelocity;
    glm::vec4 shapeSize;
    glm::vec4 colorStart;
    glm::vec4 colorEnd;
    glm::vec4 extra;
};
static_assert(sizeof(VFXPushConstants) == 112, "VFXPushConstants must match GLSL push_constant layout (112 bytes)");

// Vulkan Compute Particle Simulator + Additive HDR Billboard Renderer (Phase 9)
class VFXSystem {
public:
    explicit VFXSystem(GraphicsDevice& device);
    ~VFXSystem();

    VFXSystem(const VFXSystem&) = delete;
    VFXSystem& operator=(const VFXSystem&) = delete;

    void init(VkDescriptorSetLayout cameraSetLayout, VkRenderPass hdrRenderPass);
    void recreateRenderPipeline(VkRenderPass hdrRenderPass);
    void cleanup();

    // Presets & Live Burst Triggers (callable from UI, Luau VFX.spawn & Blueprint Spawn VFX)
    void applyPreset(VFXPresetId preset, bool preserveCount = false);
    void triggerBurst(const std::string& presetName, const glm::vec3& worldPos, uint32_t count = 8192);
    void requestBurst() { pendingBurst = true; }

    // GPU Frame Execution
    void dispatchCompute(VkCommandBuffer cmd, float deltaTime, float elapsedTime);
    void render(VkCommandBuffer cmd, VkDescriptorSet cameraDescriptorSet);

    VFXEmitterConfig&       getConfig()       { return config; }
    const VFXEmitterConfig& getConfig() const { return config; }
    uint32_t                getActiveParticleCount() const { return config.enabled ? config.particleCount : 0u; }
    bool                    isInitialized() const { return initialized; }

private:
    GraphicsDevice& device;
    VFXEmitterConfig config{};

    VkBuffer      particleBuffer     = VK_NULL_HANDLE;
    VmaAllocation particleAllocation = VK_NULL_HANDLE;

    VkDescriptorSetLayout cameraLayout        = VK_NULL_HANDLE;
    VkDescriptorSetLayout vfxDescriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool      descriptorPool      = VK_NULL_HANDLE;
    VkDescriptorSet       vfxDescriptorSet    = VK_NULL_HANDLE;

    VkPipelineLayout computePipelineLayout  = VK_NULL_HANDLE;
    VkPipeline       computePipeline        = VK_NULL_HANDLE;
    VkPipelineLayout graphicsPipelineLayout = VK_NULL_HANDLE;
    VkPipeline       graphicsPipeline       = VK_NULL_HANDLE;

    bool initialized      = false;
    bool needsGpuZeroInit = true;
    bool pendingBurst     = false;

    VkShaderModule createShaderModule(const std::string& spvPath);
    void createStorageBuffer();
    void createDescriptors();
    void createComputePipeline();
    void createGraphicsPipeline(VkRenderPass hdrRenderPass);
};

} // namespace Cogent::Renderer::VFX
