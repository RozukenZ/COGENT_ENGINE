#include "AdvancedNav.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <limits>
#include <queue>

namespace Cogent::AI {

namespace {
constexpr float kSqrt2 = 1.4142135623730950488f;
constexpr float kSqrt3 = 1.7320508075688772935f;

inline float octileHeuristic(int x0, int y0, int x1, int y1) {
    const int dx = std::abs(x1 - x0);
    const int dy = std::abs(y1 - y0);
    const int dMin = (dx < dy) ? dx : dy;
    const int dMax = (dx > dy) ? dx : dy;
    return static_cast<float>(dMax - dMin) + kSqrt2 * static_cast<float>(dMin);
}

struct OpenNode2D {
    float f;
    float g;
    int   idx;
    bool operator>(const OpenNode2D& o) const { return f > o.f; }
};
} // namespace

// ============================================================================
// 1. UniformNavGrid2D — Octile A*, Jump Point Search (AAAI 2011) & Funnel LOS
// ============================================================================

UniformNavGrid2D::UniformNavGrid2D(int width, int height, float cellSize, glm::vec2 originXY) {
    resize(width, height, cellSize, originXY);
}

void UniformNavGrid2D::resize(int width, int height, float cellSize, glm::vec2 originXY) {
    m_width    = std::max(1, width);
    m_height   = std::max(1, height);
    m_cellSize = std::max(0.05f, cellSize);
    m_originXY = originXY;
    m_walkable.assign(static_cast<size_t>(m_width * m_height), 1u);
}

void UniformNavGrid2D::setWalkable(int x, int y, bool walkable) {
    if (!inBounds(x, y)) return;
    m_walkable[static_cast<size_t>(y * m_width + x)] = walkable ? 1u : 0u;
}

void UniformNavGrid2D::fillRectBlocked(int x0, int y0, int x1, int y1) {
    const int minX = std::max(0, std::min(x0, x1));
    const int maxX = std::min(m_width - 1, std::max(x0, x1));
    const int minY = std::max(0, std::min(y0, y1));
    const int maxY = std::min(m_height - 1, std::max(y0, y1));
    for (int y = minY; y <= maxY; ++y) {
        for (int x = minX; x <= maxX; ++x) {
            m_walkable[static_cast<size_t>(y * m_width + x)] = 0u;
        }
    }
}

glm::vec2 UniformNavGrid2D::cellToWorld(int x, int y) const {
    return glm::vec2(
        m_originXY.x + (static_cast<float>(x) + 0.5f) * m_cellSize,
        m_originXY.y + (static_cast<float>(y) + 0.5f) * m_cellSize
    );
}

bool UniformNavGrid2D::worldToCell(float wx, float wy, int& outX, int& outY) const {
    const int cx = static_cast<int>(std::floor((wx - m_originXY.x) / m_cellSize));
    const int cy = static_cast<int>(std::floor((wy - m_originXY.y) / m_cellSize));
    if (!inBounds(cx, cy)) return false;
    outX = cx;
    outY = cy;
    return true;
}

bool UniformNavGrid2D::hasLineOfSight(int x0, int y0, int x1, int y1) const {
    if (!isWalkable(x0, y0) || !isWalkable(x1, y1)) return false;
    // Supercover grid traversal: checks both orthogonal cells whenever a diagonal step crosses a corner!
    int x = x0, y = y0;
    const int dx = std::abs(x1 - x0);
    const int dy = std::abs(y1 - y0);
    const int sx = (x0 < x1) ? 1 : -1;
    const int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    while (x != x1 || y != y1) {
        const int e2 = err * 2;
        const bool stepX = (e2 > -dy);
        const bool stepY = (e2 <  dx);
        if (stepX && stepY) {
            // Supercover corner guard: both adjacent cardinal cells must be walkable!
            if (!isWalkable(x + sx, y) || !isWalkable(x, y + sy)) return false;
            err -= dy;
            err += dx;
            x += sx;
            y += sy;
        } else if (stepX) {
            err -= dy;
            x += sx;
        } else {
            err += dx;
            y += sy;
        }
        if (!isWalkable(x, y)) return false;
    }
    return true;
}

float UniformNavGrid2D::ComputePathLength(const std::vector<GridCell2D>& path) {
    if (path.size() < 2) return 0.0f;
    float total = 0.0f;
    for (size_t i = 1; i < path.size(); ++i) {
        const float dx = static_cast<float>(path[i].x - path[i - 1].x);
        const float dy = static_cast<float>(path[i].y - path[i - 1].y);
        total += std::sqrt(dx * dx + dy * dy);
    }
    return total;
}

PathSolveResult2D UniformNavGrid2D::findPathAStar(GridCell2D start, GridCell2D goal) const {
    const auto t0 = std::chrono::high_resolution_clock::now();
    PathSolveResult2D res{};
    if (!isWalkable(start.x, start.y) || !isWalkable(goal.x, goal.y)) return res;

    const int n = m_width * m_height;
    const int startIdx = start.y * m_width + start.x;
    const int goalIdx  = goal.y * m_width + goal.x;

    std::vector<float>   gScore(static_cast<size_t>(n), 1e30f);
    std::vector<int>     parent(static_cast<size_t>(n), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(n), 0u);
    std::priority_queue<OpenNode2D, std::vector<OpenNode2D>, std::greater<OpenNode2D>> open;

    gScore[static_cast<size_t>(startIdx)] = 0.0f;
    open.push({ octileHeuristic(start.x, start.y, goal.x, goal.y), 0.0f, startIdx });

    static constexpr int kDx[8] = { 1, -1, 0, 0,  1,  1, -1, -1 };
    static constexpr int kDy[8] = { 0,  0, 1, -1, 1, -1,  1, -1 };
    static constexpr float kCost[8] = { 1.0f, 1.0f, 1.0f, 1.0f, kSqrt2, kSqrt2, kSqrt2, kSqrt2 };

    while (!open.empty()) {
        const OpenNode2D cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1u;
        res.nodesExpanded++;

        if (cur.idx == goalIdx) {
            res.found = true;
            break;
        }

        const int cx = cur.idx % m_width;
        const int cy = cur.idx / m_width;

        for (int dir = 0; dir < 8; ++dir) {
            const int nx = cx + kDx[dir];
            const int ny = cy + kDy[dir];
            if (!isWalkable(nx, ny)) continue;
            // Corner-cutting guard for diagonal moves
            if (kDx[dir] != 0 && kDy[dir] != 0) {
                if (!isWalkable(cx + kDx[dir], cy) || !isWalkable(cx, cy + kDy[dir])) continue;
            }
            const int nIdx = ny * m_width + nx;
            if (closed[static_cast<size_t>(nIdx)]) continue;
            const float ng = cur.g + kCost[dir];
            if (ng + 1e-5f < gScore[static_cast<size_t>(nIdx)]) {
                gScore[static_cast<size_t>(nIdx)] = ng;
                parent[static_cast<size_t>(nIdx)] = cur.idx;
                open.push({ ng + octileHeuristic(nx, ny, goal.x, goal.y), ng, nIdx });
            }
        }
    }

    if (res.found) {
        int cur = goalIdx;
        while (cur != -1) {
            res.path.push_back({ cur % m_width, cur / m_width });
            cur = parent[static_cast<size_t>(cur)];
        }
        std::reverse(res.path.begin(), res.path.end());
        res.pathLength = ComputePathLength(res.path);
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    res.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

bool UniformNavGrid2D::jump(int x, int y, int dx, int dy, GridCell2D goal, GridCell2D& outJump) const {
    // Iterative Jump Point Search (Harabor & Grastien, AAAI 2011, no-corner-cutting exact variant)
    int cx = x;
    int cy = y;
    for (;;) {
        const int nx = cx + dx;
        const int ny = cy + dy;
        if (!isWalkable(nx, ny)) return false;
        if (dx != 0 && dy != 0) {
            // Corner-cutting forbidden: both adjacent cardinal cells must be passable
            if (!isWalkable(cx + dx, cy) || !isWalkable(cx, cy + dy)) return false;
        }

        if (nx == goal.x && ny == goal.y) {
            outJump = { nx, ny };
            return true;
        }

        if (dx != 0 && dy != 0) {
            // Diagonal jump: check horizontal & vertical orthogonal rays for jump points
            GridCell2D tmp{};
            if (jump(nx, ny, dx, 0, goal, tmp) || jump(nx, ny, 0, dy, goal, tmp)) {
                outJump = { nx, ny };
                return true;
            }
        } else if (dx != 0) {
            // Horizontal jump: forced neighbor at (nx, ny +/- 1) if (cx, ny +/- 1) was blocked!
            if ((!isWalkable(cx, ny + 1) && isWalkable(nx, ny + 1)) ||
                (!isWalkable(cx, ny - 1) && isWalkable(nx, ny - 1))) {
                outJump = { nx, ny };
                return true;
            }
        } else {
            // Vertical jump: forced neighbor at (nx +/- 1, ny) if (nx +/- 1, cy) was blocked!
            if ((!isWalkable(nx + 1, cy) && isWalkable(nx + 1, ny)) ||
                (!isWalkable(nx - 1, cy) && isWalkable(nx - 1, ny))) {
                outJump = { nx, ny };
                return true;
            }
        }

        cx = nx;
        cy = ny;
    }
}

PathSolveResult2D UniformNavGrid2D::findPathJPS(GridCell2D start, GridCell2D goal) const {
    const auto t0 = std::chrono::high_resolution_clock::now();
    PathSolveResult2D res{};
    if (!isWalkable(start.x, start.y) || !isWalkable(goal.x, goal.y)) return res;

    const int n = m_width * m_height;
    const int startIdx = start.y * m_width + start.x;
    const int goalIdx  = goal.y * m_width + goal.x;

    std::vector<float>   gScore(static_cast<size_t>(n), 1e30f);
    std::vector<int>     parent(static_cast<size_t>(n), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(n), 0u);
    std::priority_queue<OpenNode2D, std::vector<OpenNode2D>, std::greater<OpenNode2D>> open;

    gScore[static_cast<size_t>(startIdx)] = 0.0f;
    open.push({ octileHeuristic(start.x, start.y, goal.x, goal.y), 0.0f, startIdx });

    int dirs[8][2];
    while (!open.empty()) {
        const OpenNode2D cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1u;
        res.nodesExpanded++;

        if (cur.idx == goalIdx) {
            res.found = true;
            break;
        }

        const int cx = cur.idx % m_width;
        const int cy = cur.idx / m_width;
        int dirCount = 0;

        const int pIdx = parent[static_cast<size_t>(cur.idx)];
        if (pIdx == -1) {
            // Start node: test all 8 directions
            static constexpr int kAll[8][2] = { {1,0},{-1,0},{0,1},{0,-1},{1,1},{1,-1},{-1,1},{-1,-1} };
            for (int i = 0; i < 8; ++i) { dirs[dirCount][0] = kAll[i][0]; dirs[dirCount][1] = kAll[i][1]; dirCount++; }
        } else {
            const int px = pIdx % m_width;
            const int py = pIdx / m_width;
            const int dx = (cx > px) ? 1 : ((cx < px) ? -1 : 0);
            const int dy = (cy > py) ? 1 : ((cy < py) ? -1 : 0);

            if (dx != 0 && dy != 0) {
                // Diagonal pruning: natural neighbors are (dx, 0), (0, dy), (dx, dy)
                dirs[dirCount][0] = dx; dirs[dirCount][1] = 0;  dirCount++;
                dirs[dirCount][0] = 0;  dirs[dirCount][1] = dy; dirCount++;
                dirs[dirCount][0] = dx; dirs[dirCount][1] = dy; dirCount++;
            } else if (dx != 0) {
                // Horizontal pruning: natural (dx, 0) + forced around corners
                dirs[dirCount][0] = dx; dirs[dirCount][1] = 0; dirCount++;
                if (!isWalkable(cx - dx, cy + 1) && isWalkable(cx, cy + 1)) {
                    dirs[dirCount][0] = 0;  dirs[dirCount][1] = 1; dirCount++;
                    dirs[dirCount][0] = dx; dirs[dirCount][1] = 1; dirCount++;
                }
                if (!isWalkable(cx - dx, cy - 1) && isWalkable(cx, cy - 1)) {
                    dirs[dirCount][0] = 0;  dirs[dirCount][1] = -1; dirCount++;
                    dirs[dirCount][0] = dx; dirs[dirCount][1] = -1; dirCount++;
                }
            } else if (dy != 0) {
                // Vertical pruning: natural (0, dy) + forced around corners
                dirs[dirCount][0] = 0; dirs[dirCount][1] = dy; dirCount++;
                if (!isWalkable(cx + 1, cy - dy) && isWalkable(cx + 1, cy)) {
                    dirs[dirCount][0] = 1; dirs[dirCount][1] = 0;  dirCount++;
                    dirs[dirCount][0] = 1; dirs[dirCount][1] = dy; dirCount++;
                }
                if (!isWalkable(cx - 1, cy - dy) && isWalkable(cx - 1, cy)) {
                    dirs[dirCount][0] = -1; dirs[dirCount][1] = 0;  dirCount++;
                    dirs[dirCount][0] = -1; dirs[dirCount][1] = dy; dirCount++;
                }
            }
        }

        for (int i = 0; i < dirCount; ++i) {
            GridCell2D jp{};
            if (!jump(cx, cy, dirs[i][0], dirs[i][1], goal, jp)) continue;
            const int jpIdx = jp.y * m_width + jp.x;
            if (closed[static_cast<size_t>(jpIdx)]) continue;
            const float stepDist = octileHeuristic(cx, cy, jp.x, jp.y);
            const float ng = cur.g + stepDist;
            if (ng + 1e-5f < gScore[static_cast<size_t>(jpIdx)]) {
                gScore[static_cast<size_t>(jpIdx)] = ng;
                parent[static_cast<size_t>(jpIdx)] = cur.idx;
                open.push({ ng + octileHeuristic(jp.x, jp.y, goal.x, goal.y), ng, jpIdx });
            }
        }
    }

    if (res.found) {
        int cur = goalIdx;
        while (cur != -1) {
            res.path.push_back({ cur % m_width, cur / m_width });
            cur = parent[static_cast<size_t>(cur)];
        }
        std::reverse(res.path.begin(), res.path.end());
        res.pathLength = ComputePathLength(res.path);
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    res.elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return res;
}

std::vector<GridCell2D> UniformNavGrid2D::smoothPathFunnelLOS(const std::vector<GridCell2D>& rawPath) const {
    if (rawPath.size() <= 2) return rawPath;
    std::vector<GridCell2D> out;
    out.push_back(rawPath.front());

    size_t anchor = 0;
    while (anchor + 1 < rawPath.size()) {
        size_t furthest = anchor + 1;
        for (size_t probe = rawPath.size() - 1; probe > anchor + 1; --probe) {
            if (hasLineOfSight(rawPath[anchor].x, rawPath[anchor].y, rawPath[probe].x, rawPath[probe].y)) {
                furthest = probe;
                break;
            }
        }
        out.push_back(rawPath[furthest]);
        anchor = furthest;
    }
    return out;
}

UniformNavGrid2D UniformNavGrid2D::CreateBenchmarkMap64() {
    UniformNavGrid2D g(64, 64, 1.0f, glm::vec2(0.0f));
    // Three alternating vertical baffle walls with wide open chambers (classic AAA/RTS JPS benchmark!)
    g.fillRectBlocked(16, 0,  17, 46);
    g.fillRectBlocked(32, 18, 33, 63);
    g.fillRectBlocked(48, 0,  49, 44);
    return g;
}

// ============================================================================
// 2. FlowField2D — Backward Dijkstra Integration + Gradient Vector Field
// ============================================================================

bool FlowField2D::build(const UniformNavGrid2D& grid, GridCell2D goal) {
    const auto t0 = std::chrono::high_resolution_clock::now();
    if (!grid.isWalkable(goal.x, goal.y)) return false;

    m_width    = grid.width();
    m_height   = grid.height();
    m_cellSize = grid.cellSize();
    m_originXY = grid.originXY();
    m_goal     = goal;

    const int n = m_width * m_height;
    constexpr float kInf = 1e20f;
    m_integration.assign(static_cast<size_t>(n), kInf);
    m_vectors.assign(static_cast<size_t>(n), glm::vec2(0.0f));

    // 1. Backward 8-connected Dijkstra from goal -> Integration Field I(x, y)
    using QItem = std::pair<float, int>;
    std::priority_queue<QItem, std::vector<QItem>, std::greater<QItem>> pq;
    const int goalIdx = goal.y * m_width + goal.x;
    m_integration[static_cast<size_t>(goalIdx)] = 0.0f;
    pq.push({ 0.0f, goalIdx });

    static constexpr int kDx[8] = { 1, -1, 0, 0,  1,  1, -1, -1 };
    static constexpr int kDy[8] = { 0,  0, 1, -1, 1, -1,  1, -1 };
    static constexpr float kStep[8] = { 1.0f, 1.0f, 1.0f, 1.0f, kSqrt2, kSqrt2, kSqrt2, kSqrt2 };

    while (!pq.empty()) {
        const auto [dist, idx] = pq.top();
        pq.pop();
        if (dist > m_integration[static_cast<size_t>(idx)] + 1e-4f) continue;

        const int cx = idx % m_width;
        const int cy = idx / m_width;
        for (int d = 0; d < 8; ++d) {
            const int nx = cx + kDx[d];
            const int ny = cy + kDy[d];
            if (!grid.isWalkable(nx, ny)) continue;
            if (kDx[d] != 0 && kDy[d] != 0) {
                if (!grid.isWalkable(cx + kDx[d], cy) || !grid.isWalkable(cx, cy + kDy[d])) continue;
            }
            const int nIdx = ny * m_width + nx;
            const float nd = dist + kStep[d];
            if (nd + 1e-4f < m_integration[static_cast<size_t>(nIdx)]) {
                m_integration[static_cast<size_t>(nIdx)] = nd;
                pq.push({ nd, nIdx });
            }
        }
    }

    // 2. Gradient Vector Field: v(x,y) = -normalize(I(x+1,y) - I(x-1,y), I(x,y+1) - I(x,y-1))
    //    With safe neighbor-min fallback next to blocked walls so agents never push into walls!
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            const int idx = y * m_width + x;
            const float curI = m_integration[static_cast<size_t>(idx)];
            if (curI >= kInf * 0.5f || (x == goal.x && y == goal.y)) continue;

            const bool okR = grid.isWalkable(x + 1, y) && m_integration[static_cast<size_t>(y * m_width + (x + 1))] < kInf * 0.5f;
            const bool okL = grid.isWalkable(x - 1, y) && m_integration[static_cast<size_t>(y * m_width + (x - 1))] < kInf * 0.5f;
            const bool okU = grid.isWalkable(x, y + 1) && m_integration[static_cast<size_t>((y + 1) * m_width + x)] < kInf * 0.5f;
            const bool okD = grid.isWalkable(x, y - 1) && m_integration[static_cast<size_t>((y - 1) * m_width + x)] < kInf * 0.5f;

            if (okR && okL && okU && okD) {
                const float gx = m_integration[static_cast<size_t>(y * m_width + (x + 1))] - m_integration[static_cast<size_t>(y * m_width + (x - 1))];
                const float gy = m_integration[static_cast<size_t>((y + 1) * m_width + x)] - m_integration[static_cast<size_t>((y - 1) * m_width + x)];
                const glm::vec2 negGrad(-gx, -gy);
                const float len = glm::length(negGrad);
                if (len > 1e-5f) {
                    m_vectors[static_cast<size_t>(idx)] = negGrad / len;
                    continue;
                }
            }

            // Wall-adjacent fallback: point directly toward lowest-cost reachable neighbor
            float bestCost = curI;
            glm::vec2 bestDir(0.0f);
            for (int d = 0; d < 8; ++d) {
                const int nx = x + kDx[d];
                const int ny = y + kDy[d];
                if (!grid.isWalkable(nx, ny)) continue;
                if (kDx[d] != 0 && kDy[d] != 0) {
                    if (!grid.isWalkable(x + kDx[d], y) || !grid.isWalkable(x, y + kDy[d])) continue;
                }
                const float nc = m_integration[static_cast<size_t>(ny * m_width + nx)];
                if (nc < bestCost) {
                    bestCost = nc;
                    bestDir = glm::normalize(glm::vec2(static_cast<float>(kDx[d]), static_cast<float>(kDy[d])));
                }
            }
            m_vectors[static_cast<size_t>(idx)] = bestDir;
        }
    }

    const auto t1 = std::chrono::high_resolution_clock::now();
    m_lastBuildMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    return true;
}

glm::vec2 FlowField2D::sampleCellDirection(int x, int y) const {
    if (x < 0 || y < 0 || x >= m_width || y >= m_height || m_vectors.empty()) return glm::vec2(0.0f);
    return m_vectors[static_cast<size_t>(y * m_width + x)];
}

glm::vec2 FlowField2D::sampleWorldDirection(float wx, float wy) const {
    if (!isValid()) return glm::vec2(0.0f);
    const int cx = std::clamp(static_cast<int>(std::floor((wx - m_originXY.x) / m_cellSize)), 0, m_width - 1);
    const int cy = std::clamp(static_cast<int>(std::floor((wy - m_originXY.y) / m_cellSize)), 0, m_height - 1);
    return m_vectors[static_cast<size_t>(cy * m_width + cx)];
}

float FlowField2D::getIntegrationCost(int x, int y) const {
    if (x < 0 || y < 0 || x >= m_width || y >= m_height || m_integration.empty()) return 1e20f;
    return m_integration[static_cast<size_t>(y * m_width + x)];
}

// ============================================================================
// 3. VolumetricNav3D — Sparse Octree & 26-Neighbor 3D A*
// ============================================================================

void VolumetricNav3D::init(int dimPow2, float voxelSize, const glm::vec3& origin) {
    int d = 4;
    while (d < dimPow2 && d < 64) d <<= 1;
    m_dim       = d;
    m_voxelSize = std::max(0.1f, voxelSize);
    m_origin    = origin;
    m_voxels.assign(static_cast<size_t>(m_dim * m_dim * m_dim), 0u);
    m_octree.clear();
}

void VolumetricNav3D::setBlocked(int x, int y, int z, bool blocked) {
    if (!inBounds(x, y, z)) return;
    m_voxels[static_cast<size_t>((z * m_dim + y) * m_dim + x)] = blocked ? 1u : 0u;
}

void VolumetricNav3D::fillBoxBlocked(int x0, int y0, int z0, int x1, int y1, int z1, bool blocked) {
    const int ax = std::max(0, std::min(x0, x1)), bx = std::min(m_dim - 1, std::max(x0, x1));
    const int ay = std::max(0, std::min(y0, y1)), by = std::min(m_dim - 1, std::max(y0, y1));
    const int az = std::max(0, std::min(z0, z1)), bz = std::min(m_dim - 1, std::max(z0, z1));
    for (int z = az; z <= bz; ++z) {
        for (int y = ay; y <= by; ++y) {
            for (int x = ax; x <= bx; ++x) {
                m_voxels[static_cast<size_t>((z * m_dim + y) * m_dim + x)] = blocked ? 1u : 0u;
            }
        }
    }
}

int VolumetricNav3D::buildOctreeRec(int x0, int y0, int z0, int size) {
    // Check if entire sub-cube is uniform (all free or all blocked) -> prune into single sparse leaf!
    const uint8_t first = m_voxels[static_cast<size_t>((z0 * m_dim + y0) * m_dim + x0)];
    bool uniform = true;
    for (int z = z0; z < z0 + size && uniform; ++z) {
        for (int y = y0; y < y0 + size && uniform; ++y) {
            for (int x = x0; x < x0 + size; ++x) {
                if (m_voxels[static_cast<size_t>((z * m_dim + y) * m_dim + x)] != first) {
                    uniform = false;
                    break;
                }
            }
        }
    }

    const int nodeIdx = static_cast<int>(m_octree.size());
    OctreeNode3D node{};
    node.minX = x0; node.minY = y0; node.minZ = z0; node.size = size;
    if (uniform || size <= 1) {
        node.isLeaf    = true;
        node.isBlocked = (first != 0);
        m_octree.push_back(node);
        return nodeIdx;
    }

    node.isLeaf = false;
    m_octree.push_back(node);
    const int half = size / 2;
    for (int c = 0; c < 8; ++c) {
        const int cx = x0 + ((c & 1) ? half : 0);
        const int cy = y0 + ((c & 2) ? half : 0);
        const int cz = z0 + ((c & 4) ? half : 0);
        const int childIdx = buildOctreeRec(cx, cy, cz, half);
        m_octree[static_cast<size_t>(nodeIdx)].children[c] = childIdx;
    }
    return nodeIdx;
}

void VolumetricNav3D::buildSparseOctree() {
    m_octree.clear();
    if (m_voxels.empty()) return;
    buildOctreeRec(0, 0, 0, m_dim);
}

bool VolumetricNav3D::isVoxelBlockedOctree(int x, int y, int z) const {
    if (!inBounds(x, y, z)) return true;
    if (m_octree.empty()) return m_voxels[static_cast<size_t>((z * m_dim + y) * m_dim + x)] != 0;

    int idx = 0;
    while (idx >= 0 && idx < static_cast<int>(m_octree.size())) {
        const auto& n = m_octree[static_cast<size_t>(idx)];
        if (n.isLeaf) return n.isBlocked;
        const int half = n.size / 2;
        const int oct = ((x >= n.minX + half) ? 1 : 0) |
                        ((y >= n.minY + half) ? 2 : 0) |
                        ((z >= n.minZ + half) ? 4 : 0);
        idx = n.children[oct];
    }
    return true;
}

glm::vec3 VolumetricNav3D::voxelToWorld(int x, int y, int z) const {
    return m_origin + glm::vec3(
        (static_cast<float>(x) + 0.5f) * m_voxelSize,
        (static_cast<float>(y) + 0.5f) * m_voxelSize,
        (static_cast<float>(z) + 0.5f) * m_voxelSize
    );
}

bool VolumetricNav3D::hasLineOfSight3D(const glm::ivec3& a, const glm::ivec3& b) const {
    const glm::vec3 pa(static_cast<float>(a.x), static_cast<float>(a.y), static_cast<float>(a.z));
    const glm::vec3 pb(static_cast<float>(b.x), static_cast<float>(b.y), static_cast<float>(b.z));
    const int steps = std::max({ std::abs(b.x - a.x), std::abs(b.y - a.y), std::abs(b.z - a.z) }) * 2;
    if (steps == 0) return isVoxelFree(a.x, a.y, a.z);
    for (int i = 0; i <= steps; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(steps);
        const glm::vec3 p = pa + (pb - pa) * t;
        const int vx = static_cast<int>(std::round(p.x));
        const int vy = static_cast<int>(std::round(p.y));
        const int vz = static_cast<int>(std::round(p.z));
        if (!isVoxelFree(vx, vy, vz)) return false;
    }
    return true;
}

PathResult3D VolumetricNav3D::findPath3D(const glm::ivec3& start, const glm::ivec3& goal) const {
    PathResult3D res{};
    res.octreeNodeCount = m_octree.size();
    if (!isVoxelFree(start.x, start.y, start.z) || !isVoxelFree(goal.x, goal.y, goal.z)) return res;

    const int total = m_dim * m_dim * m_dim;
    auto toIdx = [&](int x, int y, int z) { return (z * m_dim + y) * m_dim + x; };
    const int sIdx = toIdx(start.x, start.y, start.z);
    const int gIdx = toIdx(goal.x, goal.y, goal.z);

    std::vector<float>   gScore(static_cast<size_t>(total), 1e30f);
    std::vector<int>     parent(static_cast<size_t>(total), -1);
    std::vector<uint8_t> closed(static_cast<size_t>(total), 0u);
    std::priority_queue<OpenNode2D, std::vector<OpenNode2D>, std::greater<OpenNode2D>> open;

    auto h3D = [&](int x, int y, int z) -> float {
        const float dx = static_cast<float>(goal.x - x);
        const float dy = static_cast<float>(goal.y - y);
        const float dz = static_cast<float>(goal.z - z);
        return std::sqrt(dx * dx + dy * dy + dz * dz);
    };

    gScore[static_cast<size_t>(sIdx)] = 0.0f;
    open.push({ h3D(start.x, start.y, start.z), 0.0f, sIdx });

    while (!open.empty()) {
        const OpenNode2D cur = open.top();
        open.pop();
        if (closed[static_cast<size_t>(cur.idx)]) continue;
        closed[static_cast<size_t>(cur.idx)] = 1u;
        res.nodesExpanded++;

        if (cur.idx == gIdx) {
            res.found = true;
            break;
        }

        const int cx = cur.idx % m_dim;
        const int cy = (cur.idx / m_dim) % m_dim;
        const int cz = cur.idx / (m_dim * m_dim);

        for (int dz = -1; dz <= 1; ++dz) {
            for (int dy = -1; dy <= 1; ++dy) {
                for (int dx = -1; dx <= 1; ++dx) {
                    if (dx == 0 && dy == 0 && dz == 0) continue;
                    const int nx = cx + dx, ny = cy + dy, nz = cz + dz;
                    if (!isVoxelFree(nx, ny, nz)) continue;
                    // Guard against squeezing through solid 3D corners
                    const int manhattan = std::abs(dx) + std::abs(dy) + std::abs(dz);
                    if (manhattan >= 2) {
                        if ((dx != 0 && !isVoxelFree(cx + dx, cy, cz)) ||
                            (dy != 0 && !isVoxelFree(cx, cy + dy, cz)) ||
                            (dz != 0 && !isVoxelFree(cx, cy, cz + dz))) {
                            continue;
                        }
                    }
                    const int nIdx = toIdx(nx, ny, nz);
                    if (closed[static_cast<size_t>(nIdx)]) continue;
                    const float stepCost = (manhattan == 1) ? 1.0f : ((manhattan == 2) ? kSqrt2 : kSqrt3);
                    const float ng = cur.g + stepCost;
                    if (ng + 1e-5f < gScore[static_cast<size_t>(nIdx)]) {
                        gScore[static_cast<size_t>(nIdx)] = ng;
                        parent[static_cast<size_t>(nIdx)] = cur.idx;
                        open.push({ ng + h3D(nx, ny, nz), ng, nIdx });
                    }
                }
            }
        }
    }

    if (res.found) {
        std::vector<glm::ivec3> raw;
        int cur = gIdx;
        while (cur != -1) {
            const int x = cur % m_dim;
            const int y = (cur / m_dim) % m_dim;
            const int z = cur / (m_dim * m_dim);
            raw.push_back(glm::ivec3(x, y, z));
            cur = parent[static_cast<size_t>(cur)];
        }
        std::reverse(raw.begin(), raw.end());

        // 3D LOS string-pulling smoothing
        std::vector<glm::ivec3> smooth;
        smooth.push_back(raw.front());
        size_t anchor = 0;
        while (anchor + 1 < raw.size()) {
            size_t furthest = anchor + 1;
            for (size_t probe = raw.size() - 1; probe > anchor + 1; --probe) {
                if (hasLineOfSight3D(raw[anchor], raw[probe])) {
                    furthest = probe;
                    break;
                }
            }
            smooth.push_back(raw[furthest]);
            anchor = furthest;
        }

        res.waypoints.reserve(smooth.size());
        for (const auto& c : smooth) res.waypoints.push_back(voxelToWorld(c.x, c.y, c.z));
        for (size_t i = 1; i < res.waypoints.size(); ++i) {
            res.pathLength += glm::length(res.waypoints[i] - res.waypoints[i - 1]);
        }
    }
    return res;
}

// ============================================================================
// 4. PerceptionSuspicionState — Suspicion Decay & LKP Memory
// ============================================================================

void PerceptionSuspicionState::update(float dt, bool seesTarget, bool hearsTarget, const glm::vec3& targetPos) {
    if (!std::isfinite(dt) || dt <= 0.0f) return;

    const float rGain  = seesTarget ? gainRatePerSec : (hearsTarget ? gainRatePerSec * 0.45f : 0.0f);
    const float rDecay = (!seesTarget && !hearsTarget) ? decayRatePerSec : 0.0f;

    // Exact formula: S(t+dt) = clamp(S(t) + r_gain*dt - r_decay*dt, 0, 1)
    suspicion = std::clamp(suspicion + rGain * dt - rDecay * dt, 0.0f, 1.0f);

    if (seesTarget || hearsTarget) {
        lastKnownPos      = targetPos;
        hasLastKnownPos   = true;
        timeSinceLastSeen = 0.0f;
    } else {
        timeSinceLastSeen += dt;
        if (timeSinceLastSeen > lkpMemoryMaxSec) {
            hasLastKnownPos = false;
        }
    }

    if (suspicion >= 0.90f) {
        state = seesTarget ? AlertnessState::Combat : AlertnessState::Searching;
    } else if (suspicion >= 0.60f) {
        state = seesTarget ? AlertnessState::Alert : AlertnessState::Searching;
    } else if (suspicion >= 0.20f) {
        state = AlertnessState::Suspicious;
    } else {
        state = AlertnessState::Unaware;
    }
}

// ============================================================================
// 5. SquadAttackTokenManager — Tactical Concurrent Attacker Cap
// ============================================================================

void SquadAttackTokenManager::setMaxAttackers(int maxAttackers) {
    m_maxTokens = std::max(1, maxAttackers);
    while (static_cast<int>(m_activeTokens.size()) > m_maxTokens) {
        m_activeTokens.erase(m_activeTokens.begin());
    }
}

bool SquadAttackTokenManager::requestToken(uint64_t agentId, float holdDurationSec) {
    if (agentId == 0) return false;
    auto it = m_activeTokens.find(agentId);
    if (it != m_activeTokens.end()) {
        it->second = std::max(it->second, holdDurationSec);
        return true;
    }
    if (static_cast<int>(m_activeTokens.size()) >= m_maxTokens) {
        return false; // Squad cap reached!
    }
    m_activeTokens[agentId] = std::max(0.1f, holdDurationSec);
    return true;
}

void SquadAttackTokenManager::releaseToken(uint64_t agentId) {
    m_activeTokens.erase(agentId);
}

bool SquadAttackTokenManager::hasToken(uint64_t agentId) const {
    return m_activeTokens.find(agentId) != m_activeTokens.end();
}

void SquadAttackTokenManager::tick(float dt) {
    if (!std::isfinite(dt) || dt <= 0.0f) return;
    for (auto it = m_activeTokens.begin(); it != m_activeTokens.end(); ) {
        it->second -= dt;
        if (it->second <= 0.0f) it = m_activeTokens.erase(it);
        else ++it;
    }
}

void SquadAttackTokenManager::clear() {
    m_activeTokens.clear();
}

} // namespace Cogent::AI
