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
#include <unordered_map>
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

// ============================================================================
// [FIX-57] 1D & 2D BLEND TREES (Johansen 2009 Gradient Band Interpolation)
//          + AVATAR MASKS & MULTI-LAYER ANIMATION BLENDING
// ============================================================================
struct BlendTree1DChild {
    std::string clipName;
    float       threshold = 0.0f;
    float       speed     = 1.0f;
};

struct BlendTree1D {
    std::string                   paramName = "Speed";
    std::vector<BlendTree1DChild> children;

    struct WeightedSample {
        std::string clipName;
        float       weight = 0.0f;
        float       speed  = 1.0f;
    };

    std::vector<WeightedSample> evaluateWeights(float paramValue) const {
        std::vector<WeightedSample> out;
        if (children.empty()) return out;
        if (children.size() == 1) {
            out.push_back({ children[0].clipName, 1.0f, children[0].speed });
            return out;
        }
        // Sort indices by threshold ascending
        std::vector<size_t> order(children.size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = i;
        std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            return children[a].threshold < children[b].threshold;
        });

        const auto& first = children[order.front()];
        const auto& last  = children[order.back()];
        if (paramValue <= first.threshold) {
            out.push_back({ first.clipName, 1.0f, first.speed });
            return out;
        }
        if (paramValue >= last.threshold) {
            out.push_back({ last.clipName, 1.0f, last.speed });
            return out;
        }
        for (size_t i = 0; i + 1 < order.size(); ++i) {
            const auto& lo = children[order[i]];
            const auto& hi = children[order[i + 1]];
            if (paramValue >= lo.threshold && paramValue <= hi.threshold) {
                float span = hi.threshold - lo.threshold;
                float t = (span > 1e-6f) ? std::clamp((paramValue - lo.threshold) / span, 0.0f, 1.0f) : 0.0f;
                if (1.0f - t > 1e-5f) out.push_back({ lo.clipName, 1.0f - t, lo.speed });
                if (t > 1e-5f)        out.push_back({ hi.clipName, t,        hi.speed });
                return out;
            }
        }
        out.push_back({ last.clipName, 1.0f, last.speed });
        return out;
    }
};

struct BlendTree2DChild {
    std::string clipName;
    float       posX  = 0.0f;
    float       posY  = 0.0f;
    float       speed = 1.0f;
};

struct BlendTree2D {
    std::string                   paramX = "MoveX";
    std::string                   paramY = "MoveY";
    int                           mode   = 0; // 0=Freeform Cartesian (Johansen 2009), 1=Freeform Directional
    std::vector<BlendTree2DChild> children;

