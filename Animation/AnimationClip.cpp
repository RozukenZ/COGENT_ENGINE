#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AnimationClip.hpp"
#include "../Core/Logger.hpp"
#include "../Vendor/ufbx/ufbx.h"
#include "../Vendor/cgltf/cgltf.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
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
    if (clip.tracks.empty() || weight <= 0.0f) return;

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
        if (!loaded.loadFromFile(filepath)) return -1;
        loaded.name = makeUniqueClipName(loaded.name.empty() ? stem : loaded.name);
        loaded.sourceFilePath = filepath;
        clips.push_back(std::move(loaded));
        int idx = static_cast<int>(clips.size()) - 1;
        if (outClipName) *outClipName = clips[idx].name;
        LOG_INFO("AnimationController: Imported .canim clip '" + clips[idx].name + "' from " + filepath);
        return idx;
    }

    if (ext == ".fbx") {
        ufbx_load_opts opts{};
        opts.ignore_geometry = true; // Fast animation-only load!
        opts.ignore_embedded = true;
        ufbx_error err{};
        ufbx_scene* scene = ufbx_load_file(filepath.c_str(), &opts, &err);
        if (!scene) {
            LOG_WARN("AnimationController: ufbx failed to read animation from " + filepath);
            return -1;
        }
        int firstAdded = -1;
        if (scene->anim_stacks.count > 0) {
            for (size_t i = 0; i < scene->anim_stacks.count; ++i) {
                const ufbx_anim_stack* st = scene->anim_stacks.data[i];
                if (!st) continue;
                std::string rawName = (st->name.length > 0) ? std::string(st->name.data, st->name.length) : stem;
                // Prefer filename stem when Mixamo/Blender exports generic "mixamo.com" or "Take 001"
                std::string lowRaw = rawName;
                for (char& c : lowRaw) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (lowRaw.find("mixamo") != std::string::npos || lowRaw == "take 001" || lowRaw == "animstack") {
                    rawName = (scene->anim_stacks.count == 1) ? stem : (stem + "_" + std::to_string(i + 1));
                }
                double dur = st->time_end - st->time_begin;
                AnimationClip c{};
                c.name           = makeUniqueClipName(rawName);
                c.duration       = (dur > 0.05) ? static_cast<float>(dur) : 2.0f;
                c.fps            = (scene->settings.frames_per_second > 1.0) ? static_cast<float>(scene->settings.frames_per_second) : 30.0f;
                c.loop           = true;
                c.sourceFilePath = filepath;
                clips.push_back(std::move(c));
                if (firstAdded < 0) firstAdded = static_cast<int>(clips.size()) - 1;
            }
        } else {
            AnimationClip c{};
            c.name           = makeUniqueClipName(stem);
            c.duration       = 2.0f;
            c.fps            = 30.0f;
            c.loop           = true;
            c.sourceFilePath = filepath;
            clips.push_back(std::move(c));
            firstAdded = static_cast<int>(clips.size()) - 1;
        }
        ufbx_free_scene(scene);
        if (firstAdded >= 0) {
            if (outClipName) *outClipName = clips[firstAdded].name;
            LOG_INFO("AnimationController: Imported FBX animation clip '" + clips[firstAdded].name
                + "' (dur=" + std::to_string(clips[firstAdded].duration) + "s) from " + filepath);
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
        int firstAdded = -1;
        if (data->animations_count > 0) {
            for (cgltf_size i = 0; i < data->animations_count; ++i) {
                const cgltf_animation& anim = data->animations[i];
                std::string rawName = (anim.name && anim.name[0]) ? std::string(anim.name)
                    : ((data->animations_count == 1) ? stem : (stem + "_" + std::to_string(i + 1)));
                float maxDur = 0.0f;
                for (cgltf_size s = 0; s < anim.samplers_count; ++s) {
                    const cgltf_accessor* inp = anim.samplers[s].input;
                    if (inp && inp->has_max && inp->max[0] > maxDur) maxDur = inp->max[0];
                }
                AnimationClip c{};
                c.name           = makeUniqueClipName(rawName);
                c.duration       = (maxDur > 0.05f) ? maxDur : 2.0f;
                c.fps            = 30.0f;
                c.loop           = true;
                c.sourceFilePath = filepath;
                clips.push_back(std::move(c));
                if (firstAdded < 0) firstAdded = static_cast<int>(clips.size()) - 1;
            }
        } else {
            AnimationClip c{};
            c.name           = makeUniqueClipName(stem);
            c.duration       = 2.0f;
            c.fps            = 30.0f;
            c.loop           = true;
            c.sourceFilePath = filepath;
            clips.push_back(std::move(c));
            firstAdded = static_cast<int>(clips.size()) - 1;
        }
        cgltf_free(data);
        if (firstAdded >= 0) {
            if (outClipName) *outClipName = clips[firstAdded].name;
            LOG_INFO("AnimationController: Imported glTF animation clip '" + clips[firstAdded].name
                + "' (dur=" + std::to_string(clips[firstAdded].duration) + "s) from " + filepath);
        }
        return firstAdded;
    }

    return -1;
}

} // namespace Cogent::Animation
