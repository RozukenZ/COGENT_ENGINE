#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "GBuffer.hpp"

class DeferredLightingPass {
public:
    static constexpr uint32_t MAX_FRAMES = 2;

    DeferredLightingPass(GraphicsDevice& device, VkRenderPass renderPass, VkExtent2D extent);
    ~DeferredLightingPass();

    // Sets up the pipeline and descriptors
    void init(VkDescriptorSetLayout globalLayout, VkDescriptorSetLayout clusterLayout); 
    
    // Updates descriptors with G-Buffer, SSS, SSAO, CSM shadow map & double-buffered ShadowUBO
    void updateDescriptorSets(const GBuffer& gbuffer, VkImageView ssaoMask,
                              VkImageView sssMask,
                              VkImageView shadowMapView, VkSampler shadowSampler,
                              VkBuffer shadowUbo0, VkBuffer shadowUbo1);

    void execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex = 0);

private:
    void createDescriptorSetLayout();
    void createPipeline(VkRenderPass renderPass);
    void createDescriptorPool();

    GraphicsDevice& device;
    VkExtent2D extent;
    VkRenderPass renderPass; 

    // [OLD BUG] Uninitialized Vulkan handles caused UB/crash in destructor:
    // VkPipelineLayout pipelineLayout;
    // VkPipeline pipeline;
    // VkDescriptorSetLayout descriptorSetLayout;
    // VkDescriptorSetLayout globalSetLayout;
    // VkDescriptorSetLayout clusterSetLayout;
    // VkDescriptorPool descriptorPool;
    // VkDescriptorSet descriptorSet;
    // VkSampler sampler;
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout globalSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout clusterSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSets[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VkSampler sampler = VK_NULL_HANDLE;
};