    // Rune Skovbo Johansen (2009) Gradient Band Interpolation — exact partition of unity, C0 continuous, 0 NaN
    std::vector<BlendTree1D::WeightedSample> evaluateWeights(float px, float py) const {
        std::vector<BlendTree1D::WeightedSample> out;
        const size_t n = children.size();
        if (n == 0) return out;
        if (n == 1) {
            out.push_back({ children[0].clipName, 1.0f, children[0].speed });
            return out;
        }

        std::vector<float> rawW(n, 1.0f);
        float sumW = 0.0f;
        const float pMag = std::sqrt(px * px + py * py);

        for (size_t i = 0; i < n; ++i) {
            float minH = 1.0f;
            const float pix = children[i].posX;
            const float piy = children[i].posY;
            const float piMag = std::sqrt(pix * pix + piy * piy);
            for (size_t j = 0; j < n; ++j) {
                if (i == j) continue;
                const float pjx = children[j].posX;
                const float pjy = children[j].posY;
                float h = 1.0f;
                if (mode == 1) {
                    // Freeform Directional (polar angle + magnitude)
                    const float pjMag = std::sqrt(pjx * pjx + pjy * pjy);
                    const float avgMag = (piMag + pjMag) * 0.5f;
                    const float denomMag = (avgMag > 1e-4f) ? avgMag : 1.0f;
                    const float dMagIJ = (pjMag - piMag) / denomMag;
                    const float dMagIP = (pMag - piMag) / denomMag;
                    float angIJ = 0.0f, angIP = 0.0f;
                    if (piMag > 1e-4f && pjMag > 1e-4f) {
                        float dotIJ = std::clamp((pix * pjx + piy * pjy) / (piMag * pjMag), -1.0f, 1.0f);
                        angIJ = std::acos(dotIJ);
                    }
                    if (piMag > 1e-4f && pMag > 1e-4f) {
                        float dotIP = std::clamp((pix * px + piy * py) / (piMag * pMag), -1.0f, 1.0f);
                        angIP = std::acos(dotIP);
                    }
                    const float v2 = dMagIJ * dMagIJ + angIJ * angIJ;
                    if (v2 > 1e-6f) {
                        h = 1.0f - (dMagIP * dMagIJ + angIP * angIJ) / v2;
                    }
                } else {
                    // Freeform Cartesian (Johansen 2009 Eq. 6.2)
                    const float dxIJ = pjx - pix;
                    const float dyIJ = pjy - piy;
                    const float d2 = dxIJ * dxIJ + dyIJ * dyIJ;
                    if (d2 > 1e-6f) {
                        const float dxIP = px - pix;
                        const float dyIP = py - piy;
                        h = 1.0f - (dxIP * dxIJ + dyIP * dyIJ) / d2;
                    }
                }
                if (h < minH) minH = h;
            }
            rawW[i] = std::max(0.0f, minH);
            sumW += rawW[i];
        }

        if (sumW < 1e-6f) {
            // Fallback to nearest sample point if query lies outside degenerate hull
            size_t bestIdx = 0;
            float bestD2 = 1e30f;
            for (size_t i = 0; i < n; ++i) {
                float dx = px - children[i].posX;
                float dy = py - children[i].posY;
                float d2 = dx * dx + dy * dy;
                if (d2 < bestD2) { bestD2 = d2; bestIdx = i; }
            }
            out.push_back({ children[bestIdx].clipName, 1.0f, children[bestIdx].speed });
            return out;
        }

        for (size_t i = 0; i < n; ++i) {
            float nw = rawW[i] / sumW;
            if (nw > 1e-5f) {
                out.push_back({ children[i].clipName, nw, children[i].speed });
            }
        }
        return out;
    }
};

struct AvatarMask {
    std::string name             = "UpperBodyMask";
    bool        enableHipsRoot   = true;
    bool        enableLowerBody  = true;
    bool        enableSpineChest = true;
    bool        enableHead       = true;
    bool        enableLeftArm    = true;
    bool        enableRightArm   = true;
    bool        enableHands      = true;

    static AvatarMask FullBody() {
        AvatarMask m{};
        m.name = "FullBody";
        return m;
    }
    static AvatarMask UpperBodyOnly() {
        AvatarMask m{};
        m.name = "UpperBodyOnly";
        m.enableHipsRoot  = false;
        m.enableLowerBody = false;
        return m;
    }
    static AvatarMask LowerBodyOnly() {
        AvatarMask m{};
        m.name = "LowerBodyOnly";
        m.enableSpineChest = false;
        m.enableHead       = false;
        m.enableLeftArm    = false;
        m.enableRightArm   = false;
        m.enableHands      = false;
        return m;
    }

    bool isHumanoidSlotEnabled(int slotIdx) const {
        // Matches HumanoidBoneSlot in Core/Types.hpp (0=Hips, 1..3=Spine/Chest, 4..5=Neck/Head, 6..9=LArm, 10..13=RArm, 14..21=Legs, 22..24=HeadExtras, 25..54=Fingers)
        if (slotIdx == 0) return enableHipsRoot;
        if (slotIdx >= 1 && slotIdx <= 3) return enableSpineChest;
        if (slotIdx == 4 || slotIdx == 5 || (slotIdx >= 22 && slotIdx <= 24)) return enableHead;
        if (slotIdx >= 6 && slotIdx <= 9) return enableLeftArm;
        if (slotIdx >= 10 && slotIdx <= 13) return enableRightArm;
        if (slotIdx >= 14 && slotIdx <= 21) return enableLowerBody;
        if (slotIdx >= 25 && slotIdx <= 39) return enableLeftArm && enableHands;
        if (slotIdx >= 40 && slotIdx <= 54) return enableRightArm && enableHands;
        return true;
    }
};

