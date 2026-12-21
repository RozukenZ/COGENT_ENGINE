#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <functional>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

namespace {

const char* ActorTypeIcon(const GameObject& obj) {
    if (obj.hasUIWidget) return Icons::Layers;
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

// [FIX-45] Per-bone Physics Tag colors & short badges inside Hierarchy Armature tree
ImVec4 BoneTagTextColor(BonePhysicsTag tag) {
    switch (tag) {
        case BonePhysicsTag::Hair:     return C::Hex(0x38BDF8);
        case BonePhysicsTag::Cloth:    return C::Hex(0xE879F9);
        case BonePhysicsTag::Skirt:    return C::Hex(0xEC4899);
        case BonePhysicsTag::Ribbon:   return C::Hex(0xFACC15);
        case BonePhysicsTag::SoftBody: return C::Hex(0xFB923C);
        case BonePhysicsTag::Collider: return C::Hex(0x22C55E);
        default:                       return C::TextSecondary;
    }
}

const char* BoneTagBadge(BonePhysicsTag tag) {
    switch (tag) {
        case BonePhysicsTag::Hair:     return " [Hair]";
        case BonePhysicsTag::Cloth:    return " [Cloth]";
        case BonePhysicsTag::Skirt:    return " [Skirt]";
        case BonePhysicsTag::Ribbon:   return " [Ribbon]";
        case BonePhysicsTag::SoftBody: return " [Soft]";
        case BonePhysicsTag::Collider: return " [Col]";
        default:                       return "";
    }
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
    static int hierFilter = 0; // 0=All, 1=Lights, 2=Rigs, 3=AI, 4=UI
    ImGui::Dummy(ImVec2(0.0f, 2.0f));
    const char* flts[5] = { "All", "Light", "Rig", "AI", "UI" };
    for (int f = 0; f < 5; ++f) {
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
            if (ImGui::MenuItem("2D Sprite / Flipbook")) { PushUndoState(objects); onSpawn(SPAWN_SPRITE_2D); sceneDirty = true; }
            if (ImGui::MenuItem("2D Tilemap (47-Tile Auto-Tile)")) { PushUndoState(objects); onSpawn(SPAWN_TILEMAP_2D); sceneDirty = true; }
            if (ImGui::MenuItem("Empty Actor")) { PushUndoState(objects); onSpawn(MESH_EMPTY); sceneDirty = true; }
            ImGui::Separator();
            if (ImGui::BeginMenu("Light")) {
                if (ImGui::MenuItem("Directional Light (Sun)")) { PushUndoState(objects); onSpawn(SPAWN_LIGHT_DIRECTIONAL); sceneDirty = true; }
                if (ImGui::MenuItem("Point Light"))             { PushUndoState(objects); onSpawn(SPAWN_LIGHT_POINT); sceneDirty = true; }
                if (ImGui::MenuItem("Spot Light"))              { PushUndoState(objects); onSpawn(SPAWN_LIGHT_SPOT); sceneDirty = true; }
                if (ImGui::MenuItem("Area Light"))              { PushUndoState(objects); onSpawn(SPAWN_LIGHT_AREA); sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("2D Light (Visibility Shadows)")) { PushUndoState(objects); onSpawn(SPAWN_LIGHT_2D); sceneDirty = true; }
                if (ImGui::MenuItem("2D Shadow Caster Wall"))         { PushUndoState(objects); onSpawn(SPAWN_SHADOW_CASTER_2D); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Environment")) {
                if (ImGui::MenuItem("Water Volume (Buoyancy + RT)"))   { PushUndoState(objects); onSpawn(SPAWN_WATER_VOLUME);     sceneDirty = true; }
                if (ImGui::MenuItem("Post-Process Volume (AAA Stack)")) { PushUndoState(objects); onSpawn(SPAWN_POST_PROCESS_VOL); sceneDirty = true; }
                if (ImGui::MenuItem("Spline Path / Road Mesh"))        { PushUndoState(objects); onSpawn(SPAWN_SPLINE_ACTOR);     sceneDirty = true; }
                if (ImGui::MenuItem("Instanced Foliage Patch (24x)"))  { PushUndoState(objects); onSpawn(SPAWN_FOLIAGE_PATCH);    sceneDirty = true; }
                if (ImGui::MenuItem("WFC Modular Dungeon (16x16)"))    { PushUndoState(objects); onSpawn(SPAWN_WFC_DUNGEON);      sceneDirty = true; }
                if (ImGui::MenuItem("Voxel Cave (Marching Cubes)"))    { PushUndoState(objects); onSpawn(SPAWN_VOXEL_CAVE);       sceneDirty = true; }
                if (ImGui::MenuItem("Procedural Tree"))                { PushUndoState(objects); onSpawn(SPAWN_PROCEDURAL_TREE);  sceneDirty = true; }
                ImGui::Separator();
                if (ImGui::MenuItem("XPBD Cloth / Flag (16x16)"))      { PushUndoState(objects); onSpawn(SPAWN_XPBD_CLOTH);       sceneDirty = true; }
                if (ImGui::MenuItem("XPBD Soft Body Cube (Tet)"))      { PushUndoState(objects); onSpawn(SPAWN_XPBD_SOFTBODY);    sceneDirty = true; }
                if (ImGui::MenuItem("3D Vehicle Preset (Pacejka)"))    { PushUndoState(objects); onSpawn(SPAWN_VEHICLE_3D);       sceneDirty = true; }
                if (ImGui::MenuItem("3D Parkour Character + Stairs"))  { PushUndoState(objects); onSpawn(SPAWN_CHAR_3D_PARKOUR);  sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Camera")) {
                if (ImGui::MenuItem("Virtual Camera (Cinemachine)"))    { PushUndoState(objects); onSpawn(SPAWN_VIRTUAL_CAMERA); sceneDirty = true; }
                if (ImGui::MenuItem("2D Pixel-Perfect Camera (Fix-81)")) { PushUndoState(objects); onSpawn(SPAWN_CAMERA_2D);      sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Effects")) {
                if (ImGui::MenuItem("VFX Particle Emitter (GPU)")) { PushUndoState(objects); onSpawn(SPAWN_VFX_EMITTER);    sceneDirty = true; }
                if (ImGui::MenuItem("Deferred Decal Box"))         { PushUndoState(objects); onSpawn(SPAWN_DEFERRED_DECAL); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("Audio")) {
                if (ImGui::MenuItem("Audio Reverb Zone (Schroeder DSP)")) { PushUndoState(objects); onSpawn(SPAWN_AUDIO_REVERB_ZONE); sceneDirty = true; }
                ImGui::EndMenu();
            }
            if (ImGui::BeginMenu("UI")) {
                if (ImGui::MenuItem("UI Canvas"))       { PushUndoState(objects); onSpawn(SPAWN_UI_CANVAS);   sceneDirty = true; }
                if (ImGui::MenuItem("UI Text"))         { PushUndoState(objects); onSpawn(SPAWN_UI_TEXT);     sceneDirty = true; }
                if (ImGui::MenuItem("UI Button"))       { PushUndoState(objects); onSpawn(SPAWN_UI_BUTTON);   sceneDirty = true; }
                if (ImGui::MenuItem("UI Shape / Panel")){ PushUndoState(objects); onSpawn(SPAWN_UI_SHAPE);    sceneDirty = true; }
                if (ImGui::MenuItem("UI Image"))        { PushUndoState(objects); onSpawn(SPAWN_UI_IMAGE);    sceneDirty = true; }
                if (ImGui::MenuItem("UI Progress Bar")) { PushUndoState(objects); onSpawn(SPAWN_UI_PROGRESS); sceneDirty = true; }
                ImGui::EndMenu();
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Instantiate Prefab (.cprefab)...")) {
                pendingInstantiatePrefab = true;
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
            if (hierFilter == 4 && !o.hasUIWidget) return false;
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

    // Check if this actor has child GameObjects, multi-SubMesh parts, or a Skeleton Armature (Fix-45!)
    std::vector<int> children;
    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (i != index && objects[i].parentId == obj.id) children.push_back(i);
    }

    const Model* modelPtr = (sceneMeshes && obj.meshID >= 0 && obj.meshID < static_cast<int>(sceneMeshes->size()))
        ? &(*sceneMeshes)[static_cast<size_t>(obj.meshID)] : nullptr;
    const bool hasSubMeshes = (modelPtr != nullptr) &&
        (modelPtr->getSubMeshes().size() > 1 || (!obj.meshAssetPath.empty() && !modelPtr->getSubMeshes().empty()));
    const bool hasArmature  = (obj.skeleton.enabled && !obj.skeleton.bones.empty());
    const bool hasExpandable = !children.empty() || hasSubMeshes || hasArmature;

    ImGui::PushID(obj.id);
    const bool isSubItemSel = (selectedSubMeshActorId == obj.id && selectedSubMeshIndex >= 0) ||
                              (selectedBoneActorId == obj.id && selectedBoneIndex >= 0);
    const bool isSel = IsActorSelected(index, selectedIndex) && !isSubItemSel;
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
    // [OLD CODE] if (children.empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (!hasExpandable) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (isSel) flags |= ImGuiTreeNodeFlags_Selected;

    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(4.0f, 3.0f));
    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, C::HoverNeutral);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, C::GoldSubtle);

    char lbl[192];
    if (obj.attachedBoneParentId >= 0 && obj.attachedBoneIndex >= 0) {
        snprintf(lbl, sizeof(lbl), "%s  %s [Socket]", ActorTypeIcon(obj), obj.name.c_str());
    } else {
        snprintf(lbl, sizeof(lbl), "%s  %s", ActorTypeIcon(obj), obj.name.c_str());
    }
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
                selectedSubMeshActorId = -1;
                selectedSubMeshIndex   = -1;
                selectedBoneActorId    = -1;
                selectedBoneIndex      = -1;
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

        // [FIX-51] Drag source so any Hierarchy actor can be dragged directly into Skeleton & Import Studio to rig!
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            ImGui::SetDragDropPayload("COGENT_HIERARCHY_ACTOR", &index, sizeof(int));
            ImGui::TextColored(C::GoldHover, "%s  %s (Drop in Rig Studio)", ActorTypeIcon(obj), obj.name.c_str());
            ImGui::EndDragDropSource();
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
            if (ImGui::MenuItem("Save as Prefab (.cprefab)...")) {
                pendingSavePrefabActorIdx = index;
            }
            if (obj.meshID >= 0 || obj.skeleton.enabled) {
                if (ImGui::MenuItem("Cook Binary Asset (.cmesh / .crig / .canim)")) {
                    pendingCookBinaryAssetActorIdx = index;
                }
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
            if (hasSubMeshes && obj.hasAnyHiddenSubMesh(modelPtr->getSubMeshes().size())) {
                if (ImGui::MenuItem("Show All SubMesh Parts")) {
                    obj.subMeshVisible.assign(modelPtr->getSubMeshes().size(), 1u);
                    sceneDirty = true;
                }
            }
            if (hasSubMeshes && obj.hasAnyRemovedSubMesh(modelPtr->getSubMeshes().size())) {
                char restLbl[80];
                snprintf(restLbl, sizeof(restLbl), "Restore Removed SubMeshes (%zu)", obj.countRemovedSubMeshes(modelPtr->getSubMeshes().size()));
                if (ImGui::MenuItem(restLbl)) {
                    PushUndoState(objects);
                    obj.restoreAllRemovedSubMeshes();
                    sceneDirty = true;
                    PushToast("SubMeshes Restored", obj.name, 0);
                }
            }
            if (obj.meshID >= 0 || obj.skeleton.enabled) {
                ImGui::Separator();
                if (ImGui::MenuItem("Send to Rig & Animation Studio")) {
                    selectedIndex          = index;
                    selectedIndices        = { index };
                    selectedSubMeshActorId = -1;
                    selectedSubMeshIndex   = -1;
                    selectedBoneActorId    = -1;
                    selectedBoneIndex      = -1;
                    if (!obj.skeleton.enabled || obj.skeleton.bones.empty()) {
                        int bCnt = Cogent::Animation::SkeletonSystem::AttachRigFromMesh(obj, sceneMeshes);
                        PushToast("Rig Attached", obj.name + " (" + std::to_string(bCnt) + " bones)", 0);
                        sceneDirty = true;
                    }
                    settings.panelCharacterStudio = true;
                    characterStudioTab = 0;
                    ImGui::SetWindowFocus("Character & Animation Studio");
                }
            }
            if (obj.meshID >= 0) {
                if (ImGui::MenuItem("Remove Mesh Component")) {
                    PushUndoState(objects);
                    obj.meshID = MESH_EMPTY;
                    obj.meshAssetPath.clear();
                    obj.subMeshVisible.clear();
                    obj.subMeshRemoved.clear();
                    obj.subMeshMaterialOverride.clear();
                    if (selectedSubMeshActorId == obj.id) { selectedSubMeshActorId = -1; selectedSubMeshIndex = -1; }
                    sceneDirty = true;
                    PushToast("Mesh Removed", obj.name + " (Ctrl+Z to undo)", 0);
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Delete (Del)")) {
                pendingHierarchyDeleteIndex = index;
            }
            ImGui::EndPopup();
        }
    }

    if (opened && hasExpandable) {
        // [FIX-45 / FIX-51] 1. Unity-Style Sub-Group: Meshes & Materials (respects non-destructive Remove SubMesh Part!)
        if (hasSubMeshes) {
            const auto& subs = modelPtr->getSubMeshes();
            const size_t remCnt = obj.countRemovedSubMeshes(subs.size());
            char meshGrpLbl[96];
            if (remCnt > 0) {
                snprintf(meshGrpLbl, sizeof(meshGrpLbl), "%s  Meshes & Materials (%zu/%zu)##MeshGrp", Icons::Cube, subs.size() - remCnt, subs.size());
            } else {
                snprintf(meshGrpLbl, sizeof(meshGrpLbl), "%s  Meshes & Materials (%zu)##MeshGrp", Icons::Cube, subs.size());
            }
            ImGuiTreeNodeFlags grpFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
            ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
            bool meshGrpOpen = ImGui::TreeNodeEx(meshGrpLbl, grpFlags);
            ImGui::PopStyleColor();
            if (meshGrpOpen) {
                for (size_t si = 0; si < subs.size(); ++si) {
                    if (obj.isSubMeshRemoved(si)) continue; // [FIX-51] Removed parts hidden from tree & renderer (restorable!)
                    const auto& sub = subs[si];
                    ImGui::PushID(static_cast<int>(10000 + si));
                    const bool smVis = obj.isSubMeshVisible(si);
                    const bool smSel = (selectedSubMeshActorId == obj.id && selectedSubMeshIndex == static_cast<int>(si));

                    std::string partName = sub.name;
                    if (partName.empty() && assetRegistry && sub.materialID < assetRegistry->getMaterialCount()) {
                        partName = assetRegistry->getMaterial(sub.materialID).name;
                    }
                    if (partName.empty()) partName = "SubMesh_" + std::to_string(si);

                    float subAvailW = ImGui::GetContentRegionAvail().x;
                    ImVec2 srMin = ImGui::GetCursorScreenPos();
                    ImVec2 srMax(srMin.x + subAvailW, srMin.y + 21.0f);
                    if (smSel) {
                        dl->AddRectFilled(srMin, srMax, C::ToU32(C::GoldSubtle), 3.0f);
                        dl->AddRect(srMin, srMax, C::ToU32(C::GoldPrimary), 3.0f, 0, 1.0f);
                    }

                    ImGui::PushStyleColor(ImGuiCol_Text, smSel ? C::GoldHover : (smVis ? C::TextPrimary : C::TextMuted));
                    ImGui::PushStyleColor(ImGuiCol_Header, ImVec4(0, 0, 0, 0));
                    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, C::HoverNeutral);
                    ImGui::PushStyleColor(ImGuiCol_HeaderActive, ImVec4(0, 0, 0, 0));
                    char smLbl[160];
                    snprintf(smLbl, sizeof(smLbl), "%s %s##SMRow", Icons::Cube, partName.c_str());
                    float selW = std::max(50.0f, subAvailW - 26.0f);
                    if (ImGui::Selectable(smLbl, smSel, 0, ImVec2(selW, 19.0f))) {
                        selectedIndex          = index;
                        selectedIndices        = { index };
                        selectedSubMeshActorId = obj.id;
                        selectedSubMeshIndex   = static_cast<int>(si);
                        selectedBoneActorId    = -1;
                        selectedBoneIndex      = -1;
                    }
                    ImGui::PopStyleColor(4);

                    if (ImGui::BeginPopupContextItem("##SMCtx")) {
                        if (ImGui::MenuItem("Inspect SubMesh Material")) {
                            selectedIndex          = index;
                            selectedIndices        = { index };
                            selectedSubMeshActorId = obj.id;
                            selectedSubMeshIndex   = static_cast<int>(si);
                            selectedBoneActorId    = -1;
                            selectedBoneIndex      = -1;
                        }
                        if (ImGui::MenuItem(smVis ? "Hide Part" : "Show Part")) {
                            obj.setSubMeshVisible(si, subs.size(), !smVis);
                            sceneDirty = true;
                        }
                        if (ImGui::MenuItem("Solo This Part")) {
                            obj.subMeshVisible.assign(subs.size(), 0u);
                            obj.setSubMeshVisible(si, subs.size(), true);
                            sceneDirty = true;
                        }
                        if (ImGui::MenuItem("Show All Parts")) {
                            obj.subMeshVisible.assign(subs.size(), 1u);
                            sceneDirty = true;
                        }
                        ImGui::Separator();
                        if (ImGui::MenuItem("Detach as Standalone Actor")) {
                            PushUndoState(objects);
                            pendingDetachSubMeshActorIdx = index;
                            pendingDetachSubMeshIndex    = static_cast<int>(si);
                            sceneDirty = true;
                        }
                        if (ImGui::MenuItem("Remove SubMesh Part")) {
                            PushUndoState(objects);
                            obj.setSubMeshRemoved(si, subs.size(), true);
                            if (selectedSubMeshActorId == obj.id && selectedSubMeshIndex == static_cast<int>(si)) {
                                selectedSubMeshActorId = -1;
                                selectedSubMeshIndex   = -1;
                            }
                            sceneDirty = true;
                            PushToast("SubMesh Removed", partName + " removed (Restore via Actor RMB / Inspector)", 0);
                        }
                        ImGui::EndPopup();
                    }

                    // Per-SubMesh Eye visibility toggle button
                    ImGui::SameLine(0.0f, 2.0f);
                    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
                    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
                    ImGui::PushStyleColor(ImGuiCol_Text, smVis ? C::GoldPrimary : C::TextMuted);
                    if (ImGui::SmallButton(Icons::Eye)) {
                        obj.setSubMeshVisible(si, subs.size(), !smVis);
                        sceneDirty = true;
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s '%s' (%u tris)", smVis ? "Hide" : "Show", partName.c_str(), sub.indexCount / 3u);
                    }
                    ImGui::PopStyleColor(3);
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
        }

        // [FIX-45] 2. Lazy-Expanded Skeleton Armature Sub-Group (0 cost when collapsed; supports 256-bone rigs + Bone Socket RMB!)
        if (hasArmature) {
            const auto& bones = obj.skeleton.bones;
            char armLbl[96];
            snprintf(armLbl, sizeof(armLbl), "%s  Skeleton Armature (%zu bones)##ArmGrp", Icons::Pin, bones.size());
            ImGuiTreeNodeFlags armFlags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            ImGui::PushStyleColor(ImGuiCol_Text, C::InfoCyan);
            bool armOpen = ImGui::TreeNodeEx(armLbl, armFlags);
            ImGui::PopStyleColor();
            if (armOpen) {
                if (bones.size() > 24) {
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::InputTextWithHint("##HierBoneFlt", "Filter bones...", hierarchyBoneSearch, sizeof(hierarchyBoneSearch));
                }
                std::string bq = (bones.size() > 24) ? LowerCopy(hierarchyBoneSearch) : std::string();

                auto drawBoneContextMenu = [&](int bi) {
                    if (ImGui::BeginPopupContextItem("##BoneSockCtx")) {
                        ImGui::TextColored(C::GoldPrimary, "Bone Socket: %s", bones[static_cast<size_t>(bi)].name.c_str());
                        ImGui::Separator();
                        if (ImGui::MenuItem("Attach New Prop (Cube) to Socket")) {
                            pendingAttachBoneActorIdx = index;
                            pendingAttachBoneIdx      = bi;
                            pendingAttachSpawnPreset  = MESH_CUBE;
                        }
                        if (ImGui::MenuItem("Attach New VFX Emitter to Socket")) {
                            pendingAttachBoneActorIdx = index;
                            pendingAttachBoneIdx      = bi;
                            pendingAttachSpawnPreset  = SPAWN_VFX_EMITTER;
                        }
                        if (ImGui::MenuItem("Attach New Point Light to Socket")) {
                            pendingAttachBoneActorIdx = index;
                            pendingAttachBoneIdx      = bi;
                            pendingAttachSpawnPreset  = SPAWN_LIGHT_POINT;
                        }
                        if (ImGui::MenuItem("Attach Empty Socket")) {
                            pendingAttachBoneActorIdx = index;
                            pendingAttachBoneIdx      = bi;
                            pendingAttachSpawnPreset  = MESH_EMPTY;
                        }
                        ImGui::Separator();
                        if (ImGui::BeginMenu("Physics Tag (Fix-44)")) {
                            const char* tagNames[7] = { "None", "Hair", "Cloth", "Skirt", "Ribbon", "SoftBody", "Collider" };
                            for (int t = 0; t < 7; ++t) {
                                bool cur = (static_cast<int>(obj.skeleton.bones[static_cast<size_t>(bi)].physicsTag) == t);
                                if (ImGui::MenuItem(tagNames[t], nullptr, cur)) {
                                    Cogent::Animation::SkeletonSystem::ApplyPhysicsTagPreset(
                                        obj.skeleton.bones[static_cast<size_t>(bi)], static_cast<BonePhysicsTag>(t));
                                    sceneDirty = true;
                                }
                            }
                            ImGui::Separator();
                            if (ImGui::MenuItem("Apply Current Tag to Child Chain")) {
                                auto tag = obj.skeleton.bones[static_cast<size_t>(bi)].physicsTag;
                                int cnt = Cogent::Animation::SkeletonSystem::ApplyPhysicsTagToChain(obj.skeleton, bi, tag);
                                PushToast("Physics Chain", "Applied tag to " + std::to_string(cnt) + " bones", 0);
                            }
                            ImGui::EndMenu();
                        }
                        ImGui::Separator();
                        bool canUnparent = (obj.skeleton.bones[static_cast<size_t>(bi)].parentBoneIndex >= 0);
                        if (ImGui::MenuItem("Unparent Bone (Make Root)", nullptr, false, canUnparent)) {
                            PushUndoState(objects);
                            if (Cogent::Animation::SkeletonSystem::UnparentBone(obj.skeleton, bi)) {
                                sceneDirty = true;
                                PushToast("Bone Unparented", obj.skeleton.bones[static_cast<size_t>(bi)].name + " is now a root bone", 0);
                            }
                        }
                        ImGui::EndPopup();
                    }
                };

                if (!bq.empty()) {
                    // Flat filtered bone list
                    for (int bi = 0; bi < static_cast<int>(bones.size()); ++bi) {
                        const auto& b = bones[static_cast<size_t>(bi)];
                        if (LowerCopy(b.name).find(bq) == std::string::npos) continue;
                        ImGui::PushID(20000 + bi);
                        bool bSel = (selectedBoneActorId == obj.id && selectedBoneIndex == bi);
                        ImGui::PushStyleColor(ImGuiCol_Text, bSel ? C::GoldHover : BoneTagTextColor(b.physicsTag));
                        char bLbl[160];
                        snprintf(bLbl, sizeof(bLbl), "%s %s%s##BFlt", Icons::Pin, b.name.c_str(), BoneTagBadge(b.physicsTag));
                        if (ImGui::Selectable(bLbl, bSel)) {
                            selectedIndex               = index;
                            selectedIndices             = { index };
                            obj.skeleton.selectedBoneIdx = bi;
                            selectedBoneActorId         = obj.id;
                            selectedBoneIndex           = bi;
                            selectedSubMeshActorId      = -1;
                            selectedSubMeshIndex        = -1;
                        }
                        ImGui::PopStyleColor();
                        drawBoneContextMenu(bi);
                        ImGui::PopID();
                    }
                } else {
                    // Nested parent->child bone tree
                    std::vector<std::vector<int>> boneKids(bones.size());
                    std::vector<int> rootBones;
                    for (int bi = 0; bi < static_cast<int>(bones.size()); ++bi) {
                        int p = bones[static_cast<size_t>(bi)].parentBoneIndex;
                        if (p >= 0 && p < static_cast<int>(bones.size()) && p != bi) {
                            boneKids[static_cast<size_t>(p)].push_back(bi);
                        } else {
                            rootBones.push_back(bi);
                        }
                    }

                    std::function<void(int, int)> drawBoneSubtree = [&](int bi, int depth) {
                        if (depth > 28) return;
                        const auto& b = bones[static_cast<size_t>(bi)];
                        const bool hasKids = !boneKids[static_cast<size_t>(bi)].empty();
                        const bool bSel = (selectedBoneActorId == obj.id && selectedBoneIndex == bi);

                        ImGui::PushID(20000 + bi);
                        ImGuiTreeNodeFlags bf = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
                        if (!hasKids) bf |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
                        if (bSel)     bf |= ImGuiTreeNodeFlags_Selected;

                        ImGui::PushStyleColor(ImGuiCol_Text, bSel ? C::GoldHover : BoneTagTextColor(b.physicsTag));
                        char bLbl[160];
                        snprintf(bLbl, sizeof(bLbl), "%s %s%s##BNd", Icons::Pin, b.name.c_str(), BoneTagBadge(b.physicsTag));
                        bool bOpen = ImGui::TreeNodeEx(bLbl, bf);
                        ImGui::PopStyleColor();

                        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                            selectedIndex                = index;
                            selectedIndices              = { index };
                            obj.skeleton.selectedBoneIdx = bi;
                            selectedBoneActorId          = obj.id;
                            selectedBoneIndex            = bi;
                            selectedSubMeshActorId       = -1;
                            selectedSubMeshIndex         = -1;
                        }
                        // [FIX-51] Drag-and-Drop Reparent Bone inside Hierarchy Skeleton Armature (anti-cycle safe!)
                        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
                            int payload[2] = { obj.id, bi };
                            ImGui::SetDragDropPayload("COGENT_HIER_BONE", payload, sizeof(payload));
                            ImGui::Text("Reparent Bone: %s", b.name.c_str());
                            ImGui::EndDragDropSource();
                        }
                        if (ImGui::BeginDragDropTarget()) {
                            if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("COGENT_HIER_BONE")) {
                                const int* data = reinterpret_cast<const int*>(pl->Data);
                                if (data[0] == obj.id && data[1] != bi) {
                                    if (Cogent::Animation::SkeletonSystem::IsBoneDescendant(obj.skeleton, bi, data[1])) {
                                        PushToast("Reparent Blocked", "Cannot parent a bone underneath its own descendant!", 2);
                                    } else {
                                        PushUndoState(objects);
                                        if (Cogent::Animation::SkeletonSystem::ReparentBone(obj.skeleton, data[1], bi)) {
                                            sceneDirty = true;
                                            PushToast("Bone Reparented", obj.skeleton.bones[static_cast<size_t>(data[1])].name + " -> " + b.name, 0);
                                        }
                                    }
                                }
                            }
                            ImGui::EndDragDropTarget();
                        }
                        drawBoneContextMenu(bi);

                        if (bOpen && hasKids) {
                            for (int k : boneKids[static_cast<size_t>(bi)]) {
                                drawBoneSubtree(k, depth + 1);
                            }
                            ImGui::TreePop();
                        }
                        ImGui::PopID();
                    };

                    for (int rb : rootBones) drawBoneSubtree(rb, 0);
                }
                ImGui::TreePop();
            }
        }

        // 3. Regular Child GameObjects (including Bone-Socketed props/VFX/lights!)
        for (int cIdx : children) {
            RenderHierarchyNode(objects, cIdx, selectedIndex, camera);
        }
        ImGui::TreePop();
    }
    ImGui::PopID();
}
