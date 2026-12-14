#version 450

// ============================================================================
// [FIX-61] DEFERRED DECAL BOX FRAGMENT SHADER (BulletHole / Cracks / Scorch / Stripe)
// Reconstructs world position from G-Buffer Position & projects into Decal Box [-0.5, 0.5]^3
// ============================================================================
layout(location = 0) in vec4 fragClipPos;
layout(location = 0) out vec4 outColor;

layout(set = 1, binding = 0) uniform sampler2D samplerPosition;
layout(set = 1, binding = 1) uniform sampler2D samplerNormal;

layout(set = 1, binding = 2) uniform DecalParamsUBO {
    mat4 invModel;
    vec4 albedoAndOpacity; // rgb = albedo, a = opacity
    vec4 params;           // x = shapeType (0..3), y = roughness, z = fadeAngleCos, w = time
} decalParams;

void main() {
    vec2 ndc = fragClipPos.xy / max(fragClipPos.w, 1e-5);
    vec2 uv  = ndc * 0.5 + 0.5;
    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) discard;

    vec4 posSample = texture(samplerPosition, uv);
    vec3 worldPos  = posSample.xyz;
    vec3 worldNrm  = texture(samplerNormal, uv).xyz;
    if (length(worldNrm) < 0.01) discard;

    // Transform G-Buffer world position into Decal local cube [-0.5, 0.5]^3
    vec3 localPos = (decalParams.invModel * vec4(worldPos, 1.0)).xyz;
    if (abs(localPos.x) > 0.5 || abs(localPos.y) > 0.5 || abs(localPos.z) > 0.5) {
        discard;
    }

    vec2 decalUV = localPos.xy + 0.5; // [0..1] across projection face
    vec2 centered = decalUV * 2.0 - 1.0;
    float r = length(centered);
    int kind = int(decalParams.params.x + 0.5);

    float mask = 0.0;
    vec3 col = decalParams.albedoAndOpacity.rgb;
    if (kind == 0) {
        // Bullet Hole / Crater
        float core = 1.0 - smoothstep(0.16, 0.32, r);
        float ring = (1.0 - smoothstep(0.30, 0.68, r)) * 0.65;
        mask = max(core, ring);
        col = mix(col * 0.35, vec3(0.04, 0.04, 0.05), core);
    } else if (kind == 1) {
        // Surface Cracks (radial fractures)
        float ang = atan(centered.y, centered.x);
        float spokes = abs(sin(ang * 5.0 + sin(r * 12.0) * 0.6));
        float crack = smoothstep(0.92, 0.99, spokes) * (1.0 - smoothstep(0.2, 0.95, r));
        mask = clamp(crack + (1.0 - smoothstep(0.0, 0.18, r)), 0.0, 1.0);
    } else if (kind == 2) {
        // Mud / Scorch / Splatter
        float edge = 1.0 - smoothstep(0.35, 0.92, r + 0.14 * sin(centered.x * 11.0) * cos(centered.y * 9.0));
        mask = clamp(edge, 0.0, 1.0);
    } else {
        // Hazard / Warning Stripe
        float stripe = step(0.5, fract((decalUV.x + decalUV.y) * 5.0));
        float boxFade = 1.0 - smoothstep(0.42, 0.50, max(abs(localPos.x), abs(localPos.y)));
        mask = boxFade * (0.55 + 0.45 * stripe);
        col = mix(vec3(0.08, 0.08, 0.09), col, stripe);
    }

    float zFade = 1.0 - smoothstep(0.38, 0.50, abs(localPos.z));
    float alpha = clamp(mask * zFade * decalParams.albedoAndOpacity.a, 0.0, 1.0);
    if (alpha < 0.01) discard;

    outColor = vec4(col, alpha);
}
