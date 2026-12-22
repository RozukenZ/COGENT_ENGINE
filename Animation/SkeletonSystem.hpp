#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <string>
#include <functional>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Resources/Model.hpp"
#include "../Physics/WindSystem.hpp"
#include "../Physics/WaterSystem.hpp"

namespace Cogent::Animation {

struct AnimationClip; // Forward decl for [FIX-42] direct skeletal clip evaluation
struct AvatarMask;    // Forward decl for [FIX-57] per-body-part masked animation layering

// [FIX-42] Retarget telemetry returned by SkeletonSystem::EvaluateBoneClip
struct BoneRetargetStats {
    int  totalClipTracks   = 0;
    int  matchedBones      = 0;
    int  exactMatches      = 0;
    int  retargetedMatches = 0;
};

struct FootstepEvent {
    int             actorIndex  = -1;
    int             boneIndex   = -1;
    glm::vec3       worldPos    = glm::vec3(0.0f);
    FootSurfaceKind surfaceKind = FootSurfaceKind::Stone;
    float           volume      = 0.85f;
    std::string     wavPath;
};

// [FIX-114] Real-time telemetry for Anisotropic 3-Axis Bust/Chest & Thigh/Hip Soft-Tissue Physics
struct SoftTissueStats {
    int   chestBonesSolved  = 0;
    int   thighBonesSolved  = 0;
    float maxChestDispMm    = 0.0f;
    float maxThighDispMm    = 0.0f;
    float minChestInwardMm  = 0.0f; // Always >= -3.0 mm (0% ribcage penetration!)
    float lastFootstepShock = 0.0f;
};

struct SkeletonTelemetry {
    uint32_t activeRigs         = 0;
    uint32_t totalBones         = 0;
    uint32_t activeFootContacts = 0;
    uint32_t activeSpringBones  = 0;
    uint32_t totalFootsteps     = 0;
    uint32_t stepsStone         = 0;
    uint32_t stepsGrass         = 0;
    uint32_t stepsWater         = 0;
    uint32_t stepsWood          = 0;
    float    maxSpringAngleDeg  = 0.0f;
    float    lastTickMs         = 0.0f;
};

// ============================================================================
// [PHASE H - v0.8.0-alpha] Skeleton / Rigging ("Humanoid" / "Lifeform"),
// Smart Root Auto-Partition, FootContact Surface Sound Detector & SpringBone Wind
// ============================================================================
class SkeletonSystem {
public:
    using FootstepCallback = std::function<void(const FootstepEvent&)>;
    using SpawnChildCallback = std::function<int(int meshID, const glm::vec3& pos, const std::string& name, int parentId)>;

    static const char* ArchetypeName(RigArchetype a);
    static const char* BodyPartRoleName(BodyPartRole r);
    static const char* AnimStateName(SkeletonAnimState s);
    static const char* SurfaceKindName(FootSurfaceKind k);
    static const char* BonePhysicsTagName(BonePhysicsTag tag); // [FIX-44]
    static const char* PhysicsFeelPresetName(PhysicsFeelPreset preset); // [FIX-119]
    static void        ApplyPhysicsFeelPreset(SkeletonRootComponent& skel, PhysicsFeelPreset preset); // [FIX-119]
    static std::string FootstepWavForSurface(FootSurfaceKind k);

    // [FIX-44 / FIX-112 / FIX-114] Per-Bone Physics Tagging, 14+ Full-Body Capsule Auto-Colliders,
    // 120 Hz Critically-Damped Cosserat Hair + Coupled XPBD Cloth & Anisotropic 3-Axis Chest/Thigh Soft-Tissue Solver!
    static void ApplyPhysicsTagPreset(SkeletonBoneRuntime& bone, BonePhysicsTag tag);
    static int  ApplyPhysicsTagToChain(SkeletonRootComponent& skel, int rootBoneIdx, BonePhysicsTag tag);
    static int  AutoTagPhysicsBones(SkeletonRootComponent& skel);
    static void ResetBonePhysicsState(GameObject& actor);
    static int  StepSpringBoneXPBD(
        GameObject& actor,
        float deltaTime,
        const Cogent::Physics::WindSystem* windSystem,
        float simTime,
        float* outMaxDeflectDeg = nullptr,
        float* outMaxPenetrationM = nullptr,
        SoftTissueStats* outSoftStats = nullptr
    );

    // Synthesizes 4 crisp studio procedural footstep WAV files in AudioAssets/ if missing
    static void EnsureFootstepAudioAssets();

    // Populates canonical Unity/Unreal-style bone hierarchy (Humanoid 23 bones, Quadruped 19, Avian 15)
    static void BuildBoneHierarchy(SkeletonRootComponent& skel);

    // [FIX-32] Priority #1: Build exact SkeletonBoneRuntime directly from native FBX/glTF joints
    static bool BuildFromImportedBones(
        SkeletonRootComponent& skel,
        const std::vector<Model::ImportedBone>& nativeBones
    );

    // [FIX-32] Priority #2: Pinocchio-inspired Volumetric Silhouette & Limb-Axis Auto-Rig (fits T-Pose & A-Pose meshes!)
    static bool FitHumanoidRigToMesh(
        SkeletonRootComponent& skel,
        const std::vector<Vertex>& vertices,
        const glm::vec3& localMin,
        const glm::vec3& localMax
    );

