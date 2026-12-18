#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <atomic>
#include <cstdint>
#include <glm/glm.hpp>
#include "../../Core/Types.hpp"
#include "../../Geometry/TerrainGenerator.hpp"
#include "AdvancedNav.hpp"

namespace Cogent::AI {

struct NavCell {
    uint8_t walkable   = 0;    // 1 = passable, 0 = blocked/void
    uint8_t isWater    = 0;    // 1 = shallow water (higher path cost)
    uint8_t areaId     = 0;    // [FIX-30] Baked NavAreaType (1=Walkable, 2=NotWalkable, 3=Road, 4=Water, 5=Jump, 6=Hazard, 7=CustomA, 8=CustomB)
    uint8_t hasSupport = 0;    // [FIX-30] 1 = backed by solid floor/terrain surface (0 = empty void, never walkable!)
    uint8_t sectorId   = 0;    // [FIX-31] Auto-Grid NavSector index (0..31)
    float   cost       = 1.0f; // Traversal multiplier (0.6 Road, 1.0 Walkable, 3.5 Water, 8.0 Hazard)
    float   heightZ    = 0.0f; // Sampled walkable top elevation Z (Z-up)
};

// [FIX-31] Detour-Inspired Auto-Grid Map Sector (Live O(1) Enable/Disable & Per-AI Zone Assignment)
struct NavSector {
    uint8_t     id            = 0;     // 0..31 (maps to bit (1u << id))
    int         gx            = 0;     // Sector grid column
    int         gy            = 0;     // Sector grid row
    std::string name;                  // e.g. "S[0,0]"
    glm::vec2   worldMin{0.0f};
    glm::vec2   worldMax{0.0f};
    uint32_t    walkableCells = 0;
    uint32_t    supportCells  = 0;
};

// [FIX-30 + FIX-31] Recast-Style NavMesh Baking Configuration
struct NavBakeConfig {
    float cellSize         = 0.75f;
    float agentRadius      = 0.45f;
    float agentHeight      = 2.00f; // Overhead clearance required for agents to walk under ceilings/bridges
    float stepHeight       = 0.40f; // Recast walkableClimb: max vertical step an agent can climb (<= stepHeight stays walkable, > stepHeight cut as wall!)
    float maxSlopeDeg      = 45.0f; // Recast walkableSlopeAngle: surfaces steeper than this become unwalkable
    float minExtent        = -24.0f;
    float maxExtent        =  24.0f;
    bool  autoFitBounds    = true;  // Expand grid bounds to encompass larger scenes cleanly
    int   sectorCols       = 4;     // [FIX-31] Default Auto-Grid columns (e.g. 4x4 = 16 sectors, max cols*rows <= 32)
    int   sectorRows       = 4;     // [FIX-31] Default Auto-Grid rows
    float sectorSizeMeters = 0.0f;  // [FIX-31] If > 0, auto-compute cols/rows from meter size (clamped to <= 32 sectors)
};

// Reusable zero-allocation scratch buffer per worker thread for blazing-fast A* queries!
struct AStarScratch {
    std::vector<float>    gScore;
    std::vector<int32_t>  parent;
    std::vector<uint32_t> openStamp;
    std::vector<uint32_t> closedStamp;
    uint32_t              stamp = 1;

    struct HeapNode {
        float   f;
        int32_t idx;
    };
    std::vector<HeapNode> heap;

    void prepare(size_t cellCount) {
        if (gScore.size() < cellCount) {
            gScore.assign(cellCount, 1e30f);
            parent.assign(cellCount, -1);
            openStamp.assign(cellCount, 0u);
            closedStamp.assign(cellCount, 0u);
            stamp = 1u;
        }
        stamp++;
        if (stamp == 0u) {
            std::fill(openStamp.begin(), openStamp.end(), 0u);
            std::fill(closedStamp.begin(), closedStamp.end(), 0u);
            stamp = 1u;
        }
        heap.clear();
    }
};

struct NavGridStats {
    int      width        = 0;
    int      height       = 0;
    uint32_t totalCells   = 0;
    uint32_t walkableCells = 0;
    uint32_t blockedCells  = 0;
    float    cellSize     = 0.75f;
    float    lastBakeMs   = 0.0f;
    uint32_t bakeVersion  = 0;
};

// ============================================================================
// [PHASE I - v0.9.0-alpha] Lightweight Auto-Baked 2.5D NavGrid + A* + Funnel LOS
// ============================================================================
class NavGrid {
public:
    NavGrid() = default;

    // [FIX-30] Recast-Style 2-Pass Heightfield Bake (Support Surfaces + Step/Height/Slope Wall Cutting + NavAreaType Tags)
    void bakeFromScene(
        const std::vector<GameObject>& objects,
        const Cogent::Geometry::TerrainGenerator* terrain,
        const NavBakeConfig& cfg
    );

