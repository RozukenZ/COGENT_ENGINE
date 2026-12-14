#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-64] BATCHED 2D & 2.5D HD-2D SPRITE / FLIPBOOK RENDERER PASS
// Renders alpha-blended & alpha-cutout textured sprites with UV Flipbook frames
// Directly into HDR_Color with analytical GBuffer_Depth occlusion (0 VUID!)
// ============================================================================

struct Sprite2DPushConstant {
    glm::vec4 posAndWidth;    // xyz = center, w = width
    glm::vec4 uvRect;         // xy = uvMin, zw = uvMax
    glm::vec4 tintColor;      // rgba
    glm::vec4 rightAndHeight; // xyz = right axis, w = height
    glm::vec4 upAndFlags;     // xyz = up axis, w = billboard (0/1)
    glm::vec4 params;         // x = alphaCutoff, y = procedural(0/1), z = frameIdx, w = totalFrames
};
static_assert(sizeof(Sprite2DPushConstant) == 96, "Sprite2DPushConstant must fit within 128B limit");

class Sprite2DPass {
public:
    explicit Sprite2DPass(GraphicsDevice& device);
    ~Sprite2DPass();

    Sprite2DPass(const Sprite2DPass&) = delete;
    Sprite2DPass& operator=(const Sprite2DPass&) = delete;

    void init(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout,
              VkImageView gbufferDepthView, VkImageView defaultSpriteView, VkSampler sampler);
    void recreatePipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout);
    void updateDescriptors(VkImageView gbufferDepthView, VkImageView defaultSpriteView, VkSampler sampler);

    void render(VkCommandBuffer cmd, VkDescriptorSet cameraSet, const std::vector<GameObject>& objects) const;

    bool isInitialized() const { return m_initialized; }

    // Pure flipbook UV sub-rect calculator (cols x rows, supporting flipX / flipY)
    static glm::vec4 ComputeFlipbookUVRect(int frameIndex, int cols, int rows, bool flipX, bool flipY);

private:
    void buildPipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout);
    void cleanupAll();

    GraphicsDevice&       m_device;
    bool                  m_initialized    = false;
    VkDescriptorSetLayout m_spriteSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool       = VK_NULL_HANDLE;
    VkDescriptorSet       m_descSet        = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout     = VK_NULL_HANDLE;
    VkPipeline            m_pipeline       = VK_NULL_HANDLE;
};

} // namespace Cogent::Renderer
