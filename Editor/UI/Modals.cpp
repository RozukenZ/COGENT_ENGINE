#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/RuntimePaths.hpp"
#include "../../Core/Logger.hpp"
#include "../../Core/Logger.hpp"
#include "../../Core/Version.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include "../../Scene/SceneSerializer.hpp"
#include "../../Tools/DeltaPatcher.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

// ============================================================================
// MODAL #1: CREATE NEW PROJECT (Reference Image #2 — Centered 3-Column Modal)
// ============================================================================
void EditorUI::RenderNewProjectModal(AppState& currentState, ProjectMode& projectMode, bool& showCursor) {
    if (!Cogent::UI::ModalBegin("##NewProjModalV2", "Create New Project", &showNewProjectModal, 820.0f, 470.0f)) {
        return;
    }

    const float footerH = 48.0f;
    float bodyH = std::max(180.0f, ImGui::GetContentRegionAvail().y - footerH);
    float totalW = ImGui::GetContentRegionAvail().x;
    float col1W = std::clamp(totalW * 0.21f, 130.0f, 175.0f);
    float col3W = std::clamp(totalW * 0.33f, 210.0f, 265.0f);
    float col2W = std::max(160.0f, totalW - col1W - col3W - 20.0f);

    // Column 1: Category Sidebar
    ImGui::BeginChild("##NPCat", ImVec2(col1W, bodyH), false);
    {
        struct Cat { const char* icon; const char* name; };
        const Cat cats[] = {
            { Icons::Cube,   "3D Games" },
            { Icons::Layers, "2D Games" },
            { Icons::Globe,  "Open World" },
            { Icons::Code,   "Blueprint Starter" }
        };
        ImDrawList* dl = ImGui::GetWindowDrawList();
        for (int i = 0; i < 4; ++i) {
            bool active = (newProjectCategory == i);
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            ImVec2 r1(r0.x + ImGui::GetContentRegionAvail().x, r0.y + 34.0f);
            ImGui::PushID(i + 20);
            bool clk = ImGui::InvisibleButton("##CatBtn", ImVec2(r1.x - r0.x, 34.0f));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (active) {
                dl->AddRectFilled(r0, r1, C::ToU32(C::GoldSubtle), 4.0f);
                Theme::DrawGoldLeftBar(dl, r0, r1, 2.5f);
            } else if (hov) {
                dl->AddRectFilled(r0, r1, C::ToU32(C::SurfaceL2), 4.0f);
            }
            ImU32 tc = active ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary);
            dl->AddText(ImVec2(r0.x + 12.0f, r0.y + 9.0f), tc, cats[i].icon);
            dl->AddText(ImVec2(r0.x + 34.0f, r0.y + 9.0f), tc, cats[i].name);
            if (clk) newProjectCategory = i;
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    // Column 2: 2x2 Template Cards with Wireframe Motifs & Gold Selected Border
    ImGui::BeginChild("##NPTplGrid", ImVec2(col2W, bodyH), false);
    {
        struct Tpl { const char* title; const char* sub; const char* icon; };
        const Tpl tpls[4] = {
            { "First Person",  "FPS camera & physics arena", Icons::Camera },
            { "Third Person",  "Humanoid rig & locomotion",  Icons::Person },
            { "Isometric RPG", "Top-down AI & NavGrid map",  Icons::Globe },
            { "Blank Scene",   "Empty grid PBR studio",      Icons::Magnet }
        };
        float gap = 10.0f;
        float cw = (ImGui::GetContentRegionAvail().x - gap) * 0.5f;
        float ch = std::max(120.0f, (bodyH - gap) * 0.5f);
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (int i = 0; i < 4; ++i) {
            if (i % 2 == 1) ImGui::SameLine(0.0f, gap);
            bool sel = (newProjectTemplate == i);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImVec2 p1(p0.x + cw, p0.y + ch);
            ImGui::PushID(i + 50);
            bool clk = ImGui::InvisibleButton("##TplCard", ImVec2(cw, ch));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            dl->AddRectFilled(p0, p1, C::ToU32(sel ? C::Hex(0x232018, 1.0f) : (hov ? C::SurfaceL2 : C::SurfaceL1)), 6.0f);
            dl->AddRect(p0, p1, C::ToU32(sel ? C::GoldPrimary : (hov ? C::GoldBorderSoft : C::BorderDefault)), 6.0f, 0, sel ? 1.5f : 1.0f);

            // Centered emblem glyph
            if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
            ImVec2 isz = ImGui::CalcTextSize(tpls[i].icon);
            dl->AddText(ImVec2(p0.x + (cw - isz.x) * 0.5f, p0.y + 22.0f),
                        C::ToU32(sel ? C::GoldPrimary : C::TextSecondary), tpls[i].icon);
            if (Theme::GetFonts().heading) ImGui::PopFont();

            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            dl->AddText(ImVec2(p0.x + 12.0f, p0.y + ch - 46.0f), C::ToU32(C::TextPrimary), tpls[i].title);
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            dl->AddText(ImVec2(p0.x + 12.0f, p0.y + ch - 26.0f), C::ToU32(C::TextMuted), tpls[i].sub);

            if (clk) newProjectTemplate = i;
        }
    }
    ImGui::EndChild();

    ImGui::SameLine(0.0f, 10.0f);

    // Column 3: Configuration Form (Responsive Inputs)
    namespace fs = std::filesystem;
    if (selectedPath.empty() || selectedPath == ".") {
        selectedPath = "./Projects";
    }

    auto trimCopy = [](const std::string& s) -> std::string {
        size_t a = 0;
        while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
        size_t b = s.size();
        while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
        return s.substr(a, b - a);
    };
    auto lowerCopy = [](std::string s) -> std::string {
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    };

    const std::string trimmedName = trimCopy(std::string(projectNameBuffer));
    const std::string lowerName   = lowerCopy(trimmedName);
    const std::string trimmedBase = trimCopy(selectedPath);
    const fs::path baseDirPath    = trimmedBase.empty() ? fs::path("./Projects") : fs::path(trimmedBase);
    const fs::path targetDirPath  = trimmedName.empty() ? baseDirPath : (baseDirPath / trimmedName);

    // [FIX-21] Real-Time Unity/Unreal Standard Project Name & Disk Path Validator
    std::string validationError;
    if (trimmedName.empty()) {
        validationError = "Project name cannot be empty.";
    } else {
        const char* illegalChars = "|/\\:*?\"<>";
        for (char ch : trimmedName) {
            if (static_cast<unsigned char>(ch) < 32 || std::strchr(illegalChars, ch) != nullptr) {
                validationError = "Invalid character in name (cannot use | \\ / : * ? \" < >).";
                break;
            }
        }
        if (validationError.empty() && (trimmedName.back() == '.' || trimmedName.front() == '.')) {
            validationError = "Project name cannot start or end with a dot (.).";
        }
        if (validationError.empty()) {
            static const char* kReserved[] = {
                "con", "prn", "aux", "nul",
                "com1", "com2", "com3", "com4", "com5", "com6", "com7", "com8", "com9",
                "lpt1", "lpt2", "lpt3", "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"
            };
            for (const char* r : kReserved) {
                if (lowerName == r) {
                    validationError = "Project name uses a reserved system name.";
                    break;
                }
            }
        }
        if (validationError.empty()) {
            for (const auto& existing : userProjects) {
                if (lowerCopy(trimCopy(existing.name)) == lowerName) {
                    validationError = "Project \"" + trimmedName + "\" already exists. Choose a unique name.";
                    break;
                }
            }
        }
        if (validationError.empty()) {
            std::error_code ec;
            if (fs::exists(targetDirPath, ec)) {
                validationError = "Folder already exists on disk: " + targetDirPath.generic_string();
            } else {
                const std::string normTarget = lowerCopy(targetDirPath.lexically_normal().generic_string());
                for (const auto& existing : userProjects) {
                    const std::string normExisting = lowerCopy(fs::path(existing.path).lexically_normal().generic_string());
                    if (!normExisting.empty() && normExisting == normTarget) {
                        validationError = "Target project path is already registered.";
                        break;
                    }
                }
            }
        }
    }
    const bool hasValidationError = !validationError.empty();

    ImGui::BeginChild("##NPForm", ImVec2(col3W, bodyH), false);
    {
        ImGui::TextColored(C::TextSecondary, "Project Name");
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (hasValidationError) ImGui::PushStyleColor(ImGuiCol_Border, C::Danger);
        ImGui::InputText("##NPName", projectNameBuffer, sizeof(projectNameBuffer));
        if (hasValidationError) ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        ImGui::TextColored(C::TextSecondary, "Location Folder");
        float browseW = 68.0f;
        ImGui::SetNextItemWidth(std::max(60.0f, ImGui::GetContentRegionAvail().x - browseW - 6.0f));
        static char pathBuf[256] = "";
        snprintf(pathBuf, sizeof(pathBuf), "%s", selectedPath.c_str());
        if (ImGui::InputText("##NPPath", pathBuf, sizeof(pathBuf))) {
            selectedPath = pathBuf;
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::SecondaryButton("Browse", ImVec2(browseW, 26.0f))) {
#ifdef _WIN32
            std::string picked = Cogent::Platform::PickFolderNative(L"Select Project Root Location");
            if (!picked.empty()) selectedPath = picked;
#else
            openFolderPopup = true;
#endif
        }
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::PushTextWrapPos(0.0f);
        if (hasValidationError) {
            ImGui::TextColored(C::Danger, "! %s", validationError.c_str());
        } else {
            ImGui::TextColored(C::TextMuted, "Path: %s", targetDirPath.generic_string().c_str());
        }
        ImGui::PopTextWrapPos();
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        ImGui::TextColored(C::TextSecondary, "Renderer Backend");
        const char* renderOpts[] = { "Deferred PBR - Vulkan 1.3", "Universal RT - Low-Spec" };
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::Combo("##NPRend", &newProjectRenderer, renderOpts, 2);
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        ImGui::TextColored(C::TextSecondary, "Physics & Target");
        const char* physOpts[] = { "Jolt Physics — Windows x64", "Jolt Physics — Linux x64", "Jolt Physics — Android" };
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::Combo("##NPPhys", &newProjectPhysics, physOpts, 3);
    }
    ImGui::EndChild();

    // Sticky Footer
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    float fBtnW = 240.0f;
    ImGui::SetCursorPosX(std::max(12.0f, ImGui::GetWindowContentRegionMax().x - fBtnW));
    ImGui::BeginDisabled(hasValidationError);
    if (Cogent::UI::PrimaryButton("Create Project", ImVec2(138.0f, 30.0f)) && !hasValidationError) {
        /* [OLD CODE - allowed duplicate names and never created project directories on disk]
        std::string pname = (projectNameBuffer[0] != '\0') ? std::string(projectNameBuffer) : "UntitledProject";
        userProjects.insert(userProjects.begin(), {
            pname, selectedPath + "/" + pname,
            (newProjectCategory == 1) ? "2D Game" : "3D Vulkan PBR",
            "Just now", newProjectCategory == 1, false, newProjectTemplate % 3, newProjectTemplate
        });
        */
        std::error_code ec;
        bool dirCreated = fs::create_directories(targetDirPath, ec) || fs::exists(targetDirPath, ec);
        if (!dirCreated || ec) {
            PushToast("Project Creation Failed", "Could not create folder: " + targetDirPath.generic_string(), 2);
        } else {
            // Create standard COGENT project directory tree on disk
            const char* subDirs[] = { "Scenes", "Assets", "Scripts", "Blueprints", "AudioAssets", "Animations" };
            for (const char* sd : subDirs) {
                std::error_code subEc;
                fs::create_directories(targetDirPath / sd, subEc);
            }
            // Write project.cogent manifest
            std::ofstream manifest(targetDirPath / "project.cogent");
            if (manifest.is_open()) {
                manifest << "{\n"
                         << "  \"name\": \"" << trimmedName << "\",\n"
                         << "  \"engineVersion\": \"" << COGENT_VERSION_TAG << "\",\n"
                         << "  \"mode\": \"" << ((newProjectCategory == 1) ? "2D" : "3D") << "\",\n"
                         << "  \"templateId\": " << newProjectTemplate << ",\n"
                         << "  \"renderer\": " << newProjectRenderer << ",\n"
                         << "  \"targetPlatform\": " << newProjectPhysics << "\n"
                         << "}\n";
            }

            const std::string projPathStr = targetDirPath.generic_string();
            userProjects.insert(userProjects.begin(), {
                trimmedName, projPathStr,
                (newProjectCategory == 1) ? "2D Game" : "3D Vulkan PBR",
                "Just now", newProjectCategory == 1, false, newProjectTemplate % 3, newProjectTemplate
            });
            SaveProjectsList();
            sceneFilePath = (targetDirPath / "Scenes" / "Main.cogent").generic_string();
            projectMode = (newProjectCategory == 1) ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
            settings.pendingTemplateLoad = newProjectTemplate;
            showNewProjectModal = false;
            currentState = AppState::EDITOR;
            showCursor = true;
            PushToast("Project Created", trimmedName + " -> " + projPathStr, 0);
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(86.0f, 30.0f))) {
        showNewProjectModal = false;
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #2: COMMAND PALETTE (Ctrl+K) — Reference Image #8 Floating Overlay
// ============================================================================
void EditorUI::RenderCommandPaletteOverlay(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn) {
    (void)gameObjects; (void)selectedIndex; (void)onSpawn;
    if (!showCommandPalette) return;

    if (!Cogent::UI::ModalBegin("##CommandPaletteV2", "Command Palette   (Ctrl+K)", &showCommandPalette, 560.0f, 380.0f)) {
        return;
    }

    static char cmdSearch[128] = "";
    if (ImGui::IsWindowAppearing()) {
        cmdSearch[0] = '\0';
        ImGui::SetKeyboardFocusHere();
    }
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::InputTextWithHint("##CmdSearchIn", "\xEE\x9C\xA1  Search engine actions, workspaces, or tools...", cmdSearch, sizeof(cmdSearch));
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    auto results = Cogent::Editor::UI::UIContext::Get().GetCommandPalette().Search(std::string(cmdSearch));
    static int selIdx = 0;
    if (selIdx >= static_cast<int>(results.size())) selIdx = 0;

    ImGui::BeginChild("##CmdResults", ImVec2(0.0f, std::max(180.0f, ImGui::GetWindowHeight() - 118.0f)), false);
    ImDrawList* dl = ImGui::GetWindowDrawList();
    for (int r = 0; r < static_cast<int>(results.size()); ++r) {
        const auto& res = results[r];
        bool isSel = (r == selIdx);
        ImVec2 r0 = ImGui::GetCursorScreenPos();
        float rw = ImGui::GetContentRegionAvail().x;
        ImVec2 r1(r0.x + rw, r0.y + 32.0f);

        ImGui::PushID(r);
        bool clicked = ImGui::InvisibleButton("##CmdRow", ImVec2(rw, 32.0f));
        bool hov = ImGui::IsItemHovered();
        ImGui::PopID();
        if (hov) selIdx = r;

        if (isSel) {
            dl->AddRectFilled(r0, r1, C::ToU32(C::GoldSubtle), 4.0f);
            dl->AddRect(r0, r1, C::ToU32(C::GoldPrimary), 4.0f, 0, 1.0f);
            Theme::DrawGoldLeftBar(dl, r0, r1, 2.5f);
        } else if (hov) {
            dl->AddRectFilled(r0, r1, C::ToU32(C::HoverNeutral), 4.0f);
        }

        dl->AddText(ImVec2(r0.x + 12.0f, r0.y + 8.0f),
                    isSel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextPrimary),
                    Icons::Command);
        dl->AddText(ImVec2(r0.x + 34.0f, r0.y + 8.0f),
                    isSel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextPrimary),
                    res.command->displayName.c_str());

        if (!res.command->shortcut.empty()) {
            ImVec2 ssz = ImGui::CalcTextSize(res.command->shortcut.c_str());
            ImVec2 b0(r1.x - ssz.x - 16.0f, r0.y + 6.0f);
            ImVec2 b1(r1.x - 6.0f, r1.y - 6.0f);
            dl->AddRectFilled(b0, b1, C::ToU32(C::SurfaceL2), 3.0f);
            dl->AddRect(b0, b1, C::ToU32(C::BorderDefault), 3.0f);
            dl->AddText(ImVec2(b0.x + 5.0f, b0.y + 2.0f), C::ToU32(C::TextSecondary), res.command->shortcut.c_str());
        }

        if (clicked || (isSel && ImGui::IsKeyPressed(ImGuiKey_Enter))) {
            res.command->executeCallback();
            showCommandPalette = false;
            cmdSearch[0] = '\0';
        }
    }
    ImGui::EndChild();

    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
        showCommandPalette = false;
    }
    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #3: ENGINE SETTINGS (Reference Image #8 Left — Clamped 88% + Sticky Footer)
// ============================================================================
void EditorUI::RenderSettingsPanel() {
    if (!Cogent::UI::ModalBegin("##EngineSettingsV2", "Engine Settings", &showSettings, 860.0f, 580.0f)) {
        return;
    }

    Cogent::UI::BeginStickyScrollBody("##SettingsScroll", 46.0f);
    RenderSettingsContent(false);

    // [FIX-54] Managed Runtime Folders & Crash Diagnostics (dump/, temp/, cache/, logs/)
    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    if (Cogent::UI::ComponentCardBegin("CompRuntimeFolders", Icons::Folder, "Runtime Folders & Crash Diagnostics", nullptr, nullptr, true)) {
        auto& rp = Cogent::Core::RuntimePaths::Get();
        rp.EnsureInit();
        ImGui::TextColored(C::TextSecondary, "Logs  : %s", rp.GetLogsDir().string().c_str());
        ImGui::TextColored(C::TextSecondary, "Dumps : %s", rp.GetDumpDir().string().c_str());
        ImGui::TextColored(C::TextSecondary, "Cache : %s", rp.GetCacheDir().string().c_str());
        ImGui::TextColored(C::TextSecondary, "Temp  : %s", rp.GetTempDir().string().c_str());
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        const float bw = std::max(110.0f, (ImGui::GetContentRegionAvail().x - 18.0f) * 0.25f);
        if (Cogent::UI::OutlineButton("Open dump/", ImVec2(bw, 26.0f), false)) {
            Cogent::Core::RuntimePaths::OpenInExplorer(rp.GetDumpDir());
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::OutlineButton("Open logs/", ImVec2(bw, 26.0f), false)) {
            Cogent::Core::RuntimePaths::OpenInExplorer(rp.GetLogsDir());
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::OutlineButton("Clear temp & cache", ImVec2(bw, 26.0f), false)) {
            size_t n = rp.ClearTempAndCache();
            PushToast("Cache Cleared", "Removed " + std::to_string(n) + " item(s) from temp/ & cache/", 0);
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Cogent::UI::SecondaryButton("Save Diag Dump", ImVec2(bw, 26.0f))) {
            std::string dmp, txt;
            if (Cogent::Core::Logger::Get().WriteDiagnosticDump("manual_diag", &dmp, &txt)) {
                PushToast("Diagnostic Dump Saved", std::filesystem::path(dmp).filename().string() + " -> dump/", 0);
            } else {
                PushToast("Dump Failed", "Could not write diagnostic minidump", 1);
            }
        }
    }
    Cogent::UI::ComponentCardEnd();

    Cogent::UI::EndStickyScrollBodyAndBeginFooter();

    if (Cogent::UI::SecondaryButton("Reset Defaults", ImVec2(120.0f, 28.0f))) {
        settings.ResetDefaults();
        PushToast("Settings Reset", "Restored default engine preferences", 2);
    }
    ImGui::SameLine(std::max(140.0f, ImGui::GetWindowContentRegionMax().x - 224.0f));
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(88.0f, 28.0f))) {
        showSettings = false;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::PrimaryButton("Apply Changes", ImVec2(124.0f, 28.0f))) {
        settings.Save();
        settings.pendingDisplayUpdate = true;
        settings.pendingSwapchainUpdate = true;
        showSettings = false;
        PushToast("Settings Applied", "Saved to engine_settings.cfg", 0);
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #4: BUILD & EXPORT (Reference Image #8 Top-Center — Platform Cards + Gold Progress)
// ============================================================================
void EditorUI::RenderBuildExportModal() {
    if (!Cogent::UI::ModalBegin("##BuildExportV2", "Build & Export Game Package", &showBuildExportModal, 580.0f, 470.0f)) {
        return;
    }

    Cogent::UI::BeginStickyScrollBody("##BuildScroll", 48.0f);
    {
        ImGui::TextColored(C::TextSecondary, "Target Platform");
        ImGui::Dummy(ImVec2(0.0f, 4.0f));

        const char* plats[3] = { "Windows x64", "Linux x64", "Web / WASM" };
        const char* pIcons[3] = { Icons::Cube, Icons::Terminal, Icons::Globe };
        float gap = 10.0f;
        float cw = (ImGui::GetContentRegionAvail().x - gap * 2.0f) / 3.0f;
        ImDrawList* dl = ImGui::GetWindowDrawList();

        for (int i = 0; i < 3; ++i) {
            if (i > 0) ImGui::SameLine(0.0f, gap);
            bool sel = (buildPlatformIdx == i);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImVec2 p1(p0.x + cw, p0.y + 72.0f);
            ImGui::PushID(900 + i);
            bool clk = ImGui::InvisibleButton("##PlatCard", ImVec2(cw, 72.0f));
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            dl->AddRectFilled(p0, p1, C::ToU32(sel ? C::GoldSubtle : (hov ? C::SurfaceL2 : C::SurfaceL1)), 6.0f);
            dl->AddRect(p0, p1, C::ToU32(sel ? C::GoldPrimary : C::BorderDefault), 6.0f, 0, sel ? 1.5f : 1.0f);
            ImVec2 isz = ImGui::CalcTextSize(pIcons[i]);
            ImVec2 tsz = ImGui::CalcTextSize(plats[i]);
            dl->AddText(ImVec2(p0.x + (cw - isz.x) * 0.5f, p0.y + 16.0f), C::ToU32(sel ? C::GoldPrimary : C::TextSecondary), pIcons[i]);
            dl->AddText(ImVec2(p0.x + (cw - tsz.x) * 0.5f, p0.y + 42.0f), C::ToU32(sel ? C::GoldHover : C::TextPrimary), plats[i]);
            if (clk) { buildPlatformIdx = i; settings.buildPlatform = i; }
        }

        ImGui::Dummy(ImVec2(0.0f, 10.0f));

        if (Cogent::UI::BeginPropertyTable("##BuildProps")) {
            Cogent::UI::PropertyRow("Compress Textures & .cpak");
            Cogent::UI::ToggleSwitch("##BComp", &buildCompressTex);
            Cogent::UI::PropertyRow("Generate Mipmaps & LODs");
            Cogent::UI::ToggleSwitch("##BMip", &buildGenMipmaps);
            Cogent::UI::PropertyRow("Strip Debug Symbols");
            Cogent::UI::ToggleSwitch("##BStrip", &buildStripDebug);
            Cogent::UI::PropertyRow("Encrypt .cpak (ChaCha20)");
            Cogent::UI::ToggleSwitch("##BEncCpak", &settings.buildEncryptCpak);
            if (settings.buildEncryptCpak) {
                static char keyBuf[128] = "COGENT-RELEASE-KEY";
                static bool keyInit = false;
                if (!keyInit) {
                    std::snprintf(keyBuf, sizeof(keyBuf), "%s", settings.buildEncryptKey.c_str());
                    keyInit = true;
                }
                Cogent::UI::PropertyRow("Encryption Key");
                ImGui::SetNextItemWidth(-1.0f);
                if (ImGui::InputText("##BEncKey", keyBuf, sizeof(keyBuf), ImGuiInputTextFlags_Password)) {
                    settings.buildEncryptKey = keyBuf;
                }
            }
            Cogent::UI::PropertyRow("AOT Luau + .cml Pure ML");
            ImGui::TextColored(C::Success, "Included Automatically");
            Cogent::UI::EndPropertyTable();
        }

        ImGui::Dummy(ImVec2(0.0f, 10.0f));
        ImGui::TextColored(C::TextSecondary, "Cook Pipeline Readiness (%.0f%%)", buildProgress * 100.0f);
        Theme::DrawGoldProgressBar(buildProgress, ImVec2(-1.0f, 7.0f));

        if (lastBuildReport.success) {
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
            ImGui::TextColored(C::Success, "Last Export: %s (%d entries, %s, %.1f ms)",
                lastBuildReport.pakPath.c_str(), lastBuildReport.packagedEntries,
                lastBuildReport.encrypted ? "ChaCha20" : "Plain", lastBuildReport.cookDurationMs);
        }

        // [FIX-96] Binary Delta Patch Generator (diff game.cpak.prev -> game.cpak => game_delta.cpat)
        static std::string lastDeltaSummary;
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
        if (Cogent::UI::SecondaryButton("Generate Delta Patch (.cpat)", ImVec2(220.0f, 26.0f))) {
            namespace fs = std::filesystem;
            const fs::path outDir = settings.buildOutDir.empty() ? fs::path("./Export") : fs::path(settings.buildOutDir);
            const fs::path oldPak = outDir / "game.cpak.prev";
            const fs::path newPak = outDir / "game.cpak";
            const fs::path patOut = outDir / "game_delta.cpat";
            std::error_code ec;
            if (fs::exists(oldPak, ec) && fs::exists(newPak, ec)) {
                Cogent::Tools::DeltaPatchStats ds{};
                if (Cogent::Tools::BinaryDeltaPatcher::CreatePatchFile(oldPak.string(), newPak.string(), patOut.string(), &ds)) {
                    char msg[192];
                    std::snprintf(msg, sizeof(msg), "Delta Patch: %zu B (%.1f%% of %zu B) -> game_delta.cpat",
                        ds.patchBytes, ds.patchRatioPct, ds.newBytes);
                    lastDeltaSummary = msg;
                    PushToast("Delta Patch Ready", lastDeltaSummary, 1);
                } else {
                    lastDeltaSummary = "Delta Patch failed to read .cpak files.";
                    PushToast("Delta Patch Failed", lastDeltaSummary, 2);
                }
            } else {
                lastDeltaSummary = "Export twice to create game.cpak.prev + game.cpak for diffing.";
                PushToast("Delta Patch Info", lastDeltaSummary, 0);
            }
        }
        if (!lastDeltaSummary.empty()) {
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::TextColored(C::TextMuted, "%s", lastDeltaSummary.c_str());
        }
    }
    Cogent::UI::EndStickyScrollBodyAndBeginFooter();

    float rightX = std::max(12.0f, ImGui::GetWindowContentRegionMax().x - 246.0f);
    ImGui::SetCursorPosX(rightX);
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(88.0f, 28.0f))) {
        showBuildExportModal = false;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::PrimaryButton("Cook & Export", ImVec2(146.0f, 28.0f))) {
        settings.buildCompressTex = buildCompressTex;
        settings.buildGenMipmaps  = buildGenMipmaps;
        settings.buildStripSymbols = buildStripDebug;
        requestBuildAndExport = true;
        buildProgress = 1.0f;
        PushToast("Build Started", "Cooking game.cpak + COGENT_Runtime.exe...", 0);
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #5: ASSET & FOLDER IMPORTER (Fix-04: Native OS File/Folder Picker + Drag-Drop)
// ============================================================================
void EditorUI::RenderAssetImporterModal() {
    if (!Cogent::UI::ModalBegin("##AssetImporterV2", "Import Assets (Files, Folders & Drag-and-Drop)", &showAssetImporterModal, 640.0f, 470.0f)) {
        return;
    }

    struct StagedImportItem {
        std::string path;
        bool selected = true;
    };
    static std::vector<StagedImportItem> stagedItems;
    static char manualPathBuf[512] = "";
    static bool recursiveFolderScan = true;
    static std::string lastStatusNote;

    auto addUniquePath = [&](const std::string& p) {
        if (p.empty()) return;
        for (const auto& existing : stagedItems) {
            if (existing.path == p) return;
        }
        stagedItems.push_back({ p, true });
    };

    Cogent::UI::BeginStickyScrollBody("##ImpScroll", 50.0f);
    {
        // Native OS Picker & Drag-Drop Banner Card
        ImVec2 dropMin = ImGui::GetCursorScreenPos();
        float availW = ImGui::GetContentRegionAvail().x;
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float boxH = 82.0f;
        ImVec2 dropMax(dropMin.x + availW, dropMin.y + boxH);
        dl->AddRectFilled(dropMin, dropMax, C::ToU32(C::SurfaceL2), 6.0f);
        dl->AddRect(dropMin, dropMax, C::ToU32(C::GoldBorderSoft), 6.0f, 0, 1.2f);

        ImGui::SetCursorScreenPos(ImVec2(dropMin.x + 12.0f, dropMin.y + 10.0f));
        ImGui::TextColored(C::GoldHover, "%s  Drag & Drop files or folders directly onto COGENT Engine, or browse below:", Icons::FolderOpen);

        ImGui::SetCursorScreenPos(ImVec2(dropMin.x + 12.0f, dropMin.y + 38.0f));
        if (Cogent::UI::PrimaryButton("Browse File(s)...", ImVec2(142.0f, 30.0f))) {
            auto picked = Cogent::Platform::PickFilesNative(L"Select 3D Models, Textures, or Audio Files", true, false);
            for (const auto& f : picked) addUniquePath(f);
            if (!picked.empty()) {
                lastStatusNote = "Added " + std::to_string(picked.size()) + " file(s) from Explorer.";
            }
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (Cogent::UI::OutlineButton("Browse Folder...", ImVec2(142.0f, 30.0f), true)) {
            std::string folder = Cogent::Platform::PickFolderNative(L"Select Folder Containing Assets to Import");
            if (!folder.empty()) {
                auto found = Cogent::Platform::ScanFolderForAssets(folder, recursiveFolderScan, false);
                for (const auto& f : found) addUniquePath(f);
                lastStatusNote = "Scanned folder: found " + std::to_string(found.size()) + " supported asset(s).";
                if (found.empty()) {
                    PushToast("No Supported Assets", "No .fbx/.gltf/.glb/.obj/.blend/.png/.jpg/.wav found in folder", 2);
                }
            }
        }
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::AlignTextToFramePadding();
        Cogent::UI::ToggleSwitch("##ImpRec", &recursiveFolderScan);
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(C::TextSecondary, "Subfolders");

        ImGui::SetCursorScreenPos(ImVec2(dropMin.x, dropMax.y + 8.0f));
        ImGui::TextColored(C::TextMuted, "Supported: .fbx (ufbx), .gltf/.glb (cgltf), .blend (Native SDNA), .obj, .png/.jpg/.tga, .wav/.mp3/.ogg");
        if (!lastStatusNote.empty()) {
            ImGui::TextColored(C::Success, "%s", lastStatusNote.c_str());
        }

        // Staged Asset Queue List
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::TextColored(C::GoldPrimary, "Staged Assets (%zu)", stagedItems.size());
        ImGui::SameLine();
        if (ImGui::SmallButton("Select All")) {
            for (auto& it : stagedItems) it.selected = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Clear List")) {
            stagedItems.clear();
            lastStatusNote.clear();
        }

        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("##ImpQueueList", ImVec2(-FLT_MIN, 118.0f), true);
        if (stagedItems.empty()) {
            ImGui::SetCursorPos(ImVec2(12.0f, 44.0f));
            ImGui::TextColored(C::TextMuted, "No assets staged yet. Click 'Browse File(s)...' or 'Browse Folder...' above.");
        } else {
            for (size_t i = 0; i < stagedItems.size(); ++i) {
                ImGui::PushID(static_cast<int>(i));
                std::filesystem::path fp(stagedItems[i].path);
                const char* badge = Cogent::Platform::ClassifyAssetBadge(fp);
                ImGui::Checkbox("##Sel", &stagedItems[i].selected);
                ImGui::SameLine(0.0f, 6.0f);
                ImVec4 bCol = (std::string(badge) == "3D") ? C::GoldPrimary : ((std::string(badge) == "TEX") ? C::InfoCyan : C::Success);
                ImGui::TextColored(bCol, "[%s]", badge);
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::TextUnformatted(fp.filename().string().c_str());
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", stagedItems[i].path.c_str());
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        // Import Pipeline Options
        ImGui::Dummy(ImVec2(0.0f, 6.0f));
        if (Cogent::UI::BeginPropertyTable("##ImpTbl")) {
            Cogent::UI::PropertyRow("Import Scale");
            Cogent::UI::GoldSliderFloat("##ImpScale", &settings.defaultImportScale, 0.01f, 10.0f, "%.2fx");
            Cogent::UI::PropertyRow("Auto-Bone Rig (3D)");
            Cogent::UI::ToggleSwitch("##ImpAutoBone", &settings.autoBoneOnImport);
            Cogent::UI::PropertyRow("Generate Mipmaps");
            Cogent::UI::ToggleSwitch("##ImpMip", &settings.autoGenMipmaps);
            Cogent::UI::PropertyRow("Optimize Mesh Cache");
            Cogent::UI::ToggleSwitch("##ImpOpt", &settings.optimizeMeshCache);
            Cogent::UI::EndPropertyTable();
        }

        // Optional Manual Path / Folder Quick Entry
        if (ImGui::TreeNode("Manual File or Folder Path")) {
            ImGui::SetNextItemWidth(std::max(140.0f, ImGui::GetContentRegionAvail().x - 86.0f));
            ImGui::InputTextWithHint("##ImpManualPath", "e.g. D:/Models/Character or models/viking_room.obj", manualPathBuf, sizeof(manualPathBuf));
            ImGui::SameLine(0.0f, 6.0f);
            if (Cogent::UI::SecondaryButton("Add", ImVec2(76.0f, 24.0f)) && manualPathBuf[0] != '\0') {
                std::error_code ec;
                std::filesystem::path mp(manualPathBuf);
                if (std::filesystem::is_directory(mp, ec)) {
                    auto found = Cogent::Platform::ScanFolderForAssets(mp.string(), recursiveFolderScan, false);
                    for (const auto& f : found) addUniquePath(f);
                    lastStatusNote = "Added " + std::to_string(found.size()) + " file(s) from manual folder.";
                } else {
                    addUniquePath(manualPathBuf);
                    lastStatusNote = "Added manual path.";
                }
                manualPathBuf[0] = '\0';
            }
            ImGui::TreePop();
        }
    }
    Cogent::UI::EndStickyScrollBodyAndBeginFooter();

    size_t selectedCount = 0;
    for (const auto& it : stagedItems) if (it.selected) selectedCount++;

    ImGui::SetCursorPosX(std::max(12.0f, ImGui::GetWindowContentRegionMax().x - 246.0f));
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(88.0f, 28.0f))) {
        showAssetImporterModal = false;
    }
    ImGui::SameLine(0.0f, 8.0f);
    char impBtnLabel[48];
    snprintf(impBtnLabel, sizeof(impBtnLabel), "Import (%zu)", selectedCount);
    if (Cogent::UI::PrimaryButton(impBtnLabel, ImVec2(146.0f, 28.0f))) {
        if (selectedCount == 0 && manualPathBuf[0] != '\0') {
            pendingImportPaths.emplace_back(manualPathBuf);
            PushToast("Importing Asset", manualPathBuf, 0);
            manualPathBuf[0] = '\0';
            showAssetImporterModal = false;
        } else if (selectedCount > 0) {
            for (const auto& it : stagedItems) {
                if (it.selected) pendingImportPaths.push_back(it.path);
            }
            PushToast("Importing Assets", std::to_string(selectedCount) + " asset(s) queued", 0);
            stagedItems.clear();
            lastStatusNote.clear();
            showAssetImporterModal = false;
        } else {
            PushToast("Nothing Selected", "Click Browse File(s) or Browse Folder first", 2);
        }
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #6: CONFIRM ACTION / UNSAVED CHANGES (Reference Image #8 Bottom-Right)
// ============================================================================
void EditorUI::RenderUnsavedChangesModal() {
    if (!Cogent::UI::ModalBegin("##ConfirmActionV2", "Confirm Action", &showUnsavedChangesModal, 430.0f, 260.0f)) {
        return;
    }

    ImGui::Dummy(ImVec2(0.0f, 8.0f));
    ImGui::TextColored(C::Warning, "%s", Icons::Warning);
    ImGui::SameLine(0.0f, 10.0f);
    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::TextPrimary, "Discard unsaved scene changes?");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    ImGui::TextWrapped("Any unsaved modifications to '%s' will be lost if you return to Project Hub now.", sceneFilePath.c_str());

    ImGui::SetCursorPosY(ImGui::GetWindowHeight() - 52.0f);
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 4.0f));
    float rightX = std::max(12.0f, ImGui::GetWindowContentRegionMax().x - 294.0f);
    ImGui::SetCursorPosX(rightX);
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(80.0f, 28.0f))) {
        showUnsavedChangesModal = false;
        pendingExitAfterSavePrompt = false;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::DangerButton("Discard", ImVec2(88.0f, 28.0f))) {
        showUnsavedChangesModal = false;
        sceneDirty = false;
        if (pendingExitAfterSavePrompt) {
            requestReturnToHub = true;
            pendingExitAfterSavePrompt = false;
        }
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::PrimaryButton("Confirm Save", ImVec2(106.0f, 28.0f))) {
        showUnsavedChangesModal = false;
        requestSaveScene = true;
        sceneDirty = false;
        if (pendingExitAfterSavePrompt) {
            requestReturnToHub = true;
            pendingExitAfterSavePrompt = false;
        }
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// MODAL #7: FOLDER BROWSER (Clamped 88%)
// ============================================================================
void EditorUI::RenderFolderBrowserModal() {
    if (!Cogent::UI::ModalBegin("##FolderBrowserV2", "Select Project Folder", &showFolderBrowser, 560.0f, 400.0f)) {
        return;
    }

    ImGui::TextColored(C::GoldPrimary, "%s  %s", Icons::FolderOpen, currentPath.c_str());
    ImGui::Dummy(ImVec2(0.0f, 4.0f));

    Cogent::UI::BeginStickyScrollBody("##FolderList", 46.0f);
    {
        namespace fs = std::filesystem;
        std::error_code ec;
        if (ImGui::Selectable(".. (Parent Directory)")) {
            fs::path p = fs::path(currentPath).parent_path();
            if (!p.empty()) currentPath = p.string();
        }
        for (const auto& entry : fs::directory_iterator(currentPath, ec)) {
            if (!entry.is_directory(ec)) continue;
            std::string name = entry.path().filename().string();
            char row[260];
            snprintf(row, sizeof(row), "%s  %s", Icons::Folder, name.c_str());
            if (ImGui::Selectable(row)) {
                currentPath = entry.path().string();
            }
        }
    }
    Cogent::UI::EndStickyScrollBodyAndBeginFooter();

    ImGui::SetCursorPosX(std::max(12.0f, ImGui::GetWindowContentRegionMax().x - 224.0f));
    if (Cogent::UI::SecondaryButton("Cancel", ImVec2(88.0f, 28.0f))) {
        showFolderBrowser = false;
    }
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::PrimaryButton("Select Folder", ImVec2(124.0f, 28.0f))) {
        selectedPath = currentPath;
        showFolderBrowser = false;
        PushToast("Folder Selected", selectedPath, 0);
    }

    Cogent::UI::ModalEnd();
}

