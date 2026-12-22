#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/EngineSettings.hpp"
#include "../Core/Logger.hpp"
#include "../Animation/AnimationClip.hpp"
#include "../Physics/WindSystem.hpp"
#include "../Physics/WaterSystem.hpp"
#include "../Resources/BinaryAssetFormat.hpp"

namespace Cogent::SceneIO {

// [FIX-120] Full Project & Scene Serialization Context (COGENT_SCENE_V2 — Zero Data Loss)
struct SceneProjectContext {
    Cogent::Core::EngineSettings*            settings            = nullptr;
    Cogent::Animation::AnimationController*  animationController = nullptr;
    Cogent::Physics::WindConfig*             windConfig          = nullptr;
    Cogent::Physics::WaterGlobalConfig*      waterConfig         = nullptr;
    // Keyed by GameObject::uuid — sidecar .cmesh paths (relative to scene dir or absolute) for detached/custom actors
    std::unordered_map<uint64_t, std::string> customCMeshByUuid;
    std::unordered_map<uint64_t, std::string> loadedCMeshByUuid;
};

class SceneSerializer {
public:
    static std::string EscapePct(const std::string& raw) {
        std::string out;
        out.reserve(raw.size() + 8);
        for (char c : raw) {
            if (c == '%')       out += "%25";
            else if (c == '\n') out += "%0A";
            else if (c == '\r') out += "%0D";
            else if (c == '\t') out += "%09";
            else                out.push_back(c);
        }
        return out;
    }

    static std::string UnescapePct(const std::string& enc) {
        std::string out;
        out.reserve(enc.size());
        for (size_t i = 0; i < enc.size(); ++i) {
            if (enc[i] == '%' && i + 2 < enc.size()) {
                const char a = enc[i + 1];
                const char b = enc[i + 2];
                if (a == '2' && b == '5') { out.push_back('%');  i += 2; continue; }
                if (a == '0' && (b == 'A' || b == 'a')) { out.push_back('\n'); i += 2; continue; }
                if (a == '0' && (b == 'D' || b == 'd')) { out.push_back('\r'); i += 2; continue; }
                if (a == '0' && b == '9') { out.push_back('\t'); i += 2; continue; }
            }
            out.push_back(enc[i]);
        }
        return out;
    }

    static std::string ReadRestTrimCR(std::istringstream& ss) {
        std::string val;
        std::getline(ss >> std::ws, val);
        while (!val.empty() && val.back() == '\r') val.pop_back();
        return val;
    }

    // [FIX-120] Re-apply saved skeleton physics, soft-tissue, IK, humanoid avatar & per-bone physics overrides
    // after rebuilding native bones from an imported FBX/glTF/CMesh on scene load!
    static void ReapplySkeletonOverrides(GameObject& obj, const SkeletonRootComponent& saved) {
        auto& skel = obj.skeleton;
        if (!saved.enabled) return;

        skel.enabled               = saved.enabled;
        skel.archetype             = saved.archetype;
        skel.animState             = saved.animState;
        if (saved.heightMeters > 0.05f) skel.heightMeters = saved.heightMeters;
        skel.moveSpeed             = saved.moveSpeed;
        skel.autoWalk              = saved.autoWalk;
        skel.patrolMinX            = saved.patrolMinX;
        skel.patrolMaxX            = saved.patrolMaxX;
        skel.showSkeletonInVP      = saved.showSkeletonInVP;
        skel.autoPartitioned       = saved.autoPartitioned;
        skel.enableBonePhysics     = saved.enableBonePhysics;
        skel.previewPhysicsInEdit  = saved.previewPhysicsInEdit;
        skel.useDualQuatSkinning   = saved.useDualQuatSkinning;
        skel.physicsFeelPreset     = saved.physicsFeelPreset;
        skel.physicsIntensity      = std::clamp(saved.physicsIntensity, 0.0f, 1.0f);
        skel.enableChestSoftTissue = saved.enableChestSoftTissue;
        skel.enableThighSoftTissue = saved.enableThighSoftTissue;
        skel.softTissueSoftness    = saved.softTissueSoftness;
        skel.softTissueDamping     = saved.softTissueDamping;
        skel.softTissueMaxTravelMm = saved.softTissueMaxTravelMm;
        skel.ikConfig              = saved.ikConfig;

        // Build name -> live bone index map for resilient bone-name re-matching
        std::unordered_map<std::string, int> nameToLiveIdx;
        nameToLiveIdx.reserve(skel.bones.size() * 2 + 1);
        for (size_t i = 0; i < skel.bones.size(); ++i) {
            if (!skel.bones[i].name.empty()) {
                nameToLiveIdx[skel.bones[i].name] = static_cast<int>(i);
            }
        }

        // Restore Humanoid Avatar mapping & T-Pose calibration
        if (saved.humanoidAvatar.configured) {
            skel.humanoidAvatar.configured           = true;
            skel.humanoidAvatar.tposeEnforced        = saved.humanoidAvatar.tposeEnforced;
            skel.humanoidAvatar.muscleSpineFrontBack = saved.humanoidAvatar.muscleSpineFrontBack;
            skel.humanoidAvatar.muscleHeadNodTurn    = saved.humanoidAvatar.muscleHeadNodTurn;
            skel.humanoidAvatar.muscleArmsDownUp     = saved.humanoidAvatar.muscleArmsDownUp;
            skel.humanoidAvatar.muscleLegsOpenClose  = saved.humanoidAvatar.muscleLegsOpenClose;
            skel.humanoidAvatar.muscleFingersCurl    = saved.humanoidAvatar.muscleFingersCurl;
            for (int s = 0; s < kHumanoidSlotCount; ++s) {
                const int savedIdx = saved.humanoidAvatar.boneIndices[static_cast<size_t>(s)];
                if (savedIdx >= 0 && savedIdx < static_cast<int>(skel.bones.size())) {
                    skel.humanoidAvatar.boneIndices[static_cast<size_t>(s)]          = savedIdx;
                    skel.humanoidAvatar.tposeEulerOffsetsDeg[static_cast<size_t>(s)] = saved.humanoidAvatar.tposeEulerOffsetsDeg[static_cast<size_t>(s)];
                    skel.humanoidAvatar.tposeCorrectionQuat[static_cast<size_t>(s)]  = saved.humanoidAvatar.tposeCorrectionQuat[static_cast<size_t>(s)];
                }
            }
        }

        // Restore per-bone physics tags & tuning overrides keyed by bone name
        if (!saved.bones.empty() && !skel.bones.empty()) {
            for (const auto& sb : saved.bones) {
                auto it = nameToLiveIdx.find(sb.name);
                if (it == nameToLiveIdx.end()) continue;
                auto& dst = skel.bones[static_cast<size_t>(it->second)];
                dst.physicsTag        = sb.physicsTag;
                dst.physStiffness     = sb.physStiffness;
                dst.physDamping       = sb.physDamping;
                dst.physWindDrag      = sb.physWindDrag;
                dst.physGravityWeight = sb.physGravityWeight;
                dst.physColliderRad   = sb.physColliderRad;
                dst.hasSpringBone     = (sb.physicsTag != BonePhysicsTag::None && sb.physicsTag != BonePhysicsTag::Collider);
                dst.physInitialized   = false;
            }
        }
    }

    static bool Save(const std::string& filepath,
                     const std::vector<GameObject>& objects,
                     const Camera& camera,
                     const glm::vec4& bgColor) {
        SceneProjectContext emptyCtx{};
        return SaveProjectScene(filepath, objects, camera, bgColor, emptyCtx);
    }

