#pragma once

// Vulkan & Standard Libraries
#include <vulkan/vulkan.h>
#include <vector>
#include <array> 
#include <string>
#include <functional> // Required for std::hash
#include <cstddef>    // offsetof
#include <cstdint>
#include <atomic>
#include <chrono>
#include <memory>
#include "UIWidgetTypes.hpp"
#include "../Renderer/PostProcessVolume.hpp"

namespace Cogent::Animation {
    struct AnimatorControllerAsset;
}

namespace Cogent::Core {
    // Fast globally-unique 64-bit UUID generator (SplitMix64 + atomic counter)
    inline uint64_t GenerateUUID() {
        static std::atomic<uint64_t> counter{
            static_cast<uint64_t>(std::chrono::high_resolution_clock::now().time_since_epoch().count()) ^ 0x9E3779B97F4A7C15ULL
        };
        uint64_t z = counter.fetch_add(1, std::memory_order_relaxed) + 0x9E3779B97F4A7C15ULL;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        z = z ^ (z >> 31);
        return (z == 0) ? 1ULL : z;
    }
}

// Phase 1 Scale-Up Constants (Bindless Textures + GPU Instancing)
static constexpr uint32_t MAX_BINDLESS_TEXTURES = 64;
static constexpr uint32_t MAX_GPU_INSTANCES       = 65536;
// [OLD CODE] static constexpr uint32_t MAX_SKIN_BONES_PER_ACTOR = 256; // Truncated >256-bone rigs (e.g. 294-bone characters)!
static constexpr uint32_t MAX_SKIN_BONES_PER_ACTOR = 512; // [FIX-102] Supports complex 294..512-bone characters with zero bone truncation!
static constexpr uint32_t MAX_SKINNED_ACTORS       = 64;  // [FIX-41] Up to 64 simultaneous GPU-skinned actors (slot 0 = Identity)

enum class ProjectMode {
    MODE_3D,
    MODE_2D
};

// GLM Configuration
#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#define GLM_ENABLE_EXPERIMENTAL // Required for gtx/hash
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp> // [FIX] Required for glm::value_ptr
#include <glm/gtx/hash.hpp> // Automatically handles hash for vec2, vec3, etc.
#include "VirtualCamera.hpp" // [FIX-59] Cinemachine Virtual Camera Suite & Physical Camera

/* [OLD CODE - Phase 1..Fix-55 176-byte GPUInstanceData]
struct alignas(16) GPUInstanceData {
    glm::mat4  model        = glm::mat4(1.0f);
    glm::mat4  prevModel    = glm::mat4(1.0f);
    glm::vec4  color        = glm::vec4(1.0f);
    glm::vec4  pbrParams    = glm::vec4(0.0f, 0.5f, 0.0f, 0.0f);
    glm::uvec4 materialData = glm::uvec4(0u);
};
static_assert(sizeof(GPUInstanceData) == 176, "GPUInstanceData must match GLSL std430 layout (176 bytes)");
*/
// [FIX-56] 208-byte GPUInstanceData carrying per-material Advanced PBR & Special FX parameters (0 shader permutations!)
struct alignas(16) GPUInstanceData {
    glm::mat4  model           = glm::mat4(1.0f); //   0..63
    glm::mat4  prevModel       = glm::mat4(1.0f); //  64..127
    glm::vec4  color           = glm::vec4(1.0f); // 128..143
    glm::vec4  pbrParams       = glm::vec4(0.0f, 0.5f, 0.0f, 0.0f); // 144..159: x=metallic, y=roughness, z=emissive, w=float(objectId)
    glm::uvec4 materialData    = glm::uvec4(0u);  // 160..175: x=materialId, y=albedoTexIdx, z=(skinSlot<<16)|normalTexIdx, w=flags
    glm::vec4  advPbrParams    = glm::vec4(0.0f); // 176..191: x=clearCoat, y=sheenStr, z=iridStr, w=triplanarScale
    glm::vec4  specialFxParams = glm::vec4(0.0f); // 192..207: x=fxParam0, y=fxParam1, z=pomScale/fxSpeed, w=packedFxRGB8
};
static_assert(sizeof(GPUInstanceData) == 208, "GPUInstanceData must match GLSL std430 layout (208 bytes)");

// [FIX-36 / FIX-56] Material Render Mode bitflags packed into GPUInstanceData::materialData.w
// Bits 0..7 = reflectionStrength, Bits 16..23 = alphaCutoff, Bits 24..27 = SpecialFxMode (0..15)
static constexpr uint32_t MAT_FLAG_ALPHA_CUTOUT  = (1u << 8);  // Bit 8: Explicit alpha-clip
static constexpr uint32_t MAT_FLAG_DOUBLE_SIDED  = (1u << 9);  // Bit 9: Double-sided thin cloth/skirt/hair
static constexpr uint32_t MAT_FLAG_CLEAR_COAT    = (1u << 10); // Bit 10: Disney Clear Coat lobe
static constexpr uint32_t MAT_FLAG_CHARLIE_SHEEN = (1u << 11); // Bit 11: Charlie Sheen cloth/velvet BRDF
static constexpr uint32_t MAT_FLAG_IRIDESCENCE   = (1u << 12); // Bit 12: Belcour-Barla thin-film iridescence
static constexpr uint32_t MAT_FLAG_TRIPLANAR     = (1u << 13); // Bit 13: World-space Triplanar + Whiteout Normal
static constexpr uint32_t MAT_FLAG_POM           = (1u << 14); // Bit 14: Adaptive Parallax Occlusion Mapping
static constexpr uint32_t MAT_FLAG_FX_SHIFT      = 24u;        // Bits 24..27: SpecialFxMode (0..5)

enum class SpecialFxMode : int {
    None            = 0,
    Dissolve        = 1, // 3D fBM noise burn-away + molten emissive rim
    Hologram        = 2, // Fresnel rim + animated scanlines + glitch pulse
    ForceField      = 3, // Voronoi hex energy shield + Fresnel edge glow
    XRay            = 4, // View-angle Fresnel silhouette highlight
    GlassRefraction = 5  // High clear-coat + Snell dispersion Fresnel edge tint
};

struct AdvancedMaterialComponent {
    float         clearCoat              = 0.0f;  // 0..1 (Disney Clear Coat)
    float         clearCoatRoughness     = 0.08f; // 0.02..0.6
    float         sheenStrength          = 0.0f;  // 0..1 (Charlie Sheen cloth/velvet)
    float         sheenRoughness         = 0.45f; // 0.05..1.0
    glm::vec3     sheenColor             = glm::vec3(0.95f, 0.90f, 1.00f);
    float         iridescenceStrength    = 0.0f;  // 0..1 (Belcour-Barla thin-film)
    float         iridescenceThicknessNm = 420.0f;// 100..1200 nm
    float         iridescenceIOR         = 1.35f; // 1.0..2.4
    bool          pomEnabled             = false; // Tatarchuk 8-16 layer Parallax Occlusion Mapping
    float         pomScale               = 0.04f; // 0.005..0.15
    bool          triplanarEnabled       = false; // Ben Golus world-space triplanar + Whiteout normal
    float         triplanarScale         = 0.50f; // World UV tiling scale
    SpecialFxMode specialFxMode          = SpecialFxMode::None;
    float         fxParam0               = 0.35f; // Dissolve threshold / Hologram freq / Shield hex scale / XRay power / Glass IOR
    float         fxParam1               = 0.08f; // Dissolve edge width / FX intensity
    float         fxParam2               = 1.50f; // FX animation speed
    glm::vec3     fxColor                = glm::vec3(0.22f, 0.85f, 1.00f);

    bool isAnyAdvancedActive() const {
        return clearCoat > 0.005f || sheenStrength > 0.005f || iridescenceStrength > 0.005f ||
               pomEnabled || triplanarEnabled || specialFxMode != SpecialFxMode::None;
    }

    static const char* SpecialFxName(SpecialFxMode m) {
        switch (m) {
            case SpecialFxMode::Dissolve:        return "Dissolve / Burn";
            case SpecialFxMode::Hologram:        return "Hologram / Scanline";
            case SpecialFxMode::ForceField:      return "Force Field / Shield";
            case SpecialFxMode::XRay:            return "X-Ray Silhouette";
            case SpecialFxMode::GlassRefraction: return "Glass / Dispersion";
            default:                             return "None (Standard)";
        }
    }

    // CPU reference parity helpers for Fix-56 BRDF stability & energy conservation tests
    static float EvaluateCharlieSheenCPU(float ndoth, float ndotv, float ndotl, float roughness) {
        constexpr float kPi = 3.14159265359f;
        float r = (roughness < 0.05f) ? 0.05f : ((roughness > 1.0f) ? 1.0f : roughness);
        float invA = 1.0f / (r * r);
        float sin2h = std::max(1.0f - ndoth * ndoth, 0.0078125f);
        float D = (2.0f + invA) * std::pow(sin2h, invA * 0.5f) / (2.0f * kPi);
        float denom = 4.0f * (ndotl + ndotv - ndotl * ndotv) + 1e-4f;
        float V = 1.0f / std::max(denom, 1e-4f);
        return std::min(D * V, 64.0f);
    }

    static float EvaluateClearCoatCPU(float ndoth, float ndotv, float ndotl, float ccRoughness) {
        constexpr float kPi = 3.14159265359f;
        float a = std::max(ccRoughness * ccRoughness, 0.001f);
        float a2 = a * a;
        float d = (ndoth * ndoth * (a2 - 1.0f) + 1.0f);
        float D = a2 / std::max(kPi * d * d, 1e-6f);
        float k = (ccRoughness + 1.0f) * (ccRoughness + 1.0f) / 8.0f;
        float gV = ndotv / std::max(ndotv * (1.0f - k) + k, 1e-4f);
        float gL = ndotl / std::max(ndotl * (1.0f - k) + k, 1e-4f);
        float F = 0.04f + 0.96f * std::pow(1.0f - std::clamp(ndoth, 0.0f, 1.0f), 5.0f);
        float denom = 4.0f * std::max(ndotv, 1e-3f) * std::max(ndotl, 1e-3f) + 1e-4f;
        return std::min((D * gV * gL * F) / denom, 64.0f);
    }
};

struct DrawBatch {
    int      meshID        = 0;
    uint32_t firstInstance = 0;
    uint32_t instanceCount = 0;
    uint32_t firstIndex    = 0; // [FIX-25] SubMesh index offset (0 = full mesh)
    uint32_t indexCount    = 0; // [FIX-25] SubMesh index count  (0 = full mesh)
    bool     doubleSided   = false; // [FIX-36] Bind doubleSidedPipeline (VK_CULL_MODE_NONE) when true
};

// ==========================================
// 1. VERTEX STRUCT
// ==========================================
struct Vertex {
    glm::vec3  pos{};
    glm::vec3  color{1.0f, 1.0f, 1.0f};
    glm::vec3  normal{0.0f, 0.0f, 1.0f};
    glm::vec2  texCoord{0.0f, 0.0f};
    // [FIX-41] GPU Linear Blend Skinning (up to 4 bone influences per vertex; defaults to unskinned -1 / 0.0!)
    glm::ivec4 boneIndices{-1, -1, -1, -1};
    glm::vec4  boneWeights{0.0f, 0.0f, 0.0f, 0.0f};

    // [FIX] Overload == operator (Required for unordered_map)
    bool operator==(const Vertex& other) const {
        return pos == other.pos && color == other.color && 
               normal == other.normal && texCoord == other.texCoord &&
               boneIndices == other.boneIndices && boneWeights == other.boneWeights;
    }

