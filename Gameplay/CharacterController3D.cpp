#include "CharacterController3D.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::Gameplay {

namespace {
constexpr float kPi = 3.14159265358979323846f;

inline float clamp01(float v) {
    return std::clamp(v, 0.0f, 1.0f);
}

inline glm::vec3 lerpVec3(const glm::vec3& a, const glm::vec3& b, float t) {
    return a + (b - a) * clamp01(t);
}

inline bool isFiniteVec3(const glm::vec3& v) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}
} // namespace

// ============================================================================
// SlopedRampObstacle Helpers
// ============================================================================

glm::vec3 SlopedRampObstacle::getSurfaceNormal() const {
    const float rad = glm::radians(std::clamp(slopeAngleDeg, 0.0f, 89.0f));
    glm::vec2 u = uphillDir;
    const float uLen = glm::length(u);
    if (uLen > 1e-6f) u /= uLen;
    else u = glm::vec2(0.0f, 1.0f);
    const float s = std::sin(rad);
    const float c = std::cos(rad);
    return glm::normalize(glm::vec3(-u.x * s, -u.y * s, c));
}

float SlopedRampObstacle::sampleHeightAt(float x, float y) const {
    const float rad = glm::radians(std::clamp(slopeAngleDeg, 0.0f, 89.0f));
    glm::vec2 u = uphillDir;
    const float uLen = glm::length(u);
    if (uLen > 1e-6f) u /= uLen;
    else u = glm::vec2(0.0f, 1.0f);
    const float proj = (x * u.x + y * u.y) - startProj;
    const float h = baseZ + std::max(0.0f, proj) * std::tan(rad);
    return std::clamp(h, baseZ, maxZ);
}

// ============================================================================
// CharacterController3D — Pure Mathematical Primitives
// ============================================================================

glm::vec3 CharacterController3D::ComputeSlideVelocity(const glm::vec3& velocity, const glm::vec3& normal) {
    const float nLen = glm::length(normal);
    if (nLen < 1e-6f) return velocity;
    const glm::vec3 n = normal / nLen;
    return velocity - glm::dot(velocity, n) * n;
}

float CharacterController3D::ComputeSlopeAngleDeg(const glm::vec3& normal) {
    const float nLen = glm::length(normal);
    if (nLen < 1e-6f) return 0.0f;
    const float nz = std::clamp(normal.z / nLen, -1.0f, 1.0f);
    return glm::degrees(std::acos(nz));
}

bool CharacterController3D::IsWalkableSlope(const glm::vec3& normal, float maxSlopeDeg) {
    const float nLen = glm::length(normal);
    if (nLen < 1e-6f) return false;
    if (normal.z <= 1e-4f) return false;
    return ComputeSlopeAngleDeg(normal) <= (maxSlopeDeg + 1e-3f);
}

// ============================================================================
// CharacterController3D — Lifecycle & Collision Helpers
// ============================================================================

void CharacterController3D::reset(const glm::vec3& footPos) {
    m_state = Character3DState{};
    m_state.position = isFiniteVec3(footPos) ? footPos : glm::vec3(0.0f);
    m_state.groundNormal = glm::vec3(0.0f, 0.0f, 1.0f);
    m_state.grounded = true;
    m_state.state = LocomotionState3D::Grounded;
}

bool CharacterController3D::capsuleOverlapsBox(const glm::vec3& footPos, const SolidBoxObstacle& box, float margin) const {
    const float r = std::max(0.05f, m_config.capsuleRadius - margin);
    const float h = std::max(0.20f, m_config.capsuleHeight);

    // Vertical interval overlap check
    const float capBottom = footPos.z + 1e-4f;
    const float capTop    = footPos.z + h - 1e-4f;
    if (capBottom >= box.aabbMax.z || capTop <= box.aabbMin.z) {
        return false;
    }

    // Horizontal closest-point-to-AABB distance check
    const float cx = std::clamp(footPos.x, box.aabbMin.x, box.aabbMax.x);
    const float cy = std::clamp(footPos.y, box.aabbMin.y, box.aabbMax.y);
    const float dx = footPos.x - cx;
    const float dy = footPos.y - cy;
    return (dx * dx + dy * dy) < (r * r);
}

