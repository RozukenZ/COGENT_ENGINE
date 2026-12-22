#version 450

// [FIX-49 / FIX-109] Isolated 3D Model Preview Stage + Full Scene-Parity Live PiP Vertex Shader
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

// Set 0, Binding 0: Multi-Slot 512-Bone Skinning SSBO (16 slots x 512 mat4s)
// Slot 0 is used by Isolated Model Studio; Slots 0..15 support up to 16 animated characters in Live PiP!
layout(std430, set = 0, binding = 0) readonly buffer StudioBoneSSBO {
    mat4 bones[];
} studioBones;

// Set 0, Binding 1: Live Scene-Parity PiP Lighting, Shadow, Sky & ShaderStyle UBO
layout(std140, set = 0, binding = 1) uniform PipSceneUBO {
    mat4 viewProj;
    mat4 invViewProj;
    mat4 cascadeViewProj[3];
    vec4 cascadeSplits;          // x,y,z = splits, w = base bias
    vec4 cascadeTexelSizes;      // x,y,z = world texel sizes, w = shadowsEnabled (0|1)
    vec4 sunDirAndIntensity;     // xyz = sun dir (toward surface, matching ubo.lightDirection), w = intensity
    vec4 sunColorAndAmbient;     // rgb = sun color, w = ambientStrength
    vec4 skyZenithAndFogDensity; // rgb = zenith, w = fogDensity
    vec4 skyHorizonAndFogStart;  // rgb = horizon, w = fogStart
    vec4 groundAndExposure;      // rgb = ground, w = exposure
    vec4 fogColorAndMode;        // rgb = fogColor, w = bit-packed: 0=Studio, 1=ScenePiP, 2=ScenePiP+Fog
    vec4 styleModeAndCel;        // x=preset(0..5), y=celBands, z=celThreshold, w=celSmoothness
    vec4 styleShadowAndHair;     // rgb=shadowTint, w=clearCoat(1) or hairSpec
    vec4 styleRimAndFace;        // x=rimStrength, y=rimPower, z=sssWrap(1) or faceSmooth, w=packedRimRGB8
    vec4 styleOutlineAndGrade;   // x=outlineWidth, y=saturation, z=contrast, w=numLocalLights(0..8)
    vec4 localLightPosRadius[8]; // xyz=pos, w=range
    vec4 localLightColorInt[8];  // rgb=color, w=intensity
    vec4 localLightDirType[8];   // xyz=dir, w=type (1=Point, 2=Spot)
} pipUbo;

// Set 0, Binding 3: Per-Actor World Model Matrix SSBO (for Scene-Parity Live PiP world transforms & normals)
layout(std430, set = 0, binding = 3) readonly buffer PipModelSSBO {
    mat4 models[];
} pipModels;

// 128-byte Push Constant (strictly within Vulkan 128B minimum guarantee)
layout(push_constant) uniform PreviewPC {
    mat4  mvp;         // 64B: Studio proj*view*modelOrigin (or PiP viewProj*model)
    vec4  camPosShade; // 16B: xyz = camPos, w = shadeMode (0=Clay, 1=Lit, 2=Tex)
    vec4  baseColor;   // 16B: rgba tint
    vec4  matParams;   // 16B: x=metallic, y=roughness, z=alphaCutoff, w=skinSlot+1 (0=unskinned, 1..16=slot 0..15)
    uvec4 texFlags;    // 16B: x=albedoTexIdx, y=alphaCutoutFlag, z=passKind(0=Mesh,1=Grid,2=Sky), w=zOffsetBits(Studio) or modelIdx(PiP)
} pc;

void main() {
    // PassKind 2: Full-Screen Sky Atmosphere Triangle (no vertex buffer needed!)
    if (pc.texFlags.z == 2u) {
        vec2 uv = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
        fragTexCoord  = uv;
        fragWorldPos  = vec3(0.0);
        fragNormal    = vec3(0.0, 0.0, 1.0);
        fragVertColor = vec3(1.0);
        gl_Position   = vec4(uv * 2.0 - 1.0, 0.9999, 1.0);
        return;
    }

    vec3 localPos = inPosition;
    vec3 localNrm = inNormal;

    // 4-Bone GPU Linear Blend Skinning (512 bones per slot, up to 16 slots!)
    if (pc.texFlags.z == 0u && pc.matParams.w > 0.5) {
        uint slotIdx = uint(pc.matParams.w - 0.5);
        uint boneBase = min(slotIdx, 15u) * 512u;
        float wSum = inBoneWeights.x + inBoneWeights.y + inBoneWeights.z + inBoneWeights.w;
        if (wSum > 0.001) {
            mat4 skinMat = mat4(0.0);
            if (inBoneIndices.x >= 0 && inBoneWeights.x > 0.0) skinMat += studioBones.bones[boneBase + min(uint(inBoneIndices.x), 511u)] * inBoneWeights.x;
            if (inBoneIndices.y >= 0 && inBoneWeights.y > 0.0) skinMat += studioBones.bones[boneBase + min(uint(inBoneIndices.y), 511u)] * inBoneWeights.y;
            if (inBoneIndices.z >= 0 && inBoneWeights.z > 0.0) skinMat += studioBones.bones[boneBase + min(uint(inBoneIndices.z), 511u)] * inBoneWeights.z;
            if (inBoneIndices.w >= 0 && inBoneWeights.w > 0.0) skinMat += studioBones.bones[boneBase + min(uint(inBoneIndices.w), 511u)] * inBoneWeights.w;
            localPos = (skinMat * vec4(inPosition, 1.0)).xyz;
            vec3 sn = mat3(skinMat) * inNormal;
            float snLen = length(sn);
            localNrm = (snLen > 1e-5) ? (sn / snLen) : inNormal;
        }
    }

    bool sceneMode = (pipUbo.fogColorAndMode.w > 0.5);
    if (sceneMode && pc.texFlags.z == 0u) {
        // Scene-Parity Live PiP: exact world-space position & normal transform!
        mat4 worldM = pipModels.models[min(pc.texFlags.w, 511u)];
        vec4 wp     = worldM * vec4(localPos, 1.0);
        vec3 wn     = mat3(worldM) * localNrm;
        float wnLen = length(wn);
        fragWorldPos  = wp.xyz;
        fragNormal    = (wnLen > 1e-5) ? (wn / wnLen) : vec3(0.0, 0.0, 1.0);
        fragTexCoord  = inTexCoord;
        fragVertColor = inColor;
        gl_Position   = pipUbo.viewProj * wp;
    } else if (sceneMode && pc.texFlags.z == 1u) {
        // Scene-Parity Infinite-Style Floor Grid centered around camera XY at Z=0.004 (above Ground Plane!)
        vec3 wp = vec3(localPos.x + pc.camPosShade.x, localPos.y + pc.camPosShade.y, 0.004);
        fragWorldPos  = wp;
        fragNormal    = vec3(0.0, 0.0, 1.0);
        fragTexCoord  = inTexCoord;
        fragVertColor = vec3(1.0);
        gl_Position   = pipUbo.viewProj * vec4(wp, 1.0);
    } else {
        // Isolated 3D Studio Mode (Fix-49 / Fix-105 / Fix-106 preserved 100%!)
        float zOff = uintBitsToFloat(pc.texFlags.w);
        vec3 studioPos = (pc.texFlags.z == 0u) ? (localPos + vec3(0.0, 0.0, zOff)) : localPos;
        fragWorldPos  = studioPos;
        fragNormal    = localNrm;
        fragTexCoord  = inTexCoord;
        fragVertColor = inColor;
        gl_Position   = pc.mvp * vec4(localPos, 1.0);
    }
}
