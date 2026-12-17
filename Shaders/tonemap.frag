#version 450

layout(set = 0, binding = 0) uniform sampler2D hdrColor;
layout(set = 0, binding = 1) uniform sampler2D bloomTexture;
layout(set = 0, binding = 2) uniform sampler2D velocityTexture; // [FIX-55] GBuffer_Velocity for Per-Pixel Motion Blur
layout(set = 0, binding = 3) uniform sampler2D positionTexture; // [FIX-55] GBuffer_Position for Thin-Lens Bokeh DoF

// [FIX-55] Exact 144-byte std140 Post-Process Stack UBO (matches Renderer/PostProcessVolume.hpp)
layout(std140, set = 0, binding = 4) uniform PostProcessUBO {
    vec4 tonemapParams; // x=mode(0..4), y=exposure, z=bloomIntensity, w=whitePoint
    vec4 dofParams;     // x=dofEnabled(0/1), y=focusDist(m), z=focalLen(m), w=aperture(f-stop)
    vec4 dofAndMotion;  // x=maxCoC, y=motionBlurStr(0=off), z=mbMaxPx, w=rcasSharpness(0=off)
    vec4 wbAndGrade;    // x=temperature, y=tint, z=saturation, w=contrast
    vec4 liftAndCA;     // xyz=lift, w=chromaticAberration
    vec4 gammaAndVig;   // xyz=gamma, w=vignetteIntensity
    vec4 gainAndVigSm;  // xyz=gain, w=vignetteSmoothness
    vec4 camAndGrain;   // xyz=cameraPos, w=filmGrainIntensity
    vec4 timeAndRes;    // x=timeSec, y=invWidth, z=invHeight, w=hasAuxGBuf(0/1)
} pp;

layout(push_constant) uniform PushConstants {
    float exposure;
    float gamma;
} pc;

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

// ============================================================================
// 1. FIVE INDUSTRY-STANDARD TONEMAPPERS
// ============================================================================

// [0] ACES Filmic (Narkowicz 2016)
vec3 TonemapACES(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

// [1] AgX Filmic Modern (Troy Sobotka 2023 — Inset + Log2 + 6th-Order Sigmoid + Outset)
vec3 TonemapAgX(vec3 x) {
    const mat3 agxInset = mat3(
        vec3(0.842479062253094,  0.0423282422610123, 0.0423756549057051),
        vec3(0.0784335999999992, 0.878468636469772,  0.0784336),
        vec3(0.0792237451477643, 0.0791661274605434, 0.879142973793104)
    );
    const mat3 agxOutset = mat3(
        vec3( 1.19687900512017,   -0.0528968517574562, -0.0529716355144438),
        vec3(-0.0980208811401368,  1.15190312990417,   -0.0980434501171241),
        vec3(-0.0990297440797205, -0.0989611768448433,  1.15107367264116)
    );
    vec3 v = agxInset * max(x, vec3(0.0));
    v = max(v, vec3(1e-10));
    v = clamp((log2(v) - (-12.47393)) / (4.026069 - (-12.47393)), 0.0, 1.0);
    vec3 v2 = v * v;
    vec3 v4 = v2 * v2;
    vec3 sig = 15.5 * v4 * v2 - 40.14 * v4 * v + 31.96 * v4 - 6.868 * v2 * v + 0.4298 * v2 + 0.1191 * v - 0.00232;
    vec3 outCol = clamp(agxOutset * sig, 0.0, 1.0);
    return pow(outCol, vec3(2.2)); // Return linear for hardware SRGB attachment
}

// [2] Khronos PBR Neutral (Khronos Group 2024 — Color-Accurate Highlight Compression)
vec3 TonemapKhronosNeutral(vec3 color) {
    const float startCompression = 0.8 - 0.04;
    const float desaturation = 0.15;
    color = max(color, vec3(0.0));
    float x = min(color.r, min(color.g, color.b));
    float offset = (x < 0.08) ? (x - 6.25 * x * x) : 0.04;
    color -= offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < startCompression) return clamp(color, 0.0, 1.0);
    const float d = 1.0 - startCompression;
    float newPeak = 1.0 - d * d / (peak + d - startCompression);
    color *= newPeak / max(peak, 1e-6);
    float g = 1.0 - 1.0 / (desaturation * (peak - newPeak) + 1.0);
    return clamp(mix(color, vec3(newPeak), g), 0.0, 1.0);
}

