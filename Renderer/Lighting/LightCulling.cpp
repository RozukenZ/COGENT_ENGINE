#include "LightCulling.hpp"
#include "../../Core/VulkanUtils.hpp"
#include "../../Core/EmbeddedShaders.hpp"
#include <stdexcept>
#include <cmath>

// Helper for buffer creation without VMA (using existing VulkanUtils logic or simple allocator if needed)
// Wait, we just added VMA to GraphicsDevice! So we should use it.
#include <vk_mem_alloc.h>

LightCulling::LightCulling(GraphicsDevice& device, PipelineCache& pipelineCache)
    : device(device), pipelineCache(pipelineCache), maxLights(0),
      gridBuffer(VK_NULL_HANDLE), indexBuffer(VK_NULL_HANDLE),
      atomicCounterBuffer(VK_NULL_HANDLE) {
    descriptorAllocator.init(device.getDevice());
    layoutCache.init(device.getDevice());
}

LightCulling::~LightCulling() {
    if (device.getDevice() == VK_NULL_HANDLE) return;
    destroyBuffers();

    if (pipelineLayout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(device.getDevice(), pipelineLayout, nullptr);
        pipelineLayout = VK_NULL_HANDLE;
    }
    
    descriptorAllocator.cleanup();
    layoutCache.cleanup();
}

void LightCulling::destroyBuffers() {
    auto vma = device.getAllocator();
    if (vma == VK_NULL_HANDLE) return;

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        if (lightBuffers[f] != VK_NULL_HANDLE) {
            vmaDestroyBuffer(vma, lightBuffers[f], lightBufferMemories[f]);
            lightBuffers[f] = VK_NULL_HANDLE;
            lightBufferMemories[f] = VK_NULL_HANDLE;
        }
        if (uboBuffers[f] != VK_NULL_HANDLE) {
            vmaDestroyBuffer(vma, uboBuffers[f], uboBufferMemories[f]);
            uboBuffers[f] = VK_NULL_HANDLE;
            uboBufferMemories[f] = VK_NULL_HANDLE;
        }
    }
    if (gridBuffer != VK_NULL_HANDLE) { vmaDestroyBuffer(vma, gridBuffer, gridBufferMemory); gridBuffer = VK_NULL_HANDLE; gridBufferMemory = VK_NULL_HANDLE; }
    if (indexBuffer != VK_NULL_HANDLE) { vmaDestroyBuffer(vma, indexBuffer, indexBufferMemory); indexBuffer = VK_NULL_HANDLE; indexBufferMemory = VK_NULL_HANDLE; }
    if (atomicCounterBuffer != VK_NULL_HANDLE) { vmaDestroyBuffer(vma, atomicCounterBuffer, atomicCounterBufferMemory); atomicCounterBuffer = VK_NULL_HANDLE; atomicCounterBufferMemory = VK_NULL_HANDLE; }
}

void LightCulling::init(VkExtent2D screenExtent, uint32_t maxLightsCount) {
    this->extent = screenExtent;
    this->maxLights = maxLightsCount;

    gridDims.x = (extent.width + 15) / 16;
    gridDims.y = (extent.height + 15) / 16;
    gridDims.z = 24;

    createBuffers();
    createDescriptors();
    createPipeline();
}

void LightCulling::resize(VkExtent2D newExtent) {
    if (newExtent.width == 0 || newExtent.height == 0) return;
    this->extent = newExtent;
    gridDims.x = (extent.width + 15) / 16;
    gridDims.y = (extent.height + 15) / 16;
    gridDims.z = 24;

    destroyBuffers();
    descriptorAllocator.resetPools();
    createBuffers();
    createDescriptors();
}

void LightCulling::createBuffers() {
    auto vma = device.getAllocator();

    VkBufferCreateInfo bufferInfo = {};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;

    VmaAllocationCreateInfo allocInfo = {};
    allocInfo.usage = VMA_MEMORY_USAGE_AUTO;

    // [OLD BUG] Created single lightBuffer & uboBuffer shared across frames:
    // bufferInfo.size = sizeof(PointLight) * maxLights;
    // vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &lightBuffer, &lightBufferMemory, nullptr);
    // Double-buffered Light Buffer & UBO Buffer (for 2 frames-in-flight!)
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        bufferInfo.size = sizeof(PointLight) * maxLights;
        bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &lightBuffers[f], &lightBufferMemories[f], nullptr);

        bufferInfo.size = sizeof(LightCullingUBO);
        bufferInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        allocInfo.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT;
        vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &uboBuffers[f], &uboBufferMemories[f], nullptr);
    }

    // Grid Buffer
    uint32_t numClusters = gridDims.x * gridDims.y * gridDims.z;
    bufferInfo.size = sizeof(LightGrid) * numClusters;
    bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    allocInfo.flags = 0;
    vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &gridBuffer, &gridBufferMemory, nullptr);

    // Index Buffer
    bufferInfo.size = sizeof(uint32_t) * maxLights * 64; 
    bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
    allocInfo.flags = 0;
    vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &indexBuffer, &indexBufferMemory, nullptr);

    // Atomic Buffer
    bufferInfo.size = sizeof(uint32_t);
    bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    allocInfo.flags = 0;
    vmaCreateBuffer(vma, &bufferInfo, &allocInfo, &atomicCounterBuffer, &atomicCounterBufferMemory, nullptr);
}

