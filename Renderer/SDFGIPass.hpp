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
#include "../Core/Types.hpp"
#include "GBuffer.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-73] SPARSE VOXEL OCTREE (SVO) & 3D SDF GLOBAL ILLUMINATION + DFAO
// Reference: Cyril Crassin et al. (2011), "Interactive Indirect Illumination Using Voxel Cone Tracing"
//   - Cone diameter : D(t) = 2 * t * tan(theta / 2)
//   - Octree mip    : m(t) = log2(D(t) / voxelSize)
//   - Composition   : c += (1 - a) * c_s; a += (1 - a) * a_s
//   - TRUE LAZY ALLOCATION: 0 MB VRAM & 0 ms GPU when `r.sdfgi == 0`!
// ============================================================================

struct VoxelBoxGPU {
    glm::vec4 centerAndEmiss; // xyz=worldCenter, w=emissive
    glm::vec4 halfExtAndPad;  // xyz=halfExtents, w=0
    glm::vec4 albedoAndRough; // rgb=linearAlbedo, w=roughness
};
static_assert(sizeof(VoxelBoxGPU) == 48, "VoxelBoxGPU must be 48 bytes std430");

struct SDFGIPushConstant {
    glm::uvec4 dimsAndStage;      // x=dimX, y=dimY, z=dimZ_or_srcMip, w=stage (0=Vox, 1=Mip, 2=Cone)
    glm::vec4  gridMinAndVoxelSz; // xyz=worldGridMin, w=voxelSize (m)
    glm::vec4  gridMaxAndBoxCnt;  // xyz=worldGridMax, w=float(boxCount)
    glm::vec4  sunDirAndInt;      // xyz=dirTowardSun, w=sunIntensity
    glm::vec4  giParams;          // x=giIntensity, y=dfaoStrength, z=gridRes(64), w=maxMip(6)
};
static_assert(sizeof(SDFGIPushConstant) == 80, "SDFGIPushConstant must be 80 bytes");

struct SDFGITelemetry {
    bool     enabled            = false;
    bool     allocated          = false;
    uint32_t gridResolution     = 64;
    uint32_t mipLevels          = 7;
    uint32_t boxCount           = 0;
    uint64_t allocatedVramBytes = 0; // Exact 0 when OFF!
};

// Compact Pointerless Sparse Voxel Octree (SVO) Node
struct SVONode {
    uint8_t   childMask  = 0;   // Bitmask of populated child octants (0..7)
    uint32_t  firstChild = 0;   // Index of first child in SVO node array (0 = leaf)
    glm::vec3 radiance{ 0.0f };
    float     opacity    = 0.0f;
    float     sdfValue   = 0.0f;
};

struct SDFGIBenchResult {
    bool     passed          = false;
    bool     zeroNaN         = true;
    int      gridRes         = 64;
    float    voxelSize       = 0.0f;
    float    maxSurfaceSdfErr = 999.0f; // Must be <= voxelSize (0 +- dx)
    float    cornerDFAO      = 1.0f;    // Inner corner DFAO (must be < 0.5)
    float    openSpaceDFAO   = 0.0f;    // Open space DFAO (must be >= 0.95)
    float    indirectRedGI   = 0.0f;    // Multi-bounce indirect GI near red cube (> 0)
    uint32_t svoNodeCount    = 0;       // Sparse octree allocated nodes (< dense 64^3 = 262,144!)
    float    svoSparsityPct  = 0.0f;
};

