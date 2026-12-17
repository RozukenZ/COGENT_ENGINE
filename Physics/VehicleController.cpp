#include "VehicleController.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::Physics {

namespace {
constexpr float kPi = 3.14159265358979323846f;
constexpr float kGearRatios[5] = { 3.20f, 2.10f, 1.50f, 1.12f, 0.88f };
constexpr float kFinalDrive    = 3.70f;
} // namespace

float VehicleSimulator::EvaluatePacejka(float slip, const PacejkaParams& p) {
    const float bx = p.B * slip;
    const float inner = bx - p.E * (bx - std::atan(bx));
    return p.D * std::sin(p.C * std::atan(inner));
}

void VehicleSimulator::ComputeAckermannAngles(
    float steerCenterRad,
    float wheelbase,
    float trackWidth,
    float& outLeftRad,
    float& outRightRad)
{
    if (std::abs(steerCenterRad) < 1e-5f || wheelbase <= 1e-4f) {
        outLeftRad  = 0.0f;
        outRightRad = 0.0f;
        return;
    }

    const float sign = (steerCenterRad >= 0.0f) ? 1.0f : -1.0f;
    const float mag  = std::clamp(std::abs(steerCenterRad), 1e-5f, 1.25f);
    const float R    = wheelbase / std::tan(mag);
    const float halfT = 0.5f * std::max(0.0f, trackWidth);

    // Inner wheel has tighter turn radius (R - W/2) -> sharper angle delta_in > delta_out!
    const float rInner = std::max(0.25f, R - halfT);
    const float rOuter = R + halfT;
    const float aInner = std::atan(wheelbase / rInner);
    const float aOuter = std::atan(wheelbase / rOuter);

    if (sign > 0.0f) {
        // Turning Right: Right wheel is inner, Left wheel is outer
        outRightRad =  aInner;
        outLeftRad  =  aOuter;
    } else {
        // Turning Left: Left wheel is inner, Right wheel is outer
        outLeftRad  = -aInner;
        outRightRad = -aOuter;
    }
}

float VehicleSimulator::ComputeSuspensionForce(
    float restLen,
    float curLen,
    float prevLen,
    float dt,
    float stiffness,
    float damping)
{
    const float compression = std::max(0.0f, restLen - curLen);
    const float dLdt        = (dt > 1e-6f) ? ((curLen - prevLen) / dt) : 0.0f;
    // F_s = k*(L0 - L) - c * dL/dt  (note: when compressing, curLen < prevLen -> dLdt < 0 -> damper adds upward resisting force!)
    return std::max(0.0f, stiffness * compression - damping * dLdt);
}

float VehicleSimulator::EvaluateEngineTorqueNm(float rpm, float peakTorqueNm) {
    const float r = std::clamp(rpm, 800.0f, 7200.0f);
    float norm = 0.72f;
    if (r < 4200.0f) {
        norm = 0.65f + 0.35f * ((r - 800.0f) / 3400.0f);
    } else {
        norm = 1.00f - 0.28f * ((r - 4200.0f) / 3000.0f);
    }
    return peakTorqueNm * std::clamp(norm, 0.35f, 1.0f);
}

VehicleSimulator::RaycastFn VehicleSimulator::MakeFlatGroundRaycast(float groundZ) {
    return [groundZ](const glm::vec3& origin, const glm::vec3& dir, float maxDist) -> GroundHit {
        GroundHit h{};
        if (std::abs(dir.z) < 1e-6f) return h;
        const float t = (groundZ - origin.z) / dir.z;
        if (t >= 0.0f && t <= maxDist) {
            h.hit      = true;
            h.distance = t;
            h.point    = origin + dir * t;
            h.normal   = glm::vec3(0.0f, 0.0f, 1.0f);
        }
        return h;
    };
}

glm::vec3 VehicleSimulator::getWheelLocalRestPos(int wheelIdx) const {
    const float hx = 0.5f * m_cfg.trackWidth;
    const float hy = 0.5f * m_cfg.wheelbase;
    const float hz = -m_cfg.chassisHalfExtents.z * 0.35f;
    switch (wheelIdx) {
        case 0: return glm::vec3(-hx,  hy, hz); // Front-Left
        case 1: return glm::vec3( hx,  hy, hz); // Front-Right
        case 2: return glm::vec3(-hx, -hy, hz); // Rear-Left
        default: return glm::vec3(hx, -hy, hz); // Rear-Right
    }
}

