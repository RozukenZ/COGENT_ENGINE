#version 450
#extension GL_EXT_nonuniform_qualifier : require

// [FIX-49 / FIX-109] Isolated 3D Model Preview Stage + Full Scene-Parity Live PiP Fragment Shader
// Mode 0 (Isolated Studio): 3-Point Studio Lit PBR / Clay / Lit + Anti-Aliased Studio Floor Grid
// Mode 1 (Scene-Parity PiP): Real Scene Lights, 3-Cascade CSM Soft Shadows, Procedural Sky Atmosphere,
//                            All 6 SceneShaderStyle Presets (Realistic/SuperReal/Toon/MatCap/Painterly/Retro),
//                            Distance Fog, ACES Filmic Tonemap + Exposure, and Infinite World Grid!
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;
layout(location = 3) in vec3 fragVertColor;

layout(location = 0) out vec4 outColor;

// Set 0, Binding 1: Live Scene-Parity PiP Lighting, Shadow, Sky & ShaderStyle UBO
layout(std140, set = 0, binding = 1) uniform PipSceneUBO {
    mat4 viewProj;
    mat4 invViewProj;
    mat4 cascadeViewProj[3];
    vec4 cascadeSplits;          // x,y,z = splits, w = base bias
    vec4 cascadeTexelSizes;      // x,y,z = world texel sizes, w = shadowsEnabled (0|1)
    vec4 sunDirAndIntensity;     // xyz = sun dir (toward surface), w = intensity
    vec4 sunColorAndAmbient;     // rgb = sun color, w = ambientStrength
    vec4 skyZenithAndFogDensity; // rgb = zenith, w = fogDensity
    vec4 skyHorizonAndFogStart;  // rgb = horizon, w = fogStart
    vec4 groundAndExposure;      // rgb = ground, w = exposure
    vec4 fogColorAndMode;        // rgb = fogColor, w = 0(Studio), 1(ScenePiP), 2(ScenePiP+Fog)
    vec4 styleModeAndCel;        // x=preset(0..5), y=celBands, z=celThreshold, w=celSmoothness
    vec4 styleShadowAndHair;     // rgb=shadowTint, w=clearCoat(1) or hairSpec
    vec4 styleRimAndFace;        // x=rimStrength, y=rimPower, z=sssWrap(1) or faceSmooth, w=packedRimRGB8
    vec4 styleOutlineAndGrade;   // x=outlineWidth, y=saturation, z=contrast, w=numLocalLights(0..8)
    vec4 localLightPosRadius[8]; // xyz=pos, w=range
    vec4 localLightColorInt[8];  // rgb=color, w=intensity
    vec4 localLightDirType[8];   // xyz=dir, w=type (1=Point, 2=Spot)
} pipUbo;

// Set 0, Binding 2: Real 3-Cascade CSM Hardware PCF Shadow Map Array
layout(set = 0, binding = 2) uniform sampler2DArrayShadow pipShadowMap;

// Set 1, Binding 0: Shared Bindless Material Texture Array (64 slots from AssetRegistry)
layout(set = 1, binding = 0) uniform sampler2D texSamplers[64];

layout(push_constant) uniform PreviewPC {
    mat4  mvp;         // 64B
    vec4  camPosShade; // 16B: xyz = camPos, w = shadeMode (0=Clay, 1=Lit, 2=Tex)
    vec4  baseColor;   // 16B
    vec4  matParams;   // 16B: x=metallic, y=roughness, z=alphaCutoff, w=skinSlot+1
    uvec4 texFlags;    // 16B: x=albedoTexIdx, y=alphaCutoutFlag, z=passKind(0=Mesh,1=Grid,2=Sky), w=zOff/modelIdx
} pc;

const float PI = 3.14159265359;

