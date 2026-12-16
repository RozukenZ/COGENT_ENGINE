#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>

namespace Cogent::Renderer {

// ============================================================================
// [FIX-80] 2D LIGHTING, VISIBILITY POLYGON RAYCAST SHADOWS & FOG OF WAR
//   - Amit Patel / Red Blob Games 2D Visibility Algorithm:
//       Cast 3 rays (theta - eps, theta, theta + eps) to every wall endpoint,
//       compute nearest segment hit within light radius R, sort by angle
//       theta in [-pi, pi] in O(E log E) -> exact 2D Visibility Polygon!
//   - 2D Attenuation + Normal Map Shading:
//       I = I0 * smoothstep(R, 0, d) * max(0, dot(N_2D, L_2D))
//   - Persistent 2D Fog of War grid (0=Unexplored, 1=Explored/Dim, 2=Visible)
// ============================================================================

enum class Light2DType : int {
    Point  = 0,
    Spot   = 1,
    Global = 2
};

struct Segment2D {
    glm::vec2 a{ 0.0f };
    glm::vec2 b{ 0.0f };
};

struct VisibilityPolygon2D {
    glm::vec2              origin{ 0.0f };
    float                  radius = 8.0f;
    std::vector<glm::vec2> vertices; // CCW sorted boundary vertices around origin
    float                  computeTimeMs = 0.0f;
};

enum class FogState2D : uint8_t {
    Unexplored = 0,
    Explored   = 1,
    Visible    = 2
};

struct FogOfWarGrid2D {
    int                     width     = 32;
    int                     height    = 32;
    glm::vec2               worldMin{ -16.0f, -16.0f };
    glm::vec2               worldMax{  16.0f,  16.0f };
    std::vector<FogState2D> cells;

    void reset(int w, int h, const glm::vec2& wMin, const glm::vec2& wMax);
    void updateFromVisibility(const VisibilityPolygon2D& poly);
    FogState2D sampleAt(const glm::vec2& worldPos) const;
    int countState(FogState2D st) const;
};

class Lighting2DMath {
public:
    // Exact 2D ray (origin + t * dir, t >= 0) vs line segment (a, b) intersection
    static bool RayVsSegment(
        const glm::vec2& origin,
        const glm::vec2& dir,
        const Segment2D& seg,
        float maxDist,
        float& outT
    );

    // Build 4 wall segments from an axis-aligned / rotated 2D box shadow caster
    static void AppendBoxSegments(
        std::vector<Segment2D>& outSegs,
        const glm::vec2& center,
        const glm::vec2& halfExtents,
        float angleRad = 0.0f
    );

    // Amit Patel / Red Blob Games O(E log E) 2D Visibility Polygon
    static VisibilityPolygon2D ComputeVisibilityPolygon(
        const glm::vec2& lightOrigin,
        float lightRadius,
        const std::vector<Segment2D>& occluders
    );

    // Exact ray-casting Point-In-Polygon test (returns true if p is lit inside Visibility Polygon!)
    static bool PointInPolygon(const glm::vec2& p, const std::vector<glm::vec2>& poly);

    // 2D Physical Attenuation + Normal Map Lighting:
    // I = I0 * smoothstep(R, 0, d) * max(0, dot(N_2D, L_2D)) (plus optional Spot cone)
    static float EvaluateLight2D(
        const glm::vec2& samplePos,
        const glm::vec2& normal2D,
        const glm::vec2& lightOrigin,
        float intensity0,
        float radius,
        Light2DType type = Light2DType::Point,
        const glm::vec2& spotDir = glm::vec2(1.0f, 0.0f),
        float spotHalfAngleRad = 0.65f
    );

    // Evaluate shadow-tested 2D light visibility (1.0 if inside poly & within R, else 0.0)
    static float EvaluateVisibilityFactor(const glm::vec2& samplePos, const VisibilityPolygon2D& poly);
};

} // namespace Cogent::Renderer
