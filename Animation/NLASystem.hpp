#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include "AnimationClip.hpp"
#include "IKSolver.hpp"

namespace Cogent::Animation {

// ============================================================================
// [FIX-94] Pro Animation Suite — Non-Linear Animation (NLA) Strips,
// Pose Library + X-Mirror, 3D Onion Skinning & IK->FK Baking + Root Motion
// ============================================================================

// --- 1. Non-Linear Animation (NLA) Strip Mixer ---
enum class NLABlendMode : int {
    Replace = 0,
    Add     = 1,
    Blend   = 2
};

struct NLAStrip {
    std::string  name;
    int          clipIndex  = 0;
    float        startTime  = 0.0f;
    float        endTime    = 2.0f;
    float        timeScale  = 1.0f; // Playback speed multiplier
    float        easeInSec  = 0.25f;
    float        easeOutSec = 0.25f;
    float        weight     = 1.0f;
    NLABlendMode blendMode  = NLABlendMode::Blend;
    bool         muted      = false;
};

struct NLATrack {
    std::string           name = "NLA Track";
    bool                  muted = false;
    std::vector<NLAStrip> strips;
};

class NLAMixer {
public:
    std::vector<NLATrack> tracks;

    // Smoothstep ease-in / ease-out strip weight envelope in [0, 1]
    static float ComputeStripWeight(const NLAStrip& s, float globalTime) {
        if (s.muted || globalTime < s.startTime || globalTime > s.endTime || s.endTime <= s.startTime) {
            return 0.0f;
        }
        float w = std::clamp(s.weight, 0.0f, 1.0f);
        if (s.easeInSec > 1e-4f) {
            const float tIn = std::clamp((globalTime - s.startTime) / s.easeInSec, 0.0f, 1.0f);
            w *= tIn * tIn * (3.0f - 2.0f * tIn);
        }
        if (s.easeOutSec > 1e-4f) {
            const float tOut = std::clamp((s.endTime - globalTime) / s.easeOutSec, 0.0f, 1.0f);
            w *= tOut * tOut * (3.0f - 2.0f * tOut);
        }
        return w;
    }

    static float MapGlobalToClipTime(const NLAStrip& s, float globalTime, float clipDuration) {
        const float localT = std::max(0.0f, globalTime - s.startTime) * std::max(0.05f, s.timeScale);
        if (clipDuration <= 1e-4f) return 0.0f;
        return std::fmod(localT, clipDuration);
    }

    // Evaluates layered scalar channels across all NLA tracks/strips (deterministic blend!)
    float evaluateScalar(
        float globalTime,
        const std::function<float(int clipIdx, float localTime)>& sampleClipFn,
        const std::function<float(int clipIdx)>& clipDurationFn,
        float baseValue = 0.0f
    ) const {
        float acc = baseValue;
        for (const auto& tr : tracks) {
            if (tr.muted) continue;
            for (const auto& st : tr.strips) {
                const float w = ComputeStripWeight(st, globalTime);
                if (w <= 1e-5f) continue;
                const float dur = clipDurationFn ? clipDurationFn(st.clipIndex) : (st.endTime - st.startTime);
                const float lt  = MapGlobalToClipTime(st, globalTime, dur);
                const float v   = sampleClipFn ? sampleClipFn(st.clipIndex, lt) : baseValue;
                if (st.blendMode == NLABlendMode::Add) {
                    acc += v * w;
                } else {
                    acc = glm::mix(acc, v, w);
                }
            }
        }
        return acc;
    }
};

// --- 2. Pose Library & Pose X-Mirror (.L <-> .R) ---
struct PoseAsset {
    std::string                                name;
    std::unordered_map<std::string, glm::vec3> bonePositions;
    std::unordered_map<std::string, glm::quat> boneRotations;
};

class PoseLibrary {
public:
    std::vector<PoseAsset> poses;

    static std::string SwapSideName(const std::string& name) {
        auto endsWith = [](const std::string& s, const std::string& suf) {
            return s.size() >= suf.size() && s.compare(s.size() - suf.size(), suf.size(), suf) == 0;
        };
        if (endsWith(name, ".L")) return name.substr(0, name.size() - 2) + ".R";
        if (endsWith(name, ".R")) return name.substr(0, name.size() - 2) + ".L";
        if (endsWith(name, "_L")) return name.substr(0, name.size() - 2) + "_R";
        if (endsWith(name, "_R")) return name.substr(0, name.size() - 2) + "_L";
        return name;
    }

