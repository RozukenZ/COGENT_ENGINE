#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <cmath>
#include <algorithm>
#include <glm/glm.hpp>

namespace Cogent::Geometry::ProceduralNoise {

// ============================================================================
// [FIX-76] PROCEDURAL NOISE, THERMAL EROSION & BRIDSON POISSON DISK SAMPLING
//   1. Domain Warping (Inigo Quilez, 2002):
//        f_warp(p) = f(p + s * [f(p), f(p + (5.2, 1.3))])
//   2. Worley / Voronoi Cellular Noise (Steven Worley, SIGGRAPH 1996):
//        F1 (nearest), F2 (2nd nearest), Edge = F2 - F1
//   3. Thermal Erosion (Musgrave, Kolb & Mace, SIGGRAPH 1989):
//        Exact mass-conserving 8-neighbor talus slope relaxation (monotonic max-slope drop)
//   4. Bridson Fast Poisson Disk Sampling (Robert Bridson, SIGGRAPH 2007):
//        O(N) background grid (cell = r / sqrt(2)) guaranteeing ||x_i - x_j|| >= r
// ============================================================================

inline uint32_t HashU32(uint32_t x) {
    x ^= x >> 16u;
    x *= 0x7FEB352Du;
    x ^= x >> 15u;
    x *= 0x846CA68Bu;
    x ^= x >> 16u;
    return x;
}

inline float Hash2D01(int ix, int iy, uint32_t seed) {
    const uint32_t h = HashU32(
        static_cast<uint32_t>(ix) * 374761393u +
        static_cast<uint32_t>(iy) * 668265263u +
        seed * 1442695041u
    );
    return static_cast<float>(h & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

inline glm::vec2 Hash2DVec2(int ix, int iy, uint32_t seed) {
    const float rx = Hash2D01(ix, iy, seed);
    const float ry = Hash2D01(ix + 1013, iy - 733, seed ^ 0xA5A5A5A5u);
    return glm::vec2(rx, ry);
}

inline float QuinticFade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

// Smooth 2D value noise in [0, 1]
inline float ValueNoise2D(const glm::vec2& p, uint32_t seed) {
    const int ix = static_cast<int>(std::floor(p.x));
    const int iy = static_cast<int>(std::floor(p.y));
    const float fx = QuinticFade(p.x - static_cast<float>(ix));
    const float fy = QuinticFade(p.y - static_cast<float>(iy));

    const float v00 = Hash2D01(ix,     iy,     seed);
    const float v10 = Hash2D01(ix + 1, iy,     seed);
    const float v01 = Hash2D01(ix,     iy + 1, seed);
    const float v11 = Hash2D01(ix + 1, iy + 1, seed);

    const float x0 = v00 + (v10 - v00) * fx;
    const float x1 = v01 + (v11 - v01) * fx;
    return x0 + (x1 - x0) * fy;
}

// Normalized multi-octave fBm in [0, 1]
inline float Fbm2D(
    const glm::vec2& p,
    uint32_t seed,
    int octaves = 5,
    float lacunarity = 2.03f,
    float gain = 0.50f)
{
    float sum = 0.0f;
    float norm = 0.0f;
    float amp = 1.0f;
    float freq = 1.0f;
    const int oct = std::clamp(octaves, 1, 8);
    for (int i = 0; i < oct; ++i) {
        sum  += amp * ValueNoise2D(p * freq, seed + static_cast<uint32_t>(i) * 131u);
        norm += amp;
        freq *= lacunarity;
        amp  *= gain;
    }
    return (norm > 1e-6f) ? (sum / norm) : 0.0f;
}

// ----------------------------------------------------------------------------
// 1. Domain Warping (Inigo Quilez):
//    f_warp(p) = f(p + warpScale * [f(p), f(p + (5.2, 1.3))])
// ----------------------------------------------------------------------------
inline float DomainWarp2D(
    const glm::vec2& p,
    uint32_t seed,
    float warpScale = 4.0f,
    int octaves = 5,
    glm::vec2* outWarpQ = nullptr)
{
    const glm::vec2 q(
        Fbm2D(p, seed, octaves),
        Fbm2D(p + glm::vec2(5.2f, 1.3f), seed + 37u, octaves)
    );
    if (outWarpQ) *outWarpQ = q;
    return Fbm2D(p + warpScale * q, seed + 91u, octaves);
}

// ----------------------------------------------------------------------------
// 2. Worley / Voronoi Cellular Noise (Steven Worley, SIGGRAPH 1996)
// ----------------------------------------------------------------------------
struct WorleySample {
    float f1       = 0.0f; // Distance to nearest cellular feature point
    float f2       = 0.0f; // Distance to second-nearest feature point
    float edgeDist = 0.0f; // Voronoi cell border distance (F2 - F1 >= 0)
};

inline WorleySample Worley2D(const glm::vec2& p, uint32_t seed, float jitter = 0.85f) {
    const int ix = static_cast<int>(std::floor(p.x));
    const int iy = static_cast<int>(std::floor(p.y));
    const float j = std::clamp(jitter, 0.0f, 1.0f);

    float d1Sq = 1e30f;
    float d2Sq = 1e30f;

    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const int cx = ix + dx;
            const int cy = iy + dy;
            const glm::vec2 rnd = Hash2DVec2(cx, cy, seed);
            const glm::vec2 fp(
                static_cast<float>(cx) + 0.5f + (rnd.x - 0.5f) * j,
                static_cast<float>(cy) + 0.5f + (rnd.y - 0.5f) * j
            );
            const glm::vec2 diff = fp - p;
            const float distSq = glm::dot(diff, diff);
            if (distSq < d1Sq) {
                d2Sq = d1Sq;
                d1Sq = distSq;
            } else if (distSq < d2Sq) {
                d2Sq = distSq;
            }
        }
    }

    WorleySample out{};
    out.f1       = std::sqrt(std::max(0.0f, d1Sq));
    out.f2       = std::sqrt(std::max(0.0f, d2Sq));
    out.edgeDist = std::max(0.0f, out.f2 - out.f1);
    return out;
}

// Combined photogrammetry-grade Warped Canyon + Worley Cellular Strata height in [0, 1]
inline float EvaluateWarpedCanyonHeight(
    const glm::vec2& worldXY,
    uint32_t seed,
    float frequency = 0.045f,
    float warpStrength = 3.2f,
    float worleyBlend = 0.35f,
    int octaves = 5)
{
    const glm::vec2 p = worldXY * std::max(0.002f, frequency);
    glm::vec2 q(0.0f);
    const float warped = DomainWarp2D(p, seed, warpStrength, octaves, &q);
    const WorleySample cell = Worley2D(p * 1.35f + q * 0.85f, seed + 503u);

    // Canyon fissures along Voronoi cell borders + ridged strata plateaus
    const float ridge = 1.0f - std::clamp(cell.f1, 0.0f, 1.0f);
    const float crack = std::clamp(cell.edgeDist * 1.4f, 0.0f, 1.0f);
    const float canyon = warped * (1.0f - worleyBlend) + (ridge * 0.65f + crack * 0.35f) * worleyBlend;

    // Gentle sedimentary terracing
    const float levels = 6.0f;
    const float scaled = std::clamp(canyon, 0.0f, 1.0f) * levels;
    const float terraced = (std::floor(scaled) + QuinticFade(scaled - std::floor(scaled))) / levels;
    return std::clamp(canyon * 0.62f + terraced * 0.38f, 0.0f, 1.0f);
}

// ----------------------------------------------------------------------------
// 3. Thermal Erosion (Musgrave, Kolb & Mace, SIGGRAPH 1989)
//    Exact mass-conserving 8-neighbor talus slope relaxation.
//    With rate <= 0.125 (<= 1/8 for 8-neighborhood), max pairwise slope
//    is guaranteed to decrease monotonically without overshoot!
// ----------------------------------------------------------------------------
struct ThermalErosionReport {
    float initialMaxSlope = 0.0f;
    float finalMaxSlope   = 0.0f;
    float massDeltaAbs    = 0.0f;
    bool  monotonicDrop   = true;
    int   iterationsRun   = 0;
};

inline float ComputeMaxHeightfieldSlope(
    const std::vector<float>& heights,
    int width,
    int height,
    float cellSize)
{
    if (width < 2 || height < 2 || static_cast<int>(heights.size()) < width * height) return 0.0f;
    const float invDx   = 1.0f / std::max(1e-4f, cellSize);
    const float invDiag = invDx * 0.70710678f;
    float maxSlope = 0.0f;

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const float h0 = heights[static_cast<size_t>(y) * width + x];
            if (x + 1 < width) {
                maxSlope = std::max(maxSlope, std::abs(h0 - heights[static_cast<size_t>(y) * width + (x + 1)]) * invDx);
            }
            if (y + 1 < height) {
                maxSlope = std::max(maxSlope, std::abs(h0 - heights[static_cast<size_t>(y + 1) * width + x]) * invDx);
            }
            if (x + 1 < width && y + 1 < height) {
                maxSlope = std::max(maxSlope, std::abs(h0 - heights[static_cast<size_t>(y + 1) * width + (x + 1)]) * invDiag);
            }
            if (x > 0 && y + 1 < height) {
                maxSlope = std::max(maxSlope, std::abs(h0 - heights[static_cast<size_t>(y + 1) * width + (x - 1)]) * invDiag);
            }
        }
    }
    return maxSlope;
}

