#include "CVarSystem.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>
#include <iomanip>

namespace Cogent::Core {

std::string CVarSystem::ToLower(const std::string& s) {
    std::string out = s;
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

std::vector<std::string> CVarSystem::Tokenize(const std::string& line) {
    std::vector<std::string> tokens;
    std::istringstream ss(line);
    std::string tok;
    while (ss >> tok) tokens.push_back(tok);
    return tokens;
}

void CVarSystem::registerBool(const std::string& name, bool defaultVal, const std::string& desc,
                              std::function<void(const CVarEntry&)> onChange) {
    CVarEntry e{};
    e.name = name; e.description = desc; e.type = CVarType::Bool;
    e.boolVal = defaultVal; e.onChange = std::move(onChange);
    m_vars[ToLower(name)] = std::move(e);
}

void CVarSystem::registerInt(const std::string& name, int defaultVal, const std::string& desc,
                             std::function<void(const CVarEntry&)> onChange) {
    CVarEntry e{};
    e.name = name; e.description = desc; e.type = CVarType::Int;
    e.intVal = defaultVal; e.onChange = std::move(onChange);
    m_vars[ToLower(name)] = std::move(e);
}

void CVarSystem::registerFloat(const std::string& name, float defaultVal, const std::string& desc,
                               std::function<void(const CVarEntry&)> onChange) {
    CVarEntry e{};
    e.name = name; e.description = desc; e.type = CVarType::Float;
    e.floatVal = defaultVal; e.onChange = std::move(onChange);
    m_vars[ToLower(name)] = std::move(e);
}

void CVarSystem::registerString(const std::string& name, const std::string& defaultVal, const std::string& desc,
                                std::function<void(const CVarEntry&)> onChange) {
    CVarEntry e{};
    e.name = name; e.description = desc; e.type = CVarType::String;
    e.stringVal = defaultVal; e.onChange = std::move(onChange);
    m_vars[ToLower(name)] = std::move(e);
}

void CVarSystem::registerCommand(const std::string& name, const std::string& desc,
                                 std::function<std::string(const std::vector<std::string>&)> handler) {
    CommandEntry c{};
    c.name = name; c.description = desc; c.handler = std::move(handler);
    m_cmds[ToLower(name)] = std::move(c);
}

CVarExecResult CVarSystem::executeCommand(const std::string& cmdLine) {
    auto tokens = Tokenize(cmdLine);
    if (tokens.empty()) return { false, "" };

    std::string key = ToLower(tokens[0]);

    if (key == "help" || key == "list") {
        std::vector<std::string> names;
        for (const auto& kv : m_vars) names.push_back(kv.second.name + "  - " + kv.second.description);
        for (const auto& kv : m_cmds) names.push_back(kv.second.name + "  - " + kv.second.description);
        std::sort(names.begin(), names.end());
        std::ostringstream oss;
        oss << "Registered CVars & Commands (" << names.size() << "): ";
        for (size_t i = 0; i < names.size(); ++i) {
            if (i > 0) oss << " | ";
            oss << names[i];
        }
        return { true, oss.str() };
    }

    auto cmdIt = m_cmds.find(key);
    if (cmdIt != m_cmds.end()) {
        std::vector<std::string> args(tokens.begin() + 1, tokens.end());
        std::string res = cmdIt->second.handler ? cmdIt->second.handler(args) : "OK";
        return { true, res };
    }

    auto varIt = m_vars.find(key);
    if (varIt == m_vars.end()) {
        return { false, "Unknown CVar/Command: '" + tokens[0] + "' (type 'help' to list all)" };
    }

    CVarEntry& v = varIt->second;
    if (tokens.size() == 1) {
        // Query current value
        std::ostringstream oss;
        oss << v.name << " = ";
        switch (v.type) {
            case CVarType::Bool:   oss << (v.boolVal ? "1 (true)" : "0 (false)"); break;
            case CVarType::Int:    oss << v.intVal; break;
            case CVarType::Float:  oss << std::fixed << std::setprecision(3) << v.floatVal; break;
            case CVarType::String: oss << "\"" << v.stringVal << "\""; break;
        }
        return { true, oss.str() };
    }

    // Parse & assign value
    const std::string& valTok = tokens[1];
    const std::string lowVal  = ToLower(valTok);
    try {
        switch (v.type) {
            case CVarType::Bool:
                if (lowVal == "1" || lowVal == "true" || lowVal == "on")       v.boolVal = true;
                else if (lowVal == "0" || lowVal == "false" || lowVal == "off") v.boolVal = false;
                else return { false, "Invalid bool value for " + v.name + ": " + valTok };
                break;
            case CVarType::Int:
                v.intVal = std::stoi(valTok);
                break;
            case CVarType::Float:
                v.floatVal = std::stof(valTok);
                break;
            case CVarType::String:
                v.stringVal = valTok;
                break;
        }
    } catch (...) {
        return { false, "Failed to parse value '" + valTok + "' for " + v.name };
    }

    if (v.onChange) v.onChange(v);

    std::ostringstream oss;
    oss << v.name << " -> ";
    switch (v.type) {
        case CVarType::Bool:   oss << (v.boolVal ? "1" : "0"); break;
        case CVarType::Int:    oss << v.intVal; break;
        case CVarType::Float:  oss << std::fixed << std::setprecision(3) << v.floatVal; break;
        case CVarType::String: oss << v.stringVal; break;
    }
    return { true, oss.str() };
}

std::vector<std::string> CVarSystem::findCompletions(const std::string& prefix, size_t maxResults) const {
    std::string p = ToLower(prefix);
    std::vector<std::string> matches;
    for (const auto& kv : m_vars) {
        if (p.empty() || kv.first.rfind(p, 0) == 0) matches.push_back(kv.second.name);
    }
    for (const auto& kv : m_cmds) {
        if (p.empty() || kv.first.rfind(p, 0) == 0) matches.push_back(kv.second.name);
    }
    std::sort(matches.begin(), matches.end());
    if (matches.size() > maxResults) matches.resize(maxResults);
    return matches;
}

bool CVarSystem::getBool(const std::string& name, bool fallback) const {
    auto it = m_vars.find(ToLower(name));
    return (it != m_vars.end()) ? it->second.boolVal : fallback;
}

int CVarSystem::getInt(const std::string& name, int fallback) const {
    auto it = m_vars.find(ToLower(name));
    return (it != m_vars.end()) ? it->second.intVal : fallback;
}

float CVarSystem::getFloat(const std::string& name, float fallback) const {
    auto it = m_vars.find(ToLower(name));
    return (it != m_vars.end()) ? it->second.floatVal : fallback;
}

std::string CVarSystem::getString(const std::string& name, const std::string& fallback) const {
    auto it = m_vars.find(ToLower(name));
    return (it != m_vars.end()) ? it->second.stringVal : fallback;
}

bool CVarSystem::exists(const std::string& name) const {
    std::string k = ToLower(name);
    return m_vars.count(k) > 0 || m_cmds.count(k) > 0;
}

void CVarSystem::syncBool(const std::string& name, bool val) {
    auto it = m_vars.find(ToLower(name));
    if (it != m_vars.end() && it->second.type == CVarType::Bool) it->second.boolVal = val;
}

void CVarSystem::syncInt(const std::string& name, int val) {
    auto it = m_vars.find(ToLower(name));
    if (it != m_vars.end() && it->second.type == CVarType::Int) it->second.intVal = val;
}

void CVarSystem::syncFloat(const std::string& name, float val) {
    auto it = m_vars.find(ToLower(name));
    if (it != m_vars.end() && it->second.type == CVarType::Float) it->second.floatVal = val;
}

} // namespace Cogent::Core
