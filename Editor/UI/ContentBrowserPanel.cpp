#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#endif

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

namespace {

namespace fs = std::filesystem;

std::string MakeUniqueFilePath(const fs::path& dir, const std::string& baseName, const std::string& ext) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    fs::path candidate = dir / (baseName + ext);
    int idx = 1;
    while (fs::exists(candidate, ec) && idx < 9999) {
        candidate = dir / (baseName + " (" + std::to_string(idx) + ")" + ext);
        idx++;
    }
    return candidate.generic_string();
}

// [FIX-20] Clean numbered duplicate filename: "File (1).ext", "File (2).ext" without stacking "_Copy"
std::string MakeUniqueDuplicateFilePath(const fs::path& dir, const std::string& rawStem, const std::string& ext) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    std::string base = EditorUI::StripDuplicateNameSuffix(rawStem);
    for (int idx = 1; idx < 9999; ++idx) {
        fs::path candidate = dir / (base + " (" + std::to_string(idx) + ")" + ext);
        if (!fs::exists(candidate, ec)) return candidate.generic_string();
    }
    return (dir / (base + " (1)" + ext)).generic_string();
}

void OpenFolderInExplorer(const std::string& dirPath) {
#ifdef _WIN32
    std::error_code ec;
    fs::path p = fs::absolute(fs::path(dirPath), ec);
    if (!fs::exists(p, ec)) fs::create_directories(p, ec);
    if (fs::is_regular_file(p, ec)) p = p.parent_path();
    ShellExecuteA(nullptr, "open", p.string().c_str(), nullptr, nullptr, SW_SHOWDEFAULT);
#else
    (void)dirPath;
#endif
}

const char* DefaultDirForCategory(int folderIdx) {
    switch (folderIdx) {
        case 1: return "Assets";
        case 2: return "Materials";
        case 3: return "Blueprints";
        case 4: return "Scripts";
        case 5: return "AudioAssets";
        case 6: return "Animations";
        case 7: return "MLModels";
        default: return "Assets";
    }
}

bool CreateLuauScriptFile(const std::string& path, const std::string& scriptStem) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << "-- " << scriptStem << ".luau (COGENT Engine Luau Script)\n"
        << "local speed = 2.0\n\n"
        << "function OnStart(self)\n"
        << "    print(\"[" << scriptStem << "] Started on actor: \" .. tostring(self.name))\n"
        << "end\n\n"
        << "function OnUpdate(self, dt)\n"
        << "    -- Example: gentle idle rotation\n"
        << "    -- self:Rotate(0, 0, speed * dt)\n"
        << "end\n";
    return out.good();
}

bool CreateBlueprintFile(const std::string& path, const std::string& bpStem) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << "{\n"
        << "  \"name\": \"" << bpStem << "\",\n"
        << "  \"type\": \"CogentBlueprint\",\n"
        << "  \"nodes\": [\n"
        << "    { \"id\": 1, \"kind\": \"EventBeginPlay\", \"pos\": [120, 120] },\n"
        << "    { \"id\": 2, \"kind\": \"EventTick\",      \"pos\": [120, 260] }\n"
        << "  ],\n"
        << "  \"links\": []\n"
        << "}\n";
    return out.good();
}

bool CreateMaterialFile(const std::string& path, const std::string& matStem) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << "{\n"
        << "  \"name\": \"" << matStem << "\",\n"
        << "  \"color\": [0.83, 0.69, 0.22, 1.0],\n"
        << "  \"metallic\": 0.45,\n"
        << "  \"roughness\": 0.35,\n"
        << "  \"emissive\": 0.0\n"
        << "}\n";
    return out.good();
}

bool CreateAnimClipFile(const std::string& path, const std::string& clipStem) {
    std::ofstream out(path);
    if (!out.is_open()) return false;
    out << "{\n"
        << "  \"name\": \"" << clipStem << "\",\n"
        << "  \"duration\": 2.0,\n"
        << "  \"trimStart\": 0.0,\n"
        << "  \"trimEnd\": 2.0,\n"
        << "  \"loop\": true,\n"
        << "  \"tracks\": []\n"
        << "}\n";
    return out.good();
}

} // anonymous namespace

