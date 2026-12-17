#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <atomic>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Physics {

// ============================================================================
// [FIX-85] GPU Shallow Water 2D Ripples & SPH / PBF 3D Particle Fluid Solver
// Based on:
//   1. 2D Shallow Water Heightfield Wave Equation (CFL-stable damped 5-point stencil):
//        h^{n+1} = (1 - damp) * (2*h^n - h^{n-1} + c^2 * dt^2 / dx^2 * Laplacian(h^n))
//   2. Macklin & Muller (SIGGRAPH 2013) "Position Based Fluids" (SPH/PBF):
//        rho_i   = sum_j m_j * W_poly6(p_i - p_j, h)
//        C_i     = max(0, rho_i / rho_0 - 1)
//        lambda_i = -C_i / (sum_k |grad_{p_k} C_i|^2 + epsilon)
//        dp_i    = (1 / rho_0) * sum_j (lambda_i + lambda_j + s_corr) * grad W_spiky(p_i - p_j, h)
// Toggleable via CVar `phys.fluid 0/1` (default OFF -> 0 MB VRAM & 0.00 ms when disabled!).
// ============================================================================

struct ShallowWaterStats {
    int   width        = 0;
    int   height       = 0;
    float totalEnergy  = 0.0f;
    float peakHeight   = 0.0f;
    float lastStepMs   = 0.0f;
    bool  hasNaN       = false;
};

class ShallowWaterGrid2D {
public:
    void init(int width = 64, int height = 64, float worldSizeX = 16.0f, float worldSizeY = 16.0f);
    void clear();

    // Inject circular Gaussian ripple impulse at normalized [0,1]^2 coordinates
    void addRippleUV(float u, float v, float strength, float radiusCells = 3.0f);
    void addRippleWorld(float worldX, float worldY, const glm::vec2& originXY, float strength, float radiusMeters = 0.75f);

    // Advance CFL-stable damped wave equation by dt
    void step(float dt, float waveSpeed = 4.0f, float damping = 0.025f);

    float     sampleHeightUV(float u, float v) const;
    glm::vec3 sampleNormalUV(float u, float v) const;
    float     computeEnergy() const;
    bool      hasNaN() const;
    ShallowWaterStats getStats() const;

    bool empty() const { return m_curr.empty(); }
    int  getWidth() const { return m_w; }
    int  getHeight() const { return m_h; }
    const std::vector<float>& getHeightField() const { return m_curr; }

private:
    int   m_w          = 0;
    int   m_h          = 0;
    float m_worldSizeX = 16.0f;
    float m_worldSizeY = 16.0f;
    float m_lastStepMs = 0.0f;
    std::vector<float> m_prev;
    std::vector<float> m_curr;
    std::vector<float> m_next;
};

// ----------------------------------------------------------------------------
// 3D SPH / Position-Based Fluids (PBF) Solver (Macklin & Muller SIGGRAPH 2013)
// ----------------------------------------------------------------------------
struct alignas(16) FluidParticleGPU {
    glm::vec4 posAndLambda   = glm::vec4(0.0f); // xyz = position, w = lambda_i
    glm::vec4 velAndDensity  = glm::vec4(0.0f); // xyz = velocity, w = rho_i
    glm::vec4 predAndInvMass = glm::vec4(0.0f); // xyz = predicted pos, w = invMass
};
static_assert(sizeof(FluidParticleGPU) == 48, "FluidParticleGPU must match std430 (48 bytes)");

struct PBFFluidConfig {
    float     smoothingRadius = 0.22f;   // h (meters)
    float     restDensity     = 1000.0f; // rho_0 (kg/m^3)
    float     particleMass    = 1.0f;    // m_i = rho_0 * spacing^3 (spacing=0.10m -> 1.0 kg)
    float     cfmEpsilon      = 200.0f;  // Constraint Force Mixing relaxation epsilon
    float     scorrK          = 0.0005f; // Artificial tensile pressure coefficient k
    float     scorrDeltaQFrac = 0.25f;   // dq = 0.25 * h
    float     xsphViscosity   = 0.02f;   // XSPH artificial viscosity c
    int       solverIters     = 4;       // PBF projection iterations per step
    glm::vec3 tankMin         = glm::vec3(-0.85f, -0.45f, 0.0f);
    glm::vec3 tankMax         = glm::vec3( 0.85f,  0.45f, 3.0f);
    glm::vec3 gravity         = glm::vec3(0.0f, 0.0f, -9.81f);
};

