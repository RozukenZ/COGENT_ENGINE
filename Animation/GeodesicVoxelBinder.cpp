#include "GeodesicVoxelBinder.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace Cogent::Animation {

namespace {
constexpr float kSqrt2 = 1.4142135623730950488f;
constexpr float kSqrt3 = 1.7320508075688772935f;

inline float distPointToSegment(const glm::vec3& p, const glm::vec3& a, const glm::vec3& b) {
    const glm::vec3 ab = b - a;
    const float lenSq = glm::dot(ab, ab);
    if (lenSq < 1e-10f) return glm::length(p - a);
    const float t = std::clamp(glm::dot(p - a, ab) / lenSq, 0.0f, 1.0f);
    return glm::length(p - (a + ab * t));
}

// Conservative triangle-vs-voxel-grid rasterizer (subdivides triangle barycentric samples)
void rasterizeTriangleToGrid(
    const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2,
    const glm::vec3& gridMin, float invCell, int R,
    std::vector<uint8_t>& grid
) {
    auto markCell = [&](const glm::vec3& p) {
        const int vx = std::clamp(static_cast<int>(std::floor((p.x - gridMin.x) * invCell)), 1, R - 2);
        const int vy = std::clamp(static_cast<int>(std::floor((p.y - gridMin.y) * invCell)), 1, R - 2);
        const int vz = std::clamp(static_cast<int>(std::floor((p.z - gridMin.z) * invCell)), 1, R - 2);
        grid[static_cast<size_t>((vz * R + vy) * R + vx)] = 1u;
    };

    const float e01 = glm::length(p1 - p0) * invCell;
    const float e12 = glm::length(p2 - p1) * invCell;
    const float e20 = glm::length(p0 - p2) * invCell;
    const int steps = std::clamp(static_cast<int>(std::ceil(std::max({ e01, e12, e20 }) * 1.5f)), 1, 64);

    for (int i = 0; i <= steps; ++i) {
        const float u = static_cast<float>(i) / static_cast<float>(steps);
        const int jMax = steps - i;
        for (int j = 0; j <= jMax; ++j) {
            const float v = static_cast<float>(j) / static_cast<float>(steps);
            const float w = 1.0f - u - v;
            markCell(p0 * w + p1 * u + p2 * v);
        }
    }
}
} // namespace

// ============================================================================
// 1. GeodesicVoxelBinder (Dionne & de Lasa, SIGGRAPH/SCA 2013)
// ============================================================================

float GeodesicVoxelBinder::EvaluateFalloffWeight(float geodesicDist, float alpha, float falloffP, float eps) {
    const float d = std::max(0.0f, geodesicDist);
    const float a = std::clamp(alpha, 0.0f, 1.0f);
    const float denom = (1.0f - a) * d + a * d * d + std::max(1e-7f, eps);
    return 1.0f / std::pow(denom, std::max(0.5f, falloffP));
}

std::vector<BoneSegment3D> GeodesicVoxelBinder::ExtractBoneSegments(const SkeletonRootComponent& skel) {
    std::vector<BoneSegment3D> segs;
    const size_t n = skel.bones.size();
    segs.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        const auto& b = skel.bones[i];
        glm::vec3 head = glm::vec3(b.bindWorldMatrix[3]);
        glm::vec3 tail = head;
        // Find child bone to define segment tail, else extend slightly along parent direction
        bool foundChild = false;
        for (size_t c = 0; c < n; ++c) {
            if (skel.bones[c].parentBoneIndex == static_cast<int>(i)) {
                tail = glm::vec3(skel.bones[c].bindWorldMatrix[3]);
                foundChild = true;
                break;
            }
        }
        if (!foundChild && b.parentBoneIndex >= 0 && static_cast<size_t>(b.parentBoneIndex) < n) {
            const glm::vec3 parentPos = glm::vec3(skel.bones[static_cast<size_t>(b.parentBoneIndex)].bindWorldMatrix[3]);
            const glm::vec3 d = head - parentPos;
            const float len = glm::length(d);
            if (len > 1e-4f) tail = head + (d / len) * std::min(len * 0.45f, 0.12f);
        }
        segs.push_back({ static_cast<int>(i), head, tail });
    }
    return segs;
}

