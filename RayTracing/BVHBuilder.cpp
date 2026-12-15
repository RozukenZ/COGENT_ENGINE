#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "BVHBuilder.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <sstream>

namespace Cogent::RayTracing {

namespace {

struct SahBin {
    glm::vec3 bMin{ 1e30f };
    glm::vec3 bMax{ -1e30f };
    uint32_t  count = 0u;

    void grow(const glm::vec3& mn, const glm::vec3& mx) noexcept {
        bMin = glm::min(bMin, mn);
        bMax = glm::max(bMax, mx);
        ++count;
    }
};

inline void ComputeWorldAABBFromLocal(
    const glm::vec3& localMin,
    const glm::vec3& localMax,
    const glm::mat4& transform,
    glm::vec3& outWorldMin,
    glm::vec3& outWorldMax) noexcept
{
    glm::vec3 wMin(1e30f);
    glm::vec3 wMax(-1e30f);
    for (int i = 0; i < 8; ++i) {
        glm::vec3 corner(
            (i & 1) ? localMax.x : localMin.x,
            (i & 2) ? localMax.y : localMin.y,
            (i & 4) ? localMax.z : localMin.z
        );
        glm::vec3 wc = glm::vec3(transform * glm::vec4(corner, 1.0f));
        wMin = glm::min(wMin, wc);
        wMax = glm::max(wMax, wc);
    }
    outWorldMin = wMin;
    outWorldMax = wMax;
}

} // anonymous namespace

bool& BVHBuilder::AutoRefitEnabled() {
    static bool s_autoRefit = false; // 0 ms default when RT/PathTrace is OFF!
    return s_autoRefit;
}

bool BVHBuilder::CheckHardwareRTSupport(VkPhysicalDevice physicalDevice) {
    if (physicalDevice == VK_NULL_HANDLE) return false;
    uint32_t extensionCount = 0;
    vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, nullptr);

    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extensionCount, availableExtensions.data());

    bool hasAccelStruct = false;
    bool hasRTPipeline = false;
    for (const auto& extension : availableExtensions) {
        if (std::strcmp(extension.extensionName, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) == 0) {
            hasAccelStruct = true;
        }
        if (std::strcmp(extension.extensionName, VK_KHR_RAY_TRACING_PIPELINE_EXTENSION_NAME) == 0) {
            hasRTPipeline = true;
        }
    }
    return hasAccelStruct && hasRTPipeline;
}

glm::vec3 BVHBuilder::SafeInvDir(const glm::vec3& d) noexcept {
    auto invComp = [](float v) noexcept -> float {
        if (std::abs(v) > 1e-12f) return 1.0f / v;
        return (v >= 0.0f) ? 1e30f : -1e30f;
    };
    return glm::vec3(invComp(d.x), invComp(d.y), invComp(d.z));
}

float BVHBuilder::SurfaceArea(const glm::vec3& bMin, const glm::vec3& bMax) noexcept {
    glm::vec3 e = glm::max(bMax - bMin, glm::vec3(0.0f));
    return 2.0f * (e.x * e.y + e.y * e.z + e.z * e.x);
}

// ============================================================================
// Exact Kay-Kajiya Slab Ray-AABB Intersection
// ============================================================================
float BVHBuilder::IntersectRayAABB(
    const glm::vec3& rayOrigin,
    const glm::vec3& invDir,
    const glm::vec3& boxMin,
    const glm::vec3& boxMax,
    float tMin,
    float tMax) noexcept
{
    const float tx1 = (boxMin.x - rayOrigin.x) * invDir.x;
    const float tx2 = (boxMax.x - rayOrigin.x) * invDir.x;
    float tEnter = std::min(tx1, tx2);
    float tExit  = std::max(tx1, tx2);

    const float ty1 = (boxMin.y - rayOrigin.y) * invDir.y;
    const float ty2 = (boxMax.y - rayOrigin.y) * invDir.y;
    tEnter = std::max(tEnter, std::min(ty1, ty2));
    tExit  = std::min(tExit,  std::max(ty1, ty2));

    const float tz1 = (boxMin.z - rayOrigin.z) * invDir.z;
    const float tz2 = (boxMax.z - rayOrigin.z) * invDir.z;
    tEnter = std::max(tEnter, std::min(tz1, tz2));
    tExit  = std::min(tExit,  std::max(tz1, tz2));

    if (tExit >= std::max(tEnter, tMin) && tEnter <= tMax) {
        return std::max(tEnter, tMin);
    }
    return 1e30f;
}

