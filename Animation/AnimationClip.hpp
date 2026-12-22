#pragma once

#include <string>
#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"

namespace Cogent::Animation {

enum class KeyInterpMode : int {
    Step        = 0,
    Linear      = 1,
    EaseInOut   = 2,
    CubicBezier = 3
};

enum class AnimPropertyType : int {
    Position       = 0,
    Rotation       = 1, // Euler degrees (X, Y, Z)
    Scale          = 2,
    Color          = 3, // RGBA
    Emissive       = 4, // x = emissive strength
    LightIntensity = 5, // x = light intensity
    CameraPosition = 6, // World camera XYZ
    CameraFOV      = 7  // x = camera FOV degrees
};

inline const char* AnimPropertyLabel(AnimPropertyType p) {
    switch (p) {
        case AnimPropertyType::Position:       return "Position";
        case AnimPropertyType::Rotation:       return "Rotation";
        case AnimPropertyType::Scale:          return "Scale";
        case AnimPropertyType::Color:          return "Color";
        case AnimPropertyType::Emissive:       return "Emissive";
        case AnimPropertyType::LightIntensity: return "Light Intensity";
        case AnimPropertyType::CameraPosition: return "Camera Position";
        case AnimPropertyType::CameraFOV:      return "Camera FOV";
        default:                               return "Property";
    }
}

inline const char* AnimPropertyTag(AnimPropertyType p) {
    switch (p) {
        case AnimPropertyType::Position:       return "POS";
        case AnimPropertyType::Rotation:       return "ROT";
        case AnimPropertyType::Scale:          return "SCL";
        case AnimPropertyType::Color:          return "COL";
        case AnimPropertyType::Emissive:       return "EMI";
        case AnimPropertyType::LightIntensity: return "LGT";
        case AnimPropertyType::CameraPosition: return "CAM";
        case AnimPropertyType::CameraFOV:      return "FOV";
        default:                               return "VAL";
    }
}

inline int AnimPropertyChannelCount(AnimPropertyType p) {
    switch (p) {
        case AnimPropertyType::Position:
        case AnimPropertyType::Rotation:
        case AnimPropertyType::Scale:
        case AnimPropertyType::Color:
        case AnimPropertyType::CameraPosition: return 3;
        default:                               return 1;
    }
}

inline const char* KeyInterpLabel(KeyInterpMode m) {
    switch (m) {
        case KeyInterpMode::Step:        return "Step";
        case KeyInterpMode::Linear:      return "Linear";
        case KeyInterpMode::EaseInOut:   return "EaseInOut";
        case KeyInterpMode::CubicBezier: return "CubicBezier";
        default:                         return "Linear";
    }
}

struct AnimationKeyframe {
    float         time       = 0.0f;
    glm::vec4     value      = glm::vec4(0.0f);
    KeyInterpMode interp     = KeyInterpMode::EaseInOut;
    float         inTangent  = 0.0f;
    float         outTangent = 0.0f;
};

struct AnimationTrack {
    uint64_t                       actorUuid = 0; // 0 = Camera / Global
    std::string                    actorName;
    AnimPropertyType               property  = AnimPropertyType::Position;
    bool                           muted     = false;
    std::vector<AnimationKeyframe> keyframes;

    void sortKeyframes();
    void setOrInsertKeyframe(float time, const glm::vec4& value, KeyInterpMode mode = KeyInterpMode::EaseInOut, float inTan = 0.0f, float outTan = 0.0f);
    bool removeKeyframeAt(float time, float tolerance = 0.03f);
    glm::vec4 evaluate(float t) const;
};

// [FIX-42] Baked Skeletal Bone Animation Track (ufbx_bake_anim / cgltf sampler -> Z-up COGENT space)
struct BoneVec3Key {
    float     time  = 0.0f;
    glm::vec3 value = glm::vec3(0.0f);
};

struct BoneQuatKey {
    float     time  = 0.0f;
    glm::quat value = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
};

struct BoneKeyTrack {
    std::string              boneName;
    glm::vec3                bindLocalPos         = glm::vec3(0.0f);
    glm::quat                bindLocalRot         = glm::quat(1.0f, 0.0f, 0.0f, 0.0f);
    glm::vec3                bindLocalScale       = glm::vec3(1.0f);
    glm::quat                bindWorldRot         = glm::quat(1.0f, 0.0f, 0.0f, 0.0f); // For cross-rig space-normalized retargeting
    glm::vec3                bindWorldPos         = glm::vec3(0.0f);                   // Source bind-pose world position (Z-up m) for auto T-Pose & facing alignment
    glm::vec3                bindParentWorldScale = glm::vec3(1.0f);                   // [FIX-47] Preserves ancestor Armature scale (e.g. 0.01 cm->m)
    bool                     hasBindPose          = false;
    std::vector<BoneVec3Key> posKeys;
    std::vector<BoneQuatKey> rotKeys;
    std::vector<BoneVec3Key> scaleKeys;

