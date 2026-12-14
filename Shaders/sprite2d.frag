#version 450

// [FIX-64] Batched 2D & 2.5D HD-2D Sprite / Flipbook Renderer (Fragment Shader)
layout(set = 1, binding = 0) uniform sampler2D samplerDepth;
layout(set = 1, binding = 1) uniform sampler2D samplerSprite;

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec4 inTint;
layout(location = 2) in vec4 inClipPos;
layout(location = 3) in vec4 inParams; // x=alphaCutoff, y=useProcedural, z=frameIdx, w=totalFrames

layout(location = 0) out vec4 outColor;

void main() {
    // Analytical 3D depth occlusion against GBuffer_Depth (works in both 2D & 2.5D HD-2D scenes!)
    vec2 ndc = inClipPos.xy / max(inClipPos.w, 1e-5);
    vec2 screenUV = ndc * 0.5 + 0.5;
    float fragDepth = inClipPos.z / max(inClipPos.w, 1e-5);
    if (screenUV.x >= 0.0 && screenUV.x <= 1.0 && screenUV.y >= 0.0 && screenUV.y <= 1.0) {
        float sceneDepth = texture(samplerDepth, screenUV).r;
        if (fragDepth > sceneDepth + 0.0005) {
            discard;
        }
    }

    vec4 tex = texture(samplerSprite, inUV);
    if (inParams.y > 0.5) {
        // Crisp procedural flipbook emblem when no external texture is assigned yet
        vec2 p = (inUV - 0.5) * 2.0;
        float r = length(p);
        float ring = smoothstep(0.92, 0.84, r) - smoothstep(0.68, 0.60, r);
        float pulse = 0.72 + 0.28 * sin(inParams.z * 0.9 + atan(p.y, p.x) * 3.0);
        float core = smoothstep(0.45, 0.15, r);
        float alpha = clamp(ring + core * 0.85, 0.0, 1.0);
        vec3 col = mix(vec3(0.95, 0.80, 0.30), vec3(1.0), core) * pulse;
        tex = vec4(col, alpha);
    }

    vec4 finalCol = tex * inTint;
    if (finalCol.a < inParams.x) {
        discard;
    }

    outColor = finalCol;
}
