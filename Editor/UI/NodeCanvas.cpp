#include "NodeCanvas.hpp"
#include "BlueprintRegistry.hpp"
#include "ThemeTokens.hpp"
#include <iostream>
#include <fstream>
#include <sstream>
#include <filesystem>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <unordered_set>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

// Lightweight self-contained JSON tokenizer/reader for .bp files (0 external dependencies)
struct SimpleJson {
    const std::string& src;
    size_t pos = 0;

    void SkipWs() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos;
    }

    bool Consume(char c) {
        SkipWs();
        if (pos < src.size() && src[pos] == c) { ++pos; return true; }
        return false;
    }

    char Peek() {
        SkipWs();
        return (pos < src.size()) ? src[pos] : '\0';
    }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < src.size()) {
                char e = src[pos++];
                if (e == 'n') out += '\n';
                else if (e == 'r') out += '\r';
                else if (e == 't') out += '\t';
                else out += e;
            } else {
                out += c;
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        SkipWs();
        size_t start = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
        while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E' || src[pos] == '-' || src[pos] == '+')) {
            if ((src[pos] == '-' || src[pos] == '+') && pos > start && src[pos - 1] != 'e' && src[pos - 1] != 'E') break;
            ++pos;
        }
        if (pos == start) return false;
        try {
            out = std::stod(src.substr(start, pos - start));
            return true;
        } catch (...) {
            return false;
        }
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (src.compare(pos, 4, "true") == 0) { pos += 4; out = true; return true; }
        if (src.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
        return false;
    }

    void SkipValue() {
        SkipWs();
        if (pos >= src.size()) return;
        char c = src[pos];
        if (c == '"') { std::string tmp; ParseString(tmp); }
        else if (c == '{') {
            ++pos;
            while (pos < src.size()) {
                if (Consume('}')) break;
                std::string k; ParseString(k);
                Consume(':');
                SkipValue();
                Consume(',');
            }
        } else if (c == '[') {
            ++pos;
            while (pos < src.size()) {
                if (Consume(']')) break;
                SkipValue();
                Consume(',');
            }
        } else if (c == 't' || c == 'f') {
            bool b; ParseBool(b);
        } else if (c == 'n') {
            pos += std::min<size_t>(4, src.size() - pos);
        } else {
            double d; ParseNumber(d);
        }
    }
};

