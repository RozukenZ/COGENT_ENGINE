#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "WindSystem.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::Physics {

namespace {

inline int16_t QuantizeCm(float meters) {
    float cm = std::clamp(meters * 100.0f, -32700.0f, 32700.0f);
    return static_cast<int16_t>(cm);
}

inline uint16_t QuantizeRadiusCm(float meters) {
    float cm = std::clamp(meters * 100.0f, 10.0f, 65000.0f);
    return static_cast<uint16_t>(cm);
}

// Fast analytic Camera-Ray Cone + Frustum Visibility test against quantized 16B binary record
inline bool HitByCameraVisibilityRay(
    const glm::vec3& camPos,
    const glm::vec3& camFront,
    const glm::vec3& camRight,
    const glm::vec3& camUp,
    float tanHalfV,
    float tanHalfH,
    float maxRange,
    const glm::vec3& objPos,
    float objRadius)
{
    glm::vec3 toObj = objPos - camPos;
    float fwd = glm::dot(toObj, camFront);
    if (fwd < -objRadius || fwd > (maxRange + objRadius)) return false;

    float depth = std::max(0.15f, fwd);
    float sideX = std::abs(glm::dot(toObj, camRight));
    float sideY = std::abs(glm::dot(toObj, camUp));
    if (sideX > depth * tanHalfH + objRadius * 1.35f) return false;
    if (sideY > depth * tanHalfV + objRadius * 1.35f) return false;
    return true;
}

} // namespace

glm::vec3 WindSystem::getBaseWindDirection() const {
    float az = glm::radians(config.azimuthDeg);
    float pt = glm::radians(config.pitchDeg);
    float cp = std::cos(pt);
    glm::vec3 d(std::cos(az) * cp, std::sin(az) * cp, std::sin(pt));
    float len = glm::length(d);
    return (len > 1e-5f) ? (d / len) : glm::vec3(1.0f, 0.0f, 0.0f);
}

glm::vec3 WindSystem::sampleWindVelocity(const glm::vec3& worldPos, float globalTime) const {
    if (!config.enabled || config.baseSpeed <= 0.001f) return glm::vec3(0.0f);

    glm::vec3 dir = getBaseWindDirection();
    // Deterministic spatial wave phase -> zero popping when an off-camera object wakes!
    float wavePhase = globalTime * config.gustFrequency * 2.4f - glm::dot(worldPos, dir) * 0.35f;
    float gustWave  = 0.5f + 0.5f * std::sin(wavePhase) * 0.65f + 0.35f * std::sin(wavePhase * 2.13f + worldPos.y * 0.25f);
    float speed     = config.baseSpeed * (1.0f + config.gustStrength * (gustWave - 0.35f));

    // Local 3D vortex turbulence (curl-like cross-breeze)
    float turb = config.turbulence * config.baseSpeed * 0.28f;
    glm::vec3 swirl(
        std::sin(globalTime * 2.7f + worldPos.y * 0.7f + worldPos.z * 0.4f),
        std::cos(globalTime * 2.3f + worldPos.x * 0.6f - worldPos.z * 0.5f),
        std::sin(globalTime * 3.1f + worldPos.x * 0.5f + worldPos.y * 0.5f) * 0.45f
    );
    return dir * std::max(0.0f, speed) + swirl * turb;
}

void WindSystem::applyPreset(int presetIdx) {
    config.enabled = true;
    switch (presetIdx) {
        case 0: // Calm Breeze
            config.baseSpeed = 4.5f;  config.gustStrength = 0.25f; config.gustFrequency = 0.7f;  config.turbulence = 0.15f; config.pitchDeg = 0.0f;  break;
        case 1: // Forest Gusts
            config.baseSpeed = 11.0f; config.gustStrength = 0.55f; config.gustFrequency = 1.25f; config.turbulence = 0.42f; config.pitchDeg = 2.0f;  break;
        case 2: // Coastal Gale
            config.baseSpeed = 20.0f; config.gustStrength = 0.65f; config.gustFrequency = 1.65f; config.turbulence = 0.50f; config.pitchDeg = 4.0f;  break;
        case 3: // Hurricane Storm
            config.baseSpeed = 36.0f; config.gustStrength = 0.90f; config.gustFrequency = 2.40f; config.turbulence = 0.85f; config.pitchDeg = 8.0f;  break;
        case 4: // Wind Tunnel Lab (clean steady laminar + controlled aero test)
            config.azimuthDeg = 0.0f; config.pitchDeg = 2.0f;
            config.baseSpeed = 18.0f; config.gustStrength = 0.20f; config.gustFrequency = 1.0f;  config.turbulence = 0.15f; break;
        default:
            break;
    }
}

