#include "MeshEditor.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>
#include <glm/gtc/matrix_inverse.hpp>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::Geometry {

namespace {
struct QuantPosKey {
    int64_t x, y, z;
    bool operator==(const QuantPosKey& o) const { return x == o.x && y == o.y && z == o.z; }
    bool operator<(const QuantPosKey& o) const {
        if (x != o.x) return x < o.x;
        if (y != o.y) return y < o.y;
        return z < o.z;
    }
};

struct QuantPosHash {
    size_t operator()(const QuantPosKey& k) const {
        uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL
                   ^ static_cast<uint64_t>(k.y) * 19349663ULL
                   ^ static_cast<uint64_t>(k.z) * 83492791ULL;
        h ^= (h >> 33);
        return static_cast<size_t>(h);
    }
};

inline QuantPosKey quantizePos(const glm::vec3& p) {
    return {
        static_cast<int64_t>(std::llround(static_cast<double>(p.x) * 10000.0)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.y) * 10000.0)),
        static_cast<int64_t>(std::llround(static_cast<double>(p.z) * 10000.0))
    };
}

inline bool isFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

inline uint64_t packUndirectedEdge(uint32_t a, uint32_t b) {
    const uint32_t lo = (a < b) ? a : b;
    const uint32_t hi = (a < b) ? b : a;
    return (static_cast<uint64_t>(lo) << 32) | static_cast<uint64_t>(hi);
}
} // namespace

// ============================================================================
// EditableMesh Helpers & Validation
// ============================================================================

EditableMesh::ValidationReport EditableMesh::validate() const {
    ValidationReport rep{};
    for (const auto& v : vertices) {
        if (!isFiniteVec3(v.pos) || !isFiniteVec3(v.normal) || !std::isfinite(v.texCoord.x) || !std::isfinite(v.texCoord.y)) {
            rep.nanVertices++;
        }
    }
    const size_t nVerts = vertices.size();
    const size_t nTris = indices.size() / 3;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = indices[t * 3 + 0];
        const uint32_t i1 = indices[t * 3 + 1];
        const uint32_t i2 = indices[t * 3 + 2];
        if (i0 >= nVerts || i1 >= nVerts || i2 >= nVerts) {
            rep.outOfRangeIndices++;
            continue;
        }
        if (i0 == i1 || i1 == i2 || i2 == i0) {
            rep.degenerateTriangles++;
            continue;
        }
        const glm::vec3 e1 = vertices[i1].pos - vertices[i0].pos;
        const glm::vec3 e2 = vertices[i2].pos - vertices[i0].pos;
        if (glm::length(glm::cross(e1, e2)) < 1e-10f) {
            rep.degenerateTriangles++;
        }
    }
    return rep;
}

EditableMesh EditableMesh::MakeUnitQuad(float halfSize, float centerX) {
    EditableMesh m;
    const float h = std::max(0.01f, halfSize);
    auto mkV = [](glm::vec3 p, glm::vec2 uv) {
        Vertex v{};
        v.pos = p;
        v.color = glm::vec3(1.0f);
        v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
        v.texCoord = uv;
        return v;
    };
    m.vertices = {
        mkV({ centerX - h, -h, 0.0f }, { 0.0f, 0.0f }),
        mkV({ centerX + h, -h, 0.0f }, { 1.0f, 0.0f }),
        mkV({ centerX + h,  h, 0.0f }, { 1.0f, 1.0f }),
        mkV({ centerX - h,  h, 0.0f }, { 0.0f, 1.0f })
    };
    m.indices = { 0, 1, 2, 0, 2, 3 };
    return m;
}

