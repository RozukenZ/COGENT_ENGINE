#include "IKSolver.hpp"
#include "SkeletonSystem.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstring>
#include <functional>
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

glm::quat ExtractMatrixQuat(const glm::mat4& m) {
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
    if (l0 < 1e-6f || l1 < 1e-6f || l2 < 1e-6f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::mat3 r(c0 / l0, c1 / l1, c2 / l2);
    if (glm::determinant(r) < 0.0f) r[0] = -r[0];
    return glm::normalize(glm::quat_cast(r));
}

float QuatAngleDeg(const glm::quat& qIn) {
    glm::quat q = glm::normalize(qIn);
    float w = std::clamp(std::abs(q.w), 0.0f, 1.0f);
    return glm::degrees(2.0f * std::acos(w));
}

// Compute bone's longitudinal axis uL (in bone bind-local space) and anatomical flexion hinge axis hL (for Elbow/Knee)
struct BoneAnatAxes {
    glm::vec3 uL{ 0.0f, 0.0f, 1.0f };    // Bone longitudinal axis in bone bind-local space
    glm::vec3 hL{ 1.0f, 0.0f, 0.0f };    // Anatomical flexion hinge axis in bone bind-local space
    glm::vec3 fL{ 0.0f, 1.0f, 0.0f };    // Anatomical positive flexion direction (hL x uL) in bone bind-local space
    bool      isElbowOrKnee = false;
};

BoneAnatAxes ComputeBoneAnatAxes(const SkeletonRootComponent& skel, int boneIdx, bool& outIsKnee) {
    BoneAnatAxes ax{};
    outIsKnee = false;
    const int n = static_cast<int>(skel.bones.size());
    if (boneIdx < 0 || boneIdx >= n) return ax;

    const auto& b = skel.bones[static_cast<size_t>(boneIdx)];
    const glm::vec3 bPosM = glm::vec3(b.bindWorldMatrix[3]);

    // Find primary structural child to define exact bone longitudinal vector in model bind space
    glm::vec3 uM(0.0f, 0.0f, -1.0f);
    bool foundChild = false;
    int bestChild = -1;
    float bestChildLen = 0.0f;
    for (int ci = 0; ci < n; ++ci) {
        if (skel.bones[static_cast<size_t>(ci)].parentBoneIndex != boneIdx) continue;
        float d = glm::length(glm::vec3(skel.bones[static_cast<size_t>(ci)].bindWorldMatrix[3]) - bPosM);
        if (d > 0.01f && d > bestChildLen) {
            bestChildLen = d;
            bestChild = ci;
        }
    }
    if (bestChild >= 0) {
        uM = glm::normalize(glm::vec3(skel.bones[static_cast<size_t>(bestChild)].bindWorldMatrix[3]) - bPosM);
        foundChild = true;
    } else if (b.parentBoneIndex >= 0 && b.parentBoneIndex < n) {
        glm::vec3 d = bPosM - glm::vec3(skel.bones[static_cast<size_t>(b.parentBoneIndex)].bindWorldMatrix[3]);
        if (glm::length(d) > 1e-4f) uM = glm::normalize(d);
    }
    (void)foundChild;

    // Character anatomical forward in model bind space (+Y in COGENT Z-up; verify from right->left shoulder cross up)
    glm::vec3 fwdM(0.0f, 1.0f, 0.0f);
    {
        const int lArm = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftUpperArm);
        const int rArm = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightUpperArm);
        if (lArm >= 0 && rArm >= 0 && lArm < n && rArm < n) {
            glm::vec3 lr = glm::vec3(skel.bones[static_cast<size_t>(rArm)].bindWorldMatrix[3])
                         - glm::vec3(skel.bones[static_cast<size_t>(lArm)].bindWorldMatrix[3]);
            lr.z = 0.0f;
            if (glm::length(lr) > 1e-4f) {
                glm::vec3 f = glm::cross(glm::vec3(0.0f, 0.0f, 1.0f), glm::normalize(lr));
                if (glm::length(f) > 1e-4f) fwdM = glm::normalize(f);
            }
        }
    }

    // Identify whether this bone is Elbow (flexes forward toward +fwdM) or Knee (flexes backward toward -fwdM)
    const auto& av = skel.humanoidAvatar;
    bool isElbow = (boneIdx == av.getBone(HumanoidBoneSlot::LeftLowerArm) ||
                    boneIdx == av.getBone(HumanoidBoneSlot::RightLowerArm));
    bool isKnee  = (boneIdx == av.getBone(HumanoidBoneSlot::LeftLowerLeg) ||
                    boneIdx == av.getBone(HumanoidBoneSlot::RightLowerLeg));
    if (!isElbow && !isKnee) {
        std::string lo = b.name;
        for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        if (lo.find("elbow") != std::string::npos || lo.find("forearm") != std::string::npos || lo.find("lowerarm") != std::string::npos) isElbow = true;
        else if (lo.find("knee") != std::string::npos || lo.find("calf") != std::string::npos || lo.find("shin") != std::string::npos || lo.find("lowerleg") != std::string::npos) isKnee = true;
    }
    outIsKnee = isKnee;
    ax.isElbowOrKnee = isElbow || isKnee;

    glm::vec3 flexGoalM = isKnee ? -fwdM : fwdM;
    glm::vec3 flexProjM = flexGoalM - uM * glm::dot(flexGoalM, uM);
    if (glm::length(flexProjM) < 1e-4f) flexProjM = AnyPerpendicular(uM);
    else flexProjM = glm::normalize(flexProjM);
    glm::vec3 hingeM = glm::normalize(glm::cross(uM, flexProjM));
    glm::vec3 flexM  = glm::normalize(glm::cross(hingeM, uM)); // Exactly aligns with +flexProjM!

    // Transform model-space orthonormal axes into bone bind-local space via invBindRotation
    const glm::quat invBindQ = glm::inverse(ExtractMatrixQuat(b.bindWorldMatrix));
    ax.uL = glm::normalize(invBindQ * uM);
    ax.hL = glm::normalize(invBindQ * hingeM);
    ax.fL = glm::normalize(invBindQ * flexM);
    return ax;
}

