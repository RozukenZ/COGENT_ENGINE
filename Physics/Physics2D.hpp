#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include <cstdint>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::Physics {

// ============================================================================
// [FIX-79] 2D PHYSICS ENGINE & 2D PLATFORMER CHARACTER CONTROLLER
//   - Separating Axis Theorem (SAT 2D) for Box2D (OBB), Circle2D & Capsule2D
//   - Minimum Translation Vector (MTV) resolution + Semi-Implicit Euler Solver
//   - One-Way Platform Effector (pass-through when v_y > 0, solid land when v_y <= 0
//     and prevBottom >= platTop - eps)
//   - Exact Analytical 2D Raycast & Swept CircleCast
//   - Platformer Character Controller 2D: Coyote Time (0.10s), Jump Buffering,
//     Variable Jump Height Cut, Slope Handling & Drop-Through
// ============================================================================

enum class Body2DType : int {
    Static    = 0,
    Dynamic   = 1,
    Kinematic = 2
};

enum class Shape2DType : int {
    Box2D     = 0,
    Circle2D  = 1,
    Capsule2D = 2
};

struct Body2D {
    int         actorId           = -1;
    Body2DType  type              = Body2DType::Static;
    Shape2DType shape             = Shape2DType::Box2D;
    glm::vec2   position{ 0.0f };
    glm::vec2   prevPosition{ 0.0f };
    glm::vec2   velocity{ 0.0f };
    float       angleRad          = 0.0f; // CCW rotation in 2D plane (used for Box2D OBB & slopes!)
    glm::vec2   halfExtents{ 0.5f, 0.5f };
    float       radius            = 0.5f;
    float       capsuleHalfHeight = 0.5f; // Half-distance between bottom & top hemisphere centers
    float       mass              = 1.0f;
    float       invMass           = 1.0f;
    float       gravityScale      = 1.0f;
    float       restitution       = 0.15f;
    float       friction          = 0.6f;
    bool        isOneWayPlatform  = false;
    bool        isTrigger         = false;
    uint32_t    layerMask         = 0xFFFFFFFFu;

    float getBottomY() const {
        if (shape == Shape2DType::Circle2D)  return position.y - radius;
        if (shape == Shape2DType::Capsule2D) return position.y - (capsuleHalfHeight + radius);
        const float c = std::abs(std::cos(angleRad));
        const float s = std::abs(std::sin(angleRad));
        return position.y - (halfExtents.x * s + halfExtents.y * c);
    }
    float getPrevBottomY() const {
        return getBottomY() + (prevPosition.y - position.y);
    }
    float getTopY() const {
        if (shape == Shape2DType::Circle2D)  return position.y + radius;
        if (shape == Shape2DType::Capsule2D) return position.y + (capsuleHalfHeight + radius);
        const float c = std::abs(std::cos(angleRad));
        const float s = std::abs(std::sin(angleRad));
        return position.y + (halfExtents.x * s + halfExtents.y * c);
    }
};

struct SAT2DContact {
    bool      hit         = false;
    glm::vec2 normal{ 0.0f, 1.0f }; // Unit normal pointing from B -> A (direction to push A out of B)
    float     penetration = 0.0f;
    glm::vec2 mtv{ 0.0f };          // normal * penetration
    glm::vec2 contactPoint{ 0.0f };
};

struct RaycastHit2D {
    bool      hit       = false;
    int       bodyIndex = -1;
    int       actorId   = -1;
    float     distance  = 0.0f;
    glm::vec2 point{ 0.0f };
    glm::vec2 normal{ 0.0f, 1.0f };
};

struct Character2DInput {
    float moveX         = 0.0f;  // [-1, 1]
    bool  jumpPressed   = false; // Fresh press this frame (or buffered from InputActionSystem!)
    bool  jumpHeld      = false; // Held for full jump height; release triggers variable jump cut
    bool  dropThrough   = false; // Hold down to drop through One-Way platforms
};

struct Character2DState {
    glm::vec2 position{ 0.0f };
    glm::vec2 prevPosition{ 0.0f };
    glm::vec2 velocity{ 0.0f };
    float     radius             = 0.35f;
    float     capsuleHalfHeight  = 0.45f; // Total height = 2*(halfH + radius) = 1.6m
    float     moveSpeed          = 7.0f;
    float     jumpSpeed          = 11.5f;
    float     gravity            = -26.0f;
    float     coyoteTimeSec      = 0.10f; // Allow jumping up to 100 ms after walking off ledge!
    float     jumpBufferSec      = 0.12f; // Buffer Jump press up to 120 ms before landing!
    float     jumpCutMultiplier  = 0.45f; // Variable jump height cut when button released early
    float     maxSlopeDeg        = 46.0f; // Walkable slope limit

    bool      isGrounded         = false;
    bool      jumpedThisStep     = false;
    float     timeSinceGrounded  = 10.0f;
    float     jumpBufferTimer    = 0.0f;
    glm::vec2 groundNormal{ 0.0f, 1.0f };
};

class Physics2DWorld {
public:
    glm::vec2 gravity{ 0.0f, -24.0f };

    void clear() { m_bodies.clear(); }
    int  addBody(const Body2D& body);
    std::vector<Body2D>&       getBodies()       { return m_bodies; }
    const std::vector<Body2D>& getBodies() const { return m_bodies; }

    // Pure SAT 2D & Exact Collision Primitives (public for Unit Tests U26!)
    static SAT2DContact TestOBBvsOBB(const Body2D& a, const Body2D& b);
    static SAT2DContact TestCirclevsCircle(const Body2D& a, const Body2D& b);
    static SAT2DContact TestCirclevsOBB(const Body2D& circle, const Body2D& box);
    static SAT2DContact TestCapsulevsOBB(const Body2D& capsule, const Body2D& box);
    static SAT2DContact TestShapes(const Body2D& a, const Body2D& b);

    // One-Way Platform gate: active ONLY if v_y <= eps AND prevBottom >= platTop - eps AND pushing upward
    static bool ShouldCollideOneWay(const Body2D& mover, const Body2D& platform, const SAT2DContact& contact);

    // Step dynamic RigidBody2D simulation with sub-stepping & impulse resolution
    void step(float dt, int subSteps = 2);

    // Step 2D Platformer Character Controller (Coyote Time, Jump Buffer, Variable Jump, One-Way, Slopes)
    void stepCharacter(Character2DState& ch, const Character2DInput& input, float dt) const;

    // Exact 2D Spatial Queries
    RaycastHit2D raycast2D(
        const glm::vec2& origin,
        const glm::vec2& dir,
        float maxDist,
        uint32_t layerMask = 0xFFFFFFFFu,
        int ignoreActorId = -1
    ) const;

    RaycastHit2D circleCast2D(
        const glm::vec2& origin,
        float castRadius,
        const glm::vec2& dir,
        float maxDist,
        uint32_t layerMask = 0xFFFFFFFFu,
        int ignoreActorId = -1
    ) const;

    // Live Scene Bridge: steps all GameObjects with rigidBody2D / character2D during Play Mode!
    void stepScene(
        std::vector<GameObject>& gameObjects,
        float dt,
        const Character2DInput& playerInput
    );

private:
    std::vector<Body2D> m_bodies;
};

} // namespace Cogent::Physics
