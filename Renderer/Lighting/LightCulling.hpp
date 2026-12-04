#pragma once
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <glm/glm.hpp>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Graphics/DescriptorManager.hpp"
#include "../Core/Graphics/PipelineCache.hpp"

struct PointLight {
    glm::vec4 positionAndRadius;
    glm::vec4 colorAndIntensity;
};

struct LightGrid {
    uint32_t offset;
    uint32_t count;
};

struct LightCullingUBO {
    glm::mat4 viewMatrix;
    glm::mat4 projectionMatrix;
    glm::mat4 inverseProjection;
    glm::uvec4 gridDimensions; // xyz: dims, w: total light count
    glm::vec2 screenDimensions;
    float zNear;
    float zFar;
};

class LightCulling {
public:
    static constexpr uint32_t MAX_FRAMES = 2;

    LightCulling(GraphicsDevice& device, PipelineCache& pipelineCache);
    ~LightCulling();

    void init(VkExtent2D screenExtent, uint32_t maxLights);
    void resize(VkExtent2D newExtent);
    void updateUBO(const LightCullingUBO& uboData, uint32_t frameIndex = 0);
    void updateLights(const std::vector<PointLight>& lights, uint32_t frameIndex = 0);
    
    void execute(VkCommandBuffer cmd, uint32_t frameIndex = 0);
    
    VkDescriptorSet getDescriptorSet(uint32_t frameIndex = 0) const { return descriptorSets[frameIndex % MAX_FRAMES]; }
    VkDescriptorSetLayout getDescriptorSetLayout() const { return descriptorSetLayout; }

private:
    void createBuffers();
    void destroyBuffers();
    void createDescriptors();
    void createPipeline();

    GraphicsDevice& device;
    PipelineCache& pipelineCache;

    uint32_t maxLights;
    VkExtent2D extent{};
    glm::uvec3 gridDims{};

    // Buffers (double-buffered host-writable lightBuffer & uboBuffer for 2 frames-in-flight!)
    // [OLD BUG] Single host-written lightBuffer & uboBuffer raced between CPU Frame N+1 and GPU Frame N:
    // VkBuffer lightBuffer;
    // VmaAllocation lightBufferMemory;
    // VkBuffer uboBuffer;
    // VmaAllocation uboBufferMemory;
    VkBuffer lightBuffers[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VmaAllocation lightBufferMemories[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    
    VkBuffer gridBuffer = VK_NULL_HANDLE;
    VmaAllocation gridBufferMemory = VK_NULL_HANDLE;
    
    VkBuffer indexBuffer = VK_NULL_HANDLE;
    VmaAllocation indexBufferMemory = VK_NULL_HANDLE;
    
    VkBuffer uboBuffers[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    VmaAllocation uboBufferMemories[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    
    VkBuffer atomicCounterBuffer = VK_NULL_HANDLE;
    VmaAllocation atomicCounterBufferMemory = VK_NULL_HANDLE;

    // Descriptors
    DescriptorAllocator descriptorAllocator;
    DescriptorLayoutCache layoutCache;
    // [OLD BUG] Uninitialized Vulkan handles:
    // VkDescriptorSetLayout descriptorSetLayout;
    // VkDescriptorSet descriptorSet;
    // VkPipelineLayout pipelineLayout;
    // VkPipeline pipeline;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSet descriptorSets[MAX_FRAMES] = { VK_NULL_HANDLE, VK_NULL_HANDLE };

    // Pipeline
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
};