bool CharacterController3D::hasHeadroomClearance(const glm::vec3& footPos, const CharacterCollisionWorld& world, uint64_t ignoreBoxId) const {
    for (const auto& box : world.boxes) {
        if (ignoreBoxId != 0 && box.id == ignoreBoxId) continue;
        if (capsuleOverlapsBox(footPos, box, 0.01f)) {
            return false;
        }
    }
    return true;
}

bool CharacterController3D::tryInitiateVault(const glm::vec2& moveDirXY, const CharacterCollisionWorld& world) {
    if (!m_config.enableParkourVault) return false;
    const float mLen = glm::length(moveDirXY);
    if (mLen < 0.1f) return false;
    const glm::vec2 dir = moveDirXY / mLen;

    const float reach = m_config.capsuleRadius + m_config.vaultReachDist;
    const SolidBoxObstacle* bestBox = nullptr;
    float bestDist = reach + 1.0f;

    for (const auto& box : world.boxes) {
        const float relH = box.aabbMax.z - m_state.position.z;
        if (relH < m_config.vaultMinHeight || relH > m_config.vaultMaxHeight) continue;
        // Must overlap vertically near character torso/legs
        if (box.aabbMin.z > m_state.position.z + m_config.capsuleHeight) continue;

        // Sample points forward along movement direction to find obstacle face
        for (int s = 1; s <= 6; ++s) {
            const float d = reach * (static_cast<float>(s) / 6.0f);
            const glm::vec2 probe = glm::vec2(m_state.position.x, m_state.position.y) + dir * d;
            const float cx = std::clamp(probe.x, box.aabbMin.x, box.aabbMax.x);
            const float cy = std::clamp(probe.y, box.aabbMin.y, box.aabbMax.y);
            const float distSq = (probe.x - cx) * (probe.x - cx) + (probe.y - cy) * (probe.y - cy);
            if (distSq <= m_config.capsuleRadius * m_config.capsuleRadius) {
                if (d < bestDist) {
                    bestDist = d;
                    bestBox = &box;
                }
                break;
            }
        }
    }

    if (!bestBox) return false;

    // Target landing spot safely on top of the vaulted ledge
    const glm::vec2 landXY = glm::vec2(m_state.position.x, m_state.position.y)
                           + dir * (bestDist + m_config.capsuleRadius * 0.85f);
    // Clamp landing slightly inside box top if box is wide enough, else step cleanly onto/over top
    const glm::vec3 targetPos(
        std::clamp(landXY.x, bestBox->aabbMin.x - m_config.capsuleRadius, bestBox->aabbMax.x + m_config.capsuleRadius),
        std::clamp(landXY.y, bestBox->aabbMin.y - m_config.capsuleRadius, bestBox->aabbMax.y + m_config.capsuleRadius),
        bestBox->aabbMax.z
    );

    if (!hasHeadroomClearance(targetPos, world, bestBox->id)) {
        return false;
    }

    m_state.state = LocomotionState3D::Vaulting;
    m_state.vaultTimer = 0.0f;
    m_state.vaultStartPos = m_state.position;
    m_state.vaultTargetPos = targetPos;
    m_state.velocity = glm::vec3(0.0f);
    m_state.grounded = false;
    m_state.standingPlatformId = bestBox->id;
    m_state.vaultCount++;
    return true;
}

// ============================================================================
// CharacterController3D — Main Kinematic Step
// ============================================================================

