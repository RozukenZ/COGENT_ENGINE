#include "MeshSimplifier.hpp"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace Cogent::Geometry {

namespace {

// Compact symmetric 4x4 Quadric Matrix (10 unique doubles)
struct SymQuadric {
    double m[10] = { 0,0,0,0, 0,0,0, 0,0, 0 };

    // Build fundamental plane quadric K_p = p * p^T for plane (a,b,c,d)
    static SymQuadric FromPlane(double a, double b, double c, double d) {
        SymQuadric q;
        q.m[0] = a * a; q.m[1] = a * b; q.m[2] = a * c; q.m[3] = a * d;
                        q.m[4] = b * b; q.m[5] = b * c; q.m[6] = b * d;
                                        q.m[7] = c * c; q.m[8] = c * d;
                                                        q.m[9] = d * d;
        return q;
    }

    SymQuadric operator+(const SymQuadric& o) const {
        SymQuadric r;
        for (int i = 0; i < 10; ++i) r.m[i] = m[i] + o.m[i];
        return r;
    }

    SymQuadric& operator+=(const SymQuadric& o) {
        for (int i = 0; i < 10; ++i) m[i] += o.m[i];
        return *this;
    }

    // Evaluate quadric error v^T * Q * v for homogeneous point (x, y, z, 1)
    double evaluate(double x, double y, double z) const {
        double err = m[0]*x*x + 2.0*m[1]*x*y + 2.0*m[2]*x*z + 2.0*m[3]*x
                   + m[4]*y*y + 2.0*m[5]*y*z + 2.0*m[6]*y
                   + m[7]*z*z + 2.0*m[8]*z   + m[9];
        return (err < 0.0) ? 0.0 : err;
    }

    // Solve 3x3 linear system for optimal vertex position minimizing v^T Q v
    bool solveOptimal(glm::vec3& outPos) const {
        double a00 = m[0], a01 = m[1], a02 = m[2];
        double a11 = m[4], a12 = m[5], a22 = m[7];
        double det = a00 * (a11 * a22 - a12 * a12)
                   - a01 * (a01 * a22 - a12 * a02)
                   + a02 * (a01 * a12 - a11 * a02);
        if (std::abs(det) < 1e-9) return false;
        double invDet = 1.0 / det;
        double c00 =  (a11 * a22 - a12 * a12) * invDet;
        double c01 = -(a01 * a22 - a12 * a02) * invDet;
        double c02 =  (a01 * a12 - a11 * a02) * invDet;
        double c11 =  (a00 * a22 - a02 * a02) * invDet;
        double c12 = -(a00 * a12 - a01 * a02) * invDet;
        double c22 =  (a00 * a11 - a01 * a01) * invDet;

        double bx = -m[3], by = -m[6], bz = -m[8];
        double px = c00 * bx + c01 * by + c02 * bz;
        double py = c01 * bx + c11 * by + c12 * bz;
        double pz = c02 * bx + c12 * by + c22 * bz;
        if (!std::isfinite(px) || !std::isfinite(py) || !std::isfinite(pz)) return false;
        outPos = glm::vec3(static_cast<float>(px), static_cast<float>(py), static_cast<float>(pz));
        return true;
    }
};

struct QemVert {
    glm::vec3             pos{0.0f};
    glm::vec3             normal{0.0f, 0.0f, 1.0f};
    glm::vec2             uv{0.0f};
    glm::vec3             color{1.0f};
    SymQuadric            q{};
    std::vector<uint32_t> tris;
    uint32_t              version = 0;
    bool                  removed = false;
};

struct QemTri {
    uint32_t  v[3]    = { 0, 0, 0 };
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    bool      deleted = false;
};

struct EdgeCandidate {
    double    cost = 0.0;
    uint32_t  v0   = 0;
    uint32_t  v1   = 0;
    uint32_t  ver0 = 0;
    uint32_t  ver1 = 0;
    glm::vec3 targetPos{0.0f};
    bool operator>(const EdgeCandidate& o) const { return cost > o.cost; }
};

inline uint64_t PackEdgeKey(uint32_t a, uint32_t b) {
    if (a > b) std::swap(a, b);
    return (static_cast<uint64_t>(a) << 32u) | static_cast<uint64_t>(b);
}

} // anonymous namespace

