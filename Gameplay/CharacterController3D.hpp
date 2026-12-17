#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <functional>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Cogent::Gameplay {

// ============================================================================
// [FIX-88] 3D Kinematic Character Controller (Collide-and-Slide, Step-Up,
// Slope Limit, Moving Platform Carrier, Parkour Vault/Mantle) +
// Continuous Solar Elevation Day-Night Cycle (Planckian Kelvin + Sky Sync)
// ============================================================================

enum class LocomotionState3D : int {
    Grounded     = 0,
    Airborne     = 1,
    SlidingSteep = 2,
    Vaulting     = 3
};

struct Character3DConfig {
    float capsuleRadius    = 0.35f;   // Capsule radius (m)
    float capsuleHeight    = 1.80f;   // Total character height (m, Z-up)
    float moveSpeed        = 5.50f;   // Walk/run speed (m/s)
    float sprintSpeed      = 8.50f;   // Sprint speed (m/s)
    float jumpSpeed        = 7.20f;   // Jump launch velocity (+Z, m/s)
    float gravity          = -20.0f;  // Gravity acceleration (-Z, m/s^2)
    float stepOffset       = 0.40f;   // Max auto stair step-up height (m)
    float maxSlopeDeg      = 45.0f;   // Max walkable slope angle (deg)
    float groundSnapDist   = 0.14f;   // Downward snap distance on stairs/slopes (m)
    bool  enableParkourVault = true;  // Enable Parkour Vault/Mantle over low ledges
    float vaultMinHeight   = 0.45f;   // Min obstacle height above feet for vault (m)
    float vaultMaxHeight   = 1.45f;   // Max obstacle height above feet for vault (m)
    float vaultReachDist   = 0.65f;   // Forward detection probe beyond capsule radius (m)
    float vaultDurationSec = 0.36f;   // Smooth vault arc duration (s)
};

struct Character3DInput {
    glm::vec2 moveDirXY{ 0.0f, 0.0f }; // World XY movement direction (length <= 1)
    bool      jumpPressed  = false;
    bool      sprintHeld   = false;
    bool      vaultPressed = false;
};

struct Character3DState {
    glm::vec3         position{ 0.0f, 0.0f, 0.0f };       // Foot bottom position (Z-up)
    glm::vec3         velocity{ 0.0f, 0.0f, 0.0f };
    glm::vec3         groundNormal{ 0.0f, 0.0f, 1.0f };
    glm::vec3         platformVelocity{ 0.0f, 0.0f, 0.0f };
    bool              grounded           = false;
    bool              onSteepSlope       = false;
    float             slopeAngleDeg      = 0.0f;
    LocomotionState3D state              = LocomotionState3D::Airborne;
    uint64_t          standingPlatformId = 0;

    // Active Vault/Mantle interpolation state
    float             vaultTimer         = 0.0f;
    glm::vec3         vaultStartPos{ 0.0f };
    glm::vec3         vaultTargetPos{ 0.0f };

    // Telemetry counters
    uint32_t          stepsClimbed       = 0;
    uint32_t          vaultCount         = 0;
};

struct SolidBoxObstacle {
    uint64_t  id = 0;
    glm::vec3 aabbMin{ 0.0f };
    glm::vec3 aabbMax{ 0.0f };
    glm::vec3 velocity{ 0.0f }; // Non-zero for Moving Platforms!
};

struct SlopedRampObstacle {
    uint64_t  id = 0;
    glm::vec2 minXY{ 0.0f };
    glm::vec2 maxXY{ 0.0f };
    glm::vec2 uphillDir{ 0.0f, 1.0f }; // Unit XY vector pointing uphill
    float     startProj     = 0.0f;    // dot(rampStartXY, uphillDir)
    float     baseZ         = 0.0f;    // Height at startProj
    float     maxZ          = 10.0f;   // Top cap height
    float     slopeAngleDeg = 30.0f;   // Slope inclination in degrees (0..89)
    glm::vec3 velocity{ 0.0f };        // Non-zero if ramp is moving

    glm::vec3 getSurfaceNormal() const;
    float     sampleHeightAt(float x, float y) const;
};

struct CharacterCollisionWorld {
    bool                             hasGroundPlane = true;
    float                            groundZ        = 0.0f;
    std::function<float(float, float)> terrainHeightFn;
    std::vector<SolidBoxObstacle>    boxes;
    std::vector<SlopedRampObstacle>  ramps;
};

