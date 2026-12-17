#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Renderer {

// ============================================================================
// [FIX-55] Industry-Standard AAA Post-Process Stack & Post-Process Volumes
// 5 Tonemappers (ACES / AgX / Khronos PBR Neutral / Reinhard Ext / Hable)
// + Bokeh DoF + Per-Pixel Motion Blur + AMD RCAS + White Balance / LGG + Lens FX
// ============================================================================
enum class TonemapperMode : int {
    ACESFilmic        = 0, // Narkowicz 2016 ACES Filmic
    AgX               = 1, // Troy Sobotka 2023 AgX (Inset + Log2 + 6th-order Sigmoid + Outset)
    KhronosPBRNeutral = 2, // Khronos Group 2024 PBR Neutral (color-accurate highlight compression)
    ReinhardExtended  = 3, // Reinhard Extended L*(1 + L/Lw^2)/(1 + L)
    Uncharted2Hable   = 4  // John Hable / Uncharted 2 Filmic
};

struct PostProcessSettings {
    // 1. Tonemapping & Bloom
    TonemapperMode tonemapper     = TonemapperMode::ACESFilmic;
    float          exposure       = 1.00f;
    float          bloomIntensity = 0.07f;
    float          bloomThreshold = 1.60f;
    float          whitePoint     = 4.00f; // Used by Reinhard Extended & Hable

    // 2. Thin-Lens Bokeh Depth of Field
    bool           dofEnabled       = false;
    float          dofFocusDistance = 6.00f;  // Meters
    float          dofFocalLengthMm = 50.0f;  // Millimeters
    float          dofAperture      = 2.80f;  // f-stop (lower = stronger bokeh)
    float          dofMaxCoC        = 0.016f; // Max UV blur radius

    // 3. Per-Pixel Directional Motion Blur (using GBuffer_Velocity)
    bool           motionBlurEnabled  = false;
    float          motionBlurStrength = 0.55f;
    float          motionBlurMaxPx    = 18.0f;

    // 4. AMD FidelityFX RCAS Contrast-Adaptive Sharpening
    bool           rcasEnabled   = true;
    float          rcasSharpness = 0.22f; // 0.0..1.0

    // 5. Color Grading (White Balance + Lift-Gamma-Gain + Sat/Contrast)
    float          temperature = 0.0f; // -1.0 (Cool) .. +1.0 (Warm)
    float          tint        = 0.0f; // -1.0 (Green) .. +1.0 (Magenta)
    float          saturation  = 1.0f; //  0.0 .. 2.0
    float          contrast    = 1.0f; //  0.5 .. 1.8
    glm::vec3      lift        = glm::vec3(0.0f, 0.0f, 0.0f);
    glm::vec3      gamma       = glm::vec3(1.0f, 1.0f, 1.0f);
    glm::vec3      gain        = glm::vec3(1.0f, 1.0f, 1.0f);

    // 6. Optical Lens FX
    float          chromaticAberration = 0.00f; // 0.0 .. 1.0
    float          vignetteIntensity   = 0.00f; // 0.0 .. 1.0
    float          vignetteSmoothness  = 0.45f; // 0.1 .. 1.0
    float          filmGrainIntensity  = 0.00f; // 0.0 .. 1.0
    int            colorblindMode      = 0;     // [FIX-83] Machado 2009: 0=Off, 1=Protanopia, 2=Deuteranopia, 3=Tritanopia

    static const char* TonemapperName(TonemapperMode m) {
        switch (m) {
            case TonemapperMode::AgX:               return "AgX (Filmic Modern)";
            case TonemapperMode::KhronosPBRNeutral: return "Khronos PBR Neutral";
            case TonemapperMode::ReinhardExtended:  return "Reinhard Extended";
            case TonemapperMode::Uncharted2Hable:   return "Uncharted 2 / Hable";
            default:                                return "ACES Filmic";
        }
    }

