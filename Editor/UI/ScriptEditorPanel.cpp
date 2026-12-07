#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ScriptEditorPanel.hpp"
#include "ThemeTokens.hpp"
#include <filesystem>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <unordered_set>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

namespace {

// [FIX-28] VS Code Dark+ / Obsidian Gold-Accented Luau Syntax Color Palette
enum class LuauTokKind : uint8_t {
    Plain = 0,
    Keyword,
    Constant,
    TypeName,
    BuiltinGlobal,
    FunctionName,
    StringLit,
    NumberLit,
    Comment,
    Punctuation
};

ImU32 ColorForLuauToken(LuauTokKind kind) {
    switch (kind) {
        case LuauTokKind::Keyword:       return IM_COL32(204, 134, 214, 255); // Purple-Violet (#CC86D6)
        case LuauTokKind::Constant:      return IM_COL32( 86, 156, 214, 255); // Sky Blue      (#569CD6)
        case LuauTokKind::TypeName:      return IM_COL32( 78, 201, 176, 255); // Teal          (#4EC9B0)
        case LuauTokKind::BuiltinGlobal: return IM_COL32(232, 194, 102, 255); // Warm Gold     (#E8C266)
        case LuauTokKind::FunctionName:  return IM_COL32(220, 220, 170, 255); // Soft Yellow   (#DCDCAA)
        case LuauTokKind::StringLit:     return IM_COL32(206, 145, 120, 255); // Peach Orange  (#CE9178)
        case LuauTokKind::NumberLit:     return IM_COL32(181, 206, 168, 255); // Mint Green    (#B5CEA8)
        case LuauTokKind::Comment:       return IM_COL32(106, 153,  85, 255); // Olive Green   (#6A9955)
        case LuauTokKind::Punctuation:   return IM_COL32(188, 194, 204, 255); // Crisp Silver  (#BCC2CC)
        default:                         return IM_COL32(226, 230, 238, 255); // Clean Light   (#E2E6EE)
    }
}

LuauTokKind ClassifyLuauIdent(const std::string& word, bool followedByCall) {
    static const std::unordered_set<std::string> kKeywords = {
        "local", "function", "end", "if", "then", "else", "elseif",
        "for", "in", "do", "while", "repeat", "until", "return",
        "break", "continue", "and", "or", "not", "type", "export"
    };
    static const std::unordered_set<std::string> kConstants = {
        "true", "false", "nil", "self"
    };
    static const std::unordered_set<std::string> kTypes = {
        "number", "string", "boolean", "any", "void", "table", "vector", "unknown", "never"
    };
    static const std::unordered_set<std::string> kBuiltins = {
        "Debug", "Input", "Physics", "Scene", "Audio", "Anim", "VFX",
        "math", "string", "table", "bit32", "utf8", "coroutine", "os",
        "print", "warn", "error", "assert", "tostring", "tonumber",
        "pairs", "ipairs", "next", "type", "typeof", "select", "pcall", "xpcall"
    };
    if (kKeywords.count(word))  return LuauTokKind::Keyword;
    if (kConstants.count(word)) return LuauTokKind::Constant;
    if (kTypes.count(word))     return LuauTokKind::TypeName;
    if (kBuiltins.count(word))  return LuauTokKind::BuiltinGlobal;
    if (followedByCall)         return LuauTokKind::FunctionName;
    return LuauTokKind::Plain;
}

// Draw a VS Code-style red wavy squiggle underline (~ ~ ~) across [x0..x1] at baseline y
void DrawWavySquiggle(ImDrawList* dl, float x0, float x1, float y, ImU32 col) {
    const float step = 3.2f;
    const float amp  = 1.65f;
    float x = x0;
    bool up = true;
    while (x < x1) {
        float nx = std::min(x + step, x1);
        float y0 = up ? (y - amp) : (y + amp);
        float y1 = up ? (y + amp) : (y - amp);
        dl->AddLine(ImVec2(x, y0), ImVec2(nx, y1), col, 1.35f);
        x = nx;
        up = !up;
    }
}

// Tokenize & draw a single Luau source line onto ImDrawList with exact font advance alignment
void DrawHighlightedLuauLine(ImDrawList* dl, ImFont* font, float fontSize, ImVec2 origin,
                             const char* lineStart, const char* lineEnd, bool& inBlockComment) {
    float x = origin.x;
    const char* p = lineStart;

    auto emitRun = [&](const char* a, const char* b, LuauTokKind kind) {
        if (a >= b) return;
        dl->AddText(font, fontSize, ImVec2(x, origin.y), ColorForLuauToken(kind), a, b);
        x += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, a, b).x;
    };

