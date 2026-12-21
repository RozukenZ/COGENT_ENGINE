#version 450

// INPUT: Must match C++ Vertex struct (pos, color, normal, texCoord, boneIndices, boneWeights)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec2 inTexCoord;
layout(location = 4) in ivec4 inBoneIndices; // [FIX-41] Up to 4 bone influences
layout(location = 5) in vec4  inBoneWeights; // [FIX-41] Normalized weights summing to 1.0

// OUTPUT to Fragment Shader
layout(location = 0) out vec3 fragPos;
layout(location = 1) out vec3 fragColor;
layout(location = 2) out vec3 fragNormal;
layout(location = 3) out vec2 fragTexCoord;
layout(location = 4) out vec4 currClipPos;
layout(location = 5) out vec4 prevClipPos;
layout(location = 6) out vec4 fragPbrParams;
layout(location = 7) flat out uint fragAlbedoTexIdx;
layout(location = 8) flat out uint fragReflFlags;
layout(location = 9) flat out vec4 fragAdvPbr;    // [FIX-56] x=clearCoat, y=sheen, z=iridescence, w=triplanarScale
layout(location = 10) flat out vec4 fragSpecialFx; // [FIX-56] x=fxParam0, y=fxParam1, z=pomScale/speed, w=packedFxRGB8

// UBO Camera (Set 0) - Must match C++ CameraUBO struct exactly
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
    float _pad3;
} ubo;

// [PHASE 1 / FIX-56] GPU Instancing SSBO (Set 1, Binding 1) - Must match C++ GPUInstanceData (208 bytes)
struct GPUInstanceData {
    mat4  model;
    mat4  prevModel;
    vec4  color;
    vec4  pbrParams;       // x=metallic, y=roughness, z=emissive, w=objectId
    uvec4 materialData;    // x=materialId, y=albedoTexIdx, z=(skinSlot<<16)|normalTexIdx, w=flags
    vec4  advPbrParams;    // [FIX-56] x=clearCoat, y=sheenStr, z=iridStr, w=triplanarScale
    vec4  specialFxParams; // [FIX-56] x=fxParam0, y=fxParam1, z=pomScale/fxSpeed, w=packedFxRGB8
};

layout(std430, set = 1, binding = 1) readonly buffer InstanceSSBO {
    GPUInstanceData instances[];
} instanceBuf;

// [FIX-41 / FIX-102] GPU Linear Blend / Dual Quaternion Skinning Bone Palette SSBO (Set 1, Binding 2: 512 mat4s per actor slot)
layout(std430, set = 1, binding = 2) readonly buffer BonePaletteSSBO {
    mat4 bones[];
} boneBuf;

// [FIX-93] GPU Dual Quaternion Skinning helpers (Kavan et al., ACM TOG 2008)
vec4 mat3ToQuat(mat3 m) {
    float tr = m[0][0] + m[1][1] + m[2][2];
    vec4 q;
    if (tr > 0.0) {
        float s = sqrt(tr + 1.0) * 2.0;
        q = vec4((m[1][2] - m[2][1]) / s, (m[2][0] - m[0][2]) / s, (m[0][1] - m[1][0]) / s, 0.25 * s);
    } else if ((m[0][0] > m[1][1]) && (m[0][0] > m[2][2])) {
        float s = sqrt(1.0 + m[0][0] - m[1][1] - m[2][2]) * 2.0;
        q = vec4(0.25 * s, (m[1][0] + m[0][1]) / s, (m[2][0] + m[0][2]) / s, (m[1][2] - m[2][1]) / s);
    } else if (m[1][1] > m[2][2]) {
        float s = sqrt(1.0 + m[1][1] - m[0][0] - m[2][2]) * 2.0;
        q = vec4((m[1][0] + m[0][1]) / s, 0.25 * s, (m[2][1] + m[1][2]) / s, (m[2][0] - m[0][2]) / s);
    } else {
        float s = sqrt(1.0 + m[2][2] - m[0][0] - m[1][1]) * 2.0;
        q = vec4((m[2][0] + m[0][2]) / s, (m[2][1] + m[1][2]) / s, 0.25 * s, (m[0][1] - m[1][0]) / s);
    }
    return normalize(q);
}

void mat4ToDualQuat(mat4 bm, out vec4 qReal, out vec4 qDual) {
    vec3 c0 = bm[0].xyz; float l0 = length(c0); if (l0 > 1e-5) c0 /= l0;
    vec3 c1 = bm[1].xyz; float l1 = length(c1); if (l1 > 1e-5) c1 /= l1;
    vec3 c2 = bm[2].xyz; float l2 = length(c2); if (l2 > 1e-5) c2 /= l2;
    qReal = mat3ToQuat(mat3(c0, c1, c2));
    vec3 t = bm[3].xyz;
    qDual = 0.5 * vec4(cross(t, qReal.xyz) + t * qReal.w, -dot(t, qReal.xyz));
}

/* [OLD CODE] Per-object push constants replaced by GPU Instancing SSBO:
layout(push_constant) uniform PushConsts {
    mat4 model;
    mat4 prevModel;
    vec4 color;
    int id;
    float metallic;
    float roughness;
    float emissive;
} push;
*/

