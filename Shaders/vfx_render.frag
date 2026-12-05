#version 450

layout(location = 0) in vec2 fragUV;
layout(location = 1) in vec4 fragColor;

layout(location = 0) out vec4 outColor;

void main() {
    float r2 = dot(fragUV, fragUV);
    if (r2 > 1.0) discard;

    // Hot glowing core + soft radial halo (triggers ACES HDR Bloom naturally!)
    float core = exp(-r2 * 5.2);
    float halo = pow(max(0.0, 1.0 - r2), 2.0) * 0.45;
    float intensity = (core + halo) * fragColor.a;

    outColor = vec4(fragColor.rgb * intensity, intensity);
}
