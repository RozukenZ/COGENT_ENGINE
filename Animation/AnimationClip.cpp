#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AnimationClip.hpp"
#include "SkeletonSystem.hpp"
#include "../Resources/BinaryAssetFormat.hpp"
#include "../Core/Logger.hpp"
#include "../Vendor/ufbx/ufbx.h"
#include "../Vendor/cgltf/cgltf.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_map>

namespace fs = std::filesystem;

namespace Cogent::Animation {

namespace {

std::string EscapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (char c : s) {
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "";
        else out += c;
    }
    return out;
}

struct AnimJsonReader {
    const std::string& src;
    size_t pos = 0;

    void SkipWs() {
        while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\n' || src[pos] == '\r')) ++pos;
    }
    bool Consume(char c) {
        SkipWs();
        if (pos < src.size() && src[pos] == c) { ++pos; return true; }
        return false;
    }
    char Peek() { SkipWs(); return (pos < src.size()) ? src[pos] : '\0'; }

    bool ParseString(std::string& out) {
        SkipWs();
        if (pos >= src.size() || src[pos] != '"') return false;
        ++pos;
        out.clear();
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') return true;
            if (c == '\\' && pos < src.size()) {
                char e = src[pos++];
                if (e == 'n') out += '\n';
                else out += e;
            } else {
                out += c;
            }
        }
        return false;
    }

    bool ParseNumber(double& out) {
        SkipWs();
        size_t start = pos;
        if (pos < src.size() && (src[pos] == '-' || src[pos] == '+')) ++pos;
        while (pos < src.size() && (std::isdigit(static_cast<unsigned char>(src[pos])) || src[pos] == '.' || src[pos] == 'e' || src[pos] == 'E' || src[pos] == '-' || src[pos] == '+')) {
            if ((src[pos] == '-' || src[pos] == '+') && pos > start && src[pos - 1] != 'e' && src[pos - 1] != 'E') break;
            ++pos;
        }
        if (pos == start) return false;
        try { out = std::stod(src.substr(start, pos - start)); return true; } catch (...) { return false; }
    }

    bool ParseUInt64(uint64_t& out) {
        SkipWs();
        size_t start = pos;
        while (pos < src.size() && std::isdigit(static_cast<unsigned char>(src[pos]))) ++pos;
        if (pos == start) return false;
        try { out = std::stoull(src.substr(start, pos - start)); return true; } catch (...) { return false; }
    }

    bool ParseBool(bool& out) {
        SkipWs();
        if (src.compare(pos, 4, "true") == 0) { pos += 4; out = true; return true; }
        if (src.compare(pos, 5, "false") == 0) { pos += 5; out = false; return true; }
        return false;
    }

    void SkipValue() {
        SkipWs();
        if (pos >= src.size()) return;
        char c = src[pos];
        if (c == '"') { std::string t; ParseString(t); }
        else if (c == '{') {
            ++pos;
            while (pos < src.size() && !Consume('}')) {
                std::string k; ParseString(k); Consume(':'); SkipValue(); Consume(',');
            }
        } else if (c == '[') {
            ++pos;
            while (pos < src.size() && !Consume(']')) {
                SkipValue(); Consume(',');
            }
        } else if (c == 't' || c == 'f') { bool b; ParseBool(b); }
        else if (c == 'n') { pos += std::min<size_t>(4, src.size() - pos); }
        else { double d; ParseNumber(d); }
    }
};

} // anonymous namespace

void AnimationTrack::sortKeyframes() {
    std::sort(keyframes.begin(), keyframes.end(),
        [](const AnimationKeyframe& a, const AnimationKeyframe& b) { return a.time < b.time; });
}

void AnimationTrack::setOrInsertKeyframe(float time, const glm::vec4& value, KeyInterpMode mode, float inTan, float outTan) {
    time = std::max(0.0f, time);
    for (auto& k : keyframes) {
        if (std::abs(k.time - time) < 0.015f) {
            k.time       = time;
            k.value      = value;
            k.interp     = mode;
            k.inTangent  = inTan;
            k.outTangent = outTan;
            sortKeyframes();
            return;
        }
    }
    keyframes.push_back({ time, value, mode, inTan, outTan });
    sortKeyframes();
}

bool AnimationTrack::removeKeyframeAt(float time, float tolerance) {
    auto it = std::find_if(keyframes.begin(), keyframes.end(),
        [time, tolerance](const AnimationKeyframe& k) { return std::abs(k.time - time) <= tolerance; });
    if (it != keyframes.end()) {
        keyframes.erase(it);
        return true;
    }
    return false;
}

glm::vec4 AnimationTrack::evaluate(float t) const {
    if (keyframes.empty()) return glm::vec4(0.0f);
    if (keyframes.size() == 1 || t <= keyframes.front().time) return keyframes.front().value;
    if (t >= keyframes.back().time) return keyframes.back().value;

    // Find bracketing keyframes [k0, k1]
    size_t idx = 0;
    for (size_t i = 0; i + 1 < keyframes.size(); ++i) {
        if (t >= keyframes[i].time && t <= keyframes[i + 1].time) {
            idx = i;
            break;
        }
    }

    const auto& k0 = keyframes[idx];
    const auto& k1 = keyframes[idx + 1];
    float span = k1.time - k0.time;
    if (span <= 1e-6f) return k1.value;
    float u = std::clamp((t - k0.time) / span, 0.0f, 1.0f);

    switch (k0.interp) {
        case KeyInterpMode::Step:
            return k0.value;

        case KeyInterpMode::Linear:
            return glm::mix(k0.value, k1.value, u);

        case KeyInterpMode::EaseInOut: {
            float s = u * u * (3.0f - 2.0f * u);
            return glm::mix(k0.value, k1.value, s);
        }

        case KeyInterpMode::CubicBezier: {
            // Cubic Hermite / Bezier basis with outTangent & inTangent slope control
            float u2 = u * u;
            float u3 = u2 * u;
            float h00 =  2.0f * u3 - 3.0f * u2 + 1.0f;
            float h10 =         u3 - 2.0f * u2 + u;
            float h01 = -2.0f * u3 + 3.0f * u2;
            float h11 =         u3 -        u2;
            glm::vec4 delta = k1.value - k0.value;
            glm::vec4 m0 = delta * (1.0f + k0.outTangent);
            glm::vec4 m1 = delta * (1.0f + k1.inTangent);
            return h00 * k0.value + h10 * m0 + h01 * k1.value + h11 * m1;
        }

        default:
            return glm::mix(k0.value, k1.value, u);
    }
}

// =========================================================================
// [FIX-42] BoneKeyTrack Fast Binary-Search LERP / Shortest-Path SLERP
// =========================================================================
namespace {

glm::vec3 EvalVec3Keys(const std::vector<BoneVec3Key>& keys, float t, const glm::vec3& fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().time) return keys.front().value;
    if (t >= keys.back().time) return keys.back().value;
    auto it = std::upper_bound(keys.begin(), keys.end(), t,
        [](float val, const BoneVec3Key& k) { return val < k.time; });
    size_t i1 = static_cast<size_t>(it - keys.begin());
    size_t i0 = (i1 > 0) ? (i1 - 1) : 0;
    float span = keys[i1].time - keys[i0].time;
    if (span <= 1e-6f) return keys[i1].value;
    float u = std::clamp((t - keys[i0].time) / span, 0.0f, 1.0f);
    return glm::mix(keys[i0].value, keys[i1].value, u);
}

glm::quat EvalQuatKeys(const std::vector<BoneQuatKey>& keys, float t, const glm::quat& fallback) {
    if (keys.empty()) return fallback;
    if (keys.size() == 1 || t <= keys.front().time) return glm::normalize(keys.front().value);
    if (t >= keys.back().time) return glm::normalize(keys.back().value);
    auto it = std::upper_bound(keys.begin(), keys.end(), t,
        [](float val, const BoneQuatKey& k) { return val < k.time; });
    size_t i1 = static_cast<size_t>(it - keys.begin());
    size_t i0 = (i1 > 0) ? (i1 - 1) : 0;
    float span = keys[i1].time - keys[i0].time;
    if (span <= 1e-6f) return glm::normalize(keys[i1].value);
    float u = std::clamp((t - keys[i0].time) / span, 0.0f, 1.0f);
    glm::quat q0 = glm::normalize(keys[i0].value);
    glm::quat q1 = glm::normalize(keys[i1].value);
    if (glm::dot(q0, q1) < 0.0f) q1 = -q1; // Shortest-arc SLERP (no 360-deg flip!)
    return glm::normalize(glm::slerp(q0, q1, u));
}

