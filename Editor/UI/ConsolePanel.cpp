#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "../EditorUI.hpp"
#include "ThemeComponents.hpp"
#include <algorithm>
#include <cctype>

namespace C     = Cogent::UI::Colors;
namespace Icons = Cogent::UI::Icons;
namespace Theme = Cogent::Editor::Theme;

void EditorUI::RenderConsole() {
    ImGui::SetNextWindowSizeConstraints(ImVec2(280.0f, 120.0f), ImVec2(FLT_MAX, FLT_MAX));
    if (!ImGui::Begin("Console", &settings.panelConsole, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        return;
    }

    std::lock_guard<std::mutex> lock(consoleLogsMutex);

    static int logLevelFilter = 0; // 0=All, 1=Info, 2=Warn, 3=Error
    static char logSearch[128] = "";
    static bool autoScroll = true;

    const char* lvls[4] = { "All", "Info", "Warn", "Error" };
    for (int i = 0; i < 4; ++i) {
        if (i > 0) ImGui::SameLine(0.0f, 4.0f);
        if (Cogent::UI::PresetChip(lvls[i], logLevelFilter == i)) logLevelFilter = i;
    }
    ImGui::SameLine(0.0f, 8.0f);
    ImGui::SetNextItemWidth(std::clamp(ImGui::GetContentRegionAvail().x - 148.0f, 80.0f, 220.0f));
    ImGui::InputTextWithHint("##ConSearch", "\xEE\x9C\xA1  Filter logs...", logSearch, sizeof(logSearch));
    ImGui::SameLine(0.0f, 8.0f);
    if (Cogent::UI::SecondaryButton("Clear", ImVec2(56.0f, 22.0f))) consoleLogs.clear();
    ImGui::SameLine(0.0f, 6.0f);
    ImGui::TextColored(C::TextMuted, "(%zu)", consoleLogs.size());
    ImGui::Separator();

    std::string q(logSearch);
    for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##ConsoleScroll", ImVec2(0.0f, ImGui::GetContentRegionAvail().y), true, ImGuiWindowFlags_AlwaysVerticalScrollbar);
    if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);

    for (const auto& log : consoleLogs) {
        bool isErr  = (log.find("[ERROR]") != std::string::npos || log.find("[FATAL]") != std::string::npos);
        bool isWarn = (log.find("[WARN]")  != std::string::npos);
        if (logLevelFilter == 1 && (isErr || isWarn)) continue;
        if (logLevelFilter == 2 && !isWarn) continue;
        if (logLevelFilter == 3 && !isErr) continue;

        if (!q.empty()) {
            std::string low = log;
            for (char& ch : low) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (low.find(q) == std::string::npos) continue;
        }

        ImVec4 col = isErr ? C::Danger : (isWarn ? C::Warning : C::TextSecondary);
        if (log.find("PASS") != std::string::npos || log.find("Ready") != std::string::npos) col = C::Success;
        ImGui::PushStyleColor(ImGuiCol_Text, col);
        ImGui::TextWrapped("%s", log.c_str());
        ImGui::PopStyleColor();
    }

    if (autoScroll && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 8.0f) {
        ImGui::SetScrollHereY(1.0f);
    }
    if (Theme::GetFonts().mono) ImGui::PopFont();
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
}
