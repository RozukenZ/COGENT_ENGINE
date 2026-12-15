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
// [FIX-70] REAL-TIME NOISELESS GI — RADIANCE CASCADES (2D & Screen-Space 3D)
// Reference: Alexander Sannikov (2024); Freeman et al. (2026)
//   - Cascade c in [0, C-1]: interval [a_c, b_c] = [d0 * 4^c, d0 * 4^(c+1)]
//   - Merging: L_merged(c) = L_near(c) + T_near(c) * BilinearMerge(L_merged(c+1))
//   - TRUE LAZY ALLOCATION: 0 MB VRAM & 0 ms GPU when `r.radiance_gi == 0`!
//   - Guaranteed < 24 MB VRAM when ON (5.6 MB @ 720p, 12.5 MB @ 1080p)
// ============================================================================

struct RadianceCascadesPushConstant {
    glm::uvec4 dimsAndCascade;   // x=giW, y=giH, z=cascadeIdx (0..3), w=stage (0=TraceMerge, 1=Resolve)
    glm::vec4  paramsAndBase;    // x=baseIntervalPx (d0), y=cascadeCount (4), z=giIntensity, w=worldRadiusScale
    glm::vec4  sunDirAndInt;     // xyz=dirTowardSun, w=sunIntensity
    glm::vec4  skyAndBounce;     // rgb=skyAmbientColor, w=bounceAlbedoScale
};
static_assert(sizeof(RadianceCascadesPushConstant) == 64, "RadianceCascadesPushConstant must be 64 bytes");

struct RadianceCascadesTelemetry {
    bool     enabled            = false;
    bool     allocated          = false;
    uint32_t width              = 0;
    uint32_t height             = 0;
    uint32_t cascadeCount       = 4;
    uint64_t allocatedVramBytes = 0; // Exact 0 when OFF!
};

struct RadianceCascadesBenchResult {
    bool  passed              = false;
    bool  zeroNaN             = true;
    bool  intervalsValid      = false;
    float furnaceMean         = 0.0f; // White furnace energy conservation (must be ~1.000)
    float furnaceMaxErr       = 1.0f;
    float occludedLeak        = 1.0f; // Energy leaking through opaque wall (must be ~0.0)
    float emissiveBleedNear   = 0.0f; // Red emissive bounce near source (> far)
    float emissiveBleedFar    = 0.0f;
};