const vec2 kPoisson9[9] = vec2[](
    vec2( 0.000000,  0.000000),
    vec2(-0.613392,  0.617481),
    vec2( 0.751947,  0.453352),
    vec2(-0.791559, -0.597710),
    vec2( 0.562435, -0.669170),
    vec2( 0.078707,  0.869619),
    vec2(-0.924250,  0.036148),
    vec2( 0.892011, -0.145714),
    vec2(-0.181519, -0.894321)
);

float D_GGX(float NdotH, float rough) {
    float a  = rough * rough;
    float a2 = a * a;
    float d  = (NdotH * NdotH) * (a2 - 1.0) + 1.0;
    return a2 / max(PI * d * d, 1e-6);
}

float G_SchlickGGX(float NdotX, float rough) {
    float r = rough + 1.0;
    float k = (r * r) / 8.0;
    return NdotX / max(NdotX * (1.0 - k) + k, 1e-6);
}

vec3 FresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

vec3 EvalPBR(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float rough, vec3 F0) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float D = D_GGX(NdotH, rough);
    float G = G_SchlickGGX(NdotV, rough) * G_SchlickGGX(NdotL, rough);
    vec3  F = FresnelSchlick(HdotV, F0);

    vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 0.001);
    vec3 kD   = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + spec) * radiance * NdotL;
}

float SamplePipCSMShadow(vec3 worldPos, vec3 N, vec3 L, float camDist) {
    if (pipUbo.cascadeTexelSizes.w < 0.5) return 1.0;

    int cascadeIdx = 0;
    if (camDist > pipUbo.cascadeSplits.y) cascadeIdx = 2;
    else if (camDist > pipUbo.cascadeSplits.x) cascadeIdx = 1;

    float worldTexel = (cascadeIdx == 0) ? pipUbo.cascadeTexelSizes.x
                     : ((cascadeIdx == 1) ? pipUbo.cascadeTexelSizes.y : pipUbo.cascadeTexelSizes.z);
    worldTexel = max(worldTexel, 0.005);
    float NdotL = max(dot(N, L), 0.0);
    float normalOffset = worldTexel * (1.35 + 1.15 * (1.0 - NdotL));

    vec4 lightClip = pipUbo.cascadeViewProj[cascadeIdx] * vec4(worldPos + N * normalOffset, 1.0);
    if (abs(lightClip.w) < 1e-5) return 1.0;
    vec3 proj = lightClip.xyz / lightClip.w;
    vec2 uv = proj.xy * 0.5 + 0.5;
    float curDepth = proj.z;

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || curDepth < 0.0 || curDepth > 1.0) {
        return 1.0;
    }

    float bias = max(pipUbo.cascadeSplits.w * (1.0 - NdotL), 0.0003);
    vec2 invMapDim = 1.0 / max(vec2(textureSize(pipShadowMap, 0).xy), vec2(1.0));
    vec2 radius = invMapDim * clamp(0.025 / worldTexel, 1.1, 2.4);

    float shadow = 0.0;
    for (int i = 0; i < 9; ++i) {
        vec2 suv = clamp(uv + kPoisson9[i] * radius, vec2(0.0005), vec2(0.9995));
        shadow += texture(pipShadowMap, vec4(suv, float(cascadeIdx), curDepth - bias));
    }
    return shadow * (1.0 / 9.0);
}

vec3 ACESFilmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

float Bayer4x4(ivec2 p) {
    const float b[16] = float[16](
         0.0,  8.0,  2.0, 10.0,
        12.0,  4.0, 14.0,  6.0,
         3.0, 11.0,  1.0,  9.0,
        15.0,  7.0, 13.0,  5.0
    );
    return (b[(p.y & 3) * 4 + (p.x & 3)] + 0.5) / 16.0;
}

