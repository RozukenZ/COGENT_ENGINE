#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "GBuffer.hpp"
#include <glm/glm.hpp>

// [PHASE B - v0.4.2] 64-byte Push Constant for Live Editable Sky, Ambient & Exponential Distance Fog
struct AtmospherePushConstant {
    glm::vec4 skyZenithAndFogDensity = glm::vec4(0.06f, 0.11f, 0.22f, 0.016f); // rgb=zenith, w=fogDensity
    glm::vec4 skyHorizonAndAmbient   = glm::vec4(0.24f, 0.30f, 0.38f, 1.0f);   // rgb=horizon, w=ambientStrength
    glm::vec4 groundAndFogStart      = glm::vec4(0.05f, 0.055f, 0.065f, 10.0f); // rgb=ground, w=fogStartDist
    glm::vec4 fogColorAndEnabled     = glm::vec4(0.18f, 0.22f, 0.28f, 0.0f);   // rgb=fogColor, w=fogEnabled(0/1)
};
static_assert(sizeof(AtmospherePushConstant) == 64, "AtmospherePushConstant must be 64 bytes");

class DeferredLightingPass {
public:
    static constexpr uint32_t MAX_FRAMES = 2;

    DeferredLightingPass(GraphicsDevice& device, VkRenderPass renderPass, VkExtent2D extent);
    ~DeferredLightingPass();

    // Sets up the pipeline and descriptors
    void init(VkDescriptorSetLayout globalLayout, VkDescriptorSetLayout clusterLayout); 
    
    // Updates descriptors with G-Buffer, SSS, SSAO, CSM shadow map, ShadowUBO & Phase C RT Reflection
    /* [OLD CODE] 8-binding signature before Phase C RT Reflection:
    void updateDescriptorSets(const GBuffer& gbuffer, VkImageView ssaoMask,
                              VkImageView sssMask,
                              VkImageView shadowMapView, VkSampler shadowSampler,
                              VkBuffer shadowUbo0, VkBuffer shadowUbo1);
    */
    void updateDescriptorSets(const GBuffer& gbuffer, VkImageView ssaoMask,
                              VkImageView sssMask,
                              VkImageView shadowMapView, VkSampler shadowSampler,
                              VkBuffer shadowUbo0, VkBuffer shadowUbo1,
                              VkImageView rtReflectionView = VK_NULL_HANDLE,
                              VkSampler rtReflectionSampler = VK_NULL_HANDLE,
                              VkImageView localShadowMapView = VK_NULL_HANDLE);

    // [OLD CODE] void execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex = 0);
    void execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex = 0, const AtmospherePushConstant* atmosphere = nullptr);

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
