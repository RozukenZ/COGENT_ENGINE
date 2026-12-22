#ifndef NOMINMAX
#define NOMINMAX
#endif
// Jolt/Jolt.h MUST always be the first Jolt include!
#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/GroupFilterTable.h>
#include <Jolt/Physics/Constraints/FixedConstraint.h>
#include <Jolt/Physics/Constraints/HingeConstraint.h>
#include <Jolt/Physics/Constraints/DistanceConstraint.h>
#include <Jolt/Physics/Constraints/SixDOFConstraint.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>
#include <Jolt/Physics/Body/BodyLockMulti.h>

#include "PhysicsWorld.hpp"
#include "../Animation/SkeletonSystem.hpp"
#include "../Animation/IKSolver.hpp"
#include "../Core/Logger.hpp"

#include <glm/gtc/quaternion.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#include <unordered_map>

JPH_SUPPRESS_WARNINGS

namespace Cogent::Physics {

namespace {

namespace Layers {
    // [OLD CODE - Fixed 2-layer NonMoving/Moving without Engine Layer Matrix]
    // static constexpr JPH::ObjectLayer NON_MOVING = 0;
    // static constexpr JPH::ObjectLayer MOVING     = 1;
    // static constexpr JPH::ObjectLayer NUM_LAYERS = 2;
    // [FIX-23] 64 Encoded Object Layers: 0..31 = NON_MOVING (Engine Layer 0..31), 32..63 = MOVING (Engine Layer 0..31)
    static constexpr JPH::ObjectLayer ENGINE_LAYER_COUNT = 32;
    static constexpr JPH::ObjectLayer NON_MOVING_BASE    = 0;
    static constexpr JPH::ObjectLayer MOVING_BASE        = 32;
    static constexpr JPH::ObjectLayer NUM_LAYERS         = 64;

    static constexpr JPH::ObjectLayer Encode(bool isMoving, uint8_t engineLayer) {
        return static_cast<JPH::ObjectLayer>((isMoving ? MOVING_BASE : NON_MOVING_BASE) + (engineLayer & 31u));
    }
    static constexpr bool IsMoving(JPH::ObjectLayer layer) {
        return layer >= MOVING_BASE;
    }
    static constexpr uint8_t EngineLayer(JPH::ObjectLayer layer) {
        return static_cast<uint8_t>(layer & 31u);
    }
}

namespace BroadPhaseLayers {
    static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
    static constexpr JPH::BroadPhaseLayer MOVING(1);
    static constexpr JPH::uint NUM_LAYERS(2);
}

class ObjectLayerPairFilterImpl final : public JPH::ObjectLayerPairFilter {
public:
    std::array<uint32_t, 32> collisionMatrix{};

    ObjectLayerPairFilterImpl() {
        collisionMatrix.fill(0xFFFFFFFFu);
    }

    bool ShouldCollide(JPH::ObjectLayer inObject1, JPH::ObjectLayer inObject2) const override {
        if (inObject1 >= Layers::NUM_LAYERS || inObject2 >= Layers::NUM_LAYERS) return false;
        // Static-vs-Static bodies never collide
        if (!Layers::IsMoving(inObject1) && !Layers::IsMoving(inObject2)) return false;
        const uint8_t l1 = Layers::EngineLayer(inObject1);
        const uint8_t l2 = Layers::EngineLayer(inObject2);
        return (collisionMatrix[l1] & (1u << l2)) != 0u;
    }
};

class BPLayerInterfaceImpl final : public JPH::BroadPhaseLayerInterface {
public:
    BPLayerInterfaceImpl() {
        for (JPH::ObjectLayer l = 0; l < Layers::NUM_LAYERS; ++l) {
            mObjectToBroadPhase[l] = Layers::IsMoving(l) ? BroadPhaseLayers::MOVING : BroadPhaseLayers::NON_MOVING;
        }
    }

    JPH::uint GetNumBroadPhaseLayers() const override {
        return BroadPhaseLayers::NUM_LAYERS;
    }

    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer inLayer) const override {
        return (inLayer < Layers::NUM_LAYERS) ? mObjectToBroadPhase[inLayer] : BroadPhaseLayers::NON_MOVING;
    }

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char* GetBroadPhaseLayerName(JPH::BroadPhaseLayer inLayer) const override {
        switch ((JPH::BroadPhaseLayer::Type)inLayer) {
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::NON_MOVING: return "NON_MOVING";
            case (JPH::BroadPhaseLayer::Type)BroadPhaseLayers::MOVING:     return "MOVING";
            default:                                                        return "INVALID";
        }
    }
#endif

private:
    JPH::BroadPhaseLayer mObjectToBroadPhase[Layers::NUM_LAYERS];
};

class ObjectVsBroadPhaseLayerFilterImpl final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer inLayer1, JPH::BroadPhaseLayer inLayer2) const override {
        if (inLayer1 >= Layers::NUM_LAYERS) return false;
        if (!Layers::IsMoving(inLayer1)) return inLayer2 == BroadPhaseLayers::MOVING;
        return true;
    }
};

class LayerMaskObjectFilter final : public JPH::ObjectLayerFilter {
public:
    explicit LayerMaskObjectFilter(uint32_t mask) : mMask(mask) {}
    bool ShouldCollide(JPH::ObjectLayer inLayer) const override {
        return (mMask & (1u << Layers::EngineLayer(inLayer))) != 0u;
    }
private:
    uint32_t mMask;
};

struct BodyRecord {
    int            objIndex = -1;
    uint64_t       uuid     = 0;
    JPH::BodyID    bodyId{};
    glm::vec3      scale{1.0f};
    PhysicsMotionType motionType = PhysicsMotionType::Dynamic;
};

struct JointRecord {
    int                             objIndexA = -1;
    int                             objIndexB = -1;
    PhysicsJointType                type      = PhysicsJointType::Hinge;
    JPH::Ref<JPH::TwoBodyConstraint> constraint;
};

struct RagdollLimbRecord {
    int         boneIndex        = -1;
    int         parentLimbIdx    = -1;
    JPH::BodyID bodyId{};
    glm::vec3   localOffsetToBone{0.0f};
    glm::quat   bodyToBoneRot{1.0f, 0.0f, 0.0f, 0.0f};
};

struct RagdollRuntime {
    int                                          objIndex = -1;
    JPH::Ref<JPH::GroupFilterTable>              groupFilter;
    std::vector<RagdollLimbRecord>               limbs;
    std::vector<JPH::Ref<JPH::TwoBodyConstraint>> constraints;
};

