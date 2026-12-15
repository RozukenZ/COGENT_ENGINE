#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "MarchingCubes.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::Geometry {

namespace {

#include "MarchingCubesTables.inl"

// Corner offsets matching MarchingCubesTables.inl (Z-up right-handed unit cube)
constexpr int kCornerDX[8] = { 0, 1, 1, 0, 0, 1, 1, 0 };
constexpr int kCornerDY[8] = { 0, 0, 1, 1, 0, 0, 1, 1 };
constexpr int kCornerDZ[8] = { 0, 0, 0, 0, 1, 1, 1, 1 };

// 12 edges -> corner index pairs (a, b)
constexpr int kEdgeCorners[12][2] = {
    {0, 1}, {1, 2}, {2, 3}, {3, 0},
    {4, 5}, {5, 6}, {6, 7}, {7, 4},
    {0, 4}, {1, 5}, {2, 6}, {3, 7}
};

// Map local cube edge e in [0..11] to canonical shared grid edge (dx, dy, dz, axis: 0=X, 1=Y, 2=Z)
constexpr int kEdgeGridMap[12][4] = {
    {0, 0, 0, 0}, // 0:  (0,0,0)-(1,0,0) X
    {1, 0, 0, 1}, // 1:  (1,0,0)-(1,1,0) Y
    {0, 1, 0, 0}, // 2:  (0,1,0)-(1,1,0) X
    {0, 0, 0, 1}, // 3:  (0,0,0)-(0,1,0) Y
    {0, 0, 1, 0}, // 4:  (0,0,1)-(1,0,1) X
    {1, 0, 1, 1}, // 5:  (1,0,1)-(1,1,1) Y
    {0, 1, 1, 0}, // 6:  (0,1,1)-(1,1,1) X
    {0, 0, 1, 1}, // 7:  (0,0,1)-(0,1,1) Y
    {0, 0, 0, 2}, // 8:  (0,0,0)-(0,0,1) Z
    {1, 0, 0, 2}, // 9:  (1,0,0)-(1,0,1) Z
    {1, 1, 0, 2}, // 10: (1,1,0)-(1,1,1) Z
    {0, 1, 0, 2}  // 11: (0,1,0)-(0,1,1) Z
};

// Fast deterministic 3D value noise & fBm for organic caves, overhangs & asteroids
inline float Hash3D(int ix, int iy, int iz, uint32_t seed) {
    uint32_t h = static_cast<uint32_t>(ix) * 374761393u
               + static_cast<uint32_t>(iy) * 668265263u
               + static_cast<uint32_t>(iz) * 2147483647u
               + seed * 1442695041u;
    h = (h ^ (h >> 13u)) * 1274126177u;
    h ^= (h >> 16u);
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

inline float SmoothFade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

inline float ValueNoise3D(const glm::vec3& p, uint32_t seed) {
    const int ix = static_cast<int>(std::floor(p.x));
    const int iy = static_cast<int>(std::floor(p.y));
    const int iz = static_cast<int>(std::floor(p.z));
    const float fx = SmoothFade(p.x - static_cast<float>(ix));
    const float fy = SmoothFade(p.y - static_cast<float>(iy));
    const float fz = SmoothFade(p.z - static_cast<float>(iz));

    auto h = [&](int dx, int dy, int dz) { return Hash3D(ix + dx, iy + dy, iz + dz, seed); };
    const float c000 = h(0, 0, 0), c100 = h(1, 0, 0);
    const float c010 = h(0, 1, 0), c110 = h(1, 1, 0);
    const float c001 = h(0, 0, 1), c101 = h(1, 0, 1);
    const float c011 = h(0, 1, 1), c111 = h(1, 1, 1);

    const float x00 = c000 + (c100 - c000) * fx;
    const float x10 = c010 + (c110 - c010) * fx;
    const float x01 = c001 + (c101 - c001) * fx;
    const float x11 = c011 + (c111 - c011) * fx;

    const float y0 = x00 + (x10 - x00) * fy;
    const float y1 = x01 + (x11 - x01) * fy;
    return (y0 + (y1 - y0) * fz) * 2.0f - 1.0f; // [-1, 1]
}

inline float Fbm3D(const glm::vec3& p, uint32_t seed, int octaves = 3) {
    float sum = 0.0f;
    float amp = 0.55f;
    float freq = 1.0f;
    for (int o = 0; o < octaves; ++o) {
        sum += amp * ValueNoise3D(p * freq, seed + static_cast<uint32_t>(o) * 97u);
        freq *= 2.03f;
        amp  *= 0.50f;
    }
    return sum;
}

inline glm::vec3 GeologicalColor(const glm::vec3& pos, const glm::vec3& n) {
    // Stratified geological rock tinting + mossy cliff top + shadowed cavern ceiling
    const float strata = 0.5f + 0.5f * std::sin(pos.z * 1.65f + pos.x * 0.25f);
    const glm::vec3 slateRock(0.32f, 0.34f, 0.38f);
    const glm::vec3 warmSand(0.54f, 0.48f, 0.40f);
    const glm::vec3 mossTop(0.28f, 0.46f, 0.24f);
    const glm::vec3 cavernCeiling(0.22f, 0.23f, 0.28f);

    glm::vec3 col = glm::mix(slateRock, warmSand, strata * 0.65f);
    if (n.z > 0.50f) {
        const float t = std::clamp((n.z - 0.50f) * 2.0f, 0.0f, 1.0f);
        col = glm::mix(col, mossTop, t * 0.72f);
    } else if (n.z < -0.20f) {
        const float t = std::clamp((-n.z - 0.20f) * 1.4f, 0.0f, 1.0f);
        col = glm::mix(col, cavernCeiling, t * 0.65f);
    }
    return col;
}

} // namespace

uint16_t MarchingCubesGenerator::GetEdgeMask(uint8_t cubeIndex) {
    return kEdgeTable[cubeIndex];
}

const int8_t* MarchingCubesGenerator::GetTriRow(uint8_t cubeIndex) {
    return kTriTable[cubeIndex];
}

glm::vec3 MarchingCubesGenerator::InterpolateEdge(
    const glm::vec3& p1,
    const glm::vec3& p2,
    float v1,
    float v2,
    float isoLevel)
{
    const float denom = v2 - v1;
    if (std::abs(denom) < 1e-7f) {
        return 0.5f * (p1 + p2);
    }
    const float t = std::clamp((isoLevel - v1) / denom, 0.0f, 1.0f);
    return p1 + t * (p2 - p1);
}

glm::vec3 MarchingCubesGenerator::ComputeGradientNormal(
    const std::function<float(const glm::vec3&)>& densityFn,
    const glm::vec3& p,
    float eps)
{
    const float e = std::max(1e-4f, eps);
    const float gx = densityFn(p + glm::vec3(e, 0.0f, 0.0f)) - densityFn(p - glm::vec3(e, 0.0f, 0.0f));
    const float gy = densityFn(p + glm::vec3(0.0f, e, 0.0f)) - densityFn(p - glm::vec3(0.0f, e, 0.0f));
    const float gz = densityFn(p + glm::vec3(0.0f, 0.0f, e)) - densityFn(p - glm::vec3(0.0f, 0.0f, e));
    const glm::vec3 g(gx, gy, gz);
    const float len = glm::length(g);
    if (len < 1e-7f || !std::isfinite(len)) {
        return glm::vec3(0.0f, 0.0f, 1.0f);
    }
    // Outward normal points from solid (density > iso) toward air (density < iso): n = -grad(f) / ||grad(f)||
    return -g / len;
}

float MarchingCubesGenerator::EvaluatePresetDensity(
    const glm::vec3& localPos,
    const MarchingCubesConfig& cfg)
{
    const float halfS = std::max(2.0f, cfg.worldSize * 0.5f);
    const float freq  = std::max(0.02f, cfg.noiseFreq);

    if (cfg.preset == VoxelCavePreset::AnalyticSphere) {
        const float radius = halfS * 0.60f;
        return radius - glm::length(localPos);
    }

    if (cfg.preset == VoxelCavePreset::FloatingAsteroid) {
        // Volumetric sculpted rocky asteroid with carved hollow skylight tunnel
        const float baseR = halfS * 0.58f;
        const float warp  = Fbm3D(localPos * freq, cfg.seed, 3) * (halfS * 0.24f * cfg.overhangStrength);
        float d = (baseR + warp) - glm::length(localPos);

        // Carve diagonal tunnel through the asteroid core
        const glm::vec3 axis = glm::normalize(glm::vec3(0.85f, 0.45f, 0.25f));
        const glm::vec3 proj = axis * glm::dot(localPos, axis);
        const float distToTunnel = glm::length(localPos - proj);
        const float tunnel = cfg.caveTunnelRadius * 0.65f - distToTunnel;
        d = std::min(d, -tunnel);
        return d;
    }

    if (cfg.preset == VoxelCavePreset::OverhangCliffArch) {
        // Natural rocky cliff with dramatic overhanging arch bridge (impossible in 2D heightmap!)
        // Ground shelf + sculpted cliff dome + carved under-arch opening along X
        const float boxFade = std::min({
            halfS * 0.88f - std::abs(localPos.x),
            halfS * 0.88f - std::abs(localPos.y),
            halfS * 0.85f - std::abs(localPos.z)
        });
        const float noise = Fbm3D(localPos * freq, cfg.seed, 3) * (2.6f * cfg.overhangStrength);
        // Solid mountain arch mass
        float mountain = (halfS * 0.35f - localPos.z) + noise
                       + 3.5f * std::exp(-(localPos.y * localPos.y) / (halfS * halfS * 0.22f));
        // Carve huge arched hollow underneath along Y so camera can fly underneath the overhang!
        const float archCenterZ = -halfS * 0.15f;
        const float archDist = std::sqrt(localPos.x * localPos.x * 0.55f +
                                         (localPos.z - archCenterZ) * (localPos.z - archCenterZ));
        const float carveArch = (cfg.caveTunnelRadius * 1.15f) - archDist;
        float d = std::min(mountain, -carveArch);
        // Keep flat walkable floor underneath the arch
        const float floorSlab = (-halfS * 0.58f - localPos.z) + 0.4f * noise;
        d = std::max(d, floorSlab);
        return std::min(d, boxFade);
    }

    // Default: SubterraneanCave — solid rock massif with winding walkable tunnel & central cavern dome!
    const float outerRadius = halfS * 0.82f;
    const float rockNoise   = Fbm3D(localPos * freq, cfg.seed, 3) * (2.2f * cfg.overhangStrength);
    // Rounded rock hill exterior
    const glm::vec3 scaledP(localPos.x * 0.92f, localPos.y * 0.92f, localPos.z * 1.12f);
    float rockMass = (outerRadius - glm::length(scaledP)) + rockNoise;

    // Winding cave tunnel curving along X axis through the rock massif (open entrance on both ends!)
    const float pathY = std::sin(localPos.x * 0.26f) * (halfS * 0.26f);
    const float pathZ = -halfS * 0.10f + std::cos(localPos.x * 0.20f) * (halfS * 0.14f);
    const float tunnelDist = std::hypot(localPos.y - pathY, localPos.z - pathZ);
    const float tunnelCarve = cfg.caveTunnelRadius - tunnelDist + 0.55f * rockNoise;

    // Central underground cavern chamber
    const float chamberDist = glm::length(localPos - glm::vec3(0.0f, 0.0f, -halfS * 0.08f));
    const float chamberCarve = (cfg.caveTunnelRadius * 1.35f) - chamberDist;

    // Secondary cross-tunnel along Y
    const float crossDist = std::hypot(localPos.x, localPos.z - (-halfS * 0.10f));
    const float crossCarve = (cfg.caveTunnelRadius * 0.85f) - crossDist;

    const float totalCarve = std::max({ tunnelCarve, chamberCarve, crossCarve });
    float density = std::min(rockMass, -totalCarve);

    // Flatten the very bottom slightly into a walkable cavern floor
    const float floorPlane = (-halfS * 0.56f - localPos.z);
    if (localPos.z < -halfS * 0.42f) {
        density = std::max(density, std::min(rockMass + 1.5f, floorPlane));
    }

    // Smooth boundary closure inside bounding box (except where tunnels intentionally open!)
    const float boxMargin = std::min({
        halfS * 0.94f - std::abs(localPos.x),
        halfS * 0.94f - std::abs(localPos.y),
        halfS * 0.94f - std::abs(localPos.z)
    });
    return std::min(density, boxMargin);
}

MarchingCubesOutput MarchingCubesGenerator::ExtractScalarField(
    int resolution,
    const glm::vec3& boundsMin,
    const glm::vec3& boundsMax,
    float isoLevel,
    const std::function<float(const glm::vec3&)>& densityFn,
    bool colorByGeology)
{
    auto t0 = std::chrono::steady_clock::now();

    MarchingCubesOutput out{};
    const int N  = std::clamp(resolution, 4, 96);
    const int N1 = N + 1;
    const size_t gridCount = static_cast<size_t>(N1) * static_cast<size_t>(N1) * static_cast<size_t>(N1);

    const glm::vec3 extent = boundsMax - boundsMin;
    const glm::vec3 step   = extent / static_cast<float>(N);
    const float uvScale    = 0.25f;

    auto gIdx = [N1](int x, int y, int z) -> size_t {
        return (static_cast<size_t>(z) * static_cast<size_t>(N1) + static_cast<size_t>(y)) * static_cast<size_t>(N1)
             + static_cast<size_t>(x);
    };

    // 1. Sample 3D scalar field on all (N+1)^3 grid vertices
    std::vector<float> field(gridCount, 0.0f);
    for (int z = 0; z <= N; ++z) {
        const float wz = boundsMin.z + static_cast<float>(z) * step.z;
        for (int y = 0; y <= N; ++y) {
            const float wy = boundsMin.y + static_cast<float>(y) * step.y;
            for (int x = 0; x <= N; ++x) {
                const float wx = boundsMin.x + static_cast<float>(x) * step.x;
                float val = densityFn(glm::vec3(wx, wy, wz));
                if (!std::isfinite(val)) val = isoLevel - 1.0f;
                // Tiny uniform epsilon nudge prevents exact-corner zero-area degenerate triangles
                if (std::abs(val - isoLevel) < 1e-6f) {
                    val = isoLevel + 1e-5f;
                }
                field[gIdx(x, y, z)] = val;
            }
        }
    }

    // 2. Precompute smooth central-difference gradients on grid vertices: n = -grad(f) / ||grad(f)||
    auto sampleGrad = [&](int x, int y, int z) -> glm::vec3 {
        const int xm = std::max(0, x - 1), xp = std::min(N, x + 1);
        const int ym = std::max(0, y - 1), yp = std::min(N, y + 1);
        const int zm = std::max(0, z - 1), zp = std::min(N, z + 1);
        const float dx = static_cast<float>(xp - xm) * step.x;
        const float dy = static_cast<float>(yp - ym) * step.y;
        const float dz = static_cast<float>(zp - zm) * step.z;
        const float gx = (field[gIdx(xp, y, z)] - field[gIdx(xm, y, z)]) / std::max(1e-6f, dx);
        const float gy = (field[gIdx(x, yp, z)] - field[gIdx(x, ym, z)]) / std::max(1e-6f, dy);
        const float gz = (field[gIdx(x, y, zp)] - field[gIdx(x, y, zm)]) / std::max(1e-6f, dz);
        return glm::vec3(-gx, -gy, -gz);
    };

    // 3. Flat O(1) shared-edge vertex welding cache: 3 edges per grid node (X, Y, Z axes)
    std::vector<int32_t> edgeVertCache(gridCount * 3u, -1);
    auto eCacheIdx = [&](int gx, int gy, int gz, int axis) -> size_t {
        return gIdx(gx, gy, gz) * 3u + static_cast<size_t>(axis);
    };

    out.vertices.reserve(static_cast<size_t>(N * N) * 6u);
    out.indices.reserve(static_cast<size_t>(N * N) * 18u);

    uint32_t activeCells = 0;

    // 4. March all N^3 voxel cubes
    for (int z = 0; z < N; ++z) {
        for (int y = 0; y < N; ++y) {
            for (int x = 0; x < N; ++x) {
                float cornerVal[8];
                uint8_t cubeIndex = 0;
                for (int c = 0; c < 8; ++c) {
                    const float v = field[gIdx(x + kCornerDX[c], y + kCornerDY[c], z + kCornerDZ[c])];
                    cornerVal[c] = v;
                    if (v > isoLevel) {
                        cubeIndex |= static_cast<uint8_t>(1u << c);
                    }
                }

                const uint16_t edgeMask = kEdgeTable[cubeIndex];
                if (edgeMask == 0u) continue;
                ++activeCells;

                uint32_t edgeVerts[12];
                for (int e = 0; e < 12; ++e) {
                    if ((edgeMask & (1u << e)) == 0u) continue;

                    const int gx   = x + kEdgeGridMap[e][0];
                    const int gy   = y + kEdgeGridMap[e][1];
                    const int gz   = z + kEdgeGridMap[e][2];
                    const int axis = kEdgeGridMap[e][3];
                    const size_t key = eCacheIdx(gx, gy, gz, axis);

                    if (edgeVertCache[key] >= 0) {
                        edgeVerts[e] = static_cast<uint32_t>(edgeVertCache[key]);
                    } else {
                        const int c0 = kEdgeCorners[e][0];
                        const int c1 = kEdgeCorners[e][1];
                        const int x0 = x + kCornerDX[c0], y0 = y + kCornerDY[c0], z0 = z + kCornerDZ[c0];
                        const int x1 = x + kCornerDX[c1], y1 = y + kCornerDY[c1], z1 = z + kCornerDZ[c1];

                        const glm::vec3 p0(
                            boundsMin.x + static_cast<float>(x0) * step.x,
                            boundsMin.y + static_cast<float>(y0) * step.y,
                            boundsMin.z + static_cast<float>(z0) * step.z);
                        const glm::vec3 p1(
                            boundsMin.x + static_cast<float>(x1) * step.x,
                            boundsMin.y + static_cast<float>(y1) * step.y,
                            boundsMin.z + static_cast<float>(z1) * step.z);

                        const float v0 = cornerVal[c0];
                        const float v1 = cornerVal[c1];
                        const float denom = v1 - v0;
                        const float t = (std::abs(denom) > 1e-7f)
                            ? std::clamp((isoLevel - v0) / denom, 0.0f, 1.0f)
                            : 0.5f;

                        const glm::vec3 pos = p0 + t * (p1 - p0);
                        glm::vec3 n = glm::mix(sampleGrad(x0, y0, z0), sampleGrad(x1, y1, z1), t);
                        const float nLen = glm::length(n);
                        n = (nLen > 1e-7f && std::isfinite(nLen)) ? (n / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);

                        Vertex v{};
                        v.pos    = pos;
                        v.normal = n;
                        v.color  = colorByGeology ? GeologicalColor(pos, n) : glm::vec3(0.75f, 0.78f, 0.82f);
                        // Triplanar-friendly planar UV projection based on dominant normal axis
                        const glm::vec3 an = glm::abs(n);
                        if (an.z >= an.x && an.z >= an.y)      v.texCoord = glm::vec2(pos.x, pos.y) * uvScale;
                        else if (an.x >= an.y && an.x >= an.z) v.texCoord = glm::vec2(pos.y, pos.z) * uvScale;
                        else                                   v.texCoord = glm::vec2(pos.x, pos.z) * uvScale;

                        const uint32_t newIdx = static_cast<uint32_t>(out.vertices.size());
                        out.vertices.push_back(v);
                        edgeVertCache[key] = static_cast<int32_t>(newIdx);
                        edgeVerts[e] = newIdx;
                    }
                }

                const int8_t* triRow = kTriTable[cubeIndex];
                for (int tIdx = 0; tIdx < 15 && triRow[tIdx] != -1; tIdx += 3) {
                    const uint32_t i0 = edgeVerts[triRow[tIdx + 0]];
                    const uint32_t i1 = edgeVerts[triRow[tIdx + 1]];
                    const uint32_t i2 = edgeVerts[triRow[tIdx + 2]];
                    if (i0 == i1 || i1 == i2 || i2 == i0) continue;

                    const glm::vec3& a = out.vertices[i0].pos;
                    const glm::vec3& b = out.vertices[i1].pos;
                    const glm::vec3& c = out.vertices[i2].pos;
                    if (glm::length(glm::cross(b - a, c - a)) < 1e-7f) continue;

                    out.indices.push_back(i0);
                    out.indices.push_back(i1);
                    out.indices.push_back(i2);
                }
            }
        }
    }

    // 5. Verify 0 NaN & 0 degenerate triangles
    uint32_t nanCount = 0;
    uint32_t degCount = 0;
    for (const auto& v : out.vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z) ||
            !std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z))
        {
            ++nanCount;
        }
    }
    for (size_t i = 0; i + 2 < out.indices.size(); i += 3) {
        const glm::vec3& a = out.vertices[out.indices[i + 0]].pos;
        const glm::vec3& b = out.vertices[out.indices[i + 1]].pos;
        const glm::vec3& c = out.vertices[out.indices[i + 2]].pos;
        if (glm::length(glm::cross(b - a, c - a)) < 1e-7f) {
            ++degCount;
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    out.stats.resolution      = N;
    out.stats.activeCells     = activeCells;
    out.stats.vertexCount     = static_cast<uint32_t>(out.vertices.size());
    out.stats.triangleCount   = static_cast<uint32_t>(out.indices.size() / 3u);
    out.stats.nanCount        = nanCount;
    out.stats.degenerateCount = degCount;
    out.stats.extractTimeMs   = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return out;
}

MarchingCubesOutput MarchingCubesGenerator::GeneratePreset(const MarchingCubesConfig& cfg) {
    const float halfS = std::max(2.0f, cfg.worldSize * 0.5f);
    const glm::vec3 bMin(-halfS, -halfS, -halfS);
    const glm::vec3 bMax( halfS,  halfS,  halfS);

    auto out = ExtractScalarField(
        cfg.resolution,
        bMin,
        bMax,
        cfg.isoLevel,
        [&cfg](const glm::vec3& localP) { return EvaluatePresetDensity(localP, cfg); },
        true
    );

    // Offset extracted vertices into world coordinates centered around cfg.origin
    for (auto& v : out.vertices) {
        v.pos += cfg.origin;
    }

    if (cfg.preset == VoxelCavePreset::AnalyticSphere) {
        const float targetR = halfS * 0.60f;
        float maxErr = 0.0f;
        for (const auto& v : out.vertices) {
            const float r = glm::length(v.pos - cfg.origin);
            maxErr = std::max(maxErr, std::abs(r - targetR));
        }
        out.stats.maxSphereRadiusErr = maxErr;
    }

    out.stats.hasActiveCave = m_stats.hasActiveCave;
    m_stats = out.stats;
    return out;
}

} // namespace Cogent::Geometry
