#version 450

// ============================================================================
// [FIX-61] DEFERRED DECAL BOX VERTEX SHADER (Screen-Space G-Buffer Projection)
// ============================================================================
layout(location = 0) in vec3 inPosition;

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
    float viewportShadingMode;
    vec3 lightDirection;
    float _pad4;
    vec3 lightColor;
    float lightIntensity;
    uvec4 gridDimensions;
    vec2 screenDimensions;
    float zNear;
    float zFar;
} ubo;

layout(push_constant) uniform DecalPC {
    mat4 model;
    mat4 invModel;
} decal;

layout(location = 0) out vec4 fragClipPos;

void main() {
    vec4 clipPos = ubo.proj * ubo.view * decal.model * vec4(inPosition, 1.0);
    fragClipPos = clipPos;
    gl_Position = clipPos;
}
