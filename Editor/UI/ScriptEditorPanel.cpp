#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ScriptEditorPanel.hpp"
#include "ThemeTokens.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cstring>
#include <cstdio>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

static int ResizeEditBufCallback(ImGuiInputTextCallbackData* data) {
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
        auto* buf = static_cast<std::vector<char>*>(data->UserData);
        buf->resize(static_cast<size_t>(data->BufTextLen) + 1024);
        data->Buf = buf->data();
    }
    return 0;
}

void ScriptEditorPanel::Init() {
    EnsureStarterScripts();
    RefreshScriptList();
    if (!OpenFile("Scripts/PatrolDemo.luau")) {
        LoadCodeBuffer("Scripts/PatrolDemo.luau",
            "-- COGENT Luau Script\nfunction onBeginPlay(self)\n    Debug.log(\"Hello from \" .. self:getName())\nend\n\nfunction onTick(self, dt: number, elapsed: number)\n    self:rotate(0, 0, 45 * dt)\nend\n",
            false);
    }
}

void ScriptEditorPanel::EnsureStarterScripts() {
    try {
        fs::create_directories("Scripts");
        const std::string starter = "Scripts/PatrolDemo.luau";
        if (!fs::exists(starter)) {
            std::ofstream out(starter);
            if (out.is_open()) {
                out << "-- COGENT Engine v3 — Luau High-Performance Script\n"
                    << "-- Attach this script to any Actor in Inspector -> Luau Script Component!\n\n"
                    << "function onBeginPlay(self)\n"
                    << "    local x, y, z = self:getPosition()\n"
                    << "    self.startX = x\n"
                    << "    self.startY = y\n"
                    << "    self.speed = 2.0\n"
                    << "    Debug.log(\"PatrolDemo started on \" .. self:getName())\n"
                    << "end\n\n"
                    << "function onTick(self, dt: number, elapsed: number)\n"
                    << "    -- Smooth patrol oscillation + spin\n"
                    << "    local x, y, z = self:getPosition()\n"
                    << "    local targetX = (self.startX or 0) + math.sin(elapsed * (self.speed or 2.0)) * 1.8\n"
                    << "    self:setPosition(targetX, y, z)\n"
                    << "    self:rotate(0, 0, 60.0 * dt)\n\n"
                    << "    -- Press SPACE for a live Jolt Physics jump impulse!\n"
                    << "    if Input.isKeyDown(\"SPACE\") then\n"
                    << "        self:addImpulse(0, 0, 1.5)\n"
                    << "    end\n"
                    << "end\n\n"
                    << "function onCollision(self, other: string, impact: number, cx: number, cy: number, cz: number)\n"
                    << "    if impact > 2.5 then\n"
                    << "        Debug.log(self:getName() .. \" hit \" .. other .. \" (impact=\" .. string.format(\"%.2f\", impact) .. \")\")\n"
                    << "    end\n"
                    << "end\n";
            }
        }
    } catch (...) {}
}

void ScriptEditorPanel::RefreshScriptList() {
    _discoveredScripts.clear();
    try {
        if (fs::exists("Scripts") && fs::is_directory("Scripts")) {
            for (const auto& e : fs::directory_iterator("Scripts")) {
                if (e.is_regular_file() && (e.path().extension() == ".luau" || e.path().extension() == ".lua")) {
                    _discoveredScripts.push_back("Scripts/" + e.path().filename().string());
                }
            }
            std::sort(_discoveredScripts.begin(), _discoveredScripts.end());
        }
    } catch (...) {}
}

void ScriptEditorPanel::SyncBufferFromCode() {
    size_t cap = std::max<size_t>(4096, _code.size() + 1024);
    _editBuf.assign(cap, '\0');
    if (!_code.empty()) {
        std::memcpy(_editBuf.data(), _code.data(), _code.size());
    }
}

void ScriptEditorPanel::SyncCodeFromBuffer() {
    if (!_editBuf.empty()) {
        _code = std::string(_editBuf.data());
    }
}

bool ScriptEditorPanel::OpenFile(const std::string& filepath) {
    std::ifstream in(filepath);
    if (!in.is_open()) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    _currentPath = filepath;
    _code = ss.str();
    SyncBufferFromCode();
    _dirty = false;
    _lastOk = true;
    _statusMsg = "Loaded " + filepath;
    return true;
}