namespace RadianceCascadesMath {

// Exact Sannikov (2024) interval [a_c, b_c] = [d0 * 4^c, d0 * 4^(c+1)]
inline void ComputeCascadeInterval(int c, float d0, float& outA, float& outB) noexcept {
    const float p = std::pow(4.0f, static_cast<float>(std::max(0, c)));
    outA = d0 * p;
    outB = d0 * p * 4.0f;
}

// Exact transmittance composition: L_merged(c) = L_near(c) + T_near(c) * BilinearMerge(L_merged(c+1))
inline glm::vec4 MergeCascadeBilinear(
    const glm::vec3& nearRad,
    float nearTrans,
    const glm::vec4& u00,
    const glm::vec4& u10,
    const glm::vec4& u01,
    const glm::vec4& u11,
    float wx,
    float wy) noexcept
{
    const float fx = std::clamp(wx, 0.0f, 1.0f);
    const float fy = std::clamp(wy, 0.0f, 1.0f);
    const glm::vec4 farMerged =
        u00 * ((1.0f - fx) * (1.0f - fy)) +
        u10 * (fx * (1.0f - fy)) +
        u01 * ((1.0f - fx) * fy) +
        u11 * (fx * fy);

    const float tN = std::clamp(nearTrans, 0.0f, 1.0f);
    const glm::vec3 outRad = nearRad + tN * glm::vec3(farMerged);
    const float     outT   = tN * std::clamp(farMerged.a, 0.0f, 1.0f);
    return glm::vec4(outRad, outT);
}

// Deterministic 4-Cascade CPU Verification Harness:
//   1. Checks interval tiling continuity b_c == a_{c+1} across 4 cascades
//   2. White Furnace Energy Conservation Test (L_env=1, T=1 across 4 cascades -> L_merged(0) == 1.0)
//   3. Opaque Occluder Blocking Test (T_near=0 blocks far radiance completely -> leak == 0.0)
//   4. Red Emissive Color-Bleeding Falloff Test (near > far > 0, 0 NaN)
inline RadianceCascadesBenchResult RunReferenceBenchmark(float d0 = 2.0f) noexcept {
    RadianceCascadesBenchResult res{};
    constexpr int kCascades = 4;

    // 1. Interval tiling check: a_c = d0 * 4^c, b_c = d0 * 4^(c+1) => b_c == a_{c+1}
    res.intervalsValid = true;
    float prevB = d0;
    for (int c = 0; c < kCascades; ++c) {
        float a = 0.0f, b = 0.0f;
        ComputeCascadeInterval(c, d0, a, b);
        if (std::abs(a - prevB) > 1e-5f || std::abs(b - a * 4.0f) > 1e-5f) {
            res.intervalsValid = false;
        }
        prevB = b;
    }

    // 2. White Furnace Test (uniform sky = 1.0, T = 1.0 across all 4 cascades)
    glm::vec4 cur(1.0f, 1.0f, 1.0f, 1.0f); // Top cascade sees unit white environment
    for (int c = kCascades - 2; c >= 0; --c) {
        cur = MergeCascadeBilinear(glm::vec3(0.0f), 1.0f, cur, cur, cur, cur, 0.35f, 0.65f);
        if (!std::isfinite(cur.r) || !std::isfinite(cur.g) || !std::isfinite(cur.b) || !std::isfinite(cur.a)) {
            res.zeroNaN = false;
        }
    }
    res.furnaceMean   = (cur.r + cur.g + cur.b) / 3.0f;
    res.furnaceMaxErr = std::max({ std::abs(cur.r - 1.0f), std::abs(cur.g - 1.0f), std::abs(cur.b - 1.0f) });

    // 3. Opaque Wall Occlusion Test (far emissive = 10.0, near wall T = 0.0 => leak MUST be 0.0)
    glm::vec4 farBright(10.0f, 0.0f, 0.0f, 0.0f);
    glm::vec4 blocked = MergeCascadeBilinear(glm::vec3(0.0f), 0.0f, farBright, farBright, farBright, farBright, 0.5f, 0.5f);
    res.occludedLeak  = glm::length(glm::vec3(blocked));

    // 4. Red Emissive Color-Bleeding Test (red emitter at Cascade 1 vs Cascade 2)
    glm::vec4 c3Empty(0.0f, 0.0f, 0.0f, 1.0f);
    glm::vec4 c2FarRed = MergeCascadeBilinear(glm::vec3(0.60f, 0.04f, 0.02f), 0.25f, c3Empty, c3Empty, c3Empty, c3Empty, 0.5f, 0.5f);
    glm::vec4 c1Near   = MergeCascadeBilinear(glm::vec3(1.80f, 0.10f, 0.05f), 0.15f, c2FarRed, c2FarRed, c2FarRed, c2FarRed, 0.5f, 0.5f);
    glm::vec4 c1Far    = MergeCascadeBilinear(glm::vec3(0.00f),               1.00f, c2FarRed, c3Empty,  c3Empty,  c3Empty,  0.5f, 0.5f);
    glm::vec4 c0Near   = MergeCascadeBilinear(glm::vec3(0.00f),               1.00f, c1Near,   c1Near,   c1Near,   c1Near,   0.5f, 0.5f);
    glm::vec4 c0Far    = MergeCascadeBilinear(glm::vec3(0.00f),               1.00f, c1Far,    c1Far,    c1Far,    c1Far,    0.5f, 0.5f);

    res.emissiveBleedNear = c0Near.r;
    res.emissiveBleedFar  = c0Far.r;
    if (!std::isfinite(res.emissiveBleedNear) || !std::isfinite(res.emissiveBleedFar)) {
        res.zeroNaN = false;
    }

    res.passed = res.zeroNaN && res.intervalsValid
        && (res.furnaceMaxErr < 1e-4f)
        && (res.occludedLeak < 1e-5f)
        && (res.emissiveBleedNear > res.emissiveBleedFar)
        && (res.emissiveBleedFar > 0.05f);
    return res;
}

} // namespace RadianceCascadesMath

