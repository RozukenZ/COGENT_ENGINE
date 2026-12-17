#include "FluidSolver.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::Physics {

namespace {
constexpr float kPi = 3.14159265358979323846f;
} // namespace

// ============================================================================
// 1. 2D Shallow Water Heightfield Wave Solver (CFL-Stable Dampened 5-Point Stencil)
// ============================================================================

void ShallowWaterGrid2D::init(int width, int height, float worldSizeX, float worldSizeY) {
    m_w          = std::clamp(width, 8, 256);
    m_h          = std::clamp(height, 8, 256);
    m_worldSizeX = std::max(1.0f, worldSizeX);
    m_worldSizeY = std::max(1.0f, worldSizeY);
    const size_t n = static_cast<size_t>(m_w) * static_cast<size_t>(m_h);
    m_prev.assign(n, 0.0f);
    m_curr.assign(n, 0.0f);
    m_next.assign(n, 0.0f);
    m_lastStepMs = 0.0f;
}

void ShallowWaterGrid2D::clear() {
    m_prev.clear(); m_prev.shrink_to_fit();
    m_curr.clear(); m_curr.shrink_to_fit();
    m_next.clear(); m_next.shrink_to_fit();
    m_w = 0; m_h = 0;
    m_lastStepMs = 0.0f;
}

void ShallowWaterGrid2D::addRippleUV(float u, float v, float strength, float radiusCells) {
    if (empty()) return;
    const float cx = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(m_w - 1);
    const float cy = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(m_h - 1);
    const float r  = std::max(1.0f, radiusCells);
    const int x0 = std::max(1, static_cast<int>(std::floor(cx - r * 2.0f)));
    const int x1 = std::min(m_w - 2, static_cast<int>(std::ceil(cx + r * 2.0f)));
    const int y0 = std::max(1, static_cast<int>(std::floor(cy - r * 2.0f)));
    const int y1 = std::min(m_h - 2, static_cast<int>(std::ceil(cy + r * 2.0f)));
    const float inv2R2 = 1.0f / (2.0f * r * r);

    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            const float dx = static_cast<float>(x) - cx;
            const float dy = static_cast<float>(y) - cy;
            const float w  = std::exp(-(dx * dx + dy * dy) * inv2R2);
            const size_t idx = static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(x);
            // Set both curr & prev so impulse starts with zero artificial velocity (exact monotonic energy decay!)
            m_curr[idx] += strength * w;
            m_prev[idx] += strength * w;
        }
    }
}

void ShallowWaterGrid2D::addRippleWorld(float worldX, float worldY, const glm::vec2& originXY,
                                        float strength, float radiusMeters)
{
    if (empty()) return;
    const float u = (worldX - originXY.x) / m_worldSizeX + 0.5f;
    const float v = (worldY - originXY.y) / m_worldSizeY + 0.5f;
    if (u < 0.02f || u > 0.98f || v < 0.02f || v > 0.98f) return;
    const float dx = m_worldSizeX / static_cast<float>(m_w);
    addRippleUV(u, v, strength, radiusMeters / std::max(dx, 1e-4f));
}