EditableMesh EditableMesh::MakeUnitCube(const glm::vec3& center, float halfSize) {
    EditableMesh m;
    const float h = std::max(0.01f, halfSize);
    const glm::vec3 c = center;
    auto pushFace = [&](glm::vec3 p0, glm::vec3 p1, glm::vec3 p2, glm::vec3 p3, glm::vec3 n) {
        const uint32_t base = static_cast<uint32_t>(m.vertices.size());
        auto mk = [&](glm::vec3 p, glm::vec2 uv) {
            Vertex v{};
            v.pos = c + p;
            v.color = glm::vec3(1.0f);
            v.normal = n;
            v.texCoord = uv;
            return v;
        };
        m.vertices.push_back(mk(p0, {0, 0}));
        m.vertices.push_back(mk(p1, {1, 0}));
        m.vertices.push_back(mk(p2, {1, 1}));
        m.vertices.push_back(mk(p3, {0, 1}));
        m.indices.insert(m.indices.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
    };
    pushFace({-h,-h, h}, { h,-h, h}, { h, h, h}, {-h, h, h}, { 0, 0, 1}); // +Z
    pushFace({-h, h,-h}, { h, h,-h}, { h,-h,-h}, {-h,-h,-h}, { 0, 0,-1}); // -Z
    pushFace({ h,-h,-h}, { h, h,-h}, { h, h, h}, { h,-h, h}, { 1, 0, 0}); // +X
    pushFace({-h, h,-h}, {-h,-h,-h}, {-h,-h, h}, {-h, h, h}, {-1, 0, 0}); // -X
    pushFace({ h, h,-h}, {-h, h,-h}, {-h, h, h}, { h, h, h}, { 0, 1, 0}); // +Y
    pushFace({-h,-h,-h}, { h,-h,-h}, { h,-h, h}, {-h,-h, h}, { 0,-1, 0}); // -Y
    return m;
}

// ============================================================================
// Edit-Mode Deletion, Pruning, Normals & Tangents
// ============================================================================

size_t MeshEditor::PruneUnusedVertices(EditableMesh& mesh) {
    const size_t oldCount = mesh.vertices.size();
    std::vector<uint8_t> used(oldCount, 0u);
    for (uint32_t idx : mesh.indices) {
        if (idx < oldCount) used[idx] = 1u;
    }

    std::vector<uint32_t> remap(oldCount, 0u);
    std::vector<Vertex> newVerts;
    newVerts.reserve(oldCount);
    for (size_t i = 0; i < oldCount; ++i) {
        if (used[i]) {
            remap[i] = static_cast<uint32_t>(newVerts.size());
            newVerts.push_back(mesh.vertices[i]);
        }
    }
    for (uint32_t& idx : mesh.indices) {
        if (idx < oldCount) idx = remap[idx];
    }
    mesh.vertices.swap(newVerts);
    return oldCount - mesh.vertices.size();
}

size_t MeshEditor::DeleteFaces(EditableMesh& mesh, const std::vector<uint32_t>& faceIndices) {
    if (faceIndices.empty() || mesh.indices.size() < 3) return 0;
    const size_t nTris = mesh.indices.size() / 3;
    std::vector<uint8_t> kill(nTris, 0u);
    size_t deleted = 0;
    for (uint32_t f : faceIndices) {
        if (f < nTris && !kill[f]) {
            kill[f] = 1u;
            deleted++;
        }
    }
    if (deleted == 0) return 0;

    std::vector<uint32_t> newInds;
    newInds.reserve((nTris - deleted) * 3);
    for (size_t t = 0; t < nTris; ++t) {
        if (!kill[t]) {
            newInds.push_back(mesh.indices[t * 3 + 0]);
            newInds.push_back(mesh.indices[t * 3 + 1]);
            newInds.push_back(mesh.indices[t * 3 + 2]);
        }
    }
    mesh.indices.swap(newInds);
    PruneUnusedVertices(mesh);
    return deleted;
}

size_t MeshEditor::DeleteVertices(EditableMesh& mesh, const std::vector<uint32_t>& vertexIndices) {
    if (vertexIndices.empty() || mesh.vertices.empty()) return 0;
    std::vector<uint8_t> killV(mesh.vertices.size(), 0u);
    for (uint32_t v : vertexIndices) {
        if (v < killV.size()) killV[v] = 1u;
    }
    std::vector<uint32_t> facesToDel;
    const size_t nTris = mesh.indices.size() / 3;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = mesh.indices[t * 3 + 0];
        const uint32_t i1 = mesh.indices[t * 3 + 1];
        const uint32_t i2 = mesh.indices[t * 3 + 2];
        if ((i0 < killV.size() && killV[i0]) ||
            (i1 < killV.size() && killV[i1]) ||
            (i2 < killV.size() && killV[i2])) {
            facesToDel.push_back(static_cast<uint32_t>(t));
        }
    }
    return DeleteFaces(mesh, facesToDel);
}

