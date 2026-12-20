#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "AnimationClip.hpp"

namespace Cogent::Animation {

// ============================================================================
// [FIX-94] Pro Animation Suite — F-Curve Bezier Graph Editor & Euler Unwrap
//   - 1D Cubic Bezier F-Curve: y(u) = (1-u)^3 y0 + 3(1-u)^2 u y1 + 3(1-u) u^2 y2 + u^3 y3
//     solved for exact time t(u) = t_query via Newton-Raphson (precision < 1e-5 s)
//   - Handle Modes: AutoClamped, Vector, Aligned (C1 continuous), Free
//   - Modifiers: Cycles, Stepped, Limits
//   - Euler Gimbal Discontinuity Unwrap Filter: theta'_i = theta_i - 360 * round((theta_i - theta'_{i-1}) / 360)
// ============================================================================

enum class BezierHandleType : int {
    AutoClamped = 0, // Smooth Catmull-Rom tangent clamped to prevent overshoot
    Vector      = 1, // Linear straight-line handles pointing at adjacent keys
    Aligned     = 2, // Collinear opposite handles enforcing exact C1 continuity
    Free        = 3  // Independent left/right handle angles (sharp corners allowed)
};

enum class FCurveInterp : int {
    Constant = 0, // Stepped hold
    Linear   = 1, // Straight line
    Bezier   = 2  // 1D Cubic Bezier solved via Newton-Raphson
};

enum class FCurveModifierKind : int {
    None    = 0,
    Cycles  = 1, // Repeat curve periodically
    Stepped = 2, // Quantize evaluation time to fixed step interval
    Limits  = 3  // Clamp output value to [minLimit, maxLimit]
};

struct FCurveKeyframe {
    float            time       = 0.0f;
    float            value      = 0.0f;
    glm::vec2        inHandle   = glm::vec2(-0.25f, 0.0f); // Relative (dt <= 0, dv)
    glm::vec2        outHandle  = glm::vec2( 0.25f, 0.0f); // Relative (dt >= 0, dv)
    BezierHandleType handleType = BezierHandleType::AutoClamped;
    FCurveInterp     interp     = FCurveInterp::Bezier;
};

struct FCurveModifier {
    FCurveModifierKind kind     = FCurveModifierKind::None;
    float              stepSec  = 0.10f; // For Stepped
    float              minValue = -10.0f; // For Limits
    float              maxValue =  10.0f; // For Limits
};

class FCurve {
public:
    std::string                 channelName = "Channel";
    std::vector<FCurveKeyframe> keys;
    FCurveModifier              modifier{};

    // --- Pure Mathematical Primitives (Unit-Testable!) ---
    // Evaluates 1D cubic Bezier polynomial at u in [0, 1]
    static float EvaluateCubicBezier1D(float u, float p0, float p1, float p2, float p3);
    // Evaluates derivative dB/du of 1D cubic Bezier
    static float EvaluateCubicBezierDeriv1D(float u, float p0, float p1, float p2, float p3);
    // Solves x(u) = tQuery via Newton-Raphson (with bisection guard) for exact parameter u in [0, 1]
    static float SolveBezierParamU(
        float tQuery,
        float t0, float t1, float t2, float t3,
        int newtonIters = 6,
        float* outTimeError = nullptr
    );

    void  insertKey(const FCurveKeyframe& key);
    void  sortKeys();
    void  recomputeHandles(); // Applies AutoClamped / Vector / Aligned rules cleanly
    void  setHandleAligned(size_t keyIdx, const glm::vec2& newOutHandle);

    float evaluate(float t, float* outTimeError = nullptr) const;
    float evaluateSlope(float t, float eps = 1e-4f) const;
};

// --- Euler Gimbal Discontinuity Unwrap Filter ---
class EulerFilter {
public:
    // Exact unwrap: theta'_i = theta_i - 360 * round((theta_i - theta'_{i-1}) / 360)
    static void UnwrapAngleSeriesDeg(std::vector<float>& anglesDeg);
    // Applies Euler unwrap across all 3 XYZ channels of a Rotation AnimationTrack
    static void UnwrapRotationTrack(AnimationTrack& rotTrack);
};

} // namespace Cogent::Animation