struct AnimatorLayer {
    std::string name         = "UpperBodyLayer";
    float       weight       = 0.0f;
    bool        additive     = false;
    AvatarMask  mask         = AvatarMask::UpperBodyOnly();
    std::string clipName;
    float       speed        = 1.0f;
    float       playbackTime = 0.0f;
};

struct AnimatorState {
    uint32_t    id            = 0;
    std::string name          = "State";
    std::string clipName;           // Bound clip in shared AnimationController::getClips()
    int         motionType    = 0;  // [FIX-57] 0=SingleClip, 1=BlendTree1D, 2=BlendTree2D
    BlendTree1D blendTree1D{};      // [FIX-57] 1D Speed Blend Tree (Idle -> Walk -> Run)
    BlendTree2D blendTree2D{};      // [FIX-57] 2D Strafe Blend Space (MoveX, MoveY)
    float       speed         = 1.0f;
    int         loopOverride  = 0;  // 0=Clip Default, 1=Force Loop, 2=Force Once
    bool        mirror        = false;
    bool        writeDefaults = true;
    float       posX          = 220.0f;
    float       posY          = 160.0f;
};

// ============================================================================
// [FIX-33] FULL INTERACTIVE BEHAVIOR TREE GRAPH + SHARED TYPED BLACKBOARD
// ============================================================================
struct BTGraphNode {
    uint32_t          id            = 0;
    std::string       title         = "Node";
    std::string       kind          = "PlayAnim"; // "Selector", "Sequence", "Condition", "PlayAnim", "MoveTo", "Wait"
    float             posX          = 240.0f;
    float             posY          = 60.0f;
    // Condition node config (reads shared AnimatorControllerAsset::parameters!)
    AnimatorCondition condition{};
    // PlayAnim / MoveTo node config
    std::string       clipName;
    std::string       stateName;
    float             animSpeed     = 1.0f;
    float             blendDuration = 0.20f;
    // Wait node config
    float             waitSeconds   = 1.0f;
    float             waitElapsed   = 0.0f;
    // Live runtime execution state (visualized with animated pulses!)
    int               runtimeStatus = 0; // 0=Idle, 1=Running, 2=Success, 3=Failure
    bool              onActivePath  = false;
};

struct BTGraphEdge {
    uint32_t id           = 0;
    uint32_t fromNodeId   = 0;
    uint32_t toNodeId     = 0;
    bool     activeSignal = false;
};

struct CustomBTGraph;

struct CustomBTGraph {
    uint32_t                 nextNodeId = 1;
    uint32_t                 nextEdgeId = 1;
    uint32_t                 rootNodeId = 0;
    std::string              lastPlayedClip;
    std::vector<BTGraphNode> nodes;
    std::vector<BTGraphEdge> edges;