size_t MeshEditor::DeleteEdges(EditableMesh& mesh, const std::vector<std::pair<uint32_t, uint32_t>>& edges) {
    if (edges.empty() || mesh.indices.size() < 3) return 0;
    std::unordered_set<uint64_t> killE;
    for (const auto& e : edges) killE.insert(packUndirectedEdge(e.first, e.second));

    std::vector<uint32_t> facesToDel;
    const size_t nTris = mesh.indices.size() / 3;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = mesh.indices[t * 3 + 0];
        const uint32_t i1 = mesh.indices[t * 3 + 1];
        const uint32_t i2 = mesh.indices[t * 3 + 2];
        if (killE.count(packUndirectedEdge(i0, i1)) ||
            killE.count(packUndirectedEdge(i1, i2)) ||
            killE.count(packUndirectedEdge(i2, i0))) {
            facesToDel.push_back(static_cast<uint32_t>(t));
        }
    }
    return DeleteFaces(mesh, facesToDel);
}

void MeshEditor::RecalculateNormals(EditableMesh& mesh, bool smooth) {
    const size_t nTris = mesh.indices.size() / 3;
    if (nTris == 0) return;

    if (!smooth) {
        std::vector<Vertex> flatVerts;
        std::vector<uint32_t> flatInds;
        flatVerts.reserve(nTris * 3);
        flatInds.reserve(nTris * 3);
        for (size_t t = 0; t < nTris; ++t) {
            Vertex v0 = mesh.vertices[mesh.indices[t * 3 + 0]];
            Vertex v1 = mesh.vertices[mesh.indices[t * 3 + 1]];
            Vertex v2 = mesh.vertices[mesh.indices[t * 3 + 2]];
            glm::vec3 fn = glm::cross(v1.pos - v0.pos, v2.pos - v0.pos);
            const float len = glm::length(fn);
            fn = (len > 1e-8f) ? (fn / len) : glm::vec3(0.0f, 0.0f, 1.0f);
            v0.normal = fn; v1.normal = fn; v2.normal = fn;
            const uint32_t base = static_cast<uint32_t>(flatVerts.size());
            flatVerts.push_back(v0);
            flatVerts.push_back(v1);
            flatVerts.push_back(v2);
            flatInds.insert(flatInds.end(), { base, base + 1, base + 2 });
        }
        mesh.vertices.swap(flatVerts);
        mesh.indices.swap(flatInds);
        return;
    }

    // Area-weighted smooth normal accumulation across coincident quantized positions
    std::unordered_map<QuantPosKey, glm::vec3, QuantPosHash> accum;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = mesh.indices[t * 3 + 0];
        const uint32_t i1 = mesh.indices[t * 3 + 1];
        const uint32_t i2 = mesh.indices[t * 3 + 2];
        const glm::vec3 fn = glm::cross(mesh.vertices[i1].pos - mesh.vertices[i0].pos,
                                        mesh.vertices[i2].pos - mesh.vertices[i0].pos);
        accum[quantizePos(mesh.vertices[i0].pos)] += fn;
        accum[quantizePos(mesh.vertices[i1].pos)] += fn;
        accum[quantizePos(mesh.vertices[i2].pos)] += fn;
    }
    for (auto& v : mesh.vertices) {
        const glm::vec3 s = accum[quantizePos(v.pos)];
        const float len = glm::length(s);
        v.normal = (len > 1e-8f) ? (s / len) : glm::vec3(0.0f, 0.0f, 1.0f);
    }
}

