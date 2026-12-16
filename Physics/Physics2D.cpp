#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Physics2D.hpp"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Cogent::Physics {

namespace {

inline glm::vec2 Rotate2D(const glm::vec2& v, float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    return glm::vec2(v.x * c - v.y * s, v.x * s + v.y * c);
}

inline glm::vec2 InvRotate2D(const glm::vec2& v, float rad) {
    const float c = std::cos(rad), s = std::sin(rad);
    return glm::vec2(v.x * c + v.y * s, -v.x * s + v.y * c);
}

inline void GetOBBCorners(const Body2D& b, glm::vec2 out[4]) {
    const glm::vec2 hx = Rotate2D(glm::vec2(b.halfExtents.x, 0.0f), b.angleRad);
    const glm::vec2 hy = Rotate2D(glm::vec2(0.0f, b.halfExtents.y), b.angleRad);
    out[0] = b.position - hx - hy;
    out[1] = b.position + hx - hy;
    out[2] = b.position + hx + hy;
    out[3] = b.position - hx + hy;
}

inline void ProjectPoints(const glm::vec2 pts[4], const glm::vec2& axis, float& outMin, float& outMax) {
    outMin = outMax = glm::dot(pts[0], axis);
    for (int i = 1; i < 4; ++i) {
        const float p = glm::dot(pts[i], axis);
        if (p < outMin) outMin = p;
        if (p > outMax) outMax = p;
    }
}

// Analytical Ray vs Circle intersection: returns smallest t in [0, maxDist]
bool RayVsCircle(
    const glm::vec2& ro,
    const glm::vec2& rd,
    float maxDist,
    const glm::vec2& center,
    float radius,
    float& outT,
    glm::vec2& outNormal)
{
    const glm::vec2 oc = ro - center;
    const float b = glm::dot(oc, rd);
    const float c = glm::dot(oc, oc) - radius * radius;
    if (c <= 0.0f) {
        // Ray starts inside circle
        outT = 0.0f;
        const float l = glm::length(oc);
        outNormal = (l > 1e-6f) ? (oc / l) : -rd;
        return true;
    }
    const float disc = b * b - c;
    if (disc < 0.0f) return false;
    const float t = -b - std::sqrt(disc);
    if (t < 0.0f || t > maxDist) return false;
    outT = t;
    const glm::vec2 hitPt = ro + rd * t;
    const glm::vec2 n = hitPt - center;
    const float l = glm::length(n);
    outNormal = (l > 1e-6f) ? (n / l) : -rd;
    return true;
}

// Analytical Ray vs OBB (exact transformed Slab Method)
bool RayVsOBB(
    const glm::vec2& ro,
    const glm::vec2& rd,
    float maxDist,
    const glm::vec2& boxCenter,
    const glm::vec2& halfExt,
    float angleRad,
    float& outT,
    glm::vec2& outNormal)
{
    const glm::vec2 lro = InvRotate2D(ro - boxCenter, angleRad);
    const glm::vec2 lrd = InvRotate2D(rd, angleRad);

    float tMin = 0.0f;
    float tMax = maxDist;
    glm::vec2 localN(0.0f, 1.0f);

    for (int axis = 0; axis < 2; ++axis) {
        const float o = (axis == 0) ? lro.x : lro.y;
        const float d = (axis == 0) ? lrd.x : lrd.y;
        const float h = (axis == 0) ? halfExt.x : halfExt.y;
        if (std::abs(d) < 1e-7f) {
            if (o < -h || o > h) return false;
        } else {
            const float invD = 1.0f / d;
            float t1 = (-h - o) * invD;
            float t2 = ( h - o) * invD;
            float sign = -1.0f;
            if (t1 > t2) {
                std::swap(t1, t2);
                sign = 1.0f;
            }
            if (t1 > tMin) {
                tMin = t1;
                localN = (axis == 0) ? glm::vec2(sign, 0.0f) : glm::vec2(0.0f, sign);
            }
            tMax = std::min(tMax, t2);
            if (tMin > tMax) return false;
        }
    }

    if (tMin < 0.0f || tMin > maxDist) return false;
    outT = tMin;
    outNormal = glm::normalize(Rotate2D(localN, angleRad));
    return true;
}

// Analytical Ray vs Rounded-OBB (Minkowski sum of OBB + circle of radius r -> exact CircleCast vs OBB!)
bool RayVsRoundedOBB(
    const glm::vec2& ro,
    const glm::vec2& rd,
    float maxDist,
    const glm::vec2& boxCenter,
    const glm::vec2& halfExt,
    float angleRad,
    float r,
    float& outT,
    glm::vec2& outNormal)
{
    if (r <= 1e-5f) {
        return RayVsOBB(ro, rd, maxDist, boxCenter, halfExt, angleRad, outT, outNormal);
    }

    // Decompose Minkowski-inflated OBB into 2 crossed slabs (expanded X & expanded Y) + 4 corner circles!
    bool hit = false;
    float bestT = maxDist + 1.0f;
    glm::vec2 bestN(0.0f, 1.0f);

    float t = 0.0f;
    glm::vec2 n(0.0f);
    if (RayVsOBB(ro, rd, maxDist, boxCenter, glm::vec2(halfExt.x + r, halfExt.y), angleRad, t, n) && t < bestT) {
        hit = true; bestT = t; bestN = n;
    }
    if (RayVsOBB(ro, rd, maxDist, boxCenter, glm::vec2(halfExt.x, halfExt.y + r), angleRad, t, n) && t < bestT) {
        hit = true; bestT = t; bestN = n;
    }
    const glm::vec2 localCorners[4] = {
        {-halfExt.x, -halfExt.y}, {halfExt.x, -halfExt.y},
        { halfExt.x,  halfExt.y}, {-halfExt.x, halfExt.y}
    };
    for (int i = 0; i < 4; ++i) {
        const glm::vec2 wc = boxCenter + Rotate2D(localCorners[i], angleRad);
        if (RayVsCircle(ro, rd, maxDist, wc, r, t, n) && t < bestT) {
            hit = true; bestT = t; bestN = n;
        }
    }

    if (hit && bestT <= maxDist) {
        outT = bestT;
        outNormal = bestN;
        return true;
    }
    return false;
}

} // namespace

