#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>
#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::RayTracing {

// ============================================================================
// [FIX-68] Real Binned 16-Bin SAH-BVH Acceleration Structure (BLAS / TLAS)
//  - Construction : Ingo Wald (2007) 16-Bin Surface Area Heuristic (SAH)
//  - Ray-Triangle : Moller-Trumbore (1997) exact barycentric intersection
//  - Ray-AABB     : Kay-Kajiya Slab method with front-to-back near-child sort
//  - Dynamic Scene: O(N) bottom-up TLAS Refit + 32B cache-line/GPU SSBO nodes
// ============================================================================

struct alignas(32) BVHNode {
    glm::vec3 aabbMin{ 1e30f, 1e30f, 1e30f };
    uint32_t  leftFirst = 0u; // Leaf: first primitive index; Interior: left child index (right == leftFirst + 1)
    glm::vec3 aabbMax{ -1e30f, -1e30f, -1e30f };
    uint32_t  primCount = 0u; // > 0 => Leaf, 0 => Interior

    bool isLeaf() const noexcept { return primCount > 0u; }
};
static_assert(sizeof(BVHNode) == 32, "BVHNode must be 32 bytes (GPU SSBO & cache-line aligned)");

struct BVHTriangle {
    glm::vec3 v0{ 0.0f };
    glm::vec3 e1{ 0.0f }; // v1 - v0
    glm::vec3 e2{ 0.0f }; // v2 - v0
    glm::vec3 n0{ 0.0f, 0.0f, 1.0f };
    glm::vec3 n1{ 0.0f, 0.0f, 1.0f };
    glm::vec3 n2{ 0.0f, 0.0f, 1.0f };
    glm::vec3 centroid{ 0.0f };
    glm::vec3 aabbMin{ 1e30f };
    glm::vec3 aabbMax{ -1e30f };
    uint32_t  triIndex = 0u;
};

struct RTInstance {
    uint32_t  instanceId = 0u;
    uint32_t  blasId     = 0u;
    glm::mat4 transform  = glm::mat4(1.0f);
};

struct BVHBlas {
    uint32_t                 blasId      = 0u;
    std::vector<BVHTriangle> triangles;
    std::vector<uint32_t>    triIndices;
    std::vector<BVHNode>     nodes;
    glm::vec3                rootMin{ 0.0f };
    glm::vec3                rootMax{ 0.0f };
    uint32_t                 maxDepth    = 0u;
    float                    buildTimeMs = 0.0f;
};

struct TLASInstanceRuntime {
    uint32_t  instanceId   = 0u;
    uint32_t  blasId       = 0u;
    glm::mat4 transform    = glm::mat4(1.0f);
    glm::mat4 invTransform = glm::mat4(1.0f);
    glm::mat3 normalMat    = glm::mat3(1.0f);
    glm::vec3 worldMin{ 1e30f };
    glm::vec3 worldMax{ -1e30f };
    glm::vec3 centroid{ 0.0f };
};

struct RayHit {
    bool      hit        = false;
    float     t          = 1e30f;
    float     u          = 0.0f;
    float     v          = 0.0f;
    glm::vec3 position{ 0.0f };
    glm::vec3 normal{ 0.0f, 0.0f, 1.0f };
    uint32_t  instanceId = UINT32_MAX;
    uint32_t  blasId     = 0u;
    uint32_t  triIndex   = UINT32_MAX;
};

struct BVHStats {
    uint32_t blasCount         = 0u;
    uint32_t totalTriangles    = 0u;
    uint32_t totalBlasNodes    = 0u;
    uint32_t maxBlasDepth      = 0u;
    float    totalBlasBuildMs  = 0.0f;
    uint32_t tlasInstanceCount = 0u;
    uint32_t tlasNodeCount     = 0u;
    uint32_t tlasMaxDepth      = 0u;
    float    tlasBuildMs       = 0.0f;
    float    tlasRefitMs       = 0.0f;
};

class BVHBuilder {
public:
    static constexpr int   kSahBinCount  = 16;
    static constexpr float kSahCTrav     = 1.0f;
    static constexpr float kSahCIsect    = 1.0f;

    // Check VK_KHR_acceleration_structure + VK_KHR_ray_tracing_pipeline support
    static bool CheckHardwareRTSupport(VkPhysicalDevice physicalDevice);

