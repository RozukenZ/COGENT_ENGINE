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
#include "../../Resources/Model.hpp"
#include "../GBuffer.hpp"

namespace Cogent::Renderer::RT {

// [OLD CODE - Flat AABB-only 64-byte RTPrimitiveGPU reflected every mesh as a flat axis-aligned box!]
// struct RTPrimitiveGPU {
//     glm::vec4 boundsMinAndType;   // xyz = world AABB min, w = shapeType (0=Box, 1=Sphere)
//     glm::vec4 boundsMaxAndEmiss;  // xyz = world AABB max, w = emissiveStrength
//     glm::vec4 albedoAndRoughness; // rgb = linear albedo, w = roughness
//     glm::vec4 centerAndRadius;    // xyz = world center, w = sphere radius (or metallic for box)
// };

// [FIX-27] 128-byte TLAS Instance Primitive with exact world->local invModel + Mesh BLAS root node!
struct RTPrimitiveGPU {
    glm::mat4 invModel;           //   0..63: inverse world matrix (exact rotation/non-uniform scale!)
    glm::vec4 boundsMinAndBlas;   //  64..79: xyz = world AABB min, w = float(blasRootNode) (-1 = OBB fallback)
    glm::vec4 boundsMaxAndEmiss;  //  80..95: xyz = world AABB max, w = emissiveStrength
    glm::vec4 albedoAndRoughness; //  96..111: rgb = linear albedo, w = roughness
    glm::vec4 centerAndMeta;      // 112..127: xyz = world center, w = metallic
};
static_assert(sizeof(RTPrimitiveGPU) == 128, "RTPrimitiveGPU must be 128 bytes for std430");

// [FIX-27] 64-byte Precomputed Local-Space Triangle for Moller-Trumbore Ray-Triangle Intersection
struct RTTriangleGPU {
    glm::vec4 v0;     // xyz = local vertex 0
    glm::vec4 e1;     // xyz = v1 - v0
    glm::vec4 e2;     // xyz = v2 - v0
    glm::vec4 normal; // xyz = normalized local triangle/smooth normal
};
static_assert(sizeof(RTTriangleGPU) == 64, "RTTriangleGPU must be 64 bytes for std430");

// [FIX-27] 32-byte Per-Mesh Bottom-Level BVH (BLAS) Node (matches GLSL std430 byte-for-byte)
struct BLASNodeGPU {
    glm::vec3 bMin;
    int32_t   leftOrFirstTri;  // >= 0: internal left child; < 0: leaf => firstTri = -(leftOrFirstTri + 1)
    glm::vec3 bMax;
    int32_t   rightOrTriCount; // internal: right child; leaf: triangle count (1..4)
};
static_assert(sizeof(BLASNodeGPU) == 32, "BLASNodeGPU must be 32 bytes for std430");
static_assert(offsetof(BLASNodeGPU, leftOrFirstTri) == 12, "BLASNodeGPU leftOrFirstTri offset mismatch");
static_assert(offsetof(BLASNodeGPU, rightOrTriCount) == 28, "BLASNodeGPU rightOrTriCount offset mismatch");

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
    bool     svgfActive     = false; // [FIX-69] SVGF Spatiotemporal Variance-Guided Filter active
    uint32_t svgfIterations = 3;     // [FIX-69] A-Trous wavelet iterations (strides 1, 2, 4)
    uint32_t maxBounces     = 2;     // [FIX-110] Active RT reflection bounce count (1..4)
};

class ReflectionPass {
public:
    static constexpr uint32_t MAX_FRAMES         = 2;
    static constexpr uint32_t MAX_RT_PRIMITIVES  = 2048;
    static constexpr uint32_t MAX_LBVH_NODES     = MAX_RT_PRIMITIVES * 2;
    static constexpr uint32_t MAX_BLAS_TRIANGLES = 65536;
    static constexpr uint32_t MAX_BLAS_NODES     = 65536;
    static constexpr uint32_t MAX_TRIS_PER_MESH  = 2048;

    ReflectionPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~ReflectionPass();

    void init(VkDescriptorSetLayout cameraGlobalSetLayout);
    void resize(VkExtent2D newFullExtent, const GBuffer& gbuffer);
    void updateGBufferDescriptors(const GBuffer& gbuffer);

    // [FIX-27] Incrementally builds Per-Mesh Triangle BLASes (cached once per mesh!) + Per-Frame Instance TLAS
    void syncMeshBLASes(const std::vector<Model>& meshes);
    void updateSceneBVH(const std::vector<GameObject>& gameObjects, const std::vector<Model>& meshes, uint32_t layerMask, uint32_t frameIndex);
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

