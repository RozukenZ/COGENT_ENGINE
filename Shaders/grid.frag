#version 450

layout(location = 0) in vec3 nearPoint;
layout(location = 1) in vec3 farPoint;
layout(location = 2) in mat4 fragView;
layout(location = 6) in mat4 fragProj;

// [OLD BUG] Output locations were SWAPPED (0=Albedo, 2=Position) and omitted Material/Velocity!
// Must match GBuffer attachment order: 0=Position, 1=Normal, 2=Albedo, 3=Material, 4=Velocity:
// layout(location = 0) out vec4 outAlbedo;
// layout(location = 1) out vec4 outNormal;
// layout(location = 2) out vec4 outPosition;
layout(location = 0) out vec4 outPosition;
layout(location = 1) out vec4 outNormal;
layout(location = 2) out vec4 outAlbedo;
layout(location = 3) out vec4 outMaterial;
layout(location = 4) out vec4 outVelocity;

vec4 grid(vec3 fragPos3D, float scale) {
    vec2 coord = fragPos3D.xy * scale; // Vulkan is Z-up here for world? No, in CogentEngine Z is up. 
    // Wait, let's look at Camera::Camera constructor. "Z is Up in Vulkan (custom coordinate)".
    // So the floor plane is XY plane (Z=0).
    // Let's verify: In CogentEngine.cpp, sun is (0.5, -1.0, -0.5) maybe Y is up? 
    // Camera::worldUp = vec3(0.0f, 0.0f, 1.0f); -> Z is UP!
    // So floor is XY plane!
    // If floor is XY, then fragPos3D.z is height!
    // But wait, the standard usually uses Y as up. If worldUp is (0,0,1), then Z is up.
    vec2 derivative = fwidth(coord);
    vec2 grid = abs(fract(coord - 0.5) - 0.5) / derivative;
    float line = min(grid.x, grid.y);
    float minimumx = min(derivative.x, 1.0);
    float minimumy = min(derivative.y, 1.0);
    vec4 color = vec4(0.3, 0.3, 0.3, 1.0 - min(line, 1.0));
    
    // Y axis (green) - along X=0
    if(fragPos3D.x > -0.1 * minimumx && fragPos3D.x < 0.1 * minimumx) {
        color = vec4(0.0, 1.0, 0.0, color.a);
    }
    // X axis (red) - along Y=0
    if(fragPos3D.y > -0.1 * minimumy && fragPos3D.y < 0.1 * minimumy) {
        color = vec4(1.0, 0.0, 0.0, color.a);
    }
    return color;
}

float computeDepth(vec3 pos) {
    vec4 clip_space_pos = fragProj * fragView * vec4(pos.xyz, 1.0);
    return (clip_space_pos.z / clip_space_pos.w);
}

void main() {
    // We are on the Z=0 plane (if Z is up)
    // Ray equation: P = nearPoint + t * (farPoint - nearPoint)
    // P.z = 0 -> nearPoint.z + t * (farPoint.z - nearPoint.z) = 0
    // t = -nearPoint.z / (farPoint.z - nearPoint.z)
    
    // [OLD BUG] Divided by zero at horizon, didn't discard t >= 1.0, and used non-linear NDC depth for fading (discarded grid at ~0.14m!):
    // float t = -nearPoint.z / (farPoint.z - nearPoint.z);
    // if (t < 0.0) discard;
    // vec3 fragPos3D = nearPoint + t * (farPoint - nearPoint);
    // vec4 gridColor = grid(fragPos3D, 1.0) + grid(fragPos3D, 10.0) * 0.5;
    // float linearDepth = computeDepth(fragPos3D);
    // float fading = max(0.0, (1.0 - linearDepth));
    // gridColor.a *= fading;
    // if (gridColor.a < 0.3) discard;
    // outAlbedo = vec4(gridColor.rgb, 1.0);
    // outNormal = vec4(0.0, 0.0, 1.0, 1.0);
    // outPosition = vec4(fragPos3D, 1.0);
    // gl_FragDepth = computeDepth(fragPos3D);

    float denom = farPoint.z - nearPoint.z;
    if (abs(denom) < 1e-6) discard;

    // [OLD BUG] Drew grid at exact Z=0.0 which z-fought with the Ground Plane at Z=0.0:
    // float t = -nearPoint.z / denom;
    float gridZ = 0.002;
    float t = (gridZ - nearPoint.z) / denom;
    if (t <= 0.0 || t >= 1.0) discard;

    vec3 fragPos3D = nearPoint + t * (farPoint - nearPoint);
    float depth = computeDepth(fragPos3D);
    if (depth <= 0.0 || depth >= 1.0) discard;

    vec4 gridMajor = grid(fragPos3D, 0.2);
    vec4 gridMinor = grid(fragPos3D, 1.0);
    vec4 gridColor = (gridMajor.a > gridMinor.a * 0.5) ? gridMajor : vec4(gridMinor.rgb, gridMinor.a * 0.45);

    // Linear distance fade from origin (visible up to ~40 units)
    float dist = length(fragPos3D.xy);
    float fading = clamp(1.0 - dist / 40.0, 0.0, 1.0);
    gridColor.a *= fading;

    if (gridColor.a < 0.2) discard;

    outPosition = vec4(fragPos3D, 1.0);
    outNormal   = vec4(0.0, 0.0, 1.0, 1.0); // Z is up
    // [OLD BUG] Wrote raw sRGB grid color directly to SRGB attachment (washed out):
    // outAlbedo   = vec4(gridColor.rgb, 1.0);
    // Convert grid albedo to linear space (since GBuffer_Albedo is SRGB)
    outAlbedo   = vec4(pow(clamp(gridColor.rgb * 0.75, 0.0, 1.0), vec3(2.2)), 1.0);
    outMaterial = vec4(0.0, 0.9, 1.0, 0.0); // Non-metallic, matte, AO=1, Emissive=0
    outVelocity = vec4(0.0, 0.0, 0.0, 0.0);

    gl_FragDepth = depth;
}
