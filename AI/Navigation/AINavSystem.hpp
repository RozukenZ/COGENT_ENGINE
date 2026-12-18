#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <memory>
#include <mutex>
#include <atomic>
#include <cstdint>
#include <glm/glm.hpp>
#include "../../Core/Types.hpp"
#include "NavGrid.hpp"

namespace Cogent::AI {

struct AINavConfig {
    bool  enabled               = true;
    bool  asyncJobPathfinding   = true;  // Offload A* path batches onto Cogent::Threading::JobSystem workers!
    float cellSize              = 0.75f; // Auto-baked NavGrid resolution (m)
    float agentRadius           = 0.45f; // [FIX-14] Obstacle inflation radius used by bakeNavGrid()
    float agentHeight           = 2.00f; // [FIX-30] Recast walkableHeight (overhead clearance in m)
    float stepHeight            = 0.40f; // [FIX-30] Recast walkableClimb (max climbable step in m; > stepHeight cut as wall!)
    float maxSlopeDeg           = 45.0f; // [FIX-30] Recast walkableSlopeAngle (max climbable slope in degrees)
    int   sectorCols            = 4;     // [FIX-31] Auto-Grid NavMesh Sector Columns (default 4x4 = 16 sectors)
    int   sectorRows            = 4;     // [FIX-31] Auto-Grid NavMesh Sector Rows
    float sectorSizeMeters      = 0.0f;  // [FIX-31] Optional custom meter size per sector (0 = use sectorCols x sectorRows)
    float repathIntervalSec     = 0.75f; // Re-evaluate moving target paths smoothly
    float rvoSeparationWeight   = 2.6f;  // Reciprocal Velocity Obstacle crowd avoidance strength
    int   maxRepathsPerFrame    = 24;    // Smooth amortized cap per frame
    bool  useJPS                = true;  // [FIX-91] Harabor & Grastien Jump Point Search + Funnel/LOS smoothing
    bool  useFlowField          = false; // [FIX-91] Backward Dijkstra Integration + Gradient RTS Flow Field
    int   maxSquadAttackTokens  = 2;     // [FIX-91] Tactical max simultaneous squad attackers
};

struct AINavTelemetry {
    uint32_t activeAgents         = 0;
    uint32_t navTotalCells        = 0;
    uint32_t navWalkableCells     = 0;
    uint32_t navBlockedCells      = 0;
    float    navBakeMs            = 0.0f;
    uint64_t pathsSolvedTotal     = 0;
    uint64_t asyncJobsDispatched  = 0;
    uint32_t agentsSeeingTarget   = 0;
    uint32_t agentsHearingTarget  = 0;
    uint64_t totalWaypointsReached = 0;
    float    lastTickMs           = 0.0f;
};

// ============================================================================
// [PHASE I - v0.9.0-alpha] Built-In Object AI System
// Auto-Baked NavGrid + Async JobSystem A* + Funnel Smoothing + RVO + Perception
// ============================================================================
class AINavSystem {
public:
    AINavSystem();
    ~AINavSystem();

    static const char* BehaviorModeName(AIBehaviorMode m);
    static const char* RuntimeStateName(AIStateRuntime s);

    // Rebuilds NavGrid snapshot from scene Ground/Terrain/Walls/Water (thread-safe shared_ptr swap!)
    void bakeNavGrid(
        const std::vector<GameObject>& objects,
        const Cogent::Geometry::TerrainGenerator* terrain = nullptr
    );

    // [FIX-14] Clears baked NavGrid back to empty/unbaked state (thread-safe shared_ptr swap!)
    void clearNavGrid();

    void resetTelemetry();

    // Steps Perception (Vision FOV + Wall LOS + Hearing), Async A* Pathfinding,
    // Spatial-Hash RVO Crowd Avoidance, and Actor Movement (plus Skeleton sync if present!)
    void update(
        float deltaTime,
        bool isPlaying,
        std::vector<GameObject>& objects,
        const Cogent::Geometry::TerrainGenerator* terrain = nullptr
    );

    AINavConfig& GetConfig() { return m_config; }
    const AINavConfig& GetConfig() const { return m_config; }
    const AINavTelemetry& GetTelemetry() const { return m_telemetry; }
    std::shared_ptr<const NavGrid> getNavGrid() const { return m_navGrid; }

    // [FIX-31] Live O(1) Global Sector Controls (Thread-Safe Atomic Mask — ZERO Rebake!)
    void toggleSector(int sectorId) { if (m_navGrid) m_navGrid->toggleSector(sectorId); }
    void setSectorEnabled(int sectorId, bool enabled) { if (m_navGrid) m_navGrid->setSectorEnabled(sectorId, enabled); }
    void setAllSectorsEnabled(bool enabled) { if (m_navGrid) m_navGrid->setAllSectorsEnabled(enabled); }

private:
    struct PathRequest {
        int       actorId = -1;
        glm::vec3 start{0.0f};
        glm::vec3 goal{0.0f};
        uint32_t  allowedSectorMask = 0xFFFFFFFFu; // [FIX-31] Per-agent sector permissions
        uint16_t  allowedAreaMask   = 0xFFFFu;     // [FIX-31] Per-agent area permissions
    };

    struct PathResult {
        int                    actorId = -1;
        bool                   success = false;
        std::vector<glm::vec3> path;
    };

    AINavConfig                    m_config{};
    AINavTelemetry                 m_telemetry{};
    std::shared_ptr<NavGrid>       m_navGrid;
    AStarScratch                   m_syncScratch;

    std::mutex                     m_resultsMutex;
    std::vector<PathResult>        m_completedPaths;
    std::atomic<uint32_t>          m_pendingJobs{0};
    uint32_t                       m_frameSeed = 1u;
};

} // namespace Cogent::AI
