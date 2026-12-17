#version 450

// ============================================================================
// [FIX-82] MSDF Resolution-Independent Text & Icon Fragment Shader
// Based on Viktor Chlumsky (2015) "Shape Decomposition for Multi-Channel
// Distance Fields" — preserves exact 90-degree sharp corners at any zoom!
// ============================================================================

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec4 inColor;

layout(location = 0) out vec4 outColor;

layout(set = 0, binding = 0) uniform sampler2D uMsdfAtlas;

layout(push_constant) uniform MSDFPushConstants {
    vec4  outlineColor;    // RGB + Alpha for crisp outline
    vec4  shadowColor;     // RGB + Alpha for soft drop shadow
    vec2  shadowOffsetUV;  // UV offset for drop shadow
    float pxRange;         // Atlas distance field range in texels (e.g. 4.0)
    float outlineWidth;    // Normalized outline half-width [0..0.45]
    float softness;        // Extra AA softness multiplier (default 1.0)
    float _pad0;
    float _pad1;
    float _pad2;
} pc;

float median(float r, float g, float b) {
    return max(min(r, g), min(max(r, g), b));
}

float screenPxRange(vec2 uv) {
    vec2 unitRange      = vec2(max(pc.pxRange, 1.0)) / vec2(textureSize(uMsdfAtlas, 0));
    vec2 screenTexSize  = vec2(1.0) / max(fwidth(uv), vec2(1e-6));
    return max(0.5 * dot(unitRange, screenTexSize), 1.0);
}

void main() {
    vec3 msd = texture(uMsdfAtlas, inUV).rgb;
    float sd = median(msd.r, msd.g, msd.b);

    // Dual derivative-adaptive coverage: exact screen-space AA from 0.25x to 32x zoom!
    float pxRange   = screenPxRange(inUV);
    float sdDeriv   = max(fwidth(sd), 1.0 / max(pxRange, 1.0)) * max(pc.softness, 0.5);
    float fillAlpha = clamp((sd - 0.5) / sdDeriv + 0.5, 0.0, 1.0);

    vec4 col = vec4(inColor.rgb, inColor.a * fillAlpha);

    // Optional crisp MSDF outline halo
    if (pc.outlineWidth > 0.001 && pc.outlineColor.a > 0.001) {
        float outerThresh  = max(0.05, 0.5 - clamp(pc.outlineWidth, 0.0, 0.45));
        float outlineAlpha = clamp((sd - outerThresh) / sdDeriv + 0.5, 0.0, 1.0);
        vec4  outlineLayer = vec4(pc.outlineColor.rgb, pc.outlineColor.a * outlineAlpha);
        col.rgb = mix(outlineLayer.rgb, inColor.rgb, fillAlpha);
        col.a   = max(col.a, outlineLayer.a);
    }

    // Optional soft drop shadow sampled from the same MSDF atlas
    if (pc.shadowColor.a > 0.001) {
        vec3 sMsd  = texture(uMsdfAtlas, inUV - pc.shadowOffsetUV).rgb;
        float sSd  = median(sMsd.r, sMsd.g, sMsd.b);
        float sAlp = clamp((sSd - 0.5) / (sdDeriv * 1.8) + 0.5, 0.0, 1.0) * pc.shadowColor.a;
        vec3 under = pc.shadowColor.rgb * sAlp;
        col.rgb    = col.rgb * col.a + under * (1.0 - col.a);
        col.a      = col.a + sAlp * (1.0 - col.a);
        if (col.a > 1e-4) col.rgb /= col.a;
    }

    if (col.a < 0.004) discard;
    outColor = col;
}