glm::quat ExtractUnitQuatFromMat3(const glm::mat3& m) {
    glm::vec3 c0 = m[0], c1 = m[1], c2 = m[2];
    float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
    if (l0 < 1e-6f || l1 < 1e-6f || l2 < 1e-6f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::mat3 r(c0 / l0, c1 / l1, c2 / l2);
    if (glm::determinant(r) < 0.0f) r[0] = -r[0];
    return glm::normalize(glm::quat_cast(r));
}

} // anonymous namespace

glm::vec3 BoneKeyTrack::evaluatePos(float t, const glm::vec3& fallback) const {
    return EvalVec3Keys(posKeys, t, fallback);
}

glm::quat BoneKeyTrack::evaluateRot(float t, const glm::quat& fallback) const {
    return EvalQuatKeys(rotKeys, t, fallback);
}

glm::vec3 BoneKeyTrack::evaluateScale(float t, const glm::vec3& fallback) const {
    return EvalVec3Keys(scaleKeys, t, fallback);
}

float AnimationClip::getEffectiveStart() const {
    float dur = std::max(0.1f, duration);
    return std::clamp(trimStart, 0.0f, std::max(0.0f, dur - 0.05f));
}

float AnimationClip::getEffectiveEnd() const {
    float dur = std::max(0.1f, duration);
    float s   = getEffectiveStart();
    if (trimEnd < 0.0f) return dur;
    return std::clamp(trimEnd, std::min(dur, s + 0.05f), dur);
}

float AnimationClip::getEffectiveDuration() const {
    return std::max(0.05f, getEffectiveEnd() - getEffectiveStart());
}

bool AnimationClip::hasCustomTrim() const {
    return (getEffectiveStart() > 0.001f) || (getEffectiveEnd() < std::max(0.1f, duration) - 0.001f);
}

AnimationClip AnimationClip::extractSubClip(const std::string& newName, float startSec, float endSec) const {
    float dur = std::max(0.1f, duration);
    float s = std::clamp(startSec, 0.0f, std::max(0.0f, dur - 0.05f));
    float e = std::clamp(endSec, std::min(dur, s + 0.05f), dur);
    float newDur = std::max(0.05f, e - s);

    AnimationClip sub{};
    sub.name          = newName.empty() ? (name + "_Sub") : newName;
    sub.duration      = newDur;
    sub.fps           = fps;
    sub.loop          = loop;
    sub.playOnStart   = false;
    sub.trimStart     = 0.0f;
    sub.trimEnd       = -1.0f;
    sub.playbackSpeed = playbackSpeed;

    for (const auto& tr : tracks) {
        AnimationTrack ntr{};
        ntr.actorUuid = tr.actorUuid;
        ntr.actorName = tr.actorName;
        ntr.property  = tr.property;
        ntr.muted     = tr.muted;

        if (!tr.keyframes.empty()) {
            // Sample exact boundary poses so cropped loop/clip stays seamless
            ntr.setOrInsertKeyframe(0.0f, tr.evaluate(s), KeyInterpMode::EaseInOut);
            for (const auto& kf : tr.keyframes) {
                if (kf.time > s + 0.01f && kf.time < e - 0.01f) {
                    ntr.setOrInsertKeyframe(kf.time - s, kf.value, kf.interp, kf.inTangent, kf.outTangent);
                }
            }
            ntr.setOrInsertKeyframe(newDur, tr.evaluate(e), KeyInterpMode::EaseInOut);
        }
        sub.tracks.push_back(std::move(ntr));
    }
    // [FIX-42] Preserve & crop baked skeletal BoneKeyTracks when extracting sub-clips
    sub.sourceSkeletonHeight = sourceSkeletonHeight;
    sub.sourceFilePath       = sourceFilePath;
    for (const auto& bt : boneTracks) {
        BoneKeyTrack nbt{};
        nbt.boneName       = bt.boneName;
        nbt.bindLocalPos   = bt.bindLocalPos;
        nbt.bindLocalRot   = bt.bindLocalRot;
        nbt.bindLocalScale = bt.bindLocalScale;
        nbt.bindWorldRot   = bt.bindWorldRot;
        nbt.hasBindPose    = bt.hasBindPose;
        if (!bt.posKeys.empty()) {
            nbt.posKeys.push_back({ 0.0f, bt.evaluatePos(s, bt.bindLocalPos) });
            for (const auto& k : bt.posKeys) {
                if (k.time > s + 0.005f && k.time < e - 0.005f) nbt.posKeys.push_back({ k.time - s, k.value });
            }
            nbt.posKeys.push_back({ newDur, bt.evaluatePos(e, bt.bindLocalPos) });
        }
        if (!bt.rotKeys.empty()) {
            nbt.rotKeys.push_back({ 0.0f, bt.evaluateRot(s, bt.bindLocalRot) });
            for (const auto& k : bt.rotKeys) {
                if (k.time > s + 0.005f && k.time < e - 0.005f) nbt.rotKeys.push_back({ k.time - s, k.value });
            }
            nbt.rotKeys.push_back({ newDur, bt.evaluateRot(e, bt.bindLocalRot) });
        }
        if (!bt.scaleKeys.empty()) {
            nbt.scaleKeys.push_back({ 0.0f, bt.evaluateScale(s, bt.bindLocalScale) });
            for (const auto& k : bt.scaleKeys) {
                if (k.time > s + 0.005f && k.time < e - 0.005f) nbt.scaleKeys.push_back({ k.time - s, k.value });
            }
            nbt.scaleKeys.push_back({ newDur, bt.evaluateScale(e, bt.bindLocalScale) });
        }
        sub.boneTracks.push_back(std::move(nbt));
    }
    return sub;
}

AnimationTrack* AnimationClip::findTrack(uint64_t uuid, const std::string& name, AnimPropertyType prop) {
    for (auto& tr : tracks) {
        if (tr.property != prop) continue;
        if ((uuid != 0 && tr.actorUuid == uuid) || (!name.empty() && tr.actorName == name)) {
            return &tr;
        }
    }
    return nullptr;
}

AnimationTrack& AnimationClip::getOrCreateTrack(uint64_t uuid, const std::string& name, AnimPropertyType prop) {
    if (auto* existing = findTrack(uuid, name, prop)) return *existing;
    AnimationTrack tr{};
    tr.actorUuid = uuid;
    tr.actorName = name;
    tr.property  = prop;
    tracks.push_back(std::move(tr));
    return tracks.back();
}

// ============================================================================
// [FIX-111] BLENDER-STYLE PER-BONE ACTION KEYFRAMING (AUTO-IK / FK -> BONE TRACKS)
// ============================================================================
namespace {
void DecomposeLocalMatrixTRS(const glm::mat4& m, glm::vec3& outT, glm::quat& outR, glm::vec3& outS) {
    outT = glm::vec3(m[3]);
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    outS.x = glm::length(c0);
    outS.y = glm::length(c1);
    outS.z = glm::length(c2);
    if (outS.x < 1e-6f) outS.x = 1.0f;
    if (outS.y < 1e-6f) outS.y = 1.0f;
    if (outS.z < 1e-6f) outS.z = 1.0f;
    glm::mat3 rotM(c0 / outS.x, c1 / outS.y, c2 / outS.z);
    if (glm::determinant(rotM) < 0.0f) {
        outS.x = -outS.x;
        rotM[0] = -rotM[0];
    }
    outR = glm::normalize(glm::quat_cast(rotM));
}

void UpsertVec3Key(std::vector<BoneVec3Key>& keys, float t, const glm::vec3& val, float tol = 0.015f) {
    for (auto& k : keys) {
        if (std::abs(k.time - t) <= tol) { k.time = t; k.value = val; return; }
    }
    keys.push_back({ t, val });
    std::sort(keys.begin(), keys.end(), [](const BoneVec3Key& a, const BoneVec3Key& b) { return a.time < b.time; });
}

void UpsertQuatKey(std::vector<BoneQuatKey>& keys, float t, const glm::quat& val, float tol = 0.015f) {
    glm::quat q = glm::normalize(val);
    for (auto& k : keys) {
        if (std::abs(k.time - t) <= tol) { k.time = t; k.value = q; return; }
    }
    keys.push_back({ t, q });
    std::sort(keys.begin(), keys.end(), [](const BoneQuatKey& a, const BoneQuatKey& b) { return a.time < b.time; });
}
} // anonymous namespace