    // Helper to tell Vulkan how to read this struct from memory
    static VkVertexInputBindingDescription getBindingDescription() {
        VkVertexInputBindingDescription bindingDescription{};
        bindingDescription.binding = 0;
        bindingDescription.stride = sizeof(Vertex);
        bindingDescription.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;
        return bindingDescription;
    }

    // [OLD CODE] 4 vertex attributes (pos, color, normal, texCoord)
    static std::array<VkVertexInputAttributeDescription, 6> getAttributeDescriptions() {
        std::array<VkVertexInputAttributeDescription, 6> attributeDescriptions{};

        // Position
        attributeDescriptions[0].binding = 0;
        attributeDescriptions[0].location = 0;
        attributeDescriptions[0].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[0].offset = offsetof(Vertex, pos);

        // Color
        attributeDescriptions[1].binding = 0;
        attributeDescriptions[1].location = 1;
        attributeDescriptions[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[1].offset = offsetof(Vertex, color);

        // Normal
        attributeDescriptions[2].binding = 0;
        attributeDescriptions[2].location = 2;
        attributeDescriptions[2].format = VK_FORMAT_R32G32B32_SFLOAT;
        attributeDescriptions[2].offset = offsetof(Vertex, normal);

        // TexCoord
        attributeDescriptions[3].binding = 0;
        attributeDescriptions[3].location = 3;
        attributeDescriptions[3].format = VK_FORMAT_R32G32_SFLOAT;
        attributeDescriptions[3].offset = offsetof(Vertex, texCoord);

        // [FIX-41] Bone Indices (ivec4)
        attributeDescriptions[4].binding = 0;
        attributeDescriptions[4].location = 4;
        attributeDescriptions[4].format = VK_FORMAT_R32G32B32A32_SINT;
        attributeDescriptions[4].offset = offsetof(Vertex, boneIndices);

        // [FIX-41] Bone Weights (vec4)
        attributeDescriptions[5].binding = 0;
        attributeDescriptions[5].location = 5;
        attributeDescriptions[5].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        attributeDescriptions[5].offset = offsetof(Vertex, boneWeights);

        return attributeDescriptions;
    }
};
static_assert(sizeof(Vertex) == 76, "Vertex with 4-bone GPU skinning must be 76 bytes");

// ==========================================
// 2. UNIFORM BUFFER OBJECT (Camera Data)
// Updated to support Animation (Time) and TAA (Previous Matrices)
// ==========================================
// NOTE: Layout is written out explicitly so it matches the GLSL std140 block
// used by gbuffer/lighting/ssao/sss shaders byte-for-byte (352 bytes).
struct CameraUBO {
    // 1. Main Matrices                                   offset
    glm::mat4 view;                                    //   0
    glm::mat4 proj;                                    //  64

    // 2. Previous Matrices (Critical for TAA / Motion Blur)
    glm::mat4 prevView;                                // 128
    glm::mat4 prevProj;                                // 192

    // 3. Position & Time Data
    glm::vec3 viewPos;                                 // 256
    float time;                                        // 268

    // 4. Extra Data
    float deltaTime;                                   // 272
    // [OLD BUG] Unused padding; now carries TAA jitter offset so gbuffer.vert outputs exact unjittered motion vectors:
    // float padding[3];                               // 276
    float jitterX;                                     // 276
    float jitterY;                                     // 280
    // [OLD CODE] float _pad3;                         // 284
    float viewportShadingMode;                         // 284 [FIX-39] 0=Flat Clay, 1=Lit Clay, 2=Textured PBR

    // 5. Global Light Data (Sun)
    glm::vec3 lightDirection;                          // 288 (direction the light travels)
    // [OLD CODE] float _pad4;                         // 300
    float debugViewMode = 0.0f;                        // 300 [FIX-64] 0=Lit, 1=Unlit, 2=Wireframe, 3=Overdraw, 4=Complexity, 5=Normals, 6=Roughness, 7=Metallic, 8=Depth, 9=SSAO
    glm::vec3 lightColor;                              // 304
    float lightIntensity;                              // 316
    
    // 6. Cluster Info
    glm::uvec4 gridDimensions;                         // 320
    glm::vec2 screenDimensions;                        // 336
    float zNear;                                       // 344
    float zFar;                                        // 348
};
static_assert(sizeof(CameraUBO) == 352, "CameraUBO must match the GLSL std140 layout");
static_assert(offsetof(CameraUBO, lightDirection) == 288, "CameraUBO layout mismatch");
static_assert(offsetof(CameraUBO, gridDimensions) == 320, "CameraUBO layout mismatch");

// ==========================================
// 3. PUSH CONSTANT (Per-Object Data)
// ==========================================
struct ObjectPushConstant {
    glm::mat4 model = glm::mat4(1.0f);
    glm::mat4 prevModel = glm::mat4(1.0f);
    alignas(16) glm::vec4 color = glm::vec4(1.0f); // Albedo color (RGBA)
    int id = -1; // Selection ID
    float metallic = 0.0f;
    float roughness = 0.5f;
    float emissive = 0.0f; // Emission strength (HDR multiplier of albedo)
};
static_assert(sizeof(ObjectPushConstant) == 160, "ObjectPushConstant must stay 160 bytes");

// ==========================================
// 4. GLOBAL LIGHTING (Sun)
// ==========================================
struct GlobalLightUBO {
    alignas(16) glm::vec3 direction; // Light direction
    alignas(16) glm::vec3 color;     // Light color
    float intensity;                 // Light intensity
};

// ==========================================
// 5. GAME OBJECT (Scene Representation)
// ==========================================
// Mesh IDs used by the engine's built-in primitive library
// [OLD CODE] enum PrimitiveMeshID : int { MESH_CUBE = 0, MESH_SPHERE = 1, MESH_CAPSULE = 2, MESH_PLANE = 3, MESH_COUNT = 4 };
enum PrimitiveMeshID : int {
    MESH_EMPTY    = -1, // Transform-only group/actor (no geometry drawn)
    MESH_CUBE     = 0,  // unit cube  [-0.5, 0.5]^3
    MESH_SPHERE   = 1,  // radius 0.5
    MESH_CAPSULE  = 2,  // radius 0.5, height 2 (along local Z)
    MESH_PLANE    = 3,  // 10 x 10 quad on local XY (Z up)
    MESH_CYLINDER = 4,  // radius 0.5, height 1.5 (along local Z)
    MESH_CONE     = 5,  // radius 0.5, height 1.4 (along local Z)
    MESH_TORUS    = 6,  // majorR 0.55, minorR 0.20 (on XY plane, Z up)
    MESH_COUNT    = 7
};

// [FIX-08 / FIX-11] Special Editor Spawn Command IDs (negative, never collide with meshID >= 0 or MESH_EMPTY = -1)
enum EditorSpawnPresetID : int {
    SPAWN_LIGHT_DIRECTIONAL = -100,
    SPAWN_LIGHT_POINT       = -101,
    SPAWN_LIGHT_SPOT        = -102,
    SPAWN_LIGHT_AREA        = -103,
    SPAWN_WATER_VOLUME      = -104,
    SPAWN_VFX_EMITTER       = -105,
    // [FIX-53] In-Game UI Designer Widget Spawn IDs
    SPAWN_UI_CANVAS         = -110,
    SPAWN_UI_TEXT           = -111,
    SPAWN_UI_BUTTON         = -112,
    SPAWN_UI_SHAPE          = -113,
    SPAWN_UI_IMAGE          = -114,
    SPAWN_UI_PROGRESS       = -115,
    // [FIX-55] Post-Process Volume Actor Spawn ID
    SPAWN_POST_PROCESS_VOL  = -116,
    // [FIX-59] Cinemachine Virtual Camera Spawn ID
    SPAWN_VIRTUAL_CAMERA    = -117,
    // [FIX-61] World Building Spawn IDs (Deferred Decal, Spline Path, Instanced Foliage Cluster)
    SPAWN_DEFERRED_DECAL    = -118,
    SPAWN_SPLINE_ACTOR      = -119,
    SPAWN_FOLIAGE_PATCH     = -120,
    SPAWN_AUDIO_REVERB_ZONE = -121,
    SPAWN_SPRITE_2D         = -122,
    SPAWN_WFC_DUNGEON       = -123,
    SPAWN_VOXEL_CAVE        = -124,
    SPAWN_PROCEDURAL_TREE   = -125,
    SPAWN_TILEMAP_2D        = -126,
    SPAWN_LIGHT_2D          = -127,
    SPAWN_SHADOW_CASTER_2D  = -128,
    SPAWN_CAMERA_2D         = -129,
    SPAWN_XPBD_CLOTH        = -130,
    SPAWN_XPBD_SOFTBODY     = -131,
    SPAWN_VEHICLE_3D        = -132,
    SPAWN_CHAR_3D_PARKOUR   = -133
};

// [PHASE 4] Real Physics Component (Jolt Physics v5.2.0)
enum class PhysicsMotionType : int {
    Static    = 0,
    Dynamic   = 1,
    Kinematic = 2
};

/* [OLD CODE] 4 primitive collider shapes before Phase D Auto-Mesh Collider:
enum class ColliderShapeType : int {
    Box      = 0,
    Sphere   = 1,
    Capsule  = 2,
    Cylinder = 3
};
*/
enum class ColliderShapeType : int {
    Box      = 0,
    Sphere   = 1,
    Capsule  = 2,
    Cylinder = 3,
    Mesh     = 4 // [PHASE D - v0.5.1] Exact Jolt MeshShape Auto-Collider for Stitched Surfaces & Terrain!
};

// [FIX-58] Jolt Physics Constraints/Joints, Auto-Generated Humanoid Ragdoll & Force Fields
enum class PhysicsJointType : int {
    Fixed            = 0,
    Hinge            = 1,
    SpringDistance   = 2,
    Configurable6DOF = 3
};

struct PhysicsJointComponent {
    bool             enabled             = false;
    PhysicsJointType type                = PhysicsJointType::Hinge;
    int              connectedActorId    = -1; // -1 = anchored to static World
    glm::vec3        anchorLocal         = glm::vec3(0.0f, 0.0f, 0.5f);
    glm::vec3        axis                = glm::vec3(0.0f, 1.0f, 0.0f); // Hinge rotation axis (world/local)
    bool             enableLimits        = true;
    float            minAngleDeg         = -60.0f;
    float            maxAngleDeg         =  60.0f;
    bool             enableMotor         = false;
    float            motorTargetVelocity = 0.0f;  // rad/s
    float            motorMaxTorque      = 25.0f; // N*m
    float            minDistance         = 0.5f;  // Spring/Distance joint min length (m)
    float            maxDistance         = 2.0f;  // Spring/Distance joint max length (m)
    float            springFrequencyHz   = 3.0f;  // Spring stiffness frequency (Hz)
    float            springDamping       = 0.35f; // Spring damping ratio [0..1]
    glm::vec3        linearLimitHalf     = glm::vec3(0.5f);  // 6DOF linear half-extents (m)
    glm::vec3        angularLimitDeg     = glm::vec3(45.0f); // 6DOF angular limits (deg)
};

struct RagdollComponent {
    bool  enabled            = false;
    bool  activeInPlay       = false; // True when ragdoll physics actively drives the skeleton
    float physicalAnimBlend  = 0.0f;  // 0=pure ragdoll, 0..1=Physical Animation Blending toward animated pose
    float totalMassKg        = 70.0f;
    float linearDamping      = 0.15f;
    float angularDamping     = 0.45f;
    float impactTriggerSpeed = 12.0f; // Auto-ragdoll if impact speed exceeds threshold (m/s)
};

enum class ForceFieldType : int {
    RadialExplosion = 0, // Outward radial blast (or inward implosion when strength < 0)
    LocalGravity    = 1, // Point gravity attractor/repulsor
    Vortex          = 2, // Tangential swirl + pull + upward lift
    DirectionalZone = 3  // Uniform directional acceleration inside radius
};

struct ForceFieldComponent {
    bool           enabled       = false;
    ForceFieldType type          = ForceFieldType::RadialExplosion;
    float          radius        = 8.0f;
    float          strength      = 35.0f;
    float          upwardLift    = 0.25f;
    bool           linearFalloff = true;
    glm::vec3      direction     = glm::vec3(0.0f, 0.0f, 1.0f);
    bool           oneShotPulse  = false; // Fires once as instantaneous radial impulse on Play start
    bool           pulseFired    = false;
};

// [FIX-61] World Building Components: Deferred Decal, Spline Mesh, Auto QEM LOD & Foliage
struct DeferredDecalComponent {
    bool      enabled      = false;
    int       shapeType    = 0;     // 0=BulletHole/Crater, 1=Cracks, 2=Mud/Scorch, 3=WarningStripe
    glm::vec3 albedoColor  = glm::vec3(0.18f, 0.16f, 0.15f);
    float     opacity      = 0.90f;
    float     roughness    = 0.72f;
    float     fadeAngleCos = 0.25f;
    int       sortOrder    = 0;
};

struct SplineComponent {
    bool                   enabled           = false;
    bool                   closedLoop        = false;
    int                    samplesPerSegment = 10;
    int                    profileType       = 0;    // 0=Road Ribbon, 1=Tube/Cable, 2=Raised Rail
    float                  width             = 2.4f;
    float                  thickness         = 0.18f;
    float                  cachedLength      = 0.0f;
    std::vector<glm::vec3> controlPoints     = {
        glm::vec3(-4.0f,  0.0f, 0.05f),
        glm::vec3(-1.5f,  2.5f, 0.05f),
        glm::vec3( 2.0f, -1.5f, 0.05f),
        glm::vec3( 5.0f,  1.5f, 0.05f)
    };
};

struct MeshLODInfo {
    bool     generated    = false;
    int      activeLevel  = 0;
    uint32_t lodTris[4]   = { 0, 0, 0, 0 }; // LOD0 (100%), LOD1 (50%), LOD2 (25%), LOD3 (10%)
    int      lodMeshId[4] = { -1, -1, -1, -1 };
};

// [FIX-63] Audio DSP Reverb Zone (Schroeder/Moorer 4 Comb + 2 AllPass) & Filter Overrides
struct AudioReverbZoneComponent {
    bool      enabled         = false;
    glm::vec3 boxHalfExtents  = glm::vec3(8.0f, 8.0f, 5.0f);
    float     wetMix          = 0.38f;    // 0..1 reverb wet send
    float     roomSize        = 0.72f;    // 0.1..0.95 comb feedback scale
    float     damping         = 0.35f;    // 0..0.95 high-frequency air absorption in comb loop
    float     lpfCutoffHz     = 18000.0f; // Ambient zone low-pass ceiling (Hz)
    float     hpfCutoffHz     = 20.0f;    // Ambient zone high-pass floor (Hz)
    int       priority        = 1;
};

// [FIX-63] Advanced AI Config (GOAP Planner + Utility AI + EQS Cover/Tactical Query)
struct AIAdvancedComponent {
    bool        enableGOAP      = false;
    bool        enableUtilityAI = false;
    bool        enableEQS       = false;
    float       eqsSearchRadius = 10.0f;
    float       eqsPrefDist     = 7.0f;
    bool        eqsPreferCover  = true;
    std::string lastPlanSummary = "Idle";
    std::string lastUtilityPick = "None";
};

// [FIX-64] 2D & 2.5D HD-2D Sprite & Flipbook Renderer Component
struct SpriteRendererComponent {
    bool        enabled      = false;
    std::string texturePath;
    glm::vec4   tint         = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f);
    glm::vec2   size         = glm::vec2(1.5f, 1.5f); // World meters (W, H)
    int         flipbookCols = 1;
    int         flipbookRows = 1;
    float       fps          = 12.0f;
    int         currentFrame = 0;
    bool        playing      = true;
    bool        loop         = true;
    bool        billboard    = true;  // true = 2.5D HD-2D camera-facing billboard; false = fixed world plane
    int         sortingLayer = 0;
    float       alphaCutoff  = 0.05f;
    bool        flipX        = false;
    bool        flipY        = false;
    float       elapsedTime  = 0.0f;