    BTGraphNode* findNode(uint32_t id) {
        for (auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }
    const BTGraphNode* findNode(uint32_t id) const {
        for (const auto& n : nodes) if (n.id == id) return &n;
        return nullptr;
    }

    BTGraphNode& addNode(const std::string& kind, const std::string& title, float x, float y) {
        BTGraphNode n{};
        n.id    = nextNodeId++;
        n.kind  = kind;
        n.title = title.empty() ? kind : title;
        n.posX  = x;
        n.posY  = y;
        if (kind == "Condition") {
            n.condition.paramName = "Speed";
            n.condition.op        = AnimatorCompareOp::Greater;
            n.condition.threshold = 1.5f;
        }
        nodes.push_back(std::move(n));
        if (rootNodeId == 0) rootNodeId = nodes.back().id;
        return nodes.back();
    }

    // [FIX-40] Wipe back to an empty graph (used by Reset-to-Default: Entry -> Idle)
    void clearAll() {
        nodes.clear();
        edges.clear();
        nextNodeId = 1;
        nextEdgeId = 1;
        rootNodeId = 0;
        lastPlayedClip.clear();
    }

    bool wouldCreateCycle(uint32_t fromId, uint32_t toId) const {
        if (fromId == toId) return true;
        // BFS/DFS starting from toId to see if we can reach fromId
        std::vector<uint32_t> stack{ toId };
        std::vector<uint32_t> visited;
        while (!stack.empty()) {
            uint32_t cur = stack.back();
            stack.pop_back();
            if (cur == fromId) return true;
            if (std::find(visited.begin(), visited.end(), cur) != visited.end()) continue;
            visited.push_back(cur);
            for (const auto& e : edges) {
                if (e.fromNodeId == cur) stack.push_back(e.toNodeId);
            }
        }
        return false;
    }

    BTGraphEdge* addEdge(uint32_t fromId, uint32_t toId) {
        if (fromId == 0 || toId == 0 || fromId == toId) return nullptr;
        if (!findNode(fromId) || !findNode(toId)) return nullptr;
        for (auto& e : edges) {
            if (e.fromNodeId == fromId && e.toNodeId == toId) return &e;
        }
        if (wouldCreateCycle(fromId, toId)) return nullptr;
        BTGraphEdge e{};
        e.id         = nextEdgeId++;
        e.fromNodeId = fromId;
        e.toNodeId   = toId;
        edges.push_back(e);
        return &edges.back();
    }

    void deleteEdge(uint32_t edgeId) {
        edges.erase(std::remove_if(edges.begin(), edges.end(),
            [edgeId](const BTGraphEdge& e) { return e.id == edgeId; }), edges.end());
    }

    void disconnectNode(uint32_t nodeId) {
        edges.erase(std::remove_if(edges.begin(), edges.end(),
            [nodeId](const BTGraphEdge& e) { return e.fromNodeId == nodeId || e.toNodeId == nodeId; }), edges.end());
    }

    void deleteNode(uint32_t nodeId) {
        disconnectNode(nodeId);
        nodes.erase(std::remove_if(nodes.begin(), nodes.end(),
            [nodeId](const BTGraphNode& n) { return n.id == nodeId; }), nodes.end());
        if (rootNodeId == nodeId) {
            rootNodeId = nodes.empty() ? 0u : nodes.front().id;
        }
    }

    std::vector<uint32_t> getOrderedChildren(uint32_t parentId) const {
        std::vector<std::pair<float, uint32_t>> ch;
        for (const auto& e : edges) {
            if (e.fromNodeId == parentId) {
                if (const auto* child = findNode(e.toNodeId)) {
                    ch.emplace_back(child->posX, child->id);
                }
            }
        }
        std::sort(ch.begin(), ch.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<uint32_t> out;
        out.reserve(ch.size());
        for (const auto& p : ch) out.push_back(p.second);
        return out;
    }

    void autoLayout(float canvasWidth = 620.0f) {
        if (nodes.empty()) return;
        if (rootNodeId == 0 || !findNode(rootNodeId)) rootNodeId = nodes.front().id;
        std::vector<std::vector<uint32_t>> levels;
        std::vector<uint32_t> visited;
        levels.push_back({ rootNodeId });
        visited.push_back(rootNodeId);
        for (size_t d = 0; d < levels.size() && d < 12; ++d) {
            std::vector<uint32_t> nextLvl;
            for (uint32_t nid : levels[d]) {
                for (uint32_t cid : getOrderedChildren(nid)) {
                    if (std::find(visited.begin(), visited.end(), cid) == visited.end()) {
                        visited.push_back(cid);
                        nextLvl.push_back(cid);
                    }
                }
            }
            if (!nextLvl.empty()) levels.push_back(std::move(nextLvl));
        }
        // Append any disconnected nodes to the bottom row so nothing is lost
        std::vector<uint32_t> orphans;
        for (const auto& n : nodes) {
            if (std::find(visited.begin(), visited.end(), n.id) == visited.end()) orphans.push_back(n.id);
        }
        if (!orphans.empty()) levels.push_back(std::move(orphans));

        const float spanW = std::max(420.0f, canvasWidth);
        for (size_t d = 0; d < levels.size(); ++d) {
            const auto& row = levels[d];
            float y = 38.0f + static_cast<float>(d) * 102.0f;
            for (size_t k = 0; k < row.size(); ++k) {
                if (auto* n = findNode(row[k])) {
                    float frac = (static_cast<float>(k) + 0.5f) / static_cast<float>(std::max<size_t>(1, row.size()));
                    n->posX = frac * spanW;
                    n->posY = y;
                }
            }
        }
    }
};

// ============================================================================
// [FIX-40] EVENT-DRIVEN BT SIGNAL TRACKER
// A signal bead only travels along a wire when that wire's branch BECOMES active
// (rising edge: a Condition flipped to PASS, a Trigger fired, the user pressed Test Run,
// or Play Mode started). A branch that stays active shows a steady glow but NO endless
// looping beads (no more decorative animation!).
// ============================================================================
struct BTSignalTracker {
    std::unordered_map<uint32_t, bool>  prevActive;
    std::unordered_map<uint32_t, float> pulse;   // 0 = idle, (0..1) = bead progress
    float pulseDuration = 0.75f;

    // Returns the number of wires that fired a NEW signal this frame.
    int update(const CustomBTGraph& g, float dt, bool enabled) {
        if (!enabled) {
            prevActive.clear();
            pulse.clear();
            return 0;
        }
        int rising = 0;
        for (const auto& e : g.edges) {
            bool& prev = prevActive[e.id];
            if (e.activeSignal && !prev) {
                pulse[e.id] = 0.0001f;
                ++rising;
            }
            prev = e.activeSignal;
            auto it = pulse.find(e.id);
            if (it != pulse.end() && it->second > 0.0f) {
                it->second += std::max(0.0f, dt) / std::max(0.05f, pulseDuration);
                if (it->second >= 1.0f) it->second = 0.0f;
            }
        }
        return rising;
    }
    float get(uint32_t edgeId) const {
        auto it = pulse.find(edgeId);
        return (it != pulse.end()) ? it->second : 0.0f;
    }
    bool anyPulsing() const {
        for (const auto& kv : pulse) if (kv.second > 0.0f) return true;
        return false;
    }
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
    std::vector<AnimatorLayer>      layers;  // [FIX-57] Multi-layer Avatar-Masked & Additive animation layers!
    CustomBTGraph                   btGraph; // [FIX-33] Interactive Behavior Tree sharing parameters & clips!

    // [FIX-33] Shared Typed Parameter Bridge API (Luau self:setFloat/Int/Bool/Trigger, Blueprints, BT & Animator!)
    void setFloat(const std::string& pName, float val) {
        if (auto* p = findParameter(pName)) { p->type = AnimatorParamType::Float; p->floatVal = val; return; }
        auto& p = addParameter(pName, AnimatorParamType::Float);
        p.floatVal = val;
    }
    float getFloat(const std::string& pName, float fallback = 0.0f) const {
        if (const auto* p = findParameter(pName)) {
            if (p->type == AnimatorParamType::Int) return static_cast<float>(p->intVal);
            if (p->type == AnimatorParamType::Bool || p->type == AnimatorParamType::Trigger) return p->boolVal ? 1.0f : 0.0f;
            return p->floatVal;
        }
        return fallback;
    }
    void setInt(const std::string& pName, int val) {
        if (auto* p = findParameter(pName)) { p->type = AnimatorParamType::Int; p->intVal = val; return; }
        auto& p = addParameter(pName, AnimatorParamType::Int);
        p.intVal = val;
    }
    int getInt(const std::string& pName, int fallback = 0) const {
        if (const auto* p = findParameter(pName)) {
            if (p->type == AnimatorParamType::Float) return static_cast<int>(p->floatVal);
            if (p->type == AnimatorParamType::Bool || p->type == AnimatorParamType::Trigger) return p->boolVal ? 1 : 0;
            return p->intVal;
        }
        return fallback;
    }
    void setBool(const std::string& pName, bool val) {
        if (auto* p = findParameter(pName)) { p->type = AnimatorParamType::Bool; p->boolVal = val; return; }
        auto& p = addParameter(pName, AnimatorParamType::Bool);
        p.boolVal = val;
    }
    bool getBool(const std::string& pName, bool fallback = false) const {
        if (const auto* p = findParameter(pName)) {
            if (p->type == AnimatorParamType::Float) return std::abs(p->floatVal) > 1e-4f;
            if (p->type == AnimatorParamType::Int) return p->intVal != 0;
            return p->boolVal;
        }
        return fallback;
    }
    void fireTrigger(const std::string& pName) {
        if (auto* p = findParameter(pName)) { p->type = AnimatorParamType::Trigger; p->boolVal = true; return; }
        auto& p = addParameter(pName, AnimatorParamType::Trigger);
        p.boolVal = true;
    }
    void resetTrigger(const std::string& pName) {
        if (auto* p = findParameter(pName)) { p->boolVal = false; }
    }

    // [FIX-33] Ensure default interactive BT graph + starter shared parameters
    void ensureDefaultBTGraph(const AnimationController* animCtrl = nullptr) {
        if (parameters.empty()) {
            setFloat("Speed", 0.0f);
            setBool("IsGrounded", true);
            setBool("IsAttacking", false);
            auto& tr = addParameter("Jump", AnimatorParamType::Trigger);
            tr.boolVal = false;
        }
        if (!btGraph.nodes.empty()) return;

        std::string firstClip = (animCtrl && !animCtrl->getClips().empty()) ? animCtrl->getClips()[0].name : "Idle";

        /* [OLD CODE - Fix-33 pre-filled 5 demo nodes: Root Selector / Move Sequence / Speed > 1.5 / Play: Run / Play: Idle]
        uint32_t rootId = btGraph.addNode("Selector",  "Root Selector", 310.0f, 38.0f).id;
        uint32_t seqId  = btGraph.addNode("Sequence",  "Move Sequence", 180.0f, 136.0f).id;
        ...
        */
        // [FIX-40] Clean start identical to the Animator State Machine: just `Entry` -> `Idle`
        uint32_t entryId = btGraph.addNode("Entry",    "Entry", 240.0f, 56.0f).id;
        uint32_t idleId  = btGraph.addNode("PlayAnim", "Idle",  240.0f, 168.0f).id;
        if (auto* i = btGraph.findNode(idleId)) { i->clipName = firstClip; i->stateName = "Idle"; }

        btGraph.rootNodeId = entryId;
        btGraph.addEdge(entryId, idleId);
    }

    // [FIX-40] Discard the current tree and rebuild the clean default (Entry -> Idle). Parameters are kept.
    void resetBTGraphToDefault(const AnimationController* animCtrl = nullptr) {
        btGraph.clearAll();
        ensureDefaultBTGraph(animCtrl);
    }

    // [FIX-33] Recursive Custom Behavior Tree Evaluator driving AnimationController + Skeleton + Live Signal Pulses!
    int evaluateBTNode(uint32_t nodeId, float dt, AnimationController* animCtrl, GameObject* targetObj, int depth = 0) {
        if (depth > 24) return 3;
        BTGraphNode* node = btGraph.findNode(nodeId);
        if (!node) return 3;

        node->onActivePath = true;

        auto markEdgeActive = [&](uint32_t fromId, uint32_t toId) {
            for (auto& e : btGraph.edges) {
                if (e.fromNodeId == fromId && e.toNodeId == toId) { e.activeSignal = true; break; }
            }
        };

        // [FIX-40] Entry: start node (like the Animator State Machine's Entry). Runs its children like a Selector;
        // with no child wired it simply reports success.
        if (node->kind == "Entry") {
            auto children = btGraph.getOrderedChildren(nodeId);
            if (children.empty()) {
                node->runtimeStatus = 2;
                return 2;
            }
            for (uint32_t cid : children) {
                markEdgeActive(nodeId, cid);
                int st = evaluateBTNode(cid, dt, animCtrl, targetObj, depth + 1);
                if (st == 1 || st == 2) {
                    node->runtimeStatus = st;
                    return st;
                }
            }
            node->runtimeStatus = 3;
            return 3;
        }

        if (node->kind == "Selector") {
            auto children = btGraph.getOrderedChildren(nodeId);
            for (uint32_t cid : children) {
                markEdgeActive(nodeId, cid);
                int st = evaluateBTNode(cid, dt, animCtrl, targetObj, depth + 1);
                if (st == 1 || st == 2) {
                    node->runtimeStatus = st;
                    return st;
                }
            }
            node->runtimeStatus = 3;
            return 3;
        }
        if (node->kind == "Sequence") {
            auto children = btGraph.getOrderedChildren(nodeId);
            int finalSt = 2;
            for (uint32_t cid : children) {
                markEdgeActive(nodeId, cid);
                int st = evaluateBTNode(cid, dt, animCtrl, targetObj, depth + 1);
                if (st == 3) {
                    node->runtimeStatus = 3;
                    return 3;
                }
                if (st == 1) finalSt = 1;
            }
            node->runtimeStatus = finalSt;
            return finalSt;
        }
        if (node->kind == "Condition") {
            bool pass = checkCondition(node->condition);
            if (!pass) {
                node->runtimeStatus = 3;
                return 3;
            }
            // If Condition has child nodes wired directly underneath it (decorator style!), evaluate them!
            auto children = btGraph.getOrderedChildren(nodeId);
            if (!children.empty()) {
                int finalSt = 2;
                for (uint32_t cid : children) {
                    markEdgeActive(nodeId, cid);
                    int st = evaluateBTNode(cid, dt, animCtrl, targetObj, depth + 1);
                    if (st == 3) { node->runtimeStatus = 3; return 3; }
                    if (st == 1) finalSt = 1;
                }
                node->runtimeStatus = finalSt;
                return finalSt;
            }
            node->runtimeStatus = 2;
            return 2;
        }
        if (node->kind == "PlayAnim") {
            node->runtimeStatus = 1;
            // Sync linked Animator State if matched
            if (!node->stateName.empty()) {
                for (const auto& st : states) {
                    if (st.name == node->stateName) {
                        if (activeStateId != st.id) {
                            activeStateId = st.id;
                            stateElapsedSec = 0.0f;
                            applyStateToRuntime(st, node->blendDuration, animCtrl, targetObj);
                        }
                        break;
                    }
                }
            }
            // Play bound Animation Clip directly when changed!
            if (animCtrl && !node->clipName.empty() && btGraph.lastPlayedClip != node->clipName) {
                for (auto& c : animCtrl->getClips()) {
                    if (c.name == node->clipName) {
                        c.playbackSpeed = std::clamp(node->animSpeed, 0.1f, 3.0f);
                        break;
                    }
                }
                animCtrl->playClipByName(node->clipName, node->blendDuration);
                btGraph.lastPlayedClip = node->clipName;
            }
            // Sync Skeleton procedural locomotion state cleanly
            if (targetObj && targetObj->skeleton.enabled) {
                std::string hint = !node->stateName.empty() ? node->stateName : (!node->clipName.empty() ? node->clipName : node->title);
                if (hint.find("Run") != std::string::npos || hint.find("Sprint") != std::string::npos)
                    targetObj->skeleton.animState = SkeletonAnimState::Run;
                else if (hint.find("Walk") != std::string::npos || hint.find("Move") != std::string::npos)
                    targetObj->skeleton.animState = SkeletonAnimState::Walk;
                else if (hint.find("Wave") != std::string::npos || hint.find("Attack") != std::string::npos || hint.find("Jump") != std::string::npos)
                    targetObj->skeleton.animState = SkeletonAnimState::Wave;
                else
                    targetObj->skeleton.animState = SkeletonAnimState::Idle;
            }
            return 1;
        }
        if (node->kind == "MoveTo") {
            node->runtimeStatus = 1;
            if (targetObj && targetObj->skeleton.enabled) {
                targetObj->skeleton.animState = SkeletonAnimState::Walk;
            }
            if (animCtrl && !node->clipName.empty() && btGraph.lastPlayedClip != node->clipName) {
                animCtrl->playClipByName(node->clipName, node->blendDuration);
                btGraph.lastPlayedClip = node->clipName;
            }
            return 1;
        }
        if (node->kind == "Wait") {
            node->waitElapsed += std::max(0.0f, dt);
            if (node->waitElapsed >= std::max(0.05f, node->waitSeconds)) {
                node->waitElapsed = 0.0f;
                node->runtimeStatus = 2;
                return 2;
            }
            node->runtimeStatus = 1;
            return 1;
        }
        node->runtimeStatus = 2;
        return 2;
    }

    void evaluateBT(float dt, AnimationController* animCtrl, GameObject* targetObj = nullptr) {
        if (btGraph.nodes.empty()) return;
        for (auto& n : btGraph.nodes) { n.runtimeStatus = 0; n.onActivePath = false; }
        for (auto& e : btGraph.edges) { e.activeSignal = false; }
        uint32_t rootId = (btGraph.rootNodeId != 0 && btGraph.findNode(btGraph.rootNodeId))
            ? btGraph.rootNodeId : btGraph.nodes.front().id;
        evaluateBTNode(rootId, dt, animCtrl, targetObj, 0);
    }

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