inline glm::vec3 MakePerpVec3(const glm::vec3& v) {
    glm::vec3 ref = (std::abs(v.z) < 0.85f) ? glm::vec3(0.0f, 0.0f, 1.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 p = glm::cross(v, ref);
    float l = glm::length(p);
    return (l > 1e-5f) ? (p / l) : glm::vec3(1.0f, 0.0f, 0.0f);
}

class CogentContactListener final : public JPH::ContactListener {
public:
    std::mutex* eventMutex = nullptr;
    std::vector<CollisionEvent>* events = nullptr;
    std::atomic<uint64_t>* totalCollisions = nullptr;

    JPH::ValidateResult OnContactValidate(
        const JPH::Body& /*inBody1*/,
        const JPH::Body& /*inBody2*/,
        JPH::RVec3Arg /*inBaseOffset*/,
        const JPH::CollideShapeResult& /*inCollisionResult*/
    ) override {
        return JPH::ValidateResult::AcceptAllContactsForThisBodyPair;
    }

    void OnContactAdded(
        const JPH::Body& inBody1,
        const JPH::Body& inBody2,
        const JPH::ContactManifold& inManifold,
        JPH::ContactSettings& /*ioSettings*/
    ) override {
        if (totalCollisions) {
            totalCollisions->fetch_add(1, std::memory_order_relaxed);
        }
        if (!eventMutex || !events) return;

        CollisionEvent ev{};
        ev.objIndexA = static_cast<int>(inBody1.GetUserData());
        ev.objIndexB = static_cast<int>(inBody2.GetUserData());
        JPH::RVec3 pt = inManifold.GetWorldSpaceContactPointOn1(0);
        ev.contactPoint = glm::vec3(static_cast<float>(pt.GetX()), static_cast<float>(pt.GetY()), static_cast<float>(pt.GetZ()));
        ev.contactNormal = glm::vec3(inManifold.mWorldSpaceNormal.GetX(), inManifold.mWorldSpaceNormal.GetY(), inManifold.mWorldSpaceNormal.GetZ());
        JPH::Vec3 relVel = inBody1.GetLinearVelocity() - inBody2.GetLinearVelocity();
        ev.impactSpeed = relVel.Length();
        ev.isSensor = inBody1.IsSensor() || inBody2.IsSensor();

        std::lock_guard<std::mutex> lock(*eventMutex);
        if (events->size() < 4096) {
            events->push_back(ev);
        }
    }
};

void DecomposeTRS(const glm::mat4& mat, glm::vec3& outPos, glm::quat& outRot, glm::vec3& outScale) {
    outPos = glm::vec3(mat[3]);
    glm::vec3 c0(mat[0]);
    glm::vec3 c1(mat[1]);
    glm::vec3 c2(mat[2]);

    outScale.x = std::max(0.01f, glm::length(c0));
    outScale.y = std::max(0.01f, glm::length(c1));
    outScale.z = std::max(0.01f, glm::length(c2));

    glm::mat3 rotMat(
        c0 / outScale.x,
        c1 / outScale.y,
        c2 / outScale.z
    );
    if (glm::determinant(rotMat) < 0.0f) {
        rotMat[0] = -rotMat[0];
    }
    outRot = glm::normalize(glm::quat_cast(rotMat));
}

JPH::ShapeRefC BuildShapeForObject(const GameObject& obj, const MeshLocalBounds& bounds, const glm::vec3& scale) {
    glm::vec3 localCenter = (bounds.min + bounds.max) * 0.5f;
    glm::vec3 localHalf   = (bounds.max - bounds.min) * 0.5f;

    glm::vec3 scaledCenter = localCenter * scale;
    glm::vec3 scaledHalf(
        std::max(0.01f, std::abs(localHalf.x * scale.x)),
        std::max(0.01f, std::abs(localHalf.y * scale.y)),
        std::max(0.01f, std::abs(localHalf.z * scale.z))
    );

    // Special handling for flat planes (e.g. MESH_PLANE where localHalf.z == 0):
    // Give the collider a 0.2m thick slab shifted down by -0.1m so its top surface rests at exact local Z = 0!
    if (obj.meshID == MESH_PLANE || (localHalf.z < 0.01f && obj.physics.shapeType == ColliderShapeType::Box)) {
        float slabHalfZ = 0.10f;
        JPH::BoxShapeSettings boxSettings(JPH::Vec3(
            std::max(0.05f, scaledHalf.x),
            std::max(0.05f, scaledHalf.y),
            slabHalfZ
        ));
        boxSettings.mConvexRadius = std::min(0.02f, std::min(scaledHalf.x, scaledHalf.y) * 0.25f);
        /* [OLD BUG] Passed stack-allocated &boxSettings to RotatedTranslatedShapeSettings (RefConst calls delete on stack pointer!):
        JPH::RotatedTranslatedShapeSettings rt(
            JPH::Vec3(scaledCenter.x, scaledCenter.y, scaledCenter.z - slabHalfZ),
            JPH::Quat::sIdentity(),
            &boxSettings
        );
        auto res = rt.Create();
        if (res.IsValid()) return res.Get();
        */
        auto boxRes = boxSettings.Create();
        if (boxRes.IsValid()) {
            JPH::RotatedTranslatedShapeSettings rt(
                JPH::Vec3(scaledCenter.x, scaledCenter.y, scaledCenter.z - slabHalfZ),
                JPH::Quat::sIdentity(),
                boxRes.Get()
            );
            auto res = rt.Create();
            if (res.IsValid()) return res.Get();
        }
    }

    JPH::ShapeRefC baseShape;
    bool needsZUpRotation = false;

    switch (obj.physics.shapeType) {
        case ColliderShapeType::Sphere: {
            float radius = std::max(0.05f, std::max(scaledHalf.x, std::max(scaledHalf.y, scaledHalf.z)));
            JPH::SphereShapeSettings ss(radius);
            auto res = ss.Create();
            if (res.IsValid()) baseShape = res.Get();
            break;
        }
        case ColliderShapeType::Capsule: {
            // Jolt CapsuleShape is Y-up; COGENT Capsule is Z-up -> rotate +90 deg around X!
            float radius = std::max(0.05f, std::max(scaledHalf.x, scaledHalf.y));
            float halfCyl = std::max(0.02f, scaledHalf.z - radius);
            JPH::CapsuleShapeSettings cs(halfCyl, radius);
            auto res = cs.Create();
            if (res.IsValid()) {
                baseShape = res.Get();
                needsZUpRotation = true;
            }
            break;
        }
        case ColliderShapeType::Cylinder: {
            // Jolt CylinderShape is Y-up; COGENT Cylinder is Z-up -> rotate +90 deg around X!
            float radius = std::max(0.05f, std::max(scaledHalf.x, scaledHalf.y));
            float halfH  = std::max(0.05f, scaledHalf.z);
            JPH::CylinderShapeSettings cy(halfH, radius);
            cy.mConvexRadius = std::min(0.02f, std::min(radius, halfH) * 0.25f);
            auto res = cy.Create();
            if (res.IsValid()) {
                baseShape = res.Get();
                needsZUpRotation = true;
            }
            break;
        }
        case ColliderShapeType::Mesh: {
            // [PHASE D - v0.5.1] Exact seam-free Jolt MeshShape for Stitched Surfaces & Terrain!
            if (bounds.vertices && bounds.indices && bounds.indices->size() >= 3) {
                JPH::VertexList jVerts;
                jVerts.reserve(bounds.vertices->size());
                for (const auto& v : *bounds.vertices) {
                    jVerts.push_back(JPH::Float3(v.pos.x * scale.x, v.pos.y * scale.y, v.pos.z * scale.z));
                }
                JPH::IndexedTriangleList jTris;
                const size_t triCount = bounds.indices->size() / 3;
                jTris.reserve(triCount);
                for (size_t t = 0; t < triCount; ++t) {
                    uint32_t i0 = (*bounds.indices)[t * 3 + 0];
                    uint32_t i1 = (*bounds.indices)[t * 3 + 1];
                    uint32_t i2 = (*bounds.indices)[t * 3 + 2];
                    if (i0 < jVerts.size() && i1 < jVerts.size() && i2 < jVerts.size()) {
                        jTris.push_back(JPH::IndexedTriangle(i0, i1, i2));
                    }
                }
                if (!jTris.empty()) {
                    JPH::MeshShapeSettings ms(jVerts, jTris);
                    auto res = ms.Create();
                    if (res.IsValid()) {
                        return res.Get(); // Already in scaled local coordinates; skip redundant offset!
                    }
                }
            }
            // Fallback to Box if mesh data unavailable
            JPH::Vec3 he(
                std::max(0.05f, scaledHalf.x),
                std::max(0.05f, scaledHalf.y),
                std::max(0.05f, scaledHalf.z)
            );
            JPH::BoxShapeSettings bs(he);
            auto res = bs.Create();
            if (res.IsValid()) baseShape = res.Get();
            break;
        }
        case ColliderShapeType::Box:
        default: {
            JPH::Vec3 he(
                std::max(0.015f, scaledHalf.x),
                std::max(0.015f, scaledHalf.y),
                std::max(0.015f, scaledHalf.z)
            );
            JPH::BoxShapeSettings bs(he);
            const float minAxis = std::min(he.GetX(), std::min(he.GetY(), he.GetZ()));
            bs.mConvexRadius = std::min(0.015f, minAxis * 0.25f);
            auto res = bs.Create();
            if (res.IsValid()) baseShape = res.Get();
            break;
        }
    }

    if (!baseShape) {
        JPH::BoxShapeSettings fallback(JPH::Vec3(0.5f, 0.5f, 0.5f));
        baseShape = fallback.Create().Get();
    }

    bool hasOffset = (glm::length(scaledCenter) > 1e-4f);
    if (needsZUpRotation || hasOffset) {
        JPH::Quat rot = needsZUpRotation
            ? JPH::Quat::sRotation(JPH::Vec3::sAxisX(), JPH::JPH_PI * 0.5f)
            : JPH::Quat::sIdentity();
        JPH::RotatedTranslatedShapeSettings rt(
            JPH::Vec3(scaledCenter.x, scaledCenter.y, scaledCenter.z),
            rot,
            baseShape
        );
        auto res = rt.Create();
        if (res.IsValid()) return res.Get();
    }

    return baseShape;
}

static std::atomic<int> sJoltRefCount{0};

} // anonymous namespace

struct PhysicsWorld::Impl {
    std::unique_ptr<JPH::TempAllocatorImpl>     tempAllocator;
    std::unique_ptr<JPH::JobSystemThreadPool>   jobSystem;
    BPLayerInterfaceImpl                        broadPhaseLayerInterface;
    ObjectVsBroadPhaseLayerFilterImpl           objectVsBroadPhaseLayerFilter;
    ObjectLayerPairFilterImpl                   objectVsObjectLayerFilter;
    std::unique_ptr<JPH::PhysicsSystem>         physicsSystem;
    CogentContactListener                       contactListener;

    std::vector<BodyRecord>                     bodies;
    std::unordered_map<int, size_t>             objIndexToRecord;
    std::vector<JointRecord>                    joints;
    std::unordered_map<int, RagdollRuntime>     ragdolls;
    JPH::CollisionGroup::GroupID                nextRagdollGroupId = 100u;

