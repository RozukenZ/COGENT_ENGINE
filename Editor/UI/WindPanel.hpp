#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../../Physics/WindSystem.hpp"

namespace Cogent::Editor::UI {

struct WindPanelActions {
    bool spawnWindTunnelScene = false;
    bool restoreRestRequested = false;
};

class WindPanel {
public:
    WindPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Physics::WindSystem& windSystem
    );
};

} // namespace Cogent::Editor::UI
