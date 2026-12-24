#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "Model.hpp"

namespace Cogent::Resources {

// [FIX-121] Smart Pathological Unit & Floating-Pivot Normalization Telemetry
struct ImportNormalizationReport {
    bool      normalized      = false;
    bool      recentered      = false;
    float     rawHeightMeters = 0.0f;
    float     rawMaxExtent    = 0.0f;
    float     appliedScale    = 1.0f;
    glm::vec3 appliedOffset   = glm::vec3(0.0f);
};

// [FIX-121] GPU-independent CPU glTF 2.0 material & mesh container (shared by Vulkan ImportMesh & headless CTest!)
struct GltfCpuMaterial {
    std::string                name;
    glm::vec4                  baseColor              = glm::vec4(1.0f);
    float                      metallic               = 0.08f;
    float                      roughness              = 0.50f;
    uint8_t                    alphaMode              = 0;
    float                      alphaCutoff            = 0.50f;
    bool                       doubleSided            = false;
    std::string                albedoDiskPath;
    std::string                normalDiskPath;
    std::vector<unsigned char> albedoEmbeddedBytes;
    std::vector<unsigned char> normalEmbeddedBytes;
    bool                       usedSpecularGlossiness = false;
    bool                       unlit                  = false;
    bool                       pbrGuardTriggered      = false;
};

struct GltfCpuMeshData {
    std::vector<Vertex>              vertices;
    std::vector<uint32_t>            indices;
    std::vector<Model::SubMesh>      subMeshes;
    std::vector<Model::ImportedBone> bones;
    std::vector<Model::MorphTarget>  morphs;
    std::vector<GltfCpuMaterial>     materials;
    ImportNormalizationReport        normReport{};
    bool                             hasAnyNormal = false;
    std::string                      errorMessage;
};

class GltfCpuLoader {
public:
    static std::string DecodePercentURI(const std::string& uri);
    static bool        DecodeDataUriBase64(const std::string& uri, std::vector<unsigned char>& outBytes);

    static ImportNormalizationReport NormalizeImportedGeometry(
        std::vector<Vertex>& vertices,
        std::vector<Model::ImportedBone>& bones,
        std::vector<Model::MorphTarget>& morphs,
        bool enableAutoNormalize = true,
        float targetHeightMeters = 1.75f
    );

    static bool LoadGltfMeshCPU(
        const std::string& filepath,
        GltfCpuMeshData& outData,
        float importScale = 1.0f,
        bool autoNormalize = true
    );
};

} // namespace Cogent::Resources