// ============================================================================
// OVERLAY: DYNAMIC-STACKING TOAST NOTIFICATIONS (Reference Image #8 Top-Right)
// ============================================================================
void EditorUI::RenderToasts(float deltaTime) {
    if (toasts.empty()) return;

    const float dt = std::clamp(deltaTime, 0.001f, 0.05f);
    for (auto& t : toasts) t.age += dt;
    toasts.erase(std::remove_if(toasts.begin(), toasts.end(),
        [](const EditorToast& t) { return t.age >= t.lifetime; }), toasts.end());
    if (toasts.empty()) return;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    const float toastW = std::min(310.0f, vp->WorkSize.x * 0.42f);
    float cursorY = vp->WorkPos.y + vp->WorkSize.y - 34.0f; // Above Bottom Status Bar!

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
                             ImGuiWindowFlags_NoInputs;

    for (int i = static_cast<int>(toasts.size()) - 1; i >= 0; --i) {
        const auto& t = toasts[i];
        float alpha = (t.lifetime - t.age < 0.4f) ? std::clamp((t.lifetime - t.age) / 0.4f, 0.0f, 1.0f) : 1.0f;
        float toastH = t.detail.empty() ? 44.0f : 62.0f;
        cursorY -= toastH;

        ImVec4 accent = (t.kind == 2) ? C::Warning : ((t.kind == 3) ? C::Danger : C::GoldPrimary);
        const char* icon = (t.kind == 2) ? Icons::Warning : ((t.kind == 3) ? Icons::Error : Icons::Check);

        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x - toastW - 14.0f, cursorY));
        ImGui::SetNextWindowSize(ImVec2(toastW, toastH));
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, alpha);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(14.0f, 8.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::BorderDefault);

        char winId[48];
        snprintf(winId, sizeof(winId), "##CogentToast_%d", i);
        if (ImGui::Begin(winId, nullptr, flags)) {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 p0 = ImGui::GetWindowPos();
            ImVec2 p1(p0.x + toastW, p0.y + toastH);
            // Semantic Left Accent Stripe (Gold / Amber / Crimson)
            dl->AddRectFilled(ImVec2(p0.x, p0.y + 1.0f), ImVec2(p0.x + 3.5f, p1.y - 1.0f), C::ToU32(accent), 2.0f);

            ImGui::TextColored(accent, "%s", icon);
            ImGui::SameLine(0.0f, 8.0f);
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "%s", t.title.c_str());
            if (Theme::GetFonts().semibold) ImGui::PopFont();

            if (!t.detail.empty()) {
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 22.0f);
                ImGui::TextColored(C::TextSecondary, "%s", t.detail.c_str());
            }
        }
        ImGui::End();
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar(3);

        cursorY -= 8.0f;
    }
}