    // [FIX-120] Atomic Full-Fidelity Project & Scene Save (COGENT_SCENE_V2)
    static bool SaveProjectScene(const std::string& filepath,
                                 const std::vector<GameObject>& objects,
                                 const Camera& camera,
                                 const glm::vec4& bgColor,
                                 const SceneProjectContext& ctx) {
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path targetPath(filepath);
        const fs::path parentDir = targetPath.has_parent_path() ? targetPath.parent_path() : fs::path(".");
        if (!parentDir.empty() && parentDir != ".") {
            fs::create_directories(parentDir, ec);
        }

        const std::string tmpPath = filepath + ".tmp";
        const std::string bakPath = filepath + ".bak";

        std::ofstream out(tmpPath, std::ios::out | std::ios::trunc);
        if (!out.is_open()) {
            LOG_ERROR("SceneSerializer: Failed to open file for writing: " + tmpPath);
            return false;
        }

        out << std::setprecision(7);
        out << "COGENT_SCENE_V2\n";
        out << "CAMERA "
            << camera.position.x << " " << camera.position.y << " " << camera.position.z << " "
            << camera.yaw << " " << camera.pitch << " "
            << camera.fovDegrees << " " << camera.movementSpeed << "\n";
        out << "BGCOLOR " << bgColor.x << " " << bgColor.y << " " << bgColor.z << " " << bgColor.w << "\n";

        // 1. Project Rendering, RT/GI Bounces, Atmosphere, Day/Night, Physics & Shader Style
        if (ctx.settings) {
            const auto& s = *ctx.settings;
            out << "SCENE_RENDER_CFG "
                << s.exposure << " " << s.sunIntensity << " " << s.ambientIntensity << " "
                << (s.enableShadows ? 1 : 0) << " " << s.shadowQuality << " "
                << (s.enableSSAO ? 1 : 0) << " " << (s.enableSSS ? 1 : 0) << " "
                << (s.enableTAA ? 1 : 0) << " " << (s.enableBloom ? 1 : 0) << " "
                << (s.rayTracing ? 1 : 0) << " " << s.rtQuality << " " << s.rtBackendMode << " "
                << (s.rtDenoiser ? 1 : 0) << " " << s.rtReflectionBounces << " "
                << s.giDiffuseBounces << " " << s.pathTraceMaxBounces << " "
                << (s.globalIllum ? 1 : 0) << " "
                << (s.enableVolumetricFog ? 1 : 0) << " " << s.volFogDensity << " "
                << (s.enablePhysicalSky ? 1 : 0) << " "
                << (s.enableFog ? 1 : 0) << " " << s.fogDensity << " " << s.fogStart << " "
                << s.fogColor[0] << " " << s.fogColor[1] << " " << s.fogColor[2] << " "
                << s.skyZenith[0] << " " << s.skyZenith[1] << " " << s.skyZenith[2] << " "
                << s.skyHorizon[0] << " " << s.skyHorizon[1] << " " << s.skyHorizon[2] << " "
                << s.skyGround[0] << " " << s.skyGround[1] << " " << s.skyGround[2] << " "
                << s.viewportShadingMode << " " << s.debugViewMode << " " << s.activeTonemapper << " "
                << (s.enableDayNightCycle ? 1 : 0) << " " << s.timeOfDayHours << " "
                << s.dayNightSpeed << " " << s.sunAzimuthDeg << " "
                << (s.enablePhysicsInPlay ? 1 : 0) << " "
                << s.gravity[0] << " " << s.gravity[1] << " " << s.gravity[2] << " "
                << s.xpbdSubsteps << " " << (s.enableFluidSim ? 1 : 0) << " "
                << (s.enableRadianceGI ? 1 : 0) << " " << (s.enableReSTIRDI ? 1 : 0) << " "
                << (s.enablePathTracing ? 1 : 0) << " " << (s.enableSDFGI ? 1 : 0) << "\n";

            const auto& st = s.shaderStyle;
            out << "SCENE_SHADER_STYLE "
                << st.shaderPreset << " " << st.celBands << " " << st.celThreshold << " " << st.celSmoothness << " "
                << st.shadowTint[0] << " " << st.shadowTint[1] << " " << st.shadowTint[2] << " "
                << st.rimStrength << " " << st.rimPower << " "
                << st.rimColor[0] << " " << st.rimColor[1] << " " << st.rimColor[2] << " "
                << st.hairSpecStrength << " " << st.faceShadowSmooth << " "
                << st.clearCoatStrength << " " << st.sssWrapStrength << " "
                << (st.outlineEnabled ? 1 : 0) << " " << st.outlineWidth << " "
                << st.outlineColor[0] << " " << st.outlineColor[1] << " " << st.outlineColor[2] << " "
                << st.colorSaturation << " " << st.colorContrast << "\n";
            if (!st.styleName.empty()) {
                out << "SCENE_SHADER_NAME " << EscapePct(st.styleName) << "\n";
            }

            // Custom Tags
            for (const auto& ct : s.customTags) {
                if (!ct.empty()) out << "CUSTOM_TAG " << EscapePct(ct) << "\n";
            }

            // All 32 Custom Layers, Colors, Visibility/Lock Masks & 32x32 Physics Collision Matrix
            out << "LAYER_MASKS " << s.viewportCullingMask << " " << s.layerLockMask << " "
                << s.soloLayerIndex << " " << s.preSoloCullingMask << "\n";
            for (int li = 0; li < Cogent::Core::EngineSettings::MAX_LAYERS; ++li) {
                const bool defined = !s.layerNames[static_cast<size_t>(li)].empty();
                const uint32_t col = s.GetLayerColor(static_cast<uint8_t>(li));
                const uint32_t mat = s.layerCollisionMatrix[static_cast<size_t>(li)];
                if (defined || col != Cogent::Core::EngineSettings::DefaultColorForLayer(li) || mat != 0xFFFFFFFFu) {
                    out << "LAYER_DEF " << li << " " << col << " " << mat << " "
                        << EscapePct(s.layerNames[static_cast<size_t>(li)]) << "\n";
                }
            }
        }

        // 2. Global Wind & Water Physics Configuration
        if (ctx.windConfig) {
            const auto& w = *ctx.windConfig;
            out << "WIND_GLOBAL "
                << (w.enabled ? 1 : 0) << " " << w.azimuthDeg << " " << w.pitchDeg << " "
                << w.baseSpeed << " " << w.gustStrength << " " << w.gustFrequency << " "
                << w.turbulence << " " << w.airDensity << " "
                << (w.cameraRayBinarySleep ? 1 : 0) << " " << w.cameraWakeRange << " "
                << (w.showWindVisuals ? 1 : 0) << " " << (w.animateInEditMode ? 1 : 0) << "\n";
        }
        if (ctx.waterConfig) {
            const auto& wa = *ctx.waterConfig;
            out << "WATER_GLOBAL "
                << (wa.enabled ? 1 : 0) << " " << wa.globalWaveScale << " "
                << wa.globalBuoyancyScale << " " << (wa.autoSplashVFX ? 1 : 0) << " "
                << (wa.autoSplashAudio ? 1 : 0) << " " << wa.minSplashSpeed << " "
                << wa.flowAzimuthDeg << " " << wa.flowSpeed << "\n";
        }

        // 3. Full Animation Library (Imported Clips + Authored Keyframe Clips via sidecar .cjson/.canim!)
        if (ctx.animationController && !ctx.animationController->getClips().empty()) {
            const auto& clips = ctx.animationController->getClips();
            const fs::path animDir = parentDir / ".cogent_scene_assets" / "anims";
            const std::string sceneStem = targetPath.stem().string().empty() ? "scene" : targetPath.stem().string();

            out << "ANIM_LIB_META " << ctx.animationController->getActiveClipIndex() << " "
                << ctx.animationController->currentTime << " " << clips.size() << "\n";

            for (size_t ci = 0; ci < clips.size(); ++ci) {
                const auto& c = clips[ci];
                out << "ANIM_CLIP " << ci << " "
                    << c.duration << " " << c.fps << " "
                    << (c.loop ? 1 : 0) << " " << (c.playOnStart ? 1 : 0) << " "
                    << c.trimStart << " " << c.trimEnd << " "
                    << c.playbackSpeed << " " << c.sourceSkeletonHeight << "\n";
                out << "ANIM_CLIP_NAME " << EscapePct(c.name) << "\n";
                if (!c.sourceFilePath.empty()) {
                    out << "ANIM_CLIP_SRC " << c.sourceFilePath << "\n";
                }
                if (!c.tracks.empty()) {
                    fs::create_directories(animDir, ec);
                    const std::string relJson = ".cogent_scene_assets/anims/" + sceneStem + "_clip_" + std::to_string(ci) + ".cjson";
                    const fs::path absJson = parentDir / relJson;
                    if (c.saveToFile(absJson.string())) {
                        out << "ANIM_CLIP_TRACKS " << relJson << "\n";
                    }
                }
                // Persist authored or source-missing skeletal boneTracks as lossless .canim sidecar!
                const bool needBoneSidecar = !c.boneTracks.empty() &&
                    (c.sourceFilePath.empty() || !fs::exists(fs::path(c.sourceFilePath), ec));
                if (needBoneSidecar) {
                    fs::create_directories(animDir, ec);
                    const std::string relCanim = ".cogent_scene_assets/anims/" + sceneStem + "_clip_" + std::to_string(ci) + ".canim";
                    const fs::path absCanim = parentDir / relCanim;
                    if (Cogent::Resources::SaveCAnimBinary(absCanim.string(), c, /*stripConstantTracks=*/false)) {
                        out << "ANIM_CLIP_BONES " << relCanim << "\n";
                    }
                }
            }
        }

        WriteObjects(out, objects, &ctx);

        const bool streamOk = out.good();
        out.close();
        if (!streamOk) {
            LOG_ERROR("SceneSerializer: Stream write error for " + tmpPath);
            fs::remove(tmpPath, ec);
            return false;
        }

        // Atomic swap with automatic .bak backup
        if (fs::exists(targetPath, ec)) {
            fs::copy_file(targetPath, bakPath, fs::copy_options::overwrite_existing, ec);
            ec.clear();
        }
        fs::rename(tmpPath, targetPath, ec);
        if (ec) {
            ec.clear();
            fs::copy_file(tmpPath, targetPath, fs::copy_options::overwrite_existing, ec);
            fs::remove(tmpPath, ec);
            if (ec) {
                LOG_ERROR("SceneSerializer: Failed atomic finalize for " + filepath);
                return false;
            }
        }

        LOG_INFO("SceneSerializer: Saved " + std::to_string(objects.size()) + " objects (COGENT_SCENE_V2) to " + filepath);
        return true;
    }

