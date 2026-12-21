#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <functional>
#include <cstdint>
#include <string>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "PhysicsWorld.hpp"

namespace Cogent::Physics {

struct WaterGlobalConfig {
    bool  enabled             = true;
    float globalWaveScale     = 1.0f; // Global multiplier on all WaterVolumes' wave amplitude
    float globalBuoyancyScale = 1.0f; // Global multiplier on buoyancy lift
    bool  autoSplashVFX       = true;
    bool  autoSplashAudio     = true;
    float minSplashSpeed      = 1.15f; // m/s downward impact speed required to trigger splash
    // [FIX-105] Interactive Water Current Direction & Speed Controls (Azimuth -180..+180 deg)
    float flowAzimuthDeg      = 0.0f;  // 0 deg = +X, 90 deg = +Y, -90 deg = -Y, 180 deg = -X
    float flowSpeed           = 2.2f;  // m/s water current velocity

    glm::vec3 getFlowDirection() const noexcept {
        const float r = glm::radians(flowAzimuthDeg);
        return glm::vec3(std::cos(r), std::sin(r), 0.0f);
    }
};

struct WaterStats {
    uint32_t waterVolumeCount = 0;
    uint32_t submergedBodies  = 0;
    uint32_t floatingBodies   = 0;
    uint32_t sinkingBodies    = 0;
    uint64_t totalSplashes    = 0;
    float    maxWaveHeight    = 0.0f;
    float    tickMs           = 0.0f;
};

struct WaterSplashEvent {
    glm::vec3 position{0.0f};
    float     impactSpeed = 0.0f;
    float     bodyMass    = 1.0f;
    bool      triggerVFX  = true;
    bool      triggerAudio = true;
};

// [PHASE G - v0.7.1-alpha] Built-In Water Physics Engine
// Evaluates 4-directional Gerstner Waves, applies 8-point hull Archimedes Buoyancy + pitching/rolling torque,
// quadratic hydrodynamic water drag + river/ocean currents, and triggers Auto-Splash GPU VFX + 3D Spatial Audio!
class WaterSystem {
public:
    WaterSystem() = default;

    // Evaluates 4-wave Gerstner surface elevation Z & analytic surface normal at (worldX, worldY, time)
    static float SampleGerstnerWave(
        float worldX,
        float worldY,
        float baseWaterZ,
        float globalTime,
        const WaterVolumeComponent& vol,
        float globalWaveScale = 1.0f,
        glm::vec3* outNormal = nullptr
    );

    // Generates a crisp procedural WAV water splash sound once on disk so Auto-Splash 3D Audio works out-of-the-box!
    static bool EnsureSplashAudioAsset(const std::string& wavPath = "AudioAssets/WaterSplash_3D.wav");

    // Steps buoyancy, hydrodynamic drag, wave torque, river flow & auto-splash detection for all Jolt dynamic bodies
    void update(
        float deltaTime,
        float globalTime,
        float gravityZ,
        std::vector<GameObject>& gameObjects,
        PhysicsWorld* physicsWorld,
        bool isPlaying,
        std::function<void(const WaterSplashEvent&)> onSplash = nullptr
    );

    // Applies 1-click ocean/pool presets to all active WaterVolumes in scene (0=Calm Pool, 1=Lake, 2=Ocean Swell, 3=Stormy Sea)
    void applyPresetToScene(int presetIdx, std::vector<GameObject>& gameObjects);

    void resetTelemetry() { stats.totalSplashes = 0; }

    WaterGlobalConfig& GetConfig() { return config; }
    const WaterGlobalConfig& GetConfig() const { return config; }
    const WaterStats& GetStats() const { return stats; }

private:
    WaterGlobalConfig config{};
    WaterStats        stats{};
};

} // namespace Cogent::Physics