int Physics2DWorld::addBody(const Body2D& body) {
    Body2D b = body;
    b.prevPosition = b.position;
    if (b.type == Body2DType::Static || b.type == Body2DType::Kinematic || b.mass <= 1e-6f) {
        b.invMass = 0.0f;
    } else {
        b.invMass = 1.0f / b.mass;
    }
    m_bodies.push_back(b);
    return static_cast<int>(m_bodies.size()) - 1;
}

SAT2DContact Physics2DWorld::TestOBBvsOBB(const Body2D& a, const Body2D& b) {
    SAT2DContact res{};
    glm::vec2 cA[4], cB[4];
    GetOBBCorners(a, cA);
    GetOBBCorners(b, cB);

    const glm::vec2 axes[4] = {
        glm::normalize(Rotate2D({1.0f, 0.0f}, a.angleRad)),
        glm::normalize(Rotate2D({0.0f, 1.0f}, a.angleRad)),
        glm::normalize(Rotate2D({1.0f, 0.0f}, b.angleRad)),
        glm::normalize(Rotate2D({0.0f, 1.0f}, b.angleRad))
    };

    float minOverlap = std::numeric_limits<float>::max();
    glm::vec2 bestAxis(0.0f, 1.0f);

    for (int i = 0; i < 4; ++i) {
        float minA, maxA, minB, maxB;
        ProjectPoints(cA, axes[i], minA, maxA);
        ProjectPoints(cB, axes[i], minB, maxB);
        const float overlap = std::min(maxA, maxB) - std::max(minA, minB);
        if (overlap <= 0.0f) {
            return res; // Separating axis found!
        }
        if (overlap < minOverlap) {
            minOverlap = overlap;
            bestAxis = axes[i];
        }
    }

    // Orient normal from B -> A so MTV pushes A out of B
    const glm::vec2 d = a.position - b.position;
    if (glm::dot(d, bestAxis) < 0.0f) {
        bestAxis = -bestAxis;
    }

    res.hit          = true;
    res.normal       = bestAxis;
    res.penetration  = minOverlap;
    res.mtv          = bestAxis * minOverlap;
    res.contactPoint = 0.5f * (a.position + b.position);
    return res;
}