SimplifiedMeshResult MeshSimplifier::SimplifyQEM(
    const std::vector<Vertex>&   inVertices,
    const std::vector<uint32_t>& inIndices,
    float                        targetRatio
) {
    SimplifiedMeshResult res{};
    res.inputTriangles = static_cast<uint32_t>(inIndices.size() / 3);
    if (inVertices.empty() || inIndices.size() < 3) return res;

    const float clampedRatio = std::clamp(targetRatio, 0.05f, 1.0f);
    if (clampedRatio >= 0.999f) {
        res.vertices = inVertices;
        res.indices  = inIndices;
        res.outputTriangles = res.inputTriangles;
        return res;
    }

    // 1. Weld coincident vertices (eliminates UV-seam tears during QEM collapse!)
    std::vector<QemVert> verts;
    std::vector<uint32_t> remap(inVertices.size(), 0u);
    struct PosKey { int64_t x, y, z; bool operator==(const PosKey& o) const { return x==o.x && y==o.y && z==o.z; } };
    struct PosHash {
        size_t operator()(const PosKey& k) const {
            uint64_t h = static_cast<uint64_t>(k.x) * 73856093ULL
                       ^ static_cast<uint64_t>(k.y) * 19349663ULL
                       ^ static_cast<uint64_t>(k.z) * 83492791ULL;
            return static_cast<size_t>(h);
        }
    };
    std::unordered_map<PosKey, uint32_t, PosHash> posMap;
    posMap.reserve(inVertices.size());

    for (size_t i = 0; i < inVertices.size(); ++i) {
        const auto& v = inVertices[i];
        PosKey key{
            static_cast<int64_t>(std::llround(static_cast<double>(v.pos.x) * 10000.0)),
            static_cast<int64_t>(std::llround(static_cast<double>(v.pos.y) * 10000.0)),
            static_cast<int64_t>(std::llround(static_cast<double>(v.pos.z) * 10000.0))
        };
        auto it = posMap.find(key);
        if (it != posMap.end()) {
            remap[i] = it->second;
        } else {
            uint32_t nid = static_cast<uint32_t>(verts.size());
            posMap[key] = nid;
            remap[i] = nid;
            QemVert qv{};
            qv.pos    = v.pos;
            qv.normal = v.normal;
            qv.uv     = v.texCoord;
            qv.color  = v.color;
            verts.push_back(std::move(qv));
        }
    }

    // 2. Build triangles & accumulate fundamental plane quadrics Q[v]
    std::vector<QemTri> tris;
    tris.reserve(res.inputTriangles);
    for (size_t t = 0; t + 2 < inIndices.size(); t += 3) {
        uint32_t i0 = remap[inIndices[t + 0]];
        uint32_t i1 = remap[inIndices[t + 1]];
        uint32_t i2 = remap[inIndices[t + 2]];
        if (i0 == i1 || i1 == i2 || i2 == i0) continue;

        glm::vec3 e1 = verts[i1].pos - verts[i0].pos;
        glm::vec3 e2 = verts[i2].pos - verts[i0].pos;
        glm::vec3 cr = glm::cross(e1, e2);
        float len = glm::length(cr);
        if (len < 1e-7f) continue;
        glm::vec3 n = cr / len;
        double d = -glm::dot(n, verts[i0].pos);
        SymQuadric qp = SymQuadric::FromPlane(n.x, n.y, n.z, d);

        uint32_t tid = static_cast<uint32_t>(tris.size());
        QemTri qt{};
        qt.v[0] = i0; qt.v[1] = i1; qt.v[2] = i2;
        qt.normal = n;
        tris.push_back(qt);

        verts[i0].q += qp; verts[i0].tris.push_back(tid);
        verts[i1].q += qp; verts[i1].tris.push_back(tid);
        verts[i2].q += qp; verts[i2].tris.push_back(tid);
    }

    // Helper: compute optimal contraction point & QEM cost for edge (a, b)
    auto makeEdgeCandidate = [&](uint32_t a, uint32_t b) -> EdgeCandidate {
        EdgeCandidate ec{};
        ec.v0 = a; ec.v1 = b;
        ec.ver0 = verts[a].version; ec.ver1 = verts[b].version;
        SymQuadric qSum = verts[a].q + verts[b].q;
        glm::vec3 optPos(0.0f);
        if (qSum.solveOptimal(optPos)) {
            // Guard against wild extrapolation far outside the edge segment
            float edgeLen = glm::length(verts[b].pos - verts[a].pos);
            glm::vec3 mid = 0.5f * (verts[a].pos + verts[b].pos);
            if (glm::length(optPos - mid) <= std::max(edgeLen * 1.25f, 0.05f)) {
                ec.targetPos = optPos;
                ec.cost = qSum.evaluate(optPos.x, optPos.y, optPos.z);
                return ec;
            }
        }
        // Fallback: best of {v0, v1, midpoint}
        glm::vec3 p0 = verts[a].pos;
        glm::vec3 p1 = verts[b].pos;
        glm::vec3 pm = 0.5f * (p0 + p1);
        double c0 = qSum.evaluate(p0.x, p0.y, p0.z);
        double c1 = qSum.evaluate(p1.x, p1.y, p1.z);
        double cm = qSum.evaluate(pm.x, pm.y, pm.z);
        if (cm <= c0 && cm <= c1) { ec.targetPos = pm; ec.cost = cm; }
        else if (c0 <= c1)        { ec.targetPos = p0; ec.cost = c0; }
        else                      { ec.targetPos = p1; ec.cost = c1; }
        return ec;
    };

    // 3. Populate min-heap with all unique edges
    std::priority_queue<EdgeCandidate, std::vector<EdgeCandidate>, std::greater<EdgeCandidate>> heap;
    std::unordered_map<uint64_t, uint8_t> seenEdges;
    seenEdges.reserve(tris.size() * 2);
    for (const auto& t : tris) {
        const uint32_t pairs[3][2] = { {t.v[0], t.v[1]}, {t.v[1], t.v[2]}, {t.v[2], t.v[0]} };
        for (int k = 0; k < 3; ++k) {
            uint64_t key = PackEdgeKey(pairs[k][0], pairs[k][1]);
            if (seenEdges.emplace(key, 1u).second) {
                heap.push(makeEdgeCandidate(pairs[k][0], pairs[k][1]));
            }
        }
    }

    // 4. Iteratively collapse lowest-cost edge until target triangle count is reached!
    uint32_t liveTris   = static_cast<uint32_t>(tris.size());
    const uint32_t targetTris = std::max<uint32_t>(4u, static_cast<uint32_t>(std::round(static_cast<double>(liveTris) * clampedRatio)));

    auto wouldFlipNormal = [&](uint32_t movedVert, uint32_t otherVert, const glm::vec3& newPos) -> bool {
        for (uint32_t tid : verts[movedVert].tris) {
            const auto& t = tris[tid];
            if (t.deleted) continue;
            if (t.v[0] == otherVert || t.v[1] == otherVert || t.v[2] == otherVert) continue;
            glm::vec3 p[3] = { verts[t.v[0]].pos, verts[t.v[1]].pos, verts[t.v[2]].pos };
            for (int k = 0; k < 3; ++k) if (t.v[k] == movedVert) p[k] = newPos;
            glm::vec3 cr = glm::cross(p[1] - p[0], p[2] - p[0]);
            float l = glm::length(cr);
            if (l < 1e-7f) return true;
            if (glm::dot(cr / l, t.normal) < 0.20f) return true;
        }
        return false;
    };

    double maxCost = 0.0;
    while (liveTris > targetTris && !heap.empty()) {
        EdgeCandidate ec = heap.top();
        heap.pop();

        if (verts[ec.v0].removed || verts[ec.v1].removed) continue;
        if (verts[ec.v0].version != ec.ver0 || verts[ec.v1].version != ec.ver1) continue;
        if (wouldFlipNormal(ec.v0, ec.v1, ec.targetPos) || wouldFlipNormal(ec.v1, ec.v0, ec.targetPos)) continue;

        // Collapse v1 into v0
        uint32_t keep = ec.v0;
        uint32_t drop = ec.v1;
        verts[keep].pos = ec.targetPos;
        verts[keep].uv  = 0.5f * (verts[keep].uv + verts[drop].uv);
        verts[keep].q  += verts[drop].q;
        verts[keep].version++;
        verts[drop].removed = true;
        if (ec.cost > maxCost) maxCost = ec.cost;

        // Remap drop's incident triangles onto keep & delete degenerate triangles
        for (uint32_t tid : verts[drop].tris) {
            auto& t = tris[tid];
            if (t.deleted) continue;
            bool touchesKeep = false;
            for (int k = 0; k < 3; ++k) {
                if (t.v[k] == keep) touchesKeep = true;
                if (t.v[k] == drop) t.v[k] = keep;
            }
            if (touchesKeep || t.v[0] == t.v[1] || t.v[1] == t.v[2] || t.v[2] == t.v[0]) {
                t.deleted = true;
                if (liveTris > 0) --liveTris;
            } else {
                verts[keep].tris.push_back(tid);
            }
        }
        verts[drop].tris.clear();

        // Update normals of surviving incident triangles & re-enqueue neighbor edges
        std::vector<uint32_t> cleanedTris;
        cleanedTris.reserve(verts[keep].tris.size());
        std::vector<uint32_t> neighbors;
        for (uint32_t tid : verts[keep].tris) {
            auto& t = tris[tid];
            if (t.deleted) continue;
            glm::vec3 cr = glm::cross(verts[t.v[1]].pos - verts[t.v[0]].pos, verts[t.v[2]].pos - verts[t.v[0]].pos);
            float l = glm::length(cr);
            if (l < 1e-7f) {
                t.deleted = true;
                if (liveTris > 0) --liveTris;
                continue;
            }
            t.normal = cr / l;
            cleanedTris.push_back(tid);
            for (int k = 0; k < 3; ++k) {
                if (t.v[k] != keep && !verts[t.v[k]].removed) {
                    if (std::find(neighbors.begin(), neighbors.end(), t.v[k]) == neighbors.end()) {
                        neighbors.push_back(t.v[k]);
                    }
                }
            }
        }
        verts[keep].tris = std::move(cleanedTris);
        for (uint32_t nb : neighbors) {
            heap.push(makeEdgeCandidate(keep, nb));
        }
    }

    // 5. Compact surviving mesh & compute smooth area-weighted vertex normals
    std::vector<int32_t> outMap(verts.size(), -1);
    res.vertices.reserve(verts.size());
    res.indices.reserve(liveTris * 3);

    for (const auto& t : tris) {
        if (t.deleted) continue;
        glm::vec3 e1 = verts[t.v[1]].pos - verts[t.v[0]].pos;
        glm::vec3 e2 = verts[t.v[2]].pos - verts[t.v[0]].pos;
        glm::vec3 fn = glm::cross(e1, e2);
        if (glm::dot(fn, fn) < 1e-12f) {
            res.degenerateTriangles++;
            continue;
        }
        for (int k = 0; k < 3; ++k) {
            uint32_t vi = t.v[k];
            if (outMap[vi] < 0) {
                outMap[vi] = static_cast<int32_t>(res.vertices.size());
                Vertex v{};
                v.pos      = verts[vi].pos;
                v.normal   = glm::vec3(0.0f);
                v.texCoord = verts[vi].uv;
                v.color    = verts[vi].color;
                res.vertices.push_back(v);
            }
            uint32_t outIdx = static_cast<uint32_t>(outMap[vi]);
            res.vertices[outIdx].normal += fn;
            res.indices.push_back(outIdx);
        }
    }

    for (auto& v : res.vertices) {
        float l = glm::length(v.normal);
        v.normal = (l > 1e-6f) ? (v.normal / l) : glm::vec3(0.0f, 0.0f, 1.0f);
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z) ||
            !std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z)) {
            res.nanCount++;
        }
    }

    res.outputTriangles = static_cast<uint32_t>(res.indices.size() / 3);
    res.maxQuadricError = static_cast<float>(maxCost);
    return res;
}

