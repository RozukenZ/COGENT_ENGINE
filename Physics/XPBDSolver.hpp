#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Physics {

// ============================================================================
// [FIX-84] Extended Position Based Dynamics (XPBD) Cloth, Rope & Soft Body Solver
// Based on Matthias Muller, Miles Macklin et al. (SCA 2020 & MIG 2016):
//   DeltaLambda = (-C(x) - alphaTilde * lambda) / (sum(w_i * |grad_i C|^2) + alphaTilde)
//   alphaTilde  = alpha / (h * h),  h = dt / substeps
// Supports:
//   1. Distance (Stretch / Shear / Rope) Constraints: C = |x1 - x2| - l0
//   2. Dihedral Bending Constraints:                  C = acos(n1 . n2) - phi0
//   3. Tetrahedral Volume Preservation (Soft Body):   C = (1/6)((x1-x0)x(x2-x0)).(x3-x0) - V0
//   4. Two-Way Sphere / Box / Plane Collision Constraints + Aerodynamic Wind Coupling
// ============================================================================

struct XPBDCollider {
    enum class Kind : int { Sphere = 0, Box = 1, PlaneZ = 2, Capsule = 3 };
    Kind      kind       = Kind::Sphere;
    int       actorId    = -1;
    glm::vec3 center     = glm::vec3(0.0f); // Sphere/Box center or Capsule segment start A
    glm::vec3 endB       = glm::vec3(0.0f); // [FIX-112] Capsule segment end B
    glm::vec3 halfExtent = glm::vec3(0.5f); // Used for Box
    float     radius     = 1.0f;            // Used for Sphere & Capsule
    float     planeZ     = 0.0f;            // Used for PlaneZ (z >= planeZ)
    float     friction   = 0.35f;
};

struct XPBDCollisionImpulse {
    int       actorId = -1;
    glm::vec3 worldPoint{ 0.0f };
    glm::vec3 impulse{ 0.0f }; // Reaction impulse to feed back to dynamic Jolt RigidBody
};

struct XPBDDistanceConstraint {
    uint32_t i0 = 0;
    uint32_t i1 = 0;
    float    restLength = 1.0f;
    float    compliance = 0.0f; // 0 = infinitely stiff stretch
    float    lambda     = 0.0f;
};

struct XPBDBendingConstraint {
    // Shared edge (i0, i1) with opposite vertices i2 (tri1) and i3 (tri2)
    uint32_t i0 = 0;
    uint32_t i1 = 0;
    uint32_t i2 = 0;
    uint32_t i3 = 0;
    float    restAngle  = 0.0f;
    float    compliance = 0.01f;
    float    lambda     = 0.0f;
};

struct XPBDTetVolumeConstraint {
    uint32_t i0 = 0;
    uint32_t i1 = 0;
    uint32_t i2 = 0;
    uint32_t i3 = 0;
    float    restVolume = 0.0f;
    float    compliance = 0.0f; // 0 = incompressible soft body
    float    lambda     = 0.0f;
};

struct XPBDStats {
    uint32_t particleCount   = 0;
    uint32_t distanceCount   = 0;
    uint32_t bendCount       = 0;
    uint32_t tetCount        = 0;
    float    lastStepMs      = 0.0f;
    float    maxStretchRatio = 1.0f;
    float    volumeRatio     = 1.0f;
    bool     hasNaN          = false;
};

class XPBDSolver {
public:
    // --- Procedural Builders (Z-up World Convention) ---
    // 1. Cloth grid lying horizontally in XY at origin.z (ready to drape over a sphere/body)
    //    or hanging vertically in XZ when verticalCurtain = true
    void buildClothGrid(
        int gridX,
        int gridY,
        float width,
        float height,
        const glm::vec3& origin,
        bool pinTopCorners = false,
        bool verticalCurtain = false,
        float stretchCompliance = 0.0f,
        float bendCompliance = 0.005f
    );