    static PostProcessSettings Lerp(const PostProcessSettings& a, const PostProcessSettings& b, float t) {
        t = std::clamp(t, 0.0f, 1.0f);
        PostProcessSettings o = a;
        if (t >= 0.5f) o.tonemapper = b.tonemapper;
        o.exposure            = glm::mix(a.exposure,            b.exposure,            t);
        o.bloomIntensity      = glm::mix(a.bloomIntensity,      b.bloomIntensity,      t);
        o.bloomThreshold      = glm::mix(a.bloomThreshold,      b.bloomThreshold,      t);
        o.whitePoint          = glm::mix(a.whitePoint,          b.whitePoint,          t);
        o.dofEnabled          = (a.dofEnabled || b.dofEnabled) && (t > 0.01f ? (b.dofEnabled || (a.dofEnabled && t < 0.99f)) : a.dofEnabled);
        o.dofFocusDistance    = glm::mix(a.dofFocusDistance,    b.dofFocusDistance,    t);
        o.dofFocalLengthMm    = glm::mix(a.dofFocalLengthMm,    b.dofFocalLengthMm,    t);
        o.dofAperture         = glm::mix(a.dofAperture,         b.dofAperture,         t);
        o.dofMaxCoC           = glm::mix(a.dofMaxCoC,           b.dofMaxCoC,           t);
        o.motionBlurEnabled   = (a.motionBlurEnabled || b.motionBlurEnabled) && (t > 0.01f ? (b.motionBlurEnabled || (a.motionBlurEnabled && t < 0.99f)) : a.motionBlurEnabled);
        o.motionBlurStrength  = glm::mix(a.motionBlurStrength,  b.motionBlurStrength,  t);
        o.motionBlurMaxPx     = glm::mix(a.motionBlurMaxPx,     b.motionBlurMaxPx,     t);
        o.rcasEnabled         = (t >= 0.5f) ? b.rcasEnabled : a.rcasEnabled;
        o.rcasSharpness       = glm::mix(a.rcasSharpness,       b.rcasSharpness,       t);
        o.temperature         = glm::mix(a.temperature,         b.temperature,         t);
        o.tint                = glm::mix(a.tint,                b.tint,                t);
        o.saturation          = glm::mix(a.saturation,          b.saturation,          t);
        o.contrast            = glm::mix(a.contrast,            b.contrast,            t);
        o.lift                = glm::mix(a.lift,                b.lift,                t);
        o.gamma               = glm::mix(a.gamma,               b.gamma,               t);
        o.gain                = glm::mix(a.gain,                b.gain,                t);
        o.chromaticAberration = glm::mix(a.chromaticAberration, b.chromaticAberration, t);
        o.vignetteIntensity   = glm::mix(a.vignetteIntensity,   b.vignetteIntensity,   t);
        o.vignetteSmoothness  = glm::mix(a.vignetteSmoothness,  b.vignetteSmoothness,  t);
        o.filmGrainIntensity  = glm::mix(a.filmGrainIntensity,  b.filmGrainIntensity,  t);
        return o;
    }

    // CPU reference parity evaluator for all 5 industry tonemappers (verified in --testui!)
    static glm::vec3 EvaluateTonemapperCPU(TonemapperMode mode, const glm::vec3& hdrIn, float whitePoint = 4.0f) {
        glm::vec3 x = glm::max(hdrIn, glm::vec3(0.0f));
        switch (mode) {
            case TonemapperMode::ACESFilmic: {
                return glm::clamp((x * (2.51f * x + 0.03f)) / (x * (2.43f * x + 0.59f) + 0.14f), glm::vec3(0.0f), glm::vec3(1.0f));
            }
            case TonemapperMode::AgX: {
                const glm::mat3 inset(
                    glm::vec3(0.842479062253094f, 0.0423282422610123f, 0.0423756549057051f),
                    glm::vec3(0.0784335999999992f, 0.878468636469772f, 0.0784336f),
                    glm::vec3(0.0792237451477643f, 0.0791661274605434f, 0.879142973793104f));
                const glm::mat3 outset(
                    glm::vec3(1.19687900512017f, -0.0528968517574562f, -0.0529716355144438f),
                    glm::vec3(-0.0980208811401368f, 1.15190312990417f, -0.0980434501171241f),
                    glm::vec3(-0.0990297440797205f, -0.0989611768448433f, 1.15107367264116f));
                glm::vec3 v = inset * x;
                v = glm::max(v, glm::vec3(1e-10f));
                v = glm::clamp((glm::log2(v) - (-12.47393f)) / (4.026069f - (-12.47393f)), glm::vec3(0.0f), glm::vec3(1.0f));
                glm::vec3 v2 = v * v;
                glm::vec3 v4 = v2 * v2;
                glm::vec3 sig = 15.5f * v4 * v2 - 40.14f * v4 * v + 31.96f * v4 - 6.868f * v2 * v + 0.4298f * v2 + 0.1191f * v - 0.00232f;
                glm::vec3 out = glm::clamp(outset * sig, glm::vec3(0.0f), glm::vec3(1.0f));
                return glm::pow(out, glm::vec3(2.2f));
            }
            case TonemapperMode::KhronosPBRNeutral: {
                const float startComp = 0.8f - 0.04f;
                const float desat = 0.15f;
                float lo = std::min(x.r, std::min(x.g, x.b));
                float off = (lo < 0.08f) ? (lo - 6.25f * lo * lo) : 0.04f;
                x -= glm::vec3(off);
                float peak = std::max(x.r, std::max(x.g, x.b));
                if (peak < startComp) return glm::clamp(x, glm::vec3(0.0f), glm::vec3(1.0f));
                const float d = 1.0f - startComp;
                float newPeak = 1.0f - d * d / (peak + d - startComp);
                x *= (newPeak / std::max(peak, 1e-6f));
                float g = 1.0f - 1.0f / (desat * (peak - newPeak) + 1.0f);
                return glm::clamp(glm::mix(x, glm::vec3(newPeak), g), glm::vec3(0.0f), glm::vec3(1.0f));
            }
            case TonemapperMode::ReinhardExtended: {
                float luma = glm::dot(x, glm::vec3(0.2126f, 0.7152f, 0.0722f));
                float lw2 = std::max(whitePoint * whitePoint, 1.0f);
                float lOut = (luma * (1.0f + luma / lw2)) / (1.0f + luma);
                float scale = (luma > 1e-6f) ? (lOut / luma) : 0.0f;
                return glm::clamp(x * scale, glm::vec3(0.0f), glm::vec3(1.0f));
            }
            case TonemapperMode::Uncharted2Hable: {
                auto hable = [](const glm::vec3& v) {
                    const float A = 0.15f, B = 0.50f, C = 0.10f, D = 0.20f, E = 0.02f, F = 0.30f;
                    return ((v * (A * v + C * B) + D * E) / (v * (A * v + B) + D * F)) - E / F;
                };
                glm::vec3 curr = hable(x * 2.0f);
                glm::vec3 whiteScale = glm::vec3(1.0f) / glm::max(hable(glm::vec3(std::max(whitePoint, 1.0f))), glm::vec3(1e-5f));
                return glm::clamp(curr * whiteScale, glm::vec3(0.0f), glm::vec3(1.0f));
            }
        }
        return glm::clamp(x, glm::vec3(0.0f), glm::vec3(1.0f));
    }
};

