#pragma once
#include <vulkan/vulkan.h>
#include "../Core/Graphics/GraphicsDevice.hpp"

#include <glm/glm.hpp>

class ScreenSpaceShadows {
public:
    ScreenSpaceShadows(GraphicsDevice& device, VkExtent2D extent);
    ~ScreenSpaceShadows();

    void init();
    void execute(VkCommandBuffer cmd, const glm::mat4& view, const glm::mat4& proj, const glm::vec4& lightDir);
    VkImage getImage() const { return image; }

    VkImage getOutputImage() const { return image; }
    VkImageView getOutputView() const { return imageView; }
    
    // Links external resources (Depth Buffer, Camera UBO) into internal descriptor set
    void updateDescriptorSets(VkImageView depthView, VkSampler depthSampler, VkBuffer globalUbo);

private:
    void createResources();
    void createPipeline();
    void createDescriptorSetLayout();

    GraphicsDevice& device;
    VkExtent2D extent;

    // [OLD BUG] Uninitialized Vulkan handles:
    // VkImage image;
    // VkDeviceMemory memory;
    // VkImageView imageView;
    // VkPipeline pipeline;
    // VkPipelineLayout pipelineLayout;
    // VkDescriptorSetLayout descriptorSetLayout;
    // VkDescriptorPool descriptorPool;
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView imageView = VK_NULL_HANDLE;

    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSet = VK_NULL_HANDLE;
};
