#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec2 inTexCoord;
layout(location = 4) in ivec4 inBoneIndices; // [FIX-41]
layout(location = 5) in vec4  inBoneWeights; // [FIX-41]

struct GPUInstanceData {
    mat4  model;
    mat4  prevModel;
    vec4  color;
    vec4  pbrParams;
    uvec4 materialData;
    vec4  advPbrParams;    // [FIX-56] 208-byte std430 stride parity
    vec4  specialFxParams; // [FIX-56]
};

// Bound from CogentEngine's shared Instance/Material descriptor set (binding 1 = InstanceSSBO, binding 2 = BonePaletteSSBO)
layout(std430, set = 0, binding = 1) readonly buffer InstanceSSBO {
    GPUInstanceData instances[];
} instanceBuf;

layout(std430, set = 0, binding = 2) readonly buffer BonePaletteSSBO {
    mat4 bones[];
} boneBuf;

layout(push_constant) uniform ShadowPush {
    mat4 cascadeViewProj;
} pc;

void main() {
    GPUInstanceData inst = instanceBuf.instances[gl_InstanceIndex];
    vec3 localPos = inPosition;

    // [FIX-41] 4-Bone GPU Linear Blend Skinning for accurate animated shadows!
    uint skinSlot = (inst.materialData.z >> 16u);
    if (skinSlot > 0u) {
        float wSum = inBoneWeights.x + inBoneWeights.y + inBoneWeights.z + inBoneWeights.w;
        if (wSum > 0.001) {
            uint baseBone = skinSlot * 256u;
            mat4 skinMat = mat4(0.0);
            if (inBoneIndices.x >= 0 && inBoneWeights.x > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.x), 255u)] * inBoneWeights.x;
            if (inBoneIndices.y >= 0 && inBoneWeights.y > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.y), 255u)] * inBoneWeights.y;
            if (inBoneIndices.z >= 0 && inBoneWeights.z > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.z), 255u)] * inBoneWeights.z;
            if (inBoneIndices.w >= 0 && inBoneWeights.w > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.w), 255u)] * inBoneWeights.w;
            localPos = (skinMat * vec4(inPosition, 1.0)).xyz;
        }
    }

    // [OLD CODE] gl_Position = pc.cascadeViewProj * instanceBuf.instances[gl_InstanceIndex].model * vec4(inPosition, 1.0);
    gl_Position = pc.cascadeViewProj * inst.model * vec4(localPos, 1.0);
}