    static PoseAsset CaptureFromSkeleton(const SkeletonRootComponent& skel, const std::string& poseName) {
        PoseAsset pa{};
        pa.name = poseName;
        for (const auto& b : skel.bones) {
            pa.bonePositions[b.name] = glm::vec3(b.currentLocalMatrix[3]);
            glm::vec3 c0(b.currentLocalMatrix[0]), c1(b.currentLocalMatrix[1]), c2(b.currentLocalMatrix[2]);
            if (glm::length(c0) > 1e-5f) c0 = glm::normalize(c0);
            if (glm::length(c1) > 1e-5f) c1 = glm::normalize(c1);
            if (glm::length(c2) > 1e-5f) c2 = glm::normalize(c2);
            pa.boneRotations[b.name] = glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2)));
        }
        return pa;
    }

    // Mirrors a PoseAsset across the X=0 YZ symmetry plane (swapping .L <-> .R bone names!)
    static PoseAsset MirrorPoseX(const PoseAsset& src) {
        PoseAsset out{};
        out.name = src.name + "_Mirrored";
        for (const auto& kv : src.bonePositions) {
            const std::string dstName = SwapSideName(kv.first);
            out.bonePositions[dstName] = glm::vec3(-kv.second.x, kv.second.y, kv.second.z);
        }
        for (const auto& kv : src.boneRotations) {
            const std::string dstName = SwapSideName(kv.first);
            const glm::quat& q = kv.second;
            // Reflection across YZ plane flips Y and Z rotation components: (w, x, -y, -z)
            out.boneRotations[dstName] = glm::normalize(glm::quat(q.w, q.x, -q.y, -q.z));
        }
        return out;
    }

    static int ApplyToSkeleton(SkeletonRootComponent& skel, const PoseAsset& pose, float blendWeight = 1.0f) {
        const float w = std::clamp(blendWeight, 0.0f, 1.0f);
        int applied = 0;
        for (auto& b : skel.bones) {
            auto itP = pose.bonePositions.find(b.name);
            auto itR = pose.boneRotations.find(b.name);
            if (itP == pose.bonePositions.end() && itR == pose.boneRotations.end()) continue;
            glm::vec3 curP = glm::vec3(b.currentLocalMatrix[3]);
            glm::quat curR = glm::normalize(glm::quat_cast(glm::mat3(b.currentLocalMatrix)));
            if (itP != pose.bonePositions.end()) curP = glm::mix(curP, itP->second, w);
            if (itR != pose.boneRotations.end()) curR = glm::slerp(curR, itR->second, w);
            b.currentLocalMatrix = glm::translate(glm::mat4(1.0f), curP) * glm::mat4_cast(curR);
            applied++;
        }
        return applied;
    }
};

// --- 3. 3D Onion Skinning (Ghost Trails) ---
struct OnionSkinConfig {
    bool      enabled      = false;
    int       framesBefore = 3;
    int       framesAfter  = 0;
    int       frameStep    = 2;
    glm::vec4 tintBefore   = glm::vec4(0.22f, 0.78f, 0.96f, 0.45f);
    glm::vec4 tintAfter    = glm::vec4(0.96f, 0.72f, 0.22f, 0.40f);
};

struct OnionGhostFrame {
    float     timeSec = 0.0f;
    float     alpha   = 0.35f;
    glm::vec4 tint{ 0.22f, 0.78f, 0.96f, 0.45f };
    bool      isFuture = false;
};

class OnionSkinSampler {
public:
    static std::vector<OnionGhostFrame> BuildGhostSchedule(
        float currentTime,
        float fps,
        float clipStart,
        float clipEnd,
        const OnionSkinConfig& cfg
    ) {
        std::vector<OnionGhostFrame> ghosts;
        if (!cfg.enabled) return ghosts;
        const float dtFrame = 1.0f / std::max(1.0f, fps);
        const int step = std::max(1, cfg.frameStep);

        for (int i = 1; i <= cfg.framesBefore; ++i) {
            const float gt = currentTime - static_cast<float>(i * step) * dtFrame;
            if (gt >= clipStart - 1e-4f) {
                const float fade = 1.0f - (static_cast<float>(i) / static_cast<float>(cfg.framesBefore + 1));
                ghosts.push_back({ std::max(clipStart, gt), cfg.tintBefore.a * fade, cfg.tintBefore, false });
            }
        }
        for (int i = 1; i <= cfg.framesAfter; ++i) {
            const float gt = currentTime + static_cast<float>(i * step) * dtFrame;
            if (gt <= clipEnd + 1e-4f) {
                const float fade = 1.0f - (static_cast<float>(i) / static_cast<float>(cfg.framesAfter + 1));
                ghosts.push_back({ std::min(clipEnd, gt), cfg.tintAfter.a * fade, cfg.tintAfter, true });
            }
        }
        return ghosts;
    }
};

// --- 4. Animation Baking (IK -> FK Keyframe Clip) & Root Motion Extraction ---
struct BakedRootMotion {
    std::vector<glm::vec3> deltaPositions;
    glm::vec3              totalDisplacement{ 0.0f };
};

