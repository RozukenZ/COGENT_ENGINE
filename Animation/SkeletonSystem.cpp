#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SkeletonSystem.hpp"
#include "AnimationClip.hpp"
#include "AnimatorController.hpp"
#include "IKSolver.hpp"
#include "../Core/Logger.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <fstream>
#include <filesystem>
#include <unordered_map>

namespace Cogent::Animation {

static constexpr float kPi = 3.14159265359f;

const char* SkeletonSystem::ArchetypeName(RigArchetype a) {
    switch (a) {
        case RigArchetype::Humanoid:          return "Humanoid (23 Bones)";
        case RigArchetype::LifeformQuadruped: return "Lifeform Quadruped (19 Bones)";
        case RigArchetype::LifeformAvian:     return "Lifeform Avian (15 Bones)";
        default:                              return "None";
    }
}

const char* SkeletonSystem::BodyPartRoleName(BodyPartRole r) {
    switch (r) {
        case BodyPartRole::Root:      return "Root";
        case BodyPartRole::Pelvis:    return "Pelvis / Hips";
        case BodyPartRole::Torso:     return "Torso / Chest";
        case BodyPartRole::Head:      return "Head";
        case BodyPartRole::LeftArm:   return "Left Arm";
        case BodyPartRole::RightArm:  return "Right Arm";
        case BodyPartRole::LeftLeg:   return "Left Leg";
        case BodyPartRole::RightLeg:  return "Right Leg";
        case BodyPartRole::LeftFoot:  return "Left Foot";
        case BodyPartRole::RightFoot: return "Right Foot";
        case BodyPartRole::Hair:      return "Hair";
        case BodyPartRole::Cloth:     return "Cloth / Cape";
        case BodyPartRole::Tail:      return "Tail";
        case BodyPartRole::Wing:      return "Wing";
        default:                      return "Unassigned";
    }
}

const char* SkeletonSystem::AnimStateName(SkeletonAnimState s) {
    switch (s) {
        case SkeletonAnimState::Idle: return "Idle";
        case SkeletonAnimState::Walk: return "Walk";
        case SkeletonAnimState::Run:  return "Run";
        case SkeletonAnimState::Wave: return "Wave";
        default:                      return "Idle";
    }
}

const char* SkeletonSystem::SurfaceKindName(FootSurfaceKind k) {
    switch (k) {
        case FootSurfaceKind::Stone: return "Stone";
        case FootSurfaceKind::Grass: return "Grass";
        case FootSurfaceKind::Water: return "Water";
        case FootSurfaceKind::Wood:  return "Wood";
        default:                     return "Stone";
    }
}

const char* SkeletonSystem::BonePhysicsTagName(BonePhysicsTag tag) {
    switch (tag) {
        case BonePhysicsTag::Hair:      return "Hair";
        case BonePhysicsTag::Cloth:     return "Cloth";
        case BonePhysicsTag::Skirt:     return "Skirt";
        case BonePhysicsTag::Ribbon:    return "Ribbon";
        case BonePhysicsTag::SoftBody:  return "SoftBody";
        case BonePhysicsTag::Collider:  return "Collider";
        case BonePhysicsTag::SoftThigh: return "SoftThigh";
        default:                        return "None";
    }
}

std::string SkeletonSystem::FootstepWavForSurface(FootSurfaceKind k) {
    switch (k) {
        case FootSurfaceKind::Grass: return "AudioAssets/Footstep_Grass.wav";
        case FootSurfaceKind::Water: return "AudioAssets/Footstep_Water.wav";
        case FootSurfaceKind::Wood:  return "AudioAssets/Footstep_Wood.wav";
        case FootSurfaceKind::Stone:
        default:                     return "AudioAssets/Footstep_Stone.wav";
    }
}

namespace {

void WriteMonoWav16(const std::string& path, const std::vector<int16_t>& pcm, uint32_t sampleRate) {
    std::ofstream out(path, std::ios::binary);
    if (!out.is_open()) return;
    const uint16_t numChannels   = 1;
    const uint16_t bitsPerSample = 16;
    const uint32_t dataSize      = static_cast<uint32_t>(pcm.size() * sizeof(int16_t));
    const uint32_t byteRate      = sampleRate * numChannels * (bitsPerSample / 8);
    const uint16_t blockAlign    = numChannels * (bitsPerSample / 8);
    const uint32_t riffSize      = 36 + dataSize;
    const uint32_t fmtChunkSize  = 16;
    const uint16_t audioFormat   = 1;

    out.write("RIFF", 4);
    out.write(reinterpret_cast<const char*>(&riffSize), 4);
    out.write("WAVE", 4);
    out.write("fmt ", 4);
    out.write(reinterpret_cast<const char*>(&fmtChunkSize), 4);
    out.write(reinterpret_cast<const char*>(&audioFormat), 2);
    out.write(reinterpret_cast<const char*>(&numChannels), 2);
    out.write(reinterpret_cast<const char*>(&sampleRate), 4);
    out.write(reinterpret_cast<const char*>(&byteRate), 4);
    out.write(reinterpret_cast<const char*>(&blockAlign), 2);
    out.write(reinterpret_cast<const char*>(&bitsPerSample), 2);
    out.write("data", 4);
    out.write(reinterpret_cast<const char*>(&dataSize), 4);
    out.write(reinterpret_cast<const char*>(pcm.data()), dataSize);
}

float FastNoiseHash(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    x ^= x >> 16;
    return (static_cast<float>(x & 0xFFFFu) / 32767.5f) - 1.0f;
}

std::string ToLowerStr(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

glm::mat4 BuildLimbMatrix(const glm::vec3& a, const glm::vec3& b, float radiusX, float radiusY) {
    glm::vec3 mid = (a + b) * 0.5f;
    glm::vec3 diff = b - a;
    float len = glm::length(diff);
    if (len < 1e-4f) {
        return glm::scale(glm::translate(glm::mat4(1.0f), mid), glm::vec3(radiusX, radiusY, 0.1f));
    }
    glm::vec3 up = diff / len;
    glm::vec3 ref = (std::abs(up.z) < 0.92f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 right = glm::normalize(glm::cross(ref, up));
    glm::vec3 fwd   = glm::normalize(glm::cross(up, right));

    glm::mat4 m(1.0f);
    m[0] = glm::vec4(right * radiusX, 0.0f);
    m[1] = glm::vec4(fwd   * radiusY, 0.0f);
    m[2] = glm::vec4(up    * len,     0.0f);
    m[3] = glm::vec4(mid,             1.0f);
    return m;
}

} // namespace

void SkeletonSystem::EnsureFootstepAudioAssets() {
    std::error_code ec;
    std::filesystem::create_directories("AudioAssets", ec);
    const uint32_t sr = 44100;

    // 1. Stone footstep: sharp boot heel click + low stone impact
    if (!std::filesystem::exists("AudioAssets/Footstep_Stone.wav", ec)) {
        const uint32_t n = static_cast<uint32_t>(sr * 0.16f);
        std::vector<int16_t> pcm(n);
        for (uint32_t i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(sr);
            float envClick = std::exp(-t * 58.0f);
            float envThud  = std::exp(-t * 26.0f);
            float s = 0.52f * envClick * FastNoiseHash(i + 11u)
                    + 0.36f * envThud  * std::sin(2.0f * kPi * (145.0f - 50.0f * t) * t)
                    + 0.18f * envClick * std::sin(2.0f * kPi * 920.0f * t);
            s = std::clamp(s, -0.95f, 0.95f);
            pcm[i] = static_cast<int16_t>(s * 28000.0f);
        }
        WriteMonoWav16("AudioAssets/Footstep_Stone.wav", pcm, sr);
    }

    // 2. Grass footstep: soft foliage rustle + muffled earth thump
    if (!std::filesystem::exists("AudioAssets/Footstep_Grass.wav", ec)) {
        const uint32_t n = static_cast<uint32_t>(sr * 0.22f);
        std::vector<int16_t> pcm(n);
        float lp = 0.0f;
        for (uint32_t i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(sr);
            float env = std::sin(std::min(1.0f, t / 0.03f) * kPi * 0.5f) * std::exp(-t * 14.0f);
            float raw = FastNoiseHash(i + 1093u);
            lp = lp * 0.72f + raw * 0.28f;
            float rustle = (raw - lp) * 0.55f;
            float thump  = 0.28f * std::exp(-t * 22.0f) * std::sin(2.0f * kPi * 88.0f * t);
            float s = std::clamp(env * rustle + thump, -0.95f, 0.95f);
            pcm[i] = static_cast<int16_t>(s * 26000.0f);
        }
        WriteMonoWav16("AudioAssets/Footstep_Grass.wav", pcm, sr);
    }

    // 3. Water footstep: splashy shallow wade + bubbly droplet shimmer
    if (!std::filesystem::exists("AudioAssets/Footstep_Water.wav", ec)) {
        const uint32_t n = static_cast<uint32_t>(sr * 0.34f);
        std::vector<int16_t> pcm(n);
        float lp = 0.0f;
        for (uint32_t i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(sr);
            float env = std::sin(std::min(1.0f, t / 0.025f) * kPi * 0.5f) * std::exp(-t * 8.5f);
            float noise = FastNoiseHash(i + 7919u);
            lp = lp * 0.80f + noise * 0.20f;
            float bubble = 0.24f * std::sin(2.0f * kPi * (520.0f + 980.0f * t) * t) * std::exp(-t * 16.0f);
            float s = std::clamp(env * (0.65f * noise + 0.35f * lp) + bubble, -0.95f, 0.95f);
            pcm[i] = static_cast<int16_t>(s * 29000.0f);
        }
        WriteMonoWav16("AudioAssets/Footstep_Water.wav", pcm, sr);
    }

    // 4. Wood footstep: warm hollow floorboard knock
    if (!std::filesystem::exists("AudioAssets/Footstep_Wood.wav", ec)) {
        const uint32_t n = static_cast<uint32_t>(sr * 0.20f);
        std::vector<int16_t> pcm(n);
        for (uint32_t i = 0; i < n; ++i) {
            float t = static_cast<float>(i) / static_cast<float>(sr);
            float env = std::exp(-t * 22.0f);
            float s = env * (0.45f * std::sin(2.0f * kPi * 205.0f * t)
                           + 0.28f * std::sin(2.0f * kPi * 415.0f * t)
                           + 0.22f * std::exp(-t * 45.0f) * FastNoiseHash(i + 4099u));
            s = std::clamp(s, -0.95f, 0.95f);
            pcm[i] = static_cast<int16_t>(s * 28000.0f);
        }
        WriteMonoWav16("AudioAssets/Footstep_Wood.wav", pcm, sr);
    }
}

void SkeletonSystem::BuildBoneHierarchy(SkeletonRootComponent& skel) {
    skel.bones.clear();
    const float sc = std::clamp(skel.heightMeters / 1.80f, 0.35f, 4.0f);

    auto addBone = [&](const char* name, int parent, BodyPartRole role, const glm::vec3& restPos,
                       bool footContact = false, bool springBone = false) {
        SkeletonBoneRuntime b{};
        b.name               = name;
        b.parentBoneIndex    = parent;
        b.role               = role;
        b.localRestPos       = restPos * sc;
        b.worldPos           = b.localRestPos;
        b.bindWorldMatrix     = glm::translate(glm::mat4(1.0f), b.localRestPos); // [FIX-42] Valid bind matrix for procedural rigs
        b.inverseBindMatrix   = glm::translate(glm::mat4(1.0f), -b.localRestPos);
        b.basePoseLocalMatrix = b.bindWorldMatrix; // [FIX-44]
        b.currentLocalMatrix  = b.bindWorldMatrix;
        b.hasFootContact      = footContact;
        b.hasSpringBone       = springBone;
        if (springBone) {
            if (role == BodyPartRole::Hair)       ApplyPhysicsTagPreset(b, BonePhysicsTag::Hair);
            else if (role == BodyPartRole::Cloth) ApplyPhysicsTagPreset(b, BonePhysicsTag::Cloth);
            else if (role == BodyPartRole::Tail)  ApplyPhysicsTagPreset(b, BonePhysicsTag::Ribbon);
            else                                  ApplyPhysicsTagPreset(b, BonePhysicsTag::Hair);
        }
        skel.bones.push_back(b);
    };

    if (skel.archetype == RigArchetype::LifeformQuadruped) {
        // 19-Bone Quadruped Lifeform (Z-up, +Y forward)
        addBone("Root",      -1, BodyPartRole::Root,      { 0.00f,  0.00f, 0.00f}); // 0
        addBone("Pelvis",     0, BodyPartRole::Pelvis,    { 0.00f, -0.38f, 0.72f}); // 1
        addBone("Spine",      1, BodyPartRole::Torso,     { 0.00f,  0.00f, 0.76f}); // 2
        addBone("Chest",      2, BodyPartRole::Torso,     { 0.00f,  0.38f, 0.78f}); // 3
        addBone("Neck",       3, BodyPartRole::Torso,     { 0.00f,  0.58f, 0.96f}); // 4
        addBone("Head",       4, BodyPartRole::Head,      { 0.00f,  0.80f, 1.02f}); // 5
        addBone("TailBase",   1, BodyPartRole::None,      { 0.00f, -0.62f, 0.74f}, false, false); // 6
        addBone("TailTip",    6, BodyPartRole::Tail,      { 0.00f, -0.96f, 0.66f}, false, true);  // 7
        // Front Left Leg
        addBone("FL_Upper",   3, BodyPartRole::LeftArm,   {-0.22f,  0.36f, 0.56f}); // 8
        addBone("FL_Lower",   8, BodyPartRole::LeftArm,   {-0.22f,  0.38f, 0.28f}); // 9
        addBone("FL_Foot",    9, BodyPartRole::LeftFoot,  {-0.22f,  0.42f, 0.06f}, true, false); // 10
        // Front Right Leg
        addBone("FR_Upper",   3, BodyPartRole::RightArm,  { 0.22f,  0.36f, 0.56f}); // 11
        addBone("FR_Lower",  11, BodyPartRole::RightArm,  { 0.22f,  0.38f, 0.28f}); // 12
        addBone("FR_Foot",   12, BodyPartRole::RightFoot, { 0.22f,  0.42f, 0.06f}, true, false); // 13
        // Back Left Leg
        addBone("BL_Upper",   1, BodyPartRole::LeftLeg,   {-0.22f, -0.36f, 0.52f}); // 14
        addBone("BL_Lower",  14, BodyPartRole::LeftLeg,   {-0.22f, -0.40f, 0.26f}); // 15
        addBone("BL_Foot",   15, BodyPartRole::LeftFoot,  {-0.22f, -0.34f, 0.06f}, true, false); // 16
        // Back Right Leg
        addBone("BR_Upper",   1, BodyPartRole::RightLeg,  { 0.22f, -0.36f, 0.52f}); // 17
        addBone("BR_Foot",   17, BodyPartRole::RightFoot, { 0.22f, -0.34f, 0.06f}, true, false); // 18
        return;
    }

    if (skel.archetype == RigArchetype::LifeformAvian) {
        // 15-Bone Avian Lifeform
        addBone("Root",      -1, BodyPartRole::Root,      { 0.00f,  0.00f, 0.00f}); // 0
        addBone("Pelvis",     0, BodyPartRole::Pelvis,    { 0.00f, -0.10f, 0.58f}); // 1
        addBone("Chest",      1, BodyPartRole::Torso,     { 0.00f,  0.16f, 0.72f}); // 2
        addBone("Neck",       2, BodyPartRole::Head,      { 0.00f,  0.30f, 0.90f}); // 3
        addBone("Head",       3, BodyPartRole::Head,      { 0.00f,  0.44f, 0.96f}); // 4
        addBone("CrestTip",   4, BodyPartRole::Hair,      { 0.00f,  0.26f, 1.12f}, false, true); // 5
        addBone("TailTip",    1, BodyPartRole::Tail,      { 0.00f, -0.58f, 0.54f}, false, true); // 6
        addBone("L_WingMid",  2, BodyPartRole::Wing,      {-0.50f,  0.06f, 0.78f}); // 7
        addBone("L_WingTip",  7, BodyPartRole::Wing,      {-1.02f, -0.06f, 0.86f}, false, true); // 8
        addBone("R_WingMid",  2, BodyPartRole::Wing,      { 0.50f,  0.06f, 0.78f}); // 9
        addBone("R_WingTip",  9, BodyPartRole::Wing,      { 1.02f, -0.06f, 0.86f}, false, true); // 10
        addBone("L_Leg",      1, BodyPartRole::LeftLeg,   {-0.12f, -0.04f, 0.30f}); // 11
        addBone("L_Foot",    11, BodyPartRole::LeftFoot,  {-0.12f,  0.04f, 0.06f}, true, false); // 12
        addBone("R_Leg",      1, BodyPartRole::RightLeg,  { 0.12f, -0.04f, 0.30f}); // 13
        addBone("R_Foot",    13, BodyPartRole::RightFoot, { 0.12f,  0.04f, 0.06f}, true, false); // 14
        return;
    }

    // Default: Canonical Unity/Unreal 23-Bone Humanoid Rig (Z-up, +Y facing forward)
    addBone("Root",         -1, BodyPartRole::Root,      { 0.00f,  0.00f, 0.00f}); // 0
    addBone("Hips",          0, BodyPartRole::Pelvis,    { 0.00f,  0.00f, 0.94f}); // 1
    addBone("Spine",         1, BodyPartRole::Torso,     { 0.00f,  0.00f, 1.18f}); // 2
    addBone("Chest",         2, BodyPartRole::Torso,     { 0.00f,  0.00f, 1.42f}); // 3
    addBone("Neck",          3, BodyPartRole::Torso,     { 0.00f,  0.00f, 1.56f}); // 4
    addBone("Head",          4, BodyPartRole::Head,      { 0.00f,  0.02f, 1.70f}); // 5
    addBone("HairTip",       5, BodyPartRole::Hair,      { 0.00f, -0.26f, 1.58f}, false, true); // 6
    addBone("CapeMid",       3, BodyPartRole::None,      { 0.00f, -0.22f, 1.12f}, false, true); // 7
    addBone("CapeTip",       7, BodyPartRole::Cloth,     { 0.00f, -0.32f, 0.66f}, false, true); // 8
    // Left Arm
    addBone("L_Shoulder",    3, BodyPartRole::LeftArm,   {-0.19f,  0.00f, 1.42f}); // 9
    addBone("L_UpperArm",    9, BodyPartRole::LeftArm,   {-0.27f,  0.00f, 1.18f}); // 10
    addBone("L_Forearm",    10, BodyPartRole::LeftArm,   {-0.29f,  0.06f, 0.94f}); // 11
    addBone("L_Hand",       11, BodyPartRole::LeftArm,   {-0.29f,  0.10f, 0.80f}); // 12
    // Right Arm
    addBone("R_Shoulder",    3, BodyPartRole::RightArm,  { 0.19f,  0.00f, 1.42f}); // 13
    addBone("R_UpperArm",   13, BodyPartRole::RightArm,  { 0.27f,  0.00f, 1.18f}); // 14
    addBone("R_Forearm",    14, BodyPartRole::RightArm,  { 0.29f,  0.06f, 0.94f}); // 15
    addBone("R_Hand",       15, BodyPartRole::RightArm,  { 0.29f,  0.10f, 0.80f}); // 16
    // Left Leg + Foot
    addBone("L_Thigh",       1, BodyPartRole::LeftLeg,   {-0.11f,  0.00f, 0.88f}); // 17
    addBone("L_Shin",       17, BodyPartRole::LeftLeg,   {-0.11f,  0.00f, 0.48f}); // 18
    addBone("L_Foot",       18, BodyPartRole::LeftFoot,  {-0.11f,  0.08f, 0.06f}, true, false); // 19
    // Right Leg + Foot
    addBone("R_Thigh",       1, BodyPartRole::RightLeg,  { 0.11f,  0.00f, 0.88f}); // 20
    addBone("R_Shin",       20, BodyPartRole::RightLeg,  { 0.11f,  0.00f, 0.48f}); // 21
    addBone("R_Foot",       21, BodyPartRole::RightFoot, { 0.11f,  0.08f, 0.06f}, true, false); // 22
}

// ============================================================================
// [FIX-32] PRIORITY #1: NATIVE FBX / glTF JOINT HIERARCHY EXTRACTOR
// ============================================================================
bool SkeletonSystem::BuildFromImportedBones(
    SkeletonRootComponent& skel,
    const std::vector<Model::ImportedBone>& nativeBones
) {
    if (nativeBones.size() < 3) return false;
    skel.bones.clear();
    skel.bones.reserve(nativeBones.size());

    float minZ = 1e20f, maxZ = -1e20f;
    for (const auto& nb : nativeBones) {
        if (!std::isfinite(nb.localRestPos.z)) continue;
        minZ = std::min(minZ, nb.localRestPos.z);
        maxZ = std::max(maxZ, nb.localRestPos.z);
    }
    // [FIX-117] Scale-Invariant Stature Detection: support micro-scaled (0.01x HoyoToon ~1.6cm),
    // standard (1.6m), and giant/cm-authored (160m) FBX rigs without falling back to a wrong 1.80m!
    const float rawSpanZ = maxZ - minZ;
    if (std::isfinite(rawSpanZ) && rawSpanZ > 1e-3f) {
        skel.heightMeters = std::clamp(rawSpanZ, 0.002f, 500.0f);
    }

    for (size_t i = 0; i < nativeBones.size(); ++i) {
        const auto& nb = nativeBones[i];
        SkeletonBoneRuntime b{};
        b.name               = nb.name.empty() ? ("Bone_" + std::to_string(i)) : nb.name;
        b.parentBoneIndex    = nb.parentIndex;
        b.localRestPos       = nb.localRestPos;
        b.worldPos           = nb.localRestPos;
        b.bindWorldMatrix     = nb.bindWorldMatrix;    // [FIX-41]
        b.inverseBindMatrix   = nb.inverseBindMatrix;  // [FIX-41]
        // [FIX-47] Defensive guard: if a legacy imported bone had uninitialized Identity bind/IBM while localRestPos != 0,
        // reconstruct valid translation bind/inverseBind matrices so vertices never collapse toward floor origin (0,0,0)!
        if (glm::length(nb.localRestPos) > 1e-4f &&
            glm::length(glm::vec3(b.bindWorldMatrix[3])) < 1e-6f &&
            glm::length(glm::vec3(b.inverseBindMatrix[3])) < 1e-6f) {
            b.bindWorldMatrix   = glm::translate(glm::mat4(1.0f), nb.localRestPos);
            b.inverseBindMatrix = glm::translate(glm::mat4(1.0f), -nb.localRestPos);
        }
        b.basePoseLocalMatrix = b.bindWorldMatrix;     // [FIX-44] Clean base pose before physics
        b.currentLocalMatrix  = b.bindWorldMatrix;     // [FIX-41] Exact bind pose initially -> Identity skin matrix!

        std::string nm = ToLowerStr(b.name);
        bool isLeft  = (nm.find("left") != std::string::npos || nm.find("_l") != std::string::npos ||
                        nm.find(".l") != std::string::npos || nm.find("l_") == 0 || nm.find("bip01 l ") != std::string::npos);
        bool isRight = (nm.find("right") != std::string::npos || nm.find("_r") != std::string::npos ||
                        nm.find(".r") != std::string::npos || nm.find("r_") == 0 || nm.find("bip01 r ") != std::string::npos);

        if (nm.find("hair") != std::string::npos || nm.find("bang") != std::string::npos ||
            nm.find("ponytail") != std::string::npos || nm.find("ahoge") != std::string::npos) {
            b.role = BodyPartRole::Hair;
            b.hasSpringBone = true;
        } else if (nm.find("skirt") != std::string::npos || nm.find("cape") != std::string::npos ||
                   nm.find("ribbon") != std::string::npos || nm.find("cloth") != std::string::npos ||
                   nm.find("coat") != std::string::npos || nm.find("sleeve") != std::string::npos) {
            b.role = BodyPartRole::Cloth;
            b.hasSpringBone = true;
        } else if (nm.find("tail") != std::string::npos) {
            b.role = BodyPartRole::Tail;
            b.hasSpringBone = true;
        } else if (nm.find("foot") != std::string::npos || nm.find("ankle") != std::string::npos ||
                   nm.find("toe") != std::string::npos) {
            b.role = isRight ? BodyPartRole::RightFoot : BodyPartRole::LeftFoot;
            b.hasFootContact = (nm.find("toe") == std::string::npos);
        } else if (nm.find("thigh") != std::string::npos || nm.find("upleg") != std::string::npos ||
                   nm.find("calf") != std::string::npos || nm.find("shin") != std::string::npos ||
                   nm.find("knee") != std::string::npos || nm.find("leg") != std::string::npos) {
            b.role = isRight ? BodyPartRole::RightLeg : BodyPartRole::LeftLeg;
        } else if (nm.find("shoulder") != std::string::npos || nm.find("clavicle") != std::string::npos ||
                   nm.find("arm") != std::string::npos || nm.find("elbow") != std::string::npos ||
                   nm.find("hand") != std::string::npos || nm.find("wrist") != std::string::npos) {
            b.role = isRight ? BodyPartRole::RightArm : BodyPartRole::LeftArm;
        } else if (nm.find("head") != std::string::npos || nm.find("skull") != std::string::npos) {
            b.role = BodyPartRole::Head;
        } else if (nm.find("hips") != std::string::npos || nm.find("pelvis") != std::string::npos) {
            b.role = BodyPartRole::Pelvis;
        } else if (nm.find("spine") != std::string::npos || nm.find("chest") != std::string::npos ||
                   nm.find("neck") != std::string::npos || nm.find("torso") != std::string::npos) {
            b.role = BodyPartRole::Torso;
        } else if (b.parentBoneIndex < 0) {
            b.role = BodyPartRole::Root;
        } else {
            b.role = BodyPartRole::None;
        }

        skel.bones.push_back(std::move(b));
    }
    // [FIX-41] Initialize GPU skinning matrix palette to Identity (exact bind pose!)
    skel.skinMatrices.assign(skel.bones.size(), glm::mat4(1.0f));
    skel.hasActivePoseOverride = false;
    // [FIX-50 / FIX-112] Auto-populate Universal 55-Slot Humanoid Avatar Mapping FIRST so
    // AutoTagPhysicsBones can generate all 14+ Full-Body Capsule Colliders automatically!
    AutoMapHumanoidAvatar(skel);
    // [FIX-44 / FIX-112] Automatically assign Cosserat Hair / Cloth / Skirt / Ribbon & 14+ Body Colliders
    AutoTagPhysicsBones(skel);
    return true;
}

// ============================================================================
// [FIX-32] PRIORITY #2: PINOCCHIO-INSPIRED VOLUMETRIC T-POSE / A-POSE AUTO-RIG
// Fits 23 canonical humanoid joints directly to actual mesh vertex silhouette!
// ============================================================================
bool SkeletonSystem::FitHumanoidRigToMesh(
    SkeletonRootComponent& skel,
    const std::vector<Vertex>& vertices,
    const glm::vec3& localMin,
    const glm::vec3& localMax
) {
    if (vertices.size() < 24) {
        BuildBoneHierarchy(skel);
        return false;
    }

    glm::vec3 bMin = localMin;
    glm::vec3 bMax = localMax;
    if (bMax.z <= bMin.z + 1e-4f) {
        bMin = glm::vec3(1e20f);
        bMax = glm::vec3(-1e20f);
        for (const auto& v : vertices) {
            bMin = glm::min(bMin, v.pos);
            bMax = glm::max(bMax, v.pos);
        }
    }

    const float H = bMax.z - bMin.z;
    if (H < 0.05f) {
        BuildBoneHierarchy(skel);
        return false;
    }

    skel.archetype    = RigArchetype::Humanoid;
    skel.heightMeters = std::clamp(H, 0.4f, 4.5f);

    // Detect lateral (Left-Right) axis vs depth (Front-Back) axis (handles 90-deg rotated models!)
    const float spanX = bMax.x - bMin.x;
    const float spanY = bMax.y - bMin.y;
    const bool lateralIsY = (spanY > spanX * 1.18f);

    auto getLat = [&](const glm::vec3& p) -> float { return lateralIsY ? p.y : p.x; };
    auto getDep = [&](const glm::vec3& p) -> float { return lateralIsY ? p.x : p.y; };
    auto makeP  = [&](float lat, float dep, float z) -> glm::vec3 {
        return lateralIsY ? glm::vec3(dep, lat, z) : glm::vec3(lat, dep, z);
    };

    // Subsample large anime meshes (>40k verts) uniformly so fitting runs in <1ms!
    const size_t step = std::max<size_t>(1, vertices.size() / 16000);

    // 1. Estimate torso centerline (centerLat, centerDep) from mid-upper torso vertices (48%..78% height)
    double sumLat = 0.0, sumDep = 0.0;
    size_t coreCnt = 0;
    for (size_t i = 0; i < vertices.size(); i += step) {
        const auto& p = vertices[i].pos;
        float relZ = (p.z - bMin.z) / H;
        if (relZ >= 0.48f && relZ <= 0.78f) {
            sumLat += getLat(p);
            sumDep += getDep(p);
            coreCnt++;
        }
    }
    const float centerLat = (coreCnt > 0) ? static_cast<float>(sumLat / coreCnt) : (0.5f * (getLat(bMin) + getLat(bMax)));
    const float centerDep = (coreCnt > 0) ? static_cast<float>(sumDep / coreCnt) : (0.5f * (getDep(bMin) + getDep(bMax)));

    // 2. Build 32 horizontal silhouette slices for Crotch, Torso Width, and Neck Pinch detection
    constexpr int kSlices = 32;
    struct SliceInfo {
        float minLat = 1e20f, maxLat = -1e20f;
        int   total = 0, leftCnt = 0, rightCnt = 0, gapCnt = 0;
        double leftLatSum = 0.0, rightLatSum = 0.0;
        double depSum = 0.0;
    };
    SliceInfo slices[kSlices];
    const float gapHalf = 0.032f * H;

    for (size_t i = 0; i < vertices.size(); i += step) {
        const auto& p = vertices[i].pos;
        int s = std::clamp(static_cast<int>(((p.z - bMin.z) / H) * kSlices), 0, kSlices - 1);
        float lat = getLat(p);
        float dep = getDep(p);
        auto& sl = slices[s];
        sl.minLat = std::min(sl.minLat, lat);
        sl.maxLat = std::max(sl.maxLat, lat);
        sl.total++;
        sl.depSum += dep;
        if (std::abs(lat - centerLat) < gapHalf) sl.gapCnt++;
        if (lat < centerLat) { sl.leftCnt++;  sl.leftLatSum  += lat; }
        else                 { sl.rightCnt++; sl.rightLatSum += lat; }
    }

    // 3. Detect Crotch / Pelvis height (highest slice in 25%..55% height where legs split into Left & Right clusters)
    float crotchRelZ = 0.46f;
    for (int s = 8; s <= 17; ++s) {
        const auto& sl = slices[s];
        if (sl.total >= 6 && sl.leftCnt >= 2 && sl.rightCnt >= 2) {
            float lMean = static_cast<float>(sl.leftLatSum / sl.leftCnt);
            float rMean = static_cast<float>(sl.rightLatSum / sl.rightCnt);
            float gapRatio = static_cast<float>(sl.gapCnt) / static_cast<float>(sl.total);
            if ((rMean - lMean) > 0.055f * H && gapRatio < 0.16f) {
                crotchRelZ = (static_cast<float>(s) + 0.85f) / static_cast<float>(kSlices);
            }
        }
    }
    crotchRelZ = std::clamp(crotchRelZ, 0.38f, 0.54f);
    const float crotchZ = bMin.z + crotchRelZ * H;
    const float hipsZ   = bMin.z + std::min(0.60f, crotchRelZ + 0.06f) * H;

    // 4. Detect Neck Pinch (narrowest horizontal slice in 77%..89% height)
    float neckRelZ = 0.84f;
    float bestNeckW = 1e20f;
    for (int s = 24; s <= 28; ++s) {
        const auto& sl = slices[s];
        if (sl.total >= 4 && sl.maxLat > sl.minLat) {
            float w = sl.maxLat - sl.minLat;
            if (w < bestNeckW) {
                bestNeckW = w;
                neckRelZ = (static_cast<float>(s) + 0.5f) / static_cast<float>(kSlices);
            }
        }
    }
    const float neckZ  = bMin.z + neckRelZ * H;
    const float spineZ = glm::mix(hipsZ, neckZ, 0.36f);
    const float chestZ = glm::mix(hipsZ, neckZ, 0.72f);

    // 5. Estimate Core Torso Half-Width at waist/ribcage (52%..68% height)
    std::vector<float> coreAbsLats;
    coreAbsLats.reserve(1024);
    for (size_t i = 0; i < vertices.size(); i += step) {
        const auto& p = vertices[i].pos;
        float relZ = (p.z - bMin.z) / H;
        if (relZ >= 0.54f && relZ <= 0.67f) {
            float al = std::abs(getLat(p) - centerLat);
            if (al < 0.24f * H) coreAbsLats.push_back(al);
        }
    }
    float torsoHalfW = 0.105f * H;
    if (coreAbsLats.size() >= 12) {
        std::sort(coreAbsLats.begin(), coreAbsLats.end());
        torsoHalfW = std::clamp(coreAbsLats[static_cast<size_t>(coreAbsLats.size() * 0.72f)], 0.072f * H, 0.135f * H);
    }

    // Helper: average vertex centroid inside a (side, relZ band, lateral range) filter
    auto sampleBandCentroid = [&](int side, float relZMin, float relZMax, float minAbsLat, float maxAbsLat,
                                  const glm::vec3& fallback) -> glm::vec3 {
        double sL = 0.0, sD = 0.0, sZ = 0.0;
        size_t cnt = 0;
        for (size_t i = 0; i < vertices.size(); i += step) {
            const auto& p = vertices[i].pos;
            float rZ = (p.z - bMin.z) / H;
            if (rZ < relZMin || rZ > relZMax) continue;
            float dL = getLat(p) - centerLat;
            if (side < 0 && dL >= 0.0f) continue;
            if (side > 0 && dL <= 0.0f) continue;
            float aL = std::abs(dL);
            if (aL < minAbsLat || aL > maxAbsLat) continue;
            sL += getLat(p); sD += getDep(p); sZ += p.z;
            cnt++;
        }
        if (cnt < 3) return fallback;
        return makeP(static_cast<float>(sL / cnt), static_cast<float>(sD / cnt), static_cast<float>(sZ / cnt));
    };

    // 6. Fit Head & Spine Depth
    glm::vec3 headPos = sampleBandCentroid(0, neckRelZ + 0.02f, 0.98f, 0.0f, torsoHalfW * 1.35f,
                                           makeP(centerLat, centerDep, bMin.z + 0.92f * H));
    glm::vec3 neckPos = sampleBandCentroid(0, neckRelZ - 0.02f, neckRelZ + 0.02f, 0.0f, torsoHalfW * 0.9f,
                                           makeP(centerLat, centerDep, neckZ));
    glm::vec3 chestPos = makeP(centerLat, glm::mix(centerDep, getDep(neckPos), 0.5f), chestZ);
    glm::vec3 spinePos = makeP(centerLat, centerDep, spineZ);
    glm::vec3 hipsPos  = makeP(centerLat, centerDep, hipsZ);
    glm::vec3 rootPos  = makeP(centerLat, centerDep, bMin.z);

    // 7. Fit Left & Right Legs (automatically matches A-Pose open stance & straight stance!)
    auto fitLeg = [&](int side, glm::vec3& outThigh, glm::vec3& outShin, glm::vec3& outFoot) {
        float sgn = static_cast<float>(side);
        outThigh = sampleBandCentroid(side, crotchRelZ - 0.02f, crotchRelZ + 0.05f, 0.015f * H, torsoHalfW * 1.4f,
                                      makeP(centerLat + sgn * 0.062f * H, centerDep, crotchZ));
        outShin  = sampleBandCentroid(side, 0.22f, 0.32f, 0.012f * H, torsoHalfW * 1.8f,
                                      makeP(centerLat + sgn * 0.068f * H, centerDep, bMin.z + 0.27f * H));
        outFoot  = sampleBandCentroid(side, 0.01f, 0.09f, 0.012f * H, torsoHalfW * 2.2f,
                                      makeP(centerLat + sgn * 0.072f * H, centerDep + 0.03f * H, bMin.z + 0.04f * H));
        // Prevent wide dresses/skirts from pulling knee/thigh into center
        if (std::abs(getLat(outThigh) - centerLat) < 0.042f * H) {
            outThigh = makeP(centerLat + sgn * 0.058f * H, getDep(outThigh), outThigh.z);
        }
        if (std::abs(getLat(outShin) - centerLat) < 0.040f * H) {
            outShin = makeP(centerLat + sgn * 0.065f * H, getDep(outShin), outShin.z);
        }
    };
    glm::vec3 lThigh, lShin, lFoot, rThigh, rShin, rFoot;
    fitLeg(-1, lThigh, lShin, lFoot);
    fitLeg(+1, rThigh, rShin, rFoot);

    // 8. Fit Left & Right Arms along REAL T-Pose / A-Pose Arm Axis!
    const float shoulderZEst = glm::mix(chestZ, neckZ, 0.55f);
    auto fitArm = [&](int side, glm::vec3& outSh, glm::vec3& outUp, glm::vec3& outFo, glm::vec3& outHa) {
        float sgn = static_cast<float>(side);
        float startLat = centerLat + sgn * torsoHalfW * 0.88f;

        // Find extreme lateral fingertip reach on this side in upper-body height window
        float maxReachLat = startLat;
        for (size_t i = 0; i < vertices.size(); i += step) {
            const auto& p = vertices[i].pos;
            float rZ = (p.z - bMin.z) / H;
            if (rZ < 0.30f || rZ > neckRelZ + 0.05f) continue;
            float lat = getLat(p);
            if ((side < 0 && lat < maxReachLat) || (side > 0 && lat > maxReachLat)) {
                maxReachLat = lat;
            }
        }
        float armSpan = std::abs(maxReachLat - startLat);

        if (armSpan >= 0.09f * H) {
            // Extended T-Pose (0 deg) or A-Pose (30-55 deg): bin arm vertices along lateral progress u in [0..1]!
            auto sampleArmBin = [&](float u0, float u1, const glm::vec3& fallback) -> glm::vec3 {
                std::vector<float> zVals;
                double sL = 0.0, sD = 0.0;
                size_t cnt = 0;
                for (size_t i = 0; i < vertices.size(); i += step) {
                    const auto& p = vertices[i].pos;
                    float rZ = (p.z - bMin.z) / H;
                    if (rZ < 0.28f || rZ > neckRelZ + 0.05f) continue;
                    float lat = getLat(p);
                    float u = (lat - startLat) / (maxReachLat - startLat);
                    if (u < u0 || u > u1) continue;
                    sL += lat; sD += getDep(p);
                    zVals.push_back(p.z);
                    cnt++;
                }
                if (cnt < 3) return fallback;
                // Use 62nd percentile Z so flowing anime sleeves hanging below the arm don't drag joints below the limb!
                std::sort(zVals.begin(), zVals.end());
                float robustZ = zVals[static_cast<size_t>(zVals.size() * 0.62f)];
                return makeP(static_cast<float>(sL / cnt), static_cast<float>(sD / cnt), robustZ);
            };

            outSh = makeP(centerLat + sgn * torsoHalfW * 0.82f, getDep(chestPos), shoulderZEst);
            outUp = sampleArmBin(0.20f, 0.44f, makeP(glm::mix(startLat, maxReachLat, 0.32f), getDep(chestPos), shoulderZEst - 0.06f * H));
            outFo = sampleArmBin(0.48f, 0.72f, makeP(glm::mix(startLat, maxReachLat, 0.60f), getDep(chestPos), shoulderZEst - 0.14f * H));
            outHa = sampleArmBin(0.78f, 0.98f, makeP(glm::mix(startLat, maxReachLat, 0.88f), getDep(chestPos), shoulderZEst - 0.22f * H));
        } else {
            // Arms resting straight down at sides
            float armLat = centerLat + sgn * (torsoHalfW + 0.035f * H);
            outSh = makeP(centerLat + sgn * torsoHalfW * 0.82f, getDep(chestPos), shoulderZEst);
            outUp = makeP(armLat, getDep(chestPos), glm::mix(shoulderZEst, hipsZ, 0.35f));
            outFo = makeP(armLat, getDep(chestPos) + 0.02f * H, glm::mix(shoulderZEst, hipsZ, 0.72f));
            outHa = makeP(armLat, getDep(chestPos) + 0.04f * H, hipsZ - 0.06f * H);
        }
    };

    glm::vec3 lSh, lUp, lFo, lHa, rSh, rUp, rFo, rHa;
    fitArm(-1, lSh, lUp, lFo, lHa);
    fitArm(+1, rSh, rUp, rFo, rHa);

    // 9. Populate Canonical 23-Bone Humanoid Hierarchy with Mesh-Fitted Joint Positions!
    skel.bones.clear();
    auto addFitBone = [&](const char* name, int parent, BodyPartRole role, const glm::vec3& p,
                          bool footContact = false, bool springBone = false) {
        SkeletonBoneRuntime b{};
        b.name            = name;
        b.parentBoneIndex = parent;
        b.role            = role;
        b.localRestPos    = p;
        b.worldPos        = p;
        b.hasFootContact  = footContact;
        b.hasSpringBone   = springBone;
        skel.bones.push_back(std::move(b));
    };

    addFitBone("Root",       -1, BodyPartRole::Root,      rootPos);  // 0
    addFitBone("Hips",        0, BodyPartRole::Pelvis,    hipsPos);  // 1
    addFitBone("Spine",       1, BodyPartRole::Torso,     spinePos); // 2
    addFitBone("Chest",       2, BodyPartRole::Torso,     chestPos); // 3
    addFitBone("Neck",        3, BodyPartRole::Torso,     neckPos);  // 4
    addFitBone("Head",        4, BodyPartRole::Head,      headPos);  // 5
    addFitBone("HairTip",     5, BodyPartRole::Hair,      makeP(getLat(headPos), getDep(headPos) - 0.12f * H, headPos.z - 0.06f * H), false, true); // 6
    addFitBone("CapeMid",     3, BodyPartRole::None,      makeP(getLat(chestPos), getDep(chestPos) - 0.11f * H, spinePos.z), false, true); // 7
    addFitBone("CapeTip",     7, BodyPartRole::Cloth,     makeP(getLat(chestPos), getDep(chestPos) - 0.16f * H, crotchZ - 0.08f * H), false, true); // 8
    // Left Arm (fitted to T-Pose / A-Pose!)
    addFitBone("L_Shoulder",  3, BodyPartRole::LeftArm,   lSh);      // 9
    addFitBone("L_UpperArm",  9, BodyPartRole::LeftArm,   lUp);      // 10
    addFitBone("L_Forearm",  10, BodyPartRole::LeftArm,   lFo);      // 11
    addFitBone("L_Hand",     11, BodyPartRole::LeftArm,   lHa);      // 12
    // Right Arm (fitted to T-Pose / A-Pose!)
    addFitBone("R_Shoulder",  3, BodyPartRole::RightArm,  rSh);      // 13
    addFitBone("R_UpperArm", 13, BodyPartRole::RightArm,  rUp);      // 14
    addFitBone("R_Forearm",  14, BodyPartRole::RightArm,  rFo);      // 15
    addFitBone("R_Hand",     15, BodyPartRole::RightArm,  rHa);      // 16
    // Left Leg + Foot
    addFitBone("L_Thigh",     1, BodyPartRole::LeftLeg,   lThigh);   // 17
    addFitBone("L_Shin",     17, BodyPartRole::LeftLeg,   lShin);    // 18
    addFitBone("L_Foot",     18, BodyPartRole::LeftFoot,  lFoot, true, false); // 19
    // Right Leg + Foot
    addFitBone("R_Thigh",     1, BodyPartRole::RightLeg,  rThigh);   // 20
    addFitBone("R_Shin",     20, BodyPartRole::RightLeg,  rShin);    // 21
    addFitBone("R_Foot",     21, BodyPartRole::RightFoot, rFoot, true, false); // 22
    return true;
}

int SkeletonSystem::AutoPartitionRoot(int rootIdx, std::vector<GameObject>& objects) {
    if (rootIdx < 0 || rootIdx >= static_cast<int>(objects.size())) return 0;
    auto& root = objects[rootIdx];
    root.skeleton.enabled = true;
    if (root.skeleton.archetype == RigArchetype::None) {
        root.skeleton.archetype = RigArchetype::Humanoid;
    }
    if (root.skeleton.bones.empty()) {
        BuildBoneHierarchy(root.skeleton);
    }

    const int rootId = root.id;
    const glm::vec3 rootPos = glm::vec3(root.model[3]);
    int mappedCount = 0;

    // Clear stale bindings
    for (auto& b : root.skeleton.bones) {
        b.boundActorId = -1;
    }

    for (size_t i = 0; i < objects.size(); ++i) {
        if (static_cast<int>(i) == rootIdx) continue;
        auto& child = objects[i];
        if (child.parentId != rootId) continue;

        BodyPartRole role = child.bodyPartRole;
        if (role == BodyPartRole::None) {
            std::string nm = ToLowerStr(child.name);
            bool isLeft  = (nm.find("left") != std::string::npos || nm.find("l_") != std::string::npos || nm.find("_l") != std::string::npos || nm.find("fl_") != std::string::npos || nm.find("bl_") != std::string::npos);
            bool isRight = (nm.find("right") != std::string::npos || nm.find("r_") != std::string::npos || nm.find("_r") != std::string::npos || nm.find("fr_") != std::string::npos || nm.find("br_") != std::string::npos);

            if (nm.find("hair") != std::string::npos || nm.find("crest") != std::string::npos || nm.find("ponytail") != std::string::npos) role = BodyPartRole::Hair;
            else if (nm.find("cape") != std::string::npos || nm.find("cloth") != std::string::npos || nm.find("cloak") != std::string::npos || nm.find("shirt") != std::string::npos) role = BodyPartRole::Cloth;
            else if (nm.find("tail") != std::string::npos) role = BodyPartRole::Tail;
            else if (nm.find("wing") != std::string::npos) role = BodyPartRole::Wing;
            else if (nm.find("head") != std::string::npos || nm.find("skull") != std::string::npos) role = BodyPartRole::Head;
            else if (nm.find("foot") != std::string::npos || nm.find("boot") != std::string::npos || nm.find("paw") != std::string::npos || nm.find("shoe") != std::string::npos) {
                role = isRight ? BodyPartRole::RightFoot : BodyPartRole::LeftFoot;
            } else if (nm.find("leg") != std::string::npos || nm.find("thigh") != std::string::npos || nm.find("shin") != std::string::npos) {
                role = isRight ? BodyPartRole::RightLeg : BodyPartRole::LeftLeg;
            } else if (nm.find("arm") != std::string::npos || nm.find("hand") != std::string::npos || nm.find("shoulder") != std::string::npos) {
                role = isRight ? BodyPartRole::RightArm : BodyPartRole::LeftArm;
            } else if (nm.find("pelvis") != std::string::npos || nm.find("hip") != std::string::npos) {
                role = BodyPartRole::Pelvis;
            } else if (nm.find("torso") != std::string::npos || nm.find("chest") != std::string::npos || nm.find("spine") != std::string::npos || nm.find("body") != std::string::npos) {
                role = BodyPartRole::Torso;
            } else {
                // Spatial auto-partition fallback based on relative Z-up height & lateral offset
                glm::vec3 rel = glm::vec3(child.model[3]) - rootPos;
                float normZ = rel.z / std::max(0.5f, root.skeleton.heightMeters);
                if (normZ >= 0.80f) role = BodyPartRole::Head;
                else if (normZ <= 0.16f) role = (rel.x < 0.0f) ? BodyPartRole::LeftFoot : BodyPartRole::RightFoot;
                else if (normZ <= 0.48f) role = (rel.x < 0.0f) ? BodyPartRole::LeftLeg : BodyPartRole::RightLeg;
                else if (std::abs(rel.x) > 0.22f) role = (rel.x < 0.0f) ? BodyPartRole::LeftArm : BodyPartRole::RightArm;
                else if (rel.y < -0.18f) role = BodyPartRole::Cloth;
                else role = BodyPartRole::Torso;
            }
            child.bodyPartRole = role;
        }

        // Automatically attach specialized components to important partitioned body parts!
        if (role == BodyPartRole::LeftFoot || role == BodyPartRole::RightFoot) {
            child.footContact.enabled = true;
            child.footContact.isLeftFoot = (role == BodyPartRole::LeftFoot);
        }
        if (role == BodyPartRole::Hair || role == BodyPartRole::Cloth || role == BodyPartRole::Tail) {
            child.springBone.enabled = true;
            child.springBone.partRole = role;
            child.wind.enabled = true;
            child.wind.materialType = (role == BodyPartRole::Hair) ? WindMaterialType::Hair : WindMaterialType::Cloth;
            child.wind.sleepOffCamera = true;
        }

        // Bind to best matching bone in skeleton
        for (auto& b : root.skeleton.bones) {
            if (b.role == role && b.boundActorId < 0) {
                b.boundActorId = child.id;
                if (child.footContact.enabled) b.hasFootContact = true;
                if (child.springBone.enabled)  b.hasSpringBone  = true;
                mappedCount++;
                break;
            }
        }
    }

    root.skeleton.autoPartitioned = true;
    return mappedCount;
}

int SkeletonSystem::BuildArticulatedCharacter(
    int rootIdx,
    std::vector<GameObject>& objects,
    const SpawnChildCallback& spawnChild
) {
    if (rootIdx < 0 || rootIdx >= static_cast<int>(objects.size()) || !spawnChild) return 0;

    // Copy root metadata before spawnChild potentially reallocates `objects`!
    const int rootId = objects[rootIdx].id;
    const glm::vec3 rootPos = glm::vec3(objects[rootIdx].model[3]);
    const RigArchetype arch = (objects[rootIdx].skeleton.archetype == RigArchetype::None)
        ? RigArchetype::Humanoid : objects[rootIdx].skeleton.archetype;
    const std::string baseName = objects[rootIdx].name.empty() ? "Character" : objects[rootIdx].name;

    objects[rootIdx].skeleton.enabled = true;
    objects[rootIdx].skeleton.archetype = arch;
    BuildBoneHierarchy(objects[rootIdx].skeleton);

    auto makePart = [&](int meshID, const std::string& suffix, BodyPartRole role,
                        const glm::vec4& col, float met, float rough) -> int {
        int idx = spawnChild(meshID, rootPos, baseName + "_" + suffix, rootId);
        if (idx >= 0 && idx < static_cast<int>(objects.size())) {
            auto& part = objects[idx];
            part.parentId = rootId;
            part.bodyPartRole = role;
            part.color = col;
            part.metallic = met;
            part.roughness = rough;
            part.physics.enabled = false; // Driven cleanly by Skeleton FK/SpringBone solver
            part.buoyancy.enabled = false;
            if (role == BodyPartRole::LeftFoot || role == BodyPartRole::RightFoot) {
                part.footContact.enabled = true;
                part.footContact.isLeftFoot = (role == BodyPartRole::LeftFoot);
            }
            if (role == BodyPartRole::Hair || role == BodyPartRole::Cloth || role == BodyPartRole::Tail) {
                part.springBone.enabled = true;
                part.springBone.partRole = role;
                part.springBone.windInfluence = (role == BodyPartRole::Cloth) ? 1.45f : 1.15f;
                part.springBone.stiffness = (role == BodyPartRole::Cloth) ? 18.0f : 26.0f;
                part.wind.enabled = true;
                part.wind.materialType = (role == BodyPartRole::Hair) ? WindMaterialType::Hair : WindMaterialType::Cloth;
            }
        }
        return idx;
    };

    if (arch == RigArchetype::LifeformQuadruped) {
        makePart(MESH_CAPSULE, "Torso",   BodyPartRole::Torso,     {0.58f, 0.42f, 0.28f, 1.0f}, 0.05f, 0.72f);
        makePart(MESH_SPHERE,  "Head",    BodyPartRole::Head,      {0.66f, 0.48f, 0.32f, 1.0f}, 0.05f, 0.68f);
        makePart(MESH_CONE,    "Tail",    BodyPartRole::Tail,      {0.44f, 0.30f, 0.18f, 1.0f}, 0.02f, 0.78f);
        makePart(MESH_CYLINDER,"FL_Leg",  BodyPartRole::LeftArm,   {0.50f, 0.36f, 0.24f, 1.0f}, 0.05f, 0.75f);
        makePart(MESH_CYLINDER,"FR_Leg",  BodyPartRole::RightArm,  {0.50f, 0.36f, 0.24f, 1.0f}, 0.05f, 0.75f);
        makePart(MESH_CYLINDER,"BL_Leg",  BodyPartRole::LeftLeg,   {0.48f, 0.34f, 0.22f, 1.0f}, 0.05f, 0.75f);
        makePart(MESH_CYLINDER,"BR_Leg",  BodyPartRole::RightLeg,  {0.48f, 0.34f, 0.22f, 1.0f}, 0.05f, 0.75f);
        makePart(MESH_CUBE,    "L_Foot",  BodyPartRole::LeftFoot,  {0.22f, 0.18f, 0.15f, 1.0f}, 0.10f, 0.65f);
        makePart(MESH_CUBE,    "R_Foot",  BodyPartRole::RightFoot, {0.22f, 0.18f, 0.15f, 1.0f}, 0.10f, 0.65f);
    } else {
        // Stylized Armored/Adventurer Humanoid with visible Head, Hair Plume, Flowing Cape, Torso, Arms, Legs, Feet!
        makePart(MESH_CUBE,    "Pelvis",    BodyPartRole::Pelvis,    {0.18f, 0.22f, 0.30f, 1.0f}, 0.25f, 0.55f);
        makePart(MESH_CUBE,    "Torso",     BodyPartRole::Torso,     {0.20f, 0.32f, 0.52f, 1.0f}, 0.38f, 0.42f);
        makePart(MESH_SPHERE,  "Head",      BodyPartRole::Head,      {0.92f, 0.76f, 0.64f, 1.0f}, 0.04f, 0.52f);
        makePart(MESH_CONE,    "Hair",      BodyPartRole::Hair,      {0.95f, 0.72f, 0.20f, 1.0f}, 0.15f, 0.48f); // Golden Hair Plume!
        makePart(MESH_CUBE,    "Cape",      BodyPartRole::Cloth,     {0.82f, 0.18f, 0.24f, 1.0f}, 0.08f, 0.70f); // Crimson Wind Cape!
        makePart(MESH_CYLINDER,"L_Arm",     BodyPartRole::LeftArm,   {0.26f, 0.40f, 0.62f, 1.0f}, 0.32f, 0.45f);
        makePart(MESH_CYLINDER,"R_Arm",     BodyPartRole::RightArm,  {0.26f, 0.40f, 0.62f, 1.0f}, 0.32f, 0.45f);
        makePart(MESH_CYLINDER,"L_Leg",     BodyPartRole::LeftLeg,   {0.16f, 0.20f, 0.28f, 1.0f}, 0.20f, 0.58f);
        makePart(MESH_CYLINDER,"R_Leg",     BodyPartRole::RightLeg,  {0.16f, 0.20f, 0.28f, 1.0f}, 0.20f, 0.58f);
        makePart(MESH_CUBE,    "L_Foot",    BodyPartRole::LeftFoot,  {0.90f, 0.70f, 0.24f, 1.0f}, 0.45f, 0.38f);
        makePart(MESH_CUBE,    "R_Foot",    BodyPartRole::RightFoot, {0.90f, 0.70f, 0.24f, 1.0f}, 0.45f, 0.38f);
    }

    return AutoPartitionRoot(rootIdx, objects);
}

void SkeletonSystem::SampleSurfaceUnderFoot(
    const glm::vec3& footWorldPos,
    const std::vector<GameObject>& objects,
    float waterTime,
    float& outSurfaceZ,
    FootSurfaceKind& outSurfaceKind
) {
    outSurfaceZ = 0.0f;
    outSurfaceKind = FootSurfaceKind::Stone;
    float bestZ = -1e6f;

    for (const auto& obj : objects) {
        if (!obj.visible || obj.isLight || obj.skeleton.enabled || obj.bodyPartRole != BodyPartRole::None) continue;

        bool isWater = obj.waterVolume.enabled || obj.surface.tag == SurfaceTagType::Water;
        bool isGround = (obj.surface.tag == SurfaceTagType::Ground || obj.isTerrainMesh ||
                         (obj.physics.enabled && obj.physics.motionType == PhysicsMotionType::Static));
        if (!isWater && !isGround) continue;

        glm::vec3 pos = glm::vec3(obj.model[3]);
        float sx = glm::length(glm::vec3(obj.model[0]));
        float sy = glm::length(glm::vec3(obj.model[1]));
        float sz = glm::length(glm::vec3(obj.model[2]));
        float halfX = (obj.meshID == MESH_PLANE) ? (sx * 5.0f) : (sx * 0.52f);
        float halfY = (obj.meshID == MESH_PLANE) ? (sy * 5.0f) : (sy * 0.52f);

        if (std::abs(footWorldPos.x - pos.x) <= halfX && std::abs(footWorldPos.y - pos.y) <= halfY) {
            float topZ = (obj.meshID == MESH_PLANE) ? pos.z : (pos.z + sz * 0.5f);
            if (isWater && obj.waterVolume.enabled) {
                topZ = Cogent::Physics::WaterSystem::SampleGerstnerWave(
                    footWorldPos.x, footWorldPos.y, topZ, waterTime, obj.waterVolume
                );
            }
            if (topZ <= footWorldPos.z + 0.55f && topZ > bestZ) {
                bestZ = topZ;
                outSurfaceZ = topZ;
                if (isWater) {
                    outSurfaceKind = FootSurfaceKind::Water;
                } else {
                    std::string tag = ToLowerStr(obj.surface.materialTag + " " + obj.name);
                    if (tag.find("water") != std::string::npos || tag.find("river") != std::string::npos || tag.find("ocean") != std::string::npos) {
                        outSurfaceKind = FootSurfaceKind::Water;
                    } else if (tag.find("grass") != std::string::npos || tag.find("meadow") != std::string::npos || tag.find("turf") != std::string::npos || obj.color.g > obj.color.r * 1.25f) {
                        outSurfaceKind = FootSurfaceKind::Grass;
                    } else if (tag.find("wood") != std::string::npos || tag.find("plank") != std::string::npos || tag.find("deck") != std::string::npos) {
                        outSurfaceKind = FootSurfaceKind::Wood;
                    } else {
                        outSurfaceKind = FootSurfaceKind::Stone;
                    }
                }
            }
        }
    }
}

void SkeletonSystem::resetStats() {
    m_telemetry = SkeletonTelemetry{};
}

void SkeletonSystem::update(
    float deltaTime,
    bool isPlaying,
    std::vector<GameObject>& objects,
    const Cogent::Physics::WindSystem* windSystem,
    const Cogent::Physics::WaterSystem* waterSystem,
    const FootstepCallback& onFootstep
) {
    auto t0 = std::chrono::high_resolution_clock::now();
    const float dt = std::clamp(deltaTime, 0.0005f, 0.05f);
    if (isPlaying) m_time += dt;

    const float waterTime = m_time;
    (void)waterSystem;

    m_telemetry.activeRigs         = 0;
    m_telemetry.totalBones         = 0;
    m_telemetry.activeFootContacts = 0;
    m_telemetry.activeSpringBones  = 0;
    m_telemetry.maxSpringAngleDeg  = 0.0f;

    // Fast lookup table: actorId -> index in objects
    std::vector<int> idToIndex;
    int maxId = 0;
    for (const auto& o : objects) {
        if (o.id > maxId) maxId = o.id;
    }
    idToIndex.assign(static_cast<size_t>(maxId + 1), -1);
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i].id >= 0 && objects[i].id <= maxId) {
            idToIndex[objects[i].id] = static_cast<int>(i);
        }
    }