void WindSystem::restoreRestTransforms(std::vector<GameObject>& gameObjects) {
    for (auto& g : gameObjects) {
        if (!g.wind.enabled) continue;
        if (g.wind.hasRestTransform && g.wind.materialType != WindMaterialType::Rigid) {
            g.model = g.wind.restModel;
            g.localModel = g.model;
        }
        if (!g.surface.hiddenByStitch) {
            g.visible = true;
        }
        g.wind.awakeByCamRay = true;
        g.wind.lastDragForce = glm::vec3(0.0f);
        g.wind.lastLiftForce = glm::vec3(0.0f);
    }
}

void WindSystem::update(
    float deltaTime,
    float globalTime,
    const Camera& camera,
    float aspect,
    std::vector<GameObject>& gameObjects,
    PhysicsWorld* physicsWorld,
    bool isPlaying)
{
    auto t0 = std::chrono::steady_clock::now();

    stats = {};
    binaryPool.clear();

    // [OLD CODE] Ran camera-ray visibility sleep & wind calculations continuously in Edit Mode even when animateInEditMode == false:
    // if (!config.enabled) {
    if (!config.enabled || (!isPlaying && !config.animateInEditMode)) {
        for (auto& g : gameObjects) {
            if (g.wind.enabled && !g.surface.hiddenByStitch) {
                g.visible = true;
                g.wind.awakeByCamRay = false;
                g.wind.lastDragForce = glm::vec3(0.0f);
                g.wind.lastLiftForce = glm::vec3(0.0f);
            }
        }
        return;
    }

    const float safeAspect = std::max(0.25f, aspect);
    const float halfFovRad = glm::radians((camera.fovDegrees * 0.5f) + config.cameraWakeFovPadDeg);
    const float tanHalfV   = std::tan(std::clamp(halfFovRad, 0.1f, 1.45f));
    const float tanHalfH   = tanHalfV * safeAspect;
    const glm::vec3 windDirBase = getBaseWindDirection();

    stats.currentWindSpeed = glm::length(sampleWindVelocity(camera.position + camera.front * 6.0f, globalTime));

    // Phase 1: Pack every WindAffected actor into compact 16-byte binary records & run Camera-Ray Visibility Test!
    for (size_t i = 0; i < gameObjects.size(); ++i) {
        auto& obj = gameObjects[i];
        if (!obj.wind.enabled || obj.wind.materialType == WindMaterialType::None) continue;
        if (obj.surface.hiddenByStitch) continue;

        stats.totalWindActors++;

        // Capture exact rest transform once for soft animated materials (Grass/Leaf/Hair/Cloth/Dust)
        if (!obj.wind.hasRestTransform) {
            obj.wind.restModel = obj.model;
            obj.wind.hasRestTransform = true;
        }

        const bool isRigidAero = (obj.wind.materialType == WindMaterialType::Rigid);
        glm::vec3 worldPos = isRigidAero ? glm::vec3(obj.model[3]) : glm::vec3(obj.wind.restModel[3]);
        glm::vec3 ext = (obj.aabbMax - obj.aabbMin) * 0.5f;
        float radius = std::clamp(glm::length(ext), 0.35f, 12.0f);

        bool awake = true;
        if (config.cameraRayBinarySleep && obj.wind.sleepOffCamera && !isRigidAero) {
            awake = HitByCameraVisibilityRay(
                camera.position, camera.front, camera.right, camera.up,
                tanHalfV, tanHalfH, config.cameraWakeRange,
                worldPos, radius
            );
        }

        WindBinarySleepRecord rec{};
        rec.actorIndex = static_cast<uint32_t>(i);
        rec.posX_cm    = QuantizeCm(worldPos.x);
        rec.posY_cm    = QuantizeCm(worldPos.y);
        rec.posZ_cm    = QuantizeCm(worldPos.z);
        rec.radius_cm  = QuantizeRadiusCm(radius);
        rec.matType    = static_cast<uint8_t>(obj.wind.materialType);
        rec.flexByte   = static_cast<uint8_t>(std::clamp(obj.wind.flexibility * 127.0f, 0.0f, 255.0f));
        rec.flags      = (awake ? 0u : 1u) | (isRigidAero ? 2u : 0u);
        binaryPool.push_back(rec);

        obj.wind.awakeByCamRay = awake;

        if (!awake) {
            // SLEEP MODE: Compact 16-byte binary record only -> 0 ms animation, 0 GPU vertices rendered!
            obj.visible = false;
            stats.sleepingBinary++;
            continue;
        }

        // AWAKE BY CAMERA RAY -> Render & animate smoothly using deterministic globalWindTime!
        obj.visible = true;
        stats.awakeByCamRay++;

        glm::vec3 localWind = sampleWindVelocity(worldPos, globalTime);
        // [PHASE F] True aerodynamic relative airflow: v_rel = v_wind - v_body (prevents bodies from outrunning wind!)
        glm::vec3 relWind = localWind;
        if (isRigidAero && deltaTime > 0.0005f && deltaTime < 0.1f) {
            glm::vec3 bodyVel = (glm::vec3(obj.model[3]) - glm::vec3(obj.prevModel[3])) / deltaTime;
            relWind = localWind - bodyVel;
        }
        float vMag = glm::length(relWind);
        glm::vec3 wDir = (vMag > 1e-4f) ? (relWind / vMag) : windDirBase;

        // Aerodynamic dynamic pressure q = 0.5 * rho * |v_rel|^2
        float q = 0.5f * config.airDensity * vMag * vMag;
        float dragMag = q * obj.wind.dragCoeff * obj.wind.surfaceArea;
        float liftMag = q * obj.wind.liftCoeff * obj.wind.surfaceArea;

        glm::vec3 dragForce = wDir * dragMag;
        // Lift acts perpendicular to airflow toward +Z (airfoil lift)
        glm::vec3 sideAxis  = glm::cross(wDir, glm::vec3(0.0f, 0.0f, 1.0f));
        glm::vec3 liftDir   = (glm::length(sideAxis) > 1e-4f)
            ? glm::normalize(glm::cross(sideAxis, wDir))
            : glm::vec3(0.0f, 0.0f, 1.0f);
        if (liftDir.z < 0.0f) liftDir = -liftDir;
        glm::vec3 liftForce = liftDir * liftMag;

        obj.wind.lastDragForce = dragForce;
        obj.wind.lastLiftForce = liftForce;
        stats.maxDragNewtons = std::max(stats.maxDragNewtons, dragMag);
        stats.maxLiftNewtons = std::max(stats.maxLiftNewtons, liftMag);

        if (isRigidAero) {
            // Apply real Aerodynamic Drag + Lift forces to Jolt Dynamic RigidBody in Play Mode!
            if (isPlaying && physicsWorld && physicsWorld->isSimulating()
                && obj.physics.enabled && obj.physics.motionType == PhysicsMotionType::Dynamic) {
                // [OLD CODE] glm::vec3 totalAeroF = (dragForce + liftForce) * 0.25f;
                glm::vec3 totalAeroF = (dragForce + liftForce) * 0.06f;
                float fMag = glm::length(totalAeroF);
                if (fMag > 65.0f) totalAeroF *= (65.0f / fMag); // Safe aerodynamic impulse cap
                physicsWorld->addForce(static_cast<int>(i), totalAeroF);
                stats.aeroBodiesPushed++;
            }
            continue;
        }

        // Soft Material Animation (Grass / Leaf / Hair / Cloth / Dust) — ONLY for Camera-Ray Awake objects!
        if (!isPlaying && !config.animateInEditMode) continue;

        float flex = std::clamp(obj.wind.flexibility, 0.0f, 2.5f);
        float stiff = std::max(0.15f, obj.wind.stiffness);
        float windFactor = std::clamp(vMag / 16.0f, 0.0f, 2.2f) * (flex / (0.45f + stiff));

        // Deterministic world-space phase -> seamless wake/sleep transitions with ZERO visual jump!
        float spatialSeed = worldPos.x * 0.73f + worldPos.y * 0.59f + worldPos.z * 0.41f;
        glm::mat4 baseM   = obj.wind.restModel;

        // Bend axis perpendicular to wind in XY plane
        glm::vec3 bendAxis = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), wDir);
        if (glm::length(bendAxis) < 1e-4f) bendAxis = glm::vec3(0.0f, 1.0f, 0.0f);
        else bendAxis = glm::normalize(bendAxis);

        switch (obj.wind.materialType) {
            case WindMaterialType::Grass: {
                float sway = (0.35f + 0.65f * (0.5f + 0.5f * std::sin(globalTime * 4.2f + spatialSeed))) * windFactor;
                float tiltAngle = std::clamp(sway * 0.55f, -0.85f, 0.85f);
                glm::mat4 anim = glm::translate(glm::mat4(1.0f), worldPos)
                               * glm::rotate(glm::mat4(1.0f), tiltAngle, bendAxis)
                               * glm::translate(glm::mat4(1.0f), -worldPos) * baseM;
                obj.model = anim;
                obj.localModel = anim;
                break;
            }
            case WindMaterialType::Leaf: {
                float flutter = std::sin(globalTime * 9.5f + spatialSeed * 2.1f) * 0.35f * windFactor;
                float twist   = std::cos(globalTime * 6.8f + spatialSeed * 1.4f) * 0.42f * windFactor;
                glm::mat4 anim = glm::translate(glm::mat4(1.0f), worldPos + wDir * (0.12f * windFactor))
                               * glm::rotate(glm::mat4(1.0f), flutter, bendAxis)
                               * glm::rotate(glm::mat4(1.0f), twist, glm::vec3(0.0f, 0.0f, 1.0f))
                               * glm::translate(glm::mat4(1.0f), -worldPos) * baseM;
                obj.model = anim;
                obj.localModel = anim;
                break;
            }
            case WindMaterialType::Hair: {
                float flow  = (0.45f + 0.35f * std::sin(globalTime * 5.4f + spatialSeed)) * windFactor;
                float waveZ = std::sin(globalTime * 7.2f + spatialSeed * 1.7f) * 0.14f * windFactor;
                glm::mat4 anim = glm::translate(glm::mat4(1.0f), worldPos + wDir * (0.18f * flow) + glm::vec3(0.0f, 0.0f, waveZ))
                               * glm::rotate(glm::mat4(1.0f), std::clamp(flow * 0.65f, -1.0f, 1.0f), bendAxis)
                               * glm::translate(glm::mat4(1.0f), -worldPos) * baseM;
                obj.model = anim;
                obj.localModel = anim;
                break;
            }
            case WindMaterialType::Cloth: {
                float billow = (0.40f + 0.45f * std::sin(globalTime * 6.5f - glm::dot(worldPos, wDir) * 1.5f)) * windFactor;
                float ripple = std::sin(globalTime * 11.0f + spatialSeed * 2.0f) * 0.18f * windFactor;
                glm::mat4 anim = glm::translate(glm::mat4(1.0f), worldPos + wDir * (0.22f * billow))
                               * glm::rotate(glm::mat4(1.0f), std::clamp(billow * 0.60f + ripple, -1.05f, 1.05f), bendAxis)
                               * glm::translate(glm::mat4(1.0f), -worldPos) * baseM;
                obj.model = anim;
                obj.localModel = anim;
                break;
            }
            case WindMaterialType::Dust: {
                // Continuous looping aerodynamic drift along wind tunnel corridor!
                float loopLen = 14.0f;
                float drift   = std::fmod(globalTime * std::max(0.5f, vMag * 0.35f * flex) + std::abs(spatialSeed) * 3.7f, loopLen) - loopLen * 0.5f;
                float eddyY   = std::sin(globalTime * 3.8f + spatialSeed * 2.3f) * 0.45f * windFactor;
                float eddyZ   = std::cos(globalTime * 4.4f + spatialSeed * 1.9f) * 0.35f * windFactor;
                glm::vec3 offset = wDir * drift + glm::vec3(0.0f, eddyY, eddyZ);
                glm::mat4 anim = glm::translate(glm::mat4(1.0f), offset) * baseM;
                obj.model = anim;
                obj.localModel = anim;
                break;
            }
            default:
                break;
        }
    }

    stats.binaryBytesUsed = static_cast<uint32_t>(binaryPool.size() * sizeof(WindBinarySleepRecord));
    stats.tickMs = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
}

} // namespace Cogent::Physics