float Smoothstep01(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / std::max(1e-5f, e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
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

// ============================================================================
// [FIX-111] UNIVERSAL AUTO-IK FOR EVERY EXISTING BONE (ANY RIG!) + PINNING + MIRROR
// ============================================================================
std::vector<int> IKSolver::BuildAutoIKChain(
    const SkeletonRootComponent& skel,
    int                          tipBoneIdx,
    int                          maxChainLength,
    bool                         stopAtRootOrPelvis
) {
    std::vector<int> rev;
    const int n = static_cast<int>(skel.bones.size());
    if (tipBoneIdx < 0 || tipBoneIdx >= n) return rev;

    const int limit = std::clamp(maxChainLength, 2, 12);
    int cur = tipBoneIdx;
    int guard = 0;
    while (cur >= 0 && cur < n && static_cast<int>(rev.size()) < limit && guard++ < n) {
        rev.push_back(cur);
        const auto& b = skel.bones[static_cast<size_t>(cur)];
        if (stopAtRootOrPelvis && rev.size() >= 2) {
            std::string lo = b.name;
            for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const bool isPelvis = (b.parentBoneIndex < 0) ||
                                  (b.role == BodyPartRole::Pelvis) ||
                                  (lo == "hips" || lo == "pelvis" || lo == "root_m" || lo == "root");
            if (isPelvis) break;
        }
        cur = b.parentBoneIndex;
    }

    std::reverse(rev.begin(), rev.end());
    return rev;
}

glm::vec3 IKSolver::ComputeAutoPoleHintWorld(
    const GameObject&       actor,
    const std::vector<int>& chain
) {
    const auto& skel = actor.skeleton;
    if (chain.size() < 3) return glm::vec3(0.0f, 1.0f, 0.0f);
    const glm::vec3 rW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(chain.front())].currentLocalMatrix[3]), 1.0f));
    const glm::vec3 mW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(chain[1])].currentLocalMatrix[3]), 1.0f));
    const glm::vec3 tW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(chain.back())].currentLocalMatrix[3]), 1.0f));

    glm::vec3 charFwd = glm::vec3(actor.model * glm::vec4(0.0f, 1.0f, 0.0f, 0.0f));
    if (glm::length(charFwd) < 1e-4f) charFwd = glm::vec3(0.0f, 1.0f, 0.0f);
    else charFwd = glm::normalize(charFwd);

    const int midIdx = chain[1];
    const auto& av = skel.humanoidAvatar;
    std::string midLo = skel.bones[static_cast<size_t>(midIdx)].name;
    for (char& ch : midLo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const bool isLeg = (midIdx == av.getBone(HumanoidBoneSlot::LeftLowerLeg) ||
                        midIdx == av.getBone(HumanoidBoneSlot::RightLowerLeg) ||
                        midLo.find("knee") != std::string::npos || midLo.find("leg") != std::string::npos ||
                        midLo.find("calf") != std::string::npos || midLo.find("shin") != std::string::npos);
    const bool isArm = (midIdx == av.getBone(HumanoidBoneSlot::LeftLowerArm) ||
                        midIdx == av.getBone(HumanoidBoneSlot::RightLowerArm) ||
                        midLo.find("elbow") != std::string::npos || midLo.find("forearm") != std::string::npos ||
                        midLo.find("lowerarm") != std::string::npos);

    // [FIX-116] Anatomical pole-direction guard: knees ALWAYS bend forward (+charFwd, never backward like an ostrich!)
    // and elbows prefer natural backward pole (-charFwd) when straight/ambiguous!
    const glm::vec3 rt = tW - rW;
    const float rtLen = glm::length(rt);
    if (rtLen > 1e-4f) {
        const glm::vec3 dir = rt / rtLen;
        const glm::vec3 proj = rW + dir * glm::dot(mW - rW, dir);
        const glm::vec3 bend = mW - proj;
        if (glm::length(bend) > 0.025f) {
            const glm::vec3 bendN = glm::normalize(bend);
            if (isLeg) {
                if (glm::dot(bendN, charFwd) > 0.20f) return mW + bendN * 0.65f;
                return mW + charFwd * 0.65f;
            }
            if (isArm) {
                if (glm::dot(bendN, -charFwd) > -0.15f) return mW + bendN * 0.65f;
                return mW - charFwd * 0.65f;
            }
            return mW + bendN * 0.65f;
        }
    }

    return mW + charFwd * (isLeg ? 0.65f : -0.65f);
}

