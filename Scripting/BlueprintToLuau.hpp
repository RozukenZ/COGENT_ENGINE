#pragma once

#include <string>
#include "../Editor/UI/NodeCanvas.hpp"

namespace Cogent::Scripting {

class BlueprintToLuau {
public:
    // Translates an interactive Blueprint NodeCanvas graph into clean, idiomatic, executable Luau code.
    static std::string Transpile(const Cogent::Editor::UI::NodeCanvas& canvas);
};

} // namespace Cogent::Scripting
