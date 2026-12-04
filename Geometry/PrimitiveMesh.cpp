#include "PrimitiveMesh.hpp"
#include <cmath>
#ifndef PI
#define PI 3.14159265359f
#endif

// ==========================================
// 1. SPHERE (Bola)
// ==========================================
void PrimitiveMesh::createSphere(float radius, int sectors, int stacks) {
    vertices.clear(); indices.clear();
    float x, y, z, xy;                              
    float nx, ny, nz, lengthInv = 1.0f / radius;    
    float s, t;                                     

    for(int i = 0; i <= stacks; ++i) {
        float stackAngle = PI / 2 - i * PI / stacks;        
        xy = radius * cosf(stackAngle);             
        z = radius * sinf(stackAngle);              

        for(int j = 0; j <= sectors; ++j) {
            float sectorAngle = j * 2 * PI / sectors;           

            x = xy * cosf(sectorAngle);             
            y = xy * sinf(sectorAngle);             
            
            nx = x * lengthInv;
            ny = y * lengthInv;
            nz = z * lengthInv;

            s = (float)j / sectors;
            t = (float)i / stacks;

            vertices.push_back({{x, y, z}, {1.0f, 1.0f, 1.0f}, {nx, ny, nz}, {s, t}});
        }
    }

    for(int i = 0; i < stacks; ++i) {
        int k1 = i * (sectors + 1);     
        int k2 = k1 + sectors + 1;      

        for(int j = 0; j < sectors; ++j, ++k1, ++k2) {
            if(i != 0) {
                indices.push_back(k1); indices.push_back(k2); indices.push_back(k1 + 1);
            }
            if(i != (stacks - 1)) {
                indices.push_back(k1 + 1); indices.push_back(k2); indices.push_back(k2 + 1);
            }
        }
    }
}

// ==========================================
// 2. CUBE (Kotak)
// ==========================================
void PrimitiveMesh::createCube() {
    vertices.clear(); indices.clear();

    // Front Face
    vertices.push_back({{-0.5f, -0.5f,  0.5f}, {1,1,1}, {0, 0, 1}, {0, 1}}); // 0
    vertices.push_back({{ 0.5f, -0.5f,  0.5f}, {1,1,1}, {0, 0, 1}, {1, 1}}); // 1
    vertices.push_back({{ 0.5f,  0.5f,  0.5f}, {1,1,1}, {0, 0, 1}, {1, 0}}); // 2
    vertices.push_back({{-0.5f,  0.5f,  0.5f}, {1,1,1}, {0, 0, 1}, {0, 0}}); // 3
    
    // Back Face
    vertices.push_back({{ 0.5f, -0.5f, -0.5f}, {1,1,1}, {0, 0, -1}, {0, 1}}); // 4
    vertices.push_back({{-0.5f, -0.5f, -0.5f}, {1,1,1}, {0, 0, -1}, {1, 1}}); // 5
    vertices.push_back({{-0.5f,  0.5f, -0.5f}, {1,1,1}, {0, 0, -1}, {1, 0}}); // 6
    vertices.push_back({{ 0.5f,  0.5f, -0.5f}, {1,1,1}, {0, 0, -1}, {0, 0}}); // 7

    // Top Face
    vertices.push_back({{-0.5f,  0.5f,  0.5f}, {1,1,1}, {0, 1, 0}, {0, 1}}); // 8
    vertices.push_back({{ 0.5f,  0.5f,  0.5f}, {1,1,1}, {0, 1, 0}, {1, 1}}); // 9
    vertices.push_back({{ 0.5f,  0.5f, -0.5f}, {1,1,1}, {0, 1, 0}, {1, 0}}); // 10
    vertices.push_back({{-0.5f,  0.5f, -0.5f}, {1,1,1}, {0, 1, 0}, {0, 0}}); // 11

    // Bottom Face
    vertices.push_back({{-0.5f, -0.5f, -0.5f}, {1,1,1}, {0, -1, 0}, {0, 1}}); // 12
    vertices.push_back({{ 0.5f, -0.5f, -0.5f}, {1,1,1}, {0, -1, 0}, {1, 1}}); // 13
    vertices.push_back({{ 0.5f, -0.5f,  0.5f}, {1,1,1}, {0, -1, 0}, {1, 0}}); // 14
    vertices.push_back({{-0.5f, -0.5f,  0.5f}, {1,1,1}, {0, -1, 0}, {0, 0}}); // 15

    // Right Face
    vertices.push_back({{ 0.5f, -0.5f,  0.5f}, {1,1,1}, {1, 0, 0}, {0, 1}}); // 16
    vertices.push_back({{ 0.5f, -0.5f, -0.5f}, {1,1,1}, {1, 0, 0}, {1, 1}}); // 17
    vertices.push_back({{ 0.5f,  0.5f, -0.5f}, {1,1,1}, {1, 0, 0}, {1, 0}}); // 18
    vertices.push_back({{ 0.5f,  0.5f,  0.5f}, {1,1,1}, {1, 0, 0}, {0, 0}}); // 19

    // Left Face
    vertices.push_back({{-0.5f, -0.5f, -0.5f}, {1,1,1}, {-1, 0, 0}, {0, 1}}); // 20
    vertices.push_back({{-0.5f, -0.5f,  0.5f}, {1,1,1}, {-1, 0, 0}, {1, 1}}); // 21
    vertices.push_back({{-0.5f,  0.5f,  0.5f}, {1,1,1}, {-1, 0, 0}, {1, 0}}); // 22
    vertices.push_back({{-0.5f,  0.5f, -0.5f}, {1,1,1}, {-1, 0, 0}, {0, 0}}); // 23

    uint32_t cubeIndices[] = {
        0, 1, 2, 2, 3, 0,       // Front
        4, 5, 6, 6, 7, 4,       // Back
        8, 9, 10, 10, 11, 8,    // Top
        12, 13, 14, 14, 15, 12, // Bottom
        16, 17, 18, 18, 19, 16, // Right
        20, 21, 22, 22, 23, 20  // Left
    };

    for (uint32_t i : cubeIndices) indices.push_back(i);
}