    std::mutex                                  eventMutex;
    std::vector<CollisionEvent>                 pendingEvents;
    std::atomic<uint64_t>                       totalCollisionCount{0};

    bool                                        initialized = false;
    bool                                        simulating  = false;
    float                                       accumulator = 0.0f;
    float                                       lastStepMs  = 0.0f;
    uint32_t                                    dynamicCount = 0;
};

PhysicsWorld::PhysicsWorld() : impl(std::make_unique<Impl>()) {}

PhysicsWorld::~PhysicsWorld() {
    shutdown();
}

void PhysicsWorld::init(uint32_t workerThreads) {
    if (impl->initialized) return;

    if (sJoltRefCount.fetch_add(1) == 0) {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    }

    impl->tempAllocator = std::make_unique<JPH::TempAllocatorImpl>(10 * 1024 * 1024);

    uint32_t hwThreads = std::max(1u, std::thread::hardware_concurrency());
    uint32_t numWorkers = (workerThreads > 0) ? workerThreads : std::max(1u, hwThreads > 1 ? hwThreads - 1 : 1u);
    numWorkers = std::min(numWorkers, 16u);
    impl->jobSystem = std::make_unique<JPH::JobSystemThreadPool>(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, static_cast<int>(numWorkers));

    constexpr JPH::uint cMaxBodies             = 8192;
    constexpr JPH::uint cNumBodyMutexes        = 0; // Auto
    constexpr JPH::uint cMaxBodyPairs          = 8192;
    constexpr JPH::uint cMaxContactConstraints = 8192;

    impl->physicsSystem = std::make_unique<JPH::PhysicsSystem>();
    impl->physicsSystem->Init(
        cMaxBodies,
        cNumBodyMutexes,
        cMaxBodyPairs,
        cMaxContactConstraints,
        impl->broadPhaseLayerInterface,
        impl->objectVsBroadPhaseLayerFilter,
        impl->objectVsObjectLayerFilter
    );

    impl->contactListener.eventMutex      = &impl->eventMutex;
    impl->contactListener.events          = &impl->pendingEvents;
    impl->contactListener.totalCollisions = &impl->totalCollisionCount;
    impl->physicsSystem->SetContactListener(&impl->contactListener);

    impl->initialized = true;
    LOG_INFO("Jolt Physics v5.2.0 initialized (" + std::to_string(numWorkers) + " worker threads, max 8192 bodies).");
}

void PhysicsWorld::shutdown() {
    if (!impl || !impl->initialized) return;
    endSimulation();

    if (impl->physicsSystem) {
        impl->physicsSystem->SetContactListener(nullptr);
        impl->physicsSystem.reset();
    }
    impl->jobSystem.reset();
    impl->tempAllocator.reset();
    impl->initialized = false;

    if (sJoltRefCount.fetch_sub(1) == 1) {
        JPH::UnregisterTypes();
        delete JPH::Factory::sInstance;
        JPH::Factory::sInstance = nullptr;
    }
    LOG_INFO("Jolt Physics shutdown cleanly.");
}

bool PhysicsWorld::beginSimulation(
    const std::vector<GameObject>& objects,
    const std::vector<MeshLocalBounds>& meshBounds,
    const Cogent::Core::EngineSettings& settings
) {
    if (!impl->initialized) init(static_cast<uint32_t>(std::max(1, settings.workerThreads)));
    endSimulation();

    // [FIX-23] Sync 32x32 Layer Collision Matrix from EngineSettings
    impl->objectVsObjectLayerFilter.collisionMatrix = settings.layerCollisionMatrix;

    JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();
    impl->physicsSystem->SetGravity(JPH::Vec3(settings.gravity[0], settings.gravity[1], settings.gravity[2]));

    JPH::PhysicsSettings jSettings = impl->physicsSystem->GetPhysicsSettings();
    jSettings.mNumVelocitySteps           = std::clamp(settings.solverIterations, 8, 32);
    jSettings.mNumPositionSteps           = std::max(4, settings.solverIterations / 2);
    // [FIX-112] Tight speculative contacts & LinearCast CCD thresholds prevent tunneling & interpenetration
    jSettings.mSpeculativeContactDistance = 0.025f;
    jSettings.mPenetrationSlop            = 0.004f;
    jSettings.mLinearCastThreshold        = 0.50f;
    jSettings.mLinearCastMaxPenetration   = 0.15f;
    impl->physicsSystem->SetPhysicsSettings(jSettings);

    impl->bodies.reserve(objects.size());
    impl->dynamicCount = 0;
    impl->totalCollisionCount.store(0, std::memory_order_relaxed);
    impl->accumulator = 0.0f;
    impl->lastStepMs  = 0.0f;

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        if (!obj.physics.enabled || obj.isLight || obj.meshID == MESH_EMPTY) continue;

        MeshLocalBounds bounds{};
        if (obj.meshID >= 0 && static_cast<size_t>(obj.meshID) < meshBounds.size()) {
            bounds = meshBounds[obj.meshID];
        }

        glm::vec3 pos, scale;
        glm::quat rot;
        DecomposeTRS(obj.model, pos, rot, scale);

        JPH::ShapeRefC shape = BuildShapeForObject(obj, bounds, scale);
        if (!shape) continue;

        JPH::EMotionType jMotion = JPH::EMotionType::Dynamic;
        const uint8_t objLayer   = static_cast<uint8_t>(obj.layer & 31u);
        JPH::ObjectLayer jLayer  = Layers::Encode(true, objLayer);
        JPH::EActivation jAct    = JPH::EActivation::Activate;

        if (obj.physics.motionType == PhysicsMotionType::Static) {
            jMotion = JPH::EMotionType::Static;
            jLayer  = Layers::Encode(false, objLayer);
            jAct    = JPH::EActivation::DontActivate;
        } else if (obj.physics.motionType == PhysicsMotionType::Kinematic) {
            jMotion = JPH::EMotionType::Kinematic;
            jLayer  = Layers::Encode(true, objLayer);
            jAct    = JPH::EActivation::Activate;
        }

        JPH::BodyCreationSettings bcs(
            shape,
            JPH::RVec3(pos.x, pos.y, pos.z),
            JPH::Quat(rot.x, rot.y, rot.z, rot.w),
            jMotion,
            jLayer
        );
        bcs.mFriction       = std::clamp(obj.physics.friction, 0.0f, 2.0f);
        bcs.mRestitution    = std::clamp(obj.physics.restitution, 0.0f, 1.0f);
        bcs.mLinearDamping  = std::clamp(obj.physics.linearDamping, 0.0f, 1.0f);
        bcs.mAngularDamping = std::clamp(obj.physics.angularDamping, 0.0f, 1.0f);
        bcs.mGravityFactor  = obj.physics.gravityFactor;
        bcs.mIsSensor       = obj.physics.isSensor;
        bcs.mUserData       = static_cast<JPH::uint64>(i);

        if (jMotion == JPH::EMotionType::Dynamic) {
            // [FIX-112] Continuous Collision Detection (LinearCast) prevents fast objects from tunneling through thin walls!
            bcs.mMotionQuality = obj.physics.enableCCD
                ? JPH::EMotionQuality::LinearCast
                : JPH::EMotionQuality::Discrete;
            bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            bcs.mMassPropertiesOverride.mMass = std::max(0.01f, obj.physics.mass);
            if (obj.physics.lockRotation) {
                bcs.mAllowedDOFs = JPH::EAllowedDOFs::TranslationX | JPH::EAllowedDOFs::TranslationY | JPH::EAllowedDOFs::TranslationZ;
            }
        }

        JPH::BodyID bid = bodyInterface.CreateAndAddBody(bcs, jAct);
        if (!bid.IsInvalid()) {
            BodyRecord rec{};
            rec.objIndex   = static_cast<int>(i);
            rec.uuid       = obj.uuid;
            rec.bodyId     = bid;
            rec.scale      = scale;
            rec.motionType = obj.physics.motionType;
            impl->objIndexToRecord[rec.objIndex] = impl->bodies.size();
            impl->bodies.push_back(rec);
            if (jMotion == JPH::EMotionType::Dynamic) impl->dynamicCount++;
        }
    }

    impl->physicsSystem->OptimizeBroadPhase();
    impl->simulating = true;

    // [FIX-58] Automatically create configured Jolt Physics Joints on Play start
    std::unordered_map<int, int> actorIdToObjIdx;
    for (size_t i = 0; i < objects.size(); ++i) {
        actorIdToObjIdx[objects[i].id] = static_cast<int>(i);
    }
    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        if (!obj.physicsJoint.enabled) continue;
        int idxB = -1;
        if (obj.physicsJoint.connectedActorId >= 0) {
            auto it = actorIdToObjIdx.find(obj.physicsJoint.connectedActorId);
            if (it != actorIdToObjIdx.end()) idxB = it->second;
        }
        glm::vec3 worldAnchor = glm::vec3(obj.model * glm::vec4(obj.physicsJoint.anchorLocal, 1.0f));
        createJoint(static_cast<int>(i), idxB, obj.physicsJoint, worldAnchor);
    }

    LOG_INFO("Jolt Physics Simulation Started: " + std::to_string(impl->bodies.size())
        + " bodies (" + std::to_string(impl->dynamicCount) + " dynamic, "
        + std::to_string(impl->bodies.size() - impl->dynamicCount) + " static/kinematic, "
        + std::to_string(impl->joints.size()) + " joints).");
    return true;
}