AutoIKResult IKSolver::SolveAutoIKForBone(
    GameObject&                          actor,
    int                                  tipBoneIdx,
    const glm::vec3&                     targetWorld,
    int                                  chainLength,
    float                                weight,
    float                                coneLimitDeg,
    const glm::vec3*                     customPoleWorld,
    const std::vector<PinnedBoneTarget>* pinnedBones,
    bool                                 enableAnatomicalLimits,
    bool                                 enableReachCascade
) {
    if (enableReachCascade) {
        return SolveFullBodyReachCascade(
            actor, tipBoneIdx, targetWorld, chainLength, weight, coneLimitDeg,
            customPoleWorld, pinnedBones, enableAnatomicalLimits);
    }

    AutoIKResult res{};
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || tipBoneIdx < 0 || tipBoneIdx >= n || weight <= 0.001f) return res;

    const auto& tipBone = skel.bones[static_cast<size_t>(tipBoneIdx)];
    std::string tipLo = tipBone.name;
    for (char& ch : tipLo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const bool isRootTranslate = (tipBone.parentBoneIndex < 0) ||
                                 (tipLo == "hips" || tipLo == "pelvis" || tipLo == "root_m");

    if (isRootTranslate) {
        const glm::mat4 invModel = glm::inverse(actor.model);
        const glm::vec3 curLocal = glm::vec3(tipBone.currentLocalMatrix[3]);
        const glm::vec3 dstLocal = glm::vec3(invModel * glm::vec4(targetWorld, 1.0f));
        const glm::vec3 delta    = (dstLocal - curLocal) * std::clamp(weight, 0.0f, 1.0f);
        ApplyDeltaTransformToSubtree(skel, tipBoneIdx, glm::translate(glm::mat4(1.0f), delta));
        res.chainBones = { tipBoneIdx };
        res.solved = true;
    } else {
        const bool stopAtPelvis = (chainLength <= 4);
        res.chainBones = BuildAutoIKChain(skel, tipBoneIdx, chainLength, stopAtPelvis);
        if (res.chainBones.size() < 2) return res;

        std::vector<float> origLens;
        for (size_t i = 0; i + 1 < res.chainBones.size(); ++i) {
            const glm::vec3 a = glm::vec3(skel.bones[static_cast<size_t>(res.chainBones[i])].currentLocalMatrix[3]);
            const glm::vec3 b = glm::vec3(skel.bones[static_cast<size_t>(res.chainBones[i + 1])].currentLocalMatrix[3]);
            origLens.push_back(glm::length(b - a));
        }

        if (res.chainBones.size() == 3) {
            const glm::vec3 pole = customPoleWorld ? *customPoleWorld : ComputeAutoPoleHintWorld(actor, res.chainBones);
            res.solved = ApplyTwoBoneIKToSkeleton(
                actor, res.chainBones[0], res.chainBones[1], res.chainBones[2],
                targetWorld, pole, weight);
        } else {
            res.solved = ApplyFABRIKToSkeleton(actor, res.chainBones, targetWorld, weight, coneLimitDeg);
        }

        if (res.solved && enableAnatomicalLimits) {
            for (int bi : res.chainBones) ClampBoneAnatomicalROM(actor, bi);
        }

        for (size_t i = 0; i + 1 < res.chainBones.size(); ++i) {
            const glm::vec3 a = glm::vec3(skel.bones[static_cast<size_t>(res.chainBones[i])].currentLocalMatrix[3]);
            const glm::vec3 b = glm::vec3(skel.bones[static_cast<size_t>(res.chainBones[i + 1])].currentLocalMatrix[3]);
            res.maxLengthError = std::max(res.maxLengthError, std::abs(glm::length(b - a) - origLens[i]));
        }
    }

    if (res.solved && pinnedBones && !pinnedBones->empty()) {
        for (const auto& pin : *pinnedBones) {
            if (pin.boneIndex < 0 || pin.boneIndex >= n || pin.boneIndex == tipBoneIdx) continue;
            auto pChain = BuildAutoIKChain(skel, pin.boneIndex, std::clamp(pin.chainLength, 2, 6), true);
            if (pChain.size() == 3) {
                glm::vec3 pole = ComputeAutoPoleHintWorld(actor, pChain);
                if (ApplyTwoBoneIKToSkeleton(actor, pChain[0], pChain[1], pChain[2], pin.worldPos, pole, 1.0f)) {
                    if (enableAnatomicalLimits) {
                        for (int pbi : pChain) ClampBoneAnatomicalROM(actor, pbi);
                    }
                    ++res.pinsMaintained;
                }
            } else if (pChain.size() >= 2) {
                if (ApplyFABRIKToSkeleton(actor, pChain, pin.worldPos, 1.0f, coneLimitDeg)) {
                    if (enableAnatomicalLimits) {
                        for (int pbi : pChain) ClampBoneAnatomicalROM(actor, pbi);
                    }
                    ++res.pinsMaintained;
                }
            }
        }
    }

    if (res.solved) {
        for (auto& b : skel.bones) b.basePoseLocalMatrix = b.currentLocalMatrix;
        skel.hasActivePoseOverride = true;
        RefreshSkinPalette(actor);
        const glm::vec3 finalTipW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(tipBoneIdx)].currentLocalMatrix[3]), 1.0f));
        res.targetError = glm::length(finalTipW - targetWorld);
    }
    return res;
}

// ============================================================================
// [FIX-116] BAERLOCHER & BOULIC SWING-TWIST DECOMPOSITION & ANATOMICAL JOINT ROM
// ============================================================================
SwingTwistResult IKSolver::DecomposeSwingTwist(
    const glm::quat& qIn,
    const glm::vec3& twistAxisUnit
) {
    SwingTwistResult res{};
    glm::quat q = glm::normalize(qIn);
    if (q.w < 0.0f) q = -q; // Canonical hemisphere

    const float axLen = glm::length(twistAxisUnit);
    const glm::vec3 u = (axLen > 1e-6f) ? (twistAxisUnit / axLen) : glm::vec3(0.0f, 0.0f, 1.0f);

    const glm::vec3 v(q.x, q.y, q.z);
    const float proj = glm::dot(v, u);
    const glm::vec3 p = u * proj;

    const float tNormSq = q.w * q.w + glm::dot(p, p);
    if (tNormSq < 1e-10f) {
        // Pure 180-deg swing perpendicular to twist axis
        res.twist    = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        res.swing    = q;
        res.twistDeg = 0.0f;
        res.swingDeg = QuatAngleDeg(q);
        return res;
    }

    const float invNorm = 1.0f / std::sqrt(tNormSq);
    res.twist = glm::quat(q.w * invNorm, p.x * invNorm, p.y * invNorm, p.z * invNorm);
    if (res.twist.w < 0.0f) res.twist = -res.twist;
    res.swing = glm::normalize(q * glm::conjugate(res.twist));
    if (res.swing.w < 0.0f) res.swing = -res.swing;

    const float halfTwistRad = std::atan2(glm::dot(glm::vec3(res.twist.x, res.twist.y, res.twist.z), u), res.twist.w);
    res.twistDeg = glm::degrees(2.0f * halfTwistRad);
    res.swingDeg = QuatAngleDeg(res.swing);
    return res;
}

AnatomicalJointROM IKSolver::GetBoneAnatomicalROM(
    const SkeletonRootComponent& skel,
    int                          boneIdx
) {
    AnatomicalJointROM rom{};
    const int n = static_cast<int>(skel.bones.size());
    if (boneIdx < 0 || boneIdx >= n) return rom;

    const auto& av = skel.humanoidAvatar;
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftLowerArm) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightLowerArm)) {
        rom.isHinge = true; rom.maxFlexDeg = 145.0f; rom.maxLateralDeg = 5.0f; rom.maxSwingDeg = 145.0f; rom.maxTwistDeg = 8.0f;
        return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftLowerLeg) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightLowerLeg)) {
        rom.isHinge = true; rom.maxFlexDeg = 145.0f; rom.maxLateralDeg = 5.0f; rom.maxSwingDeg = 145.0f; rom.maxTwistDeg = 8.0f;
        return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftHand) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightHand)) {
        rom.maxSwingDeg = 65.0f; rom.maxTwistDeg = 45.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftFoot) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightFoot)) {
        rom.maxSwingDeg = 50.0f; rom.maxTwistDeg = 25.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftShoulder) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightShoulder)) {
        rom.maxSwingDeg = 28.0f; rom.maxTwistDeg = 18.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftUpperArm) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightUpperArm)) {
        rom.maxSwingDeg = 135.0f; rom.maxTwistDeg = 75.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::LeftUpperLeg) ||
        boneIdx == av.getBone(HumanoidBoneSlot::RightUpperLeg)) {
        rom.maxSwingDeg = 120.0f; rom.maxTwistDeg = 45.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::Spine) ||
        boneIdx == av.getBone(HumanoidBoneSlot::Chest) ||
        boneIdx == av.getBone(HumanoidBoneSlot::UpperChest)) {
        rom.maxSwingDeg = 38.0f; rom.maxTwistDeg = 32.0f; return rom;
    }
    if (boneIdx == av.getBone(HumanoidBoneSlot::Neck) ||
        boneIdx == av.getBone(HumanoidBoneSlot::Head)) {
        rom.maxSwingDeg = 55.0f; rom.maxTwistDeg = 65.0f; return rom;
    }

    // Fallback keyword match for unmapped rigs
    std::string lo = skel.bones[static_cast<size_t>(boneIdx)].name;
    for (char& ch : lo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    if (lo.find("elbow") != std::string::npos || lo.find("forearm") != std::string::npos ||
        lo.find("knee")  != std::string::npos || lo.find("calf")    != std::string::npos ||
        lo.find("shin")  != std::string::npos) {
        rom.isHinge = true; rom.maxFlexDeg = 145.0f; rom.maxLateralDeg = 5.0f; rom.maxSwingDeg = 145.0f; rom.maxTwistDeg = 8.0f;
        return rom;
    }
    if (lo.find("wrist") != std::string::npos || lo.find("hand") != std::string::npos) {
        rom.maxSwingDeg = 65.0f; rom.maxTwistDeg = 45.0f; return rom;
    }
    return rom;
}

