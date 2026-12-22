#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Animation {

// ============================================================================
// [FIX-57] AAA ANIMATION IK SUITE
//   1. Two-Bone Analytical IK (Law of Cosines + Pole Vector)
//   2. FABRIK N-Segment Solver (Aristidou & Lasenby, 2011) + Cone Constraints
//   3. Foot IK / Ground Placement (Pelvis Drop + Dual-Leg Analytical IK)
//   4. Look-At / Aim IK (Ergonomic Head + Chest Yaw/Pitch Clamped Solver)
// ============================================================================

struct TwoBoneIKResult {
    bool      solved         = false;
    glm::vec3 newMidPos      = glm::vec3(0.0f);
    glm::vec3 newTipPos      = glm::vec3(0.0f);
    glm::quat rootDeltaRot   = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::quat midDeltaRot    = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    float     targetError    = 0.0f;
    float     maxLengthError = 0.0f;
};

struct FABRIKResult {
    bool                   solved         = false;
    int                    iterations     = 0;
    float                  targetError    = 0.0f;
    float                  maxLengthError = 0.0f;
    std::vector<glm::vec3> positions;
};

// [FIX-111] Universal Auto-IK Bone Pin (locks feet/hands in world space during Full-Body posing!)
struct PinnedBoneTarget {
    int       boneIndex   = -1;
    glm::vec3 worldPos    = glm::vec3(0.0f);
    int       chainLength = 3;
};

struct AutoIKResult {
    bool             solved         = false;
    std::vector<int> chainBones;
    float            targetError    = 0.0f;
    float            maxLengthError = 0.0f;
    int              pinsMaintained = 0;
    // [FIX-116] Anti-Twist & Reach-Overflow Cascade Telemetry
    float            reachRatio     = 0.0f;
    float            clavicleRotDeg = 0.0f;
    float            spineLeanDeg   = 0.0f;
    float            hipsShiftM     = 0.0f;
    bool             cascadeEngaged = false;
};

// [FIX-116] Swing-Twist Quaternion Decomposition & Anatomical Joint ROM Limit Spec
struct SwingTwistResult {
    glm::quat swing       = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::quat twist       = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    float     swingDeg    = 0.0f;
    float     twistDeg    = 0.0f; // Signed twist angle around axis (deg)
};

struct AnatomicalJointROM {
    bool  isHinge       = false; // True for Elbow & Knee (1-axis flexion 0..maxFlex, 0 hyper-extension!)
    float maxFlexDeg    = 145.0f;
    float maxLateralDeg = 5.0f;
    float maxSwingDeg   = 85.0f;
    float maxTwistDeg   = 45.0f;
};

class IKSolver {
public:
    // 1. Two-Bone Analytical IK (Law of Cosines + Pole Vector — exact segment length preservation, 0 NaN)
    static TwoBoneIKResult SolveTwoBoneIK(
        const glm::vec3& rootPos,
        const glm::vec3& midPos,
        const glm::vec3& tipPos,
        const glm::vec3& targetPos,
        const glm::vec3& poleHintPos,
        float            weight = 1.0f
    );

    // 2. FABRIK Solver (Aristidou & Lasenby 2011) for N-segment chains with optional cone angle limit (deg; 0 = unconstrained)
    static FABRIKResult SolveFABRIK(
        const std::vector<glm::vec3>& initialPositions,
        const glm::vec3&              targetPos,
        int                           maxIterations = 12,
        float                         tolerance     = 1e-4f,
        float                         coneLimitDeg  = 0.0f
    );

    // 3. Apply Analytical Two-Bone IK directly onto actor.skeleton (world-space target & pole -> updates bones & skinMatrices)
    static bool ApplyTwoBoneIKToSkeleton(
        GameObject&      actor,
        int              rootBoneIdx,
        int              midBoneIdx,
        int              tipBoneIdx,
        const glm::vec3& targetWorld,
        const glm::vec3& poleWorld,
        float            weight = 1.0f
    );

    // 4. Apply FABRIK directly onto an arbitrary ordered bone chain [root, ..., tip] on actor.skeleton
    static bool ApplyFABRIKToSkeleton(
        GameObject&             actor,
        const std::vector<int>& chainBoneIndices,
        const glm::vec3&        targetWorld,
        float                   weight       = 1.0f,
        float                   coneLimitDeg = 0.0f
    );

    // 5. Foot IK / Ground Placement (samples terrain/floor height under both feet, lowers hips, solves both legs via Two-Bone IK)
    static bool SolveFootIK(
        GameObject&                    actor,
        const std::vector<GameObject>& sceneObjects,
        float                          waterTime        = 0.0f,
        float                          maxPelvisDrop    = 0.35f,
        float                          footHeightOffset = 0.06f,
        float                          weight           = 1.0f
    );