void main() {
    GPUInstanceData inst = instanceBuf.instances[gl_InstanceIndex];

    // [FIX-41 / FIX-93] 4-Bone GPU Skinning: Linear Blend Skinning (LBS) OR Dual Quaternion Skinning (DQS)!
    vec3 localPos = inPosition;
    vec3 localNrm = inNormal;
    bool useDQS   = (inst.materialData.z & 0x80000000u) != 0u;
    uint skinSlot = ((inst.materialData.z >> 16u) & 0x7FFFu);
    if (skinSlot > 0u) {
        float wSum = inBoneWeights.x + inBoneWeights.y + inBoneWeights.z + inBoneWeights.w;
        if (wSum > 0.001) {
            // [OLD CODE] uint baseBone = skinSlot * 256u;
            uint baseBone = skinSlot * 512u;
            if (useDQS) {
                vec4 bReal = vec4(0.0);
                vec4 bDual = vec4(0.0);
                vec4 refReal = vec4(0.0, 0.0, 0.0, 1.0);
                bool hasRef = false;
                ivec4 bi = inBoneIndices;
                vec4  bw = inBoneWeights;
                for (int k = 0; k < 4; ++k) {
                    if (bi[k] >= 0 && bw[k] > 0.0) {
                        vec4 qr, qd;
                        // [OLD CODE] mat4ToDualQuat(boneBuf.bones[baseBone + min(uint(bi[k]), 255u)], qr, qd);
                        mat4ToDualQuat(boneBuf.bones[baseBone + min(uint(bi[k]), 511u)], qr, qd);
                        float sgn = 1.0;
                        if (!hasRef) { refReal = qr; hasRef = true; }
                        else if (dot(refReal, qr) < 0.0) { sgn = -1.0; }
                        bReal += qr * (bw[k] * sgn);
                        bDual += qd * (bw[k] * sgn);
                    }
                }
                float rLen = length(bReal);
                if (rLen > 1e-5) {
                    bReal /= rLen;
                    bDual /= rLen;
                    vec3 rotP = inPosition + 2.0 * cross(bReal.xyz, cross(bReal.xyz, inPosition) + bReal.w * inPosition);
                    vec3 tr   = 2.0 * (bReal.w * bDual.xyz - bDual.w * bReal.xyz + cross(bReal.xyz, bDual.xyz));
                    localPos  = rotP + tr;
                    vec3 rotN = inNormal + 2.0 * cross(bReal.xyz, cross(bReal.xyz, inNormal) + bReal.w * inNormal);
                    float nLen = length(rotN);
                    localNrm  = (nLen > 1e-5) ? (rotN / nLen) : inNormal;
                }
            } else {
                mat4 skinMat = mat4(0.0);
                // [OLD CODE] clamped to 255u
                if (inBoneIndices.x >= 0 && inBoneWeights.x > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.x), 511u)] * inBoneWeights.x;
                if (inBoneIndices.y >= 0 && inBoneWeights.y > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.y), 511u)] * inBoneWeights.y;
                if (inBoneIndices.z >= 0 && inBoneWeights.z > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.z), 511u)] * inBoneWeights.z;
                if (inBoneIndices.w >= 0 && inBoneWeights.w > 0.0) skinMat += boneBuf.bones[baseBone + min(uint(inBoneIndices.w), 511u)] * inBoneWeights.w;
                localPos = (skinMat * vec4(inPosition, 1.0)).xyz;
                vec3 sn = mat3(skinMat) * inNormal;
                float snLen = length(sn);
                localNrm = (snLen > 1e-5) ? (sn / snLen) : inNormal;
            }
        }
    }

    // [OLD CODE] vec4 worldPos = inst.model * vec4(inPosition, 1.0);
    // [OLD CODE] vec4 prevWorldPos = inst.prevModel * vec4(inPosition, 1.0);
    vec4 worldPos = inst.model * vec4(localPos, 1.0);
    vec4 prevWorldPos = inst.prevModel * vec4(localPos, 1.0);
    
    fragPos = worldPos.xyz;
    fragColor = inst.color.rgb * inColor;
    // Inverse-transpose keeps normals correct under non-uniform scaling
    fragNormal = transpose(inverse(mat3(inst.model))) * localNrm;
    fragTexCoord = inTexCoord;
    fragPbrParams = inst.pbrParams;
    fragAlbedoTexIdx = inst.materialData.y;
    fragReflFlags = inst.materialData.w;
    fragAdvPbr = inst.advPbrParams;
    fragSpecialFx = inst.specialFxParams;

    // [OLD BUG] currClipPos used jittered ubo.proj while prevClipPos used unjittered ubo.prevProj,
    // causing non-zero motion vectors on stationary objects and TAA smearing!
    // currClipPos = ubo.proj * ubo.view * worldPos;
    // prevClipPos = ubo.prevProj * ubo.prevView * prevWorldPos;
    // gl_Position = currClipPos;
    vec4 viewPos = ubo.view * worldPos;
    vec4 jitteredClip = ubo.proj * viewPos;
    gl_Position = jitteredClip;

    // Remove projection jitter from currClipPos so static geometry has exact (0,0) motion vector
    currClipPos = jitteredClip;
    currClipPos.xy -= vec2(ubo.jitterX, ubo.jitterY) * viewPos.z;
    prevClipPos = ubo.prevProj * ubo.prevView * prevWorldPos;
}