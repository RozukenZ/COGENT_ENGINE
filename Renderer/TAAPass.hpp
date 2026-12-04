#pragma once
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Graphics/PipelineCache.hpp"

namespace Cogent {
namespace Renderer {

class TAAPass {
public:
    TAAPass(GraphicsDevice& device, PipelineCache& pipelineCache);
    ~TAAPass();

    void init(VkExtent2D extent);
    void resize(VkExtent2D newExtent);

    // [OLD BUG] dispatch() incremented currentFrameIdx BEFORE caller called getOutputImage(),
    // so getOutputImage() returned the PREVIOUS frame's history buffer (uninitialized VRAM on frame 0!):
    // VkImageView getOutputView() const { return taaOutputViews[currentFrameIdx]; }
    // VkImage getOutputImage() const { return taaImages[currentFrameIdx]; }
    VkImageView getOutputView() const { return taaOutputViews[lastWrittenIdx]; }
    VkImage getOutputImage() const { return taaImages[lastWrittenIdx]; }
    uint32_t getFrameCounter() const { return frameCounter; }
    static glm::vec2 getJitterOffset(uint32_t frameIndex, VkExtent2D extent);
    
    // Updates descriptor sets with inputs
    void updateDescriptorSets(VkImageView currentColorView, VkImageView velocityView, VkImageView depthView);
    
    // Dispatches the TAA compute shader
    void dispatch(VkCommandBuffer cmd, uint32_t width, uint32_t height);

private:
    void createResources(VkExtent2D extent);
    void cleanupResources();
    void createPipelines();
    void createDescriptorSets();

    GraphicsDevice& m_device;
    PipelineCache& m_pipelineCache;

    VkExtent2D m_extent{};

    // Ping-pong history buffers
    VkImage taaImages[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkDeviceMemory taaMemories[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkImageView taaOutputViews[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE };

    // [OLD BUG] Uninitialized Vulkan handles:
    // VkSampler sampler;
    // VkDescriptorSetLayout descriptorSetLayout;
    // VkDescriptorPool descriptorPool;
    // VkDescriptorSet descriptorSets[2];
    // VkPipelineLayout pipelineLayout;
    // VkPipeline computePipeline;
    VkSampler sampler = VK_NULL_HANDLE;

    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSets[2] = { VK_NULL_HANDLE, VK_NULL_HANDLE }; // Ping-pong descriptor sets

    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline computePipeline = VK_NULL_HANDLE;

    uint32_t currentFrameIdx = 0;
    uint32_t lastWrittenIdx = 0;
    uint32_t frameCounter = 0;
};

} // namespace Renderer
} // namespace Cogent