GVBStats GeodesicVoxelBinder::BindMesh(
    std::vector<Vertex>& vertices,
    const std::vector<uint32_t>& indices,
    const std::vector<BoneSegment3D>& bones,
    const GVBConfig& cfg
) {
    const auto t0 = std::chrono::high_resolution_clock::now();
    GVBStats stats{};
    if (vertices.empty() || bones.empty()) return stats;

    const int R = std::clamp(cfg.resolution, 16, 64);
    stats.resolution = R;

    // 1. Compute padded cubic bounding box encompassing mesh + bones (1-voxel air border on all sides!)
    glm::vec3 bMin( 1e30f), bMax(-1e30f);
    for (const auto& v : vertices) {
        bMin = glm::min(bMin, v.pos);
        bMax = glm::max(bMax, v.pos);
    }
    for (const auto& b : bones) {
        bMin = glm::min(bMin, glm::min(b.headPos, b.tailPos));
        bMax = glm::max(bMax, glm::max(b.headPos, b.tailPos));
    }
    const glm::vec3 extent = bMax - bMin;
    const float maxSide = std::max({ extent.x, extent.y, extent.z, 0.1f });
    // Leave 2 cells of air margin on each side so exterior flood-fill cleanly wraps the entire mesh!
    const float cellSize = maxSide / static_cast<float>(R - 4);
    const float invCell  = 1.0f / cellSize;
    const glm::vec3 center = 0.5f * (bMin + bMax);
    const glm::vec3 gridMin = center - glm::vec3(0.5f * static_cast<float>(R) * cellSize);

    const size_t totalVoxels = static_cast<size_t>(R) * static_cast<size_t>(R) * static_cast<size_t>(R);
    // Voxel state: 0 = Interior (passable), 1 = Surface (passable), 2 = Exterior Air (blocked!)
    std::vector<uint8_t> voxelState(totalVoxels, 0u);
    auto vIdx = [R](int x, int y, int z) -> size_t {
        return (static_cast<size_t>(z) * static_cast<size_t>(R) + static_cast<size_t>(y)) * static_cast<size_t>(R) + static_cast<size_t>(x);
    };

    // 2. Rasterize all mesh triangles onto Surface voxels (state = 1)
    const size_t nTris = indices.size() / 3;
    for (size_t t = 0; t < nTris; ++t) {
        const uint32_t i0 = indices[t * 3 + 0];
        const uint32_t i1 = indices[t * 3 + 1];
        const uint32_t i2 = indices[t * 3 + 2];
        if (i0 < vertices.size() && i1 < vertices.size() && i2 < vertices.size()) {
            rasterizeTriangleToGrid(vertices[i0].pos, vertices[i1].pos, vertices[i2].pos, gridMin, invCell, R, voxelState);
        }
    }
    // Also mark all vertex cells as Surface so isolated/open shells stay connected
    for (const auto& v : vertices) {
        const int vx = std::clamp(static_cast<int>(std::floor((v.pos.x - gridMin.x) * invCell)), 1, R - 2);
        const int vy = std::clamp(static_cast<int>(std::floor((v.pos.y - gridMin.y) * invCell)), 1, R - 2);
        const int vz = std::clamp(static_cast<int>(std::floor((v.pos.z - gridMin.z) * invCell)), 1, R - 2);
        voxelState[vIdx(vx, vy, vz)] = 1u;
    }

    // 3. 6-connected Exterior Air Flood-Fill from outer border (marks all reachable air = 2)
    std::queue<uint32_t> airQ;
    auto pushAir = [&](int x, int y, int z) {
        const size_t id = vIdx(x, y, z);
        if (voxelState[id] == 0u) {
            voxelState[id] = 2u;
            airQ.push(static_cast<uint32_t>(id));
        }
    };
    for (int a = 0; a < R; ++a) {
        for (int b = 0; b < R; ++b) {
            pushAir(0, a, b); pushAir(R - 1, a, b);
            pushAir(a, 0, b); pushAir(a, R - 1, b);
            pushAir(a, b, 0); pushAir(a, b, R - 1);
        }
    }
    static constexpr int kDir6[6][3] = { {1,0,0},{-1,0,0},{0,1,0},{0,-1,0},{0,0,1},{0,0,-1} };
    while (!airQ.empty()) {
        const uint32_t cur = airQ.front();
        airQ.pop();
        const int cx = static_cast<int>(cur % static_cast<uint32_t>(R));
        const int cy = static_cast<int>((cur / static_cast<uint32_t>(R)) % static_cast<uint32_t>(R));
        const int cz = static_cast<int>(cur / static_cast<uint32_t>(R * R));
        for (int d = 0; d < 6; ++d) {
            const int nx = cx + kDir6[d][0], ny = cy + kDir6[d][1], nz = cz + kDir6[d][2];
            if (nx >= 0 && ny >= 0 && nz >= 0 && nx < R && ny < R && nz < R) {
                const size_t nid = vIdx(nx, ny, nz);
                if (voxelState[nid] == 0u) {
                    voxelState[nid] = 2u;
                    airQ.push(static_cast<uint32_t>(nid));
                }
            }
        }
    }

    for (size_t i = 0; i < totalVoxels; ++i) {
        if (voxelState[i] == 1u) stats.surfaceVoxels++;
        else if (voxelState[i] == 0u) stats.interiorVoxels++;
    }

    // 4. Per-vertex Top-4 accumulator across all bone geodesic Dijkstra passes
    struct Top4Entry {
        std::array<int, 4>   idx{ -1, -1, -1, -1 };
        std::array<float, 4> w  { 0.0f, 0.0f, 0.0f, 0.0f };
        void insert(int boneIdx, float weight) {
            if (weight <= 1e-8f) return;
            // Find smallest slot
            int minSlot = 0;
            for (int k = 1; k < 4; ++k) {
                if (w[static_cast<size_t>(k)] < w[static_cast<size_t>(minSlot)]) minSlot = k;
            }
            if (weight > w[static_cast<size_t>(minSlot)]) {
                idx[static_cast<size_t>(minSlot)] = boneIdx;
                w[static_cast<size_t>(minSlot)]   = weight;
            }
        }
    };
    std::vector<Top4Entry> top4(vertices.size());

    // Precompute enclosing passable voxel index for every vertex
    std::vector<uint32_t> vertVoxel(vertices.size(), 0u);
    for (size_t vi = 0; vi < vertices.size(); ++vi) {
        const int vx = std::clamp(static_cast<int>(std::floor((vertices[vi].pos.x - gridMin.x) * invCell)), 1, R - 2);
        const int vy = std::clamp(static_cast<int>(std::floor((vertices[vi].pos.y - gridMin.y) * invCell)), 1, R - 2);
        const int vz = std::clamp(static_cast<int>(std::floor((vertices[vi].pos.z - gridMin.z) * invCell)), 1, R - 2);
        vertVoxel[vi] = static_cast<uint32_t>(vIdx(vx, vy, vz));
    }

    // Reusable Dijkstra buffers (zero per-bone heap reallocations!)
    constexpr float kInf = 1e20f;
    std::vector<float> distField(totalVoxels, kInf);
    using QNode = std::pair<float, uint32_t>;
    std::priority_queue<QNode, std::vector<QNode>, std::greater<QNode>> pq;

    // 5. Run 26-neighbor Geodesic Dijkstra inside Passable (Interior + Surface) voxels per bone!
    for (const auto& bone : bones) {
        std::fill(distField.begin(), distField.end(), kInf);
        while (!pq.empty()) pq.pop();

        // Seed voxels along the bone segment [headPos, tailPos]
        const float segLen = glm::length(bone.tailPos - bone.headPos);
        const int nSeeds = std::max(1, static_cast<int>(std::ceil(segLen * invCell * 2.0f)));
        bool anySeed = false;

        for (int s = 0; s <= nSeeds; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(nSeeds);
            const glm::vec3 sp = bone.headPos + (bone.tailPos - bone.headPos) * t;
            const int sx = std::clamp(static_cast<int>(std::floor((sp.x - gridMin.x) * invCell)), 1, R - 2);
            const int sy = std::clamp(static_cast<int>(std::floor((sp.y - gridMin.y) * invCell)), 1, R - 2);
            const int sz = std::clamp(static_cast<int>(std::floor((sp.z - gridMin.z) * invCell)), 1, R - 2);

            // Seed passable voxel (or nearest passable neighbor within 2 cells if thin open garment)
            int bestX = sx, bestY = sy, bestZ = sz;
            float bestSeedDist = 1e9f;
            if (voxelState[vIdx(sx, sy, sz)] != 2u) {
                bestSeedDist = 0.0f;
            } else {
                for (int dz = -2; dz <= 2; ++dz) {
                    for (int dy = -2; dy <= 2; ++dy) {
                        for (int dx = -2; dx <= 2; ++dx) {
                            const int nx = sx + dx, ny = sy + dy, nz = sz + dz;
                            if (nx < 1 || ny < 1 || nz < 1 || nx >= R - 1 || ny >= R - 1 || nz >= R - 1) continue;
                            if (voxelState[vIdx(nx, ny, nz)] != 2u) {
                                const float d = std::sqrt(static_cast<float>(dx * dx + dy * dy + dz * dz)) * cellSize;
                                if (d < bestSeedDist) { bestSeedDist = d; bestX = nx; bestY = ny; bestZ = nz; }
                            }
                        }
                    }
                }
            }

            if (bestSeedDist < 1e8f) {
                const size_t sid = vIdx(bestX, bestY, bestZ);
                if (bestSeedDist < distField[sid]) {
                    distField[sid] = bestSeedDist;
                    pq.push({ bestSeedDist, static_cast<uint32_t>(sid) });
                    anySeed = true;
                }
            }
        }

        if (anySeed) {
            while (!pq.empty()) {
                const auto [curD, curIdx] = pq.top();
                pq.pop();
                if (curD > distField[curIdx] + 1e-5f) continue;

                const int cx = static_cast<int>(curIdx % static_cast<uint32_t>(R));
                const int cy = static_cast<int>((curIdx / static_cast<uint32_t>(R)) % static_cast<uint32_t>(R));
                const int cz = static_cast<int>(curIdx / static_cast<uint32_t>(R * R));

                for (int dz = -1; dz <= 1; ++dz) {
                    const int nz = cz + dz;
                    if (nz < 1 || nz >= R - 1) continue;
                    for (int dy = -1; dy <= 1; ++dy) {
                        const int ny = cy + dy;
                        if (ny < 1 || ny >= R - 1) continue;
                        for (int dx = -1; dx <= 1; ++dx) {
                            if (dx == 0 && dy == 0 && dz == 0) continue;
                            const int nx = cx + dx;
                            if (nx < 1 || nx >= R - 1) continue;
                            const size_t nid = vIdx(nx, ny, nz);
                            if (voxelState[nid] == 2u) continue; // NEVER cross Exterior Air!
                            const int man = std::abs(dx) + std::abs(dy) + std::abs(dz);
                            const float step = cellSize * ((man == 1) ? 1.0f : ((man == 2) ? kSqrt2 : kSqrt3));
                            const float nd = curD + step;
                            if (nd + 1e-5f < distField[nid]) {
                                distField[nid] = nd;
                                pq.push({ nd, static_cast<uint32_t>(nid) });
                            }
                        }
                    }
                }
            }
        }

        // Accumulate geodesic weight for every reachable vertex
        for (size_t vi = 0; vi < vertices.size(); ++vi) {
            const float gd = distField[vertVoxel[vi]];
            if (gd < kInf * 0.5f) {
                const float w = EvaluateFalloffWeight(gd, cfg.alpha, cfg.falloffP, cfg.epsilon);
                top4[vi].insert(bone.boneIndex, w);
            }
        }
    }

    // 6. Write Top-4 normalized weights into vertices (Euclidean fallback only if disconnected floating shell)
    const int maxW = std::clamp(cfg.maxWeights, 1, 4);
    for (size_t vi = 0; vi < vertices.size(); ++vi) {
        auto& entry = top4[vi];
        float sum = entry.w[0] + entry.w[1] + entry.w[2] + entry.w[3];
        if (sum <= 1e-9f) {
            // Disconnected floating accessory fallback: bind to closest bone by Euclidean distance
            for (const auto& bone : bones) {
                const float ed = distPointToSegment(vertices[vi].pos, bone.headPos, bone.tailPos);
                entry.insert(bone.boneIndex, EvaluateFalloffWeight(ed, cfg.alpha, cfg.falloffP, cfg.epsilon));
            }
        }

        // Sort descending so slot 0 is dominant bone
        std::array<std::pair<float, int>, 4> sorted;
        for (int k = 0; k < 4; ++k) sorted[static_cast<size_t>(k)] = { entry.w[static_cast<size_t>(k)], entry.idx[static_cast<size_t>(k)] };
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.first > b.first; });

        vertices[vi].boneIndices = glm::ivec4(-1);
        vertices[vi].boneWeights = glm::vec4(0.0f);
        for (int k = 0; k < maxW; ++k) {
            if (sorted[static_cast<size_t>(k)].second >= 0 && sorted[static_cast<size_t>(k)].first > 0.0f) {
                vertices[vi].boneIndices[k] = sorted[static_cast<size_t>(k)].second;
                vertices[vi].boneWeights[k] = sorted[static_cast<size_t>(k)].first;
            }
        }
        WeightPainter::NormalizeVertexWeights(vertices[vi]);
        stats.boundVertices++;
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    stats.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return stats;
}

