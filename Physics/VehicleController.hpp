#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <array>
#include <cstdint>
#include <functional>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

namespace Cogent::Physics {

// ============================================================================
// [FIX-87] 3D Raycast Vehicle Physics (Pacejka Magic Formula Tire Model)
// Based on:
//   1. Hans B. Pacejka (2006) "Tire and Vehicle Dynamics" Magic Formula:
//        F(k) = D * sin(C * atan(B*k - E*(B*k - atan(B*k))))
//   2. Hooke Spring-Damper 4-Wheel Suspension + Anti-Roll Bar:
//        F_s  = max(0, k*(L0 - L) - c * dL/dt)
//   3. Exact Ackermann Steering Geometry:
//        cot(delta_out) - cot(delta_in) = W_track / L_wheelbase  (delta_in > delta_out)
//   4. 5-Speed Automatic Drivetrain, Engine Torque Curve, ABS & Handbrake Drift
// ============================================================================

struct PacejkaParams {
    float B = 10.0f; // Stiffness factor (peaks near kappa ~ 0.12..0.15)
    float C = 1.90f; // Shape factor
    float D = 1.15f; // Peak friction coefficient mu
    float E = 0.97f; // Curvature factor (post-peak falloff)
};

struct VehicleConfig {
    float         massKg              = 1350.0f;
    glm::vec3     chassisHalfExtents  = glm::vec3(0.95f, 2.15f, 0.48f); // Right(X), Forward(Y), Up(Z)
    float         wheelbase           = 2.70f;  // Distance front-to-rear axle (m)
    float         trackWidth          = 1.65f;  // Distance left-to-right wheels (m)
    float         wheelRadius         = 0.36f;  // Tire radius (m)
    float         suspensionRestLen   = 0.42f;  // Unloaded spring length (m)
    float         suspensionStiffness = 38000.0f; // N/m per wheel
    float         suspensionDamping   = 4800.0f;  // N*s/m per wheel
    float         antiRollStiffness   = 6500.0f;  // N/m lateral anti-roll bar
    float         peakTorqueNm        = 520.0f; // Peak engine torque (N*m)
    float         brakeForceN         = 14000.0f;
    float         maxSteerDeg         = 34.0f;
    float         aeroDragCoeff       = 0.34f;
    bool          absEnabled          = true;
    bool          allWheelDrive       = true;
    PacejkaParams pacejkaLong{ 10.0f, 1.90f, 1.15f, 0.97f };
    PacejkaParams pacejkaLat { 10.0f, 1.90f, 1.20f, 0.97f };
};

struct VehicleInput {
    float throttle  = 0.0f;  // [0..1]
    float brake     = 0.0f;  // [0..1]
    float steer     = 0.0f;  // [-1..+1] (-1 = Left, +1 = Right)
    bool  handbrake = false; // Locks rear wheels / triggers drift
};

struct WheelTelemetry {
    glm::vec3 rayOriginWorld{ 0.0f };
    glm::vec3 contactPointWorld{ 0.0f };
    glm::vec3 contactNormalWorld{ 0.0f, 0.0f, 1.0f };
    glm::vec3 tireForceWorld{ 0.0f };
    float     suspensionLength = 0.42f;
    float     compression      = 0.0f; // [0..1]
    float     suspensionForceN = 0.0f;
    float     slipRatio        = 0.0f;
    float     slipAngleRad     = 0.0f;
    float     steerAngleRad    = 0.0f;
    float     spinAngleRad     = 0.0f;
    bool      grounded         = false;
};

struct VehicleState {
    glm::vec3 position{ 0.0f, 0.0f, 0.95f };
    glm::quat orientation{ 1.0f, 0.0f, 0.0f, 0.0f }; // Local +X=Right, +Y=Forward, +Z=Up
    glm::vec3 linearVel{ 0.0f };
    glm::vec3 angularVel{ 0.0f };
    float     forwardSpeedMs = 0.0f;
    float     engineRpm      = 1000.0f;
    int       currentGear    = 1; // 1..5
    int       groundedCount  = 0;
    std::array<WheelTelemetry, 4> wheels{}; // 0=FL, 1=FR, 2=RL, 3=RR
};

struct GroundHit {
    bool      hit = false;
    float     distance = 0.0f;
    glm::vec3 point{ 0.0f };
    glm::vec3 normal{ 0.0f, 0.0f, 1.0f };
};

class VehicleSimulator {
public:
    using RaycastFn = std::function<GroundHit(const glm::vec3& origin, const glm::vec3& dir, float maxDist)>;

    // --- Pure Mathematical Primitives (Unit-Testable!) ---
    // Exact Pacejka Magic Formula: F(k) = D * sin(C * atan(B*k - E*(B*k - atan(B*k))))
    static float EvaluatePacejka(float slip, const PacejkaParams& p);

    // Exact Ackermann Steering: cot(delta_out) - cot(delta_in) = trackWidth / wheelbase
    // Returns (leftWheelRad, rightWheelRad) for steerCenterRad (>0 = turn right, <0 = turn left)
    static void ComputeAckermannAngles(
        float steerCenterRad,
        float wheelbase,
        float trackWidth,
        float& outLeftRad,
        float& outRightRad
    );

    // Hooke Spring-Damper Suspension Force: F_s = max(0, k*(L0 - L) - c * dL/dt)
    static float ComputeSuspensionForce(
        float restLen,
        float curLen,
        float prevLen,
        float dt,
        float stiffness,
        float damping
    );

    // Realistic Engine Torque Curve (Nm) across 800..7200 RPM
    static float EvaluateEngineTorqueNm(float rpm, float peakTorqueNm);

    // Default flat ground raycast at z = groundZ
    static RaycastFn MakeFlatGroundRaycast(float groundZ = 0.0f);

    // --- Stateful 4-Wheel Raycast Simulation ---
    void reset(const glm::vec3& startPos, const glm::quat& startRot = glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    void step(float dt, const VehicleInput& input, const RaycastFn& raycast = nullptr);

    bool hasNaN() const;
    glm::mat4 getModelMatrix() const;
    glm::vec3 getWheelLocalRestPos(int wheelIdx) const;

    VehicleConfig&       getConfig() { return m_cfg; }
    const VehicleConfig& getConfig() const { return m_cfg; }
    const VehicleState&  getState()  const { return m_state; }

private:
    VehicleConfig m_cfg{};
    VehicleState  m_state{};
    std::array<float, 4> m_prevSuspLen{ 0.42f, 0.42f, 0.42f, 0.42f };
};

} // namespace Cogent::Physics
