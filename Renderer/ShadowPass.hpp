#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <array>
#include <glm/glm.hpp>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Types.hpp"
#include "../Resources/Model.hpp"

// [FIX-09] Input descriptor for a local shadow-casting light (Point=6 cubemap layers, Spot/Area=1 layer)
struct LocalShadowCasterInput {
    uint32_t  activeLightIndex = 0; // Index into LightCulling activeLights[]
    int       lightType        = 1; // 1=Point, 2=Spot, 3=Area
    glm::vec3 position         = glm::vec3(0.0f);
    glm::vec3 direction        = glm::vec3(0.0f, 0.0f, -1.0f);
    float     range            = 12.0f;
    float     outerAngleDeg    = 45.0f;
    float     priorityScore    = 0.0f;
};

// [OLD CODE] 3-cascade directional-only ShadowUBO (208 bytes):
// struct ShadowUBO {
//     glm::mat4 cascadeViewProj[3];
//     glm::vec4 cascadeSplits; // x=split0, y=split1, z=split2, w=bias
// };
// [OLD CODE - Fix-09 16-Layer 512x512 Local Shadow UBO (1504 bytes)]
// struct alignas(16) ShadowUBO {
//     glm::mat4  cascadeViewProj[3];
//     glm::vec4  cascadeSplits;
//     glm::mat4  localLightVP[16];
//     glm::vec4  localLightMeta[8];
//     glm::ivec4 localLightInfo[8];
//     glm::ivec4 localCounts;
// };
// [FIX-26] Zoom-Stable Directional CSM + 24-Layer 1024x1024 Local Light Shadow UBO (std140, 2160 bytes)
struct alignas(16) ShadowUBO {
    glm::mat4  cascadeViewProj[3];   //    0..191: 3-cascade directional CSM
    glm::vec4  cascadeSplits;        //  192..207: x,y,z=splits, w=base bias
    glm::vec4  cascadeTexelSizes;    //  208..223: x,y,z=world texel size per cascade (meters), w=overlap blend frac
    glm::mat4  localLightVP[24];     //  224..1759: up to 24 local shadow slices (e.g. 3 Point 360° + 6 Spot/Area/Dir2)
    glm::vec4  localLightMeta[12];   // 1760..1951: xyz=lightPos, w=range
    glm::ivec4 localLightInfo[12];   // 1952..2143: x=firstLayer, y=layerCount(1|6), z=activeLightIdx, w=lightType
    glm::ivec4 localCounts;          // 2144..2159: x=numLights(0..12), y=numLayers(0..24), z=shadowsEnabled(0|1), w=localDim
};

class ShadowPass {
public:
    static const int CASCADE_COUNT = 3;
    static const int SHADOW_MAP_DIM = 2048;
    // [OLD CODE] static const int LOCAL_SHADOW_DIM = 512; static const int MAX_LOCAL_SHADOW_LAYERS = 16; static const int MAX_LOCAL_SHADOW_LIGHTS = 8;
    static const int LOCAL_SHADOW_DIM = 1024;
    static const int MAX_LOCAL_SHADOW_LAYERS = 24;
    static const int MAX_LOCAL_SHADOW_LIGHTS = 12;
    static constexpr uint32_t MAX_FRAMES = 2;

    struct Cascade {
        float splitDepth = 0.0f;
        glm::mat4 viewProjMatrix = glm::mat4(1.0f);
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };

    ShadowPass(GraphicsDevice& device, VkDescriptorSetLayout instanceDescLayout = VK_NULL_HANDLE);
    ~ShadowPass();

    void init();
    void updateCascades(const glm::mat4& cameraView, const glm::mat4& cameraProj, const glm::vec3& lightDir, uint32_t frameIndex = 0);
    // [FIX-09] Updates dynamic Point (6-face 360°) & Spot/Area (1-face) shadow matrices and uploads unified ShadowUBO
    void updateLocalLights(const std::vector<LocalShadowCasterInput>& casters, bool shadowsEnabled, uint32_t frameIndex = 0);
    void execute(VkCommandBuffer cmd, const std::vector<GameObject>& objects, const std::vector<Model>& meshes);
    void executeInstanced(VkCommandBuffer cmd, VkDescriptorSet instanceDescSet, const std::vector<DrawBatch>& batches, const std::vector<Model>& meshes);
    
    VkRenderPass getRenderPass() const { return renderPass; }
    const std::array<Cascade, CASCADE_COUNT>& getCascades() const { return cascades; }
    VkSampler getSampler() const { return sampler; }
    VkImage getShadowImage() const { return shadowImage; }
    VkImageView getShadowImageView() const { return shadowImageView; }
    VkImageView getLocalShadowImageView() const { return localShadowImageView; }
    int getActiveLocalLayerCount() const { return activeLocalLayerCount; }
    VkBuffer getShadowUBO(uint32_t frameIndex = 0) const { return shadowUboBuffers[frameIndex % MAX_FRAMES]; }
    const ShadowUBO& getCachedShadowUBO() const { return cachedShadowUbo; }
    VkDescriptorSetLayout getDescriptorSetLayout() const { return descriptorSetLayout; }

private:
    void createRenderPass();
    void createResources();
    void createDescriptorSetLayout();
    void createPipeline();
    void createUniformBuffers();

    GraphicsDevice& device;
    // [OLD BUG] Uninitialized handles & no shadow graphics pipeline / UBO:
    // VkRenderPass renderPass;
    // VkSampler sampler;
    // VkImage shadowImage;
    // VkDeviceMemory shadowMemory;
    // VkImageView shadowImageView;
    // VkDescriptorSetLayout descriptorSetLayout;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    
    // Directional CSM Depth Array Texture (2048x2048 x 3)
    VkImage shadowImage = VK_NULL_HANDLE;
    VkDeviceMemory shadowMemory = VK_NULL_HANDLE;
    VkImageView shadowImageView = VK_NULL_HANDLE;

    // [FIX-09] Local Light Shadow Depth Array Texture (512x512 x 16: supports Point 360° + Spot + Area!)
    VkImage localShadowImage = VK_NULL_HANDLE;
    VkDeviceMemory localShadowMemory = VK_NULL_HANDLE;
    VkImageView localShadowImageView = VK_NULL_HANDLE;
    std::array<VkImageView, MAX_LOCAL_SHADOW_LAYERS> localLayerViews{};
    std::array<VkFramebuffer, MAX_LOCAL_SHADOW_LAYERS> localLayerFramebuffers{};
    std::array<glm::mat4, MAX_LOCAL_SHADOW_LAYERS> localLightVPs{};
    int activeLocalLayerCount = 0;
    ShadowUBO cachedShadowUbo{};

    std::array<Cascade, CASCADE_COUNT> cascades;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout instanceSetLayout = VK_NULL_HANDLE; // Non-owning: Set 0 InstanceSSBO layout

    // Depth-only shadow graphics pipeline
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    // Double-buffered ShadowUBO for 2 frames-in-flight
    std::array<VkBuffer, MAX_FRAMES> shadowUboBuffers = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory, MAX_FRAMES> shadowUboMemories = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*, MAX_FRAMES> shadowUboMapped = { nullptr, nullptr };
};
