#include "BlueprintToLuau.hpp"
#include <sstream>
#include <iomanip>
#include <unordered_map>

namespace Cogent::Scripting {

using namespace Cogent::Editor::UI;

namespace {

std::string EscapeLuauStr(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "";
        else out += c;
    }
    out += "\"";
    return out;
}

std::string FmtFloat(float v) {
    std::ostringstream oss;
    oss << std::fixed << std::setprecision(4) << v;
    std::string s = oss.str();
    // Trim trailing zeros cleanly
    auto dot = s.find('.');
    if (dot != std::string::npos) {
        while (s.size() > dot + 2 && s.back() == '0') s.pop_back();
    }
    return s;
}

struct TranspileCtx {
    const NodeCanvas& canvas;
    std::unordered_map<uint32_t, std::string> pinExprOverride;
    bool emitDebugTrace = false;

    std::string emitInput(const NodePin& pin, int depth);
    std::string emitOutput(uint32_t outPinId, int depth);
    void emitExecChain(uint32_t outExecPinId, std::ostringstream& out, int indent, int depth);
    void emitNodeStmt(const EditorNode& node, std::ostringstream& out, int indent, int depth);
};

std::string Indent(int n) {
    return std::string(static_cast<size_t>(n) * 4, ' ');
}

std::string TranspileCtx::emitInput(const NodePin& pin, int depth) {
    if (depth > 24) return "0";
    for (const auto& w : canvas.GetWires()) {
        if (w.inputPinId == pin.id) {
            return emitOutput(w.outputPinId, depth + 1);
        }
    }
    switch (pin.dataType) {
        case DataType::FLOAT:   return FmtFloat(pin.defaultFloat);
        case DataType::BOOL:    return pin.defaultBool ? "true" : "false";
        case DataType::STRING:  return EscapeLuauStr(pin.defaultString);
        case DataType::VECTOR3:
            return "{ " + FmtFloat(pin.defaultVec3[0]) + ", " + FmtFloat(pin.defaultVec3[1]) + ", " + FmtFloat(pin.defaultVec3[2]) + " }";
        default:                return "nil";
    }
}

std::string TranspileCtx::emitOutput(uint32_t outPinId, int depth) {
    if (depth > 24) return "0";
    auto ov = pinExprOverride.find(outPinId);
    if (ov != pinExprOverride.end()) return ov->second;

    uint32_t ownerId = 0;
    const NodePin* pin = canvas.FindPin(outPinId, &ownerId);
    const EditorNode* node = pin ? canvas.FindNode(ownerId) : nullptr;
    if (!pin || !node) return "0";

    auto inE = [&](size_t idx) -> std::string {
        if (idx < node->inputs.size()) return emitInput(node->inputs[idx], depth + 1);
        return "0";
    };

    const std::string& t = node->typeId;
    if (t == "math.add")         return "(" + inE(0) + " + " + inE(1) + ")";
    if (t == "math.sub")         return "(" + inE(0) + " - " + inE(1) + ")";
    if (t == "math.mul")         return "(" + inE(0) + " * " + inE(1) + ")";
    if (t == "math.div")         return "((" + inE(1) + " ~= 0) and (" + inE(0) + " / " + inE(1) + ") or 0)";
    if (t == "math.lerp")        return "(" + inE(0) + " + (" + inE(1) + " - " + inE(0) + ") * " + inE(2) + ")";
    if (t == "math.clamp")       return "math.clamp(" + inE(0) + ", " + inE(1) + ", " + inE(2) + ")";
    if (t == "math.sin")         return "math.sin(" + inE(0) + ")";
    if (t == "math.cos")         return "math.cos(" + inE(0) + ")";
    if (t == "math.make_vec3")   return "{ " + inE(0) + ", " + inE(1) + ", " + inE(2) + " }";
    if (t == "math.break_vec3") {
        std::string v = inE(0);
        if (pin->name == "X") return "(" + v + ")[1]";
        if (pin->name == "Y") return "(" + v + ")[2]";
        return "(" + v + ")[3]";
    }
    if (t == "math.vec3_add") {
        std::string a = inE(0), b = inE(1);
        return "{ (" + a + ")[1] + (" + b + ")[1], (" + a + ")[2] + (" + b + ")[2], (" + a + ")[3] + (" + b + ")[3] }";
    }
    if (t == "math.vec3_dist") {
        std::string a = inE(0), b = inE(1);
        return "math.sqrt(((" + a + ")[1]-(" + b + ")[1])^2 + ((" + a + ")[2]-(" + b + ")[2])^2 + ((" + a + ")[3]-(" + b + ")[3])^2)";
    }
    if (t == "math.compare") {
        if (pin->name == "Equal") return "(math.abs(" + inE(0) + " - " + inE(1) + ") < 0.0001)";
        return "(" + inE(0) + " > " + inE(1) + ")";
    }
    if (t == "transform.get_pos") return "{ self:getPosition() }";
    if (t == "var.get")           return "(vars[" + inE(0) + "] or 0)";
    if (t == "var.literal_float") return inE(0);
    if (t == "anim.get_param") {
        if (pin->name == "Bool") return "self:getBool(tostring(" + inE(0) + "))";
        return "self:getFloat(tostring(" + inE(0) + "))";
    }

    return "0";
}

void TranspileCtx::emitExecChain(uint32_t outExecPinId, std::ostringstream& out, int indent, int depth) {
    if (depth > 48) return;
    for (const auto& w : canvas.GetWires()) {
        if (w.outputPinId == outExecPinId) {
            uint32_t targetNodeId = 0;
            if (canvas.FindPin(w.inputPinId, &targetNodeId)) {
                if (const EditorNode* nextNode = canvas.FindNode(targetNodeId)) {
                    if (emitDebugTrace) {
                        out << Indent(indent) << "Debug.traceWire(" << w.outputPinId << ", " << w.inputPinId << ")\n";
                        out << Indent(indent) << "Debug.traceNode(" << nextNode->id << ")\n";
                    }
                    if (nextNode->typeId == "flow.do_once" && nextNode->inputs.size() >= 2 && w.inputPinId == nextNode->inputs[1].id) {
                        out << Indent(indent) << "_doOnce[" << nextNode->id << "] = false\n";
                        return;
                    }
                    emitNodeStmt(*nextNode, out, indent, depth + 1);
                }
            }
            return;
        }
    }
}

void TranspileCtx::emitNodeStmt(const EditorNode& node, std::ostringstream& out, int indent, int depth) {
    if (depth > 48) return;
    auto inE = [&](size_t idx) -> std::string {
        if (idx < node.inputs.size()) return emitInput(node.inputs[idx], 0);
        return "0";
    };

    const std::string& t = node.typeId;
    const std::string ind = Indent(indent);

    if (t == "flow.branch") {
        out << ind << "if " << inE(1) << " then\n";
        if (!node.outputs.empty()) emitExecChain(node.outputs[0].id, out, indent + 1, depth + 1);
        if (node.outputs.size() >= 2) {
            out << ind << "else\n";
            emitExecChain(node.outputs[1].id, out, indent + 1, depth + 1);
        }
        out << ind << "end\n";
        return;
    }
    if (t == "flow.sequence") {
        for (const auto& op : node.outputs) {
            if (op.dataType == DataType::EXEC) emitExecChain(op.id, out, indent, depth + 1);
        }
        return;
    }
    if (t == "flow.for_loop") {
        std::string idxVar = "_i" + std::to_string(node.id);
        if (node.outputs.size() >= 2) pinExprOverride[node.outputs[1].id] = idxVar;
        out << ind << "for " << idxVar << " = " << inE(1) << ", " << inE(2) << " do\n";
        if (!node.outputs.empty()) emitExecChain(node.outputs[0].id, out, indent + 1, depth + 1);
        out << ind << "end\n";
        if (node.outputs.size() >= 3) emitExecChain(node.outputs[2].id, out, indent, depth + 1);
        return;
    }
    if (t == "flow.do_once") {
        out << ind << "if not _doOnce[" << node.id << "] then\n";
        out << ind << "    _doOnce[" << node.id << "] = true\n";
        if (!node.outputs.empty()) emitExecChain(node.outputs[0].id, out, indent + 1, depth + 1);
        out << ind << "end\n";
        return;
    }
    if (t == "transform.set_pos") {
        out << ind << "do local _v = " << inE(1) << "; self:setPosition(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "transform.add_offset") {
        out << ind << "do local _v = " << inE(1) << "; self:addOffset(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "transform.rotate") {
        std::string sc = (node.inputs.size() >= 3) ? inE(2) : "1";
        out << ind << "do local _v = " << inE(1) << "; local _s = " << sc
            << "; self:rotate(_v[1] * _s, _v[2] * _s, _v[3] * _s) end\n";
    } else if (t == "transform.set_scale") {
        out << ind << "do local _v = " << inE(1) << "; self:setScale(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "scene.set_color") {
        out << ind << "do local _v = " << inE(1) << "; self:setColor(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "scene.spawn_actor") {
        out << ind << "do local _v = " << inE(2) << "; Scene.spawn(" << inE(1) << ", _v[1], _v[2], _v[3]) end\n";
    } else if (t == "physics.add_impulse") {
        out << ind << "do local _v = " << inE(1) << "; self:addImpulse(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "physics.add_force") {
        out << ind << "do local _v = " << inE(1) << "; self:addForce(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "physics.set_velocity") {
        out << ind << "do local _v = " << inE(1) << "; self:setVelocity(_v[1], _v[2], _v[3]) end\n";
    } else if (t == "physics.raycast") {
        std::string hVar = "_hit" + std::to_string(node.id);
        std::string ptVar = "_pt" + std::to_string(node.id);
        std::string dVar = "_dist" + std::to_string(node.id);
        out << ind << "local _ro = " << inE(1) << "; local _rd = " << inE(2) << "\n";
        out << ind << "local " << hVar << ", _hx, _hy, _hz, " << dVar
            << " = Physics.raycast(_ro[1], _ro[2], _ro[3], _rd[1], _rd[2], _rd[3], " << inE(3) << ")\n";
        out << ind << "local " << ptVar << " = { _hx or 0, _hy or 0, _hz or 0 }\n";
        if (node.outputs.size() >= 3) pinExprOverride[node.outputs[2].id] = ptVar;
        if (node.outputs.size() >= 4) pinExprOverride[node.outputs[3].id] = dVar;
        out << ind << "if " << hVar << " then\n";
        if (!node.outputs.empty()) emitExecChain(node.outputs[0].id, out, indent + 1, depth + 1);
        if (node.outputs.size() >= 2) {
            out << ind << "else\n";
            emitExecChain(node.outputs[1].id, out, indent + 1, depth + 1);
        }
        out << ind << "end\n";
        return;
    } else if (t == "var.set") {
        out << ind << "vars[" << inE(1) << "] = " << inE(2) << "\n";
    } else if (t == "anim.set_param") {
        out << ind << "do local _pt = tostring(" << inE(4) << "); if _pt == \"Bool\" then self:setBool(tostring(" << inE(1) << "), " << inE(3) << ") elseif _pt == \"Int\" then self:setInt(tostring(" << inE(1) << "), math.floor(" << inE(2) << ")) elseif _pt == \"Trigger\" then self:fireTrigger(tostring(" << inE(1) << ")) else self:setFloat(tostring(" << inE(1) << "), " << inE(2) << ") end end\n";
    } else if (t == "anim.fire_trigger") {
        out << ind << "self:fireTrigger(tostring(" << inE(1) << "))\n";
    } else if (t == "debug.print") {
        out << ind << "Debug.log(\"[BP:\" .. self:getName() .. \"] \" .. tostring(" << inE(1) << "))\n";
    } else if (t == "debug.toast") {
        out << ind << "Debug.toast(tostring(" << inE(1) << "), tostring(" << inE(2) << "))\n";
    } else if (t == "audio.play") {
        out << ind << "Audio.play(tostring(" << inE(1) << "), " << inE(2) << ")\n";
    } else if (t == "audio.play_event") {
        out << ind << "do local _p = " << inE(2) << "; Audio.playEvent(tostring(" << inE(1) << "), _p[1], _p[2], _p[3], " << inE(3) << ") end\n";
    } else if (t == "vfx.spawn") {
        out << ind << "do local _v = " << inE(2) << "; VFX.spawn(tostring(" << inE(1) << "), _v[1], _v[2], _v[3]) end\n";
    }

    if (!node.outputs.empty() && node.outputs[0].dataType == DataType::EXEC) {
        emitExecChain(node.outputs[0].id, out, indent, depth + 1);
    }
}

} // anonymous namespace

