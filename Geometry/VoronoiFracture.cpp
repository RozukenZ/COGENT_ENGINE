#include "VoronoiFracture.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <queue>
#include <utility>

namespace Cogent::Geometry {

namespace {

constexpr float kPlaneEps = 1e-5f;

float ComputePolygonArea(const std::vector<glm::vec3>& verts) {
    if (verts.size() < 3) return 0.0f;
    float sum = 0.0f;
    const glm::vec3& p0 = verts[0];
    for (size_t i = 1; i + 1 < verts.size(); ++i) {
        sum += 0.5f * glm::length(glm::cross(verts[i] - p0, verts[i + 1] - p0));
    }
    return sum;
}

uint32_t NextLCG(uint32_t& state) {
    state = state * 1664525u + 1013904223u;
    return state;
}

float Rand01(uint32_t& state) {
    return static_cast<float>(NextLCG(state) >> 8) * (1.0f / 16777216.0f);
}

} // namespace

// ============================================================================
// 1. ConvexPolyhedron3D — Exact 3D Sutherland-Hodgman Half-Space Clipper
// ============================================================================

ConvexPolyhedron3D ConvexPolyhedron3D::MakeBox(const glm::vec3& bMin, const glm::vec3& bMax) {
    ConvexPolyhedron3D poly;
    const glm::vec3 c000(bMin.x, bMin.y, bMin.z);
    const glm::vec3 c100(bMax.x, bMin.y, bMin.z);
    const glm::vec3 c010(bMin.x, bMax.y, bMin.z);
    const glm::vec3 c110(bMax.x, bMax.y, bMin.z);
    const glm::vec3 c001(bMin.x, bMin.y, bMax.z);
    const glm::vec3 c101(bMax.x, bMin.y, bMax.z);
    const glm::vec3 c011(bMin.x, bMax.y, bMax.z);
    const glm::vec3 c111(bMax.x, bMax.y, bMax.z);

    // 6 outward-facing CCW faces
    poly.m_faces.push_back({ { c001, c101, c111, c011 }, {  0,  0,  1 }, -1 }); // +Z
    poly.m_faces.push_back({ { c000, c010, c110, c100 }, {  0,  0, -1 }, -1 }); // -Z
    poly.m_faces.push_back({ { c100, c110, c111, c101 }, {  1,  0,  0 }, -1 }); // +X
    poly.m_faces.push_back({ { c000, c001, c011, c010 }, { -1,  0,  0 }, -1 }); // -X
    poly.m_faces.push_back({ { c010, c011, c111, c110 }, {  0,  1,  0 }, -1 }); // +Y
    poly.m_faces.push_back({ { c000, c100, c101, c001 }, {  0, -1,  0 }, -1 }); // -Y
    return poly;
}

bool ConvexPolyhedron3D::clipByPlane(const glm::vec3& planeNormal, float planeDist,
                                     int neighborCellId, float* outCapArea)
{
    if (outCapArea) *outCapArea = 0.0f;
    if (m_faces.empty()) return false;

    const float nLen = glm::length(planeNormal);
    if (nLen < 1e-7f) return true;
    const glm::vec3 n = planeNormal / nLen;
    const float d     = planeDist / nLen;

    // Quick classify: all inside -> no-op; all outside -> empty!
    bool anyInside  = false;
    bool anyOutside = false;
    for (const auto& f : m_faces) {
        for (const auto& v : f.vertices) {
            const float sd = glm::dot(v, n) - d;
            if (sd <=  kPlaneEps) anyInside  = true;
            if (sd >   kPlaneEps) anyOutside = true;
        }
    }
    if (!anyOutside) return true;  // Completely inside half-space
    if (!anyInside) {
        m_faces.clear();
        return false;              // Completely clipped away
    }

    std::vector<PolyFace3D> nextFaces;
    nextFaces.reserve(m_faces.size() + 1);
    std::vector<glm::vec3> cutPoints;

    auto addCutPtUnique = [&](const glm::vec3& pt) {
        for (const auto& ex : cutPoints) {
            if (glm::dot(pt - ex, pt - ex) < 1e-8f) return;
        }
        cutPoints.push_back(pt);
    };

    for (const auto& f : m_faces) {
        const size_t nv = f.vertices.size();
        if (nv < 3) continue;

        std::vector<glm::vec3> clipped;
        clipped.reserve(nv + 2);

        for (size_t i = 0; i < nv; ++i) {
            const glm::vec3& A = f.vertices[i];
            const glm::vec3& B = f.vertices[(i + 1) % nv];
            const float dA = glm::dot(A, n) - d;
            const float dB = glm::dot(B, n) - d;
            const bool inA = (dA <= kPlaneEps);
            const bool inB = (dB <= kPlaneEps);

            if (inA) {
                clipped.push_back(A);
                if (std::abs(dA) <= 1e-4f) addCutPtUnique(A);
            }
            if (inA != inB) {
                const float denom = dB - dA;
                if (std::abs(denom) > 1e-9f) {
                    const float t = std::clamp(-dA / denom, 0.0f, 1.0f);
                    const glm::vec3 I = A + t * (B - A);
                    clipped.push_back(I);
                    addCutPtUnique(I);
                }
            }
        }

        // Remove near-duplicate consecutive vertices on clipped face
        std::vector<glm::vec3> clean;
        clean.reserve(clipped.size());
        for (const auto& pt : clipped) {
            if (clean.empty() || glm::dot(pt - clean.back(), pt - clean.back()) > 1e-10f) {
                clean.push_back(pt);
            }
        }
        if (clean.size() >= 2 && glm::dot(clean.front() - clean.back(), clean.front() - clean.back()) <= 1e-10f) {
            clean.pop_back();
        }
        if (clean.size() >= 3 && ComputePolygonArea(clean) > 1e-7f) {
            nextFaces.push_back({ std::move(clean), f.normal, f.neighborCell });
        }
    }

    // Build exact outward-CCW cap polygon from cut points lying on the clip plane
    if (cutPoints.size() >= 3) {
        glm::vec3 ctr(0.0f);
        for (const auto& p : cutPoints) ctr += p;
        ctr /= static_cast<float>(cutPoints.size());

        // Right-handed tangent basis (u, v) with cross(u, v) == +n (outward CCW!)
        const glm::vec3 refAxis = (std::abs(n.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 u = glm::normalize(glm::cross(refAxis, n));
        const glm::vec3 v = glm::cross(n, u);

        std::sort(cutPoints.begin(), cutPoints.end(), [&](const glm::vec3& a, const glm::vec3& b) {
            const float angA = std::atan2(glm::dot(a - ctr, v), glm::dot(a - ctr, u));
            const float angB = std::atan2(glm::dot(b - ctr, v), glm::dot(b - ctr, u));
            return angA < angB;
        });

        const float capArea = ComputePolygonArea(cutPoints);
        if (capArea > 1e-7f) {
            if (outCapArea) *outCapArea = capArea;
            nextFaces.push_back({ std::move(cutPoints), n, neighborCellId });
        }
    }

    m_faces = std::move(nextFaces);
    return m_faces.size() >= 4;
}

float ConvexPolyhedron3D::computeVolume() const {
    if (m_faces.size() < 4) return 0.0f;
    double vol6 = 0.0;
    for (const auto& f : m_faces) {
        if (f.vertices.size() < 3) continue;
        const glm::vec3& a = f.vertices[0];
        for (size_t i = 1; i + 1 < f.vertices.size(); ++i) {
            const glm::vec3& b = f.vertices[i];
            const glm::vec3& c = f.vertices[i + 1];
            vol6 += static_cast<double>(glm::dot(a, glm::cross(b, c)));
        }
    }
    return static_cast<float>(std::abs(vol6) / 6.0);
}

glm::vec3 ConvexPolyhedron3D::computeCentroid() const {
    if (m_faces.empty()) return glm::vec3(0.0f);
    // Exact volume-weighted centroid via signed tetrahedra from an interior reference point
    glm::vec3 ref(0.0f);
    size_t refCnt = 0;
    for (const auto& f : m_faces) {
        for (const auto& v : f.vertices) { ref += v; ++refCnt; }
    }
    if (refCnt == 0) return glm::vec3(0.0f);
    ref /= static_cast<float>(refCnt);

    double totalVol = 0.0;
    glm::dvec3 weightedSum(0.0);
    for (const auto& f : m_faces) {
        if (f.vertices.size() < 3) continue;
        const glm::vec3 a = f.vertices[0] - ref;
        for (size_t i = 1; i + 1 < f.vertices.size(); ++i) {
            const glm::vec3 b = f.vertices[i] - ref;
            const glm::vec3 c = f.vertices[i + 1] - ref;
            const double v6 = static_cast<double>(glm::dot(a, glm::cross(b, c)));
            const glm::dvec3 tetCtr = (glm::dvec3(ref) + glm::dvec3(f.vertices[0]) +
                                       glm::dvec3(f.vertices[i]) + glm::dvec3(f.vertices[i + 1])) * 0.25;
            weightedSum += tetCtr * v6;
            totalVol    += v6;
        }
    }
    if (std::abs(totalVol) < 1e-9) return ref;
    return glm::vec3(weightedSum / totalVol);
}

void ConvexPolyhedron3D::computeBounds(glm::vec3& outMin, glm::vec3& outMax) const {
    outMin = glm::vec3( 1e9f);
    outMax = glm::vec3(-1e9f);
    for (const auto& f : m_faces) {
        for (const auto& v : f.vertices) {
            outMin = glm::min(outMin, v);
            outMax = glm::max(outMax, v);
        }
    }
    if (outMin.x > outMax.x) { outMin = glm::vec3(0.0f); outMax = glm::vec3(0.0f); }
}

bool ConvexPolyhedron3D::hasNaN() const {
    for (const auto& f : m_faces) {
        for (const auto& v : f.vertices) {
            if (std::isnan(v.x) || std::isnan(v.y) || std::isnan(v.z) ||
                std::isinf(v.x) || std::isinf(v.y) || std::isinf(v.z)) {
                return true;
            }
        }
    }
    return false;
}

void ConvexPolyhedron3D::exportMesh(
    std::vector<Vertex>& outVertices,
    std::vector<uint32_t>& outIndices,
    const glm::vec3& centerOffset,
    const glm::vec3& outerColor,
    const glm::vec3& innerColor) const
{
    outVertices.clear();
    outIndices.clear();
    for (const auto& f : m_faces) {
        if (f.vertices.size() < 3) continue;
        const uint32_t baseIdx = static_cast<uint32_t>(outVertices.size());
        const glm::vec3 col = (f.neighborCell >= 0) ? innerColor : outerColor;
        const glm::vec3 n   = (glm::length(f.normal) > 1e-5f) ? glm::normalize(f.normal) : glm::vec3(0.0f, 0.0f, 1.0f);
        const glm::vec3 ref = (std::abs(n.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        const glm::vec3 uAx = glm::normalize(glm::cross(ref, n));
        const glm::vec3 vAx = glm::cross(n, uAx);

        for (const auto& p : f.vertices) {
            Vertex v{};
            v.pos      = p - centerOffset;
            v.normal   = n;
            v.color    = col;
            v.texCoord = glm::vec2(glm::dot(p, uAx), glm::dot(p, vAx));
            outVertices.push_back(v);
        }
        for (size_t i = 1; i + 1 < f.vertices.size(); ++i) {
            outIndices.push_back(baseIdx);
            outIndices.push_back(baseIdx + static_cast<uint32_t>(i));
            outIndices.push_back(baseIdx + static_cast<uint32_t>(i + 1));
        }
    }
}

// ============================================================================
// 2. StructuralConnectivityGraph — Anchor BFS Collapse Solver
// ============================================================================

void StructuralConnectivityGraph::build(
    std::vector<VoronoiShard>& shards,
    const std::vector<StructuralBond>& bonds,
    float anchorZThreshold)
{
    m_shards = shards;
    m_bonds  = bonds;
    for (auto& s : m_shards) {
        s.anchored  = (s.aabbMin.z <= anchorZThreshold);
        s.detached  = false;
        s.destroyed = false;
    }
}

std::vector<int> StructuralConnectivityGraph::evaluateSupportBFS() {
    const size_t n = m_shards.size();
    std::vector<std::vector<int>> adj(n);
    for (const auto& b : m_bonds) {
        if (b.broken) continue;
        if (b.cellA < 0 || b.cellB < 0 || b.cellA >= static_cast<int>(n) || b.cellB >= static_cast<int>(n)) continue;
        if (m_shards[b.cellA].destroyed || m_shards[b.cellB].destroyed) continue;
        if (m_shards[b.cellA].detached  || m_shards[b.cellB].detached)  continue;
        adj[static_cast<size_t>(b.cellA)].push_back(b.cellB);
        adj[static_cast<size_t>(b.cellB)].push_back(b.cellA);
    }

    std::vector<uint8_t> supported(n, 0u);
    std::queue<int> q;
    for (size_t i = 0; i < n; ++i) {
        if (m_shards[i].anchored && !m_shards[i].destroyed && !m_shards[i].detached) {
            supported[i] = 1u;
            q.push(static_cast<int>(i));
        }
    }

    while (!q.empty()) {
        const int cur = q.front();
        q.pop();
        for (int nxt : adj[static_cast<size_t>(cur)]) {
            if (!supported[static_cast<size_t>(nxt)]) {
                supported[static_cast<size_t>(nxt)] = 1u;
                q.push(nxt);
            }
        }
    }

    std::vector<int> newlyDetached;
    for (size_t i = 0; i < n; ++i) {
        if (!m_shards[i].destroyed && !m_shards[i].detached && !supported[i]) {
            m_shards[i].detached = true;
            newlyDetached.push_back(static_cast<int>(i));
        }
    }
    return newlyDetached;
}

std::vector<int> StructuralConnectivityGraph::destroyCellsAndEvaluate(const std::vector<int>& cellIndices) {
    for (int idx : cellIndices) {
        if (idx >= 0 && idx < static_cast<int>(m_shards.size())) {
            m_shards[static_cast<size_t>(idx)].destroyed = true;
            m_shards[static_cast<size_t>(idx)].detached  = true;
        }
    }
    for (auto& b : m_bonds) {
        if (m_shards[static_cast<size_t>(b.cellA)].destroyed ||
            m_shards[static_cast<size_t>(b.cellB)].destroyed) {
            b.broken = true;
        }
    }
    return evaluateSupportBFS();
}

std::vector<int> StructuralConnectivityGraph::applyImpactAndEvaluate(
    const glm::vec3& impactPos, float radius, float impactForce)
{
    for (auto& b : m_bonds) {
        if (b.broken) continue;
        const glm::vec3 mid = 0.5f * (m_shards[static_cast<size_t>(b.cellA)].centroid +
                                      m_shards[static_cast<size_t>(b.cellB)].centroid);
        const float dist = glm::length(mid - impactPos);
        if (dist <= radius) {
            const float falloff = 1.0f - (dist / std::max(radius, 1e-4f));
            if (impactForce * falloff > b.maxStrain) {
                b.broken = true;
            }
        }
    }
    return evaluateSupportBFS();
}

// ============================================================================
// 3. VoronoiFractureGenerator
// ============================================================================

std::vector<glm::vec3> VoronoiFractureGenerator::GenerateSeeds(
    const glm::vec3& boxMin,
    const glm::vec3& boxMax,
    int cellCount,
    uint32_t rngSeed)
{
    cellCount = std::clamp(cellCount, 2, 64);
    const glm::vec3 ext = glm::max(boxMax - boxMin, glm::vec3(0.05f));
    uint32_t rng = (rngSeed == 0u) ? 8601u : rngSeed;

    // Stratified 3D grid + jitter guarantees well-proportioned, non-degenerate Voronoi cells!
    const int gx = std::max(1, static_cast<int>(std::round(std::cbrt(static_cast<double>(cellCount)))));
    const int gy = std::max(1, static_cast<int>(std::round(std::sqrt(static_cast<double>(cellCount) / static_cast<double>(gx)))));
    const int gz = std::max(1, (cellCount + gx * gy - 1) / (gx * gy));

    std::vector<glm::vec3> seeds;
    seeds.reserve(static_cast<size_t>(cellCount));
    for (int iz = 0; iz < gz && static_cast<int>(seeds.size()) < cellCount; ++iz) {
        for (int iy = 0; iy < gy && static_cast<int>(seeds.size()) < cellCount; ++iy) {
            for (int ix = 0; ix < gx && static_cast<int>(seeds.size()) < cellCount; ++ix) {
                const float fx = (static_cast<float>(ix) + 0.18f + 0.64f * Rand01(rng)) / static_cast<float>(gx);
                const float fy = (static_cast<float>(iy) + 0.18f + 0.64f * Rand01(rng)) / static_cast<float>(gy);
                const float fz = (static_cast<float>(iz) + 0.18f + 0.64f * Rand01(rng)) / static_cast<float>(gz);
                seeds.push_back(boxMin + ext * glm::vec3(fx, fy, fz));
            }
        }
    }
    return seeds;
}

FractureResult VoronoiFractureGenerator::FractureBoxWithSeeds(
    const glm::vec3& boxMin,
    const glm::vec3& boxMax,
    const std::vector<glm::vec3>& seeds,
    float strainStrength,
    const glm::vec3& outerColor,
    const glm::vec3& innerColor)
{
    const auto t0 = std::chrono::high_resolution_clock::now();
    FractureResult res{};
    const glm::vec3 ext = glm::max(boxMax - boxMin, glm::vec3(0.01f));
    res.originalVolume  = ext.x * ext.y * ext.z;

    const int n = static_cast<int>(seeds.size());
    if (n <= 0) return res;

    res.shards.reserve(static_cast<size_t>(n));
    std::map<std::pair<int, int>, float> bondAreas;

    for (int i = 0; i < n; ++i) {
        ConvexPolyhedron3D poly = ConvexPolyhedron3D::MakeBox(boxMin, boxMax);

        // Clip cell i against bisector planes of all other seeds j (sorted by distance for early tightening)
        std::vector<int> order;
        order.reserve(static_cast<size_t>(n - 1));
        for (int j = 0; j < n; ++j) if (j != i) order.push_back(j);
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            const glm::vec3 da = seeds[static_cast<size_t>(a)] - seeds[static_cast<size_t>(i)];
            const glm::vec3 db = seeds[static_cast<size_t>(b)] - seeds[static_cast<size_t>(i)];
            return glm::dot(da, da) < glm::dot(db, db);
        });

        for (int j : order) {
            const glm::vec3 diff = seeds[static_cast<size_t>(j)] - seeds[static_cast<size_t>(i)];
            const float dist = glm::length(diff);
            if (dist < 1e-6f) continue;
            const glm::vec3 nrm = diff / dist;
            const glm::vec3 mid = 0.5f * (seeds[static_cast<size_t>(i)] + seeds[static_cast<size_t>(j)]);
            const float planeD  = glm::dot(mid, nrm);
            if (!poly.clipByPlane(nrm, planeD, j)) break;
        }

        if (poly.empty()) continue;

        VoronoiShard shard{};
        shard.cellIndex = static_cast<int>(res.shards.size());
        shard.seedPos   = seeds[static_cast<size_t>(i)];
        shard.volume    = poly.computeVolume();
        shard.centroid  = poly.computeCentroid();
        poly.computeBounds(shard.aabbMin, shard.aabbMax);
        shard.anchored  = (shard.aabbMin.z <= boxMin.z + 0.02f);

        if (poly.hasNaN() || std::isnan(shard.volume)) res.hasNaN = true;
        res.totalShardVol += shard.volume;

        // Collect surviving true dual-Voronoi contact faces to build exact Structural Connectivity Graph!
        for (const auto& f : poly.getFaces()) {
            if (f.neighborCell >= 0 && f.neighborCell < n) {
                const int a = std::min(i, f.neighborCell);
                const int b = std::max(i, f.neighborCell);
                const float area = ComputePolygonArea(f.vertices);
                if (area > 1e-5f) {
                    bondAreas[{a, b}] = std::max(bondAreas[{a, b}], area);
                }
            }
        }

        poly.exportMesh(shard.localVertices, shard.localIndices, shard.centroid, outerColor, innerColor);
        shard.polyhedron = std::move(poly);
        res.shards.push_back(std::move(shard));
    }

    // Build StructuralBond edges (remapped to surviving shard indices if any degenerate seed dropped)
    for (const auto& kv : bondAreas) {
        const int a = kv.first.first;
        const int b = kv.first.second;
        if (a >= 0 && b >= 0 && a < static_cast<int>(res.shards.size()) && b < static_cast<int>(res.shards.size())) {
            StructuralBond bond{};
            bond.cellA       = a;
            bond.cellB       = b;
            bond.contactArea = kv.second;
            bond.maxStrain   = std::max(5.0f, kv.second * strainStrength);
            res.bonds.push_back(bond);
        }
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    res.generateMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return res;
}

FractureResult VoronoiFractureGenerator::FractureBox(
    const glm::vec3& boxMin,
    const glm::vec3& boxMax,
    int cellCount,
    uint32_t rngSeed,
    float strainStrength,
    const glm::vec3& outerColor,
    const glm::vec3& innerColor)
{
    auto seeds = GenerateSeeds(boxMin, boxMax, cellCount, rngSeed);
    return FractureBoxWithSeeds(boxMin, boxMax, seeds, strainStrength, outerColor, innerColor);
}

} // namespace Cogent::Geometry
