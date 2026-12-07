#pragma once

#include <string>
#include <vector>
#include <functional>

namespace Cogent::Editor::UI {

// [FIX-28] Diagnostic entry produced by live read-only Luau AST + Bytecode validator
struct ScriptDiagnostic {
    int         line      = 1;
    int         colStart  = 1;
    int         colEnd    = 1;
    std::string message;
    bool        isWarning = false;
};

class ScriptEditorPanel {
public:
    void Init();
    void RenderImGui();

    bool OpenFile(const std::string& filepath);
    void LoadCodeBuffer(const std::string& filename, const std::string& code, bool markDirty = true);
    bool SaveCurrentFile();

    const std::string& GetCurrentFilePath() const { return _currentPath; }
    const std::string& GetCode() const { return _code; }

    // Callbacks wired by EditorUI / CogentEngine
    // Returns true if compiled cleanly; fills outError and outCompileMs
    std::function<bool(const std::string& path, const std::string& source, std::string& outError, float& outCompileMs)> onCompileAndReload;
    // [FIX-28] Read-only live diagnostic validator (never mutates Play Mode VM!)
    std::function<bool(const std::string& path, const std::string& source, std::vector<ScriptDiagnostic>& outDiags, float& outCompileMs)> onValidateOnly;
    std::function<void(const std::string& title, const std::string& detail, int kind)> onNotify;

private:
    std::string                   _currentPath = "Scripts/PatrolDemo.luau";
    std::string                   _code;
    std::vector<char>             _editBuf;
    std::vector<std::string>      _discoveredScripts;
    std::vector<ScriptDiagnostic> _diagnostics;
    char                          _newScriptName[64] = "NewScript.luau";
    bool                          _dirty = false;
    bool                          _lastOk = true;
    float                         _lastCompileMs = 0.0f;
    std::string                   _statusMsg = "Ready";

    // [FIX-28] Live debounced diagnostics, Problems panel & unsaved-switch guard
    bool        _diagPending       = true;
    float       _diagDebounceTimer = 0.0f;
    bool        _showProblemsPanel = true;
    int         _scrollToLine      = -1;
    std::string _pendingOpenFile;
    bool        _openUnsavedModal  = false;

    void RefreshScriptList();
    void SyncBufferFromCode();
    void SyncCodeFromBuffer();
    void RunDiagnosticsNow();
    void RequestOpenFile(const std::string& filepath);
    void EnsureStarterScripts();
};

} // namespace Cogent::Editor::UI