MeshLODChain MeshSimplifier::GenerateLODChain(
    const std::vector<Vertex>&   inVertices,
    const std::vector<uint32_t>& inIndices
) {
    MeshLODChain chain{};
    if (inVertices.empty() || inIndices.size() < 3) return chain;
    chain.levels[0] = SimplifyQEM(inVertices, inIndices, 1.00f);
    chain.levels[1] = SimplifyQEM(inVertices, inIndices, 0.50f);
    chain.levels[2] = SimplifyQEM(inVertices, inIndices, 0.25f);
    chain.levels[3] = SimplifyQEM(inVertices, inIndices, 0.10f);
    chain.valid = (chain.levels[0].outputTriangles > 0);
    return chain;
}

int MeshSimplifier::SelectLODLevel(float boundingRadius, float distanceToCamera, float verticalFovDeg) {
    const float dist = std::max(distanceToCamera, 0.05f);
    const float halfTan = std::tan(glm::radians(std::clamp(verticalFovDeg, 10.0f, 130.0f)) * 0.5f);
    const float screenFraction = boundingRadius / std::max(dist * halfTan, 1e-4f);
    if (screenFraction >= 0.40f) return 0;
    if (screenFraction >= 0.20f) return 1;
    if (screenFraction >= 0.08f) return 2;
    return 3;
}