void PhysicsWorld::step(
    float deltaTime,
    std::vector<GameObject>& objects,
    const Cogent::Core::EngineSettings& settings
) {
    if (!impl->initialized || !impl->simulating || !impl->physicsSystem) return;

    // Live gravity & 32x32 layer collision matrix sync from Engine Settings -> Physics
    impl->physicsSystem->SetGravity(JPH::Vec3(settings.gravity[0], settings.gravity[1], settings.gravity[2]));
    impl->objectVsObjectLayerFilter.collisionMatrix = settings.layerCollisionMatrix;

    float fixedDt = (settings.fixedStepPreset == 2) ? (1.0f / 120.0f)
                  : ((settings.fixedStepPreset == 1) ? (1.0f / 90.0f) : (1.0f / 60.0f));

    float clampedDt = std::clamp(deltaTime, 0.0f, 0.05f);
    impl->accumulator += clampedDt;

    JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();

    // Sync any Kinematic bodies driven by scripts/animations before stepping
    for (const auto& rec : impl->bodies) {
        if (rec.motionType != PhysicsMotionType::Kinematic) continue;
        if (rec.objIndex < 0 || static_cast<size_t>(rec.objIndex) >= objects.size()) continue;
        glm::vec3 pos, scale;
        glm::quat rot;
        DecomposeTRS(objects[rec.objIndex].model, pos, rot, scale);
        bodyInterface.MoveKinematic(
            rec.bodyId,
            JPH::RVec3(pos.x, pos.y, pos.z),
            JPH::Quat(rot.x, rot.y, rot.z, rot.w),
            fixedDt
        );
    }

    // [FIX-58] Evaluate active Force Fields (Radial Explosion, Local Gravity, Vortex, Directional Zone)
    for (size_t fi = 0; fi < objects.size(); ++fi) {
        auto& ffObj = objects[fi];
        if (!ffObj.forceField.enabled) continue;
        auto& ff = ffObj.forceField;
        const glm::vec3 center = glm::vec3(ffObj.model[3]);
        const float rad = std::max(0.1f, ff.radius);

        if (ff.oneShotPulse) {
            if (!ff.pulseFired) {
                applyRadialImpulse(center, rad, ff.strength, ff.upwardLift, ff.linearFalloff);
                ff.pulseFired = true;
            }
            continue;
        }

        glm::vec3 dirNorm = ff.direction;
        float dLen = glm::length(dirNorm);
        dirNorm = (dLen > 1e-4f) ? (dirNorm / dLen) : glm::vec3(0.0f, 0.0f, 1.0f);

        for (const auto& rec : impl->bodies) {
            if (rec.motionType != PhysicsMotionType::Dynamic) continue;
            if (rec.objIndex == static_cast<int>(fi)) continue;
            JPH::RVec3 jp = bodyInterface.GetCenterOfMassPosition(rec.bodyId);
            glm::vec3 bp(static_cast<float>(jp.GetX()), static_cast<float>(jp.GetY()), static_cast<float>(jp.GetZ()));
            glm::vec3 diff = bp - center;
            float dist = glm::length(diff);
            if (dist > rad) continue;
            float falloff = ff.linearFalloff ? std::clamp(1.0f - dist / rad, 0.0f, 1.0f) : 1.0f;
            glm::vec3 radial = (dist > 1e-4f) ? (diff / dist) : glm::vec3(0.0f, 0.0f, 1.0f);
            glm::vec3 force(0.0f);
            switch (ff.type) {
                case ForceFieldType::RadialExplosion:
                    force = (radial + glm::vec3(0.0f, 0.0f, ff.upwardLift)) * (ff.strength * falloff);
                    break;
                case ForceFieldType::LocalGravity:
                    force = -radial * (ff.strength * falloff);
                    break;
                case ForceFieldType::Vortex: {
                    glm::vec3 tang = glm::cross(dirNorm, radial);
                    float tl = glm::length(tang);
                    if (tl > 1e-4f) tang /= tl;
                    force = (tang * 0.85f - radial * 0.35f + dirNorm * ff.upwardLift) * (ff.strength * falloff);
                    break;
                }
                case ForceFieldType::DirectionalZone:
                    force = dirNorm * (ff.strength * falloff);
                    break;
            }
            bodyInterface.AddForce(rec.bodyId, JPH::Vec3(force.x, force.y, force.z));
        }
    }

    // [FIX-58] Auto-spawn Ragdolls enabled with activeInPlay
    for (size_t i = 0; i < objects.size(); ++i) {
        auto& obj = objects[i];
        if (obj.ragdoll.enabled && obj.ragdoll.activeInPlay && obj.skeleton.enabled && !hasActiveRagdoll(static_cast<int>(i))) {
            buildHumanoidRagdoll(static_cast<int>(i), obj);
        }
    }

    auto t0 = std::chrono::high_resolution_clock::now();
    int steps = 0;
    constexpr int MAX_SUBSTEPS = 4;
    while (impl->accumulator >= fixedDt && steps < MAX_SUBSTEPS) {
        impl->physicsSystem->Update(fixedDt, 1, impl->tempAllocator.get(), impl->jobSystem.get());
        impl->accumulator -= fixedDt;
        ++steps;
    }
    auto t1 = std::chrono::high_resolution_clock::now();
    if (steps > 0) {
        impl->lastStepMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
    }

    // Write back updated 3D position + quaternion rotation to Dynamic GameObjects
    for (const auto& rec : impl->bodies) {
        if (rec.motionType != PhysicsMotionType::Dynamic) continue;
        if (rec.objIndex < 0 || static_cast<size_t>(rec.objIndex) >= objects.size()) continue;
        if (hasActiveRagdoll(rec.objIndex)) continue;

        JPH::RVec3 jPos;
        JPH::Quat  jRot;
        bodyInterface.GetPositionAndRotation(rec.bodyId, jPos, jRot);

        glm::vec3 pos(static_cast<float>(jPos.GetX()), static_cast<float>(jPos.GetY()), static_cast<float>(jPos.GetZ()));
        glm::quat rot(jRot.GetW(), jRot.GetX(), jRot.GetY(), jRot.GetZ());

        glm::mat4 mat = glm::translate(glm::mat4(1.0f), pos)
                      * glm::mat4_cast(rot)
                      * glm::scale(glm::mat4(1.0f), rec.scale);

        auto& obj = objects[rec.objIndex];
        obj.model      = mat;
        obj.localModel = mat;
    }

    // [FIX-58] Sync active Jolt Ragdolls back to Skeleton bones & GPU LBS skin matrices!
    for (auto& kv : impl->ragdolls) {
        int rIdx = kv.first;
        if (rIdx >= 0 && static_cast<size_t>(rIdx) < objects.size() && objects[static_cast<size_t>(rIdx)].ragdoll.activeInPlay) {
            syncRagdollToSkeleton(rIdx, objects[static_cast<size_t>(rIdx)]);
        }
    }
}

void PhysicsWorld::endSimulation() {
    if (!impl->initialized || !impl->physicsSystem) {
        impl->simulating = false;
        return;
    }

    // [FIX-58] Remove all Jolt Constraints & Ragdolls BEFORE destroying bodies!
    if (!impl->joints.empty()) {
        for (auto& jr : impl->joints) {
            if (jr.constraint) {
                impl->physicsSystem->RemoveConstraint(jr.constraint.GetPtr());
            }
        }
        impl->joints.clear();
    }
    if (!impl->ragdolls.empty()) {
        JPH::BodyInterface& bi = impl->physicsSystem->GetBodyInterface();
        for (auto& kv : impl->ragdolls) {
            for (auto& c : kv.second.constraints) {
                if (c) impl->physicsSystem->RemoveConstraint(c.GetPtr());
            }
            std::vector<JPH::BodyID> rIds;
            for (const auto& l : kv.second.limbs) {
                if (!l.bodyId.IsInvalid()) rIds.push_back(l.bodyId);
            }
            if (!rIds.empty()) {
                bi.RemoveBodies(rIds.data(), static_cast<int>(rIds.size()));
                bi.DestroyBodies(rIds.data(), static_cast<int>(rIds.size()));
            }
        }
        impl->ragdolls.clear();
    }

    if (!impl->bodies.empty()) {
        JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();
        std::vector<JPH::BodyID> ids;
        ids.reserve(impl->bodies.size());
        for (const auto& rec : impl->bodies) {
            if (!rec.bodyId.IsInvalid()) ids.push_back(rec.bodyId);
        }
        if (!ids.empty()) {
            bodyInterface.RemoveBodies(ids.data(), static_cast<int>(ids.size()));
            bodyInterface.DestroyBodies(ids.data(), static_cast<int>(ids.size()));
        }
        impl->bodies.clear();
        impl->objIndexToRecord.clear();
    }

    {
        std::lock_guard<std::mutex> lock(impl->eventMutex);
        impl->pendingEvents.clear();
    }

    impl->dynamicCount = 0;
    impl->accumulator  = 0.0f;
    impl->lastStepMs   = 0.0f;
    impl->simulating   = false;
}