int AnimationClip::insertBonePoseKeyframe(const GameObject& actor, float timeSec, const std::vector<int>& boneIndices) {
    const auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    if (!skel.enabled || n == 0) return 0;

    const float t = std::clamp(timeSec, 0.0f, std::max(0.05f, duration));
    if (skel.heightMeters > 0.2f) sourceSkeletonHeight = skel.heightMeters;

    std::vector<int> targets = boneIndices;
    if (targets.empty()) {
        targets.reserve(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i) targets.push_back(i);
    }

    int inserted = 0;
    for (int bi : targets) {
        if (bi < 0 || bi >= n) continue;
        const auto& b = skel.bones[static_cast<size_t>(bi)];
        if (b.name.empty()) continue;

        glm::mat4 curRel  = b.currentLocalMatrix;
        glm::mat4 bindRel = b.bindWorldMatrix;
        if (b.parentBoneIndex >= 0 && b.parentBoneIndex < n) {
            const auto& pb = skel.bones[static_cast<size_t>(b.parentBoneIndex)];
            curRel  = glm::inverse(pb.currentLocalMatrix) * b.currentLocalMatrix;
            bindRel = glm::inverse(pb.bindWorldMatrix)    * b.bindWorldMatrix;
        }

        glm::vec3 curT, curS, bindT, bindS;
        glm::quat curR, bindR;
        DecomposeLocalMatrixTRS(curRel,  curT,  curR,  curS);
        DecomposeLocalMatrixTRS(bindRel, bindT, bindR, bindS);

        BoneKeyTrack* tr = nullptr;
        for (auto& existing : boneTracks) {
            if (existing.boneName == b.name) { tr = &existing; break; }
        }
        if (!tr) {
            BoneKeyTrack nt{};
            nt.boneName       = b.name;
            nt.bindLocalPos   = bindT;
            nt.bindLocalRot   = bindR;
            nt.bindLocalScale = bindS;
            glm::vec3 bwT, bwS; glm::quat bwR;
            DecomposeLocalMatrixTRS(b.bindWorldMatrix, bwT, bwR, bwS);
            nt.bindWorldPos   = bwT;
            nt.bindWorldRot   = bwR;
            nt.hasBindPose    = true;
            boneTracks.push_back(std::move(nt));
            tr = &boneTracks.back();
        }

        UpsertVec3Key(tr->posKeys,   t, curT);
        UpsertQuatKey(tr->rotKeys,   t, curR);
        UpsertVec3Key(tr->scaleKeys, t, curS);
        ++inserted;
    }
    return inserted;
}

bool AnimationClip::removeBoneKeyframeAt(float timeSec, float tolerance) {
    bool removedAny = false;
    for (auto& bt : boneTracks) {
        auto remV = [&](std::vector<BoneVec3Key>& ks) {
            size_t before = ks.size();
            ks.erase(std::remove_if(ks.begin(), ks.end(), [&](const BoneVec3Key& k) {
                return std::abs(k.time - timeSec) <= tolerance;
            }), ks.end());
            if (ks.size() < before) removedAny = true;
        };
        auto remQ = [&](std::vector<BoneQuatKey>& ks) {
            size_t before = ks.size();
            ks.erase(std::remove_if(ks.begin(), ks.end(), [&](const BoneQuatKey& k) {
                return std::abs(k.time - timeSec) <= tolerance;
            }), ks.end());
            if (ks.size() < before) removedAny = true;
        };
        remV(bt.posKeys);
        remQ(bt.rotKeys);
        remV(bt.scaleKeys);
    }
    return removedAny;
}

std::vector<float> AnimationClip::collectBoneKeyframeTimes() const {
    std::vector<float> times;
    for (const auto& bt : boneTracks) {
        for (const auto& k : bt.rotKeys) times.push_back(k.time);
        for (const auto& k : bt.posKeys) times.push_back(k.time);
    }
    std::sort(times.begin(), times.end());
    std::vector<float> unique;
    for (float t : times) {
        if (unique.empty() || std::abs(t - unique.back()) > 0.015f) {
            unique.push_back(t);
        }
    }
    return unique;
}

size_t AnimationClip::countTotalBoneKeyframes() const {
    size_t cnt = 0;
    for (const auto& bt : boneTracks) cnt += bt.rotKeys.size();
    return cnt;
}

bool AnimationClip::saveToFile(const std::string& filepath) const {
    try {
        fs::path p(filepath);
        if (p.has_parent_path()) fs::create_directories(p.parent_path());
    } catch (...) {}

    std::ofstream out(filepath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) return false;

    out << "{\n";
    out << "  \"version\": 1,\n";
    out << "  \"name\": \"" << EscapeJson(name) << "\",\n";
    out << "  \"duration\": " << duration << ",\n";
    out << "  \"fps\": " << fps << ",\n";
    out << "  \"loop\": " << (loop ? "true" : "false") << ",\n";
    out << "  \"playOnStart\": " << (playOnStart ? "true" : "false") << ",\n";
    out << "  \"trimStart\": " << trimStart << ",\n";
    out << "  \"trimEnd\": " << trimEnd << ",\n";
    out << "  \"playbackSpeed\": " << playbackSpeed << ",\n";
    out << "  \"tracks\": [\n";
    for (size_t i = 0; i < tracks.size(); ++i) {
        const auto& tr = tracks[i];
        out << "    {\n";
        out << "      \"actorUuid\": " << tr.actorUuid << ",\n";
        out << "      \"actorName\": \"" << EscapeJson(tr.actorName) << "\",\n";
        out << "      \"property\": " << static_cast<int>(tr.property) << ",\n";
        out << "      \"muted\": " << (tr.muted ? "true" : "false") << ",\n";
        out << "      \"keyframes\": [\n";
        for (size_t k = 0; k < tr.keyframes.size(); ++k) {
            const auto& kf = tr.keyframes[k];
            out << "        {\"t\": " << kf.time
                << ", \"v\": [" << kf.value.x << ", " << kf.value.y << ", " << kf.value.z << ", " << kf.value.w << "]"
                << ", \"interp\": " << static_cast<int>(kf.interp)
                << ", \"inTan\": " << kf.inTangent
                << ", \"outTan\": " << kf.outTangent << "}"
                << (k + 1 < tr.keyframes.size() ? "," : "") << "\n";
        }
        out << "      ]\n";
        out << "    }" << (i + 1 < tracks.size() ? "," : "") << "\n";
    }
    out << "  ]\n";
    out << "}\n";
    out.close();
    return true;
}