// ============================================================================
// Exact Moller-Trumbore (1997) Ray-Triangle Intersection
// ============================================================================
bool BVHBuilder::IntersectRayTriangle(
    const glm::vec3& rayOrigin,
    const glm::vec3& rayDir,
    const BVHTriangle& tri,
    float tMin,
    float tMax,
    float& outT,
    float& outU,
    float& outV) noexcept
{
    const glm::vec3 pvec = glm::cross(rayDir, tri.e2);
    const float det = glm::dot(tri.e1, pvec);
    if (std::abs(det) < 1e-8f) return false;

    const float invDet = 1.0f / det;
    const glm::vec3 tvec = rayOrigin - tri.v0;
    const float u = glm::dot(tvec, pvec) * invDet;
    if (u < -1e-6f || u > 1.0f + 1e-6f) return false;

    const glm::vec3 qvec = glm::cross(tvec, tri.e1);
    const float v = glm::dot(rayDir, qvec) * invDet;
    if (v < -1e-6f || (u + v) > 1.0f + 1e-6f) return false;

    const float t = glm::dot(tri.e2, qvec) * invDet;
    if (t < tMin || t >= tMax) return false;

    outT = t;
    outU = std::clamp(u, 0.0f, 1.0f);
    outV = std::clamp(v, 0.0f, 1.0f - outU);
    return true;
}

void BVHBuilder::Init(VkDevice device, VkPhysicalDevice physicalDevice) {
    _device         = device;
    _physicalDevice = physicalDevice;
}

void BVHBuilder::Cleanup() {
    _blasMap.clear();
    _tlasInstances.clear();
    _tlasInstIndices.clear();
    _tlasNodes.clear();
    _tlasMaxDepth    = 0u;
    _lastTlasBuildMs = 0.0f;
    _lastTlasRefitMs = 0.0f;
    _nextBlasId      = 1u;
}

// ============================================================================
// 16-Bin Binned SAH BLAS Construction (Ingo Wald, 2007)
// ============================================================================
uint32_t BVHBuilder::BuildBLAS(VkCommandBuffer /*cmd*/, const std::vector<Vertex>& vertices, const std::vector<uint32_t>& indices) {
    auto t0 = std::chrono::high_resolution_clock::now();

    const uint32_t id = _nextBlasId++;
    BVHBlas blas{};
    blas.blasId = id;

    const size_t triCount = indices.size() / 3u;
    if (triCount == 0u || vertices.empty()) {
        _blasMap[id] = std::move(blas);
        return id;
    }

    blas.triangles.reserve(triCount);
    blas.triIndices.reserve(triCount);

    glm::vec3 rootMin(1e30f);
    glm::vec3 rootMax(-1e30f);

    for (size_t ti = 0; ti < triCount; ++ti) {
        const uint32_t i0 = indices[ti * 3 + 0];
        const uint32_t i1 = indices[ti * 3 + 1];
        const uint32_t i2 = indices[ti * 3 + 2];
        if (i0 >= vertices.size() || i1 >= vertices.size() || i2 >= vertices.size()) continue;

        BVHTriangle tri{};
        tri.v0       = vertices[i0].pos;
        tri.e1       = vertices[i1].pos - tri.v0;
        tri.e2       = vertices[i2].pos - tri.v0;
        tri.n0       = vertices[i0].normal;
        tri.n1       = vertices[i1].normal;
        tri.n2       = vertices[i2].normal;
        tri.centroid = (vertices[i0].pos + vertices[i1].pos + vertices[i2].pos) * (1.0f / 3.0f);
        tri.aabbMin  = glm::min(vertices[i0].pos, glm::min(vertices[i1].pos, vertices[i2].pos));
        tri.aabbMax  = glm::max(vertices[i0].pos, glm::max(vertices[i1].pos, vertices[i2].pos));
        tri.triIndex = static_cast<uint32_t>(ti);

        rootMin = glm::min(rootMin, tri.aabbMin);
        rootMax = glm::max(rootMax, tri.aabbMax);

        blas.triIndices.push_back(static_cast<uint32_t>(blas.triangles.size()));
        blas.triangles.push_back(tri);
    }

    if (blas.triangles.empty()) {
        _blasMap[id] = std::move(blas);
        return id;
    }

    blas.nodes.reserve(blas.triangles.size() * 2u);
    BVHNode root{};
    root.aabbMin   = rootMin;
    root.aabbMax   = rootMax;
    root.leftFirst = 0u;
    root.primCount = static_cast<uint32_t>(blas.triangles.size());
    blas.nodes.push_back(root);

    blas.rootMin  = rootMin;
    blas.rootMax  = rootMax;
    blas.maxDepth = 1u;

    buildBlasNodeSAH(blas, 0u, 1u);

    auto t1 = std::chrono::high_resolution_clock::now();
    blas.buildTimeMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    _blasMap[id] = std::move(blas);
    return id;
}

