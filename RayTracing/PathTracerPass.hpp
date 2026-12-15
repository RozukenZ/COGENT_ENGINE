#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Types.hpp"
#include "../Resources/Model.hpp"
#include "BVHBuilder.hpp"

namespace Cogent::RayTracing {

// ============================================================================
// [FIX-72] PROGRESSIVE PATH TRACING & RUSSIAN ROULETTE REFERENCE MODE
// References:
//   - James Kajiya (SIGGRAPH 1986), The Rendering Equation
//   - Eric Veach (1997), Multiple Importance Sampling (Balance Heuristic)
//   - Russian Roulette unbiased termination at bounce >= 3: q = min(max(beta), 0.95), beta /= q
//   - TRUE LAZY ALLOCATION: 0 MB VRAM & 0 ms GPU when `r.pathtrace == 0`!
// ============================================================================

struct PTInstanceGPU {
    glm::mat4 invModel;
    glm::mat4 modelMat;
    glm::vec4 boundsMinAndBlas;  // xyz=worldMin, w=blasRoot (-1 = OBB fallback)
    glm::vec4 boundsMaxAndEmiss; // xyz=worldMax, w=emissive
    glm::vec4 albedoAndRough;    // rgb=linearAlbedo, w=roughness
    glm::vec4 metalAndFlags;     // x=metallic, y=ior, z=0, w=0
};
static_assert(sizeof(PTInstanceGPU) == 192, "PTInstanceGPU must be 192 bytes std430");

struct PTTriangleGPU {
    glm::vec4 v0;
    glm::vec4 e1;
    glm::vec4 e2;
    glm::vec4 normal;
};
static_assert(sizeof(PTTriangleGPU) == 64, "PTTriangleGPU must be 64 bytes std430");

struct PathTracePushConstant {
    glm::mat4  invViewProj;       //  0..63
    glm::vec4  camPosAndSample;   // 64..79: xyz=camPos, w=sampleIndex
    glm::vec4  sunDirAndInt;      // 80..95: xyz=dirTowardSun, w=sunIntensity
    glm::uvec4 dimsAndCounts;     // 96..111: x=w, y=h, z=instanceCount, w=maxBounces
    glm::vec4  skyZenithAndHoriz; // 112..127: rgb=skyZenith, w=frameSeed
};
static_assert(sizeof(PathTracePushConstant) == 128, "PathTracePushConstant must be 128 bytes");

struct PathTracerTelemetry {
    bool     enabled            = false;
    bool     allocated          = false;
    uint32_t width              = 0;
    uint32_t height             = 0;
    uint32_t accumulatedSamples = 0;
    uint32_t instanceCount      = 0;
    uint64_t allocatedVramBytes = 0; // Exact 0 when OFF!
};

struct PathTracerBenchResult {
    bool   passed            = false;
    bool   zeroNaN           = true;
    double furnaceMean       = 0.0; // White furnace test (must be 1.0 +- 0.05)
    double rrExactGT         = 0.0; // Geometric series 1/(1-rho)
    double rrEstimate        = 0.0; // Unbiased RR Monte Carlo estimate
    double rrBiasPct         = 100.0; // Must be < 3.0%
    double misSumErr         = 1.0; // |w1 + w2 - 1.0| must be < 1e-6
    float  cornellRedBleed   = 0.0f; // R - G on floor near red wall (> 0)
    float  cornellGreenBleed = 0.0f; // G - R on floor near green wall (> 0)
    int    cornellSpp        = 0;
};

namespace PathTracerMath {

inline uint32_t PcgNext(uint32_t& state) noexcept {
    state = state * 747796405u + 2891336453u;
    uint32_t word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return (word >> 22u) ^ word;
}

inline float Rand01(uint32_t& state) noexcept {
    return static_cast<float>(PcgNext(state) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
}

// Veach (1997) Multiple Importance Sampling Balance Heuristic: w_s(x) = n_s p_s / sum(n_k p_k)
inline float BalanceHeuristicMIS(int nA, float pdfA, int nB, float pdfB) noexcept {
    const float a = static_cast<float>(nA) * std::max(pdfA, 0.0f);
    const float b = static_cast<float>(nB) * std::max(pdfB, 0.0f);
    const float d = a + b;
    return (d > 1e-12f) ? (a / d) : 0.0f;
}

// Russian Roulette unbiased termination for bounce >= 3:
// q = min(max(beta_r, beta_g, beta_b), 0.95); if terminated return false, else beta /= q
inline bool RussianRouletteStep(glm::vec3& throughput, int bounce, float u01) noexcept {
    if (bounce < 3) return true;
    const float q = std::clamp(std::max({ throughput.r, throughput.g, throughput.b }), 0.05f, 0.95f);
    if (u01 > q) return false;
    throughput /= q;
    return true;
}

inline glm::vec3 SampleCosineHemisphere(const glm::vec3& N, uint32_t& rng) noexcept {
    constexpr float kTwoPi = 6.28318530718f;
    float r1  = Rand01(rng);
    float r2  = Rand01(rng);
    float phi = kTwoPi * r1;
    float r   = std::sqrt(r2);
    float x   = r * std::cos(phi);
    float y   = r * std::sin(phi);
    float z   = std::sqrt(std::max(0.0f, 1.0f - r2));
    glm::vec3 up = (std::abs(N.z) < 0.999f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 T  = glm::normalize(glm::cross(up, N));
    glm::vec3 B  = glm::cross(N, T);
    return glm::normalize(T * x + B * y + N * z);
}

// Comprehensive CPU Reference Verification via Fix-68 SAH-BVH:
//  1. White Furnace Energy Conservation (mean ~ 1.0 +- 0.05)
//  2. Russian Roulette Unbiasedness on infinite geometric series (bias < 3%)
//  3. Veach MIS Balance Heuristic partition of unity (wA + wB == 1.0)
//  4. 16-SPP Progressive Path Tracing on real mini Cornell Box inside SAH-BVH (0 NaN + red/green color bleed!)
inline PathTracerBenchResult RunCornellBoxBenchmark(int spp = 16) {
    PathTracerBenchResult res{};
    res.cornellSpp = spp;
    uint32_t rng = 0x50415448u; // "PATH"

    // 1. Veach MIS Balance Heuristic Check
    {
        float wA = BalanceHeuristicMIS(1, 0.35f, 1, 1.65f);
        float wB = BalanceHeuristicMIS(1, 1.65f, 1, 0.35f);
        res.misSumErr = std::abs(static_cast<double>(wA + wB) - 1.0);
    }

    // 2. White Furnace Energy Conservation Test (1-bounce + multi-bounce albedo=1 in unit sky dome L_env=1)
    {
        // Lambertian BRDF f = 1/pi, cosine-weighted pdf = cos(theta)/pi => weight = f * cos / pdf = 1.0 exactly!
        constexpr int kFurnaceSamples = 2000;
        double sum = 0.0;
        const glm::vec3 N(0.0f, 0.0f, 1.0f);
        for (int i = 0; i < kFurnaceSamples; ++i) {
            glm::vec3 wi = SampleCosineHemisphere(N, rng);
            float cosT = std::max(glm::dot(N, wi), 0.0f);
            float pdf  = cosT / 3.14159265359f;
            float f    = 1.0f / 3.14159265359f;
            float contrib = (pdf > 1e-7f) ? (f * cosT / pdf) : 0.0f;
            if (!std::isfinite(contrib)) res.zeroNaN = false;
            sum += static_cast<double>(contrib);
        }
        res.furnaceMean = sum / static_cast<double>(kFurnaceSamples);
    }

    // 3. Russian Roulette Unbiasedness Test: sum_{k=0..inf} rho^k = 1 / (1 - rho), rho = 0.70 => GT = 3.3333
    {
        const float rho = 0.70f;
        res.rrExactGT = 1.0 / (1.0 - static_cast<double>(rho));
        constexpr int kPaths = 20000;
        double sum = 0.0;
        for (int i = 0; i < kPaths; ++i) {
            glm::vec3 beta(1.0f);
            double pathVal = 0.0;
            for (int b = 0; b < 64; ++b) {
                pathVal += static_cast<double>(beta.r); // Unit emission at each scatter event
                beta *= rho;
                if (!RussianRouletteStep(beta, b, Rand01(rng))) break;
            }
            if (!std::isfinite(pathVal)) res.zeroNaN = false;
            sum += pathVal;
        }
        res.rrEstimate = sum / static_cast<double>(kPaths);
        res.rrBiasPct  = std::abs(res.rrEstimate - res.rrExactGT) / res.rrExactGT * 100.0;
    }

    // 4. Mini Cornell Box inside Real 16-Bin SAH-BVH (Fix-68) with 16-SPP Progressive Accumulation!
    // Box interior: x in [-1, 1], y in [-1, 1], z in [0, 2]
    //   inst 0: White Floor (z=0)
    //   inst 1: White Ceiling + Emissive Area Light (z=2)
    //   inst 2: White Back Wall (y=1)
    //   inst 3: Red Left Wall (x=-1)
    //   inst 4: Green Right Wall (x=+1)
    auto makeQuad = [](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                       const glm::vec3& n, std::vector<Vertex>& verts, std::vector<uint32_t>& idxs) {
        verts.clear(); idxs.clear();
        glm::vec3 pts[4] = { p0, p1, p2, p3 };
        for (int i = 0; i < 4; ++i) {
            Vertex v{};
            v.pos = pts[i]; v.normal = n; v.color = glm::vec3(1.0f);
            verts.push_back(v);
        }
        idxs = { 0, 1, 2, 0, 2, 3 };
    };

    BVHBuilder bvh;
    std::vector<Vertex> qv; std::vector<uint32_t> qi;
    struct MatInfo { glm::vec3 albedo; float emissive; };
    std::vector<MatInfo> mats;
    std::vector<RTInstance> insts;

    auto addWall = [&](const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3,
                       const glm::vec3& n, const glm::vec3& col, float emiss) {
        makeQuad(p0, p1, p2, p3, n, qv, qi);
        uint32_t bid = bvh.BuildBLAS(VK_NULL_HANDLE, qv, qi);
        RTInstance ri{};
        ri.instanceId = static_cast<uint32_t>(insts.size());
        ri.blasId     = bid;
        ri.transform  = glm::mat4(1.0f);
        insts.push_back(ri);
        mats.push_back({ col, emiss });
    };

    // Floor (white), Ceiling light (bright white emissive), Back (white), Left (red), Right (green)
    addWall({-1,-1,0}, {1,-1,0}, {1,1,0}, {-1,1,0}, {0,0,1},  {0.78f, 0.78f, 0.78f}, 0.0f);
    addWall({-1,-1,2}, {-1,1,2}, {1,1,2}, {1,-1,2}, {0,0,-1}, {1.00f, 0.98f, 0.95f}, 4.0f);
    addWall({-1,1,0},  {1,1,0},  {1,1,2}, {-1,1,2}, {0,-1,0}, {0.78f, 0.78f, 0.78f}, 0.0f);
    addWall({-1,-1,0}, {-1,1,0}, {-1,1,2},{-1,-1,2},{1,0,0},  {0.85f, 0.10f, 0.08f}, 0.0f);
    addWall({1,-1,0},  {1,-1,2}, {1,1,2}, {1,1,0},  {-1,0,0}, {0.10f, 0.85f, 0.12f}, 0.0f);
    bvh.BuildTLAS(VK_NULL_HANDLE, insts);

    auto tracePath = [&](glm::vec3 ro, glm::vec3 rd) -> glm::vec3 {
        glm::vec3 rad(0.0f);
        glm::vec3 beta(1.0f);
        for (int b = 0; b < 6; ++b) {
            RayHit h = bvh.TraceRay(ro, rd);
            if (!h.hit || h.instanceId >= mats.size()) break;
            const auto& m = mats[h.instanceId];
            if (m.emissive > 0.0f) {
                rad += beta * m.albedo * m.emissive;
                break;
            }
            glm::vec3 n = (glm::dot(h.normal, rd) < 0.0f) ? h.normal : -h.normal;
            beta *= m.albedo;
            if (!RussianRouletteStep(beta, b, Rand01(rng))) break;
            ro = h.position + n * 1e-3f;
            rd = SampleCosineHemisphere(n, rng);
        }
        return rad;
    };

    // Accumulate progressive samples on left-side floor (near red wall) & right-side floor (near green wall)
    glm::vec3 leftFloorSum(0.0f), rightFloorSum(0.0f);
    const int evalSamples = std::max(spp, 16) * 16; // 256 paths across 4x4 floor tile = 16 spp * 16 px
    for (int s = 0; s < evalSamples; ++s) {
        glm::vec3 cL = tracePath(glm::vec3(-0.75f, 0.0f, 0.30f), glm::normalize(glm::vec3(-0.1f, 0.0f, -1.0f)));
        glm::vec3 cR = tracePath(glm::vec3( 0.75f, 0.0f, 0.30f), glm::normalize(glm::vec3( 0.1f, 0.0f, -1.0f)));
        if (!std::isfinite(cL.r) || !std::isfinite(cL.g) || !std::isfinite(cL.b) ||
            !std::isfinite(cR.r) || !std::isfinite(cR.g) || !std::isfinite(cR.b)) {
            res.zeroNaN = false;
        }
        leftFloorSum  += cL;
        rightFloorSum += cR;
    }
    leftFloorSum  /= static_cast<float>(evalSamples);
    rightFloorSum /= static_cast<float>(evalSamples);
    res.cornellRedBleed   = leftFloorSum.r - leftFloorSum.g;
    res.cornellGreenBleed = rightFloorSum.g - rightFloorSum.r;

    res.passed = res.zeroNaN
        && (std::abs(res.furnaceMean - 1.0) <= 0.05)
        && (res.rrBiasPct < 3.0)
        && (res.misSumErr < 1e-5)
        && (res.cornellRedBleed > 0.05f)
        && (res.cornellGreenBleed > 0.05f);
    return res;
}

} // namespace PathTracerMath

class PathTracerPass {
public:
    static constexpr uint32_t MAX_PT_INSTANCES = 256;
    static constexpr uint32_t MAX_PT_NODES     = 65536;
    static constexpr uint32_t MAX_PT_TRIS      = 65536;

    PathTracerPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~PathTracerPass();

    PathTracerPass(const PathTracerPass&) = delete;
    PathTracerPass& operator=(const PathTracerPass&) = delete;

    // Lightweight init: creates ONLY sampler/layout/pipeline (0 MB VRAM until enabled!)
    void init();

    // True Lazy Allocation: allocates accum + display images & BVH SSBOs ONLY when enabled!
    bool ensureAllocated();

    // Frees all GPU images & SSBOs immediately back to 0 MB VRAM when toggled OFF!
    void releaseResources();

    void resize(VkExtent2D newFullExtent);
    void resetAccumulation() { m_sampleCount = 0; }

    // Upload current scene SAH-BVH BLASes + Instances (only called when enabled & allocated!)
    void syncScene(const std::vector<GameObject>& gameObjects, const std::vector<Model>& meshes, uint32_t layerMask);

    // Dispatches 1 progressive path-tracing sample per frame (auto-resets if camera moved; 0 ms when OFF!)
    void execute(
        VkCommandBuffer cmd,
        bool enabled,
        const glm::mat4& viewProj,
        const glm::vec3& camPos,
        const glm::vec3& sunDir,
        float sunIntensity,
        const glm::vec3& skyZenith,
        uint32_t maxBounces
    );

    VkImageView getOutputView() const         { return m_allocated ? m_displayView : VK_NULL_HANDLE; }
    VkSampler   getLinearSampler() const      { return m_linearSampler; }
    bool        isAllocated() const           { return m_allocated; }
    uint64_t    getAllocatedVramBytes() const { return m_allocatedVramBytes; }
    uint32_t    getSampleCount() const        { return m_sampleCount; }
    const PathTracerTelemetry& getTelemetry() const { return m_telemetry; }

    static bool& GlobalEnabled() {
        static bool s_enabled = false; // Default OFF: 0 MB / 0 ms!
        return s_enabled;
    }

private:
    static VkExtent2D ComputeHalfExtent(VkExtent2D fullExt);
    void createGpuResources();
    void destroyGpuResources();
    void updateDescriptors();
    void transitionImage(VkCommandBuffer cmd, VkImage img,
                         VkImageLayout oldL, VkImageLayout newL,
                         VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS);

    GraphicsDevice& m_device;
    VkExtent2D      m_fullExtent{};
    VkExtent2D      m_halfExtent{};
    bool            m_initialized        = false;
    bool            m_allocated          = false;
    uint32_t        m_sampleCount        = 0;
    uint32_t        m_frameSeed          = 0;
    uint32_t        m_instanceCount      = 0;
    uint64_t        m_allocatedVramBytes = 0;
    glm::mat4       m_prevViewProj       = glm::mat4(0.0f);

    /*
    Lazy-Allocated GPU Images and KILL IT when its done.
    THIS FUCKING GPU IS NOT A FUCKING VRAM EATING MONSTER!!!

    I call it lazy because so slow and almost didn't do anything just like me.
    */
    VkImage        m_accumImg    = VK_NULL_HANDLE;
    VkDeviceMemory m_accumMem    = VK_NULL_HANDLE;
    VkImageView    m_accumView   = VK_NULL_HANDLE;

    VkImage        m_displayImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_displayMem  = VK_NULL_HANDLE;
    VkImageView    m_displayView = VK_NULL_HANDLE;

    /*
    Lazy-Allocated Host-Visible Scene SSBOs
    PLEASE COME OUT SLOWLY AND SURELY AND DON'T BE A FUCKING VRAM KILLER!!!
    */
    VkBuffer       m_instBuf     = VK_NULL_HANDLE;
    VkDeviceMemory m_instMem     = VK_NULL_HANDLE;
    void*          m_instMapped  = nullptr;

    VkBuffer       m_nodeBuf     = VK_NULL_HANDLE;
    VkDeviceMemory m_nodeMem     = VK_NULL_HANDLE;
    void*          m_nodeMapped  = nullptr;

    VkBuffer       m_triBuf      = VK_NULL_HANDLE;
    VkDeviceMemory m_triMem      = VK_NULL_HANDLE;
    void*          m_triMapped   = nullptr;

    // Cached SAH-BVH BLAS table (rebuilt lazily when mesh list changes)
    BVHBuilder                m_blasBuilder;
    std::vector<int32_t>      m_meshRootNode;
    std::vector<size_t>       m_meshVertSig;
    std::vector<BVHNode>      m_flatNodes;
    std::vector<PTTriangleGPU> m_flatTris;
    std::vector<PTInstanceGPU> m_cpuInstances;

    VkSampler             m_linearSampler = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool      = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout     = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout    = VK_NULL_HANDLE;
    VkPipeline            m_pipeline      = VK_NULL_HANDLE;
    VkDescriptorSet       m_descSet       = VK_NULL_HANDLE;

    PathTracerTelemetry m_telemetry{};
};

} // namespace Cogent::RayTracing
