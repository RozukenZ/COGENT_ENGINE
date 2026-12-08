#pragma once

#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <glm/glm.hpp>
#include <string>
#include <cstdint>
#include <memory>
#include "../../Core/Graphics/GraphicsDevice.hpp"
#include "../../Resources/Texture.hpp"

namespace Cogent::Renderer::VFX {

static constexpr uint32_t MAX_VFX_PARTICLES = 65536;

enum class VFXPresetId : int {
    GoldSparks   = 0,
    EmberFire    = 1,
    ArcanePortal = 2,
    HeavySmoke   = 3,
    CyberSnow    = 4
};

// [FIX-35] Emitter Shape modes (matches vfx_update.comp shapeExtra.x)
enum class VFXEmitterShape : int {
    Sphere = 0,
    Point  = 1,
    Cone   = 2,
    Box    = 3,
    Ring   = 4
};

// [FIX-35] Dual Pipeline Blend modes
enum class VFXBlendMode : int {
    Additive   = 0, // Fire, sparks, magic, HDR energy
    AlphaBlend = 1  // Smoke, dust, leaves, custom PNG sprites
};

struct VFXEmitterConfig {
    bool      enabled          = false;
    int       presetId         = 0;
    uint32_t  particleCount    = 8192;
    int       emitterShape     = 0;       // [FIX-35] 0=Sphere, 1=Point, 2=Cone, 3=Box, 4=Ring
    glm::vec3 emitterPos       = glm::vec3(0.0f, 0.0f, 1.2f);
    float     emitRadius       = 0.35f;
    float     coneAngleDeg     = 28.0f;   // [FIX-35] Cone emitter half-angle (degrees)
    float     boxHeight        = 1.0f;    // [FIX-35] Box emitter Z extent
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
    glm::vec3 colorMid         = glm::vec3(1.00f, 0.62f, 0.18f); // [FIX-35] 3-stop Color-over-Life
    glm::vec3 colorEnd         = glm::vec3(0.92f, 0.36f, 0.08f);
    float     hdrBloomBoost    = 3.2f;
    float     rotationSpeed    = 1.2f;    // [FIX-35] Billboard spin speed (rad/s)
    int       blendMode        = 0;       // [FIX-35] 0=Additive HDR, 1=Alpha Blend
    bool      depthTest        = true;    // [FIX-35] Per-pixel GBuffer_Depth occlusion
    float     softDepthFade    = 0.35f;   // [FIX-35] Soft particle edge fade (meters)
    int       flipbookCols     = 1;       // [FIX-35] Custom texture flipbook columns (1..16)
    int       flipbookRows     = 1;       // [FIX-35] Custom texture flipbook rows (1..16)
    float     flipbookSpeed    = 1.0f;    // [FIX-35] Flipbook playback cycles over lifetime
    std::string customTexturePath;        // [FIX-35] Imported custom PNG/JPG/TGA sprite path
    int       attachedActorIdx = -1;      // >= 0 follows GameObject world position automatically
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

// [OLD CODE] 112-byte VFXPushConstants without emitter shape parameters
// Matches vfx_update.comp Push Constant block (128 bytes == guaranteed Vulkan minimum)
struct alignas(16) VFXPushConstants {
    glm::vec4 emitterPosCount;
    glm::vec4 emitterParams;
    glm::vec4 spawnVelocity;
    glm::vec4 shapeSize;
    glm::vec4 colorStart;
    glm::vec4 colorEnd;
    glm::vec4 extra;
    glm::vec4 shapeExtra; // [FIX-35] x=shape(0..4), y=coneAngleRad, z=boxHeight, w=0
};
static_assert(sizeof(VFXPushConstants) == 128, "VFXPushConstants must match GLSL push_constant layout (128 bytes)");

// [FIX-35] Matches vfx_render.vert / vfx_render.frag Push Constant block (48 bytes)
struct alignas(16) VFXRenderPushConstants {
    glm::vec4 flipbookAndFlags; // x=cols, y=rows, z=useCustomTex(0/1), w=blendMode(0/1)
    glm::vec4 midColorAndRot;   // rgb=HDR midColor, w=rotationSpeedRad
    glm::vec4 depthSoftness;    // x=depthTest(0/1), y=softFadeDist, z=flipbookSpeed, w=alphaScale
};
static_assert(sizeof(VFXRenderPushConstants) == 48, "VFXRenderPushConstants must match GLSL push_constant layout (48 bytes)");

// Vulkan Compute Particle Simulator + Dual-Pipeline (Additive + Alpha Blend) Depth-Tested Billboard Renderer
class VFXSystem {
public:
    explicit VFXSystem(GraphicsDevice& device);
    ~VFXSystem();

    VFXSystem(const VFXSystem&) = delete;
    VFXSystem& operator=(const VFXSystem&) = delete;

    void init(VkDescriptorSetLayout cameraSetLayout, VkRenderPass hdrRenderPass);
    void recreateRenderPipeline(VkRenderPass hdrRenderPass);
    void updateDepthDescriptor(VkImageView depthView, VkSampler sampler); // [FIX-35] Bind GBuffer_Depth to binding=2
    void cleanup();

    // [FIX-35] Custom Particle Image / Sprite Sheet Texture Management
    bool loadCustomTexture(const std::string& filepath);
    void clearCustomTexture();
    bool hasCustomTexture() const { return customTexture != nullptr; }
    const std::string& getLoadedTexturePath() const { return loadedTexturePath; }

    // [FIX-35] Custom VFX Preset Save / Load (.cvfx)
    bool savePresetToFile(const std::string& filepath) const;
    bool loadPresetFromFile(const std::string& filepath);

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

    // [FIX-35] Fallback 1x1 white texture + optional user-imported PNG/JPG/TGA sprite sheet
    std::unique_ptr<Texture> fallbackTexture;
    std::unique_ptr<Texture> customTexture;
    std::string              loadedTexturePath;

    VkDescriptorSetLayout cameraLayout        = VK_NULL_HANDLE;
    VkDescriptorSetLayout vfxDescriptorLayout = VK_NULL_HANDLE;
    VkDescriptorPool      descriptorPool      = VK_NULL_HANDLE;
    VkDescriptorSet       vfxDescriptorSet    = VK_NULL_HANDLE;

    VkPipelineLayout computePipelineLayout  = VK_NULL_HANDLE;
    VkPipeline       computePipeline        = VK_NULL_HANDLE;
    VkPipelineLayout graphicsPipelineLayout = VK_NULL_HANDLE;
    // [OLD CODE] VkPipeline graphicsPipeline = VK_NULL_HANDLE;
    VkPipeline       additivePipeline       = VK_NULL_HANDLE; // [FIX-35] BlendMode 0: Additive HDR
    VkPipeline       alphaBlendPipeline     = VK_NULL_HANDLE; // [FIX-35] BlendMode 1: Alpha Blend (smoke/sprites)

    bool initialized      = false;
    bool needsGpuZeroInit = true;
    bool pendingBurst     = false;

    VkShaderModule createShaderModule(const std::string& spvPath);
    void createStorageBuffer();
    void createFallbackTexture();
    void updateParticleTextureDescriptor(VkImageView view, VkSampler sampler);
    void createDescriptors();
    void createComputePipeline();
    void createGraphicsPipeline(VkRenderPass hdrRenderPass);
};

} // namespace Cogent::Renderer::VFX
