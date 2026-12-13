#version 450
#extension GL_EXT_nonuniform_qualifier : require

// INPUT FROM VERTEX SHADER
layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragColor;
layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec2 fragTexCoord;
layout(location = 4) in vec4 currClipPos;
layout(location = 5) in vec4 prevClipPos;
layout(location = 6) in vec4 fragPbrParams;
layout(location = 7) flat in uint fragAlbedoTexIdx;
layout(location = 8) flat in uint fragReflFlags;
layout(location = 9) flat in vec4 fragAdvPbr;    // [FIX-56] x=clearCoat, y=sheen, z=iridescence, w=triplanarScale
layout(location = 10) flat in vec4 fragSpecialFx; // [FIX-56] x=fxParam0, y=fxParam1, z=pomScale/speed, w=packedFxRGB8

// OUTPUT TO G-BUFFER (Must match GBuffer attachment order: 0=Position, 1=Normal, 2=Albedo, 3=Material, 4=Velocity)
layout(location = 0) out vec4 outPosition; // xyz=WorldPos, w=1.0 + exact FP16 packed AdvPBR code
layout(location = 1) out vec4 outNormal;   // xyz=WorldNormal, w=reflectionStrength
layout(location = 2) out vec4 outAlbedo;   // SRGB attachment: linear albedo
layout(location = 3) out vec4 outMaterial; // r=metallic, g=roughness, b=AO, a=emissive/32
layout(location = 4) out vec4 outVelocity;

// Set 0, Binding 0: Shared CameraUBO (already bound with FRAGMENT_BIT!)
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 prevView;
    mat4 prevProj;
    vec3 viewPos;
    float time;
    float deltaTime;
    float jitterX;
    float jitterY;
    float _pad3;
} ubo;

// [PHASE 1] Bindless Material Texture Array (SET 1, Binding 0 — MAX_BINDLESS_TEXTURES = 64)
layout(set = 1, binding = 0) uniform sampler2D texSamplers[64];

// ============================================================================
// [FIX-56] REUSABLE PROCEDURAL NOISE LIBRARY (Hash / Value3D / fBM3D / Voronoi2D)
// ============================================================================
float Hash31(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}

vec2 Hash22(vec2 p) {
    vec3 p3 = fract(vec3(p.xyx) * vec3(0.1031, 0.1030, 0.0973));
    p3 += dot(p3, p3.yzx + 33.33);
    return fract((p3.xx + p3.yz) * p3.zy);
}

float ValueNoise3D(vec3 p) {
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = Hash31(i + vec3(0,0,0));
    float n100 = Hash31(i + vec3(1,0,0));
    float n010 = Hash31(i + vec3(0,1,0));
    float n110 = Hash31(i + vec3(1,1,0));
    float n001 = Hash31(i + vec3(0,0,1));
    float n101 = Hash31(i + vec3(1,0,1));
    float n011 = Hash31(i + vec3(0,1,1));
    float n111 = Hash31(i + vec3(1,1,1));
    float nx00 = mix(n000, n100, f.x);
    float nx10 = mix(n010, n110, f.x);
    float nx01 = mix(n001, n101, f.x);
    float nx11 = mix(n011, n111, f.x);
    return mix(mix(nx00, nx10, f.y), mix(nx01, nx11, f.y), f.z);
}

float FBM3D(vec3 p) {
    float v = 0.0;
    float a = 0.5;
    for (int i = 0; i < 4; ++i) {
        v += a * ValueNoise3D(p);
        p = p * 2.03 + vec3(17.1, 31.7, 11.3);
        a *= 0.5;
    }
    return v;
}

float VoronoiEdge2D(vec2 p) {
    vec2 n = floor(p);
    vec2 f = fract(p);
    float md1 = 8.0;
    float md2 = 8.0;
    for (int j = -1; j <= 1; ++j) {
        for (int i = -1; i <= 1; ++i) {
            vec2 g = vec2(float(i), float(j));
            vec2 o = Hash22(n + g);
            vec2 r = g + o - f;
            float d = dot(r, r);
            if (d < md1) { md2 = md1; md1 = d; }
            else if (d < md2) { md2 = d; }
        }
    }
    return sqrt(md2) - sqrt(md1);
}

