#define TINYOBJLOADER_IMPLEMENTATION
#include "tiny_obj_loader.h"

#include "Model.hpp"
#include <iostream>
#include <unordered_map>
#include "../Core/VulkanUtils.hpp"
#include "../Core/Types.hpp" // Hashes are already defined here!

// [FIX] REMOVED the 'namespace std { hash... }' block entirely.
// It is now inside Types.hpp, so we don't need it here.

// [FIX] REMOVED 'bool operator=='
// It is now inside the Vertex struct in Types.hpp.

void Model::loadModel(VkDevice device, VkPhysicalDevice physDevice, const std::string& filepath) {
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warn, err;

    // Load file .obj
    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, filepath.c_str())) {
        throw std::runtime_error("Failed to load model: " + warn + err);
    }

    // Temporary container
    std::vector<Vertex> localVertices;
    std::vector<uint32_t> localIndices;
    std::unordered_map<Vertex, uint32_t> uniqueVertices{};

    // Loop over shapes
    for (const auto& shape : shapes) {
        for (const auto& index : shape.mesh.indices) {
            Vertex vertex{};

            // Position
            vertex.pos = {
                attrib.vertices[3 * index.vertex_index + 0],
                attrib.vertices[3 * index.vertex_index + 1],
                attrib.vertices[3 * index.vertex_index + 2]
            };

            // Normal
            if (index.normal_index >= 0) {
                vertex.normal = {
                    attrib.normals[3 * index.normal_index + 0],
                    attrib.normals[3 * index.normal_index + 1],
                    attrib.normals[3 * index.normal_index + 2]
                };
            }

            // TexCoord
            if (index.texcoord_index >= 0) {
                vertex.texCoord = {
                    attrib.texcoords[2 * index.texcoord_index + 0],
                    1.0f - attrib.texcoords[2 * index.texcoord_index + 1] // Flip V
                };
            }

            // Color (Default Putih)
            vertex.color = {1.0f, 1.0f, 1.0f};

            // Deduplikasi Vertex
            if (uniqueVertices.count(vertex) == 0) {
                uniqueVertices[vertex] = static_cast<uint32_t>(localVertices.size());
                localVertices.push_back(vertex);
            }
            localIndices.push_back(uniqueVertices[vertex]);
        }
    }

    // Simpan ke member class
    this->vertices = localVertices;
    this->indices = localIndices;
    computeLocalAABB();

    // Buat Buffer Vulkan
    createVertexBuffer(device, physDevice);
    createIndexBuffer(device, physDevice);

    std::cout << "Model loaded: " << filepath << " (Vertices: " << vertices.size() << ")" << std::endl;
}

void Model::loadModel(GraphicsDevice& graphicsDevice, const std::string& filepath) {
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warn, err;

    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warn, &err, filepath.c_str())) {
        throw std::runtime_error("Failed to load model: " + warn + err);
    }

    std::vector<Vertex> localVertices;
    std::vector<uint32_t> localIndices;
    std::unordered_map<Vertex, uint32_t> uniqueVertices{};

    for (const auto& shape : shapes) {
        for (const auto& index : shape.mesh.indices) {
            Vertex vertex{};
            vertex.pos = {
                attrib.vertices[3 * index.vertex_index + 0],
                attrib.vertices[3 * index.vertex_index + 1],
                attrib.vertices[3 * index.vertex_index + 2]
            };
            if (index.normal_index >= 0) {
                vertex.normal = {
                    attrib.normals[3 * index.normal_index + 0],
                    attrib.normals[3 * index.normal_index + 1],
                    attrib.normals[3 * index.normal_index + 2]
                };
            }
            if (index.texcoord_index >= 0) {
                vertex.texCoord = {
                    attrib.texcoords[2 * index.texcoord_index + 0],
                    1.0f - attrib.texcoords[2 * index.texcoord_index + 1]
                };
            }
            vertex.color = {1.0f, 1.0f, 1.0f};

            if (uniqueVertices.count(vertex) == 0) {
                uniqueVertices[vertex] = static_cast<uint32_t>(localVertices.size());
                localVertices.push_back(vertex);
            }
            localIndices.push_back(uniqueVertices[vertex]);
        }
    }

    this->vertices = localVertices;
    this->indices = localIndices;
    computeLocalAABB();

    createVertexBuffer(graphicsDevice);
    createIndexBuffer(graphicsDevice);
}

