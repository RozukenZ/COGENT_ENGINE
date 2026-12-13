#include "IKSolver.hpp"
#include "SkeletonSystem.hpp"
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::Animation {

namespace {

constexpr float kPi = 3.14159265359f;

inline glm::quat SafeRotationBetween(const glm::vec3& fromRaw, const glm::vec3& toRaw) {
    float lf = glm::length(fromRaw);
    float lt = glm::length(toRaw);
    if (lf < 1e-6f || lt < 1e-6f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3 f = fromRaw / lf;
    glm::vec3 t = toRaw / lt;
    float d = std::clamp(glm::dot(f, t), -1.0f, 1.0f);
    if (d > 0.99999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.99999f) {
        glm::vec3 ortho = (std::abs(f.x) < 0.85f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 axis = glm::normalize(glm::cross(f, ortho));
        return glm::angleAxis(kPi, axis);
    }
    glm::vec3 axis = glm::cross(f, t);
    float al = glm::length(axis);
    if (al < 1e-6f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    return glm::normalize(glm::angleAxis(std::acos(d), axis / al));
}

inline glm::vec3 AnyPerpendicular(const glm::vec3& v) {
    glm::vec3 ref = (std::abs(v.z) < 0.9f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 p = glm::cross(v, ref);
    float l = glm::length(p);
    return (l > 1e-6f) ? (p / l) : glm::vec3(0.0f, 1.0f, 0.0f);
}

// Clamp vector dir to lie within a cone of half-angle maxAngleRad around refDir
inline glm::vec3 ClampDirectionToCone(const glm::vec3& dir, const glm::vec3& refDir, float maxAngleRad) {
    float ld = glm::length(dir);
    float lr = glm::length(refDir);
    if (ld < 1e-6f || lr < 1e-6f) return refDir;
    glm::vec3 d = dir / ld;
    glm::vec3 r = refDir / lr;
    float cosA = std::clamp(glm::dot(d, r), -1.0f, 1.0f);
    float ang = std::acos(cosA);
    if (ang <= maxAngleRad) return d;
    glm::vec3 perp = d - r * cosA;
    float pl = glm::length(perp);
    glm::vec3 ortho = (pl > 1e-6f) ? (perp / pl) : AnyPerpendicular(r);
    return glm::normalize(r * std::cos(maxAngleRad) + ortho * std::sin(maxAngleRad));
}

// Rigidly apply a model-local delta transform (pivot at bone origin) to a bone AND all of its descendants!
void ApplyDeltaTransformToSubtree(
    SkeletonRootComponent& skel,
    int                    rootBoneIdx,
    const glm::mat4&       deltaModelSpace
) {
    const int n = static_cast<int>(skel.bones.size());
    if (rootBoneIdx < 0 || rootBoneIdx >= n) return;
    for (int bi = 0; bi < n; ++bi) {
        if (bi == rootBoneIdx || SkeletonSystem::IsBoneDescendant(skel, bi, rootBoneIdx)) {
            skel.bones[static_cast<size_t>(bi)].currentLocalMatrix =
                deltaModelSpace * skel.bones[static_cast<size_t>(bi)].currentLocalMatrix;
        }
    }
}

glm::mat4 RotationAroundPivot(const glm::vec3& pivot, const glm::quat& rot) {
    return glm::translate(glm::mat4(1.0f), pivot)
         * glm::mat4_cast(rot)
         * glm::translate(glm::mat4(1.0f), -pivot);
}

} // anonymous namespace

// ============================================================================
// 1. TWO-BONE ANALYTICAL IK (LAW OF COSINES + POLE VECTOR)
// ============================================================================
TwoBoneIKResult IKSolver::SolveTwoBoneIK(
    const glm::vec3& rootPos,
    const glm::vec3& midPos,
    const glm::vec3& tipPos,
    const glm::vec3& targetPos,
    const glm::vec3& poleHintPos,
    float            weight
) {
    TwoBoneIKResult res{};
    res.newMidPos = midPos;
    res.newTipPos = tipPos;

    const float w = std::clamp(weight, 0.0f, 1.0f);
    const glm::vec3 origUpper = midPos - rootPos;
    const glm::vec3 origLower = tipPos - midPos;
    const float a = glm::length(origUpper);
    const float b = glm::length(origLower);
    if (a < 1e-5f || b < 1e-5f) return res;

    // Blend target smoothly by weight
    const glm::vec3 effTarget = glm::mix(tipPos, targetPos, w);
    const glm::vec3 toTarget = effTarget - rootPos;
    const float rawDist = glm::length(toTarget);

    constexpr float kEps = 1e-4f;
    const float minReach = std::abs(a - b) + kEps;
    const float maxReach = (a + b) - kEps;
    const float c = std::clamp(rawDist, minReach, maxReach);

    const glm::vec3 dirT = (rawDist > 1e-6f)
        ? (toTarget / rawDist)
        : glm::normalize(origUpper);

    // Construct orthonormal bend-plane axis from Pole Hint (fallback to current knee/elbow bend normal)
    glm::vec3 poleVec = poleHintPos - rootPos;
    glm::vec3 bendNormal = poleVec - dirT * glm::dot(poleVec, dirT);
    if (glm::length(bendNormal) < 1e-5f) {
        glm::vec3 origBend = origUpper - dirT * glm::dot(origUpper, dirT);
        bendNormal = (glm::length(origBend) > 1e-5f) ? origBend : AnyPerpendicular(dirT);
    }
    bendNormal = glm::normalize(bendNormal);

    // Law of Cosines: cos(alpha) = (a^2 + c^2 - b^2) / (2ac)
    const float cosAlpha = std::clamp((a * a + c * c - b * b) / (2.0f * a * c), -1.0f, 1.0f);
    const float sinAlpha = std::sqrt(std::max(0.0f, 1.0f - cosAlpha * cosAlpha));

    const glm::vec3 solvedUpperDir = glm::normalize(dirT * cosAlpha + bendNormal * sinAlpha);
    res.newMidPos = rootPos + solvedUpperDir * a;

    // Place tip at exact distance b from newMidPos toward target along target ray
    const glm::vec3 finalTipGoal = rootPos + dirT * c;
    glm::vec3 solvedLowerDir = finalTipGoal - res.newMidPos;
    float lowerLen = glm::length(solvedLowerDir);
    if (lowerLen > 1e-6f) {
        solvedLowerDir /= lowerLen;
    } else {
        solvedLowerDir = dirT;
    }
    res.newTipPos = res.newMidPos + solvedLowerDir * b;

    // Compute exact delta rotations for root and mid bones
    res.rootDeltaRot = SafeRotationBetween(origUpper, res.newMidPos - rootPos);
    const glm::vec3 rotatedLower = res.rootDeltaRot * origLower;
    res.midDeltaRot  = SafeRotationBetween(rotatedLower, res.newTipPos - res.newMidPos);

    const float lenA = glm::length(res.newMidPos - rootPos);
    const float lenB = glm::length(res.newTipPos - res.newMidPos);
    res.maxLengthError = std::max(std::abs(lenA - a), std::abs(lenB - b));
    res.targetError    = glm::length(res.newTipPos - effTarget);
    res.solved         = std::isfinite(res.newMidPos.x) && std::isfinite(res.newTipPos.x);
    return res;
}

// ============================================================================
// 2. FABRIK SOLVER (ARISTIDOU & LASENBY 2011) WITH OPTIONAL CONE CONSTRAINTS
// ============================================================================
FABRIKResult IKSolver::SolveFABRIK(
    const std::vector<glm::vec3>& initialPositions,
    const glm::vec3&              targetPos,
    int                           maxIterations,
    float                         tolerance,
    float                         coneLimitDeg
) {
    FABRIKResult res{};
    res.positions = initialPositions;
    const size_t n = initialPositions.size();
    if (n < 2) return res;

    // Record exact segment lengths d_i = ||p_{i+1} - p_i||
    std::vector<float> lengths(n - 1, 0.0f);
    float totalLength = 0.0f;
    for (size_t i = 0; i + 1 < n; ++i) {
        lengths[i] = glm::length(initialPositions[i + 1] - initialPositions[i]);
        totalLength += lengths[i];
    }
    if (totalLength < 1e-6f) return res;

    const glm::vec3 origin = initialPositions[0];
    const float rootToTarget = glm::length(targetPos - origin);
    const float coneRad = (coneLimitDeg > 0.5f && coneLimitDeg < 179.0f) ? glm::radians(coneLimitDeg) : 0.0f;

    // Case A: Target beyond full reach -> straight line stretch preserving exact lengths
    if (rootToTarget >= totalLength - 1e-5f) {
        glm::vec3 dir = (rootToTarget > 1e-6f) ? ((targetPos - origin) / rootToTarget) : glm::vec3(0.0f, 0.0f, 1.0f);
        res.positions[0] = origin;
        for (size_t i = 0; i + 1 < n; ++i) {
            res.positions[i + 1] = res.positions[i] + dir * lengths[i];
        }
        res.iterations = 1;
    } else {
        // Case B: Reachable -> Iterative Backward + Forward Reaching
        const int iters = std::max(1, maxIterations);
        for (int iter = 0; iter < iters; ++iter) {
            res.iterations = iter + 1;
            if (glm::length(res.positions.back() - targetPos) <= tolerance) break;

            // Backward Pass: pin end-effector to target, pull joints back toward root
            res.positions.back() = targetPos;
            for (int i = static_cast<int>(n) - 2; i >= 0; --i) {
                glm::vec3 diff = res.positions[static_cast<size_t>(i)] - res.positions[static_cast<size_t>(i + 1)];
                float d = glm::length(diff);
                glm::vec3 dir = (d > 1e-6f) ? (diff / d) : glm::vec3(0.0f, 0.0f, -1.0f);
                res.positions[static_cast<size_t>(i)] =
                    res.positions[static_cast<size_t>(i + 1)] + dir * lengths[static_cast<size_t>(i)];
            }

            // Forward Pass: re-pin root to origin, push joints forward (+ optional cone angle constraint)
            res.positions[0] = origin;
            for (size_t i = 0; i + 1 < n; ++i) {
                glm::vec3 diff = res.positions[i + 1] - res.positions[i];
                float d = glm::length(diff);
                glm::vec3 dir = (d > 1e-6f) ? (diff / d) : glm::vec3(0.0f, 0.0f, 1.0f);
                if (coneRad > 0.0f && i > 0) {
                    glm::vec3 parentDir = res.positions[i] - res.positions[i - 1];
                    dir = ClampDirectionToCone(dir, parentDir, coneRad);
                }
                res.positions[i + 1] = res.positions[i] + dir * lengths[i];
            }
        }
    }

    // Measure exact segment length conservation & end-effector accuracy
    float maxLenErr = 0.0f;
    bool allFinite = true;
    for (size_t i = 0; i < n; ++i) {
        if (!std::isfinite(res.positions[i].x) || !std::isfinite(res.positions[i].y) || !std::isfinite(res.positions[i].z)) {
            allFinite = false;
        }
        if (i + 1 < n) {
            float curL = glm::length(res.positions[i + 1] - res.positions[i]);
            maxLenErr = std::max(maxLenErr, std::abs(curL - lengths[i]));
        }
    }
    res.maxLengthError = maxLenErr;
    res.targetError    = glm::length(res.positions.back() - targetPos);
    res.solved         = allFinite;
    return res;
}

// ============================================================================
// 3. SKELETON APPLICATION HELPERS
// ============================================================================
std::vector<int> IKSolver::BuildBoneChain(
    const SkeletonRootComponent& skel,
    int                          rootBoneIdx,
    int                          tipBoneIdx
) {
    const int n = static_cast<int>(skel.bones.size());
    if (rootBoneIdx < 0 || rootBoneIdx >= n || tipBoneIdx < 0 || tipBoneIdx >= n) return {};
    std::vector<int> rev;
    int cur = tipBoneIdx;
    int guard = 0;
    while (cur >= 0 && cur < n && guard <= n) {
        rev.push_back(cur);
        if (cur == rootBoneIdx) {
            std::reverse(rev.begin(), rev.end());
            return rev;
        }
        cur = skel.bones[static_cast<size_t>(cur)].parentBoneIndex;
        ++guard;
    }
    return {};
}

void IKSolver::RefreshSkinPalette(GameObject& actor) {
    auto& skel = actor.skeleton;
    const size_t nBones = skel.bones.size();
    if (nBones == 0) return;
    const size_t nSkin = std::min<size_t>(nBones, MAX_SKIN_BONES_PER_ACTOR);
    if (skel.skinMatrices.size() != nSkin) {
        skel.skinMatrices.assign(nSkin, glm::mat4(1.0f));
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        b.worldPos = glm::vec3(actor.model * glm::vec4(glm::vec3(b.currentLocalMatrix[3]), 1.0f));
        if (bi < nSkin) {
            glm::mat4 skinM = b.currentLocalMatrix * b.inverseBindMatrix;
            bool ok = true;
            for (int c = 0; c < 4 && ok; ++c) {
                for (int r = 0; r < 4; ++r) {
                    if (!std::isfinite(skinM[c][r])) { ok = false; break; }
                }
            }
            skel.skinMatrices[bi] = ok ? skinM : glm::mat4(1.0f);
        }
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        if (b.parentBoneIndex >= 0 && b.parentBoneIndex < static_cast<int>(nBones)) {
            glm::vec3 d = b.worldPos - skel.bones[static_cast<size_t>(b.parentBoneIndex)].worldPos;
            float dl = glm::length(d);
            b.worldDir = (dl > 1e-4f) ? (d / dl) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
    }
    skel.hasActivePoseOverride = true;
}

bool IKSolver::ApplyTwoBoneIKToSkeleton(
    GameObject&      actor,
    int              rootBoneIdx,
    int              midBoneIdx,
    int              tipBoneIdx,
    const glm::vec3& targetWorld,
    const glm::vec3& poleWorld,
    float            weight
) {
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || rootBoneIdx < 0 || midBoneIdx < 0 || tipBoneIdx < 0 ||
        rootBoneIdx >= n || midBoneIdx >= n || tipBoneIdx >= n) {
        return false;
    }
    if (weight <= 0.001f) return false;

    const glm::mat4 invModel = glm::inverse(actor.model);
    const glm::vec3 targetLocal = glm::vec3(invModel * glm::vec4(targetWorld, 1.0f));
    const glm::vec3 poleLocal   = glm::vec3(invModel * glm::vec4(poleWorld, 1.0f));

    const glm::vec3 p0 = glm::vec3(skel.bones[static_cast<size_t>(rootBoneIdx)].currentLocalMatrix[3]);
    const glm::vec3 p1 = glm::vec3(skel.bones[static_cast<size_t>(midBoneIdx)].currentLocalMatrix[3]);
    const glm::vec3 p2 = glm::vec3(skel.bones[static_cast<size_t>(tipBoneIdx)].currentLocalMatrix[3]);

    TwoBoneIKResult sol = SolveTwoBoneIK(p0, p1, p2, targetLocal, poleLocal, weight);
    if (!sol.solved) return false;

    // Step 1: Rotate root bone (and entire limb subtree) around p0
    ApplyDeltaTransformToSubtree(skel, rootBoneIdx, RotationAroundPivot(p0, sol.rootDeltaRot));
    // Step 2: Rotate mid bone (and forearm/shin + hand/foot subtree) around its updated position
    const glm::vec3 p1After = glm::vec3(skel.bones[static_cast<size_t>(midBoneIdx)].currentLocalMatrix[3]);
    ApplyDeltaTransformToSubtree(skel, midBoneIdx, RotationAroundPivot(p1After, sol.midDeltaRot));

    RefreshSkinPalette(actor);
    return true;
}

bool IKSolver::ApplyFABRIKToSkeleton(
    GameObject&             actor,
    const std::vector<int>& chainBoneIndices,
    const glm::vec3&        targetWorld,
    float                   weight,
    float                   coneLimitDeg
) {
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || chainBoneIndices.size() < 2 || weight <= 0.001f) return false;

    std::vector<glm::vec3> initPos;
    initPos.reserve(chainBoneIndices.size());
    for (int bi : chainBoneIndices) {
        if (bi < 0 || bi >= n) return false;
        initPos.push_back(glm::vec3(skel.bones[static_cast<size_t>(bi)].currentLocalMatrix[3]));
    }

    const glm::mat4 invModel = glm::inverse(actor.model);
    const glm::vec3 targetLocal = glm::vec3(invModel * glm::vec4(targetWorld, 1.0f));
    const glm::vec3 blendedTarget = glm::mix(initPos.back(), targetLocal, std::clamp(weight, 0.0f, 1.0f));

    FABRIKResult sol = SolveFABRIK(initPos, blendedTarget, 12, 1e-4f, coneLimitDeg);
    if (!sol.solved) return false;

    for (size_t k = 0; k + 1 < chainBoneIndices.size(); ++k) {
        int bIdx = chainBoneIndices[k];
        int nextIdx = chainBoneIndices[k + 1];
        glm::vec3 curPivot = glm::vec3(skel.bones[static_cast<size_t>(bIdx)].currentLocalMatrix[3]);
        glm::vec3 curNext  = glm::vec3(skel.bones[static_cast<size_t>(nextIdx)].currentLocalMatrix[3]);
        glm::vec3 oldDir   = curNext - curPivot;
        glm::vec3 newDir   = sol.positions[k + 1] - sol.positions[k];
        glm::quat dq       = SafeRotationBetween(oldDir, newDir);
        ApplyDeltaTransformToSubtree(skel, bIdx, RotationAroundPivot(curPivot, dq));
    }

    RefreshSkinPalette(actor);
    return true;
}

// ============================================================================
// 5. FOOT IK / GROUND PLACEMENT (PELVIS DROP + DUAL-LEG TWO-BONE IK)
// ============================================================================
bool IKSolver::SolveFootIK(
    GameObject&                    actor,
    const std::vector<GameObject>& sceneObjects,
    float                          waterTime,
    float                          maxPelvisDrop,
    float                          footHeightOffset,
    float                          weight
) {
    auto& skel = actor.skeleton;
    if (!skel.enabled || skel.bones.empty() || weight <= 0.001f) return false;
    if (!skel.humanoidAvatar.configured) {
        SkeletonSystem::AutoMapHumanoidAvatar(skel);
    }

    const auto& av = skel.humanoidAvatar;
    const int hips  = av.getBone(HumanoidBoneSlot::Hips);
    const int lUp   = av.getBone(HumanoidBoneSlot::LeftUpperLeg);
    const int lLow  = av.getBone(HumanoidBoneSlot::LeftLowerLeg);
    const int lFoot = av.getBone(HumanoidBoneSlot::LeftFoot);
    const int rUp   = av.getBone(HumanoidBoneSlot::RightUpperLeg);
    const int rLow  = av.getBone(HumanoidBoneSlot::RightLowerLeg);
    const int rFoot = av.getBone(HumanoidBoneSlot::RightFoot);

    if (lUp < 0 || lLow < 0 || lFoot < 0 || rUp < 0 || rLow < 0 || rFoot < 0) return false;

    const float w = std::clamp(weight, 0.0f, 1.0f);
    const glm::vec3 lFootW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(lFoot)].currentLocalMatrix[3]), 1.0f));
    const glm::vec3 rFootW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(rFoot)].currentLocalMatrix[3]), 1.0f));

    float lGroundZ = lFootW.z - footHeightOffset;
    float rGroundZ = rFootW.z - footHeightOffset;
    FootSurfaceKind lSurf = FootSurfaceKind::Stone;
    FootSurfaceKind rSurf = FootSurfaceKind::Stone;
    SkeletonSystem::SampleSurfaceUnderFoot(lFootW, sceneObjects, waterTime, lGroundZ, lSurf);
    SkeletonSystem::SampleSurfaceUnderFoot(rFootW, sceneObjects, waterTime, rGroundZ, rSurf);

    const float lTargetZ = lGroundZ + footHeightOffset;
    const float rTargetZ = rGroundZ + footHeightOffset;
    const float lDeltaZ  = lTargetZ - lFootW.z;
    const float rDeltaZ  = rTargetZ - rFootW.z;

    // Lower pelvis (never lift above original pose) so the lower foot can reach without hyper-extension
    const float pelvisDrop = std::clamp(std::min(lDeltaZ, rDeltaZ), -std::abs(maxPelvisDrop), 0.0f) * w;
    if (hips >= 0 && std::abs(pelvisDrop) > 1e-4f) {
        const glm::mat4 invModel = glm::inverse(actor.model);
        const glm::vec3 localDrop = glm::vec3(invModel * glm::vec4(0.0f, 0.0f, pelvisDrop, 0.0f));
        ApplyDeltaTransformToSubtree(skel, hips, glm::translate(glm::mat4(1.0f), localDrop));
    }

    // Character forward vector in world space (+Y in COGENT Z-up character convention) for knee pole hints
    glm::vec3 charFwd = glm::vec3(actor.model * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    if (glm::length(charFwd) < 1e-4f) charFwd = glm::vec3(0.0f, 1.0f, 0.0f);
    else charFwd = glm::normalize(charFwd);

    const glm::vec3 lKneeW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(lLow)].currentLocalMatrix[3]), 1.0f));
    const glm::vec3 rKneeW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(rLow)].currentLocalMatrix[3]), 1.0f));

    glm::vec3 lGoalW(lFootW.x, lFootW.y, lTargetZ);
    glm::vec3 rGoalW(rFootW.x, rFootW.y, rTargetZ);

    bool okL = ApplyTwoBoneIKToSkeleton(actor, lUp, lLow, lFoot, lGoalW, lKneeW + charFwd * 0.65f, w);
    bool okR = ApplyTwoBoneIKToSkeleton(actor, rUp, rLow, rFoot, rGoalW, rKneeW + charFwd * 0.65f, w);
    return okL || okR;
}

