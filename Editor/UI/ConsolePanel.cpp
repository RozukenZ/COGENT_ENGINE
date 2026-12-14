#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <unordered_map>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

// ============================================================================
// [FIX-06] UNITY-STYLE GAME ENGINE CONSOLE
// - Channel separation: Game / Script (ON), Editor (ON), Engine/System (OFF by default!)
// - Collapse duplicate messages with live count badges (e.g. x42)
// - Clear on Play + Level Counters (Info / Warn / Error) + Detail Inspection Pane
// ============================================================================
void EditorUI::RenderConsole() {
    ImGui::SetNextWindowSizeConstraints(ImVec2(320.0f, 130.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Console", &settings.panelConsole, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    static bool showGameCh   = true;  // Luau print(), Blueprint Print, gameplay & script errors
    static bool showEditorCh = true;  // Scene save/load, asset import/create, editor actions
    static bool showSystemCh = false; // Low-level Vulkan/GBuffer/Shader startup logs (hidden by default!)
    static bool showInfo     = true;
    static bool showWarn     = true;
    static bool showErr      = true;
    static bool collapseMode = true;
    static bool clearOnPlay  = true;
    static bool autoScroll   = true;
    static bool wasPlayingPrev = false;
    static char logSearch[128] = "";
    static int  selectedRowIdx = -1;

    std::lock_guard<std::mutex> lock(consoleLogsMutex);

    // Clear Game/Script channel automatically when entering Play Mode (if Clear on Play is ON)
    if (isPlaying && !wasPlayingPrev && clearOnPlay) {
        structuredConsoleLogs.erase(
            std::remove_if(structuredConsoleLogs.begin(), structuredConsoleLogs.end(),
                           [](const ConsoleEntry& e) { return e.channel == 0; }),
            structuredConsoleLogs.end());
        selectedRowIdx = -1;
    }
    wasPlayingPrev = isPlaying;

    // Count levels across currently enabled channels
    int cntInfo = 0, cntWarn = 0, cntErr = 0;
    auto channelAllowed = [&](uint8_t ch) {
        if (ch == 0) return showGameCh;
        if (ch == 1) return showEditorCh;
        return showSystemCh;
    };
    for (const auto& e : structuredConsoleLogs) {
        if (!channelAllowed(e.channel)) continue;
        if (e.level == 0) cntInfo++;
        else if (e.level == 1) cntWarn++;
        else cntErr++;
    }

    // 1. Top Toolbar: Clear | Collapse | Clear on Play | Channels | Search | Level Counters
    if (Cogent::UI::SecondaryButton("Clear", ImVec2(50.0f, 22.0f))) {
        structuredConsoleLogs.erase(
            std::remove_if(structuredConsoleLogs.begin(), structuredConsoleLogs.end(),
                           [&](const ConsoleEntry& e) { return channelAllowed(e.channel); }),
            structuredConsoleLogs.end());
        selectedRowIdx = -1;
    }
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip("Collapse", collapseMode)) collapseMode = !collapseMode;
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip("Clear on Play", clearOnPlay)) clearOnPlay = !clearOnPlay;

    ImGui::SameLine(0.0f, 10.0f);
    ImGui::TextColored(C::BorderDefault, "|");
    ImGui::SameLine(0.0f, 8.0f);

    if (Cogent::UI::PresetChip("Game / Script", showGameCh)) showGameCh = !showGameCh;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Luau print(), Blueprint logs, script errors & runtime events");
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip("Editor", showEditorCh)) showEditorCh = !showEditorCh;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Scene save/load, asset imports, spawns & editor actions");
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip("System", showSystemCh)) showSystemCh = !showSystemCh;
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("Low-level Vulkan, GBuffer, shader & engine startup diagnostics (OFF by default)");

    ImGui::SameLine(0.0f, 10.0f);
    float searchW = std::clamp(ImGui::GetContentRegionAvail().x - 215.0f, 70.0f, 200.0f);
    if (searchW >= 70.0f) {
        ImGui::SetNextItemWidth(searchW);
        ImGui::InputTextWithHint("##ConSearch", "\xEE\x9C\xA1  Filter...", logSearch, sizeof(logSearch));
        ImGui::SameLine(0.0f, 8.0f);
    }

    char lblInfo[32], lblWarn[32], lblErr[32];
    snprintf(lblInfo, sizeof(lblInfo), "I:%d", cntInfo);
    snprintf(lblWarn, sizeof(lblWarn), "W:%d", cntWarn);
    snprintf(lblErr,  sizeof(lblErr),  "E:%d", cntErr);
    if (Cogent::UI::PresetChip(lblInfo, showInfo)) showInfo = !showInfo;
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip(lblWarn, showWarn)) showWarn = !showWarn;
    ImGui::SameLine(0.0f, 4.0f);
    if (Cogent::UI::PresetChip(lblErr,  showErr))  showErr  = !showErr;

    ImGui::Separator();

    // Build filtered + optionally collapsed display rows (reuse static vector to avoid per-frame allocs!)
    struct DisplayRow {
        const ConsoleEntry* entry = nullptr;
        int count = 1;
    };
    static std::vector<DisplayRow> rows;
    rows.clear();

    std::string q(logSearch);
    for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    auto matchesFilter = [&](const ConsoleEntry& e) -> bool {
        if (!channelAllowed(e.channel)) return false;
        if (e.level == 0 && !showInfo) return false;
        if (e.level == 1 && !showWarn) return false;
        if (e.level >= 2 && !showErr)  return false;
        if (!q.empty()) {
            std::string low = e.message;
            for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (low.find(q) == std::string::npos) return false;
        }
        return true;
    };

    if (collapseMode) {
        std::unordered_map<std::string, size_t> seen;
        seen.reserve(structuredConsoleLogs.size());
        for (const auto& e : structuredConsoleLogs) {
            if (!matchesFilter(e)) continue;
            std::string key;
            key.reserve(e.message.size() + 4);
            key.push_back(static_cast<char>('0' + e.channel));
            key.push_back(static_cast<char>('0' + e.level));
            key.append(e.message);
            auto it = seen.find(key);
            if (it != seen.end()) {
                rows[it->second].count++;
                rows[it->second].entry = &e; // Keep latest timestamp
            } else {
                seen.emplace(std::move(key), rows.size());
                rows.push_back({ &e, 1 });
            }
        }
    } else {
        for (const auto& e : structuredConsoleLogs) {
            if (!matchesFilter(e)) continue;
            rows.push_back({ &e, 1 });
        }
    }

    if (selectedRowIdx >= static_cast<int>(rows.size())) selectedRowIdx = -1;

    // 2. Log List + Optional Detail Pane + [FIX-64] Interactive CVar Command Bar
    const float cmdBarH = 32.0f;
    const float totalAvailH = ImGui::GetContentRegionAvail().y - cmdBarH;
    const float detailH = (selectedRowIdx >= 0 && totalAvailH > 110.0f) ? std::min(72.0f, totalAvailH * 0.34f) : 0.0f;
    const float listH   = std::max(40.0f, totalAvailH - detailH - (detailH > 0.0f ? 6.0f : 0.0f));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##ConsoleScroll", ImVec2(0.0f, listH), true, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);

    if (rows.empty()) {
        ImGui::SetCursorPos(ImVec2(12.0f, 14.0f));
        ImGui::TextColored(C::TextMuted, "Game Console ready - Luau print(), Blueprint logs, script errors, and editor events appear here.");
        ImGui::SetCursorPosX(12.0f);
        ImGui::TextColored(C::TextMuted, "Tip: Enable the 'System' chip above only if you want low-level Vulkan/engine startup logs.");
    } else {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        const float rowW = ImGui::GetContentRegionAvail().x;
        for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
            const ConsoleEntry& e = *rows[i].entry;
            const int cnt = rows[i].count;
            const bool isSel = (selectedRowIdx == i);

            ImVec4 lvlCol = (e.level >= 2) ? C::Danger : ((e.level == 1) ? C::Warning : C::TextPrimary);
            const char* chTag = (e.channel == 0) ? "[GAME]" : ((e.channel == 1) ? "[EDIT]" : "[SYS]");
            ImVec4 chCol = (e.channel == 0) ? C::GoldPrimary : ((e.channel == 1) ? C::InfoCyan : C::TextMuted);
            if (e.level == 0 && (e.message.find("PASS") != std::string::npos || e.message.find("Started") != std::string::npos)) {
                lvlCol = C::Success;
            }

            ImGui::PushID(i);
            ImVec2 r0 = ImGui::GetCursorScreenPos();
            bool clicked = ImGui::Selectable("##LogRow", isSel, ImGuiSelectableFlags_AllowOverlap, ImVec2(rowW, 20.0f));
            if (clicked) selectedRowIdx = i;

            // Render clean structured columns inside the row
            float cx = r0.x + 6.0f;
            float cy = r0.y + 2.0f;
            dl->AddText(ImVec2(cx, cy), C::ToU32(C::TextMuted), e.timestamp.c_str());
            cx += 62.0f;
            dl->AddText(ImVec2(cx, cy), C::ToU32(chCol), chTag);
            cx += 52.0f;

            // Reserve space on right for collapse badge if count > 1
            float badgeReserve = (cnt > 1) ? 48.0f : 6.0f;
            float maxMsgW = std::max(40.0f, (r0.x + rowW - badgeReserve) - cx);
            ImVec2 clipMax(cx + maxMsgW, r0.y + 20.0f);
            dl->PushClipRect(ImVec2(cx, r0.y), clipMax, true);
            dl->AddText(ImVec2(cx, cy), C::ToU32(lvlCol), e.message.c_str());
            dl->PopClipRect();

            if (cnt > 1) {
                char badge[24];
                snprintf(badge, sizeof(badge), "x%d", cnt);
                ImVec2 bsz = ImGui::CalcTextSize(badge);
                ImVec2 b1(r0.x + rowW - 6.0f, r0.y + 18.0f);
                ImVec2 b0(b1.x - bsz.x - 10.0f, r0.y + 2.0f);
                dl->AddRectFilled(b0, b1, C::ToU32(e.level >= 2 ? C::Danger : (e.level == 1 ? C::Warning : C::SurfaceL2)), 8.0f);
                dl->AddText(ImVec2(b0.x + 5.0f, b0.y + 1.0f), C::ToU32(e.level >= 1 ? C::BgCanvas : C::GoldHover), badge);
            }
            ImGui::PopID();
        }
    }

    if (autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    if (Theme::GetFonts().mono) ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // 3. Selected Log Detail Pane (with Copy button!)
    if (detailH > 0.0f && selectedRowIdx >= 0 && selectedRowIdx < static_cast<int>(rows.size())) {
        const ConsoleEntry& sel = *rows[selectedRowIdx].entry;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("##ConsoleDetail", ImVec2(0.0f, detailH), true);
        if (Cogent::UI::SecondaryButton("Copy", ImVec2(52.0f, 20.0f))) {
            ImGui::SetClipboardText(sel.message.c_str());
        }
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::TextColored(C::TextMuted, "[%s] %s", sel.timestamp.c_str(),
            sel.channel == 0 ? "Game / Script" : (sel.channel == 1 ? "Editor" : "Engine / System"));
        ImGui::Separator();
        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImGui::TextWrapped("%s", sel.message.c_str());
        if (Theme::GetFonts().mono) ImGui::PopFont();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    // 4. [FIX-64] Interactive Console Command & CVar Input Bar with Prefix Autocomplete
    {
        static char cvarInput[256] = "";
        ImGui::Dummy(ImVec2(0.0f, 2.0f));
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(C::GoldPrimary, ">");
        ImGui::SameLine(0.0f, 6.0f);

        auto pushConsoleMsg = [&](const std::string& msg, uint8_t lvl) {
            ConsoleEntry ce{};
            ce.channel   = 1;
            ce.level     = lvl;
            ce.timestamp = "CVAR";
            ce.message   = msg;
            structuredConsoleLogs.push_back(std::move(ce));
            if (structuredConsoleLogs.size() > 600) {
                structuredConsoleLogs.erase(structuredConsoleLogs.begin(), structuredConsoleLogs.begin() + 100);
            }
        };

        // Reserve room for autocomplete chips when user is typing a CVar prefix
        std::vector<std::string> completions;
        if (cvarSystem && cvarInput[0] != '\0' && std::strchr(cvarInput, ' ') == nullptr) {
            completions = cvarSystem->findCompletions(cvarInput, 4);
        }
        float chipsW = completions.empty() ? 0.0f : std::min(320.0f, static_cast<float>(completions.size()) * 86.0f);
        float inputW = std::max(140.0f, ImGui::GetContentRegionAvail().x - 58.0f - chipsW);
        ImGui::SetNextItemWidth(inputW);
        bool submitted = ImGui::InputTextWithHint("##CVarCmdIn",
            "CVar command (e.g. r.wireframe 1, r.tonemapper 1, time.scale 0.5, stat.fps, help)...",
            cvarInput, sizeof(cvarInput), ImGuiInputTextFlags_EnterReturnsTrue);

        if (!completions.empty()) {
            for (size_t ci = 0; ci < completions.size(); ++ci) {
                ImGui::SameLine(0.0f, 4.0f);
                ImGui::PushID(static_cast<int>(6400 + ci));
                if (Cogent::UI::PresetChip(completions[ci].c_str(), false)) {
                    snprintf(cvarInput, sizeof(cvarInput), "%s ", completions[ci].c_str());
                }
                ImGui::PopID();
            }
        }

        ImGui::SameLine(0.0f, 4.0f);
        if (Cogent::UI::OutlineButton("Run", ImVec2(48.0f, 22.0f), false)) {
            submitted = true;
        }
        if (submitted && cvarInput[0] != '\0') {
            std::string cmdStr(cvarInput);
            pushConsoleMsg("> " + cmdStr, 0);
            if (cvarSystem) {
                auto res = cvarSystem->executeCommand(cmdStr);
                if (!res.output.empty()) {
                    pushConsoleMsg(res.output, res.ok ? 0 : 1);
                }
            }
            cvarInput[0] = '\0';
        }
    }

    ImGui::End();
}
