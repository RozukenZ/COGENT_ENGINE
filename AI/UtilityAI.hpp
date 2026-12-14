#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <vector>
#include <unordered_map>
#include <cmath>
#include <algorithm>

namespace Cogent::AI {

// ============================================================================
// [FIX-63] UTILITY AI (Dave Mark — Behavioral Mathematics for Game AI)
// Response Curves (Linear, Quadratic, Logistic, Inverse) + Compensation Factor
// ============================================================================

enum class ResponseCurveType : uint8_t {
    Linear    = 0, // y = m * (x - c) + b
    Quadratic = 1, // y = m * (x - c)^k + b
    Logistic  = 2, // y = 1 / (1 + exp(-m * (x - c))) + b
    Inverse   = 3  // y = 1 - clamp(m * (x - c) + b)
};

struct ResponseCurve {
    ResponseCurveType type     = ResponseCurveType::Linear;
    float             slope    = 1.0f; // m
    float             exponent = 2.0f; // k (for Quadratic)
    float             xShift   = 0.0f; // c
    float             yShift   = 0.0f; // b

    float evaluate(float rawX) const {
        float x = std::clamp(rawX, 0.0f, 1.0f);
        float y = 0.0f;
        switch (type) {
            case ResponseCurveType::Linear:
                y = slope * (x - xShift) + yShift;
                break;
            case ResponseCurveType::Quadratic: {
                float base = (std::max)(0.0f, x - xShift);
                y = slope * std::pow(base, exponent) + yShift;
                break;
            }
            case ResponseCurveType::Logistic: {
                float e = std::exp(-slope * (x - xShift));
                y = (1.0f / (1.0f + e)) + yShift;
                break;
            }
            case ResponseCurveType::Inverse:
                y = 1.0f - (slope * (x - xShift) + yShift);
                break;
            default:
                y = x;
                break;
        }
        return std::isfinite(y) ? std::clamp(y, 0.0f, 1.0f) : 0.0f;
    }
};

struct UtilityConsideration {
    std::string   inputKey;
    ResponseCurve curve{};
};

struct UtilityAction {
    std::string                       name;
    float                             weight = 1.0f;
    std::vector<UtilityConsideration> considerations;
};

struct UtilityEvaluationResult {
    int                                    bestActionIndex = -1;
    std::string                            bestActionName;
    float                                  bestScore       = 0.0f;
    std::vector<std::pair<std::string, float>> allScores;
};

class UtilityAI {
public:
    static float ScoreAction(
        const UtilityAction&                          action,
        const std::unordered_map<std::string, float>& inputs
    ) {
        if (action.considerations.empty()) return 0.0f;

        float product = 1.0f;
        for (const auto& c : action.considerations) {
            auto it = inputs.find(c.inputKey);
            float rawVal = (it != inputs.end()) ? it->second : 0.0f;
            float s = c.curve.evaluate(rawVal);
            product *= s;
            if (product <= 1e-6f) return 0.0f;
        }

        // Dave Mark's Compensation Factor prevents multi-consideration actions from unfairly decaying to 0
        const float n = static_cast<float>(action.considerations.size());
        const float modFactor = 1.0f - (1.0f / n);
        const float makeUpValue = (1.0f - product) * modFactor;
        const float finalScore = (product + makeUpValue * product) * (std::max)(0.0f, action.weight);
        return std::isfinite(finalScore) ? finalScore : 0.0f;
    }

    static UtilityEvaluationResult EvaluateBestAction(
        const std::vector<UtilityAction>&             actions,
        const std::unordered_map<std::string, float>& inputs
    ) {
        UtilityEvaluationResult res{};
        res.allScores.reserve(actions.size());

        for (int i = 0; i < static_cast<int>(actions.size()); ++i) {
            float sc = ScoreAction(actions[i], inputs);
            res.allScores.emplace_back(actions[i].name, sc);
            if (res.bestActionIndex < 0 || sc > res.bestScore) {
                res.bestActionIndex = i;
                res.bestActionName  = actions[i].name;
                res.bestScore       = sc;
            }
        }
        return res;
    }
};

} // namespace Cogent::AI
