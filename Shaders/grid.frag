#version 450

// [FIX-24] Evan Wallace & Ben Golus Analytical fwidth() Infinite Multi-LOD World Grid
// Rendered in post-lighting HDR transparent overlay pass with exact GBuffer depth testing!
layout(location = 0) in vec3 nearPoint;
layout(location = 1) in vec3 farPoint;
layout(location = 2) in vec3 inViewPos;
layout(location = 3) in mat4 inViewProj;

layout(set = 1, binding = 0) uniform sampler2D gDepth;

layout(location = 0) out vec4 outColor;

/* [OLD CODE - Finite 40m origin-bound opaque G-Buffer grid with hard alpha discard & TAA smear]
layout(location = 0) out vec4 outPosition;
layout(location = 1) out vec4 outNormal;
layout(location = 2) out vec4 outAlbedo;
layout(location = 3) out vec4 outMaterial;
layout(location = 4) out vec4 outVelocity;
...
float dist = length(fragPos3D.xy);
float fading = clamp(1.0 - dist / 40.0, 0.0, 1.0);
*/

// Analytical anti-aliased grid line coverage with automatic moire suppression.
// MUST be evaluated uniformly across 2x2 pixel quads (before any non-uniform discard).
float evalGridLayer(vec2 worldXY, float cellSize, float lineWidthPx) {
    vec2 coord = worldXY / cellSize;
    vec2 deriv = max(fwidth(coord), vec2(1e-5));
    vec2 distToLine = abs(fract(coord - 0.5) - 0.5) / (deriv * lineWidthPx);
    float line = min(distToLine.x, distToLine.y);
    float coverage = 1.0 - min(line, 1.0);

    // Fade smoothly when cell spacing shrinks below ~2.5 pixels to eliminate horizon moire
    float pixelsPerCell = 1.0 / max(deriv.x, deriv.y);
    float moireSuppress = smoothstep(1.5, 5.0, pixelsPerCell);
    return coverage * moireSuppress;
}

void main() {
    // COGENT Engine world is Z-Up -> ground plane is XY at Z = 0.002 (avoids z-fighting with Z=0 floor)
    const float gridZ = 0.002;
    vec3 rayDir = farPoint - nearPoint;
    float denom = rayDir.z;
    float safeDenom = (abs(denom) < 1e-6) ? 1e-6 : denom;
    float t = (gridZ - nearPoint.z) / safeDenom;
    bool hitPlane = (abs(denom) >= 1e-6) && (t > 0.0) && (t < 1.0);

    // Clamp t for uniform derivative evaluation across 2x2 helper pixels near horizon
    vec3 fragPos3D = nearPoint + clamp(t, 0.0, 1.0) * rayDir;

    // Camera-altitude driven smooth logarithmic Multi-LOD scaling (0.1m / 1m / 10m / 100m / 1000m)
    float camHeight = max(abs(inViewPos.z), 0.35);
    float logH      = log(camHeight * 0.45) / log(10.0);
    float lodFloor  = floor(logH);
    float lodFract  = fract(logH);

    float cellFine   = pow(10.0, lodFloor - 1.0);
    float cellMid    = cellFine * 10.0;
    float cellMajor  = cellMid  * 10.0;

    float aFine  = evalGridLayer(fragPos3D.xy, cellFine,  0.95) * (1.0 - lodFract) * 0.28;
    float aMid   = evalGridLayer(fragPos3D.xy, cellMid,   1.10) * mix(0.55, 0.28, lodFract);
    float aMajor = evalGridLayer(fragPos3D.xy, cellMajor, 1.30) * 0.80;

    // Analytical World Origin Axes: X-Axis (Red along Y=0), Y-Axis (Green along X=0)
    vec2 worldDeriv = max(fwidth(fragPos3D.xy), vec2(1e-5));
    float xAxisCov = (1.0 - min(abs(fragPos3D.y) / (worldDeriv.y * 1.75), 1.0))
                   * smoothstep(0.0, 1.0, 1.0 / (worldDeriv.y * 0.5 + 1e-4));
    float yAxisCov = (1.0 - min(abs(fragPos3D.x) / (worldDeriv.x * 1.75), 1.0))
                   * smoothstep(0.0, 1.0, 1.0 / (worldDeriv.x * 0.5 + 1e-4));

    // Exact clip-space depth of the Z=0 plane intersection
    vec4 clipPos = inViewProj * vec4(fragPos3D, 1.0);
    float gridDepth = clipPos.z / max(clipPos.w, 1e-6);

    // All fwidth() derivatives have now completed — safe to discard!
    if (!hitPlane || gridDepth <= 0.0 || gridDepth >= 1.0) {
        discard;
    }

    // Exact per-pixel depth test against GBuffer_Depth:
    // Any 3D geometry above Z=0 (closer to camera than the grid plane) cleanly occludes the grid!
    ivec2 depthSize = textureSize(gDepth, 0);
    ivec2 px = clamp(ivec2(gl_FragCoord.xy), ivec2(0), depthSize - ivec2(1));
    float sceneDepth = texelFetch(gDepth, px, 0).r;
    if (gridDepth > sceneDepth + 1.5e-4) {
        discard;
    }

    // True Infinite Camera-Following Horizon Fade (centered on inViewPos.xy, NEVER bound to world origin!)
    float distFromCam = length(fragPos3D.xy - inViewPos.xy);
    float fadeRadius  = max(140.0, camHeight * 22.0);
    float distFade    = 1.0 - smoothstep(fadeRadius * 0.30, fadeRadius, distFromCam);

    // Smooth grazing-angle horizon fade (prevents distant shimmering lines at 0-degree pitch)
    vec3 viewDir      = normalize(fragPos3D - inViewPos);
    float grazingFade = smoothstep(0.008, 0.075, abs(viewDir.z));
    float totalFade   = distFade * grazingFade;

    // Linear HDR grid colors (Obsidian neutral slate + vivid X/Y world axes)
    vec3 colMinor = vec3(0.11, 0.125, 0.155);
    vec3 colMajor = vec3(0.24, 0.27,  0.33);
    vec3 colAxisX = vec3(0.78, 0.14,  0.14); // Red  (X-axis along Y=0)
    vec3 colAxisY = vec3(0.14, 0.68,  0.26); // Green (Y-axis along X=0)

    float gridAlpha = max(max(aFine, aMid), aMajor);
    vec3  gridRGB   = mix(colMinor, colMajor, clamp(aMajor / max(gridAlpha, 1e-4), 0.0, 1.0));

    // Composite X/Y axes cleanly on top of grid lines
    float finalAlpha = gridAlpha;
    vec3  finalRGB   = gridRGB;
    if (xAxisCov > 0.01) {
        float ax = clamp(xAxisCov * 0.92, 0.0, 1.0);
        finalRGB   = mix(finalRGB, colAxisX, ax);
        finalAlpha = max(finalAlpha, ax);
    }
    if (yAxisCov > 0.01) {
        float ay = clamp(yAxisCov * 0.92, 0.0, 1.0);
        finalRGB   = mix(finalRGB, colAxisY, ay);
        finalAlpha = max(finalAlpha, ay);
    }

    finalAlpha *= totalFade;
    if (finalAlpha < 0.003) {
        discard;
    }

    outColor = vec4(finalRGB, clamp(finalAlpha, 0.0, 0.95));
}
