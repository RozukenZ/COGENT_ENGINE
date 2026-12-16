#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../Geometry/TerrainGenerator.hpp"
#include "../../Geometry/WFCGenerator.hpp"
#include "../../Geometry/MarchingCubes.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct TerrainPanelActions {
    bool generateRequested        = false;
    bool resculptRequested        = false;
    bool clearRequested           = false;
    bool addNodeRequested         = false;
    bool generateWFCRequested     = false;
    bool clearWFCRequested        = false;
    bool generateVoxelCaveRequest = false;
    bool clearVoxelCaveRequest    = false;
    bool paintFoliageRequested    = false; // [FIX-76] Paint Foliage (Bridson Poisson Disk)
    Cogent::Geometry::TerrainNodeShape addNodeShape = Cogent::Geometry::TerrainNodeShape::SmoothPeak;
    int  selectActorIndex         = -1;
};

class TerrainPanel {
public:
    TerrainPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Geometry::TerrainGenerator& terrain,
        std::vector<GameObject>& gameObjects,
        int& selectedIndex,
        Cogent::Geometry::WFCGenerator* wfcGen = nullptr,
        Cogent::Geometry::MarchingCubesGenerator* mcGen = nullptr
    );
};

} // namespace Cogent::Editor::UI
