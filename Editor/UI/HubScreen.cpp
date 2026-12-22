#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Logger.hpp"
#include "../../Core/Version.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

namespace {

// Procedural atmospheric card thumbnail artwork (zero external textures required!)
void DrawProjectCardArt(ImDrawList* dl, const ImVec2& p0, const ImVec2& p1, int variant) {
    ImU32 topCol = C::ToU32(C::Hex(0x111722, 1.0f));
    ImU32 botCol = C::ToU32(C::Hex(0x090B0E, 1.0f));
    ImU32 accent = C::ToU32(C::Hex(0xD4AF37, 0.35f));

    if (variant % 3 == 0) {
        // Forest / Cyber Horizon moody green-slate
        topCol = C::ToU32(C::Hex(0x16241E, 1.0f));
        botCol = C::ToU32(C::Hex(0x0A0E0C, 1.0f));
        accent = C::ToU32(C::Hex(0x5CC98C, 0.32f));
    } else if (variant % 3 == 1) {
        // Sci-Fi Corridor steel-silver
        topCol = C::ToU32(C::Hex(0x1A1E28, 1.0f));
        botCol = C::ToU32(C::Hex(0x0B0C0E, 1.0f));
        accent = C::ToU32(C::Hex(0x8B929E, 0.38f));
    } else {
        // Urban Cityscape golden dusk
        topCol = C::ToU32(C::Hex(0x221E18, 1.0f));
        botCol = C::ToU32(C::Hex(0x0C0D10, 1.0f));
        accent = C::ToU32(C::Hex(0xD4AF37, 0.38f));
    }

    dl->AddRectFilledMultiColor(p0, p1, topCol, topCol, botCol, botCol);

    const float w = p1.x - p0.x;
    const float h = p1.y - p0.y;
    const ImVec2 vpCenter(p0.x + w * 0.5f, p0.y + h * 0.48f);

    // Subtle perspective architectural wireframe rays inside thumbnail
    for (int i = -4; i <= 4; ++i) {
        float xBot = p0.x + w * (0.5f + i * 0.16f);
        dl->AddLine(vpCenter, ImVec2(xBot, p1.y), accent, 1.0f);
    }
    for (int j = 1; j <= 3; ++j) {
        float y = p0.y + h * (0.48f + j * 0.16f);
        dl->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), C::ToU32(C::Hex(0x2A2E35, 0.55f)), 1.0f);
    }

    // Minimalist silhouette motif per variant
    if (variant % 3 == 1) {
        // Corridor perspective frames
        for (int k = 1; k <= 3; ++k) {
            float insetX = w * 0.12f * k;
            float insetY = h * 0.10f * k;
            dl->AddRect(ImVec2(p0.x + insetX, p0.y + insetY),
                        ImVec2(p1.x - insetX, p1.y - insetY), accent, 2.0f, 0, 1.0f);
        }
    } else {
        // Skyline / mountain ridges
        ImVec2 pts[6] = {
            ImVec2(p0.x,            p0.y + h * 0.72f),
            ImVec2(p0.x + w * 0.20f, p0.y + h * 0.44f),
            ImVec2(p0.x + w * 0.40f, p0.y + h * 0.60f),
            ImVec2(p0.x + w * 0.62f, p0.y + h * 0.34f),
            ImVec2(p0.x + w * 0.82f, p0.y + h * 0.55f),
            ImVec2(p1.x,            p0.y + h * 0.42f)
        };
        dl->AddPolyline(pts, 6, accent, 0, 1.4f);
    }
}

} // namespace

