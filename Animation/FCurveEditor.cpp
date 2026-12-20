#include "FCurveEditor.hpp"

#include <algorithm>
#include <cmath>

namespace Cogent::Animation {

// ============================================================================
// 1. FCurve — Cubic Bezier + Newton-Raphson Exact Time Solver
// ============================================================================

float FCurve::EvaluateCubicBezier1D(float u, float p0, float p1, float p2, float p3) {
    const float inv = 1.0f - u;
    const float inv2 = inv * inv;
    const float u2 = u * u;
    return (inv2 * inv) * p0
         + (3.0f * inv2 * u) * p1
         + (3.0f * inv * u2) * p2
         + (u2 * u) * p3;
}

float FCurve::EvaluateCubicBezierDeriv1D(float u, float p0, float p1, float p2, float p3) {
    const float inv = 1.0f - u;
    return 3.0f * inv * inv * (p1 - p0)
         + 6.0f * inv * u   * (p2 - p1)
         + 3.0f * u * u     * (p3 - p2);
}

float FCurve::SolveBezierParamU(
    float tQuery,
    float t0, float t1, float t2, float t3,
    int newtonIters,
    float* outTimeError
) {
    const float span = t3 - t0;
    if (span <= 1e-7f) {
        if (outTimeError) *outTimeError = 0.0f;
        return 0.0f;
    }
    if (tQuery <= t0) { if (outTimeError) *outTimeError = 0.0f; return 0.0f; }
    if (tQuery >= t3) { if (outTimeError) *outTimeError = 0.0f; return 1.0f; }

    // Clamp intermediate control times into [t0, t3] so t(u) is strictly monotonic (guaranteed unique root!)
    const float ct1 = std::clamp(t1, t0, t3);
    const float ct2 = std::clamp(t2, t0, t3);

    float lo = 0.0f, hi = 1.0f;
    float u = std::clamp((tQuery - t0) / span, 0.0f, 1.0f);
    const int iters = std::max(4, newtonIters);

    for (int i = 0; i < iters; ++i) {
        const float x  = EvaluateCubicBezier1D(u, t0, ct1, ct2, t3);
        const float err = x - tQuery;
        if (std::abs(err) < 1e-7f) break;

        if (err < 0.0f) lo = u;
        else            hi = u;

        const float dx = EvaluateCubicBezierDeriv1D(u, t0, ct1, ct2, t3);
        if (std::abs(dx) > 1e-6f) {
            const float cand = u - err / dx;
            u = (cand > lo && cand < hi) ? cand : (0.5f * (lo + hi));
        } else {
            u = 0.5f * (lo + hi);
        }
    }

    // Refine with 2 quick bisection/Newton polish steps if residual > 1e-5
    float finalErr = std::abs(EvaluateCubicBezier1D(u, t0, ct1, ct2, t3) - tQuery);
    for (int p = 0; p < 6 && finalErr > 1e-6f; ++p) {
        const float x = EvaluateCubicBezier1D(u, t0, ct1, ct2, t3);
        if (x < tQuery) lo = u; else hi = u;
        u = 0.5f * (lo + hi);
        finalErr = std::abs(EvaluateCubicBezier1D(u, t0, ct1, ct2, t3) - tQuery);
    }

    if (outTimeError) *outTimeError = finalErr;
    return std::clamp(u, 0.0f, 1.0f);
}

void FCurve::insertKey(const FCurveKeyframe& key) {
    for (auto& k : keys) {
        if (std::abs(k.time - key.time) < 1e-4f) {
            k = key;
            return;
        }
    }
    keys.push_back(key);
    sortKeys();
}

void FCurve::sortKeys() {
    std::sort(keys.begin(), keys.end(), [](const FCurveKeyframe& a, const FCurveKeyframe& b) {
        return a.time < b.time;
    });
}

void FCurve::setHandleAligned(size_t keyIdx, const glm::vec2& newOutHandle) {
    if (keyIdx >= keys.size()) return;
    auto& k = keys[keyIdx];
    k.handleType = BezierHandleType::Aligned;
    k.outHandle  = glm::vec2(std::max(1e-4f, newOutHandle.x), newOutHandle.y);
    // Preserve exact collinear tangent slope (dy/dt) on opposite side -> guaranteed C1 continuity!
    const float slope = k.outHandle.y / k.outHandle.x;
    const float inDt  = std::min(-1e-4f, k.inHandle.x);
    k.inHandle = glm::vec2(inDt, slope * inDt);
}

void FCurve::recomputeHandles() {
    sortKeys();
    const size_t n = keys.size();
    if (n < 2) return;

    for (size_t i = 0; i < n; ++i) {
        auto& k = keys[i];
        const float dtPrev = (i > 0)     ? std::max(1e-4f, k.time - keys[i - 1].time) : 0.3f;
        const float dtNext = (i + 1 < n) ? std::max(1e-4f, keys[i + 1].time - k.time) : 0.3f;

        if (k.handleType == BezierHandleType::Vector) {
            if (i > 0)     k.inHandle  = glm::vec2(-dtPrev / 3.0f, (keys[i - 1].value - k.value) / 3.0f);
            if (i + 1 < n) k.outHandle = glm::vec2( dtNext / 3.0f, (keys[i + 1].value - k.value) / 3.0f);
        } else if (k.handleType == BezierHandleType::AutoClamped) {
            float slope = 0.0f;
            if (i > 0 && i + 1 < n) {
                const float sL = (k.value - keys[i - 1].value) / dtPrev;
                const float sR = (keys[i + 1].value - k.value) / dtNext;
                // Auto Clamped: flatten local extrema so Bezier never overshoots!
                if (sL * sR > 0.0f) {
                    slope = 0.5f * (sL + sR);
                } else {
                    slope = 0.0f;
                }
            }
            k.inHandle  = glm::vec2(-dtPrev / 3.0f, -slope * (dtPrev / 3.0f));
            k.outHandle = glm::vec2( dtNext / 3.0f,  slope * (dtNext / 3.0f));
        } else if (k.handleType == BezierHandleType::Aligned) {
            const float outDt = std::max(1e-4f, k.outHandle.x);
            const float slope = k.outHandle.y / outDt;
            const float inDt  = std::min(-1e-4f, k.inHandle.x);
            k.inHandle  = glm::vec2(inDt, slope * inDt);
            k.outHandle = glm::vec2(outDt, slope * outDt);
        }
    }
}

float FCurve::evaluate(float t, float* outTimeError) const {
    if (outTimeError) *outTimeError = 0.0f;
    if (keys.empty()) return 0.0f;
    if (keys.size() == 1) {
        float v = keys[0].value;
        if (modifier.kind == FCurveModifierKind::Limits) v = std::clamp(v, modifier.minValue, modifier.maxValue);
        return v;
    }

    float evalT = t;
    const float tStart = keys.front().time;
    const float tEnd   = keys.back().time;
    const float dur    = tEnd - tStart;

    if (modifier.kind == FCurveModifierKind::Cycles && dur > 1e-5f) {
        evalT = tStart + std::fmod(evalT - tStart, dur);
        if (evalT < tStart) evalT += dur;
    } else if (modifier.kind == FCurveModifierKind::Stepped && modifier.stepSec > 1e-5f) {
        evalT = std::floor(evalT / modifier.stepSec) * modifier.stepSec;
    }

    float val = keys.front().value;
    if (evalT <= tStart) {
        val = keys.front().value;
    } else if (evalT >= tEnd) {
        val = keys.back().value;
    } else {
        // Locate segment [k0, k1]
        size_t seg = 0;
        for (size_t i = 0; i + 1 < keys.size(); ++i) {
            if (evalT >= keys[i].time && evalT <= keys[i + 1].time) {
                seg = i;
                break;
            }
        }
        const auto& k0 = keys[seg];
        const auto& k1 = keys[seg + 1];

        if (k0.interp == FCurveInterp::Constant) {
            val = k0.value;
        } else if (k0.interp == FCurveInterp::Linear) {
            const float alpha = (evalT - k0.time) / std::max(1e-6f, k1.time - k0.time);
            val = k0.value + (k1.value - k0.value) * alpha;
        } else {
            const float t0 = k0.time;
            const float t1 = k0.time + std::max(0.0f, k0.outHandle.x);
            const float t2 = k1.time + std::min(0.0f, k1.inHandle.x);
            const float t3 = k1.time;
            const float y0 = k0.value;
            const float y1 = k0.value + k0.outHandle.y;
            const float y2 = k1.value + k1.inHandle.y;
            const float y3 = k1.value;
            const float u = SolveBezierParamU(evalT, t0, t1, t2, t3, 6, outTimeError);
            val = EvaluateCubicBezier1D(u, y0, y1, y2, y3);
        }
    }

    if (modifier.kind == FCurveModifierKind::Limits) {
        val = std::clamp(val, modifier.minValue, modifier.maxValue);
    }
    return val;
}

float FCurve::evaluateSlope(float t, float eps) const {
    const float h = std::max(1e-5f, eps);
    return (evaluate(t + h) - evaluate(t - h)) / (2.0f * h);
}

// ============================================================================
// 2. EulerFilter — Gimbal Discontinuity Unwrap Filter
// ============================================================================

void EulerFilter::UnwrapAngleSeriesDeg(std::vector<float>& anglesDeg) {
    if (anglesDeg.size() < 2) return;
    for (size_t i = 1; i < anglesDeg.size(); ++i) {
        const float diff = anglesDeg[i] - anglesDeg[i - 1];
        anglesDeg[i] -= 360.0f * std::round(diff / 360.0f);
    }
}

void EulerFilter::UnwrapRotationTrack(AnimationTrack& rotTrack) {
    if (rotTrack.keyframes.size() < 2) return;
    rotTrack.sortKeyframes();
    for (int ch = 0; ch < 3; ++ch) {
        std::vector<float> series;
        series.reserve(rotTrack.keyframes.size());
        for (const auto& kf : rotTrack.keyframes) series.push_back(kf.value[ch]);
        UnwrapAngleSeriesDeg(series);
        for (size_t i = 0; i < rotTrack.keyframes.size(); ++i) {
            rotTrack.keyframes[i].value[ch] = series[i];
        }
    }
}

} // namespace Cogent::Animation
