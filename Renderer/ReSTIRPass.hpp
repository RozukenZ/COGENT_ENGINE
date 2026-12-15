#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "GBuffer.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-71] ReSTIR DI — WEIGHTED RESERVOIR SAMPLING FOR MANY DYNAMIC LIGHTS
// Reference: Bitterli et al., SIGGRAPH 2020
//   - Reservoir R = { y, wSum, M, W }
//   - WRS Update : wSum += w_i, P(select x_i) = w_i / wSum, W = (1/pHat(y))*(wSum/M)
//   - Temporal + Bilateral Spatial Reuse with M-clamping (M <= 20 * currM)
//   - TRUE LAZY ALLOCATION: 0 MB VRAM & 0 ms GPU when `r.restir_di == 0`!
// ============================================================================

struct ReSTIRPushConstant {
    glm::uvec4 dimsAndStage;   // x=halfW, y=halfH, z=frameIdx, w=stage (0=Init+Temp, 1=Spatial+Resolve)
    glm::uvec4 lightAndFlags;  // x=lightCount, y=candidateK, z=resetHist(0/1), w=spatialNeighbors
    glm::vec4  camPosAndScale; // xyz=camPos, w=intensityScale
};
static_assert(sizeof(ReSTIRPushConstant) == 48, "ReSTIRPushConstant must be 48 bytes");

struct ReSTIRTelemetry {
    bool     enabled            = false;
    bool     allocated          = false;
    uint32_t width              = 0;
    uint32_t height             = 0;
    uint32_t activeLights       = 0;
    uint64_t allocatedVramBytes = 0; // Exact 0 when OFF!
};

struct ReSTIRBenchResult {
    bool   passed              = false;
    bool   zeroNaN             = true;
    int    lightCount          = 0;
    int    trialCount          = 0;
    double groundTruthLum      = 0.0;
    double wrsMeanLum          = 0.0;
    double wrsBiasPct          = 100.0; // Must be < 3.0%
    double mergedMeanLum       = 0.0;
    double mergedBiasPct       = 100.0; // Must be < 3.0%
    double varianceDropPct     = 0.0;   // Spatial/temporal merge reduces estimator variance
};

