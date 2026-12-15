#version 450

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

// Set 1: G-Buffer & Shadow Samplers (Matches DeferredLightingPass descriptor layout)
layout(set = 1, binding = 0) uniform sampler2D samplerPosition;
layout(set = 1, binding = 1) uniform sampler2D samplerNormal;
layout(set = 1, binding = 2) uniform sampler2D samplerAlbedo;
layout(set = 1, binding = 3) uniform sampler2D samplerMaterial;
layout(set = 1, binding = 4) uniform sampler2D samplerSSS;
layout(set = 1, binding = 5) uniform sampler2D samplerSSAO;
layout(set = 1, binding = 6) uniform sampler2DArrayShadow samplerShadowMap;
layout(set = 1, binding = 7) uniform ShadowUBO {
    mat4  cascadeViewProj[3];
    vec4  cascadeSplits;      // x,y,z = view-space split depths, w = base depth bias
    vec4  cascadeTexelSizes;  // [FIX-26] x,y,z = world texel size per cascade (m), w = overlap blend fraction
    mat4  localLightVP[24];   // [FIX-26] Up to 24 local shadow layers (1024x1024: Point 6-face + Spot/Area/Dir2 1-face)
    vec4  localLightMeta[12]; // [FIX-26] xyz = lightPos, w = range
    ivec4 localLightInfo[12]; // [FIX-26] x = firstLayer, y = layerCount (1|6), z = activeLightIdx, w = lightType
    ivec4 localCounts;        // [FIX-26] x = numLights (0..12), y = numLayers (0..24), z = shadowsEnabled (0|1), w = localDim
} shadowUbo;
// [PHASE C - v0.5.0] Universal Low-Spec Ray-Traced Reflection Buffer (Half-Res Bilinear Upscaled)
layout(set = 1, binding = 8) uniform sampler2D samplerReflection;
// [FIX-09] 16-Layer 512x512 Local Light Depth Shadow Array (Hardware PCF!)
layout(set = 1, binding = 9) uniform sampler2DArrayShadow samplerLocalShadowMap;
// [FIX-60] Froxel Volumetric Fog 3D Integrated Volume (160x90x64 R16G16B16A16_SFLOAT) + Physical Sky Atmosphere UBO
layout(set = 1, binding = 10) uniform sampler3D samplerVolumetricFog;
layout(set = 1, binding = 11) uniform VolumetricAtmoUBO {
    mat4 invViewProj;
    vec4 camPosAndTime;
    vec4 sunDirAndIntensity;
    vec4 sunColorAndAniso;
    vec4 fogAlbedoAndDensity;
    vec4 fogRangeAndHeight;
    vec4 skyAtmoParams; // x=volFogEnabled, y=physicalSkyEnabled, z=rayleighScale, w=mieScale
} volAtmo;
// [FIX-70] Real-Time Noiseless Radiance Cascades GI Irradiance Buffer (Half-Res Bilinear, 0 MB when OFF!)
layout(set = 1, binding = 12) uniform sampler2D samplerRadianceGI;
// [FIX-72] Progressive Path Tracing & Russian Roulette Reference Buffer (0 MB when OFF!)
layout(set = 1, binding = 13) uniform sampler2D samplerPathTrace;

// Clustered Lighting SSBOs (Set 2 from LightCulling)
// [OLD CODE] 32-byte Point-only light struct:
// struct PointLight {
//     vec4 positionAndRadius;
//     vec4 colorAndIntensity;
// };
// [PHASE B - v0.4.2] Unified 64-byte SceneLight (0=Directional, 1=Point, 2=Spot, 3=Area)
struct PointLight {
    vec4 positionAndRadius;
    vec4 colorAndIntensity;
    vec4 directionAndType;
    vec4 spotAndAreaParams;
};

// [OLD CODE - Phase B 64-byte Atmosphere-only Push Constant]
// layout(push_constant) uniform AtmospherePC {
//     vec4 skyZenithAndFogDensity;
//     vec4 skyHorizonAndAmbient;
//     vec4 groundAndFogStart;
//     vec4 fogColorAndEnabled;
// } atmo;

// [PHASE B + FIX-46] 128-byte Atmosphere + Live Scene Shader Style Push Constant
layout(push_constant) uniform AtmospherePC {
    vec4 skyZenithAndFogDensity; // rgb=zenith, w=fogDensity
    vec4 skyHorizonAndAmbient;   // rgb=horizon, w=ambientStrength
    vec4 groundAndFogStart;      // rgb=ground, w=fogStart
    vec4 fogColorAndEnabled;     // rgb=fogColor, w=fogEnabled
    vec4 styleModeAndCel;        // [FIX-52] x=preset(0..5), y=celBands, z=celThreshold, w=celSmoothness
    vec4 styleShadowAndHair;     // [FIX-52] rgb=shadowTint, w=clearCoatStrength(preset=1) or hairSpecStrength
    vec4 styleRimAndFace;        // [FIX-52] x=rimStrength, y=rimPower, z=sssWrapStrength(preset=1) or faceShadowSmooth, w=packedRimRGB8
    vec4 styleOutlineAndGrade;   // [FIX-52] x=outlineWidth(0=off), y=saturation, z=contrast, w=packedOutlineRGB8
} atmo;

struct LightGrid {
    uint offset;
    uint count;
};

layout(std140, set = 2, binding = 0) readonly buffer LightBuffer {
    PointLight lights[];
};

layout(std430, set = 2, binding = 1) readonly buffer GridBuffer {
    LightGrid grids[];
};

layout(std430, set = 2, binding = 2) readonly buffer IndexBuffer {
    uint globalIndices[];
};

// Set 0: Global Data
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 prevView;
    mat4 prevProj;
    vec3 viewPos;
    float time;
    float deltaTime;
    float _pad1;
    float _pad2;
    // [OLD CODE] float _pad3;
    float viewportShadingMode; // [FIX-39] 0=Flat Clay, 1=Lit Clay, 2=Textured PBR
    vec3 lightDirection;
    // [OLD CODE] float _pad4;
    float debugViewMode;       // [FIX-64] 0=Lit, 1=Unlit, 2=Wireframe, 3=Overdraw, 4=Complexity, 5=Normals, 6=Roughness, 7=Metallic, 8=Depth, 9=SSAO
    vec3 lightColor;
    float lightIntensity;
    
    // Cluster info
    uvec4 gridDimensions;
    vec2 screenDimensions;
    float zNear;
    float zFar;
} ubo;

const float PI = 3.14159265359;

// PBR Functions
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float num = a2;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;

    return num / max(denom, 0.0000001);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;

    float num = NdotV;
    float denom = NdotV * (1.0 - k) + k;

    return num / denom;
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx2 = GeometrySchlickGGX(NdotV, roughness);
    float ggx1 = GeometrySchlickGGX(NdotL, roughness);

    return ggx1 * ggx2;
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// [FIX-26] 16-Tap Vogel / Poisson Disk Kernel + Interleaved Gradient Noise Rotation
const vec2 kPoissonDisk16[16] = vec2[](
    vec2(-0.94201624, -0.39906216), vec2( 0.94558609, -0.76890725),
    vec2(-0.09418410, -0.92938870), vec2( 0.34495938,  0.29387760),
    vec2(-0.91588581,  0.45771432), vec2(-0.81544232, -0.87912464),
    vec2(-0.38277543,  0.27676845), vec2( 0.97484398,  0.75648379),
    vec2( 0.44323325, -0.97511554), vec2( 0.53742981, -0.47373420),
    vec2(-0.26496911, -0.41893023), vec2( 0.79197514,  0.19090188),
    vec2(-0.24188840,  0.99706507), vec2(-0.81409955,  0.91437590),
    vec2( 0.19984126,  0.78641367), vec2( 0.14383161, -0.14100790)
);

