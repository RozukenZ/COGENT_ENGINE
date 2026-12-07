#pragma once
#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <cstdint>

namespace Cogent::Editor::UI {

    struct Vec2 { float x, y; };

    enum class PinType {
        INPUT,
        OUTPUT
    };

    enum class DataType {
        EXEC,
        FLOAT,
        VECTOR3,
        BOOL,
        OBJECT,
        STRING
    };

    struct NodePin {
        uint32_t id = 0;
        std::string name;
        PinType type = PinType::INPUT;
        DataType dataType = DataType::EXEC;
        bool isConnected = false;
        Vec2 canvasPosition = { 0.0f, 0.0f }; // World position of the pin on canvas

        // [PHASE 5] Inline default values for unconnected input pins
        float       defaultFloat = 0.0f;
        float       defaultVec3[3] = { 0.0f, 0.0f, 0.0f };
        bool        defaultBool = false;
        std::string defaultString;
    };

    struct NodeWire {
        uint32_t outputPinId = 0;
        uint32_t inputPinId = 0;
        // [FIX-13] Real runtime execution trace timestamp (seconds); -10.0 = never executed in current Play session
        double   lastExecTime = -10.0;
    };

    struct BlueprintVariable {
        std::string name;
        DataType    type = DataType::FLOAT;
        float       floatVal = 0.0f;
        float       vec3Val[3] = { 0.0f, 0.0f, 0.0f };
        bool        boolVal = false;
        std::string strVal;
    };

    enum class NodeDebugState : int {
        None   = 0,
        Active = 1, // Green #2ECC71 (Running / Active / Success)
        Error  = 2, // Red   #E74C3C (Error / Failed)
        Paused = 3  // Gold  #F1C40F / #D4AF37 (Breakpoint / Paused)
    };

    struct EditorNode {
        uint32_t id = 0;
        std::string typeId;           // e.g. "event.tick", "physics.add_impulse"
        std::string title;
        std::string category;
        int         headerKind = 3;   // Matches NodeHeaderKind (0=Event, 1=Flow, 2=Math, 3=Action, 4=Physics, 5=Variable)
        Vec2 position = { 0.0f, 0.0f }; // Position on infinite canvas
        std::vector<NodePin> inputs;
        std::vector<NodePin> outputs;

        // [FASE UI-4] Live Visual Debugger Metadata (Ref #5)
        bool           hasBreakpoint = false;
        NodeDebugState debugState    = NodeDebugState::None;
        // [FIX-13] Real runtime execution trace (populated ONLY during Play Mode by LuauRuntime/BlueprintRuntime)
        double         lastExecTime  = -10.0;
        bool           runtimeError  = false;
    };

    class NodeCanvas {
    public:
        // Core operations (100% backwards-compatible)
        EditorNode& CreateNode(const std::string& title, Vec2 position);
        EditorNode* CreateNodeFromRegistry(const std::string& typeId, Vec2 position);
        void AddPinToNode(uint32_t nodeId, const std::string& name, PinType type, DataType dataType);
        void Clear();
        void SetGraphName(const std::string& name) { _graphName = name; }
        const std::string& GetGraphName() const { return _graphName; }

        // Graph editing operations (Phase 5)
        bool ConnectPins(uint32_t outPinId, uint32_t inPinId);
        void DisconnectPin(uint32_t pinId);
        void DeleteWireAt(size_t wireIndex);
        void DeleteNode(uint32_t nodeId);
        void DeleteSelectedNodes();
        void DuplicateSelectedNodes();
        bool CompileAndValidate(std::string* outMessage = nullptr);

        // .bp JSON Serialization (Phase 5)
        bool SaveToFile(const std::string& filepath) const;
        bool LoadFromFile(const std::string& filepath);
        std::string GetDefaultFilePath() const;

        // Read-only / mutable accessors for BlueprintRuntime & Inspector
        const std::vector<EditorNode>&        GetNodes() const { return _nodes; }
        const std::vector<NodeWire>&          GetWires() const { return _wires; }
        const std::vector<BlueprintVariable>& GetVariables() const { return _variables; }
        std::vector<BlueprintVariable>&       GetVariablesMutable() { return _variables; }
        bool                                  IsCompiledOk() const { return _lastCompiledOk; }
        const std::string&                    GetCompileStatus() const { return _compileStatusMsg; }

        // Optional UI toast notification callback: (title, detail, kind)
        std::function<void(const std::string&, const std::string&, int)> onNotify;
        // [PHASE 6] Optional callback triggered by "-> Luau" button to inspect/convert graph to Luau Script Editor
        std::function<void()> onInspectLuau;

        // Simulates Canvas UI state
        void RenderMockCanvas() const;

        // Render actual ImGui 2D Interactive Node Graph & Live Visual Debugger (Fase UI-4, Ref #5)
        void RenderImGui();