    for (size_t i = 0; i < objects.size(); ++i) {
        auto& root = objects[i];
        if (!root.skeleton.enabled || root.skeleton.archetype == RigArchetype::None) continue;

        auto& skel = root.skeleton;
        if (skel.bones.empty()) {
            BuildBoneHierarchy(skel);
        }

        m_telemetry.activeRigs++;
        m_telemetry.totalBones += static_cast<uint32_t>(skel.bones.size());

        // 1. Optional autonomous patrol locomotion in Play Mode
        glm::vec3 rootPos = glm::vec3(root.model[3]);
        float facingYaw = std::atan2(root.model[1][1], root.model[1][0]) - kPi * 0.5f;

        if (isPlaying && skel.autoWalk && (skel.animState == SkeletonAnimState::Walk || skel.animState == SkeletonAnimState::Run)) {
            float speedMul = (skel.animState == SkeletonAnimState::Run) ? 1.65f : 1.0f;
            rootPos.x += skel.patrolDir * skel.moveSpeed * speedMul * dt;
            if (rootPos.x >= skel.patrolMaxX) {
                rootPos.x = skel.patrolMaxX;
                skel.patrolDir = -1.0f;
            } else if (rootPos.x <= skel.patrolMinX) {
                rootPos.x = skel.patrolMinX;
                skel.patrolDir = 1.0f;
            }
            // Face along X patrol direction (+X => local +Y points to +X => yaw = -90 deg)
            facingYaw = (skel.patrolDir >= 0.0f) ? (-kPi * 0.5f) : (kPi * 0.5f);

            // Ground follow Z cleanly
            float groundZ = rootPos.z;
            FootSurfaceKind sk = FootSurfaceKind::Stone;
            SampleSurfaceUnderFoot(rootPos + glm::vec3(0.0f, 0.0f, 0.5f), objects, waterTime, groundZ, sk);
            if (sk == FootSurfaceKind::Water) {
                // Wade slightly ankle-deep into shallow water!
                groundZ -= 0.06f;
            }
            rootPos.z += (groundZ - rootPos.z) * std::min(1.0f, dt * 12.0f);

            glm::mat4 rotZ = glm::rotate(glm::mat4(1.0f), facingYaw, glm::vec3(0.0f, 0.0f, 1.0f));
            root.prevModel = root.model;
            root.model = glm::translate(glm::mat4(1.0f), rootPos) * rotZ;
            root.localModel = root.model;
        }

        // Advance locomotion gait phase
        if (isPlaying) {
            float freq = 2.0f;
            if (skel.animState == SkeletonAnimState::Walk) freq = 4.6f * std::max(0.5f, skel.moveSpeed / 1.8f);
            else if (skel.animState == SkeletonAnimState::Run) freq = 7.4f * std::max(0.5f, skel.moveSpeed / 1.8f);
            else if (skel.animState == SkeletonAnimState::Wave) freq = 4.0f;
            skel.gaitPhase += dt * freq;
            if (skel.gaitPhase > 1000.0f) skel.gaitPhase -= 1000.0f;
        }

        const float ph = skel.gaitPhase;
        const float sc = std::clamp(skel.heightMeters / 1.80f, 0.35f, 4.0f);
        const bool moving = isPlaying && (skel.animState == SkeletonAnimState::Walk || skel.animState == SkeletonAnimState::Run);
        const float stride = (isPlaying && skel.animState == SkeletonAnimState::Run) ? 0.44f : (moving ? 0.28f : 0.0f);
        const float lift   = (isPlaying && skel.animState == SkeletonAnimState::Run) ? 0.24f : (moving ? 0.15f : 0.0f);
        // [FIX-32] Keep rest-pose bones dead-accurate in Edit Mode (0 idle bob drift while inspecting T/A-Pose!)
        const float bobZ   = isPlaying
            ? (moving ? (std::abs(std::sin(ph)) * 0.055f * sc) : (std::sin(ph * 0.8f) * 0.018f * sc))
            : 0.0f;

        // Extract clean unit rotation matrix of root (Z-up) for limb orientation/wind drag, and FULL model matrix for exact mesh-locked bones!
        glm::vec3 axisX = glm::normalize(glm::vec3(root.model[0]));
        glm::vec3 axisY = glm::normalize(glm::vec3(root.model[1]));
        glm::vec3 axisZ = glm::normalize(glm::vec3(root.model[2]));
        // [OLD CODE] auto toWorld = [&](const glm::vec3& localP) -> glm::vec3 { return rootPos + axisX * localP.x + axisY * localP.y + axisZ * localP.z; };
        auto toWorld = [&](const glm::vec3& localP) -> glm::vec3 {
            return glm::vec3(root.model * glm::vec4(localP, 1.0f));
        };

        // 2. Evaluate FK pose for every bone + SpringBone Wind deflection
        if (skel.hasActivePoseOverride) {
            // [FIX-42] Animated / Physics Pose Override active: derive worldPos & worldDir directly from currentLocalMatrix!
            for (size_t bi = 0; bi < skel.bones.size(); ++bi) {
                auto& bone = skel.bones[bi];
                if (bone.contactFlash > 0.0f) {
                    bone.contactFlash = std::max(0.0f, bone.contactFlash - dt * 2.8f);
                }
                bone.worldPos = toWorld(glm::vec3(bone.currentLocalMatrix[3]));
            }
            for (size_t bi = 0; bi < skel.bones.size(); ++bi) {
                auto& bone = skel.bones[bi];
                if (bone.parentBoneIndex >= 0 && bone.parentBoneIndex < static_cast<int>(skel.bones.size())) {
                    glm::vec3 d = bone.worldPos - skel.bones[bone.parentBoneIndex].worldPos;
                    float dl = glm::length(d);
                    bone.worldDir = (dl > 1e-4f) ? (d / dl) : glm::vec3(0.0f, 0.0f, 1.0f);
                }
            }
        } else {
        for (size_t bi = 0; bi < skel.bones.size(); ++bi) {
            auto& bone = skel.bones[bi];
            glm::vec3 localP = bone.localRestPos;

            if (bone.contactFlash > 0.0f) {
                bone.contactFlash = std::max(0.0f, bone.contactFlash - dt * 2.8f);
            }

            // Procedural anatomical animation offsets (Z-up, +Y forward)
            if (bone.role == BodyPartRole::Pelvis || bone.role == BodyPartRole::Torso || bone.role == BodyPartRole::Head) {
                localP.z += bobZ;
                if (moving) {
                    localP.x += std::sin(ph) * 0.025f * sc;
                    if (bone.role == BodyPartRole::Head) {
                        localP.y += 0.03f * sc;
                    }
                }
            } else if (bone.role == BodyPartRole::LeftFoot || bone.role == BodyPartRole::RightFoot) {
                float legPh = (bone.role == BodyPartRole::LeftFoot) ? ph : (ph + kPi);
                float swingY = std::sin(legPh) * stride * sc;
                float swingZ = std::max(0.0f, std::cos(legPh)) * lift * sc;
                localP.y += swingY;
                localP.z += swingZ;
            } else if (bone.role == BodyPartRole::LeftLeg || bone.role == BodyPartRole::RightLeg) {
                float legPh = (bone.role == BodyPartRole::LeftLeg) ? ph : (ph + kPi);
                float factor = (bone.name.find("Shin") != std::string::npos || bone.name.find("Lower") != std::string::npos) ? 0.65f : 0.30f;
                localP.y += std::sin(legPh) * stride * factor * sc;
                localP.z += std::max(0.0f, std::cos(legPh)) * lift * factor * 0.7f * sc + bobZ * 0.4f;
            } else if (bone.role == BodyPartRole::LeftArm || bone.role == BodyPartRole::RightArm) {
                bool isLeft = (bone.role == BodyPartRole::LeftArm);
                if (skel.animState == SkeletonAnimState::Wave && !isLeft) {
                    float factor = (bone.name.find("Hand") != std::string::npos) ? 1.0f : ((bone.name.find("Forearm") != std::string::npos) ? 0.7f : 0.35f);
                    localP.z += 0.62f * factor * sc;
                    localP.x += std::sin(ph * 1.4f) * 0.22f * factor * sc;
                } else {
                    // Counter-swing arms opposite to legs!
                    float armPh = isLeft ? (ph + kPi) : ph;
                    float factor = (bone.name.find("Hand") != std::string::npos || bone.name.find("Lower") != std::string::npos) ? 1.0f : 0.55f;
                    localP.y += std::sin(armPh) * stride * 0.85f * factor * sc;
                    localP.z += bobZ;
                }
            } else if (bone.role == BodyPartRole::Wing) {
                float flap = std::sin(ph * 1.6f) * ((bone.name.find("Tip") != std::string::npos) ? 0.36f : 0.16f) * sc;
                localP.z += flap + bobZ;
            }

            glm::vec3 worldP = toWorld(localP);

            // SpringBone Wind Coupling (Hair / Cloth / Tail — active in Play Mode so Edit Mode T/A-Pose stays 100% locked!)
            if (isPlaying && bone.hasSpringBone) {
                m_telemetry.activeSpringBones++;
                GameObject* childPtr = nullptr;
                if (bone.boundActorId >= 0 && bone.boundActorId <= maxId && idToIndex[bone.boundActorId] >= 0) {
                    childPtr = &objects[idToIndex[bone.boundActorId]];
                }

                glm::vec3 windVec(0.0f);
                if (windSystem && windSystem->GetConfig().enabled) {
                    windVec = windSystem->sampleWindVelocity(worldP, m_time);
                } else {
                    // Subtle ambient breeze even if global wind panel is off
                    windVec = glm::vec3(2.2f, 0.5f, 0.1f);
                }

                // Respect Camera-Ray Binary Sleep if bound child is sleeping!
                bool skipSpring = (childPtr && childPtr->wind.enabled && childPtr->wind.sleepOffCamera && !childPtr->wind.awakeByCamRay && windSystem && windSystem->GetConfig().cameraRayBinarySleep);
                if (!skipSpring) {
                    float stiff = childPtr ? childPtr->springBone.stiffness : 22.0f;
                    float damp  = childPtr ? childPtr->springBone.damping   : 5.5f;
                    float wInf  = childPtr ? childPtr->springBone.windInfluence : 1.15f;
                    float maxDeg = childPtr ? childPtr->springBone.maxAngleDeg : 58.0f;

                    // Character forward walk breeze + real 3D WindSystem gust + organic flutter
                    glm::vec3 walkDrag = moving ? (-axisY * (skel.moveSpeed * 0.75f)) : glm::vec3(0.0f);
                    float flutter = std::sin(m_time * 7.2f + worldP.x * 1.9f + static_cast<float>(bi)) * 0.35f;
                    glm::vec3 targetOffset = (windVec * 0.042f * wInf + walkDrag * 0.06f) * sc;
                    targetOffset.z += flutter * 0.06f * sc;

                    // Clamp max deflection length relative to ~0.45m strand
                    float maxDisp = 0.45f * sc * std::sin(glm::radians(std::clamp(maxDeg, 10.0f, 82.0f)));
                    float tLen = glm::length(targetOffset);
                    if (tLen > maxDisp && tLen > 1e-5f) {
                        targetOffset *= (maxDisp / tLen);
                    }

                    if (childPtr) {
                        glm::vec3 accel = (targetOffset - childPtr->springBone.tipOffset) * stiff - childPtr->springBone.tipVelocity * damp;
                        childPtr->springBone.tipVelocity += accel * dt;
                        childPtr->springBone.tipOffset   += childPtr->springBone.tipVelocity * dt;
                        float oLen = glm::length(childPtr->springBone.tipOffset);
                        if (oLen > maxDisp && oLen > 1e-5f) {
                            childPtr->springBone.tipOffset *= (maxDisp / oLen);
                        }
                        worldP += childPtr->springBone.tipOffset;
                        float angDeg = glm::degrees(std::atan2(oLen, 0.45f * sc));
                        childPtr->springBone.currentAngleDeg = angDeg;
                        if (angDeg > m_telemetry.maxSpringAngleDeg) {
                            m_telemetry.maxSpringAngleDeg = angDeg;
                        }
                    } else {
                        worldP += targetOffset;
                        float angDeg = glm::degrees(std::atan2(glm::length(targetOffset), 0.45f * sc));
                        if (angDeg > m_telemetry.maxSpringAngleDeg) {
                            m_telemetry.maxSpringAngleDeg = angDeg;
                        }
                    }
                }
            }

            bone.worldPos = worldP;
            if (bone.parentBoneIndex >= 0 && bone.parentBoneIndex < static_cast<int>(skel.bones.size())) {
                glm::vec3 d = bone.worldPos - skel.bones[bone.parentBoneIndex].worldPos;
                float dl = glm::length(d);
                bone.worldDir = (dl > 1e-4f) ? (d / dl) : glm::vec3(0.0f, 0.0f, 1.0f);
            }

            // 3. FootContact Sound Detector (Ground / Grass / Water / Wood)
            if (bone.hasFootContact) {
                m_telemetry.activeFootContacts++;
                GameObject* footActor = nullptr;
                if (bone.boundActorId >= 0 && bone.boundActorId <= maxId && idToIndex[bone.boundActorId] >= 0) {
                    footActor = &objects[idToIndex[bone.boundActorId]];
                }

                if (isPlaying && footActor && footActor->footContact.enabled) {
                    auto& fc = footActor->footContact;
                    if (fc.cooldownTimer > 0.0f) fc.cooldownTimer = std::max(0.0f, fc.cooldownTimer - dt);

                    float surfZ = 0.0f;
                    FootSurfaceKind surfKind = FootSurfaceKind::Stone;
                    SampleSurfaceUnderFoot(bone.worldPos, objects, waterTime, surfZ, surfKind);

                    bool groundedNow = (bone.worldPos.z <= surfZ + fc.triggerHeight);
                    // Trigger footstep on touchdown edge (swing -> stance)
                    if (groundedNow && !fc.wasGrounded && fc.cooldownTimer <= 0.0f) {
                        fc.cooldownTimer  = fc.cooldownSec;
                        fc.lastSurface    = surfKind;
                        fc.lastContactPos = glm::vec3(bone.worldPos.x, bone.worldPos.y, surfZ);
                        fc.stepCount++;
                        bone.contactFlash = 1.0f;

                        m_telemetry.totalFootsteps++;
                        if (surfKind == FootSurfaceKind::Stone) m_telemetry.stepsStone++;
                        else if (surfKind == FootSurfaceKind::Grass) m_telemetry.stepsGrass++;
                        else if (surfKind == FootSurfaceKind::Water) m_telemetry.stepsWater++;
                        else if (surfKind == FootSurfaceKind::Wood)  m_telemetry.stepsWood++;

                        if (onFootstep) {
                            FootstepEvent ev{};
                            ev.actorIndex  = static_cast<int>(i);
                            ev.boneIndex   = static_cast<int>(bi);
                            ev.worldPos    = fc.lastContactPos;
                            ev.surfaceKind = surfKind;
                            ev.volume      = fc.volume;
                            ev.wavPath     = FootstepWavForSurface(surfKind);
                            onFootstep(ev);
                        }
                    }
                    fc.wasGrounded = groundedNow;
                }
            }
        }
        } // end else (!hasActivePoseOverride)

        // 4. Drive articulated child body-part GameObjects cleanly from evaluated bone world positions!
        for (size_t bi = 0; bi < skel.bones.size(); ++bi) {
            const auto& bone = skel.bones[bi];
            if (bone.boundActorId < 0 || bone.boundActorId > maxId) continue;
            int childIdx = idToIndex[bone.boundActorId];
            if (childIdx < 0) continue;

            auto& child = objects[childIdx];
            child.prevModel = child.model;

            glm::vec3 pA = (bone.parentBoneIndex >= 0 && bone.parentBoneIndex < static_cast<int>(skel.bones.size()))
                ? skel.bones[bone.parentBoneIndex].worldPos : bone.worldPos;
            glm::vec3 pB = bone.worldPos;

            switch (bone.role) {
                case BodyPartRole::Head: {
                    glm::mat4 rot = glm::mat4(1.0f);
                    rot[0] = glm::vec4(axisX, 0.0f);
                    rot[1] = glm::vec4(axisY, 0.0f);
                    rot[2] = glm::vec4(axisZ, 0.0f);
                    child.model = glm::translate(glm::mat4(1.0f), pB) * rot * glm::scale(glm::mat4(1.0f), glm::vec3(0.26f, 0.28f, 0.30f) * sc);
                    break;
                }
                case BodyPartRole::Torso: {
                    glm::vec3 pLow = (skel.bones.size() > 1) ? skel.bones[1].worldPos : (pB - glm::vec3(0, 0, 0.35f * sc));
                    glm::vec3 pHi  = (skel.bones.size() > 3) ? skel.bones[3].worldPos : pB;
                    if (skel.archetype == RigArchetype::LifeformQuadruped && skel.bones.size() > 3) {
                        child.model = BuildLimbMatrix(pLow, pHi, 0.38f * sc, 0.34f * sc);
                    } else {
                        child.model = BuildLimbMatrix(pLow, pHi, 0.42f * sc, 0.24f * sc);
                    }
                    break;
                }
                case BodyPartRole::Pelvis: {
                    glm::mat4 rot = glm::mat4(1.0f);
                    rot[0] = glm::vec4(axisX, 0.0f);
                    rot[1] = glm::vec4(axisY, 0.0f);
                    rot[2] = glm::vec4(axisZ, 0.0f);
                    child.model = glm::translate(glm::mat4(1.0f), pB) * rot * glm::scale(glm::mat4(1.0f), glm::vec3(0.36f, 0.22f, 0.18f) * sc);
                    break;
                }
                case BodyPartRole::LeftArm:
                case BodyPartRole::RightArm: {
                    int tipIdx = static_cast<int>(bi);
                    if (skel.archetype == RigArchetype::Humanoid) {
                        tipIdx = (bone.role == BodyPartRole::LeftArm) ? 12 : 16;
                    } else if (skel.archetype == RigArchetype::LifeformQuadruped) {
                        tipIdx = (bone.role == BodyPartRole::LeftArm) ? 10 : 13;
                    }
                    glm::vec3 pEnd = (tipIdx >= 0 && tipIdx < static_cast<int>(skel.bones.size())) ? skel.bones[tipIdx].worldPos : pB;
                    child.model = BuildLimbMatrix(pB, pEnd, 0.12f * sc, 0.12f * sc);
                    break;
                }
                case BodyPartRole::LeftLeg:
                case BodyPartRole::RightLeg: {
                    int footIdx = static_cast<int>(bi);
                    if (skel.archetype == RigArchetype::Humanoid) {
                        footIdx = (bone.role == BodyPartRole::LeftLeg) ? 19 : 22;
                    } else if (skel.archetype == RigArchetype::LifeformQuadruped) {
                        footIdx = (bone.role == BodyPartRole::LeftLeg) ? 16 : 18;
                    }
                    glm::vec3 pEnd = (footIdx >= 0 && footIdx < static_cast<int>(skel.bones.size())) ? skel.bones[footIdx].worldPos : pB;
                    child.model = BuildLimbMatrix(pB, pEnd, 0.15f * sc, 0.15f * sc);
                    break;
                }
                case BodyPartRole::LeftFoot:
                case BodyPartRole::RightFoot: {
                    glm::mat4 rot = glm::mat4(1.0f);
                    rot[0] = glm::vec4(axisX, 0.0f);
                    rot[1] = glm::vec4(axisY, 0.0f);
                    rot[2] = glm::vec4(axisZ, 0.0f);
                    child.model = glm::translate(glm::mat4(1.0f), pB + glm::vec3(0.0f, 0.0f, 0.04f * sc))
                                * rot * glm::scale(glm::mat4(1.0f), glm::vec3(0.14f, 0.28f, 0.10f) * sc);
                    break;
                }
                case BodyPartRole::Hair: {
                    child.model = BuildLimbMatrix(pA, pB, 0.18f * sc, 0.16f * sc);
                    break;
                }
                case BodyPartRole::Cloth: {
                    glm::vec3 pCapeStart = (skel.bones.size() > 3) ? skel.bones[3].worldPos : pA;
                    child.model = BuildLimbMatrix(pCapeStart, pB, 0.44f * sc, 0.07f * sc);
                    break;
                }
                case BodyPartRole::Tail: {
                    glm::vec3 pTailStart = (skel.bones.size() > 1) ? skel.bones[1].worldPos : pA;
                    child.model = BuildLimbMatrix(pTailStart, pB, 0.11f * sc, 0.11f * sc);
                    break;
                }
                default: {
                    child.model = glm::translate(glm::mat4(1.0f), pB) * glm::scale(glm::mat4(1.0f), glm::vec3(0.22f * sc));
                    break;
                }
            }
            child.localModel = child.model;
            child.updateWorldAABB(glm::vec3(-0.5f), glm::vec3(0.5f));
        }

        // [FIX-57] Animation IK Suite (Foot IK, Look-At IK, Right-Hand Two-Bone IK, FABRIK Chain)
        // Strictly respects Fix-48 Edit-Mode isolation: runs only in Play Mode or when user enables previewIKInEdit!
        bool ikSolvedAny = false;
        const bool ikActiveNow = (isPlaying || skel.ikConfig.previewIKInEdit) && !skel.bones.empty();
        if (ikActiveNow) {
            const auto& ik = skel.ikConfig;
            if (ik.enableFootIK && ik.footIKWeight > 0.001f) {
                ikSolvedAny |= IKSolver::SolveFootIK(root, objects, m_time, ik.maxPelvisDrop, ik.footHeightOffset, ik.footIKWeight);
            }
            if (ik.enableLookAtIK && ik.lookAtWeight > 0.001f) {
                ikSolvedAny |= IKSolver::SolveLookAtIK(root, ik.lookAtTarget, ik.lookAtMaxYawDeg, ik.lookAtMaxPitchDeg, ik.lookAtWeight, ik.lookAtChestShare);
            }
            if (ik.enableHandIK && ik.rightHandWeight > 0.001f) {
                if (!skel.humanoidAvatar.configured) AutoMapHumanoidAvatar(skel);
                int rUp   = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightUpperArm);
                int rLow  = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightLowerArm);
                int rHand = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightHand);
                if (rUp >= 0 && rLow >= 0 && rHand >= 0) {
                    ikSolvedAny |= IKSolver::ApplyTwoBoneIKToSkeleton(root, rUp, rLow, rHand, ik.rightHandTarget, ik.rightHandPole, ik.rightHandWeight);
                }
            }
            if (ik.enableFabrik && ik.fabrikWeight > 0.001f && ik.fabrikRootBone >= 0 && ik.fabrikTipBone >= 0) {
                auto chain = IKSolver::BuildBoneChain(skel, ik.fabrikRootBone, ik.fabrikTipBone);
                if (chain.size() >= 2) {
                    ikSolvedAny |= IKSolver::ApplyFABRIKToSkeleton(root, chain, ik.fabrikTarget, ik.fabrikWeight, ik.fabrikConeDeg);
                }
            }
            if (ikSolvedAny) {
                for (auto& b : skel.bones) b.basePoseLocalMatrix = b.currentLocalMatrix;
            }
        }

        // [FIX-44 / FIX-112] Always-Live 120 Hz Cosserat Hair + Coupled XPBD Cloth Solver!
        // Runs automatically whenever Play Mode, previewPhysicsInEdit, Wind Edit Mode, OR an active
        // imported/authored animation pose is driving the rig (so hair & scarf NEVER freeze during animations!)
        bool physicsActiveNow = skel.enableBonePhysics &&
            (isPlaying || skel.previewPhysicsInEdit || skel.hasActivePoseOverride ||
             (windSystem && windSystem->GetConfig().animateInEditMode));
        int physBonesSolved = 0;
        if (physicsActiveNow && !skel.bones.empty()) {
            float maxDefl = 0.0f;
            physBonesSolved = StepSpringBoneXPBD(root, dt, windSystem, m_time, &maxDefl);
            if (physBonesSolved > 0) {
                m_telemetry.activeSpringBones += static_cast<uint32_t>(physBonesSolved);
                if (maxDefl > m_telemetry.maxSpringAngleDeg) m_telemetry.maxSpringAngleDeg = maxDefl;
            }
        } else if (!skel.bones.empty()) {
            // Keep root velocity reference fresh & reset Verlet state when physics is paused in Edit Mode
            skel.prevRootWorldPos = glm::vec3(root.model[3]);
            skel.hasPrevRootPos   = true;
            skel.physAccumSec     = 0.0f;
            for (auto& b : skel.bones) b.physInitialized = false;
        }

        // [FIX-41 / FIX-44] Build per-rig GPU Linear Blend Skinning matrix palette (currentLocalMatrix * inverseBindMatrix)
        if (!skel.bones.empty()) {
            const size_t nBones = std::min<size_t>(skel.bones.size(), MAX_SKIN_BONES_PER_ACTOR);
            if (skel.skinMatrices.size() != nBones) {
                skel.skinMatrices.assign(nBones, glm::mat4(1.0f));
            }
            if (skel.hasActivePoseOverride || physBonesSolved > 0 || ikSolvedAny) {
                for (size_t bi = 0; bi < nBones; ++bi) {
                    skel.skinMatrices[bi] = skel.bones[bi].currentLocalMatrix * skel.bones[bi].inverseBindMatrix;
                }
            } else {
                for (size_t bi = 0; bi < nBones; ++bi) {
                    skel.skinMatrices[bi] = glm::mat4(1.0f);
                }
            }
        }
    }

    // [FIX-45] Sync any actor attached to a Bone Socket (weapons, hats, VFX emitters, lights follow live bone transform!)
    for (size_t i = 0; i < objects.size(); ++i) {
        auto& att = objects[i];
        if (att.attachedBoneParentId < 0 || att.attachedBoneIndex < 0) continue;
        if (att.attachedBoneParentId > maxId) continue;
        int hostIdx = idToIndex[att.attachedBoneParentId];
        if (hostIdx < 0 || hostIdx == static_cast<int>(i)) continue;
        const auto& host = objects[hostIdx];
        if (!host.skeleton.enabled || att.attachedBoneIndex >= static_cast<int>(host.skeleton.bones.size())) continue;
        const auto& bone = host.skeleton.bones[static_cast<size_t>(att.attachedBoneIndex)];
        glm::mat4 boneWorldMat = host.model * bone.currentLocalMatrix;
        att.prevModel = att.model;
        att.model     = boneWorldMat * att.localModel;
        att.updateWorldAABB(glm::vec3(-0.5f), glm::vec3(0.5f));
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    m_telemetry.lastTickMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

// ============================================================================
// [FIX-42 / FIX-50] UNIVERSAL 55-SLOT HUMANOID AVATAR MAPPER & SPACE-NORMALIZED RETARGETER
// 100% Global & Engine-Neutral: Generic Anatomy + Pure Skeleton Topology Solver!
// ============================================================================
namespace {

/* [OLD CODE - Fix-42 limited 22-slot enum with game-specific comments replaced by global 55-slot HumanoidBoneSlot in Core/Types.hpp!]
enum class HumanoidSlot : int {
    None = 0, Hips, Spine, Spine1, Chest, Neck, Head, ...
};
*/

std::string StripBoneNamespaceAndPunct(const std::string& raw) {
    std::string s = ToLowerStr(raw);
    // Strip standard DCC/rig namespaces like "prefix:", "Armature|"
    size_t colon = s.rfind(':');
    if (colon != std::string::npos) s = s.substr(colon + 1);
    size_t pipe = s.rfind('|');
    if (pipe != std::string::npos) s = s.substr(pipe + 1);
    if (s.rfind("mixamorig", 0) == 0) s = s.substr(9);
    if (s.rfind("character1_", 0) == 0) s = s.substr(11);
    if (s.rfind("bip01 ", 0) == 0) s = s.substr(6);
    if (s.rfind("bip01_", 0) == 0) s = s.substr(6);
    if (s.rfind("bip001 ", 0) == 0) s = s.substr(7);
    if (s.rfind("bip001_", 0) == 0) s = s.substr(7);
    // [FIX-123] Support concatenated 3dsMax/UE/WuWa Bip001 naming (e.g. Bip001Pelvis, Bip001Spine2, Bip001LUpperArm)
    if (s.rfind("bip001", 0) == 0 && s.size() > 6) s = s.substr(6);
    else if (s.rfind("bip01", 0) == 0 && s.size() > 5) s = s.substr(5);

    std::string out;
    out.reserve(s.size());
    for (char c : s) {
        if (std::isalnum(static_cast<unsigned char>(c))) out.push_back(c);
    }
    return out;
}

bool IsHelperOrTwistBone(const std::string& lowRaw) {
    return (lowRaw.find("part1") != std::string::npos ||
            lowRaw.find("part2") != std::string::npos ||
            lowRaw.find("twist") != std::string::npos ||
            lowRaw.find("roll")  != std::string::npos ||
            lowRaw.find("helper") != std::string::npos ||
            lowRaw.find("_nub")  != std::string::npos ||
            lowRaw.find("_end")  != std::string::npos ||
            lowRaw.find("ik_")   != std::string::npos ||
            lowRaw.find("_ik")   != std::string::npos ||
            lowRaw.find("pole")  != std::string::npos ||
            lowRaw.find("ctrl")  != std::string::npos);
}

// Returns -1 = Left, +1 = Right, 0 = Center/Unmarked
int DetectBoneSide(const std::string& lowRaw) {
    if (lowRaw.find("left") != std::string::npos)  return -1;
    if (lowRaw.find("right") != std::string::npos) return +1;
    auto endsWith = [&](const char* suf) {
        size_t sl = std::strlen(suf);
        return lowRaw.size() >= sl && lowRaw.compare(lowRaw.size() - sl, sl, suf) == 0;
    };
    if (endsWith("_l") || endsWith(".l") || endsWith("-l") || lowRaw.find("_l_") != std::string::npos ||
        lowRaw.rfind("l_", 0) == 0 || lowRaw.rfind("l.", 0) == 0 || lowRaw.find(" l ") != std::string::npos) return -1;
    if (endsWith("_r") || endsWith(".r") || endsWith("-r") || lowRaw.find("_r_") != std::string::npos ||
        lowRaw.rfind("r_", 0) == 0 || lowRaw.rfind("r.", 0) == 0 || lowRaw.find(" r ") != std::string::npos) return +1;
    // [FIX-123] Concatenated Bip001L / Bip001R limb prefixes (e.g. Bip001LUpperArm, Bip001RThigh, Bip001LFoot)
    auto checkBipConcatSide = [&](const char* pref) -> int {
        const size_t pl = std::strlen(pref);
        if (lowRaw.rfind(pref, 0) != 0 || lowRaw.size() <= pl + 2) return 0;
        const char sc = lowRaw[pl];
        if (sc != 'l' && sc != 'r') return 0;
        const std::string tail = lowRaw.substr(pl + 1);
        if (tail.rfind("clavicle", 0) == 0 || tail.rfind("upperarm", 0) == 0 || tail.rfind("forearm", 0) == 0 ||
            tail.rfind("hand", 0) == 0 || tail.rfind("finger", 0) == 0 || tail.rfind("thigh", 0) == 0 ||
            tail.rfind("calf", 0) == 0 || tail.rfind("foot", 0) == 0 || tail.rfind("toe", 0) == 0 ||
            tail.rfind("shoulder", 0) == 0 || tail.rfind("elbow", 0) == 0 || tail.rfind("knee", 0) == 0 ||
            tail.rfind("leg", 0) == 0 || tail.rfind("arm", 0) == 0) {
            return (sc == 'l') ? -1 : +1;
        }
        return 0;
    };
    if (int bs = checkBipConcatSide("bip001")) return bs;
    if (int bs = checkBipConcatSide("bip01"))  return bs;
    return 0;
}

// Universal 55-slot generic anatomical classifier (returns -1 if unmapped)
int ClassifyUniversalHumanoidSlot(const std::string& rawName, bool hasSeparateClavicleAndElbow) {
    std::string low = ToLowerStr(rawName);
    if (IsHelperOrTwistBone(low)) return -1;

    // Ignore secondary physics/cloth/hair/accessory chains so they never hijack core anatomy
    if (low.find("hair") != std::string::npos || low.find("skirt") != std::string::npos ||
        low.find("cloth") != std::string::npos || low.find("cape") != std::string::npos ||
        low.find("ribbon") != std::string::npos || low.find("weapon") != std::string::npos ||
        low.find("brow") != std::string::npos || low.find("breast") != std::string::npos ||
        low.find("boob") != std::string::npos || low.find("sleeve") != std::string::npos) {
        return -1;
    }

    int side = DetectBoneSide(low);
    std::string norm = StripBoneNamespaceAndPunct(rawName);

    // 1. Optional Head Extras (Jaw / LeftEye / RightEye)
    if (norm.find("jaw") != std::string::npos) return static_cast<int>(HumanoidBoneSlot::Jaw);
    if (norm.find("eye") != std::string::npos && norm.find("lash") == std::string::npos && norm.find("lid") == std::string::npos) {
        if (side < 0) return static_cast<int>(HumanoidBoneSlot::LeftEye);
        if (side > 0) return static_cast<int>(HumanoidBoneSlot::RightEye);
        return -1;
    }

    // 2. Optional Hand Fingers (30 slots: Thumb/Index/Middle/Ring/Little x 1/2/3)
    if (side != 0) {
        int fGroup = -1;
        if (norm.find("thumb") != std::string::npos) fGroup = 0;
        else if (norm.find("index") != std::string::npos) fGroup = 1;
        else if (norm.find("middle") != std::string::npos) fGroup = 2;
        else if (norm.find("ring") != std::string::npos) fGroup = 3;
        else if (norm.find("little") != std::string::npos || norm.find("pinky") != std::string::npos) fGroup = 4;
        if (fGroup >= 0) {
            int seg = 0;
            if (norm.find("3") != std::string::npos || norm.find("distal") != std::string::npos || norm.find("tip") != std::string::npos) seg = 2;
            else if (norm.find("2") != std::string::npos || norm.find("interm") != std::string::npos || norm.find("mid") != std::string::npos) seg = 1;
            else seg = 0;
            int base = (side < 0) ? static_cast<int>(HumanoidBoneSlot::LeftThumbProximal)
                                  : static_cast<int>(HumanoidBoneSlot::RightThumbProximal);
            return base + fGroup * 3 + seg;
        }
    }

    // 3. Center Spine / Pelvis / Neck / Head
    if (side == 0) {
        if (norm == "hips" || norm == "pelvis" || norm == "rootm" || norm == "hip" || norm == "bip01pelvis") {
            return static_cast<int>(HumanoidBoneSlot::Hips);
        }
        if (norm.find("head") != std::string::npos || norm.find("skull") != std::string::npos) {
            return static_cast<int>(HumanoidBoneSlot::Head);
        }
        if (norm.find("neck") != std::string::npos) {
            return static_cast<int>(HumanoidBoneSlot::Neck);
        }
        if (norm.find("upperchest") != std::string::npos || norm == "spine3" || norm == "spine03") {
            return static_cast<int>(HumanoidBoneSlot::UpperChest);
        }
        if (norm.find("chest") != std::string::npos || norm == "spine2" || norm == "spine02" || norm == "spine2m") {
            return static_cast<int>(HumanoidBoneSlot::Chest);
        }
        if (norm == "spine1" || norm == "spine01" || norm == "spine1m") {
            return hasSeparateClavicleAndElbow
                ? static_cast<int>(HumanoidBoneSlot::Spine)
                : static_cast<int>(HumanoidBoneSlot::Chest);
        }
        if (norm == "spine" || norm == "spinem" || norm == "waist") {
            return static_cast<int>(HumanoidBoneSlot::Spine);
        }
        return -1;
    }

    // 4. Sided Limbs (Left = -1, Right = +1)
    const bool L = (side < 0);
    if (norm.find("scapula") != std::string::npos || norm.find("clavicle") != std::string::npos || norm.find("collar") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftShoulder : HumanoidBoneSlot::RightShoulder);
    }
    if (norm.find("shoulder") != std::string::npos) {
        // Structural rule: if rig already uses Clavicle/Scapula + Elbow naming, "Shoulder" is the UpperArm joint!
        if (hasSeparateClavicleAndElbow) {
            return static_cast<int>(L ? HumanoidBoneSlot::LeftUpperArm : HumanoidBoneSlot::RightUpperArm);
        }
        return static_cast<int>(L ? HumanoidBoneSlot::LeftShoulder : HumanoidBoneSlot::RightShoulder);
    }
    if (norm.find("forearm") != std::string::npos || norm.find("lowerarm") != std::string::npos || norm.find("elbow") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftLowerArm : HumanoidBoneSlot::RightLowerArm);
    }
    if (norm.find("upperarm") != std::string::npos || norm.find("uparm") != std::string::npos || norm.find("arm") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftUpperArm : HumanoidBoneSlot::RightUpperArm);
    }
    if (norm.find("hand") != std::string::npos || norm.find("wrist") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftHand : HumanoidBoneSlot::RightHand);
    }
    if (norm.find("upleg") != std::string::npos || norm.find("upperleg") != std::string::npos ||
        norm.find("thigh") != std::string::npos || (norm.find("hip") != std::string::npos && side != 0)) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftUpperLeg : HumanoidBoneSlot::RightUpperLeg);
    }
    if (norm.find("calf") != std::string::npos || norm.find("shin") != std::string::npos ||
        norm.find("knee") != std::string::npos || norm.find("lowerleg") != std::string::npos ||
        norm.find("leg") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftLowerLeg : HumanoidBoneSlot::RightLowerLeg);
    }
    if (norm.find("toe") != std::string::npos || norm.find("ball") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftToes : HumanoidBoneSlot::RightToes);
    }
    if (norm.find("foot") != std::string::npos || norm.find("ankle") != std::string::npos) {
        return static_cast<int>(L ? HumanoidBoneSlot::LeftFoot : HumanoidBoneSlot::RightFoot);
    }
    return -1;
}

