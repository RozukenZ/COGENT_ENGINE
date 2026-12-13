#version 450
#extension GL_EXT_nonuniform_qualifier : require

// [FIX-49] Dedicated Isolated 3D Model Preview Stage Fragment Shader
// Renders 3-Point Studio Lit PBR / Clay / Lit + Procedural Anti-Aliased Studio Floor Grid!
layout(location = 0) in vec3 fragWorldPos;
layout(location = 1) in vec3 fragNormal;
layout(location = 2) in vec2 fragTexCoord;
layout(location = 3) in vec3 fragVertColor;

layout(location = 0) out vec4 outColor;

// Set 1, Binding 0: Shared Bindless Material Texture Array (64 slots from AssetRegistry)
layout(set = 1, binding = 0) uniform sampler2D texSamplers[64];

layout(push_constant) uniform PreviewPC {
    mat4  mvp;         // 64B
    vec4  camPosShade; // 16B: xyz = studioCamPos, w = shadeMode (0=Clay, 1=Lit, 2=Tex)
    vec4  baseColor;   // 16B
    vec4  matParams;   // 16B: x=metallic, y=roughness, z=alphaCutoff, w=useSkinning
    uvec4 texFlags;    // 16B: x=albedoTexIdx, y=alphaCutoutFlag, z=isGridPass, w=zOffsetBits
} pc;

const float PI = 3.14159265359;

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

vec3 EvalStudioLight(vec3 N, vec3 V, vec3 L, vec3 radiance, vec3 albedo, float metallic, float rough, vec3 F0) {
    float NdotL = max(dot(N, L), 0.0);
    if (NdotL <= 0.0) return vec3(0.0);
    vec3 H = normalize(V + L);
    float NdotV = max(dot(N, V), 0.001);
    float NdotH = max(dot(N, H), 0.0);
    float HdotV = max(dot(H, V), 0.0);

    float D = D_GGX(NdotH, rough);
    float G = G_SchlickGGX(NdotV, rough) * G_SchlickGGX(NdotL, rough);
    vec3  F = F0 + (1.0 - F0) * pow(1.0 - HdotV, 5.0);

    vec3 spec = (D * G * F) / max(4.0 * NdotV * NdotL, 0.001);
    vec3 kD   = (vec3(1.0) - F) * (1.0 - metallic);
    return (kD * albedo / PI + spec) * radiance * NdotL;
}

vec3 ACESFilmic(vec3 x) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}