    // [FIX-42 / FIX-50] Universal Avatar-Driven Skeletal Animation Evaluator & Space-Normalized Retargeter
    // Zero game-specific hardcoding — reads HumanoidAvatarConfig (auto-mapped via 2-Stage Anatomy + Pure Topology Solver)!
    static int EvaluateBoneClip(
        GameObject& actor,
        const AnimationClip& clip,
        float timeSec,
        bool lockRootMotion = true,
        float blendWeight = 1.0f,
        BoneRetargetStats* outStats = nullptr
    );

    // [FIX-57] Build per-bone mask weights (0.0 or 1.0) from AvatarMask using HumanoidAvatarConfig (propagates down unmapped children!)
    static std::vector<float> BuildAvatarMaskWeights(
        const SkeletonRootComponent& skel,
        const AvatarMask& mask
    );

    // [FIX-57] Avatar-Masked & Additive Animation Layer Evaluator (bones with mask<=0.001 stay 100% untouched!)
    static int EvaluateBoneClipMasked(
        GameObject& actor,
        const AnimationClip& clip,
        float timeSec,
        const std::vector<float>& boneMaskWeights,
        bool additive = false,
        bool lockRootMotion = true,
        float layerWeight = 1.0f,
        BoneRetargetStats* outStats = nullptr
    );

    // [FIX-57] Multi-Clip 1D / 2D Blend Tree Evaluator (blends N weighted clips smoothly onto actor.skeleton)
    static int EvaluateBlendTree(
        GameObject& actor,
        const std::vector<std::pair<const AnimationClip*, float>>& weightedClips,
        float normalizedTime,
        bool lockRootMotion = true
    );

    // [FIX-50] Unity-Style Universal Humanoid Avatar Mapping & Locked T-Pose Calibration Suite
    // Stage 1: Generic international anatomical token matching | Stage 2: Pure Skeleton Topology Graph Solver (works on anonymous Bone_00..Bone_N!)
    static int  AutoMapHumanoidAvatar(SkeletonRootComponent& skel);
    static bool ValidateHumanoidAvatar(const SkeletonRootComponent& skel, int* outMappedRequired = nullptr, int* outTotalMapped = nullptr);
    static bool EnforceTPose(SkeletonRootComponent& skel, float* outMaxArmHorizErrDeg = nullptr);
    static void ResetAvatarCalibrationPose(SkeletonRootComponent& skel);
    static void EvaluateAvatarCalibrationPose(
        const GameObject& actor,
        bool applyMusclePreview,
        std::vector<glm::mat4>& outSkinMatrices,
        std::vector<glm::vec3>& outBoneLocalPos
    );

    // [FIX-42] Restores a rigged actor cleanly back to its exact T/A-Pose Bind Pose (Identity skin matrices)
    static void ResetToBindPose(GameObject& actor);

    // [FIX-51] Bone Hierarchy Editing (Unparent & Anti-Cycle Reparent) + Direct Rigging from Scene Hierarchy
    static bool IsBoneDescendant(const SkeletonRootComponent& skel, int candidateDescendant, int ancestorIdx);
    static bool UnparentBone(SkeletonRootComponent& skel, int boneIdx);
    static bool ReparentBone(SkeletonRootComponent& skel, int childBoneIdx, int newParentBoneIdx);
    static int  AttachRigFromMesh(GameObject& actor, const std::vector<Model>* sceneMeshes);

    // Smart Root Auto-Partition: reads child actors of rootIdx (by name heuristics or vertical/lateral bounds),
    // classifies important body parts (Head, Torso, Arms, Legs, Feet, Hair, Cloth), binds bones, and auto-attaches
    // FootContactComponent (feet) + SpringBoneComponent (hair/cloth/tail)!
    static int AutoPartitionRoot(int rootIdx, std::vector<GameObject>& objects);

    // Spawns clean articulated 3D body-part child actors for a Humanoid or Lifeform root and binds them automatically
    static int BuildArticulatedCharacter(
        int rootIdx,
        std::vector<GameObject>& objects,
        const SpawnChildCallback& spawnChild
    );

    // Detects the ground/water height and surface material directly beneath a world XY foot coordinate
    static void SampleSurfaceUnderFoot(
        const glm::vec3& footWorldPos,
        const std::vector<GameObject>& objects,
        float waterTime,
        float& outSurfaceZ,
        FootSurfaceKind& outSurfaceKind
    );

    void resetStats();

    // Updates all active Humanoid/Lifeform rigs, locomotion FK, FootContact sound detection,
    // and SpringBone Hair/Cloth secondary physics coupled directly to Phase F WindSystem!
    void update(
        float deltaTime,
        bool isPlaying,
        std::vector<GameObject>& objects,
        const Cogent::Physics::WindSystem* windSystem,
        const Cogent::Physics::WaterSystem* waterSystem,
        const FootstepCallback& onFootstep = nullptr
    );

    const SkeletonTelemetry& getTelemetry() const { return m_telemetry; }

private:
    SkeletonTelemetry m_telemetry{};
    float             m_time = 0.0f;
};

} // namespace Cogent::Animation