    // 2. 1D Rope / Chain starting at origin extending along +X (or hanging along -Z)
    void buildRopeChain(
        int segments,
        float length,
        const glm::vec3& origin,
        bool pinStart = true,
        bool pinEnd = false,
        float stretchCompliance = 0.0f,
        float bendCompliance = 0.02f
    );

    // 3. Space-filling 5-Tetrahedra-per-Cell Volume-Preserving Soft Body Box
    void buildSoftBodyBox(
        int nx,
        int ny,
        int nz,
        const glm::vec3& halfExtents,
        const glm::vec3& origin,
        float stretchCompliance = 0.0005f,
        float volumeCompliance = 0.0f
    );

    void clear();

    // --- Core Exact XPBD Constraint Solvers (also directly unit-testable!) ---
    static float ComputeTetVolume(const glm::vec3& p0, const glm::vec3& p1,
                                  const glm::vec3& p2, const glm::vec3& p3);

    static void SolveDistanceConstraint(
        std::vector<glm::vec3>& pos,
        const std::vector<float>& invMass,
        XPBDDistanceConstraint& c,
        float invDt2
    );

    static void SolveDihedralBendingConstraint(
        std::vector<glm::vec3>& pos,
        const std::vector<float>& invMass,
        XPBDBendingConstraint& c,
        float invDt2
    );

    static void SolveTetVolumeConstraint(
        std::vector<glm::vec3>& pos,
        const std::vector<float>& invMass,
        XPBDTetVolumeConstraint& c,
        float invDt2
    );

    // --- Simulation Step (Returns Two-Way RigidBody Reaction Impulses) ---
    std::vector<XPBDCollisionImpulse> step(
        float dt,
        int substeps,
        const std::vector<XPBDCollider>& colliders,
        const glm::vec3& windVelocity = glm::vec3(0.0f),
        float windInfluence = 0.5f,
        float linearDamping = 0.02f,
        const glm::vec3& gravity = glm::vec3(0.0f, 0.0f, -9.81f)
    );

    // --- Mesh Export for Live Vulkan Rendering ---
    void exportMesh(
        std::vector<Vertex>& outVertices,
        std::vector<uint32_t>& outIndices,
        const glm::vec3& baseColor = glm::vec3(0.85f, 0.25f, 0.22f),
        bool doubleSided = true
    ) const;

    // --- Verification & Telemetry ---
    float     computeMaxStretchRatio() const;
    float     computeTotalVolume() const;
    float     getInitialVolume() const { return m_initialVolume; }
    bool      hasNaN() const;
    XPBDStats getStats() const;

    bool empty() const { return m_positions.empty(); }
    const std::vector<glm::vec3>& getPositions() const { return m_positions; }
    std::vector<glm::vec3>&       getPositionsMutable() { return m_positions; }
    const std::vector<float>&     getInvMasses() const { return m_invMasses; }
    const std::vector<uint32_t>&  getSurfaceIndices() const { return m_surfaceIndices; }
    bool                          isRope() const { return m_isRope; }

private:
    void resolveColliderCollisions(
        const std::vector<XPBDCollider>& colliders,
        float substepDt,
        std::vector<XPBDCollisionImpulse>& outImpulses
    );

    std::vector<glm::vec3>               m_positions;
    std::vector<glm::vec3>               m_prevPositions;
    std::vector<glm::vec3>               m_velocities;
    std::vector<float>                   m_invMasses;
    std::vector<glm::vec2>               m_uvs;
    std::vector<uint32_t>                m_surfaceIndices;
    std::vector<XPBDDistanceConstraint>  m_distConstraints;
    std::vector<XPBDBendingConstraint>   m_bendConstraints;
    std::vector<XPBDTetVolumeConstraint> m_tetConstraints;

    bool  m_isRope        = false;
    float m_initialVolume = 0.0f;
    float m_lastStepMs    = 0.0f;
};

} // namespace Cogent::Physics
