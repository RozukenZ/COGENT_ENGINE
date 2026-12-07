#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include "AnimationClip.hpp"

namespace Cogent::Animation {

enum class AnimatorParamType : int {
    Float   = 0,
    Int     = 1,
    Bool    = 2,
    Trigger = 3
};

inline const char* AnimatorParamTypeName(AnimatorParamType t) {
    switch (t) {
        case AnimatorParamType::Float:   return "Float";
        case AnimatorParamType::Int:     return "Int";
        case AnimatorParamType::Bool:    return "Bool";
        case AnimatorParamType::Trigger: return "Trigger";
        default:                         return "Float";
    }
}

enum class AnimatorCompareOp : int {
    Greater  = 0,
    Less     = 1,
    Equal    = 2,
    NotEqual = 3,
    IfTrue   = 4,
    IfFalse  = 5
};

inline const char* AnimatorCompareOpSymbol(AnimatorCompareOp op) {
    switch (op) {
        case AnimatorCompareOp::Greater:  return ">";
        case AnimatorCompareOp::Less:     return "<";
        case AnimatorCompareOp::Equal:    return "==";
        case AnimatorCompareOp::NotEqual: return "!=";
        case AnimatorCompareOp::IfTrue:   return "== true";
        case AnimatorCompareOp::IfFalse:  return "== false";
        default:                          return ">";
    }
}

struct AnimatorParameter {
    std::string       name     = "Speed";
    AnimatorParamType type     = AnimatorParamType::Float;
    float             floatVal = 0.0f;
    int               intVal   = 0;
    bool              boolVal  = false; // Also armed state for Trigger (auto-cleared on fire)
};

struct AnimatorCondition {
    std::string       paramName;
    AnimatorCompareOp op           = AnimatorCompareOp::Greater;
    float             threshold    = 0.5f;
    int               intThreshold = 0;
};

struct AnimatorTransition {
    uint32_t                       id            = 0;
    uint32_t                       fromStateId   = 0;
    uint32_t                       toStateId     = 0;
    float                          blendDuration = 0.25f;
    int                            curveType     = 1; // 0=EaseOut, 1=EaseInOut, 2=Linear
    bool                           hasExitTime   = false;
    float                          exitTime      = 0.85f;
    std::vector<AnimatorCondition> conditions;

    std::string buildLabel() const {
        if (conditions.empty()) {
            return hasExitTime ? ("Exit >= " + std::to_string(static_cast<int>(exitTime * 100.0f)) + "%") : "Immediate";
        }
        const auto& c = conditions[0];
        std::string lbl = c.paramName + " ";
        if (c.op == AnimatorCompareOp::IfTrue)       lbl += "== True";
        else if (c.op == AnimatorCompareOp::IfFalse) lbl += "== False";
        else {
            char buf[32];
            snprintf(buf, sizeof(buf), "%s %.2f", AnimatorCompareOpSymbol(c.op), c.threshold);
            lbl += buf;
        }
        if (conditions.size() > 1) lbl += " (+" + std::to_string(conditions.size() - 1) + ")";
        return lbl;
    }
};

struct AnimatorState {
    uint32_t    id            = 0;
    std::string name          = "State";
    std::string clipName;           // Bound clip in shared AnimationController::getClips()
    float       speed         = 1.0f;
    int         loopOverride  = 0;  // 0=Clip Default, 1=Force Loop, 2=Force Once
    bool        mirror        = false;
    bool        writeDefaults = true;
    float       posX          = 220.0f;
    float       posY          = 160.0f;
};

// ============================================================================
// [FIX-17] Unity-Style Fully Custom Animation Controller Runtime & Serializer
// Zero per-frame heap allocations during evaluate()!
// ============================================================================
struct AnimatorControllerAsset {
    std::string                     name                = "CustomAnimator";
    uint32_t                        nextStateId         = 1;
    uint32_t                        nextTransId         = 1;
    uint32_t                        defaultStateId      = 0;
    uint32_t                        activeStateId       = 0;
    uint32_t                        lastFiredTransId    = 0;
    float                           stateNormalizedTime = 0.0f;
    float                           stateElapsedSec     = 0.0f;
    std::vector<AnimatorParameter>  parameters;
    std::vector<AnimatorState>      states;
    std::vector<AnimatorTransition> transitions;

