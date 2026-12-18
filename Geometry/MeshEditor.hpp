#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <utility>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Geometry {

// ============================================================================
// [FIX-92] In-Engine 3D Mesh Editor (Object <-> Edit Mode) &
// Non-Destructive Modifier Stack (Solidify, Mirror, Array, Subdivision)
// ============================================================================

struct EditableMesh {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;

    size_t triangleCount() const { return indices.size() / 3; }
    bool   empty() const { return vertices.empty() || indices.size() < 3; }

    struct ValidationReport {
        uint32_t nanVertices         = 0;
        uint32_t outOfRangeIndices   = 0;
        uint32_t degenerateTriangles = 0;
        bool     isValid() const { return nanVertices == 0 && outOfRangeIndices == 0 && degenerateTriangles == 0; }
    };

    ValidationReport validate() const;

    static EditableMesh MakeUnitQuad(float halfSize = 0.5f, float centerX = 0.0f);
    static EditableMesh MakeUnitCube(const glm::vec3& center = glm::vec3(0.0f), float halfSize = 0.5f);
};

enum class OriginMode : int {
    GeometryCenter = 0, // AABB midpoint
    CenterOfMass   = 1, // Area-weighted triangle centroid
    WorldOrigin    = 2  // Align local origin to world (0,0,0)
};

struct MeshTransformPair {
    EditableMesh mesh;
    glm::mat4    worldMatrix{ 1.0f };
};

// Non-Destructive Modifier Parameters
struct SolidifyModifierParams {
    bool  enabled   = false;
    float thickness = 0.15f; // Extrusion depth along -normal
};

struct MirrorModifierParams {
    bool      enabled = false;
    bool      mirrorX = true;
    bool      mirrorY = false;
    bool      mirrorZ = false;
    glm::vec3 offset{ 0.0f };
};

struct ArrayModifierParams {
    bool      enabled = false;
    int       count   = 3;
    glm::vec3 offset{ 1.25f, 0.0f, 0.0f };
};

struct SubdivisionModifierParams {
    bool  enabled      = false;
    int   levels       = 1;     // 1..3 (each level multiplies triangle count by 4x!)
    float smoothFactor = 0.5f;  // 0 = flat midpoint split, 1 = full smooth Loop-style averaging
};

struct ModifierStackParams {
    SolidifyModifierParams    solidify{};
    MirrorModifierParams      mirror{};
    ArrayModifierParams       array{};
    SubdivisionModifierParams subdivision{};
};

class MeshEditor {
public:
    // --- Edit-Mode Sub-Object Deletion & Pruning ---
    static size_t DeleteFaces(EditableMesh& mesh, const std::vector<uint32_t>& faceIndices);
    static size_t DeleteVertices(EditableMesh& mesh, const std::vector<uint32_t>& vertexIndices);
    static size_t DeleteEdges(EditableMesh& mesh, const std::vector<std::pair<uint32_t, uint32_t>>& edges);
    static size_t PruneUnusedVertices(EditableMesh& mesh);

    // --- Normals & Tangent Basis ---
    static void RecalculateNormals(EditableMesh& mesh, bool smooth = true);
    static std::vector<glm::vec4> ComputeTangents(const EditableMesh& mesh);

    // --- Pivot / Origin & Freeze Transform ---
    // Shifts local vertices and compensates actorModelMatrix so world geometry stays invariant!
    static glm::vec3 SetOrigin(EditableMesh& mesh, glm::mat4& actorModelMatrix, OriginMode mode);

    // Freeze Transform: v' = M*v, n' = normalize((M^-1)^T * n), M <- I (flips winding if det(M3) < 0)
    static void ApplyTransform(EditableMesh& mesh, glm::mat4& actorModelMatrix);

    // --- Mesh Merge & Separate by Loose Parts ---
    static EditableMesh              MergeMeshes(const std::vector<MeshTransformPair>& inputs);
    static std::vector<EditableMesh> SeparateByLooseParts(const EditableMesh& mesh);

    // --- Individual Non-Destructive Modifiers ---
    static EditableMesh ApplySolidify(const EditableMesh& src, const SolidifyModifierParams& params);
    static EditableMesh ApplyMirror(const EditableMesh& src, const MirrorModifierParams& params);
    static EditableMesh ApplyArray(const EditableMesh& src, const ArrayModifierParams& params);
    static EditableMesh ApplySubdivision(const EditableMesh& src, const SubdivisionModifierParams& params);

    // Evaluates full non-destructive stack in order: Solidify -> Mirror -> Array -> Subdivision
    static EditableMesh EvaluateModifierStack(const EditableMesh& baseMesh, const ModifierStackParams& stack);
};

} // namespace Cogent::Geometry
