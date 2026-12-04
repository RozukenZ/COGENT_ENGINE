#pragma once

// Vulkan & Standard Libraries
#include <vulkan/vulkan.h>
#include <vector>
#include <array> 
#include <string>
#include <functional> // Required for std::hash
#include <cstddef>    // offsetof

enum class ProjectMode {
    MODE_3D,
    MODE_2D
};

// GLM Configuration
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_ENABLE_EXPERIMENTAL // Required for gtx/hash
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp> // [FIX] Required for glm::value_ptr
#include <glm/gtx/hash.hpp> // Automatically handles hash for vec2, vec3, etc.

// ==========================================
// 1. VERTEX STRUCT
// ==========================================
struct Vertex {
    glm::vec3 pos;
    glm::vec3 color;
    glm::vec3 normal;
    glm::vec2 texCoord;

    // [FIX] Overload == operator (Required for unordered_map)
    bool operator==(const Vertex& other) const {
        return pos == other.pos && color == other.color && 
               normal == other.normal && texCoord == other.texCoord;
    }

    // Helper to tell Vulkan how to read this struct from memory
    static VkVertexInputBindingDescription getBindingDescription() {
        VkVertexInputBindingDescription bindingDescription{};
        bindingDescription.binding = 0;
        bindingDescription.stride = sizeof(Vertex);
        bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        return bindingDescription;
    }

    static std::array<VkVertexInputAttributeDescription, 4> getAttributeDescriptions() {
        std::array<VkVertexInputAttributeDescription, 4> attributeDescriptions{};

        // Position
        attributeDescriptions[0].binding = 0;
        attributeDescriptions[0].location = 0;
        attributeDescriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[0].offset = offsetof(Vertex, pos);

        // Color
        attributeDescriptions[1].binding = 0;
        attributeDescriptions[1].location = 1;
        attributeDescriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[1].offset = offsetof(Vertex, color);

        // Normal
        attributeDescriptions[2].binding = 0;
        attributeDescriptions[2].location = 2;
        attributeDescriptions[2].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[2].offset = offsetof(Vertex, normal);

        // TexCoord
        attributeDescriptions[3].binding = 0;
        attributeDescriptions[3].location = 3;
        attributeDescriptions[3].format = VK_FORMAT_R32G32_SFLOAT;
        attributeDescriptions[3].offset = offsetof(Vertex, texCoord);

        return attributeDescriptions;
    }
};

// ==========================================
// 2. UNIFORM BUFFER OBJECT (Camera Data)
// Updated to support Animation (Time) and TAA (Previous Matrices)
// ==========================================
// NOTE: Layout is written out explicitly so it matches the GLSL std140 block
// used by gbuffer/lighting/ssao/sss shaders byte-for-byte (352 bytes).
struct CameraUBO {
    // 1. Main Matrices                                   offset
    glm::mat4 view;                                    //   0
    glm::mat4 proj;                                    //  64

    // 2. Previous Matrices (Critical for TAA / Motion Blur)
    glm::mat4 prevView;                                // 128
    glm::mat4 prevProj;                                // 192

    // 3. Position & Time Data
    glm::vec3 viewPos;                                 // 256
    float time;                                        // 268

    // 4. Extra Data
    float deltaTime;                                   // 272
    // [OLD BUG] Unused padding; now carries TAA jitter offset so gbuffer.vert outputs exact unjittered motion vectors:
    // float padding[3];                               // 276
    float jitterX;                                     // 276
    float jitterY;                                     // 280
    float _pad3;                                       // 284

    // 5. Global Light Data (Sun)
    glm::vec3 lightDirection;                          // 288 (direction the light travels)
    float _pad4;                                       // 300
    glm::vec3 lightColor;                              // 304
    float lightIntensity;                              // 316
    
    // 6. Cluster Info
    glm::uvec4 gridDimensions;                         // 320
    glm::vec2 screenDimensions;                        // 336
    float zNear;                                       // 344
    float zFar;                                        // 348
};
static_assert(sizeof(CameraUBO) == 352, "CameraUBO must match the GLSL std140 layout");
static_assert(offsetof(CameraUBO, lightDirection) == 288, "CameraUBO layout mismatch");
static_assert(offsetof(CameraUBO, gridDimensions) == 320, "CameraUBO layout mismatch");