void ScriptEditorPanel::LoadCodeBuffer(const std::string& filename, const std::string& code, bool markDirty) {
    _currentPath = filename;
    _code = code;
    SyncBufferFromCode();
    _dirty = markDirty;
    _statusMsg = markDirty ? "Generated from Blueprint (unsaved — click Save & Hot-Reload)" : ("Loaded " + filename);
}

bool ScriptEditorPanel::SaveCurrentFile() {
    SyncCodeFromBuffer();
    if (_currentPath.empty()) _currentPath = "Scripts/Untitled.luau";
    try {
        fs::path p(_currentPath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path());
    } catch (...) {}

    std::ofstream out(_currentPath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        _lastOk = false;
        _statusMsg = "Failed to write file: " + _currentPath;
        return false;
    }
    out << _code;
    out.close();
    _dirty = false;
    RefreshScriptList();

    if (onCompileAndReload) {
        std::string err;
        float ms = 0.0f;
        bool ok = onCompileAndReload(_currentPath, _code, err, ms);
        _lastOk = ok;
        _lastCompileMs = ms;
        if (ok) {
            char sb[128];
            snprintf(sb, sizeof(sb), "Compiled & Hot-Reloaded OK (%.2f ms)", ms);
            _statusMsg = sb;
            if (onNotify) onNotify("Luau Hot-Reloaded", _currentPath + " (" + std::string(sb) + ")", 0);
        } else {
            _statusMsg = "ERROR: " + err;
            if (onNotify) onNotify("Luau Compile Error", err, 2);
        }
        return ok;
    }

    _lastOk = true;
    _statusMsg = "Saved " + _currentPath;
    if (onNotify) onNotify("Script Saved", _currentPath, 0);
    return true;
}