// ============================================================================
// 2. DualQuaternion & SkinningEvaluator (Kavan et al., ACM TOG 2008)
// ============================================================================

DualQuaternion DualQuaternion::FromRotationTranslation(const glm::quat& rot, const glm::vec3& trans) {
    DualQuaternion dq{};
    dq.real = glm::normalize(rot);
    const glm::quat tq(0.0f, trans.x, trans.y, trans.z);
    dq.dual = 0.5f * (tq * dq.real);
    return dq;
}

DualQuaternion DualQuaternion::FromMatrix(const glm::mat4& m) {
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    const float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
    if (l0 > 1e-6f) c0 /= l0;
    if (l1 > 1e-6f) c1 /= l1;
    if (l2 > 1e-6f) c2 /= l2;
    const glm::mat3 rotMat(c0, c1, c2);
    const glm::quat r = glm::normalize(glm::quat_cast(rotMat));
    const glm::vec3 t(m[3].x, m[3].y, m[3].z);
    return FromRotationTranslation(r, t);
}

void DualQuaternion::normalize() {
    const float len = glm::length(real);
    if (len > 1e-8f) {
        const float inv = 1.0f / len;
        real *= inv;
        dual *= inv;
    } else {
        real = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        dual = glm::quat(0.0f, 0.0f, 0.0f, 0.0f);
    }
}