glm::quat SafeQuatBetweenVecs(const glm::vec3& fromUnit, const glm::vec3& toUnit) {
    float d = std::clamp(glm::dot(fromUnit, toUnit), -1.0f, 1.0f);
    if (d > 0.99999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.99999f) {
        glm::vec3 ortho = (std::abs(fromUnit.z) < 0.85f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        return glm::angleAxis(kPi, glm::normalize(glm::cross(fromUnit, ortho)));
    }
    glm::vec3 axis = glm::cross(fromUnit, toUnit);
    float s = std::sqrt((1.0f + d) * 2.0f);
    float invS = 1.0f / std::max(s, 1e-6f);
    return glm::normalize(glm::quat(s * 0.5f, axis.x * invS, axis.y * invS, axis.z * invS));
}

void DecomposeLocalMatTRS(const glm::mat4& m, glm::vec3& outPos, glm::quat& outRot, glm::vec3& outScale) {
    outPos = glm::vec3(m[3]);
    glm::vec3 c0(m[0]), c1(m[1]), c2(m[2]);
    outScale.x = std::max(1e-4f, glm::length(c0));
    outScale.y = std::max(1e-4f, glm::length(c1));
    outScale.z = std::max(1e-4f, glm::length(c2));
    glm::mat3 r(c0 / outScale.x, c1 / outScale.y, c2 / outScale.z);
    if (glm::determinant(r) < 0.0f) r[0] = -r[0];
    outRot = glm::normalize(glm::quat_cast(r));
}

glm::quat ExtractBindWorldQuat(const glm::mat4& m) {
    glm::vec3 p, s;
    glm::quat q;
    DecomposeLocalMatTRS(m, p, q, s);
    return q;
}

} // anonymous namespace

// ============================================================================
// [FIX-50] UNITY-STYLE UNIVERSAL HUMANOID AVATAR AUTO-MAPPER & T-POSE CALIBRATOR
// ============================================================================
bool IsAccessoryOrAuxSuffix(const std::string& lowRaw) {
    return (lowRaw.find("_jnt")   != std::string::npos ||
            lowRaw.find("_aux")   != std::string::npos ||
            lowRaw.find("_deco")  != std::string::npos ||
            lowRaw.find("_pad")   != std::string::npos ||
            lowRaw.find("_acc")   != std::string::npos ||
            lowRaw.find("_armor") != std::string::npos ||
            lowRaw.find("_prop")  != std::string::npos ||
            lowRaw.find("_dyn")   != std::string::npos ||
            lowRaw.find("_phy")   != std::string::npos ||
            lowRaw.find("_sim")   != std::string::npos ||
            lowRaw.find("_dummy") != std::string::npos ||
            lowRaw.find("_null")  != std::string::npos);
}