// ============================================================================
// [FIX-56] PARALLAX OCCLUSION MAPPING (Tatarchuk 2006 — 8..16 Adaptive Layers)
// ============================================================================
vec2 ComputePOM(vec2 uv, vec3 viewDirWS, vec3 N, uint texIdx, float heightScale) {
    vec3 dp1  = dFdx(fragPos);
    vec3 dp2  = dFdy(fragPos);
    vec2 duv1 = dFdx(uv);
    vec2 duv2 = dFdy(uv);
    vec3 dp2perp = cross(dp2, N);
    vec3 dp1perp = cross(N, dp1);
    vec3 T = dp2perp * duv1.x + dp1perp * duv2.x;
    vec3 B = dp2perp * duv1.y + dp1perp * duv2.y;
    float invmax = inversesqrt(max(dot(T, T), dot(B, B)) + 1e-8);
    mat3 invTBN = transpose(mat3(T * invmax, B * invmax, N));
    vec3 viewTS = normalize(invTBN * viewDirWS);

    float ndv = clamp(abs(viewTS.z), 0.15, 1.0);
    float numLayers = mix(16.0, 8.0, ndv);
    float layerDepth = 1.0 / numLayers;
    vec2 P = (viewTS.xy / max(viewTS.z, 0.25)) * heightScale;
    vec2 deltaUV = P / numLayers;

    vec2 curUV = uv;
    float curLayerD = 0.0;
    vec3 c0 = texture(texSamplers[nonuniformEXT(texIdx)], curUV).rgb;
    float curMapD = 1.0 - dot(c0, vec3(0.299, 0.587, 0.114));

    for (int step = 0; step < 16; ++step) {
        if (curLayerD >= curMapD) break;
        curUV -= deltaUV;
        vec3 cs = texture(texSamplers[nonuniformEXT(texIdx)], curUV).rgb;
        curMapD = 1.0 - dot(cs, vec3(0.299, 0.587, 0.114));
        curLayerD += layerDepth;
    }
    vec2 prevUV = curUV + deltaUV;
    float afterD  = curMapD - curLayerD;
    vec3 cp = texture(texSamplers[nonuniformEXT(texIdx)], prevUV).rgb;
    float beforeD = (1.0 - dot(cp, vec3(0.299, 0.587, 0.114))) - (curLayerD - layerDepth);
    float weight = clamp(afterD / max(afterD - beforeD, 1e-4), 0.0, 1.0);
    return mix(curUV, prevUV, weight);
}