std::string ToLowerStr(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

float DistPointToCubicBezier(const ImVec2& pt, const ImVec2& p0, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3) {
    float bestSq = 1e12f;
    constexpr int STEPS = 20;
    ImVec2 prev = p0;
    for (int i = 1; i <= STEPS; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(STEPS);
        float u = 1.0f - t;
        float b0 = u * u * u;
        float b1 = 3.0f * u * u * t;
        float b2 = 3.0f * u * t * t;
        float b3 = t * t * t;
        ImVec2 cur(
            b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
            b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y
        );
        // Distance to segment prev -> cur
        float dx = cur.x - prev.x;
        float dy = cur.y - prev.y;
        float lenSq = dx * dx + dy * dy;
        float proj = (lenSq > 1e-5f) ? std::clamp(((pt.x - prev.x) * dx + (pt.y - prev.y) * dy) / lenSq, 0.0f, 1.0f) : 0.0f;
        float cx = prev.x + proj * dx;
        float cy = prev.y + proj * dy;
        float dSq = (pt.x - cx) * (pt.x - cx) + (pt.y - cy) * (pt.y - cy);
        if (dSq < bestSq) bestSq = dSq;
        prev = cur;
    }
    return std::sqrt(bestSq);
}

} // anonymous namespace

    std::string DataTypeToString(DataType type) {
        switch(type) {
            case DataType::EXEC:    return "EXEC";
            case DataType::FLOAT:   return "FLOAT";
            case DataType::VECTOR3: return "VECTOR3";
            case DataType::BOOL:    return "BOOL";
            case DataType::OBJECT:  return "OBJECT";
            case DataType::STRING:  return "STRING";
            default:                return "UNKNOWN";
        }
    }

    static DataType StringToDataType(const std::string& s) {
        if (s == "EXEC")    return DataType::EXEC;
        if (s == "FLOAT")   return DataType::FLOAT;
        if (s == "VECTOR3") return DataType::VECTOR3;
        if (s == "BOOL")    return DataType::BOOL;
        if (s == "OBJECT")  return DataType::OBJECT;
        if (s == "STRING")  return DataType::STRING;
        return DataType::FLOAT;
    }

    void NodeCanvas::AutoInferNodeMeta(EditorNode& node) {
        if (!node.typeId.empty()) return;
        std::string tl = ToLowerStr(node.title);
        if (tl.find("beginplay") != std::string::npos) { node.typeId = "event.begin_play"; node.headerKind = 0; node.category = "Events"; }
        else if (tl.find("event tick") != std::string::npos) { node.typeId = "event.tick"; node.headerKind = 0; node.category = "Events"; }
        else if (tl.find("key") != std::string::npos) { node.typeId = "event.key_pressed"; node.headerKind = 0; node.category = "Events"; }
        else if (tl.find("collision") != std::string::npos || tl.find("impact") != std::string::npos) { node.typeId = "event.collision"; node.headerKind = 0; node.category = "Events"; }
        else if (tl.find("trigger") != std::string::npos && tl.find("on ") != std::string::npos) { node.typeId = "event.trigger_enter"; node.headerKind = 0; node.category = "Events"; }
        else if (tl.find("branch") != std::string::npos) { node.typeId = "flow.branch"; node.headerKind = 1; node.category = "Flow Control"; }
        else if (tl.find("sequence") != std::string::npos) { node.typeId = "flow.sequence"; node.headerKind = 1; node.category = "Flow Control"; }
        else if (tl.find("print") != std::string::npos) { node.typeId = "debug.print"; node.headerKind = 3; node.category = "Audio / VFX / Debug"; }
        else if (tl.find("impulse") != std::string::npos) { node.typeId = "physics.add_impulse"; node.headerKind = 4; node.category = "Physics (Jolt)"; }
        else if (tl.find("rotate") != std::string::npos) { node.typeId = "transform.rotate"; node.headerKind = 3; node.category = "Transform & Scene"; }
        else if (tl.find("event") != std::string::npos || tl.find("input") != std::string::npos) { node.headerKind = 0; node.category = "Events"; }
        else { node.headerKind = 3; node.category = "Custom"; }
    }

    EditorNode& NodeCanvas::CreateNode(const std::string& title, Vec2 position) {
        EditorNode node;
        node.id = _nodeIdCounter++;
        node.title = title;
        node.position = position;
        AutoInferNodeMeta(node);
        _nodes.push_back(node);
        return _nodes.back();
    }

    EditorNode* NodeCanvas::CreateNodeFromRegistry(const std::string& typeId, Vec2 position) {
        const BlueprintNodeTemplate* tpl = BlueprintRegistry::FindByTypeId(typeId);
        if (!tpl) return nullptr;

        EditorNode node;
        node.id         = _nodeIdCounter++;
        node.typeId     = tpl->typeId;
        node.title      = tpl->title;
        node.category   = tpl->category;
        node.headerKind = static_cast<int>(tpl->headerKind);
        node.position   = position;

        for (const auto& ps : tpl->pins) {
            NodePin pin;
            pin.id            = _pinIdCounter++;
            pin.name          = ps.name;
            pin.type          = ps.type;
            pin.dataType      = ps.dataType;
            pin.defaultFloat  = ps.defaultFloat;
            pin.defaultVec3[0] = ps.defaultVec3[0];
            pin.defaultVec3[1] = ps.defaultVec3[1];
            pin.defaultVec3[2] = ps.defaultVec3[2];
            pin.defaultBool   = ps.defaultBool;
            pin.defaultString = ps.defaultString;
            if (pin.type == PinType::INPUT) node.inputs.push_back(std::move(pin));
            else                            node.outputs.push_back(std::move(pin));
        }

        _nodes.push_back(std::move(node));
        SelectSingleNode(_nodes.back().id);
        return &_nodes.back();
    }

    void NodeCanvas::Clear() {
        _nodes.clear();
        _wires.clear();
        _nodeIdCounter = 1;
        _pinIdCounter = 100;
        _selectedNodeId = 0;
        _selectedNodeIds.clear();
        _selectedWireIndex = -1;
        _isDraggingWire = false;
        _scrolling = { 0.0f, 0.0f };
        _zoom = 1.0f;
        _compileStatusMsg = "Ready";
    }

    EditorNode* NodeCanvas::FindNode(uint32_t id) {
        for (auto& node : _nodes) {
            if (node.id == id) return &node;
        }
        return nullptr;
    }

    const EditorNode* NodeCanvas::FindNode(uint32_t id) const {
        for (const auto& node : _nodes) {
            if (node.id == id) return &node;
        }
        return nullptr;
    }

    NodePin* NodeCanvas::FindPin(uint32_t id, uint32_t* outOwnerNodeId) {
        for (auto& node : _nodes) {
            for (auto& pin : node.inputs) {
                if (pin.id == id) {
                    if (outOwnerNodeId) *outOwnerNodeId = node.id;
                    return &pin;
                }
            }
            for (auto& pin : node.outputs) {
                if (pin.id == id) {
                    if (outOwnerNodeId) *outOwnerNodeId = node.id;
                    return &pin;
                }
            }
        }
        return nullptr;
    }

    const NodePin* NodeCanvas::FindPin(uint32_t id, uint32_t* outOwnerNodeId) const {
        for (const auto& node : _nodes) {
            for (const auto& pin : node.inputs) {
                if (pin.id == id) {
                    if (outOwnerNodeId) *outOwnerNodeId = node.id;
                    return &pin;
                }
            }
            for (const auto& pin : node.outputs) {
                if (pin.id == id) {
                    if (outOwnerNodeId) *outOwnerNodeId = node.id;
                    return &pin;
                }
            }
        }
        return nullptr;
    }

    void NodeCanvas::AddPinToNode(uint32_t nodeId, const std::string& name, PinType type, DataType dataType) {
        EditorNode* node = FindNode(nodeId);
        if (!node) return;

        NodePin pin;
        pin.id = _pinIdCounter++;
        pin.name = name;
        pin.type = type;
        pin.dataType = dataType;

        pin.canvasPosition = { node->position.x + (type == PinType::INPUT ? 0.0f : 200.0f), node->position.y + 40.0f + (node->inputs.size() + node->outputs.size()) * 30.0f };

        if (type == PinType::INPUT) {
            node->inputs.push_back(pin);
        } else {
            node->outputs.push_back(pin);
        }
    }

    void NodeCanvas::RefreshPinConnectionFlags() {
        for (auto& n : _nodes) {
            for (auto& p : n.inputs)  p.isConnected = false;
            for (auto& p : n.outputs) p.isConnected = false;
        }
        for (const auto& w : _wires) {
            if (auto* op = FindPin(w.outputPinId)) op->isConnected = true;
            if (auto* ip = FindPin(w.inputPinId))  ip->isConnected = true;
        }
    }

    bool NodeCanvas::ConnectPins(uint32_t outPinId, uint32_t inPinId) {
        uint32_t outOwner = 0, inOwner = 0;
        NodePin* outPin = FindPin(outPinId, &outOwner);
        NodePin* inPin  = FindPin(inPinId, &inOwner);

        if (!outPin || !inPin) return false;
        if (outOwner == inOwner) return false; // Prevent self-loop on same node
        if (outPin->type != PinType::OUTPUT || inPin->type != PinType::INPUT) return false;

        if (outPin->dataType != inPin->dataType) {
            std::cerr << "[ERROR] Cannot connect pins of different data types!\n";
            return false;
        }

        // Prevent exact duplicate wire
        for (const auto& w : _wires) {
            if (w.outputPinId == outPinId && w.inputPinId == inPinId) return false;
        }

        // Unreal-style wiring ergonomics:
        // - EXEC output pin can only drive 1 target (replace previous)
        // - DATA input pin can only receive 1 source (replace previous)
        if (outPin->dataType == DataType::EXEC) {
            _wires.erase(std::remove_if(_wires.begin(), _wires.end(),
                [outPinId](const NodeWire& w) { return w.outputPinId == outPinId; }), _wires.end());
        } else {
            _wires.erase(std::remove_if(_wires.begin(), _wires.end(),
                [inPinId](const NodeWire& w) { return w.inputPinId == inPinId; }), _wires.end());
        }

        _wires.push_back({ outPinId, inPinId });
        RefreshPinConnectionFlags();
        return true;
    }

    void NodeCanvas::DisconnectPin(uint32_t pinId) {
        _wires.erase(std::remove_if(_wires.begin(), _wires.end(),
            [pinId](const NodeWire& w) { return w.outputPinId == pinId || w.inputPinId == pinId; }), _wires.end());
        _selectedWireIndex = -1;
        RefreshPinConnectionFlags();
    }

    void NodeCanvas::DeleteWireAt(size_t wireIndex) {
        if (wireIndex >= _wires.size()) return;
        _wires.erase(_wires.begin() + static_cast<ptrdiff_t>(wireIndex));
        _selectedWireIndex = -1;
        RefreshPinConnectionFlags();
    }

    void NodeCanvas::DeleteNode(uint32_t nodeId) {
        std::unordered_set<uint32_t> ownedPins;
        for (const auto& n : _nodes) {
            if (n.id == nodeId) {
                for (const auto& p : n.inputs)  ownedPins.insert(p.id);
                for (const auto& p : n.outputs) ownedPins.insert(p.id);
                break;
            }
        }
        _wires.erase(std::remove_if(_wires.begin(), _wires.end(),
            [&ownedPins](const NodeWire& w) {
                return ownedPins.count(w.outputPinId) > 0 || ownedPins.count(w.inputPinId) > 0;
            }), _wires.end());

        _nodes.erase(std::remove_if(_nodes.begin(), _nodes.end(),
            [nodeId](const EditorNode& n) { return n.id == nodeId; }), _nodes.end());

        _selectedNodeIds.erase(std::remove(_selectedNodeIds.begin(), _selectedNodeIds.end(), nodeId), _selectedNodeIds.end());
        if (_selectedNodeId == nodeId) {
            _selectedNodeId = _selectedNodeIds.empty() ? 0 : _selectedNodeIds.back();
        }
        _selectedWireIndex = -1;
        RefreshPinConnectionFlags();
    }

    void NodeCanvas::DeleteSelectedNodes() {
        auto toDelete = _selectedNodeIds;
        if (toDelete.empty() && _selectedNodeId != 0) toDelete.push_back(_selectedNodeId);
        for (uint32_t id : toDelete) DeleteNode(id);
    }

    void NodeCanvas::DuplicateSelectedNodes() {
        std::vector<uint32_t> srcIds = _selectedNodeIds;
        if (srcIds.empty() && _selectedNodeId != 0) srcIds.push_back(_selectedNodeId);
        if (srcIds.empty()) return;

        std::vector<uint32_t> newSelection;
        for (uint32_t sid : srcIds) {
            EditorNode* src = FindNode(sid);
            if (!src) continue;
            EditorNode copy = *src;
            copy.id = _nodeIdCounter++;
            copy.position.x += 38.0f;
            copy.position.y += 38.0f;
            for (auto& p : copy.inputs)  { p.id = _pinIdCounter++; p.isConnected = false; }
            for (auto& p : copy.outputs) { p.id = _pinIdCounter++; p.isConnected = false; }
            _nodes.push_back(std::move(copy));
            newSelection.push_back(_nodes.back().id);
        }
        if (!newSelection.empty()) {
            _selectedNodeIds = newSelection;
            _selectedNodeId  = newSelection.back();
        }
    }

    bool NodeCanvas::IsNodeSelected(uint32_t nodeId) const {
        if (_selectedNodeId == nodeId) return true;
        return std::find(_selectedNodeIds.begin(), _selectedNodeIds.end(), nodeId) != _selectedNodeIds.end();
    }

    void NodeCanvas::SelectSingleNode(uint32_t nodeId) {
        _selectedNodeIds.clear();
        _selectedNodeId = nodeId;
        if (nodeId != 0) _selectedNodeIds.push_back(nodeId);
        _selectedWireIndex = -1;
    }

    void NodeCanvas::ToggleNodeSelection(uint32_t nodeId) {
        auto it = std::find(_selectedNodeIds.begin(), _selectedNodeIds.end(), nodeId);
        if (it != _selectedNodeIds.end()) {
            _selectedNodeIds.erase(it);
            if (_selectedNodeId == nodeId) _selectedNodeId = _selectedNodeIds.empty() ? 0 : _selectedNodeIds.back();
        } else {
            _selectedNodeIds.push_back(nodeId);
            _selectedNodeId = nodeId;
        }
        _selectedWireIndex = -1;
    }

    bool NodeCanvas::CompileAndValidate(std::string* outMessage) {
        int eventNodes = 0;
        int danglingWires = 0;
        for (const auto& n : _nodes) {
            if (n.headerKind == 0 || n.typeId.rfind("event.", 0) == 0) ++eventNodes;
        }
        for (const auto& w : _wires) {
            if (!FindPin(w.outputPinId) || !FindPin(w.inputPinId)) ++danglingWires;
        }

        if (_nodes.empty()) {
            _lastCompiledOk = false;
            _compileStatusMsg = "Empty graph (add an Event node)";
        } else if (danglingWires > 0) {
            _lastCompiledOk = false;
            _compileStatusMsg = std::to_string(danglingWires) + " dangling wire(s)";
        } else {
            _lastCompiledOk = true;
            _compileStatusMsg = "OK (" + std::to_string(_nodes.size()) + " nodes, " + std::to_string(_wires.size()) + " wires, " + std::to_string(eventNodes) + " events)";
        }
        if (outMessage) *outMessage = _compileStatusMsg;
        return _lastCompiledOk;
    }

    std::string NodeCanvas::GetDefaultFilePath() const {
        std::string name = _graphName.empty() ? "Untitled.bp" : _graphName;
        if (name.size() < 3 || name.substr(name.size() - 3) != ".bp") name += ".bp";
        return "Blueprints/" + name;
    }

    bool NodeCanvas::SaveToFile(const std::string& filepath) const {
        try {
            fs::path p(filepath);
            if (p.has_parent_path()) fs::create_directories(p.parent_path());
        } catch (...) {}

        std::ofstream out(filepath, std::ios::out | std::ios::trunc);
        if (!out.is_open()) return false;

        out << "{\n";
        out << "  \"version\": 2,\n";
        out << "  \"graphName\": \"" << EscapeJson(_graphName) << "\",\n";
        out << "  \"zoom\": " << _zoom << ",\n";
        out << "  \"scrolling\": [" << _scrolling.x << ", " << _scrolling.y << "],\n";

        // Variables
        out << "  \"variables\": [\n";
        for (size_t i = 0; i < _variables.size(); ++i) {
            const auto& v = _variables[i];
            out << "    {\"name\": \"" << EscapeJson(v.name) << "\", \"type\": \"" << DataTypeToString(v.type)
                << "\", \"float\": " << v.floatVal
                << ", \"vec3\": [" << v.vec3Val[0] << ", " << v.vec3Val[1] << ", " << v.vec3Val[2] << "]"
                << ", \"bool\": " << (v.boolVal ? "true" : "false")
                << ", \"str\": \"" << EscapeJson(v.strVal) << "\"}"
                << (i + 1 < _variables.size() ? "," : "") << "\n";
        }
        out << "  ],\n";

        // Nodes
        auto writePinArray = [&](const std::vector<NodePin>& pins) {
            out << "[";
            for (size_t i = 0; i < pins.size(); ++i) {
                const auto& p = pins[i];
                out << "{\"id\": " << p.id
                    << ", \"name\": \"" << EscapeJson(p.name) << "\""
                    << ", \"dataType\": \"" << DataTypeToString(p.dataType) << "\""
                    << ", \"f\": " << p.defaultFloat
                    << ", \"v\": [" << p.defaultVec3[0] << ", " << p.defaultVec3[1] << ", " << p.defaultVec3[2] << "]"
                    << ", \"b\": " << (p.defaultBool ? "true" : "false")
                    << ", \"s\": \"" << EscapeJson(p.defaultString) << "\"}";
                if (i + 1 < pins.size()) out << ", ";
            }
            out << "]";
        };

        out << "  \"nodes\": [\n";
        for (size_t i = 0; i < _nodes.size(); ++i) {
            const auto& n = _nodes[i];
            out << "    {\n";
            out << "      \"id\": " << n.id << ",\n";
            out << "      \"typeId\": \"" << EscapeJson(n.typeId) << "\",\n";
            out << "      \"title\": \"" << EscapeJson(n.title) << "\",\n";
            out << "      \"category\": \"" << EscapeJson(n.category) << "\",\n";
            out << "      \"headerKind\": " << n.headerKind << ",\n";
            out << "      \"pos\": [" << n.position.x << ", " << n.position.y << "],\n";
            out << "      \"inputs\": ";  writePinArray(n.inputs);  out << ",\n";
            out << "      \"outputs\": "; writePinArray(n.outputs); out << "\n";
            out << "    }" << (i + 1 < _nodes.size() ? "," : "") << "\n";
        }
        out << "  ],\n";

        // Wires
        out << "  \"wires\": [\n";
        for (size_t i = 0; i < _wires.size(); ++i) {
            out << "    {\"out\": " << _wires[i].outputPinId << ", \"in\": " << _wires[i].inputPinId << "}"
                << (i + 1 < _wires.size() ? "," : "") << "\n";
        }
        out << "  ]\n";
        out << "}\n";
        out.close();
        return true;
    }

    bool NodeCanvas::LoadFromFile(const std::string& filepath) {
        std::ifstream in(filepath);
        if (!in.is_open()) return false;
        std::stringstream ss;
        ss << in.rdbuf();
        std::string content = ss.str();
        if (content.empty()) return false;

        SimpleJson js{ content, 0 };
        if (!js.Consume('{')) return false;

        std::string loadedName = fs::path(filepath).filename().string();
        float loadedZoom = 1.0f;
        Vec2  loadedScroll = { 0.0f, 0.0f };
        std::vector<BlueprintVariable> loadedVars;
        std::vector<EditorNode> loadedNodes;
        std::vector<NodeWire> loadedWires;

        auto parsePinList = [&](PinType pType, std::vector<NodePin>& outPins) {
            if (!js.Consume('[')) return;
            while (js.Peek() != ']' && js.Peek() != '\0') {
                if (!js.Consume('{')) break;
                NodePin pin{};
                pin.type = pType;
                while (js.Peek() != '}' && js.Peek() != '\0') {
                    std::string pk;
                    if (!js.ParseString(pk)) break;
                    js.Consume(':');
                    if (pk == "id") { double d = 0; js.ParseNumber(d); pin.id = static_cast<uint32_t>(d); }
                    else if (pk == "name") { js.ParseString(pin.name); }
                    else if (pk == "dataType") { std::string dt; js.ParseString(dt); pin.dataType = StringToDataType(dt); }
                    else if (pk == "f") { double d = 0; js.ParseNumber(d); pin.defaultFloat = static_cast<float>(d); }
                    else if (pk == "b") { js.ParseBool(pin.defaultBool); }
                    else if (pk == "s") { js.ParseString(pin.defaultString); }
                    else if (pk == "v") {
                        if (js.Consume('[')) {
                            for (int k = 0; k < 3; ++k) {
                                double d = 0; js.ParseNumber(d); pin.defaultVec3[k] = static_cast<float>(d);
                                js.Consume(',');
                            }
                            js.Consume(']');
                        }
                    } else {
                        js.SkipValue();
                    }
                    js.Consume(',');
                }
                js.Consume('}');
                outPins.push_back(std::move(pin));
                js.Consume(',');
            }
            js.Consume(']');
        };

        while (js.Peek() != '}' && js.Peek() != '\0') {
            std::string key;
            if (!js.ParseString(key)) break;
            js.Consume(':');
            if (key == "graphName") {
                js.ParseString(loadedName);
            } else if (key == "zoom") {
                double d = 1.0; js.ParseNumber(d);
                loadedZoom = std::clamp(static_cast<float>(d), 0.4f, 2.0f);
            } else if (key == "scrolling") {
                if (js.Consume('[')) {
                    double x = 0, y = 0;
                    js.ParseNumber(x); js.Consume(','); js.ParseNumber(y);
                    loadedScroll = { static_cast<float>(x), static_cast<float>(y) };
                    js.Consume(']');
                }
            } else if (key == "variables") {
                if (js.Consume('[')) {
                    while (js.Peek() != ']' && js.Peek() != '\0') {
                        if (!js.Consume('{')) break;
                        BlueprintVariable v{};
                        while (js.Peek() != '}' && js.Peek() != '\0') {
                            std::string vk;
                            if (!js.ParseString(vk)) break;
                            js.Consume(':');
                            if (vk == "name") js.ParseString(v.name);
                            else if (vk == "type") { std::string dt; js.ParseString(dt); v.type = StringToDataType(dt); }
                            else if (vk == "float") { double d = 0; js.ParseNumber(d); v.floatVal = static_cast<float>(d); }
                            else if (vk == "bool") js.ParseBool(v.boolVal);
                            else if (vk == "str") js.ParseString(v.strVal);
                            else if (vk == "vec3") {
                                if (js.Consume('[')) {
                                    for (int k = 0; k < 3; ++k) {
                                        double d = 0; js.ParseNumber(d); v.vec3Val[k] = static_cast<float>(d);
                                        js.Consume(',');
                                    }
                                    js.Consume(']');
                                }
                            } else js.SkipValue();
                            js.Consume(',');
                        }
                        js.Consume('}');
                        if (!v.name.empty()) loadedVars.push_back(std::move(v));
                        js.Consume(',');
                    }
                    js.Consume(']');
                }
            } else if (key == "nodes") {
                if (js.Consume('[')) {
                    while (js.Peek() != ']' && js.Peek() != '\0') {
                        if (!js.Consume('{')) break;
                        EditorNode n{};
                        while (js.Peek() != '}' && js.Peek() != '\0') {
                            std::string nk;
                            if (!js.ParseString(nk)) break;
                            js.Consume(':');
                            if (nk == "id") { double d = 0; js.ParseNumber(d); n.id = static_cast<uint32_t>(d); }
                            else if (nk == "typeId") js.ParseString(n.typeId);
                            else if (nk == "title") js.ParseString(n.title);
                            else if (nk == "category") js.ParseString(n.category);
                            else if (nk == "headerKind") { double d = 3; js.ParseNumber(d); n.headerKind = static_cast<int>(d); }
                            else if (nk == "pos") {
                                if (js.Consume('[')) {
                                    double x = 0, y = 0; js.ParseNumber(x); js.Consume(','); js.ParseNumber(y);
                                    n.position = { static_cast<float>(x), static_cast<float>(y) };
                                    js.Consume(']');
                                }
                            } else if (nk == "inputs") {
                                parsePinList(PinType::INPUT, n.inputs);
                            } else if (nk == "outputs") {
                                parsePinList(PinType::OUTPUT, n.outputs);
                            } else {
                                js.SkipValue();
                            }
                            js.Consume(',');
                        }
                        js.Consume('}');
                        loadedNodes.push_back(std::move(n));
                        js.Consume(',');
                    }
                    js.Consume(']');
                }
            } else if (key == "wires") {
                if (js.Consume('[')) {
                    while (js.Peek() != ']' && js.Peek() != '\0') {
                        if (!js.Consume('{')) break;
                        NodeWire w{};
                        while (js.Peek() != '}' && js.Peek() != '\0') {
                            std::string wk;
                            if (!js.ParseString(wk)) break;
                            js.Consume(':');
                            if (wk == "out") { double d = 0; js.ParseNumber(d); w.outputPinId = static_cast<uint32_t>(d); }
                            else if (wk == "in") { double d = 0; js.ParseNumber(d); w.inputPinId = static_cast<uint32_t>(d); }
                            else js.SkipValue();
                            js.Consume(',');
                        }
                        js.Consume('}');
                        if (w.outputPinId != 0 && w.inputPinId != 0) loadedWires.push_back(w);
                        js.Consume(',');
                    }
                    js.Consume(']');
                }
            } else {
                js.SkipValue();
            }
            js.Consume(',');
        }

        Clear();
        _graphName = loadedName;
        _zoom      = loadedZoom;
        _scrolling = loadedScroll;
        if (!loadedVars.empty()) _variables = std::move(loadedVars);
        _nodes = std::move(loadedNodes);
        _wires = std::move(loadedWires);

        uint32_t maxNodeId = 0;
        uint32_t maxPinId  = 99;
        for (const auto& n : _nodes) {
            maxNodeId = std::max(maxNodeId, n.id);
            for (const auto& p : n.inputs)  maxPinId = std::max(maxPinId, p.id);
            for (const auto& p : n.outputs) maxPinId = std::max(maxPinId, p.id);
        }
        _nodeIdCounter = maxNodeId + 1;
        _pinIdCounter  = maxPinId + 1;
        RefreshPinConnectionFlags();
        CompileAndValidate();
        return true;
    }

    void NodeCanvas::RenderMockCanvas() const {
        std::cout << "\n[NODE CANVAS] Rendering " << _nodes.size() << " Nodes and " << _wires.size() << " Wires\n";
        for (const auto& node : _nodes) {
            std::cout << "  [NODE] " << node.title << " @(" << node.position.x << ", " << node.position.y << ")\n";
            for (const auto& pin : node.inputs) {
                std::cout << "     <- (IN:" << DataTypeToString(pin.dataType) << ") " << pin.name << " [ID:" << pin.id << "]\n";
            }
            for (const auto& pin : node.outputs) {
                std::cout << "     -> (OUT:" << DataTypeToString(pin.dataType) << ") " << pin.name << " [ID:" << pin.id << "]\n";
            }
        }
        for (const auto& wire : _wires) {
            std::cout << "  [WIRE] (ID:" << wire.outputPinId << ") ======> (ID:" << wire.inputPinId << ")\n";
        }
    }