int SkeletonSystem::AutoMapHumanoidAvatar(SkeletonRootComponent& skel) {
    auto& av = skel.humanoidAvatar;
    av.boneIndices.fill(-1);
    const int n = static_cast<int>(skel.bones.size());
    if (n == 0) {
        av.configured = false;
        return 0;
    }

    // Structural check: does this rig use separate Clavicle/Scapula + Elbow naming?
    bool hasSeparateClavicleAndElbow = false;
    for (int i = 0; i < n; ++i) {
        std::string low = ToLowerStr(skel.bones[i].name);
        if (low.find("scapula") != std::string::npos || low.find("elbow_") != std::string::npos ||
            low.find("elbow.") != std::string::npos || low.find("root_m") != std::string::npos) {
            hasSeparateClavicleAndElbow = true;
            break;
        }
    }

    // [FIX-102] STAGE 1: Universal Generic International Anatomy Token Matching WITH Hierarchy-Consistency Ancestor Verification!
    // Collects ALL candidate bones per slot and resolves bottom-up so true structural joints (e.g. Shoulder_L parent of Elbow_L)
    // ALWAYS beat decorative/accessory leaf bones (e.g. Shoulder_L_JNT with 0 children) regardless of bone array order!
    /* [OLD CODE - Fix-50 first-come-first-served let early accessory leaf bones like Shoulder_L_JNT hijack LeftUpperArm/RightUpperArm!]
    std::vector<uint8_t> usedBone(static_cast<size_t>(n), 0);
    for (int i = 0; i < n; ++i) {
        int slot = ClassifyUniversalHumanoidSlot(skel.bones[i].name, hasSeparateClavicleAndElbow);
        if (slot < 0 || slot >= kHumanoidSlotCount) continue;
        if (slot == static_cast<int>(HumanoidBoneSlot::Chest) && av.boneIndices[slot] >= 0) { ... }
        if (av.boneIndices[slot] < 0) {
            av.boneIndices[slot] = i;
            usedBone[i] = 1;
        }
    }
    */
    std::vector<uint8_t> usedBone(static_cast<size_t>(n), 0);
    std::vector<std::vector<int>> childrenAll(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        int p = skel.bones[i].parentBoneIndex;
        if (p >= 0 && p < n && p != i) childrenAll[static_cast<size_t>(p)].push_back(i);
    }

    // Compute subtree descendant counts (cycle-safe) & exact ancestor step distance
    std::vector<int> subtreeSize(static_cast<size_t>(n), -1);
    std::vector<uint8_t> visiting(static_cast<size_t>(n), 0);
    std::function<int(int)> calcSubtree = [&](int u) -> int {
        if (u < 0 || u >= n) return 0;
        if (subtreeSize[static_cast<size_t>(u)] >= 0) return subtreeSize[static_cast<size_t>(u)];
        if (visiting[static_cast<size_t>(u)]) return 0;
        visiting[static_cast<size_t>(u)] = 1;
        int total = 0;
        for (int c : childrenAll[static_cast<size_t>(u)]) total += 1 + calcSubtree(c);
        visiting[static_cast<size_t>(u)] = 0;
        subtreeSize[static_cast<size_t>(u)] = total;
        return total;
    };
    for (int i = 0; i < n; ++i) calcSubtree(i);

    auto ancestorDist = [&](int anc, int desc) -> int {
        if (anc < 0 || anc >= n || desc < 0 || desc >= n || anc == desc) return -1;
        int cur = skel.bones[static_cast<size_t>(desc)].parentBoneIndex;
        int steps = 1;
        while (cur >= 0 && cur < n && steps <= n) {
            if (cur == anc) return steps;
            int nxt = skel.bones[static_cast<size_t>(cur)].parentBoneIndex;
            if (nxt == cur) break;
            cur = nxt;
            ++steps;
        }
        return -1;
    };

    std::array<std::vector<int>, kHumanoidSlotCount> slotCandidates;
    for (int i = 0; i < n; ++i) {
        int slot = ClassifyUniversalHumanoidSlot(skel.bones[i].name, hasSeparateClavicleAndElbow);
        if (slot >= 0 && slot < kHumanoidSlotCount) {
            slotCandidates[static_cast<size_t>(slot)].push_back(i);
        }
    }

    auto scoreCandidate = [&](int bi, const std::vector<HumanoidBoneSlot>& desiredChildSlots) -> int {
        int sc = 0;
        const std::string low = ToLowerStr(skel.bones[static_cast<size_t>(bi)].name);
        if (IsAccessoryOrAuxSuffix(low)) sc -= 250;
        sc += std::min(subtreeSize[static_cast<size_t>(bi)], 24) * 10;
        sc -= static_cast<int>(low.size());
        for (HumanoidBoneSlot cSlot : desiredChildSlots) {
            int cBone = av.boneIndices[static_cast<int>(cSlot)];
            if (cBone < 0) continue;
            int dist = ancestorDist(bi, cBone);
            if (dist > 0) {
                sc += 1000;
                if (dist <= 2) sc += 250;
                else sc += std::max(0, 120 - dist * 10);
            }
        }
        return sc;
    };

    auto pickBestForSlot = [&](HumanoidBoneSlot slot, const std::vector<HumanoidBoneSlot>& desiredChildSlots) {
        const int s = static_cast<int>(slot);
        const auto& cands = slotCandidates[static_cast<size_t>(s)];
        if (cands.empty() || av.boneIndices[s] >= 0) return;
        int bestBi = -1;
        int bestSc = -1000000000;
        for (int bi : cands) {
            if (usedBone[static_cast<size_t>(bi)]) continue;
            int sc = scoreCandidate(bi, desiredChildSlots);
            if (sc > bestSc) {
                bestSc = sc;
                bestBi = bi;
            }
        }
        if (bestBi >= 0) {
            av.boneIndices[s] = bestBi;
            usedBone[static_cast<size_t>(bestBi)] = 1;
        }
    };

    // Pass 1A: Distal leaves (Fingers distal->interm->proximal, Hands, Toes, Head, Jaw, Eyes)
    for (int sideBase : { static_cast<int>(HumanoidBoneSlot::LeftThumbProximal), static_cast<int>(HumanoidBoneSlot::RightThumbProximal) }) {
        for (int fg = 0; fg < 5; ++fg) {
            const auto sProx = static_cast<HumanoidBoneSlot>(sideBase + fg * 3 + 0);
            const auto sMid  = static_cast<HumanoidBoneSlot>(sideBase + fg * 3 + 1);
            const auto sDist = static_cast<HumanoidBoneSlot>(sideBase + fg * 3 + 2);
            pickBestForSlot(sDist, {});
            pickBestForSlot(sMid,  { sDist });
            pickBestForSlot(sProx, { sMid, sDist });
        }
    }
    pickBestForSlot(HumanoidBoneSlot::LeftHand,  { HumanoidBoneSlot::LeftIndexProximal,  HumanoidBoneSlot::LeftMiddleProximal,  HumanoidBoneSlot::LeftThumbProximal });
    pickBestForSlot(HumanoidBoneSlot::RightHand, { HumanoidBoneSlot::RightIndexProximal, HumanoidBoneSlot::RightMiddleProximal, HumanoidBoneSlot::RightThumbProximal });
    pickBestForSlot(HumanoidBoneSlot::LeftToes,  {});
    pickBestForSlot(HumanoidBoneSlot::RightToes, {});
    pickBestForSlot(HumanoidBoneSlot::Jaw,       {});
    pickBestForSlot(HumanoidBoneSlot::LeftEye,   {});
    pickBestForSlot(HumanoidBoneSlot::RightEye,  {});
    pickBestForSlot(HumanoidBoneSlot::Head,      { HumanoidBoneSlot::Jaw, HumanoidBoneSlot::LeftEye, HumanoidBoneSlot::RightEye });

    // Pass 1B: Limb chains bottom-up (Foot -> LowerLeg -> UpperLeg, LowerArm -> UpperArm -> Shoulder, Neck)
    pickBestForSlot(HumanoidBoneSlot::LeftFoot,      { HumanoidBoneSlot::LeftToes });
    pickBestForSlot(HumanoidBoneSlot::RightFoot,     { HumanoidBoneSlot::RightToes });
    pickBestForSlot(HumanoidBoneSlot::LeftLowerLeg,  { HumanoidBoneSlot::LeftFoot, HumanoidBoneSlot::LeftToes });
    pickBestForSlot(HumanoidBoneSlot::RightLowerLeg, { HumanoidBoneSlot::RightFoot, HumanoidBoneSlot::RightToes });
    pickBestForSlot(HumanoidBoneSlot::LeftUpperLeg,  { HumanoidBoneSlot::LeftLowerLeg, HumanoidBoneSlot::LeftFoot });
    pickBestForSlot(HumanoidBoneSlot::RightUpperLeg, { HumanoidBoneSlot::RightLowerLeg, HumanoidBoneSlot::RightFoot });

    pickBestForSlot(HumanoidBoneSlot::LeftLowerArm,  { HumanoidBoneSlot::LeftHand });
    pickBestForSlot(HumanoidBoneSlot::RightLowerArm, { HumanoidBoneSlot::RightHand });
    pickBestForSlot(HumanoidBoneSlot::LeftUpperArm,  { HumanoidBoneSlot::LeftLowerArm, HumanoidBoneSlot::LeftHand });
    pickBestForSlot(HumanoidBoneSlot::RightUpperArm, { HumanoidBoneSlot::RightLowerArm, HumanoidBoneSlot::RightHand });
    pickBestForSlot(HumanoidBoneSlot::LeftShoulder,  { HumanoidBoneSlot::LeftUpperArm, HumanoidBoneSlot::LeftLowerArm });
    pickBestForSlot(HumanoidBoneSlot::RightShoulder, { HumanoidBoneSlot::RightUpperArm, HumanoidBoneSlot::RightLowerArm });
    pickBestForSlot(HumanoidBoneSlot::Neck,          { HumanoidBoneSlot::Head });

    // Pass 1C: Torso (UpperChest / Chest 3-segment spine promotion) -> Spine -> Hips
    const std::vector<HumanoidBoneSlot> upperTargets = {
        HumanoidBoneSlot::Neck, HumanoidBoneSlot::Head,
        HumanoidBoneSlot::LeftShoulder, HumanoidBoneSlot::RightShoulder,
        HumanoidBoneSlot::LeftUpperArm, HumanoidBoneSlot::RightUpperArm
    };
    pickBestForSlot(HumanoidBoneSlot::UpperChest, upperTargets);
    {
        auto chestCands = slotCandidates[static_cast<size_t>(HumanoidBoneSlot::Chest)];
        // Remove already used candidates
        chestCands.erase(std::remove_if(chestCands.begin(), chestCands.end(),
            [&](int bi) { return usedBone[static_cast<size_t>(bi)] != 0; }), chestCands.end());
        if (chestCands.size() >= 2 && av.boneIndices[static_cast<int>(HumanoidBoneSlot::UpperChest)] < 0) {
            std::sort(chestCands.begin(), chestCands.end(), [&](int a, int b) {
                return scoreCandidate(a, upperTargets) > scoreCandidate(b, upperTargets);
            });
            int c0 = chestCands[0];
            int c1 = chestCands[1];
            float z0 = skel.bones[static_cast<size_t>(c0)].bindWorldMatrix[3].z;
            float z1 = skel.bones[static_cast<size_t>(c1)].bindWorldMatrix[3].z;
            int upperB = (z0 >= z1) ? c0 : c1;
            int lowerB = (z0 >= z1) ? c1 : c0;
            av.boneIndices[static_cast<int>(HumanoidBoneSlot::UpperChest)] = upperB;
            av.boneIndices[static_cast<int>(HumanoidBoneSlot::Chest)]      = lowerB;
            usedBone[static_cast<size_t>(upperB)] = 1;
            usedBone[static_cast<size_t>(lowerB)] = 1;
        } else {
            pickBestForSlot(HumanoidBoneSlot::Chest, upperTargets);
        }
    }
    pickBestForSlot(HumanoidBoneSlot::Spine, { HumanoidBoneSlot::Chest, HumanoidBoneSlot::UpperChest, HumanoidBoneSlot::Neck, HumanoidBoneSlot::Head });
    pickBestForSlot(HumanoidBoneSlot::Hips,  { HumanoidBoneSlot::Spine, HumanoidBoneSlot::LeftUpperLeg, HumanoidBoneSlot::RightUpperLeg });

    // STAGE 2: Pure Skeleton Topology & Spatial Graph Solver (maps anonymous Bone_00..Bone_N rigs!)
    int reqMapped = 0;
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        if (IsRequiredHumanoidSlot(static_cast<HumanoidBoneSlot>(s)) && av.boneIndices[s] >= 0) {
            ++reqMapped;
        }
    }
    if (reqMapped < 15 && n >= 10) {
        std::vector<std::vector<int>> children(static_cast<size_t>(n));
        std::vector<glm::vec3> pos(static_cast<size_t>(n));
        float minZ = 1e20f, maxZ = -1e20f, minX = 1e20f, maxX = -1e20f, minY = 1e20f, maxY = -1e20f;
        for (int i = 0; i < n; ++i) {
            pos[i] = glm::vec3(skel.bones[i].bindWorldMatrix[3]);
            minZ = std::min(minZ, pos[i].z); maxZ = std::max(maxZ, pos[i].z);
            minX = std::min(minX, pos[i].x); maxX = std::max(maxX, pos[i].x);
            minY = std::min(minY, pos[i].y); maxY = std::max(maxY, pos[i].y);
            int p = skel.bones[i].parentBoneIndex;
            if (p >= 0 && p < n && p != i) children[p].push_back(i);
        }
        const float H = std::max(0.25f, maxZ - minZ);
        const bool latIsY = ((maxY - minY) > (maxX - minX) * 1.15f);
        auto getLat = [&](const glm::vec3& v) { return latIsY ? v.y : v.x; };
        const float centerLat = 0.5f * (latIsY ? (minY + maxY) : (minX + maxX));

        auto assignSlot = [&](HumanoidBoneSlot sl, int bi) {
            int s = static_cast<int>(sl);
            if (bi >= 0 && bi < n && av.boneIndices[s] < 0 && !usedBone[bi] &&
                !IsHelperOrTwistBone(ToLowerStr(skel.bones[bi].name))) {
                av.boneIndices[s] = bi;
                usedBone[bi] = 1;
            }
        };

        // 2a. Find Hips: bone near centerline at 35%..68% height with highest branching into legs + spine
        if (av.boneIndices[static_cast<int>(HumanoidBoneSlot::Hips)] < 0) {
            int bestHips = -1;
            float bestScore = -1e9f;
            for (int i = 0; i < n; ++i) {
                float relZ = (pos[i].z - minZ) / H;
                if (relZ < 0.30f || relZ > 0.68f) continue;
                int downBranches = 0, upBranches = 0;
                for (int c : children[i]) {
                    if (pos[c].z < pos[i].z - 0.02f * H) ++downBranches;
                    if (pos[c].z > pos[i].z + 0.02f * H) ++upBranches;
                }
                float latPen = std::abs(getLat(pos[i]) - centerLat) / H;
                float score = downBranches * 10.0f + upBranches * 6.0f + static_cast<float>(children[i].size()) * 2.0f - latPen * 20.0f;
                if (score > bestScore) { bestScore = score; bestHips = i; }
            }
            if (bestHips < 0) bestHips = 0;
            assignSlot(HumanoidBoneSlot::Hips, bestHips);
        }
        const int hipsIdx = av.boneIndices[static_cast<int>(HumanoidBoneSlot::Hips)];

        // Helper: trace deepest chain along a direction metric
        auto traceChain = [&](int startIdx, int maxDepth, auto scoreChild) -> std::vector<int> {
            std::vector<int> chain;
            if (startIdx < 0 || startIdx >= n) return chain;
            int cur = startIdx;
            for (int d = 0; d < maxDepth; ++d) {
                chain.push_back(cur);
                if (children[cur].empty()) break;
                int bestC = -1;
                float bestS = -1e9f;
                for (int c : children[cur]) {
                    float s = scoreChild(cur, c);
                    if (s > bestS) { bestS = s; bestC = c; }
                }
                if (bestC < 0) break;
                cur = bestC;
            }
            return chain;
        };

        if (hipsIdx >= 0) {
            // 2b. Leg chains: pick two downward children of Hips (or lowest-Z children on left & right sides)
            int leftLegStart = -1, rightLegStart = -1;
            float bestLLat = 1e9f, bestRLat = -1e9f;
            for (int c : children[hipsIdx]) {
                float clat = getLat(pos[c]) - centerLat;
                if (pos[c].z <= pos[hipsIdx].z + 0.04f * H) {
                    if (clat < -0.01f * H && clat < bestLLat) { bestLLat = clat; leftLegStart = c; }
                    if (clat >  0.01f * H && clat > bestRLat) { bestRLat = clat; rightLegStart = c; }
                }
            }
            auto downScore = [&](int /*p*/, int c) { return -pos[c].z; };
            auto lLeg = traceChain(leftLegStart, 4, downScore);
            auto rLeg = traceChain(rightLegStart, 4, downScore);
            if (lLeg.size() >= 1) assignSlot(HumanoidBoneSlot::LeftUpperLeg, lLeg[0]);
            if (lLeg.size() >= 2) assignSlot(HumanoidBoneSlot::LeftLowerLeg, lLeg[1]);
            if (lLeg.size() >= 3) assignSlot(HumanoidBoneSlot::LeftFoot,     lLeg[2]);
            if (lLeg.size() >= 4) assignSlot(HumanoidBoneSlot::LeftToes,     lLeg[3]);
            if (rLeg.size() >= 1) assignSlot(HumanoidBoneSlot::RightUpperLeg, rLeg[0]);
            if (rLeg.size() >= 2) assignSlot(HumanoidBoneSlot::RightLowerLeg, rLeg[1]);
            if (rLeg.size() >= 3) assignSlot(HumanoidBoneSlot::RightFoot,     rLeg[2]);
            if (rLeg.size() >= 4) assignSlot(HumanoidBoneSlot::RightToes,     rLeg[3]);

            // 2c. Spine -> Chest -> Neck -> Head: trace upward centerline chain from Hips
            int spineStart = -1;
            float bestSpScore = -1e9f;
            for (int c : children[hipsIdx]) {
                if (c == leftLegStart || c == rightLegStart) continue;
                float s = (pos[c].z - pos[hipsIdx].z) * 5.0f - std::abs(getLat(pos[c]) - centerLat) * 8.0f;
                if (s > bestSpScore) { bestSpScore = s; spineStart = c; }
            }
            auto upCenterScore = [&](int /*p*/, int c) {
                return (pos[c].z - minZ) * 3.0f - std::abs(getLat(pos[c]) - centerLat) * 6.0f;
            };
            auto spineChain = traceChain(spineStart, 8, upCenterScore);
            if (!spineChain.empty()) {
                assignSlot(HumanoidBoneSlot::Spine, spineChain[0]);
                assignSlot(HumanoidBoneSlot::Head, spineChain.back());
                if (spineChain.size() >= 3) assignSlot(HumanoidBoneSlot::Chest, spineChain[1]);
                if (spineChain.size() >= 4) assignSlot(HumanoidBoneSlot::Neck, spineChain[spineChain.size() - 2]);
            }

            // 2d. Arm chains: find lateral left/right branches originating from any upper torso bone!
            int leftArmStart = -1, rightArmStart = -1;
            float bestArmLScore = -1e9f, bestArmRScore = -1e9f;
            for (int sb : spineChain) {
                if (sb == av.boneIndices[static_cast<int>(HumanoidBoneSlot::Head)]) continue;
                for (int c : children[sb]) {
                    if (std::find(spineChain.begin(), spineChain.end(), c) != spineChain.end()) continue;
                    float dl = getLat(pos[c]) - centerLat;
                    if (dl < -0.02f * H && (-dl) > bestArmLScore) { bestArmLScore = -dl; leftArmStart = c; }
                    if (dl >  0.02f * H && ( dl) > bestArmRScore) { bestArmRScore =  dl; rightArmStart = c; }
                }
            }
            auto outLeftScore  = [&](int /*p*/, int c) { return -(getLat(pos[c]) - centerLat); };
            auto outRightScore = [&](int /*p*/, int c) { return  (getLat(pos[c]) - centerLat); };
            auto lArm = traceChain(leftArmStart, 5, outLeftScore);
            auto rArm = traceChain(rightArmStart, 5, outRightScore);
            if (lArm.size() >= 4) {
                assignSlot(HumanoidBoneSlot::LeftShoulder, lArm[0]);
                assignSlot(HumanoidBoneSlot::LeftUpperArm, lArm[1]);
                assignSlot(HumanoidBoneSlot::LeftLowerArm, lArm[2]);
                assignSlot(HumanoidBoneSlot::LeftHand,     lArm[3]);
            } else {
                if (lArm.size() >= 1) assignSlot(HumanoidBoneSlot::LeftUpperArm, lArm[0]);
                if (lArm.size() >= 2) assignSlot(HumanoidBoneSlot::LeftLowerArm, lArm[1]);
                if (lArm.size() >= 3) assignSlot(HumanoidBoneSlot::LeftHand,     lArm[2]);
            }
            if (rArm.size() >= 4) {
                assignSlot(HumanoidBoneSlot::RightShoulder, rArm[0]);
                assignSlot(HumanoidBoneSlot::RightUpperArm, rArm[1]);
                assignSlot(HumanoidBoneSlot::RightLowerArm, rArm[2]);
                assignSlot(HumanoidBoneSlot::RightHand,     rArm[3]);
            } else {
                if (rArm.size() >= 1) assignSlot(HumanoidBoneSlot::RightUpperArm, rArm[0]);
                if (rArm.size() >= 2) assignSlot(HumanoidBoneSlot::RightLowerArm, rArm[1]);
                if (rArm.size() >= 3) assignSlot(HumanoidBoneSlot::RightHand,     rArm[2]);
            }
        }
    }

    int totalMapped = 0;
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        if (av.boneIndices[s] >= 0 && av.boneIndices[s] < n) ++totalMapped;
        else av.boneIndices[s] = -1;
    }
    av.configured = (totalMapped > 0);
    return totalMapped;
}

bool SkeletonSystem::ValidateHumanoidAvatar(const SkeletonRootComponent& skel, int* outMappedRequired, int* outTotalMapped) {
    const int n = static_cast<int>(skel.bones.size());
    int reqOk = 0, totalOk = 0;
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        int bi = skel.humanoidAvatar.boneIndices[s];
        if (bi >= 0 && bi < n) {
            ++totalOk;
            if (IsRequiredHumanoidSlot(static_cast<HumanoidBoneSlot>(s))) ++reqOk;
        }
    }
    if (outMappedRequired) *outMappedRequired = reqOk;
    if (outTotalMapped)    *outTotalMapped    = totalOk;
    return (reqOk == 15);
}

void SkeletonSystem::ResetAvatarCalibrationPose(SkeletonRootComponent& skel) {
    auto& av = skel.humanoidAvatar;
    av.tposeEulerOffsetsDeg.fill(glm::vec3(0.0f));
    av.tposeCorrectionQuat.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    av.tposeEnforced       = false;
    av.muscleSpineFrontBack = 0.0f;
    av.muscleHeadNodTurn    = 0.0f;
    av.muscleArmsDownUp     = 0.0f;
    av.muscleLegsOpenClose  = 0.0f;
    av.muscleFingersCurl    = 0.0f;
}

bool SkeletonSystem::EnforceTPose(SkeletonRootComponent& skel, float* outMaxArmHorizErrDeg) {
    if (outMaxArmHorizErrDeg) *outMaxArmHorizErrDeg = 0.0f;
    const int n = static_cast<int>(skel.bones.size());
    if (n == 0) return false;
    if (!skel.humanoidAvatar.configured) {
        AutoMapHumanoidAvatar(skel);
    }
    auto& av = skel.humanoidAvatar;
    av.tposeEulerOffsetsDeg.fill(glm::vec3(0.0f));
    av.tposeCorrectionQuat.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

    auto slotBone = [&](HumanoidBoneSlot s) -> int {
        int bi = av.boneIndices[static_cast<int>(s)];
        return (bi >= 0 && bi < n) ? bi : -1;
    };

    const int lUp = slotBone(HumanoidBoneSlot::LeftUpperArm);
    const int lLo = slotBone(HumanoidBoneSlot::LeftLowerArm);
    const int lHa = slotBone(HumanoidBoneSlot::LeftHand);
    const int rUp = slotBone(HumanoidBoneSlot::RightUpperArm);
    const int rLo = slotBone(HumanoidBoneSlot::RightLowerArm);
    const int rHa = slotBone(HumanoidBoneSlot::RightHand);

    if (lUp < 0 || rUp < 0) return false;

    // Determine true horizontal lateral axis (Right - Left projected onto XY plane, Z=0)
    glm::vec3 pL = glm::vec3(skel.bones[lUp].bindWorldMatrix[3]);
    glm::vec3 pR = glm::vec3(skel.bones[rUp].bindWorldMatrix[3]);
    glm::vec3 lat(pR.x - pL.x, pR.y - pL.y, 0.0f);
    float latLen = glm::length(lat);
    glm::vec3 rightDir = (latLen > 1e-4f) ? (lat / latLen) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 leftDir  = -rightDir;

    // Helper: evaluate current calibrated FK transforms for all bones
    std::vector<glm::mat4> worldM(static_cast<size_t>(n), glm::mat4(1.0f));
    auto recomputeFK = [&]() {
        std::vector<int> boneToSlot(static_cast<size_t>(n), -1);
        for (int s = 0; s < kHumanoidSlotCount; ++s) {
            int bi = av.boneIndices[s];
            if (bi >= 0 && bi < n) boneToSlot[bi] = s;
        }
        std::vector<uint8_t> done(static_cast<size_t>(n), 0);
        std::function<void(int)> eval = [&](int bi) {
            if (done[bi]) return;
            done[bi] = 1;
            const auto& b = skel.bones[bi];
            int p = b.parentBoneIndex;
            glm::mat4 pW(1.0f);
            glm::mat4 bindLocal = b.bindWorldMatrix;
            if (p >= 0 && p < n && p != bi) {
                eval(p);
                pW = worldM[p];
                bindLocal = skel.bones[p].inverseBindMatrix * b.bindWorldMatrix;
            }
            int sl = boneToSlot[bi];
            glm::mat4 corr = (sl >= 0) ? glm::mat4_cast(av.tposeCorrectionQuat[sl]) : glm::mat4(1.0f);
            worldM[bi] = pW * bindLocal * corr;
        };
        for (int i = 0; i < n; ++i) eval(i);
    };

    auto alignSegmentToDir = [&](HumanoidBoneSlot slot, int childBone, const glm::vec3& targetUnitDir) {
        int bi = slotBone(slot);
        if (bi < 0 || childBone < 0) return;
        recomputeFK();
        glm::vec3 p0 = glm::vec3(worldM[bi][3]);
        glm::vec3 p1 = glm::vec3(worldM[childBone][3]);
        glm::vec3 seg = p1 - p0;
        float slen = glm::length(seg);
        if (slen < 1e-4f) return;
        glm::vec3 curDir = seg / slen;
        glm::quat qWorldAlign = SafeQuatBetweenVecs(curDir, targetUnitDir);
        glm::quat qBoneW      = ExtractBindWorldQuat(worldM[bi]);
        glm::quat qLocalDelta = glm::normalize(glm::inverse(qBoneW) * qWorldAlign * qBoneW);
        int sIdx = static_cast<int>(slot);
        av.tposeCorrectionQuat[sIdx]  = glm::normalize(av.tposeCorrectionQuat[sIdx] * qLocalDelta);
        av.tposeEulerOffsetsDeg[sIdx] = glm::degrees(glm::eulerAngles(av.tposeCorrectionQuat[sIdx]));
    };

    // Straighten Left & Right arms strictly onto horizontal T-Pose (parent -> child order!)
    alignSegmentToDir(HumanoidBoneSlot::LeftUpperArm,  lLo, leftDir);
    alignSegmentToDir(HumanoidBoneSlot::LeftLowerArm,  lHa, leftDir);
    alignSegmentToDir(HumanoidBoneSlot::RightUpperArm, rLo, rightDir);
    alignSegmentToDir(HumanoidBoneSlot::RightLowerArm, rHa, rightDir);

    // Measure final arm elevation error from true horizontal T-Pose (Z == 0)
    recomputeFK();
    float maxErrDeg = 0.0f;
    auto measureHorizErr = [&](int a, int b) {
        if (a < 0 || b < 0) return;
        glm::vec3 d = glm::vec3(worldM[b][3]) - glm::vec3(worldM[a][3]);
        float l = glm::length(d);
        if (l > 1e-4f) {
            float elevDeg = std::abs(glm::degrees(std::asin(std::clamp(d.z / l, -1.0f, 1.0f))));
            maxErrDeg = std::max(maxErrDeg, elevDeg);
        }
    };
    measureHorizErr(lUp, lLo);
    measureHorizErr(lLo, lHa);
    measureHorizErr(rUp, rLo);
    measureHorizErr(rLo, rHa);

    av.tposeEnforced = true;
    if (outMaxArmHorizErrDeg) *outMaxArmHorizErrDeg = maxErrDeg;
    return true;
}

