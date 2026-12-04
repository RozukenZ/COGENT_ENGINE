#version 450

layout(set = 0, binding = 0) uniform sampler2D hdrColor;
layout(set = 0, binding = 1) uniform sampler2D bloomTexture;

layout(push_constant) uniform PushConstants {
    float exposure;
    float gamma;
} pc;

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

// ACES filmic tonemapping curve
vec3 ACESFilm(vec3 x) {
    float a = 2.51f;
    float b = 0.03f;
    float c = 2.43f;
    float d = 0.59f;
    float e = 0.14f;
    return clamp((x*(a*x+b))/(x*(c*x+d)+e), 0.0, 1.0);
}

void main() {
    vec3 hdr = texture(hdrColor, inUV).rgb;
    vec3 bloom = texture(bloomTexture, inUV).rgb;
    
    // Add bloom (subtle physically-balanced energy conservation)
    // [OLD BUG] Added 100% unscaled multi-mip additive bloom, blowing out the entire viewport to white:
    // hdr += bloom; // additive blending
    hdr += bloom * 0.07;
    
    // [OLD BUG] Dead Reinhard/exponential mapping overwritten immediately by ACESFilm,
    // AND manual gamma correction pow(1/2.2) into UNORM followed by ImGui drawing to SRGB swapchain caused DOUBLE GAMMA (washed-out image):
    // vec3 mapped = vec3(1.0) - exp(-hdr * pc.exposure);
    // mapped = ACESFilm(hdr * pc.exposure);
    // mapped = pow(mapped, vec3(1.0 / pc.gamma));

    // ACES Tonemapping (output linear to VK_FORMAT_R8G8B8A8_SRGB attachment; hardware handles sRGB encoding once)
    vec3 mapped = ACESFilm(hdr * pc.exposure);
    
    outColor = vec4(mapped, 1.0);
}
