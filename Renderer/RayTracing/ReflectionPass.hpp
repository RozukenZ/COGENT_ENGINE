#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <vector>
#include <cstdint>
#include <string>
#include "../../Core/Graphics/GraphicsDevice.hpp"
#include "../../Core/Types.hpp"
#include "../GBuffer.hpp"

namespace Cogent::Renderer::RT {

// 64-byte GPU scene proxy primitive for universal low-spec Software Compute LBVH
struct RTPrimitiveGPU {
    glm::vec4 boundsMinAndType;   // xyz = world AABB min, w = shapeType (0=Box, 1=Sphere)
    glm::vec4 boundsMaxAndEmiss;  // xyz = world AABB max, w = emissiveStrength
    glm::vec4 albedoAndRoughness; // rgb = linear albedo, w = roughness
    glm::vec4 centerAndRadius;    // xyz = world center, w = sphere radius (or metallic for box)
};
static_assert(sizeof(RTPrimitiveGPU) == 64, "RTPrimitiveGPU must be 64 bytes for std430");

// 32-byte Morton-sorted Binary LBVH Node (matches GLSL std430 byte-for-byte)
struct LBVHNodeGPU {
    glm::vec3 bMin;
    int32_t   leftChild;  // >= 0: internal node index; < 0: leaf => primIndex = -(leftChild + 1)
    glm::vec3 bMax;
    int32_t   rightChild; // internal right child index (unused on leaf)
};
static_assert(sizeof(LBVHNodeGPU) == 32, "LBVHNodeGPU must be 32 bytes for std430");
static_assert(offsetof(LBVHNodeGPU, leftChild) == 12, "LBVHNodeGPU leftChild offset mismatch");
static_assert(offsetof(LBVHNodeGPU, rightChild) == 28, "LBVHNodeGPU rightChild offset mismatch");

// 96-byte Push Constant shared by rt_reflect.comp & rt_denoise.comp (under 128B Vulkan guaranteed limit)
struct ReflectionPushConstant {
    glm::vec4  skyZenithAndAmbient;  // rgb=skyZenith, w=ambientStrength
    glm::vec4  skyHorizonAndMaxDist; // rgb=skyHorizon, w=maxRayDist
    glm::vec4  skyGroundAndRoughCut; // rgb=skyGround, w=globalRoughnessCutoff
    glm::uvec4 dimsAndFlags;         // x=halfW, y=halfH, z=frameIdx, w=packedFlags
    glm::uvec4 bvhCounts;            // x=nodeCount, y=primCount, z=fullW, w=fullH
    glm::vec4  sunDirAndIntensity;   // xyz=sunTravelDir, w=sunIntensity
};
static_assert(sizeof(ReflectionPushConstant) == 96, "ReflectionPushConstant must be 96 bytes");

struct ReflectionTelemetry {
    uint32_t primitiveCount = 0;
    uint32_t bvhNodeCount   = 0;
    uint32_t mirrorActors   = 0;
    uint32_t halfWidth      = 0;
    uint32_t halfHeight     = 0;
    float    bvhBuildMs     = 0.0f;
    bool     hwRayQueryCapable = false;
    bool     active         = false;
};

class ReflectionPass {
public:
    static constexpr uint32_t MAX_FRAMES        = 2;
    static constexpr uint32_t MAX_RT_PRIMITIVES = 2048;
    static constexpr uint32_t MAX_LBVH_NODES    = MAX_RT_PRIMITIVES * 2;

    ReflectionPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~ReflectionPass();

    void init(VkDescriptorSetLayout cameraGlobalSetLayout);
    void resize(VkExtent2D newFullExtent, const GBuffer& gbuffer);
    void updateGBufferDescriptors(const GBuffer& gbuffer);

    // Builds Morton-sorted LBVH on CPU (< 0.15ms for 500 actors) and uploads to double-buffered SSBO
    void updateSceneBVH(const std::vector<GameObject>& gameObjects, uint32_t frameIndex);