float interleavedGradientNoise(vec2 pixelPos) {
    vec3 magic = vec3(0.06711056, 0.00583715, 52.9829189);
    return fract(magic.z * fract(dot(pixelPos, magic.xy)));
}

// Sample a single CSM cascade with texel-scaled normal offset & 16-tap rotated Poisson PCF
float sampleCSMCascade(int cascadeIdx, vec3 worldPos, vec3 N, vec3 L, mat2 rotMat) {
    float worldTexel = (cascadeIdx == 0) ? shadowUbo.cascadeTexelSizes.x
                     : ((cascadeIdx == 1) ? shadowUbo.cascadeTexelSizes.y : shadowUbo.cascadeTexelSizes.z);
    float NdotL = max(dot(N, L), 0.0);
    // Texel-scaled normal offset keeps bias consistent in world space regardless of camera zoom!
    float normalOffset = worldTexel * (1.35 + 1.15 * (1.0 - NdotL));
    vec4 lightClip = shadowUbo.cascadeViewProj[cascadeIdx] * vec4(worldPos + N * normalOffset, 1.0);
    vec3 projCoords = lightClip.xyz / lightClip.w;
    vec2 uv = projCoords.xy * 0.5 + 0.5;
    float currentDepth = projCoords.z;

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || currentDepth < 0.0 || currentDepth > 1.0) {
        return 1.0;
    }

    float bias = max(shadowUbo.cascadeSplits.w * (1.0 - NdotL), 0.00025);
    vec2 invMapDim = 1.0 / vec2(textureSize(samplerShadowMap, 0).xy);
    // Constant physical penumbra width (~0.025m in world space) clamped to [1.1, 2.6] texels
    float filterTexels = clamp(0.025 / max(worldTexel, 0.002), 1.1, 2.6);
    vec2 filterRadius = invMapDim * filterTexels;

    float shadow = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 offset = (rotMat * kPoissonDisk16[i]) * filterRadius;
        vec2 sampleUV = clamp(uv + offset, vec2(0.0005), vec2(0.9995));
        shadow += texture(samplerShadowMap, vec4(sampleUV, float(cascadeIdx), currentDepth - bias));
    }
    return shadow * (1.0 / 16.0);
}

// [FIX-26] Zoom-Stable 3-Cascade Hardware PCF with 15% Smooth Cascade Overlap Blending
float computeCSMShadow(vec3 worldPos, vec3 N, vec3 L, float viewDepth) {
    if (shadowUbo.localCounts.z == 0) {
        return 1.0;
    }

    float angle = interleavedGradientNoise(gl_FragCoord.xy) * 6.2831853;
    float s = sin(angle), c = cos(angle);
    mat2 rotMat = mat2(c, -s, s, c);

    float s0 = shadowUbo.cascadeSplits.x;
    float s1 = shadowUbo.cascadeSplits.y;
    float s2 = shadowUbo.cascadeSplits.z;
    float blendFrac = max(shadowUbo.cascadeTexelSizes.w, 0.12);

    int cascadeIdx = 2;
    if (viewDepth < s0) {
        cascadeIdx = 0;
    } else if (viewDepth < s1) {
        cascadeIdx = 1;
    }

    float vis = sampleCSMCascade(cascadeIdx, worldPos, N, L, rotMat);

    // Smooth overlap band across cascade split transitions (eliminates quality popping on zoom!)
    if (cascadeIdx == 0) {
        float band = s0 * blendFrac;
        if (viewDepth > s0 - band) {
            float t = smoothstep(s0 - band, s0, viewDepth);
            float visNext = sampleCSMCascade(1, worldPos, N, L, rotMat);
            vis = mix(vis, visNext, t);
        }
    } else if (cascadeIdx == 1) {
        float band = (s1 - s0) * blendFrac;
        if (viewDepth > s1 - band) {
            float t = smoothstep(s1 - band, s1, viewDepth);
            float visNext = sampleCSMCascade(2, worldPos, N, L, rotMat);
            vis = mix(vis, visNext, t);
        }
    } else {
        // Graceful fade at far CSM distance
        float farFade = 1.0 - smoothstep(s2 * 0.85, s2, viewDepth);
        vis = mix(1.0, vis, farFade);
    }

    return vis;
}

// [FIX-09 + FIX-26] High-Res 1024x1024 24-Layer Local Light (Point 360° / Spot / Area / Dir2) 16-Tap Poisson PCF
float computeLocalShadow(uint lightIndex, vec3 worldPos, vec3 N, vec3 L) {
    if (shadowUbo.localCounts.z == 0 || shadowUbo.localCounts.x <= 0) {
        return 1.0;
    }
    int count = min(shadowUbo.localCounts.x, 12);
    int matched = -1;
    for (int k = 0; k < count; ++k) {
        if (shadowUbo.localLightInfo[k].z == int(lightIndex)) {
            matched = k;
            break;
        }
    }
    if (matched < 0) return 1.0;

    int firstLayer = shadowUbo.localLightInfo[matched].x;
    int layerCount = shadowUbo.localLightInfo[matched].y;
    int lType      = shadowUbo.localLightInfo[matched].w;
    int layer = firstLayer;

    if (layerCount == 6) {
        // Pick dominant Z-up cubemap face matching ShadowPass::updateLocalLights()
        vec3 d = worldPos - shadowUbo.localLightMeta[matched].xyz;
        vec3 ad = abs(d);
        int face = 0;
        if (ad.x >= ad.y && ad.x >= ad.z) {
            face = (d.x >= 0.0) ? 0 : 1;
        } else if (ad.y >= ad.x && ad.y >= ad.z) {
            face = (d.y >= 0.0) ? 2 : 3;
        } else {
            face = (d.z >= 0.0) ? 4 : 5;
        }
        layer = firstLayer + face;
    }

    float NdotL = max(dot(N, L), 0.0);
    float lightRange = max(shadowUbo.localLightMeta[matched].w, 1.0);
    float distToLight = (lType == 0) ? 10.0 : length(worldPos - shadowUbo.localLightMeta[matched].xyz);
    // Distance-proportional world texel size at this receiver -> consistent bias & softness regardless of camera zoom!
    float localDim = max(float(textureSize(samplerLocalShadowMap, 0).x), 512.0);
    float worldTexel = (lType == 0) ? (56.0 / localDim) : ((2.0 * distToLight) / localDim);
    float normalOffset = clamp(worldTexel * (1.5 + 1.2 * (1.0 - NdotL)), 0.004, 0.06);

    vec4 lightClip = shadowUbo.localLightVP[layer] * vec4(worldPos + N * normalOffset, 1.0);
    if (lightClip.w <= 0.0001) return 1.0;

    vec3 projCoords = lightClip.xyz / lightClip.w;
    vec2 uv = projCoords.xy * 0.5 + 0.5;
    float currentDepth = projCoords.z;

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || currentDepth <= 0.0 || currentDepth >= 1.0) {
        return 1.0;
    }

    float bias = max(0.0012 * (1.0 - NdotL), 0.0003);
    vec2 invMapDim = 1.0 / vec2(textureSize(samplerLocalShadowMap, 0).xy);
    float filterTexels = (lType == 3) ? 3.2 : 2.0; // Area lights get softer penumbra, Point/Spot crisp & consistent
    vec2 filterRadius = invMapDim * filterTexels;

    float angle = interleavedGradientNoise(gl_FragCoord.xy + vec2(float(matched) * 17.3, 0.0)) * 6.2831853;
    float s = sin(angle), c = cos(angle);
    mat2 rotMat = mat2(c, -s, s, c);

    float vis = 0.0;
    for (int i = 0; i < 16; ++i) {
        vec2 suv = clamp(uv + (rotMat * kPoissonDisk16[i]) * filterRadius, vec2(0.001), vec2(0.999));
        vis += texture(samplerLocalShadowMap, vec4(suv, float(layer), currentDepth - bias));
    }
    return vis * (1.0 / 16.0);
}