void IKSolver::MeasureBoneJointAngles(
    const SkeletonRootComponent& skel,
    int                          boneIdx,
    float&                       outSwingDeg,
    float&                       outAbsTwistDeg,
    float&                       outHyperExtDeg
) {
    outSwingDeg    = 0.0f;
    outAbsTwistDeg = 0.0f;
    outHyperExtDeg = 0.0f;
    const int n = static_cast<int>(skel.bones.size());
    if (boneIdx < 0 || boneIdx >= n) return;
    const int p = skel.bones[static_cast<size_t>(boneIdx)].parentBoneIndex;
    if (p < 0 || p >= n) return;

    const glm::quat qBindRel = glm::normalize(glm::inverse(ExtractMatrixQuat(skel.bones[static_cast<size_t>(p)].bindWorldMatrix))
                                            * ExtractMatrixQuat(skel.bones[static_cast<size_t>(boneIdx)].bindWorldMatrix));
    const glm::quat qCurRel  = glm::normalize(glm::inverse(ExtractMatrixQuat(skel.bones[static_cast<size_t>(p)].currentLocalMatrix))
                                            * ExtractMatrixQuat(skel.bones[static_cast<size_t>(boneIdx)].currentLocalMatrix));
    glm::quat qDelta = glm::normalize(glm::inverse(qBindRel) * qCurRel);
    if (qDelta.w < 0.0f) qDelta = -qDelta;

    bool isKnee = false;
    const BoneAnatAxes ax = ComputeBoneAnatAxes(skel, boneIdx, isKnee);
    const SwingTwistResult st = DecomposeSwingTwist(qDelta, ax.uL);
    outSwingDeg    = st.swingDeg;
    outAbsTwistDeg = std::abs(st.twistDeg);

    const AnatomicalJointROM rom = GetBoneAnatomicalROM(skel, boneIdx);
    if (rom.isHinge) {
        const glm::vec3 uMoved = glm::normalize(st.swing * ax.uL);
        const float flexRad = std::atan2(glm::dot(uMoved, ax.fL), glm::dot(uMoved, ax.uL));
        if (flexRad < 0.0f) outHyperExtDeg = glm::degrees(-flexRad);
    }
}

bool IKSolver::ClampBoneAnatomicalROM(
    GameObject& actor,
    int         boneIdx,
    float*      outPostTwistDeg,
    float*      outPostHyperExtDeg
) {
    if (outPostTwistDeg)    *outPostTwistDeg    = 0.0f;
    if (outPostHyperExtDeg) *outPostHyperExtDeg = 0.0f;
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || boneIdx < 0 || boneIdx >= n) return false;
    const int p = skel.bones[static_cast<size_t>(boneIdx)].parentBoneIndex;
    if (p < 0 || p >= n) return false; // Root/Hips free in world space

    if (!skel.humanoidAvatar.configured) {
        SkeletonSystem::AutoMapHumanoidAvatar(skel);
    }
    const AnatomicalJointROM rom = GetBoneAnatomicalROM(skel, boneIdx);

    const glm::quat rPBind = ExtractMatrixQuat(skel.bones[static_cast<size_t>(p)].bindWorldMatrix);
    const glm::quat rIBind = ExtractMatrixQuat(skel.bones[static_cast<size_t>(boneIdx)].bindWorldMatrix);
    const glm::quat rPCur  = ExtractMatrixQuat(skel.bones[static_cast<size_t>(p)].currentLocalMatrix);
    const glm::quat rICur  = ExtractMatrixQuat(skel.bones[static_cast<size_t>(boneIdx)].currentLocalMatrix);

    const glm::quat qBindRel = glm::normalize(glm::inverse(rPBind) * rIBind);
    const glm::quat qCurRel  = glm::normalize(glm::inverse(rPCur)  * rICur);
    glm::quat qDelta = glm::normalize(glm::inverse(qBindRel) * qCurRel);
    if (qDelta.w < 0.0f) qDelta = -qDelta;

    bool isKnee = false;
    const BoneAnatAxes ax = ComputeBoneAnatAxes(skel, boneIdx, isKnee);
    const SwingTwistResult st = DecomposeSwingTwist(qDelta, ax.uL);

    bool clamped = false;
    // 1. Clamp Twist strictly within [-maxTwistDeg, +maxTwistDeg]
    const float clampedTwistDeg = std::clamp(st.twistDeg, -rom.maxTwistDeg, rom.maxTwistDeg);
    if (std::abs(clampedTwistDeg - st.twistDeg) > 0.05f) clamped = true;
    const glm::quat qTwistClamped = glm::angleAxis(glm::radians(clampedTwistDeg), ax.uL);

    // 2. Clamp Swing: Hinge (1-axis flexion 0..maxFlexDeg, ZERO hyper-extension!) vs Ball-and-Socket Cone
    glm::quat qSwingClamped = st.swing;
    float postHyperExt = 0.0f;
    if (rom.isHinge) {
        const glm::vec3 uMoved = glm::normalize(st.swing * ax.uL);
        const float rawFlexRad = std::atan2(glm::dot(uMoved, ax.fL), glm::dot(uMoved, ax.uL));
        const float rawLatRad  = std::asin(std::clamp(glm::dot(uMoved, ax.hL), -1.0f, 1.0f));
        const float maxFlexRad = glm::radians(rom.maxFlexDeg);
        const float maxLatRad  = glm::radians(rom.maxLateralDeg);
        const float cFlexRad   = std::clamp(rawFlexRad, 0.0f, maxFlexRad);
        const float cLatRad    = std::clamp(rawLatRad, -maxLatRad, maxLatRad);
        if (std::abs(cFlexRad - rawFlexRad) > 1e-3f || std::abs(cLatRad - rawLatRad) > 1e-3f) {
            clamped = true;
            const glm::vec3 uClamped = glm::normalize(
                std::cos(cLatRad) * (std::cos(cFlexRad) * ax.uL + std::sin(cFlexRad) * ax.fL) +
                std::sin(cLatRad) * ax.hL);
            qSwingClamped = SafeRotationBetween(ax.uL, uClamped);
        }
        postHyperExt = (cFlexRad < 0.0f) ? glm::degrees(-cFlexRad) : 0.0f;
    } else if (st.swingDeg > rom.maxSwingDeg + 0.05f) {
        clamped = true;
        const glm::vec3 sv(st.swing.x, st.swing.y, st.swing.z);
        const float svLen = glm::length(sv);
        if (svLen > 1e-6f) {
            qSwingClamped = glm::angleAxis(glm::radians(rom.maxSwingDeg), sv / svLen);
        } else {
            qSwingClamped = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
    }

    if (clamped) {
        const glm::quat qClampedDelta = glm::normalize(qSwingClamped * qTwistClamped);
        const glm::quat rINew = glm::normalize(rPCur * qBindRel * qClampedDelta);
        const glm::quat qFixM = glm::normalize(rINew * glm::inverse(rICur));
        const glm::vec3 pivotL = glm::vec3(skel.bones[static_cast<size_t>(boneIdx)].currentLocalMatrix[3]);
        ApplyDeltaTransformToSubtree(skel, boneIdx, RotationAroundPivot(pivotL, qFixM));
    }

    if (outPostTwistDeg)    *outPostTwistDeg    = std::abs(clampedTwistDeg);
    if (outPostHyperExtDeg) *outPostHyperExtDeg = postHyperExt;
    return clamped;
}