struct PostProcessVolumeComponent {
    bool                enabled        = false;
    bool                isGlobal       = true; // Global applies everywhere; Local Box blends via blendDistance
    float               priority       = 0.0f; // Higher priority wins/blends on top
    float               weight         = 1.0f; // [0..1]
    float               blendDistance  = 3.0f; // Meters outside box bounds for smooth falloff
    glm::vec3           boxHalfExtents = glm::vec3(4.0f, 4.0f, 3.0f);
    PostProcessSettings settings{};
};

// Exact std140-aligned GPU Uniform Buffer matching Shaders/tonemap.frag (144 bytes)
struct alignas(16) PostProcessUBOData {
    glm::vec4 tonemapParams = glm::vec4(0.0f, 1.0f, 0.07f, 4.0f);   // x=mode(0..4), y=exposure, z=bloomIntensity, w=whitePoint
    glm::vec4 dofParams     = glm::vec4(0.0f, 6.0f, 0.05f, 2.8f);   // x=dofEnabled, y=focusDist, z=focalLenM, w=aperture
    glm::vec4 dofAndMotion  = glm::vec4(0.016f, 0.0f, 18.0f, 0.22f);// x=maxCoC, y=motionBlurStr(0=off), z=mbMaxPx, w=rcasSharp(0=off)
    glm::vec4 wbAndGrade    = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);    // x=temperature, y=tint, z=saturation, w=contrast
    glm::vec4 liftAndCA     = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);    // xyz=lift, w=chromaticAberration
    glm::vec4 gammaAndVig   = glm::vec4(1.0f, 1.0f, 1.0f, 0.0f);    // xyz=gamma, w=vignetteIntensity
    glm::vec4 gainAndVigSm  = glm::vec4(1.0f, 1.0f, 1.0f, 0.45f);   // xyz=gain, w=vignetteSmoothness
    glm::vec4 camAndGrain   = glm::vec4(0.0f, 0.0f, 0.0f, 0.0f);    // xyz=cameraPos, w=filmGrainIntensity
    glm::vec4 timeAndRes    = glm::vec4(0.0f, 1.0f / 1280.0f, 1.0f / 720.0f, 0.0f); // x=time, y=invW, z=invH, w=hasAuxGBuf(0/1)

    static PostProcessUBOData Pack(const PostProcessSettings& s, const glm::vec3& camPos,
                                   float timeSec, uint32_t width, uint32_t height, bool hasAuxGBuf) {
        PostProcessUBOData u{};
        u.tonemapParams = glm::vec4(static_cast<float>(static_cast<int>(s.tonemapper)),
                                    std::max(0.05f, s.exposure),
                                    std::max(0.0f, s.bloomIntensity),
                                    std::max(1.0f, s.whitePoint));
        u.dofParams     = glm::vec4(s.dofEnabled ? 1.0f : 0.0f,
                                    std::max(0.2f, s.dofFocusDistance),
                                    std::clamp(s.dofFocalLengthMm, 12.0f, 200.0f) * 0.001f,
                                    std::clamp(s.dofAperture, 1.0f, 22.0f));
        u.dofAndMotion  = glm::vec4(std::clamp(s.dofMaxCoC, 0.002f, 0.04f),
                                    s.motionBlurEnabled ? std::clamp(s.motionBlurStrength, 0.0f, 2.0f) : 0.0f,
                                    std::clamp(s.motionBlurMaxPx, 2.0f, 48.0f),
                                    s.rcasEnabled ? std::clamp(s.rcasSharpness, 0.0f, 1.0f) : 0.0f);
        u.wbAndGrade    = glm::vec4(std::clamp(s.temperature, -1.0f, 1.0f),
                                    std::clamp(s.tint, -1.0f, 1.0f),
                                    std::clamp(s.saturation, 0.0f, 2.0f),
                                    std::clamp(s.contrast, 0.5f, 1.8f));
        u.liftAndCA     = glm::vec4(s.lift, std::clamp(s.chromaticAberration, 0.0f, 1.0f));
        u.gammaAndVig   = glm::vec4(glm::max(s.gamma, glm::vec3(0.2f)), std::clamp(s.vignetteIntensity, 0.0f, 1.0f));
        u.gainAndVigSm  = glm::vec4(glm::max(s.gain, glm::vec3(0.0f)), std::clamp(s.vignetteSmoothness, 0.05f, 1.0f));
        u.camAndGrain   = glm::vec4(camPos, std::clamp(s.filmGrainIntensity, 0.0f, 1.0f));
        // [OLD CODE] u.timeAndRes = glm::vec4(timeSec, 1.0f/w, 1.0f/h, hasAuxGBuf ? 1.0f : 0.0f);
        // [FIX-83] Bit 0 = hasAuxGBuf, Bits 1..2 = Machado Colorblind Accessibility Mode (0..3)
        const int packedFlags = (hasAuxGBuf ? 1 : 0) | (std::clamp(s.colorblindMode, 0, 3) << 1);
        u.timeAndRes    = glm::vec4(timeSec,
                                    1.0f / static_cast<float>(std::max(1u, width)),
                                    1.0f / static_cast<float>(std::max(1u, height)),
                                    static_cast<float>(packedFlags));
        return u;
    }
};
static_assert(sizeof(PostProcessUBOData) == 144, "PostProcessUBOData must match GLSL std140 (144 bytes)");