// ==========================================
// 3. TRIANGLE
// ==========================================
void PrimitiveMesh::createTriangle() {
    vertices.clear(); indices.clear();
    vertices.push_back({{-0.5f, -0.5f, 0.0f}, {1,1,1}, {0, 0, 1}, {0.0f, 1.0f}}); 
    vertices.push_back({{ 0.5f, -0.5f, 0.0f}, {1,1,1}, {0, 0, 1}, {1.0f, 1.0f}}); 
    vertices.push_back({{ 0.0f,  0.5f, 0.0f}, {1,1,1}, {0, 0, 1}, {0.5f, 0.0f}}); 
    indices = {0, 1, 2};
}

// ==========================================
// 4. CYLINDER (Z-Up to match Camera & Sphere)
// ==========================================
void PrimitiveMesh::createCylinder(float radius, float height, int segments) {
    vertices.clear(); indices.clear();
    
    // [OLD BUG] Previously generated along Y-axis ({x, +-height/2, z}) while engine is Z-up!
    // 1. Generate Body Vertices (aligned along Z axis)
    for (int i = 0; i <= segments; i++) {
        float theta = (float)i / (float)segments * 2.0f * PI;
        float x = radius * cosf(theta);
        float y = radius * sinf(theta);
        float u = (float)i / (float)segments;
        glm::vec3 normal = glm::normalize(glm::vec3(x, y, 0.0f));

        // Old Y-up: vertices.push_back({{x, height/2, z}, {1,1,1}, normal, {u, 0.0f}});
        // Old Y-up: vertices.push_back({{x, -height/2, z}, {1,1,1}, normal, {u, 1.0f}});
        vertices.push_back({{x, y,  height/2}, {1,1,1}, normal, {u, 0.0f}});
        vertices.push_back({{x, y, -height/2}, {1,1,1}, normal, {u, 1.0f}});
    }

    // Indices Body (CCW looking from outside)
    for (int i = 0; i < segments; i++) {
        int top1 = i * 2;
        int bottom1 = i * 2 + 1;
        int top2 = (i + 1) * 2;
        int bottom2 = (i + 1) * 2 + 1;

        indices.push_back(bottom1); indices.push_back(bottom2); indices.push_back(top2);
        indices.push_back(bottom1); indices.push_back(top2); indices.push_back(top1);
    }

    // 2. Caps (+Z top, -Z bottom)
    int baseIndex = (int)vertices.size();
    vertices.push_back({{0, 0,  height/2}, {1,1,1}, {0,0,1}, {0.5f, 0.5f}});  // Top Center
    vertices.push_back({{0, 0, -height/2}, {1,1,1}, {0,0,-1}, {0.5f, 0.5f}}); // Bottom Center
    int topCenterIdx = baseIndex;
    int botCenterIdx = baseIndex + 1;

    for (int i = 0; i <= segments; i++) {
        float theta = (float)i / (float)segments * 2.0f * PI;
        float x = radius * cosf(theta);
        float y = radius * sinf(theta);
        float u = (x / radius + 1) * 0.5f;
        float v = (y / radius + 1) * 0.5f;

        vertices.push_back({{x, y,  height/2}, {1,1,1}, {0,0,1}, {u, v}});
        vertices.push_back({{x, y, -height/2}, {1,1,1}, {0,0,-1}, {u, v}});
    }

    int circleStart = baseIndex + 2;
    for (int i = 0; i < segments; i++) {
        int currentTop = circleStart + i * 2;
        int nextTop = circleStart + (i + 1) * 2;
        int currentBot = circleStart + i * 2 + 1;
        int nextBot = circleStart + (i + 1) * 2 + 1;

        // Top Cap (+Z normal, CCW from +Z)
        indices.push_back(topCenterIdx); indices.push_back(currentTop); indices.push_back(nextTop);
        // Bottom Cap (-Z normal, CCW from -Z)
        indices.push_back(botCenterIdx); indices.push_back(nextBot); indices.push_back(currentBot);
    }
}

