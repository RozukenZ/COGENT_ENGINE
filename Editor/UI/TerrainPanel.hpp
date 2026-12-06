#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../Geometry/TerrainGenerator.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct TerrainPanelActions {
    bool generateRequested   = false;
    bool resculptRequested   = false;
    bool clearRequested      = false;
    bool addNodeRequested    = false;
    Cogent::Geometry::TerrainNodeShape addNodeShape = Cogent::Geometry::TerrainNodeShape::SmoothPeak;
    int  selectActorIndex    = -1;
};

class TerrainPanel {
public:
    TerrainPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Geometry::TerrainGenerator& terrain,
        std::vector<GameObject>& gameObjects,
        int& selectedIndex
    );
};

} // namespace Cogent::Editor::UI
