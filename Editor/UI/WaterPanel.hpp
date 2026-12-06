#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../Physics/WaterSystem.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct WaterPanelActions {
    bool spawnWaterLabScene = false;
    bool spawnWaterPool     = false;
};

class WaterPanel {
public:
    WaterPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Physics::WaterSystem& waterSystem,
        std::vector<GameObject>& gameObjects
    );
};

} // namespace Cogent::Editor::UI