namespace SDFGIMath {

inline float SdBox(const glm::vec3& p, const glm::vec3& c, const glm::vec3& b) noexcept {
    glm::vec3 q = glm::abs(p - c) - b;
    glm::vec3 qMax = glm::max(q, glm::vec3(0.0f));
    return glm::length(qMax) + std::min(std::max(q.x, std::max(q.y, q.z)), 0.0f);
}

// Crassin et al. (2011) Cone Diameter & Mip Selection
inline float ConeDiameter(float t, float tanHalfAngle) noexcept {
    return 2.0f * std::max(t, 0.0f) * std::max(tanHalfAngle, 1e-4f);
}

inline float SelectVoxelMip(float diameter, float voxelSize, float maxMip) noexcept {
    const float ratio = std::max(diameter / std::max(voxelSize, 1e-5f), 1.0f);
    return std::clamp(std::log2(ratio), 0.0f, maxMip);
}

// Deterministic 64^3 Voxelization of 3 Cubes + Floor -> SVO + 7-Mip Pyramid + 5-Cone DFAO & GI Verification
inline SDFGIBenchResult Run64CubeBenchmark() {
    SDFGIBenchResult res{};
    constexpr int kRes   = 64;
    constexpr int kMips  = 7; // 64, 32, 16, 8, 4, 2, 1
    const glm::vec3 gMin(-8.0f, -8.0f, -2.0f);
    const glm::vec3 gMax( 8.0f,  8.0f, 14.0f);
    const float voxSz = (gMax.x - gMin.x) / static_cast<float>(kRes); // 0.25 m
    res.gridRes   = kRes;
    res.voxelSize = voxSz;

    // 3 Cubes + Floor forming a tight inner corner around (-1.5, -1.5, 0.0) and wide open space at (+4.5, +4.5, +6.0)
    struct BoxDef { glm::vec3 c, h, rad; };
    std::vector<BoxDef> scene = {
        { { 0.0f,  0.0f, -0.5f}, {7.5f, 7.5f, 0.5f}, {0.45f, 0.45f, 0.45f} }, // Floor (top surface z = 0.0)
        { {-3.0f, -1.0f,  2.0f}, {1.0f, 2.5f, 2.0f}, {1.60f, 0.12f, 0.08f} }, // Cube 1: Red Left Wall (x = -2.0)
        { {-1.0f, -3.0f,  2.0f}, {2.5f, 1.0f, 2.0f}, {0.55f, 0.55f, 0.55f} }, // Cube 2: Back Wall (y = -2.0)
        { {-1.5f, -1.5f,  3.5f}, {2.0f, 2.0f, 0.6f}, {0.50f, 0.50f, 0.50f} }  // Cube 3: Overhang Ceiling (z = 2.9)
    };

    // Build Mip-0 64^3 Radiance+Opacity & 64^3 exact 3D SDF
    std::vector<std::vector<glm::vec4>> radMips(kMips);
    radMips[0].resize(static_cast<size_t>(kRes * kRes * kRes), glm::vec4(0.0f));
    std::vector<float> sdfGrid(static_cast<size_t>(kRes * kRes * kRes), 1e6f);

    uint32_t occupiedVoxels = 0;
    for (int z = 0; z < kRes; ++z) {
        for (int y = 0; y < kRes; ++y) {
            for (int x = 0; x < kRes; ++x) {
                glm::vec3 wp = gMin + (glm::vec3(x, y, z) + 0.5f) * voxSz;
                float minD = 1e6f;
                glm::vec4 bestVox(0.0f);
                for (const auto& b : scene) {
                    float d = SdBox(wp, b.c, b.h);
                    if (d < minD) {
                        minD = d;
                        if (d <= voxSz * 0.75f) {
                            float op = std::clamp(1.0f - std::max(d, 0.0f) / (voxSz * 0.75f), 0.0f, 1.0f);
                            bestVox = glm::vec4(b.rad, op);
                        }
                    }
                }
                const size_t idx = static_cast<size_t>((z * kRes + y) * kRes + x);
                sdfGrid[idx]     = minD;
                radMips[0][idx]  = bestVox;
                if (bestVox.a > 0.01f) ++occupiedVoxels;
            }
        }
    }

    // Build 7-level 3D Octree Mip Pyramid (64 -> 32 -> 16 -> 8 -> 4 -> 2 -> 1)
    for (int m = 1; m < kMips; ++m) {
        int dstDim = kRes >> m;
        int srcDim = kRes >> (m - 1);
        radMips[m].resize(static_cast<size_t>(dstDim * dstDim * dstDim), glm::vec4(0.0f));
        for (int z = 0; z < dstDim; ++z) {
            for (int y = 0; y < dstDim; ++y) {
                for (int x = 0; x < dstDim; ++x) {
                    glm::vec3 sRad(0.0f);
                    float sOp = 0.0f, wSum = 0.0f;
                    for (int dz = 0; dz < 2; ++dz) {
                        for (int dy = 0; dy < 2; ++dy) {
                            for (int dx = 0; dx < 2; ++dx) {
                                size_t si = static_cast<size_t>(((z*2+dz)*srcDim + (y*2+dy))*srcDim + (x*2+dx));
                                glm::vec4 v = radMips[m - 1][si];
                                float w = std::max(v.a, 0.05f);
                                sRad += glm::vec3(v) * w;
                                wSum += w;
                                sOp  += v.a;
                            }
                        }
                    }
                    float op = std::clamp(1.0f - std::pow(1.0f - std::clamp(sOp * 0.125f, 0.0f, 0.999f), 1.65f), 0.0f, 1.0f);
                    size_t di = static_cast<size_t>((z * dstDim + y) * dstDim + x);
                    radMips[m][di] = glm::vec4((wSum > 1e-5f) ? (sRad / wSum) : glm::vec3(0.0f), op);
                }
            }
        }
    }

    // Build real Sparse Voxel Octree (SVO) counting only populated interior + leaf nodes!
    std::vector<SVONode> svo;
    svo.reserve(occupiedVoxels * 2u);
    auto buildSvoRec = [&](auto&& self, int mip, int x, int y, int z) -> int32_t {
        int dim = kRes >> mip;
        size_t idx = static_cast<size_t>((z * dim + y) * dim + x);
        glm::vec4 v = radMips[mip][idx];
        if (v.a <= 0.01f) return -1; // Empty octant pruned (true sparsity!)
        int32_t myIdx = static_cast<int32_t>(svo.size());
        SVONode node{};
        node.radiance = glm::vec3(v);
        node.opacity  = v.a;
        svo.push_back(node);
        if (mip > 0) {
            uint8_t mask = 0;
            uint32_t firstC = 0;
            for (int o = 0; o < 8; ++o) {
                int cx = x * 2 + (o & 1);
                int cy = y * 2 + ((o >> 1) & 1);
                int cz = z * 2 + ((o >> 2) & 1);
                int32_t ci = self(self, mip - 1, cx, cy, cz);
                if (ci >= 0) {
                    if (mask == 0) firstC = static_cast<uint32_t>(ci);
                    mask |= static_cast<uint8_t>(1u << o);
                }
            }
            svo[myIdx].childMask  = mask;
            svo[myIdx].firstChild = firstC;
        }
        return myIdx;
    };
    buildSvoRec(buildSvoRec, kMips - 1, 0, 0, 0);
    res.svoNodeCount   = static_cast<uint32_t>(svo.size());
    res.svoSparsityPct = (1.0f - static_cast<float>(occupiedVoxels) / static_cast<float>(kRes * kRes * kRes)) * 100.0f;

    auto sampleSdfTrilinear = [&](const glm::vec3& wp) -> float {
        glm::vec3 f = (wp - gMin) / voxSz - 0.5f;
        int x0 = std::clamp(static_cast<int>(std::floor(f.x)), 0, kRes - 2);
        int y0 = std::clamp(static_cast<int>(std::floor(f.y)), 0, kRes - 2);
        int z0 = std::clamp(static_cast<int>(std::floor(f.z)), 0, kRes - 2);
        glm::vec3 t = glm::clamp(f - glm::vec3(x0, y0, z0), glm::vec3(0.0f), glm::vec3(1.0f));
        auto at = [&](int x, int y, int z) { return sdfGrid[static_cast<size_t>((z * kRes + y) * kRes + x)]; };
        float c00 = glm::mix(at(x0,y0,z0), at(x0+1,y0,z0), t.x);
        float c10 = glm::mix(at(x0,y0+1,z0), at(x0+1,y0+1,z0), t.x);
        float c01 = glm::mix(at(x0,y0,z0+1), at(x0+1,y0,z0+1), t.x);
        float c11 = glm::mix(at(x0,y0+1,z0+1), at(x0+1,y0+1,z0+1), t.x);
        return glm::mix(glm::mix(c00, c10, t.y), glm::mix(c01, c11, t.y), t.z);
    };

    auto sampleRadMip = [&](const glm::vec3& wp, float mipF) -> glm::vec4 {
        int m = std::clamp(static_cast<int>(std::round(mipF)), 0, kMips - 1);
        int dim = kRes >> m;
        float mVox = (gMax.x - gMin.x) / static_cast<float>(dim);
        glm::vec3 f = (wp - gMin) / mVox - 0.5f;
        int x = std::clamp(static_cast<int>(std::round(f.x)), 0, dim - 1);
        int y = std::clamp(static_cast<int>(std::round(f.y)), 0, dim - 1);
        int z = std::clamp(static_cast<int>(std::round(f.z)), 0, dim - 1);
        return radMips[m][static_cast<size_t>((z * dim + y) * dim + x)];
    };

    // 1. Verify surface SDF == 0 +- voxelSize on floor & red wall surfaces!
    float errFloor = std::abs(sampleSdfTrilinear(glm::vec3(0.0f, 0.0f, 0.0f)));
    float errWall  = std::abs(sampleSdfTrilinear(glm::vec3(-2.0f, -1.0f, 1.5f)));
    res.maxSurfaceSdfErr = std::max(errFloor, errWall);

    // 2. 5-Cone Voxel Cone Trace helper matching sdfgi_cone.comp
    auto evalPoint = [&](const glm::vec3& pos, const glm::vec3& N, glm::vec3& outGI, float& outDFAO) {
        glm::vec3 up = (std::abs(N.z) < 0.999f) ? glm::vec3(0,0,1) : glm::vec3(1,0,0);
        glm::vec3 T = glm::normalize(glm::cross(up, N));
        glm::vec3 B = glm::cross(N, T);
        glm::vec3 dirs[5] = {
            N,
            glm::normalize(N * 0.5f + T * 0.866025f),
            glm::normalize(N * 0.5f - T * 0.866025f),
            glm::normalize(N * 0.5f + B * 0.866025f),
            glm::normalize(N * 0.5f - B * 0.866025f)
        };
        float w[5] = { 0.28f, 0.18f, 0.18f, 0.18f, 0.18f };
        constexpr float kTan30 = 0.57735027f;

        outGI = glm::vec3(0.0f);
        outDFAO = 0.0f;
        glm::vec3 orig = pos + N * (voxSz * 1.15f);
        for (int i = 0; i < 5; ++i) {
            glm::vec3 accC(0.0f);
            float accA = 0.0f;
            float vis = 1.0f;
            float t = voxSz * 1.5f;
            for (int s = 0; s < 12 && t < 10.0f && accA < 0.96f; ++s) {
                glm::vec3 p = orig + dirs[i] * t;
                if (p.x <= gMin.x || p.x >= gMax.x || p.y <= gMin.y || p.y >= gMax.y || p.z <= gMin.z || p.z >= gMax.z) break;
                float D   = std::max(ConeDiameter(t, kTan30), voxSz);
                float mip = SelectVoxelMip(D, voxSz, static_cast<float>(kMips - 1));
                glm::vec4 v = sampleRadMip(p, mip);
                float sdf   = sampleSdfTrilinear(p);
                accC += (1.0f - accA) * glm::vec3(v) * v.a;
                accA += (1.0f - accA) * v.a;
                vis   = std::min(vis, std::clamp(sdf / std::max(0.5f * D, voxSz * 0.5f), 0.0f, 1.0f));
                t    += std::max(0.55f * D, voxSz * 0.85f);
            }
            outGI   += accC * w[i];
            outDFAO += std::min(vis, 1.0f - accA * 0.65f) * w[i];
        }
        if (!std::isfinite(outGI.r) || !std::isfinite(outGI.g) || !std::isfinite(outGI.b) || !std::isfinite(outDFAO)) {
            res.zeroNaN = false;
        }
    };

    glm::vec3 cornerGI(0.0f), openGI(0.0f);
    evalPoint(glm::vec3(-1.45f, -1.45f, 0.05f), glm::vec3(0,0,1), cornerGI, res.cornerDFAO);
    evalPoint(glm::vec3( 4.50f,  4.50f, 6.00f), glm::vec3(0,0,1), openGI,   res.openSpaceDFAO);
    res.indirectRedGI = cornerGI.r;

    res.passed = res.zeroNaN
        && (res.maxSurfaceSdfErr <= voxSz)
        && (res.cornerDFAO < 0.50f)
        && (res.openSpaceDFAO >= 0.98f)
        && (res.indirectRedGI > 0.15f)
        && (res.svoNodeCount > 0u);
    return res;
}

} // namespace SDFGIMath

