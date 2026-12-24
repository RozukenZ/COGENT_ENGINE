#pragma once

#include <string>
#include <vector>
#include <memory>
#include <cstdint>
#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "Model.hpp"
#include "Texture.hpp"
#include "AssetRegistry.hpp"
#include "GltfCpuLoader.hpp"
#include "BlendLoader.hpp"

namespace Cogent::Resources {

struct ImportResult {
    bool        success    = false;
    bool        isTexture  = false;
    int         meshID     = -1;
    uint32_t    materialID = 0;
    uint32_t    texSlot    = 0;
    glm::vec4   baseColor  = glm::vec4(1.0f);
    float       metallic   = 0.1f;
    float       roughness  = 0.5f;
    uint32_t    vertexCount = 0;
    uint32_t    indexCount  = 0;
    uint32_t    subMeshCount = 1;       // [FIX-25] Multi-material SubMesh count
    uint32_t    loadedTextureCount = 0; // [FIX-25] Total bound textures across all SubMeshes
    uint32_t    importedBoneCount = 0;  // [FIX-32] Native FBX/glTF skeleton joint count (0 = fallback geometric Auto-Rig)
    bool        loadedFromCache = false;
    std::string assetName;
    std::string sourcePath;
    std::string albedoTexPath;
    std::string errorMessage;
};

class AssetImporter {
public:
    static bool IsMeshExtension(const std::string& path);
    static bool IsTextureExtension(const std::string& path);

    // [FIX-121] Forwarding helpers to GPU-independent GltfCpuLoader (shared by Engine + Headless CTest!)
    static std::string DecodePercentURI(const std::string& uri) { return GltfCpuLoader::DecodePercentURI(uri); }
    static bool        DecodeDataUriBase64(const std::string& uri, std::vector<unsigned char>& outBytes) {
        return GltfCpuLoader::DecodeDataUriBase64(uri, outBytes);
    }
    static ImportNormalizationReport NormalizeImportedGeometry(
        std::vector<Vertex>& vertices,
        std::vector<Model::ImportedBone>& bones,
        std::vector<Model::MorphTarget>& morphs,
        bool enableAutoNormalize = true,
        float targetHeightMeters = 1.75f) {
        return GltfCpuLoader::NormalizeImportedGeometry(vertices, bones, morphs, enableAutoNormalize, targetHeightMeters);
    }
    static bool LoadGltfMeshCPU(
        const std::string& filepath,
        GltfCpuMeshData& outData,
        float importScale = 1.0f,
        bool autoNormalize = true) {
        return GltfCpuLoader::LoadGltfMeshCPU(filepath, outData, importScale, autoNormalize);
    }

    // Universal entry point: auto-detects .fbx / .gltf / .glb / .obj OR .png / .jpg / .tga / .bmp / .hdr
    static ImportResult ImportAsset(
        GraphicsDevice& device,
        AssetRegistry& registry,
        std::vector<Model>& meshes,
        std::vector<std::unique_ptr<Texture>>& loadedTextures,
        const std::string& filepath,
        float importScale = 1.0f,
        bool autoNormalize = true
    );

    static ImportResult ImportMesh(
        GraphicsDevice& device,
        AssetRegistry& registry,
        std::vector<Model>& meshes,
        std::vector<std::unique_ptr<Texture>>& loadedTextures,
        const std::string& filepath,
        float importScale = 1.0f,
        bool autoNormalize = true
    );

    static ImportResult ImportTexture(
        GraphicsDevice& device,
        AssetRegistry& registry,
        std::vector<std::unique_ptr<Texture>>& loadedTextures,
        const std::string& filepath
    );

    // [FIX-47] Targeted self-test for .cmesh v4 binary cache round-trip (submesh alpha/doubleSided + full bone bind/inverseBind matrices)
    static bool VerifyCMeshV4RoundTripSelfTest(float& outMaxMatrixErr);

private:
    static std::string ToLowerExt(const std::string& path);
    static void GenerateMissingNormals(std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);
};

} // namespace Cogent::Resources
