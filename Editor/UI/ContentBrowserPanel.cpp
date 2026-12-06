#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

void EditorUI::RenderContentBrowser(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn) {
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 140.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Content Browser", &settings.panelContentBrowser, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float folderW = std::clamp(totalW * 0.18f, 128.0f, 178.0f);

    // Left Folder Sidebar (Reference Image #3 Bottom-Left)
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##CBFolders", ImVec2(folderW, ImGui::GetContentRegionAvail().y), true);
    {
        const char* folders[7] = { "All", "3D Meshes", "Materials", "Blueprints", "Scripts", "Audio", "Pure ML" };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 7; ++i) {
            bool active = (selectedContentFolder == i);
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 r1(r0.x + rw, r0.y + 26.0f);
            ImGui::PushID(i + 200);
            bool clk = ImGui::InvisibleButton("##FldRow", ImVec2(rw, 26.0f));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (active) {
                dl->AddRectFilled(r0, r1, C::ToU32(C::GoldSubtle), 3.0f);
                Theme::DrawGoldLeftBar(dl, r0, r1, 2.5f);
            } else if (hov) {
                dl->AddRectFilled(r0, r1, C::ToU32(C::SurfaceL2), 3.0f);
            }
            ImU32 col = active ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary);
            dl->AddText(ImVec2(r0.x + 8.0f,  r0.y + 5.0f), col, Icons::Folder);
            dl->AddText(ImVec2(r0.x + 28.0f, r0.y + 5.0f), col, folders[i]);
            if (clk) selectedContentFolder = i;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 8.0f);

    // Right Asset Browser Area
    ImGui::BeginChild("##CBAssetsPane", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        // Top Search + Import Toolbar
        float impW = 92.0f;
        ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - impW - 8.0f));
        ImGui::InputTextWithHint("##CBSearch", "\xEE\x9C\xA1  Search assets, scripts, .cml models...", contentSearchBuffer, sizeof(contentSearchBuffer));
        ImGui::SameLine(0.0f, 8.0f);
        if (Cogent::UI::OutlineButton("\xEE\x9C\x90 Import", ImVec2(impW, 24.0f), false)) {
            showAssetImporterModal = true;
        }
        ImGui::Separator();

        struct AssetTile {
            std::string name;
            std::string kind;
            int         folderIdx; // 1=Mesh, 2=Mat, 3=BP, 4=Script, 5=Audio, 6=ML
            int         spawnMeshId;
            const char* icon;
            ImVec4      accent;
        };

        std::vector<AssetTile> tiles = {
            { "Cube",            "Primitive",   1, MESH_CUBE,     Icons::Cube,    C::TextPrimary },
            { "Sphere",          "Primitive",   1, MESH_SPHERE,   Icons::Cube,    C::TextPrimary },
            { "Capsule",         "Primitive",   1, MESH_CAPSULE,  Icons::Cube,    C::TextPrimary },
            { "Plane",           "Primitive",   1, MESH_PLANE,    Icons::Layers,  C::TextPrimary },
            { "Cylinder",        "Primitive",   1, MESH_CYLINDER, Icons::Cube,    C::TextPrimary },
            { "Brushed Gold",    "PBR Mat",     2, -1,            Icons::Sparkle, C::GoldPrimary },
            { "Obsidian Chrome", "PBR Mat",     2, -1,            Icons::Sparkle, C::InfoCyan },
            { "PlayerController","Blueprint",   3, -1,            Icons::Code,    C::GoldHover },
        };

        // Dynamically scan real project directories (Scripts/, AudioAssets/, MLModels/)
        namespace fs = std::filesystem;
        std::error_code ec;
        auto scanFolder = [&](const char* dir, const char* kindLbl, int fIdx, const char* ic, ImVec4 acc) {
            if (!fs::exists(dir, ec)) return;
            for (const auto& e : fs::directory_iterator(dir, ec)) {
                if (!e.is_regular_file(ec)) continue;
                tiles.push_back({ e.path().filename().string(), kindLbl, fIdx, -1, ic, acc });
            }
        };
        scanFolder("Scripts",     "Luau Script", 4, Icons::Code,  C::InfoCyan);
        scanFolder("AudioAssets", "3D Audio",    5, Icons::Audio, C::Success);
        scanFolder("MLModels",    "CogentML",    6, Icons::Graph, C::GoldPrimary);

        std::string filterQ(contentSearchBuffer);
        for (char& ch : filterQ) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        ImGui::BeginChild("##CBGridScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        {
            const float availW = ImGui::GetContentRegionAvail().x;
            const float tileW = 104.0f;
            const float tileH = 92.0f;
            const float gap   = 8.0f;
            int cols = std::max(1, static_cast<int>((availW + gap) / (tileW + gap)));
            ImDrawList* dl = ImGui::GetWindowDrawList();

            int shown = 0;
            for (int i = 0; i < static_cast<int>(tiles.size()); ++i) {
                const auto& t = tiles[i];
                if (selectedContentFolder != 0 && t.folderIdx != selectedContentFolder) continue;
                if (!filterQ.empty()) {
                    std::string low = t.name;
                    for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (low.find(filterQ) == std::string::npos) continue;
                }

                if (shown % cols != 0) ImGui::SameLine(0.0f, gap);
                bool sel = (selectedContentAsset == i);
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImVec2 p1(p0.x + tileW, p0.y + tileH);

                ImGui::PushID(i + 400);
                bool clk = ImGui::InvisibleButton("##AssetTile", ImVec2(tileW, tileH));
                bool dbl = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();

                dl->AddRectFilled(p0, p1, C::ToU32(sel ? C::GoldSubtle : (hov ? C::SurfaceL2 : C::SurfaceL1)), 5.0f);
                dl->AddRect(p0, p1, C::ToU32(sel ? C::GoldPrimary : (hov ? C::GoldBorderSoft : C::BorderDefault)), 5.0f, 0, sel ? 1.4f : 1.0f);

                // Centered Vector Icon
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImVec2 isz = ImGui::CalcTextSize(t.icon);
                dl->AddText(ImVec2(p0.x + (tileW - isz.x) * 0.5f, p0.y + 14.0f), C::ToU32(t.accent), t.icon);
                if (Theme::GetFonts().heading) ImGui::PopFont();

                std::string shortNm = (t.name.size() > 13) ? (t.name.substr(0, 11) + "..") : t.name;
                dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 50.0f), C::ToU32(C::TextPrimary), shortNm.c_str());
                if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 70.0f), C::ToU32(C::TextMuted), t.kind.c_str());
                if (Theme::GetFonts().caption) ImGui::PopFont();

                if (clk) selectedContentAsset = i;
                if (dbl) {
                    if (t.spawnMeshId >= 0 && onSpawn) {
                        PushUndoState(gameObjects);
                        onSpawn(t.spawnMeshId);
                        sceneDirty = true;
                        PushToast("Spawned From Content Browser", t.name, 0);
                    } else if (t.folderIdx == 2 && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        auto& obj = gameObjects[selectedIndex];
                        if (t.name == "Brushed Gold") { obj.color = glm::vec4(0.83f, 0.69f, 0.22f, 1.0f); obj.metallic = 0.92f; obj.roughness = 0.24f; }
                        else { obj.color = glm::vec4(0.14f, 0.16f, 0.20f, 1.0f); obj.metallic = 0.95f; obj.roughness = 0.08f; obj.reflection.enabled = true; }
                        sceneDirty = true;
                        PushToast("Material Applied", t.name + " -> " + obj.name, 0);
                    } else if (t.folderIdx == 3) {
                        activeWorkspace = WorkspaceMode::BlueprintCode;
                        workspaceLayoutDirty = true;
                    } else if (t.folderIdx == 6) {
                        activeWorkspace = WorkspaceMode::AiMl;
                        workspaceLayoutDirty = true;
                    }
                }
                shown++;
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();
    ImGui::End();
}