SAT2DContact Physics2DWorld::TestCirclevsCircle(const Body2D& a, const Body2D& b) {
    SAT2DContact res{};
    const glm::vec2 d = a.position - b.position;
    const float rSum = a.radius + b.radius;
    const float distSq = glm::dot(d, d);
    if (distSq >= rSum * rSum) return res;

    const float dist = std::sqrt(std::max(0.0f, distSq));
    const glm::vec2 n = (dist > 1e-6f) ? (d / dist) : glm::vec2(0.0f, 1.0f);
    res.hit          = true;
    res.normal       = n;
    res.penetration  = rSum - dist;
    res.mtv          = n * res.penetration;
    res.contactPoint = b.position + n * b.radius;
    return res;
}

SAT2DContact Physics2DWorld::TestCirclevsOBB(const Body2D& circle, const Body2D& box) {
    SAT2DContact res{};
    const glm::vec2 localC = InvRotate2D(circle.position - box.position, box.angleRad);
    const glm::vec2 clamped(
        std::clamp(localC.x, -box.halfExtents.x, box.halfExtents.x),
        std::clamp(localC.y, -box.halfExtents.y, box.halfExtents.y)
    );
    const glm::vec2 diff = localC - clamped;
    const float distSq = glm::dot(diff, diff);

    if (distSq > 1e-10f) {
        if (distSq >= circle.radius * circle.radius) return res;
        const float dist = std::sqrt(distSq);
        const glm::vec2 localN = diff / dist;
        res.hit          = true;
        res.normal       = glm::normalize(Rotate2D(localN, box.angleRad));
        res.penetration  = circle.radius - dist;
        res.mtv          = res.normal * res.penetration;
        res.contactPoint = box.position + Rotate2D(clamped, box.angleRad);
        return res;
    }

    // Circle center is inside OBB: pick closest face exit
    const float dx = box.halfExtents.x - std::abs(localC.x);
    const float dy = box.halfExtents.y - std::abs(localC.y);
    glm::vec2 localN(0.0f, 1.0f);
    float pen = 0.0f;
    if (dx < dy) {
        localN = glm::vec2(localC.x >= 0.0f ? 1.0f : -1.0f, 0.0f);
        pen = dx + circle.radius;
    } else {
        localN = glm::vec2(0.0f, localC.y >= 0.0f ? 1.0f : -1.0f);
        pen = dy + circle.radius;
    }
    res.hit          = true;
    res.normal       = glm::normalize(Rotate2D(localN, box.angleRad));
    res.penetration  = pen;
    res.mtv          = res.normal * pen;
    res.contactPoint = circle.position;
    return res;
}

SAT2DContact Physics2DWorld::TestCapsulevsOBB(const Body2D& capsule, const Body2D& box) {
    // Evaluate bottom, center, and top hemispheres + nearest spine point to box center -> deepest MTV
    const glm::vec2 pBot(capsule.position.x, capsule.position.y - capsule.capsuleHalfHeight);
    const glm::vec2 pTop(capsule.position.x, capsule.position.y + capsule.capsuleHalfHeight);

    // Closest point on capsule vertical segment to box's projected Y
    const float clampedY = std::clamp(box.position.y, pBot.y, pTop.y);
    const glm::vec2 probes[4] = {
        pBot,
        pTop,
        glm::vec2(capsule.position.x, clampedY),
        capsule.position
    };

    SAT2DContact best{};
    Body2D probeCircle = capsule;
    probeCircle.shape = Shape2DType::Circle2D;
    for (int i = 0; i < 4; ++i) {
        probeCircle.position = probes[i];
        SAT2DContact c = TestCirclevsOBB(probeCircle, box);
        if (c.hit && (!best.hit || c.penetration > best.penetration)) {
            best = c;
        }
    }
    return best;
}