void BVHBuilder::buildBlasNodeSAH(BVHBlas& blas, uint32_t nodeIdx, uint32_t depth) {
    if (depth > blas.maxDepth) blas.maxDepth = depth;
    const uint32_t first = blas.nodes[nodeIdx].leftFirst;
    const uint32_t count = blas.nodes[nodeIdx].primCount;
    if (count <= 2u || depth >= 48u) return;

    // Compute centroid bounds for tight 16-bin partitioning
    glm::vec3 cMin(1e30f), cMax(-1e30f);
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec3& c = blas.triangles[blas.triIndices[first + i]].centroid;
        cMin = glm::min(cMin, c);
        cMax = glm::max(cMax, c);
    }

    const float parentArea = std::max(SurfaceArea(blas.nodes[nodeIdx].aabbMin, blas.nodes[nodeIdx].aabbMax), 1e-12f);
    const float leafCost   = static_cast<float>(count) * kSahCIsect;

    int   bestAxis  = -1;
    float bestSplit = 0.0f;
    float bestCost  = leafCost;

    for (int axis = 0; axis < 3; ++axis) {
        const float extent = cMax[axis] - cMin[axis];
        if (extent < 1e-6f) continue;

        std::array<SahBin, kSahBinCount> bins{};
        const float scale = static_cast<float>(kSahBinCount) / extent;

        for (uint32_t i = 0; i < count; ++i) {
            const auto& tri = blas.triangles[blas.triIndices[first + i]];
            int b = static_cast<int>((tri.centroid[axis] - cMin[axis]) * scale);
            b = std::clamp(b, 0, kSahBinCount - 1);
            bins[static_cast<size_t>(b)].grow(tri.aabbMin, tri.aabbMax);
        }

        // Prefix left sweep & suffix right sweep over the (kSahBinCount - 1) split planes
        std::array<float, kSahBinCount - 1>    leftArea{};
        std::array<uint32_t, kSahBinCount - 1> leftCount{};
        glm::vec3 lMin(1e30f), lMax(-1e30f);
        uint32_t lSum = 0u;
        for (int i = 0; i < kSahBinCount - 1; ++i) {
            if (bins[static_cast<size_t>(i)].count > 0u) {
                lMin = glm::min(lMin, bins[static_cast<size_t>(i)].bMin);
                lMax = glm::max(lMax, bins[static_cast<size_t>(i)].bMax);
                lSum += bins[static_cast<size_t>(i)].count;
            }
            leftCount[static_cast<size_t>(i)] = lSum;
            leftArea[static_cast<size_t>(i)]  = (lSum > 0u) ? SurfaceArea(lMin, lMax) : 0.0f;
        }

        glm::vec3 rMin(1e30f), rMax(-1e30f);
        uint32_t rSum = 0u;
        const float binWidth = extent / static_cast<float>(kSahBinCount);
        for (int i = kSahBinCount - 2; i >= 0; --i) {
            const auto& rb = bins[static_cast<size_t>(i + 1)];
            if (rb.count > 0u) {
                rMin = glm::min(rMin, rb.bMin);
                rMax = glm::max(rMax, rb.bMax);
                rSum += rb.count;
            }
            const uint32_t nA = leftCount[static_cast<size_t>(i)];
            const uint32_t nB = rSum;
            if (nA == 0u || nB == 0u) continue;
            const float sA = leftArea[static_cast<size_t>(i)];
            const float sB = SurfaceArea(rMin, rMax);
            // Exact Wald (2007) SAH cost: C(A,B) = C_trav + (S(A)/S(P))*N_A*C_isect + (S(B)/S(P))*N_B*C_isect
            const float cost = kSahCTrav + ((sA * static_cast<float>(nA) + sB * static_cast<float>(nB)) / parentArea) * kSahCIsect;
            if (cost < bestCost) {
                bestCost  = cost;
                bestAxis  = axis;
                bestSplit = cMin[axis] + static_cast<float>(i + 1) * binWidth;
            }
        }
    }

    if (bestAxis < 0) return; // Leaf is already optimal!

    // In-place Hoare partition around bestSplit
    uint32_t i = first;
    uint32_t j = first + count - 1u;
    while (i <= j) {
        if (blas.triangles[blas.triIndices[i]].centroid[bestAxis] < bestSplit) {
            ++i;
        } else {
            std::swap(blas.triIndices[i], blas.triIndices[j]);
            if (j == 0u) break;
            --j;
        }
    }

    const uint32_t leftCount = i - first;
    if (leftCount == 0u || leftCount == count) return;
    const uint32_t rightCount = count - leftCount;

    // Allocate contiguous child pair (leftIdx, leftIdx + 1)
    const uint32_t leftIdx  = static_cast<uint32_t>(blas.nodes.size());
    const uint32_t rightIdx = leftIdx + 1u;
    blas.nodes.emplace_back();
    blas.nodes.emplace_back();

    auto computeChildBounds = [&](uint32_t start, uint32_t cnt, glm::vec3& mn, glm::vec3& mx) {
        mn = glm::vec3(1e30f);
        mx = glm::vec3(-1e30f);
        for (uint32_t k = 0; k < cnt; ++k) {
            const auto& t = blas.triangles[blas.triIndices[start + k]];
            mn = glm::min(mn, t.aabbMin);
            mx = glm::max(mx, t.aabbMax);
        }
    };

    blas.nodes[leftIdx].leftFirst  = first;
    blas.nodes[leftIdx].primCount  = leftCount;
    computeChildBounds(first, leftCount, blas.nodes[leftIdx].aabbMin, blas.nodes[leftIdx].aabbMax);

    blas.nodes[rightIdx].leftFirst = i;
    blas.nodes[rightIdx].primCount = rightCount;
    computeChildBounds(i, rightCount, blas.nodes[rightIdx].aabbMin, blas.nodes[rightIdx].aabbMax);

    // Convert current node into interior node
    blas.nodes[nodeIdx].leftFirst = leftIdx;
    blas.nodes[nodeIdx].primCount = 0u;

    buildBlasNodeSAH(blas, leftIdx,  depth + 1u);
    buildBlasNodeSAH(blas, rightIdx, depth + 1u);
}

