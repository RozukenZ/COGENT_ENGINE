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
// [FIX-61] SPLINES & SPLINE MESHES (CATMULL-ROM / CUBIC BEZIER)
//          + INSTANCED FOLIAGE CLUSTER SCATTER & GRASS BENDING HELPER
// ============================================================================

struct SplineMeshOutput {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    float                 totalLengthMeters = 0.0f;
};

struct FoliagePlacement {
    glm::vec3 position{0.0f};
    float     yawDeg   = 0.0f;
    float     scale    = 1.0f;
};

class SplineSystem {
public:
    // Evaluate C1-continuous Catmull-Rom spline at normalized parameter u in [0, 1]
    static glm::vec3 EvaluateCatmullRom(
        const std::vector<glm::vec3>& controlPoints,
        float                         u,
        bool                          closedLoop = false
    );

    // Exact analytic tangent derivative of Catmull-Rom spline at u in [0, 1]
    static glm::vec3 EvaluateCatmullRomTangent(
        const std::vector<glm::vec3>& controlPoints,
        float                         u,
        bool                          closedLoop = false
    );

    // Evaluate piecewise Cubic Bezier curve at u in [0, 1]
    static glm::vec3 EvaluateCubicBezier(
        const glm::vec3& p0,
        const glm::vec3& p1,
        const glm::vec3& p2,
        const glm::vec3& p3,
        float            t
    );

    // Compute approximate arc length of spline
    static float ComputeArcLength(
        const std::vector<glm::vec3>& controlPoints,
        bool                          closedLoop = false,
        int                           subdivisions = 64
    );

    // Verify C1 continuity (position & tangent match across every interior knot!)
    static bool VerifyC1Continuity(
        const std::vector<glm::vec3>& controlPoints,
        float&                        outMaxPosJump,
        float&                        outMaxTanJump
    );

    // Extrude clean 3D mesh along spline (0=Road Ribbon, 1=Tube/Cable, 2=Raised Rail/Curb)
    static SplineMeshOutput ExtrudeSplineMesh(
        const std::vector<glm::vec3>& controlPoints,
        bool                          closedLoop,
        int                           samplesPerSegment,
        float                         width,
        float                         thickness,
        int                           profileType
    );

    // Deterministic Poisson-like Foliage Scatter within brush radius (for Instanced Foliage Painting!)
    static std::vector<FoliagePlacement> ScatterFoliageCluster(
        const glm::vec3& center,
        float            brushRadius,
        int              count,
        float            minScale,
        float            maxScale,
        uint32_t         seed
    );

    // [FIX-76] Bridson Fast Poisson Disk Sampling (SIGGRAPH 2007):
    // Guarantees forall i != j, ||pos_i - pos_j|| >= minSpacing inside brush disk!
    static std::vector<FoliagePlacement> ScatterFoliageBridsonPoisson(
        const glm::vec3& center,
        float            brushRadius,
        float            minSpacing,
        int              maxCount,
        float            minScale,
        float            maxScale,
        uint32_t         seed
    );
};

} // namespace Cogent::Geometry