glm::vec3 DualQuaternion::transformPoint(const glm::vec3& p) const {
    // Rotate p by real unit quaternion q_r, then add dual translation:
    // t = 2 * (q_r.w * q_d.xyz - q_d.w * q_r.xyz + cross(q_r.xyz, q_d.xyz))
    const glm::vec3 rVec(real.x, real.y, real.z);
    const glm::vec3 dVec(dual.x, dual.y, dual.z);
    const glm::vec3 rotated = p + 2.0f * glm::cross(rVec, glm::cross(rVec, p) + real.w * p);
    const glm::vec3 trans   = 2.0f * (real.w * dVec - dual.w * rVec + glm::cross(rVec, dVec));
    return rotated + trans;
}

glm::vec3 DualQuaternion::transformNormal(const glm::vec3& n) const {
    const glm::vec3 rVec(real.x, real.y, real.z);
    const glm::vec3 rotated = n + 2.0f * glm::cross(rVec, glm::cross(rVec, n) + real.w * n);
    const float len = glm::length(rotated);
    return (len > 1e-6f) ? (rotated / len) : n;
}

void SkinningEvaluator::EvaluateLBS(
    const Vertex& v,
    const std::vector<glm::mat4>& skinMatrices,
    glm::vec3& outPos,
    glm::vec3& outNormal
) {
    glm::mat4 m(0.0f);
    float wSum = 0.0f;
    for (int k = 0; k < 4; ++k) {
        const int bi = v.boneIndices[k];
        const float w = v.boneWeights[k];
        if (bi >= 0 && static_cast<size_t>(bi) < skinMatrices.size() && w > 0.0f) {
            m += skinMatrices[static_cast<size_t>(bi)] * w;
            wSum += w;
        }
    }
    if (wSum <= 1e-6f) {
        outPos = v.pos;
        outNormal = v.normal;
        return;
    }
    outPos = glm::vec3(m * glm::vec4(v.pos, 1.0f));
    const glm::vec3 sn = glm::mat3(m) * v.normal;
    const float len = glm::length(sn);
    outNormal = (len > 1e-6f) ? (sn / len) : v.normal;
}