    void advanceFlipbook(float dt) {
        if (!enabled || !playing || fps <= 0.0f) return;
        int total = (std::max)(1, flipbookCols * flipbookRows);
        if (total <= 1) { currentFrame = 0; return; }
        elapsedTime += dt;
        float frameDur = 1.0f / fps;
        while (elapsedTime >= frameDur) {
            elapsedTime -= frameDur;
            if (currentFrame + 1 < total) {
                ++currentFrame;
            } else if (loop) {
                currentFrame = 0;
            } else {
                playing = false;
                break;
            }
        }
    }
};

// [FIX-77] L-Systems & Space Colonization Procedural Tree Component (Live Inspector Regeneration!)
struct ProceduralTreeComponent {
    bool     enabled           = false;
    int      algorithm         = 0;     // 0=SpaceColonization (Runions 2007), 1=LSystem (Lindenmayer 1968)
    int      species           = 0;     // 0=Oak, 1=AlpinePine, 2=AutumnMaple, 3=SakuraBloom
    uint32_t seed              = 7701u;
    float    height            = 7.5f;  // Tree height in meters (+Z)
    float    crownRadius       = 3.0f;  // Crown envelope radius (m)
    int      attractorCount    = 120;   // Space Colonization attraction points (40..300)
    int      lsystemIterations = 3;     // L-System rewrite depth (2..4)
    float    branchAngleDeg    = 26.0f; // 3D turtle branching angle (deg)
    float    pipeExponent      = 2.2f;  // Da Vinci Pipe Model exponent n (~2.2)
    bool     includeLeaves     = true;
    int      lastBranchCount   = 0;
    int      lastLeafClusters  = 0;
    int      dedicatedMeshSlot = -1;    // Recycled per-actor GPU Model slot (0 VRAM leak on live edits!)
    bool     dirty             = false; // True triggers live GPU mesh rebuild next frame
};

// [FIX-78] 2D Tilemap & 47-Tile Blob Auto-Tiling Component (Rectangular / Isometric / Hexagonal)
struct Tilemap2DComponent {
    bool                 enabled         = false;
    int                  gridMode        = 0;     // 0=Rectangular, 1=Isometric, 2=Hexagonal (Pointy-Top)
    int                  width           = 12;    // Columns (4..32)
    int                  height          = 12;    // Rows (4..32)
    float                tileWidth       = 1.25f; // World meters per tile X
    float                tileHeight      = 1.25f; // World meters per tile Y
    int                  sortingLayer    = -1;    // Render behind characters/sprites by default
    bool                 flatOnGround    = true;  // True = horizontal XY ground plane (Z-up), False = upright XZ 2D plane
    bool                 matchSameType   = true;  // Auto-tile connects matching terrain IDs
    int                  activeBrushTile = 2;     // Inspector Paint Brush (0=Erase, 1=Stone, 2=Grass, 3=Water, 4=Gold)
    std::vector<uint8_t> cells;                   // Flat row-major grid [row * width + col]

    void ensureSize() {
        const size_t need = static_cast<size_t>((std::max)(1, width) * (std::max)(1, height));
        if (cells.size() != need) {
            cells.assign(need, 0u);
        }
    }
};

// [FIX-79] 2D Physics RigidBody2D & Collider Component (Box2D / Circle2D / Capsule2D + One-Way Platform!)
struct RigidBody2DComponent {
    bool      enabled           = false;
    int       bodyType          = 0;     // 0=Static, 1=Dynamic, 2=Kinematic
    int       shape             = 0;     // 0=Box2D, 1=Circle2D, 2=Capsule2D
    glm::vec2 halfExtents       = glm::vec2(0.75f, 0.25f);
    float     radius            = 0.50f;
    float     capsuleHalfHeight = 0.45f;
    float     mass              = 1.0f;
    float     gravityScale      = 1.0f;
    float     restitution       = 0.15f;
    float     friction          = 0.60f;
    bool      isOneWayPlatform  = false; // Pass from below (vy > 0), land solid from above (vy <= 0)!
    bool      isTrigger         = false;
    glm::vec2 velocity          = glm::vec2(0.0f);
};

// [FIX-79] 2D Platformer Character Controller Component (Coyote Time, Jump Buffer, Variable Jump, Slopes!)
struct CharacterController2DComponent {
    bool      enabled           = false;
    float     radius            = 0.35f;
    float     capsuleHalfHeight = 0.45f;
    float     moveSpeed         = 7.0f;
    float     jumpSpeed         = 11.5f;
    float     gravity           = -26.0f;
    float     coyoteTimeSec     = 0.10f; // 100 ms grace period after stepping off ledge
    float     jumpBufferSec     = 0.12f; // 120 ms pre-landing jump buffer
    float     jumpCutMultiplier = 0.45f; // Variable jump cut on early release
    float     maxSlopeDeg       = 46.0f;
    bool      isGrounded        = false;
    float     timeSinceGrounded = 10.0f;
    float     jumpBufferTimer   = 0.0f;
    glm::vec2 velocity          = glm::vec2(0.0f);
};

// [FIX-80] 2D Dynamic Light (Point / Spot / Global) + Visibility Polygon Shadows & Fog of War
struct Light2DComponent {
    bool      enabled        = false;
    int       lightType      = 0;     // 0=Point, 1=Spot, 2=Global
    glm::vec3 color          = glm::vec3(1.0f, 0.88f, 0.58f);
    float     intensity      = 1.4f;
    float     radius         = 8.0f;
    float     spotAngleDeg   = 0.0f;  // World XY direction angle (degrees) for Spot Light
    float     spotConeDeg    = 65.0f; // Full cone angle (degrees) for Spot Light
    float     softness       = 0.25f;
    bool      enableFogOfWar = true;
};

// [FIX-80] 2D Shadow Caster Occluder Box (generates 4 wall segments for Amit Patel Visibility Polygon)
struct ShadowCaster2DComponent {
    bool      enabled     = false;
    glm::vec2 halfExtents = glm::vec2(1.2f, 0.25f);
};

// [FIX-81] 2D Pixel-Perfect Camera, Room Confining & Hitstop Component
struct Camera2DComponent {
    bool      enabled          = false;
    bool      pixelPerfectSnap = true;
    float     pixelsPerUnit    = 16.0f; // PPU grid (8..64 px/m)
    float     orthoSize        = 8.0f;  // Half-height in world units
    bool      confineToRoom    = false;
    glm::vec2 roomMin          = glm::vec2(-20.0f, -12.0f);
    glm::vec2 roomMax          = glm::vec2( 20.0f,  12.0f);
    float     followSmooth     = 0.12f;
    int       followTargetId   = -1;
};

