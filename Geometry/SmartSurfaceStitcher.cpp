#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SmartSurfaceStitcher.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <numeric>
#include <utility>

namespace Cogent::Geometry {

namespace {

struct TileBox {
    size_t    actorIdx = 0;
    glm::vec3 bMin{0.0f};
    glm::vec3 bMax{0.0f};
    glm::vec3 color{1.0f};
    float     tolerance = 0.35f;
};

struct DSU {
    std::vector<int> parent;
    explicit DSU(size_t n) : parent(n) { std::iota(parent.begin(), parent.end(), 0); }
    int find(int x) { return (parent[x] == x) ? x : (parent[x] = find(parent[x])); }
    void unite(int a, int b) {
        a = find(a); b = find(b);
        if (a != b) parent[b] = a;
    }
};

// Emit a CCW quad (v0, v1, v2, v3) with outward normal n and world-aligned seamless UVs
void EmitQuad(std::vector<Vertex>& verts, std::vector<uint32_t>& indices,
              const glm::vec3& v0, const glm::vec3& v1,
              const glm::vec3& v2, const glm::vec3& v3,
              const glm::vec3& n, const glm::vec3& col) {
    uint32_t base = static_cast<uint32_t>(verts.size());

    auto uvFor = [&](const glm::vec3& p) -> glm::vec2 {
        glm::vec3 an = glm::abs(n);
        if (an.z >= an.x && an.z >= an.y) return glm::vec2(p.x * 0.5f, p.y * 0.5f);
        if (an.x >= an.y)                 return glm::vec2(p.y * 0.5f, p.z * 0.5f);
        return glm::vec2(p.x * 0.5f, p.z * 0.5f);
    };

    Vertex a{ v0, col, n, uvFor(v0) };
    Vertex b{ v1, col, n, uvFor(v1) };
    Vertex c{ v2, col, n, uvFor(v2) };
    Vertex d{ v3, col, n, uvFor(v3) };
    verts.push_back(a);
    verts.push_back(b);
    verts.push_back(c);
    verts.push_back(d);

    // Ensure CCW winding matches desired outward normal n
    glm::vec3 geomN = glm::cross(v1 - v0, v2 - v0);
    if (glm::dot(geomN, n) >= 0.0f) {
        indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
    } else {
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 1);
        indices.push_back(base + 0); indices.push_back(base + 3); indices.push_back(base + 2);
    }
}

// Checks whether a tile's axis-aligned face is hidden/occluded by touching or overlapping neighbors in the cluster
bool IsFaceHidden(const TileBox& tile, int faceDir, const std::vector<TileBox>& cluster, size_t selfLocalIdx) {
    constexpr float kPlaneEps = 0.06f;

    float u0 = 0, u1 = 0, v0 = 0, v1 = 0;
    if (faceDir == 0 || faceDir == 1) { // +X / -X -> face spans (Y, Z)
        u0 = tile.bMin.y; u1 = tile.bMax.y;
        v0 = tile.bMin.z; v1 = tile.bMax.z;
    } else if (faceDir == 2 || faceDir == 3) { // +Y / -Y -> face spans (X, Z)
        u0 = tile.bMin.x; u1 = tile.bMax.x;
        v0 = tile.bMin.z; v1 = tile.bMax.z;
    } else { // +Z / -Z -> face spans (X, Y)
        u0 = tile.bMin.x; u1 = tile.bMax.x;
        v0 = tile.bMin.y; v1 = tile.bMax.y;
    }

    const float faceArea = std::max(1e-5f, (u1 - u0) * (v1 - v0));
    float coveredArea = 0.0f;

    for (size_t j = 0; j < cluster.size(); ++j) {
        if (j == selfLocalIdx) continue;
        const TileBox& nb = cluster[j];

        bool touchesPlane = false;
        float nu0 = 0, nu1 = 0, nv0 = 0, nv1 = 0;

        if (faceDir == 0) { // +X face of tile at tile.bMax.x
            touchesPlane = (nb.bMin.x <= tile.bMax.x + kPlaneEps && nb.bMax.x >= tile.bMax.x + 0.01f);
            nu0 = nb.bMin.y; nu1 = nb.bMax.y; nv0 = nb.bMin.z; nv1 = nb.bMax.z;
        } else if (faceDir == 1) { // -X face of tile at tile.bMin.x
            touchesPlane = (nb.bMax.x >= tile.bMin.x - kPlaneEps && nb.bMin.x <= tile.bMin.x - 0.01f);
            nu0 = nb.bMin.y; nu1 = nb.bMax.y; nv0 = nb.bMin.z; nv1 = nb.bMax.z;
        } else if (faceDir == 2) { // +Y face
            touchesPlane = (nb.bMin.y <= tile.bMax.y + kPlaneEps && nb.bMax.y >= tile.bMax.y + 0.01f);
            nu0 = nb.bMin.x; nu1 = nb.bMax.x; nv0 = nb.bMin.z; nv1 = nb.bMax.z;
        } else if (faceDir == 3) { // -Y face
            touchesPlane = (nb.bMax.y >= tile.bMin.y - kPlaneEps && nb.bMin.y <= tile.bMin.y - 0.01f);
            nu0 = nb.bMin.x; nu1 = nb.bMax.x; nv0 = nb.bMin.z; nv1 = nb.bMax.z;
        } else if (faceDir == 4) { // +Z top face
            touchesPlane = (nb.bMin.z <= tile.bMax.z + kPlaneEps && nb.bMax.z >= tile.bMax.z + 0.01f);
            nu0 = nb.bMin.x; nu1 = nb.bMax.x; nv0 = nb.bMin.y; nv1 = nb.bMax.y;
        } else { // -Z bottom face
            touchesPlane = (nb.bMax.z >= tile.bMin.z - kPlaneEps && nb.bMin.z <= tile.bMin.z - 0.01f);
            nu0 = nb.bMin.x; nu1 = nb.bMax.x; nv0 = nb.bMin.y; nv1 = nb.bMax.y;
        }

        if (!touchesPlane) continue;
        float ovU = std::min(u1, nu1) - std::max(u0, nu0);
        float ovV = std::min(v1, nv1) - std::max(v0, nv0);
        if (ovU > 0.005f && ovV > 0.005f) {
            coveredArea += ovU * ovV;
            if (coveredArea >= faceArea * 0.88f) return true;
        }
    }
    return false;
}

void EmitTileFace(std::vector<Vertex>& verts, std::vector<uint32_t>& indices,
                  const TileBox& t, int faceDir, const glm::vec3& originOffset) {
    glm::vec3 mn = t.bMin - originOffset;
    glm::vec3 mx = t.bMax - originOffset;
    const glm::vec3& c = t.color;

    switch (faceDir) {
        case 0: // +X
            EmitQuad(verts, indices,
                {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mx.y, mx.z}, {mx.x, mn.y, mx.z},
                {1, 0, 0}, c);
            break;
        case 1: // -X
            EmitQuad(verts, indices,
                {mn.x, mx.y, mn.z}, {mn.x, mn.y, mn.z}, {mn.x, mn.y, mx.z}, {mn.x, mx.y, mx.z},
                {-1, 0, 0}, c);
            break;
        case 2: // +Y
            EmitQuad(verts, indices,
                {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z}, {mn.x, mx.y, mx.z}, {mx.x, mx.y, mx.z},
                {0, 1, 0}, c);
            break;
        case 3: // -Y
            EmitQuad(verts, indices,
                {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mn.y, mx.z}, {mn.x, mn.y, mx.z},
                {0, -1, 0}, c);
            break;
        case 4: // +Z (top)
            EmitQuad(verts, indices,
                {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z},
                {0, 0, 1}, c);
            break;
        case 5: // -Z (bottom)
            EmitQuad(verts, indices,
                {mn.x, mx.y, mn.z}, {mx.x, mx.y, mn.z}, {mx.x, mn.y, mn.z}, {mn.x, mn.y, mn.z},
                {0, 0, -1}, c);
            break;
    }
}

// Emits a seamless sloped bridge / connector deck between two tiles separated by a small gap <= stitchTolerance
uint32_t EmitSmartBridges(std::vector<Vertex>& verts, std::vector<uint32_t>& indices,
                          const std::vector<TileBox>& cluster, const glm::vec3& originOffset) {
    uint32_t bridgesAdded = 0;

    for (size_t i = 0; i < cluster.size(); ++i) {
        const TileBox& a = cluster[i];
        for (size_t j = 0; j < cluster.size(); ++j) {
            if (i == j) continue;
            const TileBox& b = cluster[j];
            float tol = std::max(a.tolerance, b.tolerance);

            // Check +X bridge from A.max.x -> B.min.x
            float gapX = b.bMin.x - a.bMax.x;
            if (gapX > 0.015f && gapX <= tol) {
                float y0 = std::max(a.bMin.y, b.bMin.y);
                float y1 = std::min(a.bMax.y, b.bMax.y);
                float dz = std::abs(a.bMax.z - b.bMax.z);
                if ((y1 - y0) >= 0.20f && dz <= 0.65f) {
                    glm::vec3 col = 0.5f * (a.color + b.color);
                    float x0 = a.bMax.x - originOffset.x;
                    float x1 = b.bMin.x - originOffset.x;
                    float ly0 = y0 - originOffset.y;
                    float ly1 = y1 - originOffset.y;
                    float zTop0 = a.bMax.z - originOffset.z;
                    float zTop1 = b.bMax.z - originOffset.z;
                    float zBot0 = std::min(a.bMin.z, b.bMin.z) - originOffset.z;

                    // Sloped top deck connecting A top -> B top smoothly!
                    glm::vec3 p0(x0, ly0, zTop0), p1(x1, ly0, zTop1), p2(x1, ly1, zTop1), p3(x0, ly1, zTop0);
                    glm::vec3 nTop = glm::normalize(glm::cross(p1 - p0, p3 - p0));
                    if (nTop.z < 0.0f) nTop = -nTop;
                    EmitQuad(verts, indices, p0, p1, p2, p3, nTop, col);

                    // Side skirts (-Y & +Y) so bridge is watertight
                    EmitQuad(verts, indices, {x0, ly0, zBot0}, {x1, ly0, zBot0}, {x1, ly0, zTop1}, {x0, ly0, zTop0}, {0, -1, 0}, col);
                    EmitQuad(verts, indices, {x1, ly1, zBot0}, {x0, ly1, zBot0}, {x0, ly1, zTop0}, {x1, ly1, zTop1}, {0,  1, 0}, col);
                    bridgesAdded += 3;
                }
            }

            // Check +Y bridge from A.max.y -> B.min.y
            float gapY = b.bMin.y - a.bMax.y;
            if (gapY > 0.015f && gapY <= tol) {
                float x0 = std::max(a.bMin.x, b.bMin.x);
                float x1 = std::min(a.bMax.x, b.bMax.x);
                float dz = std::abs(a.bMax.z - b.bMax.z);
                if ((x1 - x0) >= 0.20f && dz <= 0.65f) {
                    glm::vec3 col = 0.5f * (a.color + b.color);
                    float y0 = a.bMax.y - originOffset.y;
                    float y1 = b.bMin.y - originOffset.y;
                    float lx0 = x0 - originOffset.x;
                    float lx1 = x1 - originOffset.x;
                    float zTop0 = a.bMax.z - originOffset.z;
                    float zTop1 = b.bMax.z - originOffset.z;
                    float zBot0 = std::min(a.bMin.z, b.bMin.z) - originOffset.z;

                    glm::vec3 p0(lx0, y0, zTop0), p1(lx1, y0, zTop0), p2(lx1, y1, zTop1), p3(lx0, y1, zTop1);
                    glm::vec3 nTop = glm::normalize(glm::cross(p1 - p0, p3 - p0));
                    if (nTop.z < 0.0f) nTop = -nTop;
                    EmitQuad(verts, indices, p0, p1, p2, p3, nTop, col);

                    EmitQuad(verts, indices, {lx0, y1, zBot0}, {lx0, y0, zBot0}, {lx0, y0, zTop0}, {lx0, y1, zTop1}, {-1, 0, 0}, col);
                    EmitQuad(verts, indices, {lx1, y0, zBot0}, {lx1, y1, zBot0}, {lx1, y1, zTop1}, {lx1, y0, zTop0}, { 1, 0, 0}, col);
                    bridgesAdded += 3;
                }
            }
        }
    }
    return bridgesAdded;
}

const char* SurfaceTagName(SurfaceTagType t) {
    switch (t) {
        case SurfaceTagType::Ground: return "Ground";
        case SurfaceTagType::Water:  return "Water";
        case SurfaceTagType::Wall:   return "Wall";
        default:                     return "None";
    }
}

} // namespace