class AnimationBaker {
public:
    // Bakes a Two-Bone IK target trajectory over [0, durationSec] into a standalone FK AnimationClip!
    static AnimationClip BakeTwoBoneIKToClip(
        const GameObject& sourceActor,
        int rootBoneIdx,
        int midBoneIdx,
        int tipBoneIdx,
        const std::function<glm::vec3(float t)>& targetWorldFn,
        const glm::vec3& poleWorld,
        float durationSec = 1.0f,
        float fps = 30.0f,
        const std::string& clipName = "Baked_IK_to_FK"
    ) {
        AnimationClip clip{};
        clip.name     = clipName;
        clip.duration = std::max(0.05f, durationSec);
        clip.fps      = std::max(1.0f, fps);
        clip.loop     = false;

        const auto& srcBones = sourceActor.skeleton.bones;
        if (rootBoneIdx < 0 || midBoneIdx < 0 || tipBoneIdx < 0 ||
            static_cast<size_t>(rootBoneIdx) >= srcBones.size() ||
            static_cast<size_t>(midBoneIdx)  >= srcBones.size() ||
            static_cast<size_t>(tipBoneIdx)  >= srcBones.size()) {
            return clip;
        }

        const int chainIdx[3] = { rootBoneIdx, midBoneIdx, tipBoneIdx };
        clip.boneTracks.resize(3);
        for (int c = 0; c < 3; ++c) {
            auto& bt = clip.boneTracks[static_cast<size_t>(c)];
            const auto& b = srcBones[static_cast<size_t>(chainIdx[c])];
            bt.boneName    = b.name;
            bt.hasBindPose = true;
            bt.bindLocalPos = glm::vec3(b.bindWorldMatrix[3]);
            bt.bindWorldPos = bt.bindLocalPos;
        }

        const int nFrames = std::max(2, static_cast<int>(std::round(clip.duration * clip.fps)) + 1);
        for (int f = 0; f < nFrames; ++f) {
            const float t = (static_cast<float>(f) / static_cast<float>(nFrames - 1)) * clip.duration;
            GameObject scratch = sourceActor;
            // Start each sample cleanly from bind pose so IK solves deterministically
            for (auto& b : scratch.skeleton.bones) {
                b.currentLocalMatrix = b.bindWorldMatrix;
            }
            const glm::vec3 tgt = targetWorldFn ? targetWorldFn(t) : glm::vec3(0.0f);
            IKSolver::ApplyTwoBoneIKToSkeleton(scratch, rootBoneIdx, midBoneIdx, tipBoneIdx, tgt, poleWorld, 1.0f);

            for (int c = 0; c < 3; ++c) {
                const auto& b = scratch.skeleton.bones[static_cast<size_t>(chainIdx[c])];
                const glm::vec3 pos = glm::vec3(b.currentLocalMatrix[3]);
                glm::vec3 c0(b.currentLocalMatrix[0]), c1(b.currentLocalMatrix[1]), c2(b.currentLocalMatrix[2]);
                if (glm::length(c0) > 1e-5f) c0 = glm::normalize(c0);
                if (glm::length(c1) > 1e-5f) c1 = glm::normalize(c1);
                if (glm::length(c2) > 1e-5f) c2 = glm::normalize(c2);
                const glm::quat rot = glm::normalize(glm::quat_cast(glm::mat3(c0, c1, c2)));

                auto& bt = clip.boneTracks[static_cast<size_t>(c)];
                bt.posKeys.push_back({ t, pos });
                bt.rotKeys.push_back({ t, rot });
                bt.scaleKeys.push_back({ t, glm::vec3(1.0f) });
            }
        }
        return clip;
    }

    // Evaluates a baked FK clip directly onto matching bone names in actor.skeleton
    static int ApplyBakedFKClip(GameObject& actor, const AnimationClip& clip, float timeSec) {
        int matched = 0;
        for (const auto& bt : clip.boneTracks) {
            for (auto& b : actor.skeleton.bones) {
                if (b.name == bt.boneName) {
                    const glm::vec3 pos = bt.evaluatePos(timeSec, glm::vec3(b.bindWorldMatrix[3]));
                    const glm::quat rot = bt.evaluateRot(timeSec, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
                    b.currentLocalMatrix = glm::translate(glm::mat4(1.0f), pos) * glm::mat4_cast(rot);
                    matched++;
                    break;
                }
            }
        }
        IKSolver::RefreshSkinPalette(actor);
        return matched;
    }

    // Extracts horizontal XY Root Motion deltas from root bone track & optionally locks clip In-Place!
    static BakedRootMotion ExtractRootMotion(AnimationClip& clip, const std::string& rootBoneName, bool lockInPlaceXY = true) {
        BakedRootMotion rm{};
        for (auto& bt : clip.boneTracks) {
            if (bt.boneName != rootBoneName || bt.posKeys.size() < 2) continue;
            const glm::vec3 origin = bt.posKeys.front().value;
            rm.totalDisplacement = glm::vec3(
                bt.posKeys.back().value.x - origin.x,
                bt.posKeys.back().value.y - origin.y,
                0.0f);
            rm.deltaPositions.reserve(bt.posKeys.size() - 1);
            for (size_t i = 1; i < bt.posKeys.size(); ++i) {
                const glm::vec3 d = bt.posKeys[i].value - bt.posKeys[i - 1].value;
                rm.deltaPositions.push_back(glm::vec3(d.x, d.y, 0.0f));
            }
            if (lockInPlaceXY) {
                for (auto& pk : bt.posKeys) {
                    pk.value.x = origin.x;
                    pk.value.y = origin.y;
                }
            }
            break;
        }
        return rm;
    }
};

} // namespace Cogent::Animation
