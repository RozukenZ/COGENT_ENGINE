#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <vector>
#include <unordered_map>
#include <functional>
#include <cstdint>

namespace Cogent::Core {

// ============================================================================
// [FIX-64] INTERACTIVE CONSOLE COMMANDS & CVAR REGISTRY
// Typed CVars (Bool, Int, Float, String) + Live Callbacks + Prefix Autocomplete
// ============================================================================

enum class CVarType : uint8_t {
    Bool   = 0,
    Int    = 1,
    Float  = 2,
    String = 3
};

struct CVarEntry {
    std::string name;
    std::string description;
    CVarType    type       = CVarType::Float;
    bool        boolVal    = false;
    int         intVal     = 0;
    float       floatVal   = 0.0f;
    std::string stringVal;
    std::function<void(const CVarEntry&)> onChange;
};

struct CVarExecResult {
    bool        ok = false;
    std::string output;
};

class CVarSystem {
public:
    void registerBool(const std::string& name, bool defaultVal, const std::string& desc,
                      std::function<void(const CVarEntry&)> onChange = nullptr);
    void registerInt(const std::string& name, int defaultVal, const std::string& desc,
                     std::function<void(const CVarEntry&)> onChange = nullptr);
    void registerFloat(const std::string& name, float defaultVal, const std::string& desc,
                       std::function<void(const CVarEntry&)> onChange = nullptr);
    void registerString(const std::string& name, const std::string& defaultVal, const std::string& desc,
                        std::function<void(const CVarEntry&)> onChange = nullptr);
    void registerCommand(const std::string& name, const std::string& desc,
                         std::function<std::string(const std::vector<std::string>&)> handler);

    // Parse & execute console line (e.g. "r.tonemapper 1", "time.scale 0.5", "stat.fps", "help")
    CVarExecResult executeCommand(const std::string& cmdLine);

    // Prefix autocomplete for live Console input bar
    std::vector<std::string> findCompletions(const std::string& prefix, size_t maxResults = 8) const;

    // Direct typed getters/setters
    bool        getBool(const std::string& name, bool fallback = false) const;
    int         getInt(const std::string& name, int fallback = 0) const;
    float       getFloat(const std::string& name, float fallback = 0.0f) const;
    std::string getString(const std::string& name, const std::string& fallback = "") const;
    bool        exists(const std::string& name) const;
    size_t      count() const { return m_vars.size() + m_cmds.size(); }

    // Value-sync helpers (when user changes UI controls directly so CVar stays in sync!)
    void syncBool(const std::string& name, bool val);
    void syncInt(const std::string& name, int val);
    void syncFloat(const std::string& name, float val);

private:
    struct CommandEntry {
        std::string name;
        std::string description;
        std::function<std::string(const std::vector<std::string>&)> handler;
    };

    static std::string ToLower(const std::string& s);
    static std::vector<std::string> Tokenize(const std::string& line);

    std::unordered_map<std::string, CVarEntry>    m_vars;
    std::unordered_map<std::string, CommandEntry> m_cmds;
};

} // namespace Cogent::Core
