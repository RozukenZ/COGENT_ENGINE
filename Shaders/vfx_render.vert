#version 450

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
    vec3 lightDirection;
    float _pad4;
    vec3 lightColor;
    float lightIntensity;
    uvec4 gridDimensions;
    vec2 screenDimensions;
    float zNear;
    float zFar;
} ubo;

struct GPUParticle {
    vec4 posLife;
    vec4 velMaxLife;
    vec4 colorStart;
    vec4 colorEnd;
    vec4 params; // x=seed, y=drag, z=ageNormalized, w=aliveFlag
};

layout(std430, set = 1, binding = 0) readonly buffer ParticleBuffer {
    GPUParticle particles[];
};

// [FIX-35] 48-byte Graphics Push Constant (shared VERTEX | FRAGMENT)
layout(push_constant) uniform VFXRenderPush {
    vec4 flipbookAndFlags; // x=cols, y=rows, z=useCustomTex(0/1), w=blendMode(0=Add,1=Alpha)
    vec4 midColorAndRot;   // rgb=HDR midColor, w=rotationSpeedRad
    vec4 depthSoftness;    // x=depthTestEnabled(0/1), y=softFadeDist, z=flipbookSpeed, w=alphaScale
} pc;

layout(location = 0) out vec2 fragUV;
layout(location = 1) out vec4 fragColor;
layout(location = 2) out float fragAge;
layout(location = 3) flat out vec2 fragNearFar;

const vec2 kQuadOffsets[6] = vec2[6](
    vec2(-0.5, -0.5),
    vec2( 0.5, -0.5),
    vec2( 0.5,  0.5),
    vec2(-0.5, -0.5),
    vec2( 0.5,  0.5),
    vec2(-0.5,  0.5)
);

void main() {
    GPUParticle p = particles[gl_InstanceIndex];
    if (p.params.w < 0.5 || p.posLife.w <= 0.0) {
        gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // Cull dead particle outside NDC
        fragUV      = vec2(0.0);
        fragColor   = vec4(0.0);
        fragAge     = 0.0;
        fragNearFar = vec2(ubo.zNear, ubo.zFar);
        return;
    }

    float age  = clamp(p.params.z, 0.0, 1.0);
    float size = mix(p.colorStart.a, p.colorEnd.a, age);

    // Smooth fade-in and fade-out alpha envelope
    float envAlpha = smoothstep(0.0, 0.12, age) * (1.0 - smoothstep(0.68, 1.0, age));

    // [OLD CODE] vec3 hdrCol = mix(p.colorStart.rgb, p.colorEnd.rgb, age);
    // [FIX-35] 3-stop Color-over-Life: Start -> Mid -> End
    vec3 hdrCol = (age < 0.5)
        ? mix(p.colorStart.rgb, pc.midColorAndRot.rgb, age * 2.0)
        : mix(pc.midColorAndRot.rgb, p.colorEnd.rgb, (age - 0.5) * 2.0);

    // Extract camera right & up vectors from view matrix for crisp camera-facing billboards
    vec3 camRight = vec3(ubo.view[0][0], ubo.view[1][0], ubo.view[2][0]);
    vec3 camUp    = vec3(ubo.view[0][1], ubo.view[1][1], ubo.view[2][1]);

    // [FIX-35] Per-particle billboard rotation over lifetime (seeded by p.params.x)
    vec2 corner = kQuadOffsets[gl_VertexIndex];
    float angle = p.params.x + age * pc.midColorAndRot.w;
    float cs    = cos(angle);
    float sn    = sin(angle);
    vec2 rotCorner = vec2(corner.x * cs - corner.y * sn, corner.x * sn + corner.y * cs);

    // [OLD CODE] vec3 worldPos = p.posLife.xyz + (camRight * corner.x + camUp * corner.y) * size;
    vec3 worldPos = p.posLife.xyz + (camRight * rotCorner.x + camUp * rotCorner.y) * size;

    gl_Position = ubo.proj * ubo.view * vec4(worldPos, 1.0);
    // [OLD CODE] fragUV = corner * 2.0; // [-1, 1]
    // [FIX-35] [0, 1] sprite UV (top-left origin for Vulkan image sampling)
    fragUV      = vec2(corner.x + 0.5, 0.5 - corner.y);
    fragColor   = vec4(hdrCol, envAlpha * pc.depthSoftness.w);
    fragAge     = age;
    fragNearFar = vec2(ubo.zNear, ubo.zFar);
}