void CharacterController3D::step(float dt, const Character3DInput& input, const CharacterCollisionWorld& world) {
    if (!std::isfinite(dt) || dt <= 1e-6f) return;
    dt = std::min(dt, 0.05f);

    // 1. Active Parkour Vault / Mantle smooth arc interpolation
    if (m_state.state == LocomotionState3D::Vaulting) {
        const float dur = std::max(0.08f, m_config.vaultDurationSec);
        m_state.vaultTimer += dt;
        const float t = clamp01(m_state.vaultTimer / dur);
        const float smoothT = t * t * (3.0f - 2.0f * t);
        const float liftT = clamp01(t * 1.45f);
        const float arcBump = std::sin(kPi * t) * 0.12f;

        m_state.position.x = glm::mix(m_state.vaultStartPos.x, m_state.vaultTargetPos.x, smoothT);
        m_state.position.y = glm::mix(m_state.vaultStartPos.y, m_state.vaultTargetPos.y, smoothT);
        m_state.position.z = glm::mix(m_state.vaultStartPos.z, m_state.vaultTargetPos.z, liftT) + arcBump;

        if (t >= 1.0f) {
            m_state.position = m_state.vaultTargetPos;
            m_state.velocity = glm::vec3(0.0f);
            m_state.grounded = true;
            m_state.onSteepSlope = false;
            m_state.groundNormal = glm::vec3(0.0f, 0.0f, 1.0f);
            m_state.slopeAngleDeg = 0.0f;
            m_state.state = LocomotionState3D::Grounded;
        }
        return;
    }

    // 2. Moving Platform Carrier Attachment (zero-slip displacement transfer)
    m_state.platformVelocity = glm::vec3(0.0f);
    if (m_state.grounded && m_state.standingPlatformId != 0) {
        for (const auto& box : world.boxes) {
            if (box.id == m_state.standingPlatformId) {
                m_state.platformVelocity = box.velocity;
                m_state.position += box.velocity * dt;
                break;
            }
        }
        for (const auto& ramp : world.ramps) {
            if (ramp.id == m_state.standingPlatformId) {
                m_state.platformVelocity = ramp.velocity;
                m_state.position += ramp.velocity * dt;
                break;
            }
        }
    }

    // 3. Clamp movement input & try Parkour Vault/Mantle if requested
    glm::vec2 moveXY = input.moveDirXY;
    const float inLen = glm::length(moveXY);
    if (inLen > 1.0f) moveXY /= inLen;

    if ((input.vaultPressed || input.jumpPressed) && inLen > 0.1f) {
        if (tryInitiateVault(moveXY, world)) {
            return;
        }
    }

    const bool wasGrounded = m_state.grounded;
    const float prevZ = m_state.position.z;

    // 4. Horizontal desired velocity & jump impulse
    const float targetSpeed = input.sprintHeld ? m_config.sprintSpeed : m_config.moveSpeed;
    const glm::vec2 desiredXY = moveXY * targetSpeed;

    if (m_state.grounded && !m_state.onSteepSlope) {
        m_state.velocity.x = desiredXY.x;
        m_state.velocity.y = desiredXY.y;
    } else if (m_state.onSteepSlope) {
        // Blend downhill slide with lateral steering
        m_state.velocity.x = glm::mix(m_state.velocity.x, desiredXY.x, clamp01(dt * 4.0f));
        m_state.velocity.y = glm::mix(m_state.velocity.y, desiredXY.y, clamp01(dt * 4.0f));
    } else {
        const float airBlend = clamp01(dt * 6.0f);
        m_state.velocity.x = glm::mix(m_state.velocity.x, desiredXY.x, airBlend);
        m_state.velocity.y = glm::mix(m_state.velocity.y, desiredXY.y, airBlend);
    }

    if (input.jumpPressed && m_state.grounded && !m_state.onSteepSlope) {
        m_state.velocity.z = m_config.jumpSpeed;
        m_state.grounded = false;
        m_state.standingPlatformId = 0;
    }

    // Apply gravity
    m_state.velocity.z = std::max(-40.0f, m_state.velocity.z + m_config.gravity * dt);

    // 5. Horizontal Collide-and-Slide + Slope Limit Rejection + Auto Stair Step-Up
    glm::vec3 pos = m_state.position;
    glm::vec2 remXY(m_state.velocity.x * dt, m_state.velocity.y * dt);
    bool hitSteepSlopeThisStep = false;
    glm::vec3 steepNormal(0.0f, 0.0f, 1.0f);
    float steepAngleDeg = 0.0f;

    // 5A. Sloped Ramp check (enforce maxSlopeDeg!)
    for (const auto& ramp : world.ramps) {
        const float r = m_config.capsuleRadius;
        glm::vec2 candXY = glm::vec2(pos.x, pos.y) + remXY;

        // Check if capsule footprint touches ramp XY bounds
        const float cx = std::clamp(candXY.x, ramp.minXY.x, ramp.maxXY.x);
        const float cy = std::clamp(candXY.y, ramp.minXY.y, ramp.maxXY.y);
        const float d2 = (candXY.x - cx) * (candXY.x - cx) + (candXY.y - cy) * (candXY.y - cy);
        if (d2 >= r * r) continue;

        glm::vec2 u = ramp.uphillDir;
        const float uLen = glm::length(u);
        if (uLen > 1e-6f) u /= uLen;
        else u = glm::vec2(0.0f, 1.0f);

        // Leading capsule edge height on ramp
        const glm::vec2 leadXY = candXY + u * r;
        const float rampZLead = ramp.sampleHeightAt(leadXY.x, leadXY.y);
        const glm::vec3 n = ramp.getSurfaceNormal();

        // Only interact if capsule is at or below ramp surface height
        if (pos.z < rampZLead - 1e-4f && (pos.z + m_config.capsuleHeight) > ramp.baseZ) {
            if (!IsWalkableSlope(n, m_config.maxSlopeDeg)) {
                // Reject uphill travel onto unwalkable steep slope!
                hitSteepSlopeThisStep = true;
                steepNormal = n;
                steepAngleDeg = ComputeSlopeAngleDeg(n);

                const glm::vec2 downhillXY(-u.x, -u.y);
                const float intoSlope = glm::dot(remXY, downhillXY);
                if (intoSlope < 0.0f) {
                    remXY -= intoSlope * downhillXY; // Collide-and-slide along cliff contour
                }
                // Clamp capsule center behind the steep face so it cannot penetrate uphill
                const float maxAllowedProj = ramp.startProj - r + std::max(0.0f, pos.z - ramp.baseZ) / std::max(0.05f, std::tan(glm::radians(ramp.slopeAngleDeg)));
                const float curProj = glm::dot(glm::vec2(pos.x, pos.y) + remXY, u);
                if (curProj > maxAllowedProj) {
                    remXY -= (curProj - maxAllowedProj) * u;
                }
                m_state.velocity = ComputeSlideVelocity(m_state.velocity, n);
                if (m_state.velocity.z > 0.0f) m_state.velocity.z = 0.0f;
            }
        }
    }

    // 5B. Iterative SolidBox Collide-and-Slide + Auto Stair Step-Up (up to 4 iterations)
    bool steppedUpThisFrame = false;
    uint64_t steppedBoxId = 0;

    for (int iter = 0; iter < 4; ++iter) {
        if (glm::dot(remXY, remXY) < 1e-10f) break;
        glm::vec3 candPos(pos.x + remXY.x, pos.y + remXY.y, pos.z);
        bool collided = false;

        for (const auto& box : world.boxes) {
            if (!capsuleOverlapsBox(candPos, box, 0.0f)) continue;

            // Check Stair Step-Up eligibility
            const float stepH = box.aabbMax.z - pos.z;
            if ((wasGrounded || m_state.velocity.z <= 0.5f) && stepH > 0.005f && stepH <= (m_config.stepOffset + 1e-4f)) {
                const glm::vec3 liftedPos(candPos.x, candPos.y, box.aabbMax.z);
                if (hasHeadroomClearance(liftedPos, world, box.id)) {
                    pos = liftedPos;
                    remXY = glm::vec2(0.0f);
                    steppedUpThisFrame = true;
                    steppedBoxId = box.id;
                    m_state.stepsClimbed++;
                    collided = true;
                    break;
                }
            }

            // Standard horizontal Collide-and-Slide push-out
            const float cx = std::clamp(candPos.x, box.aabbMin.x, box.aabbMax.x);
            const float cy = std::clamp(candPos.y, box.aabbMin.y, box.aabbMax.y);
            glm::vec2 push(candPos.x - cx, candPos.y - cy);
            float pLen = glm::length(push);
            glm::vec2 nXY(0.0f, 0.0f);

            if (pLen > 1e-6f) {
                nXY = push / pLen;
                const float pen = m_config.capsuleRadius - pLen;
                candPos.x += nXY.x * (pen + 1e-4f);
                candPos.y += nXY.y * (pen + 1e-4f);
            } else {
                // Center is inside box XY — push out via shallowest axis
                const float dMinX = std::abs(candPos.x - box.aabbMin.x);
                const float dMaxX = std::abs(box.aabbMax.x - candPos.x);
                const float dMinY = std::abs(candPos.y - box.aabbMin.y);
                const float dMaxY = std::abs(box.aabbMax.y - candPos.y);
                const float m = std::min({ dMinX, dMaxX, dMinY, dMaxY });
                if (m == dMinX)      { nXY = glm::vec2(-1.0f, 0.0f); candPos.x = box.aabbMin.x - m_config.capsuleRadius - 1e-4f; }
                else if (m == dMaxX) { nXY = glm::vec2( 1.0f, 0.0f); candPos.x = box.aabbMax.x + m_config.capsuleRadius + 1e-4f; }
                else if (m == dMinY) { nXY = glm::vec2( 0.0f,-1.0f); candPos.y = box.aabbMin.y - m_config.capsuleRadius - 1e-4f; }
                else                 { nXY = glm::vec2( 0.0f, 1.0f); candPos.y = box.aabbMax.y + m_config.capsuleRadius + 1e-4f; }
            }

            // Project remaining motion & velocity along wall tangent
            const glm::vec3 n3(nXY.x, nXY.y, 0.0f);
            const glm::vec3 rem3(remXY.x, remXY.y, 0.0f);
            const glm::vec3 slideRem = ComputeSlideVelocity(rem3, n3);
            pos.x = candPos.x;
            pos.y = candPos.y;
            remXY = glm::vec2(slideRem.x, slideRem.y) * 0.5f;

            const glm::vec3 velSlide = ComputeSlideVelocity(m_state.velocity, n3);
            m_state.velocity.x = velSlide.x;
            m_state.velocity.y = velSlide.y;
            collided = true;
            break;
        }

        if (!collided) {
            pos.x = candPos.x;
            pos.y = candPos.y;
            remXY = glm::vec2(0.0f);
            break;
        }
    }

    // 6. Vertical Motion, Ceiling Hit & Supporting Ground Resolution
    if (!steppedUpThisFrame) {
        pos.z += m_state.velocity.z * dt;
    }

    // Ceiling check when jumping upward
    if (m_state.velocity.z > 0.0f) {
        for (const auto& box : world.boxes) {
            if (capsuleOverlapsBox(pos, box, 0.02f) && (prevZ + m_config.capsuleHeight) <= box.aabbMin.z + 0.05f) {
                pos.z = box.aabbMin.z - m_config.capsuleHeight;
                m_state.velocity.z = 0.0f;
            }
        }
    }

    // Find highest walkable support surface underneath capsule
    float bestSupportZ = -1e9f;
    glm::vec3 bestNormal(0.0f, 0.0f, 1.0f);
    uint64_t bestPlatId = 0;
    const float supportMaxZ = std::max(prevZ, pos.z) + m_config.stepOffset + 0.05f;

    if (world.hasGroundPlane && world.groundZ <= supportMaxZ) {
        bestSupportZ = world.groundZ;
        bestNormal = glm::vec3(0.0f, 0.0f, 1.0f);
        bestPlatId = 0;
    }
    if (world.terrainHeightFn) {
        const float tz = world.terrainHeightFn(pos.x, pos.y);
        if (std::isfinite(tz) && tz > bestSupportZ && tz <= supportMaxZ) {
            bestSupportZ = tz;
            bestNormal = glm::vec3(0.0f, 0.0f, 1.0f);
            bestPlatId = 0;
        }
    }

    const float footSupportR = std::max(0.05f, m_config.capsuleRadius);
    for (const auto& box : world.boxes) {
        const float cx = std::clamp(pos.x, box.aabbMin.x, box.aabbMax.x);
        const float cy = std::clamp(pos.y, box.aabbMin.y, box.aabbMax.y);
        const float d2 = (pos.x - cx) * (pos.x - cx) + (pos.y - cy) * (pos.y - cy);
        if (d2 <= footSupportR * footSupportR) {
            if (box.aabbMax.z > bestSupportZ && box.aabbMax.z <= supportMaxZ) {
                bestSupportZ = box.aabbMax.z;
                bestNormal = glm::vec3(0.0f, 0.0f, 1.0f);
                bestPlatId = box.id;
            }
        }
    }

    for (const auto& ramp : world.ramps) {
        if (pos.x >= ramp.minXY.x - footSupportR && pos.x <= ramp.maxXY.x + footSupportR &&
            pos.y >= ramp.minXY.y - footSupportR && pos.y <= ramp.maxXY.y + footSupportR) {
            const glm::vec3 n = ramp.getSurfaceNormal();
            const float rz = ramp.sampleHeightAt(pos.x, pos.y);
            if (IsWalkableSlope(n, m_config.maxSlopeDeg) && rz > bestSupportZ && rz <= supportMaxZ) {
                bestSupportZ = rz;
                bestNormal = n;
                bestPlatId = ramp.id;
            }
        }
    }

    const float snapTol = (wasGrounded && m_state.velocity.z <= 0.0f) ? m_config.groundSnapDist : 0.005f;
    if (steppedUpThisFrame) {
        m_state.grounded = true;
        m_state.velocity.z = 0.0f;
        m_state.groundNormal = glm::vec3(0.0f, 0.0f, 1.0f);
        m_state.slopeAngleDeg = 0.0f;
        m_state.standingPlatformId = steppedBoxId;
        m_state.onSteepSlope = false;
    } else if (bestSupportZ > -1e8f && m_state.velocity.z <= 0.0f && pos.z <= bestSupportZ + snapTol) {
        pos.z = bestSupportZ;
        m_state.velocity.z = 0.0f;
        m_state.grounded = true;
        m_state.groundNormal = bestNormal;
        m_state.slopeAngleDeg = ComputeSlopeAngleDeg(bestNormal);
        m_state.standingPlatformId = bestPlatId;
        m_state.onSteepSlope = !IsWalkableSlope(bestNormal, m_config.maxSlopeDeg);
    } else {
        m_state.grounded = false;
        m_state.standingPlatformId = 0;
        m_state.onSteepSlope = false;
    }

    if (hitSteepSlopeThisStep) {
        m_state.onSteepSlope = true;
        m_state.groundNormal = steepNormal;
        m_state.slopeAngleDeg = steepAngleDeg;
    }

    // 7. NaN Guard & Final Locomotion State Classification
    if (!isFiniteVec3(pos)) pos = glm::vec3(0.0f);
    if (!isFiniteVec3(m_state.velocity)) m_state.velocity = glm::vec3(0.0f);
    m_state.position = pos;

    if (m_state.onSteepSlope) {
        m_state.state = LocomotionState3D::SlidingSteep;
    } else if (m_state.grounded) {
        m_state.state = LocomotionState3D::Grounded;
    } else {
        m_state.state = LocomotionState3D::Airborne;
    }
}