    // [FIX-62 / FIX-120] Reusable object-list writer shared by .cogent Scenes & .cprefab Prefabs
    static void WriteObjects(std::ostream& out,
                             const std::vector<GameObject>& objects,
                             const SceneProjectContext* ctx = nullptr) {
        out << std::setprecision(7);
        out << "OBJECT_COUNT " << objects.size() << "\n";

        for (const auto& obj : objects) {
            // [PHASE D - v0.5.1] Skip transient generated stitched chunks; source tiles carry SURFACE tags and auto-restitch on load!
            if (obj.surface.isGeneratedChunk) continue;
            // Escape spaces in legacy OBJECT header token for V1 compatibility; exact name saved via OBJECT_NAME!
            std::string safeName = obj.name;
            for (char& c : safeName) {
                if (c == ' ' || c == '\t' || c == '\n' || c == '\r') c = '_';
            }
            if (safeName.empty()) safeName = "Object";

            out << "OBJECT " << obj.id << " " << obj.parentId << " " << obj.meshID << " " << safeName << "\n";
            if (!obj.name.empty()) {
                out << "OBJECT_NAME " << EscapePct(obj.name) << "\n";
            }
            out << "MATRIX";
            const float* m = glm::value_ptr(obj.model);
            for (int i = 0; i < 16; ++i) out << " " << m[i];
            out << "\n";
            out << "LOCAL_MATRIX";
            const float* lm = glm::value_ptr(obj.localModel);
            for (int i = 0; i < 16; ++i) out << " " << lm[i];
            out << "\n";
            out << "COLOR " << obj.color.r << " " << obj.color.g << " " << obj.color.b << " " << obj.color.a << "\n";
            out << "PBR " << obj.metallic << " " << obj.roughness << " " << obj.emissive << "\n";
            out << "LIGHT " << (obj.isLight ? 1 : 0) << " "
                << obj.lightColor.r << " " << obj.lightColor.g << " " << obj.lightColor.b << " "
                << obj.lightIntensity << " " << obj.lightRange << "\n";
            if (obj.isLight) {
                out << "LIGHT_EXT " << obj.lightType << " "
                    << obj.lightInnerAngle << " " << obj.lightOuterAngle << " "
                    << obj.lightAreaWidth << " " << obj.lightAreaHeight << " "
                    << obj.lightTemperatureK << "\n";
            }
            out << "FLAGS " << ((obj.visible || obj.surface.hiddenByStitch) ? 1 : 0) << " " << (obj.castShadows ? 1 : 0) << "\n";
            if (!obj.tag.empty() && obj.tag != "Untagged") {
                out << "ACTOR_TAG " << obj.tag << "\n";
            }
            if (obj.layer != 0) {
                out << "LAYER " << static_cast<int>(obj.layer & 31u) << "\n";
            }
            if (obj.navArea != NavAreaType::Auto) {
                out << "NAVAREA " << static_cast<int>(obj.navArea) << "\n";
            }
            out << "UUID " << obj.uuid << " " << obj.materialID << "\n";
            out << "PHYSICS "
                << ((obj.physics.enabled || obj.surface.hiddenByStitch) ? 1 : 0) << " "
                << static_cast<int>(obj.physics.motionType) << " "
                << static_cast<int>(obj.physics.shapeType) << " "
                << obj.physics.mass << " "
                << obj.physics.friction << " "
                << obj.physics.restitution << " "
                << obj.physics.linearDamping << " "
                << obj.physics.angularDamping << " "
                << obj.physics.gravityFactor << " "
                << (obj.physics.isSensor ? 1 : 0) << " "
                << (obj.physics.lockRotation ? 1 : 0) << "\n";
            if (!obj.meshAssetPath.empty()) {
                out << "MESH_ASSET " << obj.meshAssetPath << "\n";
            }
            if (!obj.albedoTexPath.empty()) {
                out << "ALBEDO_TEX " << obj.albedoTexPath << "\n";
            }
            if (!obj.blueprintPath.empty()) {
                out << "BLUEPRINT " << obj.blueprintPath << "\n";
            }
            if (!obj.scriptPath.empty()) {
                out << "SCRIPT " << obj.scriptPath << "\n";
            }
            if (obj.audio.enabled || !obj.audio.clipPath.empty() || !obj.audio.eventName.empty()) {
                out << "AUDIO "
                    << (obj.audio.enabled ? 1 : 0) << " "
                    << static_cast<int>(obj.audio.bus) << " "
                    << obj.audio.volume << " "
                    << obj.audio.pitch << " "
                    << (obj.audio.loop ? 1 : 0) << " "
                    << (obj.audio.playOnAwake ? 1 : 0) << " "
                    << (obj.audio.spatial3D ? 1 : 0) << " "
                    << obj.audio.minDistance << " "
                    << obj.audio.maxDistance << " "
                    << (obj.audio.clipPath.empty() ? "-" : obj.audio.clipPath) << "\n";
                if (!obj.audio.eventName.empty()) {
                    out << "AUDIO_EVENT " << obj.audio.eventName << "\n";
                }
            }
            if (obj.reflection.enabled || !obj.reflection.visibleInRT) {
                out << "REFLECTION "
                    << (obj.reflection.enabled ? 1 : 0) << " "
                    << static_cast<int>(obj.reflection.mode) << " "
                    << obj.reflection.intensity << " "
                    << obj.reflection.roughnessCutoff << " "
                    << obj.reflection.maxDistance << " "
                    << (obj.reflection.receiveRT ? 1 : 0) << " "
                    << (obj.reflection.visibleInRT ? 1 : 0) << "\n";
            }
            if (obj.surface.tag != SurfaceTagType::None) {
                out << "SURFACE "
                    << static_cast<int>(obj.surface.tag) << " "
                    << obj.surface.groupId << " "
                    << (obj.surface.autoStitch ? 1 : 0) << " "
                    << (obj.surface.autoCollider ? 1 : 0) << " "
                    << obj.surface.stitchTolerance << "\n";
            }
            if (obj.wind.enabled) {
                out << "WIND "
                    << static_cast<int>(obj.wind.materialType) << " "
                    << obj.wind.flexibility << " "
                    << obj.wind.stiffness << " "
                    << obj.wind.dragCoeff << " "
                    << obj.wind.liftCoeff << " "
                    << obj.wind.surfaceArea << " "
                    << (obj.wind.sleepOffCamera ? 1 : 0) << "\n";
            }
            if (obj.waterVolume.enabled) {
                out << "WATER_VOL "
                    << obj.waterVolume.density << " "
                    << obj.waterVolume.waveAmplitude << " "
                    << obj.waterVolume.waveLength << " "
                    << obj.waterVolume.waveSpeed << " "
                    << obj.waterVolume.waterDrag << " "
                    << obj.waterVolume.angularDrag << " "
                    << obj.waterVolume.flowVelocity.x << " "
                    << obj.waterVolume.flowVelocity.y << "\n";
            }
            if (!obj.buoyancy.enabled || std::abs(obj.buoyancy.buoyancyFactor - 1.45f) > 0.01f || !obj.buoyancy.multiPointHull) {
                out << "BUOYANCY "
                    << (obj.buoyancy.enabled ? 1 : 0) << " "
                    << obj.buoyancy.buoyancyFactor << " "
                    << (obj.buoyancy.multiPointHull ? 1 : 0) << "\n";
            }
            if (obj.skeleton.enabled) {
                out << "SKELETON "
                    << static_cast<int>(obj.skeleton.archetype) << " "
                    << static_cast<int>(obj.skeleton.animState) << " "
                    << obj.skeleton.heightMeters << " "
                    << obj.skeleton.moveSpeed << " "
                    << (obj.skeleton.autoWalk ? 1 : 0) << " "
                    << (obj.skeleton.showSkeletonInVP ? 1 : 0) << "\n";
                // [FIX-120] Full Skeleton Physics, Soft-Tissue, IK, Humanoid Avatar & Per-Bone Physics Overrides
                out << "SKELETON_V2 "
                    << obj.skeleton.patrolMinX << " " << obj.skeleton.patrolMaxX << " "
                    << (obj.skeleton.autoPartitioned ? 1 : 0) << " "
                    << (obj.skeleton.enableBonePhysics ? 1 : 0) << " "
                    << (obj.skeleton.previewPhysicsInEdit ? 1 : 0) << " "
                    << (obj.skeleton.useDualQuatSkinning ? 1 : 0) << " "
                    << static_cast<int>(obj.skeleton.physicsFeelPreset) << " "
                    << obj.skeleton.physicsIntensity << " "
                    << (obj.skeleton.enableChestSoftTissue ? 1 : 0) << " "
                    << (obj.skeleton.enableThighSoftTissue ? 1 : 0) << " "
                    << obj.skeleton.softTissueSoftness << " "
                    << obj.skeleton.softTissueDamping << " "
                    << obj.skeleton.softTissueMaxTravelMm << "\n";

                const auto& ik = obj.skeleton.ikConfig;
                if (ik.previewIKInEdit || ik.enableFootIK || ik.enableLookAtIK || ik.enableHandIK || ik.enableFabrik) {
                    out << "SKELETON_IK "
                        << (ik.previewIKInEdit ? 1 : 0) << " "
                        << (ik.enableFootIK ? 1 : 0) << " " << ik.footIKWeight << " "
                        << ik.maxPelvisDrop << " " << ik.footHeightOffset << " "
                        << (ik.enableLookAtIK ? 1 : 0) << " " << ik.lookAtWeight << " "
                        << ik.lookAtTarget.x << " " << ik.lookAtTarget.y << " " << ik.lookAtTarget.z << " "
                        << ik.lookAtMaxYawDeg << " " << ik.lookAtMaxPitchDeg << " " << ik.lookAtChestShare << " "
                        << (ik.enableHandIK ? 1 : 0) << " " << ik.rightHandWeight << " "
                        << ik.rightHandTarget.x << " " << ik.rightHandTarget.y << " " << ik.rightHandTarget.z << " "
                        << ik.rightHandPole.x << " " << ik.rightHandPole.y << " " << ik.rightHandPole.z << " "
                        << (ik.enableFabrik ? 1 : 0) << " " << ik.fabrikRootBone << " " << ik.fabrikTipBone << " "
                        << ik.fabrikWeight << " " << ik.fabrikConeDeg << " "
                        << ik.fabrikTarget.x << " " << ik.fabrikTarget.y << " " << ik.fabrikTarget.z << "\n";
                }

                const auto& av = obj.skeleton.humanoidAvatar;
                if (av.configured) {
                    out << "SKELETON_AVATAR "
                        << (av.configured ? 1 : 0) << " " << (av.tposeEnforced ? 1 : 0) << " "
                        << av.muscleSpineFrontBack << " " << av.muscleHeadNodTurn << " "
                        << av.muscleArmsDownUp << " " << av.muscleLegsOpenClose << " "
                        << av.muscleFingersCurl << "\n";
                    for (int s = 0; s < kHumanoidSlotCount; ++s) {
                        const int bi = av.boneIndices[static_cast<size_t>(s)];
                        if (bi < 0) continue;
                        const auto& eu = av.tposeEulerOffsetsDeg[static_cast<size_t>(s)];
                        const auto& cq = av.tposeCorrectionQuat[static_cast<size_t>(s)];
                        out << "AVATAR_SLOT " << s << " " << bi << " "
                            << eu.x << " " << eu.y << " " << eu.z << " "
                            << cq.w << " " << cq.x << " " << cq.y << " " << cq.z << "\n";
                    }
                }

                for (const auto& bn : obj.skeleton.bones) {
                    const bool hasCustomPhys = (bn.physicsTag != BonePhysicsTag::None) ||
                        std::abs(bn.physStiffness - 0.32f) > 1e-3f ||
                        std::abs(bn.physDamping - 0.28f) > 1e-3f ||
                        std::abs(bn.physWindDrag - 1.00f) > 1e-3f ||
                        std::abs(bn.physGravityWeight - 0.50f) > 1e-3f ||
                        std::abs(bn.physColliderRad - 0.045f) > 1e-3f;
                    if (hasCustomPhys && !bn.name.empty()) {
                        out << "SKELETON_BONE_OV "
                            << static_cast<int>(bn.physicsTag) << " "
                            << bn.physStiffness << " " << bn.physDamping << " "
                            << bn.physWindDrag << " " << bn.physGravityWeight << " "
                            << bn.physColliderRad << " "
                            << EscapePct(bn.name) << "\n";
                    }
                }
            }
            if (obj.footContact.enabled) {
                out << "FOOT_CONTACT "
                    << (obj.footContact.isLeftFoot ? 1 : 0) << " "
                    << obj.footContact.triggerHeight << " "
                    << obj.footContact.cooldownSec << " "
                    << obj.footContact.volume << "\n";
            }
            if (obj.springBone.enabled) {
                out << "SPRING_BONE "
                    << static_cast<int>(obj.springBone.partRole) << " "
                    << obj.springBone.stiffness << " "
                    << obj.springBone.damping << " "
                    << obj.springBone.windInfluence << " "
                    << obj.springBone.maxAngleDeg << "\n";
            }
            if (obj.bodyPartRole != BodyPartRole::None) {
                out << "BODY_PART " << static_cast<int>(obj.bodyPartRole) << "\n";
            }
            if (obj.aiAgent.enabled || obj.aiAgent.isAITarget) {
                out << "AI_AGENT "
                    << (obj.aiAgent.enabled ? 1 : 0) << " "
                    << static_cast<int>(obj.aiAgent.mode) << " "
                    << obj.aiAgent.moveSpeed << " "
                    << obj.aiAgent.agentRadius << " "
                    << obj.aiAgent.visionRange << " "
                    << obj.aiAgent.visionFovDeg << " "
                    << obj.aiAgent.hearingRange << " "
                    << (obj.aiAgent.isAITarget ? 1 : 0) << " "
                    << obj.aiAgent.patrolPointB.x << " "
                    << obj.aiAgent.patrolPointB.y << " "
                    << obj.aiAgent.patrolPointB.z << " "
                    << (obj.aiAgent.useBehaviorTreeML ? 1 : 0) << " "
                    << obj.aiAgent.agentHealth << "\n";
            }
            // [FIX-53] In-Game UI Designer & Runtime UI Widget Serialization
            if (obj.hasUIWidget) {
                const auto& w = obj.uiWidget;
                out << "UI_WIDGET "
                    << static_cast<int>(w.type) << " "
                    << static_cast<int>(w.shapeKind) << " "
                    << w.rect.anchorMin.x << " " << w.rect.anchorMin.y << " "
                    << w.rect.anchorMax.x << " " << w.rect.anchorMax.y << " "
                    << w.rect.pivot.x << " " << w.rect.pivot.y << " "
                    << w.rect.anchoredPos.x << " " << w.rect.anchoredPos.y << " "
                    << w.rect.sizeDelta.x << " " << w.rect.sizeDelta.y << " "
                    << w.fontSize << " " << w.textAlign << " "
                    << w.cornerRadius << " " << w.borderThickness << " "
                    << w.fillAmount << " " << w.zOrder << " "
                    << (w.raycastTarget ? 1 : 0) << " " << (w.interactable ? 1 : 0) << " "
                    << static_cast<int>(w.onClickAction) << " "
                    << w.refResolution.x << " " << w.refResolution.y << "\n";
                out << "UI_COLORS "
                    << w.color.r << " " << w.color.g << " " << w.color.b << " " << w.color.a << " "
                    << w.hoverColor.r << " " << w.hoverColor.g << " " << w.hoverColor.b << " " << w.hoverColor.a << " "
                    << w.pressedColor.r << " " << w.pressedColor.g << " " << w.pressedColor.b << " " << w.pressedColor.a << " "
                    << w.textColor.r << " " << w.textColor.g << " " << w.textColor.b << " " << w.textColor.a << " "
                    << w.borderColor.r << " " << w.borderColor.g << " " << w.borderColor.b << " " << w.borderColor.a << " "
                    << w.fillColor.r << " " << w.fillColor.g << " " << w.fillColor.b << " " << w.fillColor.a << "\n";
                if (!w.text.empty())         out << "UI_TEXT " << w.text << "\n";
                if (!w.onClickParam.empty()) out << "UI_ONCLICK " << w.onClickParam << "\n";
                if (!w.imagePath.empty())    out << "UI_IMAGE " << w.imagePath << "\n";
            }
            // [FIX-55] Post-Process Volume Serialization
            if (obj.postProcessVolume.enabled) {
                const auto& v = obj.postProcessVolume;
                const auto& s = v.settings;
                out << "POST_PROCESS_VOL "
                    << (v.isGlobal ? 1 : 0) << " " << v.priority << " " << v.weight << " " << v.blendDistance << " "
                    << v.boxHalfExtents.x << " " << v.boxHalfExtents.y << " " << v.boxHalfExtents.z << " "
                    << static_cast<int>(s.tonemapper) << " " << s.exposure << " " << s.bloomIntensity << " "
                    << s.bloomThreshold << " " << s.whitePoint << " "
                    << (s.dofEnabled ? 1 : 0) << " " << s.dofFocusDistance << " " << s.dofFocalLengthMm << " " << s.dofAperture << " "
                    << (s.motionBlurEnabled ? 1 : 0) << " " << s.motionBlurStrength << " "
                    << (s.rcasEnabled ? 1 : 0) << " " << s.rcasSharpness << " "
                    << s.temperature << " " << s.tint << " " << s.saturation << " " << s.contrast << " "
                    << s.chromaticAberration << " " << s.vignetteIntensity << " " << s.filmGrainIntensity << "\n";
            }
            // [FIX-56] Advanced PBR & Special FX Material Serialization
            if (obj.advMaterial.isAnyAdvancedActive()) {
                const auto& a = obj.advMaterial;
                out << "ADV_MATERIAL "
                    << a.clearCoat << " " << a.clearCoatRoughness << " "
                    << a.sheenStrength << " " << a.sheenRoughness << " "
                    << a.iridescenceStrength << " " << a.iridescenceThicknessNm << " " << a.iridescenceIOR << " "
                    << (a.pomEnabled ? 1 : 0) << " " << a.pomScale << " "
                    << (a.triplanarEnabled ? 1 : 0) << " " << a.triplanarScale << " "
                    << static_cast<int>(a.specialFxMode) << " "
                    << a.fxParam0 << " " << a.fxParam1 << " " << a.fxParam2 << " "
                    << a.fxColor.r << " " << a.fxColor.g << " " << a.fxColor.b << "\n";
            }
            // [FIX-58] Jolt Physics Joint, Ragdoll & ForceField Serialization
            if (obj.physicsJoint.enabled) {
                const auto& j = obj.physicsJoint;
                out << "PHYS_JOINT " << static_cast<int>(j.type) << " " << j.connectedActorId << " "
                    << j.anchorLocal.x << " " << j.anchorLocal.y << " " << j.anchorLocal.z << " "
                    << j.axis.x << " " << j.axis.y << " " << j.axis.z << " "
                    << (j.enableLimits ? 1 : 0) << " " << j.minAngleDeg << " " << j.maxAngleDeg << " "
                    << (j.enableMotor ? 1 : 0) << " " << j.motorTargetVelocity << " " << j.motorMaxTorque << " "
                    << j.minDistance << " " << j.maxDistance << " " << j.springFrequencyHz << " " << j.springDamping << "\n";
            }
            if (obj.ragdoll.enabled) {
                const auto& r = obj.ragdoll;
                out << "RAGDOLL " << (r.activeInPlay ? 1 : 0) << " " << r.physicalAnimBlend << " "
                    << r.totalMassKg << " " << r.linearDamping << " " << r.angularDamping << " " << r.impactTriggerSpeed << "\n";
            }
            if (obj.forceField.enabled) {
                const auto& ff = obj.forceField;
                out << "FORCE_FIELD " << static_cast<int>(ff.type) << " " << ff.radius << " " << ff.strength << " "
                    << ff.upwardLift << " " << (ff.linearFalloff ? 1 : 0) << " " << (ff.oneShotPulse ? 1 : 0) << " "
                    << ff.direction.x << " " << ff.direction.y << " " << ff.direction.z << "\n";
            }
            // [FIX-59] Cinemachine Virtual Camera & Physical Camera Serialization
            if (obj.virtualCamera.enabled) {
                const auto& vc = obj.virtualCamera;
                out << "VIRTUAL_CAM " << vc.priority << " " << static_cast<int>(vc.blendCurve) << " " << vc.blendDuration << " "
                    << vc.followActorId << " " << vc.lookAtActorId << " "
                    << vc.followOffset.x << " " << vc.followOffset.y << " " << vc.followOffset.z << " "
                    << vc.lookAtOffset.x << " " << vc.lookAtOffset.y << " " << vc.lookAtOffset.z << " "
                    << vc.followSmoothTime << " " << (vc.enableSpringArm ? 1 : 0) << " "
                    << vc.springArmLength << " " << vc.armProbeRadius << " "
                    << (vc.usePhysicalCamera ? 1 : 0) << " " << vc.focalLengthMm << " "
                    << vc.sensorHeightMm << " " << vc.apertureFStop << " " << vc.focusDistance << " "
                    << (vc.autoFocusLookAt ? 1 : 0) << " " << vc.manualFovDeg << "\n";
            }
            // [FIX-61] Deferred Decal & Spline Path Serialization
            if (obj.decal.enabled) {
                const auto& d = obj.decal;
                out << "DECAL " << d.shapeType << " "
                    << d.albedoColor.r << " " << d.albedoColor.g << " " << d.albedoColor.b << " "
                    << d.opacity << " " << d.roughness << " " << d.fadeAngleCos << " " << d.sortOrder << "\n";
            }
            if (obj.spline.enabled) {
                const auto& sp = obj.spline;
                out << "SPLINE " << (sp.closedLoop ? 1 : 0) << " " << sp.samplesPerSegment << " "
                    << sp.profileType << " " << sp.width << " " << sp.thickness << " "
                    << sp.controlPoints.size();
                for (const auto& pt : sp.controlPoints) {
                    out << " " << pt.x << " " << pt.y << " " << pt.z;
                }
                out << "\n";
            }
            // [FIX-62] Prefab Asset Reference
            if (!obj.prefabSourcePath.empty()) {
                out << "PREFAB_SRC " << obj.prefabRootUuid << " " << obj.prefabSourcePath << "\n";
            }
            // [FIX-63] Audio Reverb Zone & Advanced AI (GOAP / Utility / EQS)
            if (obj.reverbZone.enabled) {
                const auto& rz = obj.reverbZone;
                out << "REVERB_ZONE " << rz.boxHalfExtents.x << " " << rz.boxHalfExtents.y << " " << rz.boxHalfExtents.z << " "
                    << rz.wetMix << " " << rz.roomSize << " " << rz.damping << " "
                    << rz.lpfCutoffHz << " " << rz.hpfCutoffHz << " " << rz.priority << "\n";
            }
            if (obj.aiAdvanced.enableGOAP || obj.aiAdvanced.enableUtilityAI || obj.aiAdvanced.enableEQS) {
                const auto& aa = obj.aiAdvanced;
                out << "AI_ADV " << (aa.enableGOAP ? 1 : 0) << " " << (aa.enableUtilityAI ? 1 : 0) << " "
                    << (aa.enableEQS ? 1 : 0) << " " << aa.eqsSearchRadius << " " << aa.eqsPrefDist << " "
                    << (aa.eqsPreferCover ? 1 : 0) << "\n";
            }
            // [FIX-64] 2D Sprite & Flipbook Renderer Serialization
            if (obj.sprite2D.enabled) {
                const auto& s = obj.sprite2D;
                out << "SPRITE_2D " << s.tint.r << " " << s.tint.g << " " << s.tint.b << " " << s.tint.a << " "
                    << s.size.x << " " << s.size.y << " " << s.flipbookCols << " " << s.flipbookRows << " "
                    << s.fps << " " << (s.playing ? 1 : 0) << " " << (s.loop ? 1 : 0) << " "
                    << (s.billboard ? 1 : 0) << " " << s.sortingLayer << " " << s.alphaCutoff << " "
                    << (s.flipX ? 1 : 0) << " " << (s.flipY ? 1 : 0) << "\n";
            }
            if (obj.proceduralTree.enabled) {
                const auto& t = obj.proceduralTree;
                out << "PROC_TREE " << t.algorithm << " " << t.species << " " << t.seed << " "
                    << t.height << " " << t.crownRadius << " " << t.attractorCount << " "
                    << t.lsystemIterations << " " << t.branchAngleDeg << " " << t.pipeExponent << " "
                    << (t.includeLeaves ? 1 : 0) << "\n";
            }
            if (obj.tilemap2D.enabled) {
                const auto& tm = obj.tilemap2D;
                out << "TILEMAP_2D " << tm.gridMode << " " << tm.width << " " << tm.height << " "
                    << tm.tileWidth << " " << tm.tileHeight << " " << tm.sortingLayer << " "
                    << (tm.flatOnGround ? 1 : 0) << " " << (tm.matchSameType ? 1 : 0) << " ";
                const size_t n = static_cast<size_t>((std::max)(0, tm.width) * (std::max)(0, tm.height));
                for (size_t k = 0; k < n; ++k) {
                    const unsigned v = (k < tm.cells.size()) ? static_cast<unsigned>(tm.cells[k]) : 0u;
                    out << v << (k + 1 < n ? " " : "");
                }
                out << "\n";
            }
            if (obj.rigidBody2D.enabled) {
                const auto& rb = obj.rigidBody2D;
                out << "RB_2D " << rb.bodyType << " " << rb.shape << " "
                    << rb.halfExtents.x << " " << rb.halfExtents.y << " "
                    << rb.radius << " " << rb.capsuleHalfHeight << " "
                    << rb.mass << " " << rb.gravityScale << " "
                    << rb.restitution << " " << rb.friction << " "
                    << (rb.isOneWayPlatform ? 1 : 0) << " " << (rb.isTrigger ? 1 : 0) << "\n";
            }
            if (obj.character2D.enabled) {
                const auto& cc = obj.character2D;
                out << "CHAR_2D " << cc.radius << " " << cc.capsuleHalfHeight << " "
                    << cc.moveSpeed << " " << cc.jumpSpeed << " " << cc.gravity << " "
                    << cc.coyoteTimeSec << " " << cc.jumpBufferSec << " "
                    << cc.jumpCutMultiplier << " " << cc.maxSlopeDeg << "\n";
            }
            if (obj.light2D.enabled) {
                const auto& l = obj.light2D;
                out << "LIGHT_2D " << l.lightType << " " << l.color.r << " " << l.color.g << " " << l.color.b << " "
                    << l.intensity << " " << l.radius << " " << l.spotAngleDeg << " " << l.spotConeDeg << " "
                    << l.softness << " " << (l.enableFogOfWar ? 1 : 0) << "\n";
            }
            if (obj.shadowCaster2D.enabled) {
                const auto& sc = obj.shadowCaster2D;
                out << "CASTER_2D " << sc.halfExtents.x << " " << sc.halfExtents.y << "\n";
            }
            if (obj.camera2D.enabled) {
                const auto& c2 = obj.camera2D;
                out << "CAM_2D " << (c2.pixelPerfectSnap ? 1 : 0) << " " << c2.pixelsPerUnit << " "
                    << c2.orthoSize << " " << (c2.confineToRoom ? 1 : 0) << " "
                    << c2.roomMin.x << " " << c2.roomMin.y << " "
                    << c2.roomMax.x << " " << c2.roomMax.y << " "
                    << c2.followSmooth << " " << c2.followTargetId << "\n";
            }
            if (obj.parallax2D.enabled) {
                const auto& pl = obj.parallax2D;
                out << "PARALLAX_2D " << pl.parallaxFactor << "\n";
            }
            if (obj.xpbd.enabled) {
                const auto& x = obj.xpbd;
                out << "XPBD_SIM " << x.mode << " " << x.gridX << " " << x.gridY << " "
                    << x.width << " " << x.height << " " << x.stretchCompliance << " "
                    << x.bendCompliance << " " << x.volumeCompliance << " " << x.damping << " "
                    << x.windInfluence << " " << (x.pinTopCorners ? 1 : 0) << " "
                    << (x.verticalCurtain ? 1 : 0) << "\n";
            }
            if (obj.vehicle.enabled) {
                const auto& v = obj.vehicle;
                out << "VEHICLE_3D " << v.massKg << " " << v.wheelbase << " " << v.trackWidth << " "
                    << v.wheelRadius << " " << v.suspensionRestLen << " " << v.suspensionStiffness << " "
                    << v.suspensionDamping << " " << v.peakTorqueNm << " " << v.maxSteerDeg << " "
                    << v.pacejkaB << " " << v.pacejkaC << " " << v.pacejkaD << " " << v.pacejkaE << " "
                    << (v.absEnabled ? 1 : 0) << " " << (v.allWheelDrive ? 1 : 0) << "\n";
            }
            if (obj.character3D.enabled) {
                const auto& c = obj.character3D;
                out << "CHAR_3D " << c.capsuleRadius << " " << c.capsuleHeight << " "
                    << c.moveSpeed << " " << c.sprintSpeed << " " << c.jumpSpeed << " "
                    << c.gravity << " " << c.stepOffset << " " << c.maxSlopeDeg << " "
                    << (c.enableParkourVault ? 1 : 0) << " " << c.vaultMinHeight << " " << c.vaultMaxHeight << "\n";
            }
            if (obj.gas.enabled) {
                const auto& g = obj.gas;
                out << "GAS_COMP " << g.hp << " " << g.maxHp << " " << g.mp << " " << g.maxMp << " "
                    << g.stamina << " " << g.maxStamina << " " << g.armor << " " << g.attackPower << " "
                    << (g.enableHurtboxes ? 1 : 0) << "\n";
            }
            if (obj.rpg.enabled) {
                const auto& r = obj.rpg;
                out << "RPG_COMP " << r.maxSlots << " " << r.maxWeight << "\n";
            }
            if (obj.meshModifiers.enabled) {
                const auto& mm = obj.meshModifiers;
                out << "MESH_MODS " << (mm.enableSolidify ? 1 : 0) << " " << mm.solidifyThickness << " "
                    << (mm.enableMirror ? 1 : 0) << " " << (mm.mirrorX ? 1 : 0) << " " << (mm.mirrorY ? 1 : 0) << " " << (mm.mirrorZ ? 1 : 0) << " "
                    << mm.mirrorOffset.x << " " << mm.mirrorOffset.y << " " << mm.mirrorOffset.z << " "
                    << (mm.enableArray ? 1 : 0) << " " << mm.arrayCount << " "
                    << mm.arrayOffset.x << " " << mm.arrayOffset.y << " " << mm.arrayOffset.z << " "
                    << (mm.enableSubdivision ? 1 : 0) << " " << mm.subdivLevels << " " << mm.subdivSmooth << "\n";
            }
            // [FIX-120] Missing Per-Actor Components & SubMesh Overrides
            if (!obj.subMeshVisible.empty()) {
                out << "SUBMESH_VIS " << obj.subMeshVisible.size();
                for (uint8_t v : obj.subMeshVisible) out << " " << static_cast<int>(v != 0 ? 1 : 0);
                out << "\n";
            }
            if (!obj.subMeshRemoved.empty()) {
                out << "SUBMESH_REM " << obj.subMeshRemoved.size();
                for (uint8_t r : obj.subMeshRemoved) out << " " << static_cast<int>(r != 0 ? 1 : 0);
                out << "\n";
            }
            if (!obj.subMeshMaterialOverride.empty()) {
                out << "SUBMESH_MAT_OV " << obj.subMeshMaterialOverride.size();
                for (int ov : obj.subMeshMaterialOverride) out << " " << ov;
                out << "\n";
            }
            if (obj.attachedBoneParentId >= 0) {
                out << "BONE_SOCKET " << obj.attachedBoneParentId << " " << obj.attachedBoneIndex << "\n";
            }
            if (obj.vfx.enabled) {
                const auto& v = obj.vfx;
                out << "VFX_EMITTER "
                    << v.presetId << " " << v.particleCount << " " << v.emitterShape << " "
                    << v.emitRadius << " " << v.coneAngleDeg << " " << v.boxHeight << " "
                    << v.baseVelocity.x << " " << v.baseVelocity.y << " " << v.baseVelocity.z << " "
                    << v.velocitySpread << " " << v.gravityZ << " " << v.drag << " "
                    << v.swirlStrength << " " << v.turbulence << " " << v.floorBounce << " "
                    << v.startSize << " " << v.endSize << " " << v.minLife << " " << v.maxLife << " "
                    << v.startColor.r << " " << v.startColor.g << " " << v.startColor.b << " "
                    << v.midColor.r << " " << v.midColor.g << " " << v.midColor.b << " "
                    << v.endColor.r << " " << v.endColor.g << " " << v.endColor.b << " "
                    << v.hdrBloomBoost << " " << v.rotationSpeed << " " << v.blendMode << " "
                    << (v.depthTest ? 1 : 0) << " " << v.softDepthFade << " "
                    << v.flipbookCols << " " << v.flipbookRows << " " << v.flipbookSpeed << " "
                    << (v.previewInEditor ? 1 : 0) << "\n";
                if (!v.customTexturePath.empty()) {
                    out << "VFX_TEX " << v.customTexturePath << "\n";
                }
            }
            if (obj.animator.enabled || !obj.animator.controllerPath.empty()) {
                out << "ANIMATOR_COMP " << (obj.animator.enabled ? 1 : 0) << " "
                    << (obj.animator.controllerPath.empty() ? "-" : obj.animator.controllerPath) << "\n";
            }
            if (obj.isFoliageInstance) {
                out << "FOLIAGE_FLAG 1\n";
            }
            if (ctx) {
                auto cmIt = ctx->customCMeshByUuid.find(obj.uuid);
                if (cmIt != ctx->customCMeshByUuid.end() && !cmIt->second.empty()) {
                    out << "CUSTOM_CMESH " << cmIt->second << "\n";
                }
            }
        }
    }

