#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Graphics/GraphicsDevice.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-61] HI-Z DEPTH PYRAMID OCCLUSION CULLING PASS
// Builds conservative farthest-depth (MAX) R32_SFLOAT mip-chain via hiz_build.comp
// + Conservative Screen-Space AABB Occlusion Query
// ============================================================================
class HiZOcclusionPass {
public:
    explicit HiZOcclusionPass(GraphicsDevice& device);
    ~HiZOcclusionPass();

    HiZOcclusionPass(const HiZOcclusionPass&) = delete;
    HiZOcclusionPass& operator=(const HiZOcclusionPass&) = delete;

    void init(VkExtent2D viewportExtent, VkImageView gbufferDepthView);
    void resize(VkExtent2D newExtent, VkImageView gbufferDepthView);
    void execute(VkCommandBuffer cmd);

    uint32_t    getMipLevels() const { return m_mipLevels; }
    VkExtent2D  getBaseExtent() const { return m_baseExtent; }
    VkImageView getFullPyramidView() const { return m_fullView; }
    VkSampler   getSampler() const { return m_sampler; }
    bool        isInitialized() const { return m_initialized; }

    // CPU Conservative Hi-Z Pyramid Builder & Occlusion Tester (exact mirror of hiz_build.comp!)
    struct CpuHiZPyramid {
        int                              baseW = 0;
        int                              baseH = 0;
        std::vector<std::vector<float>>  mips;
    };

    static CpuHiZPyramid BuildCpuPyramid(const std::vector<float>& depthBuffer, int width, int height);
    static bool TestAABBOccluded(
        const glm::vec3&     aabbMin,
        const glm::vec3&     aabbMax,
        const glm::mat4&     viewProj,
        const CpuHiZPyramid& pyramid
    );

private:
    void createPyramidImage(VkExtent2D viewportExtent);
    void createPipelineAndDescriptors(VkImageView gbufferDepthView);
    void cleanupResources();
    void cleanupAll();

    GraphicsDevice& m_device;
    bool            m_initialized = false;

    VkExtent2D      m_srcExtent{ 0, 0 };
    VkExtent2D      m_baseExtent{ 0, 0 };
    uint32_t        m_mipLevels = 0;

    VkImage                  m_image    = VK_NULL_HANDLE;
    VkDeviceMemory           m_memory   = VK_NULL_HANDLE;
    VkImageView              m_fullView = VK_NULL_HANDLE;
    std::vector<VkImageView> m_mipViews;
    VkSampler                m_sampler  = VK_NULL_HANDLE;

    VkDescriptorSetLayout        m_descLayout = VK_NULL_HANDLE;
    VkPipelineLayout             m_pipeLayout = VK_NULL_HANDLE;
    VkPipeline                   m_pipeline   = VK_NULL_HANDLE;
    VkDescriptorPool             m_descPool   = VK_NULL_HANDLE;
    std::vector<VkDescriptorSet> m_mipSets;
};

} // namespace Cogent::Renderer