bool AnimationClip::loadFromFile(const std::string& filepath) {
    std::ifstream in(filepath);
    if (!in.is_open()) return false;
    std::stringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();
    if (content.empty()) return false;

    AnimJsonReader js{ content, 0 };
    if (!js.Consume('{')) return false;

    AnimationClip loaded{};
    loaded.name = fs::path(filepath).stem().string();

    while (js.Peek() != '}' && js.Peek() != '\0') {
        std::string key;
        if (!js.ParseString(key)) break;
        js.Consume(':');
        if (key == "name") js.ParseString(loaded.name);
        else if (key == "duration") { double d = 5.0; js.ParseNumber(d); loaded.duration = std::max(0.1f, static_cast<float>(d)); }
        else if (key == "fps") { double d = 30.0; js.ParseNumber(d); loaded.fps = std::clamp(static_cast<float>(d), 12.0f, 120.0f); }
        else if (key == "loop") js.ParseBool(loaded.loop);
        else if (key == "playOnStart") js.ParseBool(loaded.playOnStart);
        else if (key == "trimStart") { double d = 0.0; js.ParseNumber(d); loaded.trimStart = std::max(0.0f, static_cast<float>(d)); }
        else if (key == "trimEnd") { double d = -1.0; js.ParseNumber(d); loaded.trimEnd = static_cast<float>(d); }
        else if (key == "playbackSpeed") { double d = 1.0; js.ParseNumber(d); loaded.playbackSpeed = std::clamp(static_cast<float>(d), 0.1f, 3.0f); }
        else if (key == "tracks") {
            if (js.Consume('[')) {
                while (js.Peek() != ']' && js.Peek() != '\0') {
                    if (!js.Consume('{')) break;
                    AnimationTrack tr{};
                    while (js.Peek() != '}' && js.Peek() != '\0') {
                        std::string tk;
                        if (!js.ParseString(tk)) break;
                        js.Consume(':');
                        if (tk == "actorUuid") js.ParseUInt64(tr.actorUuid);
                        else if (tk == "actorName") js.ParseString(tr.actorName);
                        else if (tk == "property") { double d = 0; js.ParseNumber(d); tr.property = static_cast<AnimPropertyType>(static_cast<int>(d)); }
                        else if (tk == "muted") js.ParseBool(tr.muted);
                        else if (tk == "keyframes") {
                            if (js.Consume('[')) {
                                while (js.Peek() != ']' && js.Peek() != '\0') {
                                    if (!js.Consume('{')) break;
                                    AnimationKeyframe kf{};
                                    while (js.Peek() != '}' && js.Peek() != '\0') {
                                        std::string kk;
                                        if (!js.ParseString(kk)) break;
                                        js.Consume(':');
                                        if (kk == "t") { double d = 0; js.ParseNumber(d); kf.time = static_cast<float>(d); }
                                        else if (kk == "interp") { double d = 2; js.ParseNumber(d); kf.interp = static_cast<KeyInterpMode>(static_cast<int>(d)); }
                                        else if (kk == "inTan") { double d = 0; js.ParseNumber(d); kf.inTangent = static_cast<float>(d); }
                                        else if (kk == "outTan") { double d = 0; js.ParseNumber(d); kf.outTangent = static_cast<float>(d); }
                                        else if (kk == "v") {
                                            if (js.Consume('[')) {
                                                for (int c = 0; c < 4; ++c) {
                                                    double d = 0; js.ParseNumber(d); kf.value[c] = static_cast<float>(d);
                                                    js.Consume(',');
                                                }
                                                js.Consume(']');
                                            }
                                        } else js.SkipValue();
                                        js.Consume(',');
                                    }
                                    js.Consume('}');
                                    tr.keyframes.push_back(kf);
                                    js.Consume(',');
                                }
                                js.Consume(']');
                            }
                        } else js.SkipValue();
                        js.Consume(',');
                    }
                    js.Consume('}');
                    tr.sortKeyframes();
                    loaded.tracks.push_back(std::move(tr));
                    js.Consume(',');
                }
                js.Consume(']');
            }
        } else {
            js.SkipValue();
        }
        js.Consume(',');
    }

    *this = std::move(loaded);
    return true;
}

// =========================================================================
// AnimationController
// =========================================================================

AnimationController::AnimationController() {
    AnimationClip def{};
    def.name = "MainSequence";
    def.duration = 4.0f;
    def.fps = 30.0f;
    def.loop = true;
    def.playOnStart = false;
    clips.push_back(std::move(def));
}

AnimationClip& AnimationController::getActiveClip() {
    if (clips.empty()) clips.emplace_back();
    activeClipIndex = std::clamp(activeClipIndex, 0, static_cast<int>(clips.size()) - 1);
    return clips[activeClipIndex];
}

const AnimationClip& AnimationController::getActiveClip() const {
    return clips[std::clamp(activeClipIndex, 0, static_cast<int>(clips.size()) - 1)];
}

void AnimationController::setActiveClipIndex(int idx) {
    if (clips.empty()) return;
    activeClipIndex = std::clamp(idx, 0, static_cast<int>(clips.size()) - 1);
    const auto& c = clips[activeClipIndex];
    currentTime = std::clamp(currentTime, c.getEffectiveStart(), c.getEffectiveEnd());
}

bool AnimationController::playClipByName(const std::string& clipName, float crossFadeSec) {
    for (int i = 0; i < static_cast<int>(clips.size()); ++i) {
        if (clips[i].name == clipName) {
            if (i != activeClipIndex && crossFadeSec > 0.001f) {
                prevClipIndex = activeClipIndex;
                prevClipTime  = currentTime;
                blendDuration = crossFadeSec;
                blendElapsed  = 0.0f;
            } else {
                prevClipIndex = -1;
            }
            activeClipIndex = i;
            currentTime = clips[i].getEffectiveStart();
            isPlaying = true;
            return true;
        }
    }
    return false;
}

void AnimationController::stopPlayback() {
    isPlaying = false;
    currentTime = clips.empty() ? 0.0f : getActiveClip().getEffectiveStart();
    prevClipIndex = -1;
}

void AnimationController::setTime(float t) {
    auto& clip = getActiveClip();
    currentTime = std::clamp(t, 0.0f, std::max(0.1f, clip.duration));
}

void AnimationController::decomposeTRS(const glm::mat4& m, glm::vec3& outPos, glm::vec3& outEulerDeg, glm::vec3& outScale) {
    outPos = glm::vec3(m[3]);
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    outScale.x = std::max(0.001f, glm::length(c0));
    outScale.y = std::max(0.001f, glm::length(c1));
    outScale.z = std::max(0.001f, glm::length(c2));
    glm::mat3 rotMat(c0 / outScale.x, c1 / outScale.y, c2 / outScale.z);
    if (glm::determinant(rotMat) < 0.0f) rotMat[0] = -rotMat[0];
    glm::quat q = glm::normalize(glm::quat_cast(rotMat));
    outEulerDeg = glm::degrees(glm::eulerAngles(q));
}

glm::mat4 AnimationController::composeTRS(const glm::vec3& pos, const glm::vec3& eulerDeg, const glm::vec3& scale) {
    glm::quat q = glm::quat(glm::radians(eulerDeg));
    return glm::translate(glm::mat4(1.0f), pos)
         * glm::mat4_cast(q)
         * glm::scale(glm::mat4(1.0f), glm::max(scale, glm::vec3(0.001f)));
}

int AnimationController::findActorIndex(const std::vector<GameObject>& objects, uint64_t uuid, const std::string& name) {
    if (uuid != 0) {
        for (size_t i = 0; i < objects.size(); ++i) {
            if (objects[i].uuid == uuid) return static_cast<int>(i);
        }
    }
    if (!name.empty()) {
        for (size_t i = 0; i < objects.size(); ++i) {
            if (objects[i].name == name) return static_cast<int>(i);
        }
    }
    return -1;
}

void AnimationController::applyClipSample(
    const AnimationClip& clip,
    float timeSec,
    std::vector<GameObject>& objects,
    Camera& camera,
    float weight
) {
    if ((clip.tracks.empty() && clip.boneTracks.empty()) || weight <= 0.0f) return;

    // [FIX-42] Drive GPU-skinned rigged characters directly when clip carries baked skeletal BoneKeyTracks!
    if (!clip.boneTracks.empty()) {
        for (auto& obj : objects) {
            if (obj.visible && obj.skeleton.enabled && !obj.skeleton.bones.empty()) {
                SkeletonSystem::EvaluateBoneClip(obj, clip, timeSec, true, weight, nullptr);
            }
        }
    }
    if (clip.tracks.empty()) return;

    struct PendingTRS {
        bool hasPos = false, hasRot = false, hasScale = false;
        glm::vec3 pos{0.0f}, rot{0.0f}, scale{1.0f};
    };
    std::unordered_map<int, PendingTRS> trsMap;

    for (const auto& tr : clip.tracks) {
        if (tr.muted || tr.keyframes.empty()) continue;
        glm::vec4 v = tr.evaluate(timeSec);

        if (tr.property == AnimPropertyType::CameraPosition) {
            camera.position = glm::mix(camera.position, glm::vec3(v.x, v.y, v.z), weight);
            continue;
        }
        if (tr.property == AnimPropertyType::CameraFOV) {
            camera.fovDegrees = glm::mix(camera.fovDegrees, std::clamp(v.x, 20.0f, 110.0f), weight);
            continue;
        }

        int idx = findActorIndex(objects, tr.actorUuid, tr.actorName);
        if (idx < 0) continue;

        auto& obj = objects[idx];
        if (tr.property == AnimPropertyType::Position) {
            trsMap[idx].hasPos = true;
            trsMap[idx].pos = glm::vec3(v.x, v.y, v.z);
        } else if (tr.property == AnimPropertyType::Rotation) {
            trsMap[idx].hasRot = true;
            trsMap[idx].rot = glm::vec3(v.x, v.y, v.z);
        } else if (tr.property == AnimPropertyType::Scale) {
            trsMap[idx].hasScale = true;
            trsMap[idx].scale = glm::vec3(v.x, v.y, v.z);
        } else if (tr.property == AnimPropertyType::Color) {
            glm::vec4 target(std::clamp(v.x, 0.0f, 1.0f), std::clamp(v.y, 0.0f, 1.0f), std::clamp(v.z, 0.0f, 1.0f), 1.0f);
            obj.color = glm::mix(obj.color, target, weight);
        } else if (tr.property == AnimPropertyType::Emissive) {
            obj.emissive = glm::mix(obj.emissive, std::max(0.0f, v.x), weight);
        } else if (tr.property == AnimPropertyType::LightIntensity) {
            obj.lightIntensity = glm::mix(obj.lightIntensity, std::max(0.0f, v.x), weight);
        }
    }

    for (const auto& [idx, p] : trsMap) {
        auto& obj = objects[idx];
        glm::vec3 curPos, curRot, curScale;
        decomposeTRS(obj.model, curPos, curRot, curScale);
        glm::vec3 finPos   = p.hasPos   ? glm::mix(curPos, p.pos, weight)     : curPos;
        glm::vec3 finRot   = p.hasRot   ? glm::mix(curRot, p.rot, weight)     : curRot;
        glm::vec3 finScale = p.hasScale ? glm::mix(curScale, p.scale, weight) : curScale;
        obj.model      = composeTRS(finPos, finRot, finScale);
        obj.localModel = obj.model;
    }
}