// Computes exact smooth blend weight [0..1] for a Global or Local Box Post-Process Volume
inline float ComputePostProcessVolumeWeight(const PostProcessVolumeComponent& vol,
                                            const glm::mat4& actorModel,
                                            const glm::vec3& cameraPos) {
    if (!vol.enabled || vol.weight <= 0.0001f) return 0.0f;
    if (vol.isGlobal) return std::clamp(vol.weight, 0.0f, 1.0f);

    // Transform camera into volume local space (supports translated & rotated boxes!)
    glm::vec3 center = glm::vec3(actorModel[3]);
    glm::vec3 axX(actorModel[0]);
    glm::vec3 axY(actorModel[1]);
    glm::vec3 axZ(actorModel[2]);
    float sx = std::max(glm::length(axX), 1e-4f);
    float sy = std::max(glm::length(axY), 1e-4f);
    float sz = std::max(glm::length(axZ), 1e-4f);
    glm::vec3 rx = axX / sx;
    glm::vec3 ry = axY / sy;
    glm::vec3 rz = axZ / sz;
    glm::vec3 rel = cameraPos - center;
    glm::vec3 localPt(glm::dot(rel, rx), glm::dot(rel, ry), glm::dot(rel, rz));

    glm::vec3 halfExt = glm::max(vol.boxHalfExtents * glm::vec3(sx, sy, sz), glm::vec3(0.05f));
    glm::vec3 q = glm::abs(localPt) - halfExt;
    float outsideDist = glm::length(glm::max(q, glm::vec3(0.0f)));
    if (outsideDist <= 0.0f) return std::clamp(vol.weight, 0.0f, 1.0f);
    if (vol.blendDistance <= 1e-4f) return 0.0f;
    float t = std::clamp(1.0f - (outsideDist / vol.blendDistance), 0.0f, 1.0f);
    return t * std::clamp(vol.weight, 0.0f, 1.0f);
}

} // namespace Cogent::Renderer