        // Live Visual Debugger Controls (Fase UI-4 + Fix-13 Play-Mode-Only Execution Trace)
        void SetLiveDebugActive(bool active) { _liveDebugActive = active; }
        bool IsLiveDebugActive() const { return _liveDebugActive; }
        void SetPlayModeState(bool isPlaying, bool isPaused, double nowSec) {
            _traceNowSec = nowSec;
            bool runningNow = isPlaying && !isPaused;
            if (isPlaying && !_wasPlayMode) {
                ClearExecTrace();
                _liveDebugActive = true; // Auto-enable live trace when entering Play Mode
            } else if (!isPlaying && _wasPlayMode) {
                ClearExecTrace();
                _liveDebugActive = false; // Immediately stop & calm all pulses when exiting Play Mode
            }
            _wasPlayMode = isPlaying;
            _playModeRunning = runningNow;
        }
        bool IsPlayModeRunning() const { return _playModeRunning; }
        double GetTraceClock() const { return _traceNowSec; }
        void RecordNodeExecuted(uint32_t nodeId) {
            if (auto* n = FindNode(nodeId)) {
                n->lastExecTime = _traceNowSec;
                n->runtimeError = false;
                ++_traceNodeHits;
            }
        }
        void RecordWireTraversed(uint32_t outPinId, uint32_t inPinId) {
            for (auto& w : _wires) {
                if (w.outputPinId == outPinId && w.inputPinId == inPinId) {
                    w.lastExecTime = _traceNowSec;
                    ++_traceWireHits;
                    return;
                }
            }
        }
        void RecordNodeError(uint32_t nodeId) {
            if (auto* n = FindNode(nodeId)) {
                n->runtimeError = true;
            }
        }
        void ClearExecTrace() {
            for (auto& n : _nodes) {
                n.lastExecTime = -10.0;
                n.runtimeError = false;
            }
            for (auto& w : _wires) {
                w.lastExecTime = -10.0;
            }
            _traceNodeHits = 0;
            _traceWireHits = 0;
        }
        uint64_t GetTraceNodeHits() const { return _traceNodeHits; }
        uint64_t GetTraceWireHits() const { return _traceWireHits; }
        void SetGraphViewMode(int mode) { _graphViewMode = mode; } // 0=Blueprint, 1=Behavior Tree
        int  GetGraphViewMode() const { return _graphViewMode; }
        void SetNodeDebugState(uint32_t nodeId, NodeDebugState st) {
            if (auto* n = FindNode(nodeId)) n->debugState = st;
        }
        void ClearAllDebugStates() {
            for (auto& n : _nodes) n.debugState = NodeDebugState::None;
            ClearExecTrace();
        }

        EditorNode* FindNode(uint32_t id);
        const EditorNode* FindNode(uint32_t id) const;
        NodePin* FindPin(uint32_t id, uint32_t* outOwnerNodeId = nullptr);
        const NodePin* FindPin(uint32_t id, uint32_t* outOwnerNodeId = nullptr) const;

    private:
        std::vector<EditorNode>        _nodes;
        std::vector<NodeWire>          _wires;
        std::vector<BlueprintVariable> _variables = {
            { "MoveSpeed",  DataType::FLOAT,   6.0f, {0,0,0}, false, "" },
            { "JumpPower",  DataType::FLOAT,   8.0f, {0,0,0}, false, "" },
            { "InputAxis",  DataType::VECTOR3, 0.0f, {0,0,0}, false, "" },
            { "IsGrounded", DataType::BOOL,    0.0f, {0,0,0}, true,  "" }
        };
        uint32_t _nodeIdCounter = 1;
        uint32_t _pinIdCounter = 100;

        // Panning, Zooming & Selection State
        Vec2 _scrolling = { 0.0f, 0.0f };
        float _zoom = 1.0f; // 0.4x .. 2.0x
        uint32_t _selectedNodeId = 0;
        std::vector<uint32_t> _selectedNodeIds;
        int _selectedWireIndex = -1;

        // Interactive Pin Wiring State
        bool _isDraggingWire = false;
        uint32_t _dragStartPinId = 0;
        uint32_t _dragStartNodeId = 0;
        PinType _dragStartPinType = PinType::OUTPUT;
        DataType _dragStartDataType = DataType::EXEC;

        // Right-click Context Node Search Palette State
        bool _openContextMenu = false;
        Vec2 _contextSpawnWorldPos = { 120.0f, 120.0f };
        uint32_t _contextAutoConnectPinId = 0;
        PinType  _contextAutoConnectPinType = PinType::OUTPUT;
        DataType _contextAutoConnectDataType = DataType::EXEC;
        char _contextSearch[64] = "";
        int  _contextCategoryFilter = 0; // 0 = All

        // Marquee Box Select State
        bool _marqueeActive = false;
        Vec2 _marqueeStartScreen = { 0.0f, 0.0f };
        Vec2 _marqueeEndScreen = { 0.0f, 0.0f };

        // RMB Click vs Drag discrimination
        Vec2 _rmbPressPos = { 0.0f, 0.0f };
        bool _rmbWasDragged = false;

        // Explorer & Variable Creation State
        char _explorerSearch[64] = "";
        char _newVarName[48] = "MyVar";
        int  _newVarTypeIdx = 0; // 0=Float, 1=Vec3, 2=Bool, 3=String

        // Compile & Persistence State
        bool _lastCompiledOk = true;
        std::string _compileStatusMsg = "Ready";
        std::string _graphName = "PlayerController.bp";

        // [FASE UI-4] Live Visual Debugger, Behavior Tree View & Minimap State
        // [OLD CODE] bool _liveDebugActive   = true;
        // [FIX-13] Default OFF in Edit Mode; activates automatically ONLY during Play Mode execution!
        bool _liveDebugActive   = false;
        bool _playModeRunning   = false;
        bool _wasPlayMode       = false;
        double _traceNowSec     = 0.0;
        uint64_t _traceNodeHits = 0;
        uint64_t _traceWireHits = 0;
        int  _graphViewMode     = 0;   // 0 = Blueprint Graph, 1 = Behavior Tree Live Debugger
        bool _showMinimap       = true;
        int  _btInspectedActor  = -1;
        std::string _btSelectedNodeName;
        Vec2 _btScrolling       = { 40.0f, 36.0f };
        float _btZoom           = 1.0f;

        void RefreshPinConnectionFlags();
        bool IsNodeSelected(uint32_t nodeId) const;
        void SelectSingleNode(uint32_t nodeId);
        void ToggleNodeSelection(uint32_t nodeId);
        void AutoInferNodeMeta(EditorNode& node);
    };

} // namespace Cogent::Editor::UI
