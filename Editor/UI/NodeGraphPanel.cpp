#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NodeCanvas.hpp"
#include "BlueprintRegistry.hpp"
#include "ThemeComponents.hpp"
#include "../../AI/NAIManager.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <unordered_set>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

namespace {

std::string ToLowerCopy(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

const char* PinTypeShortName(DataType dt) {
    switch (dt) {
        case DataType::EXEC:    return "EXEC";
        case DataType::FLOAT:   return "Float";
        case DataType::VECTOR3: return "Vec3";
        case DataType::BOOL:    return "Bool";
        case DataType::OBJECT:  return "Object";
        case DataType::STRING:  return "String";
        default:                return "Any";
    }
}

ImVec4 PinColorLinear(DataType dt) {
    switch (dt) {
        case DataType::EXEC:    return C::WireExec;
        case DataType::FLOAT:   return C::WireFloat;
        case DataType::VECTOR3: return C::WireVec3;
        case DataType::BOOL:    return C::WireBool;
        case DataType::STRING:  return C::WireString;
        case DataType::OBJECT:
        default:                return C::WireData;
    }
}

ImVec4 NodeHeaderTintLinear(int headerKind) {
    switch (headerKind) {
        case 0:  return C::NodeEventHdr;             // Event (Crimson tint)
        case 1:  return C::NodeFlowHdr;              // Flow Control (Slate)
        case 2:  return C::Hex(0x18382A, 0.90f);     // Math (Emerald tint)
        case 4:  return C::Hex(0x163144, 0.90f);     // Physics Jolt (Cyan tint)
        case 5:  return C::Hex(0x36223F, 0.90f);     // Variable (Violet tint)
        default: return C::NodeActionHdr;            // Action / Gold tint
    }
}

float BezierPointDistance(const ImVec2& pt, const ImVec2& p0, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3) {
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

ImVec2 EvalCubicBezier(const ImVec2& p0, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, float t) {
    float u = 1.0f - t;
    float b0 = u * u * u;
    float b1 = 3.0f * u * u * t;
    float b2 = 3.0f * u * t * t;
    float b3 = t * t * t;
    return ImVec2(
        b0 * p0.x + b1 * p1.x + b2 * p2.x + b3 * p3.x,
        b0 * p0.y + b1 * p1.y + b2 * p2.y + b3 * p3.y
    );
}

void DrawStatusPill(ImDrawList* dl, const ImVec2& rightTop, const char* text, const ImVec4& col, float zoom) {
    float fsz = std::clamp(10.5f * zoom, 7.5f, 15.0f);
    ImFont* f = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
    ImVec2 ts = f->CalcTextSizeA(fsz, FLT_MAX, 0.0f, text);
    float padX = 6.0f * zoom;
    float padY = 2.0f * zoom;
    ImVec2 p1(rightTop.x, rightTop.y + ts.y + padY * 2.0f);
    ImVec2 p0(p1.x - ts.x - padX * 2.0f, rightTop.y);
    dl->AddRectFilled(p0, p1, C::ToU32(col), 3.5f * zoom);
    dl->AddText(f, fsz, ImVec2(p0.x + padX, p0.y + padY), C::ToU32(C::TextOnGold), text);
}

// Lightweight flattened layout node for Behavior Tree Visual Debugger mode
struct BTVisualNode {
    std::string title;
    std::string nodeType;
    NodeDebugState status = NodeDebugState::None;
    uint64_t ticks = 0;
    Vec2 pos = { 0.0f, 0.0f };
    Vec2 size = { 196.0f, 74.0f };
    int parentIndex = -1;
};

void FlattenBTNodeRecursive(const Cogent::AI::BTNode* node, int parentIdx, int depth, float& nextY, std::vector<BTVisualNode>& out) {
    if (!node) return;
    int myIdx = static_cast<int>(out.size());
    BTVisualNode vn{};
    vn.title       = node->name;
    vn.nodeType    = node->nodeType;
    vn.ticks       = node->tickCount;
    vn.parentIndex = parentIdx;
    if (node->lastStatus == Cogent::AI::NodeStatus::SUCCESS)      vn.status = NodeDebugState::Active;
    else if (node->lastStatus == Cogent::AI::NodeStatus::FAILURE) vn.status = NodeDebugState::Error;
    else if (node->lastStatus == Cogent::AI::NodeStatus::RUNNING) vn.status = NodeDebugState::Paused;
    else                                                          vn.status = NodeDebugState::None;

    const auto& children = node->GetChildren();
    out.push_back(vn);

    if (children.empty()) {
        out[myIdx].pos = { static_cast<float>(depth) * 255.0f + 40.0f, nextY };
        nextY += 108.0f;
    } else {
        float firstY = nextY;
        for (const auto& ch : children) {
            FlattenBTNodeRecursive(ch.get(), myIdx, depth + 1, nextY, out);
        }
        float lastY = nextY - 108.0f;
        out[myIdx].pos = { static_cast<float>(depth) * 255.0f + 40.0f, (firstY + lastY) * 0.5f };
    }
}

void BuildReferenceDemoBT(std::vector<BTVisualNode>& out) {
    out.clear();
    out.push_back({ "Root Selector",   "Selector",  NodeDebugState::Active, 14082, {  40.0f, 180.0f }, { 196.0f, 74.0f }, -1 });
    out.push_back({ "Combat Sequence", "Sequence",  NodeDebugState::Active, 14082, { 300.0f,  95.0f }, { 196.0f, 74.0f },  0 });
    out.push_back({ "Search Area",     "Action",    NodeDebugState::Error,   1042, { 300.0f, 225.0f }, { 196.0f, 74.0f },  0 });
    out.push_back({ "Patrol Route",    "Selector",  NodeDebugState::None,    6820, { 300.0f, 355.0f }, { 196.0f, 74.0f },  0 });
    out.push_back({ "CogentML Policy", "MLPolicy",  NodeDebugState::Active,  3520, { 560.0f,  45.0f }, { 196.0f, 74.0f },  1 });
    out.push_back({ "Chase Player",    "Action",    NodeDebugState::Active, 11204, { 560.0f, 145.0f }, { 196.0f, 74.0f },  1 });
    out.push_back({ "Set Alert State", "Condition", NodeDebugState::Paused,   418, { 560.0f, 255.0f }, { 196.0f, 74.0f },  2 });
}

struct MinimapRect {
    Vec2 pos;
    Vec2 size;
    ImVec4 col;
};

struct MinimapWire {
    Vec2 a;
    Vec2 b;
    ImVec4 col;
};

void DrawInteractiveMinimap(
    ImDrawList* dl,
    const ImVec2& canvasP0,
    const ImVec2& canvasP1,
    const std::vector<MinimapRect>& rects,
    const std::vector<MinimapWire>& wires,
    Vec2& scrolling,
    float zoom,
    bool& outInteracted)
{
    float cw = canvasP1.x - canvasP0.x;
    float ch = canvasP1.y - canvasP0.y;
    if (cw < 380.0f || ch < 220.0f) return;

    const float mmW = std::min(196.0f, cw * 0.25f);
    const float mmH = std::min(122.0f, ch * 0.28f);
    const float pad = 14.0f;
    ImVec2 mMin(canvasP1.x - mmW - pad, canvasP1.y - mmH - pad - 18.0f);
    ImVec2 mMax(mMin.x + mmW, mMin.y + mmH);

    // Compute world bounding box
    float wMinX = -100.0f, wMinY = -80.0f, wMaxX = 900.0f, wMaxY = 560.0f;
    if (!rects.empty()) {
        wMinX = 1e9f; wMinY = 1e9f; wMaxX = -1e9f; wMaxY = -1e9f;
        for (const auto& r : rects) {
            wMinX = std::min(wMinX, r.pos.x);
            wMinY = std::min(wMinY, r.pos.y);
            wMaxX = std::max(wMaxX, r.pos.x + r.size.x);
            wMaxY = std::max(wMaxY, r.pos.y + r.size.y);
        }
        wMinX -= 120.0f; wMinY -= 90.0f;
        wMaxX += 120.0f; wMaxY += 90.0f;
    }
    float worldW = std::max(300.0f, wMaxX - wMinX);
    float worldH = std::max(200.0f, wMaxY - wMinY);
    float scale  = std::min((mmW - 12.0f) / worldW, (mmH - 12.0f) / worldH);
    float ox = mMin.x + (mmW - worldW * scale) * 0.5f;
    float oy = mMin.y + (mmH - worldH * scale) * 0.5f;

    auto w2m = [&](Vec2 w) -> ImVec2 {
        return ImVec2(ox + (w.x - wMinX) * scale, oy + (w.y - wMinY) * scale);
    };

    // Minimap container
    dl->AddRectFilled(mMin, mMax, C::ToU32(C::Hex(0x111317, 0.90f)), 6.0f);
    dl->AddRect(mMin, mMax, C::ToU32(C::BorderDefault), 6.0f, 0, 1.0f);

    // Wires
    for (const auto& w : wires) {
        dl->AddLine(w2m(w.a), w2m(w.b), C::ToU32(ImVec4(w.col.x, w.col.y, w.col.z, 0.55f)), 1.0f);
    }

    // Nodes
    for (const auto& r : rects) {
        ImVec2 a = w2m(r.pos);
        ImVec2 b = w2m({ r.pos.x + r.size.x, r.pos.y + r.size.y });
        dl->AddRectFilled(a, b, C::ToU32(r.col), 2.0f);
    }

    // Current viewport frustum rectangle in minimap
    Vec2 vpWorld0 = { -scrolling.x / zoom, -scrolling.y / zoom };
    Vec2 vpWorld1 = { (cw - scrolling.x) / zoom, (ch - scrolling.y) / zoom };
    ImVec2 v0 = w2m(vpWorld0);
    ImVec2 v1 = w2m(vpWorld1);
    v0.x = std::clamp(v0.x, mMin.x + 2.0f, mMax.x - 2.0f);
    v0.y = std::clamp(v0.y, mMin.y + 2.0f, mMax.y - 2.0f);
    v1.x = std::clamp(v1.x, mMin.x + 2.0f, mMax.x - 2.0f);
    v1.y = std::clamp(v1.y, mMin.y + 2.0f, mMax.y - 2.0f);
    dl->AddRectFilled(v0, v1, C::ToU32(C::GoldSubtle), 2.0f);
    dl->AddRect(v0, v1, C::ToU32(C::GoldPrimary), 2.0f, 0, 1.2f);

    // Click/Drag inside minimap to pan main canvas smoothly!
    ImGui::SetCursorScreenPos(mMin);
    ImGui::InvisibleButton("##NodeMinimapHit", ImVec2(mmW, mmH));
    if (ImGui::IsItemHovered() || ImGui::IsItemActive()) {
        outInteracted = true;
        if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
            ImVec2 mp = ImGui::GetMousePos();
            float wx = wMinX + (mp.x - ox) / std::max(1e-4f, scale);
            float wy = wMinY + (mp.y - oy) / std::max(1e-4f, scale);
            scrolling.x = cw * 0.5f - wx * zoom;
            scrolling.y = ch * 0.5f - wy * zoom;
        }
    }
}

} // anonymous namespace

// ============================================================================
// UNIFIED NODE GRAPH & LIVE VISUAL DEBUGGER (Fase UI-4 — Ref #5)
// ============================================================================
void NodeCanvas::RenderImGui() {
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("PlayerController.bp", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float topBarH = 38.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;
    const bool compactTop = (totalW < 980.0f);
    float animTime = static_cast<float>(ImGui::GetTime());

    // Resolve live NAI Behavior Tree instance (shared by Blackboard & BT View)
    auto& nai = Cogent::AI::NAIManager::Get();
    auto* btInst = nai.FindAgentTree(_btInspectedActor);
    if (!btInst && !nai.GetAgentTrees().empty()) {
        _btInspectedActor = nai.GetAgentTrees().begin()->first;
        btInst = nai.FindAgentTree(_btInspectedActor);
    }

    // --- 1. TOP HEADER BAR (Mode Tabs + Graph Actions + LIVE DEBUG Badge) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##BPTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));

        if (UI::WorkspaceModeTab(UI::Icons::Code, compactTop ? "Blueprint" : "Blueprint Graph", _graphViewMode == 0)) {
            _graphViewMode = 0;
        }
        ImGui::SameLine();
        if (UI::WorkspaceModeTab(UI::Icons::Graph, compactTop ? "BT Debug" : "Behavior Tree Live", _graphViewMode == 1)) {
            _graphViewMode = 1;
        }

        if (_graphViewMode == 0 && totalW > 700.0f) {
            ImGui::SameLine(0.0f, 10.0f);
            char nameBuf[96] = {};
            std::strncpy(nameBuf, _graphName.c_str(), sizeof(nameBuf) - 1);
            ImGui::PushItemWidth(compactTop ? 116.0f : 150.0f);
            if (ImGui::InputText("##BPGraphName", nameBuf, sizeof(nameBuf))) _graphName = nameBuf;
            ImGui::PopItemWidth();

            if (!compactTop) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::SetCursorPosY(9.0f);
                ImGui::TextColored(_lastCompiledOk ? C::TextMuted : C::Danger,
                    "%zuN %zuW | %.0f%%", _nodes.size(), _wires.size(), _zoom * 100.0f);
            }
        } else if (_graphViewMode == 1 && totalW > 640.0f) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::SetCursorPosY(9.0f);
            if (btInst) {
                ImGui::TextColored(C::Success, "Live NPC: %s (ID %d)", btInst->actorName.c_str(), btInst->actorId);
            } else {
                ImGui::TextColored(C::TextMuted, "Reference Preview (Launch --testnai for live NPCs)");
            }
        }

