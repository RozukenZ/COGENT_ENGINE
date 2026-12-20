#pragma once

#include <glm/glm.hpp>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace Cogent::Scene {

// ============================================================================
// [FIX-95] World Partition Cell Streaming & Floating Origin (FP64 Large Worlds)
//   - Spatial Hash 2D Cell Grid (X-Y horizontal plane in COGENT Z-up world)
//   - Point-to-AABB exact streaming radius + optional hysteresis & HLOD ring
//   - 64-bit Double-Precision World Coordinates -> Local FP32 Floating Origin
//     Rebasing (prevents vertex jitter beyond 5..100+ km: error < 1e-5 m!)
//   - Data Layers bitmask (32 layers) & always-loaded global actor pinning
// ============================================================================

struct CellCoord {
    int64_t x = 0;
    int64_t y = 0;

    bool operator==(const CellCoord& o) const noexcept {
        return x == o.x && y == o.y;
    }
    bool operator!=(const CellCoord& o) const noexcept {
        return !(*this == o);
    }
};

struct CellCoordHash {
    size_t operator()(const CellCoord& c) const noexcept {
        // SplitMix64 combine for collision-free 2D infinite grid hashing
        uint64_t h1 = static_cast<uint64_t>(c.x) * 0x9E3779B97F4A7C15ULL;
        uint64_t h2 = static_cast<uint64_t>(c.y) * 0xBF58476D1CE4E5B9ULL;
        uint64_t h  = h1 ^ (h2 + 0x94D049BB133111EBULL + (h1 << 6) + (h1 >> 2));
        h = (h ^ (h >> 30)) * 0xBF58476D1CE4E5B9ULL;
        h = (h ^ (h >> 27)) * 0x94D049BB133111EBULL;
        return static_cast<size_t>(h ^ (h >> 31));
    }
};

enum class CellState : uint8_t {
    Unloaded = 0,
    HLOD     = 1,
    Loaded   = 2
};

struct PartitionConfig {
    double cellSize         = 128.0; // Meters per grid cell (32..1024 m)
    double loadRadius       = 250.0; // Horizontal streaming radius around camera (m)
    double unloadHysteresis = 0.0;   // Extra margin before unloading already-loaded cell (m)
    double hlodRadius       = 0.0;   // Far HLOD proxy ring radius (disabled if <= loadRadius)
    double rebaseThreshold  = 500.0; // Distance ||Cam_d - Origin_d|| that triggers Floating Origin rebase (m)
    bool   snapOriginToGrid = false; // If true, snaps origin to 1.0 m grid to prevent shadow texel swim
    bool   enabled          = false; // Default OFF for small scenes (0 overhead)
};

struct PartitionActorRecord {
    uint64_t   actorId       = 0;
    glm::dvec3 worldPos      = glm::dvec3(0.0);
    CellCoord  cell          = {0, 0};
    uint32_t   dataLayerMask = 1u;    // Bit 0 = Default layer
    bool       alwaysLoaded  = false; // Sun / Sky / Player never stream out
    CellState  state         = CellState::Unloaded;
};

struct PartitionCell {
    CellCoord             coord            = {0, 0};
    CellState             state            = CellState::Unloaded;
    double                lastDistToCamera = 0.0;
    std::vector<uint64_t> actors;
};

struct StreamingUpdateResult {
    bool       rebased               = false;
    glm::dvec3 rebaseDelta           = glm::dvec3(0.0);
    glm::dvec3 newOrigin             = glm::dvec3(0.0);
    glm::dvec3 cameraWorldPos        = glm::dvec3(0.0);
    size_t     cellsLoadedThisTick   = 0;
    size_t     cellsUnloadedThisTick = 0;
    size_t     totalLoadedCells      = 0;
    size_t     totalHLODCells        = 0;
    size_t     totalCells            = 0;
    size_t     totalLoadedActors     = 0;
    size_t     totalActors           = 0;
};

class WorldPartitionSystem {
public:
    WorldPartitionSystem() = default;

    void configure(const PartitionConfig& cfg);
    const PartitionConfig& config() const noexcept { return m_cfg; }

    void setEnabled(bool enabled) noexcept { m_cfg.enabled = enabled; }
    bool isEnabled() const noexcept { return m_cfg.enabled; }

    void clear();

    // Spatial grid helpers (horizontal X-Y plane, Z-up)
    CellCoord worldToCell(const glm::dvec3& worldPos) const noexcept;
    double distanceToCell2D(const glm::dvec3& worldPos, const CellCoord& cell) const noexcept;

    // Actor lifecycle
    void registerActor(uint64_t actorId,
                       const glm::dvec3& worldPos,
                       uint32_t dataLayerMask = 1u,
                       bool alwaysLoaded = false);
    void updateActorWorldPos(uint64_t actorId, const glm::dvec3& newWorldPos);
    void setActorAlwaysLoaded(uint64_t actorId, bool alwaysLoaded);
    void unregisterActor(uint64_t actorId);
    bool hasActor(uint64_t actorId) const noexcept;

    // Data Layers (32 toggleable world content layers)
    void setDataLayerActive(uint32_t layerIndex, bool active) noexcept;
    bool isDataLayerActive(uint32_t layerIndex) const noexcept;
    uint32_t activeDataLayerMask() const noexcept { return m_activeDataLayers; }

    // Streaming + Floating Origin tick
    StreamingUpdateResult updateStreaming(const glm::dvec3& cameraWorldPosDouble);

    // Floating Origin 64-bit <-> 32-bit coordinate transforms
    glm::vec3  worldToLocalRender(const glm::dvec3& worldPosDouble) const noexcept;
    glm::dvec3 localRenderToWorld(const glm::vec3& localPos) const noexcept;
    glm::vec3  getActorLocalRenderPos(uint64_t actorId) const noexcept;
    glm::dvec3 getActorWorldPos(uint64_t actorId) const noexcept;
    glm::dvec3 getWorldOrigin() const noexcept { return m_worldOrigin; }
    void       setWorldOrigin(const glm::dvec3& origin) noexcept { m_worldOrigin = origin; }
    uint64_t   getRebaseCount() const noexcept { return m_rebaseCount; }

    // Queries & telemetry
    CellState getCellState(const CellCoord& cell) const noexcept;
    CellState getActorState(uint64_t actorId) const noexcept;
    bool      isActorLoaded(uint64_t actorId) const noexcept;

    const StreamingUpdateResult& lastStats() const noexcept { return m_lastStats; }
    const std::unordered_map<CellCoord, PartitionCell, CellCoordHash>& cells() const noexcept { return m_cells; }
    const std::unordered_map<uint64_t, PartitionActorRecord>& actors() const noexcept { return m_actors; }

    // Precision verification metric: exact FP64 error between rendered FP32 (actor - cam) and true FP64 (actor - cam)
    static double measureRelativeFloat32Error(const glm::dvec3& actorWorld,
                                              const glm::dvec3& cameraWorld,
                                              const glm::dvec3& origin) noexcept;

private:
    void rebuildCellMembership();
    void removeActorFromCell(uint64_t actorId, const CellCoord& cell);

    PartitionConfig m_cfg{};
    glm::dvec3      m_worldOrigin{0.0, 0.0, 0.0};
    uint64_t        m_rebaseCount = 0;
    uint32_t        m_activeDataLayers = 0xFFFFFFFFu;

    std::unordered_map<CellCoord, PartitionCell, CellCoordHash> m_cells;
    std::unordered_map<uint64_t, PartitionActorRecord>          m_actors;
    StreamingUpdateResult                                       m_lastStats{};
};

} // namespace Cogent::Scene