    static bool Load(const std::string& filepath,
                     std::vector<GameObject>& objects,
                     Camera& camera,
                     glm::vec4& bgColor) {
        SceneProjectContext emptyCtx{};
        return LoadProjectScene(filepath, objects, camera, bgColor, emptyCtx);
    }

    // [FIX-120] Full-Fidelity Project & Scene Load (Supports BOTH COGENT_SCENE_V1 and COGENT_SCENE_V2!)
    static bool LoadProjectScene(const std::string& filepath,
                                 std::vector<GameObject>& objects,
                                 Camera& camera,
                                 glm::vec4& bgColor,
                                 SceneProjectContext& ctx) {
        namespace fs = std::filesystem;
        std::ifstream in(filepath);
        if (!in.is_open()) {
            LOG_WARN("SceneSerializer: Scene file not found: " + filepath);
            return false;
        }

        std::string header;
        if (!std::getline(in, header)) {
            LOG_ERROR("SceneSerializer: Empty scene file: " + filepath);
            return false;
        }
        while (!header.empty() && header.back() == '\r') header.pop_back();
        const bool isV1 = (header.rfind("COGENT_SCENE_V1", 0) == 0);
        const bool isV2 = (header.rfind("COGENT_SCENE_V2", 0) == 0);
        if (!isV1 && !isV2) {
            LOG_ERROR("SceneSerializer: Invalid scene header in " + filepath);
            return false;
        }

        const fs::path sceneDir = fs::path(filepath).has_parent_path() ? fs::path(filepath).parent_path() : fs::path(".");
        ctx.loadedCMeshByUuid.clear();

        std::vector<GameObject> loaded;
        ReadObjects(in, loaded, &camera, &bgColor, &ctx, sceneDir.string());

        objects = std::move(loaded);
        LOG_INFO("SceneSerializer: Loaded " + std::to_string(objects.size()) + " objects (" + (isV2 ? "V2" : "V1") + ") from " + filepath);
        return true;
    }