        // Right Action Pack + LIVE DEBUG Pill
        const float btnH = 24.0f;
        float rightPackW = (_graphViewMode == 0)
            ? (compactTop ? 330.0f : 550.0f)
            : 210.0f;
        float rightStart = std::max(ImGui::GetCursorPosX() + 8.0f, totalW - rightPackW - 10.0f);
        if (rightStart + 100.0f < totalW) {
            ImGui::SetCursorPos(ImVec2(rightStart, 7.0f));
            if (_graphViewMode == 0) {
                if (UI::OutlineButton("Compile", ImVec2(62.0f, btnH), _lastCompiledOk)) {
                    std::string msg;
                    bool ok = CompileAndValidate(&msg);
                    if (onNotify) onNotify(ok ? "Blueprint Compiled" : "Blueprint Error", _graphName + " — " + msg, ok ? 0 : 2);
                }
                ImGui::SameLine();
                if (UI::OutlineButton("-> Luau", ImVec2(64.0f, btnH), false)) {
                    if (onInspectLuau) onInspectLuau();
                }
                if (!compactTop) {
                    ImGui::SameLine();
                    if (UI::PrimaryButton("Save", ImVec2(52.0f, btnH))) {
                        std::string path = GetDefaultFilePath();
                        bool ok = SaveToFile(path);
                        if (onNotify) onNotify(ok ? "Blueprint Saved" : "Save Failed", path, ok ? 0 : 2);
                    }
                    ImGui::SameLine();
                    if (UI::SecondaryButton("Load", ImVec2(48.0f, btnH))) ImGui::OpenPopup("##BPLoadPopup");
                    ImGui::SameLine();
                    if (UI::SecondaryButton("New", ImVec2(44.0f, btnH))) {
                        Clear();
                        _graphName = "NewGraph.bp";
                        CreateNodeFromRegistry("event.begin_play", { 80.0f, 120.0f });
                        CreateNodeFromRegistry("debug.print", { 340.0f, 120.0f });
                        if (_nodes.size() >= 2 && !_nodes[0].outputs.empty() && !_nodes[1].inputs.empty()) {
                            ConnectPins(_nodes[0].outputs[0].id, _nodes[1].inputs[0].id);
                        }
                        if (onNotify) onNotify("New Blueprint", "Created clean graph with Event BeginPlay", 0);
                    }
                    ImGui::SameLine();
                    if (UI::OutlineButton("+ Node", ImVec2(60.0f, btnH), false)) {
                        _contextSpawnWorldPos = { (240.0f - _scrolling.x) / _zoom, (160.0f - _scrolling.y) / _zoom };
                        _contextAutoConnectPinId = 0;
                        _contextSearch[0] = '\0';
                        _openContextMenu = true;
                    }
                }
                ImGui::SameLine();
                if (UI::SecondaryButton("100%", ImVec2(44.0f, btnH))) { _zoom = 1.0f; _scrolling = { 0.0f, 0.0f }; }
                ImGui::SameLine();
            } else {
                if (UI::SecondaryButton("Reset View", ImVec2(76.0f, btnH))) { _btZoom = 1.0f; _btScrolling = { 40.0f, 36.0f }; }
                ImGui::SameLine();
            }

            if (UI::OutlineButton("Map", ImVec2(38.0f, btnH), _showMinimap)) _showMinimap = !_showMinimap;
            ImGui::SameLine(0.0f, 6.0f);

            // [FIX-13] Signature LIVE TRACE Pill — strictly gated to Play Mode (calm in Edit Mode)
            bool traceLiveNow = _playModeRunning && _liveDebugActive;
            ImVec4 dbgCol = traceLiveNow ? C::GoldPrimary : C::TextMuted;
            ImGui::PushStyleColor(ImGuiCol_Button, traceLiveNow ? C::GoldSubtle : C::SurfaceL2);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, _playModeRunning ? C::GoldTintStrong : C::SurfaceL2);
            ImGui::PushStyleColor(ImGuiCol_Border, dbgCol);
            ImGui::PushStyleColor(ImGuiCol_Text, traceLiveNow ? C::GoldHover : C::TextSecondary);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
            ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
            const char* dbgLabel = !_playModeRunning
                ? "o EDIT MODE"
                : (_liveDebugActive ? "* LIVE TRACE" : "o TRACE OFF");
            /* [OLD CODE]
            if (ImGui::Button(_liveDebugActive ? "* LIVE DEBUG" : "o DEBUG OFF", ImVec2(98.0f, btnH))) {
                _liveDebugActive = !_liveDebugActive;
            }
            */
            if (ImGui::Button(dbgLabel, ImVec2(98.0f, btnH))) {
                if (_playModeRunning) {
                    _liveDebugActive = !_liveDebugActive;
                }
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s", _playModeRunning
                    ? "Toggle live execution trace highlight during Play Mode"
                    : "Edit Mode: wire pulses & node glow activate automatically when Play Mode runs");
            }
            ImGui::PopStyleVar(2);
            ImGui::PopStyleColor(4);
        }

        // Load .bp Popup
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
            if (!anyFound) ImGui::TextColored(C::TextMuted, "(No .bp files in Blueprints/ yet)");
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float bodyH       = std::max(80.0f, totalH - topBarH);
    const float leftPanelW  = (totalW > 760.0f) ? std::clamp(totalW * 0.19f, 200.0f, 240.0f) : 0.0f;
    const float rightPanelW = (totalW > 960.0f) ? std::clamp(totalW * 0.21f, 224.0f, 268.0f) : 0.0f;
    const float canvasW     = std::max(120.0f, totalW - leftPanelW - rightPanelW);

    // --- 2. LEFT SIDEBAR: NODE PALETTE + VARIABLES + BEHAVIOR TREE BLACKBOARD (Ref #5) ---
    if (leftPanelW > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##BPExplorer", ImVec2(leftPanelW, bodyH), true);
        {
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##BPSearch", "Search Nodes...", _explorerSearch, sizeof(_explorerSearch));
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            std::string q = ToLowerCopy(_explorerSearch);

            // Node Palette Card
            if (UI::ComponentCardBegin("NodePalCard", UI::Icons::Code, "Node Palette", nullptr, nullptr, true)) {
                const auto& cats = BlueprintRegistry::GetCategories();
                for (const auto& cat : cats) {
                    std::vector<const BlueprintNodeTemplate*> hits;
                    for (const auto& tpl : BlueprintRegistry::GetAllTemplates()) {
                        if (tpl.category != cat) continue;
                        if (!q.empty() && ToLowerCopy(tpl.title).find(q) == std::string::npos) continue;
                        hits.push_back(&tpl);
                    }
                    if (hits.empty()) continue;
                    ImGuiTreeNodeFlags tf = q.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen;
                    if (ImGui::TreeNodeEx(cat.c_str(), tf)) {
                        for (const auto* tpl : hits) {
                            if (ImGui::Selectable(tpl->title.c_str())) {
                                _graphViewMode = 0;
                                float sx = (220.0f - _scrolling.x) / _zoom + static_cast<float>(_nodes.size() % 5) * 32.0f;
                                float sy = (140.0f - _scrolling.y) / _zoom + static_cast<float>(_nodes.size() % 5) * 28.0f;
                                CreateNodeFromRegistry(tpl->typeId, { sx, sy });
                            }
                        }
                        ImGui::TreePop();
                    }
                }
            }
            UI::ComponentCardEnd();

            // Variables Card
            if (UI::ComponentCardBegin("VarCard", UI::Icons::Layers, "Variables", nullptr, nullptr, false)) {
                for (size_t vi = 0; vi < _variables.size(); ++vi) {
                    auto& v = _variables[vi];
                    ImGui::PushID(static_cast<int>(vi));
                    ImGui::TextColored(PinColorLinear(v.type), "* %s", v.name.c_str());
                    ImGui::SameLine();
                    if (ImGui::SmallButton("Get")) {
                        _graphViewMode = 0;
                        auto* n = CreateNodeFromRegistry("var.get", { (180.0f - _scrolling.x) / _zoom, (140.0f - _scrolling.y) / _zoom });
                        if (n && !n->inputs.empty()) { n->inputs[0].defaultString = v.name; n->title = "Get " + v.name; }
                    }
                    ImGui::SameLine(0.0f, 3.0f);
                    if (ImGui::SmallButton("Set")) {
                        _graphViewMode = 0;
                        auto* n = CreateNodeFromRegistry("var.set", { (220.0f - _scrolling.x) / _zoom, (180.0f - _scrolling.y) / _zoom });
                        if (n && n->inputs.size() >= 2) { n->inputs[1].defaultString = v.name; n->title = "Set " + v.name; }
                    }
                    ImGui::PopID();
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::InputTextWithHint("##NewVarName", "New variable...", _newVarName, sizeof(_newVarName));
                const char* vTypes[] = { "Float", "Vector3", "Bool", "String" };
                ImGui::SetNextItemWidth(-FLT_MIN);
                ImGui::Combo("##NewVarType", &_newVarTypeIdx, vTypes, IM_ARRAYSIZE(vTypes));
                if (UI::OutlineButton("+ Add Variable", ImVec2(-FLT_MIN, 23.0f), false)) {
                    std::string vn(_newVarName);
                    if (!vn.empty()) {
                        BlueprintVariable nv{};
                        nv.name = vn;
                        nv.type = (_newVarTypeIdx == 0) ? DataType::FLOAT
                                : (_newVarTypeIdx == 1) ? DataType::VECTOR3
                                : (_newVarTypeIdx == 2) ? DataType::BOOL : DataType::STRING;
                        _variables.push_back(nv);
                    }
                }
            }
            UI::ComponentCardEnd();

            // Behavior Tree Blackboard Card (Ref #5 Bottom-Left!)
            if (UI::ComponentCardBegin("BTBlackboardCard", UI::Icons::Graph, "Blackboard", nullptr, nullptr, true)) {
                if (btInst && btInst->blackboard) {
                    auto entries = btInst->blackboard->GetSnapshot();
                    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.key < b.key; });
                    for (const auto& e : entries) {
                        ImGui::PushID(e.key.c_str());
                        if (e.kind == Cogent::AI::BBValueKind::Float) {
                            ImGui::TextColored(C::WireFloat, "%s", e.key.c_str());
                            ImGui::SameLine();
                            ImGui::TextColored(C::TextSecondary, "= %.2f", e.floatVal);
                        } else if (e.kind == Cogent::AI::BBValueKind::Bool) {
                            ImGui::TextColored(C::Success, "%s", e.key.c_str());
                            ImGui::SameLine();
                            ImGui::TextColored(e.boolVal ? C::Success : C::TextMuted, "= %s", e.boolVal ? "true" : "false");
                        } else if (e.kind == Cogent::AI::BBValueKind::Int) {
                            ImGui::TextColored(C::GoldHover, "%s = %d", e.key.c_str(), e.intVal);
                        } else {
                            ImGui::TextColored(C::TextPrimary, "%s: %s", e.key.c_str(), e.strVal.c_str());
                        }
                        ImGui::PopID();
                    }
                } else {
                    ImGui::TextColored(C::WireData,  "TargetActor (Object)");
                    ImGui::TextColored(C::WireVec3,  "PatrolPath (Vec3)");
                    ImGui::TextColored(C::WireFloat, "Health (Float) = 1.00");
                    ImGui::TextColored(C::Success,   "IsAlert (Bool) = true");
                }
            }
            UI::ComponentCardEnd();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    }

    // --- 3. CENTER: OBSIDIAN DOT-GRID NODE CANVAS & LIVE VISUAL DEBUGGER ---
    std::vector<BTVisualNode> btVisNodes;
    if (_graphViewMode == 1) {
        if (btInst && btInst->rootNode) {
            float ny = 36.0f;
            FlattenBTNodeRecursive(btInst->rootNode.get(), -1, 0, ny, btVisNodes);
        } else {
            BuildReferenceDemoBT(btVisNodes);
        }
    }

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##BPCanvasArea", ImVec2(canvasW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* draw_list = ImGui::GetWindowDrawList();
        ImVec2 canvas_p0 = ImGui::GetCursorScreenPos();
        ImVec2 canvas_sz = ImGui::GetContentRegionAvail();
        canvas_sz.x = std::max(60.0f, canvas_sz.x);
        canvas_sz.y = std::max(60.0f, canvas_sz.y);
        ImVec2 canvas_p1(canvas_p0.x + canvas_sz.x, canvas_p0.y + canvas_sz.y);

        ImGuiIO& io = ImGui::GetIO();
        bool canvasHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows);
        bool canvasFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows);

        Vec2&  activeScroll = (_graphViewMode == 0) ? _scrolling : _btScrolling;
        float& activeZoom   = (_graphViewMode == 0) ? _zoom : _btZoom;

        auto worldToScreen = [&](Vec2 w) -> ImVec2 {
            return ImVec2(canvas_p0.x + activeScroll.x + w.x * activeZoom,
                          canvas_p0.y + activeScroll.y + w.y * activeZoom);
        };
        auto screenToWorld = [&](ImVec2 s) -> Vec2 {
            return { (s.x - canvas_p0.x - activeScroll.x) / activeZoom,
                     (s.y - canvas_p0.y - activeScroll.y) / activeZoom };
        };

        draw_list->PushClipRect(canvas_p0, canvas_p1, true);
        draw_list->AddRectFilled(canvas_p0, canvas_p1, C::ToU32(C::BgCanvas));

        // Obsidian Dot-Grid (#1F2329 via SrgbToLinear)
        const float DOT_STEP = std::max(10.0f, 22.0f * activeZoom);
        float startX = fmodf(activeScroll.x, DOT_STEP); if (startX < 0.0f) startX += DOT_STEP;
        float startY = fmodf(activeScroll.y, DOT_STEP); if (startY < 0.0f) startY += DOT_STEP;
        ImU32 dotCol = C::ToU32(C::GridDot);
        for (float x = startX; x < canvas_sz.x; x += DOT_STEP) {
            for (float y = startY; y < canvas_sz.y; y += DOT_STEP) {
                draw_list->AddRectFilled(ImVec2(canvas_p0.x + x, canvas_p0.y + y),
                                         ImVec2(canvas_p0.x + x + 1.5f, canvas_p0.y + y + 1.5f), dotCol);
            }
        }

        // Smooth Wheel Zoom around cursor
        if (canvasHovered && !ImGui::IsPopupOpen("##BPNodeSearchPalette") && std::abs(io.MouseWheel) > 0.001f) {
            Vec2 worldBefore = screenToWorld(io.MousePos);
            float zoomFactor = (io.MouseWheel > 0.0f) ? 1.10f : 0.909f;
            activeZoom = std::clamp(activeZoom * zoomFactor, 0.4f, 2.0f);
            ImVec2 screenAfter = worldToScreen(worldBefore);
            activeScroll.x += (io.MousePos.x - screenAfter.x);
            activeScroll.y += (io.MousePos.y - screenAfter.y);
        }

        // Pan Canvas via Middle-Mouse or Right-Mouse Drag
        if (canvasHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            _rmbPressPos = { io.MousePos.x, io.MousePos.y };
            _rmbWasDragged = false;
        }
        if (canvasHovered && ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
            activeScroll.x += io.MouseDelta.x;
            activeScroll.y += io.MouseDelta.y;
        }
        if (ImGui::IsMouseDown(ImGuiMouseButton_Right) && canvasHovered) {
            float dx = io.MousePos.x - _rmbPressPos.x;
            float dy = io.MousePos.y - _rmbPressPos.y;
            if (dx * dx + dy * dy > 25.0f) {
                _rmbWasDragged = true;
                activeScroll.x += io.MouseDelta.x;
                activeScroll.y += io.MouseDelta.y;
            }
        }

        std::vector<MinimapRect> mmRects;
        std::vector<MinimapWire> mmWires;
        bool minimapInteracted = false;

        if (_graphViewMode == 0) {
            // ======================== BLUEPRINT NODE GRAPH ========================
            if (canvasHovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && !_rmbWasDragged && !_isDraggingWire) {
                _contextSpawnWorldPos = screenToWorld(io.MousePos);
                _contextAutoConnectPinId = 0;
                _contextSearch[0] = '\0';
                _openContextMenu = true;
            }

            const float baseNodeW  = 222.0f;
            const float baseHdrH   = 30.0f;
            const float basePinStp = 26.0f;
            auto getNodeSizeWorld = [&](const EditorNode& node) -> Vec2 {
                size_t rows = std::max<size_t>(1, std::max(node.inputs.size(), node.outputs.size()));
                return { baseNodeW, baseHdrH + 14.0f + static_cast<float>(rows) * basePinStp };
            };

            // [FIX-13] Real Play-Mode-Only Execution Trace (0 fake ACTIVE badges or pulses in Edit Mode!)
            constexpr double kExecDecaySec = 0.35;
            const bool showLiveTrace = _playModeRunning && _liveDebugActive;

            /* [OLD CODE - Fake static autoActiveNodes flood-fill even in Edit Mode]
            std::unordered_set<uint32_t> autoActiveNodes;
            if (_liveDebugActive && _lastCompiledOk) {
                for (const auto& n : _nodes) {
                    if (n.headerKind == 0 && !n.hasBreakpoint && n.debugState == NodeDebugState::None) {
                        autoActiveNodes.insert(n.id);
                    }
                }
                for (int pass = 0; pass < 4; ++pass) {
                    for (const auto& w : _wires) {
                        uint32_t oNode = 0, iNode = 0;
                        const NodePin* op = FindPin(w.outputPinId, &oNode);
                        const NodePin* ip = FindPin(w.inputPinId, &iNode);
                        if (op && ip && op->dataType == DataType::EXEC && autoActiveNodes.count(oNode) > 0) {
                            const EditorNode* target = FindNode(iNode);
                            if (target && !target->hasBreakpoint && target->debugState != NodeDebugState::Error) {
                                autoActiveNodes.insert(iNode);
                            }
                        }
                    }
                }
            }
            */

            auto effectiveDebugState = [&](const EditorNode& node) -> NodeDebugState {
                // Static user breakpoints and explicit compile/runtime errors are always informative
                if (node.hasBreakpoint) return NodeDebugState::Paused;
                if (!_lastCompiledOk && node.outputs.empty() && node.inputs.empty()) return NodeDebugState::Error;
                if (showLiveTrace) {
                    if (node.runtimeError) return NodeDebugState::Error;
                    if (node.debugState != NodeDebugState::None) return node.debugState;
                    if (node.lastExecTime >= 0.0 && (_traceNowSec - node.lastExecTime) <= kExecDecaySec) {
                        return NodeDebugState::Active;
                    }
                }
                return NodeDebugState::None;
            };

            for (auto& node : _nodes) {
                for (size_t i = 0; i < node.inputs.size(); ++i)
                    node.inputs[i].canvasPosition = { node.position.x + 12.0f, node.position.y + baseHdrH + 16.0f + static_cast<float>(i) * basePinStp };
                for (size_t i = 0; i < node.outputs.size(); ++i)
                    node.outputs[i].canvasPosition = { node.position.x + baseNodeW - 12.0f, node.position.y + baseHdrH + 16.0f + static_cast<float>(i) * basePinStp };
            }

            // 1. Draw Smooth Cubic Bezier Wires + Animated Flow Pulse
            int hoveredWireIdx = -1;
            float bestWireDist = 9.0f;
            for (size_t wi = 0; wi < _wires.size(); ++wi) {
                const auto& wire = _wires[wi];
                uint32_t oNodeId = 0, iNodeId = 0;
                NodePin* outPin = FindPin(wire.outputPinId, &oNodeId);
                NodePin* inPin  = FindPin(wire.inputPinId, &iNodeId);
                if (!outPin || !inPin) continue;

                ImVec2 p1 = worldToScreen(outPin->canvasPosition);
                ImVec2 p2 = worldToScreen(inPin->canvasPosition);
                float dist = std::max(44.0f * _zoom, std::abs(p2.x - p1.x) * 0.48f);
                ImVec2 cp1(p1.x + dist, p1.y);
                ImVec2 cp2(p2.x - dist, p2.y);

                if (canvasHovered && !_isDraggingWire) {
                    float d = BezierPointDistance(io.MousePos, p1, cp1, cp2, p2);
                    if (d < bestWireDist) { bestWireDist = d; hoveredWireIdx = static_cast<int>(wi); }
                }

                bool isSelWire = (_selectedWireIndex == static_cast<int>(wi));
                bool isExec    = (outPin->dataType == DataType::EXEC);
                ImVec4 wCol    = PinColorLinear(outPin->dataType);
                // [OLD CODE] bool flowHot = _liveDebugActive && isExec && (autoActiveNodes.count(oNodeId) > 0);
                // [FIX-13] Wire pulses ONLY when Play Mode is running AND this exact wire was actually traversed!
                double wireAge = _traceNowSec - wire.lastExecTime;
                bool flowHot   = showLiveTrace && isExec && (wire.lastExecTime >= 0.0) && (wireAge >= 0.0) && (wireAge <= kExecDecaySec);

                if (isSelWire) {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::GoldHover), 4.6f * _zoom);
                } else if (isExec) {
                    if (flowHot) {
                        float fade = std::clamp(1.0f - static_cast<float>(wireAge / kExecDecaySec), 0.15f, 1.0f);
                        ImVec4 glowCol = C::GoldGlow;
                        glowCol.w *= (0.45f + 0.55f * fade);
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(glowCol), 5.2f * _zoom);
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::WireExec), 2.4f * _zoom);
                        float pulseT = fmodf(animTime * 1.15f + static_cast<float>(wi) * 0.19f, 1.0f);
                        ImVec2 dotPt = EvalCubicBezier(p1, cp1, cp2, p2, pulseT);
                        draw_list->AddCircleFilled(dotPt, (2.6f + 1.4f * fade) * _zoom, C::ToU32(C::GoldHover), 12);
                    } else {
                        // Calm, crisp static EXEC Bézier wire in Edit Mode or unexecuted branches
                        draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::WireExec), 2.0f * _zoom);
                    }
                } else {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(wCol), 1.9f * _zoom);
                }

                mmWires.push_back({ outPin->canvasPosition, inPin->canvasPosition, wCol });
            }

            // 2. Draw Blueprint Nodes with Live Debugger Borders & Status Badges (Ref #5)
            uint32_t hoveredPinId = 0, hoveredPinNodeId = 0;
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
                NodeDebugState dbgSt = effectiveDebugState(node);

                // Drop Shadow (SrgbToLinear dark shadow)
                draw_list->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f),
                                         C::ToU32(C::Hex(0x000000, 0.55f)), 6.0f * _zoom);

                // Node Body
                draw_list->AddRectFilled(nMin, nMax, C::ToU32(C::ModalBg), 6.0f * _zoom);

                // Header Tint (Status-aware!)
                ImVec4 hdrTint = NodeHeaderTintLinear(node.headerKind);
                if (dbgSt == NodeDebugState::Error)       hdrTint = C::Hex(0x4A1A1A, 0.92f);
                else if (dbgSt == NodeDebugState::Paused) hdrTint = C::Hex(0x453512, 0.92f);
                draw_list->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + hdrPx), C::ToU32(hdrTint), 6.0f * _zoom, ImDrawFlags_RoundCornersTop);
                draw_list->AddLine(ImVec2(nMin.x + 1.0f, nMin.y + hdrPx), ImVec2(nMax.x - 1.0f, nMin.y + hdrPx), C::ToU32(C::BorderDefault), 1.0f);

                // Live Debugger Outer Glow & Semantic Border (Emerald / Crimson / Gold)
                ImVec4 mmCol = C::SurfaceL2;
                if (dbgSt == NodeDebugState::Active) {
                    draw_list->AddRect(ImVec2(nMin.x - 2.0f, nMin.y - 2.0f), ImVec2(nMax.x + 2.0f, nMax.y + 2.0f),
                                       C::ToU32(C::Hex(0x2ECC71, 0.30f)), 8.0f * _zoom, 0, 3.0f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::Success), 6.0f * _zoom, 0, 1.8f);
                    mmCol = C::Success;
                } else if (dbgSt == NodeDebugState::Error) {
                    draw_list->AddRect(ImVec2(nMin.x - 2.0f, nMin.y - 2.0f), ImVec2(nMax.x + 2.0f, nMax.y + 2.0f),
                                       C::ToU32(C::Hex(0xE74C3C, 0.32f)), 8.0f * _zoom, 0, 3.0f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::Danger), 6.0f * _zoom, 0, 1.8f);
                    mmCol = C::Danger;
                } else if (dbgSt == NodeDebugState::Paused) {
                    draw_list->AddRect(ImVec2(nMin.x - 2.0f, nMin.y - 2.0f), ImVec2(nMax.x + 2.0f, nMax.y + 2.0f),
                                       C::ToU32(C::Hex(0xF1C40F, 0.30f)), 8.0f * _zoom, 0, 3.0f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::Warning), 6.0f * _zoom, 0, 1.8f);
                    mmCol = C::Warning;
                } else if (selected) {
                    draw_list->AddRect(ImVec2(nMin.x - 1.5f, nMin.y - 1.5f), ImVec2(nMax.x + 1.5f, nMax.y + 1.5f),
                                       C::ToU32(C::GoldGlow), 7.0f * _zoom, 0, 2.5f);
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::GoldPrimary), 6.0f * _zoom, 0, 1.5f);
                    mmCol = C::GoldPrimary;
                } else {
                    draw_list->AddRect(nMin, nMax, C::ToU32(C::BorderDefault), 6.0f * _zoom, 0, 1.0f);
                }

                mmRects.push_back({ node.position, szW, mmCol });

                // Title + Status Pill Badge (ACTIVE / ERROR / PAUSED — Ref #5)
                float titleFontSz = std::clamp(13.0f * _zoom, 8.0f, 20.0f);
                ImFont* hdrFont = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
                draw_list->AddText(hdrFont, titleFontSz, ImVec2(nMin.x + 10.0f * _zoom, nMin.y + 7.0f * _zoom),
                                   C::ToU32(C::TextPrimary), node.title.c_str());

                if (dbgSt == NodeDebugState::Active) {
                    DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * _zoom, nMin.y + 6.0f * _zoom), "ACTIVE", C::Success, _zoom);
                } else if (dbgSt == NodeDebugState::Error) {
                    DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * _zoom, nMin.y + 6.0f * _zoom), "ERROR", C::Danger, _zoom);
                } else if (dbgSt == NodeDebugState::Paused) {
                    DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * _zoom, nMin.y + 6.0f * _zoom), "PAUSED", C::Warning, _zoom);
                }

                // Pins
                auto drawAndTestPin = [&](NodePin& pin, bool isInput) {
                    ImVec2 pPos = worldToScreen(pin.canvasPosition);
                    float dx = io.MousePos.x - pPos.x;
                    float dy = io.MousePos.y - pPos.y;
                    bool pinHov = canvasHovered && (dx * dx + dy * dy <= pinHitRadius * pinHitRadius);
                    if (pinHov) {
                        hoveredPinId = pin.id; hoveredPinNodeId = node.id;
                        hoveredPinType = pin.type; hoveredPinData = pin.dataType;
                        anyNodeOrPinInteracted = true;
                    }
                    bool isCompat = _isDraggingWire && (node.id != _dragStartNodeId)
                                 && (pin.type != _dragStartPinType) && (pin.dataType == _dragStartDataType);
                    ImVec4 baseCol = PinColorLinear(pin.dataType);
                    if (_isDraggingWire && !isCompat && pin.id != _dragStartPinId) baseCol.w *= 0.28f;
                    ImU32 col = C::ToU32(baseCol);

                    if (isCompat) draw_list->AddCircle(pPos, 8.0f * _zoom, C::ToU32(C::GoldPrimary), 16, 1.6f);
                    if (pinHov)   draw_list->AddCircleFilled(pPos, 7.5f * _zoom, C::ToU32(C::GoldSubtle), 16);

                    if (pin.dataType == DataType::EXEC) {
                        float r = 4.6f * _zoom;
                        ImVec2 tri[3] = { ImVec2(pPos.x - r, pPos.y - r * 1.1f), ImVec2(pPos.x + r * 1.15f, pPos.y), ImVec2(pPos.x - r, pPos.y + r * 1.1f) };
                        if (pin.isConnected || pinHov) draw_list->AddTriangleFilled(tri[0], tri[1], tri[2], col);
                        else draw_list->AddTriangle(tri[0], tri[1], tri[2], col, 1.5f);
                    } else {
                        float r = 4.3f * _zoom;
                        if (pin.isConnected || pinHov) draw_list->AddCircleFilled(pPos, r, col, 16);
                        else draw_list->AddCircle(pPos, r, col, 16, 1.5f);
                    }

                    float pinFontSz = std::clamp(11.5f * _zoom, 7.5f, 18.0f);
                    ImFont* pf = ImGui::GetFont();
                    if (isInput) {
                        draw_list->AddText(pf, pinFontSz, ImVec2(pPos.x + 10.0f * _zoom, pPos.y - 6.0f * _zoom), C::ToU32(C::TextSecondary), pin.name.c_str());
                    } else {
                        ImVec2 tSz = pf->CalcTextSizeA(pinFontSz, FLT_MAX, 0.0f, pin.name.c_str());
                        draw_list->AddText(pf, pinFontSz, ImVec2(pPos.x - tSz.x - 10.0f * _zoom, pPos.y - 6.0f * _zoom), C::ToU32(C::TextSecondary), pin.name.c_str());
                    }

                    if (pinHov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                        if (io.KeyAlt) {
                            DisconnectPin(pin.id);
                        } else {
                            _isDraggingWire = true; _dragStartPinId = pin.id;
                            _dragStartNodeId = node.id; _dragStartPinType = pin.type; _dragStartDataType = pin.dataType;
                        }
                    }
                };
                for (auto& pin : node.inputs)  drawAndTestPin(pin, true);
                for (auto& pin : node.outputs) drawAndTestPin(pin, false);

                // Inline pin value editors (ZERO raw Checkbox — uses ToggleSwitch!)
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
                            UI::ToggleSwitch("##InB", &pin.defaultBool);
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

                // Node Dragging
                ImGui::PushID(static_cast<int>(node.id));
                ImGui::SetCursorScreenPos(nMin);
                ImGui::InvisibleButton("##NodeHdrHit", ImVec2(nMax.x - nMin.x, hdrPx));
                bool hdrClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                bool hdrActive  = ImGui::IsItemActive();
                if (ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;

                float insetX = 18.0f * _zoom;
                bool bodyClicked = false, bodyActive = false;
                if ((nMax.x - nMin.x) > insetX * 2.5f && (nMax.y - nMin.y) > hdrPx + 4.0f) {
                    ImGui::SetCursorScreenPos(ImVec2(nMin.x + insetX, nMin.y + hdrPx));
                    ImGui::InvisibleButton("##NodeBodyHit", ImVec2((nMax.x - nMin.x) - insetX * 2.0f, (nMax.y - nMin.y) - hdrPx));
                    bodyClicked = ImGui::IsItemClicked(ImGuiMouseButton_Left);
                    bodyActive  = ImGui::IsItemActive();
                    if (ImGui::IsItemHovered()) anyNodeOrPinInteracted = true;
                }

                if ((hdrClicked || bodyClicked) && !_isDraggingWire) {
                    if (io.KeyShift) ToggleNodeSelection(node.id);
                    else if (!IsNodeSelected(node.id)) SelectSingleNode(node.id);
                    else _selectedNodeId = node.id;
                }
                if ((hdrActive || bodyActive) && !_isDraggingWire && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
                    float dx = io.MouseDelta.x / _zoom;
                    float dy = io.MouseDelta.y / _zoom;
                    for (uint32_t sid : _selectedNodeIds) {
                        if (EditorNode* sn = FindNode(sid)) { sn->position.x += dx; sn->position.y += dy; }
                    }
                }
                ImGui::PopID();
            }

            // Live Dragging Bezier Wire
            if (_isDraggingWire) {
                NodePin* startPin = FindPin(_dragStartPinId);
                if (startPin) {
                    ImVec2 pStart = worldToScreen(startPin->canvasPosition);
                    ImVec2 pEnd   = io.MousePos;
                    ImVec2 a = (_dragStartPinType == PinType::OUTPUT) ? pStart : pEnd;
                    ImVec2 b = (_dragStartPinType == PinType::OUTPUT) ? pEnd   : pStart;
                    float dist = std::max(44.0f * _zoom, std::abs(b.x - a.x) * 0.48f);
                    ImVec2 cp1(a.x + dist, a.y), cp2(b.x - dist, b.y);
                    draw_list->AddBezierCubic(a, cp1, cp2, b, C::ToU32(C::GoldGlow), 5.0f * _zoom);
                    draw_list->AddBezierCubic(a, cp1, cp2, b, C::ToU32(PinColorLinear(_dragStartDataType)), 2.4f * _zoom);
                }
                if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                    if (hoveredPinId != 0 && hoveredPinNodeId != _dragStartNodeId && hoveredPinType != _dragStartPinType && hoveredPinData == _dragStartDataType) {
                        uint32_t outId = (_dragStartPinType == PinType::OUTPUT) ? _dragStartPinId : hoveredPinId;
                        uint32_t inId  = (_dragStartPinType == PinType::INPUT)  ? _dragStartPinId : hoveredPinId;
                        ConnectPins(outId, inId);
                    } else if (hoveredPinId == 0 && canvasHovered) {
                        _contextSpawnWorldPos = screenToWorld(io.MousePos);
                        _contextAutoConnectPinId = _dragStartPinId;
                        _contextAutoConnectPinType = _dragStartPinType;
                        _contextAutoConnectDataType = _dragStartDataType;
                        _contextSearch[0] = '\0';
                        _openContextMenu = true;
                    }
                    _isDraggingWire = false;
                }
            }

            // Interactive Minimap (Bottom-Right — Ref #5!)
            if (_showMinimap) {
                DrawInteractiveMinimap(draw_list, canvas_p0, canvas_p1, mmRects, mmWires, _scrolling, _zoom, minimapInteracted);
            }

            // Empty Canvas Click / Marquee Select
            if (canvasHovered && !_isDraggingWire && !anyNodeOrPinInteracted && !minimapInteracted && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                if (hoveredWireIdx >= 0) {
                    _selectedWireIndex = hoveredWireIdx;
                    _selectedNodeId = 0; _selectedNodeIds.clear();
                } else {
                    _selectedWireIndex = -1;
                    if (!io.KeyShift) { _selectedNodeId = 0; _selectedNodeIds.clear(); }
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
                            if (!(nMax.x < rMin.x || nMin.x > rMax.x || nMax.y < rMin.y || nMin.y > rMax.y) && !IsNodeSelected(node.id)) {
                                _selectedNodeIds.push_back(node.id);
                                _selectedNodeId = node.id;
                            }
                        }
                    }
                }
            }

            // Keyboard Shortcuts
            if ((canvasHovered || canvasFocused) && !io.WantTextInput) {
                if (ImGui::IsKeyPressed(ImGuiKey_Delete) || ImGui::IsKeyPressed(ImGuiKey_Backspace)) {
                    if (_selectedWireIndex >= 0) DeleteWireAt(static_cast<size_t>(_selectedWireIndex));
                    else if (!_selectedNodeIds.empty() || _selectedNodeId != 0) DeleteSelectedNodes();
                }
                if (io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D)) DuplicateSelectedNodes();
            }

            // Context Node Search Palette Popup (Clamped to Viewport WorkSize!)
            if (_openContextMenu) {
                ImGui::OpenPopup("##BPNodeSearchPalette");
                _openContextMenu = false;
            }
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
            ImVec2 vpWork = ImGui::GetMainViewport()->WorkSize;
            ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 220.0f), ImVec2(std::min(340.0f, vpWork.x * 0.45f), std::min(380.0f, vpWork.y * 0.65f)));
            if (ImGui::BeginPopup("##BPNodeSearchPalette")) {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::GoldPrimary, _contextAutoConnectPinId != 0 ? "ADD & AUTO-CONNECT NODE" : "ADD BLUEPRINT NODE");
                if (Theme::GetFonts().semibold) ImGui::PopFont();

                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(-FLT_MIN);
                bool enterPressed = ImGui::InputTextWithHint("##CtxSearch", "Search 42+ nodes...", _contextSearch, sizeof(_contextSearch), ImGuiInputTextFlags_EnterReturnsTrue);

                std::string cq = ToLowerCopy(_contextSearch);
                const BlueprintNodeTemplate* firstMatch = nullptr;
                auto spawnAndAutoWire = [&](const BlueprintNodeTemplate& tpl) {
                    EditorNode* created = CreateNodeFromRegistry(tpl.typeId, _contextSpawnWorldPos);
                    if (created && _contextAutoConnectPinId != 0) {
                        if (_contextAutoConnectPinType == PinType::OUTPUT) {
                            for (const auto& ip : created->inputs) {
                                if (ip.dataType == _contextAutoConnectDataType) { ConnectPins(_contextAutoConnectPinId, ip.id); break; }
                            }
                        } else {
                            for (const auto& op : created->outputs) {
                                if (op.dataType == _contextAutoConnectDataType) { ConnectPins(op.id, _contextAutoConnectPinId); break; }
                            }
                        }
                    }
                    _contextAutoConnectPinId = 0;
                    ImGui::CloseCurrentPopup();
                };

                ImGui::Separator();
                ImGui::BeginChild("##CtxNodeList", ImVec2(0.0f, 250.0f), false);
                for (const auto& cat : BlueprintRegistry::GetCategories()) {
                    std::vector<const BlueprintNodeTemplate*> catMatches;
                    for (const auto& tpl : BlueprintRegistry::GetAllTemplates()) {
                        if (tpl.category != cat) continue;
                        if (!cq.empty() && ToLowerCopy(tpl.title).find(cq) == std::string::npos && ToLowerCopy(tpl.category).find(cq) == std::string::npos) continue;
                        catMatches.push_back(&tpl);
                        if (!firstMatch) firstMatch = &tpl;
                    }
                    if (catMatches.empty()) continue;
                    ImGui::TextColored(C::GoldHover, "%s", cat.c_str());
                    for (const auto* tpl : catMatches) {
                        if (ImGui::Selectable(("  " + tpl->title + "##Ctx_" + tpl->typeId).c_str())) spawnAndAutoWire(*tpl);
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", tpl->description.c_str());
                    }
                    ImGui::Dummy(ImVec2(0.0f, 2.0f));
                }
                ImGui::EndChild();
                if (enterPressed && firstMatch) spawnAndAutoWire(*firstMatch);
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);
        } else {
            // ======================== BEHAVIOR TREE LIVE VISUAL DEBUGGER (Ref #5) ========================
            // 1. Draw Smooth Bezier Parent -> Child Edges
            for (size_t i = 0; i < btVisNodes.size(); ++i) {
                const auto& n = btVisNodes[i];
                if (n.parentIndex < 0 || n.parentIndex >= static_cast<int>(btVisNodes.size())) continue;
                const auto& par = btVisNodes[n.parentIndex];
                Vec2 wp1 = { par.pos.x + par.size.x, par.pos.y + par.size.y * 0.5f };
                Vec2 wp2 = { n.pos.x, n.pos.y + n.size.y * 0.5f };
                ImVec2 p1 = worldToScreen(wp1);
                ImVec2 p2 = worldToScreen(wp2);
                float dist = std::max(44.0f * activeZoom, std::abs(p2.x - p1.x) * 0.45f);
                ImVec2 cp1(p1.x + dist, p1.y), cp2(p2.x - dist, p2.y);

                ImVec4 wCol = (n.status == NodeDebugState::Active) ? C::GoldPrimary
                            : (n.status == NodeDebugState::Error)  ? C::Danger
                            : (n.status == NodeDebugState::Paused) ? C::Warning : C::BorderDefault;
                if (n.status == NodeDebugState::Active) {
                    draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(C::GoldGlow), 5.0f * activeZoom);
                }
                draw_list->AddBezierCubic(p1, cp1, cp2, p2, C::ToU32(wCol), 2.2f * activeZoom);

                // [OLD CODE] if (_liveDebugActive && n.status == NodeDebugState::Active) {
                // [FIX-13] Animate BT wire pulse ONLY when Play Mode is running on a real live BT agent!
                if (_playModeRunning && _liveDebugActive && btInst != nullptr && n.status == NodeDebugState::Active) {
                    float pt = fmodf(animTime * 0.7f + static_cast<float>(i) * 0.23f, 1.0f);
                    draw_list->AddCircleFilled(EvalCubicBezier(p1, cp1, cp2, p2, pt), 3.4f * activeZoom, C::ToU32(C::GoldHover), 12);
                }
                mmWires.push_back({ wp1, wp2, wCol });
            }

            // 2. Draw BT Live Nodes
            for (size_t i = 0; i < btVisNodes.size(); ++i) {
                const auto& n = btVisNodes[i];
                ImVec2 nMin = worldToScreen(n.pos);
                ImVec2 nMax = worldToScreen({ n.pos.x + n.size.x, n.pos.y + n.size.y });
                float hdrPx = 28.0f * activeZoom;
                bool sel = (_btSelectedNodeName == n.title);

                draw_list->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f),
                                         C::ToU32(C::Hex(0x000000, 0.55f)), 6.0f * activeZoom);
                draw_list->AddRectFilled(nMin, nMax, C::ToU32(C::ModalBg), 6.0f * activeZoom);

                ImVec4 hdrCol = (n.status == NodeDebugState::Active) ? C::Hex(0x163829, 0.92f)
                              : (n.status == NodeDebugState::Error)  ? C::Hex(0x4A1A1A, 0.92f)
                              : (n.status == NodeDebugState::Paused) ? C::Hex(0x453512, 0.92f) : C::NodeFlowHdr;
                draw_list->AddRectFilled(nMin, ImVec2(nMax.x, nMin.y + hdrPx), C::ToU32(hdrCol), 6.0f * activeZoom, ImDrawFlags_RoundCornersTop);
                draw_list->AddLine(ImVec2(nMin.x + 1.0f, nMin.y + hdrPx), ImVec2(nMax.x - 1.0f, nMin.y + hdrPx), C::ToU32(C::BorderDefault), 1.0f);

                ImVec4 bdrCol = (n.status == NodeDebugState::Active) ? C::Success
                              : (n.status == NodeDebugState::Error)  ? C::Danger
                              : (n.status == NodeDebugState::Paused) ? C::Warning
                              : (sel ? C::GoldPrimary : C::BorderDefault);
                if (n.status != NodeDebugState::None) {
                    draw_list->AddRect(ImVec2(nMin.x - 2.0f, nMin.y - 2.0f), ImVec2(nMax.x + 2.0f, nMax.y + 2.0f),
                                       C::ToU32(ImVec4(bdrCol.x, bdrCol.y, bdrCol.z, 0.28f)), 8.0f * activeZoom, 0, 3.0f);
                }
                draw_list->AddRect(nMin, nMax, C::ToU32(bdrCol), 6.0f * activeZoom, 0, n.status != NodeDebugState::None ? 1.8f : 1.0f);

                ImFont* hf = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
                float titleSz = std::clamp(13.0f * activeZoom, 8.0f, 19.0f);
                draw_list->AddText(hf, titleSz, ImVec2(nMin.x + 10.0f * activeZoom, nMin.y + 6.0f * activeZoom),
                                   C::ToU32(C::TextPrimary), n.title.c_str());

                if (n.status == NodeDebugState::Active)      DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * activeZoom, nMin.y + 5.0f * activeZoom), "ACTIVE", C::Success, activeZoom);
                else if (n.status == NodeDebugState::Error)  DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * activeZoom, nMin.y + 5.0f * activeZoom), "ERROR",  C::Danger,  activeZoom);
                else if (n.status == NodeDebugState::Paused) DrawStatusPill(draw_list, ImVec2(nMax.x - 6.0f * activeZoom, nMin.y + 5.0f * activeZoom), "PAUSED", C::Warning, activeZoom);

                char metaBuf[64];
                snprintf(metaBuf, sizeof(metaBuf), "<%s>  |  Ticks: %llu", n.nodeType.c_str(), static_cast<unsigned long long>(n.ticks));
                draw_list->AddText(ImGui::GetFont(), std::clamp(11.0f * activeZoom, 7.5f, 16.0f),
                                   ImVec2(nMin.x + 10.0f * activeZoom, nMin.y + hdrPx + 12.0f * activeZoom),
                                   C::ToU32(C::TextSecondary), metaBuf);

                ImGui::PushID(static_cast<int>(i) + 5000);
                ImGui::SetCursorScreenPos(nMin);
                if (ImGui::InvisibleButton("##BTNodeHit", ImVec2(nMax.x - nMin.x, nMax.y - nMin.y))) {
                    _btSelectedNodeName = n.title;
                }
                ImGui::PopID();

                mmRects.push_back({ n.pos, n.size, bdrCol });
            }

            if (_showMinimap) {
                DrawInteractiveMinimap(draw_list, canvas_p0, canvas_p1, mmRects, mmWires, _btScrolling, _btZoom, minimapInteracted);
            }
        }

        // Bottom-left Compact Canvas Hint Bar
        draw_list->AddText(ImVec2(canvas_p0.x + 10.0f, canvas_p1.y - 18.0f), C::ToU32(C::TextMuted),
            _graphViewMode == 0
                ? "RMB: Add Node | Drag Pin: Wire | Alt+Click: Sever | Wheel: Zoom | Drag Minimap: Pan"
                : "Green: ACTIVE | Red: ERROR | Gold: PAUSED/RUN | Wheel: Zoom | Drag Minimap: Pan");

        ImGui::SetCursorScreenPos(canvas_p0);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        draw_list->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // --- 4. RIGHT SIDEBAR: NODE DETAILS & LIVE DEBUGGER CONTROLS (Ref #5) ---
    if (rightPanelW > 0.0f) {
        ImGui::SameLine(0.0f, 0.0f);
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##BPInspector", ImVec2(rightPanelW, bodyH), true);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Node Details");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            if (_graphViewMode == 0) {
                EditorNode* selNode = (_selectedNodeId != 0) ? FindNode(_selectedNodeId) : nullptr;
                if (selNode) {
                    if (UI::ComponentCardBegin("NDMeta", UI::Icons::Code, "Node Identity", nullptr, nullptr, true)) {
                        if (UI::BeginPropertyTable("##NDMetaTbl")) {
                            UI::PropertyRow("Name");
                            char titleBuf[96] = {};
                            std::strncpy(titleBuf, selNode->title.c_str(), sizeof(titleBuf) - 1);
                            if (ImGui::InputText("##NDTitle", titleBuf, sizeof(titleBuf))) selNode->title = titleBuf;

                            UI::PropertyRow("Class");
                            ImGui::TextColored(C::GoldHover, "%s", selNode->category.empty() ? "Blueprint" : selNode->category.c_str());

                            UI::PropertyRow("Position");
                            float pos[2] = { selNode->position.x, selNode->position.y };
                            if (ImGui::DragFloat2("##NDPos", pos, 1.0f, -4000.0f, 4000.0f, "%.0f")) {
                                selNode->position.x = pos[0]; selNode->position.y = pos[1];
                            }
                            UI::EndPropertyTable();
                        }
                    }
                    UI::ComponentCardEnd();

                    if (UI::ComponentCardBegin("NDDebug", UI::Icons::Sparkle, "Live Debugger", nullptr, nullptr, true)) {
                        if (UI::BeginPropertyTable("##NDDbgTbl")) {
                            UI::PropertyRow("Breakpoint");
                            UI::ToggleSwitch("##NDBrk", &selNode->hasBreakpoint);

                            UI::PropertyRow("Status");
                            const char* stNames[] = { "Auto", "Active (Green)", "Error (Red)", "Paused (Gold)" };
                            int stIdx = static_cast<int>(selNode->debugState);
                            if (ImGui::Combo("##NDSt", &stIdx, stNames, 4)) {
                                selNode->debugState = static_cast<NodeDebugState>(stIdx);
                            }
                            UI::EndPropertyTable();
                        }
                    }
                    UI::ComponentCardEnd();

                    if (UI::ComponentCardBegin("NDPins", UI::Icons::Layers, "Inputs & Outputs", nullptr, nullptr, true)) {
                        if (UI::BeginPropertyTable("##NDPinTbl")) {
                            for (auto& p : selNode->inputs) {
                                ImGui::PushID(static_cast<int>(p.id));
                                UI::PropertyRow(p.name.c_str());
                                if (p.isConnected) {
                                    if (UI::SecondaryButton("Sever", ImVec2(-FLT_MIN, 20.0f))) DisconnectPin(p.id);
                                } else if (p.dataType == DataType::FLOAT) {
                                    ImGui::DragFloat("##DefF", &p.defaultFloat, 0.1f, -9999.0f, 9999.0f, "%.3f");
                                } else if (p.dataType == DataType::VECTOR3) {
                                    ImGui::DragFloat3("##DefV", p.defaultVec3, 0.1f, -999.0f, 999.0f, "%.1f");
                                } else if (p.dataType == DataType::BOOL) {
                                    UI::ToggleSwitch("##DefB", &p.defaultBool);
                                } else if (p.dataType == DataType::STRING) {
                                    char sb[128] = {};
                                    std::strncpy(sb, p.defaultString.c_str(), sizeof(sb) - 1);
                                    if (ImGui::InputText("##DefS", sb, sizeof(sb))) p.defaultString = sb;
                                } else {
                                    ImGui::TextColored(C::TextMuted, "%s", PinTypeShortName(p.dataType));
                                }
                                ImGui::PopID();
                            }
                            UI::EndPropertyTable();
                        }
                    }
                    UI::ComponentCardEnd();

                    if (UI::OutlineButton("Duplicate (Ctrl+D)", ImVec2(-FLT_MIN, 25.0f), false)) DuplicateSelectedNodes();
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    if (UI::DangerButton("Delete Node (Del)", ImVec2(-FLT_MIN, 25.0f))) DeleteSelectedNodes();
                } else if (_selectedWireIndex >= 0 && static_cast<size_t>(_selectedWireIndex) < _wires.size()) {
                    ImGui::TextColored(C::GoldPrimary, "Selected Wire #%d", _selectedWireIndex);
                    ImGui::Dummy(ImVec2(0.0f, 6.0f));
                    if (UI::DangerButton("Delete Wire (Del)", ImVec2(-FLT_MIN, 26.0f))) {
                        DeleteWireAt(static_cast<size_t>(_selectedWireIndex));
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "Click any node to edit properties, set breakpoints, or test live debugger states.");
                    ImGui::Dummy(ImVec2(0.0f, 8.0f));
                    ImGui::TextColored(C::GoldHover, "Compile Status:");
                    ImGui::TextWrapped("%s", _compileStatusMsg.c_str());
                }
            } else {
                // Behavior Tree Node Details
                const BTVisualNode* selBT = nullptr;
                for (const auto& n : btVisNodes) {
                    if (n.title == _btSelectedNodeName) { selBT = &n; break; }
                }
                if (!selBT && !btVisNodes.empty()) selBT = &btVisNodes[0];

                if (selBT && UI::ComponentCardBegin("BTDetCard", UI::Icons::Graph, "Selected BT Node", nullptr, nullptr, true)) {
                    if (UI::BeginPropertyTable("##BTDetTbl")) {
                        UI::PropertyRow("Name");
                        ImGui::TextColored(C::TextPrimary, "%s", selBT->title.c_str());
                        UI::PropertyRow("Type");
                        ImGui::TextColored(C::GoldHover, "%s", selBT->nodeType.c_str());
                        UI::PropertyRow("Ticks");
                        ImGui::TextColored(C::TextSecondary, "%llu", static_cast<unsigned long long>(selBT->ticks));
                        UI::PropertyRow("Status");
                        if (selBT->status == NodeDebugState::Active)      UI::DrawBadge("ACTIVE", C::Success);
                        else if (selBT->status == NodeDebugState::Error)  UI::DrawBadge("ERROR",  C::Danger);
                        else if (selBT->status == NodeDebugState::Paused) UI::DrawBadge("PAUSED", C::Warning);
                        else                                              UI::DrawBadge("IDLE",   C::TextMuted);
                        UI::EndPropertyTable();
                    }
                }
                if (selBT) UI::ComponentCardEnd();

                const auto& tel = nai.GetTelemetry();
                if (UI::ComponentCardBegin("BTTelCard", UI::Icons::Sparkle, "NAI Telemetry", nullptr, nullptr, true)) {
                    ImGui::TextColored(C::TextSecondary, "Active Trees: %u", tel.activeAgentTrees);
                    ImGui::TextColored(C::Success, "ML Avg: %.2f us/infer", tel.avgInferenceUs);
                    ImGui::TextColored(C::GoldHover, "P:%u C:%u F:%u G:%u",
                        tel.countPatrol, tel.countChase, tel.countFlee, tel.countGuard);
                }
                UI::ComponentCardEnd();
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

} // namespace Cogent::Editor::UI