// [FIX-81] 2D Multi-Layer Parallax Scrolling Component
struct ParallaxLayer2DComponent {
    bool      enabled        = false;
    float     parallaxFactor = 0.25f; // 0.0 = Distant Sky (fixed on screen), 1.0 = Foreground (1:1 world)
    glm::vec2 baseOrigin     = glm::vec2(0.0f);
    bool      originCaptured = false;
};

// [FIX-84] XPBD Cloth, Rope & Volume-Preserving Soft Body Component
struct XPBDComponent {
    bool  enabled           = false;
    int   mode              = 0;      // 0=Cloth (Grid), 1=Rope (Chain), 2=SoftBody (Tetrahedral Box)
    int   gridX             = 16;     // Cloth columns / Rope segments / SoftBody nx
    int   gridY             = 16;     // Cloth rows / SoftBody ny
    float width             = 3.0f;   // Cloth width or Rope length (m)
    float height            = 3.0f;   // Cloth height (m)
    float stretchCompliance = 0.0f;   // 0 = stiff inextensible cloth/rope
    float bendCompliance    = 0.005f; // Dihedral bending softness
    float volumeCompliance  = 0.0f;   // SoftBody tetrahedral volume preservation
    float damping           = 0.02f;
    float windInfluence     = 0.65f;  // Coupling multiplier to WindSystem
    bool  pinTopCorners     = true;
    bool  verticalCurtain   = false;
    int   dedicatedMeshSlot = -1;     // Recycled GPU Model slot (0 VRAM leak!)
    bool  dirtyRebuild      = true;   // True rebuilds initial XPBD topology next frame
};

// [FIX-87] 3D Raycast Vehicle Physics Component (Pacejka Magic Formula + Ackermann + 4-Wheel Suspension)
struct VehicleComponent {
    bool  enabled             = false;
    float massKg              = 1350.0f;
    float wheelbase           = 2.70f;
    float trackWidth          = 1.65f;
    float wheelRadius         = 0.36f;
    float suspensionRestLen   = 0.42f;
    float suspensionStiffness = 38000.0f;
    float suspensionDamping   = 4800.0f;
    float peakTorqueNm        = 520.0f;
    float maxSteerDeg         = 34.0f;
    float pacejkaB            = 10.0f;
    float pacejkaC            = 1.90f;
    float pacejkaD            = 1.15f;
    float pacejkaE            = 0.97f;
    bool  absEnabled          = true;
    bool  allWheelDrive       = true;
    // Live runtime telemetry
    float liveSpeedMs         = 0.0f;
    float liveRpm             = 1000.0f;
    int   liveGear            = 1;
    int   liveGroundedWheels  = 0;
};

// [FIX-88] 3D Kinematic Character Controller Component (Collide-and-Slide, Step-Up, Slope Limit, Moving Platforms, Parkour Vault)
struct CharacterController3DComponent {
    bool     enabled            = false;
    float    capsuleRadius      = 0.35f;
    float    capsuleHeight      = 1.80f;
    float    moveSpeed          = 5.50f;
    float    sprintSpeed        = 8.50f;
    float    jumpSpeed          = 7.20f;
    float    gravity            = -20.0f;
    float    stepOffset         = 0.40f;
    float    maxSlopeDeg        = 45.0f;
    bool     enableParkourVault = true;
    float    vaultMinHeight     = 0.45f;
    float    vaultMaxHeight     = 1.45f;
    // Live runtime telemetry
    bool     liveGrounded       = false;
    bool     liveVaulting       = false;
    float    liveSlopeDeg       = 0.0f;
    float    liveSpeedMs        = 0.0f;
    uint32_t liveStepsClimbed   = 0;
    uint32_t liveVaultCount     = 0;
};

// [FIX-89] Gameplay Ability System (GAS) & Combat Hurtbox Component
struct GASComponent {
    bool        enabled          = false;
    float       hp               = 100.0f;
    float       maxHp            = 100.0f;
    float       mp               = 100.0f;
    float       maxMp            = 100.0f;
    float       stamina          = 100.0f;
    float       maxStamina       = 100.0f;
    float       armor            = 0.0f;
    float       attackPower      = 25.0f;
    bool        stunned          = false; // Grants/removes "Status.Stunned" tag
    bool        enableHurtboxes  = true;  // Generates Head(2.0x)/Body(1.0x)/Limb(0.75x) hurtboxes
    float       liveFireballCd   = 0.0f;
    std::string pendingAbility;           // Triggered from Inspector quick-cast button
    bool        pendingReset     = false;
    std::string lastStatusMsg;
};

// [FIX-90] RPG Inventory, Equipment, Weighted Loot, Quest DAG & Branching Dialogue Component
struct RPGProfileComponent {
    bool        enabled          = false;
    int         maxSlots         = 24;
    float       maxWeight        = 120.0f;
    // Live runtime telemetry
    int         liveUsedSlots    = 0;
    int         livePotionCount  = 0;
    float       liveWeight       = 0.0f;
    std::string liveQuestHud;
    std::string lastRpgEvent;
    int         pendingAction    = 0; // 1=Add25Potions, 2=RollLoot, 3=DialogueAcceptQuest, 4=AdvanceObjective
};

// [FIX-92] In-Engine 3D Mesh Editor (Object <-> Edit Mode) & Non-Destructive Modifier Stack
struct MeshModifierStackComponent {
    bool      enabled           = false;
    bool      editMode          = false; // True = Edit Mode sub-object actions active
    int       selectedFaceIdx   = 0;
    // Non-Destructive Modifiers (Evaluated in order: Solidify -> Mirror -> Array -> Subdivision)
    bool      enableSolidify    = false;
    float     solidifyThickness = 0.15f;
    bool      enableMirror      = false;
    bool      mirrorX           = true;
    bool      mirrorY           = false;
    bool      mirrorZ           = false;
    glm::vec3 mirrorOffset      = glm::vec3(0.0f);
    bool      enableArray       = false;
    int       arrayCount        = 3;
    glm::vec3 arrayOffset       = glm::vec3(1.35f, 0.0f, 0.0f);
    bool      enableSubdivision = false;
    int       subdivLevels      = 1;
    float     subdivSmooth      = 0.50f;
    // Runtime GPU slot management (0 VRAM leak!)
    int       sourceBaseMeshID  = -1;
    int       dedicatedMeshSlot = -1;
    bool      dirty             = false;
    int       pendingOp         = 0; // 1=ApplyTransform, 2=OriginGeom, 3=OriginCoM, 4=OriginWorld, 5=SmoothNorm, 6=FlatNorm, 7=DelFace, 8=SeparateLoose
    int       liveVertCount     = 0;
    int       liveTriCount      = 0;
    std::string lastOpMsg;
};

// [PHASE D - v0.5.1-alpha] Smart Surface Tag (Ground / Water / Wall Auto-Stitch, Hidden-Face Culling & Auto-Collider)
enum class SurfaceTagType : int {
    None   = 0,
    Ground = 1, // Solid stitched ground/platform -> hidden faces culled + smart bridges + unified Jolt MeshShape collider
    Water  = 2, // Connected water body -> hidden faces culled + auto RT reflection + Jolt Sensor trigger volume
    Wall   = 3  // Modular architectural wall/cliff -> hidden faces culled + unified solid Jolt MeshShape collider
};

struct SurfaceTagComponent {
    SurfaceTagType tag              = SurfaceTagType::None;
    int            groupId          = 0;     // Actors sharing (tag, groupId) auto-connect & stitch together
    bool           autoStitch       = true;  // Automatically merge touching/nearby blocks & cull hidden faces
    bool           autoCollider     = true;  // Automatically generate seam-free Jolt MeshShape collider
    float          stitchTolerance  = 0.35f; // Max gap distance (m) bridged automatically between neighbors
    bool           isGeneratedChunk = false; // True on generated stitched chunk actor
    bool           hiddenByStitch   = false; // True on source tile actor currently merged (non-destructive!)
    std::string    materialTag      = "Stone"; // [PHASE H] Footstep sound material ("Stone", "Grass", "Water", "Wood")
};

// [PHASE F - v0.7.0-alpha] Camera-Ray Visibility Binary Wind & Aerodynamics Component
enum class WindMaterialType : int {
    None  = 0,
    Grass = 1, // High-frequency sway & bend along wind vector
    Leaf  = 2, // Leaf flutter & gust torsion
    Hair  = 3, // Flowing directional hair strand sway
    Cloth = 4, // Flag/cloth wave ripple & billow
    Dust  = 5, // Lightweight aerodynamic drift & vortex swirl
    Rigid = 6  // Rigid aerodynamic body (receives real Jolt Drag + Lift forces!)
};

struct WindAffectedComponent {
    bool             enabled          = false;
    WindMaterialType materialType     = WindMaterialType::Grass;
    float            flexibility      = 0.75f; // 0..2 bend/flutter amplitude
    float            stiffness        = 0.45f; // Spring return stiffness
    float            dragCoeff        = 0.85f; // Aerodynamic Cd (0.1 streamlined .. 2.0 parachute)
    float            liftCoeff        = 0.25f; // Aerodynamic Cl (upward lift under crosswind)
    float            surfaceArea      = 1.0f;  // Cross-sectional area A (m^2)
    bool             sleepOffCamera   = true;  // Compress to 16B binary sleep & skip render outside camera ray!
    bool             awakeByCamRay    = false; // Runtime live state: hit by camera visibility ray
    bool             hasRestTransform = false;
    glm::mat4        restModel        = glm::mat4(1.0f);
    glm::vec3        lastDragForce    = glm::vec3(0.0f); // For 3D Wind Tunnel aerodynamic debug vectors!
    glm::vec3        lastLiftForce    = glm::vec3(0.0f);
};

// [PHASE G - v0.7.1-alpha] Built-In Water Physics (Gerstner Waves, Archimedes Buoyancy & Auto-Splash)
struct WaterVolumeComponent {
    bool      enabled         = false;
    float     density         = 1000.0f; // Fluid density kg/m^3 (1000 fresh water, 1025 ocean)
    float     waveAmplitude   = 0.28f;   // Gerstner wave amplitude (meters)
    float     waveLength      = 7.5f;    // Primary wavelength (meters)
    float     waveSpeed       = 1.6f;    // Wave phase velocity multiplier
    float     waveSteepness   = 0.35f;   // Gerstner trochoid steepness
    float     waterDrag       = 2.6f;    // Linear hydrodynamic drag
    float     angularDrag     = 3.2f;    // Rotational damping in water
    glm::vec2 flowVelocity    = glm::vec2(0.8f, 0.2f); // Current flow (m/s)
    bool      autoSplashVFX   = true;    // Automatically spawn GPU VFX splash burst on entry
    bool      autoSplashAudio = true;    // Automatically trigger 3D spatial splash SFX on entry
};

struct BuoyancyComponent {
    bool  enabled        = true;  // Dynamic rigidbodies automatically float/sink when entering WaterVolume!
    float buoyancyFactor = 1.45f; // <1.0 sinks (stone/iron), 1.0 neutral, 1.3..2.5 floats (wood/boat)
    bool  multiPointHull = true;  // 8-corner hull buoyancy sampling for authentic wave pitch & roll!
    bool  inWater        = false; // Runtime telemetry: currently submerged
    float submergedRatio = 0.0f;  // Runtime telemetry: 0..1 fraction submerged
    float splashCooldown = 0.0f;  // Prevents rapid re-splash spam
};