void SkinningEvaluator::EvaluateDQS(
    const Vertex& v,
    const std::vector<DualQuaternion>& boneDualQuats,
    glm::vec3& outPos,
    glm::vec3& outNormal
) {
    DualQuaternion blend{};
    blend.real = glm::quat(0.0f, 0.0f, 0.0f, 0.0f);
    blend.dual = glm::quat(0.0f, 0.0f, 0.0f, 0.0f);

    bool hasRef = false;
    glm::quat refReal(1.0f, 0.0f, 0.0f, 0.0f);
    float wSum = 0.0f;

    for (int k = 0; k < 4; ++k) {
        const int bi = v.boneIndices[k];
        const float w = v.boneWeights[k];
        if (bi >= 0 && static_cast<size_t>(bi) < boneDualQuats.size() && w > 0.0f) {
            const auto& dq = boneDualQuats[static_cast<size_t>(bi)];
            float sign = 1.0f;
            if (!hasRef) {
                refReal = dq.real;
                hasRef  = true;
            } else if (glm::dot(refReal, dq.real) < 0.0f) {
                sign = -1.0f; // Antipodality correction (shortest-path hemisphere!)
            }
            const float sw = w * sign;
            blend.real += dq.real * sw;
            blend.dual += dq.dual * sw;
            wSum += w;
        }
    }

    if (wSum <= 1e-6f) {
        outPos = v.pos;
        outNormal = v.normal;
        return;
    }
    blend.normalize();
    outPos    = blend.transformPoint(v.pos);
    outNormal = blend.transformNormal(v.normal);
}

