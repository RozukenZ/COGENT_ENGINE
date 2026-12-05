#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <string>
#include "../Core/Types.hpp" // [FIX] Untuk struct Vertex
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "PrimitiveMesh.hpp" // [OPSIONAL] Jika loadFromMesh butuh PrimitiveMesh

// Forward declaration biar tidak circular dependency
struct PrimitiveMesh; 

class Model {
public:
    void loadModel(VkDevice device, VkPhysicalDevice physDevice, const std::string& filepath);
    void loadModel(GraphicsDevice& graphicsDevice, const std::string& filepath);
    void draw(VkCommandBuffer cmd) const; 
    void drawInstanced(VkCommandBuffer cmd, uint32_t instanceCount, uint32_t firstInstance) const;
    void cleanup(VkDevice device);

    // Fungsi load data manual (untuk Primitive Mesh)
    // Legacy overload (HOST_VISIBLE fallback when GraphicsDevice is unavailable)
    void loadFromMesh(VkDevice device, VkPhysicalDevice physDevice, const std::vector<Vertex>& inVertices, const std::vector<uint32_t>& inIndices) {
        this->vertices = inVertices;
        this->indices = inIndices;
        computeLocalAABB();
        createVertexBuffer(device, physDevice);
        createIndexBuffer(device, physDevice);
    }

    // [FIX] Fast DEVICE_LOCAL VRAM overload using staging buffer + vkCmdCopyBuffer
    void loadFromMesh(GraphicsDevice& graphicsDevice, const std::vector<Vertex>& inVertices, const std::vector<uint32_t>& inIndices) {
        this->vertices = inVertices;
        this->indices = inIndices;
        computeLocalAABB();
        createVertexBuffer(graphicsDevice);
        createIndexBuffer(graphicsDevice);
    }

    glm::vec3 getLocalAabbMin() const { return localAabbMin; }
    glm::vec3 getLocalAabbMax() const { return localAabbMax; }
    const std::vector<Vertex>& getVertices() const { return vertices; }
    const std::vector<uint32_t>& getIndices() const { return indices; }

private:
    void computeLocalAABB();
    glm::vec3 localAabbMin = glm::vec3(-0.5f);
    glm::vec3 localAabbMax = glm::vec3(0.5f);
    // Data CPU
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    
    // Data GPU (Buffer)
    // [FIX] Hanya deklarasikan SEKALI dengan inisialisasi
    VkBuffer vertexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory vertexBufferMemory = VK_NULL_HANDLE;
    VkBuffer indexBuffer = VK_NULL_HANDLE;
    VkDeviceMemory indexBufferMemory = VK_NULL_HANDLE;
    
    uint32_t indexCount = 0;
    uint32_t vertexCount = 0;

    // Helper internal
    void createBuffer(VkDevice device, VkPhysicalDevice physDevice, VkDeviceSize size, 
                      VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, 
                      VkBuffer& buffer, VkDeviceMemory& bufferMemory);
    void copyBuffer(GraphicsDevice& graphicsDevice, VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size);
                      
    void createVertexBuffer(VkDevice device, VkPhysicalDevice physicalDevice);
    void createIndexBuffer(VkDevice device, VkPhysicalDevice physicalDevice);
    void createVertexBuffer(GraphicsDevice& graphicsDevice);
    void createIndexBuffer(GraphicsDevice& graphicsDevice);
};