class SDFGIPass {
public:
    static constexpr uint32_t kGridRes     = 64u;
    static constexpr uint32_t kMipLevels   = 7u; // 64, 32, 16, 8, 4, 2, 1
    static constexpr uint32_t kMaxVoxelBoxes = 256u;

    SDFGIPass(GraphicsDevice& device, VkExtent2D fullExtent);
    ~SDFGIPass();

    SDFGIPass(const SDFGIPass&) = delete;
    SDFGIPass& operator=(const SDFGIPass&) = delete;

    // Lightweight init: creates ONLY samplers/layout/pipeline (0 MB VRAM until toggled ON!)
    void init();

    // True Lazy Allocation: allocates 64^3 3D mipmap radiance + 64^3 SDF + half-res 2D GI/DFAO ONLY when ON!
    bool ensureAllocated(const GBuffer& gbuffer);

    // Frees all GPU images & SSBO immediately back to 0 MB VRAM when toggled OFF!
    void releaseResources();

    void resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated);
    void updateGBufferDescriptors(const GBuffer& gbuffer);

    // Uploads scene AABBs/boxes for 64^3 voxelization (only when ON & allocated!)
    void syncSceneBoxes(const std::vector<GameObject>& gameObjects, uint32_t layerMask, const glm::vec3& cameraCenter);

    // Dispatches Stage 0 (Voxelize 64^3) -> Stage 1 (6 Mipmap Downsamples) -> Stage 2 (5-Cone GI + DFAO) (0 ms when OFF!)
    void execute(
        VkCommandBuffer cmd,
        bool enabled,
        float giIntensity,
        float dfaoStrength,
        const glm::vec3& sunDir,
        float sunIntensity
    );

    VkImageView getOutputView() const         { return m_allocated ? m_giOutView : VK_NULL_HANDLE; }
    VkSampler   getLinearSampler() const      { return m_linearSampler; }
    bool        isAllocated() const           { return m_allocated; }
    uint64_t    getAllocatedVramBytes() const { return m_allocatedVramBytes; }
    const SDFGITelemetry& getTelemetry() const { return m_telemetry; }

    static bool& GlobalEnabled() {
        static bool s_enabled = false; // Default OFF: 0 MB / 0 ms!
        return s_enabled;
    }

