#pragma once
#include <vulkan/vulkan.h>
#include <string>
#include <vector>
#include "../Resources/Model.hpp" // Untuk akses Vertex Structure

class RenderPipeline {
public:
    void init(VkDevice device, VkRenderPass renderPass, VkExtent2D extent, const std::vector<VkDescriptorSetLayout>& descriptorSetLayouts, bool enableWireframe = true);
    void cleanup(VkDevice device);

    VkPipeline getPipeline() { return pipeline; }
    VkPipeline getDoubleSidedPipeline() { return doubleSidedPipeline; } // [FIX-36] VK_CULL_MODE_NONE + gl_FrontFacing normal flip
    VkPipeline getWireframePipeline() { return wireframePipeline; }     // [FIX-64] VK_POLYGON_MODE_LINE wireframe debug view mode
    VkPipelineLayout getPipelineLayout() { return pipelineLayout; }

private:
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline doubleSidedPipeline = VK_NULL_HANDLE; // [FIX-36] Double-sided cloth/dress/hair G-Buffer PSO
    VkPipeline wireframePipeline   = VK_NULL_HANDLE; // [FIX-64] Wireframe debug view PSO
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;

    VkShaderModule createShaderModule(VkDevice device, const std::vector<char>& code);
    static std::vector<char> readFile(const std::string& filename);
};

class GridPipeline {
public:
    void init(VkDevice device, VkRenderPass renderPass, VkExtent2D extent, const std::vector<VkDescriptorSetLayout>& descriptorSetLayouts);
    void recreatePipeline(VkDevice device, VkRenderPass renderPass, VkExtent2D extent, VkDescriptorSetLayout cameraSetLayout);
    void updateDepthDescriptor(VkDevice device, VkImageView depthImageView, VkSampler sampler);
    void bindAndDraw(VkCommandBuffer cmd, VkDescriptorSet cameraDescriptorSet) const;
    void cleanup(VkDevice device);

    VkPipeline getPipeline() { return pipeline; }
    VkPipeline getDoubleSidedPipeline() { return doubleSidedPipeline; } // [FIX-36] VK_CULL_MODE_NONE + gl_FrontFacing normal flip
    VkPipelineLayout getPipelineLayout() { return pipelineLayout; }

private:
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline doubleSidedPipeline = VK_NULL_HANDLE; // [FIX-36] Double-sided cloth/dress/hair G-Buffer PSO
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout depthSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool depthDescPool = VK_NULL_HANDLE;
    VkDescriptorSet depthDescSet = VK_NULL_HANDLE;

    void buildGraphicsPipeline(VkDevice device, VkRenderPass renderPass, VkExtent2D extent, VkDescriptorSetLayout cameraSetLayout);
    VkShaderModule createShaderModule(VkDevice device, const std::vector<char>& code);
    static std::vector<char> readFile(const std::string& filename);
};