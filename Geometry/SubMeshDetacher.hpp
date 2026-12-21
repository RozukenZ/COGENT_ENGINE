#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../Core/Types.hpp"
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Cogent::Geometry {

// ============================================================================
// [FIX-104] Standalone SubMesh Extraction & Pivot Re-Centering
// Extracts any weapon / prop / accessory SubMesh from a rigged or multi-material
// model into an independent root actor (parentId = -1):
//   - Compact remapped vertex & index buffer (zero orphan vertices)
//   - Clears boneIndices=(-1,-1,-1,-1) & boneWeights=(0,0,0,0) (rigid standalone)
//   - Re-centers local pivot at SubMesh bounding center cLocal
//   - Transfers exact world transform: worldModel = parentActorModel * translate(cLocal)
//     so every vertex keeps its exact 3D world position (0.0000m drift)!
// ============================================================================
struct DetachedSubMeshResult {
    bool                  success       = false;
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    glm::vec3             localCenter   = glm::vec3(0.0f);
    glm::vec3             localAabbMin  = glm::vec3(0.0f);
    glm::vec3             localAabbMax  = glm::vec3(0.0f);
    glm::mat4             worldModel    = glm::mat4(1.0f);
    uint32_t              triangleCount = 0;
};

inline DetachedSubMeshResult ExtractSubMeshForStandaloneActor(
    const std::vector<Vertex>& srcVerts,
    const std::vector<uint32_t>& srcIndices,
    uint32_t firstIndex,
    uint32_t indexCount,
    const glm::mat4& parentActorModel)
{
    DetachedSubMeshResult res{};
    if (srcVerts.empty() || srcIndices.empty() || indexCount < 3u) return res;
    if (static_cast<size_t>(firstIndex) + static_cast<size_t>(indexCount) > srcIndices.size()) return res;

    // 1. Compact vertex remap (only vertices referenced by this SubMesh)
    std::unordered_map<uint32_t, uint32_t> remap;
    remap.reserve(indexCount);
    res.indices.reserve(indexCount);

    glm::vec3 minP(1e30f);
    glm::vec3 maxP(-1e30f);

    for (uint32_t k = 0; k < indexCount; ++k) {
        const uint32_t oldIdx = srcIndices[static_cast<size_t>(firstIndex) + k];
        if (oldIdx >= srcVerts.size()) continue;
        auto it = remap.find(oldIdx);
        uint32_t newIdx = 0;
        if (it == remap.end()) {
            newIdx = static_cast<uint32_t>(res.vertices.size());
            remap.emplace(oldIdx, newIdx);
            Vertex v = srcVerts[oldIdx];
            // Strip skeletal skin weights so detached weapon/prop acts as a clean standalone rigid mesh
            v.boneIndices = glm::ivec4(-1, -1, -1, -1);
            v.boneWeights = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);
            minP = glm::min(minP, v.pos);
            maxP = glm::max(maxP, v.pos);
            res.vertices.push_back(v);
        } else {
            newIdx = it->second;
        }
        res.indices.push_back(newIdx);
    }

    if (res.vertices.empty() || res.indices.size() < 3u) {
        res.vertices.clear();
        res.indices.clear();
        return res;
    }

    // 2. Re-center local pivot at SubMesh bounding center & compensate world transform
    res.localCenter  = 0.5f * (minP + maxP);
    res.localAabbMin = minP - res.localCenter;
    res.localAabbMax = maxP - res.localCenter;
    for (auto& v : res.vertices) {
        v.pos -= res.localCenter;
    }
    res.worldModel    = parentActorModel * glm::translate(glm::mat4(1.0f), res.localCenter);
    res.triangleCount = static_cast<uint32_t>(res.indices.size() / 3u);
    res.success       = true;
    return res;
}

} // namespace Cogent::Geometry