std::vector<DualQuaternion> SkinningEvaluator::ConvertPaletteToDualQuats(const std::vector<glm::mat4>& skinMatrices) {
    std::vector<DualQuaternion> out;
    out.reserve(skinMatrices.size());
    for (const auto& m : skinMatrices) {
        out.push_back(DualQuaternion::FromMatrix(m));
    }
    return out;
}

// ============================================================================
// 3. WeightPainter — Interactive Brush (Add / Subtract / Blur / Replace, Max 4)
// ============================================================================

void WeightPainter::NormalizeVertexWeights(Vertex& v) {
    float sum = 0.0f;
    for (int k = 0; k < 4; ++k) {
        if (v.boneIndices[k] < 0 || !std::isfinite(v.boneWeights[k]) || v.boneWeights[k] < 1e-5f) {
            v.boneIndices[k] = -1;
            v.boneWeights[k] = 0.0f;
        } else {
            sum += v.boneWeights[k];
        }
    }
    if (sum > 1e-7f) {
        const float inv = 1.0f / sum;
        for (int k = 0; k < 4; ++k) v.boneWeights[k] *= inv;
    }
}

float WeightPainter::GetBoneWeight(const Vertex& v, int boneIndex) {
    if (boneIndex < 0) return 0.0f;
    for (int k = 0; k < 4; ++k) {
        if (v.boneIndices[k] == boneIndex) return v.boneWeights[k];
    }
    return 0.0f;
}

