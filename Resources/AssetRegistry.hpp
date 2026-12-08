#pragma once

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <string>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include "../Core/Types.hpp"

namespace Cogent::Resources {

struct TextureSlot {
    uint32_t    index     = 0;
    std::string name;
    std::string path;
    VkImageView imageView = VK_NULL_HANDLE;
    VkSampler   sampler   = VK_NULL_HANDLE;
};

struct MaterialAsset {
    uint32_t    id                       = 0;
    std::string name                     = "Default PBR";
    uint32_t    albedoTexIndex           = 0; // Slot 0 = White Fallback
    uint32_t    normalTexIndex           = 0;
    uint32_t    metallicRoughnessTexIndex = 0;
    uint32_t    emissiveTexIndex         = 0;
    glm::vec4   baseColorTint            = glm::vec4(1.0f);
    glm::vec2   uvScale                  = glm::vec2(1.0f);
    uint32_t    flags                    = 0; // Bit 0 = hasNormalMap, Bit 1 = hasMRMap
    // [FIX-36] Per-Material Surface Render Mode (protects HSR Face_Color alpha masks & enables Double-Sided cloth/skirts!)
    uint8_t     alphaMode                = 0;    // 0 = Opaque (never discard alpha), 1 = AlphaCutout (clip < alphaCutoff), 2 = AlphaBlend
    float       alphaCutoff              = 0.5f; // Cutoff threshold when alphaMode == 1
    bool        doubleSided              = false; // true -> VK_CULL_MODE_NONE + gl_FrontFacing normal flip
};

struct MeshAssetEntry {
    int         meshID = -1;
    uint64_t    uuid   = 0;
    std::string name;
    std::string sourcePath;
    bool        builtIn = true;
};

class AssetRegistry {
public:
    void init(VkImageView fallbackView, VkSampler fallbackSampler);

    // Texture Bindless Array Management (Slots 0 .. MAX_BINDLESS_TEXTURES - 1)
    uint32_t registerTexture(const std::string& name, const std::string& path, VkImageView view, VkSampler sampler);
    uint32_t findTextureByPath(const std::string& path) const;
    void writeTextureArrayDescriptor(VkDevice device, VkDescriptorSet dstSet, uint32_t binding = 0) const;

    // Material Management
    uint32_t registerMaterial(const MaterialAsset& mat);
    const MaterialAsset& getMaterial(uint32_t id) const;
    MaterialAsset& getMaterialMutable(uint32_t id);
    const std::vector<MaterialAsset>& getMaterials() const { return materials; }

    // Mesh Metadata Management (indexes directly into CogentEngine::meshes)
    void registerBuiltInMeshes();
    void registerMeshMeta(int meshID, const std::string& name, const std::string& sourcePath, bool builtIn = false);
    int findMeshByPath(const std::string& sourcePath) const;
    const std::vector<MeshAssetEntry>& getMeshEntries() const { return meshEntries; }

    uint32_t getTextureCount() const { return static_cast<uint32_t>(textures.size()); }
    uint32_t getMaterialCount() const { return static_cast<uint32_t>(materials.size()); }

private:
    VkImageView defaultView    = VK_NULL_HANDLE;
    VkSampler   defaultSampler = VK_NULL_HANDLE;

    std::vector<TextureSlot>    textures;
    std::vector<MaterialAsset>  materials;
    std::vector<MeshAssetEntry> meshEntries;

    std::unordered_map<std::string, uint32_t> texturePathToSlot;
    std::unordered_map<std::string, int>      meshPathToId;
};

} // namespace Cogent::Resources
