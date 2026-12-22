#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "../../Animation/AnimatorController.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include "../../Core/Localization.hpp"
#include "../../Scene/Tilemap2D.hpp"
#include "ThemeComponents.hpp"
#include "PopupLayoutGuard.hpp"
#include "../../Vendor/ImGuizmo/ImGuizmo.h"
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cctype>
#include <cstdio>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

namespace {

// Compact 3-axis XYZ row that fits cleanly down to 260px inspector width without horizontal scroll!
bool DrawCompactVec3Row(const char* id, float v[3], float speed = 0.05f) {
    ImGui::PushID(id);
    bool changed = false;
    if (ImGui::BeginTable("##V3", 3, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX)) {
        const char* axes[3] = { "X", "Y", "Z" };
        const ImVec4 cols[3] = { C::Danger, C::Success, C::InfoCyan };
        for (int a = 0; a < 3; ++a) {
            ImGui::TableNextColumn();
            ImGui::PushID(a);
            ImGui::PushStyleColor(ImGuiCol_Border, cols[a]);
            ImGui::SetNextItemWidth(-FLT_MIN);
            char fmt[16];
            snprintf(fmt, sizeof(fmt), "%s %.2f", axes[a], v[a]);
            if (ImGui::DragFloat("##ax", &v[a], speed, 0.0f, 0.0f, fmt)) changed = true;
            ImGui::PopStyleColor();
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
    return changed;
}

} // namespace

// ============================================================================
// TEMPLATE #4 — INSPECTOR PANEL WITH UNIFORM COMPONENT CARDS + STICKY POP-UP
// ONLY renders attached components (zero 17-header scroll hell!)
// 100% 2-column 38%/62% tables (zero horizontal scroll even at 260px width!)
// ============================================================================
void EditorUI::RenderInspectorPanel(ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex) {
    ImGui::SetNextWindowSizeConstraints(ImVec2(260.0f, 220.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Inspector", &settings.panelInspector, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    const bool hasActor = (selectedObject.id != -1 && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()));

    // Reserve exact sticky footer height for "+ Add Component" CTA when an actor is selected
    const float footerH = hasActor ? 48.0f : 0.0f;
    if (hasActor) {
        Cogent::UI::BeginStickyScrollBody("##InspectorScrollBody", footerH);
    } else {
        ImGui::BeginChild("##InspectorScrollBody", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    }

    if (hasActor) {
        auto& curObj = gameObjects[selectedIndex];

        // --- ACTOR HEADER STRIP ---
        {
            bool vis = curObj.visible;
            if (Cogent::UI::ToggleSwitch("##ActorVisTop", &vis)) {
                curObj.visible = vis;
                sceneDirty = true;
            }
            ImGui::SameLine(0.0f, 8.0f);
            char nameBuf[128];
            snprintf(nameBuf, sizeof(nameBuf), "%s", curObj.name.c_str());
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::InputText("##ActorRename", nameBuf, sizeof(nameBuf))) {
                curObj.name = nameBuf;
                sceneDirty = true;
            }

            // [FIX-22] Unity-Style Tag Manager Dropdown (+ Add Tag... & Global Project Custom Tags)
            /* [OLD CODE - Fix-18 rigid per-actor "Custom Tag..." text box not shared globally]
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextMuted, "Tag");
            ImGui::SameLine(0.0f, 8.0f);
            static const char* kPresetTags[] = { "Untagged", "Player", "Character", "Enemy", "NPC", "Environment" };
            bool isPreset = false;
            for (const char* pt : kPresetTags) {
                if (curObj.tag == pt) { isPreset = true; break; }
            }
            float tagComboW = isPreset ? -FLT_MIN : std::max(90.0f, ImGui::GetContentRegionAvail().x * 0.45f);
            ImGui::SetNextItemWidth(tagComboW);
            const char* tagPreview = curObj.tag.empty() ? "Untagged" : curObj.tag.c_str();
            if (ImGui::BeginCombo("##ActorTagCombo", tagPreview)) {
                for (const char* pt : kPresetTags) {
                    bool sel = (curObj.tag == pt);
                    if (ImGui::Selectable(pt, sel)) {
                        curObj.tag = pt;
                        sceneDirty = true;
                    }
                }
                ImGui::Separator();
                if (ImGui::Selectable("Custom Tag...", !isPreset)) {
                    if (isPreset) curObj.tag = "CustomTag";
                    sceneDirty = true;
                }
                ImGui::EndCombo();
            }
            if (!isPreset) {
                ImGui::SameLine(0.0f, 4.0f);
                char customTagBuf[64] = {};
                snprintf(customTagBuf, sizeof(customTagBuf), "%s", curObj.tag.c_str());
                ImGui::SetNextItemWidth(-FLT_MIN);
                if (ImGui::InputText("##CustomTagInput", customTagBuf, sizeof(customTagBuf))) {
                    curObj.tag = customTagBuf;
                    sceneDirty = true;
                }
            }
            */
            if (curObj.tag.empty()) curObj.tag = "Untagged";
            // Auto-register any scene-loaded custom tag into global project tag list
            if (!settings.HasTag(curObj.tag)) {
                settings.AddCustomTag(curObj.tag);
            }

            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextMuted, "Tag");
            ImGui::SameLine(0.0f, 8.0f);
            bool openTagManagerPopup = false;
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##ActorTagCombo", curObj.tag.c_str())) {
                for (const auto& bt : Cogent::Core::EngineSettings::GetBuiltinTags()) {
                    bool sel = (curObj.tag == bt);
                    if (ImGui::Selectable(bt.c_str(), sel)) {
                        curObj.tag = bt;
                        sceneDirty = true;
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                if (!settings.customTags.empty()) {
                    ImGui::Separator();
                    ImGui::TextDisabled("Custom Tags");
                    for (const auto& ct : settings.customTags) {
                        bool sel = (curObj.tag == ct);
                        if (ImGui::Selectable(ct.c_str(), sel)) {
                            curObj.tag = ct;
                            sceneDirty = true;
                        }
                        if (sel) ImGui::SetItemDefaultFocus();
                    }
                }
                ImGui::Separator();
                ImGui::PushStyleColor(ImGuiCol_Text, C::GoldPrimary);
                if (ImGui::Selectable("+ Add Tag...")) {
                    openTagManagerPopup = true;
                }
                ImGui::PopStyleColor();
                ImGui::EndCombo();
            }

            static char newTagInputBuf[64] = "";
            if (openTagManagerPopup) {
                newTagInputBuf[0] = '\0';
                ImGui::OpenPopup("##CogentTagManagerPopup");
            }

            ImGui::SetNextWindowSize(ImVec2(320.0f, 0.0f), ImGuiCond_Appearing);
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::SurfaceL2);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
            if (ImGui::BeginPopup("##CogentTagManagerPopup")) {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::GoldPrimary, "Tag Manager");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::TextColored(C::TextMuted, "Add reusable custom tags for all actors in this project.");
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                std::string cleanCandidate = Cogent::Core::EngineSettings::TrimTag(newTagInputBuf);
                const bool isEmptyCand = cleanCandidate.empty();
                const bool isDupCand   = !isEmptyCand && settings.HasTag(cleanCandidate);

                if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 106.0f);
                bool enterPressed = ImGui::InputTextWithHint("##NewTagName", "e.g. Boss, Door, Loot...", newTagInputBuf, sizeof(newTagInputBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::BeginDisabled(isEmptyCand || isDupCand);
                bool addClicked = Cogent::UI::PrimaryButton("Add & Assign", ImVec2(100.0f, 24.0f));
                ImGui::EndDisabled();

                if ((addClicked || (enterPressed && !isEmptyCand && !isDupCand)) && !isEmptyCand && !isDupCand) {
                    std::string addedTag;
                    if (settings.AddCustomTag(cleanCandidate, &addedTag)) {
                        curObj.tag = addedTag;
                        sceneDirty = true;
                        settings.Save("engine_settings.cfg");
                        newTagInputBuf[0] = '\0';
                        PushToast("Tag Added & Assigned", addedTag + " -> " + curObj.name, 0);
                        ImGui::CloseCurrentPopup();
                    }
                }
                if (isDupCand) {
                    ImGui::TextColored(C::Danger, "Tag \"%s\" already exists.", cleanCandidate.c_str());
                }

                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                ImGui::Separator();
                ImGui::TextColored(C::TextSecondary, "Custom Tags (%d)", static_cast<int>(settings.customTags.size()));
                if (settings.customTags.empty()) {
                    ImGui::TextColored(C::TextMuted, "No custom tags yet. Type a name above and click Add.");
                } else {
                    std::string tagToDelete;
                    ImGui::BeginChild("##CustomTagList", ImVec2(0.0f, std::min(150.0f, 26.0f * static_cast<float>(settings.customTags.size()) + 8.0f)), false);
                    for (size_t ti = 0; ti < settings.customTags.size(); ++ti) {
                        const std::string& ct = settings.customTags[ti];
                        ImGui::PushID(static_cast<int>(ti));
                        const bool isCur = (curObj.tag == ct);
                        float rowW = ImGui::GetContentRegionAvail().x;
                        if (ImGui::Selectable(ct.c_str(), isCur, 0, ImVec2(std::max(80.0f, rowW - 30.0f), 20.0f))) {
                            curObj.tag = ct;
                            sceneDirty = true;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::PushStyleColor(ImGuiCol_Text, C::Danger);
                        if (ImGui::SmallButton("x")) {
                            tagToDelete = ct;
                        }
                        ImGui::PopStyleColor();
                        ImGui::PopID();
                    }
                    ImGui::EndChild();
                    if (!tagToDelete.empty()) {
                        settings.RemoveCustomTag(tagToDelete);
                        for (auto& o : gameObjects) {
                            if (o.tag == tagToDelete) o.tag = "Untagged";
                        }
                        settings.Save("engine_settings.cfg");
                        sceneDirty = true;
                        PushToast("Custom Tag Removed", tagToDelete, 2);
                    }
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                ImGui::Separator();
                if (Cogent::UI::SecondaryButton("Close", ImVec2(-FLT_MIN, 24.0f))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);

            // [FIX-23 / FIX-108] Custom 32-Bit Engine Layer Selector (+ Color Badge & Full Custom Layer Manager Popup)
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextMuted, "Layer");
            ImGui::SameLine(0.0f, 8.0f);
            {
                const uint32_t curHex = settings.GetLayerColor(curObj.layer);
                ImVec4 curCol(
                    static_cast<float>((curHex >> 16) & 0xFFu) / 255.0f,
                    static_cast<float>((curHex >>  8) & 0xFFu) / 255.0f,
                    static_cast<float>((curHex      ) & 0xFFu) / 255.0f, 1.0f);
                ImGui::ColorButton("##CurLayerBadge", curCol, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder, ImVec2(14.0f, 18.0f));
                ImGui::SameLine(0.0f, 5.0f);
            }
            bool openLayerManagerPopup = false;
            std::string curLayerLabel = settings.GetLayerDisplayName(curObj.layer);
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (ImGui::BeginCombo("##ActorLayerCombo", curLayerLabel.c_str())) {
                for (int li = 0; li < Cogent::Core::EngineSettings::MAX_LAYERS; ++li) {
                    const uint8_t uli = static_cast<uint8_t>(li);
                    if (!settings.IsLayerDefined(uli)) continue;
                    std::string lbl = settings.GetLayerDisplayName(uli);
                    bool sel = (curObj.layer == uli);
                    const uint32_t hx = settings.GetLayerColor(uli);
                    ImVec4 col4(
                        static_cast<float>((hx >> 16) & 0xFFu) / 255.0f,
                        static_cast<float>((hx >>  8) & 0xFFu) / 255.0f,
                        static_cast<float>((hx      ) & 0xFFu) / 255.0f, 1.0f);
                    ImGui::PushID(li);
                    ImGui::ColorButton("##CmbDot", col4, ImGuiColorEditFlags_NoTooltip | ImGuiColorEditFlags_NoBorder, ImVec2(10.0f, 14.0f));
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::Selectable(lbl.c_str(), sel)) {
                        curObj.layer = uli;
                        sceneDirty = true;
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                    ImGui::PopID();
                }
                ImGui::Separator();
                ImGui::PushStyleColor(ImGuiCol_Text, C::GoldPrimary);
                if (ImGui::Selectable("+ Add / Manage Custom Layers...")) {
                    openLayerManagerPopup = true;
                }
                ImGui::PopStyleColor();
                ImGui::EndCombo();
            }
            if (openLayerManagerPopup) {
                ImGui::OpenPopup("##CogentLayerManagerPopup");
            }

            {
                ImGuiViewport* lvp = ImGui::GetMainViewport();
                const float lmW = 390.0f;
                const float lmH = std::clamp(lvp->WorkSize.y * 0.62f, 360.0f, 470.0f);
                ImGui::SetNextWindowSize(ImVec2(lmW, lmH), ImGuiCond_Always);
                ImGui::SetNextWindowSizeConstraints(ImVec2(360.0f, 340.0f), ImVec2(460.0f, std::max(380.0f, lvp->WorkSize.y * 0.80f)));
            }
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::SurfaceL2);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
            if (ImGui::BeginPopup("##CogentLayerManagerPopup", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::GoldPrimary, "Custom Layer Manager (%d / 32)", settings.GetActiveLayerCount());
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::TextColored(C::TextMuted, "Create, rename (L1-31), color-code, solo, lock & assign layers.");
                ImGui::Separator();

                // Quick "+ Add & Assign" row
                static char insNewLayerBuf[48] = "";
                static float insNewLayerCol[3] = { 0.34f, 0.80f, 0.95f };
                ImGui::ColorEdit3("##InsNewLayCol", insNewLayerCol, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel);
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::SetNextItemWidth(std::max(120.0f, ImGui::GetContentRegionAvail().x - 108.0f));
                bool entAdd = ImGui::InputTextWithHint("##InsNewLayIn", "e.g. Weapons, FX_Hero...", insNewLayerBuf, sizeof(insNewLayerBuf), ImGuiInputTextFlags_EnterReturnsTrue);
                ImGui::SameLine(0.0f, 4.0f);
                const std::string cand = Cogent::Core::EngineSettings::TrimTag(insNewLayerBuf);
                const bool validNew = !cand.empty() && (settings.FindLayerByName(cand) < 0);
                ImGui::BeginDisabled(!validNew);
                bool btnAdd = Cogent::UI::PrimaryButton("Add & Use", ImVec2(98.0f, 22.0f));
                ImGui::EndDisabled();
                if ((btnAdd || (entAdd && validNew)) && validNew) {
                    const uint32_t r8 = static_cast<uint32_t>(std::clamp(insNewLayerCol[0] * 255.0f, 0.0f, 255.0f));
                    const uint32_t g8 = static_cast<uint32_t>(std::clamp(insNewLayerCol[1] * 255.0f, 0.0f, 255.0f));
                    const uint32_t b8 = static_cast<uint32_t>(std::clamp(insNewLayerCol[2] * 255.0f, 0.0f, 255.0f));
                    std::string addedNm;
                    const int slot = settings.AddCustomLayer(cand, (r8 << 16) | (g8 << 8) | b8, &addedNm);
                    if (slot >= 0) {
                        curObj.layer = static_cast<uint8_t>(slot);
                        sceneDirty = true;
                        settings.Save("engine_settings.cfg");
                        insNewLayerBuf[0] = '\0';
                        PushToast("Custom Layer Assigned", "L" + std::to_string(slot) + ": " + addedNm + " -> " + curObj.name, 0);
                    }
                }
                ImGui::Separator();

                const float lmListH = std::max(200.0f, ImGui::GetWindowHeight() - 152.0f);
                ImGui::BeginChild("##UserLayerScroll", ImVec2(0.0f, lmListH), false);
                int insDeleteIdx = -1;
                for (int li = 0; li < Cogent::Core::EngineSettings::MAX_LAYERS; ++li) {
                    const uint8_t uli = static_cast<uint8_t>(li);
                    ImGui::PushID(li);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(li < 8 ? C::TextMuted : C::GoldHover, "L%02d", li);
                    ImGui::SameLine(30.0f);

                    const uint32_t hex = settings.GetLayerColor(uli);
                    float lc[3] = {
                        static_cast<float>((hex >> 16) & 0xFFu) / 255.0f,
                        static_cast<float>((hex >>  8) & 0xFFu) / 255.0f,
                        static_cast<float>((hex      ) & 0xFFu) / 255.0f
                    };
                    if (ImGui::ColorEdit3("##LCol", lc, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_NoLabel)) {
                        const uint32_t nr = static_cast<uint32_t>(std::clamp(lc[0] * 255.0f, 0.0f, 255.0f));
                        const uint32_t ng = static_cast<uint32_t>(std::clamp(lc[1] * 255.0f, 0.0f, 255.0f));
                        const uint32_t nb = static_cast<uint32_t>(std::clamp(lc[2] * 255.0f, 0.0f, 255.0f));
                        settings.SetLayerColor(uli, (nr << 16) | (ng << 8) | nb);
                        settings.Save("engine_settings.cfg");
                    }
                    ImGui::SameLine(0.0f, 4.0f);

                    if (li == 0) {
                        ImGui::TextColored(C::TextSecondary, "%s (Base)", settings.layerNames[0].c_str());
                    } else {
                        char lbuf[48] = {};
                        snprintf(lbuf, sizeof(lbuf), "%s", settings.layerNames[li].c_str());
                        const float rightW = (li >= 8) ? 74.0f : 48.0f;
                        ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - rightW));
                        if (ImGui::InputTextWithHint("##LayerNameIn", li < 8 ? "Layer name..." : "Empty custom slot...", lbuf, sizeof(lbuf), ImGuiInputTextFlags_EnterReturnsTrue)) {
                            std::string trimmed = Cogent::Core::EngineSettings::TrimTag(lbuf);
                            if (trimmed.empty() && li >= 8) {
                                insDeleteIdx = li;
                            } else if (settings.RenameLayer(uli, trimmed)) {
                                settings.Save("engine_settings.cfg");
                            }
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        const bool hasName = !settings.layerNames[li].empty();
                        ImGui::BeginDisabled(!hasName);
                        if (ImGui::SmallButton("Use")) {
                            curObj.layer = uli;
                            sceneDirty = true;
                            ImGui::CloseCurrentPopup();
                        }
                        ImGui::EndDisabled();
                        if (li >= 8 && hasName) {
                            ImGui::SameLine(0.0f, 2.0f);
                            ImGui::PushStyleColor(ImGuiCol_Text, C::Danger);
                            if (ImGui::SmallButton("x")) insDeleteIdx = li;
                            ImGui::PopStyleColor();
                        }
                    }
                    ImGui::PopID();
                }
                ImGui::EndChild();

                if (insDeleteIdx >= 8) {
                    const uint8_t dIdx = static_cast<uint8_t>(insDeleteIdx);
                    if (settings.RemoveCustomLayer(dIdx)) {
                        for (auto& o : gameObjects) {
                            if (o.layer == dIdx) o.layer = Cogent::Core::EngineSettings::LAYER_DEFAULT;
                        }
                        settings.Save("engine_settings.cfg");
                        sceneDirty = true;
                    }
                }

                ImGui::Separator();
                if (Cogent::UI::SecondaryButton("Collision Matrix...", ImVec2(150.0f, 24.0f))) {
                    showSettings = true;
                    selectedSettingsTab = 4;
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::SecondaryButton("Reset Defaults", ImVec2(110.0f, 24.0f))) {
                    settings.InitDefaultLayers();
                    for (auto& o : gameObjects) {
                        if (o.layer >= 8) o.layer = Cogent::Core::EngineSettings::LAYER_DEFAULT;
                    }
                    settings.Save("engine_settings.cfg");
                    sceneDirty = true;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::SecondaryButton("Close", ImVec2(-FLT_MIN, 24.0f))) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);
            ImGui::Dummy(ImVec2(0.0f, 3.0f));

            // [FIX-30] Recast-Style NavMesh Area Tag Selector (Walkable / Wall / Road / Water / Jump / Hazard / Custom)
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextMuted, "NavArea");
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::SetNextItemWidth(-FLT_MIN);
            int navAreaIdx = std::clamp(static_cast<int>(curObj.navArea), 0, 8);
            const char* navAreaItems[9] = {
                "Auto (Geometry)",
                "Walkable (1.0x)",
                "Not Walkable (Wall)",
                "Road (0.6x Fast)",
                "Water (3.5x Slow)",
                "Jump Zone (1.8x)",
                "Hazard (8.0x Avoid)",
                "Custom A (1.2x)",
                "Custom B (2.5x)"
            };
            if (ImGui::Combo("##ActorNavAreaCombo", &navAreaIdx, navAreaItems, 9)) {
                curObj.navArea = static_cast<NavAreaType>(navAreaIdx);
                sceneDirty = true;
            }
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("Recast NavMesh Area Tag (re-bake NavMesh to apply).\nAuto = cut walls > stepHeight, keep steps <= stepHeight.\nHazard = high path cost (8x) so AI routes around it.");
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
        }

        // [FIX-62] Reusable Prefab Instance Bar (Apply Overrides / Revert to .cprefab)
        if (!curObj.prefabSourcePath.empty()) {
            if (Cogent::UI::ComponentCardBegin("CompFix62Prefab", Icons::Cube, "Prefab Instance (.cprefab)", nullptr, nullptr, true)) {
                ImGui::TextColored(C::GoldHover, "%s", curObj.prefabSourcePath.c_str());
                const float hw = std::max(70.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (Cogent::UI::OutlineButton("Apply Overrides", ImVec2(hw, 22.0f), true)) {
                    pendingApplyPrefabActorIdx = selectedIndex;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::SecondaryButton("Revert to Prefab", ImVec2(hw, 22.0f))) {
                    pendingRevertPrefabActorIdx = selectedIndex;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // [FIX-45] FOCUSED SUBMESH MATERIAL INSPECTOR CARD (when user clicks Face / Hair / Body / Skirt in Hierarchy!)
        if (selectedSubMeshActorId == curObj.id && selectedSubMeshIndex >= 0 &&
            assetRegistry && sceneMeshes && curObj.meshID >= 0 && curObj.meshID < static_cast<int>(sceneMeshes->size())) {
            const auto& subs = (*sceneMeshes)[static_cast<size_t>(curObj.meshID)].getSubMeshes();
            if (selectedSubMeshIndex < static_cast<int>(subs.size())) {
                const size_t si = static_cast<size_t>(selectedSubMeshIndex);
                const auto& sub = subs[si];
                int ovrMat = curObj.getSubMeshMaterialOverride(si);
                uint32_t activeMatId = (ovrMat >= 0 && static_cast<uint32_t>(ovrMat) < assetRegistry->getMaterialCount())
                    ? static_cast<uint32_t>(ovrMat) : sub.materialID;
                std::string partName = sub.name;
                if (partName.empty() && activeMatId < assetRegistry->getMaterialCount()) {
                    partName = assetRegistry->getMaterial(activeMatId).name;
                }
                if (partName.empty()) partName = "SubMesh_" + std::to_string(si);

                char cardTitle[128];
                snprintf(cardTitle, sizeof(cardTitle), "SubMesh: %s", partName.c_str());
                if (Cogent::UI::ComponentCardBegin("CompFix45SubMesh", Icons::Cube, cardTitle, nullptr, nullptr, true)) {
                    ImGui::TextColored(C::TextMuted, "Part #%zu  |  %u triangles", si, sub.indexCount / 3u);
                    if (Cogent::UI::BeginPropertyTable("##Fix45SMTbl")) {
                        bool smVis = curObj.isSubMeshVisible(si);
                        Cogent::UI::PropertyRow("Visible");
                        if (Cogent::UI::ToggleSwitch("##SMVisTog", &smVis)) {
                            curObj.setSubMeshVisible(si, subs.size(), smVis);
                            sceneDirty = true;
                        }

                        // Material Override Selector
                        Cogent::UI::PropertyRow("Material");
                        std::string curMatLbl = (ovrMat < 0)
                            ? ("Default (" + assetRegistry->getMaterial(sub.materialID).name + ")")
                            : assetRegistry->getMaterial(activeMatId).name;
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::BeginCombo("##SMMatOvr", curMatLbl.c_str())) {
                            if (ImGui::Selectable("Default (Mesh Material)", ovrMat < 0)) {
                                curObj.setSubMeshMaterialOverride(si, subs.size(), -1);
                                sceneDirty = true;
                            }
                            const size_t matCnt = assetRegistry->getMaterialCount();
                            for (size_t mi = 0; mi < matCnt; ++mi) {
                                const auto& mItem = assetRegistry->getMaterial(static_cast<uint32_t>(mi));
                                char mLbl[128];
                                snprintf(mLbl, sizeof(mLbl), "%s##MO%zu", mItem.name.c_str(), mi);
                                if (ImGui::Selectable(mLbl, ovrMat == static_cast<int>(mi))) {
                                    curObj.setSubMeshMaterialOverride(si, subs.size(), static_cast<int>(mi));
                                    sceneDirty = true;
                                }
                            }
                            ImGui::EndCombo();
                        }

                        if (activeMatId < assetRegistry->getMaterialCount()) {
                            auto& mat = assetRegistry->getMaterialMutable(activeMatId);
                            Cogent::UI::PropertyRow("Base Tint");
                            if (ImGui::ColorEdit4("##SMTint", glm::value_ptr(mat.baseColorTint), ImGuiColorEditFlags_NoInputs)) {
                                sceneDirty = true;
                            }

                            Cogent::UI::PropertyRow("Alpha Mode");
                            const char* alphaOpts[2] = { "Opaque (No Discard)", "Alpha Cutout" };
                            int am = (mat.alphaMode == 1) ? 1 : 0;
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::Combo("##SMAlpha", &am, alphaOpts, 2)) {
                                mat.alphaMode = static_cast<uint8_t>(am);
                                sceneDirty = true;
                            }
                            if (mat.alphaMode == 1) {
                                Cogent::UI::PropertyRow("Cutoff");
                                if (Cogent::UI::GoldSliderFloat("##SMCut", &mat.alphaCutoff, 0.05f, 0.95f, "%.2f")) {
                                    sceneDirty = true;
                                }
                            }

                            Cogent::UI::PropertyRow("Double-Sided");
                            if (Cogent::UI::ToggleSwitch("##SM2Side", &mat.doubleSided)) {
                                sceneDirty = true;
                            }

                            Cogent::UI::PropertyRow("Texture");
                            std::string texDisp = sub.albedoTexPath.empty() ? "(Material Slot #" + std::to_string(mat.albedoTexIndex) + ")"
                                                                            : std::filesystem::path(sub.albedoTexPath).filename().string();
                            ImGui::TextColored(C::TextSecondary, "%s", texDisp.c_str());
                        }
                        Cogent::UI::EndPropertyTable();
                    }

                    const float hw = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                    if (Cogent::UI::OutlineButton("Solo Part", ImVec2(hw, 22.0f), false)) {
                        curObj.subMeshVisible.assign(subs.size(), 0u);
                        curObj.setSubMeshVisible(si, subs.size(), true);
                        sceneDirty = true;
                    }
                    ImGui::SameLine(0.0f, 6.0f);
                    if (Cogent::UI::SecondaryButton("Show All", ImVec2(hw, 22.0f))) {
                        curObj.subMeshVisible.assign(subs.size(), 1u);
                        sceneDirty = true;
                    }
                    if (Cogent::UI::SecondaryButton("Remove SubMesh Part", ImVec2(-FLT_MIN, 22.0f))) {
                        PushUndoState(gameObjects);
                        curObj.setSubMeshRemoved(si, subs.size(), true);
                        selectedSubMeshActorId = -1;
                        selectedSubMeshIndex   = -1;
                        sceneDirty = true;
                        PushToast("SubMesh Removed", partName + " removed (Restore from Mesh Renderer)", 0);
                    }
                    if (Cogent::UI::SecondaryButton("Back to Full Actor", ImVec2(-FLT_MIN, 22.0f))) {
                        selectedSubMeshActorId = -1;
                        selectedSubMeshIndex   = -1;
                    }
                }
                Cogent::UI::ComponentCardEnd();
            }
        }

        // [FIX-45] FOCUSED BONE INSPECTOR & SOCKET CARD (when user clicks a bone inside Hierarchy Armature!)
        if (selectedBoneActorId == curObj.id && selectedBoneIndex >= 0 &&
            curObj.skeleton.enabled && selectedBoneIndex < static_cast<int>(curObj.skeleton.bones.size())) {
            auto& sb = curObj.skeleton.bones[static_cast<size_t>(selectedBoneIndex)];
            char bTitle[128];
            snprintf(bTitle, sizeof(bTitle), "Bone: %s", sb.name.c_str());
            if (Cogent::UI::ComponentCardBegin("CompFix45Bone", Icons::Pin, bTitle, nullptr, nullptr, true)) {
                ImGui::TextColored(C::TextMuted, "World: (%.2f, %.2f, %.2f)", sb.worldPos.x, sb.worldPos.y, sb.worldPos.z);
                if (Cogent::UI::BeginPropertyTable("##Fix45BoneTbl")) {
                    const char* tagLabels[8] = { "None", "Hair", "Cloth", "Skirt", "Ribbon", "SoftBody", "Collider", "SoftThigh" };
                    int tIdx = std::clamp(static_cast<int>(sb.physicsTag), 0, 7);
                    Cogent::UI::PropertyRow("Physics Tag");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::Combo("##InspBTag", &tIdx, tagLabels, 8)) {
                        Cogent::Animation::SkeletonSystem::ApplyPhysicsTagPreset(sb, static_cast<BonePhysicsTag>(tIdx));
                        sceneDirty = true;
                    }
                    if (sb.physicsTag == BonePhysicsTag::Collider) {
                        Cogent::UI::PropertyRow("Col. Radius");
                        Cogent::UI::GoldSliderFloat("##InspBCRad", &sb.physColliderRad, 0.02f, 0.35f, "%.3fm");
                    } else if (sb.physicsTag != BonePhysicsTag::None) {
                        Cogent::UI::PropertyRow("Stiffness");
                        Cogent::UI::GoldSliderFloat("##InspBStiff", &sb.physStiffness, 0.05f, 1.50f, "%.2f");
                        Cogent::UI::PropertyRow("Wind Drag");
                        Cogent::UI::GoldSliderFloat("##InspBWind", &sb.physWindDrag, 0.00f, 3.00f, "%.2f");
                    }
                    Cogent::UI::EndPropertyTable();
                }
                const float hw = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (Cogent::UI::OutlineButton("Attach Prop", ImVec2(hw, 22.0f), false)) {
                    pendingAttachBoneActorIdx = selectedIndex;
                    pendingAttachBoneIdx      = selectedBoneIndex;
                    pendingAttachSpawnPreset  = MESH_CUBE;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::OutlineButton("Attach VFX", ImVec2(hw, 22.0f), false)) {
                    pendingAttachBoneActorIdx = selectedIndex;
                    pendingAttachBoneIdx      = selectedBoneIndex;
                    pendingAttachSpawnPreset  = SPAWN_VFX_EMITTER;
                }
                if (Cogent::UI::SecondaryButton("Apply Tag to Child Chain", ImVec2(-FLT_MIN, 22.0f))) {
                    int cnt = Cogent::Animation::SkeletonSystem::ApplyPhysicsTagToChain(
                        curObj.skeleton, selectedBoneIndex, sb.physicsTag);
                    PushToast("Physics Chain", "Applied tag to " + std::to_string(cnt) + " bones", 0);
                }
                ImGui::BeginDisabled(sb.parentBoneIndex < 0);
                if (Cogent::UI::SecondaryButton("Unparent Bone (Make Root)", ImVec2(-FLT_MIN, 22.0f))) {
                    PushUndoState(gameObjects);
                    if (Cogent::Animation::SkeletonSystem::UnparentBone(curObj.skeleton, selectedBoneIndex)) {
                        sceneDirty = true;
                        PushToast("Bone Unparented", sb.name + " is now a root bone", 0);
                    }
                }
                ImGui::EndDisabled();
            }
            Cogent::UI::ComponentCardEnd();
        }

        // [FIX-45] Bone Socket Attachment indicator if this actor is socketed to a character bone
        if (curObj.attachedBoneParentId >= 0 && curObj.attachedBoneIndex >= 0) {
            if (Cogent::UI::ComponentCardBegin("CompFix45Socket", Icons::Pin, "Bone Socket Attachment", nullptr, nullptr, true)) {
                ImGui::TextColored(C::GoldHover, "Socketed to Parent #%d (Bone #%d)", curObj.attachedBoneParentId, curObj.attachedBoneIndex);
                if (Cogent::UI::SecondaryButton("Detach from Bone Socket", ImVec2(-FLT_MIN, 22.0f))) {
                    curObj.attachedBoneParentId = -1;
                    curObj.attachedBoneIndex    = -1;
                    curObj.localModel           = curObj.model;
                    sceneDirty = true;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 1. TRANSFORM CARD (Always present on every actor) ---
        {
            bool menuClicked = false;
            if (Cogent::UI::ComponentCardBegin("CompTransform", Icons::Move, "Transform", nullptr, &menuClicked, true)) {
                float tr[3], rot[3], sc[3];
                ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(selectedObject.model), tr, rot, sc);
                bool changed = false;
                if (Cogent::UI::BeginPropertyTable("##TrTbl")) {
                    Cogent::UI::PropertyRow("Position"); if (DrawCompactVec3Row("Pos", tr, 0.05f)) changed = true;
                    Cogent::UI::PropertyRow("Rotation"); if (DrawCompactVec3Row("Rot", rot, 0.5f)) changed = true;
                    Cogent::UI::PropertyRow("Scale");    if (DrawCompactVec3Row("Scl", sc, 0.02f)) changed = true;
                    Cogent::UI::EndPropertyTable();
                }
                if (changed) {
                    ImGuizmo::RecomposeMatrixFromComponents(tr, rot, sc, glm::value_ptr(selectedObject.model));
                    curObj.model = selectedObject.model;
                    curObj.localModel = curObj.model;
                    sceneDirty = true;
                }
            }
            Cogent::UI::ComponentCardEnd();
            if (menuClicked) {
                curObj.model = glm::mat4(1.0f);
                curObj.localModel = curObj.model;
                selectedObject.model = curObj.model;
                sceneDirty = true;
                PushToast("Transform Reset", curObj.name, 0);
            }
        }

        // --- 2. MESH RENDERER & PBR MATERIAL CARD (Shown if actor has geometry) ---
        if (curObj.meshID != MESH_EMPTY) {
            bool castSh = curObj.castShadows;
            if (Cogent::UI::ComponentCardBegin("CompMeshMat", Icons::Cube, "Mesh Renderer", &castSh, nullptr, true)) {
                if (castSh != curObj.castShadows) { curObj.castShadows = castSh; sceneDirty = true; }
                // Compact PBR Preview Sphere
                float availW = ImGui::GetContentRegionAvail().x;
                ImVec2 sPos = ImGui::GetCursorScreenPos();
                Theme::DrawMaterialPreviewSphere(ImGui::GetWindowDrawList(),
                    ImVec2(sPos.x + availW * 0.5f, sPos.y + 34.0f), 26.0f,
                    ImVec4(curObj.color.r, curObj.color.g, curObj.color.b, 1.0f),
                    curObj.metallic, curObj.roughness);
                ImGui::Dummy(ImVec2(0.0f, 70.0f));

                if (Cogent::UI::BeginPropertyTable("##MatTbl")) {
                    Cogent::UI::PropertyRow("Albedo");
                    if (ImGui::ColorEdit3("##MatAlb", glm::value_ptr(curObj.color), ImGuiColorEditFlags_NoInputs)) {
                        selectedObject.color = curObj.color; sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Metallic");
                    if (Cogent::UI::GoldSliderFloat("##MatMet", &curObj.metallic, 0.0f, 1.0f, "%.2f")) {
                        selectedObject.metallic = curObj.metallic; sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Roughness");
                    if (Cogent::UI::GoldSliderFloat("##MatRgh", &curObj.roughness, 0.04f, 1.0f, "%.2f")) {
                        selectedObject.roughness = curObj.roughness; sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Emissive");
                    if (Cogent::UI::GoldSliderFloat("##MatEmi", &curObj.emissive, 0.0f, 10.0f, "%.2f")) {
                        selectedObject.emissive = curObj.emissive; sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Cast Shadows");
                    if (Cogent::UI::ToggleSwitch("##MatShd", &curObj.castShadows)) sceneDirty = true;

                    // [FIX-36] Surface Render Mode (Single-material actor)
                    if (assetRegistry && curObj.materialID < assetRegistry->getMaterialCount()) {
                        bool isMulti = (sceneMeshes && curObj.meshID >= 0 && curObj.meshID < static_cast<int>(sceneMeshes->size())
                            && (*sceneMeshes)[curObj.meshID].hasMultiSubMeshes());
                        if (!isMulti) {
                            auto& mat = assetRegistry->getMaterialMutable(curObj.materialID);
                            Cogent::UI::PropertyRow("Alpha Mode");
                            const char* alphaOpts[2] = { "Opaque (No Discard)", "Alpha Cutout" };
                            int am = (mat.alphaMode == 1) ? 1 : 0;
                            if (ImGui::Combo("##MatAlphaM", &am, alphaOpts, 2)) {
                                mat.alphaMode = static_cast<uint8_t>(am);
                                sceneDirty = true;
                            }
                            if (mat.alphaMode == 1) {
                                Cogent::UI::PropertyRow("Alpha Cutoff");
                                if (Cogent::UI::GoldSliderFloat("##MatCut", &mat.alphaCutoff, 0.05f, 0.95f, "%.2f")) sceneDirty = true;
                            }
                            Cogent::UI::PropertyRow("Double-Sided");
                            if (Cogent::UI::ToggleSwitch("##MatDS", &mat.doubleSided)) sceneDirty = true;
                        }
                    }
                    Cogent::UI::EndPropertyTable();
                }

                // [FIX-36] Multi-SubMesh Surface Overrides (Face / Hair / Body / Dress individual Alpha & Double-Sided!)
                if (assetRegistry && sceneMeshes && curObj.meshID >= 0 && curObj.meshID < static_cast<int>(sceneMeshes->size())) {
                    const auto& subs = (*sceneMeshes)[curObj.meshID].getSubMeshes();
                    if (subs.size() > 1) {
                        ImGui::Dummy(ImVec2(0.0f, 4.0f));
                        char smHdr[64];
                        snprintf(smHdr, sizeof(smHdr), "SubMesh Materials (%zu)##Fix36SM", subs.size());
                        if (ImGui::CollapsingHeader(smHdr, ImGuiTreeNodeFlags_DefaultOpen)) {
                            const char* alphaOpts[2] = { "Opaque", "Cutout" };
                            for (size_t si = 0; si < subs.size(); ++si) {
                                uint32_t mid = subs[si].materialID;
                                if (mid >= assetRegistry->getMaterialCount()) continue;
                                auto& mat = assetRegistry->getMaterialMutable(mid);
                                ImGui::PushID(static_cast<int>(9000 + si));
                                std::string label = subs[si].name.empty() ? mat.name : subs[si].name;
                                bool smVis = curObj.isSubMeshVisible(si);
                                if (ImGui::Checkbox("##smVis", &smVis)) {
                                    curObj.setSubMeshVisible(si, subs.size(), smVis);
                                    sceneDirty = true;
                                }
                                ImGui::SameLine(0.0f, 4.0f);
                                ImGui::TextColored(smVis ? C::GoldHover : C::TextMuted, "%s", label.c_str());
                                ImGui::SetNextItemWidth(84.0f);
                                int am = (mat.alphaMode == 1) ? 1 : 0;
                                if (ImGui::Combo("##smAlpha", &am, alphaOpts, 2)) {
                                    mat.alphaMode = static_cast<uint8_t>(am);
                                    sceneDirty = true;
                                }
                                ImGui::SameLine(0.0f, 6.0f);
                                if (ImGui::Checkbox("2-Sided", &mat.doubleSided)) {
                                    sceneDirty = true;
                                }
                                ImGui::PopID();
                            }
                        }
                    }
                    if (curObj.hasAnyRemovedSubMesh(subs.size())) {
                        char restBtn[80];
                        snprintf(restBtn, sizeof(restBtn), "Restore All Removed SubMeshes (%zu)", curObj.countRemovedSubMeshes(subs.size()));
                        if (Cogent::UI::OutlineButton(restBtn, ImVec2(-FLT_MIN, 22.0f), true)) {
                            PushUndoState(gameObjects);
                            curObj.restoreAllRemovedSubMeshes();
                            sceneDirty = true;
                            PushToast("SubMeshes Restored", curObj.name, 0);
                        }
                    }
                }
                // [FIX-56] Per-Material Advanced PBR (Clear Coat, Charlie Sheen, Iridescence, POM, Triplanar) & Special FX
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                ImGuiTreeNodeFlags advFlags = curObj.advMaterial.isAnyAdvancedActive() ? ImGuiTreeNodeFlags_DefaultOpen : 0;
                if (ImGui::CollapsingHeader("Advanced PBR & Special FX##Fix56Adv", advFlags)) {
                    auto& adv = curObj.advMaterial;
                    if (Cogent::UI::BeginPropertyTable("##AdvPbrTbl")) {
                        Cogent::UI::PropertyRow("Clear Coat");
                        if (Cogent::UI::GoldSliderFloat("##AdvCC", &adv.clearCoat, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Charlie Sheen");
                        if (Cogent::UI::GoldSliderFloat("##AdvShn", &adv.sheenStrength, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Iridescence");
                        if (Cogent::UI::GoldSliderFloat("##AdvIrd", &adv.iridescenceStrength, 0.0f, 1.0f, "%.2f")) sceneDirty = true;

                        Cogent::UI::PropertyRow("Triplanar Map");
                        if (Cogent::UI::ToggleSwitch("##AdvTri", &adv.triplanarEnabled)) sceneDirty = true;
                        if (adv.triplanarEnabled) {
                            Cogent::UI::PropertyRow("Triplanar Scale");
                            if (Cogent::UI::GoldSliderFloat("##AdvTriS", &adv.triplanarScale, 0.05f, 4.0f, "%.2f")) sceneDirty = true;
                        }

                        Cogent::UI::PropertyRow("Parallax (POM)");
                        if (Cogent::UI::ToggleSwitch("##AdvPom", &adv.pomEnabled)) sceneDirty = true;
                        if (adv.pomEnabled) {
                            Cogent::UI::PropertyRow("POM Depth");
                            if (Cogent::UI::GoldSliderFloat("##AdvPomS", &adv.pomScale, 0.005f, 0.12f, "%.3f")) sceneDirty = true;
                        }

                        Cogent::UI::PropertyRow("Special FX");
                        const char* fxNames[6] = {
                            "None (Standard)",
                            "Dissolve / Burn",
                            "Hologram / Scanline",
                            "Force Field / Shield",
                            "X-Ray Silhouette",
                            "Glass / Dispersion"
                        };
                        int fxIdx = static_cast<int>(adv.specialFxMode);
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##AdvFxMode", &fxIdx, fxNames, 6)) {
                            adv.specialFxMode = static_cast<SpecialFxMode>(std::clamp(fxIdx, 0, 5));
                            sceneDirty = true;
                        }

                        if (adv.specialFxMode != SpecialFxMode::None) {
                            const char* p0Label = "FX Param 0";
                            const char* p1Label = "FX Intensity";
                            switch (adv.specialFxMode) {
                                case SpecialFxMode::Dissolve:        p0Label = "Burn Threshold"; p1Label = "Edge Width"; break;
                                case SpecialFxMode::Hologram:        p0Label = "Scanline Freq";  p1Label = "Glow Boost"; break;
                                case SpecialFxMode::ForceField:      p0Label = "Hex Scale";      p1Label = "Shield Boost"; break;
                                case SpecialFxMode::XRay:            p0Label = "Rim Power";      p1Label = "Glow Boost"; break;
                                case SpecialFxMode::GlassRefraction: p0Label = "Index (IOR)";    p1Label = "Dispersion"; break;
                                default: break;
                            }
                            Cogent::UI::PropertyRow(p0Label);
                            if (Cogent::UI::GoldSliderFloat("##AdvFxP0", &adv.fxParam0, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                            Cogent::UI::PropertyRow(p1Label);
                            if (Cogent::UI::GoldSliderFloat("##AdvFxP1", &adv.fxParam1, 0.01f, 1.0f, "%.2f")) sceneDirty = true;
                            Cogent::UI::PropertyRow("FX Speed");
                            if (Cogent::UI::GoldSliderFloat("##AdvFxSpd", &adv.fxParam2, 0.0f, 5.0f, "%.2f")) sceneDirty = true;
                            Cogent::UI::PropertyRow("FX Color");
                            if (ImGui::ColorEdit3("##AdvFxCol", glm::value_ptr(adv.fxColor), ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                        }
                        Cogent::UI::EndPropertyTable();
                    }
                    if (adv.isAnyAdvancedActive()) {
                        if (Cogent::UI::SecondaryButton("Reset Advanced PBR / FX", ImVec2(-FLT_MIN, 20.0f))) {
                            adv = AdvancedMaterialComponent{};
                            sceneDirty = true;
                        }
                    }
                }

                // [FIX-61] Auto Mesh LOD Generator (Garland-Heckbert 1997 QEM 4-Tier Chain)
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (ImGui::CollapsingHeader("Auto Mesh LOD (QEM)##Fix61LOD", curObj.lodInfo.generated ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                    if (curObj.lodInfo.generated) {
                        ImGui::TextColored(C::GoldHover, "Active LOD: LOD%d (Auto Screen-Size)", curObj.lodInfo.activeLevel);
                        ImGui::TextColored(C::TextSecondary, "LOD0: %u | LOD1: %u | LOD2: %u | LOD3: %u tris",
                            curObj.lodInfo.lodTris[0], curObj.lodInfo.lodTris[1],
                            curObj.lodInfo.lodTris[2], curObj.lodInfo.lodTris[3]);
                    } else {
                        ImGui::TextColored(C::TextMuted, "No QEM LOD chain generated yet.");
                    }
                    if (Cogent::UI::OutlineButton("Generate Auto LODs (QEM 100/50/25/10%)", ImVec2(-FLT_MIN, 22.0f), curObj.lodInfo.generated)) {
                        pendingGenerateLodActorIdx = selectedIndex;
                    }
                }
                // [FIX-86] Voronoi 3D Pre-Fracture & Structural Connectivity Destruction
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (ImGui::CollapsingHeader("Voronoi 3D Destruction (Fix-86)##Fix86Vor")) {
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    ImGui::SliderInt("Cells##VorCnt", &pendingFractureCellCount, 4, 32, "%d Voronoi Shards");
                    char fracLbl[64];
                    snprintf(fracLbl, sizeof(fracLbl), "Fracture Mesh (%d Cells)", pendingFractureCellCount);
                    if (Cogent::UI::OutlineButton(fracLbl, ImVec2(-FLT_MIN, 24.0f), true)) {
                        PushUndoState(gameObjects);
                        pendingFractureActorIdx = selectedIndex;
                        sceneDirty = true;
                    }
                    ImGui::TextColored(C::TextMuted, "Splits into watertight Jolt RigidBody shards + Anchor BFS!");
                }

                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (Cogent::UI::SecondaryButton("Remove Mesh Component", ImVec2(-FLT_MIN, 22.0f))) {
                    PushUndoState(gameObjects);
                    curObj.meshID = MESH_EMPTY;
                    curObj.meshAssetPath.clear();
                    curObj.subMeshVisible.clear();
                    curObj.subMeshRemoved.clear();
                    curObj.subMeshMaterialOverride.clear();
                    selectedSubMeshActorId = -1;
                    selectedSubMeshIndex   = -1;
                    sceneDirty = true;
                    PushToast("Mesh Removed", curObj.name + " (Ctrl+Z to undo)", 0);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 3. LIGHT COMPONENT CARD (Only if attached!) ---
        if (curObj.isLight) {
            if (Cogent::UI::ComponentCardBegin("CompLight", Icons::Light, "Light Source", &curObj.isLight, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##LgtTbl")) {
                    const char* lTypes[4] = { "Directional (Sun)", "Point", "Spot (Cone)", "Area / Rect" };
                    Cogent::UI::PropertyRow("Light Type");
                    if (ImGui::Combo("##LgtTyp", &curObj.lightType, lTypes, 4)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Color");
                    if (ImGui::ColorEdit3("##LgtCol", glm::value_ptr(curObj.lightColor), ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Intensity");
                    if (Cogent::UI::GoldSliderFloat("##LgtInt", &curObj.lightIntensity, 0.0f, 60.0f, "%.1f")) sceneDirty = true;
                    if (curObj.lightType != 0) {
                        Cogent::UI::PropertyRow("Range (m)");
                        if (Cogent::UI::GoldSliderFloat("##LgtRng", &curObj.lightRange, 0.5f, 80.0f, "%.1f")) sceneDirty = true;
                    }
                    if (curObj.lightType == 2) {
                        Cogent::UI::PropertyRow("Inner Cone");
                        if (Cogent::UI::GoldSliderFloat("##LgtIn", &curObj.lightInnerAngle, 2.0f, 80.0f, "%.0f deg")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Outer Cone");
                        if (Cogent::UI::GoldSliderFloat("##LgtOut", &curObj.lightOuterAngle, 5.0f, 85.0f, "%.0f deg")) sceneDirty = true;
                    } else if (curObj.lightType == 3) {
                        Cogent::UI::PropertyRow("Area Width");
                        if (Cogent::UI::GoldSliderFloat("##LgtAW", &curObj.lightAreaWidth, 0.2f, 12.0f, "%.1f m")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Area Height");
                        if (Cogent::UI::GoldSliderFloat("##LgtAH", &curObj.lightAreaHeight, 0.2f, 12.0f, "%.1f m")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Cast Shadows");
                    if (Cogent::UI::ToggleSwitch("##LgtShd", &curObj.castShadows)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 4. RIGIDBODY & COLLIDER CARD (Only if physics.enabled!) ---
        if (curObj.physics.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompPhysics", Icons::Layers, "RigidBody (Jolt)", &curObj.physics.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##PhyTbl")) {
                    const char* mTypes[3] = { "Static", "Dynamic", "Kinematic" };
                    int mt = static_cast<int>(curObj.physics.motionType);
                    Cogent::UI::PropertyRow("Motion");
                    if (ImGui::Combo("##PhyMot", &mt, mTypes, 3)) { curObj.physics.motionType = static_cast<PhysicsMotionType>(mt); sceneDirty = true; }

                    const char* sTypes[5] = { "Box", "Sphere", "Capsule", "Cylinder", "Auto Mesh" };
                    int st = static_cast<int>(curObj.physics.shapeType);
                    Cogent::UI::PropertyRow("Collider");
                    if (ImGui::Combo("##PhyShp", &st, sTypes, 5)) { curObj.physics.shapeType = static_cast<ColliderShapeType>(st); sceneDirty = true; }

                    Cogent::UI::PropertyRow("Mass (kg)");
                    if (Cogent::UI::GoldSliderFloat("##PhyMass", &curObj.physics.mass, 0.1f, 100.0f, "%.1f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Friction");
                    if (Cogent::UI::GoldSliderFloat("##PhyFric", &curObj.physics.friction, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Restitution");
                    if (Cogent::UI::GoldSliderFloat("##PhyRest", &curObj.physics.restitution, 0.0f, 0.98f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Is Sensor");
                    if (Cogent::UI::ToggleSwitch("##PhySens", &curObj.physics.isSensor)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Anti-Tunnel CCD");
                    if (Cogent::UI::ToggleSwitch("##PhyCCD", &curObj.physics.enableCCD)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 4B. [FIX-58] PHYSICS JOINT / CONSTRAINT CARD (Jolt v5.2.0) ---
        if (curObj.physicsJoint.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompJoint", Icons::Layers, "Physics Joint (Jolt)", &curObj.physicsJoint.enabled, nullptr, true)) {
                auto& j = curObj.physicsJoint;
                if (Cogent::UI::BeginPropertyTable("##JntTbl")) {
                    const char* jTypes[4] = { "Fixed", "Hinge", "Spring / Distance", "Configurable 6-DOF" };
                    int jt = static_cast<int>(j.type);
                    Cogent::UI::PropertyRow("Joint Type");
                    if (ImGui::Combo("##JntTyp", &jt, jTypes, 4)) { j.type = static_cast<PhysicsJointType>(jt); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Connect ID");
                    if (ImGui::DragInt("##JntCID", &j.connectedActorId, 1, -1, 100000)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Anchor Local");
                    if (ImGui::DragFloat3("##JntAnc", glm::value_ptr(j.anchorLocal), 0.05f)) sceneDirty = true;
                    if (j.type == PhysicsJointType::Hinge || j.type == PhysicsJointType::Configurable6DOF) {
                        Cogent::UI::PropertyRow("Axis");
                        if (ImGui::DragFloat3("##JntAx", glm::value_ptr(j.axis), 0.05f)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Limits");
                        if (Cogent::UI::ToggleSwitch("##JntLim", &j.enableLimits)) sceneDirty = true;
                    }
                    if (j.type == PhysicsJointType::Hinge && j.enableLimits) {
                        Cogent::UI::PropertyRow("Min Angle");
                        if (Cogent::UI::GoldSliderFloat("##JntMnA", &j.minAngleDeg, -175.0f, 0.0f, "%.0f deg")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Max Angle");
                        if (Cogent::UI::GoldSliderFloat("##JntMxA", &j.maxAngleDeg, 0.0f, 175.0f, "%.0f deg")) sceneDirty = true;
                    }
                    if (j.type == PhysicsJointType::Hinge) {
                        Cogent::UI::PropertyRow("Motor");
                        if (Cogent::UI::ToggleSwitch("##JntMot", &j.enableMotor)) sceneDirty = true;
                        if (j.enableMotor) {
                            Cogent::UI::PropertyRow("Target Vel");
                            if (Cogent::UI::GoldSliderFloat("##JntMVel", &j.motorTargetVelocity, -20.0f, 20.0f, "%.1f r/s")) sceneDirty = true;
                            Cogent::UI::PropertyRow("Max Torque");
                            if (Cogent::UI::GoldSliderFloat("##JntMTrq", &j.motorMaxTorque, 1.0f, 200.0f, "%.0f Nm")) sceneDirty = true;
                        }
                    }
                    if (j.type == PhysicsJointType::SpringDistance) {
                        Cogent::UI::PropertyRow("Min Dist");
                        if (Cogent::UI::GoldSliderFloat("##JntMnD", &j.minDistance, 0.0f, 10.0f, "%.2f m")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Max Dist");
                        if (Cogent::UI::GoldSliderFloat("##JntMxD", &j.maxDistance, 0.1f, 20.0f, "%.2f m")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Spring Hz");
                        if (Cogent::UI::GoldSliderFloat("##JntFrq", &j.springFrequencyHz, 0.2f, 20.0f, "%.1f Hz")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Damping");
                        if (Cogent::UI::GoldSliderFloat("##JntDmp", &j.springDamping, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    }
                    if (j.type == PhysicsJointType::Configurable6DOF && j.enableLimits) {
                        Cogent::UI::PropertyRow("Lin Limit");
                        if (ImGui::DragFloat3("##Jnt6L", glm::value_ptr(j.linearLimitHalf), 0.05f, 0.0f, 10.0f)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Ang Limit");
                        if (ImGui::DragFloat3("##Jnt6A", glm::value_ptr(j.angularLimitDeg), 1.0f, 1.0f, 175.0f)) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 4C. [FIX-58] AUTO-GENERATED HUMANOID RAGDOLL CARD ---
        if (curObj.ragdoll.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompRagdoll", Icons::Person, "Humanoid Ragdoll (Jolt)", &curObj.ragdoll.enabled, nullptr, true)) {
                auto& r = curObj.ragdoll;
                if (Cogent::UI::BeginPropertyTable("##RagTbl")) {
                    Cogent::UI::PropertyRow("Active Play");
                    if (Cogent::UI::ToggleSwitch("##RagAct", &r.activeInPlay)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Anim Blend");
                    if (Cogent::UI::GoldSliderFloat("##RagBld", &r.physicalAnimBlend, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Mass (kg)");
                    if (Cogent::UI::GoldSliderFloat("##RagMss", &r.totalMassKg, 20.0f, 180.0f, "%.0f kg")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Ang Damp");
                    if (Cogent::UI::GoldSliderFloat("##RagADp", &r.angularDamping, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Impact Trig");
                    if (Cogent::UI::GoldSliderFloat("##RagImp", &r.impactTriggerSpeed, 0.0f, 40.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                if (Cogent::UI::OutlineButton(r.activeInPlay ? "Ragdoll Active (Click to Reset)" : "Enable Ragdoll Test", ImVec2(-FLT_MIN, 22.0f), r.activeInPlay)) {
                    r.activeInPlay = !r.activeInPlay;
                    if (r.activeInPlay && !curObj.skeleton.enabled) {
                        curObj.skeleton.enabled = true;
                        Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                    }
                    sceneDirty = true;
                    PushToast(r.activeInPlay ? "Ragdoll Armed" : "Ragdoll Disarmed", curObj.name + " (Press Play to simulate)", 0);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 4D. [FIX-58] FORCE FIELD / RADIAL IMPULSE CARD ---
        if (curObj.forceField.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompFF", Icons::Sparkle, "Force Field (Jolt)", &curObj.forceField.enabled, nullptr, true)) {
                auto& ff = curObj.forceField;
                if (Cogent::UI::BeginPropertyTable("##FFTbl")) {
                    const char* ffTypes[4] = { "Radial Explosion", "Local Gravity", "Vortex", "Directional Zone" };
                    int fft = static_cast<int>(ff.type);
                    Cogent::UI::PropertyRow("Field Type");
                    if (ImGui::Combo("##FFTyp", &fft, ffTypes, 4)) { ff.type = static_cast<ForceFieldType>(fft); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Radius (m)");
                    if (Cogent::UI::GoldSliderFloat("##FFRad", &ff.radius, 0.5f, 40.0f, "%.1f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Strength");
                    if (Cogent::UI::GoldSliderFloat("##FFStr", &ff.strength, -150.0f, 150.0f, "%.1f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Upward Lift");
                    if (Cogent::UI::GoldSliderFloat("##FFLft", &ff.upwardLift, -1.0f, 2.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Falloff");
                    if (Cogent::UI::ToggleSwitch("##FFFal", &ff.linearFalloff)) sceneDirty = true;
                    Cogent::UI::PropertyRow("One-Shot");
                    if (Cogent::UI::ToggleSwitch("##FFOne", &ff.oneShotPulse)) { ff.pulseFired = false; sceneDirty = true; }
                    if (ff.type == ForceFieldType::DirectionalZone || ff.type == ForceFieldType::Vortex) {
                        Cogent::UI::PropertyRow("Direction");
                        if (ImGui::DragFloat3("##FFDir", glm::value_ptr(ff.direction), 0.05f)) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
                if (Cogent::UI::SecondaryButton("Arm / Re-Fire Pulse", ImVec2(-FLT_MIN, 22.0f))) {
                    ff.pulseFired = false;
                    PushToast("Force Field Armed", curObj.name, 0);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 5. RAY-TRACED REFLECTION CARD (Only if enabled!) ---
        if (curObj.reflection.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompRT", Icons::Sparkle, "RT Reflection", &curObj.reflection.enabled, nullptr, true)) {
                if (!settings.rayTracing) {
                    ImGui::TextColored(C::Warning, "Global Ray Tracing is currently OFF.");
                    if (Cogent::UI::OutlineButton("Enable Global RT Now", ImVec2(-FLT_MIN, 24.0f), true)) {
                        settings.rayTracing = true;
                        PushToast("Ray Tracing Enabled", "Universal Hybrid SSR + LBVH active", 0);
                    }
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                }
                if (curObj.roughness > curObj.reflection.roughnessCutoff) {
                    ImGui::TextColored(C::Warning, "Surface too matte (Rough %.2f > Cutoff %.2f)", curObj.roughness, curObj.reflection.roughnessCutoff);
                    if (Cogent::UI::OutlineButton("Make Mirror Gloss (Rough=0.06)", ImVec2(-FLT_MIN, 24.0f), true)) {
                        curObj.roughness = 0.06f;
                        curObj.metallic  = std::max(curObj.metallic, 0.75f);
                        selectedObject   = curObj.getPushConstant();
                        sceneDirty       = true;
                    }
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                }
                if (Cogent::UI::BeginPropertyTable("##RTTbl")) {
                    const char* rModes[3] = { "Auto Universal", "Software LBVH", "SSR Only" };
                    int rm = static_cast<int>(curObj.reflection.mode);
                    Cogent::UI::PropertyRow("Mode");
                    if (ImGui::Combo("##RTMod", &rm, rModes, 3)) { curObj.reflection.mode = static_cast<GameObject::ReflectionMode>(rm); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Intensity");
                    if (Cogent::UI::GoldSliderFloat("##RTInt", &curObj.reflection.intensity, 0.0f, 2.5f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Rough Cutoff");
                    if (Cogent::UI::GoldSliderFloat("##RTRgh", &curObj.reflection.roughnessCutoff, 0.05f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Receive RT");
                    if (Cogent::UI::ToggleSwitch("##RTRecv", &curObj.reflection.receiveRT)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Visible in RT");
                    if (Cogent::UI::ToggleSwitch("##RTVis", &curObj.reflection.visibleInRT)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 6. SMART SURFACE TAG CARD (Only if tagged!) ---
        if (curObj.surface.tag != SurfaceTagType::None) {
            bool hasTag = true;
            if (Cogent::UI::ComponentCardBegin("CompSurface", Icons::Layers, "Smart Surface", &hasTag, nullptr, true)) {
                if (!hasTag) { curObj.surface.tag = SurfaceTagType::None; sceneDirty = true; }
                if (Cogent::UI::BeginPropertyTable("##SrfTbl")) {
                    const char* sTags[4] = { "None", "Ground", "Water", "Wall" };
                    int st = static_cast<int>(curObj.surface.tag);
                    Cogent::UI::PropertyRow("Surface Tag");
                    if (ImGui::Combo("##SrfTag", &st, sTags, 4)) { curObj.surface.tag = static_cast<SurfaceTagType>(st); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Group ID");
                    if (Cogent::UI::GoldSliderInt("##SrfGrp", &curObj.surface.groupId, 0, 16)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Auto Stitch");
                    if (Cogent::UI::ToggleSwitch("##SrfSt", &curObj.surface.autoStitch)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 7. WIND AFFECTED CARD (Only if enabled!) ---
        if (curObj.wind.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompWind", Icons::Wind, "Wind Affected", &curObj.wind.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##WndTbl")) {
                    const char* wMats[7] = { "None", "Grass", "Leaf", "Hair", "Cloth", "Dust", "Rigid Aero" };
                    int wm = static_cast<int>(curObj.wind.materialType);
                    Cogent::UI::PropertyRow("Material");
                    if (ImGui::Combo("##WndMat", &wm, wMats, 7)) { curObj.wind.materialType = static_cast<WindMaterialType>(wm); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Flexibility");
                    if (Cogent::UI::GoldSliderFloat("##WndFlx", &curObj.wind.flexibility, 0.0f, 2.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Drag Cd");
                    if (Cogent::UI::GoldSliderFloat("##WndCd", &curObj.wind.dragCoeff, 0.05f, 2.5f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Binary Sleep");
                    if (Cogent::UI::ToggleSwitch("##WndSlp", &curObj.wind.sleepOffCamera)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Cam-Ray State");
                    Cogent::UI::DrawBadge(curObj.wind.awakeByCamRay ? "AWAKE" : "BINARY 16B",
                        curObj.wind.awakeByCamRay ? C::Success : C::TextMuted);
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 8. WATER VOLUME / BUOYANCY CARD (Only if WaterVolume or actively buoyant!) ---
        if (curObj.waterVolume.enabled || curObj.buoyancy.inWater) {
            bool en = curObj.waterVolume.enabled ? curObj.waterVolume.enabled : curObj.buoyancy.enabled;
            const char* title = curObj.waterVolume.enabled ? "Water Volume" : "Buoyancy Hull";
            if (Cogent::UI::ComponentCardBegin("CompWater", Icons::Water, title, &en, nullptr, true)) {
                if (curObj.waterVolume.enabled) curObj.waterVolume.enabled = en;
                else curObj.buoyancy.enabled = en;
                if (Cogent::UI::BeginPropertyTable("##WatTbl")) {
                    if (curObj.waterVolume.enabled) {
                        Cogent::UI::PropertyRow("Wave Amp");
                        Cogent::UI::GoldSliderFloat("##WvAmp", &curObj.waterVolume.waveAmplitude, 0.0f, 1.5f, "%.2f m");
                        Cogent::UI::PropertyRow("Wave Speed");
                        Cogent::UI::GoldSliderFloat("##WvSpd", &curObj.waterVolume.waveSpeed, 0.0f, 4.0f, "%.2f");
                        Cogent::UI::PropertyRow("Density");
                        Cogent::UI::GoldSliderFloat("##WvDen", &curObj.waterVolume.density, 400.0f, 1800.0f, "%.0f");
                    } else {
                        Cogent::UI::PropertyRow("Buoyancy");
                        Cogent::UI::GoldSliderFloat("##ByFac", &curObj.buoyancy.buoyancyFactor, 0.1f, 3.0f, "%.2fx");
                        Cogent::UI::PropertyRow("8-Pt Hull");
                        Cogent::UI::ToggleSwitch("##ByMP", &curObj.buoyancy.multiPointHull);
                    }
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 9. SKELETON / FOOTCONTACT / SPRINGBONE CARD (Only if attached!) ---
        if (curObj.skeleton.enabled || curObj.footContact.enabled || curObj.springBone.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompSkel", Icons::Person, "Skeleton & Rig", &curObj.skeleton.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##SkTbl")) {
                    if (curObj.skeleton.enabled) {
                        const char* archs[4] = { "None", "Humanoid", "Quadruped", "Avian" };
                        int av = static_cast<int>(curObj.skeleton.archetype);
                        Cogent::UI::PropertyRow("Archetype");
                        if (ImGui::Combo("##SkArch", &av, archs, 4)) {
                            curObj.skeleton.archetype = static_cast<RigArchetype>(av);
                            if (av > 0) {
                                Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                                pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                            }
                            sceneDirty = true;
                        }
                        const char* anims[4] = { "Idle", "Walk", "Run", "Wave" };
                        int anv = static_cast<int>(curObj.skeleton.animState);
                        Cogent::UI::PropertyRow("Anim State");
                        if (ImGui::Combo("##SkAn", &anv, anims, 4)) { curObj.skeleton.animState = static_cast<SkeletonAnimState>(anv); sceneDirty = true; }
                        Cogent::UI::PropertyRow("Dual Quat Skinning");
                        if (Cogent::UI::ToggleSwitch("##SkDQS", &curObj.skeleton.useDualQuatSkinning)) sceneDirty = true;
                        // [FIX-119] Relaxed / Subtle Secondary Physics Feel Preset & Intensity right inside Inspector!
                        const char* feelLabels[4] = { "Off (Pure Anim)", "Relaxed (Default)", "Natural", "Dynamic" };
                        int feelIdx = std::clamp(static_cast<int>(curObj.skeleton.physicsFeelPreset), 0, 3);
                        Cogent::UI::PropertyRow("Physics Feel");
                        if (ImGui::Combo("##SkFeel", &feelIdx, feelLabels, 4)) {
                            Cogent::Animation::SkeletonSystem::ApplyPhysicsFeelPreset(
                                curObj.skeleton, static_cast<PhysicsFeelPreset>(feelIdx));
                            sceneDirty = true;
                        }
                        Cogent::UI::PropertyRow("Phys Intensity");
                        float pct = curObj.skeleton.physicsIntensity * 100.0f;
                        if (Cogent::UI::GoldSliderFloat("##SkPInt", &pct, 0.0f, 100.0f, "%.0f%%")) {
                            curObj.skeleton.physicsIntensity = std::clamp(pct * 0.01f, 0.0f, 1.0f);
                            curObj.skeleton.enableBonePhysics = (curObj.skeleton.physicsIntensity > 0.005f);
                            if (!curObj.skeleton.enableBonePhysics) curObj.skeleton.physicsFeelPreset = PhysicsFeelPreset::Off;
                            else if (curObj.skeleton.physicsFeelPreset == PhysicsFeelPreset::Off) curObj.skeleton.physicsFeelPreset = PhysicsFeelPreset::Relaxed;
                            sceneDirty = true;
                        }
                    }
                    if (curObj.footContact.enabled) {
                        Cogent::UI::PropertyRow("FootContact");
                        Cogent::UI::DrawBadge(Cogent::Animation::SkeletonSystem::SurfaceKindName(curObj.footContact.lastSurface), C::Success);
                    }
                    if (curObj.springBone.enabled) {
                        Cogent::UI::PropertyRow("Spring Wind");
                        Cogent::UI::GoldSliderFloat("##SpWnd", &curObj.springBone.windInfluence, 0.0f, 3.0f, "%.2fx");
                    }
                    Cogent::UI::EndPropertyTable();
                }
                if (curObj.skeleton.enabled) {
                    if (Cogent::UI::SecondaryButton("Auto-Partition", ImVec2(-FLT_MIN, 24.0f))) {
                        pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                    }

                    // [FIX-57] Animation IK Suite (Foot IK, Look-At IK, Right-Hand Two-Bone IK, FABRIK Chain)
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    auto& ik = curObj.skeleton.ikConfig;
                    const bool anyIK = ik.enableFootIK || ik.enableLookAtIK || ik.enableHandIK || ik.enableFabrik;
                    if (ImGui::CollapsingHeader("Animation IK Suite (Fix-57)##Fix57IK", anyIK ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        if (Cogent::UI::BeginPropertyTable("##IKTbl")) {
                            Cogent::UI::PropertyRow("Edit Preview");
                            if (Cogent::UI::ToggleSwitch("##IKPrev", &ik.previewIKInEdit)) sceneDirty = true;

                            Cogent::UI::PropertyRow("Foot IK");
                            if (Cogent::UI::ToggleSwitch("##IKFoot", &ik.enableFootIK)) sceneDirty = true;
                            if (ik.enableFootIK) {
                                Cogent::UI::PropertyRow("Foot Weight");
                                if (Cogent::UI::GoldSliderFloat("##IKFtW", &ik.footIKWeight, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Pelvis Drop");
                                if (Cogent::UI::GoldSliderFloat("##IKPvD", &ik.maxPelvisDrop, 0.05f, 0.8f, "%.2f m")) sceneDirty = true;
                            }

                            Cogent::UI::PropertyRow("Look-At IK");
                            if (Cogent::UI::ToggleSwitch("##IKLook", &ik.enableLookAtIK)) sceneDirty = true;
                            if (ik.enableLookAtIK) {
                                Cogent::UI::PropertyRow("Look Weight");
                                if (Cogent::UI::GoldSliderFloat("##IKLkW", &ik.lookAtWeight, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Look Target");
                                if (ImGui::DragFloat3("##IKLkT", glm::value_ptr(ik.lookAtTarget), 0.05f)) sceneDirty = true;
                                Cogent::UI::PropertyRow("Yaw Limit");
                                if (Cogent::UI::GoldSliderFloat("##IKLkY", &ik.lookAtMaxYawDeg, 10.0f, 100.0f, "%.0f deg")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Pitch Limit");
                                if (Cogent::UI::GoldSliderFloat("##IKLkP", &ik.lookAtMaxPitchDeg, 10.0f, 70.0f, "%.0f deg")) sceneDirty = true;
                            }

                            Cogent::UI::PropertyRow("Hand 2-Bone IK");
                            if (Cogent::UI::ToggleSwitch("##IKHand", &ik.enableHandIK)) sceneDirty = true;
                            if (ik.enableHandIK) {
                                Cogent::UI::PropertyRow("Hand Weight");
                                if (Cogent::UI::GoldSliderFloat("##IKHdW", &ik.rightHandWeight, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Hand Target");
                                if (ImGui::DragFloat3("##IKHdT", glm::value_ptr(ik.rightHandTarget), 0.02f)) sceneDirty = true;
                                Cogent::UI::PropertyRow("Elbow Pole");
                                if (ImGui::DragFloat3("##IKHdP", glm::value_ptr(ik.rightHandPole), 0.02f)) sceneDirty = true;
                            }

                            Cogent::UI::PropertyRow("FABRIK Chain");
                            if (Cogent::UI::ToggleSwitch("##IKFab", &ik.enableFabrik)) sceneDirty = true;
                            if (ik.enableFabrik) {
                                int maxB = static_cast<int>(curObj.skeleton.bones.size()) - 1;
                                Cogent::UI::PropertyRow("Root Bone #");
                                if (ImGui::DragInt("##IKFbR", &ik.fabrikRootBone, 1, -1, std::max(0, maxB))) sceneDirty = true;
                                Cogent::UI::PropertyRow("Tip Bone #");
                                if (ImGui::DragInt("##IKFbE", &ik.fabrikTipBone, 1, -1, std::max(0, maxB))) sceneDirty = true;
                                Cogent::UI::PropertyRow("Chain Target");
                                if (ImGui::DragFloat3("##IKFbT", glm::value_ptr(ik.fabrikTarget), 0.02f)) sceneDirty = true;
                                Cogent::UI::PropertyRow("Cone Limit");
                                if (Cogent::UI::GoldSliderFloat("##IKFbC", &ik.fabrikConeDeg, 0.0f, 120.0f, "%.0f deg")) sceneDirty = true;
                            }
                            Cogent::UI::EndPropertyTable();
                        }
                    }

                    // [FIX-57] Morph Targets / Blendshapes (Facial Expressions & Lip-Sync)
                    if (sceneMeshes && curObj.meshID >= 0 && curObj.meshID < static_cast<int>(sceneMeshes->size())) {
                        const auto& morphs = (*sceneMeshes)[curObj.meshID].getMorphTargets();
                        if (!morphs.empty()) {
                            if (curObj.skeleton.morphWeights.size() != morphs.size()) {
                                curObj.skeleton.morphWeights.assign(morphs.size(), 0.0f);
                                curObj.skeleton.morphNames.clear();
                                for (const auto& mt : morphs) curObj.skeleton.morphNames.push_back(mt.name);
                            }
                            char mHdr[72];
                            snprintf(mHdr, sizeof(mHdr), "Morph Targets / Blendshapes (%zu)##Fix57Morph", morphs.size());
                            if (ImGui::CollapsingHeader(mHdr)) {
                                if (Cogent::UI::BeginPropertyTable("##MorphTbl")) {
                                    for (size_t mi = 0; mi < morphs.size(); ++mi) {
                                        ImGui::PushID(static_cast<int>(5700 + mi));
                                        Cogent::UI::PropertyRow(morphs[mi].name.c_str());
                                        if (Cogent::UI::GoldSliderFloat("##MW", &curObj.skeleton.morphWeights[mi], 0.0f, 1.0f, "%.2f")) {
                                            sceneDirty = true;
                                        }
                                        ImGui::PopID();
                                    }
                                    Cogent::UI::EndPropertyTable();
                                }
                                if (Cogent::UI::SecondaryButton("Reset All Morphs", ImVec2(-FLT_MIN, 20.0f))) {
                                    std::fill(curObj.skeleton.morphWeights.begin(), curObj.skeleton.morphWeights.end(), 0.0f);
                                    sceneDirty = true;
                                }
                            }
                        }
                    }
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 10. AI AGENT & PURE ML CARD (Only if enabled!) ---
        if (curObj.aiAgent.enabled || curObj.aiAgent.isAITarget) {
            if (Cogent::UI::ComponentCardBegin("CompAI", Icons::Graph, "AI Agent & CogentML", &curObj.aiAgent.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##AITbl")) {
                    const char* modes[6] = { "Idle", "Patrol", "Chase", "Flee", "Guard", "Wander" };
                    int mv = static_cast<int>(curObj.aiAgent.mode);
                    Cogent::UI::PropertyRow("Behavior");
                    if (ImGui::Combo("##AIMd", &mv, modes, 6)) { curObj.aiAgent.mode = static_cast<AIBehaviorMode>(mv); sceneDirty = true; }
                    Cogent::UI::PropertyRow("Speed");
                    Cogent::UI::GoldSliderFloat("##AISp", &curObj.aiAgent.moveSpeed, 0.5f, 10.0f, "%.1f m/s");
                    Cogent::UI::PropertyRow("Vision FOV");
                    Cogent::UI::GoldSliderFloat("##AIFv", &curObj.aiAgent.visionFovDeg, 20.0f, 220.0f, "%.0f deg");
                    Cogent::UI::PropertyRow("BT + Pure ML");
                    Cogent::UI::ToggleSwitch("##AIML", &curObj.aiAgent.useBehaviorTreeML);
                    if (curObj.aiAgent.useBehaviorTreeML) {
                        Cogent::UI::PropertyRow("Health");
                        Cogent::UI::GoldSliderFloat("##AIHP", &curObj.aiAgent.agentHealth, 0.0f, 1.0f, "%.2f");
                    }
                    Cogent::UI::PropertyRow("AI Target");
                    Cogent::UI::ToggleSwitch("##AITg", &curObj.aiAgent.isAITarget);
                    Cogent::UI::EndPropertyTable();
                }

                // [FIX-31] Per-AI-Agent Allowed NavMesh Sectors & Area Filter Masks
                if (curObj.aiAgent.enabled) {
                    ImGui::Spacing();
                    ImGui::Separator();
                    ImGui::TextColored(C::GoldHover, "Allowed Nav Sectors (Per-Agent Zone)");
                    int sCols = 4, sRows = 4;
                    if (aiNavSystem && aiNavSystem->getNavGrid() && aiNavSystem->getNavGrid()->isValid()) {
                        sCols = std::max(1, aiNavSystem->getNavGrid()->getSectorCols());
                        sRows = std::max(1, aiNavSystem->getNavGrid()->getSectorRows());
                    }
                    float availW = ImGui::GetContentRegionAvail().x;
                    float gap = 3.0f;
                    float btnW = std::max(24.0f, (availW - gap * static_cast<float>(sCols - 1)) / static_cast<float>(sCols));
                    for (int gy = sRows - 1; gy >= 0; --gy) {
                        for (int gx = 0; gx < sCols; ++gx) {
                            int sid = gy * sCols + gx;
                            if (sid >= 32) continue;
                            if (gx > 0) ImGui::SameLine(0.0f, gap);
                            ImGui::PushID(6000 + sid);
                            uint32_t bit = (1u << static_cast<uint32_t>(sid));
                            bool allowed = (curObj.aiAgent.allowedSectorMask & bit) != 0u;
                            char lbl[16];
                            snprintf(lbl, sizeof(lbl), "%d,%d", gx, gy);
                            ImGui::PushStyleColor(ImGuiCol_Button, allowed ? C::Hex(0x166534, 0.88f) : C::Hex(0x334155, 0.72f));
                            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, allowed ? C::Hex(0x15803D, 1.0f) : C::Hex(0x475569, 0.95f));
                            if (ImGui::Button(lbl, ImVec2(btnW, 20.0f))) {
                                curObj.aiAgent.allowedSectorMask ^= bit;
                                curObj.aiAgent.currentPath.clear();
                                sceneDirty = true;
                            }
                            ImGui::PopStyleColor(2);
                            ImGui::PopID();
                        }
                    }
                    ImGui::Dummy(ImVec2(0.0f, 3.0f));
                    float qW = std::max(46.0f, (availW - 8.0f) / 3.0f);
                    if (Cogent::UI::OutlineButton("All##AISecAll", ImVec2(qW, 20.0f), curObj.aiAgent.allowedSectorMask == 0xFFFFFFFFu)) {
                        curObj.aiAgent.allowedSectorMask = 0xFFFFFFFFu;
                        curObj.aiAgent.currentPath.clear();
                        sceneDirty = true;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (Cogent::UI::SecondaryButton("Left##AISecL", ImVec2(qW, 20.0f))) {
                        uint32_t m = 0u;
                        for (int gy = 0; gy < sRows; ++gy)
                            for (int gx = 0; gx < std::max(1, sCols / 2); ++gx)
                                m |= (1u << static_cast<uint32_t>(gy * sCols + gx));
                        curObj.aiAgent.allowedSectorMask = m;
                        curObj.aiAgent.currentPath.clear();
                        sceneDirty = true;
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (Cogent::UI::SecondaryButton("Right##AISecR", ImVec2(qW, 20.0f))) {
                        uint32_t m = 0u;
                        for (int gy = 0; gy < sRows; ++gy)
                            for (int gx = std::max(1, sCols / 2); gx < sCols; ++gx)
                                m |= (1u << static_cast<uint32_t>(gy * sCols + gx));
                        curObj.aiAgent.allowedSectorMask = m;
                        curObj.aiAgent.currentPath.clear();
                        sceneDirty = true;
                    }

                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::TextSecondary, "Allowed Areas:");
                    struct AreaOpt { const char* lbl; uint8_t id; };
                    const AreaOpt areaOpts[] = {
                        { "Walk", 1 }, { "Road", 3 }, { "Water", 4 }, { "Jump", 5 }, { "Hazard", 6 }, { "A", 7 }, { "B", 8 }
                    };
                    for (int ai = 0; ai < 7; ++ai) {
                        if (ai > 0 && ai != 4) ImGui::SameLine(0.0f, 4.0f);
                        ImGui::PushID(6200 + ai);
                        uint16_t bit = static_cast<uint16_t>(1u << areaOpts[ai].id);
                        bool on = (curObj.aiAgent.allowedAreaMask & bit) != 0u;
                        if (Cogent::UI::OutlineButton(areaOpts[ai].lbl, ImVec2(0.0f, 20.0f), on)) {
                            curObj.aiAgent.allowedAreaMask ^= bit;
                            curObj.aiAgent.currentPath.clear();
                            sceneDirty = true;
                        }
                        ImGui::PopID();
                    }

                    // [FIX-63] Advanced AI Suite: GOAP Planner, Utility AI & EQS Cover Query
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    auto& aa = curObj.aiAdvanced;
                    const bool anyAdvAI = aa.enableGOAP || aa.enableUtilityAI || aa.enableEQS;
                    if (ImGui::CollapsingHeader("Advanced AI (GOAP / Utility / EQS)##Fix63AI", anyAdvAI ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                        if (Cogent::UI::BeginPropertyTable("##AdvAITbl")) {
                            Cogent::UI::PropertyRow("GOAP Planner");
                            if (Cogent::UI::ToggleSwitch("##AIGOAP", &aa.enableGOAP)) sceneDirty = true;
                            Cogent::UI::PropertyRow("Utility AI");
                            if (Cogent::UI::ToggleSwitch("##AIUtil", &aa.enableUtilityAI)) sceneDirty = true;
                            Cogent::UI::PropertyRow("EQS Tactical");
                            if (Cogent::UI::ToggleSwitch("##AIEQS", &aa.enableEQS)) sceneDirty = true;
                            if (aa.enableEQS) {
                                Cogent::UI::PropertyRow("Search Radius");
                                if (Cogent::UI::GoldSliderFloat("##EQSRad", &aa.eqsSearchRadius, 2.0f, 30.0f, "%.1f m")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Pref. Dist");
                                if (Cogent::UI::GoldSliderFloat("##EQSDst", &aa.eqsPrefDist, 1.0f, 25.0f, "%.1f m")) sceneDirty = true;
                                Cogent::UI::PropertyRow("Prefer Cover");
                                if (Cogent::UI::ToggleSwitch("##EQSCov", &aa.eqsPreferCover)) sceneDirty = true;
                            }
                            Cogent::UI::EndPropertyTable();
                        }
                    }
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 11. 3D AUDIO SOURCE CARD (Only if enabled!) ---
        if (curObj.audio.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompAudio", Icons::Audio, "Audio Source 3D", &curObj.audio.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##AudTbl")) {
                    // [FIX-29] Event Cue Picker directly from Audio Asset & Event Bank
                    if (audioEngine) {
                        Cogent::UI::PropertyRow("Event Cue");
                        const char* curEvLbl = curObj.audio.eventName.empty() ? "(Custom Clip)" : curObj.audio.eventName.c_str();
                        if (ImGui::BeginCombo("##AudEvCue", curEvLbl)) {
                            if (ImGui::Selectable("(None / Custom Clip)", curObj.audio.eventName.empty())) {
                                curObj.audio.eventName.clear();
                                sceneDirty = true;
                            }
                            for (const auto& ev : audioEngine->getEventBank()) {
                                bool sel = (curObj.audio.eventName == ev.name);
                                if (ImGui::Selectable(ev.name.c_str(), sel)) {
                                    curObj.audio.eventName   = ev.name;
                                    if (!ev.clips.empty()) curObj.audio.clipPath = ev.clips[0];
                                    curObj.audio.bus         = ev.bus;
                                    curObj.audio.volume      = ev.volume;
                                    curObj.audio.pitch       = ev.pitch;
                                    curObj.audio.loop        = ev.loop;
                                    curObj.audio.spatial3D   = ev.spatial3D;
                                    curObj.audio.minDistance = ev.minDistance;
                                    curObj.audio.maxDistance = ev.maxDistance;
                                    sceneDirty = true;
                                }
                            }
                            ImGui::EndCombo();
                        }
                    }

                    Cogent::UI::PropertyRow("Clip");
                    std::string clipDisp = curObj.audio.clipPath.empty()
                        ? "(None)"
                        : std::filesystem::path(curObj.audio.clipPath).filename().string();
                    ImGui::TextColored(C::TextSecondary, "%s", clipDisp.c_str());

                    Cogent::UI::PropertyRow("Bus");
                    const char* busOpts[5] = { "Master", "SFX", "Music", "UI", "Ambient" };
                    int bIdx = std::clamp(static_cast<int>(curObj.audio.bus), 0, 4);
                    if (ImGui::Combo("##AudBus", &bIdx, busOpts, 5)) {
                        curObj.audio.bus = static_cast<AudioBusType>(bIdx);
                        sceneDirty = true;
                    }

                    Cogent::UI::PropertyRow("Volume");
                    if (Cogent::UI::GoldSliderFloat("##AudVol", &curObj.audio.volume, 0.0f, 1.5f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Pitch");
                    if (Cogent::UI::GoldSliderFloat("##AudPit", &curObj.audio.pitch, 0.25f, 2.5f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Play On Awake");
                    if (Cogent::UI::ToggleSwitch("##AudAwk", &curObj.audio.playOnAwake)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Loop");
                    if (Cogent::UI::ToggleSwitch("##AudLp", &curObj.audio.loop)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Spatial 3D");
                    if (Cogent::UI::ToggleSwitch("##Aud3D", &curObj.audio.spatial3D)) sceneDirty = true;
                    if (curObj.audio.spatial3D) {
                        Cogent::UI::PropertyRow("Min / Max Dist");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        float d[2] = { curObj.audio.minDistance, curObj.audio.maxDistance };
                        if (ImGui::DragFloat2("##AudDist", d, 0.25f, 0.1f, 150.0f, "%.1f m")) {
                            curObj.audio.minDistance = std::max(0.1f, d[0]);
                            curObj.audio.maxDistance = std::max(curObj.audio.minDistance + 0.5f, d[1]);
                            sceneDirty = true;
                        }
                    }
                    Cogent::UI::EndPropertyTable();
                }
                if (audioEngine && (!curObj.audio.eventName.empty() || !curObj.audio.clipPath.empty())) {
                    if (Cogent::UI::OutlineButton("Test Audio", ImVec2(-FLT_MIN, 24.0f), true)) {
                        glm::vec3 pos(curObj.model[3]);
                        if (!curObj.audio.eventName.empty()) {
                            audioEngine->playEvent(curObj.audio.eventName, 1.0f, curObj.audio.spatial3D, pos);
                        } else {
                            audioEngine->playOneShot(curObj.audio.clipPath, curObj.audio.bus, curObj.audio.volume, curObj.audio.spatial3D, pos, curObj.audio.pitch);
                        }
                    }
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 12. VFX PARTICLE EMITTER CARD (Fix-12 / Fix-35: Per-Actor Custom Sprite + Dual Blend GPU VFX!) ---
        if (curObj.vfx.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompVFX", Icons::Sparkle, "VFX Particle Emitter", &curObj.vfx.enabled, nullptr, true)) {
                auto markVfxDirty = [&]() {
                    curObj.vfx.dirty = true;
                    sceneDirty = true;
                };
                if (Cogent::UI::BeginPropertyTable("##VfxCompTbl")) {
                    const char* presets[5] = { "Gold Sparks", "Ember Fire", "Arcane Portal", "Heavy Smoke", "Cyber Snow" };
                    Cogent::UI::PropertyRow("Preset");
                    if (ImGui::Combo("##VfxPre", &curObj.vfx.presetId, presets, 5)) {
                        if (curObj.vfx.presetId == 0) {
                            curObj.vfx.emitterShape = 0; curObj.vfx.blendMode = 0;
                            curObj.vfx.startColor = {1.00f, 0.90f, 0.44f}; curObj.vfx.midColor = {1.00f, 0.64f, 0.16f}; curObj.vfx.endColor = {0.95f, 0.32f, 0.06f};
                            curObj.vfx.gravityZ = -6.2f; curObj.vfx.swirlStrength = 2.6f; curObj.vfx.startSize = 0.065f;
                        } else if (curObj.vfx.presetId == 1) {
                            curObj.vfx.emitterShape = 2; curObj.vfx.blendMode = 0;
                            curObj.vfx.startColor = {1.00f, 0.72f, 0.22f}; curObj.vfx.midColor = {1.00f, 0.34f, 0.06f}; curObj.vfx.endColor = {0.55f, 0.05f, 0.02f};
                            curObj.vfx.gravityZ = 2.8f; curObj.vfx.swirlStrength = 1.4f; curObj.vfx.startSize = 0.095f;
                        } else if (curObj.vfx.presetId == 2) {
                            curObj.vfx.emitterShape = 4; curObj.vfx.blendMode = 0;
                            curObj.vfx.startColor = {0.32f, 0.88f, 1.00f}; curObj.vfx.midColor = {0.45f, 0.45f, 1.00f}; curObj.vfx.endColor = {0.76f, 0.18f, 1.00f};
                            curObj.vfx.gravityZ = 0.0f; curObj.vfx.swirlStrength = 5.5f; curObj.vfx.startSize = 0.075f;
                        } else if (curObj.vfx.presetId == 3) {
                            curObj.vfx.emitterShape = 2; curObj.vfx.blendMode = 1;
                            curObj.vfx.startColor = {0.32f, 0.34f, 0.38f}; curObj.vfx.midColor = {0.20f, 0.21f, 0.24f}; curObj.vfx.endColor = {0.08f, 0.09f, 0.11f};
                            curObj.vfx.gravityZ = 1.4f; curObj.vfx.swirlStrength = 0.9f; curObj.vfx.startSize = 0.18f;
                        } else {
                            curObj.vfx.emitterShape = 3; curObj.vfx.blendMode = 0;
                            curObj.vfx.startColor = {0.76f, 0.92f, 1.00f}; curObj.vfx.midColor = {0.48f, 0.75f, 1.00f}; curObj.vfx.endColor = {0.22f, 0.52f, 0.95f};
                            curObj.vfx.gravityZ = -1.6f; curObj.vfx.swirlStrength = 1.1f; curObj.vfx.startSize = 0.055f;
                        }
                        curObj.vfx.burstRequested = true;
                        markVfxDirty();
                    }
                    Cogent::UI::PropertyRow("Blend Mode");
                    const char* blendOpts[2] = { "Additive HDR", "Alpha Blend" };
                    if (ImGui::Combo("##VfxBld", &curObj.vfx.blendMode, blendOpts, 2)) markVfxDirty();
                    Cogent::UI::PropertyRow("Shape");
                    const char* shapeOpts[5] = { "Sphere", "Point", "Cone", "Box", "Ring" };
                    if (ImGui::Combo("##VfxShp", &curObj.vfx.emitterShape, shapeOpts, 5)) markVfxDirty();
                    Cogent::UI::PropertyRow("Sprite Image");
                    std::string spLbl = curObj.vfx.customTexturePath.empty()
                        ? "(Procedural Glow)"
                        : std::filesystem::path(curObj.vfx.customTexturePath).filename().string();
                    ImGui::TextColored(curObj.vfx.customTexturePath.empty() ? C::TextSecondary : C::GoldHover, "%s", spLbl.c_str());
                    Cogent::UI::PropertyRow("Depth Test");
                    if (Cogent::UI::ToggleSwitch("##VfxDep", &curObj.vfx.depthTest)) markVfxDirty();
                    Cogent::UI::PropertyRow("Flipbook C/R");
                    if (ImGui::DragInt2("##VfxFb", &curObj.vfx.flipbookCols, 0.2f, 1, 16)) {
                        curObj.vfx.flipbookCols = std::clamp(curObj.vfx.flipbookCols, 1, 16);
                        curObj.vfx.flipbookRows = std::clamp(curObj.vfx.flipbookRows, 1, 16);
                        markVfxDirty();
                    }
                    Cogent::UI::PropertyRow("Preview Edit");
                    if (Cogent::UI::ToggleSwitch("##VfxPrev", &curObj.vfx.previewInEditor)) markVfxDirty();
                    Cogent::UI::PropertyRow("Particles");
                    if (Cogent::UI::GoldSliderInt("##VfxCnt", &curObj.vfx.particleCount, 256, 65536)) markVfxDirty();
                    Cogent::UI::PropertyRow("Emit Radius");
                    if (Cogent::UI::GoldSliderFloat("##VfxRad", &curObj.vfx.emitRadius, 0.05f, 4.0f, "%.2f m")) markVfxDirty();
                    Cogent::UI::PropertyRow("Spread");
                    if (Cogent::UI::GoldSliderFloat("##VfxSpr", &curObj.vfx.velocitySpread, 0.1f, 10.0f, "%.1f")) markVfxDirty();
                    Cogent::UI::PropertyRow("Gravity Z");
                    if (Cogent::UI::GoldSliderFloat("##VfxGrv", &curObj.vfx.gravityZ, -15.0f, 10.0f, "%.1f")) markVfxDirty();
                    Cogent::UI::PropertyRow("Swirl");
                    if (Cogent::UI::GoldSliderFloat("##VfxSwl", &curObj.vfx.swirlStrength, 0.0f, 8.0f, "%.1f")) markVfxDirty();
                    Cogent::UI::PropertyRow("Start Size");
                    if (Cogent::UI::GoldSliderFloat("##VfxSSz", &curObj.vfx.startSize, 0.01f, 0.65f, "%.3f")) markVfxDirty();
                    Cogent::UI::PropertyRow("Spin Speed");
                    if (Cogent::UI::GoldSliderFloat("##VfxRot", &curObj.vfx.rotationSpeed, -8.0f, 8.0f, "%.1f")) markVfxDirty();
                    Cogent::UI::PropertyRow("Start Color");
                    if (ImGui::ColorEdit3("##VfxSC", glm::value_ptr(curObj.vfx.startColor), ImGuiColorEditFlags_NoInputs)) markVfxDirty();
                    Cogent::UI::PropertyRow("Mid Color");
                    if (ImGui::ColorEdit3("##VfxMC", glm::value_ptr(curObj.vfx.midColor), ImGuiColorEditFlags_NoInputs)) markVfxDirty();
                    Cogent::UI::PropertyRow("End Color");
                    if (ImGui::ColorEdit3("##VfxEC", glm::value_ptr(curObj.vfx.endColor), ImGuiColorEditFlags_NoInputs)) markVfxDirty();
                    Cogent::UI::PropertyRow("HDR Bloom");
                    if (Cogent::UI::GoldSliderFloat("##VfxBlm", &curObj.vfx.hdrBloomBoost, 0.5f, 6.0f, "%.1fx")) markVfxDirty();
                    Cogent::UI::EndPropertyTable();
                }
                float halfW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (Cogent::UI::SecondaryButton("Import PNG...", ImVec2(halfW, 22.0f))) {
                    std::string picked = Cogent::Platform::PickImageFileNative(L"Import Particle Sprite Image");
                    if (!picked.empty()) {
                        curObj.vfx.customTexturePath = picked;
                        curObj.vfx.burstRequested = true;
                        markVfxDirty();
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::SecondaryButton("Clear Image", ImVec2(halfW, 22.0f))) {
                    curObj.vfx.customTexturePath.clear();
                    markVfxDirty();
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (Cogent::UI::OutlineButton("Trigger Particle Burst", ImVec2(-FLT_MIN, 24.0f), true)) {
                    curObj.vfx.burstRequested = true;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 12B. [FIX-17] UNITY-STYLE CUSTOM ANIMATOR CONTROLLER CARD ---
        if (curObj.animator.enabled) {
            if (!curObj.animator.controller) {
                curObj.animator.controller = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
                curObj.animator.controller->name = curObj.name + "_Animator";
            }
            auto& ac = *curObj.animator.controller;
            if (Cogent::UI::ComponentCardBegin("AnimCtrlCard", Icons::Person, "Animator Controller", &curObj.animator.enabled, nullptr, true)) {
                if (Cogent::UI::BeginPropertyTable("##AnimCtrlTbl")) {
                    Cogent::UI::PropertyRow("Controller");
                    ImGui::TextColored(C::GoldHover, "%s", ac.name.c_str());

                    Cogent::UI::PropertyRow("States / Params");
                    ImGui::TextColored(C::TextSecondary, "%zu states | %zu params | %zu trans",
                        ac.states.size(), ac.parameters.size(), ac.transitions.size());

                    Cogent::UI::PropertyRow("Active State");
                    const auto* activeSt = ac.findState(ac.activeStateId);
                    ImGui::TextColored(activeSt ? C::Success : C::TextMuted, "%s", activeSt ? activeSt->name.c_str() : "(None)");
                    Cogent::UI::EndPropertyTable();
                }
                if (Cogent::UI::OutlineButton("Open Animator Window", ImVec2(-FLT_MIN, 24.0f), true)) {
                    settings.panelAnimStateMachine = true;
                    ImGui::SetWindowFocus("Animation State Machine");
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 13. BLUEPRINT / LUAU SCRIPT CARD (Only if assigned!) ---
        if (!curObj.blueprintPath.empty() || !curObj.scriptPath.empty()) {
            if (Cogent::UI::ComponentCardBegin("CompScript", Icons::Code, "Blueprint & Luau Script", nullptr, nullptr, true)) {
                if (!curObj.blueprintPath.empty()) ImGui::TextColored(C::GoldHover, "BP: %s", curObj.blueprintPath.c_str());
                if (!curObj.scriptPath.empty())    ImGui::TextColored(C::InfoCyan,  "Luau: %s", curObj.scriptPath.c_str());
                if (Cogent::UI::SecondaryButton("Open in Blueprint & Code", ImVec2(-FLT_MIN, 24.0f))) {
                    activeWorkspace = WorkspaceMode::BlueprintCode;
                    workspaceLayoutDirty = true;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 14. [FIX-53] IN-GAME UI WIDGET & RECTTRANSFORM INSPECTOR CARD ---
        if (curObj.hasUIWidget) {
            bool uiOn = curObj.hasUIWidget;
            if (Cogent::UI::ComponentCardBegin("CompUIWidget", Icons::Layers,
                    Cogent::UIWidgetComponent::TypeLabel(curObj.uiWidget.type), &uiOn, nullptr, true)) {
                auto& w  = curObj.uiWidget;
                auto& rt = w.rect;

                // Visual 9-Point Anchor Picker + Full Stretch
                ImGui::TextColored(C::GoldPrimary, "RectTransform Anchor Preset");
                const int curPreset = rt.GetAnchorPreset();
                const char* anchorLbls[9] = { "TL", "TC", "TR", "ML", "MC", "MR", "BL", "BC", "BR" };
                ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 3.0f));
                for (int row = 0; row < 3; ++row) {
                    for (int col = 0; col < 3; ++col) {
                        int idx = row * 3 + col;
                        if (col > 0) ImGui::SameLine();
                        if (Cogent::UI::OutlineButton(anchorLbls[idx], ImVec2(34.0f, 22.0f), curPreset == idx)) {
                            PushUndoState(gameObjects);
                            rt.SetAnchorPreset(idx);
                            sceneDirty = true;
                        }
                    }
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (Cogent::UI::OutlineButton("Stretch", ImVec2(68.0f, 22.0f), curPreset == 9)) {
                    PushUndoState(gameObjects);
                    rt.SetAnchorPreset(9);
                    sceneDirty = true;
                }
                ImGui::PopStyleVar();
                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                if (Cogent::UI::BeginPropertyTable("##UIWidgetRectTbl")) {
                    int wTypeInt = static_cast<int>(w.type);
                    const char* wTypes[10] = {
                        "Canvas", "Text", "Button", "Shape / Panel", "Image",
                        "Progress Bar", "Slider", "Checkbox", "Input Field", "Dropdown"
                    };
                    Cogent::UI::PropertyRow("Widget Type");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::Combo("##UITypeCmb", &wTypeInt, wTypes, 10)) {
                        w.type = static_cast<Cogent::UIWidgetType>(wTypeInt);
                        sceneDirty = true;
                    }
                    if (w.type == Cogent::UIWidgetType::Canvas) {
                        Cogent::UI::PropertyRow("Ref Res");
                        if (ImGui::DragFloat2("##UIRefRes", &w.refResolution.x, 4.0f, 320.0f, 7680.0f, "%.0f")) sceneDirty = true;
                    } else {
                        Cogent::UI::PropertyRow("Anchored Pos");
                        if (ImGui::DragFloat2("##UIPos", &rt.anchoredPos.x, 1.0f, -4000.0f, 4000.0f, "%.0f px")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Size Delta");
                        if (ImGui::DragFloat2("##UISz", &rt.sizeDelta.x, 1.0f, 8.0f, 4000.0f, "%.0f px")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Pivot");
                        if (ImGui::DragFloat2("##UIPiv", &rt.pivot.x, 0.02f, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Z-Order");
                    if (ImGui::DragInt("##UIZOrd", &w.zOrder, 1, -100, 1000)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Raycast Target");
                    if (Cogent::UI::ToggleSwitch("##UIRayT", &w.raycastTarget)) sceneDirty = true;

                    // Text / Label & Alignment (for Text, Button, Shape, Image, ProgressBar)
                    if (w.type != Cogent::UIWidgetType::Canvas) {
                        char txtBuf[256];
                        snprintf(txtBuf, sizeof(txtBuf), "%s", w.text.c_str());
                        Cogent::UI::PropertyRow("Text / Label");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::InputText("##UITxt", txtBuf, sizeof(txtBuf))) {
                            w.text = txtBuf;
                            sceneDirty = true;
                        }
                        // [FIX-82] Localization @loc:key Quick Bind & Live Preview + MSDF Sharp Text Controls
                        {
                            auto& locMgr = Cogent::Core::LocalizationManager::Global();
                            if (w.text.find("@loc:") != std::string::npos || w.text.find("@{") != std::string::npos) {
                                const std::string preview = locMgr.resolveWidgetText(w.text);
                                Cogent::UI::PropertyRow("Loc Preview");
                                ImGui::TextColored(C::GoldPrimary, "[%s] %s", locMgr.getLocale().c_str(), preview.c_str());
                            }
                            static const char* kLocPresets[] = {
                                "(Bind @loc:key...)",
                                "@loc:ui.start_game",
                                "@loc:ui.hud_title",
                                "@loc:ui.settings",
                                "@loc:ui.hp",
                                "@loc:ui.items|1",
                                "@loc:ui.items|5"
                            };
                            int locIdx = 0;
                            Cogent::UI::PropertyRow("i18n Key");
                            ImGui::SetNextItemWidth(-FLT_MIN);
                            if (ImGui::Combo("##UILocPre", &locIdx, kLocPresets, IM_ARRAYSIZE(kLocPresets)) && locIdx > 0) {
                                w.text = kLocPresets[locIdx];
                                sceneDirty = true;
                            }
                            Cogent::UI::PropertyRow("MSDF Sharp");
                            if (Cogent::UI::ToggleSwitch("##UIMsdf", &w.useMSDF)) sceneDirty = true;
                            if (w.useMSDF) {
                                Cogent::UI::PropertyRow("MSDF Outline");
                                if (Cogent::UI::GoldSliderFloat("##UIMsdfO", &w.msdfOutlineWidth, 0.0f, 3.0f, "%.1f px")) sceneDirty = true;
                            }
                        }
                        Cogent::UI::PropertyRow("Font Size");
                        if (Cogent::UI::GoldSliderFloat("##UIFontSz", &w.fontSize, 10.0f, 72.0f, "%.0f px")) sceneDirty = true;
                        const char* aligns[3] = { "Left", "Center", "Right" };
                        Cogent::UI::PropertyRow("Text Align");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##UIAlign", &w.textAlign, aligns, 3)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Text Color");
                        if (ImGui::ColorEdit4("##UITxtCol", &w.textColor.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                    }

                    // Shape Kind
                    if (w.type == Cogent::UIWidgetType::Shape) {
                        int sk = static_cast<int>(w.shapeKind);
                        const char* sKinds[4] = { "Rectangle", "Rounded Box", "Circle", "Outline Frame" };
                        Cogent::UI::PropertyRow("Shape Kind");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##UIShapeK", &sk, sKinds, 4)) {
                            w.shapeKind = static_cast<Cogent::UIShapeKind>(sk);
                            sceneDirty = true;
                        }
                    }

                    // Colors & Rounding
                    if (w.type != Cogent::UIWidgetType::Canvas) {
                        Cogent::UI::PropertyRow("Fill Color");
                        if (ImGui::ColorEdit4("##UIBgCol", &w.color.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Border Color");
                        if (ImGui::ColorEdit4("##UIBdrCol", &w.borderColor.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Corner Rad");
                        if (Cogent::UI::GoldSliderFloat("##UIRad", &w.cornerRadius, 0.0f, 48.0f, "%.1f px")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Border Width");
                        if (Cogent::UI::GoldSliderFloat("##UIBdrW", &w.borderThickness, 0.0f, 8.0f, "%.1f px")) sceneDirty = true;
                    }

                    // ProgressBar Specific
                    if (w.type == Cogent::UIWidgetType::ProgressBar) {
                        Cogent::UI::PropertyRow("Fill Amount");
                        if (Cogent::UI::GoldSliderFloat("##UIFillAmt", &w.fillAmount, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Bar Color");
                        if (ImGui::ColorEdit4("##UIBarCol", &w.fillColor.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                    }

                    // Image Specific
                    if (w.type == Cogent::UIWidgetType::Image) {
                        char imgBuf[256];
                        snprintf(imgBuf, sizeof(imgBuf), "%s", w.imagePath.c_str());
                        Cogent::UI::PropertyRow("Image Path");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::InputText("##UIImgPath", imgBuf, sizeof(imgBuf))) {
                            w.imagePath = imgBuf;
                            sceneDirty = true;
                        }
                    }

                    // Button Specific: Hover/Pressed States & OnClick Action!
                    if (w.type == Cogent::UIWidgetType::Button) {
                        Cogent::UI::PropertyRow("Interactable");
                        if (Cogent::UI::ToggleSwitch("##UIBtnInt", &w.interactable)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Hover Color");
                        if (ImGui::ColorEdit4("##UIHovCol", &w.hoverColor.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Pressed Color");
                        if (ImGui::ColorEdit4("##UIPrsCol", &w.pressedColor.r, ImGuiColorEditFlags_NoInputs)) sceneDirty = true;

                        int actInt = static_cast<int>(w.onClickAction);
                        const char* actOpts[6] = {
                            "None", "Log Message", "Toggle Object Active",
                            "Play Animation State", "Increment ProgressBar (+10%)", "Call Luau Function"
                        };
                        Cogent::UI::PropertyRow("OnClick Action");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##UIClickAct", &actInt, actOpts, 6)) {
                            w.onClickAction = static_cast<Cogent::UIOnClickAction>(actInt);
                            sceneDirty = true;
                        }
                        char prmBuf[256];
                        snprintf(prmBuf, sizeof(prmBuf), "%s", w.onClickParam.c_str());
                        Cogent::UI::PropertyRow("Action Param");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::InputText("##UIClickPrm", prmBuf, sizeof(prmBuf))) {
                            w.onClickParam = prmBuf;
                            sceneDirty = true;
                        }
                    }

                    // [FIX-83] Extended Controls (Slider / Checkbox / Dropdown)
                    if (w.type == Cogent::UIWidgetType::Slider) {
                        Cogent::UI::PropertyRow("Slider Value");
                        if (Cogent::UI::GoldSliderFloat("##UISldV", &w.sliderValue, w.sliderMin, w.sliderMax, "%.2f")) sceneDirty = true;
                    } else if (w.type == Cogent::UIWidgetType::Checkbox) {
                        Cogent::UI::PropertyRow("Checked");
                        if (Cogent::UI::ToggleSwitch("##UIChkV", &w.checkboxChecked)) sceneDirty = true;
                    } else if (w.type == Cogent::UIWidgetType::Dropdown) {
                        char optBuf[256];
                        snprintf(optBuf, sizeof(optBuf), "%s", w.dropdownOptions.c_str());
                        Cogent::UI::PropertyRow("Options (CSV)");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::InputText("##UIDrpO", optBuf, sizeof(optBuf))) { w.dropdownOptions = optBuf; sceneDirty = true; }
                        Cogent::UI::PropertyRow("Selected Idx");
                        if (ImGui::DragInt("##UIDrpI", &w.dropdownIndex, 1, 0, 32)) sceneDirty = true;
                    }

                    // [FIX-83] Layout Group (HBox / VBox / Grid), 9-Slice, ScrollView, Tween & World-Space HUD
                    const char* lModes[4] = { "None (Manual)", "Horizontal (HBox)", "Vertical (VBox)", "Grid" };
                    Cogent::UI::PropertyRow("Layout Group");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::Combo("##UILayM", &w.layoutMode, lModes, 4)) sceneDirty = true;
                    if (w.layoutMode > 0) {
                        Cogent::UI::PropertyRow("Spacing");
                        if (ImGui::DragFloat2("##UILaySp", &w.layoutSpacing.x, 0.5f, 0.0f, 128.0f, "%.0f px")) sceneDirty = true;
                        if (w.layoutMode == 3) {
                            Cogent::UI::PropertyRow("Grid Columns");
                            if (ImGui::DragInt("##UIGridC", &w.gridColumns, 1, 1, 12)) sceneDirty = true;
                        }
                    }
                    Cogent::UI::PropertyRow("Scroll Clip");
                    if (Cogent::UI::ToggleSwitch("##UIClipCh", &w.clipChildren)) sceneDirty = true;
                    Cogent::UI::PropertyRow("9-Slice Scale");
                    if (Cogent::UI::ToggleSwitch("##UI9Slc", &w.nineSliceEnabled)) sceneDirty = true;
                    if (w.nineSliceEnabled) {
                        Cogent::UI::PropertyRow("Slice Borders");
                        if (ImGui::DragFloat4("##UI9Bdr", &w.nineSliceBorders.x, 0.5f, 0.0f, 128.0f, "%.0f")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("World-Space");
                    if (Cogent::UI::ToggleSwitch("##UIWldSp", &w.worldSpace)) sceneDirty = true;
                    if (w.worldSpace) {
                        Cogent::UI::PropertyRow("World Offset");
                        if (ImGui::DragFloat3("##UIWldOff", &w.worldOffset.x, 0.05f)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Follow ID");
                        if (ImGui::DragInt("##UIWldF", &w.worldFollowActorId, 1, -1, 100000)) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Tween OnShow");
                    if (Cogent::UI::ToggleSwitch("##UITwnOn", &w.tweenOnShow)) sceneDirty = true;
                    if (w.tweenOnShow) {
                        const char* eNames[6] = { "Linear", "EaseInCubic", "EaseOutCubic", "EaseInOut", "BackOut", "BounceOut" };
                        Cogent::UI::PropertyRow("Ease Curve");
                        ImGui::SetNextItemWidth(-FLT_MIN);
                        if (ImGui::Combo("##UITwnE", &w.tweenEase, eNames, 6)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Duration");
                        if (Cogent::UI::GoldSliderFloat("##UITwnD", &w.tweenDuration, 0.05f, 2.0f, "%.2f s")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
                if (w.tweenOnShow) {
                    if (Cogent::UI::SecondaryButton("Replay UI Tween##UITwnRep", ImVec2(-FLT_MIN, 22.0f))) {
                        w.tweenElapsed = 0.0f;
                    }
                }

                if (w.type == Cogent::UIWidgetType::Button) {
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    if (Cogent::UI::OutlineButton("Test Button OnClick Now", ImVec2(-FLT_MIN, 24.0f), true)) {
                        Cogent::Editor::UI::ViewportUIRenderer::ExecuteWidgetOnClick(
                            gameObjects, selectedIndex,
                            [&](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); });
                    }
                    ImGui::TextColored(C::TextMuted, "Runtime Clicks: %d (enter Play Mode to test live!)", w.clickCount);
                }
            }
            Cogent::UI::ComponentCardEnd();
            if (!uiOn) {
                PushUndoState(gameObjects);
                curObj.hasUIWidget = false;
                sceneDirty = true;
            }
        }

        // --- 15. [FIX-55] POST-PROCESS VOLUME (AAA STACK) INSPECTOR CARD ---
        if (curObj.postProcessVolume.enabled) {
            bool ppOn = curObj.postProcessVolume.enabled;
            if (Cogent::UI::ComponentCardBegin("CompPostProcVol", Icons::Light, "Post-Process Volume (AAA)", &ppOn, nullptr, true)) {
                auto& vol = curObj.postProcessVolume;
                auto& ps  = vol.settings;

                if (Cogent::UI::BeginPropertyTable("##PPVolScopeTbl")) {
                    Cogent::UI::PropertyRow("Is Global");
                    if (Cogent::UI::ToggleSwitch("##PPGlobal", &vol.isGlobal)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Priority");
                    if (ImGui::DragFloat("##PPPrio", &vol.priority, 0.5f, -100.0f, 100.0f, "%.1f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Weight");
                    if (Cogent::UI::GoldSliderFloat("##PPWt", &vol.weight, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    if (!vol.isGlobal) {
                        Cogent::UI::PropertyRow("Blend Radius");
                        if (Cogent::UI::GoldSliderFloat("##PPBlend", &vol.blendDistance, 0.0f, 25.0f, "%.1f m")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Box Extents");
                        if (ImGui::DragFloat3("##PPExt", &vol.boxHalfExtents.x, 0.1f, 0.2f, 200.0f, "%.1f m")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }

                ImGui::Separator();
                ImGui::TextColored(C::GoldPrimary, "Tonemapper & Bloom");
                if (Cogent::UI::BeginPropertyTable("##PPTmTbl")) {
                    int tmIdx = static_cast<int>(ps.tonemapper);
                    const char* tmOpts[5] = {
                        "ACES Filmic", "AgX (Filmic Modern)", "Khronos PBR Neutral",
                        "Reinhard Extended", "Uncharted 2 / Hable"
                    };
                    Cogent::UI::PropertyRow("Tonemapper");
                    ImGui::SetNextItemWidth(-FLT_MIN);
                    if (ImGui::Combo("##PPTmCmb", &tmIdx, tmOpts, 5)) {
                        ps.tonemapper = static_cast<Cogent::Renderer::TonemapperMode>(tmIdx);
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Exposure");
                    if (Cogent::UI::GoldSliderFloat("##PPExp", &ps.exposure, 0.1f, 4.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Bloom Str");
                    if (Cogent::UI::GoldSliderFloat("##PPBlmS", &ps.bloomIntensity, 0.0f, 0.50f, "%.3f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Bloom Thresh");
                    if (Cogent::UI::GoldSliderFloat("##PPBlmT", &ps.bloomThreshold, 0.4f, 6.0f, "%.2f")) sceneDirty = true;
                    if (tmIdx == 3 || tmIdx == 4) {
                        Cogent::UI::PropertyRow("White Point");
                        if (Cogent::UI::GoldSliderFloat("##PPWp", &ps.whitePoint, 1.5f, 16.0f, "%.1f")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }

                ImGui::Separator();
                ImGui::TextColored(C::GoldPrimary, "Bokeh Depth of Field & Motion Blur");
                if (Cogent::UI::BeginPropertyTable("##PPDofTbl")) {
                    Cogent::UI::PropertyRow("Bokeh DoF");
                    if (Cogent::UI::ToggleSwitch("##PPDofOn", &ps.dofEnabled)) sceneDirty = true;
                    if (ps.dofEnabled) {
                        Cogent::UI::PropertyRow("Focus Dist");
                        if (Cogent::UI::GoldSliderFloat("##PPFocD", &ps.dofFocusDistance, 0.5f, 60.0f, "%.1f m")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Focal Len");
                        if (Cogent::UI::GoldSliderFloat("##PPFocL", &ps.dofFocalLengthMm, 18.0f, 150.0f, "%.0f mm")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Aperture");
                        if (Cogent::UI::GoldSliderFloat("##PPApr", &ps.dofAperture, 1.2f, 16.0f, "f/%.1f")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Motion Blur");
                    if (Cogent::UI::ToggleSwitch("##PPMbOn", &ps.motionBlurEnabled)) sceneDirty = true;
                    if (ps.motionBlurEnabled) {
                        Cogent::UI::PropertyRow("MB Strength");
                        if (Cogent::UI::GoldSliderFloat("##PPMbS", &ps.motionBlurStrength, 0.0f, 1.5f, "%.2f")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("AMD RCAS");
                    if (Cogent::UI::ToggleSwitch("##PPRcasOn", &ps.rcasEnabled)) sceneDirty = true;
                    if (ps.rcasEnabled) {
                        Cogent::UI::PropertyRow("Sharpness");
                        if (Cogent::UI::GoldSliderFloat("##PPRcasS", &ps.rcasSharpness, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }

                ImGui::Separator();
                ImGui::TextColored(C::GoldPrimary, "Color Grading & Lens FX");
                if (Cogent::UI::BeginPropertyTable("##PPGrdTbl")) {
                    Cogent::UI::PropertyRow("Temperature");
                    if (Cogent::UI::GoldSliderFloat("##PPTemp", &ps.temperature, -1.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Tint");
                    if (Cogent::UI::GoldSliderFloat("##PPTint", &ps.tint, -1.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Saturation");
                    if (Cogent::UI::GoldSliderFloat("##PPSat", &ps.saturation, 0.0f, 2.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Contrast");
                    if (Cogent::UI::GoldSliderFloat("##PPCon", &ps.contrast, 0.5f, 1.8f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Chrom. Aberr");
                    if (Cogent::UI::GoldSliderFloat("##PPCA", &ps.chromaticAberration, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Vignette");
                    if (Cogent::UI::GoldSliderFloat("##PPVig", &ps.vignetteIntensity, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Film Grain");
                    if (Cogent::UI::GoldSliderFloat("##PPGrn", &ps.filmGrainIntensity, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
            if (!ppOn) {
                PushUndoState(gameObjects);
                curObj.postProcessVolume.enabled = false;
                sceneDirty = true;
            }
        }

        // --- 16. [FIX-59] CINEMACHINE VIRTUAL CAMERA & PHYSICAL CAMERA CARD ---
        if (curObj.virtualCamera.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompVCam", Icons::Light, "Virtual Camera (Cinemachine)", &curObj.virtualCamera.enabled, nullptr, true)) {
                auto& vc = curObj.virtualCamera;
                if (Cogent::UI::BeginPropertyTable("##VCamTbl")) {
                    Cogent::UI::PropertyRow("Priority");
                    if (ImGui::DragInt("##VCPrio", &vc.priority, 1, -100, 1000)) sceneDirty = true;

                    const char* bCurves[4] = { "Cut (Instant)", "Linear", "EaseInOut", "Cubic" };
                    int bc = static_cast<int>(vc.blendCurve);
                    Cogent::UI::PropertyRow("Blend Curve");
                    if (ImGui::Combo("##VCCrv", &bc, bCurves, 4)) { vc.blendCurve = static_cast<Cogent::Core::CameraBlendCurve>(bc); sceneDirty = true; }
                    if (vc.blendCurve != Cogent::Core::CameraBlendCurve::Cut) {
                        Cogent::UI::PropertyRow("Blend Time");
                        if (Cogent::UI::GoldSliderFloat("##VCBTm", &vc.blendDuration, 0.05f, 3.0f, "%.2f s")) sceneDirty = true;
                    }

                    Cogent::UI::PropertyRow("Follow ID");
                    if (ImGui::DragInt("##VCFol", &vc.followActorId, 1, -1, 100000)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Look-At ID");
                    if (ImGui::DragInt("##VCLok", &vc.lookAtActorId, 1, -1, 100000)) sceneDirty = true;
                    if (vc.followActorId >= 0) {
                        Cogent::UI::PropertyRow("Follow Offset");
                        if (ImGui::DragFloat3("##VCFOff", glm::value_ptr(vc.followOffset), 0.05f)) sceneDirty = true;
                        Cogent::UI::PropertyRow("Spring Smooth");
                        if (Cogent::UI::GoldSliderFloat("##VCFSmt", &vc.followSmoothTime, 0.01f, 1.5f, "%.2f s")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Spring Arm");
                        if (Cogent::UI::ToggleSwitch("##VCArm", &vc.enableSpringArm)) sceneDirty = true;
                        if (vc.enableSpringArm) {
                            Cogent::UI::PropertyRow("Arm Length");
                            if (Cogent::UI::GoldSliderFloat("##VCArmL", &vc.springArmLength, 0.5f, 25.0f, "%.1f m")) sceneDirty = true;
                            Cogent::UI::PropertyRow("Probe Radius");
                            if (Cogent::UI::GoldSliderFloat("##VCArmR", &vc.armProbeRadius, 0.05f, 1.0f, "%.2f m")) sceneDirty = true;
                        }
                    }

                    Cogent::UI::PropertyRow("Physical Lens");
                    if (Cogent::UI::ToggleSwitch("##VCPhys", &vc.usePhysicalCamera)) sceneDirty = true;
                    if (vc.usePhysicalCamera) {
                        Cogent::UI::PropertyRow("Focal Length");
                        if (Cogent::UI::GoldSliderFloat("##VCFoc", &vc.focalLengthMm, 12.0f, 200.0f, "%.0f mm")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Sensor H");
                        if (Cogent::UI::GoldSliderFloat("##VCSns", &vc.sensorHeightMm, 8.0f, 50.0f, "%.1f mm")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Aperture");
                        if (Cogent::UI::GoldSliderFloat("##VCApt", &vc.apertureFStop, 1.4f, 22.0f, "f/%.1f")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Auto Focus");
                        if (Cogent::UI::ToggleSwitch("##VCAFoc", &vc.autoFocusLookAt)) sceneDirty = true;
                        if (!vc.autoFocusLookAt) {
                            Cogent::UI::PropertyRow("Focus Dist");
                            if (Cogent::UI::GoldSliderFloat("##VCFDs", &vc.focusDistance, 0.5f, 100.0f, "%.1f m")) sceneDirty = true;
                        }
                        char fovBadge[48];
                        snprintf(fovBadge, sizeof(fovBadge), "%.1f deg vFOV", vc.computeVerticalFovDeg());
                        Cogent::UI::PropertyRow("Computed FOV");
                        Cogent::UI::DrawBadge(fovBadge, C::GoldPrimary);
                    } else {
                        Cogent::UI::PropertyRow("Manual FOV");
                        if (Cogent::UI::GoldSliderFloat("##VCFOV", &vc.manualFovDeg, 15.0f, 120.0f, "%.0f deg")) sceneDirty = true;
                    }

                    Cogent::UI::PropertyRow("Edit Preview");
                    if (Cogent::UI::ToggleSwitch("##VCPrev", &vc.previewInEdit)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (Cogent::UI::OutlineButton("Test Camera Shake (Trauma Impulse)", ImVec2(-FLT_MIN, 22.0f), false)) {
                    pendingCameraShakeTrauma = 0.85f;
                    PushToast("Camera Shake Fired", curObj.name + " (Perlin Trauma^2)", 0);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 18. [FIX-61] DEFERRED DECAL PROJECTOR CARD ---
        if (curObj.decal.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompDecal", Icons::Layers, "Deferred Decal Projector", &curObj.decal.enabled, nullptr, true)) {
                auto& d = curObj.decal;
                if (Cogent::UI::BeginPropertyTable("##DecalTbl")) {
                    const char* dShapes[4] = { "Bullet Hole / Crater", "Surface Cracks", "Mud / Scorch", "Hazard Stripe" };
                    Cogent::UI::PropertyRow("Decal Pattern");
                    if (ImGui::Combo("##DecShp", &d.shapeType, dShapes, 4)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Albedo Tint");
                    if (ImGui::ColorEdit3("##DecCol", glm::value_ptr(d.albedoColor), ImGuiColorEditFlags_NoInputs)) {
                        curObj.color = glm::vec4(d.albedoColor, 1.0f);
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Opacity");
                    if (Cogent::UI::GoldSliderFloat("##DecOpa", &d.opacity, 0.05f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Roughness");
                    if (Cogent::UI::GoldSliderFloat("##DecRgh", &d.roughness, 0.04f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Angle Fade");
                    if (Cogent::UI::GoldSliderFloat("##DecAng", &d.fadeAngleCos, 0.0f, 0.8f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Sort Order");
                    if (ImGui::DragInt("##DecSrt", &d.sortOrder, 1, -16, 16)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 19. [FIX-61] SPLINE PATH & EXTRUDED MESH CARD ---
        if (curObj.spline.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompSpline", Icons::Graph, "Spline Path & Mesh", &curObj.spline.enabled, nullptr, true)) {
                auto& sp = curObj.spline;
                if (Cogent::UI::BeginPropertyTable("##SplineTbl")) {
                    const char* profs[3] = { "Road Ribbon", "Tube / Cable", "Raised Rail / Curb" };
                    Cogent::UI::PropertyRow("Mesh Profile");
                    if (ImGui::Combo("##SplProf", &sp.profileType, profs, 3)) {
                        pendingRebuildSplineActorIdx = selectedIndex;
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Width");
                    if (Cogent::UI::GoldSliderFloat("##SplW", &sp.width, 0.15f, 12.0f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Thickness");
                    if (Cogent::UI::GoldSliderFloat("##SplT", &sp.thickness, 0.04f, 2.0f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Samples/Seg");
                    if (ImGui::SliderInt("##SplSmp", &sp.samplesPerSegment, 4, 24)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Closed Loop");
                    if (Cogent::UI::ToggleSwitch("##SplLoop", &sp.closedLoop)) {
                        pendingRebuildSplineActorIdx = selectedIndex;
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Arc Length");
                    char lenBuf[32];
                    snprintf(lenBuf, sizeof(lenBuf), "%.2f m (%zu pts)", sp.cachedLength, sp.controlPoints.size());
                    Cogent::UI::DrawBadge(lenBuf, C::GoldPrimary);
                    Cogent::UI::EndPropertyTable();
                }

                if (ImGui::TreeNode("Control Points (Catmull-Rom C1)")) {
                    for (size_t pi = 0; pi < sp.controlPoints.size(); ++pi) {
                        ImGui::PushID(static_cast<int>(6100 + pi));
                        char ptLbl[24];
                        snprintf(ptLbl, sizeof(ptLbl), "P%zu", pi);
                        if (ImGui::DragFloat3(ptLbl, glm::value_ptr(sp.controlPoints[pi]), 0.1f)) {
                            sceneDirty = true;
                        }
                        ImGui::PopID();
                    }
                    if (Cogent::UI::SecondaryButton("+ Append Control Point", ImVec2(-FLT_MIN, 20.0f))) {
                        glm::vec3 lastP = sp.controlPoints.empty() ? glm::vec3(0.0f) : sp.controlPoints.back();
                        sp.controlPoints.push_back(lastP + glm::vec3(3.0f, 0.5f, 0.0f));
                        pendingRebuildSplineActorIdx = selectedIndex;
                        sceneDirty = true;
                    }
                    ImGui::TreePop();
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (Cogent::UI::OutlineButton("Rebuild Extruded Spline Mesh", ImVec2(-FLT_MIN, 22.0f), true)) {
                    pendingRebuildSplineActorIdx = selectedIndex;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 20. [FIX-63] AUDIO REVERB ZONE (SCHROEDER / MOORER DSP + LPF/HPF) CARD ---
        if (curObj.reverbZone.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompReverbZone", Icons::Audio, "Audio Reverb Zone (Schroeder DSP)", &curObj.reverbZone.enabled, nullptr, true)) {
                auto& rz = curObj.reverbZone;
                if (Cogent::UI::BeginPropertyTable("##RevZoneTbl")) {
                    Cogent::UI::PropertyRow("Box Extents");
                    if (ImGui::DragFloat3("##RZExt", glm::value_ptr(rz.boxHalfExtents), 0.2f, 0.5f, 200.0f)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Wet Mix");
                    if (Cogent::UI::GoldSliderFloat("##RZWet", &rz.wetMix, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Room Size");
                    if (Cogent::UI::GoldSliderFloat("##RZRoom", &rz.roomSize, 0.1f, 0.95f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("HF Damping");
                    if (Cogent::UI::GoldSliderFloat("##RZDamp", &rz.damping, 0.0f, 0.95f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("LPF Ceiling");
                    if (Cogent::UI::GoldSliderFloat("##RZLPF", &rz.lpfCutoffHz, 400.0f, 20000.0f, "%.0f Hz")) sceneDirty = true;
                    Cogent::UI::PropertyRow("HPF Floor");
                    if (Cogent::UI::GoldSliderFloat("##RZHPF", &rz.hpfCutoffHz, 20.0f, 2000.0f, "%.0f Hz")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Priority");
                    if (ImGui::DragInt("##RZPrio", &rz.priority, 1, -10, 100)) sceneDirty = true;
                    if (audioEngine) {
                        char dspBadge[64];
                        snprintf(dspBadge, sizeof(dspBadge), "LPF %.0fHz | Wet %.2f | Occ %d",
                            audioEngine->getActiveLpfCutoffHz(), audioEngine->getActiveReverbWet(),
                            audioEngine->getLastOccludedSourceCount());
                        Cogent::UI::PropertyRow("Live DSP");
                        Cogent::UI::DrawBadge(dspBadge, C::GoldPrimary);
                    }
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 21. [FIX-64] 2D & 2.5D HD-2D SPRITE / FLIPBOOK RENDERER CARD ---
        if (curObj.sprite2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompSprite2D", Icons::Cube, "2D Sprite & Flipbook Renderer", &curObj.sprite2D.enabled, nullptr, true)) {
                auto& s = curObj.sprite2D;
                if (Cogent::UI::BeginPropertyTable("##Spr2DTbl")) {
                    Cogent::UI::PropertyRow("Tint Color");
                    if (ImGui::ColorEdit4("##SprTint", glm::value_ptr(s.tint), ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Size (W, H)");
                    if (ImGui::DragFloat2("##SprSize", glm::value_ptr(s.size), 0.05f, 0.05f, 100.0f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Billboard 2.5D");
                    if (Cogent::UI::ToggleSwitch("##SprBB", &s.billboard)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Sorting Layer");
                    if (ImGui::DragInt("##SprSort", &s.sortingLayer, 1, -100, 100)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Alpha Cutoff");
                    if (Cogent::UI::GoldSliderFloat("##SprCut", &s.alphaCutoff, 0.0f, 0.95f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Flipbook Cols");
                    if (ImGui::DragInt("##SprCols", &s.flipbookCols, 1, 1, 32)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Flipbook Rows");
                    if (ImGui::DragInt("##SprRows", &s.flipbookRows, 1, 1, 32)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Playback FPS");
                    if (Cogent::UI::GoldSliderFloat("##SprFPS", &s.fps, 0.0f, 60.0f, "%.1f fps")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Play / Loop");
                    if (Cogent::UI::ToggleSwitch("##SprPlay", &s.playing)) sceneDirty = true;
                    ImGui::SameLine(0.0f, 6.0f);
                    if (ImGui::Checkbox("Loop##SprLoop", &s.loop)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Flip X / Y");
                    if (ImGui::Checkbox("X##SprFX", &s.flipX)) sceneDirty = true;
                    ImGui::SameLine(0.0f, 8.0f);
                    if (ImGui::Checkbox("Y##SprFY", &s.flipY)) sceneDirty = true;
                    int totalF = std::max(1, s.flipbookCols * s.flipbookRows);
                    Cogent::UI::PropertyRow("Frame");
                    if (ImGui::SliderInt("##SprFrm", &s.currentFrame, 0, totalF - 1)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 22. [FIX-77] PROCEDURAL TREE (L-SYSTEM & SPACE COLONIZATION) CARD ---
        if (curObj.proceduralTree.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompProcTree", Icons::Globe, "Procedural Tree (L-System / Space Col.)", &curObj.proceduralTree.enabled, nullptr, true)) {
                auto& tr = curObj.proceduralTree;
                bool changed = false;
                if (Cogent::UI::BeginPropertyTable("##ProcTreeTbl")) {
                    const char* algos[] = { "Space Colonization (Runions 2007)", "3D L-System (Lindenmayer 1968)" };
                    Cogent::UI::PropertyRow("Algorithm");
                    if (ImGui::Combo("##TreeAlgo", &tr.algorithm, algos, IM_ARRAYSIZE(algos))) changed = true;

                    const char* species[] = { "Oak Broadleaf", "Alpine Pine", "Autumn Maple", "Sakura Bloom" };
                    Cogent::UI::PropertyRow("Species");
                    if (ImGui::Combo("##TreeSp", &tr.species, species, IM_ARRAYSIZE(species))) changed = true;

                    Cogent::UI::PropertyRow("Seed");
                    {
                        float rw = ImGui::GetContentRegionAvail().x;
                        ImGui::SetNextItemWidth(std::max(50.0f, rw - 54.0f));
                        int sInt = static_cast<int>(tr.seed);
                        if (ImGui::InputInt("##TreeSeed", &sInt, 0, 0)) {
                            tr.seed = static_cast<uint32_t>(std::max(1, sInt));
                            changed = true;
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (Cogent::UI::SecondaryButton("Rnd##Tr", ImVec2(48.0f, 22.0f))) {
                            tr.seed = static_cast<uint32_t>(100 + (std::rand() % 99000));
                            changed = true;
                        }
                    }

                    Cogent::UI::PropertyRow("Height");
                    if (Cogent::UI::GoldSliderFloat("TreeH", &tr.height, 3.0f, 18.0f, "%.1f m")) changed = true;

                    Cogent::UI::PropertyRow("Crown Radius");
                    if (Cogent::UI::GoldSliderFloat("TreeCR", &tr.crownRadius, 1.2f, 7.0f, "%.1f m")) changed = true;

                    if (tr.algorithm == 0) {
                        Cogent::UI::PropertyRow("Attractors");
                        if (Cogent::UI::GoldSliderInt("TreeAttr", &tr.attractorCount, 40, 300, "%d pts")) changed = true;
                    } else {
                        Cogent::UI::PropertyRow("Iterations");
                        if (Cogent::UI::GoldSliderInt("TreeIter", &tr.lsystemIterations, 2, 4, "%d")) changed = true;
                        Cogent::UI::PropertyRow("Branch Angle");
                        if (Cogent::UI::GoldSliderFloat("TreeAng", &tr.branchAngleDeg, 14.0f, 48.0f, "%.1f deg")) changed = true;
                    }

                    Cogent::UI::PropertyRow("Pipe Exp (n)");
                    if (Cogent::UI::GoldSliderFloat("TreePipe", &tr.pipeExponent, 1.8f, 2.8f, "%.2f")) changed = true;

                    Cogent::UI::PropertyRow("Leaf Canopy");
                    if (Cogent::UI::ToggleSwitch("##TreeLv", &tr.includeLeaves)) changed = true;

                    Cogent::UI::EndPropertyTable();
                }

                if (changed) {
                    tr.dirty = true;
                    sceneDirty = true;
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (Cogent::UI::OutlineButton("Regenerate Tree Mesh", ImVec2(-FLT_MIN, 24.0f), true)) {
                    tr.dirty = true;
                    sceneDirty = true;
                }
                if (tr.lastBranchCount > 0) {
                    ImGui::TextColored(C::TextMuted, "Branches: %d | Leaf Clusters: %d (Da Vinci Pipe Taper)",
                        tr.lastBranchCount, tr.lastLeafClusters);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 23. [FIX-78] 2D TILEMAP & 47-TILE BLOB AUTO-TILING PAINT TOOL CARD ---
        if (curObj.tilemap2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompTilemap2D", Icons::Cube, "2D Tilemap & Auto-Tile Paint (Fix-78)", &curObj.tilemap2D.enabled, nullptr, true)) {
                auto& tm = curObj.tilemap2D;
                tm.ensureSize();

                if (Cogent::UI::BeginPropertyTable("##Tilemap2DTbl")) {
                    const char* modes[] = { "Rectangular (Grid)", "Isometric (Diamond)", "Hexagonal (Pointy-Top)" };
                    Cogent::UI::PropertyRow("Grid Mode");
                    if (ImGui::Combo("##TMMode", &tm.gridMode, modes, IM_ARRAYSIZE(modes))) sceneDirty = true;

                    int newW = tm.width;
                    int newH = tm.height;
                    Cogent::UI::PropertyRow("Grid Size");
                    {
                        float halfW = std::max(40.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                        ImGui::SetNextItemWidth(halfW);
                        bool chW = ImGui::SliderInt("##TMW", &newW, 4, 24, "W:%d");
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::SetNextItemWidth(halfW);
                        bool chH = ImGui::SliderInt("##TMH", &newH, 4, 24, "H:%d");
                        if (chW || chH) {
                            std::vector<uint8_t> oldCells = tm.cells;
                            int oldW = tm.width, oldH = tm.height;
                            tm.width = newW; tm.height = newH;
                            tm.cells.assign(static_cast<size_t>(newW * newH), 0u);
                            for (int r = 0; r < std::min(oldH, newH); ++r) {
                                for (int c = 0; c < std::min(oldW, newW); ++c) {
                                    tm.cells[static_cast<size_t>(r) * newW + c] = oldCells[static_cast<size_t>(r) * oldW + c];
                                }
                            }
                            sceneDirty = true;
                        }
                    }

                    Cogent::UI::PropertyRow("Tile Size (m)");
                    {
                        float halfW = std::max(40.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                        ImGui::SetNextItemWidth(halfW);
                        if (ImGui::DragFloat("##TMTW", &tm.tileWidth, 0.05f, 0.25f, 8.0f, "W:%.2f")) sceneDirty = true;
                        ImGui::SameLine(0.0f, 6.0f);
                        ImGui::SetNextItemWidth(halfW);
                        if (ImGui::DragFloat("##TMTH", &tm.tileHeight, 0.05f, 0.25f, 8.0f, "H:%.2f")) sceneDirty = true;
                    }

                    Cogent::UI::PropertyRow("Flat Ground XY");
                    if (Cogent::UI::ToggleSwitch("##TMFlat", &tm.flatOnGround)) sceneDirty = true;

                    Cogent::UI::PropertyRow("Sort Layer");
                    if (ImGui::InputInt("##TMSort", &tm.sortingLayer)) sceneDirty = true;

                    Cogent::UI::EndPropertyTable();
                }

                // Brush Palette Strip
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                const char* brushNames[5] = { "Erase", "Stone", "Grass", "Water", "Gold" };
                const float bW = std::max(34.0f, (ImGui::GetContentRegionAvail().x - 16.0f) / 5.0f);
                for (int b = 0; b < 5; ++b) {
                    if (b > 0) ImGui::SameLine(0.0f, 4.0f);
                    bool sel = (tm.activeBrushTile == b);
                    if (Cogent::UI::OutlineButton(brushNames[b], ImVec2(bW, 22.0f), sel)) {
                        tm.activeBrushTile = b;
                    }
                }

                // Interactive Live Auto-Tile Paint Canvas (Left-Click/Drag = Paint, Right-Click/Drag = Erase)
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                const float availW = std::max(140.0f, ImGui::GetContentRegionAvail().x);
                const float cellPx = std::clamp(availW / static_cast<float>(std::max(1, tm.width)), 8.0f, 20.0f);
                const float canvasW = cellPx * static_cast<float>(tm.width);
                const float canvasH = cellPx * static_cast<float>(tm.height);
                const ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImGui::InvisibleButton("##TilemapPaintCanvas", ImVec2(canvasW, canvasH));
                const bool hovered = ImGui::IsItemHovered();
                ImDrawList* dl = ImGui::GetWindowDrawList();
                dl->AddRectFilled(p0, ImVec2(p0.x + canvasW, p0.y + canvasH), IM_COL32(18, 20, 26, 255), 3.0f);

                if (hovered) {
                    const ImVec2 mp = ImGui::GetIO().MousePos;
                    const int hc = std::clamp(static_cast<int>((mp.x - p0.x) / cellPx), 0, tm.width - 1);
                    const int hr = std::clamp(tm.height - 1 - static_cast<int>((mp.y - p0.y) / cellPx), 0, tm.height - 1);
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                        tm.cells[static_cast<size_t>(hr) * tm.width + hc] = static_cast<uint8_t>(tm.activeBrushTile);
                        sceneDirty = true;
                    } else if (ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
                        tm.cells[static_cast<size_t>(hr) * tm.width + hc] = 0u;
                        sceneDirty = true;
                    }
                }

                int paintedCount = 0;
                for (int r = 0; r < tm.height; ++r) {
                    for (int c = 0; c < tm.width; ++c) {
                        const uint8_t tVal = tm.cells[static_cast<size_t>(r) * tm.width + c];
                        const float x0 = p0.x + static_cast<float>(c) * cellPx;
                        const float y0 = p0.y + static_cast<float>(tm.height - 1 - r) * cellPx;
                        const ImVec2 cMin(x0 + 1.0f, y0 + 1.0f);
                        const ImVec2 cMax(x0 + cellPx - 1.0f, y0 + cellPx - 1.0f);
                        if (tVal > 0u) {
                            ++paintedCount;
                            const glm::vec4 pc = Cogent::Scene::Tilemap2DSystem::GetTilePaletteColor(tVal);
                            const ImU32 fillCol = IM_COL32(
                                static_cast<int>(pc.r * 255.0f),
                                static_cast<int>(pc.g * 255.0f),
                                static_cast<int>(pc.b * 255.0f), 235);
                            dl->AddRectFilled(cMin, cMax, fillCol, 1.5f);
                            // Draw crisp auto-tile exposed edge lines right on the mini paint grid!
                            const uint8_t raw = Cogent::Scene::Tilemap2DSystem::ComputeCellRawMask(
                                tm.cells, tm.width, tm.height, c, r, tm.matchSameType);
                            const ImU32 edgeCol = IM_COL32(248, 224, 150, 230);
                            if ((raw & Cogent::Scene::TileDirBits::N) == 0u) dl->AddLine(ImVec2(cMin.x, cMin.y), ImVec2(cMax.x, cMin.y), edgeCol, 1.5f);
                            if ((raw & Cogent::Scene::TileDirBits::S) == 0u) dl->AddLine(ImVec2(cMin.x, cMax.y), ImVec2(cMax.x, cMax.y), edgeCol, 1.5f);
                            if ((raw & Cogent::Scene::TileDirBits::W) == 0u) dl->AddLine(ImVec2(cMin.x, cMin.y), ImVec2(cMin.x, cMax.y), edgeCol, 1.5f);
                            if ((raw & Cogent::Scene::TileDirBits::E) == 0u) dl->AddLine(ImVec2(cMax.x, cMin.y), ImVec2(cMax.x, cMax.y), edgeCol, 1.5f);
                        } else {
                            dl->AddRect(cMin, cMax, IM_COL32(42, 46, 56, 120));
                        }
                    }
                }
                dl->AddRect(p0, ImVec2(p0.x + canvasW, p0.y + canvasH), IM_COL32(95, 84, 52, 200), 3.0f);

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float aBtnW = std::max(60.0f, (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f);
                if (Cogent::UI::OutlineButton("Fill Demo Map", ImVec2(aBtnW, 23.0f), false)) {
                    Cogent::Scene::Tilemap2DSystem::PopulateDemoPattern(tm.cells, tm.width, tm.height);
                    sceneDirty = true;
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Cogent::UI::SecondaryButton("Clear Tiles", ImVec2(-FLT_MIN, 23.0f))) {
                    tm.cells.assign(static_cast<size_t>(tm.width * tm.height), 0u);
                    sceneDirty = true;
                }
                ImGui::TextColored(C::TextMuted, "LMB: Paint | RMB: Erase | Painted: %d tiles (47-Blob Auto-Tile)", paintedCount);
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 24. [FIX-79] 2D RIGIDBODY & ONE-WAY PLATFORM COLLIDER CARD ---
        if (curObj.rigidBody2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompRB2D", Icons::Cube, "RigidBody 2D & Collider (Fix-79)", &curObj.rigidBody2D.enabled, nullptr, true)) {
                auto& rb = curObj.rigidBody2D;
                if (Cogent::UI::BeginPropertyTable("##RB2DTbl")) {
                    const char* bTypes[] = { "Static", "Dynamic", "Kinematic" };
                    Cogent::UI::PropertyRow("Body Type");
                    if (ImGui::Combo("##RB2DType", &rb.bodyType, bTypes, IM_ARRAYSIZE(bTypes))) sceneDirty = true;

                    const char* sTypes[] = { "Box2D (OBB)", "Circle2D", "Capsule2D" };
                    Cogent::UI::PropertyRow("Shape 2D");
                    if (ImGui::Combo("##RB2DShp", &rb.shape, sTypes, IM_ARRAYSIZE(sTypes))) sceneDirty = true;

                    if (rb.shape == 0) {
                        Cogent::UI::PropertyRow("Half Extents");
                        if (ImGui::DragFloat2("##RB2DExt", glm::value_ptr(rb.halfExtents), 0.05f, 0.05f, 50.0f, "%.2f")) sceneDirty = true;
                    } else {
                        Cogent::UI::PropertyRow("Radius");
                        if (Cogent::UI::GoldSliderFloat("RB2DRad", &rb.radius, 0.1f, 5.0f, "%.2f m")) sceneDirty = true;
                        if (rb.shape == 2) {
                            Cogent::UI::PropertyRow("Half Height");
                            if (Cogent::UI::GoldSliderFloat("RB2DHH", &rb.capsuleHalfHeight, 0.1f, 5.0f, "%.2f m")) sceneDirty = true;
                        }
                    }

                    Cogent::UI::PropertyRow("One-Way Plat");
                    if (Cogent::UI::ToggleSwitch("##RB2DOneWay", &rb.isOneWayPlatform)) sceneDirty = true;

                    Cogent::UI::PropertyRow("Trigger Only");
                    if (Cogent::UI::ToggleSwitch("##RB2DTrig", &rb.isTrigger)) sceneDirty = true;

                    if (rb.bodyType == 1) {
                        Cogent::UI::PropertyRow("Mass (kg)");
                        if (Cogent::UI::GoldSliderFloat("RB2DMass", &rb.mass, 0.1f, 50.0f, "%.1f kg")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Gravity Scale");
                        if (Cogent::UI::GoldSliderFloat("RB2DGrav", &rb.gravityScale, 0.0f, 3.0f, "%.2fx")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Restitution");
                        if (Cogent::UI::GoldSliderFloat("RB2DBnc", &rb.restitution, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 25. [FIX-79] 2D PLATFORMER CHARACTER CONTROLLER CARD ---
        if (curObj.character2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompChar2D", Icons::Person, "2D Character Controller (Fix-79)", &curObj.character2D.enabled, nullptr, true)) {
                auto& cc = curObj.character2D;
                if (Cogent::UI::BeginPropertyTable("##Char2DTbl")) {
                    Cogent::UI::PropertyRow("Move Speed");
                    if (Cogent::UI::GoldSliderFloat("C2DSpd", &cc.moveSpeed, 1.0f, 20.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Jump Speed");
                    if (Cogent::UI::GoldSliderFloat("C2DJmp", &cc.jumpSpeed, 2.0f, 25.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Gravity");
                    if (Cogent::UI::GoldSliderFloat("C2DGrv", &cc.gravity, -60.0f, -5.0f, "%.1f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Coyote Time");
                    if (Cogent::UI::GoldSliderFloat("C2DCoy", &cc.coyoteTimeSec, 0.0f, 0.25f, "%.3f s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Jump Buffer");
                    if (Cogent::UI::GoldSliderFloat("C2DBuf", &cc.jumpBufferSec, 0.0f, 0.25f, "%.3f s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Var Jump Cut");
                    if (Cogent::UI::GoldSliderFloat("C2DCut", &cc.jumpCutMultiplier, 0.15f, 1.0f, "%.2fx")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Max Slope");
                    if (Cogent::UI::GoldSliderFloat("C2DSlp", &cc.maxSlopeDeg, 15.0f, 65.0f, "%.0f deg")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::TextColored(cc.isGrounded ? C::Success : C::TextMuted,
                    "Grounded: %s | Vel: (%.1f, %.1f) | Coyote: %.0f ms",
                    cc.isGrounded ? "YES" : "AIR", cc.velocity.x, cc.velocity.y, cc.timeSinceGrounded * 1000.0f);
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 26. [FIX-80] 2D DYNAMIC LIGHT & VISIBILITY POLYGON SHADOWS CARD ---
        if (curObj.light2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompLight2D", Icons::Sparkle, "2D Light & Fog of War (Fix-80)", &curObj.light2D.enabled, nullptr, true)) {
                auto& l = curObj.light2D;
                if (Cogent::UI::BeginPropertyTable("##L2DTbl")) {
                    const char* lTypes[] = { "Point Light 2D", "Spot Light 2D", "Global 2D" };
                    Cogent::UI::PropertyRow("Light Type");
                    if (ImGui::Combo("##L2DType", &l.lightType, lTypes, IM_ARRAYSIZE(lTypes))) sceneDirty = true;
                    Cogent::UI::PropertyRow("Color");
                    if (ImGui::ColorEdit3("##L2DCol", glm::value_ptr(l.color), ImGuiColorEditFlags_NoInputs)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Intensity");
                    if (Cogent::UI::GoldSliderFloat("L2DInt", &l.intensity, 0.0f, 5.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Radius (m)");
                    if (Cogent::UI::GoldSliderFloat("L2DRad", &l.radius, 1.0f, 30.0f, "%.1f m")) sceneDirty = true;
                    if (l.lightType == 1) {
                        Cogent::UI::PropertyRow("Spot Angle");
                        if (Cogent::UI::GoldSliderFloat("L2DAng", &l.spotAngleDeg, -180.0f, 180.0f, "%.0f deg")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Cone Width");
                        if (Cogent::UI::GoldSliderFloat("L2DCone", &l.spotConeDeg, 15.0f, 160.0f, "%.0f deg")) sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Fog of War");
                    if (Cogent::UI::ToggleSwitch("##L2DFoW", &l.enableFogOfWar)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 27. [FIX-80] 2D SHADOW CASTER WALL CARD ---
        if (curObj.shadowCaster2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompSC2D", Icons::Cube, "2D Shadow Caster Wall (Fix-80)", &curObj.shadowCaster2D.enabled, nullptr, true)) {
                auto& sc = curObj.shadowCaster2D;
                if (Cogent::UI::BeginPropertyTable("##SC2DTbl")) {
                    Cogent::UI::PropertyRow("Half Extents");
                    if (ImGui::DragFloat2("##SC2DExt", glm::value_ptr(sc.halfExtents), 0.05f, 0.05f, 30.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 28. [FIX-81] 2D PIXEL-PERFECT CAMERA, ROOM CONFINER & HITSTOP CARD ---
        if (curObj.camera2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompCam2D", Icons::Light, "2D Pixel-Perfect Camera (Fix-81)", &curObj.camera2D.enabled, nullptr, true)) {
                auto& c2 = curObj.camera2D;
                if (Cogent::UI::BeginPropertyTable("##Cam2DTbl")) {
                    Cogent::UI::PropertyRow("Pixel-Perfect Snap");
                    if (Cogent::UI::ToggleSwitch("##C2DSnap", &c2.pixelPerfectSnap)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Pixels Per Unit");
                    if (Cogent::UI::GoldSliderFloat("##C2DPPU", &c2.pixelsPerUnit, 8.0f, 64.0f, "%.0f PPU")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Ortho Size");
                    if (Cogent::UI::GoldSliderFloat("##C2DOrtho", &c2.orthoSize, 2.0f, 32.0f, "%.1f u")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Confine to Room");
                    if (Cogent::UI::ToggleSwitch("##C2DConf", &c2.confineToRoom)) sceneDirty = true;
                    if (c2.confineToRoom) {
                        Cogent::UI::PropertyRow("Room Min");
                        if (ImGui::DragFloat2("##C2DRMin", glm::value_ptr(c2.roomMin), 0.5f, -500.0f, 500.0f, "%.1f")) sceneDirty = true;
                        Cogent::UI::PropertyRow("Room Max");
                        if (ImGui::DragFloat2("##C2DRMax", glm::value_ptr(c2.roomMax), 0.5f, -500.0f, 500.0f, "%.1f")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (Cogent::UI::OutlineButton("Test Hitstop (60ms)", ImVec2(-FLT_MIN, 24.0f), true)) {
                    pendingHitstopSec = 0.06f;
                    PushToast("Hitstop Triggered", "60 ms freeze frame queued (CVar: game.hitstop 0.06)", 0);
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 29. [FIX-81] 2D MULTI-LAYER PARALLAX SCROLLING CARD ---
        if (curObj.parallax2D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompParallax2D", Icons::Layers, "2D Parallax Layer (Fix-81)", &curObj.parallax2D.enabled, nullptr, true)) {
                auto& pl = curObj.parallax2D;
                if (Cogent::UI::BeginPropertyTable("##Par2DTbl")) {
                    Cogent::UI::PropertyRow("Parallax Factor");
                    if (Cogent::UI::GoldSliderFloat("##Par2DFac", &pl.parallaxFactor, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::TextColored(C::TextMuted, "0.00 = Distant Sky (Fixed) | 0.25 = Far BG | 1.00 = 1:1 World");
                if (Cogent::UI::SecondaryButton("Reset Base Origin##Par2D", ImVec2(-FLT_MIN, 22.0f))) {
                    pl.originCaptured = false;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 30. [FIX-84] XPBD CLOTH, ROPE & VOLUME-PRESERVING SOFT BODY CARD ---
        if (curObj.xpbd.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompXPBD", Icons::Layers, "XPBD Cloth / Rope / Soft Body (Fix-84)", &curObj.xpbd.enabled, nullptr, true)) {
                auto& x = curObj.xpbd;
                bool topoChanged = false;
                if (Cogent::UI::BeginPropertyTable("##XPBDTbl")) {
                    const char* xModes[3] = { "Cloth Grid (Stretch + Bend)", "Rope / Chain (1D)", "Soft Body (Tet Volume)" };
                    Cogent::UI::PropertyRow("Simulation Mode");
                    if (ImGui::Combo("##XPBDMode", &x.mode, xModes, 3)) { topoChanged = true; sceneDirty = true; }
                    Cogent::UI::PropertyRow("Grid / Segs");
                    if (ImGui::DragInt("##XPBDGX", &x.gridX, 1, 2, 32)) { topoChanged = true; sceneDirty = true; }
                    if (x.mode != 1) {
                        Cogent::UI::PropertyRow("Grid Rows");
                        if (ImGui::DragInt("##XPBDGY", &x.gridY, 1, 2, 32)) { topoChanged = true; sceneDirty = true; }
                    }
                    Cogent::UI::PropertyRow("Width / Len");
                    if (Cogent::UI::GoldSliderFloat("##XPBDW", &x.width, 0.4f, 10.0f, "%.2f m")) { topoChanged = true; sceneDirty = true; }
                    if (x.mode != 1) {
                        Cogent::UI::PropertyRow("Height");
                        if (Cogent::UI::GoldSliderFloat("##XPBDH", &x.height, 0.4f, 10.0f, "%.2f m")) { topoChanged = true; sceneDirty = true; }
                    }
                    Cogent::UI::PropertyRow("Stretch Comp.");
                    if (Cogent::UI::GoldSliderFloat("##XPBDSC", &x.stretchCompliance, 0.0f, 0.02f, "%.4f")) { topoChanged = true; sceneDirty = true; }
                    Cogent::UI::PropertyRow("Bend Comp.");
                    if (Cogent::UI::GoldSliderFloat("##XPBDBC", &x.bendCompliance, 0.0f, 0.10f, "%.4f")) { topoChanged = true; sceneDirty = true; }
                    if (x.mode == 2) {
                        Cogent::UI::PropertyRow("Volume Comp.");
                        if (Cogent::UI::GoldSliderFloat("##XPBDVC", &x.volumeCompliance, 0.0f, 0.02f, "%.4f")) { topoChanged = true; sceneDirty = true; }
                    }
                    Cogent::UI::PropertyRow("Wind Coupling");
                    if (Cogent::UI::GoldSliderFloat("##XPBDWnd", &x.windInfluence, 0.0f, 3.0f, "%.2fx")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Pin Top/Ends");
                    if (Cogent::UI::ToggleSwitch("##XPBDPin", &x.pinTopCorners)) { topoChanged = true; sceneDirty = true; }
                    if (x.mode == 0) {
                        Cogent::UI::PropertyRow("Vertical Flag");
                        if (Cogent::UI::ToggleSwitch("##XPBDVert", &x.verticalCurtain)) { topoChanged = true; sceneDirty = true; }
                    }
                    Cogent::UI::PropertyRow("Global Substeps");
                    if (ImGui::SliderInt("##XPBDSub", &settings.xpbdSubsteps, 0, 12, "%d (0=Off)")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                if (topoChanged) x.dirtyRebuild = true;
                if (Cogent::UI::SecondaryButton("Reset / Rebuild XPBD Mesh##XPBD", ImVec2(-FLT_MIN, 22.0f))) {
                    x.dirtyRebuild = true;
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 31. [FIX-87] 3D RAYCAST VEHICLE CONTROLLER (PACEJKA MAGIC FORMULA) CARD ---
        if (curObj.vehicle.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompVeh3D", Icons::Cube, "Vehicle Controller (Pacejka — Fix-87)", &curObj.vehicle.enabled, nullptr, true)) {
                auto& v = curObj.vehicle;
                if (Cogent::UI::BeginPropertyTable("##Veh3DTbl")) {
                    Cogent::UI::PropertyRow("Mass (kg)");
                    if (Cogent::UI::GoldSliderFloat("##VehMass", &v.massKg, 500.0f, 4000.0f, "%.0f kg")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Peak Torque");
                    if (Cogent::UI::GoldSliderFloat("##VehTrq", &v.peakTorqueNm, 150.0f, 1500.0f, "%.0f Nm")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Max Steer");
                    if (Cogent::UI::GoldSliderFloat("##VehStr", &v.maxSteerDeg, 12.0f, 50.0f, "%.0f deg")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Susp. k");
                    if (Cogent::UI::GoldSliderFloat("##VehSk", &v.suspensionStiffness, 10000.0f, 90000.0f, "%.0f N/m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Susp. Damper");
                    if (Cogent::UI::GoldSliderFloat("##VehSc", &v.suspensionDamping, 1000.0f, 12000.0f, "%.0f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Pacejka B/C");
                    if (ImGui::DragFloat2("##VehPBC", &v.pacejkaB, 0.1f, 0.5f, 25.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Pacejka D/E");
                    if (ImGui::DragFloat2("##VehPDE", &v.pacejkaD, 0.02f, 0.1f, 3.0f, "%.2f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("ABS / AWD");
                    if (Cogent::UI::ToggleSwitch("##VehAbs", &v.absEnabled)) sceneDirty = true;
                    ImGui::SameLine(0.0f, 8.0f);
                    if (ImGui::Checkbox("AWD##VehAwd", &v.allWheelDrive)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Debug Gizmos");
                    Cogent::UI::ToggleSwitch("##VehDbg", &settings.debugVehiclePhysics);
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::TextColored(C::GoldHover, "Live: %.1f km/h | %.0f RPM | Gear %d | Wheels %d/4",
                    std::abs(v.liveSpeedMs) * 3.6f, v.liveRpm, v.liveGear, v.liveGroundedWheels);
                ImGui::TextColored(C::TextMuted, "Play Mode Controls: WASD Drive + Space Handbrake Drift");
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 32. [FIX-88] 3D KINEMATIC CHARACTER CONTROLLER & PARKOUR VAULT CARD ---
        if (curObj.character3D.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompChar3D", Icons::Person, "Character Controller 3D (Parkour — Fix-88)", &curObj.character3D.enabled, nullptr, true)) {
                auto& c = curObj.character3D;
                if (Cogent::UI::BeginPropertyTable("##Char3DTbl")) {
                    Cogent::UI::PropertyRow("Capsule Radius");
                    if (Cogent::UI::GoldSliderFloat("##C3DRad", &c.capsuleRadius, 0.15f, 1.0f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Capsule Height");
                    if (Cogent::UI::GoldSliderFloat("##C3DHgt", &c.capsuleHeight, 0.80f, 3.0f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Move Speed");
                    if (Cogent::UI::GoldSliderFloat("##C3DSpd", &c.moveSpeed, 1.0f, 18.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Sprint Speed");
                    if (Cogent::UI::GoldSliderFloat("##C3DSpr", &c.sprintSpeed, 2.0f, 24.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Jump Speed");
                    if (Cogent::UI::GoldSliderFloat("##C3DJmp", &c.jumpSpeed, 2.0f, 16.0f, "%.1f m/s")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Step-Up Offset");
                    if (Cogent::UI::GoldSliderFloat("##C3DStep", &c.stepOffset, 0.05f, 0.80f, "%.2f m")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Max Slope");
                    if (Cogent::UI::GoldSliderFloat("##C3DSlp", &c.maxSlopeDeg, 15.0f, 75.0f, "%.0f deg")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Parkour Vault");
                    if (Cogent::UI::ToggleSwitch("##C3DVlt", &c.enableParkourVault)) sceneDirty = true;
                    if (c.enableParkourVault) {
                        Cogent::UI::PropertyRow("Vault Min/Max");
                        if (ImGui::DragFloat2("##C3DVMM", &c.vaultMinHeight, 0.02f, 0.2f, 2.5f, "%.2f m")) sceneDirty = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::TextColored(C::GoldHover, "Live: %s | %.1f m/s | Slope %.0f deg | Steps %u | Vaults %u",
                    c.liveVaulting ? "VAULTING" : (c.liveGrounded ? "GROUNDED" : "AIRBORNE"),
                    c.liveSpeedMs, c.liveSlopeDeg, c.liveStepsClimbed, c.liveVaultCount);
                ImGui::TextColored(C::TextMuted, "Play Mode: WASD Move | Shift Sprint | Space Jump/Vault");
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 33. [FIX-89] GAMEPLAY ABILITY SYSTEM (GAS) & COMBAT HURTBOX CARD ---
        if (curObj.gas.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompGAS", Icons::Code, "Gameplay Ability Set (GAS — Fix-89)", &curObj.gas.enabled, nullptr, true)) {
                auto& g = curObj.gas;
                if (Cogent::UI::BeginPropertyTable("##GASTbl")) {
                    Cogent::UI::PropertyRow("HP / MaxHP");
                    if (ImGui::DragFloat2("##GASHP", &g.hp, 1.0f, 0.0f, 10000.0f, "%.0f")) {
                        g.hp = std::clamp(g.hp, 0.0f, std::max(1.0f, g.maxHp));
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("MP / MaxMP");
                    if (ImGui::DragFloat2("##GASMP", &g.mp, 1.0f, 0.0f, 10000.0f, "%.0f")) {
                        g.mp = std::clamp(g.mp, 0.0f, std::max(0.0f, g.maxMp));
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Stamina");
                    if (ImGui::DragFloat2("##GASSP", &g.stamina, 1.0f, 0.0f, 10000.0f, "%.0f")) {
                        g.stamina = std::clamp(g.stamina, 0.0f, std::max(0.0f, g.maxStamina));
                        sceneDirty = true;
                    }
                    Cogent::UI::PropertyRow("Armor");
                    if (Cogent::UI::GoldSliderFloat("##GASArm", &g.armor, 0.0f, 500.0f, "%.0f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Attack Power");
                    if (Cogent::UI::GoldSliderFloat("##GASAtk", &g.attackPower, 1.0f, 500.0f, "%.0f")) sceneDirty = true;
                    Cogent::UI::PropertyRow("Bone Hurtboxes");
                    if (Cogent::UI::ToggleSwitch("##GASHb", &g.enableHurtboxes)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Status.Stunned");
                    if (Cogent::UI::ToggleSwitch("##GASStun", &g.stunned)) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (Cogent::UI::OutlineButton("Cast Fireball (-20 MP, 2s CD)", ImVec2(-FLT_MIN, 24.0f), true)) {
                    g.pendingAbility = "Fireball";
                }
                if (Cogent::UI::SecondaryButton("Reset Vitals & Cooldowns##GAS", ImVec2(-FLT_MIN, 22.0f))) {
                    g.pendingReset = true;
                }
                ImGui::TextColored(C::GoldHover, "Fireball CD: %.2fs | Mitig(Armor %.0f): %.0f%%",
                    g.liveFireballCd, g.armor, (100.0f / (100.0f + std::max(0.0f, g.armor))) * 100.0f);
                if (!g.lastStatusMsg.empty()) {
                    ImGui::TextColored(C::TextMuted, "%s", g.lastStatusMsg.c_str());
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 34. [FIX-90] RPG INVENTORY, WEIGHTED LOOT, QUEST DAG & DIALOGUE CARD ---
        if (curObj.rpg.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompRPG", Icons::Layers, "RPG Inventory / Quest / Dialogue (Fix-90)", &curObj.rpg.enabled, nullptr, true)) {
                auto& r = curObj.rpg;
                if (Cogent::UI::BeginPropertyTable("##RPGTbl")) {
                    Cogent::UI::PropertyRow("Max Slots");
                    if (ImGui::DragInt("##RPGSlots", &r.maxSlots, 1, 4, 128)) sceneDirty = true;
                    Cogent::UI::PropertyRow("Max Weight");
                    if (Cogent::UI::GoldSliderFloat("##RPGWgt", &r.maxWeight, 10.0f, 500.0f, "%.0f kg")) sceneDirty = true;
                    Cogent::UI::EndPropertyTable();
                }
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                if (Cogent::UI::OutlineButton("+25 Potions (MaxStack=30 Test)", ImVec2(-FLT_MIN, 23.0f), false)) {
                    r.pendingAction = 1;
                }
                if (Cogent::UI::SecondaryButton("Roll Weighted Loot Table (CDF)##RPG", ImVec2(-FLT_MIN, 22.0f))) {
                    r.pendingAction = 2;
                }
                if (Cogent::UI::SecondaryButton("NPC Dialogue -> Accept Quest##RPG", ImVec2(-FLT_MIN, 22.0f))) {
                    r.pendingAction = 3;
                }
                if (Cogent::UI::SecondaryButton("Advance Quest Objective (+1)##RPG", ImVec2(-FLT_MIN, 22.0f))) {
                    r.pendingAction = 4;
                }
                ImGui::TextColored(C::GoldHover, "Slots: %d/%d | Potions: %d | Weight: %.1f/%.0f kg",
                    r.liveUsedSlots, r.maxSlots, r.livePotionCount, r.liveWeight, r.maxWeight);
                if (!r.liveQuestHud.empty()) {
                    ImGui::TextWrapped("HUD: %s", r.liveQuestHud.c_str());
                }
                if (!r.lastRpgEvent.empty()) {
                    ImGui::TextColored(C::TextMuted, "%s", r.lastRpgEvent.c_str());
                }
            }
            Cogent::UI::ComponentCardEnd();
        }

        // --- 35. [FIX-92] IN-ENGINE 3D MESH EDITOR & NON-DESTRUCTIVE MODIFIER STACK CARD ---
        if (curObj.meshModifiers.enabled) {
            if (Cogent::UI::ComponentCardBegin("CompMeshMods", Icons::Cube, "3D Mesh Editor & Modifier Stack (Fix-92)", &curObj.meshModifiers.enabled, nullptr, true)) {
                auto& mm = curObj.meshModifiers;
                bool changed = false;
                if (Cogent::UI::BeginPropertyTable("##MeshModTbl")) {
                    Cogent::UI::PropertyRow("Edit Mode");
                    Cogent::UI::ToggleSwitch("##MMEditM", &mm.editMode);
                    Cogent::UI::PropertyRow("Solidify");
                    if (Cogent::UI::ToggleSwitch("##MMSol", &mm.enableSolidify)) changed = true;
                    if (mm.enableSolidify) {
                        Cogent::UI::PropertyRow("Thickness");
                        if (Cogent::UI::GoldSliderFloat("##MMSolT", &mm.solidifyThickness, 0.02f, 1.0f, "%.2f m")) changed = true;
                    }
                    Cogent::UI::PropertyRow("Mirror");
                    if (Cogent::UI::ToggleSwitch("##MMMir", &mm.enableMirror)) changed = true;
                    if (mm.enableMirror) {
                        Cogent::UI::PropertyRow("Axes X/Y/Z");
                        if (ImGui::Checkbox("X##MMX", &mm.mirrorX)) changed = true;
                        ImGui::SameLine(0.0f, 6.0f);
                        if (ImGui::Checkbox("Y##MMY", &mm.mirrorY)) changed = true;
                        ImGui::SameLine(0.0f, 6.0f);
                        if (ImGui::Checkbox("Z##MMZ", &mm.mirrorZ)) changed = true;
                        Cogent::UI::PropertyRow("Mirror Pivot");
                        if (ImGui::DragFloat3("##MMPiv", glm::value_ptr(mm.mirrorOffset), 0.05f, -50.0f, 50.0f, "%.2f")) changed = true;
                    }
                    Cogent::UI::PropertyRow("Array");
                    if (Cogent::UI::ToggleSwitch("##MMArr", &mm.enableArray)) changed = true;
                    if (mm.enableArray) {
                        Cogent::UI::PropertyRow("Count");
                        if (ImGui::SliderInt("##MMArrC", &mm.arrayCount, 1, 16)) changed = true;
                        Cogent::UI::PropertyRow("Offset XYZ");
                        if (ImGui::DragFloat3("##MMArrO", glm::value_ptr(mm.arrayOffset), 0.05f, -20.0f, 20.0f, "%.2f")) changed = true;
                    }
                    Cogent::UI::PropertyRow("Subdivision");
                    if (Cogent::UI::ToggleSwitch("##MMSub", &mm.enableSubdivision)) changed = true;
                    if (mm.enableSubdivision) {
                        Cogent::UI::PropertyRow("Levels");
                        if (ImGui::SliderInt("##MMSubL", &mm.subdivLevels, 1, 3)) changed = true;
                        Cogent::UI::PropertyRow("Smooth");
                        if (Cogent::UI::GoldSliderFloat("##MMSubS", &mm.subdivSmooth, 0.0f, 1.0f, "%.2f")) changed = true;
                    }
                    Cogent::UI::EndPropertyTable();
                }
                if (changed) { mm.dirty = true; sceneDirty = true; }

                if (mm.editMode) {
                    ImGui::Separator();
                    ImGui::TextColored(C::GoldHover, "Edit Mode Topology Tools:");
                    ImGui::DragInt("Face Idx##MMFIdx", &mm.selectedFaceIdx, 1, 0, std::max(0, mm.liveTriCount - 1));
                    if (Cogent::UI::SecondaryButton("Delete Face + Prune Verts##MMDF", ImVec2(-FLT_MIN, 22.0f))) mm.pendingOp = 7;
                    if (Cogent::UI::SecondaryButton("Apply / Freeze Transform (M=I)##MMAT", ImVec2(-FLT_MIN, 22.0f))) mm.pendingOp = 1;
                    if (ImGui::SmallButton("Origin:Geom"))  mm.pendingOp = 2;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("Origin:CoM"))   mm.pendingOp = 3;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("Origin:World")) mm.pendingOp = 4;
                    if (ImGui::SmallButton("Smooth Normals")) mm.pendingOp = 5;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("Flat Normals"))   mm.pendingOp = 6;
                    if (Cogent::UI::SecondaryButton("Separate by Loose Parts##MMSep", ImVec2(-FLT_MIN, 22.0f))) mm.pendingOp = 8;
                }
                ImGui::TextColored(C::GoldHover, "Mesh: %d verts | %d tris", mm.liveVertCount, mm.liveTriCount);
                if (!mm.lastOpMsg.empty()) {
                    ImGui::TextColored(C::TextMuted, "%s", mm.lastOpMsg.c_str());
                }
            }
            Cogent::UI::ComponentCardEnd();
        }
    } else {
        // No actor selected -> Show Clean Environment & Atmosphere Card!
        if (Cogent::UI::ComponentCardBegin("CompAtmo", Icons::Globe, "Environment & Atmosphere", nullptr, nullptr, true)) {
            ImGui::TextColored(C::TextMuted, "Select any actor in Hierarchy or 3D Viewport to inspect components.");
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            if (Cogent::UI::BeginPropertyTable("##AtmoTbl")) {
                Cogent::UI::PropertyRow("Sky Zenith");
                ImGui::ColorEdit3("##SkyZ", settings.skyZenith, ImGuiColorEditFlags_NoInputs);
                Cogent::UI::PropertyRow("Sky Horizon");
                ImGui::ColorEdit3("##SkyH", settings.skyHorizon, ImGuiColorEditFlags_NoInputs);
                Cogent::UI::PropertyRow("Ambient IBL");
                Cogent::UI::GoldSliderFloat("##AmbI", &settings.ambientIntensity, 0.0f, 3.0f, "%.2f");
                Cogent::UI::PropertyRow("Distance Fog");
                Cogent::UI::ToggleSwitch("##FogT", &settings.enableFog);
                if (settings.enableFog) {
                    Cogent::UI::PropertyRow("Fog Density");
                    Cogent::UI::GoldSliderFloat("##FogD", &settings.fogDensity, 0.001f, 0.12f, "%.3f");
                }
                // [FIX-60] Physical Sky Atmosphere (Rayleigh / Mie) & Froxel Volumetric Fog + God Rays
                Cogent::UI::PropertyRow("Physical Sky");
                Cogent::UI::ToggleSwitch("##PhysSkyT", &settings.enablePhysicalSky);
                if (settings.enablePhysicalSky) {
                    Cogent::UI::PropertyRow("Rayleigh");
                    Cogent::UI::GoldSliderFloat("##SkyRay", &settings.skyRayleighScale, 0.1f, 3.0f, "%.2fx");
                    Cogent::UI::PropertyRow("Mie Halo");
                    Cogent::UI::GoldSliderFloat("##SkyMie", &settings.skyMieScale, 0.1f, 3.0f, "%.2fx");
                }
                // [FIX-88] Continuous Solar Elevation Day-Night Cycle (drives Directional Sun + Physical Sky!)
                Cogent::UI::PropertyRow("Day-Night Cycle");
                Cogent::UI::ToggleSwitch("##DayNightT", &settings.enableDayNightCycle);
                if (settings.enableDayNightCycle) {
                    const int hh = static_cast<int>(settings.timeOfDayHours) % 24;
                    const int mm = static_cast<int>((settings.timeOfDayHours - std::floor(settings.timeOfDayHours)) * 60.0f) % 60;
                    char todFmt[32];
                    std::snprintf(todFmt, sizeof(todFmt), "%02d:%02d (%%.1fh)", hh, mm);
                    Cogent::UI::PropertyRow("Time of Day");
                    Cogent::UI::GoldSliderFloat("##DayNightH", &settings.timeOfDayHours, 0.0f, 24.0f, todFmt);
                    Cogent::UI::PropertyRow("Cycle Speed");
                    Cogent::UI::GoldSliderFloat("##DayNightSpd", &settings.dayNightSpeed, 0.0f, 5.0f, "%.2fx");
                    Cogent::UI::PropertyRow("Sun Azimuth");
                    Cogent::UI::GoldSliderFloat("##DayNightAz", &settings.sunAzimuthDeg, -90.0f, 90.0f, "%.0f deg");
                    Cogent::UI::PropertyRow("Presets");
                    if (ImGui::SmallButton("06:00")) settings.timeOfDayHours = 6.0f;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("12:00")) settings.timeOfDayHours = 12.0f;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("18:00")) settings.timeOfDayHours = 18.0f;
                    ImGui::SameLine(0.0f, 4.0f);
                    if (ImGui::SmallButton("00:00")) settings.timeOfDayHours = 0.0f;
                }
                // [FIX-95] World Partition Cell Streaming & Floating Origin (FP64 Large Worlds)
                Cogent::UI::PropertyRow("World Streaming");
                Cogent::UI::ToggleSwitch("##WorldStreamT", &settings.enableWorldStreaming);
                if (settings.enableWorldStreaming) {
                    Cogent::UI::PropertyRow("Stream Radius");
                    Cogent::UI::GoldSliderFloat("##WStreamR", &settings.worldStreamRadius, 32.0f, 2000.0f, "%.0f m");
                    Cogent::UI::PropertyRow("Cell Size");
                    Cogent::UI::GoldSliderFloat("##WCellS", &settings.worldCellSize, 32.0f, 512.0f, "%.0f m");
                    Cogent::UI::PropertyRow("Rebase Dist");
                    Cogent::UI::GoldSliderFloat("##WRebaseD", &settings.worldRebaseThreshold, 64.0f, 2000.0f, "%.0f m");
                    Cogent::UI::PropertyRow("FP64 Origin");
                    ImGui::TextColored(C::TextMuted, "(%.1f, %.1f, %.1f) | R:%llu",
                        settings.worldOriginTelemetry[0],
                        settings.worldOriginTelemetry[1],
                        settings.worldOriginTelemetry[2],
                        static_cast<unsigned long long>(settings.worldRebaseCount));
                    Cogent::UI::PropertyRow("Streamed Cells");
                    ImGui::TextColored(C::GoldPrimary, "%zu / %zu cells (%zu actors)",
                        settings.worldLoadedCells, settings.worldTotalCells, settings.worldLoadedActors);
                }
                Cogent::UI::PropertyRow("Volumetric Fog");
                Cogent::UI::ToggleSwitch("##VolFogT", &settings.enableVolumetricFog);
                if (settings.enableVolumetricFog) {
                    Cogent::UI::PropertyRow("Vol. Density");
                    Cogent::UI::GoldSliderFloat("##VolFD", &settings.volFogDensity, 0.0f, 0.12f, "%.3f");
                    Cogent::UI::PropertyRow("Anisotropy (g)");
                    Cogent::UI::GoldSliderFloat("##VolFG", &settings.volFogAnisotropy, -0.8f, 0.9f, "%.2f");
                    Cogent::UI::PropertyRow("Height Falloff");
                    Cogent::UI::GoldSliderFloat("##VolFH", &settings.volFogHeightFalloff, 0.0f, 0.8f, "%.2f");
                    Cogent::UI::PropertyRow("Max Distance");
                    Cogent::UI::GoldSliderFloat("##VolFDist", &settings.volFogMaxDist, 15.0f, 150.0f, "%.0f m");
                    Cogent::UI::PropertyRow("Scatter Albedo");
                    ImGui::ColorEdit3("##VolFAlb", settings.volFogAlbedo, ImGuiColorEditFlags_NoInputs);
                }
                Cogent::UI::PropertyRow("Radiance Cascades GI");
                Cogent::UI::ToggleSwitch("##RadGiT", &settings.enableRadianceGI);
                if (settings.enableRadianceGI) {
                    Cogent::UI::PropertyRow("GI Intensity");
                    Cogent::UI::GoldSliderFloat("##RadGiI", &settings.radianceGiIntensity, 0.0f, 3.0f, "%.2f");
                    Cogent::UI::PropertyRow("Bounce Albedo");
                    Cogent::UI::GoldSliderFloat("##RadGiB", &settings.radianceGiBounceScale, 0.2f, 2.5f, "%.2f");
                    Cogent::UI::PropertyRow("Interval d0");
                    Cogent::UI::GoldSliderFloat("##RadGiD0", &settings.radianceGiBaseInterval, 1.0f, 6.0f, "%.1f px");
                }
                Cogent::UI::PropertyRow("ReSTIR DI (Many Lights)");
                Cogent::UI::ToggleSwitch("##RestirT", &settings.enableReSTIRDI);
                if (settings.enableReSTIRDI) {
                    Cogent::UI::PropertyRow("RIS Candidates (K)");
                    Cogent::UI::GoldSliderInt("##RestirK", &settings.restirDiCandidates, 4, 64, "%d");
                    Cogent::UI::PropertyRow("ReSTIR Intensity");
                    Cogent::UI::GoldSliderFloat("##RestirI", &settings.restirDiIntensity, 0.0f, 3.0f, "%.2f");
                }
                Cogent::UI::PropertyRow("SVO / SDFGI + DFAO");
                Cogent::UI::ToggleSwitch("##SdfgiT", &settings.enableSDFGI);
                if (settings.enableSDFGI) {
                    Cogent::UI::PropertyRow("SDFGI Intensity");
                    Cogent::UI::GoldSliderFloat("##SdfgiI", &settings.sdfgiIntensity, 0.0f, 3.0f, "%.2f");
                    Cogent::UI::PropertyRow("DFAO Strength");
                    Cogent::UI::GoldSliderFloat("##SdfgiAO", &settings.sdfgiDfaoStrength, 0.0f, 1.0f, "%.2f");
                }
                Cogent::UI::EndPropertyTable();
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (Cogent::UI::OutlineButton("Paint Instanced Foliage Cluster (24x Wind)", ImVec2(-FLT_MIN, 24.0f), false)) {
                pendingPaintFoliagePatch = true;
            }
        }
        Cogent::UI::ComponentCardEnd();
    }

    // --- STICKY FOOTER: "+ Add Component" -> Edge-Clamped Floating Pop-Up Drawer (Reference Image #4!) ---
    if (hasActor) {
        Cogent::UI::EndStickyScrollBodyAndBeginFooter();

        ImVec2 btnPos = ImGui::GetCursorScreenPos();
        if (Cogent::UI::OutlineButton("\xEE\x9C\x90  Add Component", ImVec2(-FLT_MIN, 30.0f), false)) {
            ImGui::OpenPopup("##AddComponentDrawerV2");
        }

        // [FIX-107] Stable Non-Shrinking Floating Drawer: explicit viewport-clamped outer + scroll-list height
        // (Eliminates Dear ImGui AlwaysAutoResize + GetContentRegionAvail().y feedback shrinking loop!)
        ImGuiViewport* vp = ImGui::GetMainViewport();
        Cogent::Editor::UI::StablePopupParams dp{};
        dp.workPosX      = vp->WorkPos.x;
        dp.workPosY      = vp->WorkPos.y;
        dp.workSizeW     = vp->WorkSize.x;
        dp.workSizeH     = vp->WorkSize.y;
        dp.anchorX       = btnPos.x;
        dp.anchorY       = btnPos.y;
        dp.anchorHeight  = 30.0f;
        dp.desiredW      = 312.0f;
        dp.desiredH      = 424.0f;
        dp.minW          = 284.0f;
        dp.minH          = 280.0f;
        dp.headerChromeH = 82.0f;
        dp.minListH      = 196.0f;
        dp.preferAbove   = true;
        const auto drawer = Cogent::Editor::UI::ComputeStableDrawerPopup(dp);

        ImGui::SetNextWindowPos(ImVec2(drawer.x, drawer.y), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2(drawer.width, drawer.height), ImGuiCond_Always);
        ImGui::SetNextWindowSizeConstraints(ImVec2(drawer.minWidth, drawer.minHeight), ImVec2(drawer.maxWidth, drawer.maxHeight));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));

        if (ImGui::BeginPopup("##AddComponentDrawerV2", ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            auto& curObj = gameObjects[selectedIndex];
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldPrimary, "%s  Add Component", Icons::Plus);
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            static char compSearch[64] = "";
            if (ImGui::IsWindowAppearing()) { compSearch[0] = '\0'; ImGui::SetKeyboardFocusHere(); }
            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##CompFilter", "\xEE\x9C\xA1  Search components...", compSearch, sizeof(compSearch));
            ImGui::Separator();

            std::string q(compSearch);
            for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            auto matchQ = [&](const char* txt) {
                if (q.empty()) return true;
                std::string s(txt);
                for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                return s.find(q) != std::string::npos;
            };

            const char* pendingCatIcon  = nullptr;
            const char* pendingCatTitle = nullptr;
            int totalShownItems = 0;

            auto drawCat = [&](const char* icon, const char* title) {
                pendingCatIcon  = icon;
                pendingCatTitle = title;
            };
            auto compItem = [&](const char* name) -> bool {
                if (!matchQ(name)) return false;
                if (pendingCatTitle) {
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::GoldBorderSoft, "%s  %s", pendingCatIcon ? pendingCatIcon : "", pendingCatTitle);
                    pendingCatIcon  = nullptr;
                    pendingCatTitle = nullptr;
                }
                ++totalShownItems;
                ImGui::Indent(14.0f);
                bool clicked = ImGui::Selectable(name);
                ImGui::Unindent(14.0f);
                if (clicked) {
                    sceneDirty = true;
                    PushToast("Component Added", std::string(name) + " -> " + curObj.name, 0);
                    ImGui::CloseCurrentPopup();
                }
                return clicked;
            };

            ImGui::BeginChild("##AddCompList", ImVec2(0.0f, drawer.listHeight), false);
            {
                drawCat(Icons::Layers, "Physics");
                if (compItem("RigidBody & Collider (Jolt)")) {
                    curObj.physics.enabled = true;
                    curObj.physics.motionType = (curObj.meshID == MESH_PLANE) ? PhysicsMotionType::Static : PhysicsMotionType::Dynamic;
                    settings.showPhysicsBounds = true; // Immediately visualize collider wireframe!
                }
                if (compItem("Physics Joint (Fixed/Hinge/Spring/6DOF)")) {
                    curObj.physics.enabled = true;
                    curObj.physics.motionType = PhysicsMotionType::Dynamic;
                    curObj.physicsJoint.enabled = true;
                }
                if (compItem("Humanoid Ragdoll (Jolt)")) {
                    curObj.ragdoll.enabled = true;
                    curObj.ragdoll.activeInPlay = true;
                    if (!curObj.skeleton.enabled) {
                        curObj.skeleton.enabled = true;
                        Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                    }
                }
                if (compItem("Force Field (Explosion/Gravity/Vortex)")) {
                    curObj.forceField.enabled = true;
                    curObj.forceField.pulseFired = false;
                }
                if (compItem("XPBD Cloth / Rope / Soft Body (Fix-84)")) {
                    curObj.xpbd.enabled      = true;
                    curObj.xpbd.dirtyRebuild = true;
                    curObj.physics.enabled   = false;
                }
                if (compItem("3D Vehicle Controller (Pacejka / Ackermann)")) {
                    curObj.vehicle.enabled = true;
                    curObj.physics.enabled = false;
                }
                if (compItem("Character Controller 3D (Step-Up / Parkour Vault)")) {
                    curObj.character3D.enabled = true;
                    curObj.physics.enabled = false;
                }
                if (compItem("RigidBody 2D & Collider (One-Way/Box/Circle)")) {
                    curObj.rigidBody2D.enabled = true;
                }
                if (compItem("2D Character Controller (Coyote/Platformer)")) {
                    curObj.character2D.enabled = true;
                    curObj.rigidBody2D.enabled = true;
                    curObj.rigidBody2D.bodyType = 2; // Kinematic
                    curObj.rigidBody2D.shape    = 2; // Capsule2D
                }
                if (compItem("Water Volume (Gerstner Waves)")) {
                    curObj.waterVolume.enabled = true;
                    curObj.surface.tag = SurfaceTagType::Water;
                    curObj.color = glm::vec4(0.08f, 0.36f, 0.48f, 1.0f);
                    curObj.metallic = 0.15f;
                    curObj.roughness = 0.05f;
                    curObj.reflection.enabled = true;
                    curObj.reflection.receiveRT = true;
                    curObj.reflection.intensity = 1.6f;
                    curObj.reflection.roughnessCutoff = 0.65f;
                    curObj.physics.enabled = true;
                    curObj.physics.motionType = PhysicsMotionType::Static;
                    curObj.physics.isSensor = true;
                    settings.rayTracing = true;
                    selectedObject = curObj.getPushConstant();
                }
                if (compItem("Wind Affected (Aero / Foliage)")) {
                    curObj.wind.enabled = true;
                    curObj.wind.materialType = (curObj.meshID == MESH_CUBE || curObj.meshID == MESH_SPHERE)
                        ? WindMaterialType::Rigid : WindMaterialType::Grass;
                }

                drawCat(Icons::Light, "Rendering");
                if (compItem("Light Source (Dir/Point/Spot/Area)")) {
                    curObj.isLight = true;
                    if (curObj.lightIntensity < 1.0f) curObj.lightIntensity = 16.0f;
                    if (curObj.lightRange < 2.0f)     curObj.lightRange = 14.0f;
                    curObj.castShadows = true;
                    curObj.emissive = std::max(curObj.emissive, 2.5f);
                    curObj.physics.enabled = false;
                    selectedObject = curObj.getPushConstant();
                }
                if (compItem("Ray-Traced Reflection (Universal)")) {
                    curObj.reflection.enabled = true;
                    curObj.reflection.receiveRT = true;
                    curObj.reflection.intensity = 1.6f;
                    curObj.reflection.roughnessCutoff = 0.65f;
                    curObj.metallic = 0.85f;
                    curObj.roughness = 0.06f;
                    settings.rayTracing = true;
                    selectedObject = curObj.getPushConstant();
                }
                if (compItem("Smart Surface Tag (Ground/Wall)")) {
                    curObj.surface.tag = SurfaceTagType::Ground;
                    curObj.surface.autoStitch = true;
                }
                if (compItem("Post-Process Volume (AAA Stack)")) {
                    curObj.postProcessVolume.enabled = true;
                    curObj.postProcessVolume.isGlobal = true;
                }
                if (compItem("Virtual Camera (Cinemachine)")) {
                    curObj.virtualCamera.enabled = true;
                    curObj.virtualCamera.priority = 10;
                }
                if (compItem("Deferred Decal Projector")) {
                    curObj.decal.enabled = true;
                    curObj.castShadows = false;
                }
                if (compItem("Spline Path & Extruded Mesh")) {
                    curObj.spline.enabled = true;
                    pendingRebuildSplineActorIdx = selectedIndex;
                }
                if (compItem("3D Mesh Editor & Modifier Stack (Fix-92)")) {
                    curObj.meshModifiers.enabled = true;
                    curObj.meshModifiers.dirty   = true;
                }
                if (compItem("2D Sprite & Flipbook Renderer")) {
                    curObj.sprite2D.enabled = true;
                    curObj.castShadows = false;
                }
                if (compItem("Procedural Tree (L-System / Space Col.)")) {
                    curObj.proceduralTree.enabled = true;
                    curObj.proceduralTree.dirty   = true;
                    curObj.color                  = glm::vec4(1.0f);
                }
                if (compItem("2D Tilemap (47-Tile Auto-Tile)")) {
                    curObj.tilemap2D.enabled = true;
                    curObj.tilemap2D.ensureSize();
                    Cogent::Scene::Tilemap2DSystem::PopulateDemoPattern(
                        curObj.tilemap2D.cells, curObj.tilemap2D.width, curObj.tilemap2D.height);
                }
                if (compItem("2D Light (Visibility Shadows & Fog of War)")) {
                    curObj.light2D.enabled = true;
                    curObj.castShadows = false;
                }
                if (compItem("2D Shadow Caster Wall")) {
                    curObj.shadowCaster2D.enabled = true;
                }
                if (compItem("2D Pixel-Perfect Camera (Snap / Room / Hitstop)")) {
                    curObj.camera2D.enabled          = true;
                    curObj.camera2D.pixelPerfectSnap = true;
                    curObj.camera2D.pixelsPerUnit    = 16.0f;
                }
                if (compItem("2D Parallax Layer (Multi-Layer Scroll)")) {
                    curObj.parallax2D.enabled        = true;
                    curObj.parallax2D.parallaxFactor = 0.25f;
                    curObj.parallax2D.originCaptured = false;
                }

                drawCat(Icons::Audio, "Audio");
                if (compItem("3D Audio Source (miniaudio)")) {
                    curObj.audio.enabled = true;
                    curObj.audio.spatial3D = true;
                }
                if (compItem("Audio Reverb Zone (Schroeder DSP)")) {
                    curObj.reverbZone.enabled = true;
                }
                if (compItem("FootContact Sound Detector")) {
                    curObj.footContact.enabled = true;
                }

                drawCat(Icons::Code, "Blueprint & Scripting");
                if (compItem("Blueprint Script (<ACTIVE>)")) {
                    curObj.blueprintPath = "<ACTIVE>";
                }
                if (compItem("Luau Script (.luau)")) {
                    curObj.scriptPath = "Scripts/PatrolDemo.luau";
                }
                if (compItem("Gameplay Ability Set (GAS / Combat)")) {
                    curObj.gas.enabled = true;
                    curObj.gas.enableHurtboxes = true;
                }
                if (compItem("RPG Inventory / Quest / Dialogue (Fix-90)")) {
                    curObj.rpg.enabled = true;
                }

                drawCat(Icons::Graph, "AI & Pure ML");
                if (compItem("NavGrid AI Agent (Async A*)")) {
                    curObj.aiAgent.enabled = true;
                    curObj.aiAgent.showDebugPath = true;
                    settings.showAIDebugOverlay = true;
                }
                if (compItem("Behavior Tree + CogentML (.cml)")) {
                    curObj.aiAgent.enabled = true;
                    curObj.aiAgent.useBehaviorTreeML = true;
                    curObj.aiAgent.showDebugPath = true;
                    settings.showAIDebugOverlay = true;
                }
                if (compItem("AI Target Beacon")) {
                    curObj.aiAgent.isAITarget = true;
                }

                drawCat(Icons::Person, "Rigging & VFX");
                if (compItem("Animator Controller (State Machine)")) {
                    curObj.animator.enabled = true;
                    if (!curObj.animator.controller) {
                        curObj.animator.controller = std::make_shared<Cogent::Animation::AnimatorControllerAsset>();
                        curObj.animator.controller->name = curObj.name + "_Animator";
                    }
                    settings.panelAnimStateMachine = true;
                }
                if (compItem("VFX Particle Emitter (GPU Compute)")) {
                    curObj.vfx.enabled = true;
                    curObj.vfx.previewInEditor = true;
                    curObj.vfx.burstRequested = true;
                }
                if (compItem("Humanoid / Lifeform Skeleton")) {
                    /* [OLD CODE - Fix-45 built generic procedural rig without checking native mesh bones or volumetric auto-fit]
                    curObj.skeleton.enabled = true;
                    curObj.skeleton.archetype = RigArchetype::Humanoid;
                    curObj.skeleton.heightMeters = std::clamp(curObj.aabbMax.z - curObj.aabbMin.z, 0.8f, 3.5f);
                    curObj.skeleton.showSkeletonInVP = true;
                    settings.showSkeletonOverlay = true;
                    Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                    pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                    */
                    // [FIX-51] Smart Direct Rigging from Hierarchy: extracts native FBX/glTF bones OR volumetric auto-fit to mesh!
                    int bCnt = Cogent::Animation::SkeletonSystem::AttachRigFromMesh(curObj, sceneMeshes);
                    settings.showSkeletonOverlay = true;
                    pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                    PushToast("Skeleton Rig Attached", curObj.name + " (" + std::to_string(bCnt) + " bones fitted)", 0);
                }
                if (compItem("SpringBone Hair / Cloth Wind")) {
                    curObj.springBone.enabled = true;
                    curObj.wind.enabled = true;
                    curObj.wind.materialType = WindMaterialType::Cloth;
                }

                drawCat(Icons::Layers, "In-Game UI (HUD / Menu)");
                if (compItem("UI Canvas (Screen Space Overlay)")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::Canvas);
                }
                if (compItem("UI Text")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::Text);
                }
                if (compItem("UI Button (Interactive OnClick)")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::Button);
                }
                if (compItem("UI Shape / Panel")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::Shape);
                }
                if (compItem("UI Image")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::Image);
                }
                if (compItem("UI Progress Bar")) {
                    curObj.hasUIWidget = true;
                    curObj.uiWidget = Cogent::UIWidgetComponent::MakeDefault(Cogent::UIWidgetType::ProgressBar);
                }

                if (totalShownItems == 0) {
                    ImGui::Dummy(ImVec2(0.0f, 16.0f));
                    ImGui::TextColored(C::TextMuted, "  No components matching \"%s\"", compSearch);
                }
            }
            ImGui::EndChild();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    } else {
        ImGui::EndChild();
    }

    ImGui::End();
}