void PhysicsWorld::addImpulse(int objIndex, const glm::vec3& impulse) {
    if (!impl->simulating || !impl->physicsSystem) return;
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return;
    impl->physicsSystem->GetBodyInterface().AddImpulse(
        impl->bodies[it->second].bodyId,
        JPH::Vec3(impulse.x, impulse.y, impulse.z)
    );
}

void PhysicsWorld::addForce(int objIndex, const glm::vec3& force) {
    if (!impl->simulating || !impl->physicsSystem) return;
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return;
    impl->physicsSystem->GetBodyInterface().AddForce(
        impl->bodies[it->second].bodyId,
        JPH::Vec3(force.x, force.y, force.z)
    );
}

void PhysicsWorld::addForceAtPosition(int objIndex, const glm::vec3& force, const glm::vec3& worldPos) {
    if (!impl->simulating || !impl->physicsSystem) return;
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return;
    impl->physicsSystem->GetBodyInterface().AddForce(
        impl->bodies[it->second].bodyId,
        JPH::Vec3(force.x, force.y, force.z),
        JPH::RVec3(worldPos.x, worldPos.y, worldPos.z)
    );
}

void PhysicsWorld::addTorque(int objIndex, const glm::vec3& torque) {
    if (!impl->simulating || !impl->physicsSystem) return;
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return;
    impl->physicsSystem->GetBodyInterface().AddTorque(
        impl->bodies[it->second].bodyId,
        JPH::Vec3(torque.x, torque.y, torque.z)
    );
}

void PhysicsWorld::setLinearVelocity(int objIndex, const glm::vec3& velocity) {
    if (!impl->simulating || !impl->physicsSystem) return;
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return;
    impl->physicsSystem->GetBodyInterface().SetLinearVelocity(
        impl->bodies[it->second].bodyId,
        JPH::Vec3(velocity.x, velocity.y, velocity.z)
    );
}

glm::vec3 PhysicsWorld::getLinearVelocity(int objIndex) const {
    if (!impl->simulating || !impl->physicsSystem) return glm::vec3(0.0f);
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return glm::vec3(0.0f);
    JPH::Vec3 v = impl->physicsSystem->GetBodyInterface().GetLinearVelocity(impl->bodies[it->second].bodyId);
    return glm::vec3(v.GetX(), v.GetY(), v.GetZ());
}

glm::vec3 PhysicsWorld::getAngularVelocity(int objIndex) const {
    if (!impl->simulating || !impl->physicsSystem) return glm::vec3(0.0f);
    auto it = impl->objIndexToRecord.find(objIndex);
    if (it == impl->objIndexToRecord.end()) return glm::vec3(0.0f);
    JPH::Vec3 w = impl->physicsSystem->GetBodyInterface().GetAngularVelocity(impl->bodies[it->second].bodyId);
    return glm::vec3(w.GetX(), w.GetY(), w.GetZ());
}

bool PhysicsWorld::raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask) const {
    outHit = {};
    if (!impl->simulating || !impl->physicsSystem || maxDistance <= 0.0f) return false;
    glm::vec3 d = glm::normalize(direction) * maxDistance;
    JPH::RRayCast ray(JPH::RVec3(origin.x, origin.y, origin.z), JPH::Vec3(d.x, d.y, d.z));
    JPH::RayCastResult hitResult;
    JPH::BroadPhaseLayerFilter defaultBPFilter;
    LayerMaskObjectFilter objLayerFilter(layerMask);
    if (!impl->physicsSystem->GetNarrowPhaseQuery().CastRay(ray, hitResult, defaultBPFilter, objLayerFilter)) {
        return false;
    }

    JPH::RVec3 hitPt = ray.GetPointOnRay(hitResult.mFraction);
    outHit.hit      = true;
    outHit.distance = hitResult.mFraction * maxDistance;
    outHit.point    = glm::vec3(static_cast<float>(hitPt.GetX()), static_cast<float>(hitPt.GetY()), static_cast<float>(hitPt.GetZ()));

    JPH::BodyLockRead lock(impl->physicsSystem->GetBodyLockInterface(), hitResult.mBodyID);
    if (lock.Succeeded()) {
        const JPH::Body& b = lock.GetBody();
        outHit.objIndex = static_cast<int>(b.GetUserData());
        JPH::Vec3 n = b.GetWorldSpaceSurfaceNormal(hitResult.mSubShapeID2, hitPt);
        outHit.normal = glm::vec3(n.GetX(), n.GetY(), n.GetZ());
        auto it = impl->objIndexToRecord.find(outHit.objIndex);
        if (it != impl->objIndexToRecord.end()) {
            outHit.uuid = impl->bodies[it->second].uuid;
        }
    }
    return true;
}

// ============================================================================
// [FIX-58] JOLT CONSTRAINTS / JOINTS (FIXED, HINGE, SPRING/DISTANCE, 6-DOF)
// ============================================================================
bool PhysicsWorld::createJoint(int objIndexA, int objIndexB, const PhysicsJointComponent& cfg, const glm::vec3& worldAnchor) {
    if (!impl->simulating || !impl->physicsSystem) return false;
    auto itA = impl->objIndexToRecord.find(objIndexA);
    if (itA == impl->objIndexToRecord.end()) return false;
    JPH::BodyID idA = impl->bodies[itA->second].bodyId;

    JPH::BodyID idB;
    bool fixedToWorld = true;
    if (objIndexB >= 0 && objIndexB != objIndexA) {
        auto itB = impl->objIndexToRecord.find(objIndexB);
        if (itB != impl->objIndexToRecord.end()) {
            idB = impl->bodies[itB->second].bodyId;
            fixedToWorld = false;
        }
    }

    glm::vec3 axis = cfg.axis;
    float aLen = glm::length(axis);
    axis = (aLen > 1e-4f) ? (axis / aLen) : glm::vec3(0.0f, 1.0f, 0.0f);
    glm::vec3 normAxis = MakePerpVec3(axis);

    JPH::Ref<JPH::TwoBodyConstraint> created;
    auto buildWithBodies = [&](JPH::Body& b1, JPH::Body& b2) {
        const JPH::RVec3 anchor(worldAnchor.x, worldAnchor.y, worldAnchor.z);
        const JPH::Vec3 jAxis(axis.x, axis.y, axis.z);
        const JPH::Vec3 jNorm(normAxis.x, normAxis.y, normAxis.z);

        switch (cfg.type) {
            case PhysicsJointType::Fixed: {
                JPH::FixedConstraintSettings s;
                s.mSpace = JPH::EConstraintSpace::WorldSpace;
                s.mAutoDetectPoint = true;
                created = s.Create(b1, b2);
                break;
            }
            case PhysicsJointType::Hinge: {
                JPH::HingeConstraintSettings s;
                s.mSpace       = JPH::EConstraintSpace::WorldSpace;
                s.mPoint1      = anchor;
                s.mPoint2      = anchor;
                s.mHingeAxis1  = jAxis;
                s.mHingeAxis2  = jAxis;
                s.mNormalAxis1 = jNorm;
                s.mNormalAxis2 = jNorm;
                if (cfg.enableLimits) {
                    float minR = glm::radians(std::clamp(cfg.minAngleDeg, -179.0f, 0.0f));
                    float maxR = glm::radians(std::clamp(cfg.maxAngleDeg, 0.0f, 179.0f));
                    s.mLimitsMin = minR;
                    s.mLimitsMax = maxR;
                }
                s.mMotorSettings.SetTorqueLimit(std::max(0.1f, cfg.motorMaxTorque));
                created = s.Create(b1, b2);
                if (created && cfg.enableMotor) {
                    auto* hc = static_cast<JPH::HingeConstraint*>(created.GetPtr());
                    hc->SetMotorState(JPH::EMotorState::Velocity);
                    hc->SetTargetAngularVelocity(cfg.motorTargetVelocity);
                }
                break;
            }
            case PhysicsJointType::SpringDistance: {
                JPH::DistanceConstraintSettings s;
                s.mSpace = JPH::EConstraintSpace::WorldSpace;
                s.mPoint1 = anchor;
                s.mPoint2 = fixedToWorld ? (anchor + JPH::RVec3(0.0f, 0.0f, std::max(0.2f, cfg.maxDistance))) : b2.GetCenterOfMassPosition();
                s.mMinDistance = std::max(0.0f, cfg.minDistance);
                s.mMaxDistance = std::max(s.mMinDistance + 0.01f, cfg.maxDistance);
                s.mLimitsSpringSettings.mMode      = JPH::ESpringMode::FrequencyAndDamping;
                s.mLimitsSpringSettings.mFrequency = std::max(0.1f, cfg.springFrequencyHz);
                s.mLimitsSpringSettings.mDamping   = std::clamp(cfg.springDamping, 0.0f, 1.0f);
                created = s.Create(b1, b2);
                break;
            }
            case PhysicsJointType::Configurable6DOF: {
                JPH::SixDOFConstraintSettings s;
                s.mSpace     = JPH::EConstraintSpace::WorldSpace;
                s.mPosition1 = anchor;
                s.mPosition2 = anchor;
                s.mAxisX1    = jAxis;
                s.mAxisY1    = jNorm;
                s.mAxisX2    = jAxis;
                s.mAxisY2    = jNorm;
                if (cfg.enableLimits) {
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::TranslationX, -std::abs(cfg.linearLimitHalf.x), std::abs(cfg.linearLimitHalf.x));
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::TranslationY, -std::abs(cfg.linearLimitHalf.y), std::abs(cfg.linearLimitHalf.y));
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::TranslationZ, -std::abs(cfg.linearLimitHalf.z), std::abs(cfg.linearLimitHalf.z));
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::RotationX, -glm::radians(std::clamp(cfg.angularLimitDeg.x, 1.0f, 179.0f)), glm::radians(std::clamp(cfg.angularLimitDeg.x, 1.0f, 179.0f)));
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::RotationY, -glm::radians(std::clamp(cfg.angularLimitDeg.y, 1.0f, 179.0f)), glm::radians(std::clamp(cfg.angularLimitDeg.y, 1.0f, 179.0f)));
                    s.SetLimitedAxis(JPH::SixDOFConstraintSettings::RotationZ, -glm::radians(std::clamp(cfg.angularLimitDeg.z, 1.0f, 179.0f)), glm::radians(std::clamp(cfg.angularLimitDeg.z, 1.0f, 179.0f)));
                }
                created = s.Create(b1, b2);
                break;
            }
        }
    };

    if (fixedToWorld) {
        JPH::BodyLockWrite lockA(impl->physicsSystem->GetBodyLockInterface(), idA);
        if (!lockA.Succeeded()) return false;
        buildWithBodies(lockA.GetBody(), JPH::Body::sFixedToWorld);
    } else {
        JPH::BodyID pair[2] = { idA, idB };
        JPH::BodyLockMultiWrite lock(impl->physicsSystem->GetBodyLockInterface(), pair, 2);
        JPH::Body* bA = lock.GetBody(0);
        JPH::Body* bB = lock.GetBody(1);
        if (!bA || !bB) return false;
        buildWithBodies(*bA, *bB);
    }

    if (!created) return false;
    impl->physicsSystem->AddConstraint(created.GetPtr());
    impl->joints.push_back({ objIndexA, objIndexB, cfg.type, created });
    return true;
}

