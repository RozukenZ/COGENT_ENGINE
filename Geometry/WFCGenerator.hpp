#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Geometry {

// ============================================================================
// [FIX-74] WAVE FUNCTION COLLAPSE (WFC) MODULAR LEVEL & DUNGEON GENERATOR
//          Maxim Gumin (2016) + Paul Merrell (2007) Model Synthesis
//          - Exact Shannon Entropy Minimum Heuristic
//          - 64-bit Bitmask AC-3 Arc Consistency Propagation
//          - Chronological Backtracking + Seeded Restart (0 Contradictions)
//          - Watertight 3D Architectural Mesh Builder (Z-up, Jolt & NavGrid Ready)
// ============================================================================

enum class WFCSocket : uint8_t {
    Solid    = 0, // Closed wall / solid masonry boundary
    Corridor = 1, // Narrow walkable passageway flanked by walls
    OpenRoom = 2  // Wide open chamber floor (no wall on edge)....Like your Girl hole always wide open to anyone
};

enum class WFCTileArchetype : uint8_t {
    SolidWall        = 0, // [S, S, S, S] Solid masonry massif
    RoomFloor        = 1, // [R, R, R, R] Open room interior floor
    RoomWall         = 2, // [S, R, R, R] Straight perimeter wall of a room
    RoomCorner       = 3, // [S, S, R, R] 90-deg corner of a room
    CorridorStraight = 4, // [C, S, C, S] Straight dungeon corridor
    CorridorCorner   = 5, // [C, C, S, S] 90-deg L-turn corridor
    CorridorJunction = 6, // [C, C, C, S] / [C, C, C, C] T- & 4-way corridor junction
    DoorwayArch      = 7  // [C, R, R, R] / [C, S, R, S] Archway connecting corridor <-> room
};

enum class WFCPreset : int {
    Dungeon          = 0, // Balanced 8-archetype modular dungeon (rooms + corridors + arches)
    CorridorMaze     = 1, // High-density labyrinth of corridors and junctions
    CourtyardFortress = 2 // Large open chambers bounded by fortress walls and gates
};

// Directions: 0 = North (+Y), 1 = East (+X), 2 = South (-Y), 3 = West (-X)
struct WFCTileVariant {
    uint16_t         id        = 0;
    WFCTileArchetype archetype = WFCTileArchetype::SolidWall;
    uint8_t          rotation  = 0; // 0, 1, 2, 3 (x 90 deg clockwise around +Z)
    WFCSocket        sockets[4] = { WFCSocket::Solid, WFCSocket::Solid, WFCSocket::Solid, WFCSocket::Solid };
    float            weight    = 1.0f;
    bool             walkable  = false;
    std::string      name;
};

struct WFCConfig {
    int       width       = 16;   // Grid X cells (4..48)
    int       height      = 16;   // Grid Y cells (4..48)
    float     tileSize    = 4.0f; // World meters per cell (XY)
    float     wallHeight  = 3.2f; // Wall height in meters (+Z)
    float     floorThick  = 0.25f;// Floor slab thickness (-Z)
    uint32_t  seed        = 1337u;
    WFCPreset preset      = WFCPreset::Dungeon;
    bool      sealBorder  = true; // Constrain outer perimeter edges to Solid walls
    bool      autoCollider = true;// Attach static Jolt MeshShape collider on spawn
    glm::vec3 origin{ 0.0f, 0.0f, 0.0f };
    int       maxBacktracks = 256;
    int       maxRestarts   = 12;
};

struct WFCStats {
    bool     hasActiveDungeon   = false;
    bool     solved             = false;
    int      width              = 0;
    int      height             = 0;
    int      variantCount       = 0;
    int      archetypeCount     = 8;
    int      contradictions     = 0;
    int      backtracks         = 0;
    int      restarts           = 0;
    int      walkableCells      = 0;
    int      mismatchedEdges    = 0;
    int      checkedEdges       = 0;
    float    socketMatchRatio   = 0.0f;
    float    solveTimeMs        = 0.0f;
    float    meshBuildTimeMs    = 0.0f;
    uint32_t vertexCount        = 0;
    uint32_t triangleCount      = 0;
};

struct WFCMeshOutput {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    uint32_t              nanCount        = 0;
    uint32_t              degenerateCount = 0;
};

struct WFCGridResult {
    int                  width  = 0;
    int                  height = 0;
    std::vector<int16_t> cellVariant; // -1 if uncollapsed/contradiction, else variant index
    WFCStats             stats{};
};

class WFCGenerator {
public:
    WFCGenerator();

    WFCConfig&       GetConfig()       { return m_config; }
    const WFCConfig& GetConfig() const { return m_config; }
    const WFCStats&  GetStats()  const { return m_stats; }
    const std::vector<WFCTileVariant>& GetVariants() const { return m_variants; }
    const WFCGridResult& GetLastResult() const { return m_lastResult; }

    // Build preset tileset (8 canonical archetypes expanded into unique oriented variants <= 64)
    void BuildTileset(WFCPreset preset);

    // Exact Shannon Entropy for a bitmask superposition S_i (Maxim Gumin, 2016):
    // H(i) = ln(sum w_t) - (sum w_t * ln(w_t)) / (sum w_t)
    static float ComputeShannonEntropy(uint64_t domainMask, const std::vector<float>& weights);

    // Rotate 4-edge socket tuple [N, E, S, W] clockwise by rotSteps (0..3)
    static void RotateSocketsCW(const WFCSocket in[4], uint8_t rotSteps, WFCSocket out[4]);

    // Pure CPU WFC solver (AC-3 propagation + Shannon entropy + chronological backtracking)
    WFCGridResult Solve(const WFCConfig& cfg);

    // Verify 100% topological validity (0 contradictions, 100% edge socket matches, border seal)
    bool VerifyGrid(const WFCGridResult& result, const WFCConfig& cfg, int& outMismatchedEdges, int& outCheckedEdges) const;

    // Build watertight Z-up 3D architectural mesh (floors, walls, corners, lintel doorways)
    WFCMeshOutput BuildDungeonMesh(const WFCGridResult& result, const WFCConfig& cfg) const;

    // Public AC-3 unit helper for testing deterministic constraint propagation
    bool RunAC3Step(
        int width,
        int height,
        std::vector<uint64_t>& domains,
        int seedCell
    ) const;

    void SetActiveDungeonFlag(bool active) { m_stats.hasActiveDungeon = active; }

private:
    WFCConfig                   m_config{};
    WFCStats                    m_stats{};
    std::vector<WFCTileVariant> m_variants;
    std::vector<float>          m_weights;
    std::vector<double>         m_wLogW;     // Precomputed w * ln(w) for O(1) per-bit Shannon entropy
    std::vector<uint64_t>       m_compat[4]; // m_compat[dir][variantId] -> bitmask of allowed neighbor variants
    WFCGridResult               m_lastResult{};

    void addPrototypeWithRotations(
        const char* baseName,
        WFCTileArchetype archetype,
        const WFCSocket baseSockets[4],
        float weight,
        bool walkable
    );
    void rebuildCompatibilityTables();
    bool propagateAC3(
        int width,
        int height,
        std::vector<uint64_t>& domains,
        std::vector<int>& queue
    ) const;
};

} // namespace Cogent::Geometry