void ScriptEditorPanel::RenderImGui() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Script Editor (.luau)", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float topBarH = 38.0f;
    const float statusH = 26.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // Ctrl+S inside Script Editor saves & hot-reloads instantly!
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
        SaveCurrentFile();
    }

    // --- TOP BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##LuauTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(14.0f, 9.0f));
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldPrimary, "LUAU");
        if (Theme::GetFonts().semibold) ImGui::PopFont();

        ImGui::SameLine(0.0f, 10.0f);
        ImGui::SetCursorPosY(6.0f);
        char pathBuf[160] = {};
        std::strncpy(pathBuf, _currentPath.c_str(), sizeof(pathBuf) - 1);
        ImGui::PushItemWidth(220.0f);
        if (ImGui::InputText("##LuauPath", pathBuf, sizeof(pathBuf))) {
            _currentPath = pathBuf;
            _dirty = true;
        }
        ImGui::PopItemWidth();

        if (_dirty) {
            ImGui::SameLine(0.0f, 6.0f);
            ImGui::SetCursorPosY(9.0f);
            ImGui::TextColored(C::GoldHover, "*");
        }

        float rightStart = std::max(ImGui::GetCursorPosX() + 14.0f, totalW - 364.0f);
        ImGui::SetCursorPos(ImVec2(rightStart, 6.0f));
        if (Theme::GoldCTAButton("Save & Hot-Reload", ImVec2(138.0f, 25.0f))) {
            SaveCurrentFile();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::GoldOutlineButton("Validate", ImVec2(76.0f, 25.0f), _lastOk)) {
            SyncCodeFromBuffer();
            if (onCompileAndReload) {
                std::string err;
                float ms = 0.0f;
                bool ok = onCompileAndReload(_currentPath, _code, err, ms);
                _lastOk = ok;
                _lastCompileMs = ms;
                _statusMsg = ok ? ("Bytecode OK (" + std::to_string(ms) + " ms)") : ("ERROR: " + err);
            }
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Open VS Code", ImVec2(104.0f, 25.0f))) {
            SaveCurrentFile();
#ifdef _WIN32
            std::string absPath = fs::absolute(_currentPath).string();
            std::string args = "\"" + absPath + "\"";
            ShellExecuteA(nullptr, "open", "code", args.c_str(), nullptr, SW_SHOWNORMAL);
#endif
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float bodyH = std::max(80.0f, totalH - topBarH - statusH);
    const float leftW = (totalW > 680.0f) ? 210.0f : 0.0f;
    const float edW   = std::max(120.0f, totalW - leftW);

    // --- LEFT SIDEBAR: SCRIPTS BROWSER & API QUICK REF ---
    if (leftW > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 10.0f));
        ImGui::BeginChild("##LuauFiles", ImVec2(leftW, bodyH), true);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Scripts Explorer");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Separator();

            if (Theme::SecondaryButton("Refresh", ImVec2(-1.0f, 22.0f))) RefreshScriptList();
            ImGui::Dummy(ImVec2(0, 4));

            for (const auto& s : _discoveredScripts) {
                bool sel = (_currentPath == s);
                if (sel) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                std::string shortName = fs::path(s).filename().string();
                if (ImGui::Selectable(shortName.c_str(), sel)) {
                    OpenFile(s);
                }
                if (sel) ImGui::PopStyleColor();
            }

            ImGui::Dummy(ImVec2(0, 8));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 4));
            ImGui::PushItemWidth(-1.0f);
            ImGui::InputTextWithHint("##NewLuau", "MyScript.luau", _newScriptName, sizeof(_newScriptName));
            ImGui::PopItemWidth();
            if (Theme::GoldOutlineButton("+ New .luau Script", ImVec2(-1.0f, 24.0f), false)) {
                std::string fn(_newScriptName);
                if (!fn.empty()) {
                    if (fn.size() < 5 || fn.substr(fn.size() - 5) != ".luau") fn += ".luau";
                    std::string full = "Scripts/" + fn;
                    LoadCodeBuffer(full,
                        "-- " + fn + " (COGENT Luau Script)\n\n"
                        "function onBeginPlay(self)\n"
                        "    Debug.log(\"Initialized: \" .. self:getName())\n"
                        "end\n\n"
                        "function onTick(self, dt: number, elapsed: number)\n"
                        "    self:rotate(0, 0, 45.0 * dt)\n"
                        "end\n",
                        true);
                    SaveCurrentFile();
                }
            }

            ImGui::Dummy(ImVec2(0, 10));
            if (ImGui::CollapsingHeader("Luau API Quick Ref", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::GoldHover, "Actor (self):");
                ImGui::TextColored(C::TextMuted, "  self:getPosition()");
                ImGui::TextColored(C::TextMuted, "  self:setPosition(x,y,z)");
                ImGui::TextColored(C::TextMuted, "  self:addOffset(dx,dy,dz)");
                ImGui::TextColored(C::TextMuted, "  self:rotate(rx,ry,rz)");
                ImGui::TextColored(C::TextMuted, "  self:setColor(r,g,b)");
                ImGui::TextColored(C::TextMuted, "  self:addImpulse(x,y,z)");
                ImGui::TextColored(C::TextMuted, "  self:setVelocity(x,y,z)");
                ImGui::Dummy(ImVec2(0, 4));
                ImGui::TextColored(C::GoldHover, "Globals:");
                ImGui::TextColored(C::TextMuted, "  Input.isKeyDown(\"W\")");
                ImGui::TextColored(C::TextMuted, "  Input.getAxis(\"Horizontal\")");
                ImGui::TextColored(C::TextMuted, "  Physics.raycast(...)");
                ImGui::TextColored(C::TextMuted, "  Scene.spawn(\"Cube\",x,y,z)");
                ImGui::TextColored(C::TextMuted, "  Debug.log / Debug.toast");
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    }

    // --- CODE EDITOR AREA (Monospace Consolas + Obsidian Base) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##LuauCodeArea", ImVec2(edW, bodyH), false);
    {
        if (_editBuf.empty()) SyncBufferFromCode();

        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImGui::PushStyleColor(ImGuiCol_FrameBg, C::BgCanvas);
        ImGui::PushStyleColor(ImGuiCol_Text, C::TextPrimary);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(14.0f, 10.0f));
        if (ImGui::InputTextMultiline(
                "##LuauSourceEdit",
                _editBuf.data(),
                _editBuf.size(),
                ImVec2(edW, bodyH),
                ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize,
                ResizeEditBufCallback,
                &_editBuf))
        {
            _dirty = true;
        }
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        if (Theme::GetFonts().mono) ImGui::PopFont();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // --- BOTTOM STATUS BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##LuauStatus", ImVec2(totalW, statusH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::SetCursorPos(ImVec2(12.0f, 5.0f));
        ImVec4 stCol = _lastOk ? ImVec4(0.38f, 0.85f, 0.56f, 1.0f) : ImVec4(0.95f, 0.38f, 0.38f, 1.0f);
        ImGui::TextColored(stCol, "%s", _statusMsg.c_str());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
