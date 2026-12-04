#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec2 inTexCoord;

struct GPUInstanceData {
    mat4  model;
    mat4  prevModel;
    vec4  color;
    vec4  pbrParams;
    uvec4 materialData;
};

// Bound from CogentEngine's shared Instance/Material descriptor set (binding 1 = InstanceSSBO)
layout(std430, set = 0, binding = 1) readonly buffer InstanceSSBO {
    GPUInstanceData instances[];
} instanceBuf;

layout(push_constant) uniform ShadowPush {
    mat4 cascadeViewProj;
} pc;

void main() {
    // [OLD CODE] Per-object lightSpaceModel push constant replaced by GPU Instancing SSBO:
    // gl_Position = pc.lightSpaceModel * vec4(inPosition, 1.0);
    gl_Position = pc.cascadeViewProj * instanceBuf.instances[gl_InstanceIndex].model * vec4(inPosition, 1.0);
}