void SmartSurfaceStitcher::UnstitchAll(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    VkDevice dev = graphicsDevice.getDevice();
    if (dev != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(dev);
    }

    // 1. Remove generated stitched chunk actors
    gameObjects.erase(
        std::remove_if(gameObjects.begin(), gameObjects.end(),
            [](const GameObject& g) { return g.surface.isGeneratedChunk; }),
        gameObjects.end());

    // 2. Restore source tile actors back to editable visible + physics state
    for (auto& g : gameObjects) {
        if (g.surface.hiddenByStitch) {
            g.surface.hiddenByStitch = false;
            g.visible = true;
            g.physics.enabled = true;
        }
    }

    // 3. Clean GPU buffers inside owned mesh slots (keep vector indices stable so other meshIDs don't shift!)
    for (int slot : ownedMeshSlots) {
        if (slot >= 0 && static_cast<size_t>(slot) < meshes.size() && dev != VK_NULL_HANDLE) {
            meshes[slot].cleanup(dev);
        }
    }
    lastStats = {};
}

SurfaceStitchStats SmartSurfaceStitcher::RebuildAll(
    GraphicsDevice& graphicsDevice,
    std::vector<GameObject>& gameObjects,
    std::vector<Model>& meshes)
{
    auto t0 = std::chrono::steady_clock::now();

    // First cleanly unstitch any previous chunks (recycles ownedMeshSlots with zero leaks!)
    UnstitchAll(graphicsDevice, gameObjects, meshes);

    SurfaceStitchStats stats{};

    // Collect tagged source actors grouped by (SurfaceTagType, groupId)
    std::map<std::pair<int, int>, std::vector<TileBox>> buckets;
    for (size_t i = 0; i < gameObjects.size(); ++i) {
        const auto& g = gameObjects[i];
        if (g.surface.isGeneratedChunk) continue;
        if (g.surface.tag == SurfaceTagType::None || !g.surface.autoStitch) continue;
        if (g.meshID == MESH_EMPTY || g.isLight) continue;

        glm::vec3 bMin = g.aabbMin;
        glm::vec3 bMax = g.aabbMax;
        // Refresh AABB from mesh bounds if uninitialized
        if (g.meshID >= 0 && static_cast<size_t>(g.meshID) < meshes.size()) {
            GameObject tmp = g;
            tmp.updateWorldAABB(meshes[g.meshID].getLocalAabbMin(), meshes[g.meshID].getLocalAabbMax());
            bMin = tmp.aabbMin;
            bMax = tmp.aabbMax;
        }
        // Flat planes get a 0.20m slab thickness downward so their top matches exact Z
        if ((bMax.z - bMin.z) < 0.04f) {
            bMin.z = bMax.z - 0.20f;
        }

        TileBox tb{};
        tb.actorIdx  = i;
        tb.bMin      = bMin;
        tb.bMax      = bMax;
        tb.color     = glm::vec3(g.color);
        tb.tolerance = std::clamp(g.surface.stitchTolerance, 0.02f, 2.0f);
        buckets[{ static_cast<int>(g.surface.tag), g.surface.groupId }].push_back(tb);
        stats.sourceActors++;
    }

    int nextId = 0;
    for (const auto& g : gameObjects) nextId = std::max(nextId, g.id + 1);
    size_t nextRecycleSlot = 0;

    for (auto& [key, tiles] : buckets) {
        const SurfaceTagType tagType = static_cast<SurfaceTagType>(key.first);
        const int groupId = key.second;
        const size_t n = tiles.size();
        if (n < 2) continue; // Single tile already renders & collides cleanly as-is

        // Connected-component clustering via Union-Find (AABB expanded by stitchTolerance on XY & 0.70m on Z)
        DSU dsu(n);
        for (size_t i = 0; i < n; ++i) {
            for (size_t j = i + 1; j < n; ++j) {
                float tol = std::max(tiles[i].tolerance, tiles[j].tolerance);
                bool ovX = (tiles[i].bMin.x - tol <= tiles[j].bMax.x) && (tiles[i].bMax.x + tol >= tiles[j].bMin.x);
                bool ovY = (tiles[i].bMin.y - tol <= tiles[j].bMax.y) && (tiles[i].bMax.y + tol >= tiles[j].bMin.y);
                bool ovZ = (tiles[i].bMin.z - 0.70f <= tiles[j].bMax.z) && (tiles[i].bMax.z + 0.70f >= tiles[j].bMin.z);
                if (ovX && ovY && ovZ) {
                    dsu.unite(static_cast<int>(i), static_cast<int>(j));
                }
            }
        }

        std::map<int, std::vector<TileBox>> clusters;
        for (size_t i = 0; i < n; ++i) {
            clusters[dsu.find(static_cast<int>(i))].push_back(tiles[i]);
        }

        for (auto& [root, cluster] : clusters) {
            if (cluster.size() < 2) continue;
            stats.clustersBuilt++;

            // Compute cluster world bounding center so mesh coordinates stay centered around (0,0,0) for precision!
            glm::vec3 cMin( 1e9f), cMax(-1e9f);
            for (const auto& t : cluster) {
                cMin = glm::min(cMin, t.bMin);
                cMax = glm::max(cMax, t.bMax);
            }
            glm::vec3 originOffset = (cMin + cMax) * 0.5f;

            std::vector<Vertex>   verts;
            std::vector<uint32_t> indices;
            verts.reserve(cluster.size() * 16);
            indices.reserve(cluster.size() * 24);

            for (size_t ti = 0; ti < cluster.size(); ++ti) {
                for (int f = 0; f < 6; ++f) {
                    stats.rawFaces++;
                    if (IsFaceHidden(cluster[ti], f, cluster, ti)) {
                        stats.culledFaces++;
                        continue;
                    }
                    EmitTileFace(verts, indices, cluster[ti], f, originOffset);
                    stats.finalFaces++;
                }
            }

            uint32_t bridges = EmitSmartBridges(verts, indices, cluster, originOffset);
            stats.bridgeFacesAdded += bridges;
            stats.finalFaces       += bridges;
            stats.finalTriangles   += static_cast<uint32_t>(indices.size() / 3);

            if (verts.empty() || indices.empty()) continue;

            // Allocate or recycle a Model slot in engine's meshes[] array
            int targetMeshId = -1;
            if (nextRecycleSlot < ownedMeshSlots.size()) {
                targetMeshId = ownedMeshSlots[nextRecycleSlot++];
            } else {
                targetMeshId = static_cast<int>(meshes.size());
                meshes.emplace_back();
                ownedMeshSlots.push_back(targetMeshId);
                nextRecycleSlot = ownedMeshSlots.size();
            }
            meshes[targetMeshId].loadFromMesh(graphicsDevice, verts, indices);

            // Build unified stitched chunk GameObject
            const GameObject& rep = gameObjects[cluster[0].actorIdx];
            GameObject chunk{};
            chunk.id          = nextId++;
            chunk.meshID      = targetMeshId;
            chunk.name        = std::string("Stitched_") + SurfaceTagName(tagType) + "_G" + std::to_string(groupId) + "_" + std::to_string(stats.mergedChunks + 1);
            chunk.model       = glm::translate(glm::mat4(1.0f), originOffset);
            chunk.localModel  = chunk.model;
            chunk.prevModel   = chunk.model;
            chunk.color       = glm::vec4(1.0f); // Per-vertex colors already baked cleanly per tile!
            chunk.metallic    = rep.metallic;
            chunk.roughness   = rep.roughness;
            chunk.emissive    = rep.emissive;
            chunk.visible     = true;
            chunk.castShadows = (tagType != SurfaceTagType::Water);

            chunk.surface.tag              = tagType;
            chunk.surface.groupId          = groupId;
            chunk.surface.autoStitch       = true;
            chunk.surface.autoCollider     = rep.surface.autoCollider;
            chunk.surface.stitchTolerance  = rep.surface.stitchTolerance;
            chunk.surface.isGeneratedChunk = true;

            // Automatic Water Material + Universal Low-Spec RT Reflection!
            if (tagType == SurfaceTagType::Water) {
                chunk.metallic  = 0.88f;
                chunk.roughness = 0.05f;
                chunk.reflection.enabled = true;
                chunk.reflection.mode = GameObject::ReflectionMode::AutoUniversal;
                chunk.reflection.intensity = 1.25f;
                chunk.reflection.roughnessCutoff = 0.55f;
            } else {
                chunk.reflection = rep.reflection;
            }

            // Automatic Seam-Free Jolt MeshShape Auto-Collider!
            if (rep.surface.autoCollider) {
                chunk.physics.enabled    = true;
                chunk.physics.motionType = PhysicsMotionType::Static;
                chunk.physics.shapeType  = ColliderShapeType::Mesh;
                chunk.physics.friction   = (tagType == SurfaceTagType::Ground) ? 0.72f : 0.45f;
                chunk.physics.restitution = (tagType == SurfaceTagType::Ground) ? 0.25f : 0.15f;
                chunk.physics.isSensor   = (tagType == SurfaceTagType::Water);
                stats.autoCollidersGenerated++;
            } else {
                chunk.physics.enabled = false;
            }

            chunk.updateWorldAABB(meshes[targetMeshId].getLocalAabbMin(), meshes[targetMeshId].getLocalAabbMax());
            gameObjects.push_back(std::move(chunk));
            stats.mergedChunks++;

            // Non-destructively hide source tiles (reversible via UnstitchAll!)
            for (const auto& t : cluster) {
                auto& src = gameObjects[t.actorIdx];
                src.visible = false;
                src.physics.enabled = false;
                src.surface.hiddenByStitch = true;
            }
        }
    }

    if (stats.rawFaces > 0) {
        stats.cullRatioPct = 100.0f * static_cast<float>(stats.culledFaces) / static_cast<float>(stats.rawFaces);
    }
    stats.stitchTimeMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
    lastStats = stats;

    LOG_INFO("[SMART-SURFACE] Stitched " + std::to_string(stats.sourceActors) + " source tiles -> "
        + std::to_string(stats.mergedChunks) + " chunks | Culled " + std::to_string(stats.culledFaces)
        + "/" + std::to_string(stats.rawFaces) + " hidden faces (-" + std::to_string(static_cast<int>(stats.cullRatioPct))
        + "%) | Bridges=" + std::to_string(stats.bridgeFacesAdded)
        + " | AutoColliders=" + std::to_string(stats.autoCollidersGenerated)
        + " (" + std::to_string(stats.stitchTimeMs) + " ms).");
    return stats;
}

} // namespace Cogent::Geometry
