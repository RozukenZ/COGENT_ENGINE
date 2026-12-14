#include "VirtualCamera.hpp"
#include "Types.hpp"
#include "Camera.hpp"
#include "../Physics/PhysicsWorld.hpp"

#include <cmath>
#include <algorithm>

namespace Cogent::Core {

namespace {

constexpr float kPi = 3.14159265359f;
constexpr float kRadToDeg = 180.0f / kPi;

const GameObject* FindActorById(const std::vector<GameObject>& objects, int actorId) {
    if (actorId < 0) return nullptr;
    for (const auto& o : objects) {
        if (o.id == actorId) return &o;
    }
    return nullptr;
}

void DirectionToYawPitchDeg(const glm::vec3& dirRaw, float& outYawDeg, float& outPitchDeg) {
    float len = glm::length(dirRaw);
    glm::vec3 d = (len > 1e-5f) ? (dirRaw / len) : glm::vec3(0.0f, 1.0f, 0.0f);
    outYawDeg   = std::atan2(d.y, d.x) * kRadToDeg;
    outPitchDeg = std::clamp(std::asin(std::clamp(d.z, -0.9995f, 0.9995f)) * kRadToDeg, -89.0f, 89.0f);
}

float LerpAngleDeg(float a, float b, float t) {
    float diff = std::fmod((b - a) + 540.0f, 360.0f) - 180.0f;
    return a + diff * t;
}

} // anonymous namespace

// ============================================================================
// 1. CRITICALLY DAMPED SPRING (THOMAS LOWE, GAME PROGRAMMING GEMS 4)
//    omega = 2 / T_smooth, x = omega * dt
//    exp(-x) ~= 1 / (1 + x + 0.48*x^2 + 0.235*x^3)  (exact to <0.1%, 0 overshoot!)
// ============================================================================
float CameraBrain::CriticallyDampedSpring(float current, float target, float& velocity, float smoothTime, float dt) {
    if (dt <= 0.0f) return current;
    if (smoothTime < 1e-4f) {
        velocity = 0.0f;
        return target;
    }
    const float omega = 2.0f / smoothTime;
    const float x = omega * dt;
    const float expFactor = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float change = current - target;
    const float temp = (velocity + omega * change) * dt;
    velocity = (velocity - omega * temp) * expFactor;
    float output = target + (change + temp) * expFactor;
    // Zero-overshoot guard
    if ((target - current > 0.0f) == (output > target)) {
        output = target;
        velocity = 0.0f;
    }
    return output;
}

glm::vec3 CameraBrain::CriticallyDampedSpring(const glm::vec3& current, const glm::vec3& target, glm::vec3& velocity, float smoothTime, float dt) {
    return glm::vec3(
        CriticallyDampedSpring(current.x, target.x, velocity.x, smoothTime, dt),
        CriticallyDampedSpring(current.y, target.y, velocity.y, smoothTime, dt),
        CriticallyDampedSpring(current.z, target.z, velocity.z, smoothTime, dt)
    );
}

float CameraBrain::EvalBlendCurve(CameraBlendCurve curve, float t) {
    float u = std::clamp(t, 0.0f, 1.0f);
    switch (curve) {
        case CameraBlendCurve::Cut:       return 1.0f;
        case CameraBlendCurve::Linear:    return u;
        case CameraBlendCurve::EaseInOut: return u * u * (3.0f - 2.0f * u);
        case CameraBlendCurve::Cubic:     return (u < 0.5f) ? (4.0f * u * u * u) : (1.0f - std::pow(-2.0f * u + 2.0f, 3.0f) * 0.5f);
        default:                          return u;
    }
}

float CameraBrain::PerlinNoise1D(float x) {
    int xi = static_cast<int>(std::floor(x));
    float xf = x - static_cast<float>(xi);
    auto hashGrad = [](int i) -> float {
        uint32_t h = static_cast<uint32_t>(i) * 374761393u + 668265263u;
        h = (h ^ (h >> 13u)) * 1274126177u;
        h ^= (h >> 16u);
        return (static_cast<float>(h & 0xFFFFu) / 32767.5f) - 1.0f;
    };
    float g0 = hashGrad(xi);
    float g1 = hashGrad(xi + 1);
    float u = xf * xf * xf * (xf * (xf * 6.0f - 15.0f) + 10.0f);
    return (g0 * xf) * (1.0f - u) + (g1 * (xf - 1.0f)) * u;
}

void CameraBrain::addShakeTrauma(float amount) {
    m_trauma = std::clamp(m_trauma + std::max(0.0f, amount), 0.0f, 1.0f);
}

void CameraBrain::reset() {
    m_activeVCamId  = -1;
    m_hasPrevPose   = false;
    m_blendElapsed  = 1.0f;
    m_springInit    = false;
    m_springPosVel  = glm::vec3(0.0f);
    m_springLookVel = glm::vec3(0.0f);
    m_trauma        = 0.0f;
    m_shakeClock    = 0.0f;
}

CameraPoseOutput CameraBrain::EvaluateSingleVCamPose(
    const GameObject& vcamActor,
    const std::vector<GameObject>& objects,
    const Cogent::Physics::PhysicsWorld* physicsWorld,
    float* inOutArmLen,
    float dt
) {
    CameraPoseOutput out{};
    out.valid         = true;
    out.activeVCamId  = vcamActor.id;
    const auto& vc    = vcamActor.virtualCamera;
    out.fovDeg        = vc.computeVerticalFovDeg();
    out.focalLengthMm = vc.focalLengthMm;
    out.apertureFStop = vc.apertureFStop;
    out.focusDistance = vc.focusDistance;

    const GameObject* followObj = FindActorById(objects, vc.followActorId);
    const GameObject* lookObj   = FindActorById(objects, vc.lookAtActorId);

    glm::vec3 camPos = glm::vec3(vcamActor.model[3]);
    glm::vec3 pivot  = camPos;

    if (followObj) {
        pivot = glm::vec3(followObj->model[3]) + vc.lookAtOffset;
        glm::vec3 offsetDir = vc.followOffset;
        float offLen = glm::length(offsetDir);
        float desiredArm = vc.enableSpringArm ? std::max(0.25f, vc.springArmLength) : offLen;
        glm::vec3 rayDir = (offLen > 1e-4f) ? (offsetDir / offLen) : glm::vec3(0.0f, -1.0f, 0.35f);
        rayDir = glm::normalize(rayDir);

        float targetArmLen = desiredArm;
        if (vc.enableSpringArm && physicsWorld && physicsWorld->isSimulating()) {
            Cogent::Physics::RaycastHit hit{};
            if (physicsWorld->sphereCast(pivot, rayDir, std::max(0.05f, vc.armProbeRadius), desiredArm, hit)) {
                // Ignore hitting the follow target itself
                const bool hitFollowTarget = (hit.objIndex >= 0 &&
                    static_cast<size_t>(hit.objIndex) < objects.size() &&
                    objects[static_cast<size_t>(hit.objIndex)].id == followObj->id);
                if (!hitFollowTarget) {
                    targetArmLen = std::clamp(hit.distance - vc.armProbeRadius * 0.5f, 0.25f, desiredArm);
                }
            }
        }

        // Asymmetric Spring Arm damping: retract quickly on wall hit, extend smoothly when clear!
        float finalArmLen = targetArmLen;
        if (inOutArmLen) {
            if (*inOutArmLen <= 0.01f) *inOutArmLen = targetArmLen;
            if (dt > 0.0f) {
                const bool retracting = (targetArmLen < *inOutArmLen);
                const float tau = retracting ? vc.armRetractSmooth : vc.armExtendSmooth;
                if (tau <= 1e-4f) {
                    *inOutArmLen = targetArmLen;
                } else {
                    float alpha = 1.0f - std::exp(-dt / tau);
                    *inOutArmLen = *inOutArmLen + (targetArmLen - *inOutArmLen) * alpha;
                }
            } else {
                *inOutArmLen = targetArmLen;
            }
            finalArmLen = *inOutArmLen;
        }
        out.currentArmLen = finalArmLen;
        camPos = pivot + rayDir * finalArmLen;
    }

    out.position = camPos;

    if (lookObj) {
        glm::vec3 lookPt = glm::vec3(lookObj->model[3]) + vc.lookAtOffset;
        glm::vec3 d = lookPt - camPos;
        DirectionToYawPitchDeg(d, out.yawDeg, out.pitchDeg);
        if (vc.autoFocusLookAt) {
            out.focusDistance = std::max(0.5f, glm::length(d));
        }
    } else if (followObj) {
        glm::vec3 d = pivot - camPos;
        DirectionToYawPitchDeg(d, out.yawDeg, out.pitchDeg);
        if (vc.autoFocusLookAt) {
            out.focusDistance = std::max(0.5f, glm::length(d));
        }
    } else {
        // Free Virtual Camera: look along actor's local +Y (or -Z fallback)
        glm::vec3 fwd = glm::vec3(vcamActor.model[1]);
        if (glm::length(fwd) < 1e-4f) fwd = glm::vec3(0.0f, 1.0f, 0.0f);
        DirectionToYawPitchDeg(fwd, out.yawDeg, out.pitchDeg);
    }

    return out;
}

CameraPoseOutput CameraBrain::tick(
    float dt,
    const std::vector<GameObject>& objects,
    const Cogent::Physics::PhysicsWorld* physicsWorld
) {
    // 1. Pick highest-priority active Virtual Camera
    const GameObject* bestObj = nullptr;
    for (const auto& o : objects) {
        if (!o.visible || !o.virtualCamera.enabled) continue;
        if (!bestObj || o.virtualCamera.priority > bestObj->virtualCamera.priority) {
            bestObj = &o;
        }
    }
    if (!bestObj) {
        CameraPoseOutput empty{};
        empty.valid = false;
        return empty;
    }

    const auto& vc = bestObj->virtualCamera;
    const float clampedDt = std::clamp(dt, 0.0f, 0.1f);

    // 2. Detect Priority Switch -> start smooth blend from previous pose!
    if (m_activeVCamId != bestObj->id) {
        if (m_hasPrevPose && vc.blendCurve != CameraBlendCurve::Cut && vc.blendDuration > 1e-4f) {
            m_blendFromPose = m_lastOutputPose;
            m_blendElapsed  = 0.0f;
            m_blendDuration = vc.blendDuration;
            m_activeCurve   = vc.blendCurve;
        } else {
            m_blendElapsed  = 1.0f;
            m_blendDuration = 0.0f;
            m_activeCurve   = CameraBlendCurve::Cut;
        }
        m_activeVCamId = bestObj->id;
        m_currentArmLen = vc.springArmLength;
    }

    // 3. Evaluate raw target pose (+ asymmetric Spring Arm SphereCast)
    CameraPoseOutput targetPose = EvaluateSingleVCamPose(*bestObj, objects, physicsWorld, &m_currentArmLen, clampedDt);

    // 4. Critically Damped Spring smoothing for Follow & Look-At (only when targeting an actor)
    if (vc.followActorId >= 0) {
        if (!m_springInit) {
            m_springPos     = targetPose.position;
            m_springPosVel  = glm::vec3(0.0f);
            m_springInit    = true;
        } else if (clampedDt > 0.0f) {
            m_springPos = CriticallyDampedSpring(m_springPos, targetPose.position, m_springPosVel, vc.followSmoothTime, clampedDt);
        }
        targetPose.position = m_springPos;
    } else {
        m_springInit = false;
    }

    // 5. Priority Blend Interpolation
    CameraPoseOutput finalPose = targetPose;
    if (m_hasPrevPose && m_blendDuration > 1e-4f && m_blendElapsed < m_blendDuration) {
        m_blendElapsed = std::min(m_blendDuration, m_blendElapsed + clampedDt);
        float alpha = EvalBlendCurve(m_activeCurve, m_blendElapsed / m_blendDuration);
        finalPose.position      = glm::mix(m_blendFromPose.position, targetPose.position, alpha);
        finalPose.yawDeg        = LerpAngleDeg(m_blendFromPose.yawDeg, targetPose.yawDeg, alpha);
        finalPose.pitchDeg      = glm::mix(m_blendFromPose.pitchDeg, targetPose.pitchDeg, alpha);
        finalPose.fovDeg        = glm::mix(m_blendFromPose.fovDeg, targetPose.fovDeg, alpha);
        finalPose.focalLengthMm = glm::mix(m_blendFromPose.focalLengthMm, targetPose.focalLengthMm, alpha);
        finalPose.apertureFStop = glm::mix(m_blendFromPose.apertureFStop, targetPose.apertureFStop, alpha);
        finalPose.focusDistance = glm::mix(m_blendFromPose.focusDistance, targetPose.focusDistance, alpha);
        finalPose.blendAlpha    = alpha;
    } else {
        finalPose.blendAlpha = 1.0f;
    }

    // Store unshaken pose for clean blending next frame
    m_lastOutputPose = finalPose;
    m_hasPrevPose    = true;

    // 6. Perlin Noise Trauma^2 Camera Shake
    if (m_trauma > 1e-4f) {
        m_shakeClock += clampedDt * std::max(1.0f, vc.shakeFrequency);
        const float shake = m_trauma * m_trauma; // Quadratic trauma^2 feel!
        const float ox = PerlinNoise1D(m_shakeClock + 11.3f) * vc.shakeMaxOffset * shake;
        const float oy = PerlinNoise1D(m_shakeClock + 37.7f) * vc.shakeMaxOffset * shake;
        const float oz = PerlinNoise1D(m_shakeClock + 73.1f) * vc.shakeMaxOffset * shake;
        const float dy = PerlinNoise1D(m_shakeClock + 109.5f) * vc.shakeMaxAngleDeg * shake;
        const float dp = PerlinNoise1D(m_shakeClock + 157.9f) * vc.shakeMaxAngleDeg * shake;
        finalPose.position += glm::vec3(ox, oy, oz);
        finalPose.yawDeg   += dy;
        finalPose.pitchDeg  = std::clamp(finalPose.pitchDeg + dp, -89.0f, 89.0f);
        m_trauma = std::max(0.0f, m_trauma - vc.shakeDecayRate * clampedDt);
    }

    return finalPose;
}

void CameraBrain::ApplyToCamera(const CameraPoseOutput& pose, Camera& cam) {
    if (!pose.valid) return;
    cam.position   = pose.position;
    cam.yaw        = pose.yawDeg;
    cam.pitch      = std::clamp(pose.pitchDeg, -89.0f, 89.0f);
    cam.fovDegrees = std::clamp(pose.fovDeg, 8.0f, 135.0f);
    cam.processMouseMovement(0.0f, 0.0f); // Refreshes front/right/up cleanly!
}

} // namespace Cogent::Core
