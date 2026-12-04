#include "NodeCanvas.hpp"
#include "ThemeTokens.hpp"
#include <iostream>
#include <cmath>
#include <algorithm>
// [OLD BUG] <imgui.h> not on include path for standalone test_editor_ui (already included via ThemeTokens.hpp):
// #include <imgui.h>

namespace Cogent::Editor::UI {

    EditorNode& NodeCanvas::CreateNode(const std::string& title, Vec2 position) {
        EditorNode node;
        node.id = _nodeIdCounter++;
        node.title = title;
        node.position = position;
        _nodes.push_back(node);
        return _nodes.back();
    }

    void NodeCanvas::Clear() {
        _nodes.clear();
        _wires.clear();
        _nodeIdCounter = 1;
        _pinIdCounter = 100;
        _selectedNodeId = 0;
        _scrolling = { 0.0f, 0.0f };
    }

    EditorNode* NodeCanvas::FindNode(uint32_t id) {
        for (auto& node : _nodes) {
            if (node.id == id) return &node;
        }
        return nullptr;
    }

    NodePin* NodeCanvas::FindPin(uint32_t id) {
        for (auto& node : _nodes) {
            for (auto& pin : node.inputs) {
                if (pin.id == id) return &pin;
            }
            for (auto& pin : node.outputs) {
                if (pin.id == id) return &pin;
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
        
        // Mock pin spatial location logic
        pin.canvasPosition = { node->position.x + (type == PinType::INPUT ? 0.0f : 200.0f), node->position.y + 40.0f + (node->inputs.size() + node->outputs.size()) * 30.0f };

        if (type == PinType::INPUT) {
            node->inputs.push_back(pin);
        } else {
            node->outputs.push_back(pin);
        }
    }

    bool NodeCanvas::ConnectPins(uint32_t outPinId, uint32_t inPinId) {
        NodePin* outPin = FindPin(outPinId);
        NodePin* inPin = FindPin(inPinId);

        if (!outPin || !inPin) return false;
        if (outPin->type != PinType::OUTPUT || inPin->type != PinType::INPUT) return false;
        
        // Very basic data type check (allow exec to exec, data to data)
        if (outPin->dataType != inPin->dataType) {
            std::cerr << "[ERROR] Cannot connect pins of different data types!\n";
            return false;
        }

        outPin->isConnected = true;
        inPin->isConnected = true;
        
        _wires.push_back({outPinId, inPinId});
        return true;
    }

    std::string DataTypeToString(DataType type) {
        switch(type) {
            case DataType::EXEC: return "EXEC";
            case DataType::FLOAT: return "FLOAT";
            case DataType::VECTOR3: return "VECTOR3";
            case DataType::BOOL: return "BOOL";
            case DataType::OBJECT: return "OBJECT";
            case DataType::STRING: return "STRING";
            default: return "UNKNOWN";
        }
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

    void NodeCanvas::RenderImGui() {
        namespace Theme = Cogent::Editor::Theme;
        namespace C = Theme::Colors;

        /* [OLD UI] Previous flat grey NodeCanvas preserved verbatim:
        ImGui::Begin("NVS Studio - Node Canvas");
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImVec2 canvas_p0 = ImGui::GetCursorScreenPos();
        ImVec2 canvas_sz = ImGui::GetContentRegionAvail();
        if (canvas_sz.x < 50.0f) canvas_sz.x = 50.0f;
        if (canvas_sz.y < 50.0f) canvas_sz.y = 50.0f;
        ImVec2 canvas_p1 = ImVec2(canvas_p0.x + canvas_sz.x, canvas_p0.y + canvas_sz.y);
        ImGuiIO& io = ImGui::GetIO();
        draw_list->AddRectFilled(canvas_p0, canvas_p1, IM_COL32(40, 40, 40, 255));
        draw_list->AddRect(canvas_p0, canvas_p1, IM_COL32(255, 255, 255, 50));
        if (ImGui::IsWindowHovered() && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f)) {
            _scrolling.x += io.MouseDelta.x;
            _scrolling.y += io.MouseDelta.y;
        }
        const float GRID_STEP = 64.0f;
        for (float x = fmodf(_scrolling.x, GRID_STEP); x < canvas_sz.x; x += GRID_STEP)
            draw_list->AddLine(ImVec2(canvas_p0.x + x, canvas_p0.y), ImVec2(canvas_p0.x + x, canvas_p1.y), IM_COL32(200, 200, 200, 40));
        for (float y = fmodf(_scrolling.y, GRID_STEP); y < canvas_sz.y; y += GRID_STEP)
            draw_list->AddLine(ImVec2(canvas_p0.x, canvas_p0.y + y), ImVec2(canvas_p1.x, canvas_p0.y + y), IM_COL32(200, 200, 200, 40));
        ...
        draw_list->AddBezierCubic(p1, ImVec2(p1.x + 50, p1.y), ImVec2(p2.x - 50, p2.y), p2, IM_COL32(200, 200, 100, 255), 3.0f);
        draw_list->AddRectFilled(node_rect_min, node_rect_max, IM_COL32(60, 60, 60, 255), 4.0f);
        draw_list->AddRectFilled(node_rect_min, ImVec2(node_rect_max.x, node_rect_min.y + 25.0f), IM_COL32(100, 100, 150, 255), 4.0f, ImDrawFlags_RoundCornersTop);
        ImGui::End();
        */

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

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
        if (!ImGui::Begin("PlayerController.bp", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            ImGui::End();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            return;
        }

        // --- BLUEPRINT TOP HEADER BAR (Compile Gold CTA + Graph Info) ---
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
            ImGui::TextColored(C::GoldPrimary, "BP");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine();
            ImGui::TextColored(C::TextPrimary, "%s", _graphName.c_str());
            ImGui::SameLine(0.0f, 16.0f);
            ImGui::TextColored(C::TextMuted, "|  %zu Nodes  |  %zu Wires  |  RMB Drag: Pan", _nodes.size(), _wires.size());

            float rightStart = std::max(ImGui::GetCursorPosX() + 16.0f, totalW - 220.0f);
            ImGui::SetCursorPos(ImVec2(rightStart, 6.0f));
            if (Theme::GoldOutlineButton("Compile", ImVec2(84.0f, 25.0f), _lastCompiledOk)) {
                _lastCompiledOk = true;
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::SecondaryButton("+ Node", ImVec2(64.0f, 25.0f))) {
                float nx = 140.0f + static_cast<float>(_nodes.size() % 4) * 180.0f;
                float ny = 120.0f + static_cast<float>(_nodes.size() / 4) * 120.0f;
                auto& n = CreateNode("Action Node " + std::to_string(_nodes.size() + 1), {nx, ny});
                AddPinToNode(n.id, "Exec In", PinType::INPUT, DataType::EXEC);
                AddPinToNode(n.id, "Exec Out", PinType::OUTPUT, DataType::EXEC);
                AddPinToNode(n.id, "Value", PinType::INPUT, DataType::FLOAT);
                _selectedNodeId = n.id;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const float bodyH = std::max(80.0f, totalH - topBarH);
        const float leftPanelW = (totalW > 760.0f) ? 200.0f : 0.0f;
        const float rightPanelW = (totalW > 920.0f) ? 210.0f : 0.0f;
        const float canvasW = std::max(100.0f, totalW - leftPanelW - rightPanelW);

        // --- LEFT SIDEBAR: BLUEPRINT EXPLORER (Reference #4) ---
        if (leftPanelW > 0.0f) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
            ImGui::BeginChild("##BPExplorer", ImVec2(leftPanelW, bodyH), true);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Blueprint Explorer");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::PushItemWidth(-1.0f);
                ImGui::InputTextWithHint("##BPSearch", "Search nodes...", _explorerSearch, sizeof(_explorerSearch));
                ImGui::PopItemWidth();
                ImGui::Separator();

                if (ImGui::CollapsingHeader("Graph Nodes", ImGuiTreeNodeFlags_DefaultOpen)) {
                    std::string q(_explorerSearch);
                    for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    for (const auto& node : _nodes) {
                        if (!q.empty()) {
                            std::string tl = node.title;
                            for (char& ch : tl) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                            if (tl.find(q) == std::string::npos) continue;
                        }
                        bool sel = (_selectedNodeId == node.id);
                        if (sel) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                        if (ImGui::Selectable(node.title.c_str(), sel)) {
                            _selectedNodeId = node.id;
                        }
                        if (sel) ImGui::PopStyleColor();
                    }
                }
                if (ImGui::CollapsingHeader("Variables", ImGuiTreeNodeFlags_DefaultOpen)) {
                    ImGui::TextColored(C::WireFloat, "o MoveSpeed (Float)");
                    ImGui::TextColored(C::WireVec3,  "o InputAxis (Vec3)");
                    ImGui::TextColored(C::WireBool,  "o IsGrounded (Bool)");
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
            ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 0.0f);
        }

        // --- CENTER: OBSIDIAN DOT-GRID NODE CANVAS (Reference #4) ---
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
            draw_list->PushClipRect(canvas_p0, canvas_p1, true);

            // Obsidian Canvas Background (#0B0C0E)
            draw_list->AddRectFilled(canvas_p0, canvas_p1, C::ToU32(C::BgCanvas));

            // Fine Dot-Grid (#1F2329) matching Reference #4
            const float DOT_STEP = 22.0f;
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

            // Subtle watermark bottom-right ("BLUEPRINT")
            if (Theme::GetFonts().display) {
                const char* wm = "BLUEPRINT";
                ImVec2 wmSz = Theme::GetFonts().display->CalcTextSizeA(26.0f, FLT_MAX, 0.0f, wm);
                draw_list->AddText(Theme::GetFonts().display, 26.0f,
                    ImVec2(canvas_p1.x - wmSz.x - 20.0f, canvas_p1.y - wmSz.y - 14.0f),
                    IM_COL32(255, 255, 255, 20), wm);
            }

            // Pan Canvas via Right-Mouse or Middle-Mouse drag
            if (ImGui::IsWindowHovered() && (ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.0f) || ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f))) {
                _scrolling.x += io.MouseDelta.x;
                _scrolling.y += io.MouseDelta.y;
            }

            ImVec2 offset(canvas_p0.x + _scrolling.x, canvas_p0.y + _scrolling.y);

            // Pre-update pin positions so wires stay perfectly locked while dragging nodes
            const float nodeW = 196.0f;
            const float headerH = 28.0f;
            const float pinStep = 24.0f;
            for (auto& node : _nodes) {
                ImVec2 nMin(offset.x + node.position.x, offset.y + node.position.y);
                ImVec2 nMax(nMin.x + nodeW, nMin.y + headerH + 14.0f + std::max(node.inputs.size(), node.outputs.size()) * pinStep);
                for (size_t i = 0; i < node.inputs.size(); ++i) {
                    node.inputs[i].canvasPosition = { node.position.x + 12.0f, node.position.y + headerH + 14.0f + static_cast<float>(i) * pinStep };
                }
                for (size_t i = 0; i < node.outputs.size(); ++i) {
                    node.outputs[i].canvasPosition = { node.position.x + nodeW - 12.0f, node.position.y + headerH + 14.0f + static_cast<float>(i) * pinStep };
                }
                (void)nMax;
            }

            // Draw Wires (Gold EXEC vs Brushed Silver/Typed DATA Bezier curves!)
            for (const auto& wire : _wires) {
                NodePin* outPin = FindPin(wire.outputPinId);
                NodePin* inPin = FindPin(wire.inputPinId);
                if (outPin && inPin) {
                    ImVec2 p1(offset.x + outPin->canvasPosition.x, offset.y + outPin->canvasPosition.y);
                    ImVec2 p2(offset.x + inPin->canvasPosition.x, offset.y + inPin->canvasPosition.y);
                    float dist = std::max(52.0f, std::abs(p2.x - p1.x) * 0.48f);
                    ImVec2 cp1(p1.x + dist, p1.y);
                    ImVec2 cp2(p2.x - dist, p2.y);

                    bool isExec = (outPin->dataType == DataType::EXEC);
                    ImVec4 wCol = getPinColor(outPin->dataType);
                    if (isExec) {
                        // Subtle warm gold glow halo behind execution wire
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::GoldGlow), 5.5f);
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::WireExec), 2.2f);
                    } else {
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(wCol), 1.8f);
                    }
                }
            }

            // Draw Blueprint Nodes (Body #16181D, Border #2A2E35 -> #D4AF37 when selected)
            for (auto& node : _nodes) {
                size_t rows = std::max<size_t>(1, std::max(node.inputs.size(), node.outputs.size()));
                float nodeH = headerH + 16.0f + static_cast<float>(rows) * pinStep;
                ImVec2 nMin(offset.x + node.position.x, offset.y + node.position.y);
                ImVec2 nMax(nMin.x + nodeW, nMin.y + nodeH);
                bool selected = (_selectedNodeId == node.id);

                // Soft drop shadow
                draw_list->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f), IM_COL32(0, 0, 0, 120), 6.0f);

                // Node Body (#16181D)
                draw_list->AddRectFilled(nMin, nMax, C::ToU32(C::ModalBg), 6.0f);

                // Header Strip tint by node kind (Event / Branch / Action)
                ImVec4 hdrTint = C::NodeActionHdr;
                if (node.title.find("Event") != std::string::npos || node.title.find("Input") != std::string::npos) {
                    hdrTint = C::NodeEventHdr;
                } else if (node.title.find("Branch") != std::string::npos) {
                    hdrTint = C::NodeFlowHdr;
                }
                draw_list->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + headerH), C::ToU32(hdrTint), 6.0f, ImDrawFlags_RoundCornersTop);
                draw_list->AddLine(ImVec2(nMin.x + 1.0f, nMin.y + headerH), ImVec2(nMax.x - 1.0f, nMin.y + headerH), C::ToU32(C::BorderDefault), 1.0f);

                // Hairline Gold Accent Strip on top of node header
                Theme::DrawHairlineGoldTop(draw_list, nMin, nMax, selected ? 1.8f : 1.0f);

                // Node Border (#D4AF37 when selected, #2A2E35 default)
                if (selected) {
                    draw_list->AddRect(ImVec2(nMin.x - 1.5f, nMin.y - 1.5f), ImVec2(nMax.x + 1.5f, nMax.y + 1.5f), C::ToU32(C::GoldGlow), 7.0f, 0, 2.5f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::GoldPrimary), 6.0f, 0, 1.5f);
                } else {
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::BorderDefault), 6.0f, 0, 1.0f);
                }

                // Header Title
                if (Theme::GetFonts().semibold) {
                    draw_list->AddText(Theme::GetFonts().semibold, 14.0f, ImVec2(nMin.x + 10.0f, nMin.y + 6.0f), C::ToU32(C::TextPrimary), node.title.c_str());
                } else {
                    draw_list->AddText(ImVec2(nMin.x + 10.0f, nMin.y + 6.0f), C::ToU32(C::TextPrimary), node.title.c_str());
                }

                // Draw Pins (Triangle/Arrow for EXEC in Gold, Sleek Circle for DATA)
                auto drawPinIcon = [&](const ImVec2& pos, DataType dt, bool connected) {
                    ImU32 col = C::ToU32(getPinColor(dt));
                    if (dt == DataType::EXEC) {
                        ImVec2 tri[3] = {
                            ImVec2(pos.x - 4.0f, pos.y - 5.0f),
                            ImVec2(pos.x + 5.0f, pos.y),
                            ImVec2(pos.x - 4.0f, pos.y + 5.0f)
                        };
                        if (connected) draw_list->AddTriangleFilled(tri[0], tri[1], tri[2], col);
                        else draw_list->AddTriangle(tri[0], tri[1], tri[2], col, 1.5f);
                    } else {
                        if (connected) draw_list->AddCircleFilled(pos, 4.2f, col, 16);
                        else draw_list->AddCircle(pos, 4.2f, col, 16, 1.5f);
                    }
                };

                for (size_t i = 0; i < node.inputs.size(); ++i) {
                    auto& pin = node.inputs[i];
                    ImVec2 pPos(offset.x + pin.canvasPosition.x, offset.y + pin.canvasPosition.y);
                    drawPinIcon(pPos, pin.dataType, pin.isConnected);
                    draw_list->AddText(ImVec2(pPos.x + 10.0f, pPos.y - 7.0f), C::ToU32(C::TextSecondary), pin.name.c_str());
                }
                for (size_t i = 0; i < node.outputs.size(); ++i) {
                    auto& pin = node.outputs[i];
                    ImVec2 pPos(offset.x + pin.canvasPosition.x, offset.y + pin.canvasPosition.y);
                    drawPinIcon(pPos, pin.dataType, pin.isConnected);
                    ImVec2 tSz = ImGui::CalcTextSize(pin.name.c_str());
                    draw_list->AddText(ImVec2(pPos.x - tSz.x - 10.0f, pPos.y - 7.0f), C::ToU32(C::TextSecondary), pin.name.c_str());
                }

                // Node Selection & Dragging (100% preserved + click-to-select)
                ImGui::PushID(static_cast<int>(node.id));
                ImGui::SetCursorScreenPos(nMin);
                ImGui::InvisibleButton("##NodeHit", ImVec2(nodeW, nodeH));
                if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                    _selectedNodeId = node.id;
                }
                if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
                    node.position.x += io.MouseDelta.x;
                    node.position.y += io.MouseDelta.y;
                }
                ImGui::PopID();
            }

            draw_list->PopClipRect();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // --- RIGHT SIDEBAR: NODE INSPECTOR (Reference #4) ---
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

                EditorNode* selNode = (_selectedNodeId != 0) ? FindNode(_selectedNodeId) : (_nodes.empty() ? nullptr : &_nodes[0]);
                if (selNode) {
                    ImGui::TextColored(C::GoldPrimary, "%s", selNode->title.c_str());
                    ImGui::TextColored(C::TextMuted, "Node ID: #%u", selNode->id);
                    ImGui::Dummy(ImVec2(0, 8));
                    ImGui::TextColored(C::TextSecondary, "Position");
                    float pos[2] = { selNode->position.x, selNode->position.y };
                    ImGui::PushItemWidth(-1.0f);
                    if (ImGui::DragFloat2("##NodePos", pos, 1.0f, -2000.0f, 2000.0f, "%.0f")) {
                        selNode->position.x = pos[0];
                        selNode->position.y = pos[1];
                    }
                    ImGui::PopItemWidth();
                    ImGui::Dummy(ImVec2(0, 10));
                    ImGui::TextColored(C::TextSecondary, "Inputs (%zu)", selNode->inputs.size());
                    for (const auto& p : selNode->inputs) {
                        ImGui::TextColored(getPinColor(p.dataType), "  > %s (%s)", p.name.c_str(), DataTypeToString(p.dataType).c_str());
                    }
                    ImGui::Dummy(ImVec2(0, 6));
                    ImGui::TextColored(C::TextSecondary, "Outputs (%zu)", selNode->outputs.size());
                    for (const auto& p : selNode->outputs) {
                        ImGui::TextColored(getPinColor(p.dataType), "  > %s (%s)", p.name.c_str(), DataTypeToString(p.dataType).c_str());
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "Select a node to inspect.");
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
}
