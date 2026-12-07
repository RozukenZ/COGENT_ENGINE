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
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyActivationListener.h>

#include "PhysicsWorld.hpp"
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
                std::max(0.05f, scaledHalf.x),
                std::max(0.05f, scaledHalf.y),
                std::max(0.05f, scaledHalf.z)
            );
            JPH::BoxShapeSettings bs(he);
            bs.mConvexRadius = std::min(0.02f, std::min(he.GetX(), std::min(he.GetY(), he.GetZ())) * 0.25f);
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
    jSettings.mNumVelocitySteps = std::clamp(settings.solverIterations, 2, 32);
    jSettings.mNumPositionSteps = std::max(2, settings.solverIterations / 4);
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

    LOG_INFO("Jolt Physics Simulation Started: " + std::to_string(impl->bodies.size())
        + " bodies (" + std::to_string(impl->dynamicCount) + " dynamic, "
        + std::to_string(impl->bodies.size() - impl->dynamicCount) + " static/kinematic).");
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
}

void PhysicsWorld::endSimulation() {
    if (!impl->initialized || !impl->physicsSystem) {
        impl->simulating = false;
        return;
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