std::vector<glm::vec4> MeshEditor::ComputeTangents(const EditableMesh& mesh) {
    const size_t nVerts = mesh.vertices.size();
    std::vector<glm::vec3> tan1(nVerts, glm::vec3(0.0f));
    std::vector<glm::vec3> tan2(nVerts, glm::vec3(0.0f));

    const size_t nTris = mesh.indices.size() / 3;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = mesh.indices[t * 3 + 0];
        const uint32_t i1 = mesh.indices[t * 3 + 1];
        const uint32_t i2 = mesh.indices[t * 3 + 2];
        const glm::vec3& p0 = mesh.vertices[i0].pos;
        const glm::vec3& p1 = mesh.vertices[i1].pos;
        const glm::vec3& p2 = mesh.vertices[i2].pos;
        const glm::vec2& w0 = mesh.vertices[i0].texCoord;
        const glm::vec2& w1 = mesh.vertices[i1].texCoord;
        const glm::vec2& w2 = mesh.vertices[i2].texCoord;

        const glm::vec3 e1 = p1 - p0;
        const glm::vec3 e2 = p2 - p0;
        const float s1 = w1.x - w0.x, t1 = w1.y - w0.y;
        const float s2 = w2.x - w0.x, t2 = w2.y - w0.y;
        const float det = s1 * t2 - s2 * t1;
        if (std::abs(det) < 1e-8f) continue;
        const float invDet = 1.0f / det;
        const glm::vec3 sdir = (e1 * t2 - e2 * t1) * invDet;
        const glm::vec3 tdir = (e2 * s1 - e1 * s2) * invDet;

        tan1[i0] += sdir; tan1[i1] += sdir; tan1[i2] += sdir;
        tan2[i0] += tdir; tan2[i1] += tdir; tan2[i2] += tdir;
    }

    std::vector<glm::vec4> out(nVerts, glm::vec4(1.0f, 0.0f, 0.0f, 1.0f));
    for (size_t i = 0; i < nVerts; ++i) {
        const glm::vec3& n = mesh.vertices[i].normal;
        const glm::vec3& t = tan1[i];
        glm::vec3 ortho = t - n * glm::dot(n, t);
        const float len = glm::length(ortho);
        if (len > 1e-6f) {
            ortho /= len;
            const float w = (glm::dot(glm::cross(n, t), tan2[i]) < 0.0f) ? -1.0f : 1.0f;
            out[i] = glm::vec4(ortho, w);
        }
    }
    return out;
}

// ============================================================================
// Set Origin & Freeze / Apply Transforms
// ============================================================================

glm::vec3 MeshEditor::SetOrigin(EditableMesh& mesh, glm::mat4& actorModelMatrix, OriginMode mode) {
    if (mesh.vertices.empty()) return glm::vec3(0.0f);
    glm::vec3 localDelta(0.0f);

    if (mode == OriginMode::GeometryCenter) {
        glm::vec3 bMin( 1e30f), bMax(-1e30f);
        for (const auto& v : mesh.vertices) {
            bMin = glm::min(bMin, v.pos);
            bMax = glm::max(bMax, v.pos);
        }
        localDelta = 0.5f * (bMin + bMax);
    } else if (mode == OriginMode::CenterOfMass) {
        glm::vec3 weightedSum(0.0f);
        float totalArea = 0.0f;
        const size_t nTris = mesh.indices.size() / 3;
        for (size_t t = 0; t < nTris; ++t) {
            const glm::vec3& p0 = mesh.vertices[mesh.indices[t * 3 + 0]].pos;
            const glm::vec3& p1 = mesh.vertices[mesh.indices[t * 3 + 1]].pos;
            const glm::vec3& p2 = mesh.vertices[mesh.indices[t * 3 + 2]].pos;
            const float area = 0.5f * glm::length(glm::cross(p1 - p0, p2 - p0));
            weightedSum += ((p0 + p1 + p2) / 3.0f) * area;
            totalArea += area;
        }
        if (totalArea > 1e-8f) localDelta = weightedSum / totalArea;
    } else if (mode == OriginMode::WorldOrigin) {
        const glm::mat4 invM = glm::inverse(actorModelMatrix);
        localDelta = glm::vec3(invM * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f));
    }

    for (auto& v : mesh.vertices) {
        v.pos -= localDelta;
    }
    actorModelMatrix = actorModelMatrix * glm::translate(glm::mat4(1.0f), localDelta);
    return localDelta;
}