void AnimationController::evaluateAtTime(float timeSec, std::vector<GameObject>& objects, Camera& camera) {
    applyClipSample(getActiveClip(), timeSec, objects, camera, 1.0f);
}

void AnimationController::update(float deltaTime, std::vector<GameObject>& objects, Camera& camera) {
    if (!isPlaying || clips.empty()) return;

    auto& clip = getActiveClip();
    const float tStart = clip.getEffectiveStart();
    const float tEnd   = clip.getEffectiveEnd();
    const float tSpan  = std::max(0.05f, tEnd - tStart);
    const float speed  = std::clamp(clip.playbackSpeed, 0.1f, 3.0f);

    if (currentTime < tStart) currentTime = tStart;
    /* [OLD CODE]
    currentTime += std::max(0.0f, deltaTime);
    if (currentTime > clip.duration) {
        if (clip.loop) {
            currentTime = std::fmod(currentTime, std::max(0.1f, clip.duration));
        } else {
            currentTime = clip.duration;
            isPlaying = false;
        }
    }
    */
    // [FIX-16] Respect Unity-style [trimStart .. trimEnd], playbackSpeed & per-clip loop toggle
    currentTime += std::max(0.0f, deltaTime) * speed;
    if (currentTime > tEnd) {
        if (clip.loop) {
            currentTime = tStart + std::fmod(currentTime - tStart, tSpan);
        } else {
            currentTime = tEnd;
            isPlaying = false;
        }
    }

    if (prevClipIndex >= 0 && prevClipIndex < static_cast<int>(clips.size()) && blendDuration > 0.001f) {
        blendElapsed += deltaTime;
        prevClipTime += deltaTime * std::clamp(clips[prevClipIndex].playbackSpeed, 0.1f, 3.0f);
        float alpha = std::clamp(blendElapsed / blendDuration, 0.0f, 1.0f);
        applyClipSample(clips[prevClipIndex], prevClipTime, objects, camera, 1.0f);
        applyClipSample(clip, currentTime, objects, camera, alpha);
        if (alpha >= 1.0f) prevClipIndex = -1;
    } else {
        applyClipSample(clip, currentTime, objects, camera, 1.0f);
    }
}

int AnimationController::recordActorTransformAndColor(
    const GameObject& obj,
    float timeSec,
    bool recPos,
    bool recRot,
    bool recScale,
    bool recColor,
    KeyInterpMode interp
) {
    auto& clip = getActiveClip();
    glm::vec3 pos, rot, sc;
    decomposeTRS(obj.model, pos, rot, sc);
    int recorded = 0;
    if (recPos) {
        clip.getOrCreateTrack(obj.uuid, obj.name, AnimPropertyType::Position)
            .setOrInsertKeyframe(timeSec, glm::vec4(pos, 1.0f), interp);
        ++recorded;
    }
    if (recRot) {
        clip.getOrCreateTrack(obj.uuid, obj.name, AnimPropertyType::Rotation)
            .setOrInsertKeyframe(timeSec, glm::vec4(rot, 0.0f), interp);
        ++recorded;
    }
    if (recScale) {
        clip.getOrCreateTrack(obj.uuid, obj.name, AnimPropertyType::Scale)
            .setOrInsertKeyframe(timeSec, glm::vec4(sc, 1.0f), interp);
        ++recorded;
    }
    if (recColor) {
        clip.getOrCreateTrack(obj.uuid, obj.name, AnimPropertyType::Color)
            .setOrInsertKeyframe(timeSec, obj.color, interp);
        ++recorded;
    }
    if (timeSec > clip.duration) clip.duration = std::ceil(timeSec);
    return recorded;
}

void AnimationController::recordCameraKey(const Camera& cam, float timeSec, KeyInterpMode interp) {
    auto& clip = getActiveClip();
    clip.getOrCreateTrack(0, "Main Camera", AnimPropertyType::CameraPosition)
        .setOrInsertKeyframe(timeSec, glm::vec4(cam.position, 1.0f), interp);
    clip.getOrCreateTrack(0, "Main Camera", AnimPropertyType::CameraFOV)
        .setOrInsertKeyframe(timeSec, glm::vec4(cam.fovDegrees, 0.0f, 0.0f, 0.0f), interp);
    if (timeSec > clip.duration) clip.duration = std::ceil(timeSec);
}

void AnimationController::buildDemoShowcaseClip(const std::vector<GameObject>& objects) {
    AnimationClip clip{};
    clip.name        = "ShowcaseTurntable";
    clip.duration    = 4.0f;
    clip.fps         = 30.0f;
    clip.loop        = true;
    clip.playOnStart = true;

    const GameObject* target = (objects.size() > 1) ? &objects[1] : (objects.empty() ? nullptr : &objects[0]);
    if (target) {
        glm::vec3 pos, rot, sc;
        decomposeTRS(target->model, pos, rot, sc);

        auto& posTr = clip.getOrCreateTrack(target->uuid, target->name, AnimPropertyType::Position);
        posTr.setOrInsertKeyframe(0.0f, glm::vec4(pos.x, pos.y, pos.z, 1.0f), KeyInterpMode::EaseInOut);
        posTr.setOrInsertKeyframe(1.0f, glm::vec4(pos.x, pos.y, pos.z + 1.35f, 1.0f), KeyInterpMode::CubicBezier, 0.25f, 0.25f);
        posTr.setOrInsertKeyframe(2.0f, glm::vec4(pos.x + 1.1f, pos.y, pos.z + 0.65f, 1.0f), KeyInterpMode::EaseInOut);
        posTr.setOrInsertKeyframe(3.0f, glm::vec4(pos.x - 1.1f, pos.y, pos.z + 0.95f, 1.0f), KeyInterpMode::EaseInOut);
        posTr.setOrInsertKeyframe(4.0f, glm::vec4(pos.x, pos.y, pos.z, 1.0f), KeyInterpMode::EaseInOut);

        auto& rotTr = clip.getOrCreateTrack(target->uuid, target->name, AnimPropertyType::Rotation);
        rotTr.setOrInsertKeyframe(0.0f, glm::vec4(0.0f, 0.0f, 0.0f, 0.0f), KeyInterpMode::Linear);
        rotTr.setOrInsertKeyframe(2.0f, glm::vec4(15.0f, 10.0f, 180.0f, 0.0f), KeyInterpMode::Linear);
        rotTr.setOrInsertKeyframe(4.0f, glm::vec4(0.0f, 0.0f, 360.0f, 0.0f), KeyInterpMode::Linear);

        auto& colTr = clip.getOrCreateTrack(target->uuid, target->name, AnimPropertyType::Color);
        colTr.setOrInsertKeyframe(0.0f, glm::vec4(0.84f, 0.68f, 0.22f, 1.0f), KeyInterpMode::EaseInOut);
        colTr.setOrInsertKeyframe(2.0f, glm::vec4(0.24f, 0.72f, 0.95f, 1.0f), KeyInterpMode::EaseInOut);
        colTr.setOrInsertKeyframe(4.0f, glm::vec4(0.84f, 0.68f, 0.22f, 1.0f), KeyInterpMode::EaseInOut);

        auto& emiTr = clip.getOrCreateTrack(target->uuid, target->name, AnimPropertyType::Emissive);
        emiTr.setOrInsertKeyframe(0.0f, glm::vec4(0.15f, 0, 0, 0), KeyInterpMode::EaseInOut);
        emiTr.setOrInsertKeyframe(2.0f, glm::vec4(2.40f, 0, 0, 0), KeyInterpMode::EaseInOut);
        emiTr.setOrInsertKeyframe(4.0f, glm::vec4(0.15f, 0, 0, 0), KeyInterpMode::EaseInOut);
    }

    // Replace active clip or append
    if (!clips.empty() && clips[activeClipIndex].tracks.empty()) {
        clips[activeClipIndex] = std::move(clip);
    } else {
        clips.push_back(std::move(clip));
        activeClipIndex = static_cast<int>(clips.size()) - 1;
    }
    currentTime = 0.0f;
}

