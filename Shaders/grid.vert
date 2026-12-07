#version 450

// [FIX-24] True Infinite Analytical fwidth() Multi-LOD World Grid (Camera-Following Ray-Plane Quad)
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 prevView;
    mat4 prevProj;
    vec3 viewPos;
    float time;
    float deltaTime;
} ubo;

layout(location = 0) out vec3 nearPoint;
layout(location = 1) out vec3 farPoint;
layout(location = 2) out vec3 outViewPos;
layout(location = 3) out mat4 outViewProj;

// Fullscreen clip-space quad (6 vertices, zero vertex buffer)
const vec2 kQuadPos[6] = vec2[](
    vec2( 1.0,  1.0), vec2(-1.0, -1.0), vec2(-1.0,  1.0),
    vec2(-1.0, -1.0), vec2( 1.0,  1.0), vec2( 1.0, -1.0)
);

vec3 unprojectPoint(vec2 ndc, float z, mat4 invVP) {
    vec4 wp = invVP * vec4(ndc, z, 1.0);
    return wp.xyz / wp.w;
}

void main() {
    vec2 p = kQuadPos[gl_VertexIndex];
    mat4 vp    = ubo.proj * ubo.view;
    mat4 invVP = inverse(vp);

    nearPoint  = unprojectPoint(p, 0.0, invVP); // Vulkan near plane z = 0.0
    farPoint   = unprojectPoint(p, 1.0, invVP); // Vulkan far plane  z = 1.0
    outViewPos = ubo.viewPos;
    outViewProj = vp;

    gl_Position = vec4(p, 0.0, 1.0);
}