// ============================================================================
// SPLASH / LOADING SCREEN (AppState::LOADING) — Obsidian & Metallic Gold
// ============================================================================
void EditorUI::RenderLoadingScreen(AppState& currentState) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoDocking;
    ImGui::Begin("##CogentSplash", nullptr, flags);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 c = vp->GetCenter();

        // Golden Wireframe Polyhedron Emblem
        Theme::DrawWireframePolyhedronLogo(dl, ImVec2(c.x, c.y - 78.0f), 42.0f);

        if (Theme::GetFonts().display) ImGui::PushFont(Theme::GetFonts().display);
        const char* title = "COGENT ENGINE";
        ImVec2 ts = ImGui::CalcTextSize(title);
        ImGui::SetCursorScreenPos(ImVec2(c.x - ts.x * 0.5f, c.y - 14.0f));
        ImGui::TextColored(C::TextPrimary, "%s", title);
        if (Theme::GetFonts().display) ImGui::PopFont();

        char sub[96];
        snprintf(sub, sizeof(sub), "%s  |  Vulkan 1.3 + Jolt Physics + Pure On-Device ML", COGENT_VERSION_TAG);
        ImVec2 ss = ImGui::CalcTextSize(sub);
        ImGui::SetCursorScreenPos(ImVec2(c.x - ss.x * 0.5f, c.y + 24.0f));
        ImGui::TextColored(C::GoldPrimary, "%s", sub);

        loadingProgress += 0.022f;
        float barW = std::min(420.0f, vp->Size.x * 0.60f);
        ImGui::SetCursorScreenPos(ImVec2(c.x - barW * 0.5f, c.y + 64.0f));
        Theme::DrawGoldProgressBar(std::min(1.0f, loadingProgress), ImVec2(barW, 6.0f));

        const char* stage = (loadingProgress < 0.35f) ? "Initializing Vulkan 1.3 Deferred Renderer..."
                          : (loadingProgress < 0.70f) ? "Warming Jolt Physics & Pure ML Runtime..."
                                                      : "Preparing Project Hub...";
        ImVec2 stSz = ImGui::CalcTextSize(stage);
        ImGui::SetCursorScreenPos(ImVec2(c.x - stSz.x * 0.5f, c.y + 82.0f));
        ImGui::TextColored(C::TextMuted, "%s", stage);

        if (loadingProgress >= 1.0f) {
            currentState = AppState::PROJECT_MENU;
            loadingProgress = 0.0f;
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor();
}