// ==========================================
// 5. CAPSULE (Z-Up to match Camera, Sphere & Types.hpp)
// ==========================================
void PrimitiveMesh::createCapsule(float radius, float height, int sectors, int stacks) {
    vertices.clear(); indices.clear();
    
    float cylinderHeight = height - 2 * radius;
    if (cylinderHeight < 0) cylinderHeight = 0; 

    float halfH = cylinderHeight * 0.5f;
    int halfStacks = stacks / 2;

    // [OLD BUG] Previously aligned along Y-axis ({x, finalY, z}) contradicting Z-up world & Types.hpp comment:
    // float yOffset = (i <= halfStacks) ? -halfH : halfH;
    // float y = radius * -cosf(phi); float finalY = y + yOffset;
    // vertices.push_back({{x, finalY, z}, {1,1,1}, normal, {u, v}});
    for(int i = 0; i <= stacks; ++i) {
        float phi = (float)i / stacks * PI; // 0 (top pole +Z) -> PI (bottom pole -Z)
        float zOffset = (i <= halfStacks) ? halfH : -halfH;
        float xy = radius * sinf(phi);
        float z = radius * cosf(phi);
        float finalZ = z + zOffset;

        for(int j = 0; j <= sectors; ++j) {
            float theta = j * 2 * PI / sectors;
            float x = xy * cosf(theta);
            float y = xy * sinf(theta);
            glm::vec3 normal = glm::normalize(glm::vec3(x, y, z));
            float u = (float)j / sectors;
            float v = (float)i / stacks;

            vertices.push_back({{x, y, finalZ}, {1,1,1}, normal, {u, v}});
        }
    }

    for(int i = 0; i < stacks; ++i) {
        int k1 = i * (sectors + 1);     
        int k2 = k1 + sectors + 1;      

        for(int j = 0; j < sectors; ++j, ++k1, ++k2) {
            if(i != 0) {
                indices.push_back(k1); indices.push_back(k2); indices.push_back(k1 + 1);
            }
            if(i != (stacks - 1)) {
                indices.push_back(k1 + 1); indices.push_back(k2); indices.push_back(k2 + 1);
            }
        }
    }
}