    // [FIX-69] Global SVGF toggles controlled via CVars `r.svgf` (1/0) and `r.svgf_iterations` (1..5)
    static bool& SVGFEnabled() {
        static bool enabled = true;
        return enabled;
    }
    static int& SVGFIterations() {
        static int iters = 3;
        return iters;
    }
    // [FIX-110] User-configurable Multi-Bounce RT Reflection count (1..4) via UI & `r.rt_reflection_bounces`
    static int& ReflectionMaxBounces() {
        static int bounces = 2;
        return bounces;
    }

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

    int32_t buildBLASRecursive(std::vector<RTTriangleGPU>& tris,
                               std::vector<glm::vec3>& centroids,
                               std::vector<glm::vec3>& triMins,
                               std::vector<glm::vec3>& triMaxs,
                               uint32_t start, uint32_t end,
                               uint32_t baseTriOffset,
                               std::vector<BLASNodeGPU>& outNodes);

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

    // [FIX-69] SVGF Ping-Pong + Temporal Luminance Moments (mu1, mu2, histLen, variance)
    VkImage        atrousPingImage     = VK_NULL_HANDLE;
    VkDeviceMemory atrousPingMem       = VK_NULL_HANDLE;
    VkImageView    atrousPingView      = VK_NULL_HANDLE;

    VkImage        momentsImage        = VK_NULL_HANDLE;
    VkDeviceMemory momentsMem          = VK_NULL_HANDLE;
    VkImageView    momentsView         = VK_NULL_HANDLE;

    VkImage        momentsHistoryImage = VK_NULL_HANDLE;
    VkDeviceMemory momentsHistoryMem   = VK_NULL_HANDLE;
    VkImageView    momentsHistoryView  = VK_NULL_HANDLE;

    VkSampler      linearSampler  = VK_NULL_HANDLE;
    VkSampler      nearestSampler = VK_NULL_HANDLE;

    // Double-buffered Host-Visible SSBOs for Zero-Stall Per-Frame LBVH Updates
    VkBuffer       primBuffers[MAX_FRAMES]   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory primMemories[MAX_FRAMES]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    void*          primMapped[MAX_FRAMES]    = { nullptr, nullptr };

    VkBuffer       nodeBuffers[MAX_FRAMES]   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory nodeMemories[MAX_FRAMES]  = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    void*          nodeMapped[MAX_FRAMES]    = { nullptr, nullptr };

    // [FIX-27] Persistent Per-Mesh Triangle BLAS SSBOs (built once per mesh, 0 per-frame rebuild!)
    VkBuffer       blasTriBuffer  = VK_NULL_HANDLE;
    VkDeviceMemory blasTriMemory  = VK_NULL_HANDLE;
    void*          blasTriMapped  = nullptr;

    VkBuffer       blasNodeBuffer = VK_NULL_HANDLE;
    VkDeviceMemory blasNodeMemory = VK_NULL_HANDLE;
    void*          blasNodeMapped = nullptr;

    struct MeshBLASRecord {
        int32_t  rootNodeIndex = -1;
        size_t   srcVertexCount = 0;
        size_t   srcIndexCount  = 0;
    };
    std::vector<MeshBLASRecord> meshBlasRecords;
    std::vector<RTTriangleGPU>  cpuBlasTriangles;
    std::vector<BLASNodeGPU>    cpuBlasNodes;

    // Trace Pipeline (rt_reflect.comp)
    VkDescriptorSetLayout traceSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout      tracePipeLayout = VK_NULL_HANDLE;
    VkPipeline            tracePipeline  = VK_NULL_HANDLE;
    VkDescriptorSet       traceSets[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };

    // Denoise Pipeline (rt_denoise.comp — Stage 0: SVGF Temporal Reprojection + Moments / Legacy fallback)
    VkDescriptorSetLayout denoiseSetLayout = VK_NULL_HANDLE;
    VkPipelineLayout      denoisePipeLayout = VK_NULL_HANDLE;
    VkPipeline            denoisePipeline  = VK_NULL_HANDLE;
    VkDescriptorSet       denoiseSet       = VK_NULL_HANDLE; // Writes denoisedImage (Legacy or even SVGF iters)
    VkDescriptorSet       denoiseSetSvgf   = VK_NULL_HANDLE; // [FIX-69] Writes atrousPingImage (odd SVGF iters)

    // [FIX-69] SVGF Edge-Stopping A-Trous Wavelet Pipeline (rt_svgf_atrous.comp)
    VkDescriptorSetLayout atrousSetLayout      = VK_NULL_HANDLE;
    VkPipelineLayout      atrousPipeLayout     = VK_NULL_HANDLE;
    VkPipeline            atrousPipeline       = VK_NULL_HANDLE;
    VkDescriptorSet       atrousSetPingToDen   = VK_NULL_HANDLE; // in=atrousPing, out=denoised
    VkDescriptorSet       atrousSetDenToPing   = VK_NULL_HANDLE; // in=denoised,   out=atrousPing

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
