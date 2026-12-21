#version 450

// [FIX-49] Dedicated Isolated 3D Model Preview Stage Vertex Shader
// Matches C++ Vertex struct (pos, color, normal, texCoord, boneIndices, boneWeights)
layout(location = 0) in vec3  inPosition;
layout(location = 1) in vec3  inColor;
layout(location = 2) in vec3  inNormal;
layout(location = 3) in vec2  inTexCoord;
layout(location = 4) in ivec4 inBoneIndices;
layout(location = 5) in vec4  inBoneWeights;

layout(location = 0) out vec3 fragWorldPos;
layout(location = 1) out vec3 fragNormal;
layout(location = 2) out vec2 fragTexCoord;
layout(location = 3) out vec3 fragVertColor;

// Set 0, Binding 0: Isolated Studio Bone Palette SSBO ([FIX-102] 512 mat4s — decoupled from main 3D scene!)
layout(std430, set = 0, binding = 0) readonly buffer StudioBoneSSBO {
    // [OLD CODE] mat4 bones[256];
    mat4 bones[512];
} studioBones;

// 128-byte Push Constant (strictly within Vulkan 128B minimum guarantee)
layout(push_constant) uniform PreviewPC {
    mat4  mvp;         // 64B: proj * view * modelOrigin
    vec4  camPosShade; // 16B: xyz = studioCamPos, w = shadeMode (0=Clay, 1=Lit, 2=Tex)
    vec4  baseColor;   // 16B: rgba tint
    vec4  matParams;   // 16B: x=metallic, y=roughness, z=alphaCutoff, w=useSkinning (0 or 1)
    uvec4 texFlags;    // 16B: x=albedoTexIdx, y=alphaCutoutFlag, z=isGridPass (0 or 1), w=floatBitsToUint(zOffset)
} pc;

void main() {
    vec3 localPos = inPosition;
    vec3 localNrm = inNormal;

    // 4-Bone GPU Linear Blend Skinning from isolated Studio bone palette
    if (pc.texFlags.z == 0u && pc.matParams.w > 0.5) {
        float wSum = inBoneWeights.x + inBoneWeights.y + inBoneWeights.z + inBoneWeights.w;
        if (wSum > 0.001) {
            mat4 skinMat = mat4(0.0);
            // [OLD CODE] clamped to 255u
            if (inBoneIndices.x >= 0 && inBoneWeights.x > 0.0) skinMat += studioBones.bones[min(uint(inBoneIndices.x), 511u)] * inBoneWeights.x;
            if (inBoneIndices.y >= 0 && inBoneWeights.y > 0.0) skinMat += studioBones.bones[min(uint(inBoneIndices.y), 511u)] * inBoneWeights.y;
            if (inBoneIndices.z >= 0 && inBoneWeights.z > 0.0) skinMat += studioBones.bones[min(uint(inBoneIndices.z), 511u)] * inBoneWeights.z;
            if (inBoneIndices.w >= 0 && inBoneWeights.w > 0.0) skinMat += studioBones.bones[min(uint(inBoneIndices.w), 511u)] * inBoneWeights.w;
            localPos = (skinMat * vec4(inPosition, 1.0)).xyz;
            vec3 sn = mat3(skinMat) * inNormal;
            float snLen = length(sn);
            localNrm = (snLen > 1e-5) ? (sn / snLen) : inNormal;
        }
    }

    float zOff = uintBitsToFloat(pc.texFlags.w);
    vec3 studioPos = (pc.texFlags.z == 0u) ? (localPos + vec3(0.0, 0.0, zOff)) : localPos;

    fragWorldPos  = studioPos;
    fragNormal    = localNrm;
    fragTexCoord  = inTexCoord;
    fragVertColor = inColor;
    gl_Position   = pc.mvp * vec4(localPos, 1.0);
}
