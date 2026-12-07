#pragma once

#include <string>
#include "../Editor/UI/NodeCanvas.hpp"

namespace Cogent::Scripting {

class BlueprintToLuau {
public:
    // Translates an interactive Blueprint NodeCanvas graph into clean, idiomatic, executable Luau code.
    // [OLD CODE] static std::string Transpile(const Cogent::Editor::UI::NodeCanvas& canvas);
    // [FIX-13] Optional emitDebugTrace inserts lightweight Debug.traceNode/traceWire calls for live Play Mode node/wire glow.
    static std::string Transpile(const Cogent::Editor::UI::NodeCanvas& canvas, bool emitDebugTrace = false);
};

} // namespace Cogent::Scripting