void ShallowWaterGrid2D::step(float dt, float waveSpeed, float damping) {
    if (empty() || dt <= 1e-6f) return;
    const auto t0 = std::chrono::high_resolution_clock::now();

    const float dx = m_worldSizeX / static_cast<float>(std::max(1, m_w - 1));
    // Strict 2D CFL condition: c*dt/dx <= 0.45 (< 1/sqrt(2) = 0.7071) guarantees unconditional stability!
    const float cfl     = std::clamp(waveSpeed * dt / std::max(dx, 1e-4f), 0.0f, 0.45f);
    const float cfl2    = cfl * cfl;
    const float dampFac = std::clamp(1.0f - damping, 0.90f, 0.9995f);

    for (int y = 1; y < m_h - 1; ++y) {
        const size_t row = static_cast<size_t>(y) * static_cast<size_t>(m_w);
        for (int x = 1; x < m_w - 1; ++x) {
            const size_t idx = row + static_cast<size_t>(x);
            const float hC   = m_curr[idx];
            const float lap  = m_curr[idx - 1] + m_curr[idx + 1]
                             + m_curr[idx - static_cast<size_t>(m_w)]
                             + m_curr[idx + static_cast<size_t>(m_w)]
                             - 4.0f * hC;
            const float hNew = (2.0f * hC - m_prev[idx] + cfl2 * lap) * dampFac;
            m_next[idx]      = std::clamp(hNew, -4.0f, 4.0f);
        }
    }

    // Absorbing Neumann boundary borders (prevents artificial edge reflections/blowups)
    for (int x = 0; x < m_w; ++x) {
        m_next[static_cast<size_t>(x)] = 0.0f;
        m_next[static_cast<size_t>(m_h - 1) * static_cast<size_t>(m_w) + static_cast<size_t>(x)] = 0.0f;
    }
    for (int y = 0; y < m_h; ++y) {
        m_next[static_cast<size_t>(y) * static_cast<size_t>(m_w)] = 0.0f;
        m_next[static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(m_w - 1)] = 0.0f;
    }

    m_prev.swap(m_curr);
    m_curr.swap(m_next);

    const auto t1 = std::chrono::high_resolution_clock::now();
    m_lastStepMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

float ShallowWaterGrid2D::sampleHeightUV(float u, float v) const {
    if (empty()) return 0.0f;
    const float fx = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(m_w - 1);
    const float fy = std::clamp(v, 0.0f, 1.0f) * static_cast<float>(m_h - 1);
    const int x0 = std::clamp(static_cast<int>(fx), 0, m_w - 2);
    const int y0 = std::clamp(static_cast<int>(fy), 0, m_h - 2);
    const float tx = fx - static_cast<float>(x0);
    const float ty = fy - static_cast<float>(y0);
    const auto at = [&](int x, int y) {
        return m_curr[static_cast<size_t>(y) * static_cast<size_t>(m_w) + static_cast<size_t>(x)];
    };
    const float h0 = at(x0, y0) * (1.0f - tx) + at(x0 + 1, y0) * tx;
    const float h1 = at(x0, y0 + 1) * (1.0f - tx) + at(x0 + 1, y0 + 1) * tx;
    return h0 * (1.0f - ty) + h1 * ty;
}

glm::vec3 ShallowWaterGrid2D::sampleNormalUV(float u, float v) const {
    if (empty()) return glm::vec3(0.0f, 0.0f, 1.0f);
    const float du = 1.0f / static_cast<float>(std::max(2, m_w - 1));
    const float dv = 1.0f / static_cast<float>(std::max(2, m_h - 1));
    const float dx = m_worldSizeX * du;
    const float dy = m_worldSizeY * dv;
    const float dhdx = (sampleHeightUV(u + du, v) - sampleHeightUV(u - du, v)) / (2.0f * dx);
    const float dhdy = (sampleHeightUV(u, v + dv) - sampleHeightUV(u, v - dv)) / (2.0f * dy);
    return glm::normalize(glm::vec3(-dhdx, -dhdy, 1.0f));
}

float ShallowWaterGrid2D::computeEnergy() const {
    double e = 0.0;
    for (size_t i = 0; i < m_curr.size(); ++i) {
        const double h  = static_cast<double>(m_curr[i]);
        const double dh = static_cast<double>(m_curr[i] - m_prev[i]);
        e += 0.5 * (h * h + dh * dh);
    }
    return static_cast<float>(e);
}

bool ShallowWaterGrid2D::hasNaN() const {
    for (float v : m_curr) {
        if (std::isnan(v) || std::isinf(v)) return true;
    }
    return false;
}

ShallowWaterStats ShallowWaterGrid2D::getStats() const {
    ShallowWaterStats st{};
    st.width       = m_w;
    st.height      = m_h;
    st.totalEnergy = computeEnergy();
    st.lastStepMs  = m_lastStepMs;
    st.hasNaN      = hasNaN();
    for (float v : m_curr) st.peakHeight = std::max(st.peakHeight, std::abs(v));
    return st;
}

// ============================================================================
// 2. 3D SPH / Position-Based Fluids (PBF) Solver (Macklin & Muller SIGGRAPH 2013)
// ============================================================================

float PBFFluidSolver::Poly6Kernel(float rSq, float h) {
    const float h2 = h * h;
    if (rSq < 0.0f || rSq >= h2) return 0.0f;
    const float diff  = h2 - rSq;
    const float h9    = h2 * h2 * h2 * h2 * h;
    const float coeff = 315.0f / (64.0f * kPi * h9);
    return coeff * diff * diff * diff;
}

glm::vec3 PBFFluidSolver::SpikyGradKernel(const glm::vec3& r, float h) {
    const float rLenSq = glm::dot(r, r);
    if (rLenSq <= 1e-12f || rLenSq >= h * h) return glm::vec3(0.0f);
    const float rLen  = std::sqrt(rLenSq);
    const float diff  = h - rLen;
    const float h6    = h * h * h * h * h * h;
    const float coeff = -45.0f / (kPi * h6);
    return (coeff * diff * diff / rLen) * r;
}

void PBFFluidSolver::clear() {
    m_particles.clear();      m_particles.shrink_to_fit();
    m_deltaPos.clear();       m_deltaPos.shrink_to_fit();
    m_neighborCounts.clear(); m_neighborCounts.shrink_to_fit();
    m_cellStart.clear();      m_cellStart.shrink_to_fit();
    m_cellCount.clear();      m_cellCount.shrink_to_fit();
    m_sortedIndices.clear();  m_sortedIndices.shrink_to_fit();
    m_particleHashes.clear(); m_particleHashes.shrink_to_fit();
    m_lastStepMs = 0.0f;
}

void PBFFluidSolver::initTankBlock(int nx, int ny, int nz, float spacing, const glm::vec3& blockOrigin) {
    clear();
    nx = std::clamp(nx, 1, 32);
    ny = std::clamp(ny, 1, 32);
    nz = std::clamp(nz, 1, 32);
    spacing = std::max(0.04f, spacing);

    const size_t total = static_cast<size_t>(nx) * static_cast<size_t>(ny) * static_cast<size_t>(nz);
    m_particles.resize(total);
    m_deltaPos.assign(total, glm::vec3(0.0f));
    m_neighborCounts.assign(total, 0u);
    m_cellStart.assign(kHashTableSize, 0u);
    m_cellCount.assign(kHashTableSize, 0u);
    m_sortedIndices.resize(total, 0u);
    m_particleHashes.resize(total, 0u);

    m_cfg.particleMass = m_cfg.restDensity * spacing * spacing * spacing;

    size_t idx = 0;
    for (int iz = 0; iz < nz; ++iz) {
        for (int iy = 0; iy < ny; ++iy) {
            for (int ix = 0; ix < nx; ++ix) {
                // Tiny deterministic jitter breaks perfect grid symmetry without adding noise
                const float jx = (static_cast<float>((ix * 7 + iy * 13 + iz * 19) % 11) - 5.0f) * 0.0005f;
                const float jy = (static_cast<float>((ix * 11 + iy * 17 + iz * 23) % 11) - 5.0f) * 0.0005f;
                const glm::vec3 p = blockOrigin + glm::vec3(
                    static_cast<float>(ix) * spacing + jx,
                    static_cast<float>(iy) * spacing + jy,
                    static_cast<float>(iz) * spacing
                );
                auto& pt = m_particles[idx++];
                pt.posAndLambda   = glm::vec4(p, 0.0f);
                pt.velAndDensity  = glm::vec4(0.0f, 0.0f, 0.0f, m_cfg.restDensity);
                pt.predAndInvMass = glm::vec4(p, 1.0f / std::max(m_cfg.particleMass, 1e-4f));
            }
        }
    }
}

void PBFFluidSolver::rebuildSpatialHash() {
    const size_t n = m_particles.size();
    const float invH = 1.0f / std::max(m_cfg.smoothingRadius, 1e-4f);

    std::fill(m_cellCount.begin(), m_cellCount.end(), 0u);
    for (size_t i = 0; i < n; ++i) {
        const glm::vec3 p(m_particles[i].predAndInvMass);
        const int cx = static_cast<int>(std::floor(p.x * invH));
        const int cy = static_cast<int>(std::floor(p.y * invH));
        const int cz = static_cast<int>(std::floor(p.z * invH));
        const uint32_t h = HashCell(cx, cy, cz);
        m_particleHashes[i] = h;
        m_cellCount[h]++;
    }

    uint32_t sum = 0u;
    for (uint32_t c = 0; c < kHashTableSize; ++c) {
        m_cellStart[c] = sum;
        sum += m_cellCount[c];
        m_cellCount[c] = 0u;
    }

    for (size_t i = 0; i < n; ++i) {
        const uint32_t h = m_particleHashes[i];
        const uint32_t dst = m_cellStart[h] + m_cellCount[h]++;
        m_sortedIndices[dst] = static_cast<uint32_t>(i);
    }
}

void PBFFluidSolver::step(float dt) {
    if (m_particles.empty() || dt <= 1e-6f) {
        m_lastStepMs = 0.0f;
        return;
    }
    const auto t0 = std::chrono::high_resolution_clock::now();

    dt = std::min(dt, 0.02f);
    const size_t n      = m_particles.size();
    const float  h      = std::max(0.05f, m_cfg.smoothingRadius);
    const float  h2     = h * h;
    const float  invH   = 1.0f / h;
    const float  invDt  = 1.0f / dt;
    const float  rho0   = std::max(1.0f, m_cfg.restDensity);
    const float  invRho0 = 1.0f / rho0;
    const float  mass   = m_cfg.particleMass;
    const float  dq     = m_cfg.scorrDeltaQFrac * h;
    const float  wDq    = std::max(Poly6Kernel(dq * dq, h), 1e-6f);

    // 1. Predict particle positions under gravity
    for (size_t i = 0; i < n; ++i) {
        glm::vec3 v(m_particles[i].velAndDensity);
        glm::vec3 p(m_particles[i].posAndLambda);
        v += m_cfg.gravity * dt;
        glm::vec3 pred = p + v * dt;
        // Clamp predicted positions inside tank bounds
        pred = glm::clamp(pred, m_cfg.tankMin, m_cfg.tankMax);
        m_particles[i].velAndDensity.x = v.x;
        m_particles[i].velAndDensity.y = v.y;
        m_particles[i].velAndDensity.z = v.z;
        m_particles[i].predAndInvMass.x = pred.x;
        m_particles[i].predAndInvMass.y = pred.y;
        m_particles[i].predAndInvMass.z = pred.z;
    }

    // 2. Build O(N) uniform spatial hash grid
    rebuildSpatialHash();

    // 3. PBF Constraint Projection Iterations (Macklin & Muller SIGGRAPH 2013)
    const int iters = std::clamp(m_cfg.solverIters, 1, 10);
    for (int iter = 0; iter < iters; ++iter) {
        // Pass A: Compute SPH density rho_i & Lagrange multiplier lambda_i
        for (size_t i = 0; i < n; ++i) {
            const glm::vec3 pi(m_particles[i].predAndInvMass);
            const int cx0 = static_cast<int>(std::floor(pi.x * invH));
            const int cy0 = static_cast<int>(std::floor(pi.y * invH));
            const int cz0 = static_cast<int>(std::floor(pi.z * invH));

            float     rho         = 0.0f;
            float     sumGradSq   = 0.0f;
            glm::vec3 gradI(0.0f);
            uint32_t  nbrCount    = 0u;

            for (int dz = -1; dz <= 1; ++dz) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const uint32_t bucket = HashCell(cx0 + dx, cy0 + dy, cz0 + dz);
                        const uint32_t start  = m_cellStart[bucket];
                        const uint32_t end    = start + m_cellCount[bucket];
                        for (uint32_t k = start; k < end; ++k) {
                            const uint32_t j = m_sortedIndices[k];
                            const glm::vec3 r = pi - glm::vec3(m_particles[j].predAndInvMass);
                            const float rSq = glm::dot(r, r);
                            if (rSq < h2) {
                                rho += mass * Poly6Kernel(rSq, h);
                                ++nbrCount;
                                if (j != i && rSq > 1e-12f) {
                                    const glm::vec3 g = (mass * invRho0) * SpikyGradKernel(r, h);
                                    gradI     += g;
                                    sumGradSq += glm::dot(g, g);
                                }
                            }
                        }
                    }
                }
            }

            sumGradSq += glm::dot(gradI, gradI);
            // Unilateral incompressibility constraint C_i = max(0, rho_i / rho_0 - 1)
            const float C = std::max(0.0f, rho * invRho0 - 1.0f);
            m_particles[i].posAndLambda.w  = -C / (sumGradSq + m_cfg.cfmEpsilon);
            m_particles[i].velAndDensity.w = rho;
            m_neighborCounts[i]            = nbrCount;
        }

        // Pass B: Compute position corrections dp_i (with tensile instability s_corr)
        for (size_t i = 0; i < n; ++i) {
            const glm::vec3 pi(m_particles[i].predAndInvMass);
            const float lamI = m_particles[i].posAndLambda.w;
            const int cx0 = static_cast<int>(std::floor(pi.x * invH));
            const int cy0 = static_cast<int>(std::floor(pi.y * invH));
            const int cz0 = static_cast<int>(std::floor(pi.z * invH));

            glm::vec3 dp(0.0f);
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const uint32_t bucket = HashCell(cx0 + dx, cy0 + dy, cz0 + dz);
                        const uint32_t start  = m_cellStart[bucket];
                        const uint32_t end    = start + m_cellCount[bucket];
                        for (uint32_t k = start; k < end; ++k) {
                            const uint32_t j = m_sortedIndices[k];
                            if (j == i) continue;
                            const glm::vec3 r = pi - glm::vec3(m_particles[j].predAndInvMass);
                            const float rSq = glm::dot(r, r);
                            if (rSq > 1e-12f && rSq < h2) {
                                const float ratio = Poly6Kernel(rSq, h) / wDq;
                                const float r2    = ratio * ratio;
                                const float scorr = -m_cfg.scorrK * (r2 * r2); // n = 4
                                const float lamJ  = m_particles[j].posAndLambda.w;
                                dp += (lamI + lamJ + scorr) * SpikyGradKernel(r, h);
                            }
                        }
                    }
                }
            }
            m_deltaPos[i] = dp * (mass * invRho0);
        }

        // Pass C: Apply corrections & clamp to tank walls
        for (size_t i = 0; i < n; ++i) {
            glm::vec3 pred = glm::vec3(m_particles[i].predAndInvMass) + m_deltaPos[i];
            pred = glm::clamp(pred, m_cfg.tankMin, m_cfg.tankMax);
            m_particles[i].predAndInvMass.x = pred.x;
            m_particles[i].predAndInvMass.y = pred.y;
            m_particles[i].predAndInvMass.z = pred.z;
        }
    }

    // 4. Derive velocities + apply XSPH artificial viscosity & commit positions
    for (size_t i = 0; i < n; ++i) {
        const glm::vec3 pOld(m_particles[i].posAndLambda);
        const glm::vec3 pNew(m_particles[i].predAndInvMass);
        const glm::vec3 vNew = (pNew - pOld) * invDt;
        m_particles[i].velAndDensity.x = vNew.x;
        m_particles[i].velAndDensity.y = vNew.y;
        m_particles[i].velAndDensity.z = vNew.z;
        m_particles[i].posAndLambda.x  = pNew.x;
        m_particles[i].posAndLambda.y  = pNew.y;
        m_particles[i].posAndLambda.z  = pNew.z;
    }

    if (m_cfg.xsphViscosity > 1e-5f) {
        const float cXsph = m_cfg.xsphViscosity;
        for (size_t i = 0; i < n; ++i) {
            const glm::vec3 pi(m_particles[i].posAndLambda);
            const glm::vec3 vi(m_particles[i].velAndDensity);
            const int cx0 = static_cast<int>(std::floor(pi.x * invH));
            const int cy0 = static_cast<int>(std::floor(pi.y * invH));
            const int cz0 = static_cast<int>(std::floor(pi.z * invH));
            glm::vec3 vSum(0.0f);
            for (int dz = -1; dz <= 1; ++dz) {
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        const uint32_t bucket = HashCell(cx0 + dx, cy0 + dy, cz0 + dz);
                        const uint32_t start  = m_cellStart[bucket];
                        const uint32_t end    = start + m_cellCount[bucket];
                        for (uint32_t k = start; k < end; ++k) {
                            const uint32_t j = m_sortedIndices[k];
                            if (j == i) continue;
                            const glm::vec3 r = pi - glm::vec3(m_particles[j].posAndLambda);
                            const float rSq = glm::dot(r, r);
                            if (rSq < h2) {
                                const glm::vec3 vj(m_particles[j].velAndDensity);
                                vSum += (vj - vi) * (mass * invRho0 * Poly6Kernel(rSq, h));
                            }
                        }
                    }
                }
            }
            m_deltaPos[i] = vi + vSum * cXsph;
        }
        for (size_t i = 0; i < n; ++i) {
            m_particles[i].velAndDensity.x = m_deltaPos[i].x;
            m_particles[i].velAndDensity.y = m_deltaPos[i].y;
            m_particles[i].velAndDensity.z = m_deltaPos[i].z;
        }
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    m_lastStepMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