// ==========================================
// 3. PUSH CONSTANT (Per-Object Data)
// ==========================================
struct ObjectPushConstant {
    glm::mat4 model = glm::mat4(1.0f);
    glm::mat4 prevModel = glm::mat4(1.0f);
    alignas(16) glm::vec4 color = glm::vec4(1.0f); // Albedo color (RGBA)
    int id = -1; // Selection ID
    float metallic = 0.0f;
    float roughness = 0.5f;
    float emissive = 0.0f; // Emission strength (HDR multiplier of albedo)
};
static_assert(sizeof(ObjectPushConstant) == 160, "ObjectPushConstant must stay 160 bytes");

// ==========================================
// 4. GLOBAL LIGHTING (Sun)
// ==========================================
struct GlobalLightUBO {
    alignas(16) glm::vec3 direction; // Light direction
    alignas(16) glm::vec3 color;     // Light color
    float intensity;                 // Light intensity
};

// ==========================================
// 5. GAME OBJECT (Scene Representation)
// ==========================================
// Mesh IDs used by the engine's built-in primitive library
enum PrimitiveMeshID : int {
    MESH_CUBE = 0,     // unit cube  [-0.5, 0.5]^3
    MESH_SPHERE = 1,   // radius 0.5
    MESH_CAPSULE = 2,  // radius 0.5, height 2 (along local Z)
    MESH_PLANE = 3,    // 10 x 10 quad on local XY (Z up)
    MESH_COUNT = 4
};

struct GameObject {
    std::string name;                         // Name of the object (for editor)
    glm::mat4 model = glm::mat4(1.0f);        // World-space transform model
    glm::mat4 localModel = glm::mat4(1.0f);   // Local-space transform (relative to parentId if >= 0)
    glm::mat4 prevModel = glm::mat4(1.0f);    // Previous world transform model for Motion Vectors
    glm::vec4 color = glm::vec4(1.0f);        // Albedo color
    int id = -1;                              // Unique ID for picking
    int parentId = -1;                        // Scene Hierarchy parent object ID (-1 = root)
    int meshID = MESH_CUBE;                   // Mesh type (see PrimitiveMeshID)
    
    // PBR Properties
    float metallic = 0.0f;
    float roughness = 0.5f;
    float emissive = 0.0f;                    // Self-illumination strength

    // Point light component (object acts as a light source when enabled)
    bool isLight = false;
    glm::vec3 lightColor = glm::vec3(1.0f);
    float lightIntensity = 20.0f;
    float lightRange = 8.0f;

    bool visible = true;
    bool castShadows = true;

    // Bounding Volume (World Space) - Updated from local mesh AABB * model matrix
    glm::vec3 aabbMin = glm::vec3(-1.0f);
    glm::vec3 aabbMax = glm::vec3(1.0f);

    void updateWorldAABB(const glm::vec3& localMin, const glm::vec3& localMax) {
        // Arvo's fast transformed AABB method (exact for arbitrary rotation + non-uniform scale)
        glm::vec3 localCenter = (localMin + localMax) * 0.5f;
        glm::vec3 localExtent = (localMax - localMin) * 0.5f;
        glm::vec3 worldCenter = glm::vec3(model * glm::vec4(localCenter, 1.0f));
        glm::vec3 worldExtent(
            std::abs(model[0][0]) * localExtent.x + std::abs(model[1][0]) * localExtent.y + std::abs(model[2][0]) * localExtent.z,
            std::abs(model[0][1]) * localExtent.x + std::abs(model[1][1]) * localExtent.y + std::abs(model[2][1]) * localExtent.z,
            std::abs(model[0][2]) * localExtent.x + std::abs(model[1][2]) * localExtent.y + std::abs(model[2][2]) * localExtent.z
        );
        aabbMin = worldCenter - worldExtent;
        aabbMax = worldCenter + worldExtent;
    }

    ObjectPushConstant getPushConstant() const {
        ObjectPushConstant pc{};
        pc.model = model;
        pc.prevModel = prevModel;
        pc.color = color;
        pc.id = id;
        pc.metallic = metallic;
        pc.roughness = roughness;
        pc.emissive = emissive;
        return pc;
    }
    
    void updateModelMatrix(const glm::mat4& newModel) {
        prevModel = model;
        model = newModel;
    }
};

// ==========================================
// 6. HASH SPECIALIZATION
// ==========================================
namespace std {
    // Note: hash<glm::vec3> and hash<glm::vec2> are now handled by <glm/gtx/hash.hpp>
    // We only need to define the hash for our custom Vertex struct.

    template<> struct hash<Vertex> {
        size_t operator()(Vertex const& vertex) const {
            // Combine hashes using bit shifting and XOR
            return ((hash<glm::vec3>()(vertex.pos) ^
                   (hash<glm::vec3>()(vertex.color) << 1)) >> 1) ^
                   (hash<glm::vec2>()(vertex.texCoord) << 1);
        }
    };
}