    // [FIX-62 / FIX-120] Reusable object-list reader shared by .cogent Scenes & .cprefab Prefabs
    static void ReadObjects(std::istream& in,
                            std::vector<GameObject>& loaded,
                            Camera* outCamera = nullptr,
                            glm::vec4* outBgColor = nullptr,
                            SceneProjectContext* ctx = nullptr,
                            const std::string& baseDir = ".") {
        namespace fs = std::filesystem;
        GameObject current{};
        bool hasCurrent = false;

        // Pending animation library reconstruction (only active when ctx && ctx->animationController)
        struct SavedClipRec {
            Cogent::Animation::AnimationClip clip{};
            std::string tracksRelPath;
            std::string bonesRelPath;
        };
        bool hasAnimLib = false;
        int  savedActiveClipIdx = 0;
        float savedAnimTime = 0.0f;
        std::vector<SavedClipRec> savedClips;
        bool clearedCustomTags = false;
        bool clearedCustomLayers = false;

        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            std::istringstream ss(line);
            std::string tag;
            ss >> tag;

            if (tag == "CAMERA") {
                float px = 0.0f, py = 0.0f, pz = 0.0f, yaw = -90.0f, pitch = 0.0f;
                float fov = -1.0f, spd = -1.0f;
                ss >> px >> py >> pz >> yaw >> pitch;
                if (ss >> fov) { /* optional V2 */ }
                if (ss >> spd) { /* optional V2 */ }
                if (outCamera) {
                    outCamera->position = glm::vec3(px, py, pz);
                    outCamera->yaw      = yaw;
                    outCamera->pitch    = pitch;
                    if (fov > 5.0f && fov < 150.0f) outCamera->fovDegrees = fov;
                    if (spd > 0.1f && spd < 200.0f) outCamera->movementSpeed = spd;
                    outCamera->processMouseMovement(0.0f, 0.0f); // Refresh basis vectors
                }
            } else if (tag == "BGCOLOR") {
                glm::vec4 bg(0.1f, 0.1f, 0.12f, 1.0f);
                ss >> bg.x >> bg.y >> bg.z >> bg.w;
                if (outBgColor) *outBgColor = bg;
            } else if (tag == "SCENE_RENDER_CFG" && ctx && ctx->settings) {
                auto& s = *ctx->settings;
                int enSh = 1, enSsao = 1, enSss = 1, enTaa = 1, enBloom = 1;
                int rtOn = 1, rtDen = 1, giOn = 1, volFogOn = 1, physSkyOn = 1, fogOn = 0;
                int dnOn = 0, physPlay = 1, fluidOn = 0, radOn = 0, restirOn = 0, ptOn = 0, sdfOn = 0;
                ss >> s.exposure >> s.sunIntensity >> s.ambientIntensity
                   >> enSh >> s.shadowQuality >> enSsao >> enSss >> enTaa >> enBloom
                   >> rtOn >> s.rtQuality >> s.rtBackendMode >> rtDen
                   >> s.rtReflectionBounces >> s.giDiffuseBounces >> s.pathTraceMaxBounces >> giOn
                   >> volFogOn >> s.volFogDensity >> physSkyOn
                   >> fogOn >> s.fogDensity >> s.fogStart
                   >> s.fogColor[0] >> s.fogColor[1] >> s.fogColor[2]
                   >> s.skyZenith[0] >> s.skyZenith[1] >> s.skyZenith[2]
                   >> s.skyHorizon[0] >> s.skyHorizon[1] >> s.skyHorizon[2]
                   >> s.skyGround[0] >> s.skyGround[1] >> s.skyGround[2]
                   >> s.viewportShadingMode >> s.debugViewMode >> s.activeTonemapper
                   >> dnOn >> s.timeOfDayHours >> s.dayNightSpeed >> s.sunAzimuthDeg
                   >> physPlay >> s.gravity[0] >> s.gravity[1] >> s.gravity[2]
                   >> s.xpbdSubsteps >> fluidOn >> radOn >> restirOn >> ptOn >> sdfOn;
                s.enableShadows       = (enSh != 0);
                s.enableSSAO          = (enSsao != 0);
                s.enableSSS           = (enSss != 0);
                s.enableTAA           = (enTaa != 0);
                s.enableBloom         = (enBloom != 0);
                s.rayTracing          = (rtOn != 0);
                s.rtDenoiser          = (rtDen != 0);
                s.rtReflectionBounces = std::clamp(s.rtReflectionBounces, 1, 4);
                s.giDiffuseBounces    = std::clamp(s.giDiffuseBounces, 1, 4);
                s.pathTraceMaxBounces = std::clamp(s.pathTraceMaxBounces, 1, 8);
                s.globalIllum         = (giOn != 0);
                s.enableVolumetricFog = (volFogOn != 0);
                s.enablePhysicalSky   = (physSkyOn != 0);
                s.enableFog           = (fogOn != 0);
                s.enableDayNightCycle = (dnOn != 0);
                s.enablePhysicsInPlay = (physPlay != 0);
                s.enableFluidSim      = (fluidOn != 0);
                s.enableRadianceGI    = (radOn != 0);
                s.enableReSTIRDI      = (restirOn != 0);
                s.enablePathTracing   = (ptOn != 0);
                s.enableSDFGI         = (sdfOn != 0);
            } else if (tag == "SCENE_SHADER_STYLE" && ctx && ctx->settings) {
                auto& st = ctx->settings->shaderStyle;
                int outEn = 0;
                ss >> st.shaderPreset >> st.celBands >> st.celThreshold >> st.celSmoothness
                   >> st.shadowTint[0] >> st.shadowTint[1] >> st.shadowTint[2]
                   >> st.rimStrength >> st.rimPower
                   >> st.rimColor[0] >> st.rimColor[1] >> st.rimColor[2]
                   >> st.hairSpecStrength >> st.faceShadowSmooth
                   >> st.clearCoatStrength >> st.sssWrapStrength
                   >> outEn >> st.outlineWidth
                   >> st.outlineColor[0] >> st.outlineColor[1] >> st.outlineColor[2]
                   >> st.colorSaturation >> st.colorContrast;
                st.outlineEnabled = (outEn != 0);
            } else if (tag == "SCENE_SHADER_NAME" && ctx && ctx->settings) {
                ctx->settings->shaderStyle.styleName = UnescapePct(ReadRestTrimCR(ss));
            } else if (tag == "CUSTOM_TAG" && ctx && ctx->settings) {
                if (!clearedCustomTags) {
                    ctx->settings->customTags.clear();
                    clearedCustomTags = true;
                }
                ctx->settings->AddCustomTag(UnescapePct(ReadRestTrimCR(ss)));
            } else if (tag == "LAYER_MASKS" && ctx && ctx->settings) {
                auto& s = *ctx->settings;
                if (!clearedCustomLayers) {
                    s.InitDefaultLayers();
                    clearedCustomLayers = true;
                }
                ss >> s.viewportCullingMask >> s.layerLockMask >> s.soloLayerIndex >> s.preSoloCullingMask;
            } else if (tag == "LAYER_DEF" && ctx && ctx->settings) {
                auto& s = *ctx->settings;
                if (!clearedCustomLayers) {
                    s.InitDefaultLayers();
                    clearedCustomLayers = true;
                }
                int li = -1; uint32_t col = 0, mat = 0xFFFFFFFFu;
                ss >> li >> col >> mat;
                if (li >= 0 && li < Cogent::Core::EngineSettings::MAX_LAYERS) {
                    s.layerColors[static_cast<size_t>(li)]          = (col & 0xFFFFFFu);
                    s.layerCollisionMatrix[static_cast<size_t>(li)] = mat;
                    std::string lname = UnescapePct(ReadRestTrimCR(ss));
                    if (!lname.empty() || li >= 8) {
                        s.layerNames[static_cast<size_t>(li)] = lname;
                    }
                }
            } else if (tag == "WIND_GLOBAL" && ctx && ctx->windConfig) {
                auto& w = *ctx->windConfig;
                int en = 1, bSleep = 1, showV = 0, animE = 0;
                ss >> en >> w.azimuthDeg >> w.pitchDeg >> w.baseSpeed >> w.gustStrength
                   >> w.gustFrequency >> w.turbulence >> w.airDensity
                   >> bSleep >> w.cameraWakeRange >> showV >> animE;
                w.enabled              = (en != 0);
                w.cameraRayBinarySleep = (bSleep != 0);
                w.showWindVisuals      = (showV != 0);
                w.animateInEditMode    = (animE != 0);
            } else if (tag == "WATER_GLOBAL" && ctx && ctx->waterConfig) {
                auto& wa = *ctx->waterConfig;
                int en = 1, spVfx = 1, spAud = 1;
                ss >> en >> wa.globalWaveScale >> wa.globalBuoyancyScale
                   >> spVfx >> spAud >> wa.minSplashSpeed >> wa.flowAzimuthDeg >> wa.flowSpeed;
                wa.enabled         = (en != 0);
                wa.autoSplashVFX   = (spVfx != 0);
                wa.autoSplashAudio = (spAud != 0);
            } else if (tag == "ANIM_LIB_META") {
                size_t cnt = 0;
                ss >> savedActiveClipIdx >> savedAnimTime >> cnt;
                hasAnimLib = true;
                savedClips.clear();
                savedClips.reserve(cnt);
            } else if (tag == "ANIM_CLIP") {
                size_t ci = 0; int lp = 1, pos = 0;
                SavedClipRec rec{};
                ss >> ci >> rec.clip.duration >> rec.clip.fps >> lp >> pos
                   >> rec.clip.trimStart >> rec.clip.trimEnd >> rec.clip.playbackSpeed
                   >> rec.clip.sourceSkeletonHeight;
                rec.clip.loop        = (lp != 0);
                rec.clip.playOnStart = (pos != 0);
                savedClips.push_back(std::move(rec));
            } else if (tag == "ANIM_CLIP_NAME" && !savedClips.empty()) {
                savedClips.back().clip.name = UnescapePct(ReadRestTrimCR(ss));
            } else if (tag == "ANIM_CLIP_SRC" && !savedClips.empty()) {
                savedClips.back().clip.sourceFilePath = ReadRestTrimCR(ss);
            } else if (tag == "ANIM_CLIP_TRACKS" && !savedClips.empty()) {
                savedClips.back().tracksRelPath = ReadRestTrimCR(ss);
            } else if (tag == "ANIM_CLIP_BONES" && !savedClips.empty()) {
                savedClips.back().bonesRelPath = ReadRestTrimCR(ss);
            } else if (tag == "OBJECT") {
                if (hasCurrent) loaded.push_back(current);
                current = GameObject{};
                hasCurrent = true;
                ss >> current.id >> current.parentId >> current.meshID >> current.name;
                for (char& c : current.name) {
                    if (c == '_') c = ' ';
                }
            } else if (tag == "OBJECT_NAME" && hasCurrent) {
                const std::string exactName = UnescapePct(ReadRestTrimCR(ss));
                if (!exactName.empty()) current.name = exactName;
            } else if (tag == "MATRIX" && hasCurrent) {
                float* m = glm::value_ptr(current.model);
                for (int i = 0; i < 16; ++i) ss >> m[i];
                current.localModel = current.model;
                current.prevModel = current.model;
            } else if (tag == "LOCAL_MATRIX" && hasCurrent) {
                float* lm = glm::value_ptr(current.localModel);
                for (int i = 0; i < 16; ++i) ss >> lm[i];
            } else if (tag == "COLOR" && hasCurrent) {
                ss >> current.color.r >> current.color.g >> current.color.b >> current.color.a;
            } else if (tag == "PBR" && hasCurrent) {
                ss >> current.metallic >> current.roughness >> current.emissive;
            } else if (tag == "LIGHT" && hasCurrent) {
                int lightFlag = 0;
                ss >> lightFlag >> current.lightColor.r >> current.lightColor.g >> current.lightColor.b
                   >> current.lightIntensity >> current.lightRange;
                current.isLight = (lightFlag != 0);
            } else if (tag == "LIGHT_EXT" && hasCurrent) {
                ss >> current.lightType >> current.lightInnerAngle >> current.lightOuterAngle
                   >> current.lightAreaWidth >> current.lightAreaHeight >> current.lightTemperatureK;
            } else if (tag == "FLAGS" && hasCurrent) {
                int vis = 1, shd = 1;
                ss >> vis >> shd;
                current.visible = (vis != 0);
                current.castShadows = (shd != 0);
            } else if (tag == "ACTOR_TAG" && hasCurrent) {
                std::string tVal;
                std::getline(ss >> std::ws, tVal);
                if (!tVal.empty()) current.tag = tVal;
            } else if (tag == "LAYER" && hasCurrent) {
                int lv = 0;
                ss >> lv;
                current.layer = static_cast<uint8_t>(std::clamp(lv, 0, 31));
            } else if (tag == "NAVAREA" && hasCurrent) {
                int na = 0;
                ss >> na;
                current.navArea = static_cast<NavAreaType>(std::clamp(na, 0, 8));
            } else if (tag == "UUID" && hasCurrent) {
                ss >> current.uuid >> current.materialID;
            } else if (tag == "PHYSICS" && hasCurrent) {
                int en = 1, mt = 1, st = 0, sens = 0, lockR = 0;
                ss >> en >> mt >> st
                   >> current.physics.mass >> current.physics.friction >> current.physics.restitution
                   >> current.physics.linearDamping >> current.physics.angularDamping >> current.physics.gravityFactor
                   >> sens >> lockR;
                current.physics.enabled = (en != 0);
                current.physics.motionType = static_cast<PhysicsMotionType>(mt);
                current.physics.shapeType  = static_cast<ColliderShapeType>(st);
                current.physics.isSensor = (sens != 0);
                current.physics.lockRotation = (lockR != 0);
            } else if (tag == "MESH_ASSET" && hasCurrent) {
                std::string p;
                std::getline(ss >> std::ws, p);
                current.meshAssetPath = p;
            } else if (tag == "ALBEDO_TEX" && hasCurrent) {
                std::string p;
                std::getline(ss >> std::ws, p);
                current.albedoTexPath = p;
            } else if (tag == "BLUEPRINT" && hasCurrent) {
                std::string p;
                std::getline(ss >> std::ws, p);
                current.blueprintPath = p;
            } else if (tag == "SCRIPT" && hasCurrent) {
                std::string p;
                std::getline(ss >> std::ws, p);
                current.scriptPath = p;
            } else if (tag == "AUDIO" && hasCurrent) {
                int en = 0, b = 1, lp = 1, aw = 1, sp = 1;
                std::string cp;
                ss >> en >> b >> current.audio.volume >> current.audio.pitch >> lp >> aw >> sp
                   >> current.audio.minDistance >> current.audio.maxDistance;
                std::getline(ss >> std::ws, cp);
                current.audio.enabled     = (en != 0);
                current.audio.bus         = static_cast<AudioBusType>(b);
                current.audio.loop        = (lp != 0);
                current.audio.playOnAwake = (aw != 0);
                current.audio.spatial3D   = (sp != 0);
                if (cp != "-") current.audio.clipPath = cp;
            } else if (tag == "AUDIO_EVENT" && hasCurrent) {
                std::string ev;
                std::getline(ss >> std::ws, ev);
                current.audio.eventName = ev;
            } else if (tag == "REFLECTION" && hasCurrent) {
                int en = 0, md = 0, rcv = 1, vis = 1;
                ss >> en >> md >> current.reflection.intensity >> current.reflection.roughnessCutoff
                   >> current.reflection.maxDistance >> rcv >> vis;
                current.reflection.enabled     = (en != 0);
                current.reflection.mode        = static_cast<GameObject::ReflectionMode>(md);
                current.reflection.receiveRT   = (rcv != 0);
                current.reflection.visibleInRT = (vis != 0);
            } else if (tag == "SURFACE" && hasCurrent) {
                int st = 0, grp = 0, aSt = 1, aCol = 1;
                ss >> st >> grp >> aSt >> aCol >> current.surface.stitchTolerance;
                current.surface.tag          = static_cast<SurfaceTagType>(st);
                current.surface.groupId      = grp;
                current.surface.autoStitch   = (aSt != 0);
                current.surface.autoCollider = (aCol != 0);
            } else if (tag == "WIND" && hasCurrent) {
                int mt = 1, slp = 1;
                ss >> mt >> current.wind.flexibility >> current.wind.stiffness
                   >> current.wind.dragCoeff >> current.wind.liftCoeff
                   >> current.wind.surfaceArea >> slp;
                current.wind.enabled        = true;
                current.wind.materialType   = static_cast<WindMaterialType>(mt);
                current.wind.sleepOffCamera = (slp != 0);
            } else if (tag == "WATER_VOL" && hasCurrent) {
                ss >> current.waterVolume.density >> current.waterVolume.waveAmplitude
                   >> current.waterVolume.waveLength >> current.waterVolume.waveSpeed
                   >> current.waterVolume.waterDrag >> current.waterVolume.angularDrag
                   >> current.waterVolume.flowVelocity.x >> current.waterVolume.flowVelocity.y;
                current.waterVolume.enabled = true;
            } else if (tag == "BUOYANCY" && hasCurrent) {
                int en = 1, mp = 1;
                ss >> en >> current.buoyancy.buoyancyFactor >> mp;
                current.buoyancy.enabled        = (en != 0);
                current.buoyancy.multiPointHull = (mp != 0);
            } else if (tag == "SKELETON" && hasCurrent) {
                int arch = 1, anim = 1, aw = 0, show = 1;
                ss >> arch >> anim >> current.skeleton.heightMeters >> current.skeleton.moveSpeed >> aw >> show;
                current.skeleton.enabled          = true;
                current.skeleton.archetype        = static_cast<RigArchetype>(arch);
                current.skeleton.animState        = static_cast<SkeletonAnimState>(anim);
                current.skeleton.autoWalk         = (aw != 0);
                current.skeleton.showSkeletonInVP = (show != 0);
            } else if (tag == "FOOT_CONTACT" && hasCurrent) {
                int lf = 1;
                ss >> lf >> current.footContact.triggerHeight >> current.footContact.cooldownSec >> current.footContact.volume;
                current.footContact.enabled    = true;
                current.footContact.isLeftFoot = (lf != 0);
            } else if (tag == "SPRING_BONE" && hasCurrent) {
                int pr = static_cast<int>(BodyPartRole::Hair);
                ss >> pr >> current.springBone.stiffness >> current.springBone.damping
                   >> current.springBone.windInfluence >> current.springBone.maxAngleDeg;
                current.springBone.enabled  = true;
                current.springBone.partRole = static_cast<BodyPartRole>(pr);
            } else if (tag == "BODY_PART" && hasCurrent) {
                int pr = 0;
                ss >> pr;
                current.bodyPartRole = static_cast<BodyPartRole>(pr);
            } else if (tag == "AI_AGENT" && hasCurrent) {
                int en = 0, md = 1, tgt = 0, mlEn = 0;
                float hp = 1.0f;
                ss >> en >> md >> current.aiAgent.moveSpeed >> current.aiAgent.agentRadius
                   >> current.aiAgent.visionRange >> current.aiAgent.visionFovDeg
                   >> current.aiAgent.hearingRange >> tgt
                   >> current.aiAgent.patrolPointB.x >> current.aiAgent.patrolPointB.y >> current.aiAgent.patrolPointB.z;
                if (ss >> mlEn) current.aiAgent.useBehaviorTreeML = (mlEn != 0);
                if (ss >> hp)   current.aiAgent.agentHealth = hp;
                current.aiAgent.enabled    = (en != 0);
                current.aiAgent.mode       = static_cast<AIBehaviorMode>(md);
                current.aiAgent.isAITarget = (tgt != 0);
            } else if (tag == "UI_WIDGET" && hasCurrent) {
                int wType = 0, sKind = 1, rayT = 1, inter = 1, actInt = 1;
                auto& w = current.uiWidget;
                ss >> wType >> sKind
                   >> w.rect.anchorMin.x >> w.rect.anchorMin.y
                   >> w.rect.anchorMax.x >> w.rect.anchorMax.y
                   >> w.rect.pivot.x >> w.rect.pivot.y
                   >> w.rect.anchoredPos.x >> w.rect.anchoredPos.y
                   >> w.rect.sizeDelta.x >> w.rect.sizeDelta.y
                   >> w.fontSize >> w.textAlign
                   >> w.cornerRadius >> w.borderThickness
                   >> w.fillAmount >> w.zOrder
                   >> rayT >> inter >> actInt
                   >> w.refResolution.x >> w.refResolution.y;
                current.hasUIWidget = true;
                w.type          = static_cast<Cogent::UIWidgetType>(std::clamp(wType, 0, 5));
                w.shapeKind     = static_cast<Cogent::UIShapeKind>(std::clamp(sKind, 0, 3));
                w.raycastTarget = (rayT != 0);
                w.interactable  = (inter != 0);
                w.onClickAction = static_cast<Cogent::UIOnClickAction>(std::clamp(actInt, 0, 5));
                w.text.clear();
                w.onClickParam.clear();
                w.imagePath.clear();
            } else if (tag == "UI_COLORS" && hasCurrent) {
                auto& w = current.uiWidget;
                ss >> w.color.r >> w.color.g >> w.color.b >> w.color.a
                   >> w.hoverColor.r >> w.hoverColor.g >> w.hoverColor.b >> w.hoverColor.a
                   >> w.pressedColor.r >> w.pressedColor.g >> w.pressedColor.b >> w.pressedColor.a
                   >> w.textColor.r >> w.textColor.g >> w.textColor.b >> w.textColor.a
                   >> w.borderColor.r >> w.borderColor.g >> w.borderColor.b >> w.borderColor.a
                   >> w.fillColor.r >> w.fillColor.g >> w.fillColor.b >> w.fillColor.a;
            } else if (tag == "UI_TEXT" && hasCurrent) {
                std::string s;
                std::getline(ss >> std::ws, s);
                current.uiWidget.text = s;
            } else if (tag == "UI_ONCLICK" && hasCurrent) {
                std::string s;
                std::getline(ss >> std::ws, s);
                current.uiWidget.onClickParam = s;
            } else if (tag == "UI_IMAGE" && hasCurrent) {
                std::string s;
                std::getline(ss >> std::ws, s);
                current.uiWidget.imagePath = s;
            } else if (tag == "POST_PROCESS_VOL" && hasCurrent) {
                int isGlob = 1, tm = 0, dofOn = 0, mbOn = 0, rcasOn = 1;
                auto& v = current.postProcessVolume;
                auto& s = v.settings;
                ss >> isGlob >> v.priority >> v.weight >> v.blendDistance
                   >> v.boxHalfExtents.x >> v.boxHalfExtents.y >> v.boxHalfExtents.z
                   >> tm >> s.exposure >> s.bloomIntensity >> s.bloomThreshold >> s.whitePoint
                   >> dofOn >> s.dofFocusDistance >> s.dofFocalLengthMm >> s.dofAperture
                   >> mbOn >> s.motionBlurStrength
                   >> rcasOn >> s.rcasSharpness
                   >> s.temperature >> s.tint >> s.saturation >> s.contrast
                   >> s.chromaticAberration >> s.vignetteIntensity >> s.filmGrainIntensity;
                v.enabled          = true;
                v.isGlobal         = (isGlob != 0);
                s.tonemapper       = static_cast<Cogent::Renderer::TonemapperMode>(std::clamp(tm, 0, 4));
                s.dofEnabled       = (dofOn != 0);
                s.motionBlurEnabled = (mbOn != 0);
                s.rcasEnabled      = (rcasOn != 0);
            } else if (tag == "ADV_MATERIAL" && hasCurrent) {
                int pomOn = 0, triOn = 0, fxMode = 0;
                auto& a = current.advMaterial;
                ss >> a.clearCoat >> a.clearCoatRoughness
                   >> a.sheenStrength >> a.sheenRoughness
                   >> a.iridescenceStrength >> a.iridescenceThicknessNm >> a.iridescenceIOR
                   >> pomOn >> a.pomScale
                   >> triOn >> a.triplanarScale
                   >> fxMode
                   >> a.fxParam0 >> a.fxParam1 >> a.fxParam2
                   >> a.fxColor.r >> a.fxColor.g >> a.fxColor.b;
                a.pomEnabled       = (pomOn != 0);
                a.triplanarEnabled = (triOn != 0);
                a.specialFxMode    = static_cast<SpecialFxMode>(std::clamp(fxMode, 0, 5));
            } else if (tag == "PHYS_JOINT" && hasCurrent) {
                int jType = 1, limOn = 1, motOn = 0;
                auto& j = current.physicsJoint;
                ss >> jType >> j.connectedActorId
                   >> j.anchorLocal.x >> j.anchorLocal.y >> j.anchorLocal.z
                   >> j.axis.x >> j.axis.y >> j.axis.z
                   >> limOn >> j.minAngleDeg >> j.maxAngleDeg
                   >> motOn >> j.motorTargetVelocity >> j.motorMaxTorque
                   >> j.minDistance >> j.maxDistance >> j.springFrequencyHz >> j.springDamping;
                j.enabled      = true;
                j.type         = static_cast<PhysicsJointType>(std::clamp(jType, 0, 3));
                j.enableLimits = (limOn != 0);
                j.enableMotor  = (motOn != 0);
            } else if (tag == "RAGDOLL" && hasCurrent) {
                int act = 0;
                auto& r = current.ragdoll;
                ss >> act >> r.physicalAnimBlend >> r.totalMassKg >> r.linearDamping >> r.angularDamping >> r.impactTriggerSpeed;
                r.enabled      = true;
                r.activeInPlay = (act != 0);
            } else if (tag == "FORCE_FIELD" && hasCurrent) {
                int ft = 0, lin = 1, pulse = 0;
                auto& ff = current.forceField;
                ss >> ft >> ff.radius >> ff.strength >> ff.upwardLift >> lin >> pulse
                   >> ff.direction.x >> ff.direction.y >> ff.direction.z;
                ff.enabled       = true;
                ff.type          = static_cast<ForceFieldType>(std::clamp(ft, 0, 3));
                ff.linearFalloff = (lin != 0);
                ff.oneShotPulse  = (pulse != 0);
            } else if (tag == "VIRTUAL_CAM" && hasCurrent) {
                int bCurve = 2, armOn = 1, physOn = 1, autoFoc = 1;
                auto& vc = current.virtualCamera;
                ss >> vc.priority >> bCurve >> vc.blendDuration
                   >> vc.followActorId >> vc.lookAtActorId
                   >> vc.followOffset.x >> vc.followOffset.y >> vc.followOffset.z
                   >> vc.lookAtOffset.x >> vc.lookAtOffset.y >> vc.lookAtOffset.z
                   >> vc.followSmoothTime >> armOn >> vc.springArmLength >> vc.armProbeRadius
                   >> physOn >> vc.focalLengthMm >> vc.sensorHeightMm >> vc.apertureFStop >> vc.focusDistance
                   >> autoFoc >> vc.manualFovDeg;
                vc.enabled           = true;
                vc.blendCurve        = static_cast<Cogent::Core::CameraBlendCurve>(std::clamp(bCurve, 0, 3));
                vc.enableSpringArm   = (armOn != 0);
                vc.usePhysicalCamera = (physOn != 0);
                vc.autoFocusLookAt   = (autoFoc != 0);
            } else if (tag == "DECAL" && hasCurrent) {
                auto& d = current.decal;
                ss >> d.shapeType >> d.albedoColor.r >> d.albedoColor.g >> d.albedoColor.b
                   >> d.opacity >> d.roughness >> d.fadeAngleCos >> d.sortOrder;
                d.enabled = true;
            } else if (tag == "SPLINE" && hasCurrent) {
                int closed = 0;
                size_t ptCount = 0;
                auto& sp = current.spline;
                ss >> closed >> sp.samplesPerSegment >> sp.profileType >> sp.width >> sp.thickness >> ptCount;
                sp.enabled    = true;
                sp.closedLoop = (closed != 0);
                sp.controlPoints.clear();
                for (size_t k = 0; k < ptCount && k < 256; ++k) {
                    glm::vec3 pt(0.0f);
                    if (ss >> pt.x >> pt.y >> pt.z) sp.controlPoints.push_back(pt);
                }
            } else if (tag == "PREFAB_SRC" && hasCurrent) {
                ss >> current.prefabRootUuid;
                std::string p;
                std::getline(ss >> std::ws, p);
                current.prefabSourcePath = p;
            } else if (tag == "REVERB_ZONE" && hasCurrent) {
                auto& rz = current.reverbZone;
                ss >> rz.boxHalfExtents.x >> rz.boxHalfExtents.y >> rz.boxHalfExtents.z
                   >> rz.wetMix >> rz.roomSize >> rz.damping
                   >> rz.lpfCutoffHz >> rz.hpfCutoffHz >> rz.priority;
                rz.enabled = true;
            } else if (tag == "AI_ADV" && hasCurrent) {
                int g = 0, u = 0, e = 0, cov = 1;
                auto& aa = current.aiAdvanced;
                ss >> g >> u >> e >> aa.eqsSearchRadius >> aa.eqsPrefDist >> cov;
                aa.enableGOAP      = (g != 0);
                aa.enableUtilityAI = (u != 0);
                aa.enableEQS       = (e != 0);
                aa.eqsPreferCover  = (cov != 0);
            } else if (tag == "SPRITE_2D" && hasCurrent) {
                int pl = 1, lp = 1, bb = 1, fx = 0, fy = 0;
                auto& s = current.sprite2D;
                ss >> s.tint.r >> s.tint.g >> s.tint.b >> s.tint.a
                   >> s.size.x >> s.size.y >> s.flipbookCols >> s.flipbookRows
                   >> s.fps >> pl >> lp >> bb >> s.sortingLayer >> s.alphaCutoff >> fx >> fy;
                s.enabled   = true;
                s.playing   = (pl != 0);
                s.loop      = (lp != 0);
                s.billboard = (bb != 0);
                s.flipX     = (fx != 0);
                s.flipY     = (fy != 0);
            } else if (tag == "PROC_TREE" && hasCurrent) {
                int lv = 1;
                auto& t = current.proceduralTree;
                ss >> t.algorithm >> t.species >> t.seed >> t.height >> t.crownRadius
                   >> t.attractorCount >> t.lsystemIterations >> t.branchAngleDeg >> t.pipeExponent >> lv;
                t.enabled       = true;
                t.includeLeaves = (lv != 0);
                t.dirty         = true;
            } else if (tag == "TILEMAP_2D" && hasCurrent) {
                int flat = 1, same = 1;
                auto& tm = current.tilemap2D;
                ss >> tm.gridMode >> tm.width >> tm.height >> tm.tileWidth >> tm.tileHeight
                   >> tm.sortingLayer >> flat >> same;
                tm.enabled       = true;
                tm.flatOnGround  = (flat != 0);
                tm.matchSameType = (same != 0);
                tm.ensureSize();
                for (size_t k = 0; k < tm.cells.size(); ++k) {
                    unsigned v = 0;
                    if (ss >> v) tm.cells[k] = static_cast<uint8_t>(v);
                }
            } else if (tag == "RB_2D" && hasCurrent) {
                int ow = 0, tr = 0;
                auto& rb = current.rigidBody2D;
                ss >> rb.bodyType >> rb.shape >> rb.halfExtents.x >> rb.halfExtents.y
                   >> rb.radius >> rb.capsuleHalfHeight >> rb.mass >> rb.gravityScale
                   >> rb.restitution >> rb.friction >> ow >> tr;
                rb.enabled          = true;
                rb.isOneWayPlatform = (ow != 0);
                rb.isTrigger        = (tr != 0);
            } else if (tag == "CHAR_2D" && hasCurrent) {
                auto& cc = current.character2D;
                ss >> cc.radius >> cc.capsuleHalfHeight >> cc.moveSpeed >> cc.jumpSpeed
                   >> cc.gravity >> cc.coyoteTimeSec >> cc.jumpBufferSec
                   >> cc.jumpCutMultiplier >> cc.maxSlopeDeg;
                cc.enabled = true;
            } else if (tag == "LIGHT_2D" && hasCurrent) {
                int fow = 1;
                auto& l = current.light2D;
                ss >> l.lightType >> l.color.r >> l.color.g >> l.color.b
                   >> l.intensity >> l.radius >> l.spotAngleDeg >> l.spotConeDeg
                   >> l.softness >> fow;
                l.enabled        = true;
                l.enableFogOfWar = (fow != 0);
            } else if (tag == "CASTER_2D" && hasCurrent) {
                auto& sc = current.shadowCaster2D;
                ss >> sc.halfExtents.x >> sc.halfExtents.y;
                sc.enabled = true;
            } else if (tag == "CAM_2D" && hasCurrent) {
                int snap = 1, conf = 0;
                auto& c2 = current.camera2D;
                ss >> snap >> c2.pixelsPerUnit >> c2.orthoSize >> conf
                   >> c2.roomMin.x >> c2.roomMin.y >> c2.roomMax.x >> c2.roomMax.y
                   >> c2.followSmooth >> c2.followTargetId;
                c2.enabled          = true;
                c2.pixelPerfectSnap = (snap != 0);
                c2.confineToRoom    = (conf != 0);
            } else if (tag == "PARALLAX_2D" && hasCurrent) {
                auto& pl = current.parallax2D;
                ss >> pl.parallaxFactor;
                pl.enabled        = true;
                pl.originCaptured = false;
            } else if (tag == "XPBD_SIM" && hasCurrent) {
                int pin = 1, vert = 0;
                auto& x = current.xpbd;
                ss >> x.mode >> x.gridX >> x.gridY >> x.width >> x.height
                   >> x.stretchCompliance >> x.bendCompliance >> x.volumeCompliance
                   >> x.damping >> x.windInfluence >> pin >> vert;
                x.enabled         = true;
                x.pinTopCorners   = (pin != 0);
                x.verticalCurtain = (vert != 0);
                x.dirtyRebuild    = true;
            } else if (tag == "VEHICLE_3D" && hasCurrent) {
                int absOn = 1, awdOn = 1;
                auto& v = current.vehicle;
                ss >> v.massKg >> v.wheelbase >> v.trackWidth >> v.wheelRadius
                   >> v.suspensionRestLen >> v.suspensionStiffness >> v.suspensionDamping
                   >> v.peakTorqueNm >> v.maxSteerDeg >> v.pacejkaB >> v.pacejkaC >> v.pacejkaD >> v.pacejkaE
                   >> absOn >> awdOn;
                v.enabled       = true;
                v.absEnabled    = (absOn != 0);
                v.allWheelDrive = (awdOn != 0);
            } else if (tag == "CHAR_3D" && hasCurrent) {
                int vaultOn = 1;
                auto& c = current.character3D;
                ss >> c.capsuleRadius >> c.capsuleHeight >> c.moveSpeed >> c.sprintSpeed
                   >> c.jumpSpeed >> c.gravity >> c.stepOffset >> c.maxSlopeDeg
                   >> vaultOn >> c.vaultMinHeight >> c.vaultMaxHeight;
                c.enabled            = true;
                c.enableParkourVault = (vaultOn != 0);
            } else if (tag == "GAS_COMP" && hasCurrent) {
                int hbOn = 1;
                auto& g = current.gas;
                ss >> g.hp >> g.maxHp >> g.mp >> g.maxMp >> g.stamina >> g.maxStamina
                   >> g.armor >> g.attackPower >> hbOn;
                g.enabled         = true;
                g.enableHurtboxes = (hbOn != 0);
            } else if (tag == "RPG_COMP" && hasCurrent) {
                auto& r = current.rpg;
                ss >> r.maxSlots >> r.maxWeight;
                r.enabled = true;
            } else if (tag == "MESH_MODS" && hasCurrent) {
                int sOn = 0, mOn = 0, mx = 1, my = 0, mz = 0, aOn = 0, subOn = 0;
                auto& mm = current.meshModifiers;
                ss >> sOn >> mm.solidifyThickness >> mOn >> mx >> my >> mz
                   >> mm.mirrorOffset.x >> mm.mirrorOffset.y >> mm.mirrorOffset.z
                   >> aOn >> mm.arrayCount >> mm.arrayOffset.x >> mm.arrayOffset.y >> mm.arrayOffset.z
                   >> subOn >> mm.subdivLevels >> mm.subdivSmooth;
                mm.enabled           = true;
                mm.enableSolidify    = (sOn != 0);
                mm.enableMirror      = (mOn != 0);
                mm.mirrorX           = (mx != 0);
                mm.mirrorY           = (my != 0);
                mm.mirrorZ           = (mz != 0);
                mm.enableArray       = (aOn != 0);
                mm.enableSubdivision = (subOn != 0);
                mm.dirty             = true;
            } else if (tag == "SKELETON_V2" && hasCurrent) {
                auto& sk = current.skeleton;
                int autoPart = 0, enPhys = 1, prevPhys = 0, dqs = 0, preset = 1, enChest = 1, enThigh = 1;
                ss >> sk.patrolMinX >> sk.patrolMaxX >> autoPart >> enPhys >> prevPhys >> dqs
                   >> preset >> sk.physicsIntensity >> enChest >> enThigh
                   >> sk.softTissueSoftness >> sk.softTissueDamping >> sk.softTissueMaxTravelMm;
                sk.enabled               = true;
                sk.autoPartitioned       = (autoPart != 0);
                sk.enableBonePhysics     = (enPhys != 0);
                sk.previewPhysicsInEdit  = (prevPhys != 0);
                sk.useDualQuatSkinning   = (dqs != 0);
                sk.physicsFeelPreset     = static_cast<PhysicsFeelPreset>(std::clamp(preset, 0, 3));
                sk.physicsIntensity      = std::clamp(sk.physicsIntensity, 0.0f, 1.0f);
                sk.enableChestSoftTissue = (enChest != 0);
                sk.enableThighSoftTissue = (enThigh != 0);
            } else if (tag == "SKELETON_IK" && hasCurrent) {
                auto& ik = current.skeleton.ikConfig;
                int pEdit = 0, fOn = 0, lOn = 0, hOn = 0, fbOn = 0;
                ss >> pEdit >> fOn >> ik.footIKWeight >> ik.maxPelvisDrop >> ik.footHeightOffset
                   >> lOn >> ik.lookAtWeight >> ik.lookAtTarget.x >> ik.lookAtTarget.y >> ik.lookAtTarget.z
                   >> ik.lookAtMaxYawDeg >> ik.lookAtMaxPitchDeg >> ik.lookAtChestShare
                   >> hOn >> ik.rightHandWeight
                   >> ik.rightHandTarget.x >> ik.rightHandTarget.y >> ik.rightHandTarget.z
                   >> ik.rightHandPole.x >> ik.rightHandPole.y >> ik.rightHandPole.z
                   >> fbOn >> ik.fabrikRootBone >> ik.fabrikTipBone >> ik.fabrikWeight >> ik.fabrikConeDeg
                   >> ik.fabrikTarget.x >> ik.fabrikTarget.y >> ik.fabrikTarget.z;
                ik.previewIKInEdit = (pEdit != 0);
                ik.enableFootIK    = (fOn != 0);
                ik.enableLookAtIK  = (lOn != 0);
                ik.enableHandIK    = (hOn != 0);
                ik.enableFabrik    = (fbOn != 0);
            } else if (tag == "SKELETON_AVATAR" && hasCurrent) {
                auto& av = current.skeleton.humanoidAvatar;
                int cfg = 0, tp = 0;
                ss >> cfg >> tp >> av.muscleSpineFrontBack >> av.muscleHeadNodTurn
                   >> av.muscleArmsDownUp >> av.muscleLegsOpenClose >> av.muscleFingersCurl;
                av.configured    = (cfg != 0);
                av.tposeEnforced = (tp != 0);
            } else if (tag == "AVATAR_SLOT" && hasCurrent) {
                int s = -1, bi = -1;
                glm::vec3 eu(0.0f);
                glm::quat cq(1.0f, 0.0f, 0.0f, 0.0f);
                ss >> s >> bi >> eu.x >> eu.y >> eu.z >> cq.w >> cq.x >> cq.y >> cq.z;
                if (s >= 0 && s < kHumanoidSlotCount) {
                    auto& av = current.skeleton.humanoidAvatar;
                    av.configured = true;
                    av.boneIndices[static_cast<size_t>(s)]          = bi;
                    av.tposeEulerOffsetsDeg[static_cast<size_t>(s)] = eu;
                    av.tposeCorrectionQuat[static_cast<size_t>(s)]  = cq;
                }
            } else if (tag == "SKELETON_BONE_OV" && hasCurrent) {
                SkeletonBoneRuntime bn{};
                int pTag = 0;
                ss >> pTag >> bn.physStiffness >> bn.physDamping >> bn.physWindDrag
                   >> bn.physGravityWeight >> bn.physColliderRad;
                bn.physicsTag = static_cast<BonePhysicsTag>(std::clamp(pTag, 0, 7));
                bn.name       = UnescapePct(ReadRestTrimCR(ss));
                if (!bn.name.empty()) {
                    current.skeleton.bones.push_back(std::move(bn));
                }
            } else if (tag == "SUBMESH_VIS" && hasCurrent) {
                size_t cnt = 0; ss >> cnt;
                current.subMeshVisible.assign(cnt, 1u);
                for (size_t i = 0; i < cnt; ++i) {
                    int v = 1; ss >> v;
                    current.subMeshVisible[i] = (v != 0) ? 1u : 0u;
                }
            } else if (tag == "SUBMESH_REM" && hasCurrent) {
                size_t cnt = 0; ss >> cnt;
                current.subMeshRemoved.assign(cnt, 0u);
                for (size_t i = 0; i < cnt; ++i) {
                    int r = 0; ss >> r;
                    current.subMeshRemoved[i] = (r != 0) ? 1u : 0u;
                }
            } else if (tag == "SUBMESH_MAT_OV" && hasCurrent) {
                size_t cnt = 0; ss >> cnt;
                current.subMeshMaterialOverride.assign(cnt, -1);
                for (size_t i = 0; i < cnt; ++i) {
                    ss >> current.subMeshMaterialOverride[i];
                }
            } else if (tag == "BONE_SOCKET" && hasCurrent) {
                ss >> current.attachedBoneParentId >> current.attachedBoneIndex;
            } else if (tag == "VFX_EMITTER" && hasCurrent) {
                auto& v = current.vfx;
                int dt = 1, pe = 1;
                ss >> v.presetId >> v.particleCount >> v.emitterShape
                   >> v.emitRadius >> v.coneAngleDeg >> v.boxHeight
                   >> v.baseVelocity.x >> v.baseVelocity.y >> v.baseVelocity.z
                   >> v.velocitySpread >> v.gravityZ >> v.drag
                   >> v.swirlStrength >> v.turbulence >> v.floorBounce
                   >> v.startSize >> v.endSize >> v.minLife >> v.maxLife
                   >> v.startColor.r >> v.startColor.g >> v.startColor.b
                   >> v.midColor.r >> v.midColor.g >> v.midColor.b
                   >> v.endColor.r >> v.endColor.g >> v.endColor.b
                   >> v.hdrBloomBoost >> v.rotationSpeed >> v.blendMode
                   >> dt >> v.softDepthFade >> v.flipbookCols >> v.flipbookRows >> v.flipbookSpeed >> pe;
                v.enabled         = true;
                v.depthTest       = (dt != 0);
                v.previewInEditor = (pe != 0);
                v.dirty           = true;
            } else if (tag == "VFX_TEX" && hasCurrent) {
                current.vfx.customTexturePath = ReadRestTrimCR(ss);
            } else if (tag == "ANIMATOR_COMP" && hasCurrent) {
                int en = 0;
                ss >> en;
                current.animator.enabled = (en != 0);
                std::string p = ReadRestTrimCR(ss);
                if (p != "-") current.animator.controllerPath = p;
            } else if (tag == "FOLIAGE_FLAG" && hasCurrent) {
                int f = 0; ss >> f;
                current.isFoliageInstance = (f != 0);
            } else if (tag == "CUSTOM_CMESH" && hasCurrent && ctx) {
                const std::string rel = ReadRestTrimCR(ss);
                if (!rel.empty()) {
                    const fs::path p(rel);
                    const std::string resolved = p.is_absolute() ? p.string() : (fs::path(baseDir) / p).string();
                    ctx->loadedCMeshByUuid[current.uuid] = resolved;
                }
            }
        }
        if (hasCurrent) loaded.push_back(current);