// ============================================================================
// 6. LOOK-AT / AIM IK (ERGONOMIC CLAMPED CHEST + HEAD ROTATION)
// ============================================================================
bool IKSolver::SolveLookAtIK(
    GameObject&      actor,
    const glm::vec3& lookTargetWorld,
    float            maxYawDeg,
    float            maxPitchDeg,
    float            weight,
    float            chestShare
) {
    auto& skel = actor.skeleton;
    if (!skel.enabled || skel.bones.empty() || weight <= 0.001f) return false;
    if (!skel.humanoidAvatar.configured) {
        SkeletonSystem::AutoMapHumanoidAvatar(skel);
    }

    const auto& av = skel.humanoidAvatar;
    const int headIdx  = av.getBone(HumanoidBoneSlot::Head);
    int chestIdx       = av.getBone(HumanoidBoneSlot::UpperChest);
    if (chestIdx < 0) chestIdx = av.getBone(HumanoidBoneSlot::Chest);
    if (chestIdx < 0) chestIdx = av.getBone(HumanoidBoneSlot::Spine);
    if (headIdx < 0) return false;

    const glm::mat4 invModel = glm::inverse(actor.model);
    const glm::vec3 targetLocal = glm::vec3(invModel * glm::vec4(lookTargetWorld, 1.0f));
    const glm::vec3 headPos     = glm::vec3(skel.bones[static_cast<size_t>(headIdx)].currentLocalMatrix[3]);

    glm::vec3 toTarget = targetLocal - headPos;
    float dist = glm::length(toTarget);
    if (dist < 1e-4f) return false;
    toTarget /= dist;

    // COGENT Z-up character forward is +Y, right is +X, up is +Z
    const float rawYaw   = std::atan2(-toTarget.x, toTarget.y); // +yaw turns left around +Z
    const float horizLen = std::sqrt(toTarget.x * toTarget.x + toTarget.y * toTarget.y);
    const float rawPitch = std::atan2(toTarget.z, std::max(horizLen, 1e-4f)); // +pitch looks up around +X

    const float w = std::clamp(weight, 0.0f, 1.0f);
    const float maxYawRad   = glm::radians(std::clamp(maxYawDeg, 1.0f, 120.0f));
    const float maxPitchRad = glm::radians(std::clamp(maxPitchDeg, 1.0f, 80.0f));
    const float clampedYaw   = std::clamp(rawYaw,   -maxYawRad,   maxYawRad)   * w;
    const float clampedPitch = std::clamp(rawPitch, -maxPitchRad, maxPitchRad) * w;

    const float cShare = (chestIdx >= 0 && chestIdx != headIdx) ? std::clamp(chestShare, 0.0f, 0.7f) : 0.0f;
    const float hShare = 1.0f - cShare;

    if (cShare > 1e-4f) {
        glm::vec3 chestPivot = glm::vec3(skel.bones[static_cast<size_t>(chestIdx)].currentLocalMatrix[3]);
        glm::quat chestRot = glm::angleAxis(clampedYaw * cShare, glm::vec3(0.0f, 0.0f, 1.0f))
                           * glm::angleAxis(clampedPitch * cShare, glm::vec3(1.0f, 0.0f, 0.0f));
        ApplyDeltaTransformToSubtree(skel, chestIdx, RotationAroundPivot(chestPivot, chestRot));
    }

    {
        glm::vec3 headPivot = glm::vec3(skel.bones[static_cast<size_t>(headIdx)].currentLocalMatrix[3]);
        glm::quat headRot = glm::angleAxis(clampedYaw * hShare, glm::vec3(0.0f, 0.0f, 1.0f))
                          * glm::angleAxis(clampedPitch * hShare, glm::vec3(1.0f, 0.0f, 0.0f));
        ApplyDeltaTransformToSubtree(skel, headIdx, RotationAroundPivot(headPivot, headRot));
    }

    RefreshSkinPalette(actor);
    return true;
}

} // namespace Cogent::Animation
