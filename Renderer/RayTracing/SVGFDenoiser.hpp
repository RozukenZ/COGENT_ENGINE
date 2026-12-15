#pragma once
// [FIX-69] SVGF — Spatiotemporal Variance-Guided Filtering (Schied et al., HPG 2017)
// Shared exact mathematical reference & deterministic evaluator matching Shaders/rt_denoise.comp
// and Shaders/rt_svgf_atrous.comp bit-for-formula for CPU unit/feature/integration testing.

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace Cogent::Renderer::RT {

struct SVGFParams {
    float alphaMin       = 0.05f;  // Minimum temporal blend factor (20-frame effective history)
    float momentsAlpha   = 0.20f;  // Moments exponential moving average floor
    float sigmaZ         = 1.0f;   // Depth edge-stopping sensitivity
    float sigmaN         = 128.0f; // Normal edge-stopping exponent (Schied et al. 2017: 128)
    float sigmaL         = 4.0f;   // Luminance-variance edge-stopping multiplier (Schied et al. 2017: 4)
    float epsilon        = 1e-4f;
    int   atrousIters    = 3;      // Strides 1, 2, 4
};

struct SVGFMoments {
    float mu1      = 0.0f; // First raw moment E[L]
    float mu2      = 0.0f; // Second raw moment E[L^2]
    float histLen  = 0.0f; // Accumulated sample count N
    float variance = 0.0f; // sigma^2 = max(0, mu2 - mu1^2)
};

struct SVGFBenchResult {
    bool  passed              = false;
    bool  zeroNaN             = true;
    float weightFlat          = 0.0f; // Must be > 0.80
    float weightPerpNormal    = 1.0f; // 90 deg normal discontinuity -> must be < 0.01
    float weightDepthJump     = 1.0f; // Sharp depth jump -> must be < 0.01
    float inputNoiseVariance  = 0.0f;
    float outputNoiseVariance = 0.0f;
    float varianceReductionPct = 0.0f; // Must be >= 75%
    float edgeContrastBefore  = 0.0f;
    float edgeContrastAfter   = 0.0f;
};

namespace SVGFMath {

inline float Luminance(const glm::vec3& rgb) {
    return std::max(0.0f, rgb.r * 0.2126f + rgb.g * 0.7152f + rgb.b * 0.0722f);
}

inline bool IsFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline bool IsFiniteMoments(const SVGFMoments& m) {
    return std::isfinite(m.mu1) && std::isfinite(m.mu2) &&
           std::isfinite(m.histLen) && std::isfinite(m.variance) &&
           m.variance >= 0.0f;
}

// Schied et al. (HPG 2017) Section 4.1: Temporal Accumulation + Raw Luminance Moments
inline void TemporalAccumulate(
    const glm::vec3& prevColor,
    const SVGFMoments& prevMoments,
    const glm::vec3& currColor,
    bool historyValid,
    const SVGFParams& p,
    glm::vec3& outColor,
    SVGFMoments& outMoments)
{
    const float L = Luminance(currColor);
    if (!historyValid) {
        outColor            = glm::max(currColor, glm::vec3(0.0f));
        outMoments.mu1      = L;
        outMoments.mu2      = L * L;
        outMoments.histLen  = 1.0f;
        outMoments.variance = 0.0f;
        return;
    }

    const float newN   = std::min(prevMoments.histLen + 1.0f, 32.0f);
    const float alpha  = std::max(p.alphaMin, 1.0f / newN);
    const float alphaM = std::max(p.momentsAlpha, 1.0f / newN);

    outColor = glm::mix(prevColor, currColor, alpha);
    outColor = glm::max(outColor, glm::vec3(0.0f));

    outMoments.mu1      = (1.0f - alphaM) * prevMoments.mu1 + alphaM * L;
    outMoments.mu2      = (1.0f - alphaM) * prevMoments.mu2 + alphaM * (L * L);
    outMoments.histLen  = newN;
    outMoments.variance = std::max(0.0f, outMoments.mu2 - outMoments.mu1 * outMoments.mu1);
}

// Schied et al. (HPG 2017) Section 4.2: Edge-Stopping Function
// w(p,q) = exp( -|z_p - z_q| / (sigma_z * |gradZ . (p-q)| + eps)
//               - |L_p - L_q| / (sigma_L * sqrt(var_p) + eps) ) * max(0, n_p . n_q)^sigma_n
inline float EdgeStoppingWeight(
    float zP, float zQ,
    const glm::vec2& gradZ,
    const glm::vec2& offsetPx,
    const glm::vec3& nP, const glm::vec3& nQ,
    float lP, float lQ,
    float filteredVarP,
    const SVGFParams& p)
{
    const float denomZ = p.sigmaZ * std::abs(glm::dot(gradZ, offsetPx)) + p.epsilon;
    const float wZ     = std::abs(zP - zQ) / denomZ;

    const float stdDev = std::sqrt(std::max(0.0f, filteredVarP));
    const float denomL = p.sigmaL * stdDev + p.epsilon;
    const float wL     = std::abs(lP - lQ) / denomL;

    const float nDot   = std::max(0.0f, glm::dot(glm::normalize(nP), glm::normalize(nQ)));
    const float wN     = (nDot <= 0.0f) ? 0.0f : std::pow(nDot, p.sigmaN);

    const float exponent = std::min(wZ + wL, 60.0f);
    return std::exp(-exponent) * wN;
}

// Deterministic synthetic 1-spp Monte Carlo stress benchmark:
// Left half (x < W/2): flat surface N=(0,1,0), depth=4.0, true color=(0.80,0.60,0.40) + strong 1-spp noise
// Right half (x >= W/2): orthogonal wall N=(1,0,0), depth=8.0, true color=(0.15,0.25,0.75) + strong 1-spp noise
// Verifies temporal convergence, variance reduction (>=75%), sharp 90 deg edge preservation, and 0 NaN!
inline SVGFBenchResult RunReferenceBenchmark(int width = 32, int height = 32, int temporalFrames = 12) {
    SVGFBenchResult res{};
    const SVGFParams p{};

    // 1. Direct edge-stopping weight unit checks
    res.weightFlat = EdgeStoppingWeight(
        4.0f, 4.0f, glm::vec2(0.0f), glm::vec2(1.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
        0.50f, 0.52f, 0.04f, p);

    res.weightPerpNormal = EdgeStoppingWeight(
        4.0f, 4.0f, glm::vec2(0.0f), glm::vec2(1.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(1.0f, 0.0f, 0.0f),
        0.50f, 0.50f, 0.04f, p);

    res.weightDepthJump = EdgeStoppingWeight(
        4.0f, 8.0f, glm::vec2(0.0f), glm::vec2(1.0f, 0.0f),
        glm::vec3(0.0f, 1.0f, 0.0f), glm::vec3(0.0f, 1.0f, 0.0f),
        0.50f, 0.50f, 0.04f, p);

    // 2. Multi-frame 1-spp noisy accumulation + 3-iteration A-Trous wavelet filter
    const size_t N = static_cast<size_t>(width * height);
    std::vector<glm::vec3>   colorBuf(N, glm::vec3(0.0f));
    std::vector<glm::vec3>   scratchBuf(N, glm::vec3(0.0f));
    std::vector<SVGFMoments> momentsBuf(N);
    std::vector<float>       depthBuf(N, 4.0f);
    std::vector<glm::vec3>   normalBuf(N, glm::vec3(0.0f, 1.0f, 0.0f));
    std::vector<glm::vec3>   lastRawBuf(N, glm::vec3(0.0f));

    const int halfW = width / 2;
    const glm::vec3 leftGT(0.80f, 0.60f, 0.40f);
    const glm::vec3 rightGT(0.15f, 0.25f, 0.75f);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            size_t idx = static_cast<size_t>(y * width + x);
            if (x < halfW) {
                depthBuf[idx]  = 4.0f;
                normalBuf[idx] = glm::vec3(0.0f, 1.0f, 0.0f);
            } else {
                depthBuf[idx]  = 8.0f;
                normalBuf[idx] = glm::vec3(1.0f, 0.0f, 0.0f);
            }
        }
    }

    auto hashNoise = [](uint32_t s) -> float {
        s ^= s >> 16;
        s *= 0x7feb352du;
        s ^= s >> 15;
        s *= 0x846ca68bu;
        s ^= s >> 16;
        return static_cast<float>(s & 0x00FFFFFFu) / static_cast<float>(0x01000000u) * 2.0f - 1.0f;
    };

    for (int f = 0; f < temporalFrames; ++f) {
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                size_t idx = static_cast<size_t>(y * width + x);
                const glm::vec3 gt = (x < halfW) ? leftGT : rightGT;
                uint32_t seed = static_cast<uint32_t>(f * 73856093u ^ x * 19349663u ^ y * 83492791u + 17u);
                float n0 = hashNoise(seed) * 0.45f;
                float n1 = hashNoise(seed + 101u) * 0.45f;
                float n2 = hashNoise(seed + 211u) * 0.45f;
                glm::vec3 raw = glm::max(gt + glm::vec3(n0, n1, n2), glm::vec3(0.0f));
                lastRawBuf[idx] = raw;

                glm::vec3 accCol{};
                SVGFMoments accMom{};
                TemporalAccumulate(colorBuf[idx], momentsBuf[idx], raw, f > 0, p, accCol, accMom);
                colorBuf[idx]   = accCol;
                momentsBuf[idx] = accMom;
            }
        }
    }

    // Measure input 1-spp MSE on interior of left flat surface
    double rawErrSq = 0.0;
    int interiorCount = 0;
    for (int y = 2; y < height - 2; ++y) {
        for (int x = 2; x < halfW - 2; ++x) {
            glm::vec3 d = lastRawBuf[static_cast<size_t>(y * width + x)] - leftGT;
            rawErrSq += static_cast<double>(glm::dot(d, d)) / 3.0;
            interiorCount++;
        }
    }
    res.inputNoiseVariance = (interiorCount > 0) ? static_cast<float>(rawErrSq / interiorCount) : 0.0f;
    res.edgeContrastBefore = std::abs(Luminance(leftGT) - Luminance(rightGT));

    // 3-iteration A-Trous Wavelet Filter (strides 1, 2, 4) with B3-spline 3x3 kernel
    static constexpr float kGauss3x3[3] = { 0.25f, 0.50f, 0.25f };
    static constexpr float kB3Kernel[3] = { 0.25f, 0.50f, 0.25f };
    std::vector<float> filteredVar(N, 0.0f);

    for (int iter = 0; iter < p.atrousIters; ++iter) {
        const int step = 1 << iter; // 1, 2, 4

        // 3x3 Gaussian pre-filter of variance g(sigma^2_p)
        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                float vSum = 0.0f;
                float wSum = 0.0f;
                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        int sx = std::clamp(x + dx, 0, width - 1);
                        int sy = std::clamp(y + dy, 0, height - 1);
                        float gw = kGauss3x3[dx + 1] * kGauss3x3[dy + 1];
                        vSum += momentsBuf[static_cast<size_t>(sy * width + sx)].variance * gw;
                        wSum += gw;
                    }
                }
                filteredVar[static_cast<size_t>(y * width + x)] = (wSum > 0.0f) ? (vSum / wSum) : 0.0f;
            }
        }

        for (int y = 0; y < height; ++y) {
            for (int x = 0; x < width; ++x) {
                const size_t idxP = static_cast<size_t>(y * width + x);
                const float zP = depthBuf[idxP];
                const int xl = std::max(0, x - 1);
                const int xr = std::min(width - 1, x + 1);
                const int yu = std::max(0, y - 1);
                const int yd = std::min(height - 1, y + 1);
                const glm::vec2 gradZ(
                    0.5f * (depthBuf[static_cast<size_t>(y * width + xr)] - depthBuf[static_cast<size_t>(y * width + xl)]),
                    0.5f * (depthBuf[static_cast<size_t>(yd * width + x)] - depthBuf[static_cast<size_t>(yu * width + x)])
                );
                const glm::vec3 nP = normalBuf[idxP];
                const float     lP = Luminance(colorBuf[idxP]);
                const float     vP = filteredVar[idxP];

                glm::vec3 sumC = colorBuf[idxP];
                float     sumW = 1.0f;
                float     sumV = momentsBuf[idxP].variance;

                for (int dy = -1; dy <= 1; ++dy) {
                    for (int dx = -1; dx <= 1; ++dx) {
                        if (dx == 0 && dy == 0) continue;
                        int qx = x + dx * step;
                        int qy = y + dy * step;
                        if (qx < 0 || qx >= width || qy < 0 || qy >= height) continue;
                        size_t idxQ = static_cast<size_t>(qy * width + qx);

                        float kw = kB3Kernel[dx + 1] * kB3Kernel[dy + 1];
                        float ew = EdgeStoppingWeight(
                            zP, depthBuf[idxQ], gradZ, glm::vec2(float(dx * step), float(dy * step)),
                            nP, normalBuf[idxQ], lP, Luminance(colorBuf[idxQ]), vP, p);
                        float w = kw * ew;
                        sumC += colorBuf[idxQ] * w;
                        sumV += momentsBuf[idxQ].variance * (w * w);
                        sumW += w;
                    }
                }
                scratchBuf[idxP]          = sumC / std::max(sumW, 1e-6f);
                momentsBuf[idxP].variance = sumV / std::max(sumW * sumW, 1e-6f);
            }
        }
        colorBuf.swap(scratchBuf);
    }

    // Verify 0 NaN, output MSE, and edge preservation across x = halfW-1 | halfW
    double outErrSq = 0.0;
    for (size_t i = 0; i < N; ++i) {
        if (!IsFiniteVec3(colorBuf[i]) || !IsFiniteMoments(momentsBuf[i])) {
            res.zeroNaN = false;
        }
    }
    for (int y = 2; y < height - 2; ++y) {
        for (int x = 2; x < halfW - 2; ++x) {
            glm::vec3 d = colorBuf[static_cast<size_t>(y * width + x)] - leftGT;
            outErrSq += static_cast<double>(glm::dot(d, d)) / 3.0;
        }
    }
    res.outputNoiseVariance = (interiorCount > 0) ? static_cast<float>(outErrSq / interiorCount) : 0.0f;
    if (res.inputNoiseVariance > 1e-6f) {
        res.varianceReductionPct = (1.0f - res.outputNoiseVariance / res.inputNoiseVariance) * 100.0f;
    }

    double edgeDiffSum = 0.0;
    for (int y = 2; y < height - 2; ++y) {
        float lumL = Luminance(colorBuf[static_cast<size_t>(y * width + (halfW - 1))]);
        float lumR = Luminance(colorBuf[static_cast<size_t>(y * width + halfW)]);
        edgeDiffSum += std::abs(lumL - lumR);
    }
    res.edgeContrastAfter = static_cast<float>(edgeDiffSum / static_cast<double>(height - 4));

    res.passed = res.zeroNaN
        && (res.weightFlat > 0.80f)
        && (res.weightPerpNormal < 0.01f)
        && (res.weightDepthJump < 0.01f)
        && (res.varianceReductionPct >= 75.0f)
        && (res.edgeContrastAfter >= res.edgeContrastBefore * 0.70f);
    return res;
}

} // namespace SVGFMath
} // namespace Cogent::Renderer::RT