    AnimatorState* findState(uint32_t id) {
        for (auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }
    const AnimatorState* findState(uint32_t id) const {
        for (const auto& s : states) if (s.id == id) return &s;
        return nullptr;
    }

    AnimatorTransition* findTransition(uint32_t id) {
        for (auto& t : transitions) if (t.id == id) return &t;
        return nullptr;
    }
    const AnimatorTransition* findTransition(uint32_t id) const {
        for (const auto& t : transitions) if (t.id == id) return &t;
        return nullptr;
    }

    AnimatorParameter* findParameter(const std::string& pName) {
        for (auto& p : parameters) if (p.name == pName) return &p;
        return nullptr;
    }
    const AnimatorParameter* findParameter(const std::string& pName) const {
        for (const auto& p : parameters) if (p.name == pName) return &p;
        return nullptr;
    }

    AnimatorState& addState(const std::string& stName, float x, float y, const std::string& clip = "") {
        AnimatorState s{};
        s.id       = nextStateId++;
        s.name     = stName.empty() ? ("State_" + std::to_string(s.id)) : stName;
        s.clipName = clip;
        s.posX     = x;
        s.posY     = y;
        states.push_back(std::move(s));
        if (defaultStateId == 0) {
            defaultStateId = states.back().id;
            activeStateId  = states.back().id;
        }
        return states.back();
    }

    void deleteState(uint32_t stateId) {
        states.erase(std::remove_if(states.begin(), states.end(),
            [stateId](const AnimatorState& s) { return s.id == stateId; }), states.end());
        // Automatically purge all connected transitions so there are NEVER dangling state IDs!
        transitions.erase(std::remove_if(transitions.begin(), transitions.end(),
            [stateId](const AnimatorTransition& t) { return t.fromStateId == stateId || t.toStateId == stateId; }), transitions.end());
        if (defaultStateId == stateId) {
            defaultStateId = states.empty() ? 0u : states.front().id;
        }
        if (activeStateId == stateId) {
            activeStateId = defaultStateId;
            stateNormalizedTime = 0.0f;
            stateElapsedSec = 0.0f;
        }
        if (!findTransition(lastFiredTransId)) lastFiredTransId = 0;
    }

    AnimatorTransition* addTransition(uint32_t fromId, uint32_t toId) {
        if (fromId == 0 || toId == 0 || fromId == toId) return nullptr;
        if (!findState(fromId) || !findState(toId)) return nullptr;
        for (auto& existing : transitions) {
            if (existing.fromStateId == fromId && existing.toStateId == toId) return &existing;
        }
        AnimatorTransition t{};
        t.id          = nextTransId++;
        t.fromStateId = fromId;
        t.toStateId   = toId;
        transitions.push_back(std::move(t));
        return &transitions.back();
    }

    void deleteTransition(uint32_t transId) {
        transitions.erase(std::remove_if(transitions.begin(), transitions.end(),
            [transId](const AnimatorTransition& t) { return t.id == transId; }), transitions.end());
        if (lastFiredTransId == transId) lastFiredTransId = 0;
    }

    AnimatorParameter& addParameter(const std::string& pName, AnimatorParamType type) {
        std::string unique = pName.empty() ? "Param" : pName;
        int suffix = 1;
        while (findParameter(unique) != nullptr) {
            unique = (pName.empty() ? "Param" : pName) + "_" + std::to_string(suffix++);
        }
        AnimatorParameter p{};
        p.name = unique;
        p.type = type;
        parameters.push_back(std::move(p));
        return parameters.back();
    }

    void deleteParameter(size_t idx) {
        if (idx >= parameters.size()) return;
        std::string removedName = parameters[idx].name;
        parameters.erase(parameters.begin() + static_cast<ptrdiff_t>(idx));
        for (auto& tr : transitions) {
            tr.conditions.erase(std::remove_if(tr.conditions.begin(), tr.conditions.end(),
                [&removedName](const AnimatorCondition& c) { return c.paramName == removedName; }), tr.conditions.end());
        }
    }

    bool checkCondition(const AnimatorCondition& c) const {
        const AnimatorParameter* p = findParameter(c.paramName);
        if (!p) return false;
        switch (p->type) {
            case AnimatorParamType::Float:
                if (c.op == AnimatorCompareOp::Greater)  return p->floatVal > c.threshold;
                if (c.op == AnimatorCompareOp::Less)     return p->floatVal < c.threshold;
                if (c.op == AnimatorCompareOp::Equal)    return std::abs(p->floatVal - c.threshold) < 0.001f;
                if (c.op == AnimatorCompareOp::NotEqual) return std::abs(p->floatVal - c.threshold) >= 0.001f;
                return p->floatVal > c.threshold;
            case AnimatorParamType::Int:
                if (c.op == AnimatorCompareOp::Greater)  return p->intVal > c.intThreshold;
                if (c.op == AnimatorCompareOp::Less)     return p->intVal < c.intThreshold;
                if (c.op == AnimatorCompareOp::Equal)    return p->intVal == c.intThreshold;
                if (c.op == AnimatorCompareOp::NotEqual) return p->intVal != c.intThreshold;
                return p->intVal == c.intThreshold;
            case AnimatorParamType::Bool:
                return (c.op == AnimatorCompareOp::IfFalse) ? (!p->boolVal) : p->boolVal;
            case AnimatorParamType::Trigger:
                return p->boolVal;
            default:
                return false;
        }
    }

    // Evaluates custom parameters & transitions and drives AnimationController + Skeleton smoothly!
    // Returns true if a state transition occurred this tick.
    bool evaluate(float dt, AnimationController* animCtrl, GameObject* targetObj = nullptr) {
        if (states.empty()) {
            activeStateId = 0;
            stateNormalizedTime = 0.0f;
            return false;
        }
        if (activeStateId == 0 || !findState(activeStateId)) {
            activeStateId = (defaultStateId != 0 && findState(defaultStateId)) ? defaultStateId : states.front().id;
            stateElapsedSec = 0.0f;
            stateNormalizedTime = 0.0f;
            if (auto* st = findState(activeStateId)) {
                applyStateToRuntime(*st, 0.0f, animCtrl, targetObj);
            }
        }

        const AnimatorState* curState = findState(activeStateId);
        if (!curState) return false;

        // Compute normalized progress in current state
        float clipDur = 1.5f;
        bool clipLoop = true;
        if (animCtrl && !curState->clipName.empty()) {
            for (const auto& c : animCtrl->getClips()) {
                if (c.name == curState->clipName) {
                    clipDur  = c.getEffectiveDuration();
                    clipLoop = c.loop;
                    break;
                }
            }
        }
        if (curState->loopOverride == 1) clipLoop = true;
        else if (curState->loopOverride == 2) clipLoop = false;

        stateElapsedSec += std::max(0.0f, dt) * std::clamp(curState->speed, 0.1f, 4.0f);
        if (clipLoop) {
            stateNormalizedTime = std::fmod(stateElapsedSec / std::max(0.05f, clipDur), 1.0f);
        } else {
            stateNormalizedTime = std::clamp(stateElapsedSec / std::max(0.05f, clipDur), 0.0f, 1.0f);
        }

        // Sync target SkeletonAnimState smoothly if actor has a Skeleton rig
        if (targetObj && targetObj->skeleton.enabled) {
            std::string lo = curState->name;
            for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            if (lo.find("run") != std::string::npos || lo.find("sprint") != std::string::npos)
                targetObj->skeleton.animState = SkeletonAnimState::Run;
            else if (lo.find("walk") != std::string::npos || lo.find("loco") != std::string::npos || lo.find("move") != std::string::npos)
                targetObj->skeleton.animState = SkeletonAnimState::Walk;
            else if (lo.find("wave") != std::string::npos || lo.find("attack") != std::string::npos || lo.find("slash") != std::string::npos || lo.find("spin") != std::string::npos)
                targetObj->skeleton.animState = SkeletonAnimState::Wave;
            else
                targetObj->skeleton.animState = SkeletonAnimState::Idle;
        }

        // Check outgoing transitions from activeStateId
        for (const auto& tr : transitions) {
            if (tr.fromStateId != activeStateId) continue;
            if (tr.hasExitTime && stateNormalizedTime < tr.exitTime) continue;
            if (tr.conditions.empty() && !tr.hasExitTime) continue;

            bool allPass = true;
            for (const auto& cond : tr.conditions) {
                if (!checkCondition(cond)) { allPass = false; break; }
            }
            if (!allPass) continue;

            // Consume any Trigger parameters used by this transition
            for (const auto& cond : tr.conditions) {
                if (auto* p = findParameter(cond.paramName)) {
                    if (p->type == AnimatorParamType::Trigger) p->boolVal = false;
                }
            }

            if (const AnimatorState* nextSt = findState(tr.toStateId)) {
                activeStateId       = nextSt->id;
                lastFiredTransId    = tr.id;
                stateElapsedSec     = 0.0f;
                stateNormalizedTime = 0.0f;
                applyStateToRuntime(*nextSt, tr.blendDuration, animCtrl, targetObj);
                return true;
            }
        }
        return false;
    }

    void applyStateToRuntime(const AnimatorState& st, float blendSec, AnimationController* animCtrl, GameObject* /*targetObj*/) {
        if (!animCtrl || st.clipName.empty()) return;
        for (auto& c : animCtrl->getClips()) {
            if (c.name == st.clipName) {
                c.playbackSpeed = std::clamp(st.speed, 0.1f, 3.0f);
                if (st.loopOverride == 1) c.loop = true;
                else if (st.loopOverride == 2) c.loop = false;
                animCtrl->playClipByName(st.clipName, blendSec);
                break;
            }
        }
    }

    // Save / Load .canimctrl (Human-readable JSON)
    bool saveToFile(const std::string& filepath) const {
        try {
            std::filesystem::path p(filepath);
            if (p.has_parent_path()) std::filesystem::create_directories(p.parent_path());
        } catch (...) {}

        std::ofstream out(filepath, std::ios::out | std::ios::trunc);
        if (!out.is_open()) return false;

        auto esc = [](const std::string& s) {
            std::string r;
            for (char c : s) {
                if (c == '\\') r += "\\\\";
                else if (c == '"') r += "\\\"";
                else if (c != '\r' && c != '\n') r += c;
            }
            return r;
        };

        out << "{\n";
        out << "  \"version\": 1,\n";
        out << "  \"name\": \"" << esc(name) << "\",\n";
        out << "  \"defaultStateId\": " << defaultStateId << ",\n";
        out << "  \"parameters\": [\n";
        for (size_t i = 0; i < parameters.size(); ++i) {
            const auto& p = parameters[i];
            out << "    {\"name\":\"" << esc(p.name) << "\",\"type\":" << static_cast<int>(p.type)
                << ",\"f\":" << p.floatVal << ",\"i\":" << p.intVal
                << ",\"b\":" << (p.boolVal ? "true" : "false") << "}"
                << (i + 1 < parameters.size() ? "," : "") << "\n";
        }
        out << "  ],\n";
        out << "  \"states\": [\n";
        for (size_t i = 0; i < states.size(); ++i) {
            const auto& s = states[i];
            out << "    {\"id\":" << s.id << ",\"name\":\"" << esc(s.name) << "\",\"clip\":\"" << esc(s.clipName)
                << "\",\"speed\":" << s.speed << ",\"loop\":" << s.loopOverride
                << ",\"mirror\":" << (s.mirror ? "true" : "false")
                << ",\"x\":" << s.posX << ",\"y\":" << s.posY << "}"
                << (i + 1 < states.size() ? "," : "") << "\n";
        }
        out << "  ],\n";
        out << "  \"transitions\": [\n";
        for (size_t i = 0; i < transitions.size(); ++i) {
            const auto& t = transitions[i];
            out << "    {\"id\":" << t.id << ",\"from\":" << t.fromStateId << ",\"to\":" << t.toStateId
                << ",\"blend\":" << t.blendDuration << ",\"curve\":" << t.curveType
                << ",\"hasExit\":" << (t.hasExitTime ? "true" : "false") << ",\"exitTime\":" << t.exitTime
                << ",\"conds\":[";
            for (size_t k = 0; k < t.conditions.size(); ++k) {
                const auto& c = t.conditions[k];
                out << "{\"p\":\"" << esc(c.paramName) << "\",\"op\":" << static_cast<int>(c.op)
                    << ",\"th\":" << c.threshold << ",\"ith\":" << c.intThreshold << "}";
                if (k + 1 < t.conditions.size()) out << ",";
            }
            out << "]}" << (i + 1 < transitions.size() ? "," : "") << "\n";
        }
        out << "  ]\n";
        out << "}\n";
        return true;
    }

    bool loadFromFile(const std::string& filepath) {
        std::ifstream in(filepath);
        if (!in.is_open()) return false;
        std::stringstream ss;
        ss << in.rdbuf();
        const std::string src = ss.str();
        if (src.empty()) return false;

        size_t pos = 0;
        auto skipWs = [&]() { while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos; };
        auto consume = [&](char c) -> bool { skipWs(); if (pos < src.size() && src[pos] == c) { ++pos; return true; } return false; };
        auto peek = [&]() -> char { skipWs(); return (pos < src.size()) ? src[pos] : '\0'; };
        auto parseStr = [&](std::string& out) -> bool {
            skipWs();
            if (pos >= src.size() || src[pos] != '"') return false;
            ++pos; out.clear();
            while (pos < src.size()) {
                char c = src[pos++];
                if (c == '"') return true;
                if (c == '\\' && pos < src.size()) out += src[pos++];
                else out += c;
            }
            return false;
        };
        auto parseNum = [&](double& out) -> bool {
            skipWs();
            size_t st = pos;
            if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
            while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E')) ++pos;
            if (pos == st) return false;
            try { out = std::stod(src.substr(st, pos - st)); return true; } catch (...) { return false; }
        };
        auto parseBool = [&](bool& out) -> bool {
            skipWs();
            if (src.compare(pos, 4, "true") == 0) { pos += 4; out = true; return true; }
            if (src.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
            return false;
        };

        AnimatorControllerAsset loaded{};
        if (!consume('{')) return false;
        while (peek() != '}' && peek() != '\0') {
            std::string key;
            if (!parseStr(key)) break;
            consume(':');
            if (key == "name") parseStr(loaded.name);
            else if (key == "defaultStateId") { double d = 0; parseNum(d); loaded.defaultStateId = static_cast<uint32_t>(d); }
            else if (key == "parameters" && consume('[')) {
                while (peek() != ']' && peek() != '\0') {
                    if (!consume('{')) break;
                    AnimatorParameter p{};
                    while (peek() != '}' && peek() != '\0') {
                        std::string k; if (!parseStr(k)) break; consume(':');
                        if (k == "name") parseStr(p.name);
                        else if (k == "type") { double d = 0; parseNum(d); p.type = static_cast<AnimatorParamType>(static_cast<int>(d)); }
                        else if (k == "f") { double d = 0; parseNum(d); p.floatVal = static_cast<float>(d); }
                        else if (k == "i") { double d = 0; parseNum(d); p.intVal = static_cast<int>(d); }
                        else if (k == "b") parseBool(p.boolVal);
                        consume(',');
                    }
                    consume('}'); loaded.parameters.push_back(std::move(p)); consume(',');
                }
                consume(']');
            } else if (key == "states" && consume('[')) {
                while (peek() != ']' && peek() != '\0') {
                    if (!consume('{')) break;
                    AnimatorState s{};
                    while (peek() != '}' && peek() != '\0') {
                        std::string k; if (!parseStr(k)) break; consume(':');
                        if (k == "id") { double d = 0; parseNum(d); s.id = static_cast<uint32_t>(d); }
                        else if (k == "name") parseStr(s.name);
                        else if (k == "clip") parseStr(s.clipName);
                        else if (k == "speed") { double d = 1; parseNum(d); s.speed = static_cast<float>(d); }
                        else if (k == "loop") { double d = 0; parseNum(d); s.loopOverride = static_cast<int>(d); }
                        else if (k == "mirror") parseBool(s.mirror);
                        else if (k == "x") { double d = 220; parseNum(d); s.posX = static_cast<float>(d); }
                        else if (k == "y") { double d = 160; parseNum(d); s.posY = static_cast<float>(d); }
                        consume(',');
                    }
                    consume('}');
                    if (s.id >= loaded.nextStateId) loaded.nextStateId = s.id + 1;
                    loaded.states.push_back(std::move(s));
                    consume(',');
                }
                consume(']');
            } else if (key == "transitions" && consume('[')) {
                while (peek() != ']' && peek() != '\0') {
                    if (!consume('{')) break;
                    AnimatorTransition t{};
                    while (peek() != '}' && peek() != '\0') {
                        std::string k; if (!parseStr(k)) break; consume(':');
                        if (k == "id") { double d = 0; parseNum(d); t.id = static_cast<uint32_t>(d); }
                        else if (k == "from") { double d = 0; parseNum(d); t.fromStateId = static_cast<uint32_t>(d); }
                        else if (k == "to") { double d = 0; parseNum(d); t.toStateId = static_cast<uint32_t>(d); }
                        else if (k == "blend") { double d = 0.25; parseNum(d); t.blendDuration = static_cast<float>(d); }
                        else if (k == "curve") { double d = 1; parseNum(d); t.curveType = static_cast<int>(d); }
                        else if (k == "hasExit") parseBool(t.hasExitTime);
                        else if (k == "exitTime") { double d = 0.85; parseNum(d); t.exitTime = static_cast<float>(d); }
                        else if (k == "conds" && consume('[')) {
                            while (peek() != ']' && peek() != '\0') {
                                if (!consume('{')) break;
                                AnimatorCondition c{};
                                while (peek() != '}' && peek() != '\0') {
                                    std::string ck; if (!parseStr(ck)) break; consume(':');
                                    if (ck == "p") parseStr(c.paramName);
                                    else if (ck == "op") { double d = 0; parseNum(d); c.op = static_cast<AnimatorCompareOp>(static_cast<int>(d)); }
                                    else if (ck == "th") { double d = 0; parseNum(d); c.threshold = static_cast<float>(d); }
                                    else if (ck == "ith") { double d = 0; parseNum(d); c.intThreshold = static_cast<int>(d); }
                                    consume(',');
                                }
                                consume('}'); t.conditions.push_back(std::move(c)); consume(',');
                            }
                            consume(']');
                        }
                        consume(',');
                    }
                    consume('}');
                    if (t.id >= loaded.nextTransId) loaded.nextTransId = t.id + 1;
                    loaded.transitions.push_back(std::move(t));
                    consume(',');
                }
                consume(']');
            } else {
                // Skip unknown scalar
                double d = 0; std::string dummy; bool b = false;
                if (!parseStr(dummy) && !parseBool(b)) parseNum(d);
            }
            consume(',');
        }

        loaded.activeStateId = loaded.defaultStateId;
        *this = std::move(loaded);
        return true;
    }
};

} // namespace Cogent::Animation