void MeshEditor::ApplyTransform(EditableMesh& mesh, glm::mat4& actorModelMatrix) {
    // Exact Freeze Transform: v' = M*v, n' = normalize((M^-1)^T * n), M <- I
    const glm::mat3 m3(actorModelMatrix);
    const float det3 = glm::determinant(m3);
    const glm::mat3 normalMat = (std::abs(det3) > 1e-8f) ? glm::inverseTranspose(m3) : glm::mat3(1.0f);

    for (auto& v : mesh.vertices) {
        v.pos = glm::vec3(actorModelMatrix * glm::vec4(v.pos, 1.0f));
        glm::vec3 nn = normalMat * v.normal;
        const float len = glm::length(nn);
        v.normal = (len > 1e-8f) ? (nn / len) : glm::vec3(0.0f, 0.0f, 1.0f);
    }

    // Preserve outward face winding if transform contained negative reflection scale!
    if (det3 < 0.0f) {
        const size_t nTris = mesh.indices.size() / 3;
        for (size_t t = 0; t < nTris; ++t) {
            std::swap(mesh.indices[t * 3 + 1], mesh.indices[t * 3 + 2]);
        }
    }

    actorModelMatrix = glm::mat4(1.0f);
}

// ============================================================================
// Mesh Merge & Separate by Loose Parts
// ============================================================================

EditableMesh MeshEditor::MergeMeshes(const std::vector<MeshTransformPair>& inputs) {
    EditableMesh merged;
    for (const auto& item : inputs) {
        EditableMesh copy = item.mesh;
        glm::mat4 m = item.worldMatrix;
        ApplyTransform(copy, m);
        const uint32_t vOff = static_cast<uint32_t>(merged.vertices.size());
        merged.vertices.insert(merged.vertices.end(), copy.vertices.begin(), copy.vertices.end());
        for (uint32_t idx : copy.indices) {
            merged.indices.push_back(vOff + idx);
        }
    }
    return merged;
}

std::vector<EditableMesh> MeshEditor::SeparateByLooseParts(const EditableMesh& mesh) {
    std::vector<EditableMesh> parts;
    const size_t nTris = mesh.indices.size() / 3;
    if (nTris == 0) return parts;

    // Map quantized 3D position -> list of triangles touching that spatial vertex
    std::unordered_map<QuantPosKey, std::vector<size_t>, QuantPosHash> posToTris;
    posToTris.reserve(mesh.vertices.size());
    for (size_t t = 0; t < nTris; ++t) {
        for (int k = 0; k < 3; ++k) {
            const uint32_t vi = mesh.indices[t * 3 + k];
            if (vi < mesh.vertices.size()) {
                posToTris[quantizePos(mesh.vertices[vi].pos)].push_back(t);
            }
        }
    }

    // BFS connected components across triangle adjacency
    std::vector<uint8_t> visited(nTris, 0u);
    std::queue<size_t> q;

    for (size_t startT = 0; startT < nTris; ++startT) {
        if (visited[startT]) continue;
        std::vector<size_t> compTris;
        visited[startT] = 1u;
        q.push(startT);

        while (!q.empty()) {
            const size_t cur = q.front();
            q.pop();
            compTris.push_back(cur);

            for (int k = 0; k < 3; ++k) {
                const uint32_t vi = mesh.indices[cur * 3 + k];
                if (vi >= mesh.vertices.size()) continue;
                auto it = posToTris.find(quantizePos(mesh.vertices[vi].pos));
                if (it == posToTris.end()) continue;
                for (size_t nbT : it->second) {
                    if (!visited[nbT]) {
                        visited[nbT] = 1u;
                        q.push(nbT);
                    }
                }
            }
        }

        // Extract standalone compacted EditableMesh for this loose component
        EditableMesh part;
        std::unordered_map<uint32_t, uint32_t> remap;
        part.indices.reserve(compTris.size() * 3);
        for (size_t t : compTris) {
            for (int k = 0; k < 3; ++k) {
                const uint32_t origIdx = mesh.indices[t * 3 + k];
                auto it = remap.find(origIdx);
                if (it == remap.end()) {
                    const uint32_t newIdx = static_cast<uint32_t>(part.vertices.size());
                    remap[origIdx] = newIdx;
                    part.vertices.push_back(mesh.vertices[origIdx]);
                    part.indices.push_back(newIdx);
                } else {
                    part.indices.push_back(it->second);
                }
            }
        }
        parts.push_back(std::move(part));
    }

    return parts;
}