void main() {
    bool sceneMode = (pipUbo.fogColorAndMode.w > 0.5);

    // 0. FULL-SCREEN PROCEDURAL SKY ATMOSPHERE PASS (matches lighting.frag sky!)
    if (pc.texFlags.z == 2u) {
        vec2 ndc = fragTexCoord * 2.0 - 1.0;
        vec4 worldFar = pipUbo.invViewProj * vec4(ndc, 1.0, 1.0);
        vec3 rayDir = normalize(worldFar.xyz / max(abs(worldFar.w), 1e-5) * sign(worldFar.w) - pc.camPosShade.xyz);

        float up = clamp(rayDir.z, -1.0, 1.0);
        vec3 zenithCol  = pipUbo.skyZenithAndFogDensity.rgb;
        vec3 horizonCol = pipUbo.skyHorizonAndFogStart.rgb;
        vec3 groundCol  = pipUbo.groundAndExposure.rgb;
        vec3 skyCol = (up >= 0.0)
            ? mix(horizonCol, zenithCol, pow(up, 0.55))
            : mix(horizonCol * 0.45, groundCol, clamp(-up * 4.0, 0.0, 1.0));

        vec3 sunDir = normalize(-pipUbo.sunDirAndIntensity.xyz);
        float sunDot = max(dot(rayDir, sunDir), 0.0);
        skyCol += pipUbo.sunColorAndAmbient.rgb * (pow(sunDot, 32.0) * 0.25 + pow(sunDot, 512.0) * 1.8) * max(pipUbo.sunDirAndIntensity.w, 0.0);

        float expVal = max(pipUbo.groundAndExposure.w, 0.1);
        vec3 ldr = pow(ACESFilmic(skyCol * expVal), vec3(1.0 / 2.2));
        outColor = vec4(ldr, 1.0);
        return;
    }

    // 1. PROCEDURAL ANTI-ALIASED FLOOR GRID PASS
    if (pc.texFlags.z == 1u) {
        vec2 p = fragWorldPos.xy;
        float dist = sceneMode ? length(p - pc.camPosShade.xy) : length(p);
        float fade = sceneMode ? smoothstep(42.0, 6.0, dist) : smoothstep(8.5, 1.8, dist);
        if (fade <= 0.002) discard;

        vec2 gMinor = abs(fract(p * 4.0 - 0.5) - 0.5) / max(fwidth(p * 4.0), vec2(1e-4));
        float minorLine = 1.0 - min(min(gMinor.x, gMinor.y), 1.0);

        vec2 gMajor = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float majorLine = 1.0 - min(min(gMajor.x, gMajor.y), 1.0);

        vec2 fw = max(fwidth(p), vec2(1e-4));
        float axisX = 1.0 - clamp(abs(p.y) / (fw.y * 1.4), 0.0, 1.0);
        float axisY = 1.0 - clamp(abs(p.x) / (fw.x * 1.4), 0.0, 1.0);

        vec3 col = vec3(0.11, 0.125, 0.155);
        col = mix(col, vec3(0.24, 0.27, 0.33), minorLine * 0.45);
        col = mix(col, vec3(0.38, 0.42, 0.50), majorLine * 0.80);
        col = mix(col, vec3(0.85, 0.28, 0.28), axisX * 0.85);
        col = mix(col, vec3(0.28, 0.78, 0.42), axisY * 0.85);

        float alpha = max(max(minorLine * 0.32, majorLine * 0.68), max(axisX, axisY) * 0.85) * fade;
        if (!sceneMode) {
            float plinth = smoothstep(2.2, 0.2, dist) * 0.18;
            alpha = max(alpha, plinth);
        }
        outColor = vec4(col, clamp(alpha, 0.0, 0.90));
        return;
    }

    // 2. COMMON SURFACE DATA
    vec3 N = normalize(fragNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 toCam = pc.camPosShade.xyz - fragWorldPos;
    float camDist = length(toCam);
    vec3 V = (camDist > 1e-5) ? (toCam / camDist) : vec3(0.0, -1.0, 0.0);

    uint texIdx = min(pc.texFlags.x, 63u);
    vec4 texSample = texture(texSamplers[nonuniformEXT(texIdx)], fragTexCoord);

    if (pc.texFlags.y != 0u && texIdx > 0u) {
        if (texSample.a < pc.matParams.z) discard;
    }

    int shadeMode = int(pc.camPosShade.w + 0.5); // 0=Clay, 1=Lit, 2=Tex

    if (shadeMode == 0) {
        float ndv = clamp(dot(N, V), 0.0, 1.0);
        float up  = N.z * 0.5 + 0.5;
        float clay = mix(0.22, 0.64, up * 0.55 + ndv * 0.45);
        outColor = vec4(vec3(clay * 0.96, clay * 0.97, clay * 1.00), 1.0);
        return;
    }

    vec3 albedo = vec3(0.56);
    float metallic = 0.04;
    float rough    = 0.52;
    if (shadeMode >= 2) {
        vec3 tintLin = pow(max(pc.baseColor.rgb * fragVertColor, vec3(0.0)), vec3(2.2));
        albedo   = clamp(tintLin * texSample.rgb, vec3(0.0), vec3(1.0));
        metallic = clamp(pc.matParams.x, 0.0, 1.0);
        rough    = clamp(pc.matParams.y, 0.06, 1.0);
    }
    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // 3A. ISOLATED 3D STUDIO MODE (3-Point Studio Rig — Fix-49 / Fix-105 / Fix-106 preserved!)
    if (!sceneMode) {
        vec3 L_key  = normalize(vec3( 0.62, -0.74, 0.80));
        vec3 L_fill = normalize(vec3(-0.82, -0.35, 0.42));
        vec3 L_rim  = normalize(vec3(-0.18,  0.92, 0.52));

        vec3 Lo = vec3(0.0);
        Lo += EvalPBR(N, V, L_key,  vec3(1.00, 0.96, 0.90) * 2.35, albedo, metallic, rough, F0);
        Lo += EvalPBR(N, V, L_fill, vec3(0.68, 0.80, 1.00) * 0.95, albedo, metallic, rough, F0);
        Lo += EvalPBR(N, V, L_rim,  vec3(1.00, 0.92, 0.78) * 1.25, albedo, metallic, rough, F0);

        vec3 hemi = mix(vec3(0.11, 0.12, 0.15), vec3(0.32, 0.35, 0.40), N.z * 0.5 + 0.5);
        vec3 ambient = hemi * albedo * (1.0 - metallic * 0.55);

        float fresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
        vec3 rimGlow  = vec3(0.28, 0.26, 0.22) * fresnel * (1.0 - rough * 0.45);

        vec3 hdr = ambient + Lo + rimGlow;
        vec3 ldr = pow(ACESFilmic(hdr), vec3(1.0 / 2.2));
        outColor = vec4(ldr, 1.0);
        return;
    }

    // 3B. [FIX-109] FULL SCENE-PARITY LIVE PIP MODE (Real Lights + Shadows + Sky IBL + Active Shader Style!)
    vec3 L_sun = normalize(-pipUbo.sunDirAndIntensity.xyz);
    float sunInt = max(pipUbo.sunDirAndIntensity.w, 0.0);
    vec3 sunRad = pipUbo.sunColorAndAmbient.rgb * sunInt;
    float sunShadow = (sunInt > 0.001) ? SamplePipCSMShadow(fragWorldPos, N, L_sun, camDist) : 1.0;

    vec3 Lo = EvalPBR(N, V, L_sun, sunRad, albedo, metallic, rough, F0) * sunShadow;

    // Evaluate up to 8 live scene Point / Spot Lights
    int numLocals = clamp(int(pipUbo.styleOutlineAndGrade.w + 0.5), 0, 8);
    for (int i = 0; i < numLocals; ++i) {
        vec3 lPos = pipUbo.localLightPosRadius[i].xyz;
        float lRange = max(pipUbo.localLightPosRadius[i].w, 0.1);
        vec3 toL = lPos - fragWorldPos;
        float d = length(toL);
        if (d >= lRange) continue;
        vec3 L = toL / max(d, 1e-4);
        float atten = clamp(1.0 - (d * d) / (lRange * lRange), 0.0, 1.0);
        atten = (atten * atten) / (1.0 + 0.25 * d * d);

        int lType = int(pipUbo.localLightDirType[i].w + 0.5);
        if (lType == 2) {
            // Spot cone attenuation
            vec3 spotDir = normalize(pipUbo.localLightDirType[i].xyz);
            float cosAng = dot(-L, spotDir);
            atten *= smoothstep(0.68, 0.90, cosAng);
        }
        vec3 lRad = pipUbo.localLightColorInt[i].rgb * pipUbo.localLightColorInt[i].w * atten;
        Lo += EvalPBR(N, V, L, lRad, albedo, metallic, rough, F0);
    }

    // Hemisphere Sky/Ground Ambient + Environment Reflection matching lighting.frag
    float ambScale = max(pipUbo.sunColorAndAmbient.w, 0.0);
    float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 skyFill = mix(pipUbo.groundAndExposure.rgb, pipUbo.skyHorizonAndFogStart.rgb * 0.85, hemi) * ambScale;
    vec3 kS_amb = FresnelSchlick(max(dot(N, V), 0.0), F0);
    vec3 kD_amb = (1.0 - kS_amb) * (1.0 - metallic);
    vec3 ambientDiff = kD_amb * skyFill * albedo;

    vec3 R = reflect(-V, N);
    float reflHemi = clamp(R.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 envRefl = mix(pipUbo.groundAndExposure.rgb * 1.2,
                       pipUbo.skyHorizonAndFogStart.rgb * 1.35 + pipUbo.skyZenithAndFogDensity.rgb * 0.6,
                       pow(reflHemi, 0.7)) * ambScale;
    float envSun = pow(max(dot(R, L_sun), 0.0), mix(64.0, 4.0, rough));
    envRefl += pipUbo.sunColorAndAmbient.rgb * envSun * (1.0 - rough) * 0.45 * clamp(sunInt * 0.4, 0.0, 2.0);
    vec3 ambientSpec = kS_amb * envRefl * (1.0 - rough * 0.72);

    vec3 color = ambientDiff + ambientSpec + Lo;

    // Apply Active Global SceneShaderStyle Preset (0..5) — exact parity with Main Viewport!
    int   shaderPreset = int(pipUbo.styleModeAndCel.x + 0.5);
    float celBands     = clamp(pipUbo.styleModeAndCel.y, 2.0, 6.0);
    float celThresh    = pipUbo.styleModeAndCel.z;
    float celSmooth    = clamp(pipUbo.styleModeAndCel.w, 0.005, 0.45);
    vec3  shadowTint   = pipUbo.styleShadowAndHair.rgb;
    float rimStrength  = max(pipUbo.styleRimAndFace.x, 0.0);
    float rimPower     = clamp(pipUbo.styleRimAndFace.y, 0.8, 12.0);
    vec3  rimColor     = unpackUnorm4x8(floatBitsToUint(pipUbo.styleRimAndFace.w)).rgb;
    float sat          = clamp(pipUbo.styleOutlineAndGrade.y, 0.0, 2.5);
    float contr        = clamp(pipUbo.styleOutlineAndGrade.z, 0.4, 2.0);
    float NdotV        = clamp(dot(N, V), 0.0, 1.0);
    float NdotL        = max(dot(N, L_sun), 0.0);

    if (shaderPreset == 1) {
        // Super Realistic: Disney Clear Coat + Dielectric SSS Wrap
        float ccStr   = clamp(pipUbo.styleShadowAndHair.w, 0.0, 1.5);
        float sssWrap = clamp(pipUbo.styleRimAndFace.z, 0.0, 1.0);
        vec3 H = normalize(V + L_sun);
        float ccD = D_GGX(max(dot(N, H), 0.0), 0.06);
        float ccG = G_SchlickGGX(max(NdotV, 0.001), 0.06) * G_SchlickGGX(max(NdotL, 0.001), 0.06);
        vec3  ccF = FresnelSchlick(max(dot(H, V), 0.0), vec3(0.04));
        vec3  ccSpec = (ccD * ccG * ccF) / max(4.0 * NdotV * NdotL, 0.001);
        vec3  ccEnv = FresnelSchlick(NdotV, vec3(0.04)) * envRefl * ccStr * 0.48;
        float wrapL = clamp((dot(N, L_sun) + 0.45 * sssWrap) / (1.0 + 0.45 * sssWrap), 0.0, 1.0);
        vec3  sssTerm = albedo * vec3(1.0, 0.42, 0.28) * max(wrapL - NdotL, 0.0) * sunRad * sunShadow * sssWrap * (1.0 - metallic) * 0.55;
        color = color * (1.0 - clamp(0.25 * ccStr * ccF.r, 0.0, 0.35)) + ccSpec * sunRad * NdotL * sunShadow * ccStr + ccEnv + sssTerm;
    } else if (shaderPreset == 2 || shaderPreset == 4) {
        // Animation / Toon Cel Ramp & Painterly
        float litVal = clamp((dot(N, L_sun) * 0.5 + 0.5) * mix(0.35, 1.0, sunShadow) - celThresh, 0.0, 1.0);
        float stepIdx = floor(litVal * celBands);
        float fracBand = fract(litVal * celBands);
        float stepped = (stepIdx + smoothstep(0.5 - celSmooth, 0.5 + celSmooth, fracBand)) / celBands;
        vec3 toonCol = mix(albedo * shadowTint * 0.65, albedo * (0.95 + sunRad * 0.35), stepped);
        vec3 rim = rimColor * pow(1.0 - NdotV, rimPower) * rimStrength * mix(0.25, 1.0, stepped);
        color = toonCol + rim + Lo * 0.18;
    } else if (shaderPreset == 3) {
        // Studio Clay / MatCap
        float mc = clamp(NdotV * 0.65 + (N.z * 0.5 + 0.5) * 0.35, 0.0, 1.0);
        color = mix(shadowTint * 0.45, vec3(0.88, 0.90, 0.94), mc) * mix(0.65, 1.0, sunShadow);
    } else if (shaderPreset == 5) {
        // Retro / Low-Bit Ordered Bayer Dither
        float d = (Bayer4x4(ivec2(gl_FragCoord.xy)) - 0.5) / 6.0;
        color = floor(clamp(color + vec3(d), 0.0, 2.0) * 6.0 + 0.5) / 6.0;
    }

    // Distance Fog (mode >= 1.5)
    if (pipUbo.fogColorAndMode.w > 1.5) {
        float fogStart = max(pipUbo.skyHorizonAndFogStart.w, 0.0);
        float fogDens  = max(pipUbo.skyZenithAndFogDensity.w, 0.0);
        float fDist    = max(camDist - fogStart, 0.0);
        float fogFac   = 1.0 - exp(-fDist * fogDens);
        color = mix(color, pipUbo.fogColorAndMode.rgb, clamp(fogFac, 0.0, 0.95));
    }

    // Exposure + ACES Filmic Tonemap + Color Grading (Saturation & Contrast)
    float expVal = max(pipUbo.groundAndExposure.w, 0.1);
    vec3 mapped = ACESFilmic(color * expVal);
    float luma = dot(mapped, vec3(0.2126, 0.7152, 0.0722));
    mapped = mix(vec3(luma), mapped, sat);
    mapped = clamp((mapped - 0.5) * contr + 0.5, 0.0, 1.0);

    vec3 ldr = pow(mapped, vec3(1.0 / 2.2));
    outColor = vec4(ldr, 1.0);
}
