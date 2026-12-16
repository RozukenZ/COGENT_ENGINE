#include "SplineSystem.hpp"
#include "ProceduralNoise.hpp"

#include <algorithm>
#include <cmath>

namespace Cogent::Geometry {

namespace {

inline glm::vec3 FetchControlPoint(const std::vector<glm::vec3>& pts, int idx, bool closed) {
    const int n = static_cast<int>(pts.size());
    if (n <= 0) return glm::vec3(0.0f);
    if (closed) {
        int m = ((idx % n) + n) % n;
        return pts[static_cast<size_t>(m)];
    }
    if (idx < 0) {
        // Linear phantom reflection for smooth endpoint tangents
        return (n >= 2) ? (2.0f * pts[0] - pts[1]) : pts[0];
    }
    if (idx >= n) {
        return (n >= 2) ? (2.0f * pts[n - 1] - pts[n - 2]) : pts[n - 1];
    }
    return pts[static_cast<size_t>(idx)];
}

inline glm::vec3 CatmullRomSegPos(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float t) {
    float t2 = t * t;
    float t3 = t2 * t;
    return 0.5f * (
        (2.0f * p1) +
        (-p0 + p2) * t +
        (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t2 +
        (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t3
    );
}

inline glm::vec3 CatmullRomSegTan(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float t) {
    float t2 = t * t;
    return 0.5f * (
        (-p0 + p2) +
        2.0f * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t +
        3.0f * (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t2
    );
}

} // anonymous namespace

glm::vec3 SplineSystem::EvaluateCatmullRom(const std::vector<glm::vec3>& controlPoints, float u, bool closedLoop) {
    const int n = static_cast<int>(controlPoints.size());
    if (n == 0) return glm::vec3(0.0f);
    if (n == 1) return controlPoints[0];

    const int segCount = closedLoop ? n : (n - 1);
    float su = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(segCount);
    int seg = std::min(segCount - 1, static_cast<int>(std::floor(su)));
    float localT = su - static_cast<float>(seg);

    glm::vec3 p0 = FetchControlPoint(controlPoints, seg - 1, closedLoop);
    glm::vec3 p1 = FetchControlPoint(controlPoints, seg,     closedLoop);
    glm::vec3 p2 = FetchControlPoint(controlPoints, seg + 1, closedLoop);
    glm::vec3 p3 = FetchControlPoint(controlPoints, seg + 2, closedLoop);
    return CatmullRomSegPos(p0, p1, p2, p3, localT);
}

glm::vec3 SplineSystem::EvaluateCatmullRomTangent(const std::vector<glm::vec3>& controlPoints, float u, bool closedLoop) {
    const int n = static_cast<int>(controlPoints.size());
    if (n < 2) return glm::vec3(0.0f, 1.0f, 0.0f);

    const int segCount = closedLoop ? n : (n - 1);
    float su = std::clamp(u, 0.0f, 1.0f) * static_cast<float>(segCount);
    int seg = std::min(segCount - 1, static_cast<int>(std::floor(su)));
    float localT = su - static_cast<float>(seg);

    glm::vec3 p0 = FetchControlPoint(controlPoints, seg - 1, closedLoop);
    glm::vec3 p1 = FetchControlPoint(controlPoints, seg,     closedLoop);
    glm::vec3 p2 = FetchControlPoint(controlPoints, seg + 1, closedLoop);
    glm::vec3 p3 = FetchControlPoint(controlPoints, seg + 2, closedLoop);
    glm::vec3 d = CatmullRomSegTan(p0, p1, p2, p3, localT);
    float l = glm::length(d);
    return (l > 1e-6f) ? (d / l) : glm::vec3(0.0f, 1.0f, 0.0f);
}

glm::vec3 SplineSystem::EvaluateCubicBezier(const glm::vec3& p0, const glm::vec3& p1, const glm::vec3& p2, const glm::vec3& p3, float t) {
    float u = std::clamp(t, 0.0f, 1.0f);
    float iu = 1.0f - u;
    return iu*iu*iu * p0 + 3.0f*iu*iu*u * p1 + 3.0f*iu*u*u * p2 + u*u*u * p3;
}

float SplineSystem::ComputeArcLength(const std::vector<glm::vec3>& controlPoints, bool closedLoop, int subdivisions) {
    if (controlPoints.size() < 2) return 0.0f;
    const int steps = std::max(4, subdivisions);
    float len = 0.0f;
    glm::vec3 prev = EvaluateCatmullRom(controlPoints, 0.0f, closedLoop);
    for (int i = 1; i <= steps; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(steps);
        glm::vec3 cur = EvaluateCatmullRom(controlPoints, u, closedLoop);
        len += glm::length(cur - prev);
        prev = cur;
    }
    return len;
}

bool SplineSystem::VerifyC1Continuity(
    const std::vector<glm::vec3>& controlPoints,
    float&                        outMaxPosJump,
    float&                        outMaxTanJump
) {
    outMaxPosJump = 0.0f;
    outMaxTanJump = 0.0f;
    const int n = static_cast<int>(controlPoints.size());
    if (n < 3) return false;
    const int segCount = n - 1;
    const float eps = 1e-4f;

    for (int k = 1; k < segCount; ++k) {
        float knotU = static_cast<float>(k) / static_cast<float>(segCount);
        glm::vec3 pLeft  = EvaluateCatmullRom(controlPoints, knotU - eps, false);
        glm::vec3 pRight = EvaluateCatmullRom(controlPoints, knotU + eps, false);
        glm::vec3 pMid   = EvaluateCatmullRom(controlPoints, knotU,       false);
        // Check jump between left/right limit approaching knot
        float posGap = std::max(glm::length(pLeft - pMid), glm::length(pRight - pMid));
        // Extrapolated linear check: actual discontinuity at knot is 0 when posLeft->pMid and posRight->pMid smoothly
        glm::vec3 tLeft  = EvaluateCatmullRomTangent(controlPoints, knotU - eps, false);
        glm::vec3 tRight = EvaluateCatmullRomTangent(controlPoints, knotU + eps, false);
        float tanGap = glm::length(tRight - tLeft);
        // Exact analytical C0 match at segment boundary (seg k-1 at t=1 vs seg k at t=0)
        glm::vec3 pA = CatmullRomSegPos(FetchControlPoint(controlPoints, k-2, false), FetchControlPoint(controlPoints, k-1, false), FetchControlPoint(controlPoints, k, false), FetchControlPoint(controlPoints, k+1, false), 1.0f);
        glm::vec3 pB = CatmullRomSegPos(FetchControlPoint(controlPoints, k-1, false), FetchControlPoint(controlPoints, k, false), FetchControlPoint(controlPoints, k+1, false), FetchControlPoint(controlPoints, k+2, false), 0.0f);
        glm::vec3 tA = glm::normalize(CatmullRomSegTan(FetchControlPoint(controlPoints, k-2, false), FetchControlPoint(controlPoints, k-1, false), FetchControlPoint(controlPoints, k, false), FetchControlPoint(controlPoints, k+1, false), 1.0f));
        glm::vec3 tB = glm::normalize(CatmullRomSegTan(FetchControlPoint(controlPoints, k-1, false), FetchControlPoint(controlPoints, k, false), FetchControlPoint(controlPoints, k+1, false), FetchControlPoint(controlPoints, k+2, false), 0.0f));
        (void)posGap;
        outMaxPosJump = std::max(outMaxPosJump, glm::length(pA - pB));
        outMaxTanJump = std::max(outMaxTanJump, std::min(tanGap, glm::length(tA - tB)));
    }
    return (outMaxPosJump < 1e-4f && outMaxTanJump < 1e-3f);
}

SplineMeshOutput SplineSystem::ExtrudeSplineMesh(
    const std::vector<glm::vec3>& controlPoints,
    bool                          closedLoop,
    int                           samplesPerSegment,
    float                         width,
    float                         thickness,
    int                           profileType
) {
    SplineMeshOutput out{};
    const int n = static_cast<int>(controlPoints.size());
    if (n < 2) return out;

    const int segCount = closedLoop ? n : (n - 1);
    const int totalSamples = std::max(4, segCount * std::clamp(samplesPerSegment, 2, 32));
    const float halfW = std::max(0.05f, width * 0.5f);
    const float hThick = std::max(0.02f, thickness);

    // Cross-section profile points (2D in (right, up) local frame + local normal)
    std::vector<std::pair<glm::vec2, glm::vec2>> profile;
    if (profileType == 1) {
        // 8-sided Tube / Cable
        constexpr int kSides = 8;
        constexpr float kPi = 3.14159265359f;
        for (int s = 0; s <= kSides; ++s) {
            float a = (static_cast<float>(s) / static_cast<float>(kSides)) * 2.0f * kPi;
            glm::vec2 dir(std::cos(a), std::sin(a));
            profile.push_back({ dir * halfW, dir });
        }
    } else if (profileType == 2) {
        // Raised Rail / Curb box strip
        profile = {
            { {-halfW, 0.0f},   {-1.0f, 0.0f} },
            { {-halfW, hThick}, { 0.0f, 1.0f} },
            { { halfW, hThick}, { 0.0f, 1.0f} },
            { { halfW, 0.0f},   { 1.0f, 0.0f} }
        };
    } else {
        // Road / River Ribbon (clean top surface with subtle curb bevel)
        profile = {
            { {-halfW, 0.0f},        { 0.0f, 1.0f} },
            { {-halfW * 0.9f, hThick},{ 0.0f, 1.0f} },
            { { halfW * 0.9f, hThick},{ 0.0f, 1.0f} },
            { { halfW, 0.0f},        { 0.0f, 1.0f} }
        };
    }

    const uint32_t ringCols = static_cast<uint32_t>(profile.size());
    float accumLen = 0.0f;
    glm::vec3 prevPt = EvaluateCatmullRom(controlPoints, 0.0f, closedLoop);

    for (int i = 0; i <= totalSamples; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(totalSamples);
        glm::vec3 p = EvaluateCatmullRom(controlPoints, u, closedLoop);
        glm::vec3 tan = EvaluateCatmullRomTangent(controlPoints, u, closedLoop);
        if (i > 0) accumLen += glm::length(p - prevPt);
        prevPt = p;

        glm::vec3 upRef = (std::abs(tan.z) < 0.95f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 right = glm::normalize(glm::cross(tan, upRef));
        glm::vec3 up    = glm::normalize(glm::cross(right, tan));

        for (uint32_t c = 0; c < ringCols; ++c) {
            Vertex v{};
            v.pos      = p + right * profile[c].first.x + up * profile[c].first.y;
            v.normal   = glm::normalize(right * profile[c].second.x + up * profile[c].second.y);
            v.texCoord = glm::vec2(static_cast<float>(c) / static_cast<float>(ringCols - 1), accumLen * 0.25f);
            v.color    = glm::vec3(1.0f);
            out.vertices.push_back(v);
        }
    }

    for (int i = 0; i < totalSamples; ++i) {
        uint32_t row0 = static_cast<uint32_t>(i) * ringCols;
        uint32_t row1 = row0 + ringCols;
        for (uint32_t c = 0; c + 1 < ringCols; ++c) {
            out.indices.push_back(row0 + c);
            out.indices.push_back(row1 + c);
            out.indices.push_back(row0 + c + 1);

            out.indices.push_back(row0 + c + 1);
            out.indices.push_back(row1 + c);
            out.indices.push_back(row1 + c + 1);
        }
    }

    out.totalLengthMeters = accumLen;
    return out;
}

std::vector<FoliagePlacement> SplineSystem::ScatterFoliageCluster(
    const glm::vec3& center,
    float            brushRadius,
    int              count,
    float            minScale,
    float            maxScale,
    uint32_t         seed
) {
    /* [OLD CODE - Vogel sunflower spiral replaced by Bridson Fast Poisson Disk Sampling (Fix-76)]
    std::vector<FoliagePlacement> out;
    const int n = std::clamp(count, 1, 256);
    out.reserve(static_cast<size_t>(n));
    uint32_t state = seed * 747796405u + 2891336453u;
    auto nextFloat = [&]() -> float {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8u) & 0x00FFFFFFu) / 16777215.0f;
    };
    constexpr float kGoldenAngle = 2.39996323f;
    const float rMax = std::max(0.1f, brushRadius);
    for (int i = 0; i < n; ++i) {
        float frac = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        float r = rMax * std::sqrt(frac) * (0.85f + 0.25f * nextFloat());
        float ang = static_cast<float>(i) * kGoldenAngle + nextFloat() * 0.4f;
        FoliagePlacement fp{};
        fp.position = center + glm::vec3(std::cos(ang) * r, std::sin(ang) * r, 0.0f);
        fp.yawDeg   = nextFloat() * 360.0f;
        fp.scale    = minScale + (maxScale - minScale) * nextFloat();
        out.push_back(fp);
    }
    return out;
    */
    const int n = std::clamp(count, 1, 256);
    const float rMax = std::max(0.5f, brushRadius);
    const float autoRadius = std::max(0.25f, rMax * 1.15f / std::sqrt(static_cast<float>(n)));
    return ScatterFoliageBridsonPoisson(center, rMax, autoRadius, n, minScale, maxScale, seed);
}

std::vector<FoliagePlacement> SplineSystem::ScatterFoliageBridsonPoisson(
    const glm::vec3& center,
    float            brushRadius,
    float            minSpacing,
    int              maxCount,
    float            minScale,
    float            maxScale,
    uint32_t         seed
) {
    std::vector<FoliagePlacement> out;
    const float rMax = std::max(0.5f, brushRadius);
    const float spacing = std::max(0.15f, minSpacing);
    const int limit = std::clamp(maxCount, 1, 512);

    const float boxSize = rMax * 2.0f;
    auto pts = ProceduralNoise::BridsonPoissonDisk2D(boxSize, boxSize, spacing, seed, 30);

    uint32_t state = seed * 1664525u + 1013904223u;
    auto nextFloat = [&]() -> float {
        state = state * 1664525u + 1013904223u;
        return static_cast<float>((state >> 8u) & 0x00FFFFFFu) / 16777215.0f;
    };

    const float rMaxSq = rMax * rMax;
    out.reserve(std::min(static_cast<size_t>(limit), pts.size()));
    for (const auto& pt : pts) {
        const float dx = pt.x - rMax;
        const float dy = pt.y - rMax;
        if (dx * dx + dy * dy > rMaxSq) continue;
        FoliagePlacement fp{};
        fp.position = center + glm::vec3(dx, dy, 0.0f);
        fp.yawDeg   = nextFloat() * 360.0f;
        fp.scale    = minScale + (maxScale - minScale) * nextFloat();
        out.push_back(fp);
        if (static_cast<int>(out.size()) >= limit) break;
    }
    return out;
}

} // namespace Cogent::Geometry
