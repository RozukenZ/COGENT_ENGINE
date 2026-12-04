#version 450

layout(location = 0) in vec2 inUV;
layout(location = 0) out vec4 outColor;

// Set 1: G-Buffer & Shadow Samplers (Matches DeferredLightingPass descriptor layout)
layout(set = 1, binding = 0) uniform sampler2D samplerPosition;
layout(set = 1, binding = 1) uniform sampler2D samplerNormal;
layout(set = 1, binding = 2) uniform sampler2D samplerAlbedo;
layout(set = 1, binding = 3) uniform sampler2D samplerMaterial;
layout(set = 1, binding = 4) uniform sampler2D samplerSSS;
layout(set = 1, binding = 5) uniform sampler2D samplerSSAO;
layout(set = 1, binding = 6) uniform sampler2DArrayShadow samplerShadowMap;
layout(set = 1, binding = 7) uniform ShadowUBO {
    mat4 cascadeViewProj[3];
    vec4 cascadeSplits; // x,y,z = view-space split depths, w = normal/depth bias
} shadowUbo;

// Clustered Lighting SSBOs (Set 2 from LightCulling)
struct PointLight {
    vec4 positionAndRadius;
    vec4 colorAndIntensity;
};

struct LightGrid {
    uint offset;
    uint count;
};

layout(std140, set = 2, binding = 0) readonly buffer LightBuffer {
    PointLight lights[];
};

layout(std430, set = 2, binding = 1) readonly buffer GridBuffer {
    LightGrid grids[];
};

layout(std430, set = 2, binding = 2) readonly buffer IndexBuffer {
    uint globalIndices[];
};

// Set 0: Global Data
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4 view;
    mat4 proj;
    mat4 prevView;
    mat4 prevProj;
    vec3 viewPos;
    float time;
    float deltaTime;
    float _pad1;
    float _pad2;
    float _pad3;
    vec3 lightDirection;
    float _pad4;
    vec3 lightColor;
    float lightIntensity;
    
    // Cluster info
    uvec4 gridDimensions;
    vec2 screenDimensions;
    float zNear;
    float zFar;
} ubo;

const float PI = 3.14159265359;

// PBR Functions
float DistributionGGX(vec3 N, vec3 H, float roughness) {
    float a = roughness * roughness;
    float a2 = a * a;
    float NdotH = max(dot(N, H), 0.0);
    float NdotH2 = NdotH * NdotH;

    float num = a2;
    float denom = (NdotH2 * (a2 - 1.0) + 1.0);
    denom = PI * denom * denom;

    return num / max(denom, 0.0000001);
}

float GeometrySchlickGGX(float NdotV, float roughness) {
    float r = (roughness + 1.0);
    float k = (r * r) / 8.0;

    float num = NdotV;
    float denom = NdotV * (1.0 - k) + k;

    return num / denom;
}

float GeometrySmith(vec3 N, vec3 V, vec3 L, float roughness) {
    float NdotV = max(dot(N, V), 0.0);
    float NdotL = max(dot(N, L), 0.0);
    float ggx2 = GeometrySchlickGGX(NdotV, roughness);
    float ggx1 = GeometrySchlickGGX(NdotL, roughness);

    return ggx1 * ggx2;
}

vec3 fresnelSchlick(float cosTheta, vec3 F0) {
    return F0 + (1.0 - F0) * pow(clamp(1.0 - cosTheta, 0.0, 1.0), 5.0);
}

// 3-Cascade Hardware PCF (3x3 kernel) Directional Shadow Calculation
float computeCSMShadow(vec3 worldPos, vec3 N, vec3 L, float viewDepth) {
    int cascadeIdx = 2;
    if (viewDepth < shadowUbo.cascadeSplits.x) {
        cascadeIdx = 0;
    } else if (viewDepth < shadowUbo.cascadeSplits.y) {
        cascadeIdx = 1;
    }

    // Normal offset bias scales with cascade distance to prevent shadow acne
    float normalOffset = (0.015 + 0.02 * float(cascadeIdx)) * (1.0 - max(dot(N, L), 0.0));
    vec4 lightClip = shadowUbo.cascadeViewProj[cascadeIdx] * vec4(worldPos + N * normalOffset, 1.0);
    vec3 projCoords = lightClip.xyz / lightClip.w;
    vec2 uv = projCoords.xy * 0.5 + 0.5;
    float currentDepth = projCoords.z;

    if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0 || currentDepth < 0.0 || currentDepth > 1.0) {
        return 1.0;
    }

    float bias = max(shadowUbo.cascadeSplits.w * (1.0 - max(dot(N, L), 0.0)), 0.0005);
    vec2 texelSize = 1.0 / vec2(textureSize(samplerShadowMap, 0).xy);

    float shadow = 0.0;
    for (int x = -1; x <= 1; ++x) {
        for (int y = -1; y <= 1; ++y) {
            vec2 sampleUV = uv + vec2(float(x), float(y)) * texelSize;
            shadow += texture(samplerShadowMap, vec4(sampleUV, float(cascadeIdx), currentDepth - bias));
        }
    }
    return shadow / 9.0;
}

