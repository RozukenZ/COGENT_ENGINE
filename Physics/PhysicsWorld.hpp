#pragma once

#include <vector>
#include <memory>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/EngineSettings.hpp"

namespace Cogent::Physics {

struct CollisionEvent {
    uint64_t  uuidA        = 0;
    uint64_t  uuidB        = 0;
    int       objIndexA    = -1;
    int       objIndexB    = -1;
    glm::vec3 contactPoint{0.0f};
    glm::vec3 contactNormal{0.0f, 0.0f, 1.0f};
    float     impactSpeed  = 0.0f;
    bool      isSensor     = false;
};

struct RaycastHit {
    bool      hit      = false;
    int       objIndex = -1;
    uint64_t  uuid     = 0;
    glm::vec3 point{0.0f};
    glm::vec3 normal{0.0f, 0.0f, 1.0f};
    float     distance = 0.0f;
};

struct MeshLocalBounds {
    glm::vec3 min{-0.5f};
    glm::vec3 max{ 0.5f};
    // [PHASE D - v0.5.1] Optional CPU triangle mesh for exact Jolt MeshShape auto-colliders!
    const std::vector<Vertex>*   vertices = nullptr;
    const std::vector<uint32_t>* indices  = nullptr;
};

// pImpl wrapper isolating Jolt Physics headers from Windows/ImGui/Vulkan translation units.
class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();

    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    void init(uint32_t workerThreads = 0);
    void shutdown();

    bool beginSimulation(
        const std::vector<GameObject>& objects,
        const std::vector<MeshLocalBounds>& meshBounds,
        const Cogent::Core::EngineSettings& settings
    );

    void step(
        float deltaTime,
        std::vector<GameObject>& objects,
        const Cogent::Core::EngineSettings& settings
    );

    void endSimulation();

    // Runtime forces / queries (usable by Editor, Blueprints, Luau, Wind & Water Buoyancy!)
    void addImpulse(int objIndex, const glm::vec3& impulse);
    void addForce(int objIndex, const glm::vec3& force);
    void addForceAtPosition(int objIndex, const glm::vec3& force, const glm::vec3& worldPos);
    void addTorque(int objIndex, const glm::vec3& torque);
    void setLinearVelocity(int objIndex, const glm::vec3& velocity);
    glm::vec3 getLinearVelocity(int objIndex) const;
    glm::vec3 getAngularVelocity(int objIndex) const;
    bool raycast(const glm::vec3& origin, const glm::vec3& direction, float maxDistance, RaycastHit& outHit, uint32_t layerMask = ~(1u << 2)) const;

    // [FIX-58] Jolt Physics Constraints/Joints, Auto-Generated Humanoid Ragdoll, Force Fields & Spatial Queries
    bool  createJoint(int objIndexA, int objIndexB, const PhysicsJointComponent& cfg, const glm::vec3& worldAnchor);
    float getHingeAngleDeg(int objIndex) const;
    int   getActiveJointCount() const;

    int   buildHumanoidRagdoll(int objIndex, GameObject& actor);
    bool  syncRagdollToSkeleton(int objIndex, GameObject& actor);
    void  destroyRagdoll(int objIndex);
    bool  hasActiveRagdoll(int objIndex) const;
    int   getActiveRagdollLimbCount(int objIndex) const;

    int   applyRadialImpulse(const glm::vec3& center, float radius, float impulseStrength, float upwardLift = 0.0f, bool linearFalloff = true);

    bool  sphereCast(const glm::vec3& origin, const glm::vec3& direction, float radius, float maxDistance, RaycastHit& outHit, uint32_t layerMask = ~(1u << 2)) const;
    bool  boxCast(const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& halfExtents, float maxDistance, RaycastHit& outHit, uint32_t layerMask = ~(1u << 2)) const;
    bool  capsuleCast(const glm::vec3& origin, const glm::vec3& direction, float radius, float halfHeight, float maxDistance, RaycastHit& outHit, uint32_t layerMask = ~(1u << 2)) const;

    std::vector<int> overlapSphere(const glm::vec3& center, float radius, uint32_t layerMask = ~(1u << 2)) const;
    std::vector<int> overlapBox(const glm::vec3& center, const glm::vec3& halfExtents, uint32_t layerMask = ~(1u << 2)) const;
    std::vector<int> overlapCapsule(const glm::vec3& center, float radius, float halfHeight, uint32_t layerMask = ~(1u << 2)) const;

    std::vector<CollisionEvent> consumeCollisionEvents();

    bool     isSimulating() const;
    uint32_t getActiveBodyCount() const;
    uint32_t getDynamicBodyCount() const;
    float    getLastStepMs() const;
    uint64_t getTotalCollisionCount() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace Cogent::Physics