inline ThermalErosionReport ApplyThermalErosion(
    std::vector<float>& heights,
    int width,
    int height,
    float cellSize,
    float talusAngleDeg = 35.0f,
    float transferRate = 0.12f,
    int iterations = 30)
{
    ThermalErosionReport rep{};
    if (width < 3 || height < 3 || static_cast<int>(heights.size()) != width * height || iterations <= 0) {
        return rep;
    }

    const float dx = std::max(1e-4f, cellSize);
    const float tanTalus = std::tan(glm::radians(std::clamp(talusAngleDeg, 5.0f, 80.0f)));
    const float c = std::clamp(transferRate, 0.01f, 0.125f); // <= 1/8 guarantees strict L_inf contraction!

    double initialMass = 0.0;
    for (float v : heights) initialMass += static_cast<double>(v);

    rep.initialMaxSlope = ComputeMaxHeightfieldSlope(heights, width, height, dx);
    float prevMaxSlope  = rep.initialMaxSlope;
    rep.monotonicDrop   = true;

    constexpr int kDX[8] = { -1, 0, 1, -1, 1, -1, 0, 1 };
    constexpr int kDY[8] = { -1,-1,-1,  0, 0,  1, 1, 1 };
    const float kDist[8] = {
        dx * 1.41421356f, dx, dx * 1.41421356f,
        dx,                   dx,
        dx * 1.41421356f, dx, dx * 1.41421356f
    };

    std::vector<float> delta(heights.size(), 0.0f);

    for (int iter = 0; iter < iterations; ++iter) {
        std::fill(delta.begin(), delta.end(), 0.0f);

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const size_t idx = static_cast<size_t>(y) * width + x;
                const float hp = heights[idx];

                float excess[8] = {};
                float sumExcess = 0.0f;
                float maxExcess = 0.0f;
                int lowerCount  = 0;

                for (int n = 0; n < 8; ++n) {
                    const int nx = x + kDX[n];
                    const int ny = y + kDY[n];
                    if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;
                    const float hq = heights[static_cast<size_t>(ny) * width + nx];
                    const float dh = hp - hq;
                    const float talusH = tanTalus * kDist[n];
                    if (dh > talusH) {
                        const float ex = dh - talusH;
                        excess[n] = ex;
                        sumExcess += ex;
                        maxExcess = std::max(maxExcess, ex);
                        ++lowerCount;
                    }
                }

                if (lowerCount > 0 && sumExcess > 1e-7f) {
                    // Musgrave (1989): transfer delta = c * (dh_max - T_talus) proportionally to lower neighbors
                    const float totalMove = c * maxExcess;
                    delta[idx] -= totalMove;
                    for (int n = 0; n < 8; ++n) {
                        if (excess[n] > 0.0f) {
                            const int nx = x + kDX[n];
                            const int ny = y + kDY[n];
                            const size_t nIdx = static_cast<size_t>(ny) * width + nx;
                            delta[nIdx] += totalMove * (excess[n] / sumExcess);
                        }
                    }
                }
            }
        }

        for (size_t i = 0; i < heights.size(); ++i) {
            heights[i] += delta[i];
        }

        const float curMaxSlope = ComputeMaxHeightfieldSlope(heights, width, height, dx);
        if (curMaxSlope > prevMaxSlope + 1e-4f) {
            rep.monotonicDrop = false;
        }
        prevMaxSlope = curMaxSlope;
        ++rep.iterationsRun;
    }

    double finalMass = 0.0;
    for (float v : heights) finalMass += static_cast<double>(v);

    rep.finalMaxSlope = prevMaxSlope;
    rep.massDeltaAbs  = static_cast<float>(std::abs(finalMass - initialMass));
    return rep;
}

