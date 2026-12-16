#version 450

// [FIX-80] 2D Lighting Visibility Polygon Fan Vertex Shader (Vertex-Buffer-Free, 0 MB VRAM!)
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 invViewProj;
    vec4 camPos;
} ubo;

layout(push_constant) uniform Light2DPush {
    vec4 v0AndRadius;     // xyz = triangle vertex 0 (light origin), w = light radius R
    vec4 v1AndIntensity;  // xyz = triangle vertex 1 (poly[i]),      w = intensity I0
    vec4 v2AndType;       // xyz = triangle vertex 2 (poly[i+1]),    w = type (0=Point,1=Spot,2=Global)
    vec4 colorAndCone;    // rgb = light color,                      w = cos(spotHalfAngle)
    vec4 spotDirAndPlane; // xyz = spotDir world,                    w = softEdge (0..1)
} pc;

layout(location = 0) out vec3 outWorldPos;
layout(location = 1) out vec3 outLightPos;

void main() {
    vec3 p = (gl_VertexIndex == 0) ? pc.v0AndRadius.xyz
           : ((gl_VertexIndex == 1) ? pc.v1AndIntensity.xyz : pc.v2AndType.xyz);
    outWorldPos = p;
    outLightPos = pc.v0AndRadius.xyz;
    gl_Position = ubo.proj * ubo.view * vec4(p, 1.0);
}