// [PHASE H - v0.8.0-alpha] Skeleton / Rigging ("Humanoid" / "Lifeform"), Smart Root Auto-Partition,
// FootContact Sound Detector, and SpringBone Hair/Cloth Wind Integration
enum class RigArchetype : int {
    None              = 0,
    Humanoid          = 1, // Unity/Unreal-style 22-bone Humanoid rig (Hips..Head, Arms, Legs, Feet, Hair, Cloth)
    LifeformQuadruped = 2, // 4-legged Lifeform creature rig (Pelvis..Head, Tail, 4 Legs + 4 Feet)
    LifeformAvian     = 3  // Winged Lifeform rig (Body, Head, Tail, Left/Right Wings, Left/Right Feet)
};

enum class BodyPartRole : int {
    None      = 0,
    Root      = 1,
    Pelvis    = 2,
    Torso     = 3,
    Head      = 4,
    LeftArm   = 5,
    RightArm  = 6,
    LeftLeg   = 7,
    RightLeg  = 8,
    LeftFoot  = 9,
    RightFoot = 10,
    Hair      = 11,
    Cloth     = 12,
    Tail      = 13,
    Wing      = 14
};

enum class SkeletonAnimState : int {
    Idle = 0,
    Walk = 1,
    Run  = 2,
    Wave = 3
};

enum class FootSurfaceKind : int {
    Stone = 0,
    Grass = 1,
    Water = 2,
    Wood  = 3
};

// [FIX-44 / FIX-114] Per-Bone Physics Tagging (VRM SpringBone / XPBD Cloth, Hair, Skirt, Ribbon, Chest/Thigh Soft-Tissue & Body Colliders)
enum class BonePhysicsTag : uint8_t {
    None      = 0,
    Hair      = 1,
    Cloth     = 2,
    Skirt     = 3,
    Ribbon    = 4,
    SoftBody  = 5, // Chest / Bust anisotropic 3-axis soft-tissue
    Collider  = 6,
    SoftThigh = 7  // [FIX-114] Thigh / Hip / Glute soft-tissue + footstep vertical recoil
};

struct SkeletonBoneRuntime {
    std::string    name;
    int            parentBoneIndex = -1;
    BodyPartRole   role            = BodyPartRole::None;
    glm::vec3      localRestPos    = glm::vec3(0.0f);
    glm::vec3      worldPos        = glm::vec3(0.0f);
    glm::vec3      worldDir        = glm::vec3(0.0f, 0.0f, 1.0f);
    glm::mat4      bindWorldMatrix     = glm::mat4(1.0f); // [FIX-41] Model-local bind-pose bone matrix
    glm::mat4      inverseBindMatrix   = glm::mat4(1.0f); // [FIX-41] inverse(bindWorldMatrix) for GPU LBS
    glm::mat4      basePoseLocalMatrix = glm::mat4(1.0f); // [FIX-44] Clean animated/bind base pose before physics
    glm::mat4      currentLocalMatrix  = glm::mat4(1.0f); // [FIX-41] Final animated + physics model-local bone matrix
    int            boundActorId    = -1; // Child GameObject::id partitioned & driven by this bone
    bool           hasFootContact  = false;
    bool           hasSpringBone   = false;
    float          contactFlash    = 0.0f; // Brief 0..1 highlight flash when foot hits ground/water

    // [FIX-44] Per-Bone Physics Material & 120 Hz Verlet/XPBD Simulation State
    BonePhysicsTag physicsTag        = BonePhysicsTag::None;
    float          physStiffness     = 0.32f;
    float          physDamping       = 0.28f;
    float          physWindDrag      = 1.00f;
    float          physGravityWeight = 0.50f;
    float          physColliderRad   = 0.045f; // Sphere/capsule radius (m)
    glm::vec3      prevTipWorld      = glm::vec3(0.0f);
    glm::vec3      currTipWorld      = glm::vec3(0.0f);
    glm::vec3      prevHeadWorld     = glm::vec3(0.0f); // [FIX-112] Per-bone attachment velocity for in-place animations
    glm::vec3      softOffsetLocal   = glm::vec3(0.0f); // [FIX-114] Anisotropic 3-axis soft-tissue displacement (lateral X, outward Y, vertical Z) in m
    glm::vec3      softVelLocal      = glm::vec3(0.0f); // [FIX-114] Soft-tissue local velocity (m/s)
    glm::vec3      prevParentVelW    = glm::vec3(0.0f); // [FIX-114] Previous world attachment velocity for inertial acceleration
    bool           physInitialized   = false;
};

// [FIX-50] Universal 55-Slot Humanoid Avatar Configuration (Unity-Style Global Standard — Zero Game-Specific Hardcoding!)
enum class HumanoidBoneSlot : int {
    // Body (0..21) — 15 Required + 7 Optional
    Hips = 0,
    Spine,
    Chest,           // Optional
    UpperChest,      // Optional
    Neck,            // Optional
    Head,
    LeftShoulder,    // Optional
    LeftUpperArm,
    LeftLowerArm,
    LeftHand,
    RightShoulder,   // Optional
    RightUpperArm,
    RightLowerArm,
    RightHand,
    LeftUpperLeg,
    LeftLowerLeg,
    LeftFoot,
    LeftToes,        // Optional
    RightUpperLeg,
    RightLowerLeg,
    RightFoot,
    RightToes,       // Optional
    // Head Extras (22..24) — Optional
    Jaw,
    LeftEye,
    RightEye,
    // Left Hand Fingers (25..39) — Optional
    LeftThumbProximal,  LeftThumbIntermediate,  LeftThumbDistal,
    LeftIndexProximal,  LeftIndexIntermediate,  LeftIndexDistal,
    LeftMiddleProximal, LeftMiddleIntermediate, LeftMiddleDistal,
    LeftRingProximal,   LeftRingIntermediate,   LeftRingDistal,
    LeftLittleProximal, LeftLittleIntermediate, LeftLittleDistal,
    // Right Hand Fingers (40..54) — Optional
    RightThumbProximal,  RightThumbIntermediate,  RightThumbDistal,
    RightIndexProximal,  RightIndexIntermediate,  RightIndexDistal,
    RightMiddleProximal, RightMiddleIntermediate, RightMiddleDistal,
    RightRingProximal,   RightRingIntermediate,   RightRingDistal,
    RightLittleProximal, RightLittleIntermediate, RightLittleDistal,
    Count
};

constexpr int kHumanoidSlotCount = static_cast<int>(HumanoidBoneSlot::Count);

inline bool IsRequiredHumanoidSlot(HumanoidBoneSlot slot) {
    switch (slot) {
        case HumanoidBoneSlot::Hips:
        case HumanoidBoneSlot::Spine:
        case HumanoidBoneSlot::Head:
        case HumanoidBoneSlot::LeftUpperArm:
        case HumanoidBoneSlot::LeftLowerArm:
        case HumanoidBoneSlot::LeftHand:
        case HumanoidBoneSlot::RightUpperArm:
        case HumanoidBoneSlot::RightLowerArm:
        case HumanoidBoneSlot::RightHand:
        case HumanoidBoneSlot::LeftUpperLeg:
        case HumanoidBoneSlot::LeftLowerLeg:
        case HumanoidBoneSlot::LeftFoot:
        case HumanoidBoneSlot::RightUpperLeg:
        case HumanoidBoneSlot::RightLowerLeg:
        case HumanoidBoneSlot::RightFoot:
            return true;
        default:
            return false;
    }
}

inline const char* HumanoidSlotName(HumanoidBoneSlot slot) {
    static const char* kNames[kHumanoidSlotCount] = {
        "Hips", "Spine", "Chest", "Upper Chest", "Neck", "Head",
        "Left Shoulder", "Left Upper Arm", "Left Lower Arm", "Left Hand",
        "Right Shoulder", "Right Upper Arm", "Right Lower Arm", "Right Hand",
        "Left Upper Leg", "Left Lower Leg", "Left Foot", "Left Toes",
        "Right Upper Leg", "Right Lower Leg", "Right Foot", "Right Toes",
        "Jaw", "Left Eye", "Right Eye",
        "L Thumb Proximal", "L Thumb Interm.", "L Thumb Distal",
        "L Index Proximal", "L Index Interm.", "L Index Distal",
        "L Middle Proximal", "L Middle Interm.", "L Middle Distal",
        "L Ring Proximal", "L Ring Interm.", "L Ring Distal",
        "L Little Proximal", "L Little Interm.", "L Little Distal",
        "R Thumb Proximal", "R Thumb Interm.", "R Thumb Distal",
        "R Index Proximal", "R Index Interm.", "R Index Distal",
        "R Middle Proximal", "R Middle Interm.", "R Middle Distal",
        "R Ring Proximal", "R Ring Interm.", "R Ring Distal",
        "R Little Proximal", "R Little Interm.", "R Little Distal"
    };
    int idx = static_cast<int>(slot);
    return (idx >= 0 && idx < kHumanoidSlotCount) ? kNames[idx] : "Unknown";
}

// 0=Body, 1=Head, 2=Left Hand, 3=Right Hand
inline int HumanoidSlotViewSection(HumanoidBoneSlot slot) {
    int idx = static_cast<int>(slot);
    if (idx <= static_cast<int>(HumanoidBoneSlot::RightToes)) return 0;
    if (idx <= static_cast<int>(HumanoidBoneSlot::RightEye))  return 1;
    if (idx <= static_cast<int>(HumanoidBoneSlot::LeftLittleDistal)) return 2;
    return 3;
}

struct HumanoidAvatarConfig {
    bool configured = false;
    bool tposeEnforced = false;
    std::array<int, kHumanoidSlotCount>       boneIndices{};
    std::array<glm::vec3, kHumanoidSlotCount> tposeEulerOffsetsDeg{};
    std::array<glm::quat, kHumanoidSlotCount> tposeCorrectionQuat{};

    // Muscles & Settings interactive test sliders (-1..+1)
    float muscleSpineFrontBack = 0.0f;
    float muscleHeadNodTurn    = 0.0f;
    float muscleArmsDownUp     = 0.0f;
    float muscleLegsOpenClose  = 0.0f;
    float muscleFingersCurl    = 0.0f;

    HumanoidAvatarConfig() {
        boneIndices.fill(-1);
        tposeEulerOffsetsDeg.fill(glm::vec3(0.0f));
        tposeCorrectionQuat.fill(glm::quat(1.0f, 0.0f, 0.0f, 0.0f));
    }

    int getBone(HumanoidBoneSlot slot) const {
        const int idx = static_cast<int>(slot);
        return (idx >= 0 && idx < kHumanoidSlotCount) ? boneIndices[static_cast<size_t>(idx)] : -1;
    }
};