// ============================================================================
// HOME / PROJECT HUB (AppState::PROJECT_MENU) — Reference Image #1
// ============================================================================
void EditorUI::RenderProjectHub(AppState& currentState, ProjectMode& projectMode, bool& showCursor) {
    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);

    ImGuiWindowFlags hubFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                                ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoSavedSettings |
                                ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoScrollbar |
                                ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::Begin("##CogentProjectHub", nullptr, hubFlags);
    {
        const float sidebarW = std::clamp(vp->Size.x * 0.16f, 195.0f, 235.0f);

        // --------------------------------------------------------------------
        // LEFT OBSIDIAN SIDEBAR (Logo + Projects/Templates/Blueprints/Marketplace/Learn/Settings)
        // --------------------------------------------------------------------
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::Hex(0x0E1014, 1.0f));
        ImGui::BeginChild("##HubSidebar", ImVec2(sidebarW, vp->Size.y), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImDrawList* dl = ImGui::GetWindowDrawList();
            ImVec2 sbPos = ImGui::GetWindowPos();
            ImVec2 sbSz  = ImGui::GetWindowSize();

            // Right hairline border separating sidebar
            dl->AddLine(ImVec2(sbPos.x + sbSz.x - 1.0f, sbPos.y),
                        ImVec2(sbPos.x + sbSz.x - 1.0f, sbPos.y + sbSz.y),
                        C::ToU32(C::BorderSubtle), 1.0f);

            // Top COGENT Golden Emblem
            Theme::DrawWireframePolyhedronLogo(dl, ImVec2(sbPos.x + sbSz.x * 0.5f, sbPos.y + 44.0f), 20.0f);
            ImGui::Dummy(ImVec2(0.0f, 84.0f));

            struct NavItem { const char* icon; const char* label; int tabIdx; };
            const NavItem navItems[] = {
                { Icons::Folder,   "Projects",    0 },
                { Icons::Template, "Templates",   1 },
                { Icons::Code,     "Blueprints",  2 },
                { Icons::Store,    "Marketplace", 3 },
                { Icons::Book,     "Learn",       4 },
                { Icons::Settings, "Settings",    5 },
            };

            auto drawNavBtn = [&](const NavItem& item) {
                bool active = (selectedHubTab == item.tabIdx);
                ImVec2 rowMin = ImGui::GetCursorScreenPos();
                ImVec2 rowMax(rowMin.x + sbSz.x - 1.0f, rowMin.y + 38.0f);

                ImGui::PushID(item.tabIdx + 100);
                bool clicked = ImGui::InvisibleButton("##NavRow", ImVec2(sbSz.x - 1.0f, 38.0f));
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();

                if (active) {
                    dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::SurfaceL2));
                    Theme::DrawGoldLeftBar(dl, rowMin, rowMax, 3.0f);
                } else if (hov) {
                    dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::SurfaceL1));
                }

                ImU32 txtCol = active ? C::ToU32(C::GoldHover) : (hov ? C::ToU32(C::TextPrimary) : C::ToU32(C::TextSecondary));
                dl->AddText(ImVec2(rowMin.x + 20.0f, rowMin.y + 11.0f), txtCol, item.icon);
                dl->AddText(ImVec2(rowMin.x + 44.0f, rowMin.y + 11.0f), txtCol, item.label);

                if (clicked) selectedHubTab = item.tabIdx;
            };

            for (int i = 0; i < 6; ++i) {
                drawNavBtn(navItems[i]);
            }

            // Bottom version & quick Settings anchor
            ImGui::SetCursorPos(ImVec2(18.0f, sbSz.y - 52.0f));
            ImGui::TextColored(C::TextMuted, "%s", COGENT_VERSION_NAME);
            ImGui::SetCursorPos(ImVec2(18.0f, sbSz.y - 32.0f));
            // [OLD CODE] ImGui::TextColored(C::GoldBorderSoft, "Pre-1.0 Beta Build");
            ImGui::TextColored(C::GoldBorderSoft, "Pre-1.0 Alpha Build");
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SameLine(0.0f, 0.0f);

        // --------------------------------------------------------------------
        // RIGHT MAIN HUB AREA (Top Search + Hero Banner + Content Grid)
        // --------------------------------------------------------------------
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::BeginChild("##HubMain", ImVec2(vp->Size.x - sidebarW, vp->Size.y), false,
                          ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            const float mainW = ImGui::GetContentRegionAvail().x;
            const float topBarH = 58.0f;

            // Top Search + Profile + "+ New Project" Gold Outline Button
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
            ImGui::BeginChild("##HubTopBar", ImVec2(mainW, topBarH), false,
                              ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                ImDrawList* dl = ImGui::GetWindowDrawList();
                ImVec2 tbP = ImGui::GetWindowPos();
                dl->AddLine(ImVec2(tbP.x, tbP.y + topBarH - 1.0f),
                            ImVec2(tbP.x + mainW, tbP.y + topBarH - 1.0f),
                            C::ToU32(C::BorderSubtle), 1.0f);

                ImGui::SetCursorPos(ImVec2(24.0f, 14.0f));
                float searchW = std::clamp(mainW * 0.34f, 180.0f, 340.0f);
                ImGui::SetNextItemWidth(searchW);
                ImGui::InputTextWithHint("##HubSearch", "\xEE\x9C\xA1  Search projects, templates...", hubSearchBuffer, sizeof(hubSearchBuffer));

                float rightBtnsW = 248.0f;
                ImGui::SameLine(std::max(24.0f + searchW + 16.0f, mainW - rightBtnsW - 24.0f));
                if (Cogent::UI::SecondaryButton("\xEE\xA0\xB8  Open", ImVec2(88.0f, 30.0f))) {
                    openFolderPopup = true;
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (Cogent::UI::OutlineButton("\xEE\x9C\x90  New Project", ImVec2(142.0f, 30.0f), true)) {
                    // [FIX-21] Suggest a clean unique default name if current name already exists
                    if (selectedPath.empty() || selectedPath == ".") selectedPath = "./Projects";
                    auto nameTaken = [&](const std::string& cand) -> bool {
                        std::string low = cand;
                        std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                        for (const auto& p : userProjects) {
                            std::string pl = p.name;
                            std::transform(pl.begin(), pl.end(), pl.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                            if (pl == low) return true;
                        }
                        std::error_code ec;
                        return std::filesystem::exists(std::filesystem::path(selectedPath) / cand, ec);
                    };
                    std::string cur(projectNameBuffer);
                    if (cur.empty() || nameTaken(cur)) {
                        std::string base = EditorUI::StripDuplicateNameSuffix(cur.empty() ? "MyNewGame" : cur);
                        if (!nameTaken(base)) {
                            snprintf(projectNameBuffer, sizeof(projectNameBuffer), "%s", base.c_str());
                        } else {
                            for (int n = 1; n < 1000; ++n) {
                                std::string cand = base + " (" + std::to_string(n) + ")";
                                if (!nameTaken(cand)) {
                                    snprintf(projectNameBuffer, sizeof(projectNameBuffer), "%s", cand.c_str());
                                    break;
                                }
                            }
                        }
                    }
                    showNewProjectModal = true;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            // Scrollable Hub Body (Single scroll area!)
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(26.0f, 20.0f));
            ImGui::BeginChild("##HubScrollBody", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), false,
                              ImGuiWindowFlags_AlwaysVerticalScrollbar);
            {
                const float contentW = ImGui::GetContentRegionAvail().x;

                if (selectedHubTab == 0) {
                    // --- HERO BANNER (Reference #1 — Obsidian + Architectural Gold Wireframe) ---
                    if (showHeroBanner) {
                        ImVec2 bMin = ImGui::GetCursorScreenPos();
                        float bannerH = 148.0f;
                        ImVec2 bMax(bMin.x + contentW, bMin.y + bannerH);
                        ImDrawList* dl = ImGui::GetWindowDrawList();

                        dl->AddRectFilledMultiColor(bMin, bMax,
                            C::ToU32(C::SurfaceL1), C::ToU32(C::Hex(0x161410, 1.0f)),
                            C::ToU32(C::Hex(0x14120D, 1.0f)), C::ToU32(C::BgCanvas));
                        dl->AddRect(bMin, bMax, C::ToU32(C::BorderDefault), 8.0f, 0, 1.0f);

                        // Right architectural wireframe accent lines
                        float rx = bMax.x - std::min(320.0f, contentW * 0.36f);
                        ImU32 wireCol = C::ToU32(C::Hex(0xD4AF37, 0.22f));
                        for (int k = 0; k < 5; ++k) {
                            float off = static_cast<float>(k) * 26.0f;
                            dl->AddLine(ImVec2(rx + off, bMax.y), ImVec2(bMax.x - 16.0f, bMin.y + 18.0f + off * 0.55f), wireCol, 1.0f);
                            dl->AddLine(ImVec2(rx + 40.0f + off * 0.7f, bMin.y + 10.0f), ImVec2(bMax.x - 24.0f - off * 0.4f, bMax.y - 6.0f), wireCol, 1.0f);
                        }

                        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + 24.0f, ImGui::GetCursorPosY() + 22.0f));
                        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                        ImGui::TextColored(C::GoldPrimary, "COGENT %s", COGENT_VERSION_TAG);
                        ImGui::SameLine();
                        ImGui::TextColored(C::TextPrimary, " — Vulkan 1.3, Visual Blueprint & Pure On-Device ML");
                        if (Theme::GetFonts().heading) ImGui::PopFont();

                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 24.0f);
                        ImGui::TextColored(C::TextSecondary, "Modular Obsidian workspace with Universal Low-Spec RT, Jolt Physics, Humanoid Rigging & CogentML.");

                        ImGui::Dummy(ImVec2(0.0f, 10.0f));
                        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + 24.0f);
                        if (Cogent::UI::PrimaryButton("Open Active Scene", ImVec2(156.0f, 30.0f))) {
                            projectMode = ProjectMode::MODE_3D;
                            currentState = AppState::EDITOR;
                            showCursor = true;
                        }
                        ImGui::SameLine(0.0f, 10.0f);
                        if (Cogent::UI::SecondaryButton("Explore Learn Showcase", ImVec2(176.0f, 30.0f))) {
                            selectedHubTab = 4;
                        }

                        ImGui::SetCursorScreenPos(ImVec2(bMin.x, bMax.y + 22.0f));
                    }

                    // --- RECENT PROJECTS GRID (3 Columns on Wide, 2 on Compact — Gold Selected Border!) ---
                    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                    ImGui::TextColored(C::TextPrimary, "Recent Projects");
                    if (Theme::GetFonts().semibold) ImGui::PopFont();
                    ImGui::Dummy(ImVec2(0.0f, 8.0f));

                    if (userProjects.empty()) {
                        userProjects.push_back({ "Cyber Horizon",    "./Projects/CyberHorizon",    "3D Vulkan PBR + RT",   "Today, 08:05 PM", false, true,  0, 1 });
                        userProjects.push_back({ "Project Genesis",  "./Projects/ProjectGenesis",  "Sci-Fi Corridor Lab",  "Today, 08:08 PM", false, false, 1, 0 });
                        userProjects.push_back({ "Shattered Realms", "./Projects/ShatteredRealms", "Open World Terrain",   "Today, 03:09 PM", false, false, 2, 2 });
                    }

                    int cols = (contentW >= 820.0f) ? 3 : ((contentW >= 520.0f) ? 2 : 1);
                    float gap = 16.0f;
                    float cardW = (contentW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
                    float cardH = 204.0f;

                    std::string filterStr(hubSearchBuffer);
                    std::transform(filterStr.begin(), filterStr.end(), filterStr.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });

                    int drawn = 0;
                    for (int idx = 0; idx < static_cast<int>(userProjects.size()); ++idx) {
                        const auto& proj = userProjects[idx];
                        if (!filterStr.empty()) {
                            std::string low = proj.name;
                            std::transform(low.begin(), low.end(), low.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
                            if (low.find(filterStr) == std::string::npos) continue;
                        }

                        if (drawn % cols != 0) ImGui::SameLine(0.0f, gap);

                        bool isSel = (selectedProjectCard == idx);
                        ImVec2 cMin = ImGui::GetCursorScreenPos();
                        ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
                        ImDrawList* dl = ImGui::GetWindowDrawList();

                        ImGui::PushID(idx);
                        bool clicked = ImGui::InvisibleButton("##ProjCard", ImVec2(cardW, cardH));
                        bool dblClick = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                        bool hov = ImGui::IsItemHovered();
                        ImGui::PopID();

                        ImU32 bgCol = isSel ? C::ToU32(C::Hex(0x232018, 1.0f)) : C::ToU32(hov ? C::SurfaceL2 : C::SurfaceL1);
                        ImU32 brCol = isSel ? C::ToU32(C::GoldPrimary) : C::ToU32(hov ? C::GoldBorderSoft : C::BorderDefault);
                        dl->AddRectFilled(cMin, cMax, bgCol, 6.0f);

                        // Artwork Thumbnail inside card
                        ImVec2 artMin(cMin.x + 8.0f, cMin.y + 8.0f);
                        ImVec2 artMax(cMax.x - 8.0f, cMin.y + 132.0f);
                        DrawProjectCardArt(dl, artMin, artMax, proj.themeVariant);
                        dl->AddRect(artMin, artMax, C::ToU32(C::BorderSubtle), 4.0f);

                        // Title & timestamp
                        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                        dl->AddText(ImVec2(cMin.x + 12.0f, cMin.y + 144.0f), C::ToU32(C::TextPrimary), proj.name.c_str());
                        if (Theme::GetFonts().semibold) ImGui::PopFont();

                        char modBuf[128];
                        snprintf(modBuf, sizeof(modBuf), "Last modified: %s", proj.lastModified.c_str());
                        dl->AddText(ImVec2(cMin.x + 12.0f, cMin.y + 168.0f), C::ToU32(C::TextSecondary), modBuf);

                        dl->AddRect(cMin, cMax, brCol, 6.0f, 0, isSel ? 1.5f : 1.0f);

                        if (clicked) selectedProjectCard = idx;
                        if (dblClick) {
                            projectMode = proj.is2D ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                            std::filesystem::path mainScenePath = std::filesystem::path(proj.path) / "Scenes" / "Main.cogent";
                            if (!proj.path.empty()) {
                                sceneFilePath = mainScenePath.generic_string();
                            }
                            std::error_code ec;
                            if (!proj.path.empty() && std::filesystem::exists(mainScenePath, ec)) {
                                settings.pendingTemplateLoad = -1;
                                requestLoadScene = true;
                            } else {
                                settings.pendingTemplateLoad = proj.templateId;
                            }
                            currentState = AppState::EDITOR;
                            showCursor = true;
                        }
                        drawn++;
                    }
                } else if (selectedHubTab == 1) {
                    // --- TEMPLATES TAB ---
                    if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                    ImGui::TextColored(C::TextPrimary, "Project Starter Templates");
                    if (Theme::GetFonts().heading) ImGui::PopFont();
                    ImGui::TextColored(C::TextSecondary, "Click any template to launch a clean pre-configured scene immediately.");
                    ImGui::Dummy(ImVec2(0.0f, 12.0f));

                    struct TplInfo { const char* title; const char* desc; int id; int art; };
                    const TplInfo tpls[] = {
                        { "First Person Shooter", "Camera controller, PBR arena, Jolt Physics & lighting", 0, 1 },
                        { "Third Person Action",  "Humanoid skeleton rig, FootContact SFX & Wind Cape",    1, 0 },
                        { "Open World Terrain",   "129x129 Sculptable Terrain, Water Buoyancy & Wind",     2, 2 },
                        { "Blank PBR Scene",      "Clean Obsidian studio floor, Sun & RT Reflections",     3, 1 },
                        { "Blueprint & AI Sandbox","Visual Blueprints + 100-Agent NavGrid & CogentML",     4, 0 }
                    };

                    int cols = (contentW >= 780.0f) ? 3 : 2;
                    float gap = 14.0f;
                    float cw = (contentW - gap * (cols - 1)) / static_cast<float>(cols);
                    for (int i = 0; i < 5; ++i) {
                        if (i % cols != 0) ImGui::SameLine(0.0f, gap);
                        ImVec2 p0 = ImGui::GetCursorScreenPos();
                        ImVec2 p1(p0.x + cw, p0.y + 150.0f);
                        ImDrawList* dl = ImGui::GetWindowDrawList();
                        ImGui::PushID(500 + i);
                        bool clicked = ImGui::InvisibleButton("##TplBtn", ImVec2(cw, 150.0f));
                        bool hov = ImGui::IsItemHovered();
                        ImGui::PopID();
                        dl->AddRectFilled(p0, p1, C::ToU32(hov ? C::SurfaceL2 : C::SurfaceL1), 6.0f);
                        DrawProjectCardArt(dl, ImVec2(p0.x + 8, p0.y + 8), ImVec2(p1.x - 8, p0.y + 84), tpls[i].art);
                        dl->AddText(ImVec2(p0.x + 12, p0.y + 94), C::ToU32(hov ? C::GoldHover : C::TextPrimary), tpls[i].title);
                        dl->AddText(ImVec2(p0.x + 12, p0.y + 116), C::ToU32(C::TextSecondary), tpls[i].desc);
                        dl->AddRect(p0, p1, C::ToU32(hov ? C::GoldPrimary : C::BorderDefault), 6.0f, 0, hov ? 1.5f : 1.0f);
                        if (clicked) {
                            projectMode = ProjectMode::MODE_3D;
                            settings.pendingTemplateLoad = tpls[i].id;
                            currentState = AppState::EDITOR;
                            showCursor = true;
                        }
                    }
                } else if (selectedHubTab == 2) {
                    // --- BLUEPRINTS QUICK LAUNCH TAB ---
                    if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                    ImGui::TextColored(C::TextPrimary, "Visual Blueprints & Pure ML Starters");
                    if (Theme::GetFonts().heading) ImGui::PopFont();
                    ImGui::TextColored(C::TextSecondary, "Jump directly into the Blueprint & Code workspace with prebuilt graphs.");
                    ImGui::Dummy(ImVec2(0.0f, 12.0f));
                    if (Cogent::UI::PrimaryButton("Open Blueprint & Code Workspace", ImVec2(240.0f, 34.0f))) {
                        activeWorkspace = WorkspaceMode::BlueprintCode;
                        workspaceLayoutDirty = true;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                    }
                } else if (selectedHubTab == 3) {
                    // --- MARKETPLACE / BUILT-IN PLUGINS TAB ---
                    if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                    ImGui::TextColored(C::TextPrimary, "Built-In Modules & Starter Packs");
                    if (Theme::GetFonts().heading) ImGui::PopFont();
                    ImGui::TextColored(C::TextSecondary, "100% local built-in subsystems included in COGENT Engine %s.", COGENT_VERSION_TAG);
                    ImGui::Dummy(ImVec2(0.0f, 10.0f));
                    for (size_t i = 0; i < settings.plugins.size(); ++i) {
                        auto& pl = settings.plugins[i];
                        bool dummyMenu = false;
                        if (Cogent::UI::ComponentCardBegin(pl.id.c_str(), Icons::Layers, pl.name.c_str(), &pl.enabled, &dummyMenu, false)) {
                            ImGui::TextColored(C::TextSecondary, "%s  |  v%s", pl.category.c_str(), pl.version.c_str());
                            ImGui::TextWrapped("%s", pl.description.c_str());
                        }
                        Cogent::UI::ComponentCardEnd();
                    }
                } else if (selectedHubTab == 4) {
                    // --- LEARN & LIVE SHOWCASE TAB (Reuses LearnShowcasePanel cleanly!) ---
                    learnPanel.RenderContent(
                        true,
                        activeLearnDemo,
                        [&](Cogent::Editor::UI::LearnDemoId id) {
                            pendingLearnDemoLaunch = id;
                            projectMode = ProjectMode::MODE_3D;
                            currentState = AppState::EDITOR;
                            showCursor = true;
                        },
                        [&](int actionType) {
                            if (actionType == 3) selectedHubTab = 5;
                            else {
                                if (actionType == 1) { activeWorkspace = WorkspaceMode::BlueprintCode; workspaceLayoutDirty = true; }
                                if (actionType == 2) settings.pendingTemplateLoad = 4;
                                currentState = AppState::EDITOR;
                                showCursor = true;
                            }
                        },
                        [&]() {
                            requestResetLearnDemo = true;
                        }
                    );
                } else if (selectedHubTab == 5) {
                    // --- EMBEDDED ENGINE SETTINGS TAB ---
                    RenderSettingsContent(true);
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor();

    // Centered Modal Pop-Up: Create New Project (Reference Image #2)
    if (showNewProjectModal) {
        RenderNewProjectModal(currentState, projectMode, showCursor);
    }
}
