#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <string>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Resources/Model.hpp"

namespace Cogent::Geometry {

struct SurfaceStitchStats {
    uint32_t sourceActors           = 0;
    uint32_t clustersBuilt          = 0;
    uint32_t mergedChunks           = 0;
    uint32_t rawFaces               = 0;
    uint32_t culledFaces            = 0;
    uint32_t bridgeFacesAdded       = 0;
    uint32_t finalFaces             = 0;
    uint32_t finalTriangles         = 0;
    uint32_t autoCollidersGenerated = 0;
    float    cullRatioPct           = 0.0f;
    float    stitchTimeMs           = 0.0f;
};

// [PHASE D - v0.5.1-alpha] Smart Surface Tag Engine (Ground / Water / Wall)
// Detects adjacent/nearby actors sharing (SurfaceTagType, groupId), culls hidden interior faces,
// auto-generates seamless seam bridges/ramps across small gaps, merges into 1 GPU draw call per cluster,
// and attaches a seam-free Jolt MeshShape Auto-Collider (or Water Sensor + Auto RT Reflection)!
class SmartSurfaceStitcher {
public:
    SmartSurfaceStitcher() = default;

    // Non-destructively stitches all tagged clusters (safe to call repeatedly; reuses GPU mesh slots!)
    SurfaceStitchStats RebuildAll(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );

    // Restores all source tiles to editable visible state and removes generated stitched chunk actors
    void UnstitchAll(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );

    const SurfaceStitchStats& GetStats() const { return lastStats; }

private:
    std::vector<int> ownedMeshSlots; // Recycled Model indices inside engine's meshes[] vector
    SurfaceStitchStats lastStats{};
};

} // namespace Cogent::Geometry