// ============================================================================
// [FIX-116] FULL-BODY NATURAL REACH-OVERFLOW CASCADE IK
// Dragging a hand past limb comfort reach (rho > 0.85) naturally engages:
//   Clavicle/Shoulder -> UpperChest/Chest/Spine -> Hips (while keeping Pinned Feet planted!)
// ============================================================================
AutoIKResult IKSolver::SolveFullBodyReachCascade(
    GameObject&                          actor,
    int                                  tipBoneIdx,
    const glm::vec3&                     targetWorld,
    int                                  baseChainLength,
    float                                weight,
    float                                coneLimitDeg,
    const glm::vec3*                     customPoleWorld,
    const std::vector<PinnedBoneTarget>* pinnedBones,
    bool                                 enableAnatomicalLimits
) {
    AutoIKResult res{};
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || tipBoneIdx < 0 || tipBoneIdx >= n || weight <= 0.001f) return res;
    if (!skel.humanoidAvatar.configured) {
        SkeletonSystem::AutoMapHumanoidAvatar(skel);
    }

    const auto& tipBone = skel.bones[static_cast<size_t>(tipBoneIdx)];
    std::string tipLo = tipBone.name;
    for (char& ch : tipLo) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    const bool isRootTranslate = (tipBone.parentBoneIndex < 0) ||
                                 (tipLo == "hips" || tipLo == "pelvis" || tipLo == "root_m");
    if (isRootTranslate) {
        return SolveAutoIKForBone(actor, tipBoneIdx, targetWorld, baseChainLength, weight,
                                  coneLimitDeg, customPoleWorld, pinnedBones, enableAnatomicalLimits, false);
    }

    const auto& av = skel.humanoidAvatar;
    const bool isLeftHand  = (tipBoneIdx == av.getBone(HumanoidBoneSlot::LeftHand)  || tipBoneIdx == av.getBone(HumanoidBoneSlot::LeftLowerArm));
    const bool isRightHand = (tipBoneIdx == av.getBone(HumanoidBoneSlot::RightHand) || tipBoneIdx == av.getBone(HumanoidBoneSlot::RightLowerArm));
    const bool isArmReach  = isLeftHand || isRightHand;

    const glm::mat4 invModel = glm::inverse(actor.model);
    const glm::vec3 targetLocal = glm::vec3(invModel * glm::vec4(targetWorld, 1.0f));
    const float w = std::clamp(weight, 0.0f, 1.0f);

    // Primary limb chain (3-bone arm or baseChainLength generic chain)
    std::vector<int> primaryChain = BuildAutoIKChain(skel, tipBoneIdx, baseChainLength, baseChainLength <= 4);
    if (primaryChain.size() < 2) return res;

    // Record exact bone segment lengths BEFORE cascade so we can verify zero bone stretching
    std::vector<float> origPrimaryLens;
    float limbTotalLen = 0.0f;
    for (size_t i = 0; i + 1 < primaryChain.size(); ++i) {
        const glm::vec3 a = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i])].currentLocalMatrix[3]);
        const glm::vec3 b = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i + 1])].currentLocalMatrix[3]);
        const float segL = glm::length(b - a);
        origPrimaryLens.push_back(segL);
        limbTotalLen += segL;
    }

    const glm::vec3 limbRootPosL = glm::vec3(skel.bones[static_cast<size_t>(primaryChain.front())].currentLocalMatrix[3]);
    const float distToTarget = glm::length(targetLocal - limbRootPosL);
    const float reachRatio   = (limbTotalLen > 1e-4f) ? (distToTarget / limbTotalLen) : 0.0f;
    res.reachRatio = reachRatio;

    std::vector<int> touchedBones;
    auto markTouched = [&](int bi) {
        if (bi >= 0 && bi < n && std::find(touchedBones.begin(), touchedBones.end(), bi) == touchedBones.end()) {
            touchedBones.push_back(bi);
        }
    };

    // Helper: rotate ancestor bone smoothly toward targetLocal around its pivot, clamped to maxDeg
    auto rotateBoneTowardTarget = [&](int bIdx, int refChildIdx, float fraction, float maxStepDeg) -> float {
        if (bIdx < 0 || bIdx >= n || refChildIdx < 0 || refChildIdx >= n) return 0.0f;
        const glm::vec3 piv = glm::vec3(skel.bones[static_cast<size_t>(bIdx)].currentLocalMatrix[3]);
        const glm::vec3 refP = glm::vec3(skel.bones[static_cast<size_t>(refChildIdx)].currentLocalMatrix[3]);
        const glm::vec3 curDir = refP - piv;
        const glm::vec3 dstDir = targetLocal - piv;
        if (glm::length(curDir) < 1e-4f || glm::length(dstDir) < 1e-4f) return 0.0f;
        glm::quat fullQ = SafeRotationBetween(curDir, dstDir);
        const float fullDeg = QuatAngleDeg(fullQ);
        const float applyDeg = std::min(fullDeg * std::clamp(fraction, 0.0f, 1.0f), maxStepDeg) * w;
        if (applyDeg < 0.05f || fullDeg < 1e-4f) return 0.0f;
        const glm::quat stepQ = glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), fullQ, applyDeg / fullDeg);
        ApplyDeltaTransformToSubtree(skel, bIdx, RotationAroundPivot(piv, stepQ));
        markTouched(bIdx);
        return applyDeg;
    };

    // Zone 2 & Zone 3 Reach-Overflow Cascade when dragging past normal limb reach (rho > 1.00)!
    if (isArmReach && reachRatio > 1.00f) {
        res.cascadeEngaged = true;
        const float tClav  = Smoothstep01(1.00f, 1.32f, reachRatio);
        const float tTorso = Smoothstep01(1.02f, 1.48f, reachRatio);
        const float tHips  = Smoothstep01(1.12f, 1.75f, reachRatio);

        const int clavIdx   = av.getBone(isLeftHand ? HumanoidBoneSlot::LeftShoulder : HumanoidBoneSlot::RightShoulder);
        const int upArmIdx  = av.getBone(isLeftHand ? HumanoidBoneSlot::LeftUpperArm : HumanoidBoneSlot::RightUpperArm);
        const int spineIdx  = av.getBone(HumanoidBoneSlot::Spine);
        const int chestIdx  = av.getBone(HumanoidBoneSlot::Chest);
        const int uChestIdx = av.getBone(HumanoidBoneSlot::UpperChest);
        const int hipsIdx   = av.getBone(HumanoidBoneSlot::Hips);

        // 1. Hips / Pelvis gentle shift & crouch-dip for extreme over-reach (rho > 1.10), keeping pinned feet 100% reachable!
        if (hipsIdx >= 0 && tHips > 0.001f) {
            const glm::vec3 shoulderNow = glm::vec3(skel.bones[static_cast<size_t>(upArmIdx >= 0 ? upArmIdx : primaryChain.front())].currentLocalMatrix[3]);
            const glm::vec3 overVec = targetLocal - shoulderNow;
            const float overDist = glm::length(overVec);
            if (overDist > limbTotalLen) {
                const glm::vec3 excess = (overVec / overDist) * (overDist - limbTotalLen);
                glm::vec3 hipShift(excess.x * 0.42f * tHips * w, excess.y * 0.42f * tHips * w,
                                   std::clamp(excess.z * 0.22f * tHips * w, -0.14f, 0.02f));
                const float shiftLen = glm::length(hipShift);
                if (shiftLen > 0.24f) hipShift *= (0.24f / shiftLen);

                // Biomechanical crouch-dip compensation: when feet are pinned on the floor and hips lean horizontally,
                // lower hips slightly so every pinned leg remains strictly within its total bone length!
                if (pinnedBones && !pinnedBones->empty()) {
                    const glm::vec3 horizShift(hipShift.x, hipShift.y, 0.0f);
                    const float hDist = glm::length(horizShift);
                    if (hDist > 0.01f) {
                        float minNeededDrop = 0.0f;
                        for (const auto& pin : *pinnedBones) {
                            auto pChain = BuildAutoIKChain(skel, pin.boneIndex, std::clamp(pin.chainLength, 2, 6), true);
                            if (pChain.size() == 3) {
                                const glm::vec3 lRoot = glm::vec3(skel.bones[static_cast<size_t>(pChain[0])].currentLocalMatrix[3]);
                                const glm::vec3 lMid  = glm::vec3(skel.bones[static_cast<size_t>(pChain[1])].currentLocalMatrix[3]);
                                const glm::vec3 lTip  = glm::vec3(skel.bones[static_cast<size_t>(pChain[2])].currentLocalMatrix[3]);
                                const float legLen = glm::length(lMid - lRoot) + glm::length(lTip - lMid);
                                const glm::vec3 pinL = glm::vec3(invModel * glm::vec4(pin.worldPos, 1.0f));
                                const glm::vec3 shiftedRoot = lRoot + hipShift;
                                const float dx = shiftedRoot.x - pinL.x;
                                const float dy = shiftedRoot.y - pinL.y;
                                const float xy2 = dx * dx + dy * dy;
                                const float safeReach = std::max(0.10f, legLen - 0.015f);
                                if (xy2 < safeReach * safeReach) {
                                    const float maxZ = std::sqrt(safeReach * safeReach - xy2);
                                    const float curDz = shiftedRoot.z - pinL.z;
                                    if (curDz > maxZ) minNeededDrop = std::max(minNeededDrop, curDz - maxZ);
                                }
                            }
                        }
                        if (minNeededDrop > 0.0f) {
                            hipShift.z -= std::min(minNeededDrop, 0.22f);
                        }
                    }
                }

                if (glm::length(hipShift) > 1e-4f) {
                    ApplyDeltaTransformToSubtree(skel, hipsIdx, glm::translate(glm::mat4(1.0f), hipShift));
                    res.hipsShiftM = glm::length(hipShift);
                    markTouched(hipsIdx);
                }
            }
        }

        // 2. Torso Cascade: Spine (30%) -> Chest (40%) -> UpperChest (30%) twist & lean naturally toward target!
        std::vector<int> torsoBones;
        if (spineIdx  >= 0) torsoBones.push_back(spineIdx);
        if (chestIdx  >= 0 && chestIdx  != spineIdx) torsoBones.push_back(chestIdx);
        if (uChestIdx >= 0 && uChestIdx != chestIdx && uChestIdx != spineIdx) torsoBones.push_back(uChestIdx);

        float totalSpineDeg = 0.0f;
        const int shoulderRef = (upArmIdx >= 0) ? upArmIdx : primaryChain.front();
        if (!torsoBones.empty() && tTorso > 0.001f) {
            const float perBoneMax = 24.0f / std::max(1.0f, static_cast<float>(torsoBones.size()) * 0.72f);
            for (int tb : torsoBones) {
                // Use current vector from torso bone to hand tip so both torso yaw-twist & forward lean align naturally!
                float deg = rotateBoneTowardTarget(tb, tipBoneIdx, 0.34f * tTorso, std::min(18.0f, perBoneMax) * tTorso);
                if (enableAnatomicalLimits) ClampBoneAnatomicalROM(actor, tb);
                totalSpineDeg += deg;
            }
            // Also blend subtle lean toward the reaching shoulder axis if torso yaw alone was small
            if (totalSpineDeg < 10.0f * tTorso) {
                float extra = rotateBoneTowardTarget(torsoBones.back(), shoulderRef, 0.30f * tTorso, 14.0f * tTorso);
                if (enableAnatomicalLimits) ClampBoneAnatomicalROM(actor, torsoBones.back());
                totalSpineDeg += extra;
            }
        }
        res.spineLeanDeg = totalSpineDeg;

        // 3. Clavicle / Shoulder Protraction & Elevation (up to 22 deg!)
        if (clavIdx >= 0 && upArmIdx >= 0 && clavIdx != upArmIdx && tClav > 0.001f) {
            const float clavDeg = rotateBoneTowardTarget(clavIdx, upArmIdx, 0.55f * tClav, 22.0f * tClav);
            if (enableAnatomicalLimits) ClampBoneAnatomicalROM(actor, clavIdx);
            res.clavicleRotDeg = clavDeg;
        }
    } else if (!isArmReach && reachRatio > 1.02f) {
        // Generic over-reach cascade for Head / Foot / arbitrary chains: extend chain up to +3 ancestors!
        auto extChain = BuildAutoIKChain(skel, tipBoneIdx, std::min(10, baseChainLength + 3), false);
        if (extChain.size() > primaryChain.size()) {
            primaryChain = extChain;
            origPrimaryLens.clear();
            for (size_t i = 0; i + 1 < primaryChain.size(); ++i) {
                const glm::vec3 a = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i])].currentLocalMatrix[3]);
                const glm::vec3 b = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i + 1])].currentLocalMatrix[3]);
                origPrimaryLens.push_back(glm::length(b - a));
            }
            res.cascadeEngaged = true;
        }
    }

    // 4. Solve Primary Limb Chain from its newly cascaded shoulder/root to targetWorld!
    if (primaryChain.size() == 3) {
        const glm::vec3 pole = customPoleWorld ? *customPoleWorld : ComputeAutoPoleHintWorld(actor, primaryChain);
        res.solved = ApplyTwoBoneIKToSkeleton(
            actor, primaryChain[0], primaryChain[1], primaryChain[2],
            targetWorld, pole, w);
    } else {
        res.solved = ApplyFABRIKToSkeleton(actor, primaryChain, targetWorld, w, coneLimitDeg);
    }

    for (int bi : primaryChain) markTouched(bi);

    // 5. Enforce Anti-Twist & Anti-Hyperextension Anatomical ROM on limb joints!
    if (res.solved && enableAnatomicalLimits) {
        for (int bi : primaryChain) {
            ClampBoneAnatomicalROM(actor, bi);
        }
    }

    // Measure exact segment length preservation across primary limb
    for (size_t i = 0; i + 1 < primaryChain.size() && i < origPrimaryLens.size(); ++i) {
        const glm::vec3 a = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i])].currentLocalMatrix[3]);
        const glm::vec3 b = glm::vec3(skel.bones[static_cast<size_t>(primaryChain[i + 1])].currentLocalMatrix[3]);
        res.maxLengthError = std::max(res.maxLengthError, std::abs(glm::length(b - a) - origPrimaryLens[i]));
    }

    // 6. Maintain ALL Pinned Bones (e.g. both feet remain firmly planted on floor while torso/hips lean!)
    if (res.solved && pinnedBones && !pinnedBones->empty()) {
        for (const auto& pin : *pinnedBones) {
            if (pin.boneIndex < 0 || pin.boneIndex >= n || pin.boneIndex == tipBoneIdx) continue;
            auto pChain = BuildAutoIKChain(skel, pin.boneIndex, std::clamp(pin.chainLength, 2, 6), true);
            if (pChain.size() == 3) {
                glm::vec3 pole = ComputeAutoPoleHintWorld(actor, pChain);
                if (ApplyTwoBoneIKToSkeleton(actor, pChain[0], pChain[1], pChain[2], pin.worldPos, pole, 1.0f)) {
                    if (enableAnatomicalLimits) {
                        for (int pbi : pChain) ClampBoneAnatomicalROM(actor, pbi);
                    }
                    for (int pbi : pChain) markTouched(pbi);
                    ++res.pinsMaintained;
                }
            } else if (pChain.size() >= 2) {
                if (ApplyFABRIKToSkeleton(actor, pChain, pin.worldPos, 1.0f, coneLimitDeg)) {
                    if (enableAnatomicalLimits) {
                        for (int pbi : pChain) ClampBoneAnatomicalROM(actor, pbi);
                    }
                    for (int pbi : pChain) markTouched(pbi);
                    ++res.pinsMaintained;
                }
            }
        }
    }

    res.chainBones = std::move(touchedBones);
    if (res.solved) {
        for (auto& b : skel.bones) b.basePoseLocalMatrix = b.currentLocalMatrix;
        skel.hasActivePoseOverride = true;
        RefreshSkinPalette(actor);
        const glm::vec3 finalTipW = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(tipBoneIdx)].currentLocalMatrix[3]), 1.0f));
        res.targetError = glm::length(finalTipW - targetWorld);
    }
    return res;
}