glm::mat4 CharacterController3D::getActorModelMatrix(float meshHalfHeight, float yawRad) const {
    const glm::vec3 center(m_state.position.x, m_state.position.y, m_state.position.z + meshHalfHeight);
    glm::mat4 m = glm::translate(glm::mat4(1.0f), center);
    if (std::abs(yawRad) > 1e-5f) {
        m = glm::rotate(m, yawRad, glm::vec3(0.0f, 0.0f, 1.0f));
    }
    return m;
}

// ============================================================================
// DayNightController — Solar Elevation, Planckian Kelvin & Physical Sky Sync
// ============================================================================

float DayNightController::ComputeSolarOrbitAngleRad(float timeOfDayHours) {
    float h = std::fmod(timeOfDayHours, 24.0f);
    if (h < 0.0f) h += 24.0f;
    return 2.0f * kPi * (h - 6.0f) / 24.0f;
}

float DayNightController::ComputeSolarElevationDeg(float timeOfDayHours) {
    const float theta = ComputeSolarOrbitAngleRad(timeOfDayHours);
    const float s = std::clamp(std::sin(theta), -1.0f, 1.0f);
    return glm::degrees(std::asin(s));
}

glm::vec3 DayNightController::KelvinToLinearRGB(float kelvin) {
    // Tanner Helland Planckian blackbody approximation, converted from sRGB -> linear
    const float k = std::clamp(kelvin, 1500.0f, 12000.0f) * 0.01f;
    float r = 1.0f, g = 1.0f, b = 1.0f;

    if (k <= 66.0f) {
        r = 1.0f;
        g = clamp01((99.4708025861f * std::log(std::max(1.0f, k)) - 161.1195681661f) / 255.0f);
        if (k <= 19.0f) {
            b = 0.0f;
        } else {
            b = clamp01((138.5177312231f * std::log(std::max(1.0f, k - 10.0f)) - 305.0447927307f) / 255.0f);
        }
    } else {
        r = clamp01((329.698727446f * std::pow(k - 60.0f, -0.1332047592f)) / 255.0f);
        g = clamp01((288.1221695283f * std::pow(k - 60.0f, -0.0755148492f)) / 255.0f);
        b = 1.0f;
    }

    // sRGB -> Linear (gamma 2.2)
    return glm::vec3(std::pow(r, 2.2f), std::pow(g, 2.2f), std::pow(b, 2.2f));
}

