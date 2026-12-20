#pragma once

#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"
#include "../Core/CPakArchive.hpp"
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Cogent::Tools {

// [OLD CODE] CPakArchive moved to Core/CPakArchive.hpp so COGENT_Runtime.exe links zero Editor code.

struct BuildCookOptions {
    std::string outputDir         = "./Export";
    std::string projectName       = "COGENT_Game";
    std::string runtimeExeHint; // Optional explicit path to COGENT_Runtime.exe
    int         platformIndex     = 0; // 0=Windows, 1=Linux, 2=Android, 3=WebGL
    int         configIndex       = 2; // 0=Debug, 1=Dev, 2=Shipping Release
    bool        compressAssets    = true;
    bool        optimizeMeshesLOD = true;
    bool        aotCompileScripts = true;
    bool        stripDeadAssets   = true;
    bool        encryptCpak       = false; // [FIX-96] ChaCha20 stream encryption toggle
    std::string encryptionKey;             // [FIX-96] Optional encryption passphrase
    int         targetFps         = 60;
};

struct BuildCookReport {
    bool        success             = false;
    std::string errorMessage;
    std::string pakPath;
    std::string runtimeExePath;
    std::string manifestPath;

    int         packagedEntries     = 0;
    int         cookedBytecodeCount = 0;
    int         deadAssetsStripped  = 0;
    int         meshesOptimized     = 0;
    uint32_t    lod0Triangles       = 0;
    uint32_t    lod1Triangles       = 0;
    uint32_t    lod2Triangles       = 0;
    float       acmrBefore          = 0.0f;
    float       acmrAfter           = 0.0f;
    uint64_t    totalRawBytes       = 0;
    uint64_t    totalPackedBytes    = 0;
    float       compressionRatioPct = 0.0f;
    float       cookDurationMs      = 0.0f;
    bool        runtimeCopied       = false;
    bool        encrypted           = false; // [FIX-96]
};

// Full Build / Export Cooking Pipeline:
// 1. Dependency Trace & Dead-Asset Stripping
// 2. Mesh Vertex-Cache Optimization & Auto-LOD0/1/2 Simplification
// 3. Luau & Blueprint AOT Bytecode Compilation (O2, stripped source)
// 4. Compressed game.cpak Archive + Standalone COGENT_Runtime.exe Packaging
class BuildCooker {
public:
    static BuildCookReport CookAndExport(
        const BuildCookOptions& options,
        const std::vector<GameObject>& gameObjects,
        const Camera& camera,
        const glm::vec4& bgColor,
        const Cogent::Core::EngineSettings& settings,
        bool vfxEnabled,
        uint32_t vfxParticleCount,
        int vfxPresetIndex
    );

    // Vertex cache optimization (greedy FIFO cache-aware triangle reordering) + ACMR estimator
    static float EstimateACMR(const std::vector<uint32_t>& indices, uint32_t cacheSize = 16);
    static void  OptimizeVertexCache(std::vector<uint32_t>& indices, uint32_t vertexCount);

    // Auto-LOD spatial vertex-clustering simplifier (targetRatio e.g. 0.50f for LOD1, 0.25f for LOD2)
    static void  SimplifyMeshLOD(const std::vector<glm::vec3>& positions,
                                 const std::vector<uint32_t>& inIndices,
                                 float targetRatio,
                                 std::vector<uint32_t>& outIndices);
};

} // namespace Cogent::Tools