// [FIX-57] Per-Actor Animation IK Constraints (Two-Bone, FABRIK, Foot IK, Look-At IK)
struct IKConstraintConfig {
    bool      previewIKInEdit   = false; // Explicit opt-in for Edit Mode IK preview (respects Fix-48 isolation!)
    // 1. Foot IK / Ground Placement
    bool      enableFootIK      = false;
    float     footIKWeight      = 1.0f;
    float     maxPelvisDrop     = 0.35f; // Max downward pelvis shift (m) for slopes/stairs
    float     footHeightOffset  = 0.06f; // Ankle-to-sole vertical offset (m)
    // 2. Look-At / Aim IK (Head + Chest split)
    bool      enableLookAtIK    = false;
    float     lookAtWeight      = 1.0f;
    glm::vec3 lookAtTarget      = glm::vec3(0.0f, 3.0f, 1.5f);
    float     lookAtMaxYawDeg   = 70.0f;
    float     lookAtMaxPitchDeg = 40.0f;
    float     lookAtChestShare  = 0.35f;
    // 3. Hand Two-Bone Analytical IK (Right Hand + Pole Vector)
    bool      enableHandIK      = false;
    float     rightHandWeight   = 1.0f;
    glm::vec3 rightHandTarget   = glm::vec3(0.45f, 0.45f, 1.25f);
    glm::vec3 rightHandPole     = glm::vec3(0.55f, -0.80f, 1.05f);
    // 4. Generic N-Bone FABRIK Chain (Tail / Tentacle / Robotic Arm / Spine)
    bool      enableFabrik      = false;
    int       fabrikRootBone    = -1;
    int       fabrikTipBone     = -1;
    float     fabrikWeight      = 1.0f;
    float     fabrikConeDeg     = 45.0f;
    glm::vec3 fabrikTarget      = glm::vec3(0.0f, 1.0f, 1.5f);
};

// [FIX-119] Relaxed & Subtle Secondary Physics Feel Presets (Default = Relaxed!)
enum class PhysicsFeelPreset : int {
    Off     = 0, // 0%   — Pure authored/imported animation only
    Relaxed = 1, // 55%  — Subtle, gentle & animation-faithful (Default!)
    Natural = 2, // 78%  — Balanced anime/AAA secondary motion
    Dynamic = 3  // 100% — Full expressive flow for storm/cutscenes
};

struct SkeletonRootComponent {
    bool              enabled          = false;
    RigArchetype      archetype        = RigArchetype::Humanoid;
    SkeletonAnimState animState        = SkeletonAnimState::Walk;
    float             heightMeters     = 1.80f; // Character stature (Z-up)
    float             moveSpeed        = 1.85f; // Autonomous locomotion speed (m/s) when autoWalk is enabled
    bool              autoWalk         = false; // Walks forward/patrols along patrolAxis in Play Mode
    float             patrolMinX       = -10.0f;
    float             patrolMaxX       =  12.0f;
    float             patrolDir        =   1.0f;
    bool              showSkeletonInVP = true;  // Render live 3D Unity/Unreal bone overlay in Viewport
    bool              autoPartitioned  = false; // True once Smart Root Auto-Partition has mapped/built body parts
    int               selectedBoneIdx  = -1;    // Clicked bone in Viewport or Skeleton Studio
    float             gaitPhase        = 0.0f;  // Runtime locomotion phase (radians)
    bool              hasActivePoseOverride = false; // [FIX-41] True when animation/physics overrides bind pose
    bool              enableBonePhysics     = true;  // [FIX-44] Enables 120Hz VRM SpringBone/XPBD solver
    bool              previewPhysicsInEdit  = false; // [FIX-44] Run hair/cloth/skirt physics live in Edit Mode
    bool              useDualQuatSkinning   = false; // [FIX-93] GPU Dual Quaternion Skinning (volume-preserving twist!)
    PhysicsFeelPreset physicsFeelPreset     = PhysicsFeelPreset::Relaxed; // [FIX-119] Default: subtle & animation-faithful!
    float             physicsIntensity      = 0.55f; // [FIX-119] 0.0..1.0 Master secondary physics intensity multiplier
    bool              enableChestSoftTissue = true;  // [FIX-114] Anisotropic 3-axis bust/chest soft-tissue spring-damper
    bool              enableThighSoftTissue = true;  // [FIX-114] Thigh/hip/glute soft-tissue + footstep vertical recoil
    float             softTissueSoftness    = 0.90f; // [FIX-114 / FIX-119] 0.25..2.0 (inversely scales anisotropic spring stiffness)
    float             softTissueDamping     = 1.12f; // [FIX-114 / FIX-119] 0.40..2.0 (scales critical damping ratio zeta)
    float             softTissueMaxTravelMm = 10.5f; // [FIX-114 / FIX-119] 4..28 mm ellipsoidal max vertical travel (relaxed default!)
    float             prevPelvisVelZ        = 0.0f;  // [FIX-114] Footstep vertical landing deceleration detector
    bool              hasPrevPelvisVelZ     = false; // [FIX-114]
    glm::vec3         prevRootWorldPos      = glm::vec3(0.0f); // [FIX-44] Root translational inertia reference
    bool              hasPrevRootPos        = false; // [FIX-44]
    float             physAccumSec          = 0.0f;  // [FIX-44] Fixed-step 120Hz accumulator
    std::vector<SkeletonBoneRuntime> bones;
    std::vector<glm::mat4>           skinMatrices;   // [FIX-41] GPU LBS palette (currentLocalMatrix * inverseBindMatrix)
    HumanoidAvatarConfig             humanoidAvatar; // [FIX-50] Universal Unity-Style Avatar Mapping & T-Pose Calibration
    IKConstraintConfig               ikConfig{};     // [FIX-57] Foot IK, Look-At IK, Hand Two-Bone IK & FABRIK Chain
    std::vector<float>               morphWeights;   // [FIX-57] Per-blendshape weights [0..1] (Facial/Lip-sync)
    std::vector<std::string>         morphNames;     // [FIX-57] Cached morph target names synced from Model
};

struct FootContactComponent {
    bool            enabled          = false;
    bool            isLeftFoot       = true;
    float           triggerHeight    = 0.14f; // Distance to ground/water surface to register touchdown (m)
    float           cooldownSec      = 0.24f; // Minimum time between consecutive footsteps
    float           volume           = 0.85f;
    bool            playSpatial3D    = true;
    FootSurfaceKind lastSurface      = FootSurfaceKind::Stone;
    bool            wasGrounded      = true;
    float           cooldownTimer    = 0.0f;
    uint32_t        stepCount        = 0;
    glm::vec3       lastContactPos   = glm::vec3(0.0f);
};

struct SpringBoneComponent {
    bool      enabled          = false;
    BodyPartRole partRole      = BodyPartRole::Hair; // Hair, Cloth, Tail
    float     stiffness        = 24.0f;  // Spring return stiffness
    float     damping          = 5.5f;   // Velocity damping
    float     windInfluence    = 1.15f;  // Coupling multiplier to Phase F WindSystem!
    float     gravityWeight    = 0.45f;  // Downward drape (-Z)
    float     maxAngleDeg      = 58.0f;  // Max deflection clamp
    glm::vec3 tipOffset        = glm::vec3(0.0f); // Runtime damped displacement vector
    glm::vec3 tipVelocity      = glm::vec3(0.0f); // Runtime velocity
    float     currentAngleDeg  = 0.0f;            // Live sway angle for HUD/telemetry
};

// [PHASE I - v0.9.0-alpha] Built-In Object AI (AIAgentComponent, Async NavGrid A* Pathfinding, RVO & Perception)
enum class AIBehaviorMode : int {
    Idle   = 0,
    Patrol = 1, // Walks back & forth between homePosition and patrolPointB via A* NavGrid
    Chase  = 2, // Actively pursues targetActorId (or nearest AI Target Beacon) via async A*
    Flee   = 3, // Evades away from target when inside vision/hearing perception range
    Guard  = 4, // Holds homePosition; switches to Chase when target enters Vision FOV or Hearing!
    Wander = 5  // Continuously picks reachable NavGrid waypoints across the map
};

enum class AIStateRuntime : int {
    Idle      = 0,
    Patrolling = 1,
    Chasing   = 2,
    Fleeing   = 3,
    Searching = 4,
    Arrived   = 5
};

struct AIAgentComponent {
    bool           enabled           = false;
    AIBehaviorMode mode              = AIBehaviorMode::Patrol;
    float          moveSpeed         = 3.2f;   // Meters/sec
    float          turnSpeedDeg      = 360.0f; // Degrees/sec
    float          agentRadius       = 0.45f;  // RVO collision avoidance radius (m)
    float          visionRange       = 14.0f;  // Vision FOV cone distance (m)
    float          visionFovDeg      = 110.0f; // Vision cone full angle (degrees)
    float          hearingRange      = 6.5f;   // Omnidirectional hearing radius (m)
    int            targetActorId     = -1;     // -1 = auto-target AI_Target actor
    bool           isAITarget        = false;  // Marks an actor as a detectable Player/Target beacon for AI agents
    glm::vec3      homePosition      = glm::vec3(0.0f);
    glm::vec3      patrolPointB      = glm::vec3(8.0f, 0.0f, 0.0f);
    bool           hasHome           = false;
    bool           patrolGoingToB    = true;
    bool           showDebugPath     = true;

    // Live Runtime State (updated by AINavSystem)
    AIStateRuntime activeState       = AIStateRuntime::Idle;
    bool           seesTarget        = false;
    bool           hearsTarget       = false;
    float          distToTarget      = 999.0f;
    float          repathTimer       = 0.0f;
    bool           pathPending       = false;
    uint32_t       waypointsReached  = 0;
    glm::vec3      velocity          = glm::vec3(0.0f);
    glm::vec3      currentGoal       = glm::vec3(0.0f);
    int            currentWaypoint   = 0;
    std::vector<glm::vec3> currentPath;

    // [PHASE J - v1.0.0-RC] Pure On-Device ML Policy & Behavior Tree Binding (Zero Prompting / Zero Deploy!)
    bool           useBehaviorTreeML = false; // Drives AI decisions via Behavior Tree + CogentML .cml Policy
    float          agentHealth       = 1.0f;  // Normalized 0..1 HP fed into ML Tactical Policy
    int            lastMLAction      = 0;     // 0=Patrol, 1=Chase, 2=Flee, 3=Guard
    float          lastMLConfidence  = 0.0f;  // Softmax confidence 0..1

    // [FIX-31] Per-AI-Agent NavMesh Sector & Area Permission Masks (bit i = Sector i / NavAreaType i allowed)
    uint32_t       allowedSectorMask = 0xFFFFFFFFu; // Bitmask over up to 32 auto-grid NavSectors (e.g. 4x4 = bits 0..15)
    uint16_t       allowedAreaMask   = 0xFFFFu;     // Bitmask over NavAreaType values (bit 1=Walkable, 3=Road, 4=Water, 5=Jump, 6=Hazard...)
};

struct PhysicsComponent {
    bool              enabled        = true;
    PhysicsMotionType motionType     = PhysicsMotionType::Dynamic;
    ColliderShapeType shapeType      = ColliderShapeType::Box;
    float             mass           = 1.0f;
    float             friction       = 0.60f;
    float             restitution    = 0.45f;
    float             linearDamping  = 0.05f;
    float             angularDamping = 0.05f;
    float             gravityFactor  = 1.0f;
    bool              isSensor       = false;
    bool              lockRotation   = false;
    bool              enableCCD      = true;  // [FIX-112] Jolt LinearCast Continuous Collision Detection (zero tunneling!)
};

// [PHASE 8] 3D Spatial Audio Source Component (miniaudio)
// [OLD CODE] enum class AudioBusType : int { Master = 0, SFX = 1, Music = 2, UI = 3 };
enum class AudioBusType : int {
    Master  = 0,
    SFX     = 1,
    Music   = 2,
    UI      = 3,
    Ambient = 4
};

