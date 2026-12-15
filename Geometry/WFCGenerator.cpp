#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "WFCGenerator.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <cstring>
#ifdef _MSC_VER
#include <intrin.h>
#endif

namespace Cogent::Geometry {

namespace {

inline int PopCount64(uint64_t x) {
#if defined(_MSC_VER) && defined(_M_X64)
    return static_cast<int>(__popcnt64(x));
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_popcountll(x);
#else
    int c = 0;
    while (x != 0ull) {
        x &= (x - 1ull);
        ++c;
    }
    return c;
#endif
}

inline int FirstSetBit64(uint64_t x) {
    if (x == 0ull) return 64;
#if defined(_MSC_VER) && defined(_M_X64)
    unsigned long idx = 0;
    _BitScanForward64(&idx, x);
    return static_cast<int>(idx);
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_ctzll(x);
#else
    int idx = 0;
    while ((x & 1ull) == 0ull && idx < 64) {
        x >>= 1ull;
        ++idx;
    }
    return idx;
#endif
}

// Fast deterministic SplitMix64 PRNG (zero allocation, cross-platform identical)
struct SplitMix64 {
    uint64_t state;
    explicit SplitMix64(uint64_t s) : state(s == 0ull ? 0x9E3779B97F4A7C15ull : s) {}
    uint64_t nextU64() {
        uint64_t z = (state += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    float nextFloat01() {
        return static_cast<float>((nextU64() >> 40) & 0xFFFFFFu) / static_cast<float>(0x1000000u);
    }
};

// Directions: 0 = North (+Y), 1 = East (+X), 2 = South (-Y), 3 = West (-X)
constexpr int kDirDX[4]  = {  0,  1,  0, -1 };
constexpr int kDirDY[4]  = {  1,  0, -1,  0 };
constexpr int kDirOpp[4] = {  2,  3,  0,  1 };

// Append an axis-aligned watertight 3D box (Z-up) with outward CCW normals & planar UVs
void AppendBox(
    std::vector<Vertex>& verts,
    std::vector<uint32_t>& indices,
    const glm::vec3& bMin,
    const glm::vec3& bMax,
    const glm::vec3& color,
    float uvScale = 0.5f)
{
    if (bMax.x <= bMin.x + 1e-4f || bMax.y <= bMin.y + 1e-4f || bMax.z <= bMin.z + 1e-4f) {
        return;
    }

    auto emitQuad = [&](const glm::vec3& p0, const glm::vec3& p1,
                        const glm::vec3& p2, const glm::vec3& p3,
                        const glm::vec3& n,
                        const glm::vec2& uv0, const glm::vec2& uv1,
                        const glm::vec2& uv2, const glm::vec2& uv3)
    {
        const uint32_t base = static_cast<uint32_t>(verts.size());
        Vertex v{};
        v.color  = color;
        v.normal = n;

        v.pos = p0; v.texCoord = uv0; verts.push_back(v);
        v.pos = p1; v.texCoord = uv1; verts.push_back(v);
        v.pos = p2; v.texCoord = uv2; verts.push_back(v);
        v.pos = p3; v.texCoord = uv3; verts.push_back(v);

        indices.push_back(base + 0); indices.push_back(base + 1); indices.push_back(base + 2);
        indices.push_back(base + 0); indices.push_back(base + 2); indices.push_back(base + 3);
    };

    const float x0 = bMin.x, x1 = bMax.x;
    const float y0 = bMin.y, y1 = bMax.y;
    const float z0 = bMin.z, z1 = bMax.z;
    const float dx = (x1 - x0) * uvScale;
    const float dy = (y1 - y0) * uvScale;
    const float dz = (z1 - z0) * uvScale;

    // +Z (Top)
    emitQuad({x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1},
             {0.0f, 0.0f, 1.0f}, {0, 0}, {dx, 0}, {dx, dy}, {0, dy});
    // -Z (Bottom)
    emitQuad({x0, y1, z0}, {x1, y1, z0}, {x1, y0, z0}, {x0, y0, z0},
             {0.0f, 0.0f, -1.0f}, {0, 0}, {dx, 0}, {dx, dy}, {0, dy});
    // +Y (North)
    emitQuad({x1, y1, z0}, {x0, y1, z0}, {x0, y1, z1}, {x1, y1, z1},
             {0.0f, 1.0f, 0.0f}, {0, 0}, {dx, 0}, {dx, dz}, {0, dz});
    // -Y (South)
    emitQuad({x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1},
             {0.0f, -1.0f, 0.0f}, {0, 0}, {dx, 0}, {dx, dz}, {0, dz});
    // +X (East)
    emitQuad({x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}, {x1, y0, z1},
             {1.0f, 0.0f, 0.0f}, {0, 0}, {dy, 0}, {dy, dz}, {0, dz});
    // -X (West)
    emitQuad({x0, y1, z0}, {x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1},
             {-1.0f, 0.0f, 0.0f}, {0, 0}, {dy, 0}, {dy, dz}, {0, dz});
}

} // namespace

WFCGenerator::WFCGenerator() {
    BuildTileset(m_config.preset);
}

void WFCGenerator::RotateSocketsCW(const WFCSocket in[4], uint8_t rotSteps, WFCSocket out[4]) {
    const uint8_t r = rotSteps & 3u;
    // Clockwise rotation around +Z: North(0)->East(1)->South(2)->West(3)->North(0)
    // So out[(d + r) & 3] = in[d]  <=>  out[d] = in[(d + 4 - r) & 3]
    for (int d = 0; d < 4; ++d) {
        out[d] = in[(d + 4 - static_cast<int>(r)) & 3];
    }
}

void WFCGenerator::addPrototypeWithRotations(
    const char* baseName,
    WFCTileArchetype archetype,
    const WFCSocket baseSockets[4],
    float weight,
    bool walkable)
{
    for (uint8_t rot = 0; rot < 4; ++rot) {
        if (m_variants.size() >= 64u) break;

        WFCSocket rotS[4];
        RotateSocketsCW(baseSockets, rot, rotS);

        // Deduplicate rotationally symmetric variants (e.g. SolidWall has 1, CorridorStraight has 2)
        bool duplicate = false;
        for (const auto& existing : m_variants) {
            if (existing.archetype == archetype &&
                existing.sockets[0] == rotS[0] &&
                existing.sockets[1] == rotS[1] &&
                existing.sockets[2] == rotS[2] &&
                existing.sockets[3] == rotS[3])
            {
                duplicate = true;
                break;
            }
        }
        if (duplicate) continue;

        WFCTileVariant v{};
        v.id        = static_cast<uint16_t>(m_variants.size());
        v.archetype = archetype;
        v.rotation  = rot;
        for (int d = 0; d < 4; ++d) v.sockets[d] = rotS[d];
        v.weight   = std::max(0.05f, weight);
        v.walkable = walkable;
        v.name     = std::string(baseName) + "_R" + std::to_string(rot * 90);
        m_variants.push_back(std::move(v));
    }
}

void WFCGenerator::BuildTileset(WFCPreset preset) {
    m_variants.clear();
    m_weights.clear();

    constexpr WFCSocket S = WFCSocket::Solid;
    constexpr WFCSocket C = WFCSocket::Corridor;
    constexpr WFCSocket R = WFCSocket::OpenRoom;

    // Preset weight multipliers across our 8 canonical dungeon archetypes
    float wSolid    = 1.4f;
    float wRoom     = 2.6f;
    float wRoomWall = 1.8f;
    float wRoomCorn = 1.6f;
    float wCorrStr  = 2.2f;
    float wCorrCorn = 1.6f;
    float wCorrJunc = 1.3f;
    float wDoor     = 1.7f;

    if (preset == WFCPreset::CorridorMaze) {
        wSolid    = 1.1f;
        wRoom     = 0.8f;
        wRoomWall = 0.9f;
        wRoomCorn = 0.9f;
        wCorrStr  = 3.4f;
        wCorrCorn = 2.6f;
        wCorrJunc = 2.2f;
        wDoor     = 1.2f;
    } else if (preset == WFCPreset::CourtyardFortress) {
        wSolid    = 1.0f;
        wRoom     = 4.5f;
        wRoomWall = 2.4f;
        wRoomCorn = 2.0f;
        wCorrStr  = 1.1f;
        wCorrCorn = 0.9f;
        wCorrJunc = 0.7f;
        wDoor     = 1.6f;
    }

    // 1. SolidWall (Solid rock / fortress massif)
    { const WFCSocket s[4] = { S, S, S, S }; addPrototypeWithRotations("SolidWall",        WFCTileArchetype::SolidWall,        s, wSolid,    false); }
    // 2. RoomFloor (Open chamber floor)
    { const WFCSocket s[4] = { R, R, R, R }; addPrototypeWithRotations("RoomFloor",        WFCTileArchetype::RoomFloor,        s, wRoom,     true);  }
    // 3. RoomWall (Perimeter wall along 1 edge, plus parallel hall & alcove so room layouts always close cleanly)
    { const WFCSocket s[4] = { S, R, R, R }; addPrototypeWithRotations("RoomWall",         WFCTileArchetype::RoomWall,         s, wRoomWall, true);  }
    { const WFCSocket s[4] = { S, R, S, R }; addPrototypeWithRotations("RoomHall",         WFCTileArchetype::RoomWall,         s, wRoomWall * 0.55f, true); }
    { const WFCSocket s[4] = { S, S, S, R }; addPrototypeWithRotations("RoomAlcove",       WFCTileArchetype::RoomWall,         s, wRoomWall * 0.35f, true); }
    // 4. RoomCorner (90-degree room corner)
    { const WFCSocket s[4] = { S, S, R, R }; addPrototypeWithRotations("RoomCorner",       WFCTileArchetype::RoomCorner,       s, wRoomCorn, true);  }
    // 5. CorridorStraight (Straight hallway + dead-end cap for maze completeness)
    { const WFCSocket s[4] = { C, S, C, S }; addPrototypeWithRotations("CorridorStraight", WFCTileArchetype::CorridorStraight, s, wCorrStr,  true);  }
    { const WFCSocket s[4] = { C, S, S, S }; addPrototypeWithRotations("CorridorCap",      WFCTileArchetype::CorridorStraight, s, wCorrStr * 0.30f, true); }
    // 6. CorridorCorner (90-degree corridor elbow)
    { const WFCSocket s[4] = { C, C, S, S }; addPrototypeWithRotations("CorridorCorner",   WFCTileArchetype::CorridorCorner,   s, wCorrCorn, true);  }
    // 7. CorridorJunction (T-junction + 4-way crossroads)
    { const WFCSocket s[4] = { C, C, C, S }; addPrototypeWithRotations("CorridorT",        WFCTileArchetype::CorridorJunction, s, wCorrJunc, true);  }
    { const WFCSocket s[4] = { C, C, C, C }; addPrototypeWithRotations("CorridorCross",    WFCTileArchetype::CorridorJunction, s, wCorrJunc * 0.75f, true); }
    // 8. DoorwayArch (Archways linking open room edges <-> narrow corridors seamlessly)
    { const WFCSocket s[4] = { C, R, R, R }; addPrototypeWithRotations("DoorwayWallArch",  WFCTileArchetype::DoorwayArch,      s, wDoor,     true);  }
    { const WFCSocket s[4] = { C, S, R, S }; addPrototypeWithRotations("DoorwayGateArch",  WFCTileArchetype::DoorwayArch,      s, wDoor * 0.85f, true); }
    { const WFCSocket s[4] = { C, S, R, R }; addPrototypeWithRotations("DoorwayCornerL",   WFCTileArchetype::DoorwayArch,      s, wDoor * 0.45f, true); }
    { const WFCSocket s[4] = { C, R, R, S }; addPrototypeWithRotations("DoorwayCornerR",   WFCTileArchetype::DoorwayArch,      s, wDoor * 0.45f, true); }

    m_weights.resize(m_variants.size());
    m_wLogW.resize(m_variants.size());
    for (size_t i = 0; i < m_variants.size(); ++i) {
        m_weights[i] = m_variants[i].weight;
        const double w = static_cast<double>(m_variants[i].weight);
        m_wLogW[i] = (w > 0.0) ? (w * std::log(w)) : 0.0;
    }

    rebuildCompatibilityTables();
}

void WFCGenerator::rebuildCompatibilityTables() {
    const size_t n = m_variants.size();
    for (int d = 0; d < 4; ++d) {
        m_compat[d].assign(n, 0ull);
        const int opp = kDirOpp[d];
        for (size_t a = 0; a < n; ++a) {
            uint64_t mask = 0ull;
            for (size_t b = 0; b < n; ++b) {
                if (m_variants[a].sockets[d] == m_variants[b].sockets[opp]) {
                    mask |= (1ull << b);
                }
            }
            m_compat[d][a] = mask;
        }
    }
}

float WFCGenerator::ComputeShannonEntropy(uint64_t domainMask, const std::vector<float>& weights) {
    if (domainMask == 0ull) return 0.0f;
    // Fast exact 0 for collapsed single-state cell
    if ((domainMask & (domainMask - 1ull)) == 0ull) return 0.0f;

    double sumW     = 0.0;
    double sumWLogW = 0.0;
    uint64_t m = domainMask;
    while (m != 0ull) {
        const int bit = FirstSetBit64(m);
        m &= (m - 1ull);
        if (bit < static_cast<int>(weights.size())) {
            const double w = static_cast<double>(weights[bit]);
            if (w > 0.0) {
                sumW     += w;
                sumWLogW += w * std::log(w);
            }
        }
    }
    if (sumW <= 1e-12) return 0.0f;
    const double H = std::log(sumW) - (sumWLogW / sumW);
    return static_cast<float>(std::max(0.0, H));
}

bool WFCGenerator::propagateAC3(
    int width,
    int height,
    std::vector<uint64_t>& domains,
    std::vector<int>& queue) const
{
    size_t head = 0;
    while (head < queue.size()) {
        const int idx = queue[head++];
        const uint64_t dom = domains[idx];
        if (dom == 0ull) return false;

        const int cx = idx % width;
        const int cy = idx / width;

        for (int d = 0; d < 4; ++d) {
            const int nx = cx + kDirDX[d];
            const int ny = cy + kDirDY[d];
            if (nx < 0 || nx >= width || ny < 0 || ny >= height) continue;

            // Compute union of all neighbor variants compatible with ANY remaining variant in dom
            uint64_t allowed = 0ull;
            uint64_t rem = dom;
            while (rem != 0ull) {
                const int v = FirstSetBit64(rem);
                rem &= (rem - 1ull);
                allowed |= m_compat[d][v];
            }

            const int nIdx = ny * width + nx;
            const uint64_t oldDom = domains[nIdx];
            const uint64_t newDom = oldDom & allowed;
            if (newDom == 0ull) {
                domains[nIdx] = 0ull;
                return false; // Contradiction detected!
            }
            if (newDom != oldDom) {
                domains[nIdx] = newDom;
                queue.push_back(nIdx);
            }
        }
    }
    return true;
}

bool WFCGenerator::RunAC3Step(
    int width,
    int height,
    std::vector<uint64_t>& domains,
    int seedCell) const
{
    if (seedCell < 0 || seedCell >= width * height) return false;
    std::vector<int> q;
    q.reserve(static_cast<size_t>(width * height));
    q.push_back(seedCell);
    return propagateAC3(width, height, domains, q);
}

WFCGridResult WFCGenerator::Solve(const WFCConfig& cfg) {
    auto t0 = std::chrono::steady_clock::now();

    BuildTileset(cfg.preset);

    const int W = std::clamp(cfg.width, 4, 48);
    const int H = std::clamp(cfg.height, 4, 48);
    const int N = W * H;
    const size_t V = m_variants.size();
    const uint64_t fullMask = (V >= 64u) ? ~0ull : ((1ull << V) - 1ull);

    WFCGridResult result{};
    result.width  = W;
    result.height = H;
    result.cellVariant.assign(static_cast<size_t>(N), -1);

    // Precompute border masks (only variants whose outer-facing edge is Solid)
    uint64_t solidOnDir[4] = { 0ull, 0ull, 0ull, 0ull };
    for (size_t i = 0; i < V; ++i) {
        for (int d = 0; d < 4; ++d) {
            if (m_variants[i].sockets[d] == WFCSocket::Solid) {
                solidOnDir[d] |= (1ull << i);
            }
        }
    }

    struct BacktrackFrame {
        std::vector<uint64_t> savedDomains;
        int                   cellIndex   = -1;
        uint64_t              triedBit    = 0ull;
    };

    int totalBacktracks = 0;
    int restartsUsed    = 0;
    bool solved         = false;
    std::vector<uint64_t> bestDomains(static_cast<size_t>(N), 0ull);

    const int maxRestarts   = std::max(1, cfg.maxRestarts);
    const int maxBacktracks = std::max(16, cfg.maxBacktracks);

    std::vector<int> propQueue;
    propQueue.reserve(static_cast<size_t>(N * 4));

    for (int attempt = 0; attempt < maxRestarts && !solved; ++attempt) {
        restartsUsed = attempt;
        SplitMix64 rng(static_cast<uint64_t>(cfg.seed) + static_cast<uint64_t>(attempt) * 0x9E3779B9ull);

        std::vector<uint64_t> domains(static_cast<size_t>(N), fullMask);
        propQueue.clear();

        // Seal perimeter borders to Solid walls if requested
        if (cfg.sealBorder) {
            for (int y = 0; y < H; ++y) {
                for (int x = 0; x < W; ++x) {
                    const int idx = y * W + x;
                    uint64_t m = domains[idx];
                    if (y == H - 1) m &= solidOnDir[0]; // North edge
                    if (x == W - 1) m &= solidOnDir[1]; // East edge
                    if (y == 0)     m &= solidOnDir[2]; // South edge
                    if (x == 0)     m &= solidOnDir[3]; // West edge
                    if (m != domains[idx]) {
                        domains[idx] = m;
                        propQueue.push_back(idx);
                    }
                }
            }
            if (!propagateAC3(W, H, domains, propQueue)) {
                continue;
            }
        }

        // Seed the center cell as walkable (RoomFloor or Corridor) so dungeons are never all-solid!
        {
            uint64_t walkableMask = 0ull;
            for (size_t i = 0; i < V; ++i) {
                if (m_variants[i].walkable) walkableMask |= (1ull << i);
            }
            const int centerIdx = (H / 2) * W + (W / 2);
            if ((domains[centerIdx] & walkableMask) != 0ull) {
                domains[centerIdx] &= walkableMask;
                propQueue.clear();
                propQueue.push_back(centerIdx);
                if (!propagateAC3(W, H, domains, propQueue)) {
                    continue;
                }
            }
        }

        std::vector<BacktrackFrame> stack;
        stack.reserve(64);
        // Cached cell entropies + last-evaluated domain mask -> avoids recomputing entropy on unchanged cells!
        std::vector<uint64_t> cachedDom(static_cast<size_t>(N), 0ull);
        std::vector<float>    cachedEnt(static_cast<size_t>(N), 0.0f);
        auto fastEntropy = [&](uint64_t dom) -> float {
            double sumW = 0.0;
            double sumWLW = 0.0;
            uint64_t m = dom;
            while (m != 0ull) {
                const int bit = FirstSetBit64(m);
                m &= (m - 1ull);
                sumW   += static_cast<double>(m_weights[bit]);
                sumWLW += m_wLogW[bit];
            }
            if (sumW <= 1e-12) return 0.0f;
            return static_cast<float>(std::max(0.0, std::log(sumW) - (sumWLW / sumW)));
        };

        int attemptBacktracks = 0;
        bool failed = false;

        while (true) {
            // 1. Pick uncollapsed cell with MINIMUM Shannon Entropy (+ tiny tie-break noise)
            int bestCell = -1;
            float bestEntropy = std::numeric_limits<float>::max();
            bool hasContradiction = false;

            for (int i = 0; i < N; ++i) {
                const uint64_t dom = domains[i];
                if (dom == 0ull) {
                    hasContradiction = true;
                    break;
                }
                if ((dom & (dom - 1ull)) == 0ull) {
                    continue; // Already collapsed!
                }
                if (cachedDom[i] != dom) {
                    cachedDom[i] = dom;
                    cachedEnt[i] = fastEntropy(dom);
                }
                const float h = cachedEnt[i] + rng.nextFloat01() * 1e-4f;
                if (h < bestEntropy) {
                    bestEntropy = h;
                    bestCell = i;
                }
            }

            if (!hasContradiction && bestCell < 0) {
                // Every single cell has PopCount == 1 -> SOLVED with 0 contradictions!
                bestDomains = std::move(domains);
                solved = true;
                break;
            }

            bool needBacktrack = hasContradiction;
            if (!needBacktrack) {
                // 2. Weighted random observation of bestCell
                const uint64_t dom = domains[bestCell];
                float totalW = 0.0f;
                uint64_t m = dom;
                while (m != 0ull) {
                    const int v = FirstSetBit64(m);
                    m &= (m - 1ull);
                    totalW += m_weights[v];
                }
                float r = rng.nextFloat01() * totalW;
                int chosen = FirstSetBit64(dom);
                m = dom;
                while (m != 0ull) {
                    const int v = FirstSetBit64(m);
                    m &= (m - 1ull);
                    r -= m_weights[v];
                    if (r <= 0.0f) {
                        chosen = v;
                        break;
                    }
                }

                // Save backtrack snapshot before collapsing (bounded depth to stay ultra-fast)
                const uint64_t chosenBit = (1ull << chosen);
                if (stack.size() < 96u) {
                    stack.push_back(BacktrackFrame{ domains, bestCell, chosenBit });
                }

                domains[bestCell] = chosenBit;
                propQueue.clear();
                propQueue.push_back(bestCell);

                if (!propagateAC3(W, H, domains, propQueue)) {
                    needBacktrack = true;
                }
            }

            // 3. Chronological Backtracking on Contradiction
            while (needBacktrack) {
                ++totalBacktracks;
                ++attemptBacktracks;
                if (stack.empty() || attemptBacktracks > maxBacktracks) {
                    failed = true;
                    break;
                }
                BacktrackFrame frame = std::move(stack.back());
                stack.pop_back();

                domains = std::move(frame.savedDomains);
                domains[frame.cellIndex] &= ~frame.triedBit;

                if (domains[frame.cellIndex] == 0ull) {
                    // Exhausted all alternatives for this cell -> unwind further
                    continue;
                }

                propQueue.clear();
                propQueue.push_back(frame.cellIndex);
                if (propagateAC3(W, H, domains, propQueue)) {
                    needBacktrack = false;
                }
            }

            if (failed) break;
        }
    }

    int contradictions = 0;
    int walkableCells  = 0;
    if (solved) {
        for (int i = 0; i < N; ++i) {
            const uint64_t d = bestDomains[i];
            if (PopCount64(d) == 1) {
                const int v = FirstSetBit64(d);
                result.cellVariant[i] = static_cast<int16_t>(v);
                if (m_variants[v].walkable) ++walkableCells;
            } else {
                result.cellVariant[i] = -1;
                ++contradictions;
            }
        }
    } else {
        contradictions = N;
    }

    int mismatched = 0;
    int checked    = 0;
    const bool validTopo = VerifyGrid(result, cfg, mismatched, checked);

    auto t1 = std::chrono::steady_clock::now();
    const float solveMs = std::chrono::duration<float, std::milli>(t1 - t0).count();

    result.stats.hasActiveDungeon = m_stats.hasActiveDungeon;
    result.stats.solved           = solved && validTopo && (contradictions == 0);
    result.stats.width            = W;
    result.stats.height           = H;
    result.stats.variantCount     = static_cast<int>(V);
    result.stats.archetypeCount   = 8;
    result.stats.contradictions   = contradictions;
    result.stats.backtracks       = totalBacktracks;
    result.stats.restarts         = restartsUsed;
    result.stats.walkableCells    = walkableCells;
    result.stats.mismatchedEdges  = mismatched;
    result.stats.checkedEdges     = checked;
    result.stats.socketMatchRatio = (checked > 0)
        ? (static_cast<float>(checked - mismatched) / static_cast<float>(checked))
        : 0.0f;
    result.stats.solveTimeMs      = solveMs;

    m_lastResult = result;
    m_stats      = result.stats;
    return result;
}

bool WFCGenerator::VerifyGrid(
    const WFCGridResult& result,
    const WFCConfig& cfg,
    int& outMismatchedEdges,
    int& outCheckedEdges) const
{
    outMismatchedEdges = 0;
    outCheckedEdges    = 0;

    const int W = result.width;
    const int H = result.height;
    if (W <= 0 || H <= 0 || static_cast<int>(result.cellVariant.size()) != W * H) {
        return false;
    }

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const int vA = result.cellVariant[y * W + x];
            if (vA < 0 || vA >= static_cast<int>(m_variants.size())) {
                ++outMismatchedEdges;
                return false;
            }

            // Verify East (+X) and North (+Y) interior neighbor edges
            if (x + 1 < W) {
                ++outCheckedEdges;
                const int vB = result.cellVariant[y * W + (x + 1)];
                if (vB < 0 || vB >= static_cast<int>(m_variants.size()) ||
                    m_variants[vA].sockets[1] != m_variants[vB].sockets[3])
                {
                    ++outMismatchedEdges;
                }
            }
            if (y + 1 < H) {
                ++outCheckedEdges;
                const int vB = result.cellVariant[(y + 1) * W + x];
                if (vB < 0 || vB >= static_cast<int>(m_variants.size()) ||
                    m_variants[vA].sockets[0] != m_variants[vB].sockets[2])
                {
                    ++outMismatchedEdges;
                }
            }

            // Verify border seal if enabled
            if (cfg.sealBorder) {
                if (y == H - 1 && m_variants[vA].sockets[0] != WFCSocket::Solid) ++outMismatchedEdges;
                if (x == W - 1 && m_variants[vA].sockets[1] != WFCSocket::Solid) ++outMismatchedEdges;
                if (y == 0     && m_variants[vA].sockets[2] != WFCSocket::Solid) ++outMismatchedEdges;
                if (x == 0     && m_variants[vA].sockets[3] != WFCSocket::Solid) ++outMismatchedEdges;
            }
        }
    }