#if 0 // [OLD CODE - Upgraded in Fase UI-4 NodeGraphPanel.cpp]
    void NodeCanvas::RenderImGui() {
        namespace Theme = Cogent::Editor::Theme;
        namespace C = Theme::Colors;

        auto getPinColor = [](DataType dt) -> ImVec4 {
            switch (dt) {
                case DataType::EXEC:    return C::WireExec;
                case DataType::FLOAT:   return C::WireFloat;
                case DataType::VECTOR3: return C::WireVec3;
                case DataType::BOOL:    return C::WireBool;
                case DataType::STRING:  return C::WireString;
                case DataType::OBJECT:
                default:                return C::WireData;
            }
        };

        auto getHeaderTint = [](const EditorNode& node) -> ImVec4 {
            switch (node.headerKind) {
                case 0: return C::NodeEventHdr;                         // Event (Crimson/Gold tint)
                case 1: return C::NodeFlowHdr;                          // Flow Control (Slate Blue)
                case 2: return ImVec4(0.10f, 0.22f, 0.16f, 1.0f);       // Math (Emerald tint)
                case 4: return ImVec4(0.10f, 0.20f, 0.27f, 1.0f);       // Physics Jolt (Cyan tint)
                case 5: return ImVec4(0.22f, 0.14f, 0.25f, 1.0f);       // Variable (Violet tint)
                default: return C::NodeActionHdr;                       // Action / Transform
            }
        };

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
        if (!ImGui::Begin("PlayerController.bp", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            return;
        }

        // --- BLUEPRINT TOP HEADER BAR (Compile | Save .bp | Load .bp | New | + Node | Zoom) ---
        const float topBarH = 38.0f;
        float totalW = ImGui::GetContentRegionAvail().x;
        float totalH = ImGui::GetContentRegionAvail().y;

        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
        ImGui::BeginChild("##BPTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar);
        {
            ImDrawList* tdl = ImGui::GetWindowDrawList();
            ImVec2 tMin = ImGui::GetWindowPos();
            ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
            tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

            ImGui::SetCursorPos(ImVec2(14.0f, 9.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldPrimary, "BP STUDIO v2");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(0.0f, 10.0f);

            // Editable Graph Name inline
            char nameBuf[96] = {};
            std::strncpy(nameBuf, _graphName.c_str(), sizeof(nameBuf) - 1);
            ImGui::SetCursorPosY(6.0f);
            ImGui::PushItemWidth(168.0f);
            if (ImGui::InputText("##BPGraphName", nameBuf, sizeof(nameBuf))) {
                _graphName = nameBuf;
            }
            ImGui::PopItemWidth();

            ImGui::SameLine(0.0f, 10.0f);
            ImGui::SetCursorPosY(9.0f);
            ImGui::TextColored(_lastCompiledOk ? C::TextMuted : ImVec4(0.95f, 0.42f, 0.42f, 1.0f),
                "%zuN %zuW | %.0f%% | %s",
                _nodes.size(), _wires.size(), _zoom * 100.0f,
                _lastCompiledOk ? "OK" : "ERR");

            float rightBlockW = 528.0f;
            float rightStart = std::max(ImGui::GetCursorPosX() + 10.0f, totalW - rightBlockW);
            ImGui::SetCursorPos(ImVec2(rightStart, 6.0f));

            if (Theme::GoldOutlineButton("Compile", ImVec2(68.0f, 25.0f), _lastCompiledOk)) {
                std::string msg;
                bool ok = CompileAndValidate(&msg);
                if (onNotify) onNotify(ok ? "Blueprint Compiled" : "Blueprint Error", _graphName + " — " + msg, ok ? 0 : 2);
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::GoldOutlineButton("-> Luau", ImVec2(68.0f, 25.0f), false)) {
                if (onInspectLuau) onInspectLuau();
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Transpile this Blueprint graph into Luau code & inspect in Script Editor");
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::GoldCTAButton("Save .bp", ImVec2(70.0f, 25.0f))) {
                std::string path = GetDefaultFilePath();
                bool ok = SaveToFile(path);
                if (onNotify) onNotify(ok ? "Blueprint Saved" : "Save Failed", path, ok ? 0 : 2);
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::SecondaryButton("Load .bp", ImVec2(72.0f, 25.0f))) {
                ImGui::OpenPopup("##BPLoadPopup");
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::SecondaryButton("New", ImVec2(48.0f, 25.0f))) {
                Clear();
                _graphName = "NewGraph.bp";
                CreateNodeFromRegistry("event.begin_play", { 80.0f, 120.0f });
                CreateNodeFromRegistry("debug.print", { 340.0f, 120.0f });
                if (_nodes.size() >= 2 && !_nodes[0].outputs.empty() && !_nodes[1].inputs.empty()) {
                    ConnectPins(_nodes[0].outputs[0].id, _nodes[1].inputs[0].id);
                }
                if (onNotify) onNotify("New Blueprint", "Created clean graph with Event BeginPlay", 0);
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::GoldOutlineButton("+ Node", ImVec2(64.0f, 25.0f), false)) {
                _contextSpawnWorldPos = {
                    (240.0f - _scrolling.x) / _zoom,
                    (160.0f - _scrolling.y) / _zoom
                };
                _contextAutoConnectPinId = 0;
                _contextSearch[0] = '\0';
                _openContextMenu = true;
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (Theme::SecondaryButton("100%", ImVec2(48.0f, 25.0f))) {
                _zoom = 1.0f;
                _scrolling = { 0.0f, 0.0f };
            }

            // Load .bp file picker popup (scans Blueprints/ directory)
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
            if (ImGui::BeginPopup("##BPLoadPopup")) {
                ImGui::TextColored(C::GoldPrimary, "LOAD BLUEPRINT (.bp)");
                ImGui::Separator();
                bool anyFound = false;
                try {
                    if (fs::exists("Blueprints") && fs::is_directory("Blueprints")) {
                        for (const auto& e : fs::directory_iterator("Blueprints")) {
                            if (e.is_regular_file() && e.path().extension() == ".bp") {
                                anyFound = true;
                                std::string fname = e.path().filename().string();
                                if (ImGui::MenuItem(fname.c_str())) {
                                    bool ok = LoadFromFile(e.path().string());
                                    if (onNotify) onNotify(ok ? "Blueprint Loaded" : "Load Failed", fname, ok ? 0 : 2);
                                }
                            }
                        }
                    }
                } catch (...) {}
                if (!anyFound) {
                    ImGui::TextColored(C::TextMuted, "(No .bp files in Blueprints/ yet — click Save .bp)");
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const float bodyH = std::max(80.0f, totalH - topBarH);
        const float leftPanelW = (totalW > 760.0f) ? 216.0f : 0.0f;
        const float rightPanelW = (totalW > 940.0f) ? 236.0f : 0.0f;
        const float canvasW = std::max(100.0f, totalW - leftPanelW - rightPanelW);

        // --- LEFT SIDEBAR: BLUEPRINT EXPLORER & CUSTOM VARIABLES ---
        if (leftPanelW > 0.0f) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
            ImGui::BeginChild("##BPExplorer", ImVec2(leftPanelW, bodyH), true);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Blueprint Explorer");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::PushItemWidth(-1.0f);
                ImGui::InputTextWithHint("##BPSearch", "Filter nodes...", _explorerSearch, sizeof(_explorerSearch));
                ImGui::PopItemWidth();
                ImGui::Separator();

                if (ImGui::CollapsingHeader("Graph Nodes", ImGuiTreeNodeFlags_DefaultOpen)) {
                    std::string q = ToLowerStr(_explorerSearch);
                    for (const auto& node : _nodes) {
                        if (!q.empty() && ToLowerStr(node.title).find(q) == std::string::npos) continue;
                        bool sel = IsNodeSelected(node.id);
                        if (sel) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                        std::string lbl = node.title + "##ExpN" + std::to_string(node.id);
                        if (ImGui::Selectable(lbl.c_str(), sel)) {
                            if (ImGui::GetIO().KeyShift) ToggleNodeSelection(node.id);
                            else SelectSingleNode(node.id);
                        }
                        if (sel) ImGui::PopStyleColor();
                    }
                }

                ImGui::Dummy(ImVec2(0, 6));
                if (ImGui::CollapsingHeader("Variables", ImGuiTreeNodeFlags_DefaultOpen)) {
                    for (size_t vi = 0; vi < _variables.size(); ++vi) {
                        auto& v = _variables[vi];
                        ImGui::PushID(static_cast<int>(vi));
                        ImGui::TextColored(getPinColor(v.type), "o %s", v.name.c_str());
                        ImGui::SameLine(leftPanelW - 92.0f);
                        if (ImGui::SmallButton("Get")) {
                            auto* n = CreateNodeFromRegistry("var.get", { (180.0f - _scrolling.x) / _zoom, (140.0f - _scrolling.y) / _zoom });
                            if (n && !n->inputs.empty()) {
                                n->inputs[0].defaultString = v.name;
                                n->title = "Get " + v.name;
                            }
                        }
                        ImGui::SameLine(0.0f, 3.0f);
                        if (ImGui::SmallButton("Set")) {
                            auto* n = CreateNodeFromRegistry("var.set", { (220.0f - _scrolling.x) / _zoom, (180.0f - _scrolling.y) / _zoom });
                            if (n && n->inputs.size() >= 2) {
                                n->inputs[1].defaultString = v.name;
                                n->title = "Set " + v.name;
                            }
                        }
                        ImGui::SameLine(0.0f, 3.0f);
                        if (ImGui::SmallButton("x")) {
                            _variables.erase(_variables.begin() + static_cast<ptrdiff_t>(vi));
                            ImGui::PopID();
                            break;
                        }
                        ImGui::PopID();
                    }

                    ImGui::Dummy(ImVec2(0, 4));
                    ImGui::PushItemWidth(-1.0f);
                    ImGui::InputTextWithHint("##NewVarName", "New variable...", _newVarName, sizeof(_newVarName));
                    const char* vTypes[] = { "Float", "Vector3", "Bool", "String" };
                    ImGui::Combo("##NewVarType", &_newVarTypeIdx, vTypes, IM_ARRAYSIZE(vTypes));
                    ImGui::PopItemWidth();
                    if (Theme::GoldOutlineButton("+ Add Variable", ImVec2(-1.0f, 24.0f), false)) {
                        std::string vn(_newVarName);
                        if (!vn.empty()) {
                            BlueprintVariable nv{};
                            nv.name = vn;
                            if (_newVarTypeIdx == 0) nv.type = DataType::FLOAT;
                            else if (_newVarTypeIdx == 1) nv.type = DataType::VECTOR3;
                            else if (_newVarTypeIdx == 2) nv.type = DataType::BOOL;
                            else nv.type = DataType::STRING;
                            _variables.push_back(nv);
                        }
                    }
                }

                ImGui::Dummy(ImVec2(0, 6));
                if (ImGui::CollapsingHeader("Quick Add Palette")) {
                    const auto& cats = BlueprintRegistry::GetCategories();
                    for (const auto& cat : cats) {
                        if (ImGui::TreeNode(cat.c_str())) {
                            for (const auto& tpl : BlueprintRegistry::GetAllTemplates()) {
                                if (tpl.category != cat) continue;
                                if (ImGui::Selectable(tpl.title.c_str())) {
                                    float sx = (220.0f - _scrolling.x) / _zoom + static_cast<float>(_nodes.size() % 4) * 32.0f;
                                    float sy = (140.0f - _scrolling.y) / _zoom + static_cast<float>(_nodes.size() % 4) * 28.0f;
                                    CreateNodeFromRegistry(tpl.typeId, { sx, sy });
                                }
                            }
                            ImGui::TreePop();
                        }
                    }
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 0.0f);
        }

        // --- CENTER: INTERACTIVE OBSIDIAN DOT-GRID NODE CANVAS ---
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::BeginChild("##BPCanvasArea", ImVec2(canvasW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImDrawList* draw_list = ImGui::GetWindowDrawList();
            ImVec2 canvas_p0 = ImGui::GetCursorScreenPos();
            ImVec2 canvas_sz = ImGui::GetContentRegionAvail();
            if (canvas_sz.x < 50.0f) canvas_sz.x = 50.0f;
            if (canvas_sz.y < 50.0f) canvas_sz.y = 50.0f;
            ImVec2 canvas_p1(canvas_p0.x + canvas_sz.x, canvas_p0.y + canvas_sz.y);

            ImGuiIO& io = ImGui::GetIO();
            bool canvasHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
            bool canvasFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);

            auto worldToScreen = [&](Vec2 w) -> ImVec2 {
                return ImVec2(canvas_p0.x + _scrolling.x + w.x * _zoom, canvas_p0.y + _scrolling.y + w.y * _zoom);
            };
            auto screenToWorld = [&](ImVec2 s) -> Vec2 {
                return { (s.x - canvas_p0.x - _scrolling.x) / _zoom, (s.y - canvas_p0.y - _scrolling.y) / _zoom };
            };

            draw_list->PushClipRect(canvas_p0, canvas_p1, true);

            // Obsidian Canvas Background (#0B0C0E)
            draw_list->AddRectFilled(canvas_p0, canvas_p1, C::ToU32(C::BgCanvas));

            // Zoom-aware Dot-Grid (#1F2329)
            const float DOT_STEP = std::max(10.0f, 22.0f * _zoom);
            float startX = fmodf(_scrolling.x, DOT_STEP);
            if (startX < 0.0f) startX += DOT_STEP;
            float startY = fmodf(_scrolling.y, DOT_STEP);
            if (startY < 0.0f) startY += DOT_STEP;
            ImU32 dotCol = C::ToU32(C::GridDot);
            for (float x = startX; x < canvas_sz.x; x += DOT_STEP) {
                for (float y = startY; y < canvas_sz.y; y += DOT_STEP) {
                    draw_list->AddRectFilled(
                        ImVec2(canvas_p0.x + x, canvas_p0.y + y),
                        ImVec2(canvas_p0.x + x + 1.5f, canvas_p0.y + y + 1.5f),
                        dotCol
                    );
                }
            }

            // Subtle watermark + usage hint bottom-right
            if (Theme::GetFonts().display) {
                const char* wm = "BLUEPRINT";
                ImVec2 wmSz = Theme::GetFonts().display->CalcTextSizeA(26.0f, FLT_MAX, 0.0f, wm);
                draw_list->AddText(Theme::GetFonts().display, 26.0f,
                    ImVec2(canvas_p1.x - wmSz.x - 20.0f, canvas_p1.y - wmSz.y - 26.0f),
                    IM_COL32(255, 255, 255, 20), wm);
            }
            draw_list->AddText(ImVec2(canvas_p0.x + 12.0f, canvas_p1.y - 20.0f), C::ToU32(C::TextMuted),
                "RMB Click: Add Node  |  Drag Pin: Wire  |  Alt+Click Pin: Sever  |  Wheel: Zoom  |  Del: Delete  |  Ctrl+D: Duplicate");

            // Smooth Mouse Wheel Zoom centered around cursor (0.4x .. 2.0x)
            if (canvasHovered && !ImGui::IsPopupOpen("##BPNodeSearchPalette") && std::abs(io.MouseWheel) > 0.001f) {
                Vec2 worldBefore = screenToWorld(io.MousePos);
                float zoomFactor = (io.MouseWheel > 0.0f) ? 1.10f : 0.909f;
                _zoom = std::clamp(_zoom * zoomFactor, 0.4f, 2.0f);
                ImVec2 screenAfter = worldToScreen(worldBefore);
                _scrolling.x += (io.MousePos.x - screenAfter.x);
                _scrolling.y += (io.MousePos.y - screenAfter.y);
            }

            // Pan Canvas via Middle-Mouse or Right-Mouse Drag (discriminate RMB short-click to open Add Node palette!)
            if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                _rmbPressPos = { io.MousePos.x, io.MousePos.y };
                _rmbWasDragged = false;
            }
            if (canvasHovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                _scrolling.x += io.MouseDelta.x;
                _scrolling.y += io.MouseDelta.y;
            }
            if (ImGui::IsMouseDown(ImGuiMouseButton_Right) && canvasHovered) {
                float dx = io.MousePos.x - _rmbPressPos.x;
                float dy = io.MousePos.y - _rmbPressPos.y;
                if (dx * dx + dy * dy > 25.0f) {
                    _rmbWasDragged = true;
                    _scrolling.x += io.MouseDelta.x;
                    _scrolling.y += io.MouseDelta.y;
                }
            }
            if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !_rmbWasDragged && !_isDraggingWire) {
                _contextSpawnWorldPos = screenToWorld(io.MousePos);
                _contextAutoConnectPinId = 0;
                _contextSearch[0] = '\0';
                _openContextMenu = true;
            }

            // Pre-compute node layout & pin world coordinates
            const float baseNodeW  = 218.0f;
            const float baseHdrH   = 28.0f;
            const float basePinStp = 26.0f;

            auto getNodeSizeWorld = [&](const EditorNode& node) -> Vec2 {
                size_t rows = std::max<size_t>(1, std::max(node.inputs.size(), node.outputs.size()));
                return { baseNodeW, baseHdrH + 14.0f + static_cast<float>(rows) * basePinStp };
            };

            for (auto& node : _nodes) {
                for (size_t i = 0; i < node.inputs.size(); ++i) {
                    node.inputs[i].canvasPosition = { node.position.x + 12.0f, node.position.y + baseHdrH + 16.0f + static_cast<float>(i) * basePinStp };
                }
                for (size_t i = 0; i < node.outputs.size(); ++i) {
                    node.outputs[i].canvasPosition = { node.position.x + baseNodeW - 12.0f, node.position.y + baseHdrH + 16.0f + static_cast<float>(i) * basePinStp };
                }
            }

            // 1. Draw Wires + Click-to-Select Bezier Hit Test
            int hoveredWireIdx = -1;
            float bestWireDist = 9.0f;
            for (size_t wi = 0; wi < _wires.size(); ++wi) {
                const auto& wire = _wires[wi];
                NodePin* outPin = FindPin(wire.outputPinId);
                NodePin* inPin  = FindPin(wire.inputPinId);
                if (!outPin || !inPin) continue;

                ImVec2 p1 = worldToScreen(outPin->canvasPosition);
                ImVec2 p2 = worldToScreen(inPin->canvasPosition);
                float dist = std::max(44.0f * _zoom, std::abs(p2.x - p1.x) * 0.48f);
                ImVec2 cp1(p1.x + dist, p1.y);
                ImVec2 cp2(p2.x - dist, p2.y);

                if (canvasHovered && !_isDraggingWire) {
                    float d = DistPointToCubicBezier(io.MousePos, p1, cp1, cp2, p2);
                    if (d < bestWireDist) {
                        bestWireDist = d;
                        hoveredWireIdx = static_cast<int>(wi);
                    }
                }

                bool isSelWire = (_selectedWireIndex == static_cast<int>(wi));
                bool isExec = (outPin->dataType == DataType::EXEC);
                ImVec4 wCol = getPinColor(outPin->dataType);
                if (isSelWire) {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::GoldHover), 5.0f * _zoom);
                } else if (isExec) {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::GoldGlow), 5.5f * _zoom);
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::WireExec), 2.3f * _zoom);
                } else {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(wCol), 1.9f * _zoom);
                }
            }

            // 2. Draw Blueprint Nodes + Pin Hit Targets + Inline Input Editors
            uint32_t hoveredPinId = 0;
            uint32_t hoveredPinNodeId = 0;
            PinType  hoveredPinType = PinType::INPUT;
            DataType hoveredPinData = DataType::EXEC;
            bool anyNodeOrPinInteracted = false;

            const float pinHitRadius = std::max(7.0f, 9.0f * _zoom);

            for (auto& node : _nodes) {
                Vec2 szW = getNodeSizeWorld(node);
                ImVec2 nMin = worldToScreen(node.position);
                ImVec2 nMax = worldToScreen({ node.position.x + szW.x, node.position.y + szW.y });
                float hdrPx = baseHdrH * _zoom;
                bool selected = IsNodeSelected(node.id);

                // Drop Shadow
                draw_list->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f), IM_COL32(0, 0, 0, 125), 6.0f * _zoom);

                // Node Body (#16181D)
                draw_list->AddRectFilled(nMin, nMax, C::ToU32(C::ModalBg), 6.0f * _zoom);

                // Category-tinted Header Strip
                ImVec4 hdrTint = getHeaderTint(node);
                draw_list->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + hdrPx), C::ToU32(hdrTint), 6.0f * _zoom, ImDrawFlags_RoundCornersTop);
                draw_list->AddLine(ImVec2(nMin.x + 1.0f, nMin.y + hdrPx), ImVec2(nMax.x - 1.0f, nMin.y + hdrPx), C::ToU32(C::BorderDefault), 1.0f);

                // Hairline Gold Accent Strip on top of node header
                Theme::DrawHairlineGoldTop(draw_list, nMin, nMax, selected ? 1.8f : 1.0f);

                // Node Border (#D4AF37 when selected, #2A2E35 default)
                if (selected) {
                    draw_list->AddRect(ImVec2(nMin.x - 1.5f, nMin.y - 1.5f), ImVec2(nMax.x + 1.5f, nMax.y + 1.5f), C::ToU32(C::GoldGlow), 7.0f * _zoom, 0, 2.5f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::GoldPrimary), 6.0f * _zoom, 0, 1.5f);
                } else {
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::BorderDefault), 6.0f * _zoom, 0, 1.0f);
                }

                // Header Title
                float titleFontSz = std::clamp(13.5f * _zoom, 8.0f, 22.0f);
                ImFont* hdrFont = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
                draw_list->AddText(hdrFont, titleFontSz, ImVec2(nMin.x + 10.0f * _zoom, nMin.y + 6.0f * _zoom), C::ToU32(C::TextPrimary), node.title.c_str());

                // Helper to draw & test a pin
                auto drawAndTestPin = [&](NodePin& pin, bool isInput) {
                    ImVec2 pPos = worldToScreen(pin.canvasPosition);
                    float dx = io.MousePos.x - pPos.x;
                    float dy = io.MousePos.y - pPos.y;
                    bool pinHov = canvasHovered && (dx * dx + dy * dy <= pinHitRadius * pinHitRadius);
                    if (pinHov) {
                        hoveredPinId     = pin.id;
                        hoveredPinNodeId = node.id;
                        hoveredPinType   = pin.type;
                        hoveredPinData   = pin.dataType;
                        anyNodeOrPinInteracted = true;
                    }

                    bool isCompatibleTarget = _isDraggingWire
                        && (node.id != _dragStartNodeId)
                        && (pin.type != _dragStartPinType)
                        && (pin.dataType == _dragStartDataType);

                    ImVec4 baseCol = getPinColor(pin.dataType);
                    if (_isDraggingWire && !isCompatibleTarget && pin.id != _dragStartPinId) {
                        baseCol.w *= 0.28f; // Dim incompatible pins while dragging wire
                    }
                    ImU32 col = C::ToU32(baseCol);

                    if (isCompatibleTarget) {
                        draw_list->AddCircle(pPos, 8.0f * _zoom, C::ToU32(C::GoldPrimary), 16, 1.6f);
                    }
                    if (pinHov) {
                        draw_list->AddCircleFilled(pPos, 7.5f * _zoom, C::ToU32(C::GoldSubtle), 16);
                    }

                    if (pin.dataType == DataType::EXEC) {
                        float r = 4.6f * _zoom;
                        ImVec2 tri[3] = {
                            ImVec2(pPos.x - r, pPos.y - r * 1.1f),
                            ImVec2(pPos.x + r * 1.15f, pPos.y),
                            ImVec2(pPos.x - r, pPos.y + r * 1.1f)
                        };
                        if (pin.isConnected || pinHov) draw_list->AddTriangleFilled(tri[0], tri[1], tri[2], col);
                        else draw_list->AddTriangle(tri[0], tri[1], tri[2], col, 1.5f);
                    } else {
                        float r = 4.3f * _zoom;
                        if (pin.isConnected || pinHov) draw_list->AddCircleFilled(pPos, r, col, 16);
                        else draw_list->AddCircle(pPos, r, col, 16, 1.5f);
                    }

                    float pinFontSz = std::clamp(12.0f * _zoom, 7.5f, 19.0f);
                    ImFont* pf = ImGui::GetFont();
                    if (isInput) {
                        draw_list->AddText(pf, pinFontSz, ImVec2(pPos.x + 10.0f * _zoom, pPos.y - 6.5f * _zoom), C::ToU32(C::TextSecondary), pin.name.c_str());
                    } else {
                        ImVec2 tSz = pf->CalcTextSizeA(pinFontSz, FLT_MAX, 0.0f, pin.name.c_str());
                        draw_list->AddText(pf, pinFontSz, ImVec2(pPos.x - tSz.x - 10.0f * _zoom, pPos.y - 6.5f * _zoom), C::ToU32(C::TextSecondary), pin.name.c_str());
                    }

                    // Pin Mouse Actions: Alt+Click = disconnect; LMB Click = start wire drag
                    if (pinHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        if (io.KeyAlt) {
                            DisconnectPin(pin.id);
                        } else {
                            _isDraggingWire     = true;
                            _dragStartPinId     = pin.id;
                            _dragStartNodeId    = node.id;
                            _dragStartPinType   = pin.type;
                            _dragStartDataType  = pin.dataType;
                        }
                    }
                };

                for (auto& pin : node.inputs)  drawAndTestPin(pin, true);
                for (auto& pin : node.outputs) drawAndTestPin(pin, false);

                // Compact Inline Value Editors for unconnected input data pins (when zoom >= 0.72)
                if (_zoom >= 0.72f) {
                    for (auto& pin : node.inputs) {
                        if (pin.isConnected || pin.dataType == DataType::EXEC || pin.dataType == DataType::OBJECT) continue;
                        ImVec2 pPos = worldToScreen(pin.canvasPosition);
                        float inlineX = pPos.x + 76.0f * _zoom;
                        float inlineW = std::max(40.0f, (nMax.x - 18.0f * _zoom) - inlineX);
                        if (inlineW < 42.0f) continue;

                        ImGui::PushID(static_cast<int>(pin.id));
                        ImGui::SetCursorScreenPos(ImVec2(inlineX, pPos.y - 9.0f * _zoom));
                        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(3.0f, 1.5f));
                        ImGui::PushItemWidth(inlineW);
                        if (pin.dataType == DataType::FLOAT) {
                            ImGui::DragFloat("##InF", &pin.defaultFloat, 0.1f, -9999.0f, 9999.0f, "%.2f");
                            if (ImGui::IsItemActive() || ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                        } else if (pin.dataType == DataType::BOOL) {
                            ImGui::Checkbox("##InB", &pin.defaultBool);
                            if (ImGui::IsItemActive() || ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                        } else if (pin.dataType == DataType::STRING) {
                            char sbuf[96] = {};
                            std::strncpy(sbuf, pin.defaultString.c_str(), sizeof(sbuf) - 1);
                            if (ImGui::InputText("##InS", sbuf, sizeof(sbuf))) pin.defaultString = sbuf;
                            if (ImGui::IsItemActive() || ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                        } else if (pin.dataType == DataType::VECTOR3) {
                            ImGui::DragFloat3("##InV", pin.defaultVec3, 0.1f, -999.0f, 999.0f, "%.1f");
                            if (ImGui::IsItemActive() || ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                        }
                        ImGui::PopItemWidth();
                        ImGui::PopStyleVar();
                        ImGui::PopID();
                    }
                }

                // Node Header / Body Dragging (exclude pin strips so pin clicks always take priority!)
                ImGui::PushID(static_cast<int>(node.id));
                ImGui::SetCursorScreenPos(nMin);
                ImGui::InvisibleButton("##NodeHdrHit", ImVec2(nMax.x - nMin.x, hdrPx));
                bool hdrClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                bool hdrActive  = ImGui::IsItemActive();
                if (ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;

                // Body hit area (inset horizontally by 16px so pin circles aren't blocked)
                float insetX = 18.0f * _zoom;
                bool bodyClicked = false;
                bool bodyActive  = false;
                if ((nMax.x - nMin.x) > insetX * 2.5f && (nMax.y - nMin.y) > hdrPx + 4.0f) {
                    ImGui::SetCursorScreenPos(ImVec2(nMin.x + insetX, nMin.y + hdrPx));
                    ImGui::InvisibleButton("##NodeBodyHit", ImVec2((nMax.x - nMin.x) - insetX * 2.0f, (nMax.y - nMin.y) - hdrPx));
                    bodyClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                    bodyActive  = ImGui::IsItemActive();
                    if (ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                }

                if ((hdrClicked || bodyClicked) && !_isDraggingWire) {
                    if (io.KeyShift) {
                        ToggleNodeSelection(node.id);
                    } else if (!IsNodeSelected(node.id)) {
                        SelectSingleNode(node.id);
                    } else {
                        _selectedNodeId = node.id;
                    }
                }
                if ((hdrActive || bodyActive) && !_isDraggingWire && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
                    float dx = io.MouseDelta.x / _zoom;
                    float dy = io.MouseDelta.y / _zoom;
                    for (uint32_t sid : _selectedNodeIds) {
                        if (EditorNode* sn = FindNode(sid)) {
                            sn->position.x += dx;
                            sn->position.y += dy;
                        }
                    }
                }
                ImGui::PopID();
            }

            // 3. Live Dragging Bezier Wire Preview & Drop Connection
            if (_isDraggingWire) {
                NodePin* startPin = FindPin(_dragStartPinId);
                if (startPin) {
                    ImVec2 pStart = worldToScreen(startPin->canvasPosition);
                    ImVec2 pEnd   = io.MousePos;
                    ImVec2 a = (_dragStartPinType == PinType::OUTPUT) ? pStart : pEnd;
                    ImVec2 b = (_dragStartPinType == PinType::OUTPUT) ? pEnd   : pStart;
                    float dist = std::max(44.0f * _zoom, std::abs(b.x - a.x) * 0.48f);
                    ImVec2 cp1(a.x + dist, a.y);
                    ImVec2 cp2(b.x - dist, b.y);

                    ImVec4 col = getPinColor(_dragStartDataType);
                    draw_list->AddBezierCubic(a, cp1, cp2, b, C::ToU32(C::GoldGlow), 5.0f * _zoom);
                    draw_list->AddBezierCubic(a, cp1, cp2, b, C::ToU32(col), 2.4f * _zoom);
                }

                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    if (hoveredPinId != 0 && hoveredPinNodeId != _dragStartNodeId && hoveredPinType != _dragStartPinType && hoveredPinData == _dragStartDataType) {
                        uint32_t outId = (_dragStartPinType == PinType::OUTPUT) ? _dragStartPinId : hoveredPinId;
                        uint32_t inId  = (_dragStartPinType == PinType::INPUT)  ? _dragStartPinId : hoveredPinId;
                        ConnectPins(outId, inId);
                    } else if (hoveredPinId == 0 && canvasHovered) {
                        // Dropped wire on empty canvas -> open Context Search Palette with auto-connect!
                        _contextSpawnWorldPos       = screenToWorld(io.MousePos);
                        _contextAutoConnectPinId    = _dragStartPinId;
                        _contextAutoConnectPinType  = _dragStartPinType;
                        _contextAutoConnectDataType = _dragStartDataType;
                        _contextSearch[0] = '\0';
                        _openContextMenu = true;
                    }
                    _isDraggingWire = false;
                }
            }

            // 4. Empty Canvas LMB Click (Select Wire / Clear Selection) & Marquee Box Select
            if (canvasHovered && !_isDraggingWire && !anyNodeOrPinInteracted && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (hoveredWireIdx >= 0) {
                    _selectedWireIndex = hoveredWireIdx;
                    _selectedNodeId = 0;
                    _selectedNodeIds.clear();
                } else {
                    _selectedWireIndex = -1;
                    if (!io.KeyShift) {
                        _selectedNodeId = 0;
                        _selectedNodeIds.clear();
                    }
                    _marqueeActive = true;
                    _marqueeStartScreen = { io.MousePos.x, io.MousePos.y };
                    _marqueeEndScreen   = _marqueeStartScreen;
                }
            }

            if (_marqueeActive) {
                _marqueeEndScreen = { io.MousePos.x, io.MousePos.y };
                ImVec2 rMin(std::min(_marqueeStartScreen.x, _marqueeEndScreen.x), std::min(_marqueeStartScreen.y, _marqueeEndScreen.y));
                ImVec2 rMax(std::max(_marqueeStartScreen.x, _marqueeEndScreen.x), std::max(_marqueeStartScreen.y, _marqueeEndScreen.y));
                draw_list->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 2.0f);
                draw_list->AddRect(rMin, rMax, C::ToU32(C::GoldPrimary), 2.0f, 0, 1.4f);

                if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                    _marqueeActive = false;
                    if ((rMax.x - rMin.x) > 4.0f || (rMax.y - rMin.y) > 4.0f) {
                        for (const auto& node : _nodes) {
                            Vec2 szW = getNodeSizeWorld(node);
                            ImVec2 nMin = worldToScreen(node.position);
                            ImVec2 nMax = worldToScreen({ node.position.x + szW.x, node.position.y + szW.y });
                            bool overlap = !(nMax.x < rMin.x || nMin.x > rMax.x || nMax.y < rMin.y || nMin.y > rMax.y);
                            if (overlap && !IsNodeSelected(node.id)) {
                                _selectedNodeIds.push_back(node.id);
                                _selectedNodeId = node.id;
                            }
                        }
                    }
                }
            }

            // 5. Keyboard Shortcuts inside Canvas (Delete / Backspace / Ctrl+D)
            if ((canvasHovered || canvasFocused) && !io.WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                    if (_selectedWireIndex >= 0) {
                        DeleteWireAt(static_cast<size_t>(_selectedWireIndex));
                    } else if (!_selectedNodeIds.empty() || _selectedNodeId != 0) {
                        DeleteSelectedNodes();
                    }
                }
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D)) {
                    DuplicateSelectedNodes();
                }
            }

            // 6. Right-Click Context Node Search Palette Popup
            if (_openContextMenu) {
                ImGui::OpenPopup("##BPNodeSearchPalette");
                _openContextMenu = false;
            }
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
            {
                ImVec2 vpWork = ImGui::GetMainViewport()->WorkSize;
                const float popW = 324.0f;
                const float popH = std::clamp(vpWork.y * 0.55f, 300.0f, 376.0f);
                ImGui::SetNextWindowSize(ImVec2(popW, popH), ImGuiCond_Always);
                ImGui::SetNextWindowSizeConstraints(ImVec2(popW, 280.0f), ImVec2(380.0f, std::max(320.0f, vpWork.y * 0.72f)));
            }
            if (ImGui::BeginPopup("##BPNodeSearchPalette", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::GoldPrimary, _contextAutoConnectPinId != 0 ? "ADD & AUTO-CONNECT NODE" : "ADD BLUEPRINT NODE");
                if (Theme::GetFonts().semibold) ImGui::PopFont();

                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::PushItemWidth(-1.0f);
                bool enterPressed = ImGui::InputTextWithHint("##CtxSearch", "Search 42+ nodes (Enter to spawn)...", _contextSearch, sizeof(_contextSearch), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::PopItemWidth();

                std::string q = ToLowerStr(_contextSearch);
                const BlueprintNodeTemplate* firstMatch = nullptr;

                auto spawnAndAutoWire = [&](const BlueprintNodeTemplate& tpl) {
                    EditorNode* created = CreateNodeFromRegistry(tpl.typeId, _contextSpawnWorldPos);
                    if (created && _contextAutoConnectPinId != 0) {
                        if (_contextAutoConnectPinType == PinType::OUTPUT) {
                            for (const auto& ip : created->inputs) {
                                if (ip.dataType == _contextAutoConnectDataType) {
                                    ConnectPins(_contextAutoConnectPinId, ip.id);
                                    break;
                                }
                            }
                        } else {
                            for (const auto& op : created->outputs) {
                                if (op.dataType == _contextAutoConnectDataType) {
                                    ConnectPins(op.id, _contextAutoConnectPinId);
                                    break;
                                }
                            }
                        }
                    }
                    _contextAutoConnectPinId = 0;
                    ImGui::CloseCurrentPopup();
                };

                ImGui::Separator();
                const float bpListH = std::max(180.0f, ImGui::GetWindowHeight() - 88.0f);
                ImGui::BeginChild("##CtxNodeList", ImVec2(0.0f, bpListH), false);
                const auto& cats = BlueprintRegistry::GetCategories();
                for (const auto& cat : cats) {
                    std::vector<const BlueprintNodeTemplate*> catMatches;
                    for (const auto& tpl : BlueprintRegistry::GetAllTemplates()) {
                        if (tpl.category != cat) continue;
                        if (!q.empty() && ToLowerStr(tpl.title).find(q) == std::string::npos && ToLowerStr(tpl.category).find(q) == std::string::npos) continue;
                        catMatches.push_back(&tpl);
                        if (!firstMatch) firstMatch = &tpl;
                    }
                    if (catMatches.empty()) continue;

                    ImGui::TextColored(C::GoldHover, "%s", cat.c_str());
                    for (const auto* tpl : catMatches) {
                        std::string itemLbl = "  " + tpl->title + "##Ctx_" + tpl->typeId;
                        if (ImGui::Selectable(itemLbl.c_str())) {
                            spawnAndAutoWire(*tpl);
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s", tpl->description.c_str());
                        }
                    }
                    ImGui::Dummy(ImVec2(0, 3));
                }
                ImGui::EndChild();

                if (enterPressed && firstMatch) {
                    spawnAndAutoWire(*firstMatch);
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);

            // Prevent ImGui 1.91 IsSetPos assertion on empty canvas frame
            ImGui::SetCursorScreenPos(canvas_p0);
            ImGui::Dummy(ImVec2(1.0f, 1.0f));

            draw_list->PopClipRect();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // --- RIGHT SIDEBAR: DETAILED NODE INSPECTOR & INLINE DEFAULTS ---
        if (rightPanelW > 0.0f) {
            ImGui::SameLine(0.0f, 0.0f);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 10.0f));
            ImGui::BeginChild("##BPInspector", ImVec2(rightPanelW, bodyH), true);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Node Inspector");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0, 6));

                EditorNode* selNode = (_selectedNodeId != 0) ? FindNode(_selectedNodeId) : nullptr;
                if (selNode) {
                    ImGui::TextColored(C::GoldPrimary, "%s", selNode->title.c_str());
                    ImGui::TextColored(C::TextMuted, "ID #%u  |  %s", selNode->id, selNode->typeId.empty() ? "Custom" : selNode->typeId.c_str());
                    ImGui::Dummy(ImVec2(0, 6));

                    char titleBuf[96] = {};
                    std::strncpy(titleBuf, selNode->title.c_str(), sizeof(titleBuf) - 1);
                    ImGui::TextColored(C::TextSecondary, "Title");
                    ImGui::PushItemWidth(-1.0f);
                    if (ImGui::InputText("##NodeTitleEd", titleBuf, sizeof(titleBuf))) selNode->title = titleBuf;

                    ImGui::TextColored(C::TextSecondary, "Position");
                    float pos[2] = { selNode->position.x, selNode->position.y };
                    if (ImGui::DragFloat2("##NodePos", pos, 1.0f, -4000.0f, 4000.0f, "%.0f")) {
                        selNode->position.x = pos[0];
                        selNode->position.y = pos[1];
                    }
                    ImGui::PopItemWidth();

                    ImGui::Dummy(ImVec2(0, 8));
                    ImGui::TextColored(C::GoldHover, "Inputs (%zu)", selNode->inputs.size());
                    for (auto& p : selNode->inputs) {
                        ImGui::PushID(static_cast<int>(p.id));
                        ImGui::TextColored(getPinColor(p.dataType), "> %s (%s)", p.name.c_str(), DataTypeToString(p.dataType).c_str());
                        if (p.isConnected) {
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Sever")) DisconnectPin(p.id);
                        } else if (p.dataType != DataType::EXEC && p.dataType != DataType::OBJECT) {
                            ImGui::PushItemWidth(-1.0f);
                            if (p.dataType == DataType::FLOAT) {
                                ImGui::DragFloat("##DefF", &p.defaultFloat, 0.1f, -9999.0f, 9999.0f, "%.3f");
                            } else if (p.dataType == DataType::VECTOR3) {
                                ImGui::DragFloat3("##DefV", p.defaultVec3, 0.1f, -999.0f, 999.0f, "%.2f");
                            } else if (p.dataType == DataType::BOOL) {
                                ImGui::Checkbox("Value##DefB", &p.defaultBool);
                            } else if (p.dataType == DataType::STRING) {
                                char sb[128] = {};
                                std::strncpy(sb, p.defaultString.c_str(), sizeof(sb) - 1);
                                if (ImGui::InputText("##DefS", sb, sizeof(sb))) p.defaultString = sb;
                            }
                            ImGui::PopItemWidth();
                        }
                        ImGui::PopID();
                    }

                    ImGui::Dummy(ImVec2(0, 6));
                    ImGui::TextColored(C::GoldHover, "Outputs (%zu)", selNode->outputs.size());
                    for (const auto& p : selNode->outputs) {
                        ImGui::PushID(static_cast<int>(p.id));
                        ImGui::TextColored(getPinColor(p.dataType), "< %s (%s)", p.name.c_str(), DataTypeToString(p.dataType).c_str());
                        if (p.isConnected) {
                            ImGui::SameLine();
                            if (ImGui::SmallButton("Sever")) DisconnectPin(p.id);
                        }
                        ImGui::PopID();
                    }

                    ImGui::Dummy(ImVec2(0, 12));
                    if (Theme::SecondaryButton("Duplicate Node (Ctrl+D)", ImVec2(-1.0f, 26.0f))) {
                        DuplicateSelectedNodes();
                    }
                    ImGui::Dummy(ImVec2(0, 4));
                    if (Theme::SecondaryButton("Delete Node (Del)", ImVec2(-1.0f, 26.0f))) {
                        DeleteSelectedNodes();
                    }
                } else if (_selectedWireIndex >= 0 && static_cast<size_t>(_selectedWireIndex) < _wires.size()) {
                    ImGui::TextColored(C::GoldPrimary, "Selected Wire #%d", _selectedWireIndex);
                    ImGui::Dummy(ImVec2(0, 6));
                    if (Theme::SecondaryButton("Delete Wire (Del)", ImVec2(-1.0f, 28.0f))) {
                        DeleteWireAt(static_cast<size_t>(_selectedWireIndex));
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "Right-click canvas to add any of 42+ nodes, or click a node to edit values.");
                    ImGui::Dummy(ImVec2(0, 10));
                    ImGui::TextColored(C::GoldHover, "Compile Status:");
                    ImGui::TextWrapped("%s", _compileStatusMsg.c_str());
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
        }

        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
#endif // [OLD CODE - Upgraded in Fase UI-4 NodeGraphPanel.cpp]

} // namespace Cogent::Editor::UI