void Model::computeLocalAABB() {
    if (vertices.empty()) {
        localAabbMin = glm::vec3(-0.5f);
        localAabbMax = glm::vec3(0.5f);
        return;
    }
    glm::vec3 mn(std::numeric_limits<float>::max());
    glm::vec3 mx(std::numeric_limits<float>::lowest());
    for (const auto& v : vertices) {
        mn = glm::min(mn, v.pos);
        mx = glm::max(mx, v.pos);
    }
    // Give flat planes a tiny thickness so raycast picking & frustum culling stay robust
    if (mx.x - mn.x < 0.02f) { mn.x -= 0.01f; mx.x += 0.01f; }
    if (mx.y - mn.y < 0.02f) { mn.y -= 0.01f; mx.y += 0.01f; }
    if (mx.z - mn.z < 0.02f) { mn.z -= 0.01f; mx.z += 0.01f; }
    localAabbMin = mn;
    localAabbMax = mx;
}

void Model::copyBuffer(GraphicsDevice& graphicsDevice, VkBuffer srcBuffer, VkBuffer dstBuffer, VkDeviceSize size) {
    VkCommandBuffer cmd = graphicsDevice.beginSingleTimeCommands();
    VkBufferCopy copyRegion{};
    copyRegion.size = size;
    vkCmdCopyBuffer(cmd, srcBuffer, dstBuffer, 1, &copyRegion);
    graphicsDevice.endSingleTimeCommands(cmd);
}

void Model::createVertexBuffer(GraphicsDevice& graphicsDevice) {
    VkDevice device = graphicsDevice.getDevice();
    VkPhysicalDevice physDevice = graphicsDevice.getPhysicalDevice();
    VkDeviceSize bufferSize = sizeof(vertices[0]) * vertices.size();
    vertexCount = static_cast<uint32_t>(vertices.size());

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingBufferMemory = VK_NULL_HANDLE;
    createBuffer(device, physDevice, bufferSize,
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 stagingBuffer, stagingBufferMemory);

    void* data = nullptr;
    vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, vertices.data(), static_cast<size_t>(bufferSize));
    vkUnmapMemory(device, stagingBufferMemory);

    createBuffer(device, physDevice, bufferSize,
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 vertexBuffer, vertexBufferMemory);

    copyBuffer(graphicsDevice, stagingBuffer, vertexBuffer, bufferSize);

    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
}

void Model::createIndexBuffer(GraphicsDevice& graphicsDevice) {
    VkDevice device = graphicsDevice.getDevice();
    VkPhysicalDevice physDevice = graphicsDevice.getPhysicalDevice();
    VkDeviceSize bufferSize = sizeof(indices[0]) * indices.size();
    indexCount = static_cast<uint32_t>(indices.size());

    VkBuffer stagingBuffer = VK_NULL_HANDLE;
    VkDeviceMemory stagingBufferMemory = VK_NULL_HANDLE;
    createBuffer(device, physDevice, bufferSize,
                 VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                 stagingBuffer, stagingBufferMemory);

    void* data = nullptr;
    vkMapMemory(device, stagingBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, indices.data(), static_cast<size_t>(bufferSize));
    vkUnmapMemory(device, stagingBufferMemory);

    createBuffer(device, physDevice, bufferSize,
                 VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                 VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                 indexBuffer, indexBufferMemory);

    copyBuffer(graphicsDevice, stagingBuffer, indexBuffer, bufferSize);

    vkDestroyBuffer(device, stagingBuffer, nullptr);
    vkFreeMemory(device, stagingBufferMemory, nullptr);
}

// Legacy fallback when only raw VkDevice/VkPhysicalDevice is passed (no CommandPool/Queue for staging copy)
void Model::createVertexBuffer(VkDevice device, VkPhysicalDevice physDevice) {
    VkDeviceSize bufferSize = sizeof(vertices[0]) * vertices.size();
    vertexCount = static_cast<uint32_t>(vertices.size());

    // [OLD BUG] Allocated staging + DEVICE_LOCAL buffer, copied to staging, then immediately destroyed BOTH without copying!
    // VkBuffer stagingBuffer;
    // VkDeviceMemory stagingBufferMemory;
    // createBuffer(device, physDevice, bufferSize, VK_BUFFER_USAGE_TRANSFER_SRC_BIT, ...);
    // createBuffer(device, physDevice, bufferSize, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, ...);
    // vkDestroyBuffer(device, stagingBuffer, nullptr);
    // vkFreeMemory(device, stagingBufferMemory, nullptr);
    // vkDestroyBuffer(device, vertexBuffer, nullptr);
    // vkFreeMemory(device, vertexBufferMemory, nullptr);

    void* data = nullptr;
    createBuffer(device, physDevice, bufferSize, 
                 VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 
                 vertexBuffer, vertexBufferMemory);
    
    vkMapMemory(device, vertexBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, vertices.data(), (size_t)bufferSize);
    vkUnmapMemory(device, vertexBufferMemory);
}

