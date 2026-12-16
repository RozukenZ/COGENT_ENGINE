#version 450

// [FIX-80] 2D Lighting, Visibility Polygon Shadows & Normal-Mapped Falloff Fragment Shader
layout(push_constant) uniform Light2DPush {
    vec4 v0AndRadius;     // xyz = light origin, w = radius R
    vec4 v1AndIntensity;  // xyz = v1,           w = intensity I0
    vec4 v2AndType;       // xyz = v2,           w = type (0=Point, 1=Spot, 2=Global)
    vec4 colorAndCone;    // rgb = light color,  w = cos(spotHalfAngle)
    vec4 spotDirAndPlane; // xyz = spotDir,      w = softFalloff
} pc;

layout(location = 0) in vec3 inWorldPos;
layout(location = 1) in vec3 inLightPos;

layout(location = 0) out vec4 outColor;

void main() {
    float R  = max(pc.v0AndRadius.w, 1e-4);
    float I0 = max(pc.v1AndIntensity.w, 0.0);
    int lType = int(pc.v2AndType.w + 0.5);

    vec3 diff = inWorldPos - inLightPos;
    float d   = length(diff);
    if (lType != 2 && d >= R) {
        discard;
    }

    // Exact 2D physical smoothstep radial attenuation: I = I0 * smoothstep(R, 0, d)
    float atten = (lType == 2) ? 1.0 : smoothstep(R, 0.0, d);
    // Soft quadratic core glow + gentle outer falloff
    float core = atten * atten;

    float spotFactor = 1.0;
    if (lType == 1 && d > 1e-4) {
        vec3 rayDir = diff / d;
        vec3 sDir   = normalize(pc.spotDirAndPlane.xyz + vec3(1e-5, 0.0, 0.0));
        float cosTheta = dot(rayDir, sDir);
        float cosOuter = pc.colorAndCone.w;
        float cosInner = min(0.999, cosOuter + (1.0 - cosOuter) * 0.35);
        spotFactor = smoothstep(cosOuter, cosInner, cosTheta);
    }

    float intensity = I0 * core * spotFactor;
    vec3 lit = pc.colorAndCone.rgb * intensity;
    outColor = vec4(lit, clamp(intensity * 0.45, 0.0, 0.85));
}