SAT2DContact Physics2DWorld::TestShapes(const Body2D& a, const Body2D& b) {
    if (a.shape == Shape2DType::Box2D && b.shape == Shape2DType::Box2D) {
        return TestOBBvsOBB(a, b);
    }
    if (a.shape == Shape2DType::Circle2D && b.shape == Shape2DType::Circle2D) {
        return TestCirclevsCircle(a, b);
    }
    if (a.shape == Shape2DType::Circle2D && b.shape == Shape2DType::Box2D) {
        return TestCirclevsOBB(a, b);
    }
    if (a.shape == Shape2DType::Box2D && b.shape == Shape2DType::Circle2D) {
        SAT2DContact c = TestCirclevsOBB(b, a);
        if (c.hit) { c.normal = -c.normal; c.mtv = -c.mtv; }
        return c;
    }
    if (a.shape == Shape2DType::Capsule2D && b.shape == Shape2DType::Box2D) {
        return TestCapsulevsOBB(a, b);
    }
    if (a.shape == Shape2DType::Box2D && b.shape == Shape2DType::Capsule2D) {
        SAT2DContact c = TestCapsulevsOBB(b, a);
        if (c.hit) { c.normal = -c.normal; c.mtv = -c.mtv; }
        return c;
    }
    if (a.shape == Shape2DType::Capsule2D && b.shape == Shape2DType::Circle2D) {
        Body2D tmp = a;
        tmp.shape = Shape2DType::Circle2D;
        tmp.position.y = std::clamp(b.position.y, a.position.y - a.capsuleHalfHeight, a.position.y + a.capsuleHalfHeight);
        return TestCirclevsCircle(tmp, b);
    }
    if (a.shape == Shape2DType::Circle2D && b.shape == Shape2DType::Capsule2D) {
        Body2D tmp = b;
        tmp.shape = Shape2DType::Circle2D;
        tmp.position.y = std::clamp(a.position.y, b.position.y - b.capsuleHalfHeight, b.position.y + b.capsuleHalfHeight);
        return TestCirclevsCircle(a, tmp);
    }
    // Capsule vs Capsule
    Body2D ca = a, cb = b;
    ca.shape = cb.shape = Shape2DType::Circle2D;
    const float midY = 0.5f * (a.position.y + b.position.y);
    ca.position.y = std::clamp(midY, a.position.y - a.capsuleHalfHeight, a.position.y + a.capsuleHalfHeight);
    cb.position.y = std::clamp(midY, b.position.y - b.capsuleHalfHeight, b.position.y + b.capsuleHalfHeight);
    return TestCirclevsCircle(ca, cb);
}

bool Physics2DWorld::ShouldCollideOneWay(const Body2D& mover, const Body2D& platform, const SAT2DContact& contact) {
    if (!platform.isOneWayPlatform) return true;
    // One-Way Platform Rule:
    //   1. Moving downward or resting: v_y <= 0.05
    //   2. Previous frame foot bottom was at or above platform top (within epsilon = 0.08m)
    //   3. Contact normal pushes upward (landing on top surface!)
    constexpr float kEps = 0.08f;
    if (mover.velocity.y > 0.05f) return false;
    if (contact.normal.y < 0.55f) return false;
    return mover.getPrevBottomY() >= (platform.getTopY() - kEps);
}

void Physics2DWorld::step(float dt, int subSteps) {
    if (dt <= 0.0f || m_bodies.empty()) return;
    const int steps = std::clamp(subSteps, 1, 8);
    const float h = std::min(dt, 0.05f) / static_cast<float>(steps);

    for (int s = 0; s < steps; ++s) {
        // 1. Semi-Implicit Euler integration
        for (auto& b : m_bodies) {
            b.prevPosition = b.position;
            if (b.type == Body2DType::Dynamic) {
                b.velocity += gravity * (b.gravityScale * h);
                b.position += b.velocity * h;
            }
        }

        // 2. Pairwise SAT detection + MTV positional & velocity impulse resolution
        const size_t N = m_bodies.size();
        for (size_t i = 0; i < N; ++i) {
            for (size_t j = i + 1; j < N; ++j) {
                auto& a = m_bodies[i];
                auto& b = m_bodies[j];
                if (a.isTrigger || b.isTrigger) continue;
                if (a.invMass == 0.0f && b.invMass == 0.0f) continue;
                if ((a.layerMask & b.layerMask) == 0u) continue;

                SAT2DContact c = TestShapes(a, b);
                if (!c.hit) continue;

                if (b.isOneWayPlatform && !ShouldCollideOneWay(a, b, c)) continue;
                if (a.isOneWayPlatform) {
                    SAT2DContact flipped = c;
                    flipped.normal = -c.normal;
                    flipped.mtv    = -c.mtv;
                    if (!ShouldCollideOneWay(b, a, flipped)) continue;
                }

                const float invSum = a.invMass + b.invMass;
                if (invSum <= 0.0f) continue;

                // Positional MTV separation
                const glm::vec2 corr = c.mtv / invSum;
                a.position += corr * a.invMass;
                b.position -= corr * b.invMass;

                // Relative normal velocity impulse
                const glm::vec2 rv = a.velocity - b.velocity;
                const float velAlongN = glm::dot(rv, c.normal);
                if (velAlongN < 0.0f) {
                    const float e = std::min(a.restitution, b.restitution);
                    const float jImp = -(1.0f + e) * velAlongN / invSum;
                    const glm::vec2 impulse = jImp * c.normal;
                    a.velocity += impulse * a.invMass;
                    b.velocity -= impulse * b.invMass;
                }
            }
        }
    }
}