class RadianceCascadesPass {
public:
    static constexpr uint32_t kCascadeCount = 4u;

    RadianceCascadesPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~RadianceCascadesPass();

    RadianceCascadesPass(const RadianceCascadesPass&) = delete;
    RadianceCascadesPass& operator=(const RadianceCascadesPass&) = delete;

    // Lightweight init: creates ONLY sampler/layout/pipeline (0 MB image VRAM until enabled!)
    void init();

    // True Lazy Allocation: allocates the 3 R16G16B16A16_SFLOAT images ONLY when GI is toggled ON!
    bool ensureAllocated(const GBuffer& gbuffer);

    // Frees all 3 GPU images immediately back to 0 MB VRAM when toggled OFF!
    void releaseResources();

    void resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated);
    void updateGBufferDescriptors(const GBuffer& gbuffer);

    // Dispatches 4-cascade top-down trace/merge + bilateral resolve (0 ms no-op when !enabled or !allocated!)
    void execute(
        VkCommandBuffer cmd,
        bool enabled,
        float giIntensity,
        float baseIntervalPx,
        float bounceScale,
        const glm::vec3& sunDir,
        float sunIntensity,
        const glm::vec3& skyAmbient
    );

    VkImageView getOutputView() const    { return m_allocated ? m_giOutputView : VK_NULL_HANDLE; }
    VkSampler   getLinearSampler() const { return m_linearSampler; }
    bool        isAllocated() const      { return m_allocated; }
    uint64_t    getAllocatedVramBytes() const { return m_allocatedVramBytes; }
    const RadianceCascadesTelemetry& getTelemetry() const { return m_telemetry; }

    static bool& GlobalEnabled() {
        static bool s_enabled = false; // Default OFF: 0 MB / 0 ms unless user toggles ON!
        return s_enabled;
    }

private:
    static VkExtent2D ComputeGIExtent(VkExtent2D fullExt);
    void createImages();
    void destroyImages();
    void transitionImage(VkCommandBuffer cmd, VkImage img,
                         VkImageLayout oldL, VkImageLayout newL,
                         VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS);

    GraphicsDevice& m_device;
    VkExtent2D      m_fullExtent{};
    VkExtent2D      m_giExtent{};
    bool            m_initialized        = false;
    bool            m_allocated          = false;
    uint64_t        m_allocatedVramBytes = 0;

    // 3 Lazy-Allocated Half-Res R16G16B16A16_SFLOAT Images (0 MB when OFF, < 13 MB @ 1080p when ON)
    VkImage        m_cascadeAImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_cascadeAMem  = VK_NULL_HANDLE;
    VkImageView    m_cascadeAView = VK_NULL_HANDLE;

    VkImage        m_cascadeBImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_cascadeBMem  = VK_NULL_HANDLE;
    VkImageView    m_cascadeBView = VK_NULL_HANDLE;

    VkImage        m_giOutputImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_giOutputMem  = VK_NULL_HANDLE;
    VkImageView    m_giOutputView = VK_NULL_HANDLE;

    VkSampler             m_linearSampler  = VK_NULL_HANDLE;
    VkSampler             m_nearestSampler = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool       = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout      = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout     = VK_NULL_HANDLE;
    VkPipeline            m_pipeline       = VK_NULL_HANDLE;

    // 3 pre-bound ping-pong descriptor sets (zero per-frame vkUpdateDescriptorSets!)
    //   setWriteA  : out=cascadeA, inUpper=cascadeB
    //   setWriteB  : out=cascadeB, inUpper=cascadeA
    //   setResolve : out=giOutput, inUpper=cascadeA (c=0 always lands in cascadeA!)
    VkDescriptorSet m_setWriteA  = VK_NULL_HANDLE;
    VkDescriptorSet m_setWriteB  = VK_NULL_HANDLE;
    VkDescriptorSet m_setResolve = VK_NULL_HANDLE;

    RadianceCascadesTelemetry m_telemetry{};
};

} // namespace Cogent::Renderer