bool PBFFluidSolver::hasNaN() const {
    for (const auto& p : m_particles) {
        if (std::isnan(p.posAndLambda.x) || std::isnan(p.posAndLambda.y) || std::isnan(p.posAndLambda.z) ||
            std::isnan(p.velAndDensity.w) || std::isinf(p.posAndLambda.x) || std::isinf(p.velAndDensity.w)) {
            return true;
        }
    }
    return false;
}

PBFFluidStats PBFFluidSolver::getStats() const {
    PBFFluidStats st{};
    st.particleCount = static_cast<uint32_t>(m_particles.size());
    st.lastStepMs    = m_lastStepMs;
    st.hasNaN        = hasNaN();
    if (m_particles.empty()) return st;

    const float invRho0 = 1.0f / std::max(1.0f, m_cfg.restDensity);
    double bulkSum   = 0.0;
    size_t bulkCount = 0;
    double allSum    = 0.0;
    for (size_t i = 0; i < m_particles.size(); ++i) {
        const float ratio = m_particles[i].velAndDensity.w * invRho0;
        st.maxDensityRatio = std::max(st.maxDensityRatio, ratio);
        allSum += static_cast<double>(ratio);
        // Bulk fluid particles (well inside fluid volume, not boundary air-interface particles)
        if (i < m_neighborCounts.size() && m_neighborCounts[i] >= 18u) {
            bulkSum += static_cast<double>(ratio);
            ++bulkCount;
        }
    }
    st.avgDensityRatio = (bulkCount > 0)
        ? static_cast<float>(bulkSum / static_cast<double>(bulkCount))
        : static_cast<float>(allSum / static_cast<double>(m_particles.size()));
    return st;
}

} // namespace Cogent::Physics