    // Dispatches Hybrid SSR-First -> Software Compute LBVH -> Temporal/Bilateral Denoiser
    void execute(VkCommandBuffer cmd,
                 VkDescriptorSet cameraGlobalSet,
                 uint32_t frameIndex,
                 bool enabled,
                 int qualityTier,
                 int backendMode,
                 bool denoiseEnabled,
                 bool globalGlossFallback,
                 const glm::vec3& skyZenith,
                 const glm::vec3& skyHorizon,
                 const glm::vec3& skyGround,
                 float ambientStrength,
                 const glm::vec3& sunDir,
                 float sunIntensity);

    VkImage     getOutputImage()   const { return denoisedImage; }
    VkImageView getOutputView()    const { return denoisedView; }
    VkSampler   getLinearSampler() const { return linearSampler; }
    const ReflectionTelemetry& getTelemetry() const { return telemetry; }

private:
    void createImages();
    void destroyImages();
    void createBuffers();
    void createDescriptors();
    void createPipelines();
    void transitionImage(VkCommandBuffer cmd, VkImage img,
                         VkImageLayout oldL, VkImageLayout newL,
                         VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS);

    int32_t buildBVHRecursive(const std::vector<uint32_t>& sortedIndices,
                              const std::vector<uint32_t>& mortonCodes,
                              int start, int end,
                              std::vector<LBVHNodeGPU>& outNodes,
                              const std::vector<RTPrimitiveGPU>& prims);

    GraphicsDevice& device;
    VkExtent2D fullExtent{};
    VkExtent2D halfExtent{};

    VkDescriptorSetLayout cameraSetLayout = VK_NULL_HANDLE;

    // Images (Half-Resolution R16G16B16A16_SFLOAT — ~12 MB total VRAM even at 1080p!)
    VkImage        rawImage      = VK_NULL_HANDLE;
    VkDeviceMemory rawMemory     = VK_NULL_HANDLE;
    VkImageView    rawView       = VK_NULL_HANDLE;

    VkImage        denoisedImage = VK_NULL_HANDLE;
    VkDeviceMemory denoisedMem   = VK_NULL_HANDLE;
    VkImageView    denoisedView  = VK_NULL_HANDLE;

    VkImage        historyImage  = VK_NULL_HANDLE;
    VkDeviceMemory historyMem    = VK_NULL_HANDLE;
    VkImageView    historyView   = VK_NULL_HANDLE;

    VkSampler      linearSampler  = VK_NULL_HANDLE;
    VkSampler      nearestSampler = VK_NULL_HANDLE;

    // Double-buffered Host-Visible SSBOs for Zero-Stall Per-Frame LBVH Updates
    VkBuffer       primBuffers[MAX_FRAMES]   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory primMemories[MAX_FRAMES]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    void*          primMapped[MAX_FRAMES]    = { nullptr, nullptr };

    VkBuffer       nodeBuffers[MAX_FRAMES]   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory nodeMemories[MAX_FRAMES]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    void*          nodeMapped[MAX_FRAMES]    = { nullptr, nullptr };

    // Trace Pipeline (rt_reflect.comp)
    VkDescriptorSetLayout traceSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout      tracePipeLayout = VK_NULL_HANDLE;
    VkPipeline            tracePipeline  = VK_NULL_HANDLE;
    VkDescriptorSet       traceSets[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };

    // Denoise Pipeline (rt_denoise.comp)
    VkDescriptorSetLayout denoiseSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout      denoisePipeLayout = VK_NULL_HANDLE;
    VkPipeline            denoisePipeline  = VK_NULL_HANDLE;
    VkDescriptorSet       denoiseSet       = VK_NULL_HANDLE;

    VkDescriptorPool      descriptorPool   = VK_NULL_HANDLE;

    // Reusable CPU scratch buffers (0 heap allocations per frame after warmup!)
    std::vector<RTPrimitiveGPU> cpuPrimitives;
    std::vector<LBVHNodeGPU>    cpuNodes;
    std::vector<uint32_t>       mortonCodes;
    std::vector<uint32_t>       sortedIndices;

    uint32_t frameCounter = 0;
    bool     historyValid = false;
    bool     initialized  = false;
    ReflectionTelemetry telemetry{};
};

} // namespace Cogent::Renderer::RT
