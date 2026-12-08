#version 450

layout(location = 0) in vec2 fragUV;
layout(location = 1) in vec4 fragColor;
layout(location = 2) in float fragAge;
layout(location = 3) flat in vec2 fragNearFar;

// [FIX-35] Custom Particle Sprite / Flipbook Texture + GBuffer Scene Depth Occlusion
layout(set = 1, binding = 1) uniform sampler2D uParticleTex;
layout(set = 1, binding = 2) uniform sampler2D uSceneDepth;

layout(push_constant) uniform VFXRenderPush {
    vec4 flipbookAndFlags; // x=cols, y=rows, z=useCustomTex(0/1), w=blendMode(0=Add,1=Alpha)
    vec4 midColorAndRot;   // rgb=HDR midColor, w=rotationSpeedRad
    vec4 depthSoftness;    // x=depthTestEnabled(0/1), y=softFadeDist, z=flipbookSpeed, w=alphaScale
} pc;

layout(location = 0) out vec4 outColor;

/* [OLD CODE - Fixed procedural additive-only dot without depth test or custom texture]
void main() {
    float r2 = dot(fragUV, fragUV);
    if (r2 > 1.0) discard;

    // Hot glowing core + soft radial halo (triggers ACES HDR Bloom naturally!)
    float core = exp(-r2 * 5.2);
    float halo = pow(max(0.0, 1.0 - r2), 2.0) * 0.45;
    float intensity = (core + halo) * fragColor.a;

    outColor = vec4(fragColor.rgb * intensity, intensity);
}
*/

float linearizeDepth(float d, float zn, float zf) {
    return (zn * zf) / max(1e-4, zf - d * (zf - zn));
}

vec4 sampleFlipbook(vec2 uv, float age) {
    float cols = max(1.0, floor(pc.flipbookAndFlags.x + 0.5));
    float rows = max(1.0, floor(pc.flipbookAndFlags.y + 0.5));
    float totalFrames = cols * rows;
    if (totalFrames <= 1.5) {
        return texture(uParticleTex, uv);
    }

    float speed = max(0.05, pc.depthSoftness.z);
    float normT = (speed > 1.001) ? fract(age * speed) : clamp(age * speed, 0.0, 0.9999);
    float frameF = normT * totalFrames;
    float idx0   = floor(frameF);
    float idx1   = mod(idx0 + 1.0, totalFrames);
    float blendF = fract(frameF);

    vec2 cellSize = vec2(1.0 / cols, 1.0 / rows);
    vec2 cell0 = vec2(mod(idx0, cols), floor(idx0 / cols));
    vec2 cell1 = vec2(mod(idx1, cols), floor(idx1 / cols));

    vec2 uv0 = (cell0 + uv) * cellSize;
    vec2 uv1 = (cell1 + uv) * cellSize;
    return mix(texture(uParticleTex, uv0), texture(uParticleTex, uv1), blendF);
}

void main() {
    float depthFade = 1.0;
    if (pc.depthSoftness.x > 0.5) {
        ivec2 depthSize = textureSize(uSceneDepth, 0);
        if (depthSize.x > 4 && depthSize.y > 4) {
            ivec2 px = clamp(ivec2(gl_FragCoord.xy), ivec2(0), depthSize - ivec2(1));
            float sceneDepth = texelFetch(uSceneDepth, px, 0).r;
            // Strict opaque geometry occlusion (particles behind walls/objects never bleed through!)
            if (gl_FragCoord.z > sceneDepth + 1e-4) {
                discard;
            }
            // Optional soft particle fade near opaque intersections
            float softRange = pc.depthSoftness.y;
            if (softRange > 0.005 && sceneDepth < 0.9999) {
                float zn = max(0.01, fragNearFar.x);
                float zf = max(zn + 1.0, fragNearFar.y);
                float linScene = linearizeDepth(sceneDepth, zn, zf);
                float linPart  = linearizeDepth(gl_FragCoord.z, zn, zf);
                depthFade = smoothstep(0.0, softRange, max(0.0, linScene - linPart));
            }
        }
    }

    bool useCustomTex = (pc.flipbookAndFlags.z > 0.5);
    bool isAlphaBlend = (pc.flipbookAndFlags.w > 0.5);

    if (useCustomTex) {
        vec4 tex = sampleFlipbook(fragUV, fragAge);
        float alpha = clamp(tex.a * fragColor.a * depthFade, 0.0, 1.0);
        if (alpha < 0.004) discard;

        if (isAlphaBlend) {
            outColor = vec4(tex.rgb * fragColor.rgb, alpha);
        } else {
            outColor = vec4(tex.rgb * fragColor.rgb * alpha, alpha);
        }
    } else {
        vec2 centered = fragUV * 2.0 - 1.0;
        float r2 = dot(centered, centered);
        if (r2 > 1.0) discard;

        if (isAlphaBlend) {
            // Soft volumetric puff for smoke/dust/mist in Alpha Blend mode
            float puff = pow(max(0.0, 1.0 - r2), 1.65);
            float alpha = clamp(puff * fragColor.a * depthFade, 0.0, 1.0);
            if (alpha < 0.004) discard;
            outColor = vec4(fragColor.rgb, alpha);
        } else {
            // Hot glowing core + soft radial halo (triggers ACES HDR Bloom naturally!)
            float core = exp(-r2 * 5.2);
            float halo = pow(max(0.0, 1.0 - r2), 2.0) * 0.45;
            float intensity = (core + halo) * fragColor.a * depthFade;
            if (intensity < 0.002) discard;
            outColor = vec4(fragColor.rgb * intensity, intensity);
        }
    }
}
