#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "SkeletonSystem.hpp"
#include "../Core/Logger.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cctype>
#include <fstream>
#include <filesystem>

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
        b.name            = name;
        b.parentBoneIndex = parent;
        b.role            = role;
        b.localRestPos    = restPos * sc;
        b.worldPos        = b.localRestPos;
        b.hasFootContact  = footContact;
        b.hasSpringBone   = springBone;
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
        const bool moving = (skel.animState == SkeletonAnimState::Walk || skel.animState == SkeletonAnimState::Run);
        const float stride = (skel.animState == SkeletonAnimState::Run) ? 0.44f : (moving ? 0.28f : 0.0f);
        const float lift   = (skel.animState == SkeletonAnimState::Run) ? 0.24f : (moving ? 0.15f : 0.0f);
        const float bobZ   = moving ? (std::abs(std::sin(ph)) * 0.055f * sc) : (std::sin(ph * 0.8f) * 0.018f * sc);

        // Extract clean unit rotation matrix of root (Z-up)
        glm::vec3 axisX = glm::normalize(glm::vec3(root.model[0]));
        glm::vec3 axisY = glm::normalize(glm::vec3(root.model[1]));
        glm::vec3 axisZ = glm::normalize(glm::vec3(root.model[2]));
        auto toWorld = [&](const glm::vec3& localP) -> glm::vec3 {
            return rootPos + axisX * localP.x + axisY * localP.y + axisZ * localP.z;
        };

        // 2. Evaluate FK pose for every bone + SpringBone Wind deflection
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

            // SpringBone Wind Coupling (Hair / Cloth / Tail)
            if (bone.hasSpringBone) {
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
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    m_telemetry.lastTickMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

} // namespace Cogent::Animation
