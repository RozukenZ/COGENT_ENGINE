#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "WaterSystem.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>

namespace Cogent::Physics {

namespace {
    constexpr float kTwoPi = 6.28318530718f;
}

float WaterSystem::SampleGerstnerWave(
    float worldX,
    float worldY,
    float baseWaterZ,
    float globalTime,
    const WaterVolumeComponent& vol,
    float globalWaveScale,
    glm::vec3* outNormal)
{
    const float amp = vol.waveAmplitude * globalWaveScale;
    if (amp <= 1e-4f) {
        if (outNormal) *outNormal = glm::vec3(0.0f, 0.0f, 1.0f);
        return baseWaterZ;
    }

    // 4 directional Gerstner wave octaves (golden-angle spaced so patterns never look boxy/periodic!)
    static constexpr float kDirX[4]   = {  0.92f,  0.54f, -0.78f,  0.26f };
    static constexpr float kDirY[4]   = {  0.39f, -0.84f,  0.62f,  0.96f };
    static constexpr float kAmpMul[4] = {  0.50f,  0.26f,  0.15f,  0.09f };
    static constexpr float kLenMul[4] = {  1.00f,  0.62f,  0.38f,  0.23f };
    static constexpr float kSpdMul[4] = {  1.00f,  1.28f,  1.65f,  2.10f };

    const float baseLen = std::max(0.8f, vol.waveLength);
    float totalZ = baseWaterZ;
    float dZx = 0.0f;
    float dZy = 0.0f;

    for (int w = 0; w < 4; ++w) {
        float A = amp * kAmpMul[w];
        float L = baseLen * kLenMul[w];
        float k = kTwoPi / L;
        float speed = std::sqrt(9.81f * k) * vol.waveSpeed * kSpdMul[w];
        float phase = k * (kDirX[w] * worldX + kDirY[w] * worldY) - speed * globalTime;

        float s = std::sin(phase);
        float c = std::cos(phase);
        // Gerstner trochoid crest sharpening via steepness term
        float crest = s + 0.25f * vol.waveSteepness * std::sin(2.0f * phase);
        totalZ += A * crest;

        float dPhase = A * k * (c + 0.5f * vol.waveSteepness * std::cos(2.0f * phase));
        dZx += dPhase * kDirX[w];
        dZy += dPhase * kDirY[w];
    }

    if (outNormal) {
        *outNormal = glm::normalize(glm::vec3(-dZx, -dZy, 1.0f));
    }
    return totalZ;
}

bool WaterSystem::EnsureSplashAudioAsset(const std::string& wavPath) {
    namespace fs = std::filesystem;
    if (fs::exists(wavPath)) return true;
    try {
        fs::create_directories(fs::path(wavPath).parent_path());
    } catch (...) {}

    // Synthesize a realistic 0.55s filtered water splash burst (plunge thump + high-freq foam spray)
    constexpr uint32_t sampleRate = 44100;
    constexpr uint32_t numSamples = static_cast<uint32_t>(sampleRate * 0.55f);
    constexpr uint16_t numChannels = 1;
    constexpr uint16_t bitsPerSample = 16;
    const uint32_t dataBytes = numSamples * numChannels * (bitsPerSample / 8);

    std::ofstream out(wavPath, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return false;

    auto writeU32 = [&](uint32_t v) { out.write(reinterpret_cast<const char*>(&v), 4); };
    auto writeU16 = [&](uint16_t v) { out.write(reinterpret_cast<const char*>(&v), 2); };

    out.write("RIFF", 4);
    writeU32(36u + dataBytes);
    out.write("WAVEfmt ", 8);
    writeU32(16u);
    writeU16(1u); // PCM
    writeU16(numChannels);
    writeU32(sampleRate);
    writeU32(sampleRate * numChannels * (bitsPerSample / 8));
    writeU16(numChannels * (bitsPerSample / 8));
    writeU16(bitsPerSample);
    out.write("data", 4);
    writeU32(dataBytes);

    uint32_t rng = 0x5A17C0DEu;
    float lp1 = 0.0f, lp2 = 0.0f;
    for (uint32_t i = 0; i < numSamples; ++i) {
        float t = static_cast<float>(i) / static_cast<float>(sampleRate);
        // Fast xorshift noise for water foam hiss
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        float white = (static_cast<float>(rng & 0xFFFFu) / 32768.0f) - 1.0f;

        // Low-pass filtered bubble spray envelope
        float envSpray = std::exp(-t * 7.2f) * std::min(1.0f, t * 90.0f);
        float envPlop  = std::exp(-t * 18.0f);
        lp1 += 0.16f * (white - lp1);
        lp2 += 0.05f * (lp1 - lp2);

        float plopFreq = 165.0f + 220.0f * std::exp(-t * 25.0f);
        float plop = std::sin(kTwoPi * plopFreq * t) * envPlop * 0.48f;
        float spray = (lp1 - lp2 * 0.5f) * envSpray * 0.85f;
        float s = std::clamp(plop + spray, -0.98f, 0.98f);
        int16_t pcm = static_cast<int16_t>(s * 30000.0f);
        out.write(reinterpret_cast<const char*>(&pcm), 2);
    }
    return true;
}

void WaterSystem::applyPresetToScene(int presetIdx, std::vector<GameObject>& gameObjects) {
    for (auto& g : gameObjects) {
        if (!g.waterVolume.enabled && g.surface.tag != SurfaceTagType::Water) continue;
        g.waterVolume.enabled = true;
        switch (presetIdx) {
            case 0: // Calm Pool
                g.waterVolume.waveAmplitude = 0.04f; g.waterVolume.waveLength = 4.5f;
                g.waterVolume.waveSpeed = 0.9f; g.waterVolume.flowVelocity = {0.0f, 0.0f};
                g.waterVolume.waterDrag = 3.0f; break;
            case 1: // Lake Ripples
                g.waterVolume.waveAmplitude = 0.16f; g.waterVolume.waveLength = 6.0f;
                g.waterVolume.waveSpeed = 1.3f; g.waterVolume.flowVelocity = {0.4f, 0.1f};
                g.waterVolume.waterDrag = 2.6f; break;
            case 2: // Ocean Swell
                g.waterVolume.waveAmplitude = 0.36f; g.waterVolume.waveLength = 9.0f;
                g.waterVolume.waveSpeed = 1.7f; g.waterVolume.flowVelocity = {1.2f, 0.3f};
                g.waterVolume.waterDrag = 2.4f; break;
            case 3: // Stormy Sea
                g.waterVolume.waveAmplitude = 0.72f; g.waterVolume.waveLength = 11.0f;
                g.waterVolume.waveSpeed = 2.4f; g.waterVolume.flowVelocity = {2.6f, 0.8f};
                g.waterVolume.waterDrag = 2.2f; break;
            default:
                break;
        }
    }
}

void WaterSystem::update(
    float deltaTime,
    float globalTime,
    float gravityZ,
    std::vector<GameObject>& gameObjects,
    PhysicsWorld* physicsWorld,
    bool isPlaying,
    std::function<void(const WaterSplashEvent&)> onSplash)
{
    auto t0 = std::chrono::steady_clock::now();

    const uint64_t prevSplashes = stats.totalSplashes;
    stats = {};
    stats.totalSplashes = prevSplashes;

    if (!config.enabled) return;

    // 1. Collect all active Water Volumes (explicit WaterVolumeComponent OR Smart Surface Tag == Water!)
    struct ActiveWater {
        const GameObject* obj = nullptr;
        glm::vec3 bMin{0.0f};
        glm::vec3 bMax{0.0f};
        float     surfaceZ = 0.0f;
        float     bottomZ  = -20.0f;
        WaterVolumeComponent vol{};
    };
    std::vector<ActiveWater> waters;
    for (const auto& g : gameObjects) {
        if (!g.visible || g.surface.hiddenByStitch) continue;
        if (!g.waterVolume.enabled && g.surface.tag != SurfaceTagType::Water) continue;

        ActiveWater aw{};
        aw.obj      = &g;
        aw.bMin     = g.aabbMin;
        aw.bMax     = g.aabbMax;
        aw.surfaceZ = aw.bMax.z;
        // Flat water planes extend downward 25m as a deep body of water
        aw.bottomZ  = ((aw.bMax.z - aw.bMin.z) < 0.25f) ? (aw.surfaceZ - 25.0f) : aw.bMin.z;
        aw.vol      = g.waterVolume;
        if (!aw.vol.enabled) aw.vol.enabled = true; // Smart Surface Tag Water defaults to active water volume!
        waters.push_back(aw);
        stats.maxWaveHeight = std::max(stats.maxWaveHeight, aw.vol.waveAmplitude * config.globalWaveScale);
    }
    stats.waterVolumeCount = static_cast<uint32_t>(waters.size());
    if (waters.empty()) {
        stats.tickMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return;
    }

    if (!isPlaying || !physicsWorld || !physicsWorld->isSimulating()) {
        stats.tickMs = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - t0).count();
        return;
    }

    const float gMag = std::abs(gravityZ) > 0.1f ? std::abs(gravityZ) : 9.81f;

    // 2. Apply Multi-Point Archimedes Buoyancy, Wave Pitch/Roll Torque, Water Drag & Auto-Splash!
    for (size_t i = 0; i < gameObjects.size(); ++i) {
        auto& obj = gameObjects[i];
        if (!obj.visible || obj.isLight || obj.meshID == MESH_EMPTY) continue;
        if (!obj.physics.enabled || obj.physics.motionType != PhysicsMotionType::Dynamic) continue;
        if (!obj.buoyancy.enabled) continue;
        if (obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water) continue;

        if (obj.buoyancy.splashCooldown > 0.0f) {
            obj.buoyancy.splashCooldown = std::max(0.0f, obj.buoyancy.splashCooldown - deltaTime);
        }

        glm::vec3 center = glm::vec3(obj.model[3]);
        // Find matching WaterVolume containing (center.x, center.y)
        const ActiveWater* hitWater = nullptr;
        for (const auto& aw : waters) {
            if (center.x >= aw.bMin.x && center.x <= aw.bMax.x &&
                center.y >= aw.bMin.y && center.y <= aw.bMax.y &&
                center.z >= aw.bottomZ) {
                hitWater = &aw;
                break;
            }
        }

        const bool wasInWater = obj.buoyancy.inWater;
        if (!hitWater) {
            obj.buoyancy.inWater = false;
            obj.buoyancy.submergedRatio = 0.0f;
            continue;
        }

        // Compute hull local half-extents for 8-point Archimedes sampling
        glm::vec3 worldHalf = glm::max((obj.aabbMax - obj.aabbMin) * 0.5f, glm::vec3(0.15f));
        float bodyHeight = std::max(0.25f, worldHalf.z * 2.0f);
        float mass = std::max(0.1f, obj.physics.mass);

        // Local corner offsets (scaled by 0.42 so points sit nicely inside hull footprint)
        glm::vec3 samplePts[8];
        int numSamples = 1;
        if (obj.buoyancy.multiPointHull) {
            numSamples = 8;
            static constexpr float sx[8] = { -0.42f,  0.42f, -0.42f,  0.42f, -0.42f,  0.42f, -0.42f,  0.42f };
            static constexpr float sy[8] = { -0.42f, -0.42f,  0.42f,  0.42f, -0.42f, -0.42f,  0.42f,  0.42f };
            static constexpr float sz[8] = { -0.42f, -0.42f, -0.42f, -0.42f,  0.42f,  0.42f,  0.42f,  0.42f };
            for (int k = 0; k < 8; ++k) {
                samplePts[k] = glm::vec3(obj.model * glm::vec4(sx[k], sy[k], sz[k], 1.0f));
            }
        } else {
            samplePts[0] = center;
        }

        float totalSub = 0.0f;
        float surfaceAtCenter = SampleGerstnerWave(center.x, center.y, hitWater->surfaceZ, globalTime, hitWater->vol, config.globalWaveScale);
        float densityRatio = std::clamp(hitWater->vol.density / 1000.0f, 0.2f, 3.0f);
        float effectiveBuoy = obj.buoyancy.buoyancyFactor * config.globalBuoyancyScale * densityRatio;
        float forcePerSample = (mass * gMag * effectiveBuoy) / static_cast<float>(numSamples);

        int submergedPts = 0;
        for (int k = 0; k < numSamples; ++k) {
            const glm::vec3& pt = samplePts[k];
            float waveZ = SampleGerstnerWave(pt.x, pt.y, hitWater->surfaceZ, globalTime, hitWater->vol, config.globalWaveScale);
            if (pt.z < waveZ) {
                submergedPts++;
                float subFrac = std::clamp((waveZ - pt.z) / (bodyHeight * 0.55f), 0.0f, 1.0f);
                totalSub += subFrac;
                // Apply buoyant lift at exact submerged corner -> authentic wave pitch & roll!
                glm::vec3 liftF(0.0f, 0.0f, forcePerSample * subFrac);
                physicsWorld->addForceAtPosition(static_cast<int>(i), liftF, pt);
            }
        }

        float submergedRatio = totalSub / static_cast<float>(numSamples);
        obj.buoyancy.submergedRatio = submergedRatio;
        obj.buoyancy.inWater = (submergedPts > 0);

        if (obj.buoyancy.inWater) {
            stats.submergedBodies++;
            if (effectiveBuoy >= 1.02f) stats.floatingBodies++;
            else stats.sinkingBodies++;

            // Hydrodynamic Drag + Ocean/River Flow Current!
            glm::vec3 bodyVel = physicsWorld->getLinearVelocity(static_cast<int>(i));
            glm::vec3 fluidVel(hitWater->vol.flowVelocity.x, hitWater->vol.flowVelocity.y, 0.0f);
            glm::vec3 relVel = bodyVel - fluidVel;
            float speed = glm::length(relVel);

            // Linear + quadratic water resistance proportional to mass & submerged fraction
            glm::vec3 dragF = -relVel * (hitWater->vol.waterDrag * mass * submergedRatio * (1.0f + 0.18f * speed));
            // Extra vertical bobbing damper so buoyant bodies settle smoothly on waves
            dragF.z -= bodyVel.z * (1.6f * mass * submergedRatio);
            physicsWorld->addForce(static_cast<int>(i), dragF);

            // Angular water damping
            glm::vec3 angVel = physicsWorld->getAngularVelocity(static_cast<int>(i));
            glm::vec3 dampTorque = -angVel * (hitWater->vol.angularDrag * mass * submergedRatio * 0.45f);
            physicsWorld->addTorque(static_cast<int>(i), dampTorque);

            // Entry Edge Trigger: AUTO-SPLASH VFX + 3D SPATIAL AUDIO!
            if (!wasInWater && obj.buoyancy.splashCooldown <= 0.0f) {
                float impactDown = -bodyVel.z;
                if (impactDown >= config.minSplashSpeed) {
                    obj.buoyancy.splashCooldown = 0.65f;
                    stats.totalSplashes++;
                    if (onSplash) {
                        WaterSplashEvent ev{};
                        ev.position     = glm::vec3(center.x, center.y, surfaceAtCenter + 0.05f);
                        ev.impactSpeed  = impactDown;
                        ev.bodyMass     = mass;
                        ev.triggerVFX   = config.autoSplashVFX && hitWater->vol.autoSplashVFX;
                        ev.triggerAudio = config.autoSplashAudio && hitWater->vol.autoSplashAudio;
                        onSplash(ev);
                    }
                }
            }
        }
    }

    stats.tickMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
}

} // namespace Cogent::Physics