void LightCulling::createDescriptors() {
    VkDescriptorBufferInfo gridInfo{};
    gridInfo.buffer = gridBuffer;
    gridInfo.offset = 0;
    gridInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo indexInfo{};
    indexInfo.buffer = indexBuffer;
    indexInfo.offset = 0;
    indexInfo.range = VK_WHOLE_SIZE;

    VkDescriptorBufferInfo atomicInfo{};
    atomicInfo.buffer = atomicCounterBuffer;
    atomicInfo.offset = 0;
    atomicInfo.range = sizeof(uint32_t);

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkDescriptorBufferInfo lightInfo{};
        lightInfo.buffer = lightBuffers[f];
        lightInfo.offset = 0;
        lightInfo.range = sizeof(PointLight) * maxLights;

        VkDescriptorBufferInfo uboInfo{};
        uboInfo.buffer = uboBuffers[f];
        uboInfo.offset = 0;
        uboInfo.range = sizeof(LightCullingUBO);

        // [OLD BUG] Binding 0 (LightBuffer) was missing VK_SHADER_STAGE_FRAGMENT_BIT even though lighting.frag reads it!
        // DescriptorBuilder::begin(&layoutCache, &descriptorAllocator)
        //     .bindBuffer(0, &lightInfo, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT)
        DescriptorBuilder::begin(&layoutCache, &descriptorAllocator)
            .bindBuffer(0, &lightInfo, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .bindBuffer(1, &gridInfo, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .bindBuffer(2, &indexInfo, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_FRAGMENT_BIT)
            .bindBuffer(3, &uboInfo, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT)
            .bindBuffer(4, &atomicInfo, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, VK_SHADER_STAGE_COMPUTE_BIT)
            .build(descriptorSets[f], descriptorSetLayout);
    }
}

void LightCulling::createPipeline() {
    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layoutInfo.setLayoutCount = 1;
    layoutInfo.pSetLayouts = &descriptorSetLayout;

    if (vkCreatePipelineLayout(device.getDevice(), &layoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create compute pipeline layout!");
    }

    auto compCode = EmbeddedShaders::GetShader("Shaders/light_culling.comp.spv");
    VkShaderModule compModule = VulkanUtils::createShaderModule(device.getDevice(), compCode);

    VkPipelineShaderStageCreateInfo compStageInfo{};
    compStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    compStageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    compStageInfo.module = compModule;
    compStageInfo.pName = "main";

    pipeline = pipelineCache.buildComputePipeline("LightCulling", compStageInfo, pipelineLayout);

    vkDestroyShaderModule(device.getDevice(), compModule, nullptr);
}

void LightCulling::updateUBO(const LightCullingUBO& uboData, uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES;
    void* data;
    auto vma = device.getAllocator();
    vmaMapMemory(vma, uboBufferMemories[f], &data);
    memcpy(data, &uboData, sizeof(LightCullingUBO));
    vmaUnmapMemory(vma, uboBufferMemories[f]);
}

void LightCulling::updateLights(const std::vector<PointLight>& lights, uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES;
    size_t size = std::min(lights.size() * sizeof(PointLight), (size_t)maxLights * sizeof(PointLight));
    if (size > 0) {
        void* data;
        auto vma = device.getAllocator();
        vmaMapMemory(vma, lightBufferMemories[f], &data);
        memcpy(data, lights.data(), size);
        vmaUnmapMemory(vma, lightBufferMemories[f]);
    }
}

void LightCulling::execute(VkCommandBuffer cmd, uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES;
    // Reset atomic counter
    vkCmdFillBuffer(cmd, atomicCounterBuffer, 0, sizeof(uint32_t), 0);
    
    // Memory barrier to ensure counter is zeroed
    VkMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
    
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 1, &barrier, 0, nullptr, 0, nullptr);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipelineLayout, 0, 1, &descriptorSets[f], 0, nullptr);

    // Group count matches Grid Dimensions
    vkCmdDispatch(cmd, gridDims.x, gridDims.y, gridDims.z);
}
