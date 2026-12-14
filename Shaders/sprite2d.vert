#version 450

// [FIX-64] Batched 2D & 2.5D HD-2D Sprite / Flipbook Renderer (Vertex Shader)
layout(set = 0, binding = 0) uniform CameraUBO {
    mat4  view;
    mat4  proj;
    mat4  prevView;
    mat4  prevProj;
    vec3  viewPos;
    float time;
    float deltaTime;
    float jitterX;
    float jitterY;
    float viewportShadingMode;
    vec3  lightDirection;
    float debugViewMode;
    vec3  lightColor;
    float lightIntensity;
    uvec4 gridDimensions;
    vec2  screenDimensions;
    float zNear;
    float zFar;
} ubo;

layout(push_constant) uniform SpritePC {
    vec4 posAndWidth;       // xyz = world center, w = width (m)
    vec4 uvRect;            // xy = uvMin (u0, v0), zw = uvMax (u1, v1)
    vec4 tintColor;         // rgba tint
    vec4 rightAndHeight;    // xyz = world right axis, w = height (m)
    vec4 upAndFlags;        // xyz = world up axis, w = packed: x=billboard(0/1)
    vec4 params;            // x=alphaCutoff, y=useProceduralPattern(0/1), z=frameIndex, w=totalFrames
} sp;

layout(location = 0) out vec2 outUV;
layout(location = 1) out vec4 outTint;
layout(location = 2) out vec4 outClipPos;
layout(location = 3) out vec4 outParams;

void main() {
    // 6-vertex unit quad [-0.5 .. +0.5]
    const vec2 corners[6] = vec2[](
        vec2(-0.5, -0.5),
        vec2( 0.5, -0.5),
        vec2( 0.5,  0.5),
        vec2(-0.5, -0.5),
        vec2( 0.5,  0.5),
        vec2(-0.5,  0.5)
    );
    const vec2 uvs[6] = vec2[](
        vec2(0.0, 1.0),
        vec2(1.0, 1.0),
        vec2(1.0, 0.0),
        vec2(0.0, 1.0),
        vec2(1.0, 0.0),
        vec2(0.0, 0.0)
    );

    vec2 c = corners[gl_VertexIndex % 6];
    vec2 localUV = uvs[gl_VertexIndex % 6];

    vec3 rightAxis = sp.rightAndHeight.xyz;
    vec3 upAxis    = sp.upAndFlags.xyz;
    if (sp.upAndFlags.w > 0.5) {
        // Camera-facing billboard for 2.5D HD-2D sprites!
        rightAxis = vec3(ubo.view[0][0], ubo.view[1][0], ubo.view[2][0]);
        upAxis    = vec3(ubo.view[0][1], ubo.view[1][1], ubo.view[2][1]);
    }

    vec3 worldPos = sp.posAndWidth.xyz
                  + rightAxis * (c.x * sp.posAndWidth.w)
                  + upAxis    * (c.y * sp.rightAndHeight.w);

    vec4 clipPos = ubo.proj * ubo.view * vec4(worldPos, 1.0);
    gl_Position = clipPos;
    outClipPos  = clipPos;
    outUV       = mix(sp.uvRect.xy, sp.uvRect.zw, localUV);
    outTint     = sp.tintColor;
    outParams   = sp.params;
}
