#version 450

// INPUT: Must match C++ Vertex struct (pos, color, normal, texCoord)
layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inColor;
layout(location = 2) in vec3 inNormal;
layout(location = 3) in vec2 inTexCoord;

// OUTPUT to Fragment Shader
layout(location = 0) out vec3 fragPos;
layout(location = 1) out vec3 fragColor;
layout(location = 2) out vec3 fragNormal;
layout(location = 3) out vec2 fragTexCoord;
layout(location = 4) out vec4 currClipPos;
layout(location = 5) out vec4 prevClipPos;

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

// Must match ObjectPushConstant in C++
layout(push_constant) uniform PushConsts {
    mat4 model;
    mat4 prevModel;
    vec4 color;
    int id;
    float metallic;
    float roughness;
    float emissive;
} push;

void main() {
    vec4 worldPos = push.model * vec4(inPosition, 1.0);
    vec4 prevWorldPos = push.prevModel * vec4(inPosition, 1.0);
    
    fragPos = worldPos.xyz;
    fragColor = push.color.rgb * inColor; // Use push constant color * vertex color
    // Inverse-transpose keeps normals correct under non-uniform scaling
    fragNormal = transpose(inverse(mat3(push.model))) * inNormal;
    fragTexCoord = inTexCoord;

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