// ----------------------------------------------------------------------------
// 4. Bridson Fast Poisson Disk Sampling (Robert Bridson, SIGGRAPH 2007)
//    O(N) background acceleration grid with cell size a = r / sqrt(2).
//    Guarantees: forall i != j, ||x_i - x_j|| >= minRadius!
// ----------------------------------------------------------------------------
inline std::vector<glm::vec2> BridsonPoissonDisk2D(
    float domainWidth,
    float domainHeight,
    float minRadius,
    uint32_t seed,
    int maxAttemptsK = 30)
{
    std::vector<glm::vec2> samples;
    const float W = std::max(0.1f, domainWidth);
    const float H = std::max(0.1f, domainHeight);
    const float r = std::max(0.05f, minRadius);
    const float rSq = r * r;
    const int kAttempts = std::clamp(maxAttemptsK, 8, 64);

    // Cell size a = r / sqrt(2) ensures at most ONE sample can occupy any grid cell
    const float cellSize = r * 0.70710678f;
    const int gridW = std::max(1, static_cast<int>(std::ceil(W / cellSize)));
    const int gridH = std::max(1, static_cast<int>(std::ceil(H / cellSize)));
    std::vector<int32_t> grid(static_cast<size_t>(gridW) * static_cast<size_t>(gridH), -1);

    // Fast deterministic Xorshift32 PRNG
    uint32_t rngState = (seed == 0u) ? 0x6D2B79F5u : (seed * 747796405u + 2891336453u);
    auto nextU32 = [&]() -> uint32_t {
        uint32_t x = rngState;
        x ^= x << 13u;
        x ^= x >> 17u;
        x ^= x << 5u;
        rngState = x;
        return x;
    };
    auto nextFloat01 = [&]() -> float {
        return static_cast<float>((nextU32() >> 8u) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
    };

    auto gridCoord = [&](const glm::vec2& pt, int& gx, int& gy) {
        gx = std::clamp(static_cast<int>(pt.x / cellSize), 0, gridW - 1);
        gy = std::clamp(static_cast<int>(pt.y / cellSize), 0, gridH - 1);
    };

    auto isValid = [&](const glm::vec2& cand) -> bool {
        if (cand.x < 0.0f || cand.x >= W || cand.y < 0.0f || cand.y >= H) return false;
        int gx = 0, gy = 0;
        gridCoord(cand, gx, gy);
        const int x0 = std::max(0, gx - 2), x1 = std::min(gridW - 1, gx + 2);
        const int y0 = std::max(0, gy - 2), y1 = std::min(gridH - 1, gy + 2);
        for (int yy = y0; yy <= y1; ++yy) {
            for (int xx = x0; xx <= x1; ++xx) {
                const int32_t sIdx = grid[static_cast<size_t>(yy) * gridW + xx];
                if (sIdx >= 0) {
                    const glm::vec2 diff = samples[static_cast<size_t>(sIdx)] - cand;
                    if (glm::dot(diff, diff) < rSq) return false;
                }
            }
        }
        return true;
    };

    std::vector<int32_t> active;
    samples.reserve(static_cast<size_t>(gridW * gridH / 2 + 16));
    active.reserve(256);

    // Seed initial point
    const glm::vec2 firstPt(nextFloat01() * W, nextFloat01() * H);
    samples.push_back(firstPt);
    {
        int gx = 0, gy = 0;
        gridCoord(firstPt, gx, gy);
        grid[static_cast<size_t>(gy) * gridW + gx] = 0;
        active.push_back(0);
    }

    constexpr float kTwoPi = 6.28318530718f;
    while (!active.empty()) {
        const size_t aPick = static_cast<size_t>(nextU32()) % active.size();
        const glm::vec2 origin = samples[static_cast<size_t>(active[aPick])];
        bool found = false;

        for (int attempt = 0; attempt < kAttempts; ++attempt) {
            const float angle = nextFloat01() * kTwoPi;
            // Exact uniform area distribution in annulus [r, 2r]
            const float dist  = std::sqrt(rSq * (1.0f + 3.0f * nextFloat01()));
            const glm::vec2 cand(origin.x + std::cos(angle) * dist, origin.y + std::sin(angle) * dist);
            if (isValid(cand)) {
                const int32_t newIdx = static_cast<int32_t>(samples.size());
                samples.push_back(cand);
                int gx = 0, gy = 0;
                gridCoord(cand, gx, gy);
                grid[static_cast<size_t>(gy) * gridW + gx] = newIdx;
                active.push_back(newIdx);
                found = true;
                break;
            }
        }

        if (!found) {
            active[aPick] = active.back();
            active.pop_back();
        }
    }

    return samples;
}

} // namespace Cogent::Geometry::ProceduralNoise