// [FIX-12 / FIX-35] Per-Actor GPU Compute VFX Particle Emitter Component (Custom Sprite + Dual Blend + Depth Test)
struct VFXEmitterComponent {
    bool      enabled         = false;
    int       presetId        = 0;       // 0=Gold Sparks, 1=Ember Fire, 2=Arcane Portal, 3=Heavy Smoke, 4=Cyber Snow
    int       particleCount   = 4096;    // 256..65536
    int       emitterShape    = 0;       // [FIX-35] 0=Sphere, 1=Point, 2=Cone, 3=Box, 4=Ring
    float     emitRadius      = 0.30f;
    float     coneAngleDeg    = 28.0f;   // [FIX-35] Used when emitterShape == 2 (Cone)
    float     boxHeight       = 1.0f;    // [FIX-35] Used when emitterShape == 3 (Box)
    glm::vec3 baseVelocity    = glm::vec3(0.0f, 0.0f, 3.8f); // [FIX-35]
    float     velocitySpread  = 2.6f;
    float     gravityZ        = -5.2f;
    float     drag            = 0.45f;   // [FIX-35]
    float     swirlStrength   = 2.2f;
    float     turbulence      = 1.6f;    // [FIX-35]
    float     floorBounce     = 0.55f;   // [FIX-35]
    float     startSize       = 0.065f;
    float     endSize         = 0.014f;
    float     minLife         = 0.8f;    // [FIX-35]
    float     maxLife         = 2.4f;    // [FIX-35]
    glm::vec3 startColor      = glm::vec3(1.00f, 0.84f, 0.32f);
    glm::vec3 midColor        = glm::vec3(1.00f, 0.62f, 0.18f); // [FIX-35] 3-stop Color-over-Life
    glm::vec3 endColor        = glm::vec3(0.92f, 0.36f, 0.08f);
    float     hdrBloomBoost   = 3.0f;
    float     rotationSpeed   = 1.2f;    // [FIX-35] Billboard spin rad/sec
    int       blendMode       = 0;       // [FIX-35] 0=Additive HDR, 1=Alpha Blend
    bool      depthTest       = true;    // [FIX-35] Occlude behind opaque GBuffer geometry
    float     softDepthFade   = 0.35f;   // [FIX-35] Soft particle intersection fade distance (m)
    int       flipbookCols    = 1;       // [FIX-35] Sprite sheet columns (1..16)
    int       flipbookRows    = 1;       // [FIX-35] Sprite sheet rows (1..16)
    float     flipbookSpeed   = 1.0f;    // [FIX-35] Flipbook playback cycles over life
    std::string customTexturePath;       // [FIX-35] Optional imported PNG/JPG/TGA particle sprite
    bool      previewInEditor = true;
    bool      burstRequested  = false;
    bool      dirty           = false;   // [FIX-35] True when edited from Inspector -> syncs to VFXSystem once without fighting VFX Studio
};

struct AudioSourceComponent {
    bool         enabled     = false;
    std::string  clipPath;
    std::string  eventName;   // [FIX-29] Optional linked AudioEventCue name from Audio Bank
    AudioBusType bus         = AudioBusType::SFX;
    float        volume      = 0.85f;
    float        pitch       = 1.0f;
    bool         loop        = true;
    bool         playOnAwake = true;
    bool         spatial3D   = true;
    float        minDistance = 1.5f;
    float        maxDistance = 18.0f;
};

// [FIX-30] Recast-Style NavMesh Area Tags (per-GameObject traversal classification & path cost)
enum class NavAreaType : uint8_t {
    Auto        = 0, // Auto-classified by heightfield (stepHeight / agentHeight / maxSlopeDeg / SurfaceTag)
    Walkable    = 1, // Explicit Walkable Floor / Platform (cost 1.0)
    NotWalkable = 2, // Explicit Solid Wall / Blocker (unwalkable)
    Road        = 3, // Preferred Road / Corridor (cost 0.6)
    Water       = 4, // Shallow Water (cost 3.5)
    Jump        = 5, // Jump / Climbable Link Zone (cost 1.8)
    Hazard      = 6, // Danger / Lava / Trap (cost 8.0 — AI actively routes around!)
    CustomA     = 7, // Custom Area A (cost 1.2)
    CustomB     = 8  // Custom Area B (cost 2.5)
};

inline const char* NavAreaTypeName(NavAreaType a) {
    switch (a) {
        case NavAreaType::Auto:        return "Auto (Geometry)";
        case NavAreaType::Walkable:    return "Walkable (1.0x)";
        case NavAreaType::NotWalkable: return "Not Walkable (Wall)";
        case NavAreaType::Road:        return "Road (0.6x Fast)";
        case NavAreaType::Water:       return "Water (3.5x Slow)";
        case NavAreaType::Jump:        return "Jump Zone (1.8x)";
        case NavAreaType::Hazard:      return "Hazard (8.0x Avoid)";
        case NavAreaType::CustomA:     return "Custom A (1.2x)";
        case NavAreaType::CustomB:     return "Custom B (2.5x)";
        default:                       return "Auto (Geometry)";
    }
}

inline float NavAreaDefaultCost(NavAreaType a) {
    switch (a) {
        case NavAreaType::Road:    return 0.6f;
        case NavAreaType::Water:   return 3.5f;
        case NavAreaType::Jump:    return 1.8f;
        case NavAreaType::Hazard:  return 8.0f;
        case NavAreaType::CustomA: return 1.2f;
        case NavAreaType::CustomB: return 2.5f;
        default:                   return 1.0f;
    }
}

struct GameObject {
    uint64_t uuid = Cogent::Core::GenerateUUID(); // Globally unique persistent Actor ID (Save/Anim/Blueprint/Collab)
    std::string name;                         // Name of the object (for editor)
    std::string tag = "Untagged";             // [FIX-18] Unity-style Actor Tag (Untagged, Player, Character, Enemy, NPC, Environment, Custom)
    uint8_t layer = 0;                        // [FIX-23] 32-Bit Engine Layer Index (0..31: 0=Default, 2=Ignore Raycast, 3=Ground, 4=Water, 6=Player, 7=Enemy...)
    NavAreaType navArea = NavAreaType::Auto;  // [FIX-30] Recast-Style NavMesh Area Tag (Auto, Walkable, NotWalkable, Road, Water, Jump, Hazard...)
    glm::mat4 model = glm::mat4(1.0f);        // World-space transform model
    glm::mat4 localModel = glm::mat4(1.0f);   // Local-space transform (relative to parentId if >= 0)
    glm::mat4 prevModel = glm::mat4(1.0f);    // Previous world transform model for Motion Vectors
    glm::vec4 color = glm::vec4(1.0f);        // Albedo color
    int id = -1;                              // Unique ID for picking
    int parentId = -1;                        // Scene Hierarchy parent object ID (-1 = root)
    int meshID = MESH_CUBE;                   // Mesh type (see PrimitiveMeshID or AssetRegistry MeshHandle)
    uint32_t materialID = 0;                  // AssetRegistry MaterialHandle (0 = Default PBR Material)
    std::string meshAssetPath;                // Imported .fbx/.gltf/.glb/.obj source path (empty for built-in primitives)
    std::string albedoTexPath;                // Imported texture path for SceneSerializer persistence
    
    // PBR Properties
    float metallic = 0.0f;
    float roughness = 0.5f;
    float emissive = 0.0f;                    // Self-illumination strength

    // [OLD CODE] Point-only light component:
    // bool isLight = false;
    // glm::vec3 lightColor = glm::vec3(1.0f);
    // float lightIntensity = 20.0f;
    // float lightRange = 8.0f;

    // [PHASE B - v0.4.2] Multi-Type Editable Light Component (Directional / Point / Spot / Area)
    bool isLight = false;
    int  lightType = 1; // 0=Directional (Sun/Moon), 1=Point, 2=Spot, 3=Area/Rect
    glm::vec3 lightColor = glm::vec3(1.0f);
    float lightIntensity = 20.0f;
    float lightRange = 8.0f;
    float lightInnerAngle = 22.0f;    // Spot inner cone half-angle (degrees)
    float lightOuterAngle = 38.0f;    // Spot outer cone half-angle (degrees)
    float lightAreaWidth  = 2.0f;     // Area/Rect light width (meters)
    float lightAreaHeight = 1.0f;     // Area/Rect light height (meters)
    float lightTemperatureK = 6500.0f; // Kelvin reference for quick color presets

    glm::vec3 getLightDirection() const {
        // Local -Z axis rotated by actor transform so rotating via ImGuizmo [2] aims Directional/Spot/Area lights!
        glm::vec3 d = -glm::vec3(model[2]);
        float len = glm::length(d);
        return (len > 1e-5f) ? (d / len) : glm::vec3(0.0f, 0.0f, -1.0f);
    }

    bool visible = true;
    bool castShadows = true;
    // [FIX-95] World Partition Cell Streaming & FP64 Floating Origin state (default inactive -> zero overhead!)
    glm::dvec3 worldPosDouble = glm::dvec3(0.0);
    bool hasWorldPosDouble = false;
    bool worldStreamedOut = false;

    // [FIX-45] Per-SubMesh Visibility (1=visible, 0=hidden) & Per-SubMesh Material Override (-1=use mesh default)
    std::vector<uint8_t> subMeshVisible;
    std::vector<uint8_t> subMeshRemoved; // [FIX-51] Per-actor non-destructive SubMesh removal (undoable + restorable!)
    std::vector<int>     subMeshMaterialOverride;

    bool isSubMeshVisible(size_t subIdx) const {
        return (subIdx < subMeshVisible.size()) ? (subMeshVisible[subIdx] != 0) : true;
    }
    bool isSubMeshRemoved(size_t subIdx) const {
        return (subIdx < subMeshRemoved.size()) ? (subMeshRemoved[subIdx] != 0) : false;
    }
    bool isSubMeshRenderable(size_t subIdx) const {
        return isSubMeshVisible(subIdx) && !isSubMeshRemoved(subIdx);
    }
    void setSubMeshVisible(size_t subIdx, size_t totalSubMeshes, bool vis) {
        if (subMeshVisible.size() < totalSubMeshes) {
            subMeshVisible.resize(totalSubMeshes, 1u);
        }
        if (subIdx < subMeshVisible.size()) {
            subMeshVisible[subIdx] = vis ? 1u : 0u;
        }
    }
    void setSubMeshRemoved(size_t subIdx, size_t totalSubMeshes, bool rem) {
        if (subMeshRemoved.size() < totalSubMeshes) {
            subMeshRemoved.resize(totalSubMeshes, 0u);
        }
        if (subIdx < subMeshRemoved.size()) {
            subMeshRemoved[subIdx] = rem ? 1u : 0u;
        }
    }
    bool hasAnyRemovedSubMesh(size_t totalSubMeshes) const {
        const size_t n = (totalSubMeshes < subMeshRemoved.size()) ? totalSubMeshes : subMeshRemoved.size();
        for (size_t i = 0; i < n; ++i) {
            if (subMeshRemoved[i] != 0u) return true;
        }
        return false;
    }
    size_t countRemovedSubMeshes(size_t totalSubMeshes) const {
        size_t cnt = 0;
        const size_t n = (totalSubMeshes < subMeshRemoved.size()) ? totalSubMeshes : subMeshRemoved.size();
        for (size_t i = 0; i < n; ++i) {
            if (subMeshRemoved[i] != 0u) ++cnt;
        }
        return cnt;
    }
    void restoreAllRemovedSubMeshes() {
        subMeshRemoved.clear();
    }
    bool hasAnyHiddenSubMesh(size_t totalSubMeshes) const {
        const size_t n = (totalSubMeshes < subMeshVisible.size()) ? totalSubMeshes : subMeshVisible.size();
        for (size_t i = 0; i < n; ++i) {
            if (subMeshVisible[i] == 0u) return true;
        }
        return false;
    }
    int getSubMeshMaterialOverride(size_t subIdx) const {
        return (subIdx < subMeshMaterialOverride.size()) ? subMeshMaterialOverride[subIdx] : -1;
    }
    void setSubMeshMaterialOverride(size_t subIdx, size_t totalSubMeshes, int matId) {
        if (subMeshMaterialOverride.size() < totalSubMeshes) {
            subMeshMaterialOverride.resize(totalSubMeshes, -1);
        }
        if (subIdx < subMeshMaterialOverride.size()) {
            subMeshMaterialOverride[subIdx] = matId;
        }
    }