void main() {
    vec3 N = normalize(fragNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(ubo.viewPos - fragPos);

    uint texIdx = min(fragAlbedoTexIdx, 63u);
    vec2 useUV  = fragTexCoord;

    // 1. Optional Adaptive Parallax Occlusion Mapping (Bit 14)
    bool pomEnabled = ((fragReflFlags & (1u << 14)) != 0u);
    if (pomEnabled && texIdx > 0u) {
        float pomScale = clamp(fragSpecialFx.z, 0.004, 0.14);
        useUV = ComputePOM(useUV, V, N, texIdx, pomScale);
    }

    // 2. Optional World-Space Triplanar Projection + Whiteout Normal Perturbation (Bit 13)
    vec4 texColor;
    bool triplanarEnabled = ((fragReflFlags & (1u << 13)) != 0u);
    if (triplanarEnabled) {
        float tScale = max(fragAdvPbr.w, 0.05);
        vec3 blend = pow(abs(N), vec3(4.0));
        blend /= max(blend.x + blend.y + blend.z, 1e-4);
        vec4 cx = texture(texSamplers[nonuniformEXT(texIdx)], fragPos.yz * tScale);
        vec4 cy = texture(texSamplers[nonuniformEXT(texIdx)], fragPos.xz * tScale);
        vec4 cz = texture(texSamplers[nonuniformEXT(texIdx)], fragPos.xy * tScale);
        texColor = cx * blend.x + cy * blend.y + cz * blend.z;
        // Subtle Whiteout-blended micro-relief normal from triplanar luminance gradient
        float lumaX = dot(cx.rgb, vec3(0.299, 0.587, 0.114));
        float lumaY = dot(cy.rgb, vec3(0.299, 0.587, 0.114));
        float lumaZ = dot(cz.rgb, vec3(0.299, 0.587, 0.114));
        vec3 triBump = vec3(lumaX - 0.5, lumaY - 0.5, lumaZ - 0.5) * 0.22;
        N = normalize(vec3(N.xy + triBump.xy, abs(N.z) + 0.001) * vec3(1.0, 1.0, sign(N.z + 1e-5)));
    } else {
        texColor = texture(texSamplers[nonuniformEXT(texIdx)], useUV);
    }

    // [FIX-36] Per-Material Alpha-Cutout (Bit 8 = MAT_FLAG_ALPHA_CUTOUT, Bits 16..23 = alphaCutoff 0..255)
    bool alphaCutoutEnabled = ((fragReflFlags & 0x100u) != 0u);
    if (alphaCutoutEnabled && texIdx > 0u) {
        uint cutoffByte = (fragReflFlags >> 16u) & 0xFFu;
        float cutoff = (cutoffByte > 0u) ? (float(cutoffByte) / 255.0) : 0.5;
        if (texColor.a < cutoff) {
            discard;
        }
    }

    vec3  albedo    = pow(max(fragColor, vec3(0.0)), vec3(2.2)) * texColor.rgb;
    float metallic  = clamp(fragPbrParams.x, 0.0, 1.0);
    float roughness = clamp(fragPbrParams.y, 0.02, 1.0);
    float emissive  = max(fragPbrParams.z, 0.0);
    float clearCoat = ((fragReflFlags & (1u << 10)) != 0u) ? clamp(fragAdvPbr.x, 0.0, 1.0) : 0.0;
    float sheenStr  = ((fragReflFlags & (1u << 11)) != 0u) ? clamp(fragAdvPbr.y, 0.0, 1.0) : 0.0;
    float iridStr   = ((fragReflFlags & (1u << 12)) != 0u) ? clamp(fragAdvPbr.z, 0.0, 1.0) : 0.0;
    float reflStr   = float(fragReflFlags & 0xFFu) * 0.01;

    // 3. [FIX-56] Per-Material Special Visual & Stylistic FX (Bits 24..27: 1..5)
    uint fxMode = (fragReflFlags >> 24u) & 0xFu;
    if (fxMode > 0u) {
        vec3  fxCol  = unpackUnorm4x8(floatBitsToUint(fragSpecialFx.w)).rgb;
        float p0     = fragSpecialFx.x;
        float p1     = max(fragSpecialFx.y, 0.01);
        float fxSpd  = fragSpecialFx.z;
        float ndv    = clamp(dot(N, V), 0.0, 1.0);
        float fres   = pow(1.0 - ndv, 3.0);

        if (fxMode == 1u) {
            // [1] DISSOLVE / BURN: 3D fBM procedural noise + molten emissive burn rim
            float n = FBM3D(fragPos * 2.4 + vec3(0.0, 0.0, ubo.time * fxSpd * 0.15));
            float thresh = clamp(p0, 0.0, 1.0);
            if (n < thresh) discard;
            float edge = 1.0 - smoothstep(thresh, thresh + clamp(p1, 0.01, 0.25), n);
            albedo = mix(albedo, fxCol, edge * 0.85);
            emissive = max(emissive, edge * 8.5);
        } else if (fxMode == 2u) {
            // [2] HOLOGRAM / SCANLINE: Fresnel silhouette + animated horizontal scanlines + subtle glitch
            float freq = max(p0 * 48.0, 8.0);
            float scan = 0.55 + 0.45 * sin(fragPos.z * freq - ubo.time * fxSpd * 4.5);
            float glitch = step(0.94, fract(sin(floor(ubo.time * 6.0) * 91.7 + floor(fragPos.z * 6.0) * 17.3) * 43758.5));
            float holoMask = clamp(fres * 1.15 + scan * 0.35 + glitch * 0.4, 0.15, 1.5);
            albedo = mix(albedo * 0.25, fxCol, 0.88);
            emissive = max(emissive, holoMask * (2.2 + p1 * 4.0));
            roughness = 0.25;
        } else if (fxMode == 3u) {
            // [3] FORCE FIELD / ENERGY SHIELD: Voronoi hexagonal cell grid + Fresnel rim pulse
            float cellScale = max(p0 * 10.0, 2.0);
            vec2 hexUV = (fragPos.xy + vec2(fragPos.z * 0.65, -fragPos.z * 0.45)) * cellScale;
            float vorEdge = 1.0 - smoothstep(0.02, 0.11, VoronoiEdge2D(hexUV));
            float pulse = 0.72 + 0.28 * sin(ubo.time * fxSpd * 3.0 - fragPos.z * 4.0);
            float shield = clamp(fres * 1.35 + vorEdge * 0.65, 0.08, 1.6) * pulse;
            albedo = mix(albedo * 0.2, fxCol, 0.90);
            emissive = max(emissive, shield * (2.4 + p1 * 5.0));
            roughness = 0.12;
        } else if (fxMode == 4u) {
            // [4] X-RAY SILHOUETTE: View-angle Fresnel rim glow
            float xrPow = clamp(1.0 + p0 * 5.0, 1.0, 6.0);
            float xr = pow(1.0 - ndv, xrPow);
            albedo = mix(vec3(0.02, 0.03, 0.05), fxCol, xr);
            emissive = max(emissive, xr * (3.5 + p1 * 6.0));
            roughness = 0.3;
        } else if (fxMode == 5u) {
            // [5] GLASS / REFRACTION DISPERSION: High clear coat + Snell Fresnel chromatic edge tint
            float ior = clamp(1.0 + p0 * 1.4, 1.05, 2.4);
            float f0 = pow((ior - 1.0) / (ior + 1.0), 2.0);
            float fGlass = f0 + (1.0 - f0) * pow(1.0 - ndv, 5.0);
            vec3 dispTint = vec3(1.0 + fGlass * 0.18, 1.0, 1.0 + fGlass * 0.32);
            albedo = mix(albedo * 0.35 + fxCol * 0.35, dispTint, clamp(fGlass * 0.85, 0.0, 0.92));
            roughness = min(roughness, 0.06);
            clearCoat = max(clearCoat, 0.95);
            iridStr   = max(iridStr, 0.45);
            reflStr   = max(reflStr, 1.45);
        }
    }

    // Pack per-material ClearCoat(4b) + CharlieSheen(3b) + ThinFilmIridescence(3b) into exact FP16 integer outPosition.w
    uint cc4   = uint(clamp(clearCoat, 0.0, 1.0) * 15.0 + 0.5) & 0xFu;
    uint sh3   = uint(clamp(sheenStr,  0.0, 1.0) *  7.0 + 0.5) & 0x7u;
    uint ir3   = uint(clamp(iridStr,   0.0, 1.0) *  7.0 + 0.5) & 0x7u;
    uint advCode = cc4 | (sh3 << 4u) | (ir3 << 7u);

    outPosition = vec4(fragPos, 1.0 + float(advCode));
    outNormal   = vec4(N, reflStr);
    outAlbedo   = vec4(clamp(albedo, 0.0, 1.0), 1.0);
    outMaterial = vec4(metallic, roughness, 1.0, clamp(emissive / 32.0, 0.0, 1.0));

    vec2 currNDC = currClipPos.xy / currClipPos.w;
    vec2 prevNDC = prevClipPos.xy / prevClipPos.w;
    outVelocity = vec4((currNDC - prevNDC) * 0.5, 0.0, 0.0);
}
