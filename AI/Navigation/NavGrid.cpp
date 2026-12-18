#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NavGrid.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::AI {

namespace {

struct NavObjectProxy {
    const GameObject* obj = nullptr;
    glm::mat4         invModel{1.0f};
    glm::vec3         localMin{-0.5f};
    glm::vec3         localMax{ 0.5f};
    glm::vec3         worldMin{0.0f};
    glm::vec3         worldMax{0.0f};
    glm::vec3         axisScale{1.0f};
    float             slopeDeg    = 0.0f;
    bool              useOBB      = true;
    bool              isWater     = false;
    bool              isGround    = false;
    bool              isExplicitArea = false;
    bool              isExplicitWall = false;
    bool              isDynamic   = false;
};

// Vertical ray (origin = (wx, wy, 0), dir = (0, 0, +1)) vs rotated local OBB [bmin..bmax]
bool VerticalRayOBB(
    const NavObjectProxy& p,
    float wx,
    float wy,
    float padXY,
    float& outBotZ,
    float& outTopZ
) {
    if (!p.useOBB) {
        if (wx < p.worldMin.x - padXY || wx > p.worldMax.x + padXY ||
            wy < p.worldMin.y - padXY || wy > p.worldMax.y + padXY) {
            return false;
        }
        outBotZ = p.worldMin.z;
        outTopZ = p.worldMax.z;
        return true;
    }

    const glm::vec3 bmin(
        p.localMin.x - padXY / std::max(p.axisScale.x, 1e-3f),
        p.localMin.y - padXY / std::max(p.axisScale.y, 1e-3f),
        p.localMin.z
    );
    const glm::vec3 bmax(
        p.localMax.x + padXY / std::max(p.axisScale.x, 1e-3f),
        p.localMax.y + padXY / std::max(p.axisScale.y, 1e-3f),
        p.localMax.z
    );

    glm::vec3 orig = glm::vec3(p.invModel * glm::vec4(wx, wy, 0.0f, 1.0f));
    glm::vec3 dir  = glm::vec3(p.invModel * glm::vec4(0.0f, 0.0f, 1.0f, 0.0f));

    float tMin = -1e20f;
    float tMax =  1e20f;
    for (int axis = 0; axis < 3; ++axis) {
        float o = orig[axis];
        float d = dir[axis];
        if (std::abs(d) < 1e-7f) {
            if (o < bmin[axis] || o > bmax[axis]) return false;
        } else {
            float invD = 1.0f / d;
            float t0 = (bmin[axis] - o) * invD;
            float t1 = (bmax[axis] - o) * invD;
            if (t0 > t1) std::swap(t0, t1);
            tMin = std::max(tMin, t0);
            tMax = std::min(tMax, t1);
            if (tMin > tMax) return false;
        }
    }
    outBotZ = tMin;
    outTopZ = tMax;
    return true;
}

NavObjectProxy BuildProxy(const GameObject& obj) {
    NavObjectProxy p{};
    p.obj = &obj;
    p.axisScale = glm::vec3(
        glm::length(glm::vec3(obj.model[0])),
        glm::length(glm::vec3(obj.model[1])),
        glm::length(glm::vec3(obj.model[2]))
    );

    const bool isBuiltinPrim = (obj.meshID >= MESH_CUBE && obj.meshID <= MESH_TORUS);
    if (isBuiltinPrim && p.axisScale.x > 1e-4f && p.axisScale.y > 1e-4f && p.axisScale.z > 1e-4f) {
        p.useOBB = true;
        if (obj.meshID == MESH_PLANE) {
            p.localMin = glm::vec3(-5.0f, -5.0f, -0.05f);
            p.localMax = glm::vec3( 5.0f,  5.0f,  0.05f);
        } else {
            p.localMin = glm::vec3(-0.5f, -0.5f, -0.5f);
            p.localMax = glm::vec3( 0.5f,  0.5f,  0.5f);
        }
        p.invModel = glm::inverse(obj.model);

        glm::vec3 wMin( 1e20f), wMax(-1e20f);
        for (int ix = 0; ix < 2; ++ix) {
            for (int iy = 0; iy < 2; ++iy) {
                for (int iz = 0; iz < 2; ++iz) {
                    glm::vec3 lc(
                        ix ? p.localMax.x : p.localMin.x,
                        iy ? p.localMax.y : p.localMin.y,
                        iz ? p.localMax.z : p.localMin.z
                    );
                    glm::vec3 wc = glm::vec3(obj.model * glm::vec4(lc, 1.0f));
                    wMin = glm::min(wMin, wc);
                    wMax = glm::max(wMax, wc);
                }
            }
        }
        p.worldMin = wMin;
        p.worldMax = wMax;

        glm::vec3 upAxis = glm::vec3(obj.model[2]) / std::max(p.axisScale.z, 1e-4f);
        float cosSlope = std::clamp(std::abs(upAxis.z), 0.0f, 1.0f);
        p.slopeDeg = glm::degrees(std::acos(cosSlope));
    } else {
        // Imported / custom mesh: use Arvo rotated world AABB directly
        p.useOBB = false;
        if (obj.aabbMax.x > obj.aabbMin.x + 1e-4f && obj.aabbMax.y > obj.aabbMin.y + 1e-4f) {
            p.worldMin = obj.aabbMin;
            p.worldMax = obj.aabbMax;
        } else {
            glm::vec3 pos = glm::vec3(obj.model[3]);
            glm::vec3 half = glm::max(p.axisScale * 0.5f, glm::vec3(0.25f));
            p.worldMin = pos - half;
            p.worldMax = pos + half;
        }
        p.slopeDeg = 0.0f;
    }

    p.isDynamic = (obj.physics.enabled && obj.physics.motionType != PhysicsMotionType::Static && !obj.physics.isSensor);
    p.isWater   = (obj.navArea == NavAreaType::Water) || obj.waterVolume.enabled || (obj.surface.tag == SurfaceTagType::Water);
    p.isExplicitWall = (obj.navArea == NavAreaType::NotWalkable) || (obj.navArea == NavAreaType::Auto && obj.surface.tag == SurfaceTagType::Wall);
    p.isExplicitArea = (obj.navArea == NavAreaType::Walkable ||
                        obj.navArea == NavAreaType::Road     ||
                        obj.navArea == NavAreaType::Water    ||
                        obj.navArea == NavAreaType::Jump     ||
                        obj.navArea == NavAreaType::Hazard   ||
                        obj.navArea == NavAreaType::CustomA  ||
                        obj.navArea == NavAreaType::CustomB);
    const bool isWideFlatFloorSlab =
        (obj.navArea == NavAreaType::Auto) &&
        !p.isExplicitWall && !p.isWater && !p.isDynamic &&
        (p.worldMax.x - p.worldMin.x >= 3.0f) &&
        (p.worldMax.y - p.worldMin.y >= 3.0f) &&
        (p.worldMax.z - p.worldMin.z <= 0.65f) &&
        (p.worldMax.z <= 0.65f);
    p.isGround = (!p.isExplicitWall) && (
        obj.navArea == NavAreaType::Walkable ||
        obj.surface.tag == SurfaceTagType::Ground ||
        (obj.navArea == NavAreaType::Auto && obj.meshID == MESH_PLANE && !p.isWater) ||
        isWideFlatFloorSlab ||
        p.isExplicitArea
    );
    return p;
}

} // anonymous namespace