// ============================================================================
// 16-Bin Binned SAH TLAS Construction & O(N) Bottom-Up Refit
// ============================================================================
void BVHBuilder::BuildTLAS(VkCommandBuffer /*cmd*/, const std::vector<RTInstance>& instances) {
    auto t0 = std::chrono::high_resolution_clock::now();

    _tlasInstances.clear();
    _tlasInstIndices.clear();
    _tlasNodes.clear();
    _tlasMaxDepth = 0u;

    if (instances.empty()) {
        _lastTlasBuildMs = 0.0f;
        return;
    }

    _tlasInstances.reserve(instances.size());
    _tlasInstIndices.reserve(instances.size());

    glm::vec3 rootMin(1e30f), rootMax(-1e30f);
    for (const auto& inst : instances) {
        auto it = _blasMap.find(inst.blasId);
        if (it == _blasMap.end() || it->second.nodes.empty()) continue;

        TLASInstanceRuntime rt{};
        rt.instanceId   = inst.instanceId;
        rt.blasId       = inst.blasId;
        rt.transform    = inst.transform;
        rt.invTransform = glm::inverse(inst.transform);
        rt.normalMat    = glm::transpose(glm::mat3(rt.invTransform));
        ComputeWorldAABBFromLocal(it->second.rootMin, it->second.rootMax, inst.transform, rt.worldMin, rt.worldMax);
        rt.centroid     = 0.5f * (rt.worldMin + rt.worldMax);

        rootMin = glm::min(rootMin, rt.worldMin);
        rootMax = glm::max(rootMax, rt.worldMax);

        _tlasInstIndices.push_back(static_cast<uint32_t>(_tlasInstances.size()));
        _tlasInstances.push_back(rt);
    }

    if (_tlasInstances.empty()) {
        _lastTlasBuildMs = 0.0f;
        return;
    }

    _tlasNodes.reserve(_tlasInstances.size() * 2u);
    BVHNode root{};
    root.aabbMin   = rootMin;
    root.aabbMax   = rootMax;
    root.leftFirst = 0u;
    root.primCount = static_cast<uint32_t>(_tlasInstances.size());
    _tlasNodes.push_back(root);
    _tlasMaxDepth = 1u;

    buildTlasNodeSAH(0u, 1u);

    auto t1 = std::chrono::high_resolution_clock::now();
    _lastTlasBuildMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

void BVHBuilder::buildTlasNodeSAH(uint32_t nodeIdx, uint32_t depth) {
    if (depth > _tlasMaxDepth) _tlasMaxDepth = depth;
    const uint32_t first = _tlasNodes[nodeIdx].leftFirst;
    const uint32_t count = _tlasNodes[nodeIdx].primCount;
    if (count <= 1u || depth >= 32u) return;

    glm::vec3 cMin(1e30f), cMax(-1e30f);
    for (uint32_t i = 0; i < count; ++i) {
        const glm::vec3& c = _tlasInstances[_tlasInstIndices[first + i]].centroid;
        cMin = glm::min(cMin, c);
        cMax = glm::max(cMax, c);
    }

    const float parentArea = std::max(SurfaceArea(_tlasNodes[nodeIdx].aabbMin, _tlasNodes[nodeIdx].aabbMax), 1e-12f);
    int   bestAxis  = -1;
    float bestSplit = 0.0f;
    float bestCost  = static_cast<float>(count) * kSahCIsect;

    for (int axis = 0; axis < 3; ++axis) {
        const float extent = cMax[axis] - cMin[axis];
        if (extent < 1e-6f) continue;

        std::array<SahBin, kSahBinCount> bins{};
        const float scale = static_cast<float>(kSahBinCount) / extent;
        for (uint32_t i = 0; i < count; ++i) {
            const auto& inst = _tlasInstances[_tlasInstIndices[first + i]];
            int b = std::clamp(static_cast<int>((inst.centroid[axis] - cMin[axis]) * scale), 0, kSahBinCount - 1);
            bins[static_cast<size_t>(b)].grow(inst.worldMin, inst.worldMax);
        }

        std::array<float, kSahBinCount - 1>    leftArea{};
        std::array<uint32_t, kSahBinCount - 1> leftCount{};
        glm::vec3 lMin(1e30f), lMax(-1e30f);
        uint32_t lSum = 0u;
        for (int i = 0; i < kSahBinCount - 1; ++i) {
            if (bins[static_cast<size_t>(i)].count > 0u) {
                lMin = glm::min(lMin, bins[static_cast<size_t>(i)].bMin);
                lMax = glm::max(lMax, bins[static_cast<size_t>(i)].bMax);
                lSum += bins[static_cast<size_t>(i)].count;
            }
            leftCount[static_cast<size_t>(i)] = lSum;
            leftArea[static_cast<size_t>(i)]  = (lSum > 0u) ? SurfaceArea(lMin, lMax) : 0.0f;
        }

        glm::vec3 rMin(1e30f), rMax(-1e30f);
        uint32_t rSum = 0u;
        const float binWidth = extent / static_cast<float>(kSahBinCount);
        for (int i = kSahBinCount - 2; i >= 0; --i) {
            const auto& rb = bins[static_cast<size_t>(i + 1)];
            if (rb.count > 0u) {
                rMin = glm::min(rMin, rb.bMin);
                rMax = glm::max(rMax, rb.bMax);
                rSum += rb.count;
            }
            const uint32_t nA = leftCount[static_cast<size_t>(i)];
            const uint32_t nB = rSum;
            if (nA == 0u || nB == 0u) continue;
            const float cost = kSahCTrav + ((leftArea[static_cast<size_t>(i)] * static_cast<float>(nA)
                                           + SurfaceArea(rMin, rMax) * static_cast<float>(nB)) / parentArea) * kSahCIsect;
            if (cost < bestCost) {
                bestCost  = cost;
                bestAxis  = axis;
                bestSplit = cMin[axis] + static_cast<float>(i + 1) * binWidth;
            }
        }
    }

    // Fallback midpoint split on longest centroid axis if SAH tied for small TLAS counts
    if (bestAxis < 0) {
        glm::vec3 span = cMax - cMin;
        bestAxis = (span.y > span.x) ? ((span.z > span.y) ? 2 : 1) : ((span.z > span.x) ? 2 : 0);
        if (span[bestAxis] < 1e-6f) return;
        bestSplit = 0.5f * (cMin[bestAxis] + cMax[bestAxis]);
    }

    uint32_t i = first;
    uint32_t j = first + count - 1u;
    while (i <= j) {
        if (_tlasInstances[_tlasInstIndices[i]].centroid[bestAxis] < bestSplit) {
            ++i;
        } else {
            std::swap(_tlasInstIndices[i], _tlasInstIndices[j]);
            if (j == 0u) break;
            --j;
        }
    }

    const uint32_t leftCount = i - first;
    if (leftCount == 0u || leftCount == count) return;
    const uint32_t rightCount = count - leftCount;

    const uint32_t leftIdx  = static_cast<uint32_t>(_tlasNodes.size());
    const uint32_t rightIdx = leftIdx + 1u;
    _tlasNodes.emplace_back();
    _tlasNodes.emplace_back();

    auto computeBounds = [&](uint32_t start, uint32_t cnt, glm::vec3& mn, glm::vec3& mx) {
        mn = glm::vec3(1e30f);
        mx = glm::vec3(-1e30f);
        for (uint32_t k = 0; k < cnt; ++k) {
            const auto& inst = _tlasInstances[_tlasInstIndices[start + k]];
            mn = glm::min(mn, inst.worldMin);
            mx = glm::max(mx, inst.worldMax);
        }
    };

    _tlasNodes[leftIdx].leftFirst  = first;
    _tlasNodes[leftIdx].primCount  = leftCount;
    computeBounds(first, leftCount, _tlasNodes[leftIdx].aabbMin, _tlasNodes[leftIdx].aabbMax);

    _tlasNodes[rightIdx].leftFirst = i;
    _tlasNodes[rightIdx].primCount = rightCount;
    computeBounds(i, rightCount, _tlasNodes[rightIdx].aabbMin, _tlasNodes[rightIdx].aabbMax);

    _tlasNodes[nodeIdx].leftFirst = leftIdx;
    _tlasNodes[nodeIdx].primCount = 0u;

    buildTlasNodeSAH(leftIdx,  depth + 1u);
    buildTlasNodeSAH(rightIdx, depth + 1u);
}

bool BVHBuilder::RefitTLAS(const std::vector<RTInstance>& instances) {
    if (_tlasNodes.empty() || instances.size() != _tlasInstances.size()) {
        BuildTLAS(VK_NULL_HANDLE, instances);
        return !_tlasNodes.empty();
    }
    auto t0 = std::chrono::high_resolution_clock::now();

    for (size_t i = 0; i < instances.size(); ++i) {
        const auto& src = instances[i];
        auto& dst       = _tlasInstances[i];
        auto it = _blasMap.find(src.blasId);
        if (it == _blasMap.end() || it->second.nodes.empty()) continue;
        dst.instanceId   = src.instanceId;
        dst.blasId       = src.blasId;
        dst.transform    = src.transform;
        dst.invTransform = glm::inverse(src.transform);
        dst.normalMat    = glm::transpose(glm::mat3(dst.invTransform));
        ComputeWorldAABBFromLocal(it->second.rootMin, it->second.rootMax, src.transform, dst.worldMin, dst.worldMax);
        dst.centroid     = 0.5f * (dst.worldMin + dst.worldMax);
    }

    // Bottom-up reverse sweep: children always have index > parent!
    for (int ni = static_cast<int>(_tlasNodes.size()) - 1; ni >= 0; --ni) {
        auto& node = _tlasNodes[static_cast<size_t>(ni)];
        if (node.isLeaf()) {
            glm::vec3 mn(1e30f), mx(-1e30f);
            for (uint32_t k = 0; k < node.primCount; ++k) {
                const auto& inst = _tlasInstances[_tlasInstIndices[node.leftFirst + k]];
                mn = glm::min(mn, inst.worldMin);
                mx = glm::max(mx, inst.worldMax);
            }
            node.aabbMin = mn;
            node.aabbMax = mx;
        } else {
            const auto& L = _tlasNodes[node.leftFirst];
            const auto& R = _tlasNodes[node.leftFirst + 1u];
            node.aabbMin  = glm::min(L.aabbMin, R.aabbMin);
            node.aabbMax  = glm::max(L.aabbMax, R.aabbMax);
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    _lastTlasRefitMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return true;
}

void BVHBuilder::SimulateBuildTLASLoad(const std::vector<RTInstance>& instances) {
    BuildTLAS(VK_NULL_HANDLE, instances);
}

// ============================================================================
// Front-to-Back Ordered Stack Traversal (TLAS -> BLAS)
// ============================================================================
void BVHBuilder::traceBlas(
    const BVHBlas& blas,
    const glm::vec3& localO,
    const glm::vec3& localD,
    const glm::vec3& localInvD,
    float tMin,
    float& bestT,
    float& bestU,
    float& bestV,
    uint32_t& bestTri) const
{
    if (blas.nodes.empty()) return;
    if (IntersectRayAABB(localO, localInvD, blas.nodes[0].aabbMin, blas.nodes[0].aabbMax, tMin, bestT) >= bestT) {
        return;
    }

    uint32_t stack[64];
    int sp = 0;
    uint32_t cur = 0u;

    while (true) {
        const auto& node = blas.nodes[cur];
        if (node.isLeaf()) {
            for (uint32_t k = 0; k < node.primCount; ++k) {
                const uint32_t tIdx = blas.triIndices[node.leftFirst + k];
                float t = 0.0f, u = 0.0f, v = 0.0f;
                if (IntersectRayTriangle(localO, localD, blas.triangles[tIdx], tMin, bestT, t, u, v)) {
                    bestT   = t;
                    bestU   = u;
                    bestV   = v;
                    bestTri = tIdx;
                }
            }
            if (sp == 0) break;
            cur = stack[--sp];
        } else {
            const uint32_t leftIdx  = node.leftFirst;
            const uint32_t rightIdx = leftIdx + 1u;
            const float dL = IntersectRayAABB(localO, localInvD, blas.nodes[leftIdx].aabbMin,  blas.nodes[leftIdx].aabbMax,  tMin, bestT);
            const float dR = IntersectRayAABB(localO, localInvD, blas.nodes[rightIdx].aabbMin, blas.nodes[rightIdx].aabbMax, tMin, bestT);

            uint32_t nearIdx = leftIdx,  farIdx = rightIdx;
            float    nearD   = dL,       farD   = dR;
            if (dR < dL) {
                nearIdx = rightIdx; farIdx = leftIdx;
                nearD   = dR;       farD   = dL;
            }
            if (nearD >= bestT) {
                if (sp == 0) break;
                cur = stack[--sp];
            } else {
                cur = nearIdx;
                if (farD < bestT && sp < 64) {
                    stack[sp++] = farIdx;
                }
            }
        }
    }
}

bool BVHBuilder::traceBlasAnyHit(
    const BVHBlas& blas,
    const glm::vec3& localO,
    const glm::vec3& localD,
    const glm::vec3& localInvD,
    float tMin,
    float tMax) const
{
    if (blas.nodes.empty()) return false;
    if (IntersectRayAABB(localO, localInvD, blas.nodes[0].aabbMin, blas.nodes[0].aabbMax, tMin, tMax) >= tMax) {
        return false;
    }
    uint32_t stack[64];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        const auto& node = blas.nodes[stack[--sp]];
        if (node.isLeaf()) {
            for (uint32_t k = 0; k < node.primCount; ++k) {
                const uint32_t tIdx = blas.triIndices[node.leftFirst + k];
                float t = 0.0f, u = 0.0f, v = 0.0f;
                if (IntersectRayTriangle(localO, localD, blas.triangles[tIdx], tMin, tMax, t, u, v)) {
                    return true;
                }
            }
        } else {
            const uint32_t l = node.leftFirst;
            const uint32_t r = l + 1u;
            if (IntersectRayAABB(localO, localInvD, blas.nodes[l].aabbMin, blas.nodes[l].aabbMax, tMin, tMax) < tMax && sp < 64) {
                stack[sp++] = l;
            }
            if (IntersectRayAABB(localO, localInvD, blas.nodes[r].aabbMin, blas.nodes[r].aabbMax, tMin, tMax) < tMax && sp < 64) {
                stack[sp++] = r;
            }
        }
    }
    return false;
}

RayHit BVHBuilder::TraceRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin, float tMax) const {
    RayHit best{};
    best.t = tMax;
    if (_tlasNodes.empty()) return best;

    const glm::vec3 invDir = SafeInvDir(rayDir);
    if (IntersectRayAABB(rayOrigin, invDir, _tlasNodes[0].aabbMin, _tlasNodes[0].aabbMax, tMin, best.t) >= best.t) {
        return best;
    }

    uint32_t stack[64];
    int sp = 0;
    uint32_t cur = 0u;

    while (true) {
        const auto& node = _tlasNodes[cur];
        if (node.isLeaf()) {
            for (uint32_t k = 0; k < node.primCount; ++k) {
                const auto& inst = _tlasInstances[_tlasInstIndices[node.leftFirst + k]];
                if (IntersectRayAABB(rayOrigin, invDir, inst.worldMin, inst.worldMax, tMin, best.t) >= best.t) {
                    continue;
                }
                auto it = _blasMap.find(inst.blasId);
                if (it == _blasMap.end()) continue;

                // Keep localD unnormalized so object-space parameter `t` equals world-space `t`!
                const glm::vec3 localO    = glm::vec3(inst.invTransform * glm::vec4(rayOrigin, 1.0f));
                const glm::vec3 localD    = glm::vec3(inst.invTransform * glm::vec4(rayDir, 0.0f));
                const glm::vec3 localInvD = SafeInvDir(localD);

                float candT = best.t, candU = 0.0f, candV = 0.0f;
                uint32_t candTri = UINT32_MAX;
                traceBlas(it->second, localO, localD, localInvD, tMin, candT, candU, candV, candTri);

                if (candTri != UINT32_MAX && candT < best.t) {
                    const auto& tri = it->second.triangles[candTri];
                    const float w0  = 1.0f - candU - candV;
                    glm::vec3 nLocal = tri.n0 * w0 + tri.n1 * candU + tri.n2 * candV;
                    if (glm::dot(nLocal, nLocal) < 1e-8f) nLocal = glm::cross(tri.e1, tri.e2);
                    glm::vec3 nWorld = inst.normalMat * nLocal;
                    float nLen = glm::length(nWorld);

                    best.hit        = true;
                    best.t          = candT;
                    best.u          = candU;
                    best.v          = candV;
                    best.position   = rayOrigin + rayDir * candT;
                    best.normal     = (nLen > 1e-6f) ? (nWorld / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
                    best.instanceId = inst.instanceId;
                    best.blasId     = inst.blasId;
                    best.triIndex   = tri.triIndex;
                }
            }
            if (sp == 0) break;
            cur = stack[--sp];
        } else {
            const uint32_t leftIdx  = node.leftFirst;
            const uint32_t rightIdx = leftIdx + 1u;
            const float dL = IntersectRayAABB(rayOrigin, invDir, _tlasNodes[leftIdx].aabbMin,  _tlasNodes[leftIdx].aabbMax,  tMin, best.t);
            const float dR = IntersectRayAABB(rayOrigin, invDir, _tlasNodes[rightIdx].aabbMin, _tlasNodes[rightIdx].aabbMax, tMin, best.t);

            uint32_t nearIdx = leftIdx,  farIdx = rightIdx;
            float    nearD   = dL,       farD   = dR;
            if (dR < dL) {
                nearIdx = rightIdx; farIdx = leftIdx;
                nearD   = dR;       farD   = dL;
            }
            if (nearD >= best.t) {
                if (sp == 0) break;
                cur = stack[--sp];
            } else {
                cur = nearIdx;
                if (farD < best.t && sp < 64) {
                    stack[sp++] = farIdx;
                }
            }
        }
    }
    return best;
}

bool BVHBuilder::TraceRayAnyHit(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin, float tMax) const {
    if (_tlasNodes.empty()) return false;
    const glm::vec3 invDir = SafeInvDir(rayDir);
    if (IntersectRayAABB(rayOrigin, invDir, _tlasNodes[0].aabbMin, _tlasNodes[0].aabbMax, tMin, tMax) >= tMax) {
        return false;
    }
    uint32_t stack[64];
    int sp = 0;
    stack[sp++] = 0u;
    while (sp > 0) {
        const auto& node = _tlasNodes[stack[--sp]];
        if (node.isLeaf()) {
            for (uint32_t k = 0; k < node.primCount; ++k) {
                const auto& inst = _tlasInstances[_tlasInstIndices[node.leftFirst + k]];
                if (IntersectRayAABB(rayOrigin, invDir, inst.worldMin, inst.worldMax, tMin, tMax) >= tMax) continue;
                auto it = _blasMap.find(inst.blasId);
                if (it == _blasMap.end()) continue;
                const glm::vec3 localO    = glm::vec3(inst.invTransform * glm::vec4(rayOrigin, 1.0f));
                const glm::vec3 localD    = glm::vec3(inst.invTransform * glm::vec4(rayDir, 0.0f));
                const glm::vec3 localInvD = SafeInvDir(localD);
                if (traceBlasAnyHit(it->second, localO, localD, localInvD, tMin, tMax)) return true;
            }
        } else {
            const uint32_t l = node.leftFirst;
            const uint32_t r = l + 1u;
            if (IntersectRayAABB(rayOrigin, invDir, _tlasNodes[l].aabbMin, _tlasNodes[l].aabbMax, tMin, tMax) < tMax && sp < 64) {
                stack[sp++] = l;
            }
            if (IntersectRayAABB(rayOrigin, invDir, _tlasNodes[r].aabbMin, _tlasNodes[r].aabbMax, tMin, tMax) < tMax && sp < 64) {
                stack[sp++] = r;
            }
        }
    }
    return false;
}

RayHit BVHBuilder::TraceRayBruteForce(const glm::vec3& rayOrigin, const glm::vec3& rayDir, float tMin, float tMax) const {
    RayHit best{};
    best.t = tMax;
    for (const auto& inst : _tlasInstances) {
        auto it = _blasMap.find(inst.blasId);
        if (it == _blasMap.end()) continue;
        const glm::vec3 localO = glm::vec3(inst.invTransform * glm::vec4(rayOrigin, 1.0f));
        const glm::vec3 localD = glm::vec3(inst.invTransform * glm::vec4(rayDir, 0.0f));
        for (const auto& tri : it->second.triangles) {
            float t = 0.0f, u = 0.0f, v = 0.0f;
            if (IntersectRayTriangle(localO, localD, tri, tMin, best.t, t, u, v)) {
                const float w0 = 1.0f - u - v;
                glm::vec3 nLocal = tri.n0 * w0 + tri.n1 * u + tri.n2 * v;
                if (glm::dot(nLocal, nLocal) < 1e-8f) nLocal = glm::cross(tri.e1, tri.e2);
                glm::vec3 nWorld = inst.normalMat * nLocal;
                float nLen = glm::length(nWorld);

                best.hit        = true;
                best.t          = t;
                best.u          = u;
                best.v          = v;
                best.position   = rayOrigin + rayDir * t;
                best.normal     = (nLen > 1e-6f) ? (nWorld / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);
                best.instanceId = inst.instanceId;
                best.blasId     = inst.blasId;
                best.triIndex   = tri.triIndex;
            }
        }
    }
    return best;
}

const BVHBlas* BVHBuilder::GetBLAS(uint32_t blasId) const {
    auto it = _blasMap.find(blasId);
    return (it != _blasMap.end()) ? &it->second : nullptr;
}

BVHStats BVHBuilder::GetStats() const {
    BVHStats st{};
    st.blasCount = static_cast<uint32_t>(_blasMap.size());
    for (const auto& kv : _blasMap) {
        st.totalTriangles   += static_cast<uint32_t>(kv.second.triangles.size());
        st.totalBlasNodes   += static_cast<uint32_t>(kv.second.nodes.size());
        st.maxBlasDepth      = std::max(st.maxBlasDepth, kv.second.maxDepth);
        st.totalBlasBuildMs += kv.second.buildTimeMs;
    }
    st.tlasInstanceCount = static_cast<uint32_t>(_tlasInstances.size());
    st.tlasNodeCount     = static_cast<uint32_t>(_tlasNodes.size());
    st.tlasMaxDepth      = _tlasMaxDepth;
    st.tlasBuildMs       = _lastTlasBuildMs;
    st.tlasRefitMs       = _lastTlasRefitMs;
    return st;
}

std::string BVHBuilder::FormatStatsReport() const {
    BVHStats s = GetStats();
    char buf[320];
    snprintf(buf, sizeof(buf),
        "SAH-BVH [16-Bin Wald | AutoRefit=%d]: BLAS=%u (Tris=%u, Nodes=%u, MaxDepth=%u, Build=%.2f ms) | TLAS(Inst=%u, Nodes=%u, Depth=%u, Build=%.3f ms, Refit=%.3f ms)",
        AutoRefitEnabled() ? 1 : 0,
        s.blasCount, s.totalTriangles, s.totalBlasNodes, s.maxBlasDepth, s.totalBlasBuildMs,
        s.tlasInstanceCount, s.tlasNodeCount, s.tlasMaxDepth, s.tlasBuildMs, s.tlasRefitMs);
    return std::string(buf);
}

} // namespace Cogent::RayTracing