float PhysicsWorld::getHingeAngleDeg(int objIndex) const {
    if (!impl->simulating) return 0.0f;
    for (const auto& jr : impl->joints) {
        if (jr.objIndexA == objIndex && jr.type == PhysicsJointType::Hinge && jr.constraint) {
            auto* hc = static_cast<const JPH::HingeConstraint*>(jr.constraint.GetPtr());
            return glm::degrees(hc->GetCurrentAngle());
        }
    }
    return 0.0f;
}

int PhysicsWorld::getActiveJointCount() const {
    return impl ? static_cast<int>(impl->joints.size()) : 0;
}

// ============================================================================
// [FIX-58] AUTO-GENERATED HUMANOID RAGDOLL + PHYSICAL ANIMATION BLENDING
// ============================================================================
int PhysicsWorld::buildHumanoidRagdoll(int objIndex, GameObject& actor) {
    if (!impl->simulating || !impl->physicsSystem || !actor.skeleton.enabled || actor.skeleton.bones.empty()) return 0;
    destroyRagdoll(objIndex);

    auto& skel = actor.skeleton;
    if (!skel.humanoidAvatar.configured) {
        Cogent::Animation::SkeletonSystem::AutoMapHumanoidAvatar(skel);
    }
    const auto& av = skel.humanoidAvatar;

    struct LimbDef {
        HumanoidBoneSlot slot;
        HumanoidBoneSlot childSlot;
        int              parentDefIdx;
        float            radius;
        float            defaultLen;
        float            massFrac;
        bool             isHinge;
        float            swingConeDeg;
    };

    const LimbDef defs[10] = {
        { HumanoidBoneSlot::Hips,          HumanoidBoneSlot::Spine,         -1, 0.14f, 0.24f, 0.22f, false, 30.0f },
        { HumanoidBoneSlot::Spine,         HumanoidBoneSlot::Head,           0, 0.14f, 0.36f, 0.24f, false, 35.0f },
        { HumanoidBoneSlot::Head,          HumanoidBoneSlot::Count,          1, 0.11f, 0.22f, 0.08f, false, 40.0f },
        { HumanoidBoneSlot::LeftUpperArm,  HumanoidBoneSlot::LeftLowerArm,   1, 0.06f, 0.28f, 0.05f, false, 70.0f },
        { HumanoidBoneSlot::LeftLowerArm,  HumanoidBoneSlot::LeftHand,       3, 0.05f, 0.26f, 0.04f, true,  65.0f },
        { HumanoidBoneSlot::RightUpperArm, HumanoidBoneSlot::RightLowerArm,  1, 0.06f, 0.28f, 0.05f, false, 70.0f },
        { HumanoidBoneSlot::RightLowerArm, HumanoidBoneSlot::RightHand,      5, 0.05f, 0.26f, 0.04f, true,  65.0f },
        { HumanoidBoneSlot::LeftUpperLeg,  HumanoidBoneSlot::LeftLowerLeg,   0, 0.08f, 0.40f, 0.09f, false, 60.0f },
        { HumanoidBoneSlot::LeftLowerLeg,  HumanoidBoneSlot::LeftFoot,       7, 0.06f, 0.38f, 0.05f, true,  65.0f },
        { HumanoidBoneSlot::RightUpperLeg, HumanoidBoneSlot::RightLowerLeg,  0, 0.08f, 0.40f, 0.09f, false, 60.0f }
    };

    RagdollRuntime rt{};
    rt.objIndex = objIndex;
    rt.groupFilter = new JPH::GroupFilterTable(16);
    const JPH::CollisionGroup::GroupID groupId = impl->nextRagdollGroupId++;
    JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();

    int defToLimb[10];
    for (int k = 0; k < 10; ++k) defToLimb[k] = -1;

    const float totalMass = std::max(10.0f, actor.ragdoll.totalMassKg);
    const uint8_t objLayer = static_cast<uint8_t>(actor.layer & 31u);

    for (int k = 0; k < 10; ++k) {
        int bIdx = av.getBone(defs[k].slot);
        if (bIdx < 0 || bIdx >= static_cast<int>(skel.bones.size())) continue;

        const glm::mat4 boneWorldMat = actor.model * skel.bones[static_cast<size_t>(bIdx)].currentLocalMatrix;
        glm::vec3 bPos, bScale;
        glm::quat bRot;
        DecomposeTRS(boneWorldMat, bPos, bRot, bScale);

        glm::vec3 endPos = bPos + glm::vec3(0.0f, 0.0f, defs[k].defaultLen);
        if (defs[k].childSlot != HumanoidBoneSlot::Count) {
            int cIdx = av.getBone(defs[k].childSlot);
            if (cIdx >= 0 && cIdx < static_cast<int>(skel.bones.size())) {
                glm::vec3 cPos = glm::vec3((actor.model * skel.bones[static_cast<size_t>(cIdx)].currentLocalMatrix)[3]);
                if (glm::length(cPos - bPos) > 0.04f) endPos = cPos;
            }
        }

        const glm::vec3 seg = endPos - bPos;
        const float segLen = std::clamp(glm::length(seg), 0.12f, 0.75f);
        const glm::vec3 midPos = bPos + seg * 0.5f;
        const glm::vec3 dir = (glm::length(seg) > 1e-4f) ? glm::normalize(seg) : glm::vec3(0.0f, 0.0f, 1.0f);

        glm::quat bodyRot(1.0f, 0.0f, 0.0f, 0.0f);
        float dotY = std::clamp(glm::dot(glm::vec3(0.0f, 1.0f, 0.0f), dir), -1.0f, 1.0f);
        if (dotY < 0.9999f) {
            if (dotY < -0.9999f) {
                bodyRot = glm::angleAxis(3.14159265f, glm::vec3(1.0f, 0.0f, 0.0f));
            } else {
                bodyRot = glm::normalize(glm::angleAxis(std::acos(dotY), glm::normalize(glm::cross(glm::vec3(0.0f, 1.0f, 0.0f), dir))));
            }
        }

        const float rad = defs[k].radius;
        const float halfCyl = std::max(0.02f, segLen * 0.5f - rad);
        JPH::CapsuleShapeSettings cs(halfCyl, rad);
        auto shapeRes = cs.Create();
        if (!shapeRes.IsValid()) continue;

        JPH::BodyCreationSettings bcs(
            shapeRes.Get(),
            JPH::RVec3(midPos.x, midPos.y, midPos.z),
            JPH::Quat(bodyRot.x, bodyRot.y, bodyRot.z, bodyRot.w),
            JPH::EMotionType::Dynamic,
            Layers::Encode(true, objLayer)
        );
        bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        bcs.mMassPropertiesOverride.mMass = std::max(0.5f, totalMass * defs[k].massFrac);
        bcs.mLinearDamping  = std::clamp(actor.ragdoll.linearDamping, 0.0f, 1.0f);
        bcs.mAngularDamping = std::clamp(actor.ragdoll.angularDamping, 0.0f, 1.0f);
        bcs.mFriction       = 0.65f;
        bcs.mRestitution    = 0.15f;
        bcs.mUserData       = static_cast<JPH::uint64>(objIndex);
        const JPH::CollisionGroup::SubGroupID subId = static_cast<JPH::CollisionGroup::SubGroupID>(rt.limbs.size());
        bcs.mCollisionGroup = JPH::CollisionGroup(rt.groupFilter.GetPtr(), groupId, subId);

        JPH::BodyID bid = bodyInterface.CreateAndAddBody(bcs, JPH::EActivation::Activate);
        if (bid.IsInvalid()) continue;

        RagdollLimbRecord lr{};
        lr.boneIndex         = bIdx;
        lr.parentLimbIdx     = (defs[k].parentDefIdx >= 0) ? defToLimb[defs[k].parentDefIdx] : -1;
        lr.bodyId            = bid;
        lr.localOffsetToBone = glm::inverse(bodyRot) * (bPos - midPos);
        lr.bodyToBoneRot     = glm::normalize(glm::inverse(bodyRot) * bRot);

        const int limbIdx = static_cast<int>(rt.limbs.size());
        defToLimb[k] = limbIdx;
        rt.limbs.push_back(lr);

        if (lr.parentLimbIdx >= 0) {
            rt.groupFilter->DisableCollision(
                static_cast<JPH::CollisionGroup::SubGroupID>(lr.parentLimbIdx),
                static_cast<JPH::CollisionGroup::SubGroupID>(limbIdx)
            );
            JPH::BodyID pair[2] = { rt.limbs[static_cast<size_t>(lr.parentLimbIdx)].bodyId, bid };
            JPH::BodyLockMultiWrite lock(impl->physicsSystem->GetBodyLockInterface(), pair, 2);
            JPH::Body* bParent = lock.GetBody(0);
            JPH::Body* bChild  = lock.GetBody(1);
            if (bParent && bChild) {
                JPH::SwingTwistConstraintSettings st;
                st.mSpace               = JPH::EConstraintSpace::WorldSpace;
                st.mPosition1           = JPH::RVec3(bPos.x, bPos.y, bPos.z);
                st.mPosition2           = JPH::RVec3(bPos.x, bPos.y, bPos.z);
                glm::vec3 perp          = MakePerpVec3(dir);
                st.mTwistAxis1          = JPH::Vec3(dir.x, dir.y, dir.z);
                st.mTwistAxis2          = JPH::Vec3(dir.x, dir.y, dir.z);
                st.mPlaneAxis1          = JPH::Vec3(perp.x, perp.y, perp.z);
                st.mPlaneAxis2          = JPH::Vec3(perp.x, perp.y, perp.z);
                float coneRad           = glm::radians(defs[k].swingConeDeg);
                st.mNormalHalfConeAngle = coneRad;
                st.mPlaneHalfConeAngle  = defs[k].isHinge ? glm::radians(12.0f) : coneRad;
                st.mTwistMinAngle       = glm::radians(-25.0f);
                st.mTwistMaxAngle       = glm::radians( 25.0f);
                st.mMaxFrictionTorque   = 2.0f;
                JPH::Ref<JPH::TwoBodyConstraint> c = st.Create(*bParent, *bChild);
                if (c) {
                    impl->physicsSystem->AddConstraint(c.GetPtr());
                    rt.constraints.push_back(c);
                }
            }
        }
    }

    const int count = static_cast<int>(rt.limbs.size());
    if (count > 0) {
        impl->ragdolls[objIndex] = std::move(rt);
        impl->physicsSystem->OptimizeBroadPhase();
    }
    return count;
}

