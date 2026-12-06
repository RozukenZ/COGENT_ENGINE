#pragma once

#include "OptimizerAI.hpp"
#include "SceneAnalyzer.hpp"
#include "../Core/EngineSettings.hpp"
#include "../AI/ML/NeuralNet.hpp"
#include <cstdint>
#include <string>

namespace Cogent::Optimization {

class PlayAutoOptimizer {
public:
    PlayAutoOptimizer() = default;

    // Called when entering Play Mode (snapshots original user graphics settings for clean restore)
    void BeginPlaySession(const Cogent::Core::EngineSettings& settings);

    // Called when exiting Play Mode (restores original graphics settings non-destructively)
    void EndPlaySession(Cogent::Core::EngineSettings& settings);

    // Called every frame with real render stats
    void Tick(float deltaTime,
              uint32_t totalObjects,
              uint32_t visibleObjects,
              uint32_t drawCalls,
              bool isPlayOrRuntime,
              Cogent::Core::EngineSettings& settings);

    void SetEnabled(bool enabled) { m_enabled = enabled; }
    bool IsEnabled() const { return m_enabled; }

    void SetTargetFPS(int fps);
    int  GetTargetFPS() const { return m_targetFps; }

    // Telemetry getters
    int         GetActiveTier() const { return m_activeTier; }
    std::string GetActiveTierName() const;
    float       GetEmaFrameMs() const { return m_emaFrameMs; }
    float       GetPredictedFrameMs() const { return m_predictedFrameMs; }
    float       GetDistanceCullRadius() const { return m_distanceCullRadius; }
    uint32_t    GetDrawCallsSaved() const { return m_drawCallsSaved; }
    uint32_t    GetAutoAdjustCount() const { return m_autoAdjustCount; }
    std::string GetLastAction() const { return m_lastAction; }

private:
    void ApplyTier(int tier, Cogent::Core::EngineSettings& settings);

    OptimizerAI m_ai;
    Cogent::AI::ML::NeuralNet m_framePredictor; // [PHASE J] Online Predictive Frame-Time ML (4->12->8->1)
    bool        m_predictorReady     = false;
    float       m_predictedFrameMs   = 8.0f;
    bool        m_enabled            = true;
    bool        m_sessionActive      = false;
    int         m_targetFps          = 60;
    int         m_activeTier         = 0;      // 0=Ultra, 1=High, 2=Balanced, 3=Performance
    float       m_emaFrameMs         = 10.0f;
    float       m_evalTimer          = 0.0f;
    float       m_distanceCullRadius = 600.0f;
    uint32_t    m_drawCallsSaved     = 0;
    uint32_t    m_autoAdjustCount    = 0;
    std::string m_lastAction         = "Idle (GPU Instancing + Frustum Culling Active)";

    // Snapshot of user's pre-play graphics toggles
    bool m_savedSSAO    = true;
    bool m_savedSSS     = true;
    bool m_savedBloom   = true;
    bool m_savedShadows = true;
};

} // namespace Cogent::Optimization