void Model::createIndexBuffer(VkDevice device, VkPhysicalDevice physDevice) {
    VkDeviceSize bufferSize = sizeof(indices[0]) * indices.size();
    
    createBuffer(device, physDevice, bufferSize, 
                 VK_BUFFER_USAGE_INDEX_BUFFER_BIT, 
                 VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 
                 indexBuffer, indexBufferMemory);

    void* data;
    vkMapMemory(device, indexBufferMemory, 0, bufferSize, 0, &data);
    memcpy(data, indices.data(), (size_t)bufferSize);
    vkUnmapMemory(device, indexBufferMemory);
    
    indexCount = static_cast<uint32_t>(indices.size());
}

void Model::draw(VkCommandBuffer cmd) const {
    VkBuffer vertexBuffers[] = {vertexBuffer};
    VkDeviceSize offsets[] = {0};
    vkCmdBindVertexBuffers(cmd, 0, 1, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, indexCount, 1, 0, 0, 0);
}

void Model::drawInstanced(VkCommandBuffer cmd, uint32_t instanceCount, uint32_t firstInstance) const {
    if (instanceCount == 0 || indexCount == 0) return;
    VkBuffer vertexBuffers[] = {vertexBuffer};
    VkDeviceSize offsets[] = {0};
    vkCmdBindVertexBuffers(cmd, 0, 1, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, indexCount, instanceCount, 0, 0, firstInstance);
}

void Model::drawSubMeshInstanced(VkCommandBuffer cmd, uint32_t firstIndex, uint32_t subIndexCount, uint32_t instanceCount, uint32_t firstInstance) const {
    if (instanceCount == 0 || indexCount == 0) return;
    uint32_t count = (subIndexCount > 0 && firstIndex + subIndexCount <= indexCount) ? subIndexCount : indexCount;
    uint32_t start = (subIndexCount > 0 && firstIndex + subIndexCount <= indexCount) ? firstIndex : 0u;
    VkBuffer vertexBuffers[] = {vertexBuffer};
    VkDeviceSize offsets[] = {0};
    vkCmdBindVertexBuffers(cmd, 0, 1, vertexBuffers, offsets);
    vkCmdBindIndexBuffer(cmd, indexBuffer, 0, VK_INDEX_TYPE_UINT32);
    vkCmdDrawIndexed(cmd, count, instanceCount, start, 0, firstInstance);
}

void Model::cleanup(VkDevice device) {
    // [OLD BUG] Destroyed handles unconditionally without nulling them:
    // vkDestroyBuffer(device, indexBuffer, nullptr);
    // vkFreeMemory(device, indexBufferMemory, nullptr);
    // vkDestroyBuffer(device, vertexBuffer, nullptr);
    // vkFreeMemory(device, vertexBufferMemory, nullptr);
    if (device == VK_NULL_HANDLE) return;
    if (indexBuffer != VK_NULL_HANDLE) { vkDestroyBuffer(device, indexBuffer, nullptr); indexBuffer = VK_NULL_HANDLE; }
    if (indexBufferMemory != VK_NULL_HANDLE) { vkFreeMemory(device, indexBufferMemory, nullptr); indexBufferMemory = VK_NULL_HANDLE; }
    if (vertexBuffer != VK_NULL_HANDLE) { vkDestroyBuffer(device, vertexBuffer, nullptr); vertexBuffer = VK_NULL_HANDLE; }
    if (vertexBufferMemory != VK_NULL_HANDLE) { vkFreeMemory(device, vertexBufferMemory, nullptr); vertexBufferMemory = VK_NULL_HANDLE; }
}

void Model::createBuffer(VkDevice device, VkPhysicalDevice physDevice, VkDeviceSize size, 
                         VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, 
                         VkBuffer& buffer, VkDeviceMemory& bufferMemory) {
    VkBufferCreateInfo bufferInfo{};
    bufferInfo.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateBuffer(device, &bufferInfo, nullptr, &buffer) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create buffer!");
    }

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(device, buffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memRequirements.size;
    
    // Assuming findMemoryType is defined in VulkanUtils or copied here
    // If external, include header. If inside Model, ensure declaration exists.
    allocInfo.memoryTypeIndex = findMemoryType(physDevice, memRequirements.memoryTypeBits, properties);

    if (vkAllocateMemory(device, &allocInfo, nullptr, &bufferMemory) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate buffer memory!");
    }

    vkBindBufferMemory(device, buffer, bufferMemory, 0);
}