void Physics2DWorld::stepCharacter(Character2DState& ch, const Character2DInput& input, float dt) const {
    if (dt <= 0.0f) return;
    const float clampedDt = std::min(dt, 0.05f);
    ch.jumpedThisStep = false;

    // 1. Update Coyote Time & Jump Buffering timers
    if (ch.isGrounded) {
        ch.timeSinceGrounded = 0.0f;
    } else {
        ch.timeSinceGrounded += clampedDt;
    }

    if (input.jumpPressed) {
        ch.jumpBufferTimer = ch.jumpBufferSec;
    } else {
        ch.jumpBufferTimer = std::max(0.0f, ch.jumpBufferTimer - clampedDt);
    }

    // 2. Horizontal movement & Coyote + Buffered Jump execution
    //    Formula: execute jump iff (timeSinceGrounded <= coyoteTimeSec) && (jumpBufferTimer > 0)
    ch.velocity.x = std::clamp(input.moveX, -1.0f, 1.0f) * ch.moveSpeed;

    const bool canCoyoteJump = (ch.timeSinceGrounded <= ch.coyoteTimeSec + 1e-5f);
    if (canCoyoteJump && ch.jumpBufferTimer > 0.0f && !input.dropThrough) {
        ch.velocity.y        = ch.jumpSpeed;
        ch.isGrounded        = false;
        ch.jumpedThisStep    = true;
        ch.timeSinceGrounded = ch.coyoteTimeSec + 1.0f; // Consume coyote window immediately!
        ch.jumpBufferTimer   = 0.0f;
    }

    // Variable Jump Height: release jump while ascending -> crisp cut!
    if (!input.jumpHeld && ch.velocity.y > 0.0f && !ch.jumpedThisStep) {
        ch.velocity.y *= std::clamp(ch.jumpCutMultiplier, 0.1f, 1.0f);
    }

    // 3. Apply Gravity & Sub-stepped Move + SAT Collide-and-Slide
    constexpr int kSub = 2;
    const float h = clampedDt / static_cast<float>(kSub);
    const float minGroundNormalY = std::cos(glm::radians(std::clamp(ch.maxSlopeDeg, 5.0f, 75.0f)));

    bool landedThisFrame = false;
    glm::vec2 bestGroundN(0.0f, 1.0f);

    for (int s = 0; s < kSub; ++s) {
        ch.prevPosition = ch.position;
        ch.velocity.y += ch.gravity * h;
        ch.position   += ch.velocity * h;

        Body2D chBody{};
        chBody.shape             = Shape2DType::Capsule2D;
        chBody.type              = Body2DType::Kinematic;
        chBody.position          = ch.position;
        chBody.prevPosition      = ch.prevPosition;
        chBody.velocity          = ch.velocity;
        chBody.radius            = ch.radius;
        chBody.capsuleHalfHeight = ch.capsuleHalfHeight;

        for (int iter = 0; iter < 3; ++iter) {
            bool anyPush = false;
            for (const auto& solid : m_bodies) {
                if (solid.isTrigger) continue;
                if (solid.type != Body2DType::Static && solid.type != Body2DType::Kinematic) continue;

                chBody.position = ch.position;
                SAT2DContact c = TestShapes(chBody, solid);
                if (!c.hit) continue;

                if (solid.isOneWayPlatform) {
                    if (input.dropThrough) continue;
                    if (!ShouldCollideOneWay(chBody, solid, c)) continue;
                }

                // Resolve MTV overlap
                ch.position += c.mtv;
                anyPush = true;

                // Ground / slope check
                if (c.normal.y >= minGroundNormalY && ch.velocity.y <= 0.1f) {
                    landedThisFrame = true;
                    bestGroundN = c.normal;
                    ch.velocity.y = 0.0f;
                } else {
                    // Remove inward normal velocity component (ceiling bump or steep wall slide)
                    const float vn = glm::dot(ch.velocity, c.normal);
                    if (vn < 0.0f) {
                        ch.velocity -= c.normal * vn;
                    }
                }
            }
            if (!anyPush) break;
        }
    }

    ch.isGrounded   = landedThisFrame;
    ch.groundNormal = landedThisFrame ? bestGroundN : glm::vec2(0.0f, 1.0f);
    if (ch.isGrounded) {
        ch.timeSinceGrounded = 0.0f;
        // If a Jump was buffered while falling and we JUST landed, fire it immediately!
        if (ch.jumpBufferTimer > 0.0f && !input.dropThrough) {
            ch.velocity.y        = ch.jumpSpeed;
            ch.isGrounded        = false;
            ch.jumpedThisStep    = true;
            ch.timeSinceGrounded = ch.coyoteTimeSec + 1.0f;
            ch.jumpBufferTimer   = 0.0f;
        }
    }
}