void NavGrid::bakeFromScene(
    const std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain,
    float cellSize,
    float agentRadius,
    float minExtent,
    float maxExtent
) {
    NavBakeConfig cfg{};
    cfg.cellSize    = cellSize;
    cfg.agentRadius = agentRadius;
    cfg.minExtent   = minExtent;
    cfg.maxExtent   = maxExtent;
    bakeFromScene(objects, terrain, cfg);
}

void NavGrid::bakeFromScene(
    const std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain,
    const NavBakeConfig& cfg
) {
    auto t0 = std::chrono::high_resolution_clock::now();

    m_cellSize    = std::clamp(cfg.cellSize, 0.35f, 3.0f);
    m_stepHeight  = std::clamp(cfg.stepHeight, 0.05f, 2.5f);
    m_maxSlopeDeg = std::clamp(cfg.maxSlopeDeg, 10.0f, 80.0f);
    const float agentHeight = std::clamp(cfg.agentHeight, 0.4f, 6.0f);
    const float inflate     = std::clamp(cfg.agentRadius * 0.78f, 0.05f, 1.5f);

    // Build rotated proxies for all eligible scene objects
    std::vector<NavObjectProxy> proxies;
    proxies.reserve(objects.size());

    float minXExt = cfg.minExtent;
    float maxXExt = cfg.maxExtent;
    float minYExt = cfg.minExtent;
    float maxYExt = cfg.maxExtent;

    for (const auto& obj : objects) {
        if (!obj.visible || obj.isLight || obj.meshID == MESH_EMPTY || obj.vfx.enabled) continue;
        if (obj.aiAgent.enabled || obj.aiAgent.isAITarget || obj.skeleton.enabled || obj.bodyPartRole != BodyPartRole::None) continue;
        if (obj.isTerrainMesh || obj.isTerrainNode) continue;

        NavObjectProxy p = BuildProxy(obj);
        if (cfg.autoFitBounds && (p.isGround || p.isExplicitWall || p.isWater)) {
            minXExt = std::min(minXExt, std::clamp(p.worldMin.x - 1.0f, -64.0f, 64.0f));
            maxXExt = std::max(maxXExt, std::clamp(p.worldMax.x + 1.0f, -64.0f, 64.0f));
            minYExt = std::min(minYExt, std::clamp(p.worldMin.y - 1.0f, -64.0f, 64.0f));
            maxYExt = std::max(maxYExt, std::clamp(p.worldMax.y + 1.0f, -64.0f, 64.0f));
        }
        proxies.push_back(p);
    }

    m_originXY = glm::vec2(minXExt, minYExt);
    float spanX = std::max(4.0f, maxXExt - minXExt);
    float spanY = std::max(4.0f, maxYExt - minYExt);
    m_width  = std::clamp(static_cast<int>(std::ceil(spanX / m_cellSize)), 8, 256);
    m_height = std::clamp(static_cast<int>(std::ceil(spanY / m_cellSize)), 8, 256);

    const size_t total = static_cast<size_t>(m_width) * static_cast<size_t>(m_height);
    m_cells.assign(total, NavCell{}); // Empty void starts with hasSupport=0, walkable=0!

    // =========================================================================
    // PASS 1: SOLID SUPPORT SURFACES (Terrain + Ground / Floor Planes / Walkable Platforms)
    // Empty void remains hasSupport=0, walkable=0!
    // =========================================================================
    const bool hasTerrain = (terrain && terrain->GetStats().hasActiveTerrain);
    const float maxSlopeTan = std::tan(glm::radians(m_maxSlopeDeg));

    if (hasTerrain) {
        const float halfSpan = std::max(4.0f, terrain->GetConfig().worldSize * 0.5f);
        for (int y = 0; y < m_height; ++y) {
            float wy = m_originXY.y + (static_cast<float>(y) + 0.5f) * m_cellSize;
            if (std::abs(wy) > halfSpan) continue;
            for (int x = 0; x < m_width; ++x) {
                float wx = m_originXY.x + (static_cast<float>(x) + 0.5f) * m_cellSize;
                if (std::abs(wx) > halfSpan) continue;
                float hC = terrain->SampleHeightAt(wx, wy);
                float hX = terrain->SampleHeightAt(wx + m_cellSize * 0.5f, wy);
                float hY = terrain->SampleHeightAt(wx, wy + m_cellSize * 0.5f);
                float grad = std::hypot((hX - hC) / (m_cellSize * 0.5f), (hY - hC) / (m_cellSize * 0.5f));
                auto& c = m_cells[static_cast<size_t>(y) * m_width + x];
                c.hasSupport = 1;
                c.heightZ    = hC;
                if (grad <= maxSlopeTan) {
                    c.walkable = 1;
                    c.areaId   = static_cast<uint8_t>(NavAreaType::Walkable);
                    c.cost     = 1.0f;
                } else {
                    c.walkable = 0;
                    c.areaId   = static_cast<uint8_t>(NavAreaType::NotWalkable);
                }
            }
        }
    }

    // Rasterize base ground / floor / walkable support objects
    for (const auto& p : proxies) {
        if (!p.isGround && !p.isWater) continue;
        if (p.isExplicitArea && p.obj->navArea != NavAreaType::Walkable && p.obj->meshID != MESH_PLANE) {
            // Non-plane area-tagged volumes (e.g. Hazard / Road / Jump cube placed on ground) are stamped in Pass 2
            continue;
        }
        int minX = std::clamp(static_cast<int>(std::floor((p.worldMin.x - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int maxX = std::clamp(static_cast<int>(std::floor((p.worldMax.x - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int minY = std::clamp(static_cast<int>(std::floor((p.worldMin.y - m_originXY.y) / m_cellSize)), 0, m_height - 1);
        int maxY = std::clamp(static_cast<int>(std::floor((p.worldMax.y - m_originXY.y) / m_cellSize)), 0, m_height - 1);

        NavAreaType area = (p.obj->navArea != NavAreaType::Auto)
            ? p.obj->navArea
            : (p.isWater ? NavAreaType::Water : NavAreaType::Walkable);
        float areaCost = NavAreaDefaultCost(area);
        bool slopeOk   = (p.slopeDeg <= m_maxSlopeDeg);

        for (int cy = minY; cy <= maxY; ++cy) {
            float wy = m_originXY.y + (static_cast<float>(cy) + 0.5f) * m_cellSize;
            for (int cx = minX; cx <= maxX; ++cx) {
                float wx = m_originXY.x + (static_cast<float>(cx) + 0.5f) * m_cellSize;
                float botZ = 0.0f, topZ = 0.0f;
                if (!VerticalRayOBB(p, wx, wy, 0.0f, botZ, topZ)) continue;

                auto& c = m_cells[static_cast<size_t>(cy) * m_width + cx];
                if (!c.hasSupport || topZ >= c.heightZ - 0.02f) {
                    c.hasSupport = 1;
                    c.heightZ    = (p.obj->meshID == MESH_PLANE) ? (0.5f * (botZ + topZ)) : topZ;
                    c.walkable   = slopeOk ? 1 : 0;
                    c.isWater    = (area == NavAreaType::Water) ? 1 : 0;
                    c.areaId     = slopeOk ? static_cast<uint8_t>(area) : static_cast<uint8_t>(NavAreaType::NotWalkable);
                    c.cost       = areaCost;
                }
            }
        }
    }

    // Snapshot Pass-1 floor heights so Pass-2 step/height/clearance comparisons always measure against local floorZ!
    std::vector<float> baseFloorZ(total, 0.0f);
    for (size_t i = 0; i < total; ++i) baseFloorZ[i] = m_cells[i].heightZ;

    // =========================================================================
    // PASS 2: RECAST HEIGHT / CLIMB WALL CUTTING + STEP-UP ELEVATION + NAV AREA TAGS
    // =========================================================================
    for (const auto& p : proxies) {
        const auto& obj = *p.obj;
        if (p.isDynamic && !p.isExplicitWall && !p.isExplicitArea) continue;
        if (obj.meshID == MESH_PLANE && !p.isExplicitWall && !p.isExplicitArea && !p.isWater) continue;
        if (obj.navArea == NavAreaType::Auto && obj.surface.tag == SurfaceTagType::Ground) continue;

        // Determine whether this object cuts walls (needs agentRadius inflation) or stamps a walkable/step-able zone
        const bool explicitWalkableArea = p.isExplicitArea && !p.isExplicitWall;
        const bool forceCutWall = p.isExplicitWall;

        // First: handle Explicit Walkable Area Tags (Road / Water / Jump / Hazard / CustomA / CustomB / Walkable)
        if (explicitWalkableArea) {
            int minX = std::clamp(static_cast<int>(std::floor((p.worldMin.x - m_originXY.x) / m_cellSize)), 0, m_width - 1);
            int maxX = std::clamp(static_cast<int>(std::floor((p.worldMax.x - m_originXY.x) / m_cellSize)), 0, m_width - 1);
            int minY = std::clamp(static_cast<int>(std::floor((p.worldMin.y - m_originXY.y) / m_cellSize)), 0, m_height - 1);
            int maxY = std::clamp(static_cast<int>(std::floor((p.worldMax.y - m_originXY.y) / m_cellSize)), 0, m_height - 1);

            NavAreaType area = obj.navArea;
            float areaCost   = NavAreaDefaultCost(area);
            for (int cy = minY; cy <= maxY; ++cy) {
                float wy = m_originXY.y + (static_cast<float>(cy) + 0.5f) * m_cellSize;
                for (int cx = minX; cx <= maxX; ++cx) {
                    float wx = m_originXY.x + (static_cast<float>(cx) + 0.5f) * m_cellSize;
                    float botZ = 0.0f, topZ = 0.0f;
                    if (!VerticalRayOBB(p, wx, wy, 0.0f, botZ, topZ)) continue;

                    size_t idx = static_cast<size_t>(cy) * m_width + cx;
                    auto& c = m_cells[idx];
                    float floorZ = c.hasSupport ? baseFloorZ[idx] : botZ;
                    // Skip floating zones high above agent headroom
                    if (c.hasSupport && botZ >= floorZ + agentHeight) continue;

                    c.hasSupport = 1;
                    c.walkable   = (p.slopeDeg <= m_maxSlopeDeg) ? 1 : 0;
                    c.areaId     = c.walkable ? static_cast<uint8_t>(area) : static_cast<uint8_t>(NavAreaType::NotWalkable);
                    c.isWater    = (area == NavAreaType::Water) ? 1 : 0;
                    c.cost       = areaCost;
                    float climb  = topZ - floorZ;
                    if (climb > 0.0f && climb <= m_stepHeight) {
                        c.heightZ = std::max(c.heightZ, topZ);
                    }
                }
            }
            continue;
        }

        // Second: Auto-classified solid geometry & explicit NotWalkable/Wall obstacles
        // Evaluate stepHeight vs wall cutting per-cell against local floorZ!
        const float pad = inflate;
        int minX = std::clamp(static_cast<int>(std::floor((p.worldMin.x - pad - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int maxX = std::clamp(static_cast<int>(std::floor((p.worldMax.x + pad - m_originXY.x) / m_cellSize)), 0, m_width - 1);
        int minY = std::clamp(static_cast<int>(std::floor((p.worldMin.y - pad - m_originXY.y) / m_cellSize)), 0, m_height - 1);
        int maxY = std::clamp(static_cast<int>(std::floor((p.worldMax.y + pad - m_originXY.y) / m_cellSize)), 0, m_height - 1);

        for (int cy = minY; cy <= maxY; ++cy) {
            float wy = m_originXY.y + (static_cast<float>(cy) + 0.5f) * m_cellSize;
            for (int cx = minX; cx <= maxX; ++cx) {
                float wx = m_originXY.x + (static_cast<float>(cx) + 0.5f) * m_cellSize;
                size_t idx = static_cast<size_t>(cy) * m_width + cx;
                auto& c = m_cells[idx];
                if (!c.hasSupport) continue;

                const float floorZ = baseFloorZ[idx];
                float botZ = 0.0f, topZ = 0.0f;
                const bool hitExact = VerticalRayOBB(p, wx, wy, 0.0f, botZ, topZ);
                if (hitExact) {
                    // Ceiling / bridge high enough for agent to pass underneath
                    if (botZ >= floorZ + agentHeight) continue;
                    // Buried completely below local floor
                    if (topZ <= floorZ + 0.02f) continue;

                    const float climbDelta = topZ - floorZ;
                    const bool canClimbStep = (!forceCutWall) && (climbDelta <= m_stepHeight + 1e-3f) && (p.slopeDeg <= m_maxSlopeDeg);
                    if (canClimbStep) {
                        // Step / curb / ramp within walkableClimb: keep walkable & elevate heightZ!
                        if (c.walkable) {
                            c.heightZ = std::max(c.heightZ, topZ);
                        }
                        continue;
                    } else {
                        // Exceeds stepHeight or explicit Wall/NotWalkable -> cut solid obstacle!
                        c.walkable = 0;
                        c.areaId   = static_cast<uint8_t>(NavAreaType::NotWalkable);
                        continue;
                    }
                }

                // Inflated agentRadius ring around tall walls / blockers (never inflate climbable low steps!)
                float padBotZ = 0.0f, padTopZ = 0.0f;
                if (VerticalRayOBB(p, wx, wy, pad, padBotZ, padTopZ)) {
                    if (padBotZ >= floorZ + agentHeight || padTopZ <= floorZ + 0.02f) continue;
                    const float climbDelta = padTopZ - floorZ;
                    if (forceCutWall || climbDelta > m_stepHeight + 1e-3f || p.slopeDeg > m_maxSlopeDeg) {
                        c.walkable = 0;
                        c.areaId   = static_cast<uint8_t>(NavAreaType::NotWalkable);
                    }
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
    int suppMinX = m_width, suppMaxX = -1, suppMinY = m_height, suppMaxY = -1;
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            const auto& c = m_cells[static_cast<size_t>(y) * m_width + x];
            if (c.walkable) walkCnt++;
            else if (c.hasSupport) blockCnt++;
            if (c.hasSupport) {
                suppMinX = std::min(suppMinX, x);
                suppMaxX = std::max(suppMaxX, x);
                suppMinY = std::min(suppMinY, y);
                suppMaxY = std::max(suppMaxY, y);
            }
        }
    }

    // =========================================================================
    // [FIX-31] AUTO-GRID NAVMESH SECTORS (Partition baked arena into <= 32 Sectors)
    // =========================================================================
    if (suppMaxX < suppMinX || suppMaxY < suppMinY) {
        suppMinX = 0; suppMaxX = m_width - 1;
        suppMinY = 0; suppMaxY = m_height - 1;
    }
    const float activeSpanX = std::max(m_cellSize, static_cast<float>(suppMaxX - suppMinX + 1) * m_cellSize);
    const float activeSpanY = std::max(m_cellSize, static_cast<float>(suppMaxY - suppMinY + 1) * m_cellSize);

    int sCols = std::clamp(cfg.sectorCols, 1, 8);
    int sRows = std::clamp(cfg.sectorRows, 1, 8);
    if (cfg.sectorSizeMeters > 1.0f) {
        sCols = std::clamp(static_cast<int>(std::ceil(activeSpanX / cfg.sectorSizeMeters)), 1, 8);
        sRows = std::clamp(static_cast<int>(std::ceil(activeSpanY / cfg.sectorSizeMeters)), 1, 8);
    }
    while (sCols * sRows > 32) {
        if (sCols >= sRows) sCols--;
        else sRows--;
    }
    m_sectorCols = std::max(1, sCols);
    m_sectorRows = std::max(1, sRows);

    const float secOrigX = m_originXY.x + static_cast<float>(suppMinX) * m_cellSize;
    const float secOrigY = m_originXY.y + static_cast<float>(suppMinY) * m_cellSize;
    const float secW     = activeSpanX / static_cast<float>(m_sectorCols);
    const float secH     = activeSpanY / static_cast<float>(m_sectorRows);

    m_sectors.clear();
    m_sectors.resize(static_cast<size_t>(m_sectorCols * m_sectorRows));
    for (int gy = 0; gy < m_sectorRows; ++gy) {
        for (int gx = 0; gx < m_sectorCols; ++gx) {
            int sid = gy * m_sectorCols + gx;
            auto& s = m_sectors[static_cast<size_t>(sid)];
            s.id            = static_cast<uint8_t>(sid);
            s.gx            = gx;
            s.gy            = gy;
            s.name          = "S[" + std::to_string(gx) + "," + std::to_string(gy) + "]";
            s.worldMin      = glm::vec2(secOrigX + static_cast<float>(gx) * secW,     secOrigY + static_cast<float>(gy) * secH);
            s.worldMax      = glm::vec2(secOrigX + static_cast<float>(gx + 1) * secW, secOrigY + static_cast<float>(gy + 1) * secH);
            s.walkableCells = 0;
            s.supportCells  = 0;
        }
    }

    for (int y = 0; y < m_height; ++y) {
        float wy = m_originXY.y + (static_cast<float>(y) + 0.5f) * m_cellSize;
        int gy = std::clamp(static_cast<int>(std::floor((wy - secOrigY) / std::max(0.01f, secH))), 0, m_sectorRows - 1);
        for (int x = 0; x < m_width; ++x) {
            float wx = m_originXY.x + (static_cast<float>(x) + 0.5f) * m_cellSize;
            int gx = std::clamp(static_cast<int>(std::floor((wx - secOrigX) / std::max(0.01f, secW))), 0, m_sectorCols - 1);
            int sid = gy * m_sectorCols + gx;
            auto& c = m_cells[static_cast<size_t>(y) * m_width + x];
            c.sectorId = static_cast<uint8_t>(sid);
            if (c.hasSupport) {
                m_sectors[static_cast<size_t>(sid)].supportCells++;
                if (c.walkable) m_sectors[static_cast<size_t>(sid)].walkableCells++;
            }
        }
    }
    m_globalSectorMask.store(0xFFFFFFFFu, std::memory_order_release);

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

/* [OLD CODE - Replaced by Fix-30 Recast-Style 2-Pass Heightfield Baker]
void NavGrid::bakeFromScene(
    const std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain,
    float cellSize,
    float agentRadius,
    float minExtent,
    float maxExtent
) { ... }
*/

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

// [FIX-31] Live O(1) Global Sector Control (Atomic Bitmask — ZERO Rebake!)
void NavGrid::setSectorEnabled(int sectorId, bool enabled) {
    if (sectorId < 0 || sectorId >= 32) return;
    uint32_t bit = (1u << static_cast<uint32_t>(sectorId));
    if (enabled) m_globalSectorMask.fetch_or(bit, std::memory_order_acq_rel);
    else         m_globalSectorMask.fetch_and(~bit, std::memory_order_acq_rel);
}

bool NavGrid::isSectorEnabled(int sectorId) const {
    if (sectorId < 0 || sectorId >= 32) return false;
    return (m_globalSectorMask.load(std::memory_order_acquire) & (1u << static_cast<uint32_t>(sectorId))) != 0u;
}

void NavGrid::toggleSector(int sectorId) {
    if (sectorId < 0 || sectorId >= 32) return;
    uint32_t bit = (1u << static_cast<uint32_t>(sectorId));
    m_globalSectorMask.fetch_xor(bit, std::memory_order_acq_rel);
}

void NavGrid::setAllSectorsEnabled(bool enabled) {
    m_globalSectorMask.store(enabled ? 0xFFFFFFFFu : 0u, std::memory_order_release);
}

int NavGrid::getSectorAtWorld(const glm::vec3& worldPos) const {
    if (!isValid()) return -1;
    int cx = 0, cy = 0;
    if (!worldToCell(worldPos, cx, cy)) return -1;
    return static_cast<int>(m_cells[static_cast<size_t>(cy) * m_width + cx].sectorId);
}

bool NavGrid::isCellPassableInternal(int cx, int cy, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const {
    if (cx < 0 || cx >= m_width || cy < 0 || cy >= m_height) return false;
    const auto& c = m_cells[static_cast<size_t>(cy) * m_width + cx];
    if (c.walkable == 0) return false;
    if ((effectiveSectorMask & (1u << (c.sectorId & 31u))) == 0u) return false;
    if (c.areaId > 0 && (agentAreaMask & (1u << (c.areaId & 15u))) == 0u) return false;
    return true;
}

bool NavGrid::isCellWalkable(int cx, int cy, uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    return isCellPassableInternal(cx, cy, effSector, agentAreaMask);
}

bool NavGrid::isWorldWalkable(const glm::vec3& worldPos, uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    int cx = 0, cy = 0;
    if (!worldToCell(worldPos, cx, cy)) return false;
    return isCellWalkable(cx, cy, agentSectorMask, agentAreaMask);
}

float NavGrid::sampleHeightZ(const glm::vec3& worldPos) const {
    if (!isValid()) return 0.0f;
    int cx = 0, cy = 0;
    worldToCell(worldPos, cx, cy);
    return m_cells[static_cast<size_t>(cy) * m_width + cx].heightZ;
}

bool NavGrid::findNearestWalkableCell(int cx, int cy, int& outX, int& outY, int maxRadiusCells,
                                      uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    if (!isValid()) return false;
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    cx = std::clamp(cx, 0, m_width - 1);
    cy = std::clamp(cy, 0, m_height - 1);
    if (isCellPassableInternal(cx, cy, effSector, agentAreaMask)) {
        outX = cx; outY = cy;
        return true;
    }
    for (int r = 1; r <= maxRadiusCells; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (std::abs(dx) != r && std::abs(dy) != r) continue;
                int nx = cx + dx, ny = cy + dy;
                if (isCellPassableInternal(nx, ny, effSector, agentAreaMask)) {
                    outX = nx; outY = ny;
                    return true;
                }
            }
        }
    }
    return false;
}

glm::vec3 NavGrid::sampleWalkablePoint(uint32_t seed, uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    if (!isValid() || m_stats.walkableCells == 0) return glm::vec3(0.0f);
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    uint32_t h = seed * 747796405u + 2891336453u;
    for (int attempt = 0; attempt < 48; ++attempt) {
        h ^= h >> 15;
        h *= 2246822519u;
        int cx = 1 + static_cast<int>(h % static_cast<uint32_t>(std::max(1, m_width - 2)));
        h ^= h >> 13;
        h *= 3266489917u;
        int cy = 1 + static_cast<int>(h % static_cast<uint32_t>(std::max(1, m_height - 2)));
        if (isCellPassableInternal(cx, cy, effSector, agentAreaMask)) {
            return cellToWorld(cx, cy);
        }
    }
    // Deterministic fallback scan if agent is restricted to a small subset of sectors
    for (int y = 1; y < m_height - 1; y += 2) {
        for (int x = 1; x < m_width - 1; x += 2) {
            if (isCellPassableInternal(x, y, effSector, agentAreaMask)) {
                return cellToWorld(x, y);
            }
        }
    }
    return glm::vec3(0.0f);
}

bool NavGrid::canStepBetween(int cx, int cy, int nx, int ny, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const {
    if (!isCellPassableInternal(cx, cy, effectiveSectorMask, agentAreaMask) ||
        !isCellPassableInternal(nx, ny, effectiveSectorMask, agentAreaMask)) return false;
    const auto& a = m_cells[static_cast<size_t>(cy) * m_width + cx];
    const auto& b = m_cells[static_cast<size_t>(ny) * m_width + nx];
    const float dz = std::abs(b.heightZ - a.heightZ);
    if (dz > m_stepHeight + 1e-3f) return false;
    if (dz > 0.08f) {
        // Also enforce maxSlopeDeg for steep vertical cliffs/ramps
        const float horiz = ((cx != nx && cy != ny) ? 1.41421356f : 1.0f) * m_cellSize;
        const float maxAllowedDz = std::max(m_stepHeight, horiz * std::tan(glm::radians(m_maxSlopeDeg)));
        if (dz > maxAllowedDz + 1e-3f) return false;
    }
    return true;
}

bool NavGrid::hasGridLineOfSight(int x0, int y0, int x1, int y1, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const {
    if (!isCellPassableInternal(x0, y0, effectiveSectorMask, agentAreaMask) ||
        !isCellPassableInternal(x1, y1, effectiveSectorMask, agentAreaMask)) return false;
    const float startCost = m_cells[static_cast<size_t>(y0) * m_width + x0].cost;
    const float endCost   = m_cells[static_cast<size_t>(y1) * m_width + x1].cost;
    const float maxAllowedCost = std::max(startCost, endCost) + 0.25f;

    int dx = std::abs(x1 - x0);
    int dy = std::abs(y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx - dy;

    int x = x0, y = y0;
    while (true) {
        if (!isCellPassableInternal(x, y, effectiveSectorMask, agentAreaMask)) return false;
        // Never allow LOS string-pulling to cut straight through a Hazard / high-cost zone!
        if (m_cells[static_cast<size_t>(y) * m_width + x].cost > maxAllowedCost) return false;
        if (x == x1 && y == y1) break;
        int e2 = 2 * err;
        int prevX = x, prevY = y;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 <  dx) { err += dx; y += sy; }
        if (!canStepBetween(prevX, prevY, x, y, effectiveSectorMask, agentAreaMask)) return false;
        // Supercover corner guard: if diagonal step, both orthogonal neighbors must be clear
        if (x != prevX && y != prevY) {
            if (!canStepBetween(prevX, prevY, x, prevY, effectiveSectorMask, agentAreaMask) ||
                !canStepBetween(prevX, prevY, prevX, y, effectiveSectorMask, agentAreaMask)) return false;
        }
    }
    return true;
}

bool NavGrid::hasLineOfSight(const glm::vec3& worldA, const glm::vec3& worldB,
                             uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    if (!isValid()) return true;
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    worldToCell(worldA, x0, y0);
    worldToCell(worldB, x1, y1);
    return hasGridLineOfSight(x0, y0, x1, y1, effSector, agentAreaMask);
}

bool NavGrid::findPath(
    const glm::vec3& startWorld,
    const glm::vec3& goalWorld,
    std::vector<glm::vec3>& outPath,
    AStarScratch& scratch,
    uint32_t agentSectorMask,
    uint16_t agentAreaMask
) const {
    outPath.clear();
    if (!isValid()) return false;
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    if (effSector == 0u) return false;

    int sx = 0, sy = 0, gx = 0, gy = 0;
    worldToCell(startWorld, sx, sy);
    worldToCell(goalWorld, gx, gy);

    if (!findNearestWalkableCell(sx, sy, sx, sy, 8, agentSectorMask, agentAreaMask)) return false;
    if (!findNearestWalkableCell(gx, gy, gx, gy, 10, agentSectorMask, agentAreaMask)) return false;

    if (sx == gx && sy == gy) {
        outPath.push_back(cellToWorld(gx, gy));
        return true;
    }

    // Fast path: direct clear Line-of-Sight skips A* completely!
    if (hasGridLineOfSight(sx, sy, gx, gy, effSector, agentAreaMask)) {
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
            // [OLD CODE] if (!isCellWalkable(nx, ny)) continue;
            if (!canStepBetween(cx, cy, nx, ny, effSector, agentAreaMask)) continue;

            // Corner-cutting prevention on diagonals
            if (dir >= 4) {
                if (!canStepBetween(cx, cy, cx + kDX[dir], cy, effSector, agentAreaMask) ||
                    !canStepBetween(cx, cy, cx, cy + kDY[dir], effSector, agentAreaMask)) continue;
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
                                   rawCells[test].first, rawCells[test].second,
                                   effSector, agentAreaMask)) {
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

UniformNavGrid2D NavGrid::buildUniformView(uint32_t agentSectorMask, uint16_t agentAreaMask) const {
    UniformNavGrid2D view(std::max(1, m_width), std::max(1, m_height), m_cellSize, m_originXY);
    if (!isValid()) return view;
    const uint32_t effSector = m_globalSectorMask.load(std::memory_order_acquire) & agentSectorMask;
    for (int y = 0; y < m_height; ++y) {
        for (int x = 0; x < m_width; ++x) {
            view.setWalkable(x, y, isCellPassableInternal(x, y, effSector, agentAreaMask));
        }
    }
    return view;
}

bool NavGrid::findPathJPS(
    const glm::vec3& startWorld,
    const glm::vec3& goalWorld,
    std::vector<glm::vec3>& outPath,
    uint32_t agentSectorMask,
    uint16_t agentAreaMask) const
{
    outPath.clear();
    if (!isValid()) return false;
    int sx = 0, sy = 0, gx = 0, gy = 0;
    worldToCell(startWorld, sx, sy);
    worldToCell(goalWorld, gx, gy);
    if (!findNearestWalkableCell(sx, sy, sx, sy, 6, agentSectorMask, agentAreaMask)) return false;
    if (!findNearestWalkableCell(gx, gy, gx, gy, 6, agentSectorMask, agentAreaMask)) return false;

    const UniformNavGrid2D view = buildUniformView(agentSectorMask, agentAreaMask);
    const auto solved = view.findPathJPS({ sx, sy }, { gx, gy });
    if (!solved.found || solved.path.empty()) return false;

    const auto smoothed = view.smoothPathFunnelLOS(solved.path);
    outPath.reserve(smoothed.size());
    for (size_t i = (smoothed.size() > 1 ? 1u : 0u); i < smoothed.size(); ++i) {
        outPath.push_back(cellToWorld(smoothed[i].x, smoothed[i].y));
    }
    return !outPath.empty();
}

} // namespace Cogent::AI