    // [FIX-45] Bone Socket Attachment (locks actor transform to a live animated/physics bone of parent skeleton!)
    int attachedBoneParentId = -1; // Parent GameObject::id whose skeleton hosts the socket (-1 = not socketed)
    int attachedBoneIndex    = -1; // Bone index inside parent.skeleton.bones

    // [PHASE 4] RigidBody & Collider properties (simulated by Jolt Physics in Play Mode)
    PhysicsComponent physics{};

    // [PHASE 5] Assigned Visual Blueprint Script (.bp path or "<ACTIVE>" for live Blueprint Studio graph)
    std::string blueprintPath;

    // [PHASE 6] Assigned High-Performance Luau Script (.luau path, e.g. "Scripts/PatrolDemo.luau")
    std::string scriptPath;

    // [PHASE 8] 3D Spatial Audio Source Component (played by miniaudio in Play Mode)
    AudioSourceComponent audio{};

    // [PHASE C - v0.5.0-alpha] Universal Low-Spec Real-Time Ray-Traced Reflection Component
    enum class ReflectionMode : int {
        AutoUniversal   = 0, // SSR-First -> Software Compute LBVH (runs on minimal iGPU & RTX)
        SoftwareLBVH    = 1, // Pure Software Compute LBVH (true off-screen reflections everywhere)
        ScreenSpaceOnly = 2  // Ultra-Light SSR-Only (< 0.3ms on minimal hardware)
    };
    struct ReflectionComponent {
        bool           enabled         = false; // Opt-in per-actor RT mirror/glossy reflection
        ReflectionMode mode            = ReflectionMode::AutoUniversal;
        float          intensity       = 1.0f;  // 0.0..2.0 reflection boost
        float          roughnessCutoff = 0.55f; // Skip rays above this roughness (low-spec budget!)
        float          maxDistance     = 35.0f; // Max ray travel distance (meters)
        bool           receiveRT       = true;  // Receives reflections on this actor's surface
        bool           visibleInRT     = true;  // Included in LBVH proxy so other mirrors reflect it
    } reflection{};

    // Packs per-actor RT reflection strength (0..255 => 0.00..2.55) into GPUInstanceData.materialData.w
    uint32_t packReflectionFlags() const {
        if (!reflection.enabled || !reflection.receiveRT || reflection.intensity <= 0.001f) {
            return 0u;
        }
        float clampedInt = (reflection.intensity < 0.0f) ? 0.0f : ((reflection.intensity > 2.5f) ? 2.5f : reflection.intensity);
        float clampedCut = (reflection.roughnessCutoff < 0.02f) ? 0.02f : ((reflection.roughnessCutoff > 1.0f) ? 1.0f : reflection.roughnessCutoff);
        uint32_t intByte = static_cast<uint32_t>(clampedInt * 100.0f + 0.5f) & 0xFFu;
        uint32_t cutByte = static_cast<uint32_t>(clampedCut * 100.0f + 0.5f) & 0xFFu;
        uint32_t modeBits = static_cast<uint32_t>(static_cast<int>(reflection.mode) & 0x3) << 16u;
        return intByte | (cutByte << 8u) | modeBits;
    }

    // [PHASE D - v0.5.1-alpha] Smart Surface Tag (Ground / Water / Wall Auto-Stitch & Auto-Collider)
    SurfaceTagComponent surface{};

    // [PHASE E - v0.6.0-alpha] Procedural & Node-Sculptable Terrain Role Tags
    bool isTerrainMesh = false;
    bool isTerrainNode = false;
    int  terrainNodeIndex = -1;

    // [PHASE F - v0.7.0-alpha] Camera-Ray Visibility Binary Wind & Aerodynamics Component
    WindAffectedComponent wind{};

    // [PHASE G - v0.7.1-alpha] Built-In Water Volume & Multi-Point Buoyancy Components
    WaterVolumeComponent waterVolume{};
    BuoyancyComponent    buoyancy{};

    // [PHASE H - v0.8.0-alpha] Humanoid/Lifeform Skeleton Root, Smart Body Partition, Foot Contact Sound & SpringBone Hair/Cloth Wind
    SkeletonRootComponent skeleton{};
    FootContactComponent  footContact{};
    SpringBoneComponent   springBone{};
    BodyPartRole          bodyPartRole = BodyPartRole::None;

    // [PHASE I - v0.9.0-alpha] Built-In Object AI (Async NavGrid A* Pathfinding, RVO Avoidance & Vision/Hearing Perception)
    AIAgentComponent      aiAgent{};

    // [FIX-12] Per-Actor GPU Compute VFX Particle Emitter Component
    VFXEmitterComponent   vfx{};

    // [FIX-17] Unity-Style Custom Animation Controller Component
    struct AnimatorComponent {
        bool enabled = false;
        std::string controllerPath;
        std::shared_ptr<Cogent::Animation::AnimatorControllerAsset> controller;
    } animator{};

    // [FIX-53] In-Game UI Designer & Runtime UI Tester Component (Canvas/Text/Button/Shape/Image/ProgressBar)
    bool hasUIWidget = false;
    Cogent::UIWidgetComponent uiWidget{};

    // [FIX-55] AAA Post-Process Volume Component (Global or Local Box with smooth Blend Distance!)
    Cogent::Renderer::PostProcessVolumeComponent postProcessVolume{};

    // [FIX-56] Per-Actor Advanced PBR (Clear Coat, Charlie Sheen, Iridescence, POM, Triplanar) & Special FX
    AdvancedMaterialComponent advMaterial{};

    // [FIX-58] Jolt Physics Constraints/Joints, Auto-Generated Humanoid Ragdoll & Force Fields
    PhysicsJointComponent     physicsJoint{};
    RagdollComponent          ragdoll{};
    ForceFieldComponent       forceField{};

    // [FIX-59] Cinemachine Virtual Camera & Physical Camera Component
    Cogent::Core::VirtualCameraComponent virtualCamera{};

    // [FIX-61] World Building: Deferred Decal, Spline Mesh, QEM Auto LOD & Foliage Tag
    DeferredDecalComponent               decal{};
    SplineComponent                      spline{};
    MeshLODInfo                          lodInfo{};
    bool                                 isFoliageInstance = false;

    // [FIX-62] Prefab Asset Link (.cprefab) for Instantiate / Apply Overrides / Revert
    std::string                          prefabSourcePath;
    uint64_t                             prefabRootUuid = 0;

    // [FIX-63] Audio DSP Reverb Zone & Advanced AI (GOAP / Utility AI / EQS)
    AudioReverbZoneComponent             reverbZone{};
    AIAdvancedComponent                  aiAdvanced{};

    // [FIX-64] 2D Sprite & Flipbook Renderer Component
    SpriteRendererComponent              sprite2D{};
    // [FIX-77] L-Systems & Space Colonization Procedural Tree Component
    ProceduralTreeComponent              proceduralTree{};
    // [FIX-78] 2D Tilemap & 47-Tile Blob Auto-Tiling Component
    Tilemap2DComponent                   tilemap2D{};
    // [FIX-79] 2D Physics Engine & 2D Platformer Character Controller
    RigidBody2DComponent                 rigidBody2D{};
    CharacterController2DComponent       character2D{};
    // [FIX-80] 2D Dynamic Lighting, Visibility Polygon Shadows & Fog of War
    Light2DComponent                     light2D{};
    ShadowCaster2DComponent              shadowCaster2D{};
    // [FIX-81] 2D Pixel-Perfect Camera, Multi-Layer Parallax & Hitstop
    Camera2DComponent                    camera2D{};
    ParallaxLayer2DComponent             parallax2D{};
    // [FIX-84] XPBD Cloth, Rope & Volume-Preserving Soft Body Simulation
    XPBDComponent                        xpbd{};
    // [FIX-87] 3D Raycast Vehicle Physics (Pacejka Magic Formula Tire Model)
    VehicleComponent                     vehicle{};
    // [FIX-88] 3D Kinematic Character Controller & Parkour Vault
    CharacterController3DComponent       character3D{};
    // [FIX-89] Gameplay Ability System (GAS) & Combat Hurtbox
    GASComponent                         gas{};
    // [FIX-90] RPG Inventory, Equipment, Loot Tables, Quest DAG & Branching Dialogue
    RPGProfileComponent                  rpg{};
    // [FIX-92] In-Engine 3D Mesh Editor & Non-Destructive Modifier Stack
    MeshModifierStackComponent           meshModifiers{};

    // Bounding Volume (World Space) - Updated from local mesh AABB * model matrix
    glm::vec3 aabbMin = glm::vec3(-1.0f);
    glm::vec3 aabbMax = glm::vec3(1.0f);

    void updateWorldAABB(const glm::vec3& localMin, const glm::vec3& localMax) {
        // Arvo's fast transformed AABB method (exact for arbitrary rotation + non-uniform scale)
        glm::vec3 localCenter = (localMin + localMax) * 0.5f;
        glm::vec3 localExtent = (localMax - localMin) * 0.5f;
        glm::vec3 worldCenter = glm::vec3(model * glm::vec4(localCenter, 1.0f));
        glm::vec3 worldExtent(
            std::abs(model[0][0]) * localExtent.x + std::abs(model[1][0]) * localExtent.y + std::abs(model[2][0]) * localExtent.z,
            std::abs(model[0][1]) * localExtent.x + std::abs(model[1][1]) * localExtent.y + std::abs(model[2][1]) * localExtent.z,
            std::abs(model[0][2]) * localExtent.x + std::abs(model[1][2]) * localExtent.y + std::abs(model[2][2]) * localExtent.z
        );
        aabbMin = worldCenter - worldExtent;
        aabbMax = worldCenter + worldExtent;
    }

    ObjectPushConstant getPushConstant() const {
        ObjectPushConstant pc{};
        pc.model = model;
        pc.prevModel = prevModel;
        pc.color = color;
        pc.id = id;
        pc.metallic = metallic;
        pc.roughness = roughness;
        pc.emissive = emissive;
        return pc;
    }
    
    void updateModelMatrix(const glm::mat4& newModel) {
        prevModel = model;
        model = newModel;
    }
};

// ==========================================
// 6. HASH SPECIALIZATION
// ==========================================
namespace std {
    // Note: hash<glm::vec3> and hash<glm::vec2> are now handled by <glm/gtx/hash.hpp>
    // We only need to define the hash for our custom Vertex struct.

    template<> struct hash<Vertex> {
        size_t operator()(Vertex const& vertex) const {
            // Combine hashes using bit shifting and XOR
            return ((hash<glm::vec3>()(vertex.pos) ^
                   (hash<glm::vec3>()(vertex.color) << 1)) >> 1) ^
                   (hash<glm::vec2>()(vertex.texCoord) << 1);
        }
    };
}