bool PhysicsWorld::syncRagdollToSkeleton(int objIndex, GameObject& actor) {
    if (!impl->simulating || !impl->physicsSystem) return false;
    auto it = impl->ragdolls.find(objIndex);
    if (it == impl->ragdolls.end() || it->second.limbs.empty()) return false;

    const auto& rt = it->second;
    auto& skel = actor.skeleton;
    JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();
    const float blend = std::clamp(actor.ragdoll.physicalAnimBlend, 0.0f, 1.0f);
    const glm::mat4 invActorModel = glm::inverse(actor.model);

    for (const auto& limb : rt.limbs) {
        if (limb.boneIndex < 0 || limb.boneIndex >= static_cast<int>(skel.bones.size())) continue;
        JPH::RVec3 jp;
        JPH::Quat  jr;
        bodyInterface.GetPositionAndRotation(limb.bodyId, jp, jr);

        glm::vec3 bWorldPos(static_cast<float>(jp.GetX()), static_cast<float>(jp.GetY()), static_cast<float>(jp.GetZ()));
        glm::quat bWorldRot(jr.GetW(), jr.GetX(), jr.GetY(), jr.GetZ());
        if (!std::isfinite(bWorldPos.x) || !std::isfinite(bWorldRot.w)) continue;

        glm::vec3 boneOriginW = bWorldPos + (bWorldRot * limb.localOffsetToBone);
        glm::quat boneRotW    = glm::normalize(bWorldRot * limb.bodyToBoneRot);
        glm::mat4 ragBoneLocal = invActorModel * (glm::translate(glm::mat4(1.0f), boneOriginW) * glm::mat4_cast(boneRotW));

        auto& b = skel.bones[static_cast<size_t>(limb.boneIndex)];
        if (blend > 0.001f) {
            glm::vec3 rP, rS, aP, aS;
            glm::quat rQ, aQ;
            DecomposeTRS(ragBoneLocal, rP, rQ, rS);
            DecomposeTRS(b.basePoseLocalMatrix, aP, aQ, aS);
            if (glm::dot(rQ, aQ) < 0.0f) aQ = -aQ;
            glm::vec3 outP = glm::mix(rP, aP, blend);
            glm::quat outQ = glm::normalize(glm::slerp(rQ, aQ, blend));
            b.currentLocalMatrix = glm::translate(glm::mat4(1.0f), outP) * glm::mat4_cast(outQ);
        } else {
            b.currentLocalMatrix = ragBoneLocal;
        }
    }

    Cogent::Animation::IKSolver::RefreshSkinPalette(actor);
    return true;
}

void PhysicsWorld::destroyRagdoll(int objIndex) {
    if (!impl || !impl->physicsSystem) return;
    auto it = impl->ragdolls.find(objIndex);
    if (it == impl->ragdolls.end()) return;
    for (auto& c : it->second.constraints) {
        if (c) impl->physicsSystem->RemoveConstraint(c.GetPtr());
    }
    JPH::BodyInterface& bi = impl->physicsSystem->GetBodyInterface();
    std::vector<JPH::BodyID> ids;
    for (const auto& l : it->second.limbs) {
        if (!l.bodyId.IsInvalid()) ids.push_back(l.bodyId);
    }
    if (!ids.empty()) {
        bi.RemoveBodies(ids.data(), static_cast<int>(ids.size()));
        bi.DestroyBodies(ids.data(), static_cast<int>(ids.size()));
    }
    impl->ragdolls.erase(it);
}

bool PhysicsWorld::hasActiveRagdoll(int objIndex) const {
    return impl && (impl->ragdolls.find(objIndex) != impl->ragdolls.end());
}

int PhysicsWorld::getActiveRagdollLimbCount(int objIndex) const {
    if (!impl) return 0;
    auto it = impl->ragdolls.find(objIndex);
    return (it != impl->ragdolls.end()) ? static_cast<int>(it->second.limbs.size()) : 0;
}

