#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"

namespace Cogent::Renderer {
    /* [OLD CODE] Legacy vertex-buffer InstanceData replaced by std430 GPUInstanceData SSBO in Core/Types.hpp:
    struct InstanceData {
        glm::mat4 model;
        glm::vec4 color;
        int id;
        int padding[3];
    };
    */
    using InstanceData = GPUInstanceData;

    class InstanceBuffer {
    public:
        explicit InstanceBuffer(GraphicsDevice& device, uint32_t initialCapacity = 8192);
        ~InstanceBuffer();

        // Uploads instance data into persistently-mapped SSBO. Returns true if VkBuffer was reallocated.
        bool update(const std::vector<GPUInstanceData>& instances);
        VkBuffer getBuffer() const { return buffer; }
        VkDeviceSize getBufferSize() const { return bufferSize; }
        uint32_t getInstanceCount() const { return instanceCount; }
        uint32_t getCapacity() const { return capacity; }

    private:
        void allocateBuffer(uint32_t newCapacity);
        void destroyBuffer();

        GraphicsDevice& device;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mappedPtr = nullptr;
        uint32_t instanceCount = 0;
        uint32_t capacity = 0;
        VkDeviceSize bufferSize = 0;
    };

    // [FIX-41] Persistently-mapped GPU Bone Matrix Palette SSBO (MAX_SKINNED_ACTORS x MAX_SKIN_BONES_PER_ACTOR mat4s)
    class SkinMatrixBuffer {
    public:
        explicit SkinMatrixBuffer(GraphicsDevice& device, uint32_t maxMatrices = MAX_SKINNED_ACTORS * MAX_SKIN_BONES_PER_ACTOR);
        ~SkinMatrixBuffer();

        void update(const std::vector<glm::mat4>& matrices);
        VkBuffer getBuffer() const { return buffer; }
        VkDeviceSize getBufferSize() const { return bufferSize; }
        uint32_t getCapacity() const { return capacity; }

    private:
        void destroyBuffer();
        GraphicsDevice& device;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        void* mappedPtr = nullptr;
        uint32_t capacity = 0;
        VkDeviceSize bufferSize = 0;
    };
}