void SkeletonSystem::EvaluateAvatarCalibrationPose(
    const GameObject& actor,
    bool applyMusclePreview,
    std::vector<glm::mat4>& outSkinMatrices,
    std::vector<glm::vec3>& outBoneLocalPos)
{
    const auto& skel = actor.skeleton;
    const int n = static_cast<int>(skel.bones.size());
    outBoneLocalPos.resize(static_cast<size_t>(n));
    const size_t nSkin = std::min<size_t>(static_cast<size_t>(n), MAX_SKIN_BONES_PER_ACTOR);
    outSkinMatrices.assign(nSkin, glm::mat4(1.0f));
    if (n == 0) return;

    const auto& av = skel.humanoidAvatar;
    std::vector<int> boneToSlot(static_cast<size_t>(n), -1);
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        int bi = av.boneIndices[s];
        if (bi >= 0 && bi < n) boneToSlot[bi] = s;
    }

    // Build per-slot optional Muscles & Settings world-space test delta
    auto muscleWorldDelta = [&](int slotIdx) -> glm::quat {
        if (!applyMusclePreview || slotIdx < 0) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        auto sl = static_cast<HumanoidBoneSlot>(slotIdx);
        switch (sl) {
            case HumanoidBoneSlot::Spine:
            case HumanoidBoneSlot::Chest:
            case HumanoidBoneSlot::UpperChest:
                return glm::angleAxis(glm::radians(av.muscleSpineFrontBack * 22.0f), glm::vec3(1.0f, 0.0f, 0.0f));
            case HumanoidBoneSlot::Neck:
            case HumanoidBoneSlot::Head:
                return glm::angleAxis(glm::radians(av.muscleHeadNodTurn * 25.0f), glm::vec3(0.0f, 0.0f, 1.0f));
            case HumanoidBoneSlot::LeftUpperArm:
                return glm::angleAxis(glm::radians(-av.muscleArmsDownUp * 45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            case HumanoidBoneSlot::RightUpperArm:
                return glm::angleAxis(glm::radians( av.muscleArmsDownUp * 45.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            case HumanoidBoneSlot::LeftUpperLeg:
                return glm::angleAxis(glm::radians(-av.muscleLegsOpenClose * 28.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            case HumanoidBoneSlot::RightUpperLeg:
                return glm::angleAxis(glm::radians( av.muscleLegsOpenClose * 28.0f), glm::vec3(0.0f, 1.0f, 0.0f));
            default:
                if (slotIdx >= static_cast<int>(HumanoidBoneSlot::LeftThumbProximal)) {
                    float dir = (slotIdx < static_cast<int>(HumanoidBoneSlot::RightThumbProximal)) ? 1.0f : -1.0f;
                    return glm::angleAxis(glm::radians(dir * av.muscleFingersCurl * 35.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                }
                return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        }
    };

    std::vector<uint8_t> done(static_cast<size_t>(n), 0);
    std::vector<glm::mat4> worldM(static_cast<size_t>(n), glm::mat4(1.0f));
    std::function<void(int)> eval = [&](int bi) {
        if (done[bi]) return;
        done[bi] = 1;
        const auto& b = skel.bones[bi];
        int p = b.parentBoneIndex;
        glm::mat4 pW(1.0f);
        glm::mat4 bindLocal = b.bindWorldMatrix;
        if (p >= 0 && p < n && p != bi) {
            eval(p);
            pW = worldM[p];
            bindLocal = skel.bones[p].inverseBindMatrix * b.bindWorldMatrix;
        }
        int sl = boneToSlot[bi];
        glm::quat qCalib(1.0f, 0.0f, 0.0f, 0.0f);
        if (sl >= 0) {
            qCalib = av.tposeCorrectionQuat[sl];
            glm::quat qMuscW = muscleWorldDelta(sl);
            if (std::abs(qMuscW.w) < 0.99999f) {
                glm::quat qBaseW = ExtractBindWorldQuat(pW * bindLocal * glm::mat4_cast(qCalib));
                glm::quat qMuscL = glm::normalize(glm::inverse(qBaseW) * qMuscW * qBaseW);
                qCalib = glm::normalize(qCalib * qMuscL);
            }
        }
        worldM[bi] = pW * bindLocal * glm::mat4_cast(qCalib);
    };

    for (int i = 0; i < n; ++i) {
        eval(i);
        outBoneLocalPos[i] = glm::vec3(worldM[i][3]);
        if (static_cast<size_t>(i) < nSkin) {
            glm::mat4 sm = worldM[i] * skel.bones[i].inverseBindMatrix;
            bool finiteOk = true;
            for (int c = 0; c < 4 && finiteOk; ++c)
                for (int r = 0; r < 4; ++r)
                    if (!std::isfinite(sm[c][r])) { finiteOk = false; break; }
            outSkinMatrices[i] = finiteOk ? sm : glm::mat4(1.0f);
        }
    }
}

int SkeletonSystem::EvaluateBoneClip(
    GameObject& actor,
    const AnimationClip& clip,
    float timeSec,
    bool lockRootMotion,
    float blendWeight,
    BoneRetargetStats* outStats
) {
    if (outStats) *outStats = BoneRetargetStats{};
    if (!actor.skeleton.enabled || actor.skeleton.bones.empty() || clip.boneTracks.empty()) return 0;

    auto& skel = actor.skeleton;
    const size_t nBones = skel.bones.size();
    const float w = std::clamp(blendWeight, 0.0f, 1.0f);

    // [FIX-50] Ensure Universal 55-Slot Humanoid Avatar Mapping is populated (zero game-specific hardcoding!)
    if (!skel.humanoidAvatar.configured) {
        AutoMapHumanoidAvatar(skel);
    }

    // Structural detection on source clip only (whether clip uses separate Clavicle/Scapula + Elbow naming)
    bool clipHasClavicleElbow = false;
    for (const auto& tr : clip.boneTracks) {
        std::string low = ToLowerStr(tr.boneName);
        if (low.find("scapula") != std::string::npos || low.find("elbow_") != std::string::npos || low.find("root_m") != std::string::npos) {
            clipHasClavicleElbow = true;
            break;
        }
    }

    // Build reverse lookup: target bone index -> mapped HumanoidBoneSlot (from user/auto Avatar Mapping!)
    std::vector<int> boneSlots(nBones, -1);
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        int bi = skel.humanoidAvatar.boneIndices[s];
        if (bi >= 0 && bi < static_cast<int>(nBones)) {
            boneSlots[static_cast<size_t>(bi)] = s;
        }
    }

    // Build lookup tables over clip boneTracks: Pass 1 (Exact), Pass 2 (Normalized), Pass 3 (Universal 55-Slot Avatar)
    std::unordered_map<std::string, int> exactMap;
    std::unordered_map<std::string, int> normMap;
    std::unordered_map<int, int> slotMap;
    exactMap.reserve(clip.boneTracks.size());
    normMap.reserve(clip.boneTracks.size());

    for (int ti = 0; ti < static_cast<int>(clip.boneTracks.size()); ++ti) {
        const auto& tr = clip.boneTracks[ti];
        exactMap[ToLowerStr(tr.boneName)] = ti;
        std::string nrm = StripBoneNamespaceAndPunct(tr.boneName);
        if (!nrm.empty() && normMap.find(nrm) == normMap.end()) normMap[nrm] = ti;
        int slot = ClassifyUniversalHumanoidSlot(tr.boneName, clipHasClavicleElbow);
        if (slot == static_cast<int>(HumanoidBoneSlot::Chest) && slotMap.find(slot) != slotMap.end()) {
            int ucSlot = static_cast<int>(HumanoidBoneSlot::UpperChest);
            if (slotMap.find(ucSlot) == slotMap.end()) {
                int existing = slotMap[slot];
                if (tr.bindWorldPos.z >= clip.boneTracks[static_cast<size_t>(existing)].bindWorldPos.z) {
                    slotMap[ucSlot] = ti;
                } else {
                    slotMap[ucSlot] = existing;
                    slotMap[slot]   = ti;
                }
                continue;
            }
        }
        if (slot >= 0 && slotMap.find(slot) == slotMap.end()) {
            slotMap[slot] = ti;
        }
    }

    // Match each target bone to a clip track
    std::vector<int>  boneToTrack(nBones, -1);
    std::vector<bool> boneExact(nBones, false);
    int matchedCount = 0, exactCount = 0, retargetCount = 0;

    for (size_t bi = 0; bi < nBones; ++bi) {
        const std::string& bName = skel.bones[bi].name;
        std::string low = ToLowerStr(bName);
        int slot = boneSlots[bi];

        auto it1 = exactMap.find(low);
        if (it1 != exactMap.end()) {
            boneToTrack[bi] = it1->second;
            boneExact[bi]   = true;
            matchedCount++;
            exactCount++;
            continue;
        }
        std::string nrm = StripBoneNamespaceAndPunct(bName);
        auto it2 = normMap.find(nrm);
        if (!nrm.empty() && it2 != normMap.end()) {
            boneToTrack[bi] = it2->second;
            boneExact[bi]   = false;
            matchedCount++;
            retargetCount++;
            continue;
        }
        if (slot >= 0) {
            auto it3 = slotMap.find(slot);
            if (it3 != slotMap.end()) {
                boneToTrack[bi] = it3->second;
                boneExact[bi]   = false;
                matchedCount++;
                retargetCount++;
            }
        }
    }

    if (outStats) {
        outStats->totalClipTracks   = static_cast<int>(clip.boneTracks.size());
        outStats->matchedBones      = matchedCount;
        outStats->exactMatches      = exactCount;
        outStats->retargetedMatches = retargetCount;
    }
    if (matchedCount == 0) return 0;

    // [FIX-117] Scale-Invariant Height Scaling Ratio for cross-rig Pelvis vertical bounce / translation
    // Uses the skeleton's true bind-pose Z span (supports 0.01x micro-rigs ~1.6cm & 100x cm-rigs without floor plunge!)
    float skelBindMinZ = 1e20f, skelBindMaxZ = -1e20f;
    for (const auto& sb : skel.bones) {
        const float bz = sb.bindWorldMatrix[3].z;
        if (std::isfinite(bz)) {
            skelBindMinZ = std::min(skelBindMinZ, bz);
            skelBindMaxZ = std::max(skelBindMaxZ, bz);
        }
    }
    const float rawSkelSpanZ = skelBindMaxZ - skelBindMinZ;
    const float trueSkelHeight = (std::isfinite(rawSkelSpanZ) && rawSkelSpanZ > 1e-3f)
        ? std::clamp(rawSkelSpanZ, 0.002f, 500.0f)
        : std::clamp(skel.heightMeters, 0.002f, 500.0f);
    const float heightRatio = (clip.sourceSkeletonHeight > 1e-3f)
        ? std::clamp(trueSkelHeight / clip.sourceSkeletonHeight, 0.001f, 250.0f)
        : 1.0f;

    // =========================================================================
    // [FIX-64b] UNIVERSAL FULL-FK CANONICAL T-POSE CROSS-RIG RETARGETING
    // Automatically aligns A-Pose / T-Pose arm bind poses AND facing yaw between
    // ANY source clip and ANY target skeleton with full hierarchical FK propagation!
    // =========================================================================
    std::array<glm::quat, kHumanoidSlotCount> effTargetTPoseCorr;
    effTargetTPoseCorr.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    std::array<glm::quat, kHumanoidSlotCount> srcSlotWorldToTPose;
    srcSlotWorldToTPose.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    glm::quat qFacingAlign(1.0f, 0.0f, 0.0f, 0.0f);

    if (retargetCount > 0) {
        auto tgtSlotBone = [&](HumanoidBoneSlot s) -> int {
            int bi = skel.humanoidAvatar.boneIndices[static_cast<int>(s)];
            return (bi >= 0 && bi < static_cast<int>(nBones)) ? bi : -1;
        };
        const int tLU = tgtSlotBone(HumanoidBoneSlot::LeftUpperArm);
        const int tLL = tgtSlotBone(HumanoidBoneSlot::LeftLowerArm);
        const int tLH = tgtSlotBone(HumanoidBoneSlot::LeftHand);
        const int tRU = tgtSlotBone(HumanoidBoneSlot::RightUpperArm);
        const int tRL = tgtSlotBone(HumanoidBoneSlot::RightLowerArm);
        const int tRH = tgtSlotBone(HumanoidBoneSlot::RightHand);

        glm::vec3 tgtLeftDir(1.0f, 0.0f, 0.0f);
        bool hasTgtLat = false;
        if (tLU >= 0 && tRU >= 0) {
            glm::vec3 pL = glm::vec3(skel.bones[static_cast<size_t>(tLU)].bindWorldMatrix[3]);
            glm::vec3 pR = glm::vec3(skel.bones[static_cast<size_t>(tRU)].bindWorldMatrix[3]);
            glm::vec3 lat(pL.x - pR.x, pL.y - pR.y, 0.0f);
            float ll = glm::length(lat);
            if (ll > 1e-4f) {
                tgtLeftDir = lat / ll;
                hasTgtLat  = true;
            }
        }
        const glm::vec3 tgtRightDir = -tgtLeftDir;

        // 1. Target Canonical T-Pose Corrections (use user's calibrated offsets if set, otherwise auto-align A-Pose -> T-Pose!)
        if (skel.humanoidAvatar.tposeEnforced) {
            effTargetTPoseCorr = skel.humanoidAvatar.tposeCorrectionQuat;
        } else if (hasTgtLat) {
            std::vector<glm::mat4> tmpWorld(nBones, glm::mat4(1.0f));
            auto recomputeTmpFK = [&]() {
                std::vector<uint8_t> vis(nBones, 0);
                std::function<void(size_t)> evalTmp = [&](size_t bi) {
                    if (vis[bi]) return;
                    vis[bi] = 1;
                    const auto& b = skel.bones[bi];
                    int p = b.parentBoneIndex;
                    glm::mat4 pW(1.0f);
                    glm::mat4 bLoc = b.bindWorldMatrix;
                    if (p >= 0 && p < static_cast<int>(nBones) && static_cast<size_t>(p) != bi) {
                        evalTmp(static_cast<size_t>(p));
                        pW   = tmpWorld[static_cast<size_t>(p)];
                        bLoc = skel.bones[static_cast<size_t>(p)].inverseBindMatrix * b.bindWorldMatrix;
                    }
                    int sl = boneSlots[bi];
                    glm::mat4 corr = (sl >= 0) ? glm::mat4_cast(effTargetTPoseCorr[static_cast<size_t>(sl)]) : glm::mat4(1.0f);
                    tmpWorld[bi] = pW * bLoc * corr;
                };
                for (size_t i = 0; i < nBones; ++i) evalTmp(i);
            };
            auto alignTgtArm = [&](HumanoidBoneSlot slot, int childBone, const glm::vec3& desiredDir) {
                int bi = tgtSlotBone(slot);
                if (bi < 0 || childBone < 0) return;
                recomputeTmpFK();
                glm::vec3 seg = glm::vec3(tmpWorld[static_cast<size_t>(childBone)][3])
                              - glm::vec3(tmpWorld[static_cast<size_t>(bi)][3]);
                float slen = glm::length(seg);
                if (slen < 1e-4f) return;
                glm::vec3 curDir = seg / slen;
                // Only apply canonical alignment if bone deviates from horizontal T-Pose by > 2 deg
                if (glm::dot(curDir, desiredDir) > 0.9994f) return;
                glm::quat qWorldAlign = SafeQuatBetweenVecs(curDir, desiredDir);
                glm::quat qBoneW      = ExtractBindWorldQuat(tmpWorld[static_cast<size_t>(bi)]);
                glm::quat qLocalDelta = glm::normalize(glm::inverse(qBoneW) * qWorldAlign * qBoneW);
                int sIdx = static_cast<int>(slot);
                effTargetTPoseCorr[static_cast<size_t>(sIdx)] = glm::normalize(effTargetTPoseCorr[static_cast<size_t>(sIdx)] * qLocalDelta);
            };
            alignTgtArm(HumanoidBoneSlot::LeftUpperArm,  tLL, tgtLeftDir);
            alignTgtArm(HumanoidBoneSlot::LeftLowerArm,  tLH, tgtLeftDir);
            alignTgtArm(HumanoidBoneSlot::RightUpperArm, tRL, tgtRightDir);
            alignTgtArm(HumanoidBoneSlot::RightLowerArm, tRH, tgtRightDir);
        }

        // 2. Source Clip Horizontal Facing & Source A-Pose -> Canonical T-Pose Detection
        auto srcSlotTrack = [&](HumanoidBoneSlot s) -> int {
            auto it = slotMap.find(static_cast<int>(s));
            return (it != slotMap.end()) ? it->second : -1;
        };
        const int sLU = srcSlotTrack(HumanoidBoneSlot::LeftUpperArm);
        const int sLL = srcSlotTrack(HumanoidBoneSlot::LeftLowerArm);
        const int sLH = srcSlotTrack(HumanoidBoneSlot::LeftHand);
        const int sRU = srcSlotTrack(HumanoidBoneSlot::RightUpperArm);
        const int sRL = srcSlotTrack(HumanoidBoneSlot::RightLowerArm);
        const int sRH = srcSlotTrack(HumanoidBoneSlot::RightHand);

        if (sLU >= 0 && sRU >= 0 && hasTgtLat) {
            const auto& trLU = clip.boneTracks[static_cast<size_t>(sLU)];
            const auto& trRU = clip.boneTracks[static_cast<size_t>(sRU)];
            glm::vec3 sLat(trLU.bindWorldPos.x - trRU.bindWorldPos.x,
                           trLU.bindWorldPos.y - trRU.bindWorldPos.y, 0.0f);
            float sLen = glm::length(sLat);
            if (sLen > 1e-4f) {
                glm::vec3 srcLeftDir  = sLat / sLen;
                glm::vec3 srcRightDir = -srcLeftDir;
                if (glm::dot(srcLeftDir, tgtLeftDir) < 0.999f) {
                    qFacingAlign = SafeQuatBetweenVecs(srcLeftDir, tgtLeftDir);
                }

                // Measure if source clip itself was authored in an A-Pose (e.g. -45 deg arms) and normalize to canonical T-Pose
                auto computeSrcArmChainToTPose = [&](int upTi, int loTi, int haTi,
                                                     HumanoidBoneSlot upSlot, HumanoidBoneSlot loSlot, HumanoidBoneSlot haSlot,
                                                     const glm::vec3& desiredDir) {
                    if (upTi < 0 || loTi < 0) return;
                    glm::vec3 dUp = clip.boneTracks[static_cast<size_t>(loTi)].bindWorldPos
                                  - clip.boneTracks[static_cast<size_t>(upTi)].bindWorldPos;
                    float lenUp = glm::length(dUp);
                    if (lenUp < 1e-4f) return;
                    glm::vec3 curUp = dUp / lenUp;
                    glm::quat qUp(1.0f, 0.0f, 0.0f, 0.0f);
                    if (glm::dot(curUp, desiredDir) < 0.9986f) { // > ~3 deg from horizontal T-Pose
                        qUp = SafeQuatBetweenVecs(curUp, desiredDir);
                    }
                    srcSlotWorldToTPose[static_cast<size_t>(upSlot)] = qUp;

                    glm::quat qLo = qUp;
                    if (haTi >= 0) {
                        glm::vec3 dLo = clip.boneTracks[static_cast<size_t>(haTi)].bindWorldPos
                                      - clip.boneTracks[static_cast<size_t>(loTi)].bindWorldPos;
                        float lenLo = glm::length(dLo);
                        if (lenLo > 1e-4f) {
                            glm::vec3 rotLo = glm::normalize(qUp * (dLo / lenLo));
                            if (glm::dot(rotLo, desiredDir) < 0.9986f) {
                                qLo = glm::normalize(SafeQuatBetweenVecs(rotLo, desiredDir) * qUp);
                            }
                        }
                    }
                    srcSlotWorldToTPose[static_cast<size_t>(loSlot)] = qLo;
                    srcSlotWorldToTPose[static_cast<size_t>(haSlot)] = qLo;
                };
                computeSrcArmChainToTPose(sLU, sLL, sLH,
                    HumanoidBoneSlot::LeftUpperArm, HumanoidBoneSlot::LeftLowerArm, HumanoidBoneSlot::LeftHand, srcLeftDir);
                computeSrcArmChainToTPose(sRU, sRL, sRH,
                    HumanoidBoneSlot::RightUpperArm, HumanoidBoneSlot::RightLowerArm, HumanoidBoneSlot::RightHand, srcRightDir);
                // Propagate hand T-Pose orientation to source finger slots too
                for (int f = static_cast<int>(HumanoidBoneSlot::LeftThumbProximal); f <= static_cast<int>(HumanoidBoneSlot::LeftLittleDistal); ++f) {
                    srcSlotWorldToTPose[static_cast<size_t>(f)] = srcSlotWorldToTPose[static_cast<size_t>(HumanoidBoneSlot::LeftHand)];
                }
                for (int f = static_cast<int>(HumanoidBoneSlot::RightThumbProximal); f <= static_cast<int>(HumanoidBoneSlot::RightLittleDistal); ++f) {
                    srcSlotWorldToTPose[static_cast<size_t>(f)] = srcSlotWorldToTPose[static_cast<size_t>(HumanoidBoneSlot::RightHand)];
                }
            }
        }
    }

    // Full-FK Target Reference Pass: propagates every ancestor's T-Pose alignment down to elbows, wrists, and fingers!
    std::vector<uint8_t>   refVisited(nBones, 0);
    std::vector<glm::mat4> targetRefWorldM(nBones, glm::mat4(1.0f));
    std::vector<glm::quat> targetRefWorldQ(nBones, glm::quat(1.0f, 0.0f, 0.0f, 0.0f));

    std::function<void(size_t)> evalTargetRef = [&](size_t bi) {
        if (refVisited[bi]) return;
        refVisited[bi] = 1;
        const auto& b = skel.bones[bi];
        int p = b.parentBoneIndex;
        glm::mat4 pRefW(1.0f);
        glm::mat4 bindLocal = b.bindWorldMatrix;
        if (p >= 0 && p < static_cast<int>(nBones) && static_cast<size_t>(p) != bi) {
            evalTargetRef(static_cast<size_t>(p));
            pRefW     = targetRefWorldM[static_cast<size_t>(p)];
            bindLocal = skel.bones[static_cast<size_t>(p)].inverseBindMatrix * b.bindWorldMatrix;
        }
        const int slotIdx = boneSlots[bi];
        const glm::quat tposeCorr = (slotIdx >= 0 && !boneExact[bi])
            ? effTargetTPoseCorr[static_cast<size_t>(slotIdx)]
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        targetRefWorldM[bi] = pRefW * bindLocal * glm::mat4_cast(tposeCorr);
        targetRefWorldQ[bi] = ExtractBindWorldQuat(targetRefWorldM[bi]);
    };
    for (size_t bi = 0; bi < nBones; ++bi) evalTargetRef(bi);

    // Helper: anatomical parent slot for source canonical T-Pose chain cancellation
    auto anatomicalParentSlot = [](int slot) -> int {
        if (slot < 0) return -1;
        auto s = static_cast<HumanoidBoneSlot>(slot);
        if (s == HumanoidBoneSlot::LeftLowerArm)  return static_cast<int>(HumanoidBoneSlot::LeftUpperArm);
        if (s == HumanoidBoneSlot::LeftHand)      return static_cast<int>(HumanoidBoneSlot::LeftLowerArm);
        if (s == HumanoidBoneSlot::RightLowerArm) return static_cast<int>(HumanoidBoneSlot::RightUpperArm);
        if (s == HumanoidBoneSlot::RightHand)     return static_cast<int>(HumanoidBoneSlot::RightLowerArm);
        if (slot >= static_cast<int>(HumanoidBoneSlot::LeftThumbProximal) && slot <= static_cast<int>(HumanoidBoneSlot::LeftLittleDistal)) {
            return static_cast<int>(HumanoidBoneSlot::LeftHand);
        }
        if (slot >= static_cast<int>(HumanoidBoneSlot::RightThumbProximal) && slot <= static_cast<int>(HumanoidBoneSlot::RightLittleDistal)) {
            return static_cast<int>(HumanoidBoneSlot::RightHand);
        }
        return -1;
    };

    // Memoized topological FK evaluator (handles arbitrary parent indices safely!)
    std::vector<uint8_t> evaluated(nBones, 0);
    std::vector<glm::mat4> newLocalWorld(nBones, glm::mat4(1.0f));

    std::function<void(size_t)> evalBone = [&](size_t bi) {
        if (evaluated[bi]) return;
        evaluated[bi] = 1; // Guard against malformed cycles

        const auto& b = skel.bones[bi];
        int p = b.parentBoneIndex;
        glm::mat4 parentWorld(1.0f);
        glm::mat4 bindLocal = b.bindWorldMatrix;
        if (p >= 0 && p < static_cast<int>(nBones) && static_cast<size_t>(p) != bi) {
            evalBone(static_cast<size_t>(p));
            parentWorld = newLocalWorld[p];
            bindLocal   = skel.bones[p].inverseBindMatrix * b.bindWorldMatrix;
        }

        glm::vec3 bindPos, bindScale;
        glm::quat bindRot;
        DecomposeLocalMatTRS(bindLocal, bindPos, bindRot, bindScale);

        /* [OLD CODE - Fix-50: ignored ancestor tposeCorr on child elbows/wrists AND skipped T-Pose alignment when !tposeEnforced, causing A-Pose + T-Pose double downward rotation!]
        const int slotIdx = boneSlots[bi];
        const glm::quat tposeCorr = (slotIdx >= 0 && !boneExact[bi] && skel.humanoidAvatar.tposeEnforced)
            ? skel.humanoidAvatar.tposeCorrectionQuat[slotIdx]
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat refBindRot = glm::normalize(bindRot * tposeCorr);
        */
        const int slotIdx = boneSlots[bi];
        const glm::quat tposeCorr = (slotIdx >= 0 && !boneExact[bi])
            ? effTargetTPoseCorr[static_cast<size_t>(slotIdx)]
            : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
        const glm::quat refBindRot = glm::normalize(bindRot * tposeCorr);

        glm::vec3 finalPos   = bindPos;
        glm::quat finalRot   = refBindRot;
        glm::vec3 finalScale = bindScale;

        int ti = boneToTrack[bi];
        if (ti >= 0 && ti < static_cast<int>(clip.boneTracks.size())) {
            const auto& tr = clip.boneTracks[ti];
            const bool isHipsOrRoot = (slotIdx == static_cast<int>(HumanoidBoneSlot::Hips) ||
                                       b.role == BodyPartRole::Pelvis ||
                                       b.role == BodyPartRole::Root ||
                                       p < 0);

            // 1. Space-Normalized Universal Full-FK Canonical T-Pose Rotation Retargeting
            if (!tr.rotKeys.empty()) {
                glm::quat animRot = tr.evaluateRot(timeSec, tr.bindLocalRot);
                if (tr.hasBindPose) {
                    /* [OLD CODE - Fix-50: used raw b.bindWorldMatrix instead of full-FK targetRefWorldQ, breaking Elbow/Wrist/Finger planes!]
                    glm::quat targetRefWorldQ = glm::normalize(ExtractBindWorldQuat(b.bindWorldMatrix) * tposeCorr);
                    glm::quat deltaWorld = tr.bindWorldRot * (glm::inverse(tr.bindLocalRot) * animRot) * glm::inverse(tr.bindWorldRot);
                    glm::quat retargeted = glm::normalize((refBindRot * glm::inverse(targetRefWorldQ)) * deltaWorld * targetRefWorldQ);
                    finalRot = retargeted;
                    */
                    glm::quat deltaSrcBindWorld = tr.bindWorldRot * (glm::inverse(tr.bindLocalRot) * animRot) * glm::inverse(tr.bindWorldRot);
                    glm::quat deltaWorld = deltaSrcBindWorld;
                    if (!boneExact[bi]) {
                        glm::quat qSrcCur = (slotIdx >= 0) ? srcSlotWorldToTPose[static_cast<size_t>(slotIdx)] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                        int pSlot = anatomicalParentSlot(slotIdx);
                        glm::quat qSrcPar = (pSlot >= 0) ? srcSlotWorldToTPose[static_cast<size_t>(pSlot)] : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                        glm::quat deltaCanonical = qSrcPar * deltaSrcBindWorld * glm::inverse(qSrcCur);
                        deltaWorld = qFacingAlign * deltaCanonical * glm::inverse(qFacingAlign);
                    }
                    glm::quat targetRefParentWorldQ = (p >= 0 && p < static_cast<int>(nBones))
                        ? targetRefWorldQ[static_cast<size_t>(p)]
                        : glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
                    finalRot = glm::normalize(glm::inverse(targetRefParentWorldQ) * deltaWorld * targetRefWorldQ[bi]);
                } else {
                    finalRot = animRot;
                }
            }

            // 2. Translation (Hips/Pelvis with ancestor scale & optional In-Place Root Motion Lock; non-root bones preserve exact rest length!)
            if (!tr.posKeys.empty()) {
                glm::vec3 animPos = tr.evaluatePos(timeSec, tr.bindLocalPos);
                if (isHipsOrRoot) {
                    glm::vec3 deltaLocal = tr.hasBindPose ? (animPos - tr.bindLocalPos) : glm::vec3(0.0f);
                    // [FIX-47] Apply ancestor parent world scale (e.g. 0.01 cm->m on Armature wrapper) BEFORE rotating into character space!
                    glm::vec3 scaledDeltaLocal = deltaLocal * tr.bindParentWorldScale;
                    glm::quat srcParentWorldQ = tr.bindWorldRot * glm::inverse(tr.bindLocalRot);
                    glm::vec3 deltaWorld = (srcParentWorldQ * scaledDeltaLocal) * (boneExact[bi] ? 1.0f : heightRatio);
                    if (!boneExact[bi]) {
                        deltaWorld = qFacingAlign * deltaWorld;
                    }
                    // [FIX-47 / FIX-117] Scale-proportional anatomical Hips safety clamp (prevents 1.5m drop on 1.6cm micro-rigs!)
                    const float maxHipDropZ = std::max(1e-3f, trueSkelHeight * 0.45f);
                    const float maxHipRiseZ = std::max(1e-3f, trueSkelHeight * 0.85f);
                    const float maxHipXY    = std::max(1e-3f, trueSkelHeight * 8.0f);
                    if (!std::isfinite(deltaWorld.x) || !std::isfinite(deltaWorld.y) || !std::isfinite(deltaWorld.z)) {
                        deltaWorld = glm::vec3(0.0f);
                    }
                    if (lockRootMotion) {
                        deltaWorld.x = 0.0f;
                        deltaWorld.y = 0.0f; // Keep vertical Z bounce while locking horizontal walk drift!
                        deltaWorld.z = std::clamp(deltaWorld.z, -maxHipDropZ, maxHipRiseZ);
                    } else {
                        deltaWorld.x = std::clamp(deltaWorld.x, -maxHipXY, maxHipXY);
                        deltaWorld.y = std::clamp(deltaWorld.y, -maxHipXY, maxHipXY);
                        deltaWorld.z = std::clamp(deltaWorld.z, -maxHipDropZ, maxHipRiseZ);
                    }
                    // [FIX-117] Transform model-space deltaWorld into parent's TRUE local space via full 3x3 inverse
                    // (both rotation AND linear scale!), fixing 100x Blender/Genshin/3dsMax parent-scale underground plunge!
                    glm::vec3 targetDeltaLocal = deltaWorld;
                    if (p >= 0 && p < static_cast<int>(nBones)) {
                        const glm::mat3 parentLin3(skel.bones[static_cast<size_t>(p)].bindWorldMatrix);
                        const float detP = glm::determinant(parentLin3);
                        if (std::isfinite(detP) && std::abs(detP) > 1e-9f) {
                            targetDeltaLocal = glm::inverse(parentLin3) * deltaWorld;
                        } else {
                            const glm::quat parentBindWorldQ = ExtractBindWorldQuat(skel.bones[static_cast<size_t>(p)].bindWorldMatrix);
                            targetDeltaLocal = glm::inverse(parentBindWorldQ) * deltaWorld;
                        }
                    }
                    if (!std::isfinite(targetDeltaLocal.x) || !std::isfinite(targetDeltaLocal.y) || !std::isfinite(targetDeltaLocal.z)) {
                        targetDeltaLocal = glm::vec3(0.0f);
                    }
                    finalPos = bindPos + targetDeltaLocal;
                }
                /* [OLD CODE - Fix-42: allowed non-root exact-name bones to overwrite bindPos with animPos, stretching limbs when FBX scales differed!]
                else if (boneExact[bi] && tr.hasBindPose) {
                    float bindLenDiff = std::abs(glm::length(tr.bindLocalPos) - glm::length(bindPos));
                    if (bindLenDiff < 0.08f) {
                        finalPos = animPos;
                    }
                }
                */
                // [FIX-47] Non-root bones ALWAYS preserve exact bindPos (pure-rotation evaluation)
                // so arms, legs, fingers, and dresses NEVER stretch into bat-wings!
            }

            // 3. Scale (exact-rig relative delta only, clamped to safe range — prevents 0.01/100x FBX scale explosions!)
            /* [OLD CODE - Fix-42: applied raw anim scaleKeys directly, corrupting rig when FBX track held 0.01 or 100.0]
            if (boneExact[bi] && !tr.scaleKeys.empty()) {
                finalScale = glm::max(tr.evaluateScale(timeSec, bindScale), glm::vec3(0.01f));
            }
            */
            if (boneExact[bi] && !tr.scaleKeys.empty() && tr.hasBindPose) {
                glm::vec3 animS     = tr.evaluateScale(timeSec, tr.bindLocalScale);
                glm::vec3 safeBindS = glm::max(glm::abs(tr.bindLocalScale), glm::vec3(1e-4f));
                glm::vec3 relS      = glm::clamp(animS / safeBindS, glm::vec3(0.25f), glm::vec3(4.0f));
                if (std::isfinite(relS.x) && std::isfinite(relS.y) && std::isfinite(relS.z)) {
                    finalScale = bindScale * relS;
                }
            }
        }

        // Cross-fade blend against existing pose if w < 1.0
        if (w < 0.999f) {
            glm::mat4 curLocal = (p >= 0 && p < static_cast<int>(nBones))
                ? (glm::inverse(skel.bones[p].currentLocalMatrix) * b.currentLocalMatrix)
                : b.currentLocalMatrix;
            glm::vec3 curP, curS;
            glm::quat curR;
            DecomposeLocalMatTRS(curLocal, curP, curR, curS);
            finalPos   = glm::mix(curP, finalPos, w);
            if (glm::dot(curR, finalRot) < 0.0f) finalRot = -finalRot;
            finalRot   = glm::normalize(glm::slerp(curR, finalRot, w));
            finalScale = glm::mix(curS, finalScale, w);
        }

        glm::mat4 localM = glm::translate(glm::mat4(1.0f), finalPos)
                         * glm::mat4_cast(finalRot)
                         * glm::scale(glm::mat4(1.0f), finalScale);
        newLocalWorld[bi] = parentWorld * localM;
    };

    for (size_t bi = 0; bi < nBones; ++bi) {
        evalBone(bi);
    }

    // Write back model-local pose, live worldPos/worldDir, and GPU Linear Blend Skinning matrix palette immediately!
    const size_t nSkin = std::min<size_t>(nBones, MAX_SKIN_BONES_PER_ACTOR);
    if (skel.skinMatrices.size() != nSkin) {
        skel.skinMatrices.assign(nSkin, glm::mat4(1.0f));
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        b.basePoseLocalMatrix = newLocalWorld[bi]; // [FIX-44] Clean animated pose for SpringBone/XPBD layer
        b.currentLocalMatrix  = newLocalWorld[bi];
        b.worldPos            = glm::vec3(actor.model * glm::vec4(glm::vec3(b.currentLocalMatrix[3]), 1.0f));
        if (bi < nSkin) {
            glm::mat4 skinM = b.currentLocalMatrix * b.inverseBindMatrix;
            // [FIX-47] Sanitize skin matrix against NaN/Inf so GPU LBS never explodes geometry!
            bool finiteOk = true;
            for (int c = 0; c < 4 && finiteOk; ++c) {
                for (int r = 0; r < 4; ++r) {
                    if (!std::isfinite(skinM[c][r])) { finiteOk = false; break; }
                }
            }
            skel.skinMatrices[bi] = finiteOk ? skinM : glm::mat4(1.0f);
        }
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        if (b.parentBoneIndex >= 0 && b.parentBoneIndex < static_cast<int>(nBones)) {
            glm::vec3 d = b.worldPos - skel.bones[b.parentBoneIndex].worldPos;
            float dl = glm::length(d);
            b.worldDir = (dl > 1e-4f) ? (d / dl) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
    }
    skel.hasActivePoseOverride = true;
    return matchedCount;
}

// ============================================================================
// [FIX-57] AVATAR MASK WEIGHTS, MASKED / ADDITIVE LAYERING & 1D/2D BLEND TREE
// ============================================================================
std::vector<float> SkeletonSystem::BuildAvatarMaskWeights(
    const SkeletonRootComponent& skel,
    const AvatarMask& mask
) {
    const size_t n = skel.bones.size();
    std::vector<float> weights(n, 1.0f);
    if (n == 0) return weights;

    // Direct slot mapping from HumanoidAvatarConfig
    std::vector<int> boneSlots(n, -1);
    for (int s = 0; s < kHumanoidSlotCount; ++s) {
        int bi = skel.humanoidAvatar.boneIndices[s];
        if (bi >= 0 && bi < static_cast<int>(n)) {
            boneSlots[static_cast<size_t>(bi)] = s;
        }
    }

    // Resolve each bone: if mapped directly use mask; otherwise walk up ancestors to inherit limb mask!
    for (size_t bi = 0; bi < n; ++bi) {
        int cur = static_cast<int>(bi);
        int foundSlot = -1;
        int guard = 0;
        while (cur >= 0 && cur < static_cast<int>(n) && guard < static_cast<int>(n)) {
            if (boneSlots[static_cast<size_t>(cur)] >= 0) {
                foundSlot = boneSlots[static_cast<size_t>(cur)];
                break;
            }
            cur = skel.bones[static_cast<size_t>(cur)].parentBoneIndex;
            ++guard;
        }
        if (foundSlot >= 0) {
            weights[bi] = mask.isHumanoidSlotEnabled(foundSlot) ? 1.0f : 0.0f;
        } else {
            weights[bi] = mask.enableHipsRoot ? 1.0f : 0.0f;
        }
    }
    return weights;
}

int SkeletonSystem::EvaluateBoneClipMasked(
    GameObject& actor,
    const AnimationClip& clip,
    float timeSec,
    const std::vector<float>& boneMaskWeights,
    bool additive,
    bool lockRootMotion,
    float layerWeight,
    BoneRetargetStats* outStats
) {
    auto& skel = actor.skeleton;
    const size_t nBones = skel.bones.size();
    const float lw = std::clamp(layerWeight, 0.0f, 1.0f);
    if (!skel.enabled || nBones == 0 || clip.boneTracks.empty() || lw <= 1e-5f) return 0;

    // 1. Snapshot exact pre-layer pose (so masked-out bones remain 100.000% untouched!)
    std::vector<glm::mat4> baseWorld(nBones, glm::mat4(1.0f));
    for (size_t bi = 0; bi < nBones; ++bi) {
        baseWorld[bi] = skel.bones[bi].currentLocalMatrix;
    }

    // 2. Evaluate target layer clip cleanly at full weight onto a temporary actor copy of bone transforms
    int matched = EvaluateBoneClip(actor, clip, timeSec, lockRootMotion, 1.0f, outStats);
    if (matched <= 0) {
        for (size_t bi = 0; bi < nBones; ++bi) skel.bones[bi].currentLocalMatrix = baseWorld[bi];
        IKSolver::RefreshSkinPalette(actor);
        return 0;
    }

    std::vector<glm::mat4> layerWorld(nBones, glm::mat4(1.0f));
    for (size_t bi = 0; bi < nBones; ++bi) {
        layerWorld[bi] = skel.bones[bi].currentLocalMatrix;
    }

    // 3. Reconstruct hierarchy top-down: masked-out bones preserve exact local/world transform; masked-in bones blend!
    std::vector<glm::mat4> blendedWorld(nBones, glm::mat4(1.0f));
    std::vector<uint8_t> done(nBones, 0u);

    std::function<void(size_t)> blendBone = [&](size_t bi) {
        if (done[bi]) return;
        done[bi] = 1u;
        const auto& b = skel.bones[bi];
        const int p = b.parentBoneIndex;
        glm::mat4 parentOut = glm::mat4(1.0f);
        if (p >= 0 && p < static_cast<int>(nBones)) {
            blendBone(static_cast<size_t>(p));
            parentOut = blendedWorld[static_cast<size_t>(p)];
        }

        const float mW = (bi < boneMaskWeights.size()) ? std::clamp(boneMaskWeights[bi], 0.0f, 1.0f) : 1.0f;
        const float effW = mW * lw;

        if (effW <= 1e-5f) {
            // Exact preservation: if parent was also untouched, keep exact baseWorld[bi] bit-for-bit; else preserve local TRS
            if (p < 0 || (p < static_cast<int>(nBones) && baseWorld[static_cast<size_t>(p)] == parentOut)) {
                blendedWorld[bi] = baseWorld[bi];
            } else {
                glm::mat4 baseLocal = glm::inverse(baseWorld[static_cast<size_t>(p)]) * baseWorld[bi];
                blendedWorld[bi] = parentOut * baseLocal;
            }
            return;
        }

        glm::mat4 baseLocal = (p >= 0 && p < static_cast<int>(nBones))
            ? (glm::inverse(baseWorld[static_cast<size_t>(p)]) * baseWorld[bi])
            : baseWorld[bi];
        glm::mat4 layerLocal = (p >= 0 && p < static_cast<int>(nBones))
            ? (glm::inverse(layerWorld[static_cast<size_t>(p)]) * layerWorld[bi])
            : layerWorld[bi];

        glm::vec3 bP, bS, lP, lS;
        glm::quat bR, lR;
        DecomposeLocalMatTRS(baseLocal, bP, bR, bS);
        DecomposeLocalMatTRS(layerLocal, lP, lR, lS);

        glm::vec3 outP = bP;
        glm::quat outR = bR;
        glm::vec3 outS = bS;

        if (additive) {
            glm::mat4 bindLocal = (p >= 0 && p < static_cast<int>(nBones))
                ? (skel.bones[static_cast<size_t>(p)].inverseBindMatrix * b.bindWorldMatrix)
                : b.bindWorldMatrix;
            glm::vec3 refP, refS;
            glm::quat refR;
            DecomposeLocalMatTRS(bindLocal, refP, refR, refS);
            glm::quat deltaR = lR * glm::inverse(refR);
            if (deltaR.w < 0.0f) deltaR = -deltaR;
            glm::quat scaledDelta = glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), deltaR, effW));
            outP = bP + (lP - refP) * effW;
            outR = glm::normalize(scaledDelta * bR);
            outS = bS * glm::mix(glm::vec3(1.0f), glm::max(lS / glm::max(refS, glm::vec3(1e-4f)), glm::vec3(0.01f)), effW);
        } else {
            outP = glm::mix(bP, lP, effW);
            if (glm::dot(bR, lR) < 0.0f) lR = -lR;
            outR = glm::normalize(glm::slerp(bR, lR, effW));
            outS = glm::mix(bS, lS, effW);
        }

        glm::mat4 outLocal = glm::translate(glm::mat4(1.0f), outP)
                           * glm::mat4_cast(outR)
                           * glm::scale(glm::mat4(1.0f), outS);
        blendedWorld[bi] = parentOut * outLocal;
    };

    for (size_t bi = 0; bi < nBones; ++bi) blendBone(bi);
    for (size_t bi = 0; bi < nBones; ++bi) {
        skel.bones[bi].basePoseLocalMatrix = blendedWorld[bi];
        skel.bones[bi].currentLocalMatrix  = blendedWorld[bi];
    }
    IKSolver::RefreshSkinPalette(actor);
    return matched;
}

int SkeletonSystem::EvaluateBlendTree(
    GameObject& actor,
    const std::vector<std::pair<const AnimationClip*, float>>& weightedClips,
    float normalizedTime,
    bool lockRootMotion
) {
    if (!actor.skeleton.enabled || actor.skeleton.bones.empty() || weightedClips.empty()) return 0;
    float accumW = 0.0f;
    int totalMatched = 0;
    for (const auto& kv : weightedClips) {
        const AnimationClip* clip = kv.first;
        const float w = std::max(0.0f, kv.second);
        if (!clip || w <= 1e-5f) continue;
        float tSec = std::clamp(normalizedTime, 0.0f, 1.0f) * std::max(clip->duration, 0.01f);
        float blendW = (accumW <= 1e-5f) ? 1.0f : (w / (accumW + w));
        totalMatched = std::max(totalMatched, EvaluateBoneClip(actor, *clip, tSec, lockRootMotion, blendW, nullptr));
        accumW += w;
    }
    return totalMatched;
}

void SkeletonSystem::ResetToBindPose(GameObject& actor) {
    if (!actor.skeleton.enabled) return;
    auto& skel = actor.skeleton;
    const size_t nBones = skel.bones.size();
    const size_t nSkin  = std::min<size_t>(nBones, MAX_SKIN_BONES_PER_ACTOR);
    skel.skinMatrices.assign(nSkin, glm::mat4(1.0f));
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        b.basePoseLocalMatrix = b.bindWorldMatrix;
        b.currentLocalMatrix  = b.bindWorldMatrix;
        b.worldPos            = glm::vec3(actor.model * glm::vec4(b.localRestPos, 1.0f));
        b.physInitialized     = false;
    }
    skel.hasActivePoseOverride = false;
    skel.physAccumSec          = 0.0f;
}

// ============================================================================
// [FIX-51] BONE UNPARENT / ANTI-CYCLE REPARENT & DIRECT RIGGING FROM HIERARCHY
// ============================================================================
bool SkeletonSystem::IsBoneDescendant(const SkeletonRootComponent& skel, int candidateDescendant, int ancestorIdx) {
    const int n = static_cast<int>(skel.bones.size());
    if (candidateDescendant < 0 || candidateDescendant >= n || ancestorIdx < 0 || ancestorIdx >= n) return false;
    if (candidateDescendant == ancestorIdx) return true;
    int cur = skel.bones[static_cast<size_t>(candidateDescendant)].parentBoneIndex;
    int guard = 0;
    while (cur >= 0 && cur < n && guard < n) {
        if (cur == ancestorIdx) return true;
        cur = skel.bones[static_cast<size_t>(cur)].parentBoneIndex;
        ++guard;
    }
    return false;
}

bool SkeletonSystem::UnparentBone(SkeletonRootComponent& skel, int boneIdx) {
    const int n = static_cast<int>(skel.bones.size());
    if (boneIdx < 0 || boneIdx >= n) return false;
    auto& b = skel.bones[static_cast<size_t>(boneIdx)];
    if (b.parentBoneIndex < 0) return false; // Already a root bone!
    // Preserve exact world-space bind transform & rest position so mesh geometry NEVER shifts!
    b.parentBoneIndex = -1;
    b.localRestPos    = glm::vec3(b.bindWorldMatrix[3]);
    b.physInitialized = false;
    return true;
}

bool SkeletonSystem::ReparentBone(SkeletonRootComponent& skel, int childBoneIdx, int newParentBoneIdx) {
    const int n = static_cast<int>(skel.bones.size());
    if (childBoneIdx < 0 || childBoneIdx >= n) return false;
    if (newParentBoneIdx < 0) {
        return UnparentBone(skel, childBoneIdx);
    }
    if (newParentBoneIdx >= n || childBoneIdx == newParentBoneIdx) return false;
    // Anti-cycle guard: refuse to parent an ancestor underneath its own descendant!
    if (IsBoneDescendant(skel, newParentBoneIdx, childBoneIdx)) return false;

    auto& child = skel.bones[static_cast<size_t>(childBoneIdx)];
    if (child.parentBoneIndex == newParentBoneIdx) return false;
    // bindWorldMatrix & inverseBindMatrix stay invariant in model space; FK computes relative local dynamically!
    child.parentBoneIndex = newParentBoneIdx;
    child.localRestPos    = glm::vec3(child.bindWorldMatrix[3]);
    child.physInitialized = false;
    return true;
}

int SkeletonSystem::AttachRigFromMesh(GameObject& actor, const std::vector<Model>* sceneMeshes) {
    auto& skel = actor.skeleton;
    skel.enabled          = true;
    skel.archetype        = RigArchetype::Humanoid;
    skel.showSkeletonInVP = true;

    const Model* mdl = (sceneMeshes && actor.meshID >= 0 && actor.meshID < static_cast<int>(sceneMeshes->size()))
        ? &(*sceneMeshes)[static_cast<size_t>(actor.meshID)] : nullptr;

    // Priority #1: Extract exact native FBX/glTF skeleton joints if mesh carries importedBones!
    if (mdl && mdl->hasImportedBones() && BuildFromImportedBones(skel, mdl->getImportedBones())) {
        ResetToBindPose(actor);
        return static_cast<int>(skel.bones.size());
    }
    // Priority #2: Volumetric silhouette Auto-Fit Rig directly onto actual mesh vertices!
    if (mdl && !mdl->getVertices().empty() &&
        FitHumanoidRigToMesh(skel, mdl->getVertices(), mdl->getLocalAabbMin(), mdl->getLocalAabbMax())) {
        AutoMapHumanoidAvatar(skel);
        ResetToBindPose(actor);
        return static_cast<int>(skel.bones.size());
    }
    // Priority #3: Canonical procedural Humanoid rig matched to actor AABB height!
    skel.heightMeters = std::clamp(actor.aabbMax.z - actor.aabbMin.z, 0.8f, 3.5f);
    BuildBoneHierarchy(skel);
    AutoMapHumanoidAvatar(skel);
    ResetToBindPose(actor);
    return static_cast<int>(skel.bones.size());
}

// ============================================================================
// [FIX-44 / FIX-112 / FIX-119] PER-BONE PHYSICS TAGGING, FEEL PRESETS,
// 14+ FULL-BODY CAPSULE COLLIDERS & 120 Hz COSSERAT HAIR + COUPLED XPBD CLOTH
// ============================================================================
const char* SkeletonSystem::PhysicsFeelPresetName(PhysicsFeelPreset preset) {
    switch (preset) {
        case PhysicsFeelPreset::Off:     return "Off (Pure Anim)";
        case PhysicsFeelPreset::Relaxed: return "Relaxed (Default)";
        case PhysicsFeelPreset::Natural: return "Natural";
        case PhysicsFeelPreset::Dynamic: return "Dynamic";
        default:                         return "Relaxed (Default)";
    }
}

void SkeletonSystem::ApplyPhysicsFeelPreset(SkeletonRootComponent& skel, PhysicsFeelPreset preset) {
    skel.physicsFeelPreset = preset;
    switch (preset) {
        case PhysicsFeelPreset::Off:
            skel.enableBonePhysics = false;
            skel.physicsIntensity  = 0.00f;
            break;
        case PhysicsFeelPreset::Relaxed:
            skel.enableBonePhysics     = true;
            skel.physicsIntensity      = 0.55f;
            skel.softTissueSoftness    = 0.90f;
            skel.softTissueDamping     = 1.12f;
            skel.softTissueMaxTravelMm = 10.5f;
            break;
        case PhysicsFeelPreset::Natural:
            skel.enableBonePhysics     = true;
            skel.physicsIntensity      = 0.78f;
            skel.softTissueSoftness    = 1.05f;
            skel.softTissueDamping     = 0.98f;
            skel.softTissueMaxTravelMm = 14.0f;
            break;
        case PhysicsFeelPreset::Dynamic:
            skel.enableBonePhysics     = true;
            skel.physicsIntensity      = 1.00f;
            skel.softTissueSoftness    = 1.25f;
            skel.softTissueDamping     = 0.84f;
            skel.softTissueMaxTravelMm = 18.0f;
            break;
    }
}

void SkeletonSystem::ApplyPhysicsTagPreset(SkeletonBoneRuntime& bone, BonePhysicsTag tag) {
    bone.physicsTag      = tag;
    bone.physInitialized = false;
    switch (tag) {
        case BonePhysicsTag::Hair:
            // Cosserat-style silky hair rod: holds root crown volume, fluid bouncy tips
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.30f;
            bone.physDamping       = 0.24f;
            bone.physWindDrag      = 1.30f;
            bone.physGravityWeight = 0.62f;
            bone.physColliderRad   = 0.026f;
            break;
        case BonePhysicsTag::Cloth:
            // Supple woven fabric (cape/coat/jacket/sleeve) with aerodynamic billow
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.20f;
            bone.physDamping       = 0.26f;
            bone.physWindDrag      = 1.75f;
            bone.physGravityWeight = 0.72f;
            bone.physColliderRad   = 0.032f;
            break;
        case BonePhysicsTag::Skirt:
            // Coupled fabric skirt panels with strong body-thigh anti-penetration
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.24f;
            bone.physDamping       = 0.28f;
            bone.physWindDrag      = 1.45f;
            bone.physGravityWeight = 0.85f;
            bone.physColliderRad   = 0.036f;
            break;
        case BonePhysicsTag::Ribbon:
            // Lightweight scarf / ribbon / sash / streamer: high air lift, dramatic whip!
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.14f;
            bone.physDamping       = 0.18f;
            bone.physWindDrag      = 2.35f;
            bone.physGravityWeight = 0.42f;
            bone.physColliderRad   = 0.022f;
            break;
        case BonePhysicsTag::SoftBody:
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.68f;
            bone.physDamping       = 0.65f;
            bone.physWindDrag      = 0.08f;
            bone.physGravityWeight = 0.25f;
            bone.physColliderRad   = 0.042f;
            break;
        case BonePhysicsTag::SoftThigh:
            bone.hasSpringBone     = true;
            bone.physStiffness     = 0.85f;
            bone.physDamping       = 0.80f;
            bone.physWindDrag      = 0.04f;
            bone.physGravityWeight = 0.15f;
            bone.physColliderRad   = 0.055f;
            break;
        case BonePhysicsTag::Collider:
            bone.hasSpringBone     = false;
            bone.physStiffness     = 0.0f;
            bone.physDamping       = 0.0f;
            bone.physWindDrag      = 0.0f;
            bone.physGravityWeight = 0.0f;
            if (bone.role == BodyPartRole::Head) bone.physColliderRad = 0.108f;
            else if (bone.role == BodyPartRole::Torso) bone.physColliderRad = 0.138f;
            else if (bone.role == BodyPartRole::Pelvis) bone.physColliderRad = 0.132f;
            else if (bone.role == BodyPartRole::LeftArm || bone.role == BodyPartRole::RightArm) bone.physColliderRad = 0.058f;
            else if (bone.role == BodyPartRole::LeftLeg || bone.role == BodyPartRole::RightLeg) bone.physColliderRad = 0.088f;
            else bone.physColliderRad = 0.095f;
            break;
        case BonePhysicsTag::None:
        default:
            bone.hasSpringBone = false;
            break;
    }
}

int SkeletonSystem::ApplyPhysicsTagToChain(SkeletonRootComponent& skel, int rootBoneIdx, BonePhysicsTag tag) {
    const int n = static_cast<int>(skel.bones.size());
    if (rootBoneIdx < 0 || rootBoneIdx >= n) return 0;

    // Collect rootBoneIdx and all descendants via iterative queue
    std::vector<int> stack;
    std::vector<uint8_t> visited(static_cast<size_t>(n), 0);
    stack.push_back(rootBoneIdx);
    visited[static_cast<size_t>(rootBoneIdx)] = 1;
    int count = 0;

    while (!stack.empty()) {
        int cur = stack.back();
        stack.pop_back();
        ApplyPhysicsTagPreset(skel.bones[static_cast<size_t>(cur)], tag);
        ++count;
        for (int i = 0; i < n; ++i) {
            if (!visited[static_cast<size_t>(i)] && skel.bones[static_cast<size_t>(i)].parentBoneIndex == cur) {
                visited[static_cast<size_t>(i)] = 1;
                stack.push_back(i);
            }
        }
    }
    return count;
}

int SkeletonSystem::AutoTagPhysicsBones(SkeletonRootComponent& skel) {
    const int n = static_cast<int>(skel.bones.size());
    if (n == 0) return 0;

    // Ensure HumanoidAvatar is populated so we can auto-build all 14+ Full-Body Capsule Colliders!
    if (!skel.humanoidAvatar.configured) {
        AutoMapHumanoidAvatar(skel);
    }

    // Build set of core anatomy bone indices so chain propagation never steals limbs/spine
    std::vector<uint8_t> isCoreAnatomy(static_cast<size_t>(n), 0);
    for (int s = 0; s <= static_cast<int>(HumanoidBoneSlot::RightToes); ++s) {
        int bi = skel.humanoidAvatar.boneIndices[static_cast<size_t>(s)];
        if (bi >= 0 && bi < n) isCoreAnatomy[static_cast<size_t>(bi)] = 1;
    }

    auto isDynTag = [](BonePhysicsTag t) {
        return (t == BonePhysicsTag::Hair || t == BonePhysicsTag::Cloth ||
                t == BonePhysicsTag::Skirt || t == BonePhysicsTag::Ribbon ||
                t == BonePhysicsTag::SoftBody || t == BonePhysicsTag::SoftThigh);
    };

    // Precompute whether each bone has any core anatomy descendant so we NEVER tag a structural leg/arm bone as SoftThigh!
    std::vector<std::vector<int>> childrenList(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        int p = skel.bones[static_cast<size_t>(i)].parentBoneIndex;
        if (p >= 0 && p < n && p != i) childrenList[static_cast<size_t>(p)].push_back(i);
    }
    std::vector<int> coreDescMemo(static_cast<size_t>(n), -1);
    std::vector<uint8_t> visitMemo(static_cast<size_t>(n), 0);
    std::function<bool(int)> hasCoreDesc = [&](int u) -> bool {
        if (u < 0 || u >= n) return false;
        if (coreDescMemo[static_cast<size_t>(u)] >= 0) return coreDescMemo[static_cast<size_t>(u)] != 0;
        if (visitMemo[static_cast<size_t>(u)]) return false;
        visitMemo[static_cast<size_t>(u)] = 1;
        bool found = false;
        for (int c : childrenList[static_cast<size_t>(u)]) {
            if (isCoreAnatomy[static_cast<size_t>(c)] || hasCoreDesc(c)) { found = true; break; }
        }
        visitMemo[static_cast<size_t>(u)] = 0;
        coreDescMemo[static_cast<size_t>(u)] = found ? 1 : 0;
        return found;
    };
    const int lUpLegIdx = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftUpperLeg);
    const int rUpLegIdx = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightUpperLeg);

    // [FIX-118] True rig stature for scale-aware collider radii & anchor-coincidence detection
    // (supports 0.01x micro-rigs ~1.6cm & 100x rigs without 60x oversized capsules!)
    const float rigH = std::clamp(skel.heightMeters, 0.002f, 500.0f);
    const float anchorEps = std::max(1e-4f, rigH * 0.008f);
    auto isCoincidentStructuralAnchor = [&](int idx) -> bool {
        if (childrenList[static_cast<size_t>(idx)].empty()) return false;
        const auto& bone = skel.bones[static_cast<size_t>(idx)];
        const glm::vec3 pIdx = glm::vec3(bone.bindWorldMatrix[3]);
        // Coincident with core parent bone (e.g. Bone_ShawlE01_L right on Bip001 L UpperArm)
        if (bone.parentBoneIndex >= 0 && bone.parentBoneIndex < n &&
            isCoreAnatomy[static_cast<size_t>(bone.parentBoneIndex)]) {
            const glm::vec3 pPar = glm::vec3(skel.bones[static_cast<size_t>(bone.parentBoneIndex)].bindWorldMatrix[3]);
            if (glm::length(pIdx - pPar) < anchorEps) return true;
        }
        // Coincident with core limb joint AND branching 2+ garment sub-chains (e.g. Bone_ShawlA01_R on Shoulder/UpperArm)
        if (childrenList[static_cast<size_t>(idx)].size() >= 2) {
            static const HumanoidBoneSlot kJointAnchors[] = {
                HumanoidBoneSlot::LeftUpperArm, HumanoidBoneSlot::RightUpperArm,
                HumanoidBoneSlot::LeftLowerArm, HumanoidBoneSlot::RightLowerArm,
                HumanoidBoneSlot::LeftUpperLeg, HumanoidBoneSlot::RightUpperLeg
            };
            for (HumanoidBoneSlot sl : kJointAnchors) {
                int sbi = skel.humanoidAvatar.getBone(sl);
                if (sbi >= 0 && sbi < n && sbi != idx) {
                    const glm::vec3 pCore = glm::vec3(skel.bones[static_cast<size_t>(sbi)].bindWorldMatrix[3]);
                    if (glm::length(pIdx - pCore) < anchorEps) return true;
                }
            }
        }
        return false;
    };
    std::vector<BonePhysicsTag> anchorSeedTag(static_cast<size_t>(n), BonePhysicsTag::None);

    int tagged = 0;
    // Pass 1: Dynamic Hair / Skirt / Scarf-Ribbon / Cloth / SoftBody (Chest) / SoftThigh (Thigh & Hip) keyword classification
    for (int i = 0; i < n; ++i) {
        auto& b = skel.bones[static_cast<size_t>(i)];
        if (isCoreAnatomy[static_cast<size_t>(i)]) continue;
        std::string nm = ToLowerStr(b.name);
        BonePhysicsTag candTag = BonePhysicsTag::None;
        if (nm.find("hair") != std::string::npos || nm.find("bang") != std::string::npos ||
            nm.find("ponytail") != std::string::npos || nm.find("ahoge") != std::string::npos ||
            nm.find("braid") != std::string::npos || nm.find("fringe") != std::string::npos ||
            nm.find("twin") != std::string::npos || nm.find("strand") != std::string::npos ||
            nm.find("kami") != std::string::npos || nm.find("maegami") != std::string::npos) {
            candTag = BonePhysicsTag::Hair;
        } else if (nm.find("skirt") != std::string::npos || nm.find("dress") != std::string::npos ||
                   nm.find("hakama") != std::string::npos || nm.find("apron") != std::string::npos ||
                   nm.find("tasset") != std::string::npos || nm.find("pleat") != std::string::npos) {
            candTag = BonePhysicsTag::Skirt;
        } else if (nm.find("ribbon") != std::string::npos || nm.find("tassel") != std::string::npos ||
                   nm.find("scarf") != std::string::npos || nm.find("sash") != std::string::npos ||
                   nm.find("muffler") != std::string::npos || nm.find("shawl") != std::string::npos ||
                   nm.find("dangle") != std::string::npos || nm.find("pendant") != std::string::npos ||
                   nm.find("earring") != std::string::npos || nm.find("tail") != std::string::npos ||
                   nm.find("cord") != std::string::npos || nm.find("strap") != std::string::npos ||
                   nm.find("streamer") != std::string::npos || nm.find("obi") != std::string::npos ||
                   nm.find("bowtie") != std::string::npos || nm.find("belt") != std::string::npos ||
                   nm.find("tie_") != std::string::npos || nm.find("_tie") != std::string::npos) {
            candTag = BonePhysicsTag::Ribbon;
        } else if (nm.find("cloth") != std::string::npos || nm.find("cape") != std::string::npos ||
                   nm.find("cloak") != std::string::npos || nm.find("coat") != std::string::npos ||
                   nm.find("jacket") != std::string::npos || nm.find("sleeve") != std::string::npos ||
                   nm.find("mantle") != std::string::npos || nm.find("hem") != std::string::npos ||
                   nm.find("hood") != std::string::npos || nm.find("flap") != std::string::npos) {
            candTag = BonePhysicsTag::Cloth;
        } else if (!hasCoreDesc(i) && (
                   nm.find("thigh_soft") != std::string::npos || nm.find("thigh_jiggle") != std::string::npos ||
                   nm.find("thighsoft") != std::string::npos  || nm.find("thigh_dyn") != std::string::npos ||
                   nm.find("thigh_phy") != std::string::npos  || nm.find("hip_soft") != std::string::npos ||
                   nm.find("hipsoft") != std::string::npos    || nm.find("hip_jiggle") != std::string::npos ||
                   nm.find("glute") != std::string::npos      || nm.find("butt") != std::string::npos ||
                   nm.find("momo") != std::string::npos       || nm.find("oshiri") != std::string::npos ||
                   nm.find("femur_soft") != std::string::npos || nm.find("pelvis_soft") != std::string::npos ||
                   nm.find("leg_soft") != std::string::npos ||
                   ((b.parentBoneIndex == lUpLegIdx || b.parentBoneIndex == rUpLegIdx) &&
                    (nm.find("hippart") != std::string::npos || nm.find("thighpart") != std::string::npos ||
                     nm.find("thightwist") != std::string::npos || nm.find("uplegtwist") != std::string::npos)))) {
            candTag = BonePhysicsTag::SoftThigh;
        } else if (nm.find("breast") != std::string::npos || nm.find("bust") != std::string::npos ||
                   nm.find("boob") != std::string::npos   || nm.find("oppai") != std::string::npos ||
                   nm.find("mune") != std::string::npos   || nm.find("chest_soft") != std::string::npos ||
                   nm.find("pec_soft") != std::string::npos || nm.find("jiggle") != std::string::npos ||
                   nm.find("softbody") != std::string::npos) {
            candTag = BonePhysicsTag::SoftBody;
        }

        if (candTag != BonePhysicsTag::None) {
            if (candTag != BonePhysicsTag::SoftBody && candTag != BonePhysicsTag::SoftThigh &&
                isCoincidentStructuralAnchor(i)) {
                // Keep hub bone firmly anchored to its limb/shoulder while seeding its free-hanging child chains!
                anchorSeedTag[static_cast<size_t>(i)] = candTag;
            } else {
                ApplyPhysicsTagPreset(b, candTag);
                ++tagged;
            }
        }
    }

    // Pass 2: Propagate dynamic tag down unnamed descendant joints (e.g. Scarf_01 -> Joint_02 -> End, or anchored Shawl hub -> free Amice chains)
    bool changed = true;
    int guardIter = 0;
    while (changed && guardIter++ < 12) {
        changed = false;
        for (int i = 0; i < n; ++i) {
            auto& b = skel.bones[static_cast<size_t>(i)];
            if (b.physicsTag != BonePhysicsTag::None || isCoreAnatomy[static_cast<size_t>(i)]) continue;
            int p = b.parentBoneIndex;
            if (p >= 0 && p < n) {
                BonePhysicsTag inheritTag = skel.bones[static_cast<size_t>(p)].physicsTag;
                if (!isDynTag(inheritTag)) inheritTag = anchorSeedTag[static_cast<size_t>(p)];
                if (isDynTag(inheritTag)) {
                    ApplyPhysicsTagPreset(b, inheritTag);
                    ++tagged;
                    changed = true;
                }
            }
        }
    }

    // Pass 3: [FIX-112 / FIX-118] 14+ Full-Body Capsule Auto-Colliders via HumanoidAvatar scaled proportionally to true stature
    // (Head, Neck, Chest, Spine, Hips, Shoulders, UpperArms, ForeArms, Thighs, Shins)
    const float sc = std::clamp(rigH / 1.80f, 0.002f, 250.0f);
    static const std::pair<HumanoidBoneSlot, float> kFullBodyColliders[] = {
        { HumanoidBoneSlot::Head,          0.092f },
        { HumanoidBoneSlot::Neck,          0.048f },
        { HumanoidBoneSlot::UpperChest,    0.095f },
        { HumanoidBoneSlot::Chest,         0.100f },
        { HumanoidBoneSlot::Spine,         0.088f },
        { HumanoidBoneSlot::Hips,          0.102f },
        { HumanoidBoneSlot::LeftShoulder,  0.052f },
        { HumanoidBoneSlot::RightShoulder, 0.052f },
        { HumanoidBoneSlot::LeftUpperArm,  0.045f },
        { HumanoidBoneSlot::RightUpperArm, 0.045f },
        { HumanoidBoneSlot::LeftLowerArm,  0.036f },
        { HumanoidBoneSlot::RightLowerArm, 0.036f },
        { HumanoidBoneSlot::LeftUpperLeg,  0.068f },
        { HumanoidBoneSlot::RightUpperLeg, 0.068f },
        { HumanoidBoneSlot::LeftLowerLeg,  0.050f },
        { HumanoidBoneSlot::RightLowerLeg, 0.050f },
    };
    for (const auto& entry : kFullBodyColliders) {
        int bi = skel.humanoidAvatar.getBone(entry.first);
        if (bi < 0 || bi >= n) continue;
        auto& b = skel.bones[static_cast<size_t>(bi)];
        if (isDynTag(b.physicsTag)) continue;
        if (b.physicsTag != BonePhysicsTag::Collider) ++tagged;
        ApplyPhysicsTagPreset(b, BonePhysicsTag::Collider);
        b.physColliderRad = entry.second * sc;
    }

    // Pass 4: Fallback anatomical name-matching for non-humanoid / unmapped bones
    for (auto& b : skel.bones) {
        if (b.physicsTag != BonePhysicsTag::None) continue;
        std::string nm = ToLowerStr(b.name);
        bool isTwist = (nm.find("part1") != std::string::npos || nm.find("part2") != std::string::npos ||
                        nm.find("twist") != std::string::npos || nm.find("roll") != std::string::npos ||
                        nm.find("_jnt") != std::string::npos);
        if (isTwist) continue;
        if (nm == "head" || nm == "head_m" || nm.find("head_") != std::string::npos ||
            nm == "neck" || nm == "neck_m" ||
            nm == "chest" || nm == "chest_m" || nm == "spine" || nm == "spine1" || nm == "spine1_m" ||
            nm == "spine2" || nm == "spine2_m" || nm == "spine_02" ||
            nm == "hips" || nm == "pelvis" || nm == "root_m" ||
            nm.find("shoulder") != std::string::npos || nm.find("upperarm") != std::string::npos ||
            nm.find("forearm") != std::string::npos || nm.find("elbow") != std::string::npos ||
            nm == "hip_l" || nm == "hip_r" || nm.find("thigh") != std::string::npos || nm.find("upleg") != std::string::npos ||
            nm == "knee_l" || nm == "knee_r" || nm.find("calf") != std::string::npos || nm.find("shin") != std::string::npos) {
            ApplyPhysicsTagPreset(b, BonePhysicsTag::Collider);
            if (nm.find("head") != std::string::npos) b.physColliderRad = 0.108f * sc;
            else if (nm.find("neck") != std::string::npos) b.physColliderRad = 0.058f * sc;
            else if (nm.find("chest") != std::string::npos || nm.find("spine") != std::string::npos) b.physColliderRad = 0.135f * sc;
            else if (nm == "hips" || nm == "pelvis" || nm == "root_m") b.physColliderRad = 0.132f * sc;
            else if (nm.find("forearm") != std::string::npos || nm.find("elbow") != std::string::npos) b.physColliderRad = 0.048f * sc;
            else if (nm.find("shoulder") != std::string::npos || nm.find("upperarm") != std::string::npos) b.physColliderRad = 0.062f * sc;
            else if (nm.find("knee") != std::string::npos || nm.find("calf") != std::string::npos || nm.find("shin") != std::string::npos) b.physColliderRad = 0.066f * sc;
            else b.physColliderRad = 0.090f * sc;
            ++tagged;
        }
    }
    return tagged;
}

void SkeletonSystem::ResetBonePhysicsState(GameObject& actor) {
    if (!actor.skeleton.enabled) return;
    auto& skel = actor.skeleton;
    for (auto& b : skel.bones) {
        b.physInitialized    = false;
        b.currentLocalMatrix = b.basePoseLocalMatrix;
        b.worldPos           = glm::vec3(actor.model * glm::vec4(glm::vec3(b.currentLocalMatrix[3]), 1.0f));
        b.prevHeadWorld      = b.worldPos;
        b.softOffsetLocal    = glm::vec3(0.0f);
        b.softVelLocal       = glm::vec3(0.0f);
        b.prevParentVelW     = glm::vec3(0.0f);
    }
    skel.physAccumSec      = 0.0f;
    skel.prevPelvisVelZ    = 0.0f;
    skel.hasPrevPelvisVelZ = false;
}

namespace {

inline bool IsSoftTissueTag(BonePhysicsTag tag) {
    return (tag == BonePhysicsTag::SoftBody || tag == BonePhysicsTag::SoftThigh);
}

inline bool IsDynamicPhysicsTag(BonePhysicsTag tag) {
    return (tag == BonePhysicsTag::Hair ||
            tag == BonePhysicsTag::Cloth ||
            tag == BonePhysicsTag::Skirt ||
            tag == BonePhysicsTag::Ribbon ||
            tag == BonePhysicsTag::SoftBody ||
            tag == BonePhysicsTag::SoftThigh);
}

inline bool IsSheetClothTag(BonePhysicsTag tag) {
    return (tag == BonePhysicsTag::Cloth ||
            tag == BonePhysicsTag::Skirt ||
            tag == BonePhysicsTag::Ribbon);
}

inline bool IsFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

glm::quat SafeFromToQuat(const glm::vec3& fromUnit, const glm::vec3& toUnit) {
    float d = std::clamp(glm::dot(fromUnit, toUnit), -1.0f, 1.0f);
    if (d > 0.99999f) return glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    if (d < -0.99999f) {
        glm::vec3 ortho = (std::abs(fromUnit.x) < 0.85f) ? glm::vec3(1.0f, 0.0f, 0.0f) : glm::vec3(0.0f, 1.0f, 0.0f);
        glm::vec3 axis = glm::normalize(glm::cross(fromUnit, ortho));
        return glm::angleAxis(kPi, axis);
    }
    glm::vec3 axis = glm::cross(fromUnit, toUnit);
    float s = std::sqrt((1.0f + d) * 2.0f);
    float invS = 1.0f / std::max(s, 1e-6f);
    return glm::normalize(glm::quat(s * 0.5f, axis.x * invS, axis.y * invS, axis.z * invS));
}

// Exact Christer Ericson (2005, Real-Time Collision Detection §5.1.9) Segment-vs-Segment Closest Points!
float ClosestPointsSegmentSegment(
    const glm::vec3& p1, const glm::vec3& q1,
    const glm::vec3& p2, const glm::vec3& q2,
    float& outS, float& outT,
    glm::vec3& outC1, glm::vec3& outC2)
{
    const glm::vec3 d1 = q1 - p1;
    const glm::vec3 d2 = q2 - p2;
    const glm::vec3 r  = p1 - p2;
    const float a = glm::dot(d1, d1);
    const float e = glm::dot(d2, d2);
    const float f = glm::dot(d2, r);
    constexpr float kEps = 1e-8f;

    float s = 0.0f, t = 0.0f;
    if (a <= kEps && e <= kEps) {
        s = t = 0.0f;
    } else if (a <= kEps) {
        s = 0.0f;
        t = std::clamp(f / e, 0.0f, 1.0f);
    } else {
        const float c = glm::dot(d1, r);
        if (e <= kEps) {
            t = 0.0f;
            s = std::clamp(-c / a, 0.0f, 1.0f);
        } else {
            const float b = glm::dot(d1, d2);
            const float denom = a * e - b * b;
            s = (denom > kEps) ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = std::clamp(-c / a, 0.0f, 1.0f);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = std::clamp((b - c) / a, 0.0f, 1.0f);
            }
        }
    }
    outS  = s;
    outT  = t;
    outC1 = p1 + d1 * s;
    outC2 = p2 + d2 * t;
    const glm::vec3 diff = outC1 - outC2;
    return glm::dot(diff, diff);
}

} // anonymous namespace