namespace ReSTIRMath {

struct Reservoir {
    int32_t y    = -1;
    float   wSum = 0.0f;
    float   M    = 0.0f;
    float   W    = 0.0f;
};

inline uint32_t PcgNext(uint32_t& state) noexcept {
    state = state * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

inline float Rand01(uint32_t& state) noexcept {
    return static_cast<float>(PcgNext(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

// Bitterli et al. (SIGGRAPH 2020) Algorithm 2: Streaming Weighted Reservoir Sampling
inline void UpdateReservoir(Reservoir& r, int32_t x, float w, float u01) noexcept {
    if (!std::isfinite(w) || w < 0.0f) w = 0.0f;
    r.wSum += w;
    r.M    += 1.0f;
    if (w > 0.0f && u01 * r.wSum <= w) {
        r.y = x;
    }
}

// Bitterli et al. (SIGGRAPH 2020) Algorithm 4: Unbiased Reservoir Combination (Temporal / Spatial Reuse)
inline void CombineReservoirs(Reservoir& dst, const Reservoir& src, float pHatAtDst, float u01) noexcept {
    if (src.y < 0 || src.M <= 0.0f || src.W <= 0.0f || pHatAtDst <= 0.0f) return;
    float w = pHatAtDst * src.W * src.M;
    if (!std::isfinite(w) || w < 0.0f) w = 0.0f;
    dst.wSum += w;
    dst.M    += src.M;
    if (w > 0.0f && u01 * dst.wSum <= w) {
        dst.y = src.y;
    }
}

inline void FinalizeReservoir(Reservoir& r, float pHatSelected) noexcept {
    if (r.y >= 0 && r.M > 0.0f && pHatSelected > 1e-7f) {
        r.W = r.wSum / (r.M * pHatSelected);
        if (!std::isfinite(r.W) || r.W < 0.0f) r.W = 0.0f;
    } else {
        r.W = 0.0f;
    }
}

// Deterministic 128-Light, 10,000-Sample Unbiased WRS + Spatial/Temporal Reuse Benchmark
// Verifies mean relative bias < 3.0% against exact analytical sum, variance drop on reuse, and 0 NaN!
inline ReSTIRBenchResult RunWRS128LightBenchmark(int numLights = 128, int numTrials = 10000, int candidatesK = 16) {
    ReSTIRBenchResult res{};
    res.lightCount = numLights;
    res.trialCount = numTrials;

    uint32_t rng = 0x52455354u; // "REST"
    std::vector<float> lightContrib(static_cast<size_t>(numLights), 0.0f);
    double gtSum = 0.0;
    for (int i = 0; i < numLights; ++i) {
        // Wide dynamic range (dim fill lights + bright key lights + zero-contribution occluded lights)
        float dist = 1.0f + Rand01(rng) * 14.0f;
        float inten = (i % 9 == 0) ? (25.0f + Rand01(rng) * 35.0f) : (0.5f + Rand01(rng) * 5.0f);
        float ndotl = (i % 7 == 0) ? 0.0f : (0.1f + Rand01(rng) * 0.9f);
        float contrib = (inten * ndotl) / (dist * dist + 0.25f);
        lightContrib[static_cast<size_t>(i)] = contrib;
        gtSum += static_cast<double>(contrib);
    }
    res.groundTruthLum = gtSum;
    const float srcPdf = 1.0f / static_cast<float>(numLights);

    auto drawInitialReservoir = [&](uint32_t& s) -> Reservoir {
        Reservoir r{};
        for (int k = 0; k < candidatesK; ++k) {
            int idx = static_cast<int>(PcgNext(s) % static_cast<uint32_t>(numLights));
            float pHat = lightContrib[static_cast<size_t>(idx)];
            float w = pHat / srcPdf;
            UpdateReservoir(r, idx, w, Rand01(s));
        }
        float pSel = (r.y >= 0) ? lightContrib[static_cast<size_t>(r.y)] : 0.0f;
        FinalizeReservoir(r, pSel);
        return r;
    };

    double wrsSum = 0.0, wrsSq = 0.0;
    double mrgSum = 0.0, mrgSq = 0.0;

    for (int t = 0; t < numTrials; ++t) {
        Reservoir r0 = drawInitialReservoir(rng);
        double est0 = (r0.y >= 0) ? (static_cast<double>(lightContrib[static_cast<size_t>(r0.y)]) * static_cast<double>(r0.W)) : 0.0;
        if (!std::isfinite(est0)) res.zeroNaN = false;
        wrsSum += est0;
        wrsSq  += est0 * est0;

        // Combine 4 independent spatial/temporal neighbor reservoirs (exact Bitterli et al. Algorithm 4)
        Reservoir merged{};
        Reservoir neighbors[4] = { r0, drawInitialReservoir(rng), drawInitialReservoir(rng), drawInitialReservoir(rng) };
        for (int n = 0; n < 4; ++n) {
            float pHat = (neighbors[n].y >= 0) ? lightContrib[static_cast<size_t>(neighbors[n].y)] : 0.0f;
            CombineReservoirs(merged, neighbors[n], pHat, Rand01(rng));
        }
        float pM = (merged.y >= 0) ? lightContrib[static_cast<size_t>(merged.y)] : 0.0f;
        FinalizeReservoir(merged, pM);
        double estM = (merged.y >= 0) ? (static_cast<double>(lightContrib[static_cast<size_t>(merged.y)]) * static_cast<double>(merged.W)) : 0.0;
        if (!std::isfinite(estM)) res.zeroNaN = false;
        mrgSum += estM;
        mrgSq  += estM * estM;
    }

    res.wrsMeanLum    = wrsSum / static_cast<double>(numTrials);
    res.mergedMeanLum = mrgSum / static_cast<double>(numTrials);
    res.wrsBiasPct    = (gtSum > 1e-8) ? (std::abs(res.wrsMeanLum - gtSum) / gtSum * 100.0) : 0.0;
    res.mergedBiasPct = (gtSum > 1e-8) ? (std::abs(res.mergedMeanLum - gtSum) / gtSum * 100.0) : 0.0;

    double var0 = std::max(0.0, wrsSq / static_cast<double>(numTrials) - res.wrsMeanLum * res.wrsMeanLum);
    double varM = std::max(0.0, mrgSq / static_cast<double>(numTrials) - res.mergedMeanLum * res.mergedMeanLum);
    res.varianceDropPct = (var0 > 1e-12) ? ((1.0 - varM / var0) * 100.0) : 0.0;

    res.passed = res.zeroNaN
        && (res.wrsBiasPct < 3.0)
        && (res.mergedBiasPct < 3.0)
        && (res.varianceDropPct >= 50.0);
    return res;
}

} // namespace ReSTIRMath

class ReSTIRPass {
public:
    static constexpr uint32_t MAX_FRAMES = 2;

    ReSTIRPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~ReSTIRPass();

    ReSTIRPass(const ReSTIRPass&) = delete;
    ReSTIRPass& operator=(const ReSTIRPass&) = delete;

    // Lightweight init: creates ONLY samplers/layout/pipeline (0 MB image VRAM until enabled!)
    void init();

    // True Lazy Allocation: allocates 2x RGBA32F reservoirs + 1x RGBA16F direct output ONLY when enabled!
    bool ensureAllocated(const GBuffer& gbuffer, VkBuffer lightBuf0, VkBuffer lightBuf1);

    // Frees all 3 GPU images immediately back to 0 MB VRAM when toggled OFF!
    void releaseResources();

    void resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated, VkBuffer lightBuf0, VkBuffer lightBuf1);
    void updateDescriptors(const GBuffer& gbuffer, VkBuffer lightBuf0, VkBuffer lightBuf1);

    // Dispatches Stage 0 (Initial RIS + Temporal Reuse) -> Stage 1 (Spatial Reuse + Resolve) (0 ms when OFF!)
    void execute(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        bool enabled,
        uint32_t activeLightCount,
        uint32_t candidateK,
        float intensityScale,
        const glm::vec3& camPos
    );

    VkImageView getOutputView() const    { return m_allocated ? m_directOutView : VK_NULL_HANDLE; }
    VkSampler   getLinearSampler() const { return m_linearSampler; }
    bool        isAllocated() const      { return m_allocated; }
    uint64_t    getAllocatedVramBytes() const { return m_allocatedVramBytes; }
    const ReSTIRTelemetry& getTelemetry() const { return m_telemetry; }

    static bool& GlobalEnabled() {
        static bool s_enabled = false; // Default OFF: 0 MB / 0 ms unless toggled ON!
        return s_enabled;
    }

private:
    static VkExtent2D ComputeHalfExtent(VkExtent2D fullExt);
    void createImages();
    void destroyImages();
    void transitionImage(VkCommandBuffer cmd, VkImage img,
                         VkImageLayout oldL, VkImageLayout newL,
                         VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS);

    GraphicsDevice& m_device;
    VkExtent2D      m_fullExtent{};
    VkExtent2D      m_halfExtent{};
    bool            m_initialized        = false;
    bool            m_allocated          = false;
    bool            m_historyValid       = false;
    uint32_t        m_frameCounter       = 0;
    uint64_t        m_allocatedVramBytes = 0;

    // 3 Lazy-Allocated Half-Res Images (0 MB when OFF, < 14 MB when ON)
    VkImage        m_resCurrImg     = VK_NULL_HANDLE;
    VkDeviceMemory m_resCurrMem     = VK_NULL_HANDLE;
    VkImageView    m_resCurrView    = VK_NULL_HANDLE;

    VkImage        m_resHistImg     = VK_NULL_HANDLE;
    VkDeviceMemory m_resHistMem     = VK_NULL_HANDLE;
    VkImageView    m_resHistView    = VK_NULL_HANDLE;

    VkImage        m_directOutImg   = VK_NULL_HANDLE;
    VkDeviceMemory m_directOutMem   = VK_NULL_HANDLE;
    VkImageView    m_directOutView  = VK_NULL_HANDLE;

    VkSampler             m_linearSampler  = VK_NULL_HANDLE;
    VkSampler             m_nearestSampler = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool       = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout      = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout     = VK_NULL_HANDLE;
    VkPipeline            m_pipeline       = VK_NULL_HANDLE;

    // Per frame-in-flight descriptor sets (stage0 reads hist->writes curr; stage1 reads curr->writes hist+directOut)
    std::array<VkDescriptorSet, MAX_FRAMES> m_stage0Sets{ VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDescriptorSet, MAX_FRAMES> m_stage1Sets{ VK_NULL_HANDLE, VK_NULL_HANDLE };

    ReSTIRTelemetry m_telemetry{};
};

} // namespace Cogent::Renderer