// ==========================================
// 6. CONE (Z-Up, apex at +height/2, base cap at -height/2)
// ==========================================
void PrimitiveMesh::createCone(float radius, float height, int sectors) {
    vertices.clear(); indices.clear();
    if (sectors < 3) sectors = 3;

    float halfH = height * 0.5f;
    float slopeLen = std::sqrt(radius * radius + height * height);
    float nz = radius / slopeLen;
    float nxy = height / slopeLen;

    // Side surface
    for (int i = 0; i <= sectors; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(sectors);
        float theta = u * 2.0f * PI;
        float ct = cosf(theta), st = sinf(theta);
        glm::vec3 n = glm::normalize(glm::vec3(ct * nxy, st * nxy, nz));
        // Apex vertex per sector for clean shading
        vertices.push_back({{0.0f, 0.0f, halfH}, {1,1,1}, n, {u, 1.0f}});
        vertices.push_back({{radius * ct, radius * st, -halfH}, {1,1,1}, n, {u, 0.0f}});
    }
    for (int i = 0; i < sectors; ++i) {
        int apex = i * 2;
        int b1   = i * 2 + 1;
        int b2   = (i + 1) * 2 + 1;
        indices.push_back(b1); indices.push_back(b2); indices.push_back(apex);
    }

    // Bottom cap (-Z normal, CCW from -Z)
    int baseCenter = static_cast<int>(vertices.size());
    vertices.push_back({{0.0f, 0.0f, -halfH}, {1,1,1}, {0,0,-1}, {0.5f, 0.5f}});
    for (int i = 0; i <= sectors; ++i) {
        float theta = static_cast<float>(i) / static_cast<float>(sectors) * 2.0f * PI;
        float x = radius * cosf(theta), y = radius * sinf(theta);
        vertices.push_back({{x, y, -halfH}, {1,1,1}, {0,0,-1}, {(x / radius + 1.0f) * 0.5f, (y / radius + 1.0f) * 0.5f}});
    }
    for (int i = 0; i < sectors; ++i) {
        indices.push_back(baseCenter);
        indices.push_back(baseCenter + 1 + i + 1);
        indices.push_back(baseCenter + 1 + i);
    }
}

// ==========================================
// 7. TORUS (XY-plane ring, Z-up, CCW winding)
// ==========================================
void PrimitiveMesh::createTorus(float majorRadius, float minorRadius, int majorSegments, int minorSegments) {
    vertices.clear(); indices.clear();
    if (majorSegments < 6) majorSegments = 6;
    if (minorSegments < 6) minorSegments = 6;

    for (int i = 0; i <= majorSegments; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(majorSegments);
        float theta = u * 2.0f * PI;
        float ct = cosf(theta), st = sinf(theta);

        for (int j = 0; j <= minorSegments; ++j) {
            float v = static_cast<float>(j) / static_cast<float>(minorSegments);
            float phi = v * 2.0f * PI;
            float cp = cosf(phi), sp = sinf(phi);

            float r = majorRadius + minorRadius * cp;
            glm::vec3 pos(r * ct, r * st, minorRadius * sp);
            glm::vec3 normal = glm::normalize(glm::vec3(cp * ct, cp * st, sp));
            vertices.push_back({pos, {1,1,1}, normal, {u * 2.0f, v}});
        }
    }

    int ringVerts = minorSegments + 1;
    for (int i = 0; i < majorSegments; ++i) {
        for (int j = 0; j < minorSegments; ++j) {
            int a = i * ringVerts + j;
            int b = (i + 1) * ringVerts + j;
            int c = (i + 1) * ringVerts + (j + 1);
            int d = i * ringVerts + (j + 1);
            indices.push_back(a); indices.push_back(b); indices.push_back(c);
            indices.push_back(a); indices.push_back(c); indices.push_back(d);
        }
    }
}