    return (outMismatchedEdges == 0) && (outCheckedEdges > 0);
}

WFCMeshOutput WFCGenerator::BuildDungeonMesh(const WFCGridResult& result, const WFCConfig& cfg) const {
    auto t0 = std::chrono::steady_clock::now();

    WFCMeshOutput out{};
    const int W = result.width;
    const int H = result.height;
    if (W <= 0 || H <= 0 || static_cast<int>(result.cellVariant.size()) != W * H) {
        return out;
    }

    const float S  = std::max(1.0f, cfg.tileSize);
    const float WH = std::max(2.6f, cfg.wallHeight);
    const float FT = std::max(0.10f, cfg.floorThick);
    const float wallT = S * 0.22f; // Wall thickness on each corridor/room edge (leaves 56% open corridor width >= 2.2m!)
    const float doorClearZ = std::min(WH - 0.55f, 2.45f); // > 2.0m AI NavGrid agentHeight clearance!

    // Center the dungeon neatly around cfg.origin in XY, floor top at cfg.origin.z
    const float offX = cfg.origin.x - 0.5f * static_cast<float>(W) * S;
    const float offY = cfg.origin.y - 0.5f * static_cast<float>(H) * S;
    const float z0   = cfg.origin.z;

    out.vertices.reserve(static_cast<size_t>(W * H) * 48u);
    out.indices.reserve(static_cast<size_t>(W * H) * 72u);

    const glm::vec3 colFloorA(0.36f, 0.38f, 0.41f);
    const glm::vec3 colFloorB(0.31f, 0.33f, 0.36f);
    const glm::vec3 colCorrFloor(0.42f, 0.38f, 0.33f);
    const glm::vec3 colWall(0.54f, 0.52f, 0.49f);
    const glm::vec3 colSolidTop(0.24f, 0.25f, 0.28f);
    const glm::vec3 colPillar(0.64f, 0.58f, 0.46f);
    const glm::vec3 colArchLintel(0.72f, 0.62f, 0.42f);

    for (int y = 0; y < H; ++y) {
        for (int x = 0; x < W; ++x) {
            const int vIdx = result.cellVariant[y * W + x];
            if (vIdx < 0 || vIdx >= static_cast<int>(m_variants.size())) continue;
            const auto& v = m_variants[vIdx];

            const float cx0 = offX + static_cast<float>(x) * S;
            const float cy0 = offY + static_cast<float>(y) * S;
            const float cx1 = cx0 + S;
            const float cy1 = cy0 + S;

            // Solid massif block (only emit solid block if adjacent to at least one walkable tile to keep polycount clean!)
            if (v.archetype == WFCTileArchetype::SolidWall) {
                bool touchesWalkable = false;
                for (int d = 0; d < 4; ++d) {
                    const int nx = x + kDirDX[d];
                    const int ny = y + kDirDY[d];
                    if (nx >= 0 && nx < W && ny >= 0 && ny < H) {
                        const int nv = result.cellVariant[ny * W + nx];
                        if (nv >= 0 && nv < static_cast<int>(m_variants.size()) && m_variants[nv].walkable) {
                            touchesWalkable = true;
                            break;
                        }
                    }
                }
                if (touchesWalkable) {
                    AppendBox(out.vertices, out.indices,
                              {cx0, cy0, z0}, {cx1, cy1, z0 + WH}, colSolidTop);
                }
                continue;
            }

            // Walkable floor slab (Z in [z0 - FT, z0])
            const bool isCorr = (v.archetype == WFCTileArchetype::CorridorStraight ||
                                 v.archetype == WFCTileArchetype::CorridorCorner ||
                                 v.archetype == WFCTileArchetype::CorridorJunction);
            const glm::vec3 floorCol = isCorr
                ? colCorrFloor
                : (((x + y) & 1) == 0 ? colFloorA : colFloorB);
            AppendBox(out.vertices, out.indices,
                      {cx0, cy0, z0 - FT}, {cx1, cy1, z0}, floorCol);

            // Emit 4 edge wall/doorway segments strictly from the tile's exact sockets [N, E, S, W]
            // This guarantees 100% geometric alignment with WFC socket compatibility!
            const bool hasOpenRoom = (v.sockets[0] == WFCSocket::OpenRoom ||
                                      v.sockets[1] == WFCSocket::OpenRoom ||
                                      v.sockets[2] == WFCSocket::OpenRoom ||
                                      v.sockets[3] == WFCSocket::OpenRoom);

            // Corner pillars (always emitted on corners where at least one adjacent edge is NOT OpenRoom)
            auto emitCornerPillar = [&](float px0, float py0, float px1, float py1,
                                        WFCSocket sA, WFCSocket sB)
            {
                if (sA != WFCSocket::OpenRoom || sB != WFCSocket::OpenRoom) {
                    AppendBox(out.vertices, out.indices,
                              {px0, py0, z0}, {px1, py1, z0 + WH}, colPillar);
                }
            };
            emitCornerPillar(cx0,        cy1 - wallT, cx0 + wallT, cy1,        v.sockets[0], v.sockets[3]); // NW
            emitCornerPillar(cx1 - wallT, cy1 - wallT, cx1,        cy1,        v.sockets[0], v.sockets[1]); // NE
            emitCornerPillar(cx0,        cy0,         cx0 + wallT, cy0 + wallT, v.sockets[2], v.sockets[3]); // SW
            emitCornerPillar(cx1 - wallT, cy0,         cx1,        cy0 + wallT, v.sockets[2], v.sockets[1]); // SE

            // Edge spans (between corner pillars)
            // North edge (+Y)
            if (v.sockets[0] == WFCSocket::Solid) {
                AppendBox(out.vertices, out.indices,
                          {cx0 + wallT, cy1 - wallT, z0}, {cx1 - wallT, cy1, z0 + WH}, colWall);
            } else if (v.sockets[0] == WFCSocket::Corridor && hasOpenRoom) {
                // Sculpted overhead stone archway lintel (2.45m clearance for AI NavGrid!)
                AppendBox(out.vertices, out.indices,
                          {cx0 + wallT, cy1 - wallT, z0 + doorClearZ}, {cx1 - wallT, cy1, z0 + WH}, colArchLintel);
            }

            // South edge (-Y)
            if (v.sockets[2] == WFCSocket::Solid) {
                AppendBox(out.vertices, out.indices,
                          {cx0 + wallT, cy0, z0}, {cx1 - wallT, cy0 + wallT, z0 + WH}, colWall);
            } else if (v.sockets[2] == WFCSocket::Corridor && hasOpenRoom) {
                AppendBox(out.vertices, out.indices,
                          {cx0 + wallT, cy0, z0 + doorClearZ}, {cx1 - wallT, cy0 + wallT, z0 + WH}, colArchLintel);
            }

            // East edge (+X)
            if (v.sockets[1] == WFCSocket::Solid) {
                AppendBox(out.vertices, out.indices,
                          {cx1 - wallT, cy0 + wallT, z0}, {cx1, cy1 - wallT, z0 + WH}, colWall);
            } else if (v.sockets[1] == WFCSocket::Corridor && hasOpenRoom) {
                AppendBox(out.vertices, out.indices,
                          {cx1 - wallT, cy0 + wallT, z0 + doorClearZ}, {cx1, cy1 - wallT, z0 + WH}, colArchLintel);
            }

            // West edge (-X)
            if (v.sockets[3] == WFCSocket::Solid) {
                AppendBox(out.vertices, out.indices,
                          {cx0, cy0 + wallT, z0}, {cx0 + wallT, cy1 - wallT, z0 + WH}, colWall);
            } else if (v.sockets[3] == WFCSocket::Corridor && hasOpenRoom) {
                AppendBox(out.vertices, out.indices,
                          {cx0, cy0 + wallT, z0 + doorClearZ}, {cx0 + wallT, cy1 - wallT, z0 + WH}, colArchLintel);
            }
        }
    }

    // Validate 0 NaN & 0 degenerate triangles
    for (const auto& v : out.vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z) ||
            !std::isfinite(v.normal.x) || !std::isfinite(v.normal.y) || !std::isfinite(v.normal.z))
        {
            ++out.nanCount;
        }
    }
    for (size_t i = 0; i + 2 < out.indices.size(); i += 3) {
        const glm::vec3& a = out.vertices[out.indices[i + 0]].pos;
        const glm::vec3& b = out.vertices[out.indices[i + 1]].pos;
        const glm::vec3& c = out.vertices[out.indices[i + 2]].pos;
        if (glm::length(glm::cross(b - a, c - a)) < 1e-7f) {
            ++out.degenerateCount;
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    const_cast<WFCStats&>(m_stats).meshBuildTimeMs =
        std::chrono::duration<float, std::milli>(t1 - t0).count();
    const_cast<WFCStats&>(m_stats).vertexCount   = static_cast<uint32_t>(out.vertices.size());
    const_cast<WFCStats&>(m_stats).triangleCount = static_cast<uint32_t>(out.indices.size() / 3u);

    return out;
}

} // namespace Cogent::Geometry