int SkeletonSystem::StepSpringBoneXPBD(
    GameObject& actor,
    float deltaTime,
    const Cogent::Physics::WindSystem* windSystem,
    float simTime,
    float* outMaxDeflectDeg,
    float* outMaxPenetrationM,
    SoftTissueStats* outSoftStats
) {
    if (outMaxDeflectDeg)   *outMaxDeflectDeg   = 0.0f;
    if (outMaxPenetrationM) *outMaxPenetrationM = 0.0f;
    if (outSoftStats)       *outSoftStats       = SoftTissueStats{};
    auto& skel = actor.skeleton;
    if (!skel.enabled || skel.bones.empty()) return 0;

    const size_t nBones = skel.bones.size();
    int dynamicCount = 0;
    for (const auto& b : skel.bones) {
        if (IsDynamicPhysicsTag(b.physicsTag)) ++dynamicCount;
    }
    if (dynamicCount == 0) return 0;

    // [FIX-119] Master Secondary Physics Intensity & Feel Preset Gate:
    // If preset == Off or physicsIntensity == 0, cleanly preserve pure authored/imported animation (0.0 deg / 0.0 mm)!
    const float wInt = (!skel.enableBonePhysics || skel.physicsFeelPreset == PhysicsFeelPreset::Off)
        ? 0.0f
        : std::clamp(skel.physicsIntensity, 0.0f, 1.0f);
    if (wInt <= 1e-4f) {
        const size_t nSkinOff = std::min<size_t>(nBones, MAX_SKIN_BONES_PER_ACTOR);
        if (skel.skinMatrices.size() != nSkinOff) skel.skinMatrices.assign(nSkinOff, glm::mat4(1.0f));
        for (size_t bi = 0; bi < nBones; ++bi) {
            auto& b = skel.bones[bi];
            b.currentLocalMatrix = b.basePoseLocalMatrix;
            b.worldPos           = glm::vec3(actor.model * glm::vec4(glm::vec3(b.currentLocalMatrix[3]), 1.0f));
            b.softOffsetLocal    = glm::vec3(0.0f);
            b.softVelLocal       = glm::vec3(0.0f);
            b.physInitialized    = false;
            if (bi < nSkinOff) skel.skinMatrices[bi] = b.currentLocalMatrix * b.inverseBindMatrix;
        }
        return 0;
    }
    const float coneScale    = 0.46f + 0.54f * wInt;
    const float forceScale   = 0.54f + 0.46f * wInt;
    const float dampBoost    = (1.0f - wInt) * 0.20f;
    const float softIntScale = 0.50f + 0.50f * wInt;
    const float softAccScale = 0.55f + 0.45f * wInt;
    const float poseBlendW   = 0.66f + 0.34f * wInt;
    const float idleCapDeg   = glm::mix(18.0f, 28.0f, wInt);
    const float actCapDeg    = glm::mix(44.0f, 74.0f, wInt);

    // 1. Clamp raw dt aggressively so lag spikes / breakpoints NEVER cause NaN or Verlet explosions!
    const float clampedDt = std::clamp(std::isfinite(deltaTime) ? deltaTime : 0.0f, 0.0f, 0.05f);
    constexpr float kFixedDt = 1.0f / 120.0f; // 120 Hz Cosserat Hair / Coupled XPBD Cloth fixed timestep
    skel.physAccumSec = std::min(skel.physAccumSec + clampedDt, kFixedDt * 4.0f);

    int subSteps = 0;
    while (skel.physAccumSec >= kFixedDt && subSteps < 4) {
        skel.physAccumSec -= kFixedDt;
        ++subSteps;
    }
    if (subSteps == 0) subSteps = 1; // Guarantee continuous smooth pose evaluation at >120 FPS

    // 2. Real character root translational velocity (rootPos - prevRootPos)/dt for global locomotion drag
    const glm::vec3 rootWorldPos = glm::vec3(actor.model[3]);
    glm::vec3 rootVel(0.0f);
    if (skel.hasPrevRootPos && clampedDt > 1e-4f) {
        rootVel = (rootWorldPos - skel.prevRootWorldPos) / clampedDt;
        const float rvLen = glm::length(rootVel);
        if (!std::isfinite(rvLen) || rvLen > 12.0f) {
            rootVel = (rvLen > 1e-4f && std::isfinite(rvLen)) ? (rootVel * (12.0f / rvLen)) : glm::vec3(0.0f);
        }
    }
    skel.prevRootWorldPos = rootWorldPos;
    skel.hasPrevRootPos   = true;

    // 3. Build topological parent-before-child ordering, primary child tips, chain depth & relative base transforms
    std::vector<int> topoOrder;
    topoOrder.reserve(nBones);
    std::vector<uint8_t> visited(nBones, 0);
    std::function<void(size_t)> visitTopo = [&](size_t bi) {
        if (visited[bi]) return;
        visited[bi] = 1;
        int p = skel.bones[bi].parentBoneIndex;
        if (p >= 0 && p < static_cast<int>(nBones) && static_cast<size_t>(p) != bi) {
            visitTopo(static_cast<size_t>(p));
        }
        topoOrder.push_back(static_cast<int>(bi));
    };
    for (size_t bi = 0; bi < nBones; ++bi) visitTopo(bi);

    std::vector<int> primaryChild(nBones, -1);
    for (size_t ci = 0; ci < nBones; ++ci) {
        int p = skel.bones[ci].parentBoneIndex;
        if (p < 0 || p >= static_cast<int>(nBones)) continue;
        float dist = glm::length(glm::vec3(skel.bones[ci].bindWorldMatrix[3]) - glm::vec3(skel.bones[p].bindWorldMatrix[3]));
        if (dist < 1e-4f) continue;
        if (primaryChild[p] < 0 ||
            (skel.bones[ci].physicsTag == skel.bones[p].physicsTag &&
             skel.bones[primaryChild[p]].physicsTag != skel.bones[p].physicsTag)) {
            primaryChild[p] = static_cast<int>(ci);
        }
    }

    // Dynamic chain depth (0 at strand root -> 1, 2, 3... toward tip) for Cosserat stiffness gradient & wave flutter
    std::vector<int> chainDepth(nBones, 0);
    for (int bi : topoOrder) {
        const auto& b = skel.bones[static_cast<size_t>(bi)];
        int p = b.parentBoneIndex;
        if (IsDynamicPhysicsTag(b.physicsTag) && p >= 0 && p < static_cast<int>(nBones) &&
            IsDynamicPhysicsTag(skel.bones[static_cast<size_t>(p)].physicsTag)) {
            chainDepth[static_cast<size_t>(bi)] = chainDepth[static_cast<size_t>(p)] + 1;
        }
    }

    // [FIX-118] Compute true world-space stature factor sRig = rigHeightW / 1.70m so micro-scaled
    // (0.01x HoyoToon ~1.68cm) and giant/cm rigs use 100% proportional floorZ, colliders, lateral links & tip radii!
    float bindMinZW = 1e20f, bindMaxZW = -1e20f;
    for (size_t bi = 0; bi < nBones; ++bi) {
        const float zW = (actor.model * glm::vec4(glm::vec3(skel.bones[bi].bindWorldMatrix[3]), 1.0f)).z;
        if (std::isfinite(zW)) { bindMinZW = std::min(bindMinZW, zW); bindMaxZW = std::max(bindMaxZW, zW); }
    }
    const float actorScaleZ = std::max(1e-4f, glm::length(glm::vec3(actor.model[2])));
    const float rawSpanZW   = bindMaxZW - bindMinZW;
    const float rigHeightW  = (std::isfinite(rawSpanZW) && rawSpanZW > 1e-3f)
        ? std::clamp(rawSpanZW, 0.002f, 500.0f)
        : std::clamp(skel.heightMeters * actorScaleZ, 0.002f, 500.0f);
    const float sRig = std::clamp(rigHeightW / 1.70f, 0.002f, 250.0f);

    std::vector<glm::vec3> localTipVec(nBones, glm::vec3(0.0f, 0.0f, -0.12f * sRig));
    std::vector<glm::mat4> baseLocalRel(nBones, glm::mat4(1.0f));
    std::vector<glm::mat4> solvedModelLocal(nBones, glm::mat4(1.0f));
    std::vector<glm::vec3> bindTipPosM(nBones, glm::vec3(0.0f));

    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        float detBase = glm::determinant(glm::mat3(b.basePoseLocalMatrix));
        if (!std::isfinite(detBase) || std::abs(detBase) < 1e-7f) {
            b.basePoseLocalMatrix = b.bindWorldMatrix;
        }
        solvedModelLocal[bi] = b.basePoseLocalMatrix;

        int p = b.parentBoneIndex;
        if (p >= 0 && p < static_cast<int>(nBones)) {
            float pDet = glm::determinant(glm::mat3(skel.bones[p].basePoseLocalMatrix));
            glm::mat4 invP = (std::abs(pDet) > 1e-7f) ? glm::inverse(skel.bones[p].basePoseLocalMatrix) : glm::mat4(1.0f);
            baseLocalRel[bi] = invP * b.basePoseLocalMatrix;
        } else {
            baseLocalRel[bi] = b.basePoseLocalMatrix;
        }

        if (primaryChild[bi] >= 0) {
            glm::vec3 childBindW = glm::vec3(skel.bones[primaryChild[bi]].bindWorldMatrix[3]);
            glm::vec3 tipL = glm::vec3(b.inverseBindMatrix * glm::vec4(childBindW, 1.0f));
            if (glm::length(tipL) > 1e-5f && IsFiniteVec3(tipL)) {
                localTipVec[bi] = tipL;
            }
        } else if (p >= 0 && p < static_cast<int>(nBones)) {
            glm::vec3 d = glm::vec3(b.bindWorldMatrix[3]) - glm::vec3(skel.bones[p].bindWorldMatrix[3]);
            float dLen = glm::length(d);
            glm::vec3 dirM = (dLen > 1e-5f) ? (d / dLen) : glm::vec3(0.0f, 0.0f, -1.0f);
            float leafLen = std::clamp(dLen * 0.78f, 0.08f * sRig, 0.24f * sRig);
            glm::vec3 tipL = glm::vec3(b.inverseBindMatrix * glm::vec4(dirM * leafLen, 0.0f));
            if (glm::length(tipL) > 1e-5f && IsFiniteVec3(tipL)) {
                localTipVec[bi] = tipL;
            }
        }
        bindTipPosM[bi] = glm::vec3(b.bindWorldMatrix * glm::vec4(localTipVec[bi], 1.0f));
    }

    // [FIX-112 / FIX-113] Auto-discover sibling lateral sheet constraints ONLY between Cloth / Skirt / Ribbon
    // chains that share the EXACT SAME rigid anatomy ancestor (e.g. both rooted on Hips or both on Chest)
    // so an arm sleeve is NEVER welded to a torso scarf!
    auto findRigidAncestor = [&](int bi) -> int {
        int cur = skel.bones[static_cast<size_t>(bi)].parentBoneIndex;
        int guard = 0;
        while (cur >= 0 && cur < static_cast<int>(nBones) && guard++ < 32) {
            if (!IsDynamicPhysicsTag(skel.bones[static_cast<size_t>(cur)].physicsTag)) return cur;
            cur = skel.bones[static_cast<size_t>(cur)].parentBoneIndex;
        }
        return -1;
    };
    struct LateralLink {
        int   a = -1;
        int   b = -1;
        float restDist = 0.0f;
        float stiffness = 0.25f;
    };
    std::vector<LateralLink> lateralLinks;
    std::vector<int> primaryLateralNeighbor(nBones, -1);
    {
        std::vector<int> sheetBones;
        std::vector<int> rigidAnc(nBones, -1);
        for (int bi : topoOrder) {
            if (IsSheetClothTag(skel.bones[static_cast<size_t>(bi)].physicsTag)) {
                sheetBones.push_back(bi);
                rigidAnc[static_cast<size_t>(bi)] = findRigidAncestor(bi);
            }
        }
        const size_t sn = sheetBones.size();
        const float latMinD = 0.02f * sRig;
        const float latMaxD = 0.22f * sRig;
        for (size_t i = 0; i < sn; ++i) {
            const int ai = sheetBones[i];
            const auto& ba = skel.bones[static_cast<size_t>(ai)];
            int best1 = -1, best2 = -1;
            float d1 = latMaxD, d2 = latMaxD;
            for (size_t j = 0; j < sn; ++j) {
                if (i == j) continue;
                const int bi = sheetBones[j];
                const auto& bb = skel.bones[static_cast<size_t>(bi)];
                if (bb.physicsTag != ba.physicsTag) continue;
                if (rigidAnc[static_cast<size_t>(bi)] != rigidAnc[static_cast<size_t>(ai)]) continue;
                if (chainDepth[static_cast<size_t>(bi)] != chainDepth[static_cast<size_t>(ai)]) continue;
                if (bb.parentBoneIndex == ai || ba.parentBoneIndex == bi) continue;
                const float d = glm::length(bindTipPosM[static_cast<size_t>(ai)] - bindTipPosM[static_cast<size_t>(bi)]);
                if (d < latMinD || d > latMaxD) continue;
                if (d < d1) { d2 = d1; best2 = best1; d1 = d; best1 = bi; }
                else if (d < d2) { d2 = d; best2 = bi; }
            }
            primaryLateralNeighbor[static_cast<size_t>(ai)] = best1;
            const float kStiff = (ba.physicsTag == BonePhysicsTag::Ribbon) ? 0.14f : 0.24f;
            if (best1 > ai) lateralLinks.push_back({ ai, best1, d1, kStiff });
            if (best2 > ai) lateralLinks.push_back({ ai, best2, d2, kStiff * 0.70f });
        }
    }

    // 4. Collect ALL active Full-Body Capsule Colliders in World Space AND Bind Model Space (14+ anatomy capsules!)
    //    [FIX-112 / FIX-113 / FIX-118] Scale-aware body capsule lengths & radii!
    const int headSlotBone = skel.humanoidAvatar.getBone(HumanoidBoneSlot::Head);
    std::vector<uint8_t> isAnatomyEndpoint(nBones, 0);
    for (int s = 0; s <= static_cast<int>(HumanoidBoneSlot::RightToes); ++s) {
        int sbi = skel.humanoidAvatar.getBone(static_cast<HumanoidBoneSlot>(s));
        if (sbi >= 0 && sbi < static_cast<int>(nBones)) isAnatomyEndpoint[static_cast<size_t>(sbi)] = 1;
    }
    struct BodyCollider {
        int       boneIdx;
        glm::vec3 a;
        glm::vec3 b;
        glm::vec3 bindA;
        glm::vec3 bindB;
        float     radius;
    };
    std::vector<BodyCollider> colliders;
    colliders.reserve(32);
    for (size_t bi = 0; bi < nBones; ++bi) {
        const auto& b = skel.bones[bi];
        if (b.physicsTag != BonePhysicsTag::Collider) continue;
        glm::vec3 a     = glm::vec3(actor.model * glm::vec4(glm::vec3(b.basePoseLocalMatrix[3]), 1.0f));
        glm::vec3 bEnd  = a;
        glm::vec3 bindA = glm::vec3(b.bindWorldMatrix[3]);
        glm::vec3 bindB = bindA;
        const bool isHeadBone = (static_cast<int>(bi) == headSlotBone) || (b.role == BodyPartRole::Head);
        if (!isHeadBone) {
            float bestLen = 0.0f;
            for (size_t ci = 0; ci < nBones; ++ci) {
                if (skel.bones[ci].parentBoneIndex != static_cast<int>(bi)) continue;
                if (IsDynamicPhysicsTag(skel.bones[ci].physicsTag)) continue;
                if (!isAnatomyEndpoint[ci] && skel.bones[ci].physicsTag != BonePhysicsTag::Collider) continue;
                glm::vec3 candEnd = glm::vec3(actor.model * glm::vec4(glm::vec3(skel.bones[ci].basePoseLocalMatrix[3]), 1.0f));
                const float segLen = glm::length(candEnd - a);
                if (segLen > 0.02f * sRig && segLen < 0.60f * sRig && segLen > bestLen) {
                    bestLen = segLen;
                    bEnd  = candEnd;
                    bindB = glm::vec3(skel.bones[ci].bindWorldMatrix[3]);
                }
            }
        }
        colliders.push_back({ static_cast<int>(bi), a, bEnd, bindA, bindB, std::clamp(b.physColliderRad, 0.0002f, 0.45f * sRig) });
    }

    const float detAct = glm::determinant(glm::mat3(actor.model));
    const glm::mat4 invActorModel = (std::abs(detAct) > 1e-7f) ? glm::inverse(actor.model) : glm::mat4(1.0f);
    // [FIX-118] Derive floorZ from actual lowest foot / skeleton bind min Z (NEVER hardcoded +0.015m at forehead height!)
    float footFloorZ = (bindMinZW < 1e19f) ? bindMinZW : rootWorldPos.z;
    {
        const int lf = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftFoot);
        const int rf = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightFoot);
        const int lt = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftToes);
        const int rt = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightToes);
        float lowestFoot = 1e20f;
        for (int fi : { lf, rf, lt, rt }) {
            if (fi >= 0 && fi < static_cast<int>(nBones)) {
                const float fz = (actor.model * glm::vec4(glm::vec3(skel.bones[static_cast<size_t>(fi)].basePoseLocalMatrix[3]), 1.0f)).z;
                if (std::isfinite(fz)) lowestFoot = std::min(lowestFoot, fz);
            }
        }
        if (lowestFoot < 1e19f) footFloorZ = std::min(footFloorZ, lowestFoot);
    }
    const float floorZ = footFloorZ + 0.008f * sRig;
    float maxDeflDeg = 0.0f;
    float maxResidPenM = 0.0f;

    std::vector<uint8_t> affectedByPhys(nBones, 0);
    for (int bi : topoOrder) {
        int p = skel.bones[static_cast<size_t>(bi)].parentBoneIndex;
        if (IsDynamicPhysicsTag(skel.bones[static_cast<size_t>(bi)].physicsTag) ||
            (p >= 0 && p < static_cast<int>(nBones) && affectedByPhys[static_cast<size_t>(p)])) {
            affectedByPhys[static_cast<size_t>(bi)] = 1;
        }
    }

    // [FIX-113] Precompute frame-level smooth attachment velocities & Bind-Pose-Aware Collider Clearance!
    // Eliminates the 60 Hz sawtooth velocity hammer across 120 Hz substeps and prevents frame-1 hair ejection!
    std::vector<glm::vec3> framePrevHeadW(nBones, glm::vec3(0.0f));
    std::vector<glm::vec3> frameCurrHeadW(nBones, glm::vec3(0.0f));
    std::vector<float>     frameParentSpeed(nBones, 0.0f);
    const float velDenomDt = std::max(clampedDt, kFixedDt);
    for (int bi : topoOrder) {
        const auto& b = skel.bones[static_cast<size_t>(bi)];
        const glm::vec3 curHW = glm::vec3(actor.model * glm::vec4(glm::vec3(b.basePoseLocalMatrix[3]), 1.0f));
        frameCurrHeadW[static_cast<size_t>(bi)] = curHW;
        if (b.physInitialized && IsFiniteVec3(b.prevHeadWorld)) {
            framePrevHeadW[static_cast<size_t>(bi)] = b.prevHeadWorld;
            const float spd = glm::length(curHW - b.prevHeadWorld) / velDenomDt;
            frameParentSpeed[static_cast<size_t>(bi)] = std::isfinite(spd) ? std::min(spd, 12.0f) : 0.0f;
        } else {
            framePrevHeadW[static_cast<size_t>(bi)] = curHW;
            frameParentSpeed[static_cast<size_t>(bi)] = 0.0f;
        }
    }

    // [FIX-114] Rig-Independent Anatomical Basis (bindUpM, bindRightM, bindFwdM),
    // Per-Soft-Bone Inertial Attachment Acceleration & Footstep Vertical Landing Recoil Detector!
    const glm::vec3 bindUpM(0.0f, 0.0f, 1.0f);
    glm::vec3 bindRightM(1.0f, 0.0f, 0.0f);
    {
        int lRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftUpperArm);
        int rRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightUpperArm);
        if (lRef < 0 || rRef < 0) {
            lRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::LeftUpperLeg);
            rRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::RightUpperLeg);
        }
        if (lRef >= 0 && rRef >= 0 && lRef < static_cast<int>(nBones) && rRef < static_cast<int>(nBones)) {
            glm::vec3 lr = glm::vec3(skel.bones[static_cast<size_t>(rRef)].bindWorldMatrix[3])
                         - glm::vec3(skel.bones[static_cast<size_t>(lRef)].bindWorldMatrix[3]);
            lr.z = 0.0f;
            if (glm::length(lr) > 1e-4f) bindRightM = glm::normalize(lr);
        }
    }
    glm::vec3 bindFwdM = glm::cross(bindUpM, bindRightM);
    if (glm::length(bindFwdM) < 1e-4f) bindFwdM = glm::vec3(0.0f, 1.0f, 0.0f);
    else bindFwdM = glm::normalize(bindFwdM);
    // Auto-orient +bindFwdM strictly OUTWARD away from ribcage using actual SoftBody (chest/bust) bind positions!
    {
        int torsoRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::Chest);
        if (torsoRef < 0) torsoRef = skel.humanoidAvatar.getBone(HumanoidBoneSlot::Spine);
        float fwdDotSum = 0.0f;
        int   chestSamples = 0;
        for (size_t bi = 0; bi < nBones; ++bi) {
            if (skel.bones[bi].physicsTag != BonePhysicsTag::SoftBody) continue;
            int refIdx = (torsoRef >= 0 && torsoRef < static_cast<int>(nBones)) ? torsoRef : skel.bones[bi].parentBoneIndex;
            if (refIdx < 0 || refIdx >= static_cast<int>(nBones)) continue;
            glm::vec3 d = glm::vec3(skel.bones[bi].bindWorldMatrix[3]) - glm::vec3(skel.bones[static_cast<size_t>(refIdx)].bindWorldMatrix[3]);
            d.z = 0.0f;
            if (glm::length(d) > 0.005f) {
                fwdDotSum += glm::dot(d, bindFwdM);
                ++chestSamples;
            }
        }
        if (chestSamples > 0 && fwdDotSum < 0.0f) {
            bindFwdM = -bindFwdM;
            bindRightM = glm::normalize(glm::cross(bindFwdM, bindUpM));
        }
    }

    // Detect pelvis/root vertical landing deceleration shock (footstep impact -> natural downward muscle recoil!)
    float footstepShockAccelZ = 0.0f;
    {
        const int hipsIdx = skel.humanoidAvatar.getBone(HumanoidBoneSlot::Hips);
        float currPelvisVelZ = rootVel.z;
        if (hipsIdx >= 0 && hipsIdx < static_cast<int>(nBones)) {
            currPelvisVelZ += (frameCurrHeadW[static_cast<size_t>(hipsIdx)].z - framePrevHeadW[static_cast<size_t>(hipsIdx)].z) / velDenomDt;
        }
        if (skel.hasPrevPelvisVelZ && std::isfinite(currPelvisVelZ)) {
            if (skel.prevPelvisVelZ < -0.25f && currPelvisVelZ > skel.prevPelvisVelZ + 0.12f) {
                footstepShockAccelZ = std::clamp((currPelvisVelZ - skel.prevPelvisVelZ) / velDenomDt, 0.0f, 36.0f);
            }
        }
        skel.prevPelvisVelZ    = std::isfinite(currPelvisVelZ) ? currPelvisVelZ : 0.0f;
        skel.hasPrevPelvisVelZ = true;
    }

    std::vector<glm::vec3> softCurrVelW(nBones, glm::vec3(0.0f));
    std::vector<glm::vec3> softParentAccelW(nBones, glm::vec3(0.0f));
    std::vector<uint8_t>   softActive(nBones, 0);
    for (int bi : topoOrder) {
        auto& b = skel.bones[static_cast<size_t>(bi)];
        if (!IsSoftTissueTag(b.physicsTag)) continue;
        glm::vec3 attachVelW = rootVel + (frameCurrHeadW[static_cast<size_t>(bi)] - framePrevHeadW[static_cast<size_t>(bi)]) / velDenomDt;
        const float vLen = glm::length(attachVelW);
        if (!std::isfinite(vLen)) attachVelW = glm::vec3(0.0f);
        else if (vLen > 12.0f) attachVelW *= (12.0f / vLen);
        softCurrVelW[static_cast<size_t>(bi)] = attachVelW;

        if (!b.physInitialized || !IsFiniteVec3(b.softOffsetLocal) || !IsFiniteVec3(b.softVelLocal)) {
            b.softOffsetLocal = glm::vec3(0.0f);
            b.softVelLocal    = glm::vec3(0.0f);
            b.prevHeadWorld   = frameCurrHeadW[static_cast<size_t>(bi)];
            b.prevParentVelW  = attachVelW;
            b.physInitialized = true;
            softParentAccelW[static_cast<size_t>(bi)] = glm::vec3(0.0f);
        } else {
            glm::vec3 rawA = (attachVelW - b.prevParentVelW) / velDenomDt;
            const float aLen = glm::length(rawA);
            if (!std::isfinite(aLen)) rawA = glm::vec3(0.0f);
            else if (aLen > 38.0f) rawA *= (38.0f / aLen);
            // Quiet deadzone for completely stationary idle (<0.12 m/s^2 & <0.06 m/s -> 0 micro-jitter!)
            if (aLen < 0.12f && glm::length(attachVelW) < 0.06f && footstepShockAccelZ < 0.10f) {
                rawA = glm::vec3(0.0f);
            }
            softParentAccelW[static_cast<size_t>(bi)] = rawA;
        }
    }
    SoftTissueStats softStats{};
    softStats.lastFootstepShock = footstepShockAccelZ;

    // Per-substep scratch arrays for coupled lateral sheet projection
    std::vector<glm::vec3> stepHeadW(nBones, glm::vec3(0.0f));
    std::vector<glm::vec3> stepRestTipW(nBones, glm::vec3(0.0f));
    std::vector<glm::vec3> stepRestDirW(nBones, glm::vec3(0.0f, 0.0f, -1.0f));
    std::vector<float>     stepBoneLenW(nBones, 0.0f);
    std::vector<glm::mat4> stepRestMat(nBones, glm::mat4(1.0f));
    std::vector<uint8_t>   stepDynActive(nBones, 0);

    // Helper: detect if collider belongs to the dynamic bone's own rigid attachment limb/ancestor
    // (walks up through dynamic chain & helper/twist bones like ElbowPart1_L / Wrist_R to its rigid parent
    // and checks that rigid bone + its immediate rigid parent so sleeves/cuffs/collars NEVER explode off their own limb!)
    std::vector<int> dynRigidHost(nBones, -1);
    for (int bi : topoOrder) {
        if (!IsDynamicPhysicsTag(skel.bones[static_cast<size_t>(bi)].physicsTag)) continue;
        int cur = skel.bones[static_cast<size_t>(bi)].parentBoneIndex;
        int guard = 0;
        while (cur >= 0 && cur < static_cast<int>(nBones) && guard++ < 32) {
            const auto& cb = skel.bones[static_cast<size_t>(cur)];
            if (!IsDynamicPhysicsTag(cb.physicsTag)) {
                dynRigidHost[static_cast<size_t>(bi)] = cur;
                break;
            }
            cur = cb.parentBoneIndex;
        }
    }
    auto isOwnAttachmentCollider = [&](int dynBi, int colBi) -> bool {
        int host = dynRigidHost[static_cast<size_t>(dynBi)];
        // Check rigid host AND up to 2 rigid ancestors (e.g. SleeveDR_01 -> Wrist_R -> Elbow_R; SleeveFL_01 -> ElbowPart1_L -> Elbow_L; skirtBL_01 -> Chest_M -> Spine1_M)
        for (int hops = 0; hops < 3 && host >= 0 && host < static_cast<int>(nBones); ++hops) {
            if (host == colBi) return true;
            host = skel.bones[static_cast<size_t>(host)].parentBoneIndex;
        }
        return false;
    };

    // Helper: Bind-Pose-Aware effective minimum distance for a (dynamicBone, bodyCollider) pair!
    // [FIX-118] Scale-aware clearance thresholds (* sRig) so 0.01x micro-rigs never explode from hardcoded 10mm floor!
    auto effectiveMinDist = [&](int dynBi, const BodyCollider& col, float bTipRad) -> float {
        const float rawMin = col.radius + bTipRad;
        const glm::vec3 bindH = glm::vec3(skel.bones[static_cast<size_t>(dynBi)].bindWorldMatrix[3]);
        const glm::vec3 bindT = bindTipPosM[static_cast<size_t>(dynBi)];
        float bs = 0.0f, bt = 0.0f;
        glm::vec3 bc1(0.0f), bc2(0.0f);
        const float bindDist = std::sqrt(std::max(0.0f,
            ClosestPointsSegmentSegment(bindH, bindT, col.bindA, col.bindB, bs, bt, bc1, bc2)));
        if (bindDist < rawMin) {
            return std::max(0.001f * sRig, bindDist - 0.002f * sRig);
        }
        return rawMin;
    };

    auto smoothstep01 = [](float e0, float e1, float x) -> float {
        const float t = std::clamp((x - e0) / std::max(1e-6f, e1 - e0), 0.0f, 1.0f);
        return t * t * (3.0f - 2.0f * t);
    };

    // [FIX-118] Scale-aware tip collider radius helper (scales default 2.5cm preset down proportionally on 0.01x rigs!)
    auto scaledTipRadius = [&](const SkeletonBoneRuntime& b) -> float {
        const float baseR = std::clamp(b.physColliderRad, 0.004f, 0.12f);
        return std::clamp(baseR * std::min(1.0f, sRig), 0.0001f, 0.12f * sRig);
    };

    // [FIX-118] Collision-Aware Post-Collision Hard Angular Safety Guard:
    // Clamps any floor bounce, wind over-swing, or lateral-link pull to hardMaxDeg, while NEVER pulling
    // a strand back inside a solid body capsule (binary-searches minimal body-clearing angle up to 96 deg,
    // eliminating 160..179 deg monster flips while preserving < 1 mm zero-clipping!)
    auto measureBodyCapsulePen = [&](int boneId, const glm::vec3& hW, const glm::vec3& candTip, float bTipRad) -> float {
        float w = 0.0f;
        for (const auto& col : colliders) {
            if (col.boneIdx == boneId || isOwnAttachmentCollider(boneId, col.boneIdx)) continue;
            const float minD = effectiveMinDist(boneId, col, bTipRad);
            float hs = 0.0f, ht = 0.0f; glm::vec3 hc1(0.0f), hc2(0.0f);
            const float hd = std::sqrt(std::max(0.0f, ClosestPointsSegmentSegment(hW, hW, col.a, col.b, hs, ht, hc1, hc2)));
            if (hd < minD + 0.012f * sRig) continue;
            float sP = 0.0f, tP = 0.0f; glm::vec3 c1(0.0f), c2(0.0f);
            const float d2 = ClosestPointsSegmentSegment(glm::mix(hW, candTip, 0.45f), candTip, col.a, col.b, sP, tP, c1, c2);
            if (d2 < minD * minD) w = std::max(w, minD - std::sqrt(std::max(0.0f, d2)));
        }
        return w;
    };

    auto clampPostCollisionAngle = [&](glm::vec3& tipW, const glm::vec3& hW, float lenW, const glm::vec3& rDirW,
                                       int boneId, float bTipRad, float hardMaxDeg) {
        const glm::vec3 span = tipW - hW;
        const float sLen = glm::length(span);
        if (!std::isfinite(sLen) || sLen < 1e-6f) {
            tipW = hW + rDirW * lenW;
            return;
        }
        const glm::vec3 origDir = span / sLen;
        const float origAng = std::acos(std::clamp(glm::dot(rDirW, origDir), -1.0f, 1.0f));
        const float maxRad  = glm::radians(std::clamp(hardMaxDeg, 8.0f, 85.0f));
        if (origAng <= maxRad) {
            tipW = hW + origDir * lenW;
            return;
        }
        glm::vec3 ax = glm::cross(rDirW, origDir);
        const float axL = glm::length(ax);
        if (axL > 1e-5f) {
            ax /= axL;
        } else {
            const glm::vec3 ortho = (std::abs(rDirW.z) < 0.85f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
            ax = glm::normalize(glm::cross(rDirW, ortho));
        }
        const glm::vec3 clampedTip = hW + glm::normalize(glm::angleAxis(maxRad, ax) * rDirW) * lenW;
        // If clampedTip is clear of solid body capsules, accept the tight cap immediately!
        if (measureBodyCapsulePen(boneId, hW, clampedTip, bTipRad) <= 0.0005f * sRig) {
            tipW = clampedTip;
            return;
        }
        // Otherwise, find the minimal angle in [maxRad, min(origAng, 96 deg)] that stays clear of the body capsule!
        const float ceilRad = std::min(origAng, glm::radians(96.0f));
        float lo = maxRad, hi = ceilRad;
        for (int it = 0; it < 5; ++it) {
            const float mid = 0.5f * (lo + hi);
            const glm::vec3 midTip = hW + glm::normalize(glm::angleAxis(mid, ax) * rDirW) * lenW;
            if (measureBodyCapsulePen(boneId, hW, midTip, bTipRad) <= 0.0005f * sRig) hi = mid;
            else lo = mid;
        }
        tipW = hW + glm::normalize(glm::angleAxis(hi, ax) * rDirW) * lenW;
    };

    // Shared Smooth Zero-Energy VRM/KawaiiPhysics Capsule Sliding:
    // - Ignores the bone's own rigid attachment limb (sleeves/cuffs/collars never explode off their own arm/chest!)
    // - Uses C1-smooth scale-aware head-clearance ramp (ZERO binary popping cliff during gentle Idle breathing!)
    // - Strictly proportional to actual penetration (ZERO 174-deg flip, ZERO Fibonacci teleport!)
    auto resolveCapsulesSmooth = [&](glm::vec3& tipW, const glm::vec3& hW, float lenW, const glm::vec3& rDirW,
                                     int boneId, float bTipRad, float bMuSlide, const glm::vec3& prevTip, bool applyFriction) {
        const float rampLo = -0.001f * sRig;
        const float rampHi =  0.009f * sRig;
        const float epsPad =  0.0004f * sRig;
        for (int iter = 0; iter < 18; ++iter) {
            glm::vec3 totalPush(0.0f);
            glm::vec3 firstDir(0.0f);
            float sumPenMag = 0.0f;
            int hitCount = 0;
            for (const auto& col : colliders) {
                if (col.boneIdx == boneId || isOwnAttachmentCollider(boneId, col.boneIdx)) continue;
                const float minDist = effectiveMinDist(boneId, col, bTipRad);
                // C1-smooth scale-aware ramp when head approaches collider surface (zero binary popping!)
                float hs = 0.0f, ht = 0.0f;
                glm::vec3 hc1(0.0f), hc2(0.0f);
                const float headDist = std::sqrt(std::max(0.0f,
                    ClosestPointsSegmentSegment(hW, hW, col.a, col.b, hs, ht, hc1, hc2)));
                const float colWeight = smoothstep01(rampLo, rampHi, headDist - minDist);
                if (colWeight <= 0.001f) continue;

                const glm::vec3 segStart = glm::mix(hW, tipW, 0.45f);
                float sParam = 0.0f, tParam = 0.0f;
                glm::vec3 cBone(0.0f), cCap(0.0f);
                const float dist2 = ClosestPointsSegmentSegment(segStart, tipW, col.a, col.b, sParam, tParam, cBone, cCap);
                if (dist2 < minDist * minDist) {
                    const float dist = std::sqrt(std::max(0.0f, dist2));
                    const glm::vec3 pushDir = (dist > 1e-6f) ? ((cBone - cCap) / dist) : rDirW;
                    const float effS = 0.45f + 0.55f * sParam;
                    const float pushMag = std::min(((minDist - dist) + epsPad) / effS, lenW * 0.90f) * colWeight;
                    if (hitCount == 0) firstDir = pushDir;
                    totalPush += pushDir * pushMag;
                    sumPenMag += pushMag;
                    ++hitCount;
                }
            }
            if (hitCount > 0) {
                if (hitCount >= 2 && glm::length(totalPush) < 0.40f * sumPenMag) {
                    glm::vec3 perp = rDirW - firstDir * glm::dot(rDirW, firstDir);
                    if (glm::length(perp) < 1e-3f) {
                        perp = glm::cross(firstDir, glm::vec3(0.0f, 0.0f, 1.0f));
                        if (glm::length(perp) < 1e-3f) perp = glm::vec3(0.0f, -1.0f, 0.0f);
                    }
                    totalPush += glm::normalize(perp) * std::min(0.018f * sRig, sumPenMag * 0.65f);
                }
                tipW += totalPush;
                if (applyFriction && iter == 0 && glm::length(totalPush) > 1e-6f) {
                    const glm::vec3 nAvg = glm::normalize(totalPush);
                    const glm::vec3 relMove = tipW - prevTip;
                    const glm::vec3 tangMove = relMove - nAvg * glm::dot(relMove, nAvg);
                    tipW -= tangMove * bMuSlide;
                }
                const glm::vec3 sp = tipW - hW;
                const float sl = glm::length(sp);
                tipW = (std::isfinite(sl) && sl > 1e-6f) ? (hW + (sp / sl) * lenW) : (hW + rDirW * lenW);
            }
            bool floorHit = false;
            if (tipW.z < floorZ + bTipRad) {
                tipW.z = floorZ + bTipRad;
                const glm::vec3 sp = tipW - hW;
                const float sl = glm::length(sp);
                if (std::isfinite(sl) && sl > 1e-6f) tipW = hW + (sp / sl) * lenW;
                floorHit = true;
            }
            if (hitCount == 0 && !floorHit) break;
        }

        // Local micro-slide polish (within +-28 deg of current tipW — NEVER 90/174-deg teleport!)
        // Resolves rare 2-capsule pinch creases during extreme Fast Run / Hip Hop poses to < 0.5 mm!
        auto measureLocalPen = [&](const glm::vec3& candTip) -> float {
            float w = 0.0f;
            for (const auto& col : colliders) {
                if (col.boneIdx == boneId || isOwnAttachmentCollider(boneId, col.boneIdx)) continue;
                const float minD = effectiveMinDist(boneId, col, bTipRad);
                float hs = 0.0f, ht = 0.0f; glm::vec3 hc1(0.0f), hc2(0.0f);
                const float hd = std::sqrt(std::max(0.0f, ClosestPointsSegmentSegment(hW, hW, col.a, col.b, hs, ht, hc1, hc2)));
                if (hd < minD + 0.012f * sRig) continue;
                float sP = 0.0f, tP = 0.0f; glm::vec3 c1(0.0f), c2(0.0f);
                const float d2 = ClosestPointsSegmentSegment(glm::mix(hW, candTip, 0.45f), candTip, col.a, col.b, sP, tP, c1, c2);
                if (d2 < minD * minD) w = std::max(w, minD - std::sqrt(std::max(0.0f, d2)));
            }
            return w;
        };
        float bestPen = measureLocalPen(tipW);
        if (bestPen > 0.0008f * sRig) {
            const glm::vec3 baseDir = (glm::length(tipW - hW) > 1e-6f) ? glm::normalize(tipW - hW) : rDirW;
            const glm::vec3 refUp = (std::abs(baseDir.z) < 0.85f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
            const glm::vec3 t1 = glm::normalize(glm::cross(baseDir, refUp));
            const glm::vec3 t2 = glm::cross(baseDir, t1);
            glm::vec3 bestTip = tipW;
            const float ringDegs[2] = { 14.0f, 28.0f };
            for (float rd : ringDegs) {
                const float sR = std::sin(glm::radians(rd));
                const float cR = std::cos(glm::radians(rd));
                for (int k = 0; k < 12; ++k) {
                    const float ang = static_cast<float>(k) * (2.0f * kPi / 12.0f);
                    const glm::vec3 dir = glm::normalize(baseDir * cR + (t1 * std::cos(ang) + t2 * std::sin(ang)) * sR);
                    const glm::vec3 candTip = hW + dir * lenW;
                    if (candTip.z < floorZ + bTipRad) continue;
                    const float p = measureLocalPen(candTip);
                    if (p < bestPen - 1e-4f * sRig) {
                        bestPen = p;
                        bestTip = candTip;
                    }
                }
                if (bestPen <= 0.0005f * sRig) break;
            }
            tipW = bestTip;
        }
    };

    const float rootSpd = glm::length(rootVel);

    // 5. Execute Fixed-Timestep 120 Hz Substeps:
    //    [FIX-113] Critically-Damped Verlet Harmonic Oscillator (gamma = 2*zeta*sqrt(k)) +
    //    Smooth Substep Head Interpolation (zero sawtooth!) + Parent-Velocity Excitation Gate +
    //    Soft Hyperbolic Tanh Angle Limits + Bind-Pose-Aware Zero-Energy Collision Sliding!
    for (int step = 0; step < subSteps; ++step) {
        const float stepTime  = simTime + static_cast<float>(step) * kFixedDt;
        const float stepAlpha = static_cast<float>(step + 1) / static_cast<float>(subSteps);
        std::fill(stepDynActive.begin(), stepDynActive.end(), 0);

        // 5A. Fluid Critically-Damped Prediction + Smooth Zero-Energy Collision in topological order
        for (int bi : topoOrder) {
            auto& bone = skel.bones[static_cast<size_t>(bi)];
            const int p = bone.parentBoneIndex;
            const glm::mat4 restMat = (p >= 0 && p < static_cast<int>(nBones))
                ? (solvedModelLocal[static_cast<size_t>(p)] * baseLocalRel[static_cast<size_t>(bi)])
                : baseLocalRel[static_cast<size_t>(bi)];

            if (!IsDynamicPhysicsTag(bone.physicsTag)) {
                solvedModelLocal[static_cast<size_t>(bi)] = restMat;
                continue;
            }

            // [FIX-114] Dedicated Anisotropic 3-Axis Local Spring-Damper + Smooth Asymmetric Ellipsoidal Clamp
            // for Bust/Chest (SoftBody) & Thighs/Hips (SoftThigh) + Footstep Vertical Landing Recoil!
            if (IsSoftTissueTag(bone.physicsTag)) {
                softActive[static_cast<size_t>(bi)] = 1;
                const bool isChest = (bone.physicsTag == BonePhysicsTag::SoftBody);
                const bool isSoftEnabled = isChest ? skel.enableChestSoftTissue : skel.enableThighSoftTissue;
                const glm::vec3 headM = glm::vec3(restMat[3]);
                if (!isSoftEnabled) {
                    bone.softOffsetLocal *= 0.85f;
                    bone.softVelLocal    *= 0.70f;
                    solvedModelLocal[static_cast<size_t>(bi)] = restMat;
                    continue;
                }

                // Build orthonormal character-aligned anatomical basis (eX=lateral, eY=outward, eZ=up) in World Space
                glm::mat3 hostRotW(1.0f);
                {
                    glm::mat4 hostMatW = actor.model;
                    if (p >= 0 && p < static_cast<int>(nBones)) {
                        hostMatW = actor.model * solvedModelLocal[static_cast<size_t>(p)];
                    }
                    glm::vec3 c0(hostMatW[0]), c1(hostMatW[1]), c2(hostMatW[2]);
                    float l0 = glm::length(c0), l1 = glm::length(c1), l2 = glm::length(c2);
                    if (l0 > 1e-5f && l1 > 1e-5f && l2 > 1e-5f) {
                        hostRotW = glm::mat3(c0 / l0, c1 / l1, c2 / l2);
                    }
                }
                glm::vec3 eZ = hostRotW * bindUpM;
                eZ = (glm::length(eZ) > 1e-4f) ? glm::normalize(eZ) : glm::vec3(0.0f, 0.0f, 1.0f);
                glm::vec3 outModel = bindFwdM;
                if (!isChest && p >= 0 && p < static_cast<int>(nBones)) {
                    glm::vec3 offM = glm::vec3(bone.bindWorldMatrix[3]) - glm::vec3(skel.bones[static_cast<size_t>(p)].bindWorldMatrix[3]);
                    offM.z = 0.0f;
                    if (glm::length(offM) > 0.01f) outModel = glm::normalize(offM);
                }
                glm::vec3 eY = hostRotW * outModel;
                eY -= eZ * glm::dot(eY, eZ);
                if (glm::length(eY) < 1e-4f) {
                    glm::vec3 fb = hostRotW * bindFwdM;
                    fb -= eZ * glm::dot(fb, eZ);
                    eY = (glm::length(fb) > 1e-4f) ? glm::normalize(fb) : glm::vec3(0.0f, 1.0f, 0.0f);
                } else {
                    eY = glm::normalize(eY);
                }
                glm::vec3 eX = glm::normalize(glm::cross(eY, eZ));
                eY = glm::normalize(glm::cross(eZ, eX));

                // Project frame-smooth inertial acceleration into anatomical basis + footstep landing shock
                const glm::vec3 aW = softParentAccelW[static_cast<size_t>(bi)];
                glm::vec3 aLoc(glm::dot(aW, eX), glm::dot(aW, eY), glm::dot(aW, eZ));
                if (!isChest && footstepShockAccelZ > 0.10f) {
                    // Reinforce vertical landing deceleration cleanly without double-counting
                    aLoc.z = std::max(aLoc.z, footstepShockAccelZ * 0.90f);
                } else if (isChest && footstepShockAccelZ > 0.10f) {
                    aLoc.z = std::max(aLoc.z, footstepShockAccelZ * 0.55f);
                }
                aLoc *= softAccScale;

                // Anisotropic 3-axis stiffness, critical damping & ellipsoidal envelope (Müller 2005 / UE5 AnimDynamics)
                // [FIX-118 / FIX-119] Scale soft-tissue travel proportionally by sRig * softIntScale (Relaxed default!)
                const float depthScale = (chainDepth[static_cast<size_t>(bi)] > 0) ? 0.45f : 1.0f;
                const float softScale  = std::clamp(skel.softTissueSoftness, 0.25f, 2.0f);
                const float dampScale  = std::clamp(skel.softTissueDamping,  0.40f, 2.0f);
                const float maxTravelZ = std::clamp(skel.softTissueMaxTravelMm, 4.0f, 28.0f) * 0.001f * sRig * depthScale * softIntScale;

                float rX, rYout, rYin, rZ;
                float kX, kY, kZ, zX, zY, zZ;
                if (isChest) {
                    rZ    = maxTravelZ;                                         // Default 16 mm * sRig vertical
                    rX    = 0.625f * maxTravelZ;                                // Default 10 mm * sRig lateral
                    rYout = 0.750f * maxTravelZ;                                // Default 12 mm * sRig outward forward
                    rYin  = std::min(0.0030f * sRig, 0.1875f * maxTravelZ);     // Hard <= 3 mm * sRig inward
                    kZ    = 90.0f  / softScale;
                    kX    = 130.0f / softScale;
                    kY    = (bone.softOffsetLocal.y < 0.0f) ? (450.0f / softScale) : (115.0f / softScale);
                    zZ    = std::clamp(0.65f * dampScale, 0.35f, 1.45f);
                    zX    = std::clamp(0.74f * dampScale, 0.40f, 1.45f);
                    zY    = (bone.softOffsetLocal.y < 0.0f) ? 1.18f : std::clamp(0.72f * dampScale, 0.40f, 1.45f);
                } else {
                    const float thighZ = 0.625f * maxTravelZ;                   // Default 10 mm * sRig firmer muscle recoil
                    rZ    = thighZ;
                    rX    = 0.720f * thighZ;
                    rYout = 0.800f * thighZ;
                    rYin  = std::min(0.0025f * sRig, 0.250f * thighZ);          // Hard <= 2.5 mm * sRig inward toward femur
                    kZ    = 155.0f / softScale;
                    kX    = 185.0f / softScale;
                    kY    = (bone.softOffsetLocal.y < 0.0f) ? (520.0f / softScale) : (175.0f / softScale);
                    zZ    = std::clamp(0.80f * dampScale, 0.45f, 1.50f);
                    zX    = std::clamp(0.84f * dampScale, 0.45f, 1.50f);
                    zY    = (bone.softOffsetLocal.y < 0.0f) ? 1.20f : std::clamp(0.82f * dampScale, 0.45f, 1.50f);
                }

                // Exact exponentially-damped semi-implicit integration per axis (unconditionally stable at 120 Hz!)
                auto stepSoftAxis = [&](float& d, float& v, float k, float zeta, float aP) {
                    const float gamma   = 2.0f * zeta * std::sqrt(std::max(1.0f, k));
                    const float expDamp = std::exp(-gamma * kFixedDt);
                    v = (v + (-k * d - aP) * kFixedDt) * expDamp;
                    d += v * kFixedDt;
                };
                glm::vec3 d = bone.softOffsetLocal;
                glm::vec3 v = bone.softVelLocal;
                stepSoftAxis(d.x, v.x, kX, zX, aLoc.x);
                stepSoftAxis(d.y, v.y, kY, zY, aLoc.y);
                stepSoftAxis(d.z, v.z, kZ, zZ, aLoc.z);

                // Smooth Asymmetric Ellipsoidal Clamp: d <- d * tanh(e)/e (strictly inside [rX, rYin/rYout, rZ]!)
                const float rY = (d.y < 0.0f) ? rYin : rYout;
                const glm::vec3 normE(d.x / std::max(1e-5f, rX),
                                      d.y / std::max(1e-5f, rY),
                                      d.z / std::max(1e-5f, rZ));
                const float eMag = glm::length(normE);
                if (std::isfinite(eMag) && eMag > 1e-5f) {
                    const float s = std::tanh(eMag) / eMag;
                    d *= s;
                    if (eMag > 0.85f) {
                        const glm::vec3 grad = glm::normalize(glm::vec3(normE.x / rX, normE.y / rY, normE.z / rZ));
                        const float vOut = glm::dot(v, grad);
                        if (vOut > 0.0f) v -= grad * (vOut * 0.80f);
                    }
                }
                if (!IsFiniteVec3(d) || !IsFiniteVec3(v)) {
                    d = glm::vec3(0.0f);
                    v = glm::vec3(0.0f);
                }
                bone.softOffsetLocal = d;
                bone.softVelLocal    = v;

                // Apply organic translation + subtle volume-preserving rotational follow-through in model space
                const glm::vec3 dispW = eX * d.x + eY * d.y + eZ * d.z;
                const glm::vec3 dispM = glm::mat3(invActorModel) * dispW;
                const float refLen = std::max(0.065f * sRig, glm::length(localTipVec[static_cast<size_t>(bi)]));
                const float pitchRad = std::clamp(-d.z / refLen * (isChest ? 0.85f : 0.45f), -0.22f, 0.22f);
                const float yawRad   = std::clamp( d.x / refLen * (isChest ? 0.65f : 0.35f), -0.18f, 0.18f);
                glm::vec3 eXM = glm::mat3(invActorModel) * eX;
                glm::vec3 eZM = glm::mat3(invActorModel) * eZ;
                eXM = (glm::length(eXM) > 1e-5f) ? glm::normalize(eXM) : glm::vec3(1.0f, 0.0f, 0.0f);
                eZM = (glm::length(eZM) > 1e-5f) ? glm::normalize(eZM) : glm::vec3(0.0f, 0.0f, 1.0f);
                const glm::quat qSoft = glm::normalize(glm::angleAxis(yawRad, eZM) * glm::angleAxis(pitchRad, eXM));
                const glm::mat4 softM = glm::translate(glm::mat4(1.0f), headM + dispM)
                                      * glm::mat4_cast(qSoft)
                                      * glm::translate(glm::mat4(1.0f), -headM);
                solvedModelLocal[static_cast<size_t>(bi)] = softM * restMat;
                const glm::vec3 solvedTipW = glm::vec3(actor.model * (solvedModelLocal[static_cast<size_t>(bi)] * glm::vec4(localTipVec[static_cast<size_t>(bi)], 1.0f)));
                bone.prevTipWorld = solvedTipW;
                bone.currTipWorld = solvedTipW;
                continue;
            }

            const glm::vec3 headM    = glm::vec3(restMat[3]);
            const glm::vec3 restTipM = glm::vec3(restMat * glm::vec4(localTipVec[static_cast<size_t>(bi)], 1.0f));
            const glm::vec3 endHeadW = glm::vec3(actor.model * glm::vec4(headM, 1.0f));
            const glm::vec3 endTipW  = glm::vec3(actor.model * glm::vec4(restTipM, 1.0f));

            // Smoothly interpolate root-attachment shift across 120 Hz substeps so 60 Hz animation frames
            // NEVER cause a sawtooth velocity spike on substep 0!
            const glm::vec3 frameShiftW = (frameCurrHeadW[static_cast<size_t>(bi)] - framePrevHeadW[static_cast<size_t>(bi)]) * (1.0f - stepAlpha);
            const glm::vec3 headW    = endHeadW - frameShiftW;
            const glm::vec3 restTipW = endTipW  - frameShiftW;

            const glm::vec3 restSpanW = restTipW - headW;
            const float boneLenW = glm::length(restSpanW);
            if (!std::isfinite(boneLenW) || boneLenW < 1e-5f * sRig) {
                solvedModelLocal[static_cast<size_t>(bi)] = restMat;
                continue;
            }
            const glm::vec3 restDirW = restSpanW / boneLenW;

            stepHeadW[static_cast<size_t>(bi)]    = headW;
            stepRestTipW[static_cast<size_t>(bi)] = restTipW;
            stepRestDirW[static_cast<size_t>(bi)] = restDirW;
            stepBoneLenW[static_cast<size_t>(bi)] = boneLenW;
            stepRestMat[static_cast<size_t>(bi)]  = restMat;
            stepDynActive[static_cast<size_t>(bi)] = 1;

            if (!bone.physInitialized || !IsFiniteVec3(bone.currTipWorld) || !IsFiniteVec3(bone.prevTipWorld) ||
                glm::length(bone.currTipWorld - headW) > boneLenW * 5.0f) {
                bone.currTipWorld    = restTipW;
                bone.prevTipWorld    = restTipW;
                bone.prevHeadWorld   = endHeadW;
                bone.physInitialized = true;
            }

            // Sample real 3D Wind velocity (if active)
            glm::vec3 windV(0.0f);
            if (windSystem && windSystem->GetConfig().enabled) {
                windV = windSystem->sampleWindVelocity(bone.currTipWorld, stepTime);
            }
            const float wSpd = std::isfinite(glm::length(windV)) ? glm::length(windV) : 0.0f;

            // [FIX-113 / FIX-118] Smooth Scale-Normalized Parent-Velocity Excitation Gate:
            //   - Idle / calm motion (<0.12 m/s eq) -> excite ~ 0.0 (whisper-soft silk breathing, ZERO self-agitation!)
            //   - Walking / Running / Fast spins (>1.4 m/s eq) or brisk wind -> excite -> 1.0 (full fluid follow-through!)
            const float pSpdNorm = (frameParentSpeed[static_cast<size_t>(bi)] + rootSpd) / std::max(0.005f, sRig);
            const float parentMotionSpd = std::max(pSpdNorm, wSpd * 0.55f);
            const float excite = smoothstep01(0.10f, 1.55f, parentMotionSpd);

            // Cosserat Rod Root-to-Tip Stiffness Gradient: roots stay sleek & composed, tips flow fluidly!
            const float depthF = static_cast<float>(chainDepth[static_cast<size_t>(bi)]);
            const float cosseratScale = (bone.physicsTag == BonePhysicsTag::Hair)
                ? std::max(0.42f, 1.38f - 0.22f * depthF)
                : ((bone.physicsTag == BonePhysicsTag::Ribbon)
                    ? std::max(0.36f, 1.08f - 0.16f * depthF)
                    : std::max(0.45f, 1.18f - 0.14f * depthF));

            const float baseK = (bone.physicsTag == BonePhysicsTag::Hair)     ? 135.0f
                              : (bone.physicsTag == BonePhysicsTag::Ribbon)   ? 72.0f
                              : (bone.physicsTag == BonePhysicsTag::SoftBody) ? 210.0f
                              : 95.0f;
            const float stiffCalmBoost = glm::mix(1.85f, 1.00f, excite);
            const float kEff = std::max(8.0f, baseK * std::clamp(bone.physStiffness, 0.04f, 2.5f) * cosseratScale * stiffCalmBoost);

            // [FIX-113] Exact Critically-Damped Harmonic Oscillator: gamma = 2 * zeta * sqrt(kEff)
            // Guarantees fluid silk follow-through with ZERO wild bouncing or ringing!
            const float zetaCalm = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 1.02f : 1.08f;
            const float zetaMove = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 0.72f
                                 : (bone.physicsTag == BonePhysicsTag::Hair ? 0.84f : 0.80f);
            const float zetaBase = glm::mix(zetaCalm, zetaMove, excite);
            // User physDamping slider nudges zeta smoothly around critical damping (+ Fix-119 Relaxed damping boost)
            const float zeta = std::clamp(zetaBase * (0.75f + 0.95f * std::clamp(bone.physDamping, 0.02f, 0.95f)) + dampBoost, 0.55f, 1.55f);
            const float omega0 = std::sqrt(kEff);
            const float dampGamma  = 2.0f * zeta * omega0;
            const float dampFactor = std::exp(-dampGamma * kFixedDt);

            const glm::vec3 tipDisp   = bone.currTipWorld - bone.prevTipWorld;
            // Pure natural Verlet inertia (NO double-counted -8.93*headVel kick!)
            // Gently attenuated when parent is nearly stationary so Idle stays silky & calm
            const float inertiaScale  = glm::mix(0.65f, 1.00f, excite);
            const glm::vec3 verletVel = tipDisp * (dampFactor * inertiaScale);

            glm::vec3 tipVel = tipDisp / kFixedDt;
            const float tvLen = glm::length(tipVel);
            if (!std::isfinite(tvLen) || tvLen > 10.0f) {
                tipVel = (tvLen > 1e-4f && std::isfinite(tvLen)) ? (tipVel * (10.0f / tvLen)) : glm::vec3(0.0f);
            }

            // Spring restoring acceleration toward animated rest pose
            const glm::vec3 fStiff = (restTipW - bone.currTipWorld) * kEff;

            // Gentle residual gravity sag scaled by sRig so pendulum angular frequency sqrt(g/L) is scale-invariant!
            const glm::vec3 rawGrav(0.0f, 0.0f, -9.81f * sRig * std::clamp(bone.physGravityWeight, 0.0f, 2.5f));
            const float vertAlign = std::clamp(-restDirW.z, 0.0f, 1.0f); // 1 when already hanging straight down
            const float gravScale = glm::mix(0.28f, 0.06f, vertAlign * vertAlign) * excite;
            const glm::vec3 fGrav = (rawGrav - restDirW * glm::dot(rawGrav, restDirW)) * gravScale;

            // Smooth Aerodynamic Drag & Lift (only active when wind blows or tip moves swiftly through air)
            glm::vec3 fAero(0.0f);
            const float dragParam = std::clamp(bone.physWindDrag, 0.0f, 3.5f);
            const glm::vec3 vRel = windV - tipVel * (0.35f * excite);
            const float vRelSpd = glm::length(vRel);
            if (wSpd > 0.05f && vRelSpd > 0.02f && std::isfinite(vRelSpd) && dragParam > 0.001f) {
                const glm::vec3 curSpan = bone.currTipWorld - headW;
                const glm::vec3 tang = (glm::length(curSpan) > 1e-4f) ? glm::normalize(curSpan) : restDirW;
                const glm::vec3 vRelDir = vRel / vRelSpd;

                glm::vec3 surfN(0.0f);
                const int latNb = primaryLateralNeighbor[static_cast<size_t>(bi)];
                if (latNb >= 0 && skel.bones[static_cast<size_t>(latNb)].physInitialized) {
                    const glm::vec3 latVec = skel.bones[static_cast<size_t>(latNb)].currTipWorld - bone.currTipWorld;
                    const glm::vec3 cr = glm::cross(tang, latVec);
                    if (glm::length(cr) > 1e-4f) surfN = glm::normalize(cr);
                }
                if (glm::length(surfN) < 0.5f) {
                    glm::vec3 perp = vRelDir - tang * glm::dot(vRelDir, tang);
                    surfN = (glm::length(perp) > 1e-4f) ? glm::normalize(perp) : vRelDir;
                }

                const float vn = glm::dot(vRel, surfN);
                const float cdScale = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 1.45f
                                    : (IsSheetClothTag(bone.physicsTag) ? 1.15f : 0.85f);
                const glm::vec3 fDrag = (surfN * (vn * std::abs(vn) * 0.32f) + vRel * 1.10f) * (cdScale * dragParam);
                const glm::vec3 liftAxis = glm::cross(vRelDir, glm::cross(surfN, vRelDir));
                const float liftGain = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 0.22f
                                     : (IsSheetClothTag(bone.physicsTag) ? 0.14f : 0.05f);
                const glm::vec3 fLift = liftAxis * (vRelSpd * wSpd * liftGain * dragParam * 0.18f);
                const float phase = stepTime * (5.8f + wSpd * 0.35f) - depthF * 1.15f + static_cast<float>(bi) * 0.77f;
                const glm::vec3 wDir = windV / std::max(wSpd, 1e-4f);
                const glm::vec3 side = glm::cross(wDir, glm::vec3(0.0f, 0.0f, 1.0f));
                const glm::vec3 sideN = (glm::length(side) > 1e-3f) ? glm::normalize(side) : glm::vec3(1.0f, 0.0f, 0.0f);
                const glm::vec3 fWave = (sideN * std::sin(phase) + glm::vec3(0.0f, 0.0f, 0.40f * std::cos(phase * 0.8f)))
                                      * (wSpd * (0.16f + 0.04f * depthF) * dragParam);
                fAero = (fDrag + fLift + fWave) * sRig;
            }

            // Subtle, smooth parent-velocity trailing drag ONLY when parent moves briskly (no 10x kick!)
            const glm::vec3 frameHeadDirVel = (frameCurrHeadW[static_cast<size_t>(bi)] - framePrevHeadW[static_cast<size_t>(bi)]) / velDenomDt;
            const glm::vec3 effParentVel = rootVel + frameHeadDirVel;
            const float trailGain = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 1.15f
                                  : (bone.physicsTag == BonePhysicsTag::Hair ? 0.75f : 0.90f);
            const glm::vec3 fTrail = -effParentVel * (trailGain * excite * std::clamp(dragParam, 0.2f, 2.2f));

            const glm::vec3 totalAccel = fStiff + (fGrav + fAero + fTrail) * forceScale;
            glm::vec3 nextTipW = bone.currTipWorld + verletVel + totalAccel * (kFixedDt * kFixedDt);

            auto projectExactLength = [&](glm::vec3& tip) {
                const glm::vec3 span = tip - headW;
                const float len = glm::length(span);
                if (std::isfinite(len) && len > 1e-6f) {
                    tip = headW + (span / len) * boneLenW;
                } else {
                    tip = restTipW;
                }
            };
            projectExactLength(nextTipW);

            // [FIX-113] 1. Free-motion angular slew-rate guard (<= 3.8 deg/substep) + Soft Hyperbolic Limit (tanh)
            //    Applied BEFORE smooth capsule collision so solid body barriers are NEVER undone!
            {
                const glm::vec3 prevDir = glm::normalize(bone.currTipWorld - headW);
                const glm::vec3 nextDir = glm::normalize(nextTipW - headW);
                if (IsFiniteVec3(prevDir) && IsFiniteVec3(nextDir)) {
                    const float stepAng = std::acos(std::clamp(glm::dot(prevDir, nextDir), -1.0f, 1.0f));
                    const float maxStepRad = glm::radians(3.8f);
                    if (stepAng > maxStepRad) {
                        const glm::vec3 ax = glm::cross(prevDir, nextDir);
                        const float axL = glm::length(ax);
                        if (axL > 1e-5f) {
                            nextTipW = headW + glm::normalize(glm::angleAxis(maxStepRad, ax / axL) * prevDir) * boneLenW;
                        }
                    }
                }
            }
            const float windBonus = std::min(16.0f, wSpd * 1.8f);
            const float depthBonus = std::min(12.0f, depthF * 3.0f);
            const float rawMaxCone = (bone.physicsTag == BonePhysicsTag::Ribbon)   ? (26.0f + depthBonus + windBonus)
                                   : (bone.physicsTag == BonePhysicsTag::SoftBody) ? 18.0f
                                   : (bone.physicsTag == BonePhysicsTag::Cloth || bone.physicsTag == BonePhysicsTag::Skirt)
                                     ? (22.0f + depthBonus + windBonus)
                                     : (18.0f + depthBonus + windBonus * 0.75f); // Hair
            const float maxConeDeg = rawMaxCone * coneScale;
            {
                glm::vec3 curDirW = glm::normalize(nextTipW - headW);
                const float cosAng = std::clamp(glm::dot(restDirW, curDirW), -1.0f, 1.0f);
                const float angRad = std::acos(cosAng);
                const float maxRad = glm::radians(maxConeDeg);
                if (angRad > 1e-5f) {
                    const float softRad = maxRad * std::tanh(angRad / std::max(maxRad, 1e-4f));
                    if (softRad < angRad - 1e-5f) {
                        const glm::vec3 axis = glm::cross(restDirW, curDirW);
                        const float aLen = glm::length(axis);
                        if (aLen > 1e-5f) {
                            curDirW = glm::normalize(glm::angleAxis(softRad, axis / aLen) * restDirW);
                            nextTipW = headW + curDirW * boneLenW;
                        }
                    }
                }
            }

            // [FIX-113 / FIX-118] 2. Bind-Pose-Aware Smooth Zero-Energy Capsule Sliding + Post-Collision Hard Angular Cap!
            const float tipRad  = scaledTipRadius(bone);
            const float muSlide = (bone.physicsTag == BonePhysicsTag::Ribbon) ? 0.16f
                                : (bone.physicsTag == BonePhysicsTag::Hair ? 0.24f : 0.30f);
            const glm::vec3 preColTipW = nextTipW;
            resolveCapsulesSmooth(nextTipW, headW, boneLenW, restDirW, bi, tipRad, muSlide, bone.currTipWorld, true);

            // [FIX-118 / FIX-119] Post-Collision Hard Angular Safety Guard + Collision-Safe Pose-Fidelity SLERP:
            // Keeps animation dominant & relaxed on free-flying strands while strictly preserving < 1 mm zero-clipping!
            const float motionAct = std::max(excite, smoothstep01(0.5f, 6.0f, wSpd));
            const float hardPostCapDeg = glm::mix(idleCapDeg, actCapDeg, motionAct);
            clampPostCollisionAngle(nextTipW, headW, boneLenW, restDirW, bi, tipRad, hardPostCapDeg);

            if (poseBlendW < 0.999f && glm::length(nextTipW - preColTipW) < 0.0004f * sRig) {
                const glm::vec3 curDir = glm::normalize(nextTipW - headW);
                const glm::quat qFull  = SafeFromToQuat(restDirW, curDir);
                const glm::quat qBlend = glm::normalize(glm::slerp(glm::quat(1.0f, 0.0f, 0.0f, 0.0f), qFull, poseBlendW));
                const glm::vec3 blendTipW = headW + glm::normalize(qBlend * restDirW) * boneLenW;
                if (blendTipW.z >= floorZ + tipRad && measureBodyCapsulePen(bi, headW, blendTipW, tipRad) <= 0.0004f * sRig) {
                    nextTipW = blendTipW;
                }
            }

            const glm::vec3 colDelta = nextTipW - preColTipW;

            if (!IsFiniteVec3(nextTipW)) {
                nextTipW = restTipW;
            }

            // Absorb 82% of positional collision correction into prevTipWorld so colliding with a body
            // capsule NEVER injects pinball kinetic energy into Verlet!
            bone.prevTipWorld = bone.currTipWorld + colDelta * 0.82f;
            bone.currTipWorld = nextTipW;

            // Update solvedModelLocal immediately so children inherit parent swing during this substep!
            const glm::vec3 solvedTipM = glm::vec3(invActorModel * glm::vec4(nextTipW, 1.0f));
            const glm::vec3 dRestM = restTipM - headM;
            const glm::vec3 dSolvM = solvedTipM - headM;
            if (glm::length(dRestM) > 1e-6f && glm::length(dSolvM) > 1e-6f) {
                const glm::quat qSwing = SafeFromToQuat(glm::normalize(dRestM), glm::normalize(dSolvM));
                const glm::mat4 swingM = glm::translate(glm::mat4(1.0f), headM)
                                       * glm::mat4_cast(qSwing)
                                       * glm::translate(glm::mat4(1.0f), -headM);
                solvedModelLocal[static_cast<size_t>(bi)] = swingM * restMat;
            } else {
                solvedModelLocal[static_cast<size_t>(bi)] = restMat;
            }
        }

        // 5B. [FIX-112 / FIX-113 / FIX-118] Coupled Lateral Fabric Sheet XPBD Pass (Cloth / Skirt / Ribbon neighbor coherence!)
        if (!lateralLinks.empty()) {
            for (const auto& lk : lateralLinks) {
                if (!stepDynActive[static_cast<size_t>(lk.a)] || !stepDynActive[static_cast<size_t>(lk.b)]) continue;
                auto& ba = skel.bones[static_cast<size_t>(lk.a)];
                auto& bb = skel.bones[static_cast<size_t>(lk.b)];
                const glm::vec3 diff = ba.currTipWorld - bb.currTipWorld;
                const float dist = glm::length(diff);
                if (dist < 1e-6f) continue;
                const float err = dist - lk.restDist;
                const glm::vec3 corr = (diff / dist) * (err * 0.5f * lk.stiffness);
                ba.currTipWorld -= corr;
                bb.currTipWorld += corr;

                for (int idx : { lk.a, lk.b }) {
                    auto& b = skel.bones[static_cast<size_t>(idx)];
                    const glm::vec3 hW = stepHeadW[static_cast<size_t>(idx)];
                    const float lenW = stepBoneLenW[static_cast<size_t>(idx)];
                    const glm::vec3 sp = b.currTipWorld - hW;
                    if (glm::length(sp) > 1e-6f) b.currTipWorld = hW + glm::normalize(sp) * lenW;
                    const float tRad = scaledTipRadius(b);
                    const glm::vec3 preS = b.currTipWorld;
                    resolveCapsulesSmooth(b.currTipWorld, hW, lenW, stepRestDirW[static_cast<size_t>(idx)],
                                          idx, tRad, 0.22f, b.prevTipWorld, false);
                    const float idxExcite = smoothstep01(0.10f * sRig, 1.55f * sRig, frameParentSpeed[static_cast<size_t>(idx)] + rootSpd);
                    const float idxWind = (windSystem && windSystem->GetConfig().enabled)
                        ? smoothstep01(0.5f, 6.0f, glm::length(windSystem->sampleWindVelocity(b.currTipWorld, stepTime)))
                        : 0.0f;
                    clampPostCollisionAngle(b.currTipWorld, hW, lenW, stepRestDirW[static_cast<size_t>(idx)],
                                            idx, tRad, glm::mix(idleCapDeg, actCapDeg, std::max(idxExcite, idxWind)));
                    b.prevTipWorld += (b.currTipWorld - preS) * 0.78f;

                    const glm::vec3 hM = glm::vec3(stepRestMat[static_cast<size_t>(idx)][3]);
                    const glm::vec3 rTM = glm::vec3(invActorModel * glm::vec4(stepRestTipW[static_cast<size_t>(idx)], 1.0f));
                    const glm::vec3 sTM = glm::vec3(invActorModel * glm::vec4(b.currTipWorld, 1.0f));
                    if (glm::length(rTM - hM) > 1e-6f && glm::length(sTM - hM) > 1e-6f) {
                        const glm::quat q = SafeFromToQuat(glm::normalize(rTM - hM), glm::normalize(sTM - hM));
                        solvedModelLocal[static_cast<size_t>(idx)] =
                            glm::translate(glm::mat4(1.0f), hM) * glm::mat4_cast(q) * glm::translate(glm::mat4(1.0f), -hM) *
                            stepRestMat[static_cast<size_t>(idx)];
                    }
                }
            }
        }
    }

    // Commit frame-level previous head positions cleanly (once per frame — zero substep sawtooth!)
    for (int bi : topoOrder) {
        auto& b = skel.bones[static_cast<size_t>(bi)];
        if (stepDynActive[static_cast<size_t>(bi)]) {
            b.prevHeadWorld = frameCurrHeadW[static_cast<size_t>(bi)];
        } else if (softActive[static_cast<size_t>(bi)]) {
            b.prevHeadWorld  = frameCurrHeadW[static_cast<size_t>(bi)];
            b.prevParentVelW = softCurrVelW[static_cast<size_t>(bi)];
            const float dispMm = glm::length(b.softOffsetLocal) * 1000.0f;
            if (b.physicsTag == BonePhysicsTag::SoftBody) {
                ++softStats.chestBonesSolved;
                softStats.maxChestDispMm   = std::max(softStats.maxChestDispMm, dispMm);
                softStats.minChestInwardMm = std::min(softStats.minChestInwardMm, b.softOffsetLocal.y * 1000.0f);
            } else if (b.physicsTag == BonePhysicsTag::SoftThigh) {
                ++softStats.thighBonesSolved;
                softStats.maxThighDispMm = std::max(softStats.maxThighDispMm, dispMm);
            }
        }
    }

    // Measure final deflection & residual body penetration (using identical bind-pose-aware clearance!)
    for (int bi : topoOrder) {
        if (!stepDynActive[static_cast<size_t>(bi)]) continue;
        const auto& b = skel.bones[static_cast<size_t>(bi)];
        const glm::vec3 hW = stepHeadW[static_cast<size_t>(bi)];
        const glm::vec3 curDir = glm::normalize(b.currTipWorld - hW);
        const float degNow = glm::degrees(std::acos(std::clamp(glm::dot(stepRestDirW[static_cast<size_t>(bi)], curDir), -1.0f, 1.0f)));
        if (degNow > maxDeflDeg) maxDeflDeg = degNow;

        if (outMaxPenetrationM) {
            const float tipRad = scaledTipRadius(b);
            for (const auto& col : colliders) {
                if (col.boneIdx == bi || isOwnAttachmentCollider(bi, col.boneIdx)) continue;
                const float minD = effectiveMinDist(bi, col, tipRad);
                float hs = 0.0f, ht = 0.0f;
                glm::vec3 hc1(0.0f), hc2(0.0f);
                const float headDist = std::sqrt(std::max(0.0f,
                    ClosestPointsSegmentSegment(hW, hW, col.a, col.b, hs, ht, hc1, hc2)));
                if (headDist < minD + 0.012f * sRig) continue; // Only assert full clearance where C1 ramp == 1.0
                float sP = 0.0f, tP = 0.0f;
                glm::vec3 c1(0.0f), c2(0.0f);
                const float d2 = ClosestPointsSegmentSegment(glm::mix(hW, b.currTipWorld, 0.45f), b.currTipWorld, col.a, col.b, sP, tP, c1, c2);
                if (d2 < minD * minD) {
                    const float pen = minD - std::sqrt(std::max(0.0f, d2));
                    if (pen > maxResidPenM) maxResidPenM = pen;
                }
            }
        }
    }

    // 6. Commit final solved transforms, live worldPos/worldDir, and GPU skinning palette!
    const size_t nSkin = std::min<size_t>(nBones, MAX_SKIN_BONES_PER_ACTOR);
    if (skel.skinMatrices.size() != nSkin) {
        skel.skinMatrices.assign(nSkin, glm::mat4(1.0f));
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        auto& b = skel.bones[bi];
        if (affectedByPhys[bi]) {
            b.currentLocalMatrix = solvedModelLocal[bi];
            b.worldPos           = glm::vec3(actor.model * glm::vec4(glm::vec3(b.currentLocalMatrix[3]), 1.0f));
        } else {
            b.currentLocalMatrix = b.basePoseLocalMatrix;
        }
        if (bi < nSkin) {
            skel.skinMatrices[bi] = b.currentLocalMatrix * b.inverseBindMatrix;
        }
    }
    for (size_t bi = 0; bi < nBones; ++bi) {
        if (!affectedByPhys[bi]) continue;
        auto& b = skel.bones[bi];
        if (b.parentBoneIndex >= 0 && b.parentBoneIndex < static_cast<int>(nBones)) {
            glm::vec3 d = b.worldPos - skel.bones[static_cast<size_t>(b.parentBoneIndex)].worldPos;
            float dl = glm::length(d);
            b.worldDir = (dl > 1e-4f) ? (d / dl) : glm::vec3(0.0f, 0.0f, 1.0f);
        }
    }

    if (outMaxDeflectDeg)   *outMaxDeflectDeg   = maxDeflDeg;
    if (outMaxPenetrationM) *outMaxPenetrationM = maxResidPenM;
    if (outSoftStats)       *outSoftStats       = softStats;
    return dynamicCount;
}

} // namespace Cogent::Animation