RaycastHit2D Physics2DWorld::raycast2D(
    const glm::vec2& origin,
    const glm::vec2& dir,
    float maxDist,
    uint32_t layerMask,
    int ignoreActorId) const
{
    RaycastHit2D best{};
    const float dLen = glm::length(dir);
    if (dLen < 1e-6f || maxDist <= 0.0f) return best;
    const glm::vec2 rd = dir / dLen;
    float bestT = maxDist + 1.0f;

    for (size_t i = 0; i < m_bodies.size(); ++i) {
        const auto& b = m_bodies[i];
        if (b.actorId == ignoreActorId && ignoreActorId >= 0) continue;
        if ((b.layerMask & layerMask) == 0u) continue;

        float t = 0.0f;
        glm::vec2 n(0.0f, 1.0f);
        bool hit = false;

        if (b.shape == Shape2DType::Box2D) {
            hit = RayVsOBB(origin, rd, maxDist, b.position, b.halfExtents, b.angleRad, t, n);
        } else if (b.shape == Shape2DType::Circle2D) {
            hit = RayVsCircle(origin, rd, maxDist, b.position, b.radius, t, n);
        } else {
            // Capsule = vertical box [-r,r]x[-hh,hh] + top/bottom circles
            hit = RayVsRoundedOBB(origin, rd, maxDist, b.position, glm::vec2(0.0f, b.capsuleHalfHeight), 0.0f, b.radius, t, n);
        }

        if (hit && t < bestT) {
            bestT = t;
            best.hit       = true;
            best.bodyIndex = static_cast<int>(i);
            best.actorId   = b.actorId;
            best.distance  = t;
            best.point     = origin + rd * t;
            best.normal    = n;
        }
    }
    return best;
}

RaycastHit2D Physics2DWorld::circleCast2D(
    const glm::vec2& origin,
    float castRadius,
    const glm::vec2& dir,
    float maxDist,
    uint32_t layerMask,
    int ignoreActorId) const
{
    RaycastHit2D best{};
    const float dLen = glm::length(dir);
    if (dLen < 1e-6f || maxDist <= 0.0f) return best;
    const glm::vec2 rd = dir / dLen;
    const float r = std::max(0.0f, castRadius);
    float bestT = maxDist + 1.0f;

    for (size_t i = 0; i < m_bodies.size(); ++i) {
        const auto& b = m_bodies[i];
        if (b.actorId == ignoreActorId && ignoreActorId >= 0) continue;
        if ((b.layerMask & layerMask) == 0u) continue;

        float t = 0.0f;
        glm::vec2 n(0.0f, 1.0f);
        bool hit = false;

        if (b.shape == Shape2DType::Box2D) {
            hit = RayVsRoundedOBB(origin, rd, maxDist, b.position, b.halfExtents, b.angleRad, r, t, n);
        } else if (b.shape == Shape2DType::Circle2D) {
            hit = RayVsCircle(origin, rd, maxDist, b.position, b.radius + r, t, n);
        } else {
            hit = RayVsRoundedOBB(origin, rd, maxDist, b.position, glm::vec2(0.0f, b.capsuleHalfHeight), 0.0f, b.radius + r, t, n);
        }

        if (hit && t < bestT) {
            bestT = t;
            best.hit       = true;
            best.bodyIndex = static_cast<int>(i);
            best.actorId   = b.actorId;
            best.distance  = t;
            best.point     = origin + rd * t - n * r; // Surface contact point!
            best.normal    = n;
        }
    }
    return best;
}