void main() {
    // 1. PROCEDURAL STUDIO FLOOR GRID PASS (Anti-Aliased fwidth dual-scale grid + subtle radial fade)
    if (pc.texFlags.z != 0u) {
        vec2 p = fragWorldPos.xy;
        float dist = length(p);
        float fade = smoothstep(8.5, 1.8, dist);
        if (fade <= 0.002) discard;

        // Minor 0.25m & Major 1.0m lines
        vec2 gMinor = abs(fract(p * 4.0 - 0.5) - 0.5) / max(fwidth(p * 4.0), vec2(1e-4));
        float minorLine = 1.0 - min(min(gMinor.x, gMinor.y), 1.0);

        vec2 gMajor = abs(fract(p - 0.5) - 0.5) / max(fwidth(p), vec2(1e-4));
        float majorLine = 1.0 - min(min(gMajor.x, gMajor.y), 1.0);

        vec2 fw = max(fwidth(p), vec2(1e-4));
        float axisX = 1.0 - clamp(abs(p.y) / (fw.y * 1.4), 0.0, 1.0);
        float axisY = 1.0 - clamp(abs(p.x) / (fw.x * 1.4), 0.0, 1.0);

        vec3 col = vec3(0.11, 0.125, 0.155);
        col = mix(col, vec3(0.20, 0.23, 0.28), minorLine * 0.45);
        col = mix(col, vec3(0.32, 0.36, 0.43), majorLine * 0.78);
        col = mix(col, vec3(0.75, 0.28, 0.28), axisX * 0.70);
        col = mix(col, vec3(0.28, 0.68, 0.36), axisY * 0.70);

        float alpha = max(max(minorLine * 0.38, majorLine * 0.72), max(axisX, axisY) * 0.78) * fade;
        // Subtle matte stage plinth tint right under the character
        float plinth = smoothstep(2.2, 0.2, dist) * 0.18;
        outColor = vec4(col, clamp(max(alpha, plinth), 0.0, 0.92));
        return;
    }

    // 2. ISOLATED 3D MODEL PASS (3-Point Studio Lighting + Clay / Lit / Tex)
    vec3 N = normalize(fragNormal);
    if (!gl_FrontFacing) N = -N;
    vec3 V = normalize(pc.camPosShade.xyz - fragWorldPos);

    uint texIdx = min(pc.texFlags.x, 63u);
    vec4 texSample = texture(texSamplers[nonuniformEXT(texIdx)], fragTexCoord);

    // Respect per-SubMesh Fix-36 Alpha-Cutout (protects Face/Body alpha mask channels!)
    if (pc.texFlags.y != 0u && texIdx > 0u) {
        if (texSample.a < pc.matParams.z) {
            discard;
        }
    }

    int shadeMode = int(pc.camPosShade.w + 0.5); // 0=Clay, 1=Lit, 2=Tex

    if (shadeMode == 0) {
        // Clay (Unlit-style clean neutral sculpt grey for inspecting mesh topology & silhouette)
        float ndv = clamp(dot(N, V), 0.0, 1.0);
        float up  = N.z * 0.5 + 0.5;
        float clay = mix(0.22, 0.64, up * 0.55 + ndv * 0.45);
        vec3 col = vec3(clay * 0.96, clay * 0.97, clay * 1.00);
        outColor = vec4(col, 1.0);
        return;
    }

    // Lit (1) = Studio Grey + 3-Point Lights; Tex (2) = Full Texture Albedo + 3-Point Lights
    vec3 albedo = vec3(0.56);
    float metallic = 0.04;
    float rough    = 0.52;
    if (shadeMode >= 2) {
        vec3 tintLin = pow(max(pc.baseColor.rgb * fragVertColor, vec3(0.0)), vec3(2.2));
        // Note: sRGB texture view already linearizes texSample.rgb in Vulkan
        albedo   = clamp(tintLin * texSample.rgb, vec3(0.0), vec3(1.0));
        metallic = clamp(pc.matParams.x, 0.0, 1.0);
        rough    = clamp(pc.matParams.y, 0.08, 1.0);
    }

    vec3 F0 = mix(vec3(0.04), albedo, metallic);

    // Classic 3-Point Studio Rig (Z-up)
    vec3 L_key  = normalize(vec3( 0.62, -0.74, 0.80));
    vec3 L_fill = normalize(vec3(-0.82, -0.35, 0.42));
    vec3 L_rim  = normalize(vec3(-0.18,  0.92, 0.52));

    vec3 Lo = vec3(0.0);
    Lo += EvalStudioLight(N, V, L_key,  vec3(1.00, 0.96, 0.90) * 2.35, albedo, metallic, rough, F0);
    Lo += EvalStudioLight(N, V, L_fill, vec3(0.68, 0.80, 1.00) * 0.95, albedo, metallic, rough, F0);
    Lo += EvalStudioLight(N, V, L_rim,  vec3(1.00, 0.92, 0.78) * 1.25, albedo, metallic, rough, F0);

    // Soft studio hemisphere ambient bounce
    vec3 hemi = mix(vec3(0.11, 0.12, 0.15), vec3(0.32, 0.35, 0.40), N.z * 0.5 + 0.5);
    vec3 ambient = hemi * albedo * (1.0 - metallic * 0.55);

    // Subtle fresnel rim separation against dark studio slate backdrop
    float fresnel = pow(1.0 - max(dot(N, V), 0.0), 4.0);
    vec3 rimGlow  = vec3(0.28, 0.26, 0.22) * fresnel * (1.0 - rough * 0.45);

    vec3 hdr = ambient + Lo + rimGlow;
    vec3 ldr = pow(ACESFilmic(hdr), vec3(1.0 / 2.2));
    outColor = vec4(ldr, 1.0);
}