void MeshSimplifier::BuildUVSphere(
    int                    stacks,
    int                    slices,
    float                  radius,
    std::vector<Vertex>&   outVertices,
    std::vector<uint32_t>& outIndices
) {
    outVertices.clear();
    outIndices.clear();
    constexpr float kPi = 3.14159265359f;
    stacks = std::max(4, stacks);
    slices = std::max(6, slices);

    for (int i = 0; i <= stacks; ++i) {
        float v = static_cast<float>(i) / static_cast<float>(stacks);
        float phi = v * kPi;
        for (int j = 0; j <= slices; ++j) {
            float u = static_cast<float>(j) / static_cast<float>(slices);
            float theta = u * 2.0f * kPi;
            glm::vec3 n(
                std::sin(phi) * std::cos(theta),
                std::sin(phi) * std::sin(theta),
                std::cos(phi)
            );
            Vertex vx{};
            vx.pos      = n * radius;
            vx.normal   = n;
            vx.texCoord = glm::vec2(u, v);
            vx.color    = glm::vec3(1.0f);
            outVertices.push_back(vx);
        }
    }

    const uint32_t stride = static_cast<uint32_t>(slices + 1);
    for (int i = 0; i < stacks; ++i) {
        for (int j = 0; j < slices; ++j) {
            uint32_t a = static_cast<uint32_t>(i) * stride + static_cast<uint32_t>(j);
            uint32_t b = a + stride;
            if (i != 0) {
                outIndices.push_back(a); outIndices.push_back(b); outIndices.push_back(a + 1);
            }
            if (i != stacks - 1) {
                outIndices.push_back(a + 1); outIndices.push_back(b); outIndices.push_back(b + 1);
            }
        }
    }
}

} // namespace Cogent::Geometry
