#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "PlayAutoOptimizer.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>

namespace Cogent::Optimization {

void PlayAutoOptimizer::SetTargetFPS(int fps) {
    m_targetFps = std::clamp(fps, 30, 240);
    if (m_targetFps >= 100) m_ai.setMode(PerformanceMode::PERFORMANCE);
    else if (m_targetFps <= 35) m_ai.setMode(PerformanceMode::LOW_POWER);
    else m_ai.setMode(PerformanceMode::BALANCED);
}

void PlayAutoOptimizer::BeginPlaySession(const Cogent::Core::EngineSettings& settings) {
    m_savedSSAO    = settings.enableSSAO;
    m_savedSSS     = settings.enableSSS;
    m_savedBloom   = settings.enableBloom;
    m_savedShadows = settings.enableShadows;
    m_activeTier   = 0;
    m_distanceCullRadius = 600.0f;
    m_evalTimer    = 0.0f;
    m_sessionActive = true;
    m_lastAction   = "Play Session Started — Auto-Optimizer Armed";
}

void PlayAutoOptimizer::EndPlaySession(Cogent::Core::EngineSettings& settings) {
    if (!m_sessionActive) return;
    settings.enableSSAO    = m_savedSSAO;
    settings.enableSSS     = m_savedSSS;
    settings.enableBloom   = m_savedBloom;
    settings.enableShadows = m_savedShadows;
    m_activeTier           = 0;
    m_distanceCullRadius   = 600.0f;
    m_sessionActive        = false;
    m_lastAction           = "Restored Editor Quality Settings";
}

void PlayAutoOptimizer::ApplyTier(int tier, Cogent::Core::EngineSettings& settings) {
    tier = std::clamp(tier, 0, 3);
    if (tier == m_activeTier) return;
    m_activeTier = tier;
    m_autoAdjustCount++;

    switch (m_activeTier) {
        case 0: // Ultra
            settings.enableSSS     = m_savedSSS;
            settings.enableSSAO    = m_savedSSAO;
            settings.enableBloom   = m_savedBloom;
            settings.enableShadows = m_savedShadows;
            m_distanceCullRadius   = 600.0f;
            m_lastAction = "Tier 0 (Ultra): All Passes Restored";
            break;
        case 1: // High
            settings.enableSSS     = false;
            settings.enableSSAO    = m_savedSSAO;
            settings.enableBloom   = m_savedBloom;
            settings.enableShadows = m_savedShadows;
            m_distanceCullRadius   = 260.0f;
            m_lastAction = "Tier 1 (High): Deferred SSS Paused, Cull=260m";
            break;
        case 2: // Balanced
            settings.enableSSS     = false;
            settings.enableSSAO    = false;
            settings.enableBloom   = m_savedBloom;
            settings.enableShadows = m_savedShadows;
            m_distanceCullRadius   = 150.0f;
            m_lastAction = "Tier 2 (Balanced): SSAO+SSS Paused, Cull=150m";
            break;
        case 3: // Performance
            settings.enableSSS     = false;
            settings.enableSSAO    = false;
            settings.enableBloom   = false;
            settings.enableShadows = m_savedShadows;
            m_distanceCullRadius   = 90.0f;
            m_lastAction = "Tier 3 (Performance): Max FPS Mode, Cull=90m";
            break;
    }
    LOG_INFO("[PlayAutoOptimizer] " + m_lastAction);
}

void PlayAutoOptimizer::Tick(float deltaTime,
                             uint32_t totalObjects,
                             uint32_t visibleObjects,
                             uint32_t drawCalls,
                             bool isPlayOrRuntime,
                             Cogent::Core::EngineSettings& settings)
{
    const float frameMs = std::clamp(deltaTime * 1000.0f, 0.1f, 250.0f);
    m_emaFrameMs = m_emaFrameMs * 0.90f + frameMs * 0.10f;
    m_drawCallsSaved = (totalObjects > drawCalls) ? (totalObjects - drawCalls) : 0u;

    // Feed live telemetry to SceneAnalyzer & OptimizerAI
    auto& analyzer = SceneAnalyzer::Get();
    analyzer.resetFrame();
    analyzer.setFrameTime(m_emaFrameMs);
    analyzer.setVisibleObjects(visibleObjects);
    for (uint32_t i = 0; i < drawCalls; ++i) {
        analyzer.registerDrawCall(128);
    }
    m_ai.update(deltaTime);

    if (!m_enabled || !isPlayOrRuntime) return;

    m_evalTimer += deltaTime;
    if (m_evalTimer < 1.25f) return;
    m_evalTimer = 0.0f;

    const float targetMs = 1000.0f / static_cast<float>(std::max(30, m_targetFps));
    if (m_emaFrameMs > targetMs * 1.15f && m_activeTier < 3) {
        ApplyTier(m_activeTier + 1, settings);
    } else if (m_emaFrameMs < targetMs * 0.72f && m_activeTier > 0) {
        ApplyTier(m_activeTier - 1, settings);
    }
}

std::string PlayAutoOptimizer::GetActiveTierName() const {
    switch (m_activeTier) {
        case 0:  return "Ultra";
        case 1:  return "High";
        case 2:  return "Balanced";
        default: return "Performance";
    }
}

} // namespace Cogent::Optimization