int AnimationController::importClipFromFile(const std::string& filepath, std::string* outClipName) {
    if (filepath.empty()) return -1;
    std::error_code ec;
    if (!fs::exists(filepath, ec)) return -1;

    std::string ext = fs::path(filepath).extension().string();
    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::string stem = fs::path(filepath).stem().string();
    if (stem.empty()) stem = "ImportedAnim";

    auto makeUniqueClipName = [&](const std::string& base) -> std::string {
        std::string cand = base.empty() ? stem : base;
        auto exists = [&](const std::string& nm) {
            for (const auto& c : clips) if (c.name == nm) return true;
            return false;
        };
        if (!exists(cand)) return cand;
        for (int s = 2; s < 999; ++s) {
            std::string alt = cand + "_" + std::to_string(s);
            if (!exists(alt)) return alt;
        }
        return cand;
    };

    if (ext == ".canim") {
        AnimationClip loaded{};
        Cogent::Resources::BinaryAssetStats binStats{};
        bool loadedBin = Cogent::Resources::LoadCAnimBinaryMapped(filepath, loaded, &binStats);
        if (!loadedBin && !loaded.loadFromFile(filepath)) return -1;
        loaded.name = makeUniqueClipName(loaded.name.empty() ? stem : loaded.name);
        loaded.sourceFilePath = filepath;
        clips.push_back(std::move(loaded));
        int idx = static_cast<int>(clips.size()) - 1;
        if (outClipName) *outClipName = clips[idx].name;
        if (loadedBin) {
            char lbuf[256];
            snprintf(lbuf, sizeof(lbuf),
                "AnimationController: Loaded binary .canim '%s' via mmap (%.2f ms, %llu B, CRC=0x%08X, tracks=%zu)",
                clips[idx].name.c_str(), binStats.ioTimeMs,
                static_cast<unsigned long long>(binStats.packedBytes), binStats.crc32,
                clips[idx].boneTracks.size());
            LOG_INFO(std::string(lbuf));
        } else {
            LOG_INFO("AnimationController: Imported text .canim clip '" + clips[idx].name + "' from " + filepath);
        }
        return idx;
    }

    if (ext == ".fbx") {
        /* [OLD CODE - Fix-40 metadata-only FBX loader without ufbx_bake_anim keyframe extraction]
        ufbx_load_opts opts{};
        opts.ignore_geometry = true; // Fast animation-only load!
        opts.ignore_embedded = true;
        ...
        */
        // [FIX-42 / FIX-47] Full Z-up Meter-Scaled FBX Animation Baking via ufbx_bake_anim()!
        ufbx_load_opts opts{};
        opts.target_axes        = ufbx_axes_right_handed_z_up;
        opts.target_unit_meters = 1.0f;
        // [FIX-47] Bake space & unit conversion directly into nodes/baked tracks (fixes 100x cm root_node launch!)
        opts.space_conversion   = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
        opts.ignore_geometry    = true;
        opts.ignore_embedded    = true;
        ufbx_error err{};
        ufbx_scene* scene = ufbx_load_file(filepath.c_str(), &opts, &err);
        if (!scene) {
            LOG_WARN("AnimationController: ufbx failed to read animation from " + filepath);
            return -1;
        }

        // Estimate source skeleton height (Z-up) for proportional cross-rig Pelvis translation scaling
        float minNodeZ = 1e20f, maxNodeZ = -1e20f;
        for (size_t ni = 0; ni < scene->nodes.count; ++ni) {
            const ufbx_node* n = scene->nodes.data[ni];
            if (!n || n->is_root) continue;
            float nz = static_cast<float>(n->node_to_world.m23);
            minNodeZ = std::min(minNodeZ, nz);
            maxNodeZ = std::max(maxNodeZ, nz);
        }
        float rawSpanZ = maxNodeZ - minNodeZ;
        if (rawSpanZ > 20.0f) rawSpanZ *= 0.01f; // [FIX-47] Guard against raw cm authored nodes
        float estSrcHeight = (rawSpanZ > 0.20f) ? std::clamp(rawSpanZ, 0.4f, 4.5f) : 1.75f;

        auto bakeFbxStack = [&](const ufbx_anim* anim, const std::string& stackName, double rawDur) -> int {
            AnimationClip c{};
            c.name                 = makeUniqueClipName(stackName);
            c.fps                  = (scene->settings.frames_per_second > 1.0) ? static_cast<float>(scene->settings.frames_per_second) : 30.0f;
            c.duration             = (rawDur > 0.05) ? static_cast<float>(rawDur) : 2.0f;
            c.loop                 = true;
            c.sourceFilePath       = filepath;
            c.sourceSkeletonHeight = estSrcHeight;

            if (anim) {
                ufbx_bake_opts bOpts{};
                bOpts.trim_start_time     = true;
                bOpts.resample_rate       = std::clamp(static_cast<double>(c.fps), 24.0, 60.0);
                bOpts.minimum_sample_rate = 24.0;
                bOpts.maximum_sample_rate = 60.0;
                ufbx_error bErr{};
                ufbx_baked_anim* baked = ufbx_bake_anim(scene, anim, &bOpts, &bErr);
                if (baked) {
                    double bakedSpan = baked->playback_duration;
                    if (bakedSpan > 0.05) c.duration = static_cast<float>(bakedSpan);
                    c.boneTracks.reserve(baked->nodes.count);

                    for (size_t bni = 0; bni < baked->nodes.count; ++bni) {
                        const ufbx_baked_node& bn = baked->nodes.data[bni];
                        if (bn.typed_id >= scene->nodes.count) continue;
                        const ufbx_node* node = scene->nodes.data[bn.typed_id];
                        if (!node || node->is_root || node->name.length == 0) continue;

                        BoneKeyTrack tr{};
                        tr.boneName       = std::string(node->name.data, node->name.length);
                        tr.bindLocalPos   = glm::vec3(
                            static_cast<float>(node->local_transform.translation.x),
                            static_cast<float>(node->local_transform.translation.y),
                            static_cast<float>(node->local_transform.translation.z));
                        tr.bindLocalRot   = glm::normalize(glm::quat(
                            static_cast<float>(node->local_transform.rotation.w),
                            static_cast<float>(node->local_transform.rotation.x),
                            static_cast<float>(node->local_transform.rotation.y),
                            static_cast<float>(node->local_transform.rotation.z)));
                        tr.bindLocalScale = glm::vec3(
                            static_cast<float>(node->local_transform.scale.x),
                            static_cast<float>(node->local_transform.scale.y),
                            static_cast<float>(node->local_transform.scale.z));

                        glm::mat3 wMat3(
                            glm::vec3(static_cast<float>(node->node_to_world.m00), static_cast<float>(node->node_to_world.m10), static_cast<float>(node->node_to_world.m20)),
                            glm::vec3(static_cast<float>(node->node_to_world.m01), static_cast<float>(node->node_to_world.m11), static_cast<float>(node->node_to_world.m21)),
                            glm::vec3(static_cast<float>(node->node_to_world.m02), static_cast<float>(node->node_to_world.m12), static_cast<float>(node->node_to_world.m22)));
                        tr.bindWorldRot = ExtractUnitQuatFromMat3(wMat3);
                        tr.bindWorldPos = glm::vec3(
                            static_cast<float>(node->node_to_world.m03),
                            static_cast<float>(node->node_to_world.m13),
                            static_cast<float>(node->node_to_world.m23));
                        // [FIX-47] Capture ancestor parent world scale (e.g. Mixamo/Blender Armature 0.01 cm->m scale)
                        // so Hips translation delta is converted accurately to world meters!
                        glm::vec3 parentScale(1.0f);
                        if (node->parent) {
                            const ufbx_matrix& pm = node->parent->node_to_world;
                            float sx = glm::length(glm::vec3(static_cast<float>(pm.m00), static_cast<float>(pm.m10), static_cast<float>(pm.m20)));
                            float sy = glm::length(glm::vec3(static_cast<float>(pm.m01), static_cast<float>(pm.m11), static_cast<float>(pm.m21)));
                            float sz = glm::length(glm::vec3(static_cast<float>(pm.m02), static_cast<float>(pm.m12), static_cast<float>(pm.m22)));
                            if (sx > 1e-5f && sy > 1e-5f && sz > 1e-5f && std::isfinite(sx) && std::isfinite(sy) && std::isfinite(sz)) {
                                parentScale = glm::vec3(sx, sy, sz);
                            }
                        }
                        tr.bindParentWorldScale = parentScale;
                        tr.hasBindPose          = true;

                        tr.posKeys.reserve(bn.translation_keys.count);
                        for (size_t k = 0; k < bn.translation_keys.count; ++k) {
                            const auto& tk = bn.translation_keys.data[k];
                            tr.posKeys.push_back({ static_cast<float>(tk.time),
                                glm::vec3(static_cast<float>(tk.value.x), static_cast<float>(tk.value.y), static_cast<float>(tk.value.z)) });
                        }
                        tr.rotKeys.reserve(bn.rotation_keys.count);
                        for (size_t k = 0; k < bn.rotation_keys.count; ++k) {
                            const auto& rk = bn.rotation_keys.data[k];
                            glm::quat q(static_cast<float>(rk.value.w), static_cast<float>(rk.value.x),
                                        static_cast<float>(rk.value.y), static_cast<float>(rk.value.z));
                            tr.rotKeys.push_back({ static_cast<float>(rk.time), glm::normalize(q) });
                        }
                        tr.scaleKeys.reserve(bn.scale_keys.count);
                        for (size_t k = 0; k < bn.scale_keys.count; ++k) {
                            const auto& sk = bn.scale_keys.data[k];
                            tr.scaleKeys.push_back({ static_cast<float>(sk.time),
                                glm::vec3(static_cast<float>(sk.value.x), static_cast<float>(sk.value.y), static_cast<float>(sk.value.z)) });
                        }

                        if (!tr.posKeys.empty() || !tr.rotKeys.empty() || !tr.scaleKeys.empty()) {
                            c.boneTracks.push_back(std::move(tr));
                        }
                    }
                    ufbx_free_baked_anim(baked);
                }
            }

            clips.push_back(std::move(c));
            return static_cast<int>(clips.size()) - 1;
        };

        int firstAdded = -1;
        if (scene->anim_stacks.count > 0) {
            for (size_t i = 0; i < scene->anim_stacks.count; ++i) {
                const ufbx_anim_stack* st = scene->anim_stacks.data[i];
                if (!st) continue;
                std::string rawName = (st->name.length > 0) ? std::string(st->name.data, st->name.length) : stem;
                std::string lowRaw = rawName;
                for (char& ch : lowRaw) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                // [FIX-103] Replace generic exporter stack names (Mixamo, Take 001, Scene, Default, Armature|...) with clean filename stem!
                auto isGenericStackName = [](const std::string& low) {
                    return low.empty() ||
                           low.find("mixamo") != std::string::npos ||
                           low == "take 001" || low == "take_001" || low == "animstack" ||
                           low == "scene" || low == "default" || low == "animation" ||
                           low == "anim_0" || low == "cinematic" || low.rfind("armature|", 0) == 0;
                };
                if (isGenericStackName(lowRaw)) {
                    rawName = (scene->anim_stacks.count == 1) ? stem : (stem + "_" + std::to_string(i + 1));
                }
                int idx = bakeFbxStack(st->anim, rawName, st->time_end - st->time_begin);
                if (firstAdded < 0) firstAdded = idx;
            }
        } else {
            firstAdded = bakeFbxStack(scene->anim, stem, 2.0);
        }
        ufbx_free_scene(scene);
        if (firstAdded >= 0) {
            if (outClipName) *outClipName = clips[firstAdded].name;
            LOG_INFO("AnimationController: Baked FBX clip '" + clips[firstAdded].name
                + "' (dur=" + std::to_string(clips[firstAdded].duration) + "s, boneTracks="
                + std::to_string(clips[firstAdded].boneTracks.size()) + ") from " + filepath);
        }
        return firstAdded;
    }

    if (ext == ".gltf" || ext == ".glb") {
        cgltf_options opts{};
        cgltf_data* data = nullptr;
        if (cgltf_parse_file(&opts, filepath.c_str(), &data) != cgltf_result_success || !data) {
            LOG_WARN("AnimationController: cgltf failed to read animation from " + filepath);
            return -1;
        }
        // [FIX-42] Load glTF/GLB binary buffers so animation keyframes can be read!
        cgltf_load_buffers(&opts, data, filepath.c_str());

        const glm::mat4 yUpToZUpMat(
            1.0f,  0.0f, 0.0f, 0.0f,
            0.0f,  0.0f, 1.0f, 0.0f,
            0.0f, -1.0f, 0.0f, 0.0f,
            0.0f,  0.0f, 0.0f, 1.0f
        ); // Maps (x, y, z) -> (x, -z, y)
        const glm::mat4 zUpToYUpMat = glm::transpose(yUpToZUpMat);
        auto convPosYToZ = [](const glm::vec3& v) -> glm::vec3 { return glm::vec3(v.x, -v.z, v.y); };
        auto convQuatYToZ = [&](const glm::quat& qY) -> glm::quat {
            glm::mat4 zRot = yUpToZUpMat * glm::mat4_cast(glm::normalize(qY)) * zUpToYUpMat;
            return ExtractUnitQuatFromMat3(glm::mat3(zRot));
        };
        auto convScaleYToZ = [](const glm::vec3& s) -> glm::vec3 {
            return glm::vec3(std::max(0.001f, s.x), std::max(0.001f, s.z), std::max(0.001f, s.y));
        };

        float minNodeZ = 1e20f, maxNodeZ = -1e20f;
        for (cgltf_size ni = 0; ni < data->nodes_count; ++ni) {
            cgltf_float wm[16] = {};
            cgltf_node_transform_world(&data->nodes[ni], wm);
            glm::mat4 zMat = yUpToZUpMat * glm::make_mat4(wm) * zUpToYUpMat;
            minNodeZ = std::min(minNodeZ, zMat[3].z);
            maxNodeZ = std::max(maxNodeZ, zMat[3].z);
        }
        float estSrcHeight = (maxNodeZ > minNodeZ + 0.20f) ? std::clamp(maxNodeZ - minNodeZ, 0.4f, 4.5f) : 1.75f;

        int firstAdded = -1;
        if (data->animations_count > 0) {
            for (cgltf_size i = 0; i < data->animations_count; ++i) {
                const cgltf_animation& anim = data->animations[i];
                std::string rawName = (anim.name && anim.name[0]) ? std::string(anim.name) : std::string{};
                std::string lowRaw = rawName;
                for (char& ch : lowRaw) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lowRaw.empty() || lowRaw.find("mixamo") != std::string::npos ||
                    lowRaw == "take 001" || lowRaw == "take_001" || lowRaw == "scene" ||
                    lowRaw == "default" || lowRaw == "animation" || lowRaw == "anim_0") {
                    rawName = (data->animations_count == 1) ? stem : (stem + "_" + std::to_string(i + 1));
                }

                float maxDur = 0.0f;
                std::unordered_map<const cgltf_node*, size_t> nodeToTrack;
                AnimationClip c{};
                c.name                 = makeUniqueClipName(rawName);
                c.fps                  = 30.0f;
                c.loop                 = true;
                c.sourceFilePath       = filepath;
                c.sourceSkeletonHeight = estSrcHeight;

                auto getOrCreateBoneTrack = [&](const cgltf_node* node) -> BoneKeyTrack& {
                    auto it = nodeToTrack.find(node);
                    if (it != nodeToTrack.end()) return c.boneTracks[it->second];
                    BoneKeyTrack tr{};
                    tr.boneName = (node->name && node->name[0]) ? std::string(node->name)
                                : ("Node_" + std::to_string(c.boneTracks.size()));
                    glm::vec3 lPos(0.0f), lScl(1.0f);
                    glm::quat lRot(1.0f, 0.0f, 0.0f, 0.0f);
                    if (node->has_translation) lPos = glm::vec3(node->translation[0], node->translation[1], node->translation[2]);
                    if (node->has_rotation)    lRot = glm::normalize(glm::quat(node->rotation[3], node->rotation[0], node->rotation[1], node->rotation[2]));
                    if (node->has_scale)       lScl = glm::vec3(node->scale[0], node->scale[1], node->scale[2]);
                    else if (node->has_matrix) {
                        glm::mat4 lm = glm::make_mat4(node->matrix);
                        lPos = glm::vec3(lm[3]);
                        lScl = glm::vec3(glm::length(glm::vec3(lm[0])), glm::length(glm::vec3(lm[1])), glm::length(glm::vec3(lm[2])));
                        lRot = ExtractUnitQuatFromMat3(glm::mat3(lm));
                    }
                    tr.bindLocalPos   = convPosYToZ(lPos);
                    tr.bindLocalRot   = convQuatYToZ(lRot);
                    tr.bindLocalScale = convScaleYToZ(lScl);

                    cgltf_float wm[16] = {};
                    cgltf_node_transform_world(node, wm);
                    glm::mat4 zWorld = yUpToZUpMat * glm::make_mat4(wm) * zUpToYUpMat;
                    tr.bindWorldRot = ExtractUnitQuatFromMat3(glm::mat3(zWorld));
                    tr.bindWorldPos = glm::vec3(zWorld[3]);
                    tr.hasBindPose  = true;

                    size_t idx = c.boneTracks.size();
                    nodeToTrack[node] = idx;
                    c.boneTracks.push_back(std::move(tr));
                    return c.boneTracks[idx];
                };

                for (cgltf_size ci = 0; ci < anim.channels_count; ++ci) {
                    const cgltf_animation_channel& ch = anim.channels[ci];
                    if (!ch.target_node || !ch.sampler || !ch.sampler->input || !ch.sampler->output) continue;
                    const cgltf_accessor* inp = ch.sampler->input;
                    const cgltf_accessor* out = ch.sampler->output;
                    if (!inp->buffer_view || !out->buffer_view) continue;

                    const cgltf_size keyCount = inp->count;
                    const bool isCubic = (ch.sampler->interpolation == cgltf_interpolation_type_cubic_spline);
                    BoneKeyTrack& tr = getOrCreateBoneTrack(ch.target_node);

                    for (cgltf_size k = 0; k < keyCount; ++k) {
                        cgltf_float tVal = 0.0f;
                        if (!cgltf_accessor_read_float(inp, k, &tVal, 1)) continue;
                        if (tVal > maxDur) maxDur = tVal;
                        cgltf_size outIdx = isCubic ? (k * 3 + 1) : k;
                        if (outIdx >= out->count) continue;

                        if (ch.target_path == cgltf_animation_path_type_translation) {
                            cgltf_float v[3] = { 0, 0, 0 };
                            if (cgltf_accessor_read_float(out, outIdx, v, 3)) {
                                tr.posKeys.push_back({ tVal, convPosYToZ(glm::vec3(v[0], v[1], v[2])) });
                            }
                        } else if (ch.target_path == cgltf_animation_path_type_rotation) {
                            cgltf_float v[4] = { 0, 0, 0, 1 };
                            if (cgltf_accessor_read_float(out, outIdx, v, 4)) {
                                glm::quat qY(v[3], v[0], v[1], v[2]);
                                tr.rotKeys.push_back({ tVal, convQuatYToZ(qY) });
                            }
                        } else if (ch.target_path == cgltf_animation_path_type_scale) {
                            cgltf_float v[3] = { 1, 1, 1 };
                            if (cgltf_accessor_read_float(out, outIdx, v, 3)) {
                                tr.scaleKeys.push_back({ tVal, convScaleYToZ(glm::vec3(v[0], v[1], v[2])) });
                            }
                        }
                    }
                }

                c.duration = (maxDur > 0.05f) ? maxDur : 2.0f;
                clips.push_back(std::move(c));
                if (firstAdded < 0) firstAdded = static_cast<int>(clips.size()) - 1;
            }
        } else {
            AnimationClip c{};
            c.name                 = makeUniqueClipName(stem);
            c.duration             = 2.0f;
            c.fps                  = 30.0f;
            c.loop                 = true;
            c.sourceFilePath       = filepath;
            c.sourceSkeletonHeight = estSrcHeight;
            clips.push_back(std::move(c));
            firstAdded = static_cast<int>(clips.size()) - 1;
        }
        cgltf_free(data);
        if (firstAdded >= 0) {
            if (outClipName) *outClipName = clips[firstAdded].name;
            LOG_INFO("AnimationController: Baked glTF clip '" + clips[firstAdded].name
                + "' (dur=" + std::to_string(clips[firstAdded].duration) + "s, boneTracks="
                + std::to_string(clips[firstAdded].boneTracks.size()) + ") from " + filepath);
        }
        return firstAdded;
    }

    return -1;
}