        // Rehydrate Animation Library clips (imported + authored sidecar .cjson/.canim)
        if (hasAnimLib && ctx && ctx->animationController && !savedClips.empty()) {
            std::error_code ec;
            std::vector<Cogent::Animation::AnimationClip> restoredClips;
            restoredClips.reserve(savedClips.size());

            for (auto& rec : savedClips) {
                Cogent::Animation::AnimationClip clip = rec.clip;
                bool bonesLoaded = false;

                // 1) Try restoring baked skeletal tracks from original imported FBX/glTF/GLB source
                if (!clip.sourceFilePath.empty() && fs::exists(fs::path(clip.sourceFilePath), ec)) {
                    Cogent::Animation::AnimationController tmpCtrl;
                    tmpCtrl.getClips().clear();
                    if (tmpCtrl.importClipFromFile(clip.sourceFilePath) >= 0 && !tmpCtrl.getClips().empty()) {
                        clip.boneTracks = std::move(tmpCtrl.getClips().back().boneTracks);
                        if (tmpCtrl.getClips().back().sourceSkeletonHeight > 0.2f && clip.sourceSkeletonHeight <= 0.2f) {
                            clip.sourceSkeletonHeight = tmpCtrl.getClips().back().sourceSkeletonHeight;
                        }
                        bonesLoaded = !clip.boneTracks.empty();
                    }
                }
                // 2) Restore authored / fallback skeletal tracks from lossless sidecar .canim
                if (!bonesLoaded && !rec.bonesRelPath.empty()) {
                    const fs::path bp = fs::path(rec.bonesRelPath).is_absolute()
                        ? fs::path(rec.bonesRelPath)
                        : (fs::path(baseDir) / rec.bonesRelPath);
                    if (fs::exists(bp, ec)) {
                        Cogent::Animation::AnimationClip tmpBin{};
                        if (Cogent::Resources::LoadCAnimBinaryMapped(bp.string(), tmpBin)) {
                            clip.boneTracks = std::move(tmpBin.boneTracks);
                        }
                    }
                }
                // 3) Restore authored property keyframe tracks from sidecar .cjson
                if (!rec.tracksRelPath.empty()) {
                    const fs::path tp = fs::path(rec.tracksRelPath).is_absolute()
                        ? fs::path(rec.tracksRelPath)
                        : (fs::path(baseDir) / rec.tracksRelPath);
                    if (fs::exists(tp, ec)) {
                        Cogent::Animation::AnimationClip tmpJson{};
                        if (tmpJson.loadFromFile(tp.string())) {
                            clip.tracks = std::move(tmpJson.tracks);
                        }
                    }
                }
                restoredClips.push_back(std::move(clip));
            }

            if (!restoredClips.empty()) {
                ctx->animationController->getClips() = std::move(restoredClips);
                ctx->animationController->setActiveClipIndex(savedActiveClipIdx);
                ctx->animationController->setTime(savedAnimTime);
                ctx->animationController->isPlaying = false;
            }
        }
    }
};

} // namespace Cogent::SceneIO
