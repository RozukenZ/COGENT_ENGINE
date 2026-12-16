#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Lighting2D.hpp"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace Cogent::Renderer {

namespace {

inline float Cross2D(const glm::vec2& a, const glm::vec2& b) {
    return a.x * b.y - a.y * b.x;
}

inline float Smoothstep(float edge0, float edge1, float x) {
    const float denom = edge1 - edge0;
    if (std::abs(denom) < 1e-7f) return (x >= edge1) ? 1.0f : 0.0f;
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline glm::vec2 Rotate2D(const glm::vec2& v, float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    return glm::vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

} // namespace

bool Lighting2DMath::RayVsSegment(
    const glm::vec2& origin,
    const glm::vec2& dir,
    const Segment2D& seg,
    float maxDist,
    float& outT)
{
    const glm::vec2 s = seg.b - seg.a;
    const float denom = Cross2D(dir, s);
    if (std::abs(denom) < 1e-8f) return false;

    const glm::vec2 qmp = seg.a - origin;
    const float t = Cross2D(qmp, s) / denom;
    const float u = Cross2D(qmp, dir) / denom;
    if (t >= 0.0f && t <= maxDist && u >= -1e-5f && u <= 1.0f + 1e-5f) {
        outT = t;
        return true;
    }
    return false;
}

void Lighting2DMath::AppendBoxSegments(
    std::vector<Segment2D>& outSegs,
    const glm::vec2& center,
    const glm::vec2& halfExtents,
    float angleRad)
{
    const glm::vec2 hx = Rotate2D(glm::vec2(halfExtents.x, 0.0f), angleRad);
    const glm::vec2 hy = Rotate2D(glm::vec2(0.0f, halfExtents.y), angleRad);
    const glm::vec2 c0 = center - hx - hy;
    const glm::vec2 c1 = center + hx - hy;
    const glm::vec2 c2 = center + hx + hy;
    const glm::vec2 c3 = center - hx + hy;

    outSegs.push_back({ c0, c1 });
    outSegs.push_back({ c1, c2 });
    outSegs.push_back({ c2, c3 });
    outSegs.push_back({ c3, c0 });
}

VisibilityPolygon2D Lighting2DMath::ComputeVisibilityPolygon(
    const glm::vec2& lightOrigin,
    float lightRadius,
    const std::vector<Segment2D>& occluders)
{
    auto t0 = std::chrono::steady_clock::now();

    VisibilityPolygon2D poly{};
    poly.origin = lightOrigin;
    poly.radius = std::max(0.25f, lightRadius);
    const float R = poly.radius;

    // 1. Collect occluder segments + 8-sided light-radius bounding octagon so polygon is always closed & bounded
    std::vector<Segment2D> segs;
    segs.reserve(occluders.size() + 12u);
    for (const auto& s : occluders) {
        // Quick bounding-circle cull against light radius R
        const glm::vec2 mid = 0.5f * (s.a + s.b);
        const float halfLen = 0.5f * glm::length(s.b - s.a);
        if (glm::length(mid - lightOrigin) <= R + halfLen + 0.25f) {
            segs.push_back(s);
        }
    }

    // Add 12-gon circular boundary at radius R for crisp smooth circular light boundary!
    constexpr int kBoundSides = 12;
    constexpr float kTwoPi = 6.28318530718f;
    const float boundR = R * 1.036f; // Circumradius so inscribed circle covers full radius R
    for (int i = 0; i < kBoundSides; ++i) {
        const float a0 = kTwoPi * static_cast<float>(i) / static_cast<float>(kBoundSides);
        const float a1 = kTwoPi * static_cast<float>(i + 1) / static_cast<float>(kBoundSides);
        segs.push_back({
            lightOrigin + glm::vec2(std::cos(a0), std::sin(a0)) * boundR,
            lightOrigin + glm::vec2(std::cos(a1), std::sin(a1)) * boundR
        });
    }

    // 2. Collect unique endpoint angles & cast 3 rays (theta - eps, theta, theta + eps) per Amit Patel
    constexpr float kEps = 1e-4f;
    struct RayHitPt {
        float     angle;
        glm::vec2 pt;
    };
    std::vector<float> angles;
    angles.reserve(segs.size() * 6u);
    for (const auto& s : segs) {
        const float thA = std::atan2(s.a.y - lightOrigin.y, s.a.x - lightOrigin.x);
        const float thB = std::atan2(s.b.y - lightOrigin.y, s.b.x - lightOrigin.x);
        angles.push_back(thA - kEps);
        angles.push_back(thA);
        angles.push_back(thA + kEps);
        angles.push_back(thB - kEps);
        angles.push_back(thB);
        angles.push_back(thB + kEps);
    }

    // Sort & deduplicate nearly identical angles (keeps ray count tightly minimal -> < 0.05 ms!)
    std::sort(angles.begin(), angles.end());
    std::vector<float> uniqAngles;
    uniqAngles.reserve(angles.size());
    for (float a : angles) {
        if (uniqAngles.empty() || std::abs(a - uniqAngles.back()) > 2e-5f) {
            uniqAngles.push_back(a);
        }
    }

    // 3. Cast rays against all segments -> nearest hit forms exact Visibility Polygon boundary
    std::vector<RayHitPt> hits;
    hits.reserve(uniqAngles.size());
    const float maxRayDist = boundR * 1.15f;

    for (float ang : uniqAngles) {
        const glm::vec2 dir(std::cos(ang), std::sin(ang));
        float bestT = maxRayDist;
        for (const auto& s : segs) {
            float t = 0.0f;
            if (RayVsSegment(lightOrigin, dir, s, bestT, t)) {
                if (t < bestT) bestT = t;
            }
        }
        hits.push_back({ ang, lightOrigin + dir * bestT });
    }

    // Output sorted polygon vertices (pruning ultra-tiny duplicate hits)
    poly.vertices.reserve(hits.size());
    for (const auto& h : hits) {
        if (poly.vertices.empty() || glm::length(h.pt - poly.vertices.back()) > 1e-4f) {
            poly.vertices.push_back(h.pt);
        }
    }

    auto t1 = std::chrono::steady_clock::now();
    poly.computeTimeMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    return poly;
}

bool Lighting2DMath::PointInPolygon(const glm::vec2& p, const std::vector<glm::vec2>& poly) {
    const size_t n = poly.size();
    if (n < 3u) return false;
    bool inside = false;
    for (size_t i = 0, j = n - 1; i < n; j = i++) {
        const glm::vec2& pi = poly[i];
        const glm::vec2& pj = poly[j];
        const bool intersect = ((pi.y > p.y) != (pj.y > p.y)) &&
            (p.x < (pj.x - pi.x) * (p.y - pi.y) / ((pj.y - pi.y) + 1e-12f) + pi.x);
        if (intersect) inside = !inside;
    }
    return inside;
}

float Lighting2DMath::EvaluateLight2D(
    const glm::vec2& samplePos,
    const glm::vec2& normal2D,
    const glm::vec2& lightOrigin,
    float intensity0,
    float radius,
    Light2DType type,
    const glm::vec2& spotDir,
    float spotHalfAngleRad)
{
    if (type == Light2DType::Global) {
        return std::max(0.0f, intensity0);
    }

    const glm::vec2 toLight = lightOrigin - samplePos;
    const float d = glm::length(toLight);
    const float R = std::max(1e-4f, radius);
    if (d >= R) return 0.0f;

    const float atten = Smoothstep(R, 0.0f, d);
    const glm::vec2 L = (d > 1e-5f) ? (toLight / d) : glm::vec2(0.0f, 1.0f);
    const float nLen = glm::length(normal2D);
    const float ndotl = (nLen > 1e-5f) ? std::max(0.0f, glm::dot(normal2D / nLen, L)) : 1.0f;

    float spotFactor = 1.0f;
    if (type == Light2DType::Spot) {
        const float sdLen = glm::length(spotDir);
        const glm::vec2 sDir = (sdLen > 1e-5f) ? (spotDir / sdLen) : glm::vec2(1.0f, 0.0f);
        const float cosTheta = glm::dot(-L, sDir);
        const float cosOuter = std::cos(std::clamp(spotHalfAngleRad, 0.05f, 1.55f));
        const float cosInner = std::cos(std::clamp(spotHalfAngleRad * 0.72f, 0.02f, 1.50f));
        spotFactor = Smoothstep(cosOuter, cosInner, cosTheta);
    }

    return std::max(0.0f, intensity0) * atten * ndotl * spotFactor;
}

float Lighting2DMath::EvaluateVisibilityFactor(const glm::vec2& samplePos, const VisibilityPolygon2D& poly) {
    if (glm::length(samplePos - poly.origin) > poly.radius) return 0.0f;
    return PointInPolygon(samplePos, poly.vertices) ? 1.0f : 0.0f;
}

void FogOfWarGrid2D::reset(int w, int h, const glm::vec2& wMin, const glm::vec2& wMax) {
    width    = std::clamp(w, 4, 256);
    height   = std::clamp(h, 4, 256);
    worldMin = wMin;
    worldMax = wMax;
    cells.assign(static_cast<size_t>(width * height), FogState2D::Unexplored);
}

void FogOfWarGrid2D::updateFromVisibility(const VisibilityPolygon2D& poly) {
    if (width <= 0 || height <= 0 || static_cast<int>(cells.size()) != width * height) return;
    const glm::vec2 extent = worldMax - worldMin;
    const float dx = extent.x / static_cast<float>(width);
    const float dy = extent.y / static_cast<float>(height);

    // Demote previously Visible cells to Explored, then mark newly visible cells inside Visibility Polygon
    for (auto& c : cells) {
        if (c == FogState2D::Visible) c = FogState2D::Explored;
    }

    for (int y = 0; y < height; ++y) {
        const float wy = worldMin.y + (static_cast<float>(y) + 0.5f) * dy;
        for (int x = 0; x < width; ++x) {
            const float wx = worldMin.x + (static_cast<float>(x) + 0.5f) * dx;
            const glm::vec2 pt(wx, wy);
            if (Lighting2DMath::EvaluateVisibilityFactor(pt, poly) > 0.5f) {
                cells[static_cast<size_t>(y) * width + x] = FogState2D::Visible;
            }
        }
    }
}

FogState2D FogOfWarGrid2D::sampleAt(const glm::vec2& worldPos) const {
    if (width <= 0 || height <= 0 || cells.empty()) return FogState2D::Unexplored;
    const glm::vec2 extent = worldMax - worldMin;
    const float u = (worldPos.x - worldMin.x) / std::max(1e-5f, extent.x);
    const float v = (worldPos.y - worldMin.y) / std::max(1e-5f, extent.y);
    if (u < 0.0f || u >= 1.0f || v < 0.0f || v >= 1.0f) return FogState2D::Unexplored;
    const int gx = std::clamp(static_cast<int>(u * width), 0, width - 1);
    const int gy = std::clamp(static_cast<int>(v * height), 0, height - 1);
    return cells[static_cast<size_t>(gy) * width + gx];
}

int FogOfWarGrid2D::countState(FogState2D st) const {
    int cnt = 0;
    for (auto c : cells) {
        if (c == st) ++cnt;
    }
    return cnt;
}

} // namespace Cogent::Renderer