void VehicleSimulator::reset(const glm::vec3& startPos, const glm::quat& startRot) {
    m_state = VehicleState{};
    m_state.position    = startPos;
    m_state.orientation = glm::normalize(startRot);
    m_prevSuspLen.fill(m_cfg.suspensionRestLen);
    for (int i = 0; i < 4; ++i) {
        m_state.wheels[static_cast<size_t>(i)].suspensionLength = m_cfg.suspensionRestLen;
    }
}

void VehicleSimulator::step(float dt, const VehicleInput& input, const RaycastFn& raycast) {
    if (dt <= 1e-6f) return;
    dt = std::min(dt, 0.0333f);

    const RaycastFn probe = raycast ? raycast : MakeFlatGroundRaycast(0.0f);
    const float mass = std::max(200.0f, m_cfg.massKg);
    const glm::vec3 fullDims = m_cfg.chassisHalfExtents * 2.0f;
    const glm::vec3 invInertia(
        12.0f / (mass * (fullDims.y * fullDims.y + fullDims.z * fullDims.z)),
        12.0f / (mass * (fullDims.x * fullDims.x + fullDims.z * fullDims.z)),
        12.0f / (mass * (fullDims.x * fullDims.x + fullDims.y * fullDims.y))
    );

    // Local axes in world space (+X Right, +Y Forward, +Z Up)
    const glm::mat3 rotMat  = glm::mat3_cast(m_state.orientation);
    const glm::vec3 vRight  = rotMat[0];
    const glm::vec3 vFwd    = rotMat[1];
    const glm::vec3 vUp     = rotMat[2];

    const float fwdSpeed = glm::dot(m_state.linearVel, vFwd);
    m_state.forwardSpeedMs = fwdSpeed;

    // 5-Speed Automatic Gearbox & Engine RPM
    const float wheelAngVel = std::abs(fwdSpeed) / std::max(0.15f, m_cfg.wheelRadius);
    const int gIdx = std::clamp(m_state.currentGear - 1, 0, 4);
    const float rawRpm = (wheelAngVel * kGearRatios[gIdx] * kFinalDrive * 60.0f) / (2.0f * kPi);
    m_state.engineRpm = std::clamp(std::max(1000.0f, rawRpm + input.throttle * 650.0f), 900.0f, 7000.0f);
    if (m_state.engineRpm > 6100.0f && m_state.currentGear < 5) m_state.currentGear++;
    if (m_state.engineRpm < 2100.0f && m_state.currentGear > 1) m_state.currentGear--;

    const float gearRatio   = kGearRatios[std::clamp(m_state.currentGear - 1, 0, 4)] * kFinalDrive;
    const float engineTrq   = EvaluateEngineTorqueNm(m_state.engineRpm, m_cfg.peakTorqueNm) * std::clamp(input.throttle, 0.0f, 1.0f);
    const float totalDriveF = (engineTrq * gearRatio) / std::max(0.15f, m_cfg.wheelRadius);

    // Exact Ackermann Steering Angles for Front Wheels
    const float maxSteerRad = glm::radians(std::clamp(m_cfg.maxSteerDeg, 5.0f, 55.0f));
    float steerLeftRad = 0.0f, steerRightRad = 0.0f;
    ComputeAckermannAngles(std::clamp(input.steer, -1.0f, 1.0f) * maxSteerRad,
                           m_cfg.wheelbase, m_cfg.trackWidth, steerLeftRad, steerRightRad);

    glm::vec3 forceAccum(0.0f, 0.0f, -9.81f * mass); // Gravity
    glm::vec3 torqueAccum(0.0f);

    // Aerodynamic drag F_drag = -0.5 * rho * Cd * A * v * |v|
    const float speed = glm::length(m_state.linearVel);
    if (speed > 1e-4f) {
        const float frontalArea = (m_cfg.chassisHalfExtents.x * 2.0f) * (m_cfg.chassisHalfExtents.z * 2.0f);
        forceAccum -= m_state.linearVel * (0.5f * 1.225f * m_cfg.aeroDragCoeff * frontalArea * speed);
    }

    int groundedCnt = 0;
    const float maxRayLen = m_cfg.suspensionRestLen + m_cfg.wheelRadius;
    std::array<float, 4> wheelSuspF{ 0.0f, 0.0f, 0.0f, 0.0f };

    // First pass: Raycast & Hooke Spring-Damper Suspension
    for (int i = 0; i < 4; ++i) {
        auto& w = m_state.wheels[static_cast<size_t>(i)];
        const glm::vec3 localMount = getWheelLocalRestPos(i);
        const glm::vec3 worldMount = m_state.position + rotMat * localMount;
        w.rayOriginWorld = worldMount;
        w.steerAngleRad  = (i == 0) ? steerLeftRad : ((i == 1) ? steerRightRad : 0.0f);

        const GroundHit hit = probe(worldMount, -vUp, maxRayLen);
        if (hit.hit) {
            w.grounded           = true;
            w.contactPointWorld  = hit.point;
            w.contactNormalWorld = hit.normal;
            w.suspensionLength   = std::clamp(hit.distance - m_cfg.wheelRadius, 0.0f, m_cfg.suspensionRestLen);
            w.compression        = 1.0f - (w.suspensionLength / std::max(0.05f, m_cfg.suspensionRestLen));
            w.suspensionForceN   = ComputeSuspensionForce(
                m_cfg.suspensionRestLen, w.suspensionLength, m_prevSuspLen[static_cast<size_t>(i)],
                dt, m_cfg.suspensionStiffness, m_cfg.suspensionDamping);
            wheelSuspF[static_cast<size_t>(i)] = w.suspensionForceN;
            ++groundedCnt;
        } else {
            w.grounded         = false;
            w.suspensionLength = m_cfg.suspensionRestLen;
            w.compression      = 0.0f;
            w.suspensionForceN = 0.0f;
            w.tireForceWorld   = glm::vec3(0.0f);
            w.slipRatio        = 0.0f;
            w.slipAngleRad     = 0.0f;
        }
        m_prevSuspLen[static_cast<size_t>(i)] = w.suspensionLength;
    }

    // Anti-roll bar stabilization across Front (0-1) and Rear (2-3) axle pairs
    for (int axle = 0; axle < 2; ++axle) {
        const int iL = axle * 2;
        const int iR = axle * 2 + 1;
        if (m_state.wheels[iL].grounded && m_state.wheels[iR].grounded) {
            const float diffComp = m_state.wheels[iL].compression - m_state.wheels[iR].compression;
            const float arbForce = diffComp * m_cfg.antiRollStiffness * m_cfg.suspensionRestLen;
            wheelSuspF[iL] = std::max(0.0f, wheelSuspF[iL] + arbForce);
            wheelSuspF[iR] = std::max(0.0f, wheelSuspF[iR] - arbForce);
        }
    }

    // Second pass: Pacejka Longitudinal & Lateral Tire Forces + Rigid Body Torques
    const float driveShare = m_cfg.allWheelDrive ? 0.25f : 0.50f;
    for (int i = 0; i < 4; ++i) {
        auto& w = m_state.wheels[static_cast<size_t>(i)];
        if (!w.grounded) continue;

        const float Fz = wheelSuspF[static_cast<size_t>(i)];
        const glm::vec3 suspVec = w.contactNormalWorld * Fz;

        // Wheel oriented frame (rotated around vUp by Ackermann steerAngleRad)
        const float cs = std::cos(w.steerAngleRad);
        const float sn = std::sin(w.steerAngleRad);
        const glm::vec3 wFwd   = glm::normalize(vFwd * cs + vRight * sn);
        const glm::vec3 wRight = glm::normalize(vRight * cs - vFwd * sn);

        // Contact patch velocity: v_patch = v_cm + omega x r
        const glm::vec3 rArm   = w.contactPointWorld - m_state.position;
        const glm::vec3 vPatch = m_state.linearVel + glm::cross(m_state.angularVel, rArm);
        const float vLong      = glm::dot(vPatch, wFwd);
        const float vLat       = glm::dot(vPatch, wRight);

        // Longitudinal Drive / Brake with ABS slip regulation & Pacejka Magic Formula
        const bool isDriven = m_cfg.allWheelDrive || (i >= 2);
        float desiredLongF = isDriven ? (totalDriveF * driveShare) : 0.0f;
        if (input.brake > 0.01f) {
            const float brakeDir = (std::abs(vLong) > 0.15f) ? ((vLong > 0.0f) ? -1.0f : 1.0f) : 0.0f;
            float brkF = m_cfg.brakeForceN * 0.25f * std::clamp(input.brake, 0.0f, 1.0f);
            if (m_cfg.absEnabled) {
                // ABS modulates brake force near optimal Pacejka slip (~0.12) to prevent wheel lockup!
                const float maxGrip = Fz * EvaluatePacejka(0.13f, m_cfg.pacejkaLong);
                brkF = std::min(brkF, maxGrip * 0.96f);
            }
            desiredLongF += brakeDir * brkF;
        }
        if (input.handbrake && i >= 2) {
            desiredLongF = (std::abs(vLong) > 0.1f) ? (-std::copysign(Fz * 0.65f, vLong)) : 0.0f;
        }

        // Compute normalized longitudinal slip ratio kappa and Pacejka envelope
        const float peakLongF = Fz * EvaluatePacejka(0.13f, m_cfg.pacejkaLong);
        const float clampedLongF = std::clamp(desiredLongF, -peakLongF, peakLongF);
        w.slipRatio = (peakLongF > 1.0f) ? (clampedLongF / peakLongF) * 0.13f : 0.0f;

        // Lateral slip angle & Pacejka Lateral Force (reduced on rear during handbrake drift!)
        const float denomV = std::max(std::abs(vLong), 1.5f);
        const float slipAngle = -std::atan2(vLat, denomV);
        w.slipAngleRad = slipAngle;
        PacejkaParams latP = m_cfg.pacejkaLat;
        if (input.handbrake && i >= 2) latP.D *= 0.35f; // Crisp controllable rear drift!
        float latF = Fz * EvaluatePacejka(slipAngle, latP);
        // Gentle low-speed lateral damping prevents oscillation at rest
        if (std::abs(vLong) < 1.0f) {
            latF = std::clamp(-vLat * mass * 2.0f, -Fz * latP.D, Fz * latP.D);
        }

        // Friction circle combine so combined longitudinal + lateral never exceeds tire grip
        const float maxCircle = Fz * std::max(m_cfg.pacejkaLong.D, latP.D);
        const float combMag   = std::sqrt(clampedLongF * clampedLongF + latF * latF);
        float fLongFinal = clampedLongF;
        float fLatFinal  = latF;
        if (combMag > maxCircle && combMag > 1e-4f) {
            const float sc = maxCircle / combMag;
            fLongFinal *= sc;
            fLatFinal  *= sc;
        }

        const glm::vec3 tireF = wFwd * fLongFinal + wRight * fLatFinal;
        w.tireForceWorld = tireF;
        w.spinAngleRad  += (vLong / std::max(0.15f, m_cfg.wheelRadius)) * dt;

        const glm::vec3 totalWheelF = suspVec + tireF;
        forceAccum  += totalWheelF;
        // Apply lateral tire force slightly closer to CG height for stable anti-roll feel
        const glm::vec3 torqueArm = rArm - vUp * (m_cfg.chassisHalfExtents.z * 0.25f);
        torqueAccum += glm::cross(torqueArm, totalWheelF);
    }

    m_state.groundedCount = groundedCnt;

    // Semi-implicit Euler integration for linear & angular velocity
    m_state.linearVel += (forceAccum / mass) * dt;
    m_state.position  += m_state.linearVel * dt;

    // Clamp chassis floor penetration safety (prevents bottoming through ground plane on huge drops!)
    const float minChassisZ = m_cfg.chassisHalfExtents.z * 0.55f;
    if (m_state.position.z < minChassisZ) {
        m_state.position.z  = minChassisZ;
        if (m_state.linearVel.z < 0.0f) m_state.linearVel.z = 0.0f;
    }

    // Angular velocity integration in local inertia frame + mild angular damping
    const glm::vec3 localTorque = glm::transpose(rotMat) * torqueAccum;
    const glm::vec3 worldAlpha  = rotMat * (localTorque * invInertia);
    m_state.angularVel = (m_state.angularVel + worldAlpha * dt) * std::clamp(1.0f - 1.8f * dt, 0.85f, 1.0f);

    const float wMag = glm::length(m_state.angularVel);
    if (wMag > 1e-6f) {
        const glm::quat dq = glm::angleAxis(wMag * dt, m_state.angularVel / wMag);
        m_state.orientation = glm::normalize(dq * m_state.orientation);
    }
}

bool VehicleSimulator::hasNaN() const {
    const auto bad3 = [](const glm::vec3& v) {
        return std::isnan(v.x) || std::isnan(v.y) || std::isnan(v.z) ||
               std::isinf(v.x) || std::isinf(v.y) || std::isinf(v.z);
    };
    return bad3(m_state.position) || bad3(m_state.linearVel) || bad3(m_state.angularVel) ||
           std::isnan(m_state.orientation.w) || std::isnan(m_state.orientation.x);
}

glm::mat4 VehicleSimulator::getModelMatrix() const {
    return glm::translate(glm::mat4(1.0f), m_state.position) * glm::mat4_cast(m_state.orientation);
}

} // namespace Cogent::Physics
