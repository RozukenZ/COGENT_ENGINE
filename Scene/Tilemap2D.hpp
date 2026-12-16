#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Scene {

// ============================================================================
// [FIX-78] 2D TILEMAP RENDERER & 47-TILE BLOB AUTO-TILING BITMASK
//   - 8-Neighbor Cardinal + Diagonal-Guarded 47-Tile Blob Bitmask:
//       N=1, NE=2, E=4, SE=8, S=16, SW=32, W=64, NW=128
//       M_masked = M_card | (M_diag & AdjacentCardinals(M_card)) -> LUT_256_to_47
//     Produces EXACTLY 47 unique tile IDs [0..46]:
//       Isolated (0 neighbors) = ID 0, Full 8-neighbor interior = ID 46
//   - 3 Grid Projections:
//       0 = Rectangular: x = col*W,             y = row*H
//       1 = Isometric:   x = (col - row)*W/2,   y = (col + row)*H/2
//       2 = Hexagonal:   x = W*(col + (row&1)/2), y = row*(3/4)*H  (Pointy-Top)
// ============================================================================

enum class TileGridMode : int {
    Rectangular = 0,
    Isometric   = 1,
    Hexagonal   = 2
};

// 8-neighbor bit flags (clockwise from North)
namespace TileDirBits {
    constexpr uint8_t N  = 1u << 0; //   1
    constexpr uint8_t NE = 1u << 1; //   2
    constexpr uint8_t E  = 1u << 2; //   4
    constexpr uint8_t SE = 1u << 3; //   8
    constexpr uint8_t S  = 1u << 4; //  16
    constexpr uint8_t SW = 1u << 5; //  32
    constexpr uint8_t W  = 1u << 6; //  64
    constexpr uint8_t NW = 1u << 7; // 128
    constexpr uint8_t Cardinals = N | E | S | W;
}

struct TilemapCellInfo {
    int       col         = 0;
    int       row         = 0;
    uint8_t   tileType    = 0; // 0=Empty, 1=Stone, 2=Grass, 3=Water, 4=Gold/Brick
    uint8_t   maskedBits  = 0; // Diagonal-guarded 8-bit connectivity mask
    uint8_t   blobId      = 0; // Canonical 47-tile blob ID in [0..46]
    glm::vec2 localCenter{ 0.0f };
};

struct TilemapMeshOutput {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    uint32_t              tileCount       = 0;
    uint32_t              nanCount        = 0;
    uint32_t              degenerateCount = 0;
};

class Tilemap2DSystem {
public:
    // Mask diagonal bits so each diagonal is kept ONLY when both adjacent cardinals are set
    static uint8_t MaskDiagonals(uint8_t raw8BitMask);

    // Canonical 256 -> 47 LUT (every raw 8-bit mask maps to [0..46], 0=isolated, 46=full 8-nb)
    static const std::array<uint8_t, 256>& GetBlob47LUT();

    // Lookup canonical 47-tile blob ID in [0..46] from raw 8-neighbor bitmask
    static uint8_t LookupBlob47(uint8_t raw8BitMask);

    // Grid projection: (col, row) -> local 2D center (x, y)
    static glm::vec2 GridToLocal2D(int col, int row, float tileW, float tileH, TileGridMode mode);

    // Inverse grid projection: local 2D (x, y) -> nearest (col, row)
    static glm::ivec2 Local2DToGrid(const glm::vec2& localXY, float tileW, float tileH, TileGridMode mode);

    // Compute raw 8-neighbor bitmask for cell (col, row) matching same tileType (or any non-empty if matchSameType=false)
    static uint8_t ComputeCellRawMask(
        const std::vector<uint8_t>& cells,
        int width,
        int height,
        int col,
        int row,
        bool matchSameType = true
    );

    // Evaluate auto-tile bitmasks & 47-blob IDs for all non-empty cells in a tilemap
    static std::vector<TilemapCellInfo> EvaluateAllCells(
        const std::vector<uint8_t>& cells,
        int width,
        int height,
        float tileW,
        float tileH,
        TileGridMode mode,
        bool matchSameType = true
    );

    // Populate a rich demo map showcasing isolated pillars, outer corners, inner corners & full interiors
    static void PopulateDemoPattern(std::vector<uint8_t>& cells, int width, int height);

    // Palette RGBA color for tileType (1=Stone, 2=Grass, 3=Water, 4=Gold/Brick)
    static glm::vec4 GetTilePaletteColor(uint8_t tileType);

    // Build batched 2D watertight mesh (Quads for Rect, Diamonds for Iso, 6-Tri Pointy Hex for Hex)
    static TilemapMeshOutput BuildBatchedMesh(
        const std::vector<uint8_t>& cells,
        int width,
        int height,
        float tileW,
        float tileH,
        TileGridMode mode
    );
};

} // namespace Cogent::Scene