uint32_t WeightPainter::ApplyBrushStroke(
    std::vector<Vertex>& vertices,
    const std::vector<uint32_t>& indices,
    const glm::vec3& brushCenter,
    float brushRadius,
    int targetBoneIndex,
    float strength,
    WeightBrushMode mode
) {
    if (vertices.empty() || targetBoneIndex < 0 || brushRadius <= 1e-5f) return 0;
    const float radSq = brushRadius * brushRadius;
    const float str   = std::clamp(strength, 0.0f, 1.0f);

    // Precompute neighbor average weights for Blur mode
    std::vector<float> blurTargets;
    if (mode == WeightBrushMode::Blur && !indices.empty()) {
        std::vector<float> sumW(vertices.size(), 0.0f);
        std::vector<uint32_t> cnt(vertices.size(), 0u);
        const size_t nTris = indices.size() / 3;
        for (size_t t = 0; t < nTris; ++t) {
            const uint32_t a = indices[t * 3 + 0];
            const uint32_t b = indices[t * 3 + 1];
            const uint32_t c = indices[t * 3 + 2];
            if (a >= vertices.size() || b >= vertices.size() || c >= vertices.size()) continue;
            const float wa = GetBoneWeight(vertices[a], targetBoneIndex);
            const float wb = GetBoneWeight(vertices[b], targetBoneIndex);
            const float wc = GetBoneWeight(vertices[c], targetBoneIndex);
            sumW[a] += wb + wc; cnt[a] += 2;
            sumW[b] += wc + wa; cnt[b] += 2;
            sumW[c] += wa + wb; cnt[c] += 2;
        }
        blurTargets.resize(vertices.size(), 0.0f);
        for (size_t i = 0; i < vertices.size(); ++i) {
            blurTargets[i] = (cnt[i] > 0) ? (sumW[i] / static_cast<float>(cnt[i])) : GetBoneWeight(vertices[i], targetBoneIndex);
        }
    }

    uint32_t affected = 0;
    for (size_t vi = 0; vi < vertices.size(); ++vi) {
        const glm::vec3 diff = vertices[vi].pos - brushCenter;
        const float d2 = glm::dot(diff, diff);
        if (d2 > radSq) continue;

        const float u = 1.0f - (d2 / radSq);
        const float falloff = u * u * str; // Smooth quartic brush kernel
        if (falloff <= 1e-6f) continue;

        auto& v = vertices[vi];
        int slot = -1;
        int minSlot = 0;
        for (int k = 0; k < 4; ++k) {
            if (v.boneIndices[k] == targetBoneIndex) slot = k;
            if (v.boneWeights[k] < v.boneWeights[minSlot]) minSlot = k;
        }
        if (slot < 0) slot = minSlot;

        const float oldW = (v.boneIndices[slot] == targetBoneIndex) ? v.boneWeights[slot] : 0.0f;
        float newW = oldW;
        if (mode == WeightBrushMode::Add)           newW = std::clamp(oldW + falloff, 0.0f, 1.0f);
        else if (mode == WeightBrushMode::Subtract) newW = std::clamp(oldW - falloff, 0.0f, 1.0f);
        else if (mode == WeightBrushMode::Replace)  newW = glm::mix(oldW, str, u * u);
        else if (mode == WeightBrushMode::Blur && vi < blurTargets.size()) {
            newW = glm::mix(oldW, blurTargets[vi], falloff);
        }

        // Preserve remaining other-bone weights proportionally so total stays 1.0!
        const float remTarget = std::max(0.0f, 1.0f - newW);
        float otherSum = 0.0f;
        for (int k = 0; k < 4; ++k) {
            if (k != slot && v.boneIndices[k] >= 0) otherSum += v.boneWeights[k];
        }
        if (otherSum > 1e-6f) {
            const float scale = remTarget / otherSum;
            for (int k = 0; k < 4; ++k) {
                if (k != slot && v.boneIndices[k] >= 0) v.boneWeights[k] *= scale;
            }
        }

        v.boneIndices[slot] = (newW > 1e-5f) ? targetBoneIndex : -1;
        v.boneWeights[slot] = newW;
        NormalizeVertexWeights(v);
        affected++;
    }
    return affected;
}

// ============================================================================
// 4. ArmatureAuthoring — Extrude, Subdivide & X-Axis Mirror (.L <-> .R)
// ============================================================================

int ArmatureAuthoring::ExtrudeBone(SkeletonRootComponent& skel, int parentBoneIdx, const glm::vec3& tipOffset, const std::string& name) {
    SkeletonBoneRuntime nb{};
    nb.name = name.empty() ? ("Bone_" + std::to_string(skel.bones.size())) : name;
    nb.parentBoneIndex = (parentBoneIdx >= 0 && static_cast<size_t>(parentBoneIdx) < skel.bones.size()) ? parentBoneIdx : -1;
    glm::vec3 basePos(0.0f);
    if (nb.parentBoneIndex >= 0) {
        basePos = glm::vec3(skel.bones[static_cast<size_t>(nb.parentBoneIndex)].bindWorldMatrix[3]);
    }
    const glm::vec3 newPos = basePos + tipOffset;
    nb.bindWorldMatrix     = glm::translate(glm::mat4(1.0f), newPos);
    nb.basePoseLocalMatrix = nb.bindWorldMatrix;
    nb.currentLocalMatrix  = nb.bindWorldMatrix;
    nb.inverseBindMatrix   = glm::inverse(nb.bindWorldMatrix);
    nb.localRestPos        = newPos;
    nb.worldPos            = newPos;
    skel.bones.push_back(nb);
    skel.skinMatrices.assign(skel.bones.size(), glm::mat4(1.0f));
    return static_cast<int>(skel.bones.size()) - 1;
}

