#pragma once

#include <string>
#include <vector>
#include <functional>
#include "../../Renderer/VFX/VFXSystem.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

class VFXPanel {
public:
    // [OLD CODE] void RenderImGui(VFXSystem& vfxSystem, const std::vector<GameObject>& gameObjects, int selectedIndex);
    // [FIX-35] Non-const gameObjects enables true 2-Way Sync from VFX Studio back to attached Actor VFXEmitterComponent
    void RenderImGui(
        Cogent::Renderer::VFX::VFXSystem& vfxSystem,
        std::vector<GameObject>& gameObjects,
        int selectedIndex
    );

    std::function<void(const std::string&, const std::string&, int)> onNotify;
};

} // namespace Cogent::Editor::UI
