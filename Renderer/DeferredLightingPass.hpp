#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "GBuffer.hpp"
#include <glm/glm.hpp>

// [OLD CODE - Phase B 64-byte Atmosphere-only Push Constant before Fix-46 Scene Shader Style]
// struct AtmospherePushConstant {
//     glm::vec4 skyZenithAndFogDensity = glm::vec4(0.06f, 0.11f, 0.22f, 0.016f);
//     glm::vec4 skyHorizonAndAmbient   = glm::vec4(0.24f, 0.30f, 0.38f, 1.0f);
//     glm::vec4 groundAndFogStart      = glm::vec4(0.05f, 0.055f, 0.065f, 10.0f);
//     glm::vec4 fogColorAndEnabled     = glm::vec4(0.18f, 0.22f, 0.28f, 0.0f);
// };
// static_assert(sizeof(AtmospherePushConstant) == 64, "AtmospherePushConstant must be 64 bytes");

// [PHASE B + FIX-46] 128-byte Push Constant (exact Vulkan guaranteed min!) uniting Atmosphere + Live Scene Shader Style
struct AtmospherePushConstant {
    glm::vec4 skyZenithAndFogDensity = glm::vec4(0.06f, 0.11f, 0.22f, 0.016f); // rgb=zenith, w=fogDensity
    glm::vec4 skyHorizonAndAmbient   = glm::vec4(0.24f, 0.30f, 0.38f, 1.0f);   // rgb=horizon, w=ambientStrength
    glm::vec4 groundAndFogStart      = glm::vec4(0.05f, 0.055f, 0.065f, 10.0f); // rgb=ground, w=fogStartDist
    glm::vec4 fogColorAndEnabled     = glm::vec4(0.18f, 0.22f, 0.28f, 0.0f);   // rgb=fogColor, w=fogEnabled(0/1)
    // [FIX-46 / FIX-52] Global Universal Scene Shader & LookDev Studio Parameters (64 bytes -> 128 bytes total)
    glm::vec4 styleModeAndCel        = glm::vec4(0.0f, 3.0f, 0.05f, 0.04f);    // x=preset(0..5), y=celBands, z=celThresh, w=celSmooth
    glm::vec4 styleShadowAndHair     = glm::vec4(0.45f, 0.43f, 0.60f, 0.0f);   // rgb=shadowTint, w=clearCoatStrength(preset=1) or hairSpecStrength
    glm::vec4 styleRimAndFace        = glm::vec4(0.0f, 3.4f, 0.0f, 0.0f);      // x=rimStrength, y=rimPower, z=sssWrapStrength(preset=1) or faceSmooth, w=packedRimRGB8
    glm::vec4 styleOutlineAndGrade   = glm::vec4(0.0f, 1.0f, 1.0f, 0.0f);      // x=outlineWidth(0=off), y=saturation, z=contrast, w=packedOutlineRGB8
};
static_assert(sizeof(AtmospherePushConstant) == 128, "AtmospherePushConstant must be 128 bytes (Vulkan guaranteed min)");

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
                              VkImageView localShadowMapView = VK_NULL_HANDLE,
                              VkImageView volFogView = VK_NULL_HANDLE,
                              VkSampler volFogSampler = VK_NULL_HANDLE,
                              VkBuffer volUbo0 = VK_NULL_HANDLE,
                              VkBuffer volUbo1 = VK_NULL_HANDLE,
                              VkImageView radianceGiView = VK_NULL_HANDLE,
                              VkSampler radianceGiSampler = VK_NULL_HANDLE,
                              VkImageView pathTraceView = VK_NULL_HANDLE,
                              VkSampler pathTraceSampler = VK_NULL_HANDLE);

    // [OLD CODE] void execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex = 0);
    void execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex = 0, const AtmospherePushConstant* atmosphere = nullptr);

    // [FIX-110] Atomic zero-crash runtime custom fragment shader SPIR-V hot-reload & revert!
    bool hotReloadFragmentShader(const std::vector<char>& spirvBytes, std::string* outError = nullptr);
    bool revertToDefaultFragmentShader();
    bool isUsingCustomFragmentShader() const { return usingCustomShader; }

private:
    void createDescriptorSetLayout();
    void createPipeline(VkRenderPass renderPass);
    bool buildPipelineWithFragSpirv(const std::vector<char>& fragSpirv, VkPipeline& outPipeline, std::string* outError = nullptr);
    void createDescriptorPool();

    GraphicsDevice& device;
    VkExtent2D extent;
    VkRenderPass renderPass;
    bool usingCustomShader = false;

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
