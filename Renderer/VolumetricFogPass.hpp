#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <array>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Graphics/GraphicsDevice.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-60] FROXEL VOLUMETRIC FOG + GOD RAYS & PHYSICAL SKY ATMOSPHERE PASS
// Bart Wronski (SIGGRAPH 2014): 160x90x64 3D Froxel Volume (2x R16G16B16A16_SFLOAT = 14.06 MB < 16 MB!)
// Sébastien Hillaire (SIGGRAPH 2020): Rayleigh + Mie Atmospheric Sky Parameters
// ============================================================================
struct alignas(16) VolumetricFogUBOData {
    glm::mat4 invViewProj         = glm::mat4(1.0f);                           //   0..63
    glm::vec4 camPosAndTime       = glm::vec4(0.0f);                           //  64..79:  xyz=camPos, w=time
    glm::vec4 sunDirAndIntensity  = glm::vec4(0.45f, 0.35f, 0.82f, 2.5f);      //  80..95:  xyz=dirTowardSun, w=intensity
    glm::vec4 sunColorAndAniso    = glm::vec4(1.0f, 0.96f, 0.90f, 0.65f);      //  96..111: rgb=sunColor, w=HG g
    glm::vec4 fogAlbedoAndDensity = glm::vec4(0.76f, 0.84f, 0.95f, 0.025f);    // 112..127: rgb=albedo, w=density
    glm::vec4 fogRangeAndHeight   = glm::vec4(0.5f, 75.0f, 0.14f, 0.0f);       // 128..143: x=near, y=far, z=hFalloff, w=hBase
    glm::vec4 skyAtmoParams       = glm::vec4(0.0f, 1.0f, 1.0f, 1.0f);         // 144..159: x=volFogOn, y=physSkyOn, z=rayleigh, w=mie
};
static_assert(sizeof(VolumetricFogUBOData) == 160, "VolumetricFogUBOData must match std140 GLSL layout (160 bytes)");

class VolumetricFogPass {
public:
    static constexpr uint32_t MAX_FRAMES = 2;
    static constexpr uint32_t FROXEL_W   = 160;
    static constexpr uint32_t FROXEL_H   = 90;
    static constexpr uint32_t FROXEL_D   = 64;

    explicit VolumetricFogPass(GraphicsDevice& device);
    ~VolumetricFogPass();

    VolumetricFogPass(const VolumetricFogPass&) = delete;
    VolumetricFogPass& operator=(const VolumetricFogPass&) = delete;

    void init(VkImageView shadowMapView, VkSampler shadowSampler, VkBuffer shadowUbo0, VkBuffer shadowUbo1);
    void updateShadowInputs(VkImageView shadowMapView, VkSampler shadowSampler, VkBuffer shadowUbo0, VkBuffer shadowUbo1);
    void execute(VkCommandBuffer cmd, uint32_t frameIndex, const VolumetricFogUBOData& uboData);

    VkImageView getIntegratedVolumeView() const { return m_integratedView; }
    VkSampler   getVolumeSampler() const        { return m_volumeSampler; }
    VkBuffer    getUBO(uint32_t frameIndex) const { return m_uboBuffers[frameIndex % MAX_FRAMES]; }
    bool        isInitialized() const           { return m_initialized; }

    // Exact 2x 160x90x64 R16G16B16A16_SFLOAT theoretical & driver-allocated VRAM footprint
    static constexpr uint64_t GetTheoreticalVramBytes() {
        return 2ULL * FROXEL_W * FROXEL_H * FROXEL_D * 8ULL; // 14,745,600 bytes (14.0625 MB)
    }
    uint64_t getAllocatedVramBytes() const { return m_allocatedVramBytes; }

private:
    void create3DVolume(VkImage& img, VkDeviceMemory& mem, VkImageView& view, VkImageUsageFlags usage);
    void createUBOs();
    void createDescriptorsAndPipelines();
    void transitionInitialLayouts();
    void cleanup();

    GraphicsDevice& m_device;
    bool            m_initialized = false;
    uint64_t        m_allocatedVramBytes = 0;

    // 2x 3D Volumes (R16G16B16A16_SFLOAT, 160x90x64)
    VkImage        m_scatterImage    = VK_NULL_HANDLE;
    VkDeviceMemory m_scatterMemory   = VK_NULL_HANDLE;
    VkImageView    m_scatterView     = VK_NULL_HANDLE;

    VkImage        m_integratedImage  = VK_NULL_HANDLE;
    VkDeviceMemory m_integratedMemory = VK_NULL_HANDLE;
    VkImageView    m_integratedView   = VK_NULL_HANDLE;

    VkSampler      m_volumeSampler    = VK_NULL_HANDLE;

    // Double-buffered Uniform Buffers
    std::array<VkBuffer, MAX_FRAMES>       m_uboBuffers{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory, MAX_FRAMES> m_uboMemory{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*, MAX_FRAMES>          m_uboMapped{ nullptr, nullptr };

    // Compute Pipelines & Descriptors
    VkDescriptorPool      m_descPool          = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_injectLayout      = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_integrateLayout   = VK_NULL_HANDLE;
    VkPipelineLayout      m_injectPipeLayout  = VK_NULL_HANDLE;
    VkPipelineLayout      m_integratePipeLayout = VK_NULL_HANDLE;
    VkPipeline            m_injectPipeline    = VK_NULL_HANDLE;
    VkPipeline            m_integratePipeline = VK_NULL_HANDLE;

    std::array<VkDescriptorSet, MAX_FRAMES> m_injectSets{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDescriptorSet, MAX_FRAMES> m_integrateSets{ VK_NULL_HANDLE, VK_NULL_HANDLE };
};

} // namespace Cogent::Renderer