// [OLD CODE] std::string BlueprintToLuau::Transpile(const NodeCanvas& canvas) {
std::string BlueprintToLuau::Transpile(const NodeCanvas& canvas, bool emitDebugTrace) {
    std::ostringstream out;
    out << "-- Auto-generated by COGENT Blueprint-to-Luau Transpiler (Phase 6)\n";
    out << "-- Graph: " << canvas.GetGraphName() << " (" << canvas.GetNodes().size() << " nodes, " << canvas.GetWires().size() << " wires)\n\n";

    // 1. Blueprint Custom Variables Table
    out << "local vars: { [string]: any } = {\n";
    for (const auto& v : canvas.GetVariables()) {
        out << "    [" << EscapeLuauStr(v.name) << "] = ";
        switch (v.type) {
            case DataType::FLOAT:   out << FmtFloat(v.floatVal); break;
            case DataType::BOOL:    out << (v.boolVal ? "true" : "false"); break;
            case DataType::STRING:  out << EscapeLuauStr(v.strVal); break;
            case DataType::VECTOR3: out << "{ " << FmtFloat(v.vec3Val[0]) << ", " << FmtFloat(v.vec3Val[1]) << ", " << FmtFloat(v.vec3Val[2]) << " }"; break;
            default:                out << "0"; break;
        }
        out << ",\n";
    }
    out << "}\n";
    out << "local _doOnce: { [number]: boolean } = {}\n";
    out << "local _prevKey: { [number]: boolean } = {}\n\n";

    TranspileCtx ctx{ canvas, {}, emitDebugTrace };

    // 2. onBeginPlay(self)
    out << "function onBeginPlay(self)\n";
    for (const auto& node : canvas.GetNodes()) {
        if (node.typeId == "event.begin_play" && !node.outputs.empty()) {
            if (emitDebugTrace) out << "    Debug.traceNode(" << node.id << ")\n";
            ctx.emitExecChain(node.outputs[0].id, out, 1, 0);
        }
    }
    out << "end\n\n";

    // 3. onTick(self, dt, elapsed) — includes Event Tick & On Key Pressed
    out << "function onTick(self, dt: number, elapsed: number)\n";
    for (const auto& node : canvas.GetNodes()) {
        if (node.typeId == "event.tick") {
            if (node.outputs.size() >= 2) ctx.pinExprOverride[node.outputs[1].id] = "dt";
            if (node.outputs.size() >= 3) ctx.pinExprOverride[node.outputs[2].id] = "elapsed";
            if (!node.outputs.empty()) {
                if (emitDebugTrace) out << "    Debug.traceNode(" << node.id << ")\n";
                ctx.emitExecChain(node.outputs[0].id, out, 1, 0);
            }
        } else if (node.typeId == "event.key_pressed") {
            std::string keyExpr = (!node.inputs.empty()) ? EscapeLuauStr(node.inputs[0].defaultString) : "\"SPACE\"";
            std::string kVar = "_k" + std::to_string(node.id);
            if (node.outputs.size() >= 2) ctx.pinExprOverride[node.outputs[1].id] = kVar;
            out << "    local " << kVar << " = Input.isKeyDown(" << keyExpr << ")\n";
            out << "    if " << kVar << " and not _prevKey[" << node.id << "] then\n";
            if (emitDebugTrace) out << "        Debug.traceNode(" << node.id << ")\n";
            if (!node.outputs.empty()) ctx.emitExecChain(node.outputs[0].id, out, 2, 0);
            out << "    end\n";
            out << "    _prevKey[" << node.id << "] = " << kVar << "\n";
        }
    }
    out << "end\n\n";

    // 4. onCollision(self, other, impact, cx, cy, cz)
    bool hasCol = false;
    for (const auto& node : canvas.GetNodes()) {
        if (node.typeId == "event.collision" || node.typeId == "event.trigger_enter") { hasCol = true; break; }
    }
    if (hasCol) {
        out << "function onCollision(self, other: string, impact: number, cx: number, cy: number, cz: number)\n";
        for (const auto& node : canvas.GetNodes()) {
            if (node.typeId == "event.collision") {
                if (node.outputs.size() >= 2) ctx.pinExprOverride[node.outputs[1].id] = "other";
                if (node.outputs.size() >= 3) ctx.pinExprOverride[node.outputs[2].id] = "{ cx, cy, cz }";
                if (node.outputs.size() >= 4) ctx.pinExprOverride[node.outputs[3].id] = "impact";
                if (!node.outputs.empty()) {
                    if (emitDebugTrace) out << "    Debug.traceNode(" << node.id << ")\n";
                    ctx.emitExecChain(node.outputs[0].id, out, 1, 0);
                }
            } else if (node.typeId == "event.trigger_enter") {
                if (node.outputs.size() >= 2) ctx.pinExprOverride[node.outputs[1].id] = "other";
                if (!node.outputs.empty()) {
                    if (emitDebugTrace) out << "    Debug.traceNode(" << node.id << ")\n";
                    ctx.emitExecChain(node.outputs[0].id, out, 1, 0);
                }
            }
        }
        out << "end\n";
    }

    return out.str();
}

} // namespace Cogent::Scripting
