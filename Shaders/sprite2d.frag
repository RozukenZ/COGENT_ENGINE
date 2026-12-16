#version 450

// [FIX-64] Batched 2D & 2.5D HD-2D Sprite / Flipbook Renderer (Fragment Shader)
layout(set = 1, binding = 0) uniform sampler2D samplerDepth;
layout(set = 1, binding = 1) uniform sampler2D samplerSprite;

layout(location = 0) in vec2 inUV;
layout(location = 1) in vec4 inTint;
layout(location = 2) in vec4 inClipPos;
layout(location = 3) in vec4 inParams; // x=alphaCutoff, y=useProcedural, z=frameIdx, w=totalFrames

layout(location = 0) out vec4 outColor;

void main() {
    // Analytical 3D depth occlusion against GBuffer_Depth (works in both 2D & 2.5D HD-2D scenes!)
    vec2 ndc = inClipPos.xy / max(inClipPos.w, 1e-5);
    vec2 screenUV = ndc * 0.5 + 0.5;
    float fragDepth = inClipPos.z / max(inClipPos.w, 1e-5);
    if (screenUV.x >= 0.0 && screenUV.x <= 1.0 && screenUV.y >= 0.0 && screenUV.y <= 1.0) {
        float sceneDepth = texture(samplerDepth, screenUV).r;
        if (fragDepth > sceneDepth + 0.0005) {
            discard;
        }
    }

    vec4 tex = texture(samplerSprite, inUV);
    if (inParams.y >= 1.5) {
        // [FIX-78] Procedural 2D Tilemap Auto-Tile Renderer (Rect=2.0, Isometric=3.0, Hexagonal=4.0)
        // inParams.z = 8-bit diagonal-guarded bitmask (N=1,NE=2,E=4,SE=8,S=16,SW=32,W=64,NW=128)
        int mode = int(inParams.y + 0.5);
        int mask = int(inParams.z + 0.5);
        vec2 uv  = inUV;
        vec2 p   = uv * 2.0 - 1.0; // [-1, 1]

        float alpha = 1.0;
        float border = 0.0;

        if (mode == 2) {
            // Rectangular 47-Tile Blob: draw crisp beveled edge ONLY on exposed cardinal/inner-corner borders!
            float bw = 0.14;
            bool hasN  = (mask & 1)   != 0;
            bool hasNE = (mask & 2)   != 0;
            bool hasE  = (mask & 4)   != 0;
            bool hasSE = (mask & 8)   != 0;
            bool hasS  = (mask & 16)  != 0;
            bool hasSW = (mask & 32)  != 0;
            bool hasW  = (mask & 64)  != 0;
            bool hasNW = (mask & 128) != 0;

            if (!hasN && uv.y > 1.0 - bw) border = 1.0;
            if (!hasS && uv.y < bw)       border = 1.0;
            if (!hasE && uv.x > 1.0 - bw) border = 1.0;
            if (!hasW && uv.x < bw)       border = 1.0;

            // Inner corner bevel notches (when both adjacent cardinals are solid but diagonal is empty!)
            if (hasN && hasE && !hasNE && uv.x > 1.0 - bw && uv.y > 1.0 - bw) border = 1.0;
            if (hasS && hasE && !hasSE && uv.x > 1.0 - bw && uv.y < bw)       border = 1.0;
            if (hasS && hasW && !hasSW && uv.x < bw       && uv.y < bw)       border = 1.0;
            if (hasN && hasW && !hasNW && uv.x < bw       && uv.y > 1.0 - bw) border = 1.0;

            // Subtle interior tile seam grid
            float gridLine = step(0.96, max(abs(p.x), abs(p.y))) * 0.12;
            vec3 shade = mix(vec3(0.94 - gridLine), vec3(1.22), border);
            tex = vec4(shade, alpha);
        } else if (mode == 3) {
            // Isometric Diamond Auto-Tile (|p.x| + |p.y| <= 1.0)
            float d = abs(p.x) + abs(p.y);
            if (d > 1.0) discard;
            border = smoothstep(0.84, 0.92, d);
            vec3 shade = mix(vec3(0.94), vec3(1.24), border);
            tex = vec4(shade, 1.0);
        } else {
            // Pointy-Top Hexagonal Auto-Tile SDF
            vec2 ap = abs(p);
            float hexD = max(ap.x * 0.8660254 + ap.y * 0.5, ap.y);
            if (hexD > 0.98) discard;
            border = smoothstep(0.84, 0.92, hexD);
            vec3 shade = mix(vec3(0.94), vec3(1.24), border);
            tex = vec4(shade, 1.0);
        }
    } else if (inParams.y > 0.5) {
        // Crisp procedural flipbook emblem when no external texture is assigned yet
        vec2 p = (inUV - 0.5) * 2.0;
        float r = length(p);
        float ring = smoothstep(0.92, 0.84, r) - smoothstep(0.68, 0.60, r);
        float pulse = 0.72 + 0.28 * sin(inParams.z * 0.9 + atan(p.y, p.x) * 3.0);
        float core = smoothstep(0.45, 0.15, r);
        float alpha = clamp(ring + core * 0.85, 0.0, 1.0);
        vec3 col = mix(vec3(0.95, 0.80, 0.30), vec3(1.0), core) * pulse;
        tex = vec4(col, alpha);
    }

    vec4 finalCol = tex * inTint;
    if (finalCol.a < inParams.x) {
        discard;
    }

    outColor = finalCol;
}