struct PBFFluidStats {
    uint32_t particleCount      = 0;
    float    avgDensityRatio    = 0.0f; // Bulk/interior mean(rho_i / rho_0)
    float    maxDensityRatio    = 0.0f;
    float    lastStepMs         = 0.0f;
    bool     hasNaN             = false;
};

class PBFFluidSolver {
public:
    // Exact Macklin & Muller / Muller (2003) SPH Kernels (public for Unit Tests!)
    static float     Poly6Kernel(float rSq, float h);
    static glm::vec3 SpikyGradKernel(const glm::vec3& r, float h);

    // Initialize N particles in a structured fluid block inside the tank (e.g. 1024 = 16x8x8)
    void initTankBlock(int nx, int ny, int nz, float spacing = 0.10f, const glm::vec3& blockOrigin = glm::vec3(-0.75f, -0.35f, 0.12f));
    void clear();

    // Advance PBF simulation by dt using O(N) uniform spatial hash grid
    void step(float dt);

    bool          hasNaN() const;
    PBFFluidStats getStats() const;
    bool          empty() const { return m_particles.empty(); }

    PBFFluidConfig&       getConfig() { return m_cfg; }
    const PBFFluidConfig& getConfig() const { return m_cfg; }
    const std::vector<FluidParticleGPU>& getParticles() const { return m_particles; }

private:
    static constexpr uint32_t kHashTableSize = 4096u; // Power of 2 for fast bitmask

    void rebuildSpatialHash();
    static uint32_t HashCell(int cx, int cy, int cz) {
        const uint32_t h = (static_cast<uint32_t>(cx) * 73856093u) ^
                           (static_cast<uint32_t>(cy) * 19349663u) ^
                           (static_cast<uint32_t>(cz) * 83492791u);
        return h & (kHashTableSize - 1u);
    }

    PBFFluidConfig                m_cfg{};
    std::vector<FluidParticleGPU> m_particles;
    std::vector<glm::vec3>        m_deltaPos;
    std::vector<uint32_t>         m_neighborCounts;

    // Zero-allocation counting-sort spatial hash buffers
    std::vector<uint32_t>         m_cellStart;
    std::vector<uint32_t>         m_cellCount;
    std::vector<uint32_t>         m_sortedIndices;
    std::vector<uint32_t>         m_particleHashes;

    float m_lastStepMs = 0.0f;
};

// ----------------------------------------------------------------------------
// Unified Lazy-Allocated Fluid Manager (0 MB / 0 ms when phys.fluid == 0!)
// ----------------------------------------------------------------------------
class FluidSolverManager {
public:
    static bool& GlobalEnabled() {
        static bool s_enabled = false; // Default OFF per Master Plan Fix-85!
        return s_enabled;
    }

    void initAll(int waterRes = 64, int pbfNx = 16, int pbfNy = 8, int pbfNz = 8) {
        m_shallowWater.init(waterRes, waterRes, 16.0f, 16.0f);
        m_pbf.initTankBlock(pbfNx, pbfNy, pbfNz);
        m_allocated = true;
    }

    void releaseAll() {
        m_shallowWater.clear();
        m_pbf.clear();
        m_allocated = false;
    }

    bool isAllocated() const { return m_allocated; }
    ShallowWaterGrid2D& getShallowWater() { return m_shallowWater; }
    PBFFluidSolver&     getPBF()          { return m_pbf; }
    const ShallowWaterGrid2D& getShallowWater() const { return m_shallowWater; }
    const PBFFluidSolver&     getPBF()          const { return m_pbf; }

private:
    ShallowWaterGrid2D m_shallowWater;
    PBFFluidSolver     m_pbf;
    bool               m_allocated = false;
};

} // namespace Cogent::Physics