float DayNightController::AdvanceTimeOfDay(float currentHour, float dtSeconds, float cycleSpeed) {
    if (!std::isfinite(dtSeconds) || dtSeconds <= 0.0f || cycleSpeed <= 0.0f) {
        float h = std::fmod(currentHour, 24.0f);
        return (h < 0.0f) ? (h + 24.0f) : h;
    }
    // At cycleSpeed = 1.0, 0.25 in-game hours per real second => 96 seconds per full 24h day!
    float h = std::fmod(currentHour + dtSeconds * 0.25f * cycleSpeed, 24.0f);
    if (h < 0.0f) h += 24.0f;
    return h;
}

DayNightState DayNightController::Evaluate(float timeOfDayHours, float azimuthTiltDeg) {
    DayNightState st{};
    float h = std::fmod(timeOfDayHours, 24.0f);
    if (h < 0.0f) h += 24.0f;

    st.timeOfDayHours = h;
    st.orbitAngleRad  = ComputeSolarOrbitAngleRad(h);
    const float sinE  = std::sin(st.orbitAngleRad);
    const float cosE  = std::cos(st.orbitAngleRad);
    st.elevationDeg   = glm::degrees(std::asin(std::clamp(sinE, -1.0f, 1.0f)));

    const float az = glm::radians(azimuthTiltDeg);
    glm::vec3 sunPos(cosE * std::cos(az), cosE * std::sin(az), sinE);
    const float len = glm::length(sunPos);
    st.sunPositionDir = (len > 1e-6f) ? (sunPos / len) : glm::vec3(0.0f, 0.0f, 1.0f);

    // At night, cast subtle moonlight from opposite hemisphere so shadow cascades stay valid above ground
    if (st.elevationDeg < -6.0f) {
        st.isNight = true;
        glm::vec3 moonPos(-st.sunPositionDir.x, -st.sunPositionDir.y, std::max(0.25f, -st.sunPositionDir.z));
        st.sunLightDir = -glm::normalize(moonPos);
        st.kelvin = 9500.0f;
        st.sunColor = KelvinToLinearRGB(st.kelvin) * glm::vec3(0.75f, 0.85f, 1.0f);
        st.sunIntensity = 0.22f;
    } else {
        st.isNight = false;
        // Keep sun light vector slightly angled downward near horizon for clean CSM shadows
        glm::vec3 clampedSun = st.sunPositionDir;
        if (clampedSun.z < 0.04f) {
            clampedSun.z = 0.04f;
            clampedSun = glm::normalize(clampedSun);
        }
        st.sunLightDir = -clampedSun;
        const float dayNorm = clamp01((st.elevationDeg + 6.0f) / 66.0f);
        st.kelvin = 2200.0f + 4000.0f * std::pow(dayNorm, 0.65f);
        st.sunColor = KelvinToLinearRGB(st.kelvin);
        st.sunIntensity = 0.30f + 2.70f * std::pow(clamp01((st.elevationDeg + 4.0f) / 70.0f), 0.75f);
    }

    // Synchronize Physical Sky Atmosphere (Rayleigh + Mie scattering + Sky Gradient)
    const float dayFactor     = clamp01(sinE);
    const float horizonFactor = std::exp(-std::pow(st.elevationDeg / 14.0f, 2.0f));
    const float nightFactor   = clamp01((-st.elevationDeg - 2.0f) / 14.0f);

    const glm::vec3 nightZenith(0.012f, 0.018f, 0.045f);
    const glm::vec3 duskZenith (0.09f,  0.11f,  0.24f);
    const glm::vec3 noonZenith (0.05f,  0.15f,  0.38f);

    const glm::vec3 nightHoriz (0.025f, 0.035f, 0.075f);
    const glm::vec3 duskHoriz  (0.68f,  0.32f,  0.16f);
    const glm::vec3 noonHoriz  (0.32f,  0.48f,  0.68f);

    glm::vec3 zCol = lerpVec3(duskZenith, noonZenith, dayFactor);
    zCol = lerpVec3(zCol, nightZenith, nightFactor);

    glm::vec3 hCol = lerpVec3(duskHoriz, noonHoriz, clamp01(dayFactor * 1.4f));
    hCol = lerpVec3(hCol, duskHoriz, horizonFactor * 0.65f);
    hCol = lerpVec3(hCol, nightHoriz, nightFactor);

    st.skyZenith        = zCol;
    st.skyHorizon       = hCol;
    st.skyGround        = lerpVec3(glm::vec3(0.02f, 0.022f, 0.03f), glm::vec3(0.08f, 0.085f, 0.095f), dayFactor);
    st.ambientIntensity = 0.28f + 0.82f * dayFactor + 0.15f * horizonFactor;
    st.rayleighScale    = 0.45f + 0.85f * dayFactor + 0.35f * horizonFactor;
    st.mieScale         = 0.50f + 1.85f * horizonFactor;

    return st;
}

glm::mat4 DayNightController::BuildDirectionalLightMatrix(const glm::vec3& position, const glm::vec3& lightTravelDir) {
    glm::vec3 d = lightTravelDir;
    const float len = glm::length(d);
    d = (len > 1e-6f) ? (d / len) : glm::vec3(0.0f, 0.0f, -1.0f);

    // GameObject::getLightDirection() returns -normalize(model[2]) => model[2] = -d!
    const glm::vec3 zAxis = -d;
    const glm::vec3 refUp = (std::abs(zAxis.z) > 0.98f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::vec3 xAxis = glm::normalize(glm::cross(refUp, zAxis));
    const glm::vec3 yAxis = glm::normalize(glm::cross(zAxis, xAxis));

    glm::mat4 m(1.0f);
    m[0] = glm::vec4(xAxis, 0.0f);
    m[1] = glm::vec4(yAxis, 0.0f);
    m[2] = glm::vec4(zAxis, 0.0f);
    m[3] = glm::vec4(position, 1.0f);
    return m;
}

} // namespace Cogent::Gameplay