    while (p < lineEnd) {
        // Multi-line block comment continuation --[[ ... ]]
        if (inBlockComment) {
            const char* close = p;
            while (close + 1 < lineEnd && !(close[0] == ']' && close[1] == ']')) ++close;
            if (close + 1 < lineEnd) {
                emitRun(p, close + 2, LuauTokKind::Comment);
                p = close + 2;
                inBlockComment = false;
            } else {
                emitRun(p, lineEnd, LuauTokKind::Comment);
                p = lineEnd;
            }
            continue;
        }

        // Whitespace (preserve exact tab/space advance!)
        if (*p == ' ' || *p == '\t') {
            const char* ws = p;
            while (p < lineEnd && (*p == ' ' || *p == '\t')) ++p;
            x += font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, ws, p).x;
            continue;
        }

        // Line comment -- or block comment --[[
        if (*p == '-' && (p + 1 < lineEnd) && p[1] == '-') {
            if (p + 3 < lineEnd && p[2] == '[' && p[3] == '[') {
                inBlockComment = true;
                const char* close = p + 4;
                while (close + 1 < lineEnd && !(close[0] == ']' && close[1] == ']')) ++close;
                if (close + 1 < lineEnd) {
                    emitRun(p, close + 2, LuauTokKind::Comment);
                    p = close + 2;
                    inBlockComment = false;
                } else {
                    emitRun(p, lineEnd, LuauTokKind::Comment);
                    p = lineEnd;
                }
            } else {
                emitRun(p, lineEnd, LuauTokKind::Comment);
                p = lineEnd;
            }
            continue;
        }

        // String literal "..." or '...' or `...`
        if (*p == '"' || *p == '\'' || *p == '`') {
            char quote = *p;
            const char* s = p++;
            while (p < lineEnd) {
                if (*p == '\\' && p + 1 < lineEnd) { p += 2; continue; }
                if (*p == quote) { ++p; break; }
                ++p;
            }
            emitRun(s, p, LuauTokKind::StringLit);
            continue;
        }

        // Numeric literal (decimal, float, hex 0x..., binary 0b...)
        if (std::isdigit(static_cast<unsigned char>(*p)) ||
            (*p == '.' && p + 1 < lineEnd && std::isdigit(static_cast<unsigned char>(p[1])))) {
            const char* s = p++;
            while (p < lineEnd && (std::isalnum(static_cast<unsigned char>(*p)) || *p == '.' || *p == '_')) ++p;
            emitRun(s, p, LuauTokKind::NumberLit);
            continue;
        }

        // Identifier / Keyword / Type / Function Call
        if (std::isalpha(static_cast<unsigned char>(*p)) || *p == '_') {
            const char* s = p++;
            while (p < lineEnd && (std::isalnum(static_cast<unsigned char>(*p)) || *p == '_')) ++p;
            const char* look = p;
            while (look < lineEnd && (*look == ' ' || *look == '\t')) ++look;
            bool isCall = (look < lineEnd && (*look == '(' || *look == '{' || *look == '"'));
            std::string word(s, static_cast<size_t>(p - s));
            emitRun(s, p, ClassifyLuauIdent(word, isCall));
            continue;
        }

        // Operators & punctuation
        const char* s = p++;
        emitRun(s, p, LuauTokKind::Punctuation);
    }
}

} // anonymous namespace

struct EditCallbackCtx {
    std::vector<char>* buf = nullptr;
    int cursorPos = 0;
};

static int ResizeEditBufCallback(ImGuiInputTextCallbackData* data) {
    auto* ctx = static_cast<EditCallbackCtx*>(data->UserData);
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize && ctx && ctx->buf) {
        ctx->buf->resize(static_cast<size_t>(data->BufTextLen) + 1024);
        data->Buf = ctx->buf->data();
    }
    if (ctx) {
        ctx->cursorPos = data->CursorPos;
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
    _diagPending = true;
    _diagDebounceTimer = 0.0f;
    return true;
}

void ScriptEditorPanel::RequestOpenFile(const std::string& filepath) {
    if (filepath == _currentPath) return;
    if (_dirty) {
        _pendingOpenFile = filepath;
        _openUnsavedModal = true;
    } else {
        OpenFile(filepath);
    }
}

