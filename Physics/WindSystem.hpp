#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "PhysicsWorld.hpp"

namespace Cogent::Physics {

// Exact 16-byte Binary Sleep Record for off-camera wind objects (10,000 objects = only 160 KB L2 cache!)
struct WindBinarySleepRecord {
    uint32_t actorIndex; // 4 B: Index in gameObjects
    int16_t  posX_cm;    // 2 B: Quantized world X in cm (+/-327.67 m)
    int16_t  posY_cm;    // 2 B: Quantized world Y in cm
    int16_t  posZ_cm;    // 2 B: Quantized world Z in cm
    uint16_t radius_cm;  // 2 B: Bounding sphere radius in cm
    uint8_t  matType;    // 1 B: WindMaterialType
    uint8_t  flexByte;   // 1 B: Quantized flexibility
    uint8_t  flags;      // 1 B: bit0=sleeping, bit1=dynamicRigid
    uint8_t  reserved;   // 1 B: padding -> exact 16 bytes
};
static_assert(sizeof(WindBinarySleepRecord) == 16, "WindBinarySleepRecord must be exact 16 bytes!");

struct WindConfig {
    bool  enabled              = true;
    float azimuthDeg           = 0.0f;   // 0 deg = blowing toward +X, 90 deg = +Y
    float pitchDeg             = 0.0f;   // Vertical tilt (-45..+45 deg)
    float baseSpeed            = 12.0f;  // Wind velocity in m/s (0..50)
    float gustStrength         = 0.45f;  // Gust amplitude ratio (0..1.5)
    float gustFrequency        = 1.15f;  // Gust wave frequency (Hz)
    float turbulence           = 0.35f;  // Local vortex turbulence
    float airDensity           = 1.225f; // Sea-level standard rho (kg/m^3)
    bool  cameraRayBinarySleep = true;   // Sleep objects outside camera visibility ray as 16B binary records!
    float cameraWakeRange      = 55.0f;  // Max camera visibility ray range (m)
    float cameraWakeFovPadDeg  = 6.0f;   // Small angular pad so waking happens seamlessly before entering edge!
    // [OLD CODE] Enabled annoying animated wind streamlines & foliage sway continuously in Edit Mode!
    // bool  showWindVisuals      = true;   // Draw 3D Wind Tunnel streamlines & Drag/Lift vectors in Viewport
    // bool  animateInEditMode    = true;   // Preview grass/leaf/hair/cloth sway live even while editing!
    bool  showWindVisuals      = false;  // [FIX-02] OFF by default; enable explicitly in Wind Studio or Play
    bool  animateInEditMode    = false;  // [FIX-02] Keep Edit Mode calm; only animate wind in Play Mode unless user opts in
};

struct WindStats {
    uint32_t totalWindActors    = 0;
    uint32_t awakeByCamRay      = 0;
    uint32_t sleepingBinary     = 0;
    uint32_t binaryBytesUsed    = 0;
    uint32_t aeroBodiesPushed   = 0;
    float    currentWindSpeed   = 0.0f;
    float    maxDragNewtons     = 0.0f;
    float    maxLiftNewtons     = 0.0f;
    float    tickMs             = 0.0f;
};

// [PHASE F - v0.7.0-alpha] Camera-Ray Visibility Binary Wind & Aerodynamics Engine
// Objects outside the camera visibility ray pack into 16-byte binary records (0 ms anim, 0 GPU render!).
// Objects hit by the camera visibility ray wake smoothly via deterministic global phase = f(worldPos, globalWindTime).
// Rigid aerodynamic bodies receive genuine Jolt Physics Drag (0.5*rho*v^2*Cd*A) + Lift + Gust Turbulence!
class WindSystem {
public:
    WindSystem() = default;

    void update(
        float deltaTime,
        float globalTime,
        const Camera& camera,
        float aspect,
        std::vector<GameObject>& gameObjects,
        PhysicsWorld* physicsWorld,
        bool isPlaying
    );

    // Restores all wind-animated flora/hair/cloth to their exact rest transforms & wakes all visibility flags
    void restoreRestTransforms(std::vector<GameObject>& gameObjects);

    // Evaluates local wind velocity vector (m/s) at world position (deterministic, smooth gusts)
    glm::vec3 sampleWindVelocity(const glm::vec3& worldPos, float globalTime) const;
    glm::vec3 getBaseWindDirection() const;

    void applyPreset(int presetIdx); // 0=Calm Breeze, 1=Forest Gusts, 2=Coastal Gale, 3=Hurricane, 4=Wind Tunnel Lab

    WindConfig& GetConfig() { return config; }
    const WindConfig& GetConfig() const { return config; }
    const WindStats& GetStats() const { return stats; }
    const std::vector<WindBinarySleepRecord>& GetBinaryRecords() const { return binaryPool; }

private:
    WindConfig config{};
    WindStats  stats{};
    std::vector<WindBinarySleepRecord> binaryPool;
};

} // namespace Cogent::Physics
