#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Animation {

// ============================================================================
// [FIX-93] Production Rigging & Skinning Suite:
//   1. Geodesic Voxel Binding (Dionne & de Lasa, SIGGRAPH/SCA 2013)
//      w_b(v) = 1 / ((1 - alpha)*d_b + alpha*d_b^2 + eps)^p, Top-4 normalized
//   2. Dual Quaternion Skinning (Kavan et al., ACM TOG 2008)
//      q_hat = q_r + eps * q_d with antipodality correction (0 candy-wrapper!)
//   3. Interactive Weight Painting Brush (Add / Subtract / Blur / Normalize, Max 4)
//   4. Armature Extrude, Subdivide & X-Axis Mirror (.L <-> .R)
// ============================================================================

struct BoneSegment3D {
    int       boneIndex = 0;
    glm::vec3 headPos{ 0.0f };
    glm::vec3 tailPos{ 0.0f };
};

struct GVBConfig {
    int   resolution = 48;     // Voxel grid side (32..64; 64^3 production resolution)
    float alpha      = 0.50f;  // Linear vs quadratic distance blend in Dionne & de Lasa formula
    float falloffP   = 3.50f;  // Weight falloff exponent p
    float epsilon    = 1e-4f;  // Singularity guard epsilon
    int   maxWeights = 4;      // Max bone influences per vertex (1..4)
};

struct GVBStats {
    int    resolution       = 0;
    uint32_t surfaceVoxels  = 0;
    uint32_t interiorVoxels = 0;
    uint32_t boundVertices  = 0;
    double elapsedMs        = 0.0;
};

class GeodesicVoxelBinder {
public:
    // Exact Dionne & de Lasa (2013) geodesic weight falloff
    static float EvaluateFalloffWeight(float geodesicDist, float alpha = 0.5f, float falloffP = 3.5f, float eps = 1e-4f);

    // Computes Top-4 normalized Geodesic Voxel Binding weights for arbitrary (including non-watertight) meshes!
    static GVBStats BindMesh(
        std::vector<Vertex>& vertices,
        const std::vector<uint32_t>& indices,
        const std::vector<BoneSegment3D>& bones,
        const GVBConfig& cfg = GVBConfig{}
    );

    // Helper: extracts BoneSegment3D array directly from SkeletonRootComponent
    static std::vector<BoneSegment3D> ExtractBoneSegments(const SkeletonRootComponent& skel);
};

// --- 2. Dual Quaternion Skinning (Kavan et al., ACM TOG 2008) ---
struct DualQuaternion {
    glm::quat real{ 1.0f, 0.0f, 0.0f, 0.0f };
    glm::quat dual{ 0.0f, 0.0f, 0.0f, 0.0f };

    static DualQuaternion FromRotationTranslation(const glm::quat& rot, const glm::vec3& trans);
    static DualQuaternion FromMatrix(const glm::mat4& m);

    void      normalize();
    glm::vec3 transformPoint(const glm::vec3& p) const;
    glm::vec3 transformNormal(const glm::vec3& n) const;
};

class SkinningEvaluator {
public:
    // Linear Blend Skinning (LBS) for comparison / legacy mode
    static void EvaluateLBS(
        const Vertex& v,
        const std::vector<glm::mat4>& skinMatrices,
        glm::vec3& outPos,
        glm::vec3& outNormal
    );

    // Antipodality-corrected Dual Quaternion Skinning (DQS — 100% twist volume preservation!)
    static void EvaluateDQS(
        const Vertex& v,
        const std::vector<DualQuaternion>& boneDualQuats,
        glm::vec3& outPos,
        glm::vec3& outNormal
    );

    static std::vector<DualQuaternion> ConvertPaletteToDualQuats(const std::vector<glm::mat4>& skinMatrices);
};

// --- 3. Interactive Weight Painting Brush (Add / Subtract / Blur / Replace, Max 4 Normalized) ---
enum class WeightBrushMode : int {
    Add      = 0,
    Subtract = 1,
    Blur     = 2,
    Replace  = 3
};

class WeightPainter {
public:
    // Applies a 3D spherical brush stroke to mesh vertices for targetBoneIndex (returns affected vertex count)
    static uint32_t ApplyBrushStroke(
        std::vector<Vertex>& vertices,
        const std::vector<uint32_t>& indices,
        const glm::vec3& brushCenter,
        float brushRadius,
        int targetBoneIndex,
        float strength,
        WeightBrushMode mode
    );

    // Enforces Top-4 bone influences & normalizes vertex boneWeights so sum == 1.0
    static void NormalizeVertexWeights(Vertex& v);

    // Reads the weight assigned to boneIndex on a given vertex (0.0 if absent)
    static float GetBoneWeight(const Vertex& v, int boneIndex);
};

// --- 4. Armature Authoring Tools (Extrude, Subdivide, X-Axis Mirror .L <-> .R) ---
class ArmatureAuthoring {
public:
    static int ExtrudeBone(SkeletonRootComponent& skel, int parentBoneIdx, const glm::vec3& tipOffset, const std::string& name);
    static int SubdivideBone(SkeletonRootComponent& skel, int boneIdx);
    static int MirrorBonesX(SkeletonRootComponent& skel); // Mirrors .L/_L bones to .R/_R across X=0
};

} // namespace Cogent::Animation
