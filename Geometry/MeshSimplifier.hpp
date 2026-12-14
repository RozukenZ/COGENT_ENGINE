#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Geometry {

// ============================================================================
// [FIX-61] AUTO MESH LOD GENERATOR (GARLAND & HECKBERT 1997 QEM)
// Quadric Error Metrics: 4x4 symmetric matrix Q = sum(K_p), delta(v) = v^T Q v
// Generates LOD0 (100%), LOD1 (50%), LOD2 (25%), LOD3 (10%) + screen-size selector
// ============================================================================

struct SimplifiedMeshResult {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    uint32_t              inputTriangles      = 0;
    uint32_t              outputTriangles     = 0;
    uint32_t              degenerateTriangles = 0;
    uint32_t              nanCount            = 0;
    float                 maxQuadricError     = 0.0f;
};

struct MeshLODChain {
    SimplifiedMeshResult levels[4]; // LOD0=100%, LOD1=50%, LOD2=25%, LOD3=10%
    float                screenThresholds[4] = { 0.40f, 0.20f, 0.08f, 0.0f };
    bool                 valid = false;
};

class MeshSimplifier {
public:
    // Simplify arbitrary indexed triangle mesh to targetRatio in (0.05..1.0) using Garland-Heckbert QEM
    static SimplifiedMeshResult SimplifyQEM(
        const std::vector<Vertex>&   inVertices,
        const std::vector<uint32_t>& inIndices,
        float                        targetRatio
    );

    // Build full 4-tier LOD chain (100% / 50% / 25% / 10%)
    static MeshLODChain GenerateLODChain(
        const std::vector<Vertex>&   inVertices,
        const std::vector<uint32_t>& inIndices
    );

    // Select LOD index (0..3) based on projected bounding-sphere screen fraction
    static int SelectLODLevel(
        float boundingRadius,
        float distanceToCamera,
        float verticalFovDeg
    );

    // Procedural high-poly UV sphere generator (for deterministic 10K-tri QEM verification & benchmarks!)
    static void BuildUVSphere(
        int                    stacks,
        int                    slices,
        float                  radius,
        std::vector<Vertex>&   outVertices,
        std::vector<uint32_t>& outIndices
    );
};

} // namespace Cogent::Geometry
