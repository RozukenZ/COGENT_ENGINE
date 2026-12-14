#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

struct GameObject;
class Camera;

namespace Cogent::Physics {
class PhysicsWorld;
}

namespace Cogent::Core {

// ============================================================================
// [FIX-59] CINEMACHINE VIRTUAL CAMERA SUITE & PHYSICAL CAMERA
// - Critically Damped Spring (Thomas Lowe, Game Programming Gems 4)
// - Asymmetric Spring Arm Collision Sweep (Jolt SphereCast)
// - Perlin Noise Trauma^2 Camera Shake / Impulse
// - Physical Camera Parameters (Focal Length mm, Sensor Size, f-stop -> FOV + DoF)
// - Priority Resolver & Smooth Blend Transitions (Cut / Linear / EaseInOut / Cubic)
// ============================================================================

enum class CameraBlendCurve : int {
    Cut       = 0,
    Linear    = 1,
    EaseInOut = 2,
    Cubic     = 3
};

struct VirtualCameraComponent {
    bool             enabled            = false;
    int              priority           = 10;    // Higher priority wins automatically
    CameraBlendCurve blendCurve         = CameraBlendCurve::EaseInOut;
    float            blendDuration      = 0.50f; // Seconds to transition to this VCam

    // Follow & Look-At Targets (-1 = use this actor's own world transform!)
    int              followActorId      = -1;
    int              lookAtActorId      = -1;
    glm::vec3        followOffset       = glm::vec3(0.0f, -5.0f, 2.2f); // Offset from follow target (Z-up)
    glm::vec3        lookAtOffset       = glm::vec3(0.0f,  0.0f, 1.2f);
    float            followSmoothTime   = 0.22f; // Critically Damped Spring T_smooth (s)
    float            lookSmoothTime     = 0.14f;

    // Spring Arm Collision Sweep (Asymmetric Damping via Jolt SphereCast)
    bool             enableSpringArm    = true;
    float            springArmLength    = 5.0f;  // Desired arm length (m)
    float            armProbeRadius     = 0.22f; // SphereCast collision probe radius (m)
    float            armRetractSmooth   = 0.02f; // Instant wall retraction (s)
    float            armExtendSmooth    = 0.35f; // Smooth recovery when clear (s)

    // Physical Camera Parameters (Directly drives FOV & Fix-55 Bokeh DoF!)
    bool             usePhysicalCamera  = true;
    float            focalLengthMm      = 35.0f; // 12mm..200mm (35mm ~ 37.8 deg vFOV on 24mm sensor)
    float            sensorWidthMm      = 36.0f; // Full-frame 35mm sensor width
    float            sensorHeightMm     = 24.0f; // Full-frame 35mm sensor height
    float            apertureFStop      = 2.8f;  // f/1.4 .. f/22 (drives Fix-55 Bokeh DoF!)
    float            focusDistance      = 6.0f;  // Focus distance (m); auto-tracked when lookAtActorId >= 0
    bool             autoFocusLookAt    = true;
    float            manualFovDeg       = 45.0f; // Used if usePhysicalCamera == false

    // Perlin Noise Trauma^2 Shake Settings
    float            shakeMaxOffset     = 0.22f; // Max positional jitter (m) at trauma=1
    float            shakeMaxAngleDeg   = 2.8f;  // Max pitch/yaw jitter (deg) at trauma=1
    float            shakeFrequency     = 18.0f; // Perlin noise frequency (Hz)
    float            shakeDecayRate     = 1.6f;  // Trauma decay per second

    // Runtime Preview Toggle in Edit Mode
    bool             previewInEdit      = false;

    // Exact Physical Vertical FOV: FOV_y = 2 * atan(H_sensor / (2 * f))
    float computeVerticalFovDeg() const {
        if (!usePhysicalCamera) {
            return std::clamp(manualFovDeg, 10.0f, 130.0f);
        }
        const float f = std::max(5.0f, focalLengthMm);
        const float h = std::max(4.0f, sensorHeightMm);
        const float fovRad = 2.0f * std::atan(h / (2.0f * f));
        return std::clamp(fovRad * (180.0f / 3.14159265359f), 8.0f, 135.0f);
    }
};

struct CameraPoseOutput {
    bool      valid         = false;
    glm::vec3 position      = glm::vec3(0.0f, -6.5f, 3.8f);
    float     yawDeg        = 90.0f;
    float     pitchDeg      = -20.0f;
    float     fovDeg        = 45.0f;
    float     focalLengthMm = 35.0f;
    float     apertureFStop = 2.8f;
    float     focusDistance = 6.0f;
    int       activeVCamId  = -1;
    float     blendAlpha    = 1.0f;
    float     currentArmLen = 0.0f;
};

class CameraBrain {
public:
    // Critically Damped Spring Step (Thomas Lowe, Game Programming Gems 4) — 0 overshoot, framerate-independent!
    static float CriticallyDampedSpring(float current, float target, float& velocity, float smoothTime, float dt);
    static glm::vec3 CriticallyDampedSpring(const glm::vec3& current, const glm::vec3& target, glm::vec3& velocity, float smoothTime, float dt);

    // Smooth blend curve evaluation [0..1]
    static float EvalBlendCurve(CameraBlendCurve curve, float t);

    // 1D Gradient Perlin Noise for organic camera shake
    static float PerlinNoise1D(float x);

    // Inject trauma [0..1] (clamped, squared internally for punchy feel)
    void addShakeTrauma(float amount);
    float getTrauma() const { return m_trauma; }
    void reset();

    // Evaluates highest-priority VCam, smooth priority blending, Spring Arm SphereCast, and Trauma^2 Shake!
    CameraPoseOutput tick(
        float dt,
        const std::vector<GameObject>& objects,
        const Cogent::Physics::PhysicsWorld* physicsWorld
    );

    // Apply computed pose cleanly onto mainCamera
    static void ApplyToCamera(const CameraPoseOutput& pose, Camera& cam);

    // Pure pose evaluation for a single VCam actor (also used for Edit-Mode PiP info & unit tests!)
    static CameraPoseOutput EvaluateSingleVCamPose(
        const GameObject& vcamActor,
        const std::vector<GameObject>& objects,
        const Cogent::Physics::PhysicsWorld* physicsWorld,
        float* inOutArmLen = nullptr,
        float dt = 0.0f
    );

private:
    int              m_activeVCamId   = -1;
    bool             m_hasPrevPose    = false;
    CameraPoseOutput m_blendFromPose{};
    CameraPoseOutput m_lastOutputPose{};
    CameraBlendCurve m_activeCurve    = CameraBlendCurve::EaseInOut;
    float            m_blendElapsed   = 1.0f;
    float            m_blendDuration  = 0.5f;

    // Critically damped follow/look spring states
    bool             m_springInit     = false;
    glm::vec3        m_springPos      = glm::vec3(0.0f);
    glm::vec3        m_springPosVel   = glm::vec3(0.0f);
    glm::vec3        m_springLook     = glm::vec3(0.0f);
    glm::vec3        m_springLookVel  = glm::vec3(0.0f);
    float            m_currentArmLen  = 5.0f;

    // Trauma^2 Perlin Shake state
    float            m_trauma         = 0.0f;
    float            m_shakeClock     = 0.0f;
};

} // namespace Cogent::Core
