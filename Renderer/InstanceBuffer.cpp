#include "InstanceBuffer.hpp"
#include <cstring>
#include <stdexcept>
#include <algorithm>

namespace Cogent::Renderer {

    /* [OLD CODE] Previous single-use VERTEX_BUFFER + per-update vkMapMemory/vkUnmapMemory preserved:
    InstanceBuffer::InstanceBuffer(GraphicsDevice& device) : device(device) {}
    InstanceBuffer::~InstanceBuffer() {
        if (buffer) {
            vkDestroyBuffer(device.getDevice(), buffer, nullptr);
            vkFreeMemory(device.getDevice(), memory, nullptr);
        }
    }
    void InstanceBuffer::update(const std::vector<InstanceData>& instances) {
        if (instances.empty()) return;
        VkDeviceSize newSize = sizeof(InstanceData) * instances.size();
        ...
        bufferInfo.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
        ...
        vkMapMemory(device.getDevice(), memory, 0, newSize, 0, &data);
        memcpy(data, instances.data(), (size_t)newSize);
        vkUnmapMemory(device.getDevice(), memory);
    }
    */

    InstanceBuffer::InstanceBuffer(GraphicsDevice& device, uint32_t initialCapacity) : device(device) {
        allocateBuffer((std::max)(64u, initialCapacity));
    }

    InstanceBuffer::~InstanceBuffer() {
        destroyBuffer();
    }

    void InstanceBuffer::destroyBuffer() {
        VkDevice dev = device.getDevice();
        if (dev == VK_NULL_HANDLE) return;
        if (mappedPtr && memory != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, memory);
            mappedPtr = nullptr;
        }
        if (buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
        bufferSize = 0;
        capacity = 0;
    }

    void InstanceBuffer::allocateBuffer(uint32_t newCapacity) {
        destroyBuffer();
        capacity = (std::min)(newCapacity, MAX_GPU_INSTANCES);
        bufferSize = sizeof(GPUInstanceData) * static_cast<VkDeviceSize>(capacity);

        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size = bufferSize;
        bufferInfo.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(device.getDevice(), &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create GPU Instance SSBO!");
        }

        VkMemoryRequirements memReqs{};
        vkGetBufferMemoryRequirements(device.getDevice(), buffer, &memReqs);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize = memReqs.size;
        allocInfo.memoryTypeIndex = device.findMemoryType(
            memReqs.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
        );

        if (vkAllocateMemory(device.getDevice(), &allocInfo, nullptr, &memory) != VK_SUCCESS) {
            throw std::runtime_error("Failed to allocate GPU Instance SSBO memory!");
        }
        vkBindBufferMemory(device.getDevice(), buffer, memory, 0);
        vkMapMemory(device.getDevice(), memory, 0, bufferSize, 0, &mappedPtr);
    }

    bool InstanceBuffer::update(const std::vector<GPUInstanceData>& instances) {
        instanceCount = static_cast<uint32_t>((std::min)(instances.size(), static_cast<size_t>(MAX_GPU_INSTANCES)));
        if (instanceCount == 0) return false;

        bool resized = false;
        if (instanceCount > capacity) {
            vkDeviceWaitIdle(device.getDevice());
            uint32_t nextCap = (std::min)(MAX_GPU_INSTANCES, (std::max)(instanceCount, capacity * 2));
            allocateBuffer(nextCap);
            resized = true;
        }

        if (mappedPtr) {
            std::memcpy(mappedPtr, instances.data(), sizeof(GPUInstanceData) * static_cast<size_t>(instanceCount));
        }
        return resized;
    }

    // =========================================================================
    // [FIX-41] GPU Skinning Bone Matrix Palette SSBO
    // =========================================================================
    SkinMatrixBuffer::SkinMatrixBuffer(GraphicsDevice& dev, uint32_t maxMatrices) : device(dev) {
        capacity   = (std::max)(MAX_SKIN_BONES_PER_ACTOR, maxMatrices);
        bufferSize = sizeof(glm::mat4) * static_cast<VkDeviceSize>(capacity);

        VkBufferCreateInfo bufferInfo{};
        bufferInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufferInfo.size        = bufferSize;
        bufferInfo.usage       = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateBuffer(device.getDevice(), &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create GPU SkinMatrixBuffer SSBO!");
        }

        VkMemoryRequirements memReqs{};
        vkGetBufferMemoryRequirements(device.getDevice(), buffer, &memReqs);

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize  = memReqs.size;
        allocInfo.memoryTypeIndex = device.findMemoryType(
            memReqs.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT
        );

        if (vkAllocateMemory(device.getDevice(), &allocInfo, nullptr, &memory) != VK_SUCCESS) {
            throw std::runtime_error("Failed to allocate GPU SkinMatrixBuffer memory!");
        }
        vkBindBufferMemory(device.getDevice(), buffer, memory, 0);
        vkMapMemory(device.getDevice(), memory, 0, bufferSize, 0, &mappedPtr);

        if (mappedPtr) {
            auto* dst = static_cast<glm::mat4*>(mappedPtr);
            const glm::mat4 ident(1.0f);
            for (uint32_t i = 0; i < capacity; ++i) dst[i] = ident;
        }
    }

    SkinMatrixBuffer::~SkinMatrixBuffer() {
        destroyBuffer();
    }

    void SkinMatrixBuffer::destroyBuffer() {
        VkDevice dev = device.getDevice();
        if (dev == VK_NULL_HANDLE) return;
        if (mappedPtr && memory != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, memory);
            mappedPtr = nullptr;
        }
        if (buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, buffer, nullptr);
            buffer = VK_NULL_HANDLE;
        }
        if (memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, memory, nullptr);
            memory = VK_NULL_HANDLE;
        }
        bufferSize = 0;
        capacity   = 0;
    }

    void SkinMatrixBuffer::update(const std::vector<glm::mat4>& matrices) {
        if (!mappedPtr || matrices.empty()) return;
        uint32_t count = static_cast<uint32_t>((std::min)(matrices.size(), static_cast<size_t>(capacity)));
        std::memcpy(mappedPtr, matrices.data(), sizeof(glm::mat4) * static_cast<size_t>(count));
    }
}