void Physics2DWorld::stepScene(
    std::vector<GameObject>& gameObjects,
    float dt,
    const Character2DInput& playerInput)
{
    // Zero cost in pure 3D scenes with no 2D physics actors!
    bool any2D = false;
    for (const auto& o : gameObjects) {
        if (o.visible && (o.rigidBody2D.enabled || o.character2D.enabled)) {
            any2D = true;
            break;
        }
    }
    if (!any2D || dt <= 0.0f) return;

    m_bodies.clear();
    std::vector<size_t> bodyToObjIdx;

    // 1. Collect static/dynamic RigidBody2D actors into 2D world (X = world.x, Y = world.z Z-up!)
    for (size_t idx = 0; idx < gameObjects.size(); ++idx) {
        const auto& o = gameObjects[idx];
        if (!o.visible || !o.rigidBody2D.enabled || o.character2D.enabled) continue;
        const auto& rb = o.rigidBody2D;
        Body2D b{};
        b.actorId           = o.id;
        b.type              = static_cast<Body2DType>(std::clamp(rb.bodyType, 0, 2));
        b.shape             = static_cast<Shape2DType>(std::clamp(rb.shape, 0, 2));
        b.position          = glm::vec2(o.model[3].x, o.model[3].z);
        b.prevPosition      = b.position;
        b.velocity          = rb.velocity;
        b.halfExtents       = rb.halfExtents;
        b.radius            = rb.radius;
        b.capsuleHalfHeight = rb.capsuleHalfHeight;
        b.mass              = rb.mass;
        b.gravityScale      = rb.gravityScale;
        b.restitution       = rb.restitution;
        b.friction          = rb.friction;
        b.isOneWayPlatform  = rb.isOneWayPlatform;
        b.isTrigger         = rb.isTrigger;
        addBody(b);
        bodyToObjIdx.push_back(idx);
    }

    // 2. Step Dynamic RigidBody2D simulation & write back transforms
    step(dt, 2);
    for (size_t bi = 0; bi < bodyToObjIdx.size(); ++bi) {
        auto& o = gameObjects[bodyToObjIdx[bi]];
        if (o.rigidBody2D.bodyType == 1) { // Dynamic
            o.model[3].x = m_bodies[bi].position.x;
            o.model[3].z = m_bodies[bi].position.y;
            o.localModel[3].x = o.model[3].x;
            o.localModel[3].z = o.model[3].z;
            o.rigidBody2D.velocity = m_bodies[bi].velocity;
        }
    }

    // 3. Step 2D Platformer Character Controllers (Coyote Time, Jump Buffering, Variable Jump, One-Way)
    for (auto& o : gameObjects) {
        if (!o.visible || !o.character2D.enabled) continue;
        auto& cc = o.character2D;
        Character2DState st{};
        st.position          = glm::vec2(o.model[3].x, o.model[3].z);
        st.prevPosition      = st.position;
        st.velocity          = cc.velocity;
        st.radius            = cc.radius;
        st.capsuleHalfHeight = cc.capsuleHalfHeight;
        st.moveSpeed         = cc.moveSpeed;
        st.jumpSpeed         = cc.jumpSpeed;
        st.gravity           = cc.gravity;
        st.coyoteTimeSec     = cc.coyoteTimeSec;
        st.jumpBufferSec     = cc.jumpBufferSec;
        st.jumpCutMultiplier = cc.jumpCutMultiplier;
        st.maxSlopeDeg       = cc.maxSlopeDeg;
        st.isGrounded        = cc.isGrounded;
        st.timeSinceGrounded = cc.timeSinceGrounded;
        st.jumpBufferTimer   = cc.jumpBufferTimer;

        stepCharacter(st, playerInput, dt);

        o.model[3].x         = st.position.x;
        o.model[3].z         = st.position.y;
        o.localModel[3].x    = st.position.x;
        o.localModel[3].z    = st.position.y;
        cc.velocity          = st.velocity;
        cc.isGrounded        = st.isGrounded;
        cc.timeSinceGrounded = st.timeSinceGrounded;
        cc.jumpBufferTimer   = st.jumpBufferTimer;
    }
}

} // namespace Cogent::Physics