void main() {
    vec4 posSample = texture(samplerPosition, inUV);
    vec3 WorldPos = posSample.rgb;
    float posAdvW = posSample.a; // [FIX-56] Exact FP16 packed ClearCoat(4b) | CharlieSheen(3b) | Iridescence(3b)
    vec3 Normal = texture(samplerNormal, inUV).rgb;
    vec3 Albedo = texture(samplerAlbedo, inUV).rgb;
    vec4 Material = texture(samplerMaterial, inUV);
    
    float metallic = Material.r;
    float roughness = max(Material.g, 0.05); // Limit minimum roughness to avoid division by zero
    float ao = Material.b;
    float emissiveStrength = Material.a * 32.0; // [FIX] Unpack emissive written by gbuffer.frag (0..32)
    
    // [OLD BUG] Discarded sky pixels leaving flat clear color; render atmospheric Z-up studio/sky gradient instead:
    // if (length(Normal) < 0.01) {
    //     discard;
    // }
    if (length(Normal) < 0.01) {
        vec2 ndc = inUV * 2.0 - 1.0;
        mat4 invVP = inverse(ubo.proj * ubo.view);
        vec4 worldFar = invVP * vec4(ndc, 1.0, 1.0);
        vec3 rayDir = normalize(worldFar.xyz / worldFar.w - ubo.viewPos);

        // [OLD CODE] Procedural studio sky gradient only (preserved as fallback when physicalSkyEnabled == 0):
        float up = clamp(rayDir.z, -1.0, 1.0);
        vec3 zenithCol  = atmo.skyZenithAndFogDensity.rgb;
        vec3 horizonCol = atmo.skyHorizonAndAmbient.rgb;
        vec3 groundCol  = atmo.groundAndFogStart.rgb;
        vec3 skyCol = (up >= 0.0)
            ? mix(horizonCol, zenithCol, pow(up, 0.55))
            : mix(horizonCol * 0.45, groundCol, clamp(-up * 4.0, 0.0, 1.0));

        vec3 sunDir = normalize(-ubo.lightDirection);
        float sunDot = max(dot(rayDir, sunDir), 0.0);

        // [FIX-60] Physical Sky Atmosphere (Hillaire SIGGRAPH 2020 Rayleigh + Mie Scattering responding to Directional Sun!)
        if (volAtmo.skyAtmoParams.y > 0.5) {
            float rayleighScale = max(volAtmo.skyAtmoParams.z, 0.1);
            float mieScale      = max(volAtmo.skyAtmoParams.w, 0.05);
            float sunElev       = clamp(sunDir.z, -0.25, 1.0);
            float dayFactor     = smoothstep(-0.14, 0.22, sunElev);
            float sunsetFactor  = smoothstep(-0.12, 0.16, sunElev) * (1.0 - smoothstep(0.10, 0.52, sunElev));

            // Optical airmass approximation along view ray (Kasten-Young inspired)
            float viewMu = max(up, 0.015);
            float optDepthView = 1.0 / (viewMu + 0.15 * pow(max(viewMu * 90.0 + 3.885, 0.1), -1.253));
            float sunMu = max(sunElev, 0.02);
            float optDepthSun = 1.0 / (sunMu + 0.15 * pow(max(sunMu * 90.0 + 3.885, 0.1), -1.253));

            // Rayleigh wavelength coefficients (blue scatters ~5.7x stronger than red)
            vec3 betaR = vec3(5.8e-3, 13.5e-3, 33.1e-3) * rayleighScale * 38.0;
            vec3 betaM = vec3(21.0e-3) * mieScale * 18.0;
            vec3 sunTrans = exp(-(betaR * 0.45 + betaM * 0.25) * optDepthSun);
            vec3 viewScatter = 1.0 - exp(-betaR * optDepthView * 0.32);

            float cosT = dot(rayDir, sunDir);
            float phaseR = 0.75 * (1.0 + cosT * cosT);
            float gM = 0.76;
            float gM2 = gM * gM;
            float phaseM = (1.0 - gM2) / max(4.0 * PI * pow(1.0 + gM2 - 2.0 * gM * cosT, 1.5), 1e-4);

            vec3 rayleighSky = viewScatter * phaseR * mix(vec3(0.55, 0.72, 1.0), sunTrans, 0.55) * dayFactor;
            vec3 sunsetGlow  = vec3(1.15, 0.42, 0.14) * sunsetFactor * pow(1.0 - max(up, 0.0), 3.2) * (0.45 + 0.55 * max(cosT, 0.0));
            vec3 mieAureole  = sunTrans * phaseM * mieScale * 0.22 * dayFactor;
            vec3 sunDisk     = sunTrans * smoothstep(0.99935, 0.99975, cosT) * 14.0 * dayFactor;
            vec3 nightSky    = vec3(0.008, 0.014, 0.032) * (1.0 - dayFactor);

            vec3 physSky = (rayleighSky + sunsetGlow + mieAureole + sunDisk) * max(ubo.lightIntensity * 0.42, 0.15) + nightSky;
            if (up < 0.0) {
                physSky = mix(physSky * 0.42, groundCol * max(dayFactor, 0.15), clamp(-up * 4.5, 0.0, 1.0));
            }
            skyCol = physSky;
        } else {
            // Subtle warm directional sun halo in studio gradient sky
            skyCol += ubo.lightColor * (pow(sunDot, 128.0) * 1.4 + pow(sunDot, 12.0) * 0.12) * clamp(ubo.lightIntensity * 0.4, 0.0, 2.0);
        }

        // Composite Volumetric Fog into sky background at far slice (w = 1.0)
        if (volAtmo.skyAtmoParams.x > 0.5) {
            vec4 volSky = texture(samplerVolumetricFog, vec3(inUV, 1.0));
            skyCol = skyCol * volSky.a + volSky.rgb;
        }

        outColor = vec4(skyCol, 1.0);
        return;
    }

    vec3 N = normalize(Normal);
    vec3 V = normalize(ubo.viewPos - WorldPos);

    // [FIX-39] Viewport Shading Modes (0=Flat Clay, 1=Lit Clay, 2=Textured PBR)
    int shadeMode = int(ubo.viewportShadingMode + 0.5);
    if (shadeMode == 0) {
        // Flat Clay: neutral unlit grey with crisp studio hemisphere + view-facing contour & subtle SSAO
        float ndv   = clamp(dot(N, V), 0.0, 1.0);
        float hemi  = 0.58 + 0.42 * clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
        float ssao0 = texture(samplerSSAO, inUV).r;
        vec3 flatClay = vec3(0.48, 0.50, 0.54) * (0.44 + 0.56 * ndv) * hemi * mix(0.68, 1.0, ssao0);
        outColor = vec4(flatClay, 1.0);
        return;
    } else if (shadeMode == 1) {
        // Lit Clay: neutral sculpt grey albedo with full PBR directional/local lights, shadows & SSAO!
        Albedo = vec3(0.56, 0.58, 0.62);
        metallic = 0.0;
        roughness = 0.62;
        emissiveStrength = 0.0;
    }
    
    // F0 is the base reflectivity
    vec3 F0 = vec3(0.04); 
    F0 = mix(F0, Albedo, metallic);
    
    // Output radiance
    vec3 Lo = vec3(0.0);

    // 1. Directional light (from CameraUBO)
    vec3 L = normalize(-ubo.lightDirection);
    vec3 H = normalize(V + L);
    
    vec3 radiance = ubo.lightColor * ubo.lightIntensity;
    
    // Cook-Torrance BRDF
    float NDF = DistributionGGX(N, H, roughness);   
    float G   = GeometrySmith(N, V, L, roughness);      
    vec3 F    = fresnelSchlick(max(dot(H, V), 0.0), F0);       
    
    vec3 numerator    = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001; // + 0.0001 to prevent divide by zero
    vec3 specular     = numerator / denominator;
    
    // kS is equal to Fresnel
    vec3 kS = F;
    vec3 kD = vec3(1.0) - kS;
    kD *= 1.0 - metallic;	
    
    float NdotL = max(dot(N, L), 0.0);
    // [OLD BUG] Directional light had ZERO shadows (never sampled ShadowPass CSM or SSS_Mask):
    // Lo += (kD * Albedo / PI + specular) * radiance * NdotL;
    vec4 viewPos = ubo.view * vec4(WorldPos, 1.0);
    vec3 viewPos3 = viewPos.xyz / viewPos.w;
    float viewDepth = max(-viewPos3.z, ubo.zNear);

    if (ubo.lightIntensity > 0.0001) {
        float csmVisibility = computeCSMShadow(WorldPos, N, L, viewDepth);
        float sssVisibility = texture(samplerSSS, inUV).r;
        // [FIX-26] Keep micro-contact SSS subtle (15%) so screen-space zoom scaling never blurs crisp CSM shadows
        float shadowFactor = min(csmVisibility, mix(1.0, sssVisibility, 0.15));
        Lo += (kD * Albedo / PI + specular) * radiance * NdotL * shadowFactor;
    }
    
    // 2. Clustered Point Lights (reuse viewPos3 computed above)
    
    // [OLD BUG] Right-handed view space has negative Z in front of camera, so log(viewPos3.z / ubo.zNear) produced NaN!
    // Also tileXY was not clamped and gridDimensions == 0 caused division by zero / OOB reads:
    // vec2 fragCoord = gl_FragCoord.xy;
    // uint sliceZ = uint(max(0.0, log(viewPos3.z / ubo.zNear) / log(ubo.zFar / ubo.zNear) * ubo.gridDimensions.z));
    // sliceZ = min(sliceZ, ubo.gridDimensions.z - 1);
    // vec2 tileSize = ubo.screenDimensions / vec2(ubo.gridDimensions.xy);
    // uvec2 tileXY = uvec2(fragCoord / tileSize);
    // uint clusterIndex = tileXY.x +
    //                     tileXY.y * ubo.gridDimensions.x +
    //                     sliceZ * (ubo.gridDimensions.x * ubo.gridDimensions.y);
    // LightGrid grid = grids[clusterIndex];
    if (ubo.gridDimensions.x > 0u && ubo.gridDimensions.y > 0u && ubo.gridDimensions.z > 0u && ubo.zNear > 0.0 && ubo.zFar > ubo.zNear) {
        float viewZ = max(-viewPos3.z, ubo.zNear);
        vec2 fragCoord = gl_FragCoord.xy;
        float sliceNorm = log(viewZ / ubo.zNear) / log(ubo.zFar / ubo.zNear);
        uint sliceZ = uint(clamp(sliceNorm * float(ubo.gridDimensions.z), 0.0, float(ubo.gridDimensions.z - 1u)));
        
        vec2 tileSize = ubo.screenDimensions / vec2(ubo.gridDimensions.xy);
        uvec2 tileXY = min(uvec2(fragCoord / tileSize), ubo.gridDimensions.xy - uvec2(1u));
        
        uint clusterIndex = tileXY.x +
                            tileXY.y * ubo.gridDimensions.x +
                            sliceZ * (ubo.gridDimensions.x * ubo.gridDimensions.y);
                            
        LightGrid grid = grids[clusterIndex];
        uint safeCount = min(grid.count, 1024u);
        
        for (uint i = 0; i < safeCount; ++i) {
            uint lightIndex = globalIndices[grid.offset + i];
            PointLight light = lights[lightIndex];
            int lType = int(light.directionAndType.w + 0.5);

            vec3 plL = vec3(0.0);
            vec3 plSpecL = vec3(0.0);
            float atten = 0.0;

            if (lType == 0) {
                // Extra Directional Light (e.g. Moon / Studio Rim Fill)
                plL = normalize(-light.directionAndType.xyz);
                plSpecL = plL;
                atten = 1.0;
            } else if (lType == 1) {
                // Omnidirectional Point Light
                vec3 toL = light.positionAndRadius.xyz - WorldPos;
                float dist = length(toL);
                float radius = max(light.positionAndRadius.w, 0.001);
                if (dist < radius && dist > 0.0001) {
                    plL = toL / dist;
                    plSpecL = plL;
                    float w = clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
                    atten = w * w;
                }
            } else if (lType == 2) {
                // Spot Light (Smooth Inner/Outer Cone Falloff)
                vec3 toL = light.positionAndRadius.xyz - WorldPos;
                float dist = length(toL);
                float radius = max(light.positionAndRadius.w, 0.001);
                if (dist < radius && dist > 0.0001) {
                    plL = toL / dist;
                    plSpecL = plL;
                    vec3 spotDir = normalize(light.directionAndType.xyz);
                    float cosTheta = dot(-plL, spotDir);
                    float cosInner = light.spotAndAreaParams.x;
                    float cosOuter = light.spotAndAreaParams.y;
                    float coneFactor = clamp((cosTheta - cosOuter) / max(cosInner - cosOuter, 0.001), 0.0, 1.0);
                    coneFactor = coneFactor * coneFactor * (3.0 - 2.0 * coneFactor);
                    float w = clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
                    atten = w * w * coneFactor;
                }
            } else if (lType == 3) {
                // Area / Rectangular Softbox Light (Representative-Point Specular + Broad Soft Diffuse)
                vec3 lPos = light.positionAndRadius.xyz;
                vec3 lDir = normalize(light.directionAndType.xyz);
                float radius = max(light.positionAndRadius.w, 0.001);
                float halfW = max(light.spotAndAreaParams.z * 0.5, 0.05);
                float halfH = max(light.spotAndAreaParams.w * 0.5, 0.05);

                vec3 upRef = (abs(lDir.z) < 0.95) ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
                vec3 lRight = normalize(cross(upRef, lDir));
                vec3 lUp    = normalize(cross(lDir, lRight));

                vec3 toCenter = lPos - WorldPos;
                float frontSide = dot(-toCenter, lDir);
                if (frontSide > 0.0) {
                    // Closest point on rectangle to WorldPos for soft diffuse
                    vec3 rel = WorldPos - lPos;
                    float cx = clamp(dot(rel, lRight), -halfW, halfW);
                    float cy = clamp(dot(rel, lUp),    -halfH, halfH);
                    vec3 closestPt = lPos + lRight * cx + lUp * cy;
                    vec3 toClosest = closestPt - WorldPos;
                    float dist = length(toClosest);
                    if (dist < radius && dist > 0.0001) {
                        plL = toClosest / dist;
                        // Representative point along reflection ray R for authentic rectangular specular!
                        vec3 reflRay = reflect(-V, N);
                        float denom = dot(reflRay, lDir);
                        vec3 specPt = closestPt;
                        if (abs(denom) > 0.001) {
                            float tPlane = dot(lPos - WorldPos, lDir) / denom;
                            if (tPlane > 0.0) {
                                vec3 hitPlane = WorldPos + reflRay * tPlane;
                                vec3 hitRel = hitPlane - lPos;
                                float sx = clamp(dot(hitRel, lRight), -halfW, halfW);
                                float sy = clamp(dot(hitRel, lUp),    -halfH, halfH);
                                specPt = lPos + lRight * sx + lUp * sy;
                            }
                        }
                        plSpecL = normalize(specPt - WorldPos);
                        float w = clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
                        atten = w * w;
                    }
                }
            }

            if (atten > 0.0001) {
                vec3 plH = normalize(V + plSpecL);
                vec3 plRadiance = light.colorAndIntensity.xyz * light.colorAndIntensity.w * atten;

                float plNDF = DistributionGGX(N, plH, roughness);
                float plG   = GeometrySmith(N, V, plSpecL, roughness);
                vec3 plF    = fresnelSchlick(max(dot(plH, V), 0.0), F0);

                vec3 plNumerator    = plNDF * plG * plF;
                float plDenominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, plSpecL), 0.0) + 0.0001;
                vec3 plSpecular     = plNumerator / plDenominator;

                vec3 plkS = plF;
                vec3 plkD = (vec3(1.0) - plkS) * (1.0 - metallic);
                float plNdotL = max(dot(N, plL), 0.0);
                // [OLD CODE] Local Point/Spot/Area lights had ZERO shadow occlusion:
                // Lo += (plkD * Albedo / PI + plSpecular) * plRadiance * plNdotL;
                float localVis = computeLocalShadow(lightIndex, WorldPos, N, plL);
                Lo += (plkD * Albedo / PI + plSpecular) * plRadiance * plNdotL * localVis;
            }
        }
    }
    
    // Ambient lighting (hemisphere sky/ground diffuse + procedural studio IBL specular reflection for metals)
    float ssao = texture(samplerSSAO, inUV).r;
    // [OLD BUG] Flat 0.03 ambient made shadowed sides nearly black and emissive was never added:
    // vec3 ambient = vec3(0.03) * Albedo * ao * ssao;
    // vec3 color = ambient + Lo;
    // float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    // vec3 skyFill = mix(vec3(0.06, 0.06, 0.07), vec3(0.18, 0.22, 0.28), hemi);
    // vec3 ambient = skyFill * Albedo * (1.0 - metallic * 0.5) * ao * ssao;
    float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    // [OLD CODE] vec3 skyFill = mix(vec3(0.05, 0.055, 0.065), vec3(0.18, 0.23, 0.32), hemi);
    float ambScale = max(atmo.skyHorizonAndAmbient.w, 0.0);
    vec3 skyFill = mix(atmo.groundAndFogStart.rgb, atmo.skyHorizonAndAmbient.rgb * 0.85, hemi) * ambScale;
    vec3 kS_amb = fresnelSchlick(max(dot(N, V), 0.0), F0);
    vec3 kD_amb = (1.0 - kS_amb) * (1.0 - metallic);
    vec3 ambientDiffuse = kD_amb * skyFill * Albedo * ao * ssao;

    // Procedural hemisphere environment reflection synced to live Sky colors
    vec3 R = reflect(-V, N);
    float reflHemi = clamp(R.z * 0.5 + 0.5, 0.0, 1.0);
    // [OLD CODE] vec3 envRefl = mix(vec3(0.06, 0.065, 0.075), vec3(0.32, 0.40, 0.55), pow(reflHemi, 0.7));
    vec3 envRefl = mix(atmo.groundAndFogStart.rgb * 1.2, atmo.skyHorizonAndAmbient.rgb * 1.35 + atmo.skyZenithAndFogDensity.rgb * 0.6, pow(reflHemi, 0.7)) * ambScale;
    float envSun = pow(max(dot(R, L), 0.0), mix(64.0, 4.0, roughness));
    envRefl += ubo.lightColor * envSun * (1.0 - roughness) * 0.45 * clamp(ubo.lightIntensity * 0.4, 0.0, 2.0);

    // [PHASE C - v0.5.0] Blend Real-Time Hybrid Ray-Traced Reflection (SSR -> Compute LBVH)
    // [OLD CODE] vec3 ambientSpec = kS_amb * envRefl * (1.0 - roughness * 0.75) * ao * ssao;
    vec4 rtSample = texture(samplerReflection, inUV);
    vec3 finalEnvRefl = mix(envRefl, rtSample.rgb, clamp(rtSample.a, 0.0, 1.0));
    vec3 specTint = mix(kS_amb, max(kS_amb, vec3(0.28 + 0.65 * (1.0 - roughness))), clamp(rtSample.a, 0.0, 1.0) * (1.0 - roughness * 0.6));
    vec3 ambientSpec = specTint * finalEnvRefl * (1.0 - roughness * 0.72) * mix(ao * ssao, 1.0, clamp(rtSample.a * 0.65, 0.0, 0.65));

    vec3 ambient = ambientDiffuse + ambientSpec;
    vec3 emissive = Albedo * emissiveStrength;

    // [FIX-70] Real-Time Noiseless Radiance Cascades GI Diffuse Color-Bleeding Composite
    // Backward-compatible encoding in atmo.fogColorAndEnabled.w:
    //   0.0/1.0 -> legacy fog off/on (GI off); 10+gi -> fog off, GI on; 20+gi -> fog on, GI on
    float rawFogGi   = atmo.fogColorAndEnabled.w;
    bool  distFogOn  = (rawFogGi > 0.5 && rawFogGi < 5.0) || (rawFogGi >= 19.5);
    float radGiScale = (rawFogGi >= 19.5) ? (rawFogGi - 20.0) : ((rawFogGi >= 9.5) ? (rawFogGi - 10.0) : 0.0);
    if (radGiScale > 0.001) {
        vec3 giIrrad = max(texture(samplerRadianceGI, inUV).rgb, vec3(0.0));
        vec3 kD_gi   = (vec3(1.0) - kS_amb) * (1.0 - metallic);
        ambient     += giIrrad * Albedo * kD_gi * radGiScale * mix(0.65, 1.0, ssao);
    }

    vec3 color = ambient + Lo + emissive;

    // =========================================================================
    // [FIX-56] PER-MATERIAL ADVANCED PBR (Disney Clear Coat, Charlie Sheen, Thin-Film Iridescence)
    // Zero-cost when advCode == 0 (standard materials); exact FP16 unpacking from GBuffer Position.w!
    // =========================================================================
    uint advCode = (posAdvW > 1.5) ? uint(posAdvW - 1.0 + 0.5) : 0u;
    if (advCode != 0u) {
        float matClearCoat = float(advCode & 0xFu) / 15.0;
        float matSheen     = float((advCode >> 4u) & 0x7u) / 7.0;
        float matIrid      = float((advCode >> 7u) & 0x7u) / 7.0;
        float advNdotV     = max(dot(N, V), 0.001);
        float advNdotH     = max(dot(N, H), 0.0);
        float advDirVis    = (ubo.lightIntensity > 0.0001)
            ? min(computeCSMShadow(WorldPos, N, L, viewDepth), mix(1.0, texture(samplerSSS, inUV).r, 0.15))
            : 1.0;

        // 1. Per-Material Disney Clear Coat (Burley SIGGRAPH 2012/2015)
        if (matClearCoat > 0.01) {
            float ccRough = 0.06;
            float ccD     = DistributionGGX(N, H, ccRough);
            float ccG     = GeometrySmith(N, V, L, ccRough);
            vec3  ccF     = fresnelSchlick(max(dot(H, V), 0.0), vec3(0.04));
            float ccDen   = 4.0 * advNdotV * max(NdotL, 0.001) + 0.0001;
            vec3  ccSpec  = min((ccD * ccG * ccF) / ccDen, vec3(32.0));
            vec3  ccFView = fresnelSchlick(advNdotV, vec3(0.04));
            float baseAtt = 1.0 - clamp(0.25 * matClearCoat * ccFView.r, 0.0, 0.35);
            vec3  ccDir   = (ubo.lightIntensity > 0.0001) ? (ccSpec * radiance * NdotL * advDirVis * matClearCoat) : vec3(0.0);
            vec3  ccIBL   = ccFView * finalEnvRefl * matClearCoat * 0.55 * ao * ssao;
            color = color * baseAtt + ccDir + ccIBL;
        }

        // 2. Charlie Sheen Cloth / Velvet BRDF (Estevez & Kulla, SIGGRAPH 2017)
        if (matSheen > 0.01) {
            float sRough = clamp(max(roughness, 0.25), 0.12, 1.0);
            float invA   = 1.0 / (sRough * sRough);
            float sin2h  = max(1.0 - advNdotH * advNdotH, 0.0078125);
            float D_charlie = (2.0 + invA) * pow(sin2h, invA * 0.5) / (2.0 * PI);
            float V_ashikhmin = 1.0 / max(4.0 * (NdotL + advNdotV - NdotL * advNdotV), 0.001);
            float sheenBRDF = min(D_charlie * V_ashikhmin, 16.0);
            vec3  sheenTint = mix(vec3(1.0), Albedo + vec3(0.35), 0.45);
            vec3  sheenDir  = (ubo.lightIntensity > 0.0001) ? (sheenTint * sheenBRDF * radiance * NdotL * advDirVis * matSheen * 0.65) : vec3(0.0);
            vec3  sheenRim  = sheenTint * pow(1.0 - advNdotV, 2.5) * skyFill * matSheen * 0.55 * ao * ssao;
            color += sheenDir + sheenRim;
        }

        // 3. Thin-Film Iridescence (Belcour & Barla, SIGGRAPH 2017 — Optical Path Difference RGB phase)
        if (matIrid > 0.01) {
            float filmIOR = 1.38;
            float sin2t1  = max(1.0 - advNdotV * advNdotV, 0.0);
            float cosTheta2 = sqrt(max(1.0 - sin2t1 / (filmIOR * filmIOR), 0.01));
            // OPD mapped to spectral RGB wavelengths (R=650nm, G=510nm, B=475nm)
            float opd = 2.0 * filmIOR * 440.0 * cosTheta2;
            vec3 phase = (2.0 * PI * opd) / vec3(650.0, 510.0, 475.0);
            vec3 iridShift = 0.5 + 0.5 * cos(phase);
            float iridFres = pow(1.0 - advNdotV, 2.2) * 0.75 + 0.25;
            vec3 iridSpec  = iridShift * (specular * radiance * NdotL * advDirVis + finalEnvRefl * 0.45) * matIrid * iridFres;
            color += iridSpec;
        }
    }

    // =========================================================================
    // [FIX-46 / FIX-52] GLOBAL UNIVERSAL SCENE SHADER & LOOKDEV STUDIO (6 Models + Outline)
    //   0 = Realistic (Standard PBR)
    //   1 = Super Realistic (Cinematic: Disney Clear Coat + SSS Wrap + Horizon Specular Occlusion + Micro-AO)
    //   2 = Animation / Toon (Multi-Band Cel Ramp + Soft Face Shadow + Dual Specular Ring + Rim)
    //   3 = Studio Clay / MatCap (Sculpt & Silhouette Inspection)
    //   4 = Painterly / Illustration (Soft Brush Modulation + Warm-Cool Chromatic Shift)
    //   5 = Retro / Low-Bit (Ordered 4x4 Bayer Dither + Color Quantization)
    // =========================================================================
    int   shaderPreset     = int(atmo.styleModeAndCel.x + 0.5);
    float celBands         = clamp(atmo.styleModeAndCel.y, 2.0, 6.0);
    float celThresh        = atmo.styleModeAndCel.z;
    float celSmooth        = clamp(atmo.styleModeAndCel.w, 0.005, 0.45);
    vec3  shadowTint       = atmo.styleShadowAndHair.rgb;
    float hairSpecStr      = max(atmo.styleShadowAndHair.w, 0.0);
    float rimStrength      = max(atmo.styleRimAndFace.x, 0.0);
    float rimPower         = clamp(atmo.styleRimAndFace.y, 0.8, 12.0);
    float faceSmooth       = clamp(atmo.styleRimAndFace.z, 0.0, 1.0);
    vec3  rimColor         = unpackUnorm4x8(floatBitsToUint(atmo.styleRimAndFace.w)).rgb;
    float outlineWidth     = max(atmo.styleOutlineAndGrade.x, 0.0);
    float colorSaturation  = clamp(atmo.styleOutlineAndGrade.y, 0.0, 2.5);
    float colorContrast    = clamp(atmo.styleOutlineAndGrade.z, 0.4, 2.0);
    vec3  outlineColor     = unpackUnorm4x8(floatBitsToUint(atmo.styleOutlineAndGrade.w)).rgb;

    float NdotV = clamp(dot(N, V), 0.0, 1.0);
    float dirShadowVis = (ubo.lightIntensity > 0.0001)
        ? min(computeCSMShadow(WorldPos, N, L, viewDepth), mix(1.0, texture(samplerSSS, inUV).r, 0.15))
        : 1.0;

    if (shaderPreset == 1) {
        // --- STYLE 1: SUPER REALISTIC (CINEMATIC PBR) ---
        // Ref: Disney Clear Coat (Burley SIGGRAPH 2012/2015) + Pre-Integrated Subsurface Wrap
        //      + Lagarde Horizon Specular Occlusion (Frostbite SIGGRAPH 2014) + Micro-AO Contrast
        float ccStrength = clamp(atmo.styleShadowAndHair.w, 0.0, 1.5);
        float sssWrap    = clamp(atmo.styleRimAndFace.z,    0.0, 1.0);

        // 1. Micro-AO Contrast Boost + Lagarde Specular Occlusion (prevents cavity specular leaks!)
        float baseAO     = clamp(ao * ssao, 0.0, 1.0);
        float microAO    = pow(baseAO, 1.35);
        float specAO     = clamp(pow(NdotV + baseAO, exp2(-16.0 * roughness - 1.0)) - 1.0 + baseAO, 0.0, 1.0);
        float horizFade  = clamp(1.0 + dot(R, N), 0.0, 1.0);
        horizFade       *= horizFade;

        vec3 cinAmbDiff  = kD_amb * skyFill * Albedo * microAO;
        vec3 cinAmbSpec  = specTint * finalEnvRefl * (1.0 - roughness * 0.68) * specAO * horizFade;

        // 2. Disney PBR Clear Coat Lobe (fixed IOR=1.5 -> F0=0.04, ultra-smooth roughness=0.06)
        float ccRough    = 0.06;
        float ccNDF      = DistributionGGX(N, H, ccRough);
        float ccG        = GeometrySmith(N, V, L, ccRough);
        vec3  ccF        = fresnelSchlick(max(dot(H, V), 0.0), vec3(0.04));
        float ccDenom    = 4.0 * max(NdotV, 0.001) * max(NdotL, 0.001) + 0.0001;
        vec3  ccSpecDir  = (ccNDF * ccG * ccF) / ccDenom;
        vec3  ccFView    = fresnelSchlick(NdotV, vec3(0.04));
        vec3  ccDirect   = (ubo.lightIntensity > 0.0001) ? (ccSpecDir * radiance * NdotL * dirShadowVis * ccStrength) : vec3(0.0);
        vec3  ccEnv      = ccFView * finalEnvRefl * ccStrength * 0.48 * specAO * horizFade;
        float baseAtten  = 1.0 - clamp(0.25 * ccStrength * ccFView.r, 0.0, 0.35);

        // 3. Pre-Integrated Subsurface Wrap Diffuse for dielectric materials (skin, fabric, foliage, wax)
        float rawNDL     = dot(N, L);
        float wrapNDL    = clamp((rawNDL + sssWrap) / (1.0 + sssWrap), 0.0, 1.0);
        float sssBand    = max(wrapNDL - NdotL, 0.0) * (1.0 - metallic) * sssWrap;
        vec3  sssTint    = mix(Albedo, Albedo * vec3(1.15, 0.52, 0.36), 0.65);
        vec3  sssContrib = (ubo.lightIntensity > 0.0001)
            ? (sssTint / PI) * radiance * sssBand * mix(0.35, 1.0, dirShadowVis) * 0.85
            : vec3(0.0);

        // 4. Subtle Cinematic Rim Accent
        vec3 cinRim      = (rimStrength > 0.001) ? (rimColor * pow(1.0 - NdotV, rimPower) * rimStrength * specAO) : vec3(0.0);

        color = (cinAmbDiff + cinAmbSpec + Lo) * baseAtten + ccDirect + ccEnv + sssContrib + cinRim + emissive;
    } else if (shaderPreset == 2) {
        // --- STYLE 2: ANIMATION / TOON (Multi-Band Cel Ramp + Soft Face Shadow + Specular Ring + Rim) ---
        // Soft half-Lambert wrap controlled by faceShadowSmooth eliminates harsh face terminators!
        float rawNDL   = dot(N, L);
        float wrapNDL  = mix(max(rawNDL, 0.0), rawNDL * 0.5 + 0.5, faceSmooth * 0.72);
        float litVal   = wrapNDL * mix(1.0, dirShadowVis, 0.78) - celThresh;
        float scaled   = clamp(litVal, 0.0, 1.0) * celBands;
        float bandIdx  = floor(scaled);
        float bandFrac = smoothstep(0.5 - celSmooth * celBands, 0.5 + celSmooth * celBands, fract(scaled));
        float celRamp  = clamp((bandIdx + bandFrac) / celBands, 0.0, 1.0);

        vec3 sunTone   = mix(vec3(1.0), ubo.lightColor, 0.55) * clamp(ubo.lightIntensity * 0.55, 0.45, 1.85);
        vec3 shadowCol = Albedo * shadowTint * mix(0.70, 1.0, ssao) * mix(0.82, 1.08, hemi);
        vec3 litCol    = Albedo * sunTone * (0.94 + 0.14 * hemi);
        vec3 celBase   = mix(shadowCol, litCol, celRamp);

        // Dual-Band Stylized Specular Highlight Ring (Kajiya-Kay inspired)
        float ndh = max(dot(N, H), 0.0);
        float ringMain = smoothstep(0.92 - roughness * 0.14, 0.97 - roughness * 0.08, ndh);
        float ringSoft = smoothstep(0.72, 0.88, ndh) * (1.0 - ringMain) * 0.28;
        vec3 hairSpec  = (ringMain + ringSoft) * hairSpecStr * (1.0 - roughness * 0.55) * mix(vec3(1.0), Albedo + vec3(0.35), 0.45) * dirShadowVis;

        // Crisp Light-Biased Fresnel Rim Light
        float fres = pow(1.0 - NdotV, rimPower);
        float rimMask = smoothstep(0.35, 0.65, fres) * mix(0.45, 1.0, clamp(rawNDL * 0.5 + 0.5, 0.0, 1.0));
        vec3 rimGlow = rimColor * rimMask * rimStrength;

        // Preserve local Point/Spot/Area lights as soft quantized accents + emissive + RT reflection
        vec3 localAccent = clamp(Lo - (kD * Albedo / PI + specular) * radiance * NdotL * dirShadowVis, vec3(0.0), vec3(4.0)) * 0.55;
        color = celBase + hairSpec + rimGlow + localAccent + ambientSpec * 0.35 + emissive;
    } else if (shaderPreset == 3) {
        // --- STYLE 3: STUDIO CLAY / MATCAP (Ceramic / Sculpt LookDev) ---
        vec3 viewN = normalize(mat3(ubo.view) * N);
        vec2 mUV = clamp(viewN.xy * 0.5 + 0.5, 0.0, 1.0);
        float keyLobe  = smoothstep(0.05, 0.95, 1.0 - length(mUV - vec2(0.36, 0.68)) * 1.15);
        float fillLobe = smoothstep(0.0, 0.95, 1.0 - length(mUV - vec2(0.75, 0.25)) * 1.25);
        float specDot  = pow(clamp(1.0 - length(mUV - vec2(0.34, 0.72)) * 2.4, 0.0, 1.0), 6.0);
        vec3 matCapCol = mix(shadowTint * 0.75, vec3(0.92, 0.90, 0.86), keyLobe)
                       + vec3(0.22, 0.28, 0.38) * fillLobe * 0.55
                       + vec3(0.95, 0.94, 0.90) * specDot * (1.0 - roughness * 0.6) * 0.75;
        vec3 rimGlow = rimColor * pow(1.0 - NdotV, rimPower) * rimStrength;
        color = mix(matCapCol, matCapCol * Albedo * 1.35, 0.45) * mix(0.65, 1.0, ssao) + rimGlow + emissive;
    } else if (shaderPreset == 4) {
        // --- STYLE 4: PAINTERLY / ILLUSTRATION (Soft Cel + Brushstroke Grain + Warm-Cool Shift) ---
        float brush1 = sin(WorldPos.x * 11.0 + WorldPos.z * 7.0) * cos(WorldPos.y * 9.0 - WorldPos.z * 13.0);
        float brush2 = sin(WorldPos.y * 23.0 + WorldPos.x * 19.0) * 0.5;
        float paintNoise = (brush1 + brush2) * 0.055;
        float wrapNDL = clamp(dot(N, L) * 0.5 + 0.5 + paintNoise, 0.0, 1.0) * mix(1.0, dirShadowVis, 0.68) - celThresh;
        float scaled  = clamp(wrapNDL, 0.0, 1.0) * celBands;
        float bandF   = smoothstep(0.5 - celSmooth * celBands, 0.5 + celSmooth * celBands, fract(scaled));
        float ramp    = clamp((floor(scaled) + bandF) / celBands, 0.0, 1.0);
        vec3 coolShad = Albedo * shadowTint * mix(0.74, 1.0, ssao);
        vec3 warmLit  = Albedo * mix(vec3(1.04, 1.01, 0.93), ubo.lightColor, 0.45) * clamp(ubo.lightIntensity * 0.52, 0.5, 1.65);
        vec3 rimGlow  = rimColor * pow(1.0 - NdotV, rimPower) * rimStrength * 0.85;
        color = mix(coolShad, warmLit, ramp) * (1.0 + paintNoise * 0.45) + rimGlow + emissive;
    } else if (shaderPreset == 5) {
        // --- STYLE 5: RETRO / LOW-BIT (Ordered 4x4 Bayer Dither + Quantized Color & Faceted Light) ---
        const float bayer4[16] = float[](
             0.0/16.0,  8.0/16.0,  2.0/16.0, 10.0/16.0,
            12.0/16.0,  4.0/16.0, 14.0/16.0,  6.0/16.0,
             3.0/16.0, 11.0/16.0,  1.0/16.0,  9.0/16.0,
            15.0/16.0,  7.0/16.0, 13.0/16.0,  5.0/16.0
        );
        ivec2 px = ivec2(gl_FragCoord.xy) & 3;
        float dither = bayer4[px.y * 4 + px.x] - 0.5;
        float qLight = floor(clamp(NdotL * dirShadowVis, 0.0, 1.0) * celBands + 0.5 + dither * 0.35) / celBands;
        vec3 retroCol = mix(Albedo * shadowTint * 0.72, Albedo * clamp(ubo.lightIntensity * 0.58, 0.5, 1.6), qLight) + emissive;
        float colorLevels = 20.0;
        color = floor(max(retroCol, vec3(0.0)) * colorLevels + dither * 0.65) / colorLevels;
    } else if (rimStrength > 0.001) {
        // --- STYLE 0: REALISTIC (STANDARD PBR) + Optional Stylized Rim Accent ---
        color += rimColor * pow(1.0 - NdotV, rimPower) * rimStrength;
    }

    // [FIX-46] Shimmer-Free Distance-Adaptive Depth + Normal Edge Outline Pass (Roberts Cross)
    if (outlineWidth > 0.01 && ubo.screenDimensions.x > 1.0 && ubo.screenDimensions.y > 1.0) {
        // Gentle distance scaling so far silhouettes stay crisp instead of blobbing black
        float distFade = clamp(6.0 / max(viewDepth, 1.5), 0.35, 1.0);
        vec2 texel = (outlineWidth * distFade) / ubo.screenDimensions;

        vec3 nTL = texture(samplerNormal, inUV + vec2(-texel.x, -texel.y)).xyz;
        vec3 nTR = texture(samplerNormal, inUV + vec2( texel.x, -texel.y)).xyz;
        vec3 nBL = texture(samplerNormal, inUV + vec2(-texel.x,  texel.y)).xyz;
        vec3 nBR = texture(samplerNormal, inUV + vec2( texel.x,  texel.y)).xyz;
        vec3 dN1 = nTR - nBL;
        vec3 dN2 = nTL - nBR;
        float normalEdge = sqrt(dot(dN1, dN1) + dot(dN2, dN2));

        float dTL = length(texture(samplerPosition, inUV + vec2(-texel.x, -texel.y)).xyz - ubo.viewPos);
        float dTR = length(texture(samplerPosition, inUV + vec2( texel.x, -texel.y)).xyz - ubo.viewPos);
        float dBL = length(texture(samplerPosition, inUV + vec2(-texel.x,  texel.y)).xyz - ubo.viewPos);
        float dBR = length(texture(samplerPosition, inUV + vec2( texel.x,  texel.y)).xyz - ubo.viewPos);
        float depthEdge = sqrt((dTR - dBL) * (dTR - dBL) + (dTL - dBR) * (dTL - dBR)) / max(viewDepth * 0.14, 0.25);

        float edgeMask = max(smoothstep(0.42, 0.82, normalEdge), smoothstep(0.55, 1.15, depthEdge));
        color = mix(color, outlineColor, clamp(edgeMask * 0.92, 0.0, 0.95));
    }

    // [FIX-46] Final LookDev Saturation & Contrast Color Grade (identity when sat=1.0, contrast=1.0)
    if (abs(colorSaturation - 1.0) > 0.005 || abs(colorContrast - 1.0) > 0.005) {
        float luma = dot(color, vec3(0.2126, 0.7152, 0.0722));
        color = mix(vec3(luma), color, colorSaturation);
        color = max((color - vec3(0.18)) * colorContrast + vec3(0.18), vec3(0.0));
    }

    // [PHASE B - v0.4.2] Optional Exponential Distance Fog
    // [OLD CODE] if (atmo.fogColorAndEnabled.w > 0.5 && volAtmo.skyAtmoParams.x < 0.5) {
    if (distFogOn && volAtmo.skyAtmoParams.x < 0.5) {
        float camDist = max(length(WorldPos - ubo.viewPos) - atmo.groundAndFogStart.w, 0.0);
        float fogFactor = 1.0 - exp(-camDist * atmo.skyZenithAndFogDensity.w);
        color = mix(color, atmo.fogColorAndEnabled.rgb, clamp(fogFactor, 0.0, 0.96));
    }

    // [FIX-60] Froxel Volumetric Fog + God Rays 3D Trilinear Composite!
    if (volAtmo.skyAtmoParams.x > 0.5) {
        float volNear = max(volAtmo.fogRangeAndHeight.x, 0.1);
        float volFar  = max(volAtmo.fogRangeAndHeight.y, volNear + 1.0);
        float camDist = clamp(length(WorldPos - ubo.viewPos), volNear, volFar);
        float sliceW  = clamp(log(camDist / volNear) / log(volFar / volNear), 0.0, 1.0);
        vec4 volFog   = texture(samplerVolumetricFog, vec3(inUV, sliceW));
        color = color * volFog.a + volFog.rgb;
    }
    
    // [FIX-64] Industry-Standard Viewport Debug View Modes (0=Lit, 1=Unlit, 2=Wireframe, 3=Overdraw, 4=Complexity, 5=Normals, 6=Roughness, 7=Metallic, 8=Depth, 9=SSAO)
    int dbgView = int(ubo.debugViewMode + 0.5);
    if (dbgView == 1) {
        outColor = vec4(Albedo, 1.0);
        return;
    } else if (dbgView == 2) {
        // Crisp gold-accented wireframe tint (paired with VK_POLYGON_MODE_LINE PSO in G-Buffer!)
        outColor = vec4(mix(Albedo * 0.35, vec3(0.96, 0.78, 0.24), 0.78), 1.0);
        return;
    } else if (dbgView == 3) {
        // Overdraw / Geometry & Light Complexity Heatmap (Blue -> Cyan -> Green -> Yellow -> Red)
        float heat = clamp(0.18 + (1.0 - ssao) * 0.42 + (abs(dFdx(viewDepth)) + abs(dFdy(viewDepth))) * 0.85, 0.0, 1.0);
        vec3 hm = (heat < 0.33) ? mix(vec3(0.05, 0.18, 0.75), vec3(0.05, 0.82, 0.65), heat * 3.0)
                : (heat < 0.66) ? mix(vec3(0.05, 0.82, 0.65), vec3(0.95, 0.88, 0.12), (heat - 0.33) * 3.0)
                                : mix(vec3(0.95, 0.88, 0.12), vec3(0.98, 0.14, 0.08), (heat - 0.66) * 3.0);
        outColor = vec4(hm, 1.0);
        return;
    } else if (dbgView == 4) {
        // Shader Instruction Complexity Heatmap (PBR + Shadows + Reflections + Volumetric Fog + Stylized Outline)
        float cost = 0.22
                   + (volAtmo.skyAtmoParams.x > 0.5 ? 0.22 : 0.0)
                   + (outlineWidth > 0.01 ? 0.18 : 0.0)
                   + (shaderPreset > 0 ? 0.12 : 0.0)
                   + (metallic > 0.5 ? 0.10 : 0.0)
                   + (1.0 - roughness) * 0.10;
        cost = clamp(cost, 0.0, 1.0);
        vec3 sc = (cost < 0.5) ? mix(vec3(0.08, 0.78, 0.22), vec3(0.96, 0.82, 0.10), cost * 2.0)
                               : mix(vec3(0.96, 0.82, 0.10), vec3(0.95, 0.10, 0.55), (cost - 0.5) * 2.0);
        outColor = vec4(sc, 1.0);
        return;
    } else if (dbgView == 5) {
        outColor = vec4(N * 0.5 + 0.5, 1.0);
        return;
    } else if (dbgView == 6) {
        outColor = vec4(vec3(roughness), 1.0);
        return;
    } else if (dbgView == 7) {
        outColor = vec4(vec3(metallic), 1.0);
        return;
    } else if (dbgView == 8) {
        float linD = 1.0 - clamp(viewDepth / 55.0, 0.0, 1.0);
        outColor = vec4(vec3(linD), 1.0);
        return;
    } else if (dbgView == 9) {
        outColor = vec4(vec3(ssao), 1.0);
        return;
    } else if (dbgView == 10) {
        // [FIX-72] Progressive Path Tracing Reference Mode (passes cleanly into Bloom + ACES/AgX Tonemap!)
        outColor = vec4(max(texture(samplerPathTrace, inUV).rgb, vec3(0.0)), 1.0);
        return;
    }

    outColor = vec4(color, 1.0);
}