    // 6. Look-At / Aim IK (ergonomically splits yaw/pitch between Chest and Head with clamp)
    static bool SolveLookAtIK(
        GameObject&      actor,
        const glm::vec3& lookTargetWorld,
        float            maxYawDeg   = 70.0f,
        float            maxPitchDeg = 40.0f,
        float            weight      = 1.0f,
        float            chestShare  = 0.35f
    );

    // Helper: Collect ordered bone index chain from rootBoneIdx down to tipBoneIdx (returns empty if tip is not a descendant of root)
    static std::vector<int> BuildBoneChain(
        const SkeletonRootComponent& skel,
        int                          rootBoneIdx,
        int                          tipBoneIdx
    );

    // Helper: Refresh worldPos, worldDir & GPU skinMatrices after IK edits
    static void RefreshSkinPalette(GameObject& actor);

    // [FIX-111] Universal Auto-IK for EVERY existing bone (Blender Auto-IK + Aristidou & Lasenby FABRIK + Pole Vector + Full-Body Pinning!)
    static std::vector<int> BuildAutoIKChain(
        const SkeletonRootComponent& skel,
        int                          tipBoneIdx,
        int                          maxChainLength    = 3,
        bool                         stopAtRootOrPelvis = true
    );

    static glm::vec3 ComputeAutoPoleHintWorld(
        const GameObject&       actor,
        const std::vector<int>& chain
    );

    static AutoIKResult SolveAutoIKForBone(
        GameObject&                          actor,
        int                                  tipBoneIdx,
        const glm::vec3&                     targetWorld,
        int                                  chainLength            = 3,
        float                                weight                 = 1.0f,
        float                                coneLimitDeg           = 75.0f,
        const glm::vec3*                     customPoleWorld        = nullptr,
        const std::vector<PinnedBoneTarget>* pinnedBones            = nullptr,
        bool                                 enableAnatomicalLimits = true,
        bool                                 enableReachCascade     = true
    );

    // [FIX-116] Baerlocher & Boulic Swing-Twist Decomposition + Anatomical Joint ROM Clamp (Anti-Twist / Anti-Hyperextension!)
    static SwingTwistResult DecomposeSwingTwist(
        const glm::quat& q,
        const glm::vec3& twistAxisUnit
    );

    static AnatomicalJointROM GetBoneAnatomicalROM(
        const SkeletonRootComponent& skel,
        int                          boneIdx
    );

    // Clamps bone's current local rotation relative to bind pose into anatomical ROM (propagates cleanly to descendants).
    // Returns true if the rotation was clamped; optionally reports post-clamp twist (deg) & hyper-extension (deg, 0 = safe).
    static bool ClampBoneAnatomicalROM(
        GameObject& actor,
        int         boneIdx,
        float*      outPostTwistDeg    = nullptr,
        float*      outPostHyperExtDeg = nullptr
    );

    // Inspect current bone twist (deg) and hinge hyper-extension (deg, >0 only if bent backwards) relative to bind pose.
    static void MeasureBoneJointAngles(
        const SkeletonRootComponent& skel,
        int                          boneIdx,
        float&                       outSwingDeg,
        float&                       outAbsTwistDeg,
        float&                       outHyperExtDeg
    );

    // [FIX-116] Full-Body Natural Reach-Overflow Cascade IK (Arm -> Clavicle -> UpperChest/Chest/Spine -> Hips + Pinned Feet!)
    static AutoIKResult SolveFullBodyReachCascade(
        GameObject&                          actor,
        int                                  tipBoneIdx,
        const glm::vec3&                     targetWorld,
        int                                  baseChainLength        = 3,
        float                                weight                 = 1.0f,
        float                                coneLimitDeg           = 75.0f,
        const glm::vec3*                     customPoleWorld        = nullptr,
        const std::vector<PinnedBoneTarget>* pinnedBones            = nullptr,
        bool                                 enableAnatomicalLimits = true
    );

    // FK local bone rotation helper (propagates cleanly to descendants + optional Anatomical ROM Clamp + refreshes skin palette)
    static bool ApplyFKBoneRotation(
        GameObject&      actor,
        int              boneIdx,
        const glm::quat& deltaWorldRot,
        bool             enableAnatomicalLimits = false
    );

    // Blender-style X-axis Pose Mirror (L <-> R bone local rotation & position symmetry)
    static int MirrorSkeletonPoseLR(GameObject& actor);
};

} // namespace Cogent::Animation
