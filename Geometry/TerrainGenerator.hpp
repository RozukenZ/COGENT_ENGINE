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

enum class TerrainAlgorithm : int {
    PerlinFBM           = 0, // Smooth multi-octave gradient/value fBm hills
    RidgedMountain      = 1, // Sharp alpine ridged multifractal peaks
    LogarithmicPlateau  = 2, // Logarithmic curve log(1 + k*h)/log(1 + k) mesas & canyons
    HydraulicErosion    = 3, // Ridged/fBm + droplet hydraulic erosion river valleys
    IslandArchipelago   = 4, // Coastal radial falloff + logarithmic shelf + central peak
    WarpedCanyonThermal = 5  // [FIX-76] IQ Domain Warping + Worley Cellular Canyon + Musgrave Thermal Erosion
};

enum class TerrainNodeShape : int {
    SmoothPeak    = 0, // Gaussian mountain peak
    AlpineCone    = 1, // Sharp ridged cone mountain
    LogPlateau    = 2, // Flat-top logarithmic mesa/plateau
    ValleyCrater  = 3  // Negative carved valley / lake basin
};

struct TerrainControlNode {
    std::string      name     = "Mountain Peak";
    glm::vec3        position = glm::vec3(0.0f, 0.0f, 8.0f); // X,Y on map, Z = sculpted target height!
    float            radius   = 11.0f;
    float            strength = 1.0f;
    TerrainNodeShape shape    = TerrainNodeShape::SmoothPeak;
    uint64_t         actorUuid = 0; // Linked draggable 3D Viewport handle GameObject UUID
};

struct TerrainConfig {
    TerrainAlgorithm algorithm      = TerrainAlgorithm::RidgedMountain;
    int              resolutionIdx  = 2;     // 0=33x33, 1=65x65, 2=129x129, 3=257x257
    float            worldSize      = 60.0f; // Width & depth in meters
    float            maxHeight      = 14.0f; // Base procedural amplitude
    int              seed           = 1337;
    int              octaves        = 5;
    float            frequency      = 0.045f;
    float            lacunarity     = 2.05f;
    float            gain           = 0.48f;
    float            logStrength       = 6.0f;  // Logarithmic shaping factor k
    int              erosionDrops      = 2500;  // Droplets when HydraulicErosion enabled (or extra pass)
    // [FIX-76] Thermal Erosion, Domain Warping & Worley Cellular Canyon Parameters
    int              thermalIterations = 35;    // Musgrave (1989) talus relaxation iterations
    float            thermalTalusDeg   = 32.0f; // Angle of repose threshold (degrees)
    float            thermalRate       = 0.12f; // <= 0.125 guarantees strict monotonic max-slope reduction
    float            warpStrength      = 3.2f;  // IQ Domain Warping displacement factor
    float            worleyBlend       = 0.35f; // Worley cellular ridge/fissure contribution
    float            poissonRadius     = 1.5f;  // Bridson Poisson Disk minimum foliage spacing (m)
    bool             spawnWater        = true;
    float            waterLevel     = 1.8f;
    bool             autoCollider   = true;
    bool             showNodeHandles = true;

    int GetGridResolution() const {
        static constexpr int kRes[4] = { 33, 65, 129, 257 };
        int idx = (resolutionIdx < 0) ? 0 : ((resolutionIdx > 3) ? 3 : resolutionIdx);
        return kRes[idx];
    }
};

struct TerrainStats {
    int      gridResolution = 0;
    uint32_t vertexCount    = 0;
    uint32_t triangleCount  = 0;
    uint32_t nodeCount      = 0;
    float    minHeight      = 0.0f;
    float    maxHeight      = 0.0f;
    float    genTimeMs            = 0.0f;
    float    lastSculptMs         = 0.0f;
    float    thermalInitialSlope  = 0.0f; // [FIX-76]
    float    thermalFinalSlope    = 0.0f; // [FIX-76]
    bool     hasActiveTerrain     = false;
};

// [PHASE E - v0.6.0-alpha] Procedural & Node-Sculptable Terrain / Map Generator
// Supports Perlin fBm, Ridged Mountains, Logarithmic Plateaus, Droplet Hydraulic Erosion,
// selectable initial detail resolution (33..257), live draggable 3D Control Nodes via ImGuizmo,
// automatic Biome vertex coloring, Reflective Water Plane, and Jolt MeshShape Auto-Collider!
class TerrainGenerator {
public:
    TerrainGenerator() = default;

    // Generates or rebuilds the terrain mesh + optional water plane + 3D draggable control node handles
    TerrainStats GenerateTerrain(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes,
        bool preserveExistingNodes = false
    );

    // Fast re-sculpt path called live when user drags a 3D Control Node with ImGuizmo!
    // Re-applies control nodes onto cached procedural baseHeightfield (no expensive erosion recompute!)
    bool SyncDraggedNodesAndResculpt(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );

    // Adds a new 3D draggable Mountain/Plateau/Valley control node and immediately re-sculpts
    void AddControlNode(
        TerrainNodeShape shape,
        const glm::vec3& pos,
        float radius,
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );

    void ClearTerrain(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );

    // O(1) bilinear height query at arbitrary (worldX, worldY) — reusable by Wind, FootContact & AI!
    float SampleHeightAt(float worldX, float worldY) const;

    TerrainConfig& GetConfig() { return config; }
    const TerrainConfig& GetConfig() const { return config; }
    std::vector<TerrainControlNode>& GetNodes() { return nodes; }
    const std::vector<TerrainControlNode>& GetNodes() const { return nodes; }
    const TerrainStats& GetStats() const { return stats; }

private:
    void computeBaseHeightfield();
    void applyHydraulicErosion(int droplets);
    void applyControlNodesAndUpload(
        GraphicsDevice& graphicsDevice,
        std::vector<GameObject>& gameObjects,
        std::vector<Model>& meshes
    );
    void ensureNodeHandleActors(std::vector<GameObject>& gameObjects);

    TerrainConfig config{};
    std::vector<TerrainControlNode> nodes;
    std::vector<float> baseHeightfield;   // Cached procedural + eroded height grid (res * res)
    std::vector<float> finalHeightfield;  // Base + 3D Control Node sculpted height grid (res * res)
    int  cachedRes = 0;

    int      terrainMeshSlot = -1;        // Recycled Model index inside engine's meshes[]
    uint64_t terrainActorUuid = 0;
    uint64_t waterActorUuid   = 0;
    TerrainStats stats{};
};

} // namespace Cogent::Geometry