    // Exact Kay-Kajiya Slab Ray-AABB intersection (returns tEnter on hit, or 1e30f on miss)
    static float IntersectRayAABB(
        const glm::vec3& rayOrigin,
        const glm::vec3& invDir,
        const glm::vec3& boxMin,
        const glm::vec3& boxMax,
        float tMin,
        float tMax
    ) noexcept;

    // Exact Moller-Trumbore Ray-Triangle intersection
    static bool IntersectRayTriangle(
        const glm::vec3& rayOrigin,
        const glm::vec3& rayDir,
        const BVHTriangle& tri,
        float tMin,
        float tMax,
        float& outT,
        float& outU,
        float& outV
    ) noexcept;

    void Init(VkDevice device, VkPhysicalDevice physicalDevice);
    void Cleanup();

    // Build 16-Bin SAH Bottom-Level Acceleration Structure (once per mesh)
    uint32_t BuildBLAS(VkCommandBuffer cmd, const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices);

    // Build 16-Bin SAH Top-Level Acceleration Structure over scene instances
    void BuildTLAS(VkCommandBuffer cmd, const std::vector<RTInstance>& instances);

    // Fast O(N) Bottom-Up TLAS Refit for animated / moving instances (zero re-partitioning!)
    bool RefitTLAS(const std::vector<RTInstance>& instances);

    // Legacy compatibility helper for test_raytracing.cpp
    void SimulateBuildTLASLoad(const std::vector<RTInstance>& instances);

    // Exact Front-to-Back Ordered Stack Ray Tracing Queries (0 heap allocations!)
    RayHit TraceRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin = 1e-4f, float tMax = 1e30f) const;
    bool   TraceRayAnyHit(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin = 1e-4f, float tMax = 1e30f) const;

    // Reference Brute-Force Ray Intersection (for formal equivalence & speedup verification)
    RayHit TraceRayBruteForce(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin = 1e-4f, float tMax = 1e30f) const;

    // Accessors for downstream Path Tracing (Fix-72), RT Shadows, and Acoustic Raytracing
    const BVHBlas*                         GetBLAS(uint32_t blasId) const;
    const std::vector<BVHNode>&            GetTLASNodes() const { return _tlasNodes; }
    const std::vector<TLASInstanceRuntime>& GetTLASInstances() const { return _tlasInstances; }
    BVHStats                               GetStats() const;
    std::string                            FormatStatsReport() const;

    static bool& AutoRefitEnabled();

private:
    static glm::vec3 SafeInvDir(const glm::vec3& d) noexcept;
    static float     SurfaceArea(const glm::vec3& bMin, const glm::vec3& bMax) noexcept;

    void buildBlasNodeSAH(BVHBlas& blas, uint32_t nodeIdx, uint32_t depth);
    void buildTlasNodeSAH(uint32_t nodeIdx, uint32_t depth);
    void traceBlas(const BVHBlas& blas, const glm::vec3& localO, const glm::vec3& localD,
                   const glm::vec3& localInvD, float tMin, float& bestT, float& bestU, float& bestV, uint32_t& bestTri) const;
    bool traceBlasAnyHit(const BVHBlas& blas, const glm::vec3& localO, const glm::vec3& localD,
                         const glm::vec3& localInvD, float tMin, float tMax) const;

    VkDevice         _device         = VK_NULL_HANDLE;
    VkPhysicalDevice _physicalDevice = VK_NULL_HANDLE;
    VkBuffer         _tlasBuffer     = VK_NULL_HANDLE;
    VkDeviceMemory   _tlasMemory     = VK_NULL_HANDLE;

    uint32_t                                   _nextBlasId = 1u;
    std::unordered_map<uint32_t, BVHBlas>      _blasMap;
    std::vector<TLASInstanceRuntime>           _tlasInstances;
    std::vector<uint32_t>                      _tlasInstIndices;
    std::vector<BVHNode>                       _tlasNodes;
    uint32_t                                   _tlasMaxDepth = 0u;
    float                                      _lastTlasBuildMs = 0.0f;
    float                                      _lastTlasRefitMs = 0.0f;
};

} // namespace Cogent::RayTracing