bool IKSolver::ApplyFKBoneRotation(
    GameObject&      actor,
    int              boneIdx,
    const glm::quat& deltaWorldRot,
    bool             enableAnatomicalLimits
) {
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || boneIdx < 0 || boneIdx >= n) return false;
    const glm::vec3 pivotL = glm::vec3(skel.bones[static_cast<size_t>(boneIdx)].currentLocalMatrix[3]);
    ApplyDeltaTransformToSubtree(skel, boneIdx, RotationAroundPivot(pivotL, glm::normalize(deltaWorldRot)));
    if (enableAnatomicalLimits) {
        ClampBoneAnatomicalROM(actor, boneIdx);
    }
    for (auto& b : skel.bones) b.basePoseLocalMatrix = b.currentLocalMatrix;
    skel.hasActivePoseOverride = true;
    RefreshSkinPalette(actor);
    return true;
}

int IKSolver::MirrorSkeletonPoseLR(GameObject& actor) {
    auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || n == 0) return 0;

    auto findBoneByName = [&](const std::string& candidate) -> int {
        for (int i = 0; i < n; ++i) {
            if (skel.bones[static_cast<size_t>(i)].name == candidate) return i;
        }
        return -1;
    };

    // Build avatar-based L<->R mirror lookup as universal fallback for any custom bone naming
    std::vector<int> avatarMirror(static_cast<size_t>(n), -1);
    if (skel.humanoidAvatar.configured) {
        static const std::pair<HumanoidBoneSlot, HumanoidBoneSlot> kMirrorSlots[] = {
            { HumanoidBoneSlot::LeftShoulder,  HumanoidBoneSlot::RightShoulder  },
            { HumanoidBoneSlot::LeftUpperArm,  HumanoidBoneSlot::RightUpperArm  },
            { HumanoidBoneSlot::LeftLowerArm,  HumanoidBoneSlot::RightLowerArm  },
            { HumanoidBoneSlot::LeftHand,      HumanoidBoneSlot::RightHand      },
            { HumanoidBoneSlot::LeftUpperLeg,  HumanoidBoneSlot::RightUpperLeg  },
            { HumanoidBoneSlot::LeftLowerLeg,  HumanoidBoneSlot::RightLowerLeg  },
            { HumanoidBoneSlot::LeftFoot,      HumanoidBoneSlot::RightFoot      },
            { HumanoidBoneSlot::LeftToes,      HumanoidBoneSlot::RightToes      },
        };
        for (const auto& pr : kMirrorSlots) {
            const int lIdx = skel.humanoidAvatar.getBone(pr.first);
            const int rIdx = skel.humanoidAvatar.getBone(pr.second);
            if (lIdx >= 0 && lIdx < n && rIdx >= 0 && rIdx < n && lIdx != rIdx) {
                avatarMirror[static_cast<size_t>(lIdx)] = rIdx;
                avatarMirror[static_cast<size_t>(rIdx)] = lIdx;
            }
        }
    }

    auto findMirrorPartner = [&](int boneIdx) -> int {
        const std::string& nm = skel.bones[static_cast<size_t>(boneIdx)].name;

        auto tryCandidate = [&](const std::string& cand) -> int {
            if (cand == nm) return -1;
            int idx = findBoneByName(cand);
            return (idx >= 0 && idx != boneIdx) ? idx : -1;
        };

        // 1. Prefix conventions: L_/R_, l_/r_, L./R., FL_/FR_, BL_/BR_
        static const std::pair<const char*, const char*> kPrefixes[] = {
            { "L_",  "R_"  }, { "R_",  "L_"  },
            { "l_",  "r_"  }, { "r_",  "l_"  },
            { "L.",  "R."  }, { "R.",  "L."  },
            { "FL_", "FR_" }, { "FR_", "FL_" },
            { "BL_", "BR_" }, { "BR_", "BL_" },
        };
        for (const auto& pr : kPrefixes) {
            const size_t len = std::strlen(pr.first);
            if (nm.size() > len && nm.compare(0, len, pr.first) == 0) {
                int hit = tryCandidate(std::string(pr.second) + nm.substr(len));
                if (hit >= 0) return hit;
            }
        }

        // 2. Suffix & substring conventions: _L/_R, _l/_r, .L/.R, .l/.r, -L/-R, Left/Right, left/right
        static const std::pair<const char*, const char*> kTokens[] = {
            { "_L", "_R" }, { "_R", "_L" },
            { "_l", "_r" }, { "_r", "_l" },
            { ".L", ".R" }, { ".R", ".L" },
            { ".l", ".r" }, { ".r", ".l" },
            { "-L", "-R" }, { "-R", "-L" },
            { "Left", "Right" }, { "Right", "Left" },
            { "left", "right" }, { "right", "left" },
            { "LEFT", "RIGHT" }, { "RIGHT", "LEFT" },
        };
        for (const auto& pr : kTokens) {
            const size_t len = std::strlen(pr.first);
            size_t pos = nm.find(pr.first);
            while (pos != std::string::npos) {
                std::string cand = nm;
                cand.replace(pos, len, pr.second);
                int hit = tryCandidate(cand);
                if (hit >= 0) return hit;
                pos = nm.find(pr.first, pos + 1);
            }
        }

        // 3. Universal HumanoidAvatar slot pair fallback
        return avatarMirror[static_cast<size_t>(boneIdx)];
    };

    std::vector<glm::mat4> relLocal(static_cast<size_t>(n), glm::mat4(1.0f));
    for (int i = 0; i < n; ++i) {
        const int p = skel.bones[static_cast<size_t>(i)].parentBoneIndex;
        if (p >= 0 && p < n) {
            relLocal[static_cast<size_t>(i)] = glm::inverse(skel.bones[static_cast<size_t>(p)].currentLocalMatrix) *
                                               skel.bones[static_cast<size_t>(i)].currentLocalMatrix;
        } else {
            relLocal[static_cast<size_t>(i)] = skel.bones[static_cast<size_t>(i)].currentLocalMatrix;
        }
    }

    glm::mat4 mx(1.0f);
    mx[0][0] = -1.0f;

    std::vector<uint8_t> done(static_cast<size_t>(n), 0);
    std::vector<glm::mat4> newRel = relLocal;
    int mirroredPairs = 0;

    for (int i = 0; i < n; ++i) {
        if (done[static_cast<size_t>(i)]) continue;
        int partner = findMirrorPartner(i);
        if (partner >= 0 && partner != i && !done[static_cast<size_t>(partner)]) {
            newRel[static_cast<size_t>(i)]       = mx * relLocal[static_cast<size_t>(partner)] * mx;
            newRel[static_cast<size_t>(partner)] = mx * relLocal[static_cast<size_t>(i)]       * mx;
            done[static_cast<size_t>(i)]       = 1;
            done[static_cast<size_t>(partner)] = 1;
            ++mirroredPairs;
        } else if (partner < 0) {
            // Center bone (Hips/Spine/Chest/Neck/Head): reflect its local rotation & lateral offset across YZ plane
            newRel[static_cast<size_t>(i)] = mx * relLocal[static_cast<size_t>(i)] * mx;
            done[static_cast<size_t>(i)] = 1;
        }
    }

    std::vector<uint8_t> built(static_cast<size_t>(n), 0);
    std::function<void(int)> rebuild = [&](int idx) {
        if (built[static_cast<size_t>(idx)]) return;
        built[static_cast<size_t>(idx)] = 1;
        int p = skel.bones[static_cast<size_t>(idx)].parentBoneIndex;
        if (p >= 0 && p < n) {
            rebuild(p);
            skel.bones[static_cast<size_t>(idx)].currentLocalMatrix =
                skel.bones[static_cast<size_t>(p)].currentLocalMatrix * newRel[static_cast<size_t>(idx)];
        } else {
            skel.bones[static_cast<size_t>(idx)].currentLocalMatrix = newRel[static_cast<size_t>(idx)];
        }
    };
    for (int i = 0; i < n; ++i) rebuild(i);
    for (auto& b : skel.bones) b.basePoseLocalMatrix = b.currentLocalMatrix;
    skel.hasActivePoseOverride = true;
    RefreshSkinPalette(actor);
    return mirroredPairs;
}

} // namespace Cogent::Animation