// ============================================================================
// [FIX-103] Batch Multi-File & Folder Animation Importer
// ============================================================================
AnimationController::BatchImportResult AnimationController::importClipsFromFiles(
    const std::vector<std::string>& filepaths,
    bool skipDuplicateSourcePaths)
{
    BatchImportResult res{};
    res.totalAttempted = static_cast<int>(filepaths.size());
    if (filepaths.empty()) return res;

    auto normKey = [](const std::string& p) -> std::string {
        std::error_code ec;
        fs::path cp = fs::weakly_canonical(fs::path(p), ec);
        std::string s = ec ? p : cp.string();
        for (char& c : s) {
            if (c == '/') c = '\\';
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        return s;
    };

    std::unordered_map<std::string, int> existingSources;
    if (skipDuplicateSourcePaths) {
        for (size_t i = 0; i < clips.size(); ++i) {
            if (!clips[i].sourceFilePath.empty()) {
                existingSources[normKey(clips[i].sourceFilePath)] = static_cast<int>(i);
            }
        }
    }

    for (const auto& fp : filepaths) {
        if (fp.empty()) { ++res.skippedCount; continue; }
        std::string ext = fs::path(fp).extension().string();
        for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (ext != ".fbx" && ext != ".gltf" && ext != ".glb" && ext != ".canim") {
            ++res.skippedCount;
            continue;
        }
        const std::string key = normKey(fp);
        if (skipDuplicateSourcePaths && existingSources.find(key) != existingSources.end()) {
            ++res.skippedCount;
            continue;
        }
        std::string importedName;
        int idx = importClipFromFile(fp, &importedName);
        if (idx >= 0) {
            existingSources[key] = idx;
            ++res.importedCount;
            if (res.firstAddedIdx < 0) res.firstAddedIdx = idx;
            res.lastAddedIdx = idx;
            res.importedIndices.push_back(idx);
            res.importedNames.push_back(importedName);
        } else {
            ++res.failedCount;
        }
    }

    LOG_INFO("AnimationController: Batch import complete (Attempted=" + std::to_string(res.totalAttempted) +
             ", Imported=" + std::to_string(res.importedCount) +
             ", Skipped=" + std::to_string(res.skippedCount) +
             ", Failed=" + std::to_string(res.failedCount) + ")");
    return res;
}

AnimationController::BatchImportResult AnimationController::importClipsFromFolder(
    const std::string& folderPath,
    bool recursive,
    bool skipDuplicateSourcePaths)
{
    std::vector<std::string> files;
    std::error_code ec;
    fs::path root(folderPath);
    if (!fs::exists(root, ec) || !fs::is_directory(root, ec)) {
        return BatchImportResult{};
    }
    auto isAnimExt = [](const fs::path& p) {
        std::string e = p.extension().string();
        for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return e == ".fbx" || e == ".gltf" || e == ".glb" || e == ".canim";
    };
    if (recursive) {
        for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && isAnimExt(it->path())) {
                files.push_back(it->path().string());
            }
        }
    } else {
        for (auto it = fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
             !ec && it != fs::directory_iterator(); it.increment(ec)) {
            if (!ec && it->is_regular_file(ec) && isAnimExt(it->path())) {
                files.push_back(it->path().string());
            }
        }
    }
    std::sort(files.begin(), files.end());
    return importClipsFromFiles(files, skipDuplicateSourcePaths);
}

} // namespace Cogent::Animation
