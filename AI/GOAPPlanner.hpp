#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <vector>
#include <queue>
#include <unordered_map>
#include <cstdint>
#include <algorithm>
#include <limits>

namespace Cogent::AI {

// ============================================================================
// [FIX-63] GOAL-ORIENTED ACTION PLANNING (GOAP — Jeff Orkin, GDC 2006)
// A* search over 64-bit world-state bitmasks finding minimum-cost action plans
// ============================================================================

struct GOAPWorldState {
    uint64_t values = 0ULL; // Bit value (0 or 1)
    uint64_t mask   = 0ULL; // Relevant bit mask (1 = bit matters)

    void setBit(uint8_t bitIndex, bool val) {
        if (bitIndex >= 64) return;
        const uint64_t b = (1ULL << bitIndex);
        mask |= b;
        if (val) values |= b;
        else     values &= ~b;
    }

    bool getBit(uint8_t bitIndex) const {
        if (bitIndex >= 64) return false;
        return (values & (1ULL << bitIndex)) != 0ULL;
    }

    // True iff every bit specified by `req.mask` matches `req.values`
    bool satisfies(const GOAPWorldState& req) const {
        return ((values & req.mask) == (req.values & req.mask));
    }

    // Apply effect bits onto current state
    GOAPWorldState apply(const GOAPWorldState& effect) const {
        GOAPWorldState next = *this;
        next.values = (next.values & ~effect.mask) | (effect.values & effect.mask);
        next.mask  |= effect.mask;
        return next;
    }

    // Admissible A* heuristic: count of goal bits not yet matching
    int unsatisfiedCount(const GOAPWorldState& goal) const {
        uint64_t diff = (values ^ goal.values) & goal.mask;
        int cnt = 0;
        while (diff) {
            diff &= (diff - 1ULL);
            ++cnt;
        }
        return cnt;
    }
};

struct GOAPAction {
    std::string    name;
    float          cost = 1.0f;
    GOAPWorldState preconditions{};
    GOAPWorldState effects{};
};

struct GOAPPlanResult {
    bool                     found          = false;
    std::vector<std::string> actionNames;
    std::vector<int>         actionIndices;
    float                    totalCost      = 0.0f;
    int                      nodesExpanded  = 0;
};

class GOAPPlanner {
public:
    static GOAPPlanResult Plan(
        const GOAPWorldState&           startState,
        const GOAPWorldState&           goalState,
        const std::vector<GOAPAction>&  actions,
        int                             maxExpansions = 2048
    ) {
        GOAPPlanResult result{};
        if (startState.satisfies(goalState)) {
            result.found = true;
            return result;
        }

        struct SearchNode {
            uint64_t stateValues = 0ULL;
            float    gCost       = 0.0f;
            float    fCost       = 0.0f;
            int      parentNode  = -1;
            int      actionIdx   = -1;
        };

        struct OpenEntry {
            int   nodeIdx = 0;
            float fCost   = 0.0f;
            bool operator>(const OpenEntry& o) const { return fCost > o.fCost; }
        };

        std::vector<SearchNode> nodes;
        nodes.reserve(128);
        nodes.push_back(SearchNode{
            startState.values,
            0.0f,
            static_cast<float>(startState.unsatisfiedCount(goalState)),
            -1,
            -1
        });

        std::priority_queue<OpenEntry, std::vector<OpenEntry>, std::greater<OpenEntry>> openSet;
        openSet.push(OpenEntry{ 0, nodes[0].fCost });

        std::unordered_map<uint64_t, float> bestG;
        bestG[startState.values] = 0.0f;

        while (!openSet.empty() && result.nodesExpanded < maxExpansions) {
            OpenEntry top = openSet.top();
            openSet.pop();

            const SearchNode cur = nodes[top.nodeIdx];
            auto itBest = bestG.find(cur.stateValues);
            if (itBest != bestG.end() && cur.gCost > itBest->second + 1e-5f) {
                continue;
            }

            ++result.nodesExpanded;

            GOAPWorldState curWS{};
            curWS.values = cur.stateValues;
            curWS.mask   = ~0ULL;

            if (curWS.satisfies(goalState)) {
                // Reconstruct plan from goal back to start
                result.found     = true;
                result.totalCost = cur.gCost;
                int trace = top.nodeIdx;
                while (trace >= 0 && nodes[trace].actionIdx >= 0) {
                    int ai = nodes[trace].actionIdx;
                    result.actionIndices.push_back(ai);
                    result.actionNames.push_back(actions[ai].name);
                    trace = nodes[trace].parentNode;
                }
                std::reverse(result.actionIndices.begin(), result.actionIndices.end());
                std::reverse(result.actionNames.begin(), result.actionNames.end());
                return result;
            }

            for (int ai = 0; ai < static_cast<int>(actions.size()); ++ai) {
                const auto& act = actions[ai];
                if (!curWS.satisfies(act.preconditions)) continue;

                GOAPWorldState nextWS = curWS.apply(act.effects);
                if (nextWS.values == curWS.values) continue;

                float stepCost = (std::max)(0.01f, act.cost);
                float nextG    = cur.gCost + stepCost;
                auto itNext    = bestG.find(nextWS.values);
                if (itNext != bestG.end() && nextG >= itNext->second - 1e-5f) {
                    continue;
                }

                bestG[nextWS.values] = nextG;
                float h = static_cast<float>(nextWS.unsatisfiedCount(goalState));
                int newIdx = static_cast<int>(nodes.size());
                nodes.push_back(SearchNode{ nextWS.values, nextG, nextG + h, top.nodeIdx, ai });
                openSet.push(OpenEntry{ newIdx, nextG + h });
            }
        }

        return result;
    }
};

} // namespace Cogent::AI
