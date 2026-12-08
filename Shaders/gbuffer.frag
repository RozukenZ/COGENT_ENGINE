#version 450
#extension GL_EXT_nonuniform_qualifier : require

// INPUT FROM VERTEX SHADER
layout(location = 0) in vec3 fragPos;
layout(location = 1) in vec3 fragColor;
layout(location = 2) in vec3 fragNormal;
layout(location = 3) in vec2 fragTexCoord;
layout(location = 4) in vec4 currClipPos;
layout(location = 5) in vec4 prevClipPos;
layout(location = 6) in vec4 fragPbrParams;
layout(location = 7) flat in uint fragAlbedoTexIdx;
layout(location = 8) flat in uint fragReflFlags;

// OUTPUT TO G-BUFFER (Must match GBuffer attachment order: 0=Position, 1=Normal, 2=Albedo, 3=Material, 4=Velocity)
layout(location = 0) out vec4 outPosition;
layout(location = 1) out vec4 outNormal;
layout(location = 2) out vec4 outAlbedo;   // SRGB attachment: we write linear values
layout(location = 3) out vec4 outMaterial;
layout(location = 4) out vec4 outVelocity;

// [PHASE 1] Bindless Material Texture Array (SET 1, Binding 0 — MAX_BINDLESS_TEXTURES = 64)
layout(set = 1, binding = 0) uniform sampler2D texSamplers[64];

/* [OLD CODE] Single global texture & push constants replaced by Bindless Texture Array + GPU Instancing:
layout(set = 1, binding = 0) uniform sampler2D texSampler;
layout(push_constant) uniform PushConstants {
    mat4 model;
    mat4 prevModel;
    vec4 color;
    int id;
    float metallic;
    float roughness;
    float emissive;
} pc;
*/

void main() {
    // 1. POSITION: World-space position for Deferred Lighting (w = 1 marks geometry)
    outPosition = vec4(fragPos, 1.0);

    // 2. NORMAL: Normalized world-space normal (two-sided: flip towards the viewer)
    // [OLD CODE] outNormal = vec4(N, 1.0);
    // [PHASE C - v0.5.0] Pack per-actor ReflectionComponent intensity (0..2.55) in normal.w (0 extra VRAM!)
    vec3 N = normalize(fragNormal);
    if (!gl_FrontFacing) N = -N;
    float reflStrength = float(fragReflFlags & 0xFFu) * 0.01;
    outNormal = vec4(N, reflStrength);

    // 3. ALBEDO: editor colors are authored in sRGB -> convert to linear & multiply by per-material texture
    uint texIdx = min(fragAlbedoTexIdx, 63u);
    vec4 texColor = texture(texSamplers[nonuniformEXT(texIdx)], fragTexCoord);
    /* [OLD CODE - Fix-25 unconditional discard wiped out HSR/Genshin Face_Color textures whose Alpha stores blush/shadow masks!]
    if (texIdx > 0u && texColor.a < 0.5) {
        discard;
    }
    */
    // [FIX-36] Per-Material Alpha-Cutout (Bit 8 = MAT_FLAG_ALPHA_CUTOUT, Bits 16..23 = alphaCutoff 0..255)
    // Opaque materials (including HSR Face/Body/Skin) NEVER discard based on texture alpha!
    bool alphaCutoutEnabled = ((fragReflFlags & 0x100u) != 0u);
    if (alphaCutoutEnabled && texIdx > 0u) {
        uint cutoffByte = (fragReflFlags >> 16u) & 0xFFu;
        float cutoff = (cutoffByte > 0u) ? (float(cutoffByte) / 255.0) : 0.5;
        if (texColor.a < cutoff) {
            discard;
        }
    }
    vec3 albedo = pow(max(fragColor, vec3(0.0)), vec3(2.2)) * texColor.rgb;
    outAlbedo = vec4(clamp(albedo, 0.0, 1.0), 1.0);
    
    // 4. MATERIAL: R=Metallic, G=Roughness, B=AO, A=Emissive (0..32 packed)
    outMaterial = vec4(clamp(fragPbrParams.x, 0.0, 1.0), clamp(fragPbrParams.y, 0.02, 1.0), 1.0,
                       clamp(fragPbrParams.z / 32.0, 0.0, 1.0));

    // 5. VELOCITY: Screen space motion vector
    vec2 currNDC = currClipPos.xy / currClipPos.w;
    vec2 prevNDC = prevClipPos.xy / prevClipPos.w;
    outVelocity = vec4((currNDC - prevNDC) * 0.5, 0.0, 0.0);
}