// ============================================================================
// Non-Destructive Modifiers: Solidify, Mirror, Array, Subdivision
// ============================================================================

EditableMesh MeshEditor::ApplySolidify(const EditableMesh& src, const SolidifyModifierParams& params) {
    if (!params.enabled || src.empty() || std::abs(params.thickness) < 1e-6f) return src;

    const size_t nVerts = src.vertices.size();
    const size_t nTris  = src.indices.size() / 3;

    // 1. Compute smooth welded vertex normals so extrusion has no corner cracks
    std::unordered_map<QuantPosKey, glm::vec3, QuantPosHash> weldNorm;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = src.indices[t * 3 + 0];
        const uint32_t i1 = src.indices[t * 3 + 1];
        const uint32_t i2 = src.indices[t * 3 + 2];
        const glm::vec3 fn = glm::cross(src.vertices[i1].pos - src.vertices[i0].pos,
                                        src.vertices[i2].pos - src.vertices[i0].pos);
        weldNorm[quantizePos(src.vertices[i0].pos)] += fn;
        weldNorm[quantizePos(src.vertices[i1].pos)] += fn;
        weldNorm[quantizePos(src.vertices[i2].pos)] += fn;
    }

    EditableMesh out;
    out.vertices.reserve(nVerts * 2 + nTris * 4);
    out.indices.reserve(src.indices.size() * 3);

    // Front shell (original vertices & triangles)
    out.vertices.insert(out.vertices.end(), src.vertices.begin(), src.vertices.end());
    out.indices.insert(out.indices.end(), src.indices.begin(), src.indices.end());

    // Back shell (displaced along -n * d with inverted normal & flipped winding)
    const uint32_t backBase = static_cast<uint32_t>(nVerts);
    for (size_t i = 0; i < nVerts; ++i) {
        Vertex bv = src.vertices[i];
        glm::vec3 wn = weldNorm[quantizePos(bv.pos)];
        const float len = glm::length(wn);
        wn = (len > 1e-8f) ? (wn / len) : bv.normal;
        bv.pos -= wn * params.thickness;
        bv.normal = -bv.normal;
        out.vertices.push_back(bv);
    }
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = src.indices[t * 3 + 0];
        const uint32_t i1 = src.indices[t * 3 + 1];
        const uint32_t i2 = src.indices[t * 3 + 2];
        out.indices.push_back(backBase + i0);
        out.indices.push_back(backBase + i2);
        out.indices.push_back(backBase + i1);
    }

    // 2. Detect open boundary edges using quantized endpoints & stitch watertight rim quads!
    struct EdgeInfo {
        uint32_t vA = 0, vB = 0;
        int      count = 0;
    };
    using UndirQuantEdge = std::pair<QuantPosKey, QuantPosKey>;
    std::map<UndirQuantEdge, EdgeInfo> edgeMap;

    auto registerEdge = [&](uint32_t a, uint32_t b) {
        const QuantPosKey ka = quantizePos(src.vertices[a].pos);
        const QuantPosKey kb = quantizePos(src.vertices[b].pos);
        const UndirQuantEdge key = (ka < kb) ? UndirQuantEdge{ ka, kb } : UndirQuantEdge{ kb, ka };
        auto& info = edgeMap[key];
        info.vA = a;
        info.vB = b;
        info.count++;
    };

    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = src.indices[t * 3 + 0];
        const uint32_t i1 = src.indices[t * 3 + 1];
        const uint32_t i2 = src.indices[t * 3 + 2];
        registerEdge(i0, i1);
        registerEdge(i1, i2);
        registerEdge(i2, i0);
    }

    for (const auto& kv : edgeMap) {
        if (kv.second.count != 1) continue; // Interior shared edge
        const uint32_t aF = kv.second.vA;
        const uint32_t bF = kv.second.vB;
        const uint32_t aB = backBase + aF;
        const uint32_t bB = backBase + bF;

        Vertex vaF = out.vertices[aF];
        Vertex vbF = out.vertices[bF];
        Vertex vbB = out.vertices[bB];
        Vertex vaB = out.vertices[aB];

        // Outward rim normal: (bF - aF) x (aB - aF)
        glm::vec3 rn = glm::cross(vbF.pos - vaF.pos, vaB.pos - vaF.pos);
        const float rLen = glm::length(rn);
        rn = (rLen > 1e-8f) ? (rn / rLen) : glm::vec3(1.0f, 0.0f, 0.0f);
        vaF.normal = rn; vbF.normal = rn; vbB.normal = rn; vaB.normal = rn;

        const uint32_t rBase = static_cast<uint32_t>(out.vertices.size());
        out.vertices.push_back(vaF);
        out.vertices.push_back(vbF);
        out.vertices.push_back(vbB);
        out.vertices.push_back(vaB);
        out.indices.insert(out.indices.end(), { rBase, rBase + 2, rBase + 1, rBase, rBase + 3, rBase + 2 });
    }

    return out;
}

