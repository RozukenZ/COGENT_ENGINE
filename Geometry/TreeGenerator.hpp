#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Geometry {

// ============================================================================
// [FIX-77] L-SYSTEMS & SPACE COLONIZATION PROCEDURAL TREES
//   1. Stochastic 3D L-Systems (Aristid Lindenmayer, 1968):
//        Rewriting grammar (F -> F[+F]F[-F]F) + 3D Turtle Graphics (H/L/U frame)
//   2. Space Colonization (Runions, Lane & Prusinkiewicz, 2007):
//        Crown attraction points pulling nearest branch nodes within radius d_i:
//        d_new = normalize( sum_{a in S(v)} (a - v) / ||a - v|| )
//   3. Da Vinci Pipe Model (Murray's Law):
//        r_parent^n = sum( r_child^n ),  n ~= 2.2  (strictly monotonic root->tip taper!)
//   4. Watertight Z-Up 3D Bark Frustums + Volumetric Leaf Crown Canopy Mesh
// ============================================================================

enum class TreeAlgorithm : int {
    SpaceColonization = 0, // Runions et al. (2007) organic crown-filling branching
    LSystem           = 1  // Lindenmayer (1968) stochastic 3D turtle grammar
};

enum class TreeSpeciesPreset : int {
    OakBroadleaf = 0, // Broad lush green dome crown
    AlpinePine   = 1, // Conical evergreen spire
    AutumnMaple  = 2, // Warm golden-crimson foliage
    SakuraBloom  = 3  // Soft cherry blossom canopy
};

struct TreeBranchNode {
    glm::vec3 position{ 0.0f };
    glm::vec3 growDir{ 0.0f, 0.0f, 1.0f };
    int32_t   parentIndex = -1;
    int32_t   depth       = 0;
    float     radius      = 0.04f;
    bool      isTip       = true;
};

struct TreeConfig {
    TreeAlgorithm     algorithm         = TreeAlgorithm::SpaceColonization;
    TreeSpeciesPreset species           = TreeSpeciesPreset::OakBroadleaf;
    uint32_t          seed              = 7701u;
    float             height            = 7.5f;   // Target tree height in meters (+Z)
    float             crownRadius       = 3.0f;   // Crown width radius in meters
    int               attractorCount    = 120;    // Space Colonization attraction points (40..400)
    float             influenceRadius   = 3.4f;   // d_i: max pull distance for attractors
    float             killRadius        = 0.72f;  // d_k: attractor consumption distance
    float             segmentLength     = 0.55f;  // Growth step length per iteration
    int               lsystemIterations = 3;      // L-System rewrite depth (2..4)
    float             branchAngleDeg    = 26.0f;  // L-System 3D turtle branching angle
    float             pipeExponent      = 2.2f;   // Da Vinci Pipe Model exponent n (~2.2)
    float             tipRadius         = 0.032f; // Terminal twig radius (m)
    int               radialSides       = 7;      // Bark cylinder radial segments (5..10)
    bool              includeLeaves     = true;
};

struct TreeStats {
    int      branchCount       = 0;
    int      nodeCount         = 0;
    int      leafClusterCount  = 0;
    float    rootRadius        = 0.0f;
    float    minTipRadius      = 0.0f;
    bool     monotonicTaper    = false; // True iff EVERY parent.radius > child.radius!
    uint32_t vertexCount       = 0;
    uint32_t triangleCount     = 0;
    uint32_t nanCount          = 0;
    uint32_t degenerateCount   = 0;
    float    genTimeMs         = 0.0f;
};

struct TreeMeshOutput {
    std::vector<Vertex>         vertices;
    std::vector<uint32_t>       indices;
    std::vector<TreeBranchNode> skeleton;
    TreeStats                   stats{};
};

class TreeGenerator {
public:
    // Exact Da Vinci Pipe Model formula: r_parent = (sum r_c^n)^(1/n)
    static float ComputePipeModelRadius(const std::vector<float>& childRadii, float exponent = 2.2f);

    // Deterministic / stochastic L-System grammar string expansion (Lindenmayer 1968)
    static std::string ExpandLSystem(
        const std::string& axiom,
        int iterations,
        uint32_t seed,
        bool stochastic = true
    );

    // Compute normalized Space Colonization pull direction from attractor set S(v)
    static glm::vec3 ComputeColonizationDirection(
        const glm::vec3& nodePos,
        const std::vector<glm::vec3>& attractors
    );

    // Generate complete 3D skeleton + Pipe-Model radii + watertight bark & leaf canopy mesh
    static TreeMeshOutput GenerateTree(const TreeConfig& cfg);

private:
    static std::vector<TreeBranchNode> buildSpaceColonizationSkeleton(const TreeConfig& cfg);
    static std::vector<TreeBranchNode> buildLSystemSkeleton(const TreeConfig& cfg);
    static bool applyDaVinciPipeModel(std::vector<TreeBranchNode>& nodes, const TreeConfig& cfg);
};

} // namespace Cogent::Geometry