    glm::vec3 evaluatePos(float t, const glm::vec3& fallback) const;
    glm::quat evaluateRot(float t, const glm::quat& fallback) const;
    glm::vec3 evaluateScale(float t, const glm::vec3& fallback) const;
};

struct AnimationClip {
    std::string                 name          = "MainSequence";
    float                       duration      = 5.0f;
    float                       fps           = 30.0f;
    bool                        loop          = true;
    bool                        playOnStart   = false;
    // [FIX-16] Unity-style Clip Crop / Trim Range & Per-Clip Playback Speed
    float                       trimStart     = 0.0f;
    float                       trimEnd       = -1.0f; // < 0 means full clip duration
    float                       playbackSpeed = 1.0f;  // 0.1x .. 3.0x
    std::string                 sourceFilePath;        // [FIX-40] Original imported .fbx/.gltf/.glb/.canim file path
    float                       sourceSkeletonHeight = 1.75f; // [FIX-42] Estimated stature (m) for cross-rig hip scaling
    std::vector<AnimationTrack> tracks;
    std::vector<BoneKeyTrack>   boneTracks;            // [FIX-42] Baked per-bone TRS animation tracks

    bool  hasBoneTracks() const { return !boneTracks.empty(); }
    float getEffectiveStart() const;
    float getEffectiveEnd() const;
    float getEffectiveDuration() const;
    bool  hasCustomTrim() const;
    AnimationClip extractSubClip(const std::string& newName, float startSec, float endSec) const;

    AnimationTrack* findTrack(uint64_t uuid, const std::string& name, AnimPropertyType prop);
    AnimationTrack& getOrCreateTrack(uint64_t uuid, const std::string& name, AnimPropertyType prop);

    // [FIX-111] Blender-Style Action Keyframing for Skeletal Poses (Auto-IK / FK -> BoneKeyTrack!)
    int                insertBonePoseKeyframe(const GameObject& actor, float timeSec, const std::vector<int>& boneIndices = {});
    bool               removeBoneKeyframeAt(float timeSec, float tolerance = 0.04f);
    std::vector<float> collectBoneKeyframeTimes() const;
    size_t             countTotalBoneKeyframes() const;

    bool saveToFile(const std::string& filepath) const;
    bool loadFromFile(const std::string& filepath);
};

// Manages multiple clips, timeline scrub/playback, keyframe recording, and smooth cross-fade state blending.
class AnimationController {
public:
    AnimationController();

    AnimationClip&       getActiveClip();
    const AnimationClip& getActiveClip() const;
    int                  getActiveClipIndex() const { return activeClipIndex; }
    void                 setActiveClipIndex(int idx);
    std::vector<AnimationClip>&       getClips() { return clips; }
    const std::vector<AnimationClip>& getClips() const { return clips; }

    // State Machine cross-fade playback (callable from UI, Blueprints & Luau!)
    bool playClipByName(const std::string& clipName, float crossFadeSec = 0.25f);
    void stopPlayback();
    void setTime(float t);

    // [FIX-40] Import downloaded animation clip (.fbx / .gltf / .glb / .canim) directly into library
    int importClipFromFile(const std::string& filepath, std::string* outClipName = nullptr);

    // [FIX-103] Batch Multi-File & Folder Animation Importer (with duplicate source-path deduplication & smart filename stem naming!)
    struct BatchImportResult {
        int totalAttempted = 0;
        int importedCount  = 0;
        int skippedCount   = 0;
        int failedCount    = 0;
        int firstAddedIdx  = -1;
        int lastAddedIdx   = -1;
        std::vector<int>         importedIndices;
        std::vector<std::string> importedNames;
    };
    BatchImportResult importClipsFromFiles(const std::vector<std::string>& filepaths, bool skipDuplicateSourcePaths = true);
    BatchImportResult importClipsFromFolder(const std::string& folderPath, bool recursive = true, bool skipDuplicateSourcePaths = true);

    // Advances playhead (when playing) and applies evaluated tracks to GameObjects + Camera
    void update(float deltaTime, std::vector<GameObject>& objects, Camera& camera);
    void evaluateAtTime(float timeSec, std::vector<GameObject>& objects, Camera& camera);

    // One-click Keyframe Recording (K shortcut / Record button)
    int recordActorTransformAndColor(
        const GameObject& obj,
        float timeSec,
        bool recPos = true,
        bool recRot = true,
        bool recScale = true,
        bool recColor = false,
        KeyInterpMode interp = KeyInterpMode::EaseInOut
    );
    void recordCameraKey(const Camera& cam, float timeSec, KeyInterpMode interp = KeyInterpMode::EaseInOut);

    // Generates an out-of-the-box multi-track showcase animation on the current scene
    void buildDemoShowcaseClip(const std::vector<GameObject>& objects);

    // Public Timeline State
    float currentTime = 0.0f;
    bool  isPlaying   = false;

private:
    std::vector<AnimationClip> clips;
    int   activeClipIndex = 0;

    // Cross-fade blend state
    int   prevClipIndex   = -1;
    float prevClipTime    = 0.0f;
    float blendDuration   = 0.0f;
    float blendElapsed    = 0.0f;

    static void decomposeTRS(const glm::mat4& m, glm::vec3& outPos, glm::vec3& outEulerDeg, glm::vec3& outScale);
    static glm::mat4 composeTRS(const glm::vec3& pos, const glm::vec3& eulerDeg, const glm::vec3& scale);
    static int findActorIndex(const std::vector<GameObject>& objects, uint64_t uuid, const std::string& name);
    void applyClipSample(const AnimationClip& clip, float timeSec, std::vector<GameObject>& objects, Camera& camera, float weight);
};

} // namespace Cogent::Animation