private:
    static VkExtent2D ComputeHalfExtent(VkExtent2D fullExt);
    void createGpuResources();
    void destroyGpuResources();
    void transitionImage(VkCommandBuffer cmd, VkImage img,
                         uint32_t baseMip, uint32_t mipCount,
                         VkImageLayout oldL, VkImageLayout newL,
                         VkAccessFlags srcA, VkAccessFlags dstA,
                         VkPipelineStageFlags srcS, VkPipelineStageFlags dstS);

    GraphicsDevice& m_device;
    VkExtent2D      m_fullExtent{};
    VkExtent2D      m_halfExtent{};
    bool            m_initialized        = false;
    bool            m_allocated          = false;
    uint32_t        m_boxCount           = 0;
    uint64_t        m_allocatedVramBytes = 0;
    glm::vec3       m_gridMin            = glm::vec3(-16.0f, -16.0f, -4.0f);
    glm::vec3       m_gridMax            = glm::vec3( 16.0f,  16.0f, 28.0f);

    // Lazy-Allocated 3D Voxel Mipmap Volume (64^3, 7 mips) + 3D SDF (64^3) + Half-Res 2D Output
    VkImage        m_voxelRadImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_voxelRadMem  = VK_NULL_HANDLE;
    VkImageView    m_voxelRadFullView = VK_NULL_HANDLE;
    std::array<VkImageView, kMipLevels> m_voxelRadMipViews{};

    VkImage        m_voxelSdfImg  = VK_NULL_HANDLE;
    VkDeviceMemory m_voxelSdfMem  = VK_NULL_HANDLE;
    VkImageView    m_voxelSdfView = VK_NULL_HANDLE;

    VkImage        m_giOutImg     = VK_NULL_HANDLE;
    VkDeviceMemory m_giOutMem     = VK_NULL_HANDLE;
    VkImageView    m_giOutView    = VK_NULL_HANDLE;

    VkBuffer       m_boxBuf       = VK_NULL_HANDLE;
    VkDeviceMemory m_boxMem       = VK_NULL_HANDLE;
    void*          m_boxMapped    = nullptr;
    std::vector<VoxelBoxGPU> m_cpuBoxes;

    VkSampler             m_linearSampler  = VK_NULL_HANDLE;
    VkSampler             m_nearestSampler = VK_NULL_HANDLE;
    VkDescriptorPool      m_descPool       = VK_NULL_HANDLE;
    VkDescriptorSetLayout m_setLayout      = VK_NULL_HANDLE;
    VkPipelineLayout      m_pipeLayout     = VK_NULL_HANDLE;
    VkPipeline            m_pipeline       = VK_NULL_HANDLE;

    // 7 sets: set[0] = Stage 0 (write mip 0) + Stage 2 (cone trace), set[1..6] = Stage 1 (write mip 1..6)
    std::array<VkDescriptorSet, kMipLevels> m_mipSets{};

    SDFGITelemetry m_telemetry{};
};

} // namespace Cogent::Renderer