void ScriptEditorPanel::RunDiagnosticsNow() {
    SyncCodeFromBuffer();
    _diagPending = false;
    if (onValidateOnly) {
        float ms = 0.0f;
        bool ok = onValidateOnly(_currentPath, _code, _diagnostics, ms);
        _lastOk = ok;
        _lastCompileMs = ms;
        if (ok) {
            char sb[128];
            snprintf(sb, sizeof(sb), "0 Errors  |  Bytecode Valid (%.2f ms)", ms);
            _statusMsg = sb;
        } else if (!_diagnostics.empty()) {
            char sb[256];
            snprintf(sb, sizeof(sb), "%zu Error(s)  |  Line %d: %s",
                     _diagnostics.size(), _diagnostics[0].line, _diagnostics[0].message.c_str());
            _statusMsg = sb;
        }
    }
}

void ScriptEditorPanel::LoadCodeBuffer(const std::string& filename, const std::string& code, bool markDirty) {
    _currentPath = filename;
    _code = code;
    SyncBufferFromCode();
    _dirty = markDirty;
    _statusMsg = markDirty ? "Generated from Blueprint (unsaved — click Save & Hot-Reload)" : ("Loaded " + filename);
    _diagPending = true;
    _diagDebounceTimer = 0.0f;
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
        // Refresh full AST diagnostics list so red squiggles stay in sync with saved file!
        if (onValidateOnly) {
            float dMs = 0.0f;
            onValidateOnly(_currentPath, _code, _diagnostics, dMs);
        }
        _lastOk = ok;
        _lastCompileMs = ms;
        if (ok) {
            _diagnostics.clear();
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

    const float topBarH   = 38.0f;
    const float statusH   = 26.0f;
    const float problemsH = (_showProblemsPanel && !_diagnostics.empty())
        ? std::min(130.0f, 30.0f + 22.0f * static_cast<float>(_diagnostics.size()))
        : 0.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // [FIX-28] Live 250ms Debounced Read-Only Luau Diagnostics (0 Play-Mode mutation!)
    if (_diagPending) {
        _diagDebounceTimer -= ImGui::GetIO().DeltaTime;
        if (_diagDebounceTimer <= 0.0f) {
            RunDiagnosticsNow();
        }
    }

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
            /* [OLD CODE - Mutated Play Mode VM via hotReloadScript() when pressing Validate!]
            SyncCodeFromBuffer();
            if (onCompileAndReload) {
                std::string err;
                float ms = 0.0f;
                bool ok = onCompileAndReload(_currentPath, _code, err, ms);
                _lastOk = ok;
                _lastCompileMs = ms;
                _statusMsg = ok ? ("Bytecode OK (" + std::to_string(ms) + " ms)") : ("ERROR: " + err);
            }
            */
            RunDiagnosticsNow();
            _showProblemsPanel = true;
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

    const float bodyH = std::max(80.0f, totalH - topBarH - statusH - problemsH);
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
                    RequestOpenFile(s);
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

    // --- CODE EDITOR AREA (FIX-28: Syntax-Highlighted Luau Overlay + Line Gutter + Red Wavy Squiggles!) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##LuauCodeArea", ImVec2(edW, bodyH), false, ImGuiWindowFlags_AlwaysVerticalScrollbar | ImGuiWindowFlags_HorizontalScrollbar);
    {
        if (_editBuf.empty()) SyncBufferFromCode();

        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImFont* font     = ImGui::GetFont();
        float   fontSize = ImGui::GetFontSize();
        float   lineH    = ImGui::GetTextLineHeight();
        const float gutterW = 48.0f;
        const float padX    = 10.0f;
        const float padY    = 10.0f;

        // Split buffer into line slices (zero heap copies per line!)
        const char* bufPtr = _editBuf.data();
        const size_t bufLen = std::strlen(bufPtr);
        struct LineSlice { const char* start; const char* end; };
        std::vector<LineSlice> lines;
        lines.reserve(128);
        const char* cur = bufPtr;
        const char* bufEnd = bufPtr + bufLen;
        while (cur <= bufEnd) {
            const char* nl = static_cast<const char*>(std::memchr(cur, '\n', static_cast<size_t>(bufEnd - cur)));
            const char* le = nl ? nl : bufEnd;
            const char* cleanEnd = (le > cur && *(le - 1) == '\r') ? (le - 1) : le;
            lines.push_back({ cur, cleanEnd });
            if (!nl) break;
            cur = nl + 1;
        }
        if (lines.empty()) lines.push_back({ bufPtr, bufPtr });

        // Handle jump-to-line click from Problems panel
        if (_scrollToLine >= 1) {
            float targetY = std::max(0.0f, static_cast<float>(_scrollToLine - 3) * lineH);
            ImGui::SetScrollY(targetY);
            _scrollToLine = -1;
        }

        // Compute full virtual canvas height so InputTextMultiline never scrolls internally -> 100% pixel-locked overlay!
        float maxLineW = edW - gutterW - 24.0f;
        for (const auto& ls : lines) {
            float lw = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, ls.start, ls.end).x + padX * 2.0f + 40.0f;
            if (lw > maxLineW) maxLineW = lw;
        }
        const float contentH = std::max(bodyH - 4.0f, static_cast<float>(lines.size() + 8) * lineH + padY * 2.0f);
        const float inputW   = std::max(edW - gutterW - 16.0f, maxLineW);

        ImVec2 areaOrigin = ImGui::GetCursorScreenPos();
        ImDrawList* dl = ImGui::GetWindowDrawList();

        // 1. Gutter background strip
        dl->AddRectFilled(areaOrigin, ImVec2(areaOrigin.x + gutterW, areaOrigin.y + contentH), C::ToU32(C::SurfaceL1));
        dl->AddLine(ImVec2(areaOrigin.x + gutterW - 1.0f, areaOrigin.y),
                    ImVec2(areaOrigin.x + gutterW - 1.0f, areaOrigin.y + contentH),
                    C::ToU32(C::BorderSubtle), 1.0f);

        // 2. Highlight error line backgrounds BEFORE text
        for (const auto& d : _diagnostics) {
            if (d.line >= 1 && d.line <= static_cast<int>(lines.size())) {
                float ly = areaOrigin.y + padY + static_cast<float>(d.line - 1) * lineH;
                dl->AddRectFilled(
                    ImVec2(areaOrigin.x + gutterW, ly),
                    ImVec2(areaOrigin.x + gutterW + inputW, ly + lineH),
                    IM_COL32(235, 58, 58, 34)
                );
            }
        }

        // 3. Invisible-text InputTextMultiline handles 100% native selection, clipboard, undo & typing;
        //    CallbackAlways captures exact CursorPos so we draw a crisp blinking Gold caret & active-line highlight!
        static EditCallbackCtx sEditCtx{};
        sEditCtx.buf = &_editBuf;
        ImGui::SetCursorScreenPos(ImVec2(areaOrigin.x + gutterW, areaOrigin.y));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)); // Rendered in color below!
        ImGui::PushStyleColor(ImGuiCol_TextSelectedBg, C::GoldSubtle);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(padX, padY));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 0.0f);
        /* [OLD CODE - Monochrome InputTextMultiline without syntax highlighting or error squiggles]
        if (ImGui::InputTextMultiline("##LuauSourceEdit", _editBuf.data(), _editBuf.size(), ImVec2(edW, bodyH), ...))
        */
        if (ImGui::InputTextMultiline(
                "##LuauSourceEdit",
                _editBuf.data(),
                _editBuf.size(),
                ImVec2(inputW, contentH),
                ImGuiInputTextFlags_AllowTabInput | ImGuiInputTextFlags_CallbackResize | ImGuiInputTextFlags_CallbackAlways | ImGuiInputTextFlags_NoHorizontalScroll,
                ResizeEditBufCallback,
                &sEditCtx))
        {
            _dirty = true;
            _diagPending = true;
            _diagDebounceTimer = 0.25f;
        }
        const bool editorActive = ImGui::IsItemActive();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(3);

        // Draw crisp blinking Gold caret + subtle active-line bar when focused
        if (editorActive) {
            const char* cPtr = _editBuf.data() + std::clamp(sEditCtx.cursorPos, 0, static_cast<int>(std::strlen(_editBuf.data())));
            int caretLine = 0;
            const char* caretLineStart = _editBuf.data();
            for (const char* p = _editBuf.data(); p < cPtr; ++p) {
                if (*p == '\n') { ++caretLine; caretLineStart = p + 1; }
            }
            float cy = areaOrigin.y + padY + static_cast<float>(caretLine) * lineH;
            dl->AddRectFilled(ImVec2(areaOrigin.x + gutterW, cy), ImVec2(areaOrigin.x + gutterW + inputW, cy + lineH), IM_COL32(255, 255, 255, 12));
            if (std::fmod(ImGui::GetTime(), 1.0) < 0.55) {
                float cx = areaOrigin.x + gutterW + padX + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, caretLineStart, cPtr).x;
                dl->AddRectFilled(ImVec2(cx, cy + 1.0f), ImVec2(cx + 2.0f, cy + lineH - 1.0f), C::ToU32(C::GoldPrimary));
            }
        }

        // 4. Draw Line Numbers, Colorized Luau Tokens, Red Wavy Squiggly Underlines (~~~), & Hover Error Tooltips!
        const float textOriginX = areaOrigin.x + gutterW + padX;
        const float textOriginY = areaOrigin.y + padY;
        const float scrollY     = ImGui::GetScrollY();
        const int   firstVis    = std::max(0, static_cast<int>(scrollY / lineH) - 2);
        const int   lastVis     = std::min(static_cast<int>(lines.size()) - 1, firstVis + static_cast<int>(bodyH / lineH) + 5);
        const ImVec2 mousePos   = ImGui::GetMousePos();
        const bool   winHovered = ImGui::IsWindowHovered();

        // Advance block-comment state cleanly through skipped lines above viewport
        bool inBlockComment = false;
        for (int li = 0; li < firstVis; ++li) {
            const char* p = lines[li].start;
            const char* e = lines[li].end;
            while (p < e) {
                if (inBlockComment) {
                    if (p + 1 < e && p[0] == ']' && p[1] == ']') { inBlockComment = false; p += 2; continue; }
                    ++p;
                } else {
                    if (p + 3 < e && p[0] == '-' && p[1] == '-' && p[2] == '[' && p[3] == '[') { inBlockComment = true; p += 4; continue; }
                    if (p + 1 < e && p[0] == '-' && p[1] == '-') break;
                    ++p;
                }
            }
        }

        const ScriptDiagnostic* hoveredDiag = nullptr;
        for (int li = firstVis; li <= lastVis; ++li) {
            const float ly = textOriginY + static_cast<float>(li) * lineH;
            const int lineNum1 = li + 1;

            // Check if this line has any diagnostic
            const ScriptDiagnostic* lineErr = nullptr;
            for (const auto& d : _diagnostics) {
                if (d.line == lineNum1) { lineErr = &d; break; }
            }

            // Gutter line number + red error dot
            char lnBuf[16];
            snprintf(lnBuf, sizeof(lnBuf), "%d", lineNum1);
            ImVec2 lnSz = font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, lnBuf);
            ImU32 lnCol = lineErr ? IM_COL32(255, 102, 102, 255) : C::ToU32(C::TextMuted);
            dl->AddText(font, fontSize, ImVec2(areaOrigin.x + gutterW - lnSz.x - 8.0f, ly), lnCol, lnBuf);
            if (lineErr) {
                dl->AddCircleFilled(ImVec2(areaOrigin.x + 8.0f, ly + lineH * 0.5f), 3.6f, IM_COL32(245, 72, 72, 255));
                if (winHovered && mousePos.x >= areaOrigin.x && mousePos.x <= areaOrigin.x + gutterW &&
                    mousePos.y >= ly && mousePos.y <= ly + lineH) {
                    hoveredDiag = lineErr;
                }
            }

            // Syntax-highlighted tokens
            DrawHighlightedLuauLine(dl, font, fontSize, ImVec2(textOriginX, ly), lines[li].start, lines[li].end, inBlockComment);

            // Red wavy squiggly underlines for every diagnostic on this line
            const size_t lineLen = static_cast<size_t>(lines[li].end - lines[li].start);
            for (const auto& d : _diagnostics) {
                if (d.line != lineNum1) continue;
                size_t c0 = (d.colStart > 1) ? std::min<size_t>(static_cast<size_t>(d.colStart - 1), lineLen) : 0u;
                size_t c1 = (d.colEnd > d.colStart) ? std::min<size_t>(static_cast<size_t>(d.colEnd - 1), lineLen) : c0;
                // Expand single-point errors to cover the token under the cursor (or minimum 18px)
                if (c1 <= c0 && c0 < lineLen) {
                    c1 = c0 + 1;
                    while (c1 < lineLen && (std::isalnum(static_cast<unsigned char>(lines[li].start[c1])) || lines[li].start[c1] == '_')) ++c1;
                }
                float x0 = textOriginX + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, lines[li].start, lines[li].start + c0).x;
                float x1 = textOriginX + font->CalcTextSizeA(fontSize, FLT_MAX, 0.0f, lines[li].start, lines[li].start + c1).x;
                if (x1 - x0 < 16.0f) x1 = x0 + 16.0f;

                DrawWavySquiggle(dl, x0, x1, ly + lineH - 1.5f, IM_COL32(255, 72, 72, 245));

                if (winHovered && mousePos.x >= x0 - 4.0f && mousePos.x <= x1 + 6.0f &&
                    mousePos.y >= ly - 2.0f && mousePos.y <= ly + lineH + 3.0f) {
                    hoveredDiag = &d;
                }
            }
        }

        if (Theme::GetFonts().mono) ImGui::PopFont();

        if (hoveredDiag) {
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::SurfaceL2);
            ImGui::PushStyleColor(ImGuiCol_Border, C::Danger);
            ImGui::BeginTooltip();
            ImGui::TextColored(C::Danger, "Luau Error (Line %d, Col %d)", hoveredDiag->line, hoveredDiag->colStart);
            ImGui::Separator();
            ImGui::TextColored(C::TextPrimary, "%s", hoveredDiag->message.c_str());
            ImGui::EndTooltip();
            ImGui::PopStyleColor(2);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // --- COLLAPSIBLE PROBLEMS FOOTER PANEL (FIX-28) ---
    if (problemsH > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("##LuauProblems", ImVec2(totalW, problemsH), true);
        {
            ImGui::TextColored(C::Danger, "PROBLEMS (%zu)", _diagnostics.size());
            ImGui::SameLine(totalW - 72.0f);
            if (ImGui::SmallButton("Hide")) _showProblemsPanel = false;
            ImGui::Separator();
            for (size_t i = 0; i < _diagnostics.size(); ++i) {
                const auto& d = _diagnostics[i];
                ImGui::PushID(static_cast<int>(i));
                char pbuf[256];
                snprintf(pbuf, sizeof(pbuf), "[Ln %d, Col %d]  %s", d.line, d.colStart, d.message.c_str());
                ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.98f, 0.45f, 0.45f, 1.0f));
                if (ImGui::Selectable(pbuf)) {
                    _scrollToLine = d.line;
                }
                ImGui::PopStyleColor();
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    // --- BOTTOM STATUS BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##LuauStatus", ImVec2(totalW, statusH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::SetCursorPos(ImVec2(12.0f, 5.0f));
        ImVec4 stCol = _lastOk ? ImVec4(0.38f, 0.85f, 0.56f, 1.0f) : ImVec4(0.95f, 0.38f, 0.38f, 1.0f);
        ImGui::TextColored(stCol, "%s", _statusMsg.c_str());
        if (!_diagnostics.empty() && !_showProblemsPanel) {
            ImGui::SameLine(totalW - 140.0f);
            ImGui::SetCursorPosY(3.0f);
            if (ImGui::SmallButton("Show Problems")) _showProblemsPanel = true;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // --- UNSAVED CHANGES GUARD MODAL (FIX-28) ---
    if (_openUnsavedModal) {
        ImGui::OpenPopup("##LuauUnsavedGuard");
        _openUnsavedModal = false;
    }
    if (ImGui::BeginPopupModal("##LuauUnsavedGuard", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(C::GoldPrimary, "Unsaved Script Changes");
        ImGui::Separator();
        ImGui::TextColored(C::TextSecondary, "Save changes to '%s' before opening '%s'?",
                           _currentPath.c_str(), _pendingOpenFile.c_str());
        ImGui::Dummy(ImVec2(0.0f, 8.0f));
        if (Theme::GoldCTAButton("Save & Switch", ImVec2(118.0f, 26.0f))) {
            SaveCurrentFile();
            OpenFile(_pendingOpenFile);
            _pendingOpenFile.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Discard", ImVec2(82.0f, 26.0f))) {
            OpenFile(_pendingOpenFile);
            _pendingOpenFile.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Cancel", ImVec2(76.0f, 26.0f))) {
            _pendingOpenFile.clear();
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
