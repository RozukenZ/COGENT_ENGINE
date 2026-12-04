#include "AssetRegistry.hpp"
#include "../Core/Logger.hpp"
#include <array>

namespace Cogent::Resources {

void AssetRegistry::init(VkImageView fallbackView, VkSampler fallbackSampler) {
    defaultView    = fallbackView;
    defaultSampler = fallbackSampler;

    textures.clear();
    materials.clear();
    meshEntries.clear();
    texturePathToSlot.clear();
    meshPathToId.clear();

    // Slot 0: Guaranteed valid white fallback texture
    TextureSlot whiteSlot{};
    whiteSlot.index     = 0;
    whiteSlot.name      = "DefaultWhite";
    whiteSlot.path      = "builtin://white";
    whiteSlot.imageView = defaultView;
    whiteSlot.sampler   = defaultSampler;
    textures.push_back(whiteSlot);
    texturePathToSlot[whiteSlot.path] = 0;

    // Material 0: Default PBR Material
    MaterialAsset defMat{};
    defMat.id             = 0;
    defMat.name           = "Default PBR";
    defMat.albedoTexIndex = 0;
    materials.push_back(defMat);

    registerBuiltInMeshes();
    LOG_INFO("AssetRegistry initialized (Bindless slots: " + std::to_string(MAX_BINDLESS_TEXTURES) + ", Default Material ID: 0).");
}

void AssetRegistry::registerBuiltInMeshes() {
    meshEntries.clear();
    meshPathToId.clear();
    registerMeshMeta(MESH_CUBE,     "SM_Cube",        "builtin://cube",     true);
    registerMeshMeta(MESH_SPHERE,   "SM_Sphere",      "builtin://sphere",   true);
    registerMeshMeta(MESH_CAPSULE,  "SM_Capsule",     "builtin://capsule",  true);
    registerMeshMeta(MESH_PLANE,    "SM_GroundPlane", "builtin://plane",    true);
    registerMeshMeta(MESH_CYLINDER, "SM_Cylinder",    "builtin://cylinder", true);
    registerMeshMeta(MESH_CONE,     "SM_Cone",        "builtin://cone",     true);
    registerMeshMeta(MESH_TORUS,    "SM_Torus",       "builtin://torus",    true);
}

void AssetRegistry::registerMeshMeta(int meshID, const std::string& name, const std::string& sourcePath, bool builtIn) {
    MeshAssetEntry entry{};
    entry.meshID     = meshID;
    entry.uuid       = Cogent::Core::GenerateUUID();
    entry.name       = name;
    entry.sourcePath = sourcePath;
    entry.builtIn    = builtIn;
    meshEntries.push_back(entry);
    if (!sourcePath.empty()) {
        meshPathToId[sourcePath] = meshID;
    }
}

int AssetRegistry::findMeshByPath(const std::string& sourcePath) const {
    auto it = meshPathToId.find(sourcePath);
    return (it != meshPathToId.end()) ? it->second : -1;
}

uint32_t AssetRegistry::registerTexture(const std::string& name, const std::string& path, VkImageView view, VkSampler sampler) {
    if (!path.empty()) {
        auto it = texturePathToSlot.find(path);
        if (it != texturePathToSlot.end()) return it->second;
    }
    if (textures.size() >= MAX_BINDLESS_TEXTURES) {
        LOG_WARN("AssetRegistry: MAX_BINDLESS_TEXTURES reached (" + std::to_string(MAX_BINDLESS_TEXTURES) + "), falling back to Slot 0.");
        return 0;
    }
    TextureSlot slot{};
    slot.index     = static_cast<uint32_t>(textures.size());
    slot.name      = name;
    slot.path      = path;
    slot.imageView = (view != VK_NULL_HANDLE) ? view : defaultView;
    slot.sampler   = (sampler != VK_NULL_HANDLE) ? sampler : defaultSampler;
    textures.push_back(slot);
    if (!path.empty()) {
        texturePathToSlot[path] = slot.index;
    }
    return slot.index;
}

uint32_t AssetRegistry::findTextureByPath(const std::string& path) const {
    auto it = texturePathToSlot.find(path);
    return (it != texturePathToSlot.end()) ? it->second : 0;
}

void AssetRegistry::writeTextureArrayDescriptor(VkDevice device, VkDescriptorSet dstSet, uint32_t binding) const {
    if (device == VK_NULL_HANDLE || dstSet == VK_NULL_HANDLE || defaultView == VK_NULL_HANDLE) return;

    std::array<VkDescriptorImageInfo, MAX_BINDLESS_TEXTURES> imageInfos{};
    for (uint32_t i = 0; i < MAX_BINDLESS_TEXTURES; ++i) {
        imageInfos[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        if (i < textures.size() && textures[i].imageView != VK_NULL_HANDLE && textures[i].sampler != VK_NULL_HANDLE) {
            imageInfos[i].imageView = textures[i].imageView;
            imageInfos[i].sampler   = textures[i].sampler;
        } else {
            imageInfos[i].imageView = defaultView;
            imageInfos[i].sampler   = defaultSampler;
        }
    }

    VkWriteDescriptorSet write{};
    write.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet          = dstSet;
    write.dstBinding      = binding;
    write.dstArrayElement = 0;
    write.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.descriptorCount = MAX_BINDLESS_TEXTURES;
    write.pImageInfo      = imageInfos.data();

    vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

uint32_t AssetRegistry::registerMaterial(const MaterialAsset& mat) {
    MaterialAsset copy = mat;
    copy.id = static_cast<uint32_t>(materials.size());
    materials.push_back(copy);
    return copy.id;
}

const MaterialAsset& AssetRegistry::getMaterial(uint32_t id) const {
    if (id < materials.size()) return materials[id];
    return materials[0];
}

MaterialAsset& AssetRegistry::getMaterialMutable(uint32_t id) {
    if (id < materials.size()) return materials[id];
    return materials[0];
}

} // namespace Cogent::Resources
