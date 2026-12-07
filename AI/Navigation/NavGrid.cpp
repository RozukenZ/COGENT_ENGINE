#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NavGrid.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::AI {

void NavGrid::bakeFromScene(
    const std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain,
    float cellSize,
    float agentRadius,
    float minExtent,
    float maxExtent
) {
    auto t0 = std::chrono::high_resolution_clock::now();

    m_cellSize = std::clamp(cellSize, 0.35f, 3.0f);
    m_originXY = glm::vec2(minExtent, minExtent);
    float span = std::max(4.0f, maxExtent - minExtent);
    m_width  = std::clamp(static_cast<int>(std::ceil(span / m_cellSize)), 8, 256);
    m_height = std::clamp(static_cast<int>(std::ceil(span / m_cellSize)), 8, 256);

    const size_t total = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    m_cells.assign(total, NavCell{});

    // 1. Sample Terrain elevation if active
    const bool hasTerrain = (terrain && terrain->GetStats().hasActiveTerrain);
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            auto& c = m_cells[static_cast<size_t>(y) * m_width + x];
            c.walkable = 1;
            c.isWater  = 0;
            c.cost     = 1.0f;
            float wx = m_originXY.x + (static_cast<float>(x) + 0.5f) * m_cellSize;
            float wy = m_originXY.y + (static_cast<float>(y) + 0.5f) * m_cellSize;
            c.heightZ = hasTerrain ? terrain->SampleHeightAt(wx, wy) : 0.0f;
        }
    }

    // 2. Rasterize Ground surfaces, Water costs, and Static Obstacles (Walls / Blocks / Pillars)
    const float inflate = std::clamp(agentRadius * 0.72f, 0.05f, 1.2f);
    for (const auto& obj : objects) {
        if (!obj.visible || obj.isLight || obj.meshID == MESH_EMPTY || obj.vfx.enabled) continue;
        if (obj.aiAgent.enabled || obj.aiAgent.isAITarget || obj.skeleton.enabled || obj.bodyPartRole != BodyPartRole::None) continue;
        if (obj.isTerrainMesh || obj.isTerrainNode) continue;

        glm::vec3 pos = glm::vec3(obj.model[3]);
        float sx = glm::length(glm::vec3(obj.model[0]));
        float sy = glm::length(glm::vec3(obj.model[1]));
        float sz = glm::length(glm::vec3(obj.model[2]));
        float hx = (obj.meshID == MESH_PLANE) ? (sx * 5.0f) : (sx * 0.5f);
        float hy = (obj.meshID == MESH_PLANE) ? (sy * 5.0f) : (sy * 0.5f);
        float topZ = (obj.meshID == MESH_PLANE) ? pos.z : (pos.z + sz * 0.5f);
        float botZ = (obj.meshID == MESH_PLANE) ? (pos.z - 0.1f) : (pos.z - sz * 0.5f);

        bool isWater = obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water;
        // [OLD CODE] Only counted objects with physics.enabled == true && Static, missing normal user-placed cubes/walls!
        // bool isWallOrObstacle = (obj.surface.tag == SurfaceTagType::Wall) ||
        //                         (!isWater && obj.surface.tag != SurfaceTagType::Ground &&
        //                          obj.meshID != MESH_PLANE &&
        //                          obj.physics.enabled && obj.physics.motionType == PhysicsMotionType::Static &&
        //                          !obj.physics.isSensor &&
        //                          topZ > 0.35f && botZ < 2.2f);
        // [FIX-14] Treat explicit Walls and static/non-dynamic solid scene geometry resting near walkable elevation as obstacles
        bool isStaticOrUnphysical = (!obj.physics.enabled || (obj.physics.motionType == PhysicsMotionType::Static && !obj.physics.isSensor));
        bool isWallOrObstacle = (obj.surface.tag == SurfaceTagType::Wall) ||
                                (!isWater && obj.surface.tag != SurfaceTagType::Ground &&
                                 obj.meshID != MESH_PLANE &&
                                 isStaticOrUnphysical &&
                                 topZ > 0.30f && botZ < 2.4f);
        bool isGroundSurface = (obj.surface.tag == SurfaceTagType::Ground) ||
                               (!isWater && !isWallOrObstacle && obj.meshID == MESH_PLANE);

        float pad = isWallOrObstacle ? inflate : 0.0f;
        int minX = std::clamp(static_cast<int>(std::floor(((pos.x - hx - pad) - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int maxX = std::clamp(static_cast<int>(std::floor(((pos.x + hx + pad) - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int minY = std::clamp(static_cast<int>(std::floor(((pos.y - hy - pad) - m_originXY.y) / m_cellSize)), 0, m_height - 1);
        int maxY = std::clamp(static_cast<int>(std::floor(((pos.y + hy + pad) - m_originXY.y) / m_cellSize)), 0, m_height - 1);

        if (isWallOrObstacle) {
            for (int cy = minY; cy <= maxY; ++cy) {
                for (int cx = minX; cx <= maxX; ++cx) {
                    m_cells[static_cast<size_t>(cy) * m_width + cx].walkable = 0;
                }
            }
        } else if (isWater) {
            for (int cy = minY; cy <= maxY; ++cy) {
                for (int cx = minX; cx <= maxX; ++cx) {
                    auto& c = m_cells[static_cast<size_t>(cy) * m_width + cx];
                    c.isWater = 1;
                    c.cost    = 3.5f;
                    c.heightZ = std::max(c.heightZ, topZ);
                }
            }
        } else if (isGroundSurface) {
            for (int cy = minY; cy <= maxY; ++cy) {
                for (int cx = minX; cx <= maxX; ++cx) {
                    auto& c = m_cells[static_cast<size_t>(cy) * m_width + cx];
                    c.heightZ = std::max(c.heightZ, topZ);
                }
            }
        }
    }

    // 3. Border safety ring (keep agents cleanly inside the baked arena!)
    for (int x = 0; x < m_width; ++x) {
        m_cells[x].walkable = 0;
        m_cells[static_cast<size_t>(m_height - 1) * m_width + x].walkable = 0;
    }
    for (int y = 0; y < m_height; ++y) {
        m_cells[static_cast<size_t>(y) * m_width].walkable = 0;
        m_cells[static_cast<size_t>(y) * m_width + (m_width - 1)].walkable = 0;
    }

    uint32_t walkCnt = 0, blockCnt = 0;
    for (const auto& c : m_cells) {
        if (c.walkable) walkCnt++;
        else blockCnt++;
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    m_stats.width         = m_width;
    m_stats.height        = m_height;
    m_stats.totalCells    = static_cast<uint32_t>(total);
    m_stats.walkableCells = walkCnt;
    m_stats.blockedCells  = blockCnt;
    m_stats.cellSize      = m_cellSize;
    m_stats.lastBakeMs    = std::chrono::duration<float, std::milli>(t1 - t0).count();
    m_stats.bakeVersion++;
}

bool NavGrid::worldToCell(const glm::vec3& worldPos, int& outX, int& outY) const {
    if (!isValid()) return false;
    outX = static_cast<int>(std::floor((worldPos.x - m_originXY.x) / m_cellSize));
    outY = static_cast<int>(std::floor((worldPos.y - m_originXY.y) / m_cellSize));
    if (outX < 0 || outX >= m_width || outY < 0 || outY >= m_height) {
        outX = std::clamp(outX, 0, m_width - 1);
        outY = std::clamp(outY, 0, m_height - 1);
        return false;
    }
    return true;
}

glm::vec3 NavGrid::cellToWorld(int cx, int cy) const {
    if (!isValid()) return glm::vec3(0.0f);
    cx = std::clamp(cx, 0, m_width - 1);
    cy = std::clamp(cy, 0, m_height - 1);
    const auto& c = m_cells[static_cast<size_t>(cy) * m_width + cx];
    return glm::vec3(
        m_originXY.x + (static_cast<float>(cx) + 0.5f) * m_cellSize,
        m_originXY.y + (static_cast<float>(cy) + 0.5f) * m_cellSize,
        c.heightZ
    );
}

bool NavGrid::isCellWalkable(int cx, int cy) const {
    if (cx < 0 || cx >= m_width || cy < 0 || cy >= m_height) return false;
    return m_cells[static_cast<size_t>(cy) * m_width + cx].walkable != 0;
}

bool NavGrid::isWorldWalkable(const glm::vec3& worldPos) const {
    int cx = 0, cy = 0;
    if (!worldToCell(worldPos, cx, cy)) return false;
    return isCellWalkable(cx, cy);
}

float NavGrid::sampleHeightZ(const glm::vec3& worldPos) const {
    if (!isValid()) return 0.0f;
    int cx = 0, cy = 0;
    worldToCell(worldPos, cx, cy);
    return m_cells[static_cast<size_t>(cy) * m_width + cx].heightZ;
}

bool NavGrid::findNearestWalkableCell(int cx, int cy, int& outX, int& outY, int maxRadiusCells) const {
    if (!isValid()) return false;
    cx = std::clamp(cx, 0, m_width - 1);
    cy = std::clamp(cy, 0, m_height - 1);
    if (isCellWalkable(cx, cy)) {
        outX = cx; outY = cy;
        return true;
    }
    for (int r = 1; r <= maxRadiusCells; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dy) != r) continue;
                int nx = cx + dx, ny = cy + dy;
                if (isCellWalkable(nx, ny)) {
                    outX = nx; outY = ny;
                    return true;
                }
            }
        }
    }
    return false;
}

glm::vec3 NavGrid::sampleWalkablePoint(uint32_t seed) const {
    if (!isValid() || m_stats.walkableCells == 0) return glm::vec3(0.0f);
    uint32_t h = seed * 747796405u + 2891336453u;
    for (int attempt = 0; attempt < 24; ++attempt) {
        h ^= h >> 15;
        h *= 2246822519u;
        int cx = 1 + static_cast<int>(h % static_cast<uint32_t>(std::max(1, m_width - 2)));
        h ^= h >> 13;
        h *= 3266489917u;
        int cy = 1 + static_cast<int>(h % static_cast<uint32_t>(std::max(1, m_height - 2)));
        if (isCellWalkable(cx, cy)) {
            return cellToWorld(cx, cy);
        }
    }
    return glm::vec3(0.0f);
}

bool NavGrid::hasGridLineOfSight(int x0, int y0, int x1, int y1) const {
    int dx = std::abs(x1 - x0);
    int dy = std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    int x = x0, y = y0;
    while (true) {
        if (!isCellWalkable(x, y)) return false;
        if (x == x1 && y == y1) break;
        int e2 = 2 * err;
        int prevX = x, prevY = y;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 <  dx) { err += dx; y += sy; }
        // Supercover corner guard: if diagonal step, both orthogonal neighbors must be clear
        if (x != prevX && y != prevY) {
            if (!isCellWalkable(x, prevY) || !isCellWalkable(prevX, y)) return false;
        }
    }
    return true;
}

bool NavGrid::hasLineOfSight(const glm::vec3& worldA, const glm::vec3& worldB) const {
    if (!isValid()) return true;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    worldToCell(worldA, x0, y0);
    worldToCell(worldB, x1, y1);
    return hasGridLineOfSight(x0, y0, x1, y1);
}

bool NavGrid::findPath(
    const glm::vec3& startWorld,
    const glm::vec3& goalWorld,
    std::vector<glm::vec3>& outPath,
    AStarScratch& scratch
) const {
    outPath.clear();
    if (!isValid()) return false;

    int sx = 0, sy = 0, gx = 0, gy = 0;
    worldToCell(startWorld, sx, sy);
    worldToCell(goalWorld, gx, gy);

    if (!findNearestWalkableCell(sx, sy, sx, sy, 6)) return false;
    if (!findNearestWalkableCell(gx, gy, gx, gy, 8)) return false;

    if (sx == gx && sy == gy) {
        outPath.push_back(cellToWorld(gx, gy));
        return true;
    }

    // Fast path: direct clear Line-of-Sight skips A* completely!
    if (hasGridLineOfSight(sx, sy, gx, gy)) {
        outPath.push_back(cellToWorld(gx, gy));
        return true;
    }

    const int32_t startIdx = sy * m_width + sx;
    const int32_t goalIdx  = gy * m_width + gx;
    const size_t  total    = m_cells.size();

    scratch.prepare(total);
    const uint32_t st = scratch.stamp;

    auto heuristic = [](int x0, int y0, int x1, int y1) -> float {
        float dx = static_cast<float>(std::abs(x1 - x0));
        float dy = static_cast<float>(std::abs(y1 - y0));
        float mn = std::min(dx, dy);
        float mx = std::max(dx, dy);
        return 1.41421356f * mn + (mx - mn);
    };

    auto heapPush = [&](float f, int32_t idx) {
        auto& h = scratch.heap;
        h.push_back({f, idx});
        size_t i = h.size() - 1;
        while (i > 0) {
            size_t p = (i - 1) >> 1;
            if (h[p].f <= h[i].f) break;
            std::swap(h[p], h[i]);
            i = p;
        }
    };

    auto heapPop = [&]() -> int32_t {
        auto& h = scratch.heap;
        int32_t top = h.front().idx;
        h.front() = h.back();
        h.pop_back();
        size_t n = h.size();
        size_t i = 0;
        while (true) {
            size_t l = (i << 1) + 1;
            size_t r = l + 1;
            size_t s = i;
            if (l < n && h[l].f < h[s].f) s = l;
            if (r < n && h[r].f < h[s].f) s = r;
            if (s == i) break;
            std::swap(h[i], h[s]);
            i = s;
        }
        return top;
    };

    scratch.gScore[startIdx]    = 0.0f;
    scratch.parent[startIdx]    = -1;
    scratch.openStamp[startIdx] = st;
    heapPush(heuristic(sx, sy, gx, gy), startIdx);

    static constexpr int kDX[8]   = { 1, -1, 0,  0, 1,  1, -1, -1 };
    static constexpr int kDY[8]   = { 0,  0, 1, -1, 1, -1,  1, -1 };
    static constexpr float kStep[8] = { 1.0f, 1.0f, 1.0f, 1.0f, 1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f };

    bool found = false;
    int expansions = 0;
    const int maxExpansions = std::min<int>(static_cast<int>(total), 2400);

    while (!scratch.heap.empty() && expansions < maxExpansions) {
        int32_t cur = heapPop();
        if (scratch.closedStamp[cur] == st) continue;
        scratch.closedStamp[cur] = st;
        expansions++;

        if (cur == goalIdx) {
            found = true;
            break;
        }

        int cx = cur % m_width;
        int cy = cur / m_width;
        float curG = scratch.gScore[cur];

        for (int dir = 0; dir < 8; ++dir) {
            int nx = cx + kDX[dir];
            int ny = cy + kDY[dir];
            if (!isCellWalkable(nx, ny)) continue;

            // Corner-cutting prevention on diagonals
            if (dir >= 4) {
                if (!isCellWalkable(cx + kDX[dir], cy) || !isCellWalkable(cx, cy + kDY[dir])) continue;
            }

            int32_t nIdx = ny * m_width + nx;
            if (scratch.closedStamp[nIdx] == st) continue;

            float stepCost = kStep[dir] * m_cells[nIdx].cost;
            float tentG = curG + stepCost;
            if (scratch.openStamp[nIdx] != st || tentG < scratch.gScore[nIdx]) {
                scratch.gScore[nIdx]    = tentG;
                scratch.parent[nIdx]    = cur;
                scratch.openStamp[nIdx] = st;
                float f = tentG + heuristic(nx, ny, gx, gy) * 1.02f;
                heapPush(f, nIdx);
            }
        }
    }

    if (!found) return false;

    // Reconstruct raw grid cell path
    std::vector<std::pair<int, int>> rawCells;
    rawCells.reserve(64);
    for (int32_t c = goalIdx; c >= 0; c = scratch.parent[c]) {
        rawCells.emplace_back(c % m_width, c / m_width);
        if (c == startIdx) break;
    }
    std::reverse(rawCells.begin(), rawCells.end());
    if (rawCells.empty()) return false;

    // Line-of-Sight Funnel / String-Pulling Smoothing (collapses zig-zags into straight navigable corridors!)
    size_t anchor = 0;
    while (anchor + 1 < rawCells.size()) {
        size_t furthest = anchor + 1;
        for (size_t test = rawCells.size() - 1; test > anchor + 1; --test) {
            if (hasGridLineOfSight(rawCells[anchor].first, rawCells[anchor].second,
                                   rawCells[test].first, rawCells[test].second)) {
                furthest = test;
                break;
            }
        }
        outPath.push_back(cellToWorld(rawCells[furthest].first, rawCells[furthest].second));
        anchor = furthest;
    }
    if (outPath.empty()) {
        outPath.push_back(cellToWorld(gx, gy));
    }
    return true;
}

} // namespace Cogent::AI