    // Backwards-compatible overload forwarding to NavBakeConfig
    void bakeFromScene(
        const std::vector<GameObject>& objects,
        const Cogent::Geometry::TerrainGenerator* terrain = nullptr,
        float cellSize = 0.75f,
        float agentRadius = 0.42f,
        float minExtent = -24.0f,
        float maxExtent =  24.0f
    );

    bool isValid() const { return m_width > 0 && m_height > 0 && !m_cells.empty(); }

    bool worldToCell(const glm::vec3& worldPos, int& outX, int& outY) const;
    glm::vec3 cellToWorld(int cx, int cy) const;
    bool isCellWalkable(int cx, int cy, uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;
    bool isWorldWalkable(const glm::vec3& worldPos, uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;
    float sampleHeightZ(const glm::vec3& worldPos) const;

    // Nearest walkable cell search (spiral radius up to maxRadiusCells)
    bool findNearestWalkableCell(int cx, int cy, int& outX, int& outY, int maxRadiusCells = 6,
                                 uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;

    // Fast deterministic walkable waypoint generator for Wander / Flee behaviors
    glm::vec3 sampleWalkablePoint(uint32_t seed, uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;

    // Supercover grid Line-of-Sight check (used for Vision FOV Wall Occlusion & A* Funnel Smoothing!)
    bool hasLineOfSight(const glm::vec3& worldA, const glm::vec3& worldB,
                        uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;

    // 8-directional octile A* with corner-cutting guard + LOS string-pulling smoothing
    bool findPath(
        const glm::vec3& startWorld,
        const glm::vec3& goalWorld,
        std::vector<glm::vec3>& outPath,
        AStarScratch& scratch,
        uint32_t agentSectorMask = 0xFFFFFFFFu,
        uint16_t agentAreaMask   = 0xFFFFu
    ) const;

    // [FIX-91] Harabor & Grastien (AAAI 2011) Jump Point Search + Funnel/LOS String-Pulling
    UniformNavGrid2D buildUniformView(uint32_t agentSectorMask = 0xFFFFFFFFu, uint16_t agentAreaMask = 0xFFFFu) const;
    bool findPathJPS(
        const glm::vec3& startWorld,
        const glm::vec3& goalWorld,
        std::vector<glm::vec3>& outPath,
        uint32_t agentSectorMask = 0xFFFFFFFFu,
        uint16_t agentAreaMask   = 0xFFFFu
    ) const;

    // [FIX-31] Live O(1) Global Sector Control (Thread-Safe Atomic Mask — ZERO Rebake Required!)
    void     setSectorEnabled(int sectorId, bool enabled);
    bool     isSectorEnabled(int sectorId) const;
    void     toggleSector(int sectorId);
    void     setAllSectorsEnabled(bool enabled);
    uint32_t getGlobalSectorMask() const { return m_globalSectorMask.load(std::memory_order_acquire); }
    void     setGlobalSectorMask(uint32_t mask) { m_globalSectorMask.store(mask, std::memory_order_release); }
    int      getSectorAtWorld(const glm::vec3& worldPos) const;
    int      getSectorCols() const { return m_sectorCols; }
    int      getSectorRows() const { return m_sectorRows; }
    const std::vector<NavSector>& getSectors() const { return m_sectors; }

    const NavGridStats& getStats() const { return m_stats; }
    const std::vector<NavCell>& getCells() const { return m_cells; }
    int getWidth() const { return m_width; }
    int getHeight() const { return m_height; }
    float getCellSize() const { return m_cellSize; }
    float getStepHeight() const { return m_stepHeight; }
    float getMaxSlopeDeg() const { return m_maxSlopeDeg; }
    glm::vec2 getOriginXY() const { return m_originXY; }

private:
    bool canStepBetween(int cx, int cy, int nx, int ny, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const;
    bool hasGridLineOfSight(int x0, int y0, int x1, int y1, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const;
    bool isCellPassableInternal(int cx, int cy, uint32_t effectiveSectorMask, uint16_t agentAreaMask) const;

    int                   m_width       = 0;
    int                   m_height      = 0;
    float                 m_cellSize    = 0.75f;
    float                 m_stepHeight  = 0.40f;
    float                 m_maxSlopeDeg = 45.0f;
    glm::vec2             m_originXY    = glm::vec2(-24.0f, -24.0f);
    std::vector<NavCell>  m_cells;
    NavGridStats          m_stats{};

    // [FIX-31] Auto-Grid Sectors (up to 32)
    int                    m_sectorCols = 4;
    int                    m_sectorRows = 4;
    std::vector<NavSector> m_sectors;
    std::atomic<uint32_t>  m_globalSectorMask{ 0xFFFFFFFFu };
};

} // namespace Cogent::AI