// [3] Reinhard Extended (Luminance-Preserving White Point)
vec3 TonemapReinhardExt(vec3 x, float whitePt) {
    x = max(x, vec3(0.0));
    float luma = dot(x, vec3(0.2126, 0.7152, 0.0722));
    float lw2 = max(whitePt * whitePt, 1.0);
    float lOut = (luma * (1.0 + luma / lw2)) / (1.0 + luma);
    float scale = (luma > 1e-6) ? (lOut / luma) : 0.0;
    return clamp(x * scale, 0.0, 1.0);
}

// [4] Uncharted 2 / John Hable Filmic
vec3 HableCurve(vec3 x) {
    const float A = 0.15;
    const float B = 0.50;
    const float C = 0.10;
    const float D = 0.20;
    const float E = 0.02;
    const float F = 0.30;
    return ((x * (A * x + C * B) + D * E) / (x * (A * x + B) + D * F)) - E / F;
}

vec3 TonemapHable(vec3 x, float whitePt) {
    vec3 curr = HableCurve(max(x, vec3(0.0)) * 2.0);
    vec3 whiteScale = vec3(1.0) / max(HableCurve(vec3(max(whitePt, 1.0))), vec3(1e-5));
    return clamp(curr * whiteScale, 0.0, 1.0);
}

vec3 ApplyTonemap(vec3 hdr, int mode, float whitePt) {
    if (mode == 1) return TonemapAgX(hdr);
    if (mode == 2) return TonemapKhronosNeutral(hdr);
    if (mode == 3) return TonemapReinhardExt(hdr, whitePt);
    if (mode == 4) return TonemapHable(hdr, whitePt);
    return TonemapACES(hdr);
}

// ============================================================================
// 2. THIN-LENS CIRCLE OF CONFUSION & 16-TAP VOGEL DISK BOKEH DOF
// ============================================================================
float ComputeCoC(vec2 uv) {
    vec4 posSample = texture(positionTexture, uv);
    if (length(posSample.xyz) < 0.0001) return pp.dofAndMotion.x * 0.65; // Sky at far infinity
    float d  = max(length(posSample.xyz - pp.camAndGrain.xyz), 0.15);
    float df = max(pp.dofParams.y, 0.25);
    float f  = clamp(pp.dofParams.z, 0.012, 0.20);
    float A  = f / max(pp.dofParams.w, 1.0);
    float rawCoC = (A * f * abs(d - df)) / max(d * max(df - f, 0.05), 0.01);
    // Scale physical sensor blur into normalized UV radius (36mm full-frame sensor width)
    float uvCoC = rawCoC / 0.036;
    return clamp(uvCoC, 0.0, pp.dofAndMotion.x);
}

vec3 SampleBokehDoF(vec2 uv, vec3 centerHdr) {
    float centerCoC = ComputeCoC(uv);
    if (centerCoC < 0.0008) return centerHdr;

    float aspect = pp.timeAndRes.z / max(pp.timeAndRes.y, 1e-6); // invH / invW = width / height
    vec2 radiusUV = vec2(centerCoC / max(aspect, 0.25), centerCoC);

    vec3 accum = centerHdr;
    float weightSum = 1.0;
    const float goldenAngle = 2.39996323;
    const float invN = 1.0 / 16.0;

    for (int i = 0; i < 16; ++i) {
        float r = sqrt((float(i) + 0.5) * invN);
        float theta = float(i) * goldenAngle;
        vec2 off = vec2(cos(theta), sin(theta)) * r * radiusUV;
        vec2 sUV = clamp(uv + off, vec2(0.001), vec2(0.999));
        float sCoC = ComputeCoC(sUV);
        // Protect sharp foreground from bleeding onto background blur
        float w = smoothstep(0.0, centerCoC + 0.0005, sCoC + 0.0015);
        vec3 sCol = texture(hdrColor, sUV).rgb;
        // Subtle bokeh highlight weighting so bright speculars form luminous discs
        float luma = dot(sCol, vec3(0.2126, 0.7152, 0.0722));
        float bokehW = w * (1.0 + clamp(luma * 0.22, 0.0, 2.5));
        accum += sCol * bokehW;
        weightSum += bokehW;
    }
    return accum / max(weightSum, 1e-4);
}