class CharacterController3D {
public:
    // --- Pure Mathematical Primitives (Unit-Testable!) ---
    // Collide-and-Slide projection: v_slide = v - (v . n) * n
    static glm::vec3 ComputeSlideVelocity(const glm::vec3& velocity, const glm::vec3& normal);

    // Slope angle in degrees relative to +Z up: acos(clamp(n.z, -1, 1))
    static float ComputeSlopeAngleDeg(const glm::vec3& normal);

    // Walkability check: acos(n . u) <= maxSlopeDeg
    static bool IsWalkableSlope(const glm::vec3& normal, float maxSlopeDeg);

    CharacterController3D() = default;
    explicit CharacterController3D(const Character3DConfig& cfg) : m_config(cfg) {}

    void reset(const glm::vec3& footPos);
    void step(float dt, const Character3DInput& input, const CharacterCollisionWorld& world);

    Character3DConfig&       getConfig()       { return m_config; }
    const Character3DConfig& getConfig() const { return m_config; }
    Character3DState&        getState()        { return m_state; }
    const Character3DState&  getState()  const { return m_state; }

    // Builds world model matrix for a standard capsule mesh centered at footPos.z + halfHeight
    glm::mat4 getActorModelMatrix(float meshHalfHeight, float yawRad = 0.0f) const;

private:
    bool capsuleOverlapsBox(const glm::vec3& footPos, const SolidBoxObstacle& box, float margin = 0.0f) const;
    bool hasHeadroomClearance(const glm::vec3& footPos, const CharacterCollisionWorld& world, uint64_t ignoreBoxId = 0) const;
    bool tryInitiateVault(const glm::vec2& moveDirXY, const CharacterCollisionWorld& world);

    Character3DConfig m_config{};
    Character3DState  m_state{};
};

// ============================================================================
// [FIX-88] Continuous Solar Elevation Day-Night Cycle Controller
//   theta_sun(t) = 2 * pi * (t_hour - 6.0) / 24.0
//   06:00 -> 0 deg (sunrise), 12:00 -> 90 deg (zenith),
//   18:00 -> 0 deg (sunset),  00:00 -> -90 deg (midnight)
// ============================================================================

struct DayNightState {
    float     timeOfDayHours   = 12.0f;
    float     orbitAngleRad    = 0.0f;  // 2*pi*(t - 6)/24
    float     elevationDeg     = 90.0f; // [-90..+90] deg above horizon
    glm::vec3 sunPositionDir{ 0.0f, 0.0f, 1.0f };  // Unit vector pointing toward sun
    glm::vec3 sunLightDir{ 0.0f, 0.0f, -1.0f };    // Direction light travels (-sunPositionDir)
    float     kelvin           = 6000.0f;
    glm::vec3 sunColor{ 1.0f, 0.98f, 0.94f };
    float     sunIntensity     = 2.5f;
    glm::vec3 skyZenith{ 0.06f, 0.14f, 0.34f };
    glm::vec3 skyHorizon{ 0.36f, 0.52f, 0.72f };
    glm::vec3 skyGround{ 0.08f, 0.09f, 0.11f };
    float     ambientIntensity = 1.0f;
    float     rayleighScale    = 1.0f;
    float     mieScale         = 1.0f;
    bool      isNight          = false;
};

class DayNightController {
public:
    // Exact solar orbital angle: theta_sun(t) = 2*pi * (t_hour - 6) / 24
    static float ComputeSolarOrbitAngleRad(float timeOfDayHours);

    // Solar elevation angle above horizon in degrees: [-90, +90]
    static float ComputeSolarElevationDeg(float timeOfDayHours);

    // Planckian Blackbody Kelvin (1500K..12000K) to linear RGB
    static glm::vec3 KelvinToLinearRGB(float kelvin);

    // Advances time-of-day hour wrapping cleanly into [0, 24)
    static float AdvanceTimeOfDay(float currentHour, float dtSeconds, float cycleSpeed);

    // Computes full synchronized sun direction, Kelvin color, intensity & Rayleigh/Mie sky
    static DayNightState Evaluate(float timeOfDayHours, float azimuthTiltDeg = 18.0f);

    // Builds an orthonormal model matrix for a Directional Light actor whose getLightDirection() == -model[2]
    static glm::mat4 BuildDirectionalLightMatrix(const glm::vec3& position, const glm::vec3& lightTravelDir);
};

} // namespace Cogent::Gameplay
