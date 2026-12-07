#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

namespace {

const char* ActorTypeIcon(const GameObject& obj) {
    if (obj.isLight) return Icons::Light;
    if (obj.skeleton.enabled) return Icons::Person;
    if (obj.aiAgent.enabled || obj.aiAgent.isAITarget) return Icons::Graph;
    if (obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water) return Icons::Water;
    if (obj.wind.enabled) return Icons::Wind;
    if (obj.audio.enabled) return Icons::Audio;
    return Icons::Cube;
}

std::string LowerCopy(const std::string& s) {
    std::string r = s;
    for (char& ch : r) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return r;
}

} // namespace

void EditorUI::RenderHierarchy(std::vector<GameObject>& objects, int& selectedIndex, Camera& camera, std::function<void(int)> onSpawn) {
    ImGui::SetNextWindowSizeConstraints(ImVec2(220.0f, 180.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Scene Hierarchy", &settings.panelHierarchy, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    // Header Row: Search + Quick Add Actor Popup
    float addBtnW = 30.0f;
    ImGui::SetNextItemWidth(std::max(80.0f, ImGui::GetContentRegionAvail().x - addBtnW - 6.0f));
    ImGui::InputTextWithHint("##HierSearch", "\xEE\x9C\xA1  Search actors...", hierarchySearchBuffer, sizeof(hierarchySearchBuffer));
    ImGui::SameLine(0.0f, 6.0f);
    if (Cogent::UI::OutlineButton(Icons::Plus, ImVec2(addBtnW, 24.0f), false)) {
        ImGui::OpenPopup("##HierAddPopup");
    }

    // Compact Type Filter Strip
    static int hierFilter = 0; // 0=All, 1=Lights, 2=Rigs, 3=AI
    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    const char* flts[4] = { "All", "Light", "Rig", "AI" };
    for (int f = 0; f < 4; ++f) {
        if (f > 0) ImGui::SameLine(0.0f, 4.0f);
        if (Cogent::UI::PresetChip(flts[f], hierFilter == f)) hierFilter = f;
    }
    ImGui::Separator();

    // Context Add Actor Popup
    ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    if (ImGui::BeginPopup("##HierAddPopup")) {
        ImGui::TextColored(C::GoldPrimary, "ADD ACTOR");
        ImGui::Separator();
        if (onSpawn) {
            if (ImGui::MenuItem("Cube"))     { PushUndoState(objects); onSpawn(MESH_CUBE); sceneDirty = true; }
            if (ImGui::MenuItem("Sphere"))   { PushUndoState(objects); onSpawn(MESH_SPHERE); sceneDirty = true; }
            if (ImGui::MenuItem("Capsule"))  { PushUndoState(objects); onSpawn(MESH_CAPSULE); sceneDirty = true; }
            if (ImGui::MenuItem("Plane"))    { PushUndoState(objects); onSpawn(MESH_PLANE); sceneDirty = true; }
            if (ImGui::MenuItem("Cylinder")) { PushUndoState(objects); onSpawn(MESH_CYLINDER); sceneDirty = true; }
            if (ImGui::MenuItem("Empty Actor")) { PushUndoState(objects); onSpawn(MESH_EMPTY); sceneDirty = true; }
            ImGui::Separator();
            if (ImGui::BeginMenu("Light")) {
                if (ImGui::MenuItem("Directional Light (Sun)")) { PushUndoState(objects); onSpawn(SPAWN_LIGHT_DIRECTIONAL); sceneDirty = true; }
                if (ImGui::MenuItem("Point Light"))             { PushUndoState(objects); onSpawn(SPAWN_LIGHT_POINT); sceneDirty = true; }
                if (ImGui::MenuItem("Spot Light"))              { PushUndoState(objects); onSpawn(SPAWN_LIGHT_SPOT); sceneDirty = true; }
                if (ImGui::MenuItem("Area Light"))              { PushUndoState(objects); onSpawn(SPAWN_LIGHT_AREA); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Environment")) {
                if (ImGui::MenuItem("Water Volume (Buoyancy + RT)")) { PushUndoState(objects); onSpawn(SPAWN_WATER_VOLUME); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Effects")) {
                if (ImGui::MenuItem("VFX Particle Emitter (GPU)")) { PushUndoState(objects); onSpawn(SPAWN_VFX_EMITTER); sceneDirty = true; }
                ImGui::EndMenu();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);

    // Single Scrollable Tree Body (Zero H-Scrollbar!)
    ImGui::BeginChild("##HierTreeScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    {
        std::string query = LowerCopy(hierarchySearchBuffer);
        auto passesFilter = [&](const GameObject& o) -> bool {
            if (hierFilter == 1 && !o.isLight) return false;
            if (hierFilter == 2 && !o.skeleton.enabled && o.bodyPartRole == BodyPartRole::None) return false;
            if (hierFilter == 3 && !o.aiAgent.enabled && !o.aiAgent.isAITarget) return false;
            if (!query.empty() && LowerCopy(o.name).find(query) == std::string::npos) return false;
            return true;
        };

        // Render root nodes (or flat list when searching/filtering)
        bool flatMode = (!query.empty() || hierFilter != 0);
        for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
            if (flatMode) {
                if (!passesFilter(objects[i])) continue;
                RenderHierarchyNode(objects, i, selectedIndex, camera);
            } else {
                if (objects[i].parentId == -1) {
                    RenderHierarchyNode(objects, i, selectedIndex, camera);
                }
            }
        }
    }
    ImGui::EndChild();
    ImGui::End();
}

void EditorUI::RenderHierarchyNode(std::vector<GameObject>& objects, int index, int& selectedIndex, Camera& camera) {
    if (index < 0 || index >= static_cast<int>(objects.size())) return;
    auto& obj = objects[index];

    // Check if this actor has children
    std::vector<int> children;
    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (i != index && objects[i].parentId == obj.id) children.push_back(i);
    }

    ImGui::PushID(obj.id);
    const bool isSel = IsActorSelected(index, selectedIndex);
    const float rowH = 24.0f;
    const float availW = ImGui::GetContentRegionAvail().x;
    ImVec2 rMin = ImGui::GetCursorScreenPos();
    ImVec2 rMax(rMin.x + availW, rMin.y + rowH);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    if (isSel) {
        dl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 3.0f);
        dl->AddRect(rMin, rMax, C::ToU32(C::GoldBorderSoft), 3.0f, 0, 1.0f);
        Theme::DrawGoldLeftBar(dl, rMin, rMax, 2.5f);
    }

    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
    if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (isSel) flags |= ImGuiTreeNodeFlags_Selected;

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, C::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, C::GoldSubtle);

    char lbl[160];
    snprintf(lbl, sizeof(lbl), "%s  %s", ActorTypeIcon(obj), obj.name.c_str());
    bool opened = false;
    if (hierarchyRenamingIndex == index) {
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();
        ImGui::SetNextItemWidth(std::max(80.0f, availW - 32.0f));
        if (ImGui::IsWindowAppearing() || ImGui::IsKeyPressed(ImGuiKey_F2)) ImGui::SetKeyboardFocusHere();
        bool commit = ImGui::InputText("##HierInlineRename", hierarchyRenameBuffer, sizeof(hierarchyRenameBuffer),
                                       ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_AutoSelectAll);
        if (commit || (!ImGui::IsItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left))) {
            std::string trimmed(hierarchyRenameBuffer);
            if (!trimmed.empty()) {
                obj.name = trimmed;
                sceneDirty = true;
            }
            hierarchyRenamingIndex = -1;
        } else if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            hierarchyRenamingIndex = -1;
        }
    } else {
        opened = ImGui::TreeNodeEx("##Node", flags, "%s", lbl);
        ImGui::PopStyleColor(3);
        ImGui::PopStyleVar();

        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
            if (ImGui::GetIO().KeyShift) ToggleMultiSelect(index, selectedIndex);
            else {
                selectedIndex = index;
                selectedIndices = { index };
            }
        }
        if (isSel && ImGui::IsWindowFocused() && ImGui::IsKeyPressed(ImGuiKey_F2)) {
            hierarchyRenamingIndex = index;
            snprintf(hierarchyRenameBuffer, sizeof(hierarchyRenameBuffer), "%s", obj.name.c_str());
        }
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
            glm::vec3 pos = glm::vec3(obj.model[3]);
            camera.position = pos - camera.front * 6.0f + glm::vec3(0.0f, 0.0f, 1.5f);
        }

        // Inline Eye Visibility Toggle aligned right
        ImGui::SameLine(std::max(120.0f, availW - 22.0f));
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
        ImGui::PushStyleColor(ImGuiCol_Text, obj.visible ? C::TextSecondary : C::TextMuted);
        if (ImGui::SmallButton(Icons::Eye)) {
            obj.visible = !obj.visible;
            sceneDirty = true;
        }
        ImGui::PopStyleColor(3);

        // Context menu (Fix-19: Duplicate, Rename, Focus, Visibility, Delete)
        if (ImGui::BeginPopupContextItem("##HierCtx")) {
            if (ImGui::MenuItem("Duplicate (Ctrl+D)")) {
                pendingHierarchyDupIndex = index;
            }
            if (ImGui::MenuItem("Rename (F2)")) {
                hierarchyRenamingIndex = index;
                snprintf(hierarchyRenameBuffer, sizeof(hierarchyRenameBuffer), "%s", obj.name.c_str());
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Focus Camera")) {
                glm::vec3 pos = glm::vec3(obj.model[3]);
                camera.position = pos - camera.front * 6.0f + glm::vec3(0.0f, 0.0f, 1.5f);
            }
            if (ImGui::MenuItem("Toggle Visibility")) {
                obj.visible = !obj.visible;
                sceneDirty = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete (Del)")) {
                pendingHierarchyDeleteIndex = index;
            }
            ImGui::EndPopup();
        }
    }

    if (opened && !children.empty()) {
        for (int cIdx : children) {
            RenderHierarchyNode(objects, cIdx, selectedIndex, camera);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}