void main() {
    vec3 WorldPos = texture(samplerPosition, inUV).rgb;
    vec3 Normal = texture(samplerNormal, inUV).rgb;
    vec3 Albedo = texture(samplerAlbedo, inUV).rgb;
    vec4 Material = texture(samplerMaterial, inUV);
    
    float metallic = Material.r;
    float roughness = max(Material.g, 0.05); // Limit minimum roughness to avoid division by zero
    float ao = Material.b;
    float emissiveStrength = Material.a * 32.0; // [FIX] Unpack emissive written by gbuffer.frag (0..32)
    
    // [OLD BUG] Discarded sky pixels leaving flat clear color; render atmospheric Z-up studio/sky gradient instead:
    // if (length(Normal) < 0.01) {
    //     discard;
    // }
    if (length(Normal) < 0.01) {
        vec2 ndc = inUV * 2.0 - 1.0;
        mat4 invVP = inverse(ubo.proj * ubo.view);
        vec4 worldFar = invVP * vec4(ndc, 1.0, 1.0);
        vec3 rayDir = normalize(worldFar.xyz / worldFar.w - ubo.viewPos);

        // Z-up procedural atmospheric sky gradient
        float up = clamp(rayDir.z, -1.0, 1.0);
        vec3 zenithCol  = vec3(0.06, 0.11, 0.22);
        vec3 horizonCol = vec3(0.24, 0.30, 0.38);
        vec3 groundCol  = vec3(0.05, 0.055, 0.065);
        vec3 skyCol = (up >= 0.0)
            ? mix(horizonCol, zenithCol, pow(up, 0.55))
            : mix(horizonCol * 0.45, groundCol, clamp(-up * 4.0, 0.0, 1.0));

        // Subtle warm directional sun halo in sky
        vec3 sunDir = normalize(-ubo.lightDirection);
        float sunDot = max(dot(rayDir, sunDir), 0.0);
        skyCol += ubo.lightColor * (pow(sunDot, 128.0) * 1.4 + pow(sunDot, 12.0) * 0.12);

        outColor = vec4(skyCol, 1.0);
        return;
    }

    vec3 N = normalize(Normal);
    vec3 V = normalize(ubo.viewPos - WorldPos);
    
    // F0 is the base reflectivity
    vec3 F0 = vec3(0.04); 
    F0 = mix(F0, Albedo, metallic);
    
    // Output radiance
    vec3 Lo = vec3(0.0);

    // 1. Directional light (from CameraUBO)
    vec3 L = normalize(-ubo.lightDirection);
    vec3 H = normalize(V + L);
    
    vec3 radiance = ubo.lightColor * ubo.lightIntensity;
    
    // Cook-Torrance BRDF
    float NDF = DistributionGGX(N, H, roughness);   
    float G   = GeometrySmith(N, V, L, roughness);      
    vec3 F    = fresnelSchlick(max(dot(H, V), 0.0), F0);       
    
    vec3 numerator    = NDF * G * F;
    float denominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, L), 0.0) + 0.0001; // + 0.0001 to prevent divide by zero
    vec3 specular     = numerator / denominator;
    
    // kS is equal to Fresnel
    vec3 kS = F;
    vec3 kD = vec3(1.0) - kS;
    kD *= 1.0 - metallic;	
    
    float NdotL = max(dot(N, L), 0.0);
    // [OLD BUG] Directional light had ZERO shadows (never sampled ShadowPass CSM or SSS_Mask):
    // Lo += (kD * Albedo / PI + specular) * radiance * NdotL;
    vec4 viewPos = ubo.view * vec4(WorldPos, 1.0);
    vec3 viewPos3 = viewPos.xyz / viewPos.w;
    float viewDepth = max(-viewPos3.z, ubo.zNear);

    float csmVisibility = computeCSMShadow(WorldPos, N, L, viewDepth);
    float sssVisibility = texture(samplerSSS, inUV).r;
    float shadowFactor = min(csmVisibility, mix(1.0, sssVisibility, 0.35));

    Lo += (kD * Albedo / PI + specular) * radiance * NdotL * shadowFactor;
    
    // 2. Clustered Point Lights (reuse viewPos3 computed above)
    
    // [OLD BUG] Right-handed view space has negative Z in front of camera, so log(viewPos3.z / ubo.zNear) produced NaN!
    // Also tileXY was not clamped and gridDimensions == 0 caused division by zero / OOB reads:
    // vec2 fragCoord = gl_FragCoord.xy;
    // uint sliceZ = uint(max(0.0, log(viewPos3.z / ubo.zNear) / log(ubo.zFar / ubo.zNear) * ubo.gridDimensions.z));
    // sliceZ = min(sliceZ, ubo.gridDimensions.z - 1);
    // vec2 tileSize = ubo.screenDimensions / vec2(ubo.gridDimensions.xy);
    // uvec2 tileXY = uvec2(fragCoord / tileSize);
    // uint clusterIndex = tileXY.x +
    //                     tileXY.y * ubo.gridDimensions.x +
    //                     sliceZ * (ubo.gridDimensions.x * ubo.gridDimensions.y);
    // LightGrid grid = grids[clusterIndex];
    if (ubo.gridDimensions.x > 0u && ubo.gridDimensions.y > 0u && ubo.gridDimensions.z > 0u && ubo.zNear > 0.0 && ubo.zFar > ubo.zNear) {
        float viewZ = max(-viewPos3.z, ubo.zNear);
        vec2 fragCoord = gl_FragCoord.xy;
        float sliceNorm = log(viewZ / ubo.zNear) / log(ubo.zFar / ubo.zNear);
        uint sliceZ = uint(clamp(sliceNorm * float(ubo.gridDimensions.z), 0.0, float(ubo.gridDimensions.z - 1u)));
        
        vec2 tileSize = ubo.screenDimensions / vec2(ubo.gridDimensions.xy);
        uvec2 tileXY = min(uvec2(fragCoord / tileSize), ubo.gridDimensions.xy - uvec2(1u));
        
        uint clusterIndex = tileXY.x +
                            tileXY.y * ubo.gridDimensions.x +
                            sliceZ * (ubo.gridDimensions.x * ubo.gridDimensions.y);
                            
        LightGrid grid = grids[clusterIndex];
        uint safeCount = min(grid.count, 1024u);
        
        for (uint i = 0; i < safeCount; ++i) {
            uint lightIndex = globalIndices[grid.offset + i];
            PointLight light = lights[lightIndex];
            
            vec3 plL = light.positionAndRadius.xyz - WorldPos;
            float dist = length(plL);
            float radius = max(light.positionAndRadius.w, 0.001);
            
            if (dist < radius && dist > 0.0001) {
                plL = plL / dist;
                vec3 plH = normalize(V + plL);
                
                float atten = clamp(1.0 - (dist * dist) / (radius * radius), 0.0, 1.0);
                atten *= atten;
                
                vec3 plRadiance = light.colorAndIntensity.xyz * light.colorAndIntensity.w * atten;
                
                // Cook-Torrance BRDF
                float plNDF = DistributionGGX(N, plH, roughness);   
                float plG   = GeometrySmith(N, V, plL, roughness);      
                vec3 plF    = fresnelSchlick(max(dot(plH, V), 0.0), F0);       
                
                vec3 plNumerator    = plNDF * plG * plF;
                float plDenominator = 4.0 * max(dot(N, V), 0.0) * max(dot(N, plL), 0.0) + 0.0001;
                vec3 plSpecular     = plNumerator / plDenominator;
                
                vec3 plkS = plF;
                vec3 plkD = vec3(1.0) - plkS;
                plkD *= 1.0 - metallic;	
                
                float plNdotL = max(dot(N, plL), 0.0);
                Lo += (plkD * Albedo / PI + plSpecular) * plRadiance * plNdotL;
            }
        }
    }
    
    // Ambient lighting (hemisphere sky/ground diffuse + procedural studio IBL specular reflection for metals)
    float ssao = texture(samplerSSAO, inUV).r;
    // [OLD BUG] Flat 0.03 ambient made shadowed sides nearly black and emissive was never added:
    // vec3 ambient = vec3(0.03) * Albedo * ao * ssao;
    // vec3 color = ambient + Lo;
    // float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    // vec3 skyFill = mix(vec3(0.06, 0.06, 0.07), vec3(0.18, 0.22, 0.28), hemi);
    // vec3 ambient = skyFill * Albedo * (1.0 - metallic * 0.5) * ao * ssao;
    float hemi = clamp(N.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 skyFill = mix(vec3(0.05, 0.055, 0.065), vec3(0.18, 0.23, 0.32), hemi);
    vec3 kS_amb = fresnelSchlick(max(dot(N, V), 0.0), F0);
    vec3 kD_amb = (1.0 - kS_amb) * (1.0 - metallic);
    vec3 ambientDiffuse = kD_amb * skyFill * Albedo * ao * ssao;

    // Procedural hemisphere environment reflection so metallic/smooth PBR objects have rich highlights
    vec3 R = reflect(-V, N);
    float reflHemi = clamp(R.z * 0.5 + 0.5, 0.0, 1.0);
    vec3 envRefl = mix(vec3(0.06, 0.065, 0.075), vec3(0.32, 0.40, 0.55), pow(reflHemi, 0.7));
    float envSun = pow(max(dot(R, L), 0.0), mix(64.0, 4.0, roughness));
    envRefl += ubo.lightColor * envSun * (1.0 - roughness) * 0.45;
    vec3 ambientSpec = kS_amb * envRefl * (1.0 - roughness * 0.75) * ao * ssao;

    vec3 ambient = ambientDiffuse + ambientSpec;
    vec3 emissive = Albedo * emissiveStrength;
    
    vec3 color = ambient + Lo + emissive;
    
    outColor = vec4(color, 1.0);
}