int ArmatureAuthoring::SubdivideBone(SkeletonRootComponent& skel, int boneIdx) {
    if (boneIdx < 0 || static_cast<size_t>(boneIdx) >= skel.bones.size()) return -1;
    const int parentIdx = skel.bones[static_cast<size_t>(boneIdx)].parentBoneIndex;
    const glm::vec3 curPos = glm::vec3(skel.bones[static_cast<size_t>(boneIdx)].bindWorldMatrix[3]);
    const glm::vec3 parPos = (parentIdx >= 0 && static_cast<size_t>(parentIdx) < skel.bones.size())
        ? glm::vec3(skel.bones[static_cast<size_t>(parentIdx)].bindWorldMatrix[3])
        : (curPos - glm::vec3(0.0f, 0.0f, 0.25f));
    const glm::vec3 midPos = 0.5f * (parPos + curPos);

    SkeletonBoneRuntime mid{};
    mid.name                = skel.bones[static_cast<size_t>(boneIdx)].name + "_Mid";
    mid.parentBoneIndex     = parentIdx;
    mid.bindWorldMatrix     = glm::translate(glm::mat4(1.0f), midPos);
    mid.basePoseLocalMatrix = mid.bindWorldMatrix;
    mid.currentLocalMatrix  = mid.bindWorldMatrix;
    mid.inverseBindMatrix   = glm::inverse(mid.bindWorldMatrix);
    mid.localRestPos        = midPos;
    mid.worldPos            = midPos;

    const int midIdx = static_cast<int>(skel.bones.size());
    skel.bones.push_back(mid);
    skel.bones[static_cast<size_t>(boneIdx)].parentBoneIndex = midIdx;
    skel.skinMatrices.assign(skel.bones.size(), glm::mat4(1.0f));
    return midIdx;
}

int ArmatureAuthoring::MirrorBonesX(SkeletonRootComponent& skel) {
    auto endsWith = [](const std::string& s, const std::string& suf) {
        return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
    };
    auto hasName = [&](const std::string& nm) {
        for (const auto& b : skel.bones) if (b.name == nm) return true;
        return false;
    };

    const size_t origCount = skel.bones.size();
    std::unordered_map<int, int> lToRMap;
    int created = 0;

    for (size_t i = 0; i < origCount; ++i) {
        const auto& b = skel.bones[i];
        std::string mirrorName;
        if (endsWith(b.name, ".L"))      mirrorName = b.name.substr(0, b.name.size() - 2) + ".R";
        else if (endsWith(b.name, "_L")) mirrorName = b.name.substr(0, b.name.size() - 2) + "_R";
        else continue;

        if (hasName(mirrorName)) continue;

        SkeletonBoneRuntime mb = b;
        mb.name = mirrorName;
        const glm::vec3 p = glm::vec3(b.bindWorldMatrix[3]);
        const glm::vec3 mp(-p.x, p.y, p.z);
        mb.bindWorldMatrix     = glm::translate(glm::mat4(1.0f), mp);
        mb.basePoseLocalMatrix = mb.bindWorldMatrix;
        mb.currentLocalMatrix  = mb.bindWorldMatrix;
        mb.inverseBindMatrix   = glm::inverse(mb.bindWorldMatrix);
        mb.localRestPos        = mp;
        mb.worldPos            = mp;

        // Re-parent mirrored bone to mirrored parent if parent was also mirrored
        auto itP = lToRMap.find(b.parentBoneIndex);
        if (itP != lToRMap.end()) mb.parentBoneIndex = itP->second;

        const int newIdx = static_cast<int>(skel.bones.size());
        lToRMap[static_cast<int>(i)] = newIdx;
        skel.bones.push_back(mb);
        created++;
    }

    if (created > 0) {
        skel.skinMatrices.assign(skel.bones.size(), glm::mat4(1.0f));
    }
    return created;
}

} // namespace Cogent::Animation