// ============================================================================
// [FIX-58] RADIAL IMPULSE (EXPLOSION / SHOCKWAVE)
// ============================================================================
int PhysicsWorld::applyRadialImpulse(
    const glm::vec3& center,
    float            radius,
    float            impulseStrength,
    float            upwardLift,
    bool             linearFalloff
) {
    if (!impl->simulating || !impl->physicsSystem || radius <= 0.001f) return 0;
    JPH::BodyInterface& bodyInterface = impl->physicsSystem->GetBodyInterface();
    int affected = 0;

    auto pushBody = [&](JPH::BodyID bid) {
        JPH::RVec3 jp = bodyInterface.GetCenterOfMassPosition(bid);
        glm::vec3 pos(static_cast<float>(jp.GetX()), static_cast<float>(jp.GetY()), static_cast<float>(jp.GetZ()));
        glm::vec3 diff = pos - center;
        float dist = glm::length(diff);
        if (dist > radius) return;
        float falloff = linearFalloff ? std::clamp(1.0f - dist / radius, 0.0f, 1.0f) : 1.0f;
        glm::vec3 dir = (dist > 1e-4f) ? (diff / dist) : glm::vec3(0.0f, 0.0f, 1.0f);
        dir.z += upwardLift;
        float dl = glm::length(dir);
        if (dl > 1e-4f) dir /= dl;
        glm::vec3 imp = dir * (impulseStrength * falloff);
        bodyInterface.AddImpulse(bid, JPH::Vec3(imp.x, imp.y, imp.z));
        ++affected;
    };

    for (const auto& rec : impl->bodies) {
        if (rec.motionType != PhysicsMotionType::Dynamic) continue;
        pushBody(rec.bodyId);
    }
    for (const auto& kv : impl->ragdolls) {
        for (const auto& l : kv.second.limbs) {
            pushBody(l.bodyId);
        }
    }
    return affected;
}

// ============================================================================
// [FIX-58] SPATIAL QUERIES: SPHERE/BOX/CAPSULE CAST & OVERLAP (JOLT NARROWPHASE)
// ============================================================================
namespace {

bool RunShapeCast(
    const JPH::PhysicsSystem& sys,
    const std::vector<BodyRecord>& bodies,
    const std::unordered_map<int, size_t>& objMap,
    const JPH::Shape* shape,
    const glm::vec3& origin,
    const glm::vec3& direction,
    float maxDistance,
    RaycastHit& outHit,
    uint32_t layerMask
) {
    outHit = {};
    if (!shape || maxDistance <= 0.0f) return false;
    float dLen = glm::length(direction);
    if (dLen < 1e-5f) return false;
    glm::vec3 dir = (direction / dLen) * maxDistance;

    JPH::RMat44 startMat = JPH::RMat44::sTranslation(JPH::RVec3(origin.x, origin.y, origin.z));
    JPH::RShapeCast sc = JPH::RShapeCast::sFromWorldTransform(
        shape, JPH::Vec3::sReplicate(1.0f), startMat, JPH::Vec3(dir.x, dir.y, dir.z));

    JPH::ShapeCastSettings settings;
    settings.mReturnDeepestPoint = true;
    JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
    JPH::BroadPhaseLayerFilter bpFilter;
    LayerMaskObjectFilter objFilter(layerMask);

    sys.GetNarrowPhaseQuery().CastShape(sc, settings, JPH::RVec3::sZero(), collector, bpFilter, objFilter);
    if (!collector.HadHit()) return false;

    const JPH::ShapeCastResult& hr = collector.mHit;
    outHit.hit      = true;
    outHit.distance = hr.mFraction * maxDistance;
    outHit.point    = glm::vec3(hr.mContactPointOn2.GetX(), hr.mContactPointOn2.GetY(), hr.mContactPointOn2.GetZ());
    JPH::Vec3 nrm   = -hr.mPenetrationAxis.NormalizedOr(JPH::Vec3::sAxisZ());
    outHit.normal   = glm::vec3(nrm.GetX(), nrm.GetY(), nrm.GetZ());

    JPH::BodyLockRead lock(sys.GetBodyLockInterface(), hr.mBodyID2);
    if (lock.Succeeded()) {
        outHit.objIndex = static_cast<int>(lock.GetBody().GetUserData());
        auto it = objMap.find(outHit.objIndex);
        if (it != objMap.end()) outHit.uuid = bodies[it->second].uuid;
    }
    return true;
}

std::vector<int> RunShapeOverlap(
    const JPH::PhysicsSystem& sys,
    const JPH::Shape* shape,
    const glm::vec3& center,
    uint32_t layerMask
) {
    std::vector<int> hits;
    if (!shape) return hits;

    JPH::RMat44 xf = JPH::RMat44::sTranslation(JPH::RVec3(center.x, center.y, center.z));
    JPH::CollideShapeSettings settings;
    JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
    JPH::BroadPhaseLayerFilter bpFilter;
    LayerMaskObjectFilter objFilter(layerMask);

    sys.GetNarrowPhaseQuery().CollideShape(shape, JPH::Vec3::sReplicate(1.0f), xf, settings, JPH::RVec3::sZero(), collector, bpFilter, objFilter);
    for (const auto& h : collector.mHits) {
        JPH::BodyLockRead lock(sys.GetBodyLockInterface(), h.mBodyID2);
        if (lock.Succeeded()) {
            int idx = static_cast<int>(lock.GetBody().GetUserData());
            if (std::find(hits.begin(), hits.end(), idx) == hits.end()) {
                hits.push_back(idx);
            }
        }
    }
    return hits;
}

} // anonymous namespace

bool PhysicsWorld::sphereCast(const glm::vec3& origin, const glm::vec3& direction, float radius, float maxDistance, RaycastHit& outHit, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return false;
    JPH::SphereShape shape(std::max(0.01f, radius));
    return RunShapeCast(*impl->physicsSystem, impl->bodies, impl->objIndexToRecord, &shape, origin, direction, maxDistance, outHit, layerMask);
}

bool PhysicsWorld::boxCast(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& halfExtents, float maxDistance, RaycastHit& outHit, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return false;
    JPH::BoxShape shape(JPH::Vec3(std::max(0.02f, halfExtents.x), std::max(0.02f, halfExtents.y), std::max(0.02f, halfExtents.z)));
    return RunShapeCast(*impl->physicsSystem, impl->bodies, impl->objIndexToRecord, &shape, origin, direction, maxDistance, outHit, layerMask);
}

bool PhysicsWorld::capsuleCast(const glm::vec3& origin, const glm::vec3& direction, float radius, float halfHeight, float maxDistance, RaycastHit& outHit, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return false;
    JPH::CapsuleShape shape(std::max(0.02f, halfHeight), std::max(0.01f, radius));
    return RunShapeCast(*impl->physicsSystem, impl->bodies, impl->objIndexToRecord, &shape, origin, direction, maxDistance, outHit, layerMask);
}

std::vector<int> PhysicsWorld::overlapSphere(const glm::vec3& center, float radius, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return {};
    JPH::SphereShape shape(std::max(0.01f, radius));
    return RunShapeOverlap(*impl->physicsSystem, &shape, center, layerMask);
}

std::vector<int> PhysicsWorld::overlapBox(const glm::vec3& center, const glm::vec3& halfExtents, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return {};
    JPH::BoxShape shape(JPH::Vec3(std::max(0.02f, halfExtents.x), std::max(0.02f, halfExtents.y), std::max(0.02f, halfExtents.z)));
    return RunShapeOverlap(*impl->physicsSystem, &shape, center, layerMask);
}

std::vector<int> PhysicsWorld::overlapCapsule(const glm::vec3& center, float radius, float halfHeight, uint32_t layerMask) const {
    if (!impl->simulating || !impl->physicsSystem) return {};
    JPH::CapsuleShape shape(std::max(0.02f, halfHeight), std::max(0.01f, radius));
    return RunShapeOverlap(*impl->physicsSystem, &shape, center, layerMask);
}

std::vector<CollisionEvent> PhysicsWorld::consumeCollisionEvents() {
    std::lock_guard<std::mutex> lock(impl->eventMutex);
    std::vector<CollisionEvent> out = std::move(impl->pendingEvents);
    impl->pendingEvents.clear();
    return out;
}

bool PhysicsWorld::isSimulating() const {
    return impl && impl->simulating;
}

uint32_t PhysicsWorld::getActiveBodyCount() const {
    return impl ? static_cast<uint32_t>(impl->bodies.size()) : 0u;
}

uint32_t PhysicsWorld::getDynamicBodyCount() const {
    return impl ? impl->dynamicCount : 0u;
}

float PhysicsWorld::getLastStepMs() const {
    return impl ? impl->lastStepMs : 0.0f;
}

uint64_t PhysicsWorld::getTotalCollisionCount() const {
    return impl ? impl->totalCollisionCount.load(std::memory_order_relaxed) : 0ULL;
}

} // namespace Cogent::Physics