// ============================================================================
// 3. AMD FIDELITYFX RCAS (5-TAP CROSS CONTRAST-ADAPTIVE SHARPENING)
// ============================================================================
vec3 ApplyRCAS(vec2 uv, vec3 c, float sharpness) {
    vec2 px = pp.timeAndRes.yz;
    vec3 n = texture(hdrColor, clamp(uv + vec2( 0.0, -px.y), vec2(0.001), vec2(0.999))).rgb;
    vec3 s = texture(hdrColor, clamp(uv + vec2( 0.0,  px.y), vec2(0.001), vec2(0.999))).rgb;
    vec3 e = texture(hdrColor, clamp(uv + vec2( px.x,  0.0), vec2(0.001), vec2(0.999))).rgb;
    vec3 w = texture(hdrColor, clamp(uv + vec2(-px.x,  0.0), vec2(0.001), vec2(0.999))).rgb;

    vec3 mn = min(c, min(min(n, s), min(e, w)));
    vec3 mx = max(c, max(max(n, s), max(e, w)));
    // Anti-ringing adaptive lobe weight per FidelityFX RCAS
    vec3 hitMin = mn / max(4.0 * mx, vec3(1e-4));
    vec3 hitMax = (vec3(1.0) - mx) / max(4.0 * mn - 4.0, vec3(-1e-4));
    vec3 lobeRGB = max(-hitMin, hitMax);
    float lobe = clamp(max(lobeRGB.r, max(lobeRGB.g, lobeRGB.b)), -0.18, 0.0) * sharpness;
    return max((c + lobe * (n + s + e + w)) / max(1.0 + 4.0 * lobe, 0.2), vec3(0.0));
}

// Temporal hash for subtle blue-noise-like Film Grain
float FilmGrainHash(vec2 p, float t) {
    vec3 p3 = fract(vec3(p.xyx) * 0.1031 + fract(t * 0.37));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.x + p3.y) * p3.z) - 0.5;
}

// ============================================================================
// 4. [FIX-83] MACHADO (2009) COLORBLIND ACCESSIBILITY FILTER (0=Off, 1=P, 2=D, 3=T)
// ============================================================================
vec3 ApplyMachadoColorblind(vec3 c, int mode) {
    c = clamp(c, vec3(0.0), vec3(1.0));
    if (mode == 1) {
        return clamp(vec3(
            dot(c, vec3( 0.152286,  1.052583, -0.204868)),
            dot(c, vec3( 0.114503,  0.786281,  0.099216)),
            dot(c, vec3(-0.003882, -0.048116,  1.051998))
        ), vec3(0.0), vec3(1.0));
    }
    if (mode == 2) {
        return clamp(vec3(
            dot(c, vec3( 0.367322,  0.860646, -0.227968)),
            dot(c, vec3( 0.280085,  0.672501,  0.047413)),
            dot(c, vec3(-0.011820,  0.042940,  0.968881))
        ), vec3(0.0), vec3(1.0));
    }
    if (mode == 3) {
        return clamp(vec3(
            dot(c, vec3( 1.255528, -0.076749, -0.178779)),
            dot(c, vec3(-0.078411,  0.930809,  0.147602)),
            dot(c, vec3( 0.004733,  0.691367,  0.303900))
        ), vec3(0.0), vec3(1.0));
    }
    return c;
}