EditableMesh MeshEditor::ApplyMirror(const EditableMesh& src, const MirrorModifierParams& params) {
    if (!params.enabled || src.empty()) return src;
    EditableMesh cur = src;

    auto mirrorAxis = [&](int axis) {
        const size_t nVerts = cur.vertices.size();
        const size_t nTris  = cur.indices.size() / 3;
        const uint32_t base = static_cast<uint32_t>(nVerts);
        cur.vertices.reserve(nVerts * 2);
        cur.indices.reserve(cur.indices.size() * 2);

        const float pivot = params.offset[axis];
        for (size_t i = 0; i < nVerts; ++i) {
            Vertex mv = cur.vertices[i];
            mv.pos[axis]    = 2.0f * pivot - mv.pos[axis];
            mv.normal[axis] = -mv.normal[axis];
            cur.vertices.push_back(mv);
        }
        // Flip winding on mirrored half so faces keep outward normals!
        for (size_t t = 0; t < nTris; ++t) {
            const uint32_t i0 = cur.indices[t * 3 + 0];
            const uint32_t i1 = cur.indices[t * 3 + 1];
            const uint32_t i2 = cur.indices[t * 3 + 2];
            cur.indices.push_back(base + i0);
            cur.indices.push_back(base + i2);
            cur.indices.push_back(base + i1);
        }
    };

    if (params.mirrorX) mirrorAxis(0);
    if (params.mirrorY) mirrorAxis(1);
    if (params.mirrorZ) mirrorAxis(2);
    return cur;
}

EditableMesh MeshEditor::ApplyArray(const EditableMesh& src, const ArrayModifierParams& params) {
    if (!params.enabled || src.empty() || params.count <= 1) return src;
    const int cnt = std::clamp(params.count, 1, 64);

    EditableMesh out;
    out.vertices.reserve(src.vertices.size() * static_cast<size_t>(cnt));
    out.indices.reserve(src.indices.size() * static_cast<size_t>(cnt));

    for (int k = 0; k < cnt; ++k) {
        const glm::vec3 shift = params.offset * static_cast<float>(k);
        const uint32_t vOff = static_cast<uint32_t>(out.vertices.size());
        for (const auto& v : src.vertices) {
            Vertex nv = v;
            nv.pos += shift;
            out.vertices.push_back(nv);
        }
        for (uint32_t idx : src.indices) {
            out.indices.push_back(vOff + idx);
        }
    }
    return out;
}

