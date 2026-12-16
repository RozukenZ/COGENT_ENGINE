#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Tilemap2D.hpp"
#include <algorithm>
#include <cmath>

namespace Cogent::Scene {

uint8_t Tilemap2DSystem::MaskDiagonals(uint8_t raw8BitMask) {
    using namespace TileDirBits;
    uint8_t m = raw8BitMask & Cardinals;
    if ((raw8BitMask & NE) && ((m & (N | E)) == (N | E))) m |= NE;
    if ((raw8BitMask & SE) && ((m & (S | E)) == (S | E))) m |= SE;
    if ((raw8BitMask & SW) && ((m & (S | W)) == (S | W))) m |= SW;
    if ((raw8BitMask & NW) && ((m & (N | W)) == (N | W))) m |= NW;
    return m;
}

const std::array<uint8_t, 256>& Tilemap2DSystem::GetBlob47LUT() {
    static const std::array<uint8_t, 256> kLut = []() {
        std::array<uint8_t, 256> lut{};
        std::array<int8_t, 256> uniqueRank{};
        uniqueRank.fill(-1);

        // Assign canonical ascending ranks 0..46 to all 47 reachable diagonal-guarded bitmasks
        // Guarantees: masked=0 (isolated) -> ID 0, masked=255 (all 8 neighbors) -> ID 46!
        uint8_t nextId = 0;
        for (int m = 0; m < 256; ++m) {
            const uint8_t masked = MaskDiagonals(static_cast<uint8_t>(m));
            if (uniqueRank[masked] < 0) {
                uniqueRank[masked] = static_cast<int8_t>(nextId++);
            }
        }
        for (int m = 0; m < 256; ++m) {
            const uint8_t masked = MaskDiagonals(static_cast<uint8_t>(m));
            lut[static_cast<size_t>(m)] = static_cast<uint8_t>(uniqueRank[masked]);
        }
        return lut;
    }();
    return kLut;
}

uint8_t Tilemap2DSystem::LookupBlob47(uint8_t raw8BitMask) {
    return GetBlob47LUT()[raw8BitMask];
}

glm::vec2 Tilemap2DSystem::GridToLocal2D(int col, int row, float tileW, float tileH, TileGridMode mode) {
    const float W = std::max(0.05f, tileW);
    const float H = std::max(0.05f, tileH);
    const float c = static_cast<float>(col);
    const float r = static_cast<float>(row);

    switch (mode) {
        case TileGridMode::Isometric:
            // Classic 2D Isometric Diamond Projection: x = (col - row)*W/2, y = (col + row)*H/2
            return glm::vec2((c - r) * (W * 0.5f), (c + r) * (H * 0.5f));
        case TileGridMode::Hexagonal: {
            // Pointy-Top Odd-Row Offset Hexagonal Grid
            const float xOff = ((row & 1) != 0) ? 0.5f : 0.0f;
            return glm::vec2(W * (c + xOff), r * (0.75f * H));
        }
        case TileGridMode::Rectangular:
        default:
            return glm::vec2(c * W, r * H);
    }
}

glm::ivec2 Tilemap2DSystem::Local2DToGrid(const glm::vec2& localXY, float tileW, float tileH, TileGridMode mode) {
    const float W = std::max(0.05f, tileW);
    const float H = std::max(0.05f, tileH);

    switch (mode) {
        case TileGridMode::Isometric: {
            const float fc = (localXY.x / W) + (localXY.y / H);
            const float fr = (localXY.y / H) - (localXY.x / W);
            return glm::ivec2(static_cast<int>(std::lround(fc)), static_cast<int>(std::lround(fr)));
        }
        case TileGridMode::Hexagonal: {
            const int approxR = static_cast<int>(std::lround(localXY.y / (0.75f * H)));
            const float xOff  = ((approxR & 1) != 0) ? 0.5f : 0.0f;
            const int approxC = static_cast<int>(std::lround((localXY.x / W) - xOff));

            // Refine against 3x3 local hex neighbors for exact Euclidean Voronoi nearest cell
            glm::ivec2 best(approxC, approxR);
            float bestDistSq = 1e30f;
            for (int dr = -1; dr <= 1; ++dr) {
                for (int dc = -1; dc <= 1; ++dc) {
                    const int tc = approxC + dc;
                    const int tr = approxR + dr;
                    const glm::vec2 p = GridToLocal2D(tc, tr, W, H, TileGridMode::Hexagonal);
                    const glm::vec2 d = p - localXY;
                    const float d2 = glm::dot(d, d);
                    if (d2 < bestDistSq) {
                        bestDistSq = d2;
                        best = glm::ivec2(tc, tr);
                    }
                }
            }
            return best;
        }
        case TileGridMode::Rectangular:
        default:
            return glm::ivec2(
                static_cast<int>(std::lround(localXY.x / W)),
                static_cast<int>(std::lround(localXY.y / H))
            );
    }
}

uint8_t Tilemap2DSystem::ComputeCellRawMask(
    const std::vector<uint8_t>& cells,
    int width,
    int height,
    int col,
    int row,
    bool matchSameType)
{
    if (width <= 0 || height <= 0 || static_cast<int>(cells.size()) < width * height) return 0u;
    if (col < 0 || col >= width || row < 0 || row >= height) return 0u;

    const uint8_t center = cells[static_cast<size_t>(row) * width + col];
    if (center == 0u) return 0u;

    auto sameAt = [&](int c, int r) -> bool {
        if (c < 0 || c >= width || r < 0 || r >= height) return false;
        const uint8_t v = cells[static_cast<size_t>(r) * width + c];
        return matchSameType ? (v == center) : (v != 0u);
    };

    using namespace TileDirBits;
    uint8_t raw = 0u;
    // Note: row + 1 = North (+Y/+Z visual up), row - 1 = South
    if (sameAt(col,     row + 1)) raw |= N;
    if (sameAt(col + 1, row + 1)) raw |= NE;
    if (sameAt(col + 1, row    )) raw |= E;
    if (sameAt(col + 1, row - 1)) raw |= SE;
    if (sameAt(col,     row - 1)) raw |= S;
    if (sameAt(col - 1, row - 1)) raw |= SW;
    if (sameAt(col - 1, row    )) raw |= W;
    if (sameAt(col - 1, row + 1)) raw |= NW;
    return raw;
}

std::vector<TilemapCellInfo> Tilemap2DSystem::EvaluateAllCells(
    const std::vector<uint8_t>& cells,
    int width,
    int height,
    float tileW,
    float tileH,
    TileGridMode mode,
    bool matchSameType)
{
    std::vector<TilemapCellInfo> out;
    if (width <= 0 || height <= 0 || static_cast<int>(cells.size()) < width * height) return out;
    out.reserve(static_cast<size_t>(width * height));

    for (int r = 0; r < height; ++r) {
        for (int c = 0; c < width; ++c) {
            const uint8_t t = cells[static_cast<size_t>(r) * width + c];
            if (t == 0u) continue;
            const uint8_t raw    = ComputeCellRawMask(cells, width, height, c, r, matchSameType);
            const uint8_t masked = MaskDiagonals(raw);
            TilemapCellInfo info{};
            info.col         = c;
            info.row         = r;
            info.tileType    = t;
            info.maskedBits  = masked;
            info.blobId      = LookupBlob47(raw);
            info.localCenter = GridToLocal2D(c, r, tileW, tileH, mode);
            out.push_back(info);
        }
    }
    return out;
}

void Tilemap2DSystem::PopulateDemoPattern(std::vector<uint8_t>& cells, int width, int height) {
    const int W = std::max(1, width);
    const int H = std::max(1, height);
    cells.assign(static_cast<size_t>(W * H), 0u);
    auto set = [&](int c, int r, uint8_t v) {
        if (c >= 0 && c < W && r >= 0 && r < H) {
            cells[static_cast<size_t>(r) * W + c] = v;
        }
    };

    // Main L-shaped Grass island (creates full interior ID=46, outer corners, AND an inner corner!)
    for (int r = 1; r < std::min(H - 1, 7); ++r) {
        for (int c = 1; c < std::min(W - 1, 7); ++c) {
            if (c >= 5 && r >= 5) continue; // Carve top-right notch -> creates inner corner at (4,4)!
            set(c, r, 2u);
        }
    }
    // Stone bridge & bastion on the right side
    for (int c = 7; c < std::min(W - 1, 11); ++c) {
        set(c, 3, 1u);
        set(c, 4, 1u);
    }
    for (int r = 2; r < std::min(H - 1, 6); ++r) {
        set(std::min(W - 2, 10), r, 1u);
    }
    // Isolated pillar (tests Blob ID == 0!)
    if (W >= 10 && H >= 10) {
        set(W - 2, H - 2, 4u);
    }
    // Water pond tucked beside the notch
    if (W >= 8 && H >= 8) {
        set(5, 5, 3u);
        set(6, 5, 3u);
        set(5, 6, 3u);
    }
}

glm::vec4 Tilemap2DSystem::GetTilePaletteColor(uint8_t tileType) {
    switch (tileType) {
        case 1:  return glm::vec4(0.52f, 0.54f, 0.58f, 1.0f); // Stone Wall / Slate
        case 2:  return glm::vec4(0.24f, 0.58f, 0.28f, 1.0f); // Grass Ground
        case 3:  return glm::vec4(0.18f, 0.50f, 0.84f, 0.92f); // Water Pool
        case 4:  return glm::vec4(0.86f, 0.68f, 0.24f, 1.0f); // Gold / Masonry Trim
        default: return glm::vec4(0.0f);
    }
}

TilemapMeshOutput Tilemap2DSystem::BuildBatchedMesh(
    const std::vector<uint8_t>& cells,
    int width,
    int height,
    float tileW,
    float tileH,
    TileGridMode mode)
{
    TilemapMeshOutput out{};
    const auto infos = EvaluateAllCells(cells, width, height, tileW, tileH, mode, true);
    const float hw = std::max(0.025f, tileW * 0.5f);
    const float hh = std::max(0.025f, tileH * 0.5f);

    out.vertices.reserve(infos.size() * 7u);
    out.indices.reserve(infos.size() * 18u);

    for (const auto& cell : infos) {
        const glm::vec3 baseCol = glm::vec3(GetTilePaletteColor(cell.tileType));
        // Subtle shade modulation from Blob ID so borders/corners are visually distinct even in pure vertex color
        const float edgeShade = (cell.blobId == 46u) ? 1.0f : (cell.blobId == 0u ? 1.15f : 0.90f);
        const glm::vec3 col = glm::clamp(baseCol * edgeShade, glm::vec3(0.02f), glm::vec3(1.0f));
        const float cx = cell.localCenter.x;
        const float cy = cell.localCenter.y;
        const uint32_t base = static_cast<uint32_t>(out.vertices.size());

        auto pushV = [&](float x, float y, float u, float v) {
            Vertex vt{};
            vt.pos      = glm::vec3(x, y, 0.0f);
            vt.normal   = glm::vec3(0.0f, 0.0f, 1.0f);
            vt.color    = col;
            vt.texCoord = glm::vec2(u, v);
            out.vertices.push_back(vt);
        };

        if (mode == TileGridMode::Isometric) {
            // 4-vertex diamond quad
            pushV(cx,      cy - hh, 0.5f, 0.0f);
            pushV(cx + hw, cy,      1.0f, 0.5f);
            pushV(cx,      cy + hh, 0.5f, 1.0f);
            pushV(cx - hw, cy,      0.0f, 0.5f);
            out.indices.push_back(base + 0); out.indices.push_back(base + 1); out.indices.push_back(base + 2);
            out.indices.push_back(base + 0); out.indices.push_back(base + 2); out.indices.push_back(base + 3);
        } else if (mode == TileGridMode::Hexagonal) {
            // 7-vertex pointy-top hexagon fan (6 triangles)
            pushV(cx, cy, 0.5f, 0.5f);
            for (int k = 0; k < 6; ++k) {
                const float ang = glm::radians(30.0f + 60.0f * static_cast<float>(k));
                const float vx = cx + hw * std::cos(ang) * 1.1547005f; // 2/sqrt(3) circumradius for exact hex tiling!
                const float vy = cy + hh * std::sin(ang);
                pushV(vx, vy, 0.5f + 0.5f * std::cos(ang), 0.5f + 0.5f * std::sin(ang));
            }
            for (int k = 0; k < 6; ++k) {
                out.indices.push_back(base);
                out.indices.push_back(base + 1u + static_cast<uint32_t>(k));
                out.indices.push_back(base + 1u + static_cast<uint32_t>((k + 1) % 6));
            }
        } else {
            // Rectangular 4-vertex quad
            pushV(cx - hw, cy - hh, 0.0f, 0.0f);
            pushV(cx + hw, cy - hh, 1.0f, 0.0f);
            pushV(cx + hw, cy + hh, 1.0f, 1.0f);
            pushV(cx - hw, cy + hh, 0.0f, 1.0f);
            out.indices.push_back(base + 0); out.indices.push_back(base + 1); out.indices.push_back(base + 2);
            out.indices.push_back(base + 0); out.indices.push_back(base + 2); out.indices.push_back(base + 3);
        }
        ++out.tileCount;
    }

    for (const auto& v : out.vertices) {
        if (!std::isfinite(v.pos.x) || !std::isfinite(v.pos.y) || !std::isfinite(v.pos.z)) {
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
    return out;
}

} // namespace Cogent::Scene