void main() {
    vec3 hdr = texture(hdrColor, inUV).rgb;
    // [OLD CODE] bool hasAux = (pp.timeAndRes.w > 0.5);
    int  ppFlags = int(pp.timeAndRes.w + 0.5);
    bool hasAux  = ((ppFlags & 1) != 0);
    int  cbMode  = (ppFlags >> 1) & 3;

    // 1. Thin-Lens Bokeh Depth of Field (optional, 0 cost when disabled)
    if (hasAux && pp.dofParams.x > 0.5) {
        hdr = SampleBokehDoF(inUV, hdr);
    }

    // 2. Per-Pixel Directional Motion Blur (8-tap along GBuffer_Velocity, 0 cost when disabled)
    if (hasAux && pp.dofAndMotion.y > 0.001) {
        vec2 vel = texture(velocityTexture, inUV).xy * pp.dofAndMotion.y;
        vec2 maxVelUV = pp.dofAndMotion.z * pp.timeAndRes.yz;
        float velLen = length(vel);
        float maxLen = length(maxVelUV);
        if (velLen > 0.0003) {
            if (velLen > maxLen && velLen > 1e-6) vel *= (maxLen / velLen);
            vec3 mbSum = hdr;
            for (int i = 1; i < 8; ++i) {
                float frac = (float(i) / 7.0) - 0.5;
                vec2 sUV = clamp(inUV + vel * frac, vec2(0.001), vec2(0.999));
                mbSum += texture(hdrColor, sUV).rgb;
            }
            hdr = mbSum * (1.0 / 8.0);
        }
    }

    // 3. AMD FidelityFX RCAS Contrast-Adaptive Sharpening (subtle pre-tonemap detail clarity)
    if (pp.dofAndMotion.w > 0.001) {
        hdr = ApplyRCAS(inUV, hdr, pp.dofAndMotion.w);
    }

    // 4. Radial Chromatic Aberration (subtle optical fringe near screen edges)
    if (pp.liftAndCA.w > 0.001) {
        vec2 centered = inUV - vec2(0.5);
        vec2 caShift  = centered * (pp.liftAndCA.w * 0.012);
        float rCh = texture(hdrColor, clamp(inUV + caShift, vec2(0.001), vec2(0.999))).r;
        float bCh = texture(hdrColor, clamp(inUV - caShift, vec2(0.001), vec2(0.999))).b;
        hdr.r = mix(hdr.r, rCh, 0.85);
        hdr.b = mix(hdr.b, bCh, 0.85);
    }

    // 5. Energy-Conserving Bloom Add
    vec3 bloom = texture(bloomTexture, inUV).rgb;
    hdr += bloom * pp.tonemapParams.z;

    // 6. Exposure + White Balance (Temperature / Tint) + Lift-Gamma-Gain
    float effExposure = max(pp.tonemapParams.y, 0.05);
    hdr *= effExposure;

    if (abs(pp.wbAndGrade.x) > 0.001 || abs(pp.wbAndGrade.y) > 0.001) {
        float temp = pp.wbAndGrade.x;
        float tint = pp.wbAndGrade.y;
        vec3 wbScale = vec3(
            1.0 + temp * 0.22 + tint * 0.06,
            1.0 - tint * 0.14,
            1.0 - temp * 0.22 + tint * 0.06
        );
        hdr *= max(wbScale, vec3(0.25));
    }

    // Lift-Gamma-Gain grading (identity when lift=0, gamma=1, gain=1)
    hdr = max(hdr * pp.gainAndVigSm.rgb + pp.liftAndCA.rgb * 0.15, vec3(0.0));
    if (any(greaterThan(abs(pp.gammaAndVig.rgb - vec3(1.0)), vec3(0.002)))) {
        hdr = pow(max(hdr, vec3(1e-5)), vec3(1.0) / max(pp.gammaAndVig.rgb, vec3(0.2)));
    }

    // Saturation & Contrast in linear space
    if (abs(pp.wbAndGrade.z - 1.0) > 0.002 || abs(pp.wbAndGrade.w - 1.0) > 0.002) {
        float luma = dot(hdr, vec3(0.2126, 0.7152, 0.0722));
        hdr = mix(vec3(luma), hdr, pp.wbAndGrade.z);
        hdr = max((hdr - vec3(0.18)) * pp.wbAndGrade.w + vec3(0.18), vec3(0.0));
    }

    // 7. Five Industry-Standard Tonemappers (output linear to VK_FORMAT_R8G8B8A8_SRGB attachment)
    int tmMode = int(pp.tonemapParams.x + 0.5);
    vec3 mapped = ApplyTonemap(hdr, tmMode, pp.tonemapParams.w);

    // 8. Cinematic Vignette & Temporal Film Grain
    if (pp.gammaAndVig.w > 0.001) {
        vec2 d = (inUV - vec2(0.5)) * 1.4142;
        float dist = length(d);
        float vig = 1.0 - smoothstep(1.0 - pp.gainAndVigSm.w, 1.05, dist) * pp.gammaAndVig.w;
        mapped *= clamp(vig, 0.0, 1.0);
    }
    if (pp.camAndGrain.w > 0.001) {
        float g = FilmGrainHash(gl_FragCoord.xy, pp.timeAndRes.x);
        mapped = clamp(mapped + vec3(g * pp.camAndGrain.w * 0.065), 0.0, 1.0);
    }

    // 9. [FIX-83] Colorblind Accessibility Filter (Machado 2009, 0 cost when Off)
    if (cbMode > 0) {
        mapped = ApplyMachadoColorblind(mapped, cbMode);
    }

    outColor = vec4(clamp(mapped, 0.0, 1.0), 1.0);
}