EditableMesh MeshEditor::ApplySubdivision(const EditableMesh& src, const SubdivisionModifierParams& params) {
    if (!params.enabled || src.empty() || params.levels <= 0) return src;
    const int lvls = std::clamp(params.levels, 1, 3);
    const float smoothW = std::clamp(params.smoothFactor, 0.0f, 1.0f);

    EditableMesh cur = src;
    for (int lv = 0; lv < lvls; ++lv) {
        EditableMesh next;
        next.vertices = cur.vertices;
        const size_t nTris = cur.indices.size() / 3;
        next.indices.reserve(nTris * 12);

        std::unordered_map<uint64_t, uint32_t> midpointCache;
        auto getMidpoint = [&](uint32_t a, uint32_t b) -> uint32_t {
            const uint64_t key = packUndirectedEdge(a, b);
            auto it = midpointCache.find(key);
            if (it != midpointCache.end()) return it->second;

            const Vertex& va = cur.vertices[a];
            const Vertex& vb = cur.vertices[b];
            Vertex mid{};
            mid.pos      = 0.5f * (va.pos + vb.pos);
            mid.color    = 0.5f * (va.color + vb.color);
            mid.texCoord = 0.5f * (va.texCoord + vb.texCoord);
            glm::vec3 n  = va.normal + vb.normal;
            const float nLen = glm::length(n);
            mid.normal   = (nLen > 1e-8f) ? (n / nLen) : glm::vec3(0.0f, 0.0f, 1.0f);

            const uint32_t mIdx = static_cast<uint32_t>(next.vertices.size());
            next.vertices.push_back(mid);
            midpointCache[key] = mIdx;
            return mIdx;
        };

        for (size_t t = 0; t < nTris; ++t) {
            const uint32_t i0 = cur.indices[t * 3 + 0];
            const uint32_t i1 = cur.indices[t * 3 + 1];
            const uint32_t i2 = cur.indices[t * 3 + 2];
            const uint32_t m01 = getMidpoint(i0, i1);
            const uint32_t m12 = getMidpoint(i1, i2);
            const uint32_t m20 = getMidpoint(i2, i0);

            next.indices.insert(next.indices.end(), {
                i0,  m01, m20,
                m01, i1,  m12,
                m20, m12, i2,
                m01, m12, m20
            });
        }

        // Weighted Laplacian/Loop-style vertex smoothing on interior vertices
        if (smoothW > 1e-4f) {
            const size_t nv = next.vertices.size();
            std::vector<glm::vec3> sumNb(nv, glm::vec3(0.0f));
            std::vector<uint32_t>  cntNb(nv, 0u);
            const size_t nt = next.indices.size() / 3;
            for (size_t t = 0; t < nt; ++t) {
                const uint32_t a = next.indices[t * 3 + 0];
                const uint32_t b = next.indices[t * 3 + 1];
                const uint32_t c = next.indices[t * 3 + 2];
                sumNb[a] += next.vertices[b].pos + next.vertices[c].pos; cntNb[a] += 2;
                sumNb[b] += next.vertices[c].pos + next.vertices[a].pos; cntNb[b] += 2;
                sumNb[c] += next.vertices[a].pos + next.vertices[b].pos; cntNb[c] += 2;
            }
            const float alpha = 0.25f * smoothW;
            for (size_t i = 0; i < nv; ++i) {
                if (cntNb[i] > 0) {
                    const glm::vec3 avg = sumNb[i] / static_cast<float>(cntNb[i]);
                    next.vertices[i].pos = glm::mix(next.vertices[i].pos, avg, alpha);
                }
            }
        }

        cur = std::move(next);
    }

    RecalculateNormals(cur, smoothW > 0.1f);
    return cur;
}

EditableMesh MeshEditor::EvaluateModifierStack(const EditableMesh& baseMesh, const ModifierStackParams& stack) {
    EditableMesh cur = baseMesh;
    if (stack.solidify.enabled)    cur = ApplySolidify(cur, stack.solidify);
    if (stack.mirror.enabled)      cur = ApplyMirror(cur, stack.mirror);
    if (stack.array.enabled)       cur = ApplyArray(cur, stack.array);
    if (stack.subdivision.enabled) cur = ApplySubdivision(cur, stack.subdivision);
    return cur;
}

} // namespace Cogent::Geometry
