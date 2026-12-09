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
    // [FIX-25 / FIX-36] Multi-Material SubMesh Range (Face / Hair / Body / Cloth / Weapon each bind their own MaterialID, AlphaMode & CullMode!)
    struct SubMesh {
        uint32_t    firstIndex    = 0;
        uint32_t    indexCount    = 0;
        uint32_t    materialID    = 0;
        glm::vec4   baseColor     = glm::vec4(1.0f);
        float       metallic      = 0.05f;
        float       roughness     = 0.55f;
        uint8_t     alphaMode     = 0;     // [FIX-36] 0=Opaque, 1=AlphaCutout, 2=AlphaBlend
        float       alphaCutoff   = 0.5f;  // [FIX-36]
        bool        doubleSided   = false; // [FIX-36]
        std::string name;
        std::string albedoTexPath;
    };

    // [FIX-32 / FIX-41] Native Skeleton Joint + Inverse Bind Matrix extracted from .fbx (ufbx) or .gltf/.glb (cgltf)
    struct ImportedBone {
        std::string name;
        int         parentIndex = -1;
        glm::vec3   localRestPos      = glm::vec3(0.0f);
        glm::mat4   bindWorldMatrix   = glm::mat4(1.0f); // [FIX-41] Model-local bind-pose transform
        glm::mat4   inverseBindMatrix = glm::mat4(1.0f); // [FIX-41] Exact inverse(bindWorldMatrix)
    };

    void loadModel(VkDevice device, VkPhysicalDevice physDevice, const std::string& filepath);
    void loadModel(GraphicsDevice& graphicsDevice, const std::string& filepath);
    void draw(VkCommandBuffer cmd) const; 
    void drawInstanced(VkCommandBuffer cmd, uint32_t instanceCount, uint32_t firstInstance) const;
    void drawSubMeshInstanced(VkCommandBuffer cmd, uint32_t firstIndex, uint32_t subIndexCount, uint32_t instanceCount, uint32_t firstInstance) const;
    void cleanup(VkDevice device);

    // Fungsi load data manual (untuk Primitive Mesh)
    // Legacy overload (HOST_VISIBLE fallback when GraphicsDevice is unavailable)
    void loadFromMesh(VkDevice device, VkPhysicalDevice physDevice, const std::vector<Vertex>& inVertices, const std::vector<uint32_t>& inIndices) {
        this->vertices = inVertices;
        this->indices = inIndices;
        countSkinnedVertices();
        computeLocalAABB();
        createVertexBuffer(device, physDevice);
        createIndexBuffer(device, physDevice);
    }

    // [FIX] Fast DEVICE_LOCAL VRAM overload using staging buffer + vkCmdCopyBuffer
    void loadFromMesh(GraphicsDevice& graphicsDevice, const std::vector<Vertex>& inVertices, const std::vector<uint32_t>& inIndices) {
        this->vertices = inVertices;
        this->indices = inIndices;
        countSkinnedVertices();
        computeLocalAABB();
        createVertexBuffer(graphicsDevice);
        createIndexBuffer(graphicsDevice);
    }

    glm::vec3 getLocalAabbMin() const { return localAabbMin; }
    glm::vec3 getLocalAabbMax() const { return localAabbMax; }
    const std::vector<Vertex>& getVertices() const { return vertices; }
    const std::vector<uint32_t>& getIndices() const { return indices; }
    void setSubMeshes(std::vector<SubMesh> subs) { subMeshes = std::move(subs); }
    const std::vector<SubMesh>& getSubMeshes() const { return subMeshes; }
    bool hasMultiSubMeshes() const { return subMeshes.size() > 1; }
    void setImportedBones(std::vector<ImportedBone> bones) { importedBones = std::move(bones); }
    const std::vector<ImportedBone>& getImportedBones() const { return importedBones; }
    bool hasImportedBones() const { return !importedBones.empty(); }
    uint32_t getSkinnedVertexCount() const { return skinnedVertexCount; }
    bool isSkinned() const { return skinnedVertexCount > 0u; }

private:
    void countSkinnedVertices() {
        skinnedVertexCount = 0u;
        for (const auto& v : vertices) {
            float w = v.boneWeights.x + v.boneWeights.y + v.boneWeights.z + v.boneWeights.w;
            if (w > 0.001f) ++skinnedVertexCount;
        }
    }
    void computeLocalAABB();
    uint32_t skinnedVertexCount = 0u;
    glm::vec3 localAabbMin = glm::vec3(-0.5f);
    glm::vec3 localAabbMax = glm::vec3(0.5f);
    // Data CPU
    std::vector<Vertex> vertices;
    std::vector<uint32_t> indices;
    std::vector<SubMesh> subMeshes;
    std::vector<ImportedBone> importedBones;
    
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