void EditorUI::RenderContentBrowser(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn) {
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 140.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Content Browser", &settings.panelContentBrowser, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    struct AssetTile {
        std::string name;
        std::string kind;
        std::string diskPath; // empty for built-in primitives/presets
        int         folderIdx; // 1=Mesh, 2=Mat, 3=BP, 4=Script, 5=Audio, 6=Anim, 7=ML
        int         spawnMeshId;
        bool        isFolder = false;
        const char* icon;
        ImVec4      accent;
    };

    // [FIX-05] Cached disk scan (Zero per-frame filesystem I/O! Refreshes on action or every 2.0s)
    static std::vector<AssetTile> cachedTiles;
    static double lastScanTime = -10.0;
    static bool forceRescan = true;

    // Modal state for Rename / Delete / New Folder
    static bool openNewFolderPopup = false;
    static bool openRenamePopup    = false;
    static bool openDeletePopup    = false;
    static char newFolderBuf[128]  = "NewFolder";
    static char renameBuf[128]     = "";
    static std::string contextTargetPath;
    static std::string contextTargetName;

    auto rebuildAssetCache = [&]() {
        cachedTiles.clear();
        cachedTiles.push_back({ "Cube",            "Primitive", "", 1, MESH_CUBE,     false, Icons::Cube,    C::TextPrimary });
        cachedTiles.push_back({ "Sphere",          "Primitive", "", 1, MESH_SPHERE,   false, Icons::Cube,    C::TextPrimary });
        cachedTiles.push_back({ "Capsule",         "Primitive", "", 1, MESH_CAPSULE,  false, Icons::Cube,    C::TextPrimary });
        cachedTiles.push_back({ "Plane",           "Primitive", "", 1, MESH_PLANE,    false, Icons::Layers,  C::TextPrimary });
        cachedTiles.push_back({ "Cylinder",        "Primitive", "", 1, MESH_CYLINDER, false, Icons::Cube,    C::TextPrimary });
        cachedTiles.push_back({ "Brushed Gold",    "PBR Mat",   "", 2, -1,            false, Icons::Sparkle, C::GoldPrimary });
        cachedTiles.push_back({ "Obsidian Chrome", "PBR Mat",   "", 2, -1,            false, Icons::Sparkle, C::InfoCyan });
        cachedTiles.push_back({ "PlayerController","Blueprint", "", 3, -1,            false, Icons::Code,    C::GoldHover });

        std::error_code ec;
        auto scanDir = [&](const char* dir, const char* kindLbl, int fIdx, const char* ic, ImVec4 acc) {
            if (!fs::exists(dir, ec)) return;
            for (const auto& e : fs::directory_iterator(dir, ec)) {
                if (ec) break;
                if (e.is_directory(ec)) {
                    cachedTiles.push_back({ e.path().filename().string(), "Folder", e.path().generic_string(), fIdx, -1, true, Icons::Folder, C::GoldHover });
                    continue;
                }
                if (!e.is_regular_file(ec)) continue;
                std::string fn = e.path().filename().string();
                std::string ext = Cogent::Platform::ToLowerExt(e.path());
                const char* resolvedKind = kindLbl;
                int resolvedIdx = fIdx;
                const char* resolvedIcon = ic;
                ImVec4 resolvedCol = acc;
                if (ext == ".luau") { resolvedKind = "Luau Script"; resolvedIdx = 4; resolvedIcon = Icons::Code;    resolvedCol = C::InfoCyan; }
                else if (ext == ".bp") { resolvedKind = "Blueprint"; resolvedIdx = 3; resolvedIcon = Icons::Code;   resolvedCol = C::GoldHover; }
                else if (ext == ".cmat") { resolvedKind = "PBR Mat"; resolvedIdx = 2; resolvedIcon = Icons::Sparkle; resolvedCol = C::GoldPrimary; }
                else if (ext == ".canim") { resolvedKind = "Anim Clip"; resolvedIdx = 6; resolvedIcon = Icons::Play; resolvedCol = C::Warning; }
                else if (Cogent::Platform::IsAudioExtension(e.path())) { resolvedKind = "3D Audio"; resolvedIdx = 5; resolvedIcon = Icons::Audio; resolvedCol = C::Success; }
                else if (Cogent::Platform::Is3DModelExtension(e.path())) { resolvedKind = "3D Mesh"; resolvedIdx = 1; resolvedIcon = Icons::Cube; resolvedCol = C::GoldHover; }
                else if (Cogent::Platform::IsTextureExtension(e.path())) { resolvedKind = "Texture"; resolvedIdx = 2; resolvedIcon = Icons::Layers; resolvedCol = C::InfoCyan; }
                else if (ext == ".cml") { resolvedKind = "CogentML"; resolvedIdx = 7; resolvedIcon = Icons::Graph;  resolvedCol = C::GoldPrimary; }
                cachedTiles.push_back({ fn, resolvedKind, e.path().generic_string(), resolvedIdx, -1, false, resolvedIcon, resolvedCol });
            }
        };

        scanDir("Assets",      "Asset",       1, Icons::Cube,    C::TextPrimary);
        scanDir("Materials",   "PBR Mat",     2, Icons::Sparkle, C::GoldPrimary);
        scanDir("Blueprints",  "Blueprint",   3, Icons::Code,    C::GoldHover);
        scanDir("Scripts",     "Luau Script", 4, Icons::Code,    C::InfoCyan);
        scanDir("AudioAssets", "3D Audio",    5, Icons::Audio,   C::Success);
        scanDir("Animations",  "Anim Clip",   6, Icons::Play,    C::Warning);
        scanDir("MLModels",    "CogentML",    7, Icons::Graph,   C::GoldPrimary);

        lastScanTime = ImGui::GetTime();
        forceRescan = false;
    };

    if (forceRescan || (ImGui::GetTime() - lastScanTime) > 2.0) {
        rebuildAssetCache();
    }

    // Shared Create Menu helper (used by both Right-Click Context Menu & "+ Create" toolbar button!)
    auto renderCreateSubmenu = [&]() {
        if (ImGui::MenuItem("Luau Script (.luau)")) {
            std::string p = MakeUniqueFilePath("Scripts", "NewScript", ".luau");
            std::string stem = fs::path(p).stem().string();
            if (CreateLuauScriptFile(p, stem)) {
                scriptEditor.OpenFile(p);
                settings.panelScriptEditor = true;
                ImGui::SetWindowFocus("Script Editor (.luau)");
                forceRescan = true;
                PushToast("Created Luau Script", p, 0);
            }
        }
        if (ImGui::MenuItem("Visual Blueprint (.bp)")) {
            std::string p = MakeUniqueFilePath("Blueprints", "NewBlueprint", ".bp");
            std::string stem = fs::path(p).stem().string();
            if (CreateBlueprintFile(p, stem)) {
                settings.panelBlueprint = true;
                ImGui::SetWindowFocus("PlayerController.bp");
                forceRescan = true;
                PushToast("Created Blueprint", p, 0);
            }
        }
        if (ImGui::MenuItem("Animation Clip (.canim)")) {
            std::string p = MakeUniqueFilePath("Animations", "NewAnimClip", ".canim");
            std::string stem = fs::path(p).stem().string();
            if (CreateAnimClipFile(p, stem)) {
                // [OLD CODE] settings.panelAnimation = true;
                settings.panelCharacterStudio = true;
                characterStudioShowTimeline = true;
                forceRescan = true;
                PushToast("Created Animation Clip", p, 0);
            }
        }
        if (ImGui::MenuItem("PBR Material (.cmat)")) {
            std::string p = MakeUniqueFilePath("Materials", "NewMaterial", ".cmat");
            std::string stem = fs::path(p).stem().string();
            if (CreateMaterialFile(p, stem)) {
                forceRescan = true;
                PushToast("Created PBR Material", p, 0);
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem("New Folder...")) {
            std::snprintf(newFolderBuf, sizeof(newFolderBuf), "NewFolder");
            openNewFolderPopup = true;
        }
    };

    auto openOrActivateTile = [&](const AssetTile& t) {
        if (t.isFolder && !t.diskPath.empty()) {
            OpenFolderInExplorer(t.diskPath);
            return;
        }
        if (t.spawnMeshId >= 0 && onSpawn) {
            PushUndoState(gameObjects);
            onSpawn(t.spawnMeshId);
            sceneDirty = true;
            PushToast("Spawned From Content Browser", t.name, 0);
        } else if (!t.diskPath.empty() && Cogent::Platform::Is3DModelExtension(t.diskPath)) {
            pendingImportPaths.push_back(t.diskPath);
            PushToast("Spawning 3D Asset", t.name, 0);
        } else if (!t.diskPath.empty() && Cogent::Platform::ToLowerExt(t.diskPath) == ".luau") {
            scriptEditor.OpenFile(t.diskPath);
            settings.panelScriptEditor = true;
            ImGui::SetWindowFocus("Script Editor (.luau)");
        } else if (t.folderIdx == 2 && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            auto& obj = gameObjects[selectedIndex];
            if (t.name == "Brushed Gold") {
                obj.color = glm::vec4(0.83f, 0.69f, 0.22f, 1.0f); obj.metallic = 0.92f; obj.roughness = 0.24f;
            } else if (t.name == "Obsidian Chrome") {
                obj.color = glm::vec4(0.14f, 0.16f, 0.20f, 1.0f); obj.metallic = 0.95f; obj.roughness = 0.08f; obj.reflection.enabled = true;
            } else if (!t.diskPath.empty() && Cogent::Platform::IsTextureExtension(t.diskPath)) {
                pendingImportPaths.push_back(t.diskPath);
            } else {
                obj.color = glm::vec4(0.83f, 0.69f, 0.22f, 1.0f); obj.metallic = 0.45f; obj.roughness = 0.35f;
            }
            sceneDirty = true;
            PushToast("Material Applied", t.name + " -> " + obj.name, 0);
        } else if (t.folderIdx == 3) {
            settings.panelBlueprint = true;
            ImGui::SetWindowFocus("PlayerController.bp");
        } else if (t.folderIdx == 6) {
            // [OLD CODE] settings.panelAnimation = true;
            // [OLD CODE] ImGui::SetWindowFocus("Animation Timeline");
            settings.panelCharacterStudio = true;
            characterStudioShowTimeline = true;
            ImGui::SetWindowFocus("Character & Animation Studio");
        } else if (t.folderIdx == 7) {
            settings.panelNAI = true;
            ImGui::SetWindowFocus("NAI Pure ML & Behavior Tree Studio");
        }
    };

    auto assignTileToSelected = [&](const AssetTile& t) {
        if (selectedIndex < 0 || selectedIndex >= static_cast<int>(gameObjects.size())) {
            PushToast("No Actor Selected", "Select an object in Hierarchy or Viewport first", 2);
            return;
        }
        auto& obj = gameObjects[selectedIndex];
        std::string ext = t.diskPath.empty() ? "" : Cogent::Platform::ToLowerExt(t.diskPath);
        if (ext == ".luau") {
            obj.scriptPath = t.diskPath;
            sceneDirty = true;
            PushToast("Script Assigned", t.name + " -> " + obj.name, 0);
        } else if (ext == ".bp" || t.folderIdx == 3) {
            obj.blueprintPath = t.diskPath.empty() ? "<ACTIVE>" : t.diskPath;
            sceneDirty = true;
            PushToast("Blueprint Assigned", t.name + " -> " + obj.name, 0);
        } else if (!t.diskPath.empty() && Cogent::Platform::IsAudioExtension(t.diskPath)) {
            obj.audio.enabled = true;
            obj.audio.clipPath = t.diskPath;
            sceneDirty = true;
            PushToast("Audio Assigned", t.name + " -> " + obj.name, 0);
        } else if (t.folderIdx == 2) {
            openOrActivateTile(t);
        } else {
            PushToast("Cannot Assign", "This asset type is spawned rather than attached", 1);
        }
    };

    const float totalW = ImGui::GetContentRegionAvail().x;
    const float folderW = std::clamp(totalW * 0.18f, 128.0f, 178.0f);

    // Left Folder Sidebar
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##CBFolders", ImVec2(folderW, ImGui::GetContentRegionAvail().y), true);
    {
        const char* folders[8] = { "All", "3D Meshes", "Materials", "Blueprints", "Scripts", "Audio", "Animations", "Pure ML" };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 8; ++i) {
            bool active = (selectedContentFolder == i);
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 r1(r0.x + rw, r0.y + 25.0f);
            ImGui::PushID(i + 200);
            bool clk = ImGui::InvisibleButton("##FldRow", ImVec2(rw, 25.0f));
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
        // Top Search + "+ Create" + "Import" + "Refresh" Toolbar
        const float createW  = 86.0f;
        const float impW     = 84.0f;
        const float refreshW = 30.0f;
        ImGui::SetNextItemWidth(std::max(100.0f, ImGui::GetContentRegionAvail().x - createW - impW - refreshW - 20.0f));
        ImGui::InputTextWithHint("##CBSearch", "\xEE\x9C\xA1  Search assets, scripts, materials... (Right-click grid to Create)", contentSearchBuffer, sizeof(contentSearchBuffer));
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::OutlineButton("+ Create", ImVec2(createW, 24.0f), true)) {
            ImGui::OpenPopup("##CBToolbarCreatePop");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::OutlineButton("\xEE\x9C\x90 Import", ImVec2(impW, 24.0f), false)) {
            showAssetImporterModal = true;
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::SecondaryButton(Icons::Refresh, ImVec2(refreshW, 24.0f))) {
            forceRescan = true;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Refresh Assets From Disk");

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        if (ImGui::BeginPopup("##CBToolbarCreatePop")) {
            ImGui::TextColored(C::GoldPrimary, "%s  CREATE ASSET", Icons::Plus);
            ImGui::Separator();
            renderCreateSubmenu();
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

        ImGui::Separator();

        std::string filterQ(contentSearchBuffer);
        for (char& ch : filterQ) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        ImGui::BeginChild("##CBGridScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        {
            // [FIX-05] Right-Click Context Menu on Empty Content Browser Area (Unity-style!)
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
            if (ImGui::BeginPopupContextWindow("##CBEmptyContextMenu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems)) {
                ImGui::TextColored(C::GoldPrimary, "%s  CONTENT BROWSER", Icons::FolderOpen);
                ImGui::Separator();
                if (ImGui::BeginMenu("Create")) {
                    renderCreateSubmenu();
                    ImGui::EndMenu();
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Import File(s)...")) {
                    auto picked = Cogent::Platform::PickFilesNative(L"Import Asset File(s)", true, false);
                    for (const auto& f : picked) pendingImportPaths.push_back(f);
                    if (!picked.empty()) {
                        PushToast("Importing Files", std::to_string(picked.size()) + " file(s) queued", 0);
                        forceRescan = true;
                    }
                }
                if (ImGui::MenuItem("Import Folder...")) {
                    std::string folder = Cogent::Platform::PickFolderNative(L"Import Asset Folder");
                    if (!folder.empty()) {
                        pendingImportPaths.push_back(folder);
                        PushToast("Importing Folder", fs::path(folder).filename().string(), 0);
                        forceRescan = true;
                    }
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Show in Explorer")) {
                    OpenFolderInExplorer(DefaultDirForCategory(selectedContentFolder));
                }
                if (ImGui::MenuItem("Refresh")) {
                    forceRescan = true;
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);

            const float availW = ImGui::GetContentRegionAvail().x;
            const float tileW = 104.0f;
            const float tileH = 92.0f;
            const float gap   = 8.0f;
            int cols = std::max(1, static_cast<int>((availW + gap) / (tileW + gap)));
            ImDrawList* dl = ImGui::GetWindowDrawList();

            int shown = 0;
            for (int i = 0; i < static_cast<int>(cachedTiles.size()); ++i) {
                const auto& t = cachedTiles[i];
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

                // [FIX-05] Per-Item Right-Click Context Menu
                ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
                ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
                if (ImGui::BeginPopupContextItem("##AssetItemCtx")) {
                    selectedContentAsset = i;
                    ImGui::TextColored(C::GoldHover, "%s", t.name.c_str());
                    ImGui::Separator();
                    if (ImGui::MenuItem(t.spawnMeshId >= 0 ? "Spawn in Scene" : "Open / Edit")) {
                        openOrActivateTile(t);
                    }
                    bool canAssign = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && t.spawnMeshId < 0 && !t.isFolder);
                    if (ImGui::MenuItem("Assign to Selected Actor", nullptr, false, canAssign)) {
                        assignTileToSelected(t);
                    }
                    if (!t.diskPath.empty()) {
                        ImGui::Separator();
                        if (ImGui::MenuItem("Rename...")) {
                            contextTargetPath = t.diskPath;
                            contextTargetName = t.name;
                            std::snprintf(renameBuf, sizeof(renameBuf), "%s", t.name.c_str());
                            openRenamePopup = true;
                        }
                        if (!t.isFolder && ImGui::MenuItem("Duplicate")) {
                            std::error_code ec;
                            fs::path src(t.diskPath);
                            // [OLD CODE] std::string dst = MakeUniqueFilePath(src.parent_path(), src.stem().string() + "_Copy", src.extension().string());
                            std::string dst = MakeUniqueDuplicateFilePath(src.parent_path(), src.stem().string(), src.extension().string());
                            if (fs::copy_file(src, dst, ec)) {
                                forceRescan = true;
                                PushToast("Duplicated Asset", fs::path(dst).filename().string(), 0);
                            }
                        }
                        if (ImGui::MenuItem("Show in Explorer")) {
                            OpenFolderInExplorer(t.diskPath);
                        }
                        ImGui::Separator();
                        ImGui::PushStyleColor(ImGuiCol_Text, C::Danger);
                        if (ImGui::MenuItem("Delete...")) {
                            contextTargetPath = t.diskPath;
                            contextTargetName = t.name;
                            openDeletePopup = true;
                        }
                        ImGui::PopStyleColor();
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopStyleColor(2);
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

                if (hov && !t.diskPath.empty()) {
                    ImGui::SetTooltip("%s\nRight-click for options", t.diskPath.c_str());
                }

                if (clk) selectedContentAsset = i;
                if (dbl) openOrActivateTile(t);
                shown++;
            }

            if (shown == 0) {
                ImGui::SetCursorPos(ImVec2(14.0f, 20.0f));
                ImGui::TextColored(C::TextMuted, "No matching assets. Right-click anywhere here to Create a Script, Blueprint, Material, or Folder.");
            }
        }
        ImGui::EndChild();
    }
    ImGui::EndChild();

    // [FIX-05] Inline Popups for New Folder / Rename / Delete
    if (openNewFolderPopup) { ImGui::OpenPopup("##CBNewFolderModal"); openNewFolderPopup = false; }
    if (openRenamePopup)    { ImGui::OpenPopup("##CBRenameModal");    openRenamePopup = false; }
    if (openDeletePopup)    { ImGui::OpenPopup("##CBDeleteModal");    openDeletePopup = false; }

    ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);

    if (ImGui::BeginPopupModal("##CBNewFolderModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(C::GoldPrimary, "Create New Folder");
        ImGui::TextColored(C::TextMuted, "Target: %s/", DefaultDirForCategory(selectedContentFolder));
        ImGui::SetNextItemWidth(240.0f);
        ImGui::InputText("##NewFldName", newFolderBuf, sizeof(newFolderBuf));
        if (Cogent::UI::SecondaryButton("Cancel", ImVec2(90.0f, 26.0f))) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (Cogent::UI::PrimaryButton("Create", ImVec2(110.0f, 26.0f)) && newFolderBuf[0] != '\0') {
            std::error_code ec;
            fs::path dir = fs::path(DefaultDirForCategory(selectedContentFolder)) / newFolderBuf;
            fs::create_directories(dir, ec);
            if (!ec) {
                forceRescan = true;
                PushToast("Folder Created", dir.generic_string(), 0);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopupModal("##CBRenameModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(C::GoldPrimary, "Rename Asset");
        ImGui::SetNextItemWidth(260.0f);
        ImGui::InputText("##RenAssetName", renameBuf, sizeof(renameBuf));
        if (Cogent::UI::SecondaryButton("Cancel", ImVec2(90.0f, 26.0f))) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (Cogent::UI::PrimaryButton("Rename", ImVec2(110.0f, 26.0f)) && renameBuf[0] != '\0' && !contextTargetPath.empty()) {
            std::error_code ec;
            fs::path oldP(contextTargetPath);
            fs::path newP = oldP.parent_path() / renameBuf;
            fs::rename(oldP, newP, ec);
            if (!ec) {
                std::string oldStr = oldP.generic_string();
                std::string newStr = newP.generic_string();
                for (auto& g : gameObjects) {
                    if (g.scriptPath == oldStr) g.scriptPath = newStr;
                    if (g.blueprintPath == oldStr) g.blueprintPath = newStr;
                    if (g.audio.clipPath == oldStr) g.audio.clipPath = newStr;
                }
                forceRescan = true;
                PushToast("Asset Renamed", newP.filename().string(), 0);
            } else {
                PushToast("Rename Failed", ec.message(), 2);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    if (ImGui::BeginPopupModal("##CBDeleteModal", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(C::Danger, "Delete Asset Permanently?");
        ImGui::TextWrapped("Remove '%s' from disk?", contextTargetName.c_str());
        if (Cogent::UI::SecondaryButton("Cancel", ImVec2(90.0f, 26.0f))) ImGui::CloseCurrentPopup();
        ImGui::SameLine();
        if (Cogent::UI::DangerButton("Delete", ImVec2(110.0f, 26.0f)) && !contextTargetPath.empty()) {
            std::error_code ec;
            fs::remove_all(fs::path(contextTargetPath), ec);
            if (!ec) {
                forceRescan = true;
                PushToast("Asset Deleted", contextTargetName, 0);
            } else {
                PushToast("Delete Failed", ec.message(), 2);
            }
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::PopStyleColor(2);
    ImGui::End();
}
