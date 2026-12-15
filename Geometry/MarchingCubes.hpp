#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Geometry {

// ============================================================================
// [FIX-75] MARCHING CUBES 3D VOXEL CAVES & OVERHANG TERRAIN
//          Lorensen & Cline (SIGGRAPH 1987) + Montani-Scateni-Scopigno (1994)
//          - 256-case crack-free disambiguated lookup tables (cubeIndex 0..255)
//          - Exact linear edge interpolation: p = p1 + ((iso - v1)/(v2 - v1)) * (p2 - p1)
//          - Smooth analytic gradient normals: n = -grad(f) / ||grad(f)||
//          - O(1) flat-array edge vertex welding (0 cracks, 0 NaN, 0 degenerate tris)
// ============================================================================

enum class VoxelCavePreset : int {
    SubterraneanCave  = 0, // Walkable cavern chamber + winding underground tunnel + stalactites
    OverhangCliffArch = 1, // Natural stone bridge / overhanging cliff impossible with 2D heightmaps
    FloatingAsteroid  = 2, // 3D volumetric sculpted asteroid / floating sky island with tunnels
    AnalyticSphere    = 3  // Exact mathematical sphere SDF (verification & custom sculpting base)
};

struct MarchingCubesConfig {
    int             resolution       = 32;     // Grid cells per axis (16..64, 32^3 default)
    float           worldSize        = 22.0f;  // Bounding cube width in meters
    float           isoLevel         = 0.0f;   // Scalar isovalue tau (density > tau => solid)
    uint32_t        seed             = 4201u;
    float           noiseFreq        = 0.16f;  // 3D fBm cavern noise frequency
    float           caveTunnelRadius = 3.4f;   // Walkable tunnel radius in meters
    float           overhangStrength = 1.0f;   // Cliff overhang / 3D carving intensity
    VoxelCavePreset preset           = VoxelCavePreset::SubterraneanCave;
    bool            autoCollider     = true;   // Attach static Jolt MeshShape collider
    glm::vec3       origin{ 0.0f, 0.0f, 5.5f };// World center of the 3D voxel volume (Z-up)
};

struct MarchingCubesStats {
    bool     hasActiveCave      = false;
    int      resolution         = 0;
    uint32_t activeCells        = 0;
    uint32_t vertexCount        = 0;
    uint32_t triangleCount      = 0;
    uint32_t nanCount           = 0;
    uint32_t degenerateCount    = 0;
    float    extractTimeMs      = 0.0f;
    float    maxSphereRadiusErr = 0.0f;
};

struct MarchingCubesOutput {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    MarchingCubesStats    stats{};
};

class MarchingCubesGenerator {
public:
    MarchingCubesConfig&       GetConfig()       { return m_config; }
    const MarchingCubesConfig& GetConfig() const { return m_config; }
    const MarchingCubesStats&  GetStats()  const { return m_stats; }
    void SetActiveCaveFlag(bool active)          { m_stats.hasActiveCave = active; }

    // Canonical 256-entry Lorensen-Cline / Montani-Scateni-Scopigno lookup accessors
    static uint16_t      GetEdgeMask(uint8_t cubeIndex);
    static const int8_t* GetTriRow(uint8_t cubeIndex);

    // Exact linear edge interpolation for isovalue tau (NaN-safe for v1 ~= v2)
    static glm::vec3 InterpolateEdge(
        const glm::vec3& p1,
        const glm::vec3& p2,
        float v1,
        float v2,
        float isoLevel
    );

    // Analytic outward unit normal from central-difference scalar gradient: n = -grad(f)/||grad(f)||
    static glm::vec3 ComputeGradientNormal(
        const std::function<float(const glm::vec3&)>& densityFn,
        const glm::vec3& p,
        float eps = 0.05f
    );

    // Evaluate built-in 3D procedural density field (> 0 = solid rock, < 0 = open air/cave)
    static float EvaluatePresetDensity(
        const glm::vec3& localPos,
        const MarchingCubesConfig& cfg
    );

    // General-purpose 3D scalar field Marching Cubes extractor with O(1) edge vertex welding
    static MarchingCubesOutput ExtractScalarField(
        int resolution,
        const glm::vec3& boundsMin,
        const glm::vec3& boundsMax,
        float isoLevel,
        const std::function<float(const glm::vec3&)>& densityFn,
        bool colorByGeology = true
    );

    // Generate configured Voxel Cave / Overhang / Asteroid preset and update cached stats
    MarchingCubesOutput GeneratePreset(const MarchingCubesConfig& cfg);

private:
    MarchingCubesConfig m_config{};
    MarchingCubesStats  m_stats{};
};

} // namespace Cogent::Geometry
