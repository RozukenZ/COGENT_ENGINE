#pragma once

#include <string>
#include <vector>
#include <functional>
#include "../../Renderer/VFX/VFXSystem.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

class VFXPanel {
public:
    void RenderImGui(
        Cogent::Renderer::VFX::VFXSystem& vfxSystem,
        const std::vector<GameObject>& gameObjects,
        int selectedIndex
    );

    std::function<void(const std::string&, const std::string&, int)> onNotify;
};

} // namespace Cogent::Editor::UI
