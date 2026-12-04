#pragma once
// ============================================================================
//  RenderSettings - everything the editor can tweak about how the viewport is
//  rendered (sky, sun, render distance / fog, ray casting, grid, post FX).
//  The CPU struct is edited by ImGui; SceneSettingsGPU is the std140 mirror
//  that the deferred lighting shader (lighting.frag) reads every frame.
// ============================================================================
#include <cmath>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

namespace Cogent {
namespace Renderer {

enum class SkyMode : int {
    Procedural = 0,  // Physically-inspired atmosphere driven by the sun
    Gradient   = 1,  // Artist controlled zenith / horizon / ground gradient
    SolidColor = 2   // Flat background color
};

enum class DebugView : int {
    Lit = 0, Albedo, Normals, Roughness, Metallic, AmbientOcclusion, RayShadows
};

struct RenderSettings {
    // ---------------- Sky ----------------
    SkyMode   skyMode        = SkyMode::Procedural;
    glm::vec3 skyZenithColor  = glm::vec3(0.18f, 0.38f, 0.78f);
    glm::vec3 skyHorizonColor = glm::vec3(0.70f, 0.82f, 0.95f);
    glm::vec3 groundColor     = glm::vec3(0.22f, 0.20f, 0.18f);
    glm::vec3 solidColor      = glm::vec3(0.10f, 0.11f, 0.13f);
    float     skyIntensity    = 1.0f;
    bool      showSunDisk     = true;
    float     sunDiskSize     = 1.0f;   // multiplier of the angular radius

    // ---------------- Sun (Directional light) ----------------
    float     sunAzimuth      = 35.0f;  // degrees, 0 = +X, CCW around +Z
    float     sunElevation    = 42.0f;  // degrees above horizon
    glm::vec3 sunColor        = glm::vec3(1.0f, 0.95f, 0.86f);
    float     sunIntensity    = 3.2f;
    float     ambientIntensity = 1.0f;

    // ---------------- Render distance / fog ----------------
    float     renderDistance  = 250.0f; // camera far plane (world units)
    float     nearPlane       = 0.05f;
    float     fieldOfView     = 60.0f;  // degrees (vertical)
    bool      fogEnabled      = true;
    float     fogStart        = 0.55f;  // fraction of render distance where fog starts
    float     fogDensity      = 1.0f;   // 0..1 how opaque the fog is at the far plane

    // ---------------- Ray casting ----------------
    bool      rtShadows        = true;
    bool      rtReflections    = true;
    bool      rtPointShadows   = true;
    int       rtShadowSamples  = 4;     // 1..16 (soft shadow quality)
    float     rtShadowSoftness = 0.6f;  // sun cone angle in degrees
    int       rtMaxBounces     = 2;     // reflection depth 1..4
    float     rtMaxDistance    = 120.0f;
    float     rtReflectionStrength = 1.0f;
    bool      ssaoEnabled      = true;

    // ---------------- Grid ----------------
    bool      gridEnabled     = true;
    float     gridCellSize    = 1.0f;
    int       gridMajorEvery  = 10;
    float     gridFadeDistance = 80.0f;
    float     gridOpacity     = 0.55f;
    glm::vec3 gridColor       = glm::vec3(0.55f, 0.58f, 0.62f);
    bool      gridAxes        = true;

    // ---------------- Post ----------------
    float     exposure        = 1.0f;
    float     gamma           = 2.2f;
    bool      bloomEnabled    = true;
    float     bloomStrength   = 0.06f;
    bool      taaEnabled      = false;
    float     vignette        = 0.25f;
    DebugView debugView       = DebugView::Lit;

    // Direction the sunlight travels (from the sun towards the scene)
    glm::vec3 sunTravelDirection() const {
        float az = glm::radians(sunAzimuth);
        float el = glm::radians(sunElevation);
        glm::vec3 toSun(std::cos(el) * std::cos(az), std::cos(el) * std::sin(az), std::sin(el));
        return -glm::normalize(toSun);
    }
};

// ---------------------------------------------------------------------------
//  GPU mirrors (std140 for UBO, std430 for SSBO; everything is vec4 aligned)
// ---------------------------------------------------------------------------
struct SceneSettingsGPU {
    glm::mat4 invViewProj;   // clip -> world (for sky / grid view rays)
    glm::vec4 sunDirection;  // xyz = direction TO the sun, w = intensity
    glm::vec4 sunColor;      // rgb, w = sun angular radius (radians), negative = hidden
    glm::vec4 skyZenith;     // rgb, w = sky intensity
    glm::vec4 skyHorizon;    // rgb, w = sky mode
    glm::vec4 groundColor;   // rgb, w = ambient intensity
    glm::vec4 solidColor;    // rgb, w = vignette (unused in lighting)
    glm::vec4 fogParams;     // x = enabled, y = start distance, z = end distance, w = density
    glm::vec4 gridParams;    // x = enabled, y = cell size, z = fade distance, w = opacity
    glm::vec4 gridColor;     // rgb, w = major line every N cells
    glm::vec4 rtParams;      // x = shadows, y = reflections, z = bounces, w = softness (radians)
    glm::vec4 rtParams2;     // x = max distance, y = shadow samples, z = reflection strength, w = ssao
    glm::ivec4 counts;       // x = lights, y = primitives, z = debug view, w = frame index
    glm::vec4 misc;          // x = point light shadows, y = grid axes, z = time, w = unused
};
static_assert(sizeof(SceneSettingsGPU) == 64 + 13 * 16, "SceneSettingsGPU layout");

struct GPULight {
    glm::vec4 positionRange;   // xyz = world position, w = range
    glm::vec4 colorIntensity;  // rgb = color, w = intensity
};

// Analytic primitive used by the ray caster (shadows / reflections)
struct GPUPrimitive {
    glm::mat4 worldToLocal;    // inverse model matrix
    glm::mat4 localToWorld;    // model matrix (for normals: transpose(worldToLocal))
    glm::vec4 albedoMetallic;  // rgb albedo, a = metallic
    glm::vec4 params;          // x = type (mesh id), y = roughness, z = emissive, w = casts shadow
};

constexpr uint32_t MAX_GPU_LIGHTS = 64;
constexpr uint32_t MAX_GPU_PRIMITIVES = 512;

} // namespace Renderer
} // namespace Cogent
