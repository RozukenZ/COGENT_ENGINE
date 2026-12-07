#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../AI/Navigation/AINavSystem.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct AIPanelActions {
    bool spawnAIStressMaze  = false;
    bool bakeNavGridNow     = false;
    bool clearNavGridNow    = false; // [FIX-14]
    bool spawnPatrolAgent   = false;
    bool spawnChaserHumanoid = false;
};

class AIPanel {
public:
    AIPanelActions RenderImGui(
        bool* pOpen,
        Cogent::AI::AINavSystem& aiSystem,
        std::vector<GameObject>& gameObjects,
        bool& showAIDebugOverlay,
        bool& showNavGridOverlay
    );
};

} // namespace Cogent::Editor::UI
