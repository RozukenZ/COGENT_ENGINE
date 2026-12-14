#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <functional>
#include <cmath>
#include <algorithm>
#include <glm/glm.hpp>

namespace Cogent::AI {

// ============================================================================
// [FIX-63] ENVIRONMENT QUERY SYSTEM (EQS)
// Grid & Concentric Ring Point Generators + Distance / Line-of-Sight / Cover Scorers
// Pluggable Raycast callback wired directly to Jolt PhysicsWorld::raycast!
// ============================================================================

// Returns true if the segment from `fromPos` to `toPos` is BLOCKED (occluded by wall/cover)
using EQSOcclusionRaycastFn = std::function<bool(const glm::vec3& fromPos, const glm::vec3& toPos)>;

struct EQSTestConfig {
    glm::vec3 threatPos{ 0.0f };
    float     preferredDistance   = 8.0f;   // Ideal tactical standoff distance from threat
    float     distanceFalloff     = 10.0f;  // Scoring falloff spread
    float     distanceWeight      = 0.35f;
    bool      preferHiddenCover   = true;   // true = reward occluded cover; false = reward clear sightline
    float     visibilityWeight    = 0.65f;
    float     eyeHeightOffset     = 1.2f;   // Z-up eye height for LOS raycast
};

struct EQSCandidate {
    glm::vec3 position{ 0.0f };
    float     score         = 0.0f;
    bool      isOccluded    = false;
    float     distToThreat  = 0.0f;
};

struct EQSResult {
    bool                      valid = false;
    EQSCandidate              best{};
    std::vector<EQSCandidate> candidates; // Sorted descending by score
};

class EQSQuery {
public:
    static std::vector<glm::vec3> GenerateGridPoints(
        const glm::vec3& center,
        float            halfExtent,
        float            spacing
    ) {
        std::vector<glm::vec3> pts;
        float step = (std::max)(0.25f, spacing);
        int countPerAxis = static_cast<int>(std::floor((halfExtent * 2.0f) / step)) + 1;
        countPerAxis = std::clamp(countPerAxis, 1, 33);
        pts.reserve(static_cast<size_t>(countPerAxis * countPerAxis));

        for (int iy = 0; iy < countPerAxis; ++iy) {
            float y = -halfExtent + static_cast<float>(iy) * step;
            for (int ix = 0; ix < countPerAxis; ++ix) {
                float x = -halfExtent + static_cast<float>(ix) * step;
                pts.push_back(center + glm::vec3(x, y, 0.0f));
            }
        }
        return pts;
    }

    static std::vector<glm::vec3> GenerateRingPoints(
        const glm::vec3& center,
        float            innerRadius,
        float            outerRadius,
        int              ringCount,
        int              pointsPerRing
    ) {
        std::vector<glm::vec3> pts;
        int rings = std::clamp(ringCount, 1, 12);
        int ppr   = std::clamp(pointsPerRing, 4, 48);
        pts.reserve(static_cast<size_t>(rings * ppr));

        constexpr float kTwoPi = 6.28318530718f;
        for (int r = 0; r < rings; ++r) {
            float t = (rings > 1) ? (static_cast<float>(r) / static_cast<float>(rings - 1)) : 0.0f;
            float rad = innerRadius + t * (outerRadius - innerRadius);
            for (int k = 0; k < ppr; ++k) {
                float a = (static_cast<float>(k) / static_cast<float>(ppr)) * kTwoPi;
                pts.push_back(center + glm::vec3(std::cos(a) * rad, std::sin(a) * rad, 0.0f));
            }
        }
        return pts;
    }

    static EQSResult Evaluate(
        const std::vector<glm::vec3>& candidatePoints,
        const EQSTestConfig&          cfg,
        const EQSOcclusionRaycastFn&  isOccludedFn
    ) {
        EQSResult res{};
        if (candidatePoints.empty()) return res;

        res.candidates.reserve(candidatePoints.size());
        const glm::vec3 threatEye = cfg.threatPos + glm::vec3(0.0f, 0.0f, cfg.eyeHeightOffset);

        for (const auto& pt : candidatePoints) {
            EQSCandidate c{};
            c.position     = pt;
            c.distToThreat = glm::length(pt - cfg.threatPos);

            // Distance score: Gaussian peak around preferredDistance
            float dDiff = (c.distToThreat - cfg.preferredDistance) / (std::max)(0.5f, cfg.distanceFalloff);
            float distScore = std::exp(-0.5f * dDiff * dDiff);

            // Visibility / Cover score via Jolt Physics raycast
            glm::vec3 ptEye = pt + glm::vec3(0.0f, 0.0f, cfg.eyeHeightOffset);
            c.isOccluded = isOccludedFn ? isOccludedFn(ptEye, threatEye) : false;
            float visScore = cfg.preferHiddenCover ? (c.isOccluded ? 1.0f : 0.0f) : (c.isOccluded ? 0.0f : 1.0f);

            c.score = cfg.distanceWeight * distScore + cfg.visibilityWeight * visScore;
            res.candidates.push_back(c);
        }

        std::sort(res.candidates.begin(), res.candidates.end(),
            [](const EQSCandidate& a, const EQSCandidate& b) { return a.score > b.score; });

        res.valid = !res.candidates.empty();
        if (res.valid) res.best = res.candidates.front();
        return res;
    }
};

} // namespace Cogent::AI
