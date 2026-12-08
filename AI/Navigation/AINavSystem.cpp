#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AINavSystem.hpp"
#include "../../Core/Threading/JobSystem.hpp"
#include "../../Core/Logger.hpp"

#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <unordered_map>

namespace Cogent::AI {

static constexpr float kPi = 3.14159265359f;

AINavSystem::AINavSystem()
    : m_navGrid(std::make_shared<NavGrid>()) {}

AINavSystem::~AINavSystem() {
    // Wait cleanly for any in-flight async pathfinding jobs before destroying mutex/vectors!
    while (m_pendingJobs.load(std::memory_order_acquire) > 0) {
        std::this_thread::yield();
    }
}

const char* AINavSystem::BehaviorModeName(AIBehaviorMode m) {
    switch (m) {
        case AIBehaviorMode::Idle:   return "Idle";
        case AIBehaviorMode::Patrol: return "Patrol";
        case AIBehaviorMode::Chase:  return "Chase";
        case AIBehaviorMode::Flee:   return "Flee";
        case AIBehaviorMode::Guard:  return "Guard";
        case AIBehaviorMode::Wander: return "Wander";
        default:                     return "Idle";
    }
}

const char* AINavSystem::RuntimeStateName(AIStateRuntime s) {
    switch (s) {
        case AIStateRuntime::Idle:       return "IDLE";
        case AIStateRuntime::Patrolling: return "PATROL";
        case AIStateRuntime::Chasing:    return "CHASE";
        case AIStateRuntime::Fleeing:    return "FLEE";
        case AIStateRuntime::Searching:  return "SEARCH";
        case AIStateRuntime::Arrived:    return "ARRIVED";
        default:                         return "IDLE";
    }
}

void AINavSystem::bakeNavGrid(
    const std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain
) {
    // Create a brand new immutable NavGrid snapshot so any in-flight worker jobs reading the old snapshot stay 100% safe!
    auto freshGrid = std::make_shared<NavGrid>();
    // [OLD CODE] freshGrid->bakeFromScene(objects, terrain, m_config.cellSize, 0.42f, -24.0f, 24.0f);
    // [OLD CODE] freshGrid->bakeFromScene(objects, terrain, m_config.cellSize, m_config.agentRadius, -24.0f, 24.0f);
    NavBakeConfig bakeCfg{};
    bakeCfg.cellSize         = m_config.cellSize;
    bakeCfg.agentRadius      = m_config.agentRadius;
    bakeCfg.agentHeight      = m_config.agentHeight;
    bakeCfg.stepHeight       = m_config.stepHeight;
    bakeCfg.maxSlopeDeg      = m_config.maxSlopeDeg;
    bakeCfg.minExtent        = -24.0f;
    bakeCfg.maxExtent        =  24.0f;
    bakeCfg.autoFitBounds    = true;
    bakeCfg.sectorCols       = m_config.sectorCols;
    bakeCfg.sectorRows       = m_config.sectorRows;
    bakeCfg.sectorSizeMeters = m_config.sectorSizeMeters;
    const uint32_t prevMask = (m_navGrid && m_navGrid->isValid() &&
                               m_navGrid->getSectorCols() == m_config.sectorCols &&
                               m_navGrid->getSectorRows() == m_config.sectorRows)
        ? m_navGrid->getGlobalSectorMask() : 0xFFFFFFFFu;
    freshGrid->bakeFromScene(objects, terrain, bakeCfg);
    if (freshGrid->getSectorCols() == m_config.sectorCols && freshGrid->getSectorRows() == m_config.sectorRows) {
        freshGrid->setGlobalSectorMask(prevMask);
    }
    m_navGrid = freshGrid;

    const auto& ns = m_navGrid->getStats();
    m_telemetry.navTotalCells    = ns.totalCells;
    m_telemetry.navWalkableCells = ns.walkableCells;
    m_telemetry.navBlockedCells  = ns.blockedCells;
    m_telemetry.navBakeMs        = ns.lastBakeMs;
}

void AINavSystem::clearNavGrid() {
    m_navGrid = std::make_shared<NavGrid>();
    m_telemetry.navTotalCells    = 0;
    m_telemetry.navWalkableCells = 0;
    m_telemetry.navBlockedCells  = 0;
    m_telemetry.navBakeMs        = 0.0f;
}

void AINavSystem::resetTelemetry() {
    m_telemetry.pathsSolvedTotal      = 0;
    m_telemetry.asyncJobsDispatched   = 0;
    m_telemetry.totalWaypointsReached = 0;
    m_telemetry.agentsSeeingTarget    = 0;
    m_telemetry.agentsHearingTarget   = 0;
}

void AINavSystem::update(
    float deltaTime,
    bool isPlaying,
    std::vector<GameObject>& objects,
    const Cogent::Geometry::TerrainGenerator* terrain
) {
    if (!m_config.enabled) return;
    auto t0 = std::chrono::high_resolution_clock::now();
    const float dt = std::clamp(deltaTime, 0.0005f, 0.05f);
    m_frameSeed++;

    // Count active agents & auto-bake NavGrid if not baked yet
    uint32_t agentCount = 0;
    std::vector<int> agentIndices;
    agentIndices.reserve(128);
    int defaultTargetIdx = -1;

    int maxId = 0;
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i].id > maxId) maxId = objects[i].id;
        if (objects[i].aiAgent.enabled) {
            agentCount++;
            agentIndices.push_back(static_cast<int>(i));
        }
        if (objects[i].aiAgent.isAITarget && defaultTargetIdx < 0) {
            defaultTargetIdx = static_cast<int>(i);
        }
    }

    m_telemetry.activeAgents = agentCount;
    if (agentCount == 0) {
        m_telemetry.agentsSeeingTarget  = 0;
        m_telemetry.agentsHearingTarget = 0;
        m_telemetry.lastTickMs = 0.0f;
        return;
    }

    // [OLD CODE] if (!m_navGrid || !m_navGrid->isValid()) { bakeNavGrid(objects, terrain); }
    // [FIX-14] Only auto-bake when entering Play Mode with active AI agents; in Edit Mode respect Clear NavMesh!
    if (isPlaying && (!m_navGrid || !m_navGrid->isValid())) {
        bakeNavGrid(objects, terrain);
    }
    if (!m_navGrid || !m_navGrid->isValid()) {
        m_telemetry.lastTickMs = 0.0f;
        return;
    }

    std::vector<int> idToIndex(static_cast<size_t>(maxId + 1), -1);
    for (size_t i = 0; i < objects.size(); ++i) {
        if (objects[i].id >= 0 && objects[i].id <= maxId) {
            idToIndex[objects[i].id] = static_cast<int>(i);
        }
    }

    // 1. Harvest completed async A* paths from worker threads (O(K), zero stalls!)
    {
        std::vector<PathResult> ready;
        {
            std::lock_guard<std::mutex> lk(m_resultsMutex);
            ready.swap(m_completedPaths);
        }
        for (auto& res : ready) {
            if (res.actorId >= 0 && res.actorId <= maxId) {
                int idx = idToIndex[res.actorId];
                if (idx >= 0 && objects[idx].aiAgent.enabled) {
                    auto& ai = objects[idx].aiAgent;
                    ai.pathPending = false;
                    if (res.success && !res.path.empty()) {
                        ai.currentPath = std::move(res.path);
                        ai.currentWaypoint = 0;
                        m_telemetry.pathsSolvedTotal++;
                    }
                }
            }
        }
    }

    // 2. Spatial Hash Grid for O(N) RVO Crowd Obstacle Avoidance!
    static constexpr float kHashCell = 2.0f;
    struct HashKey {
        int gx, gy;
        bool operator==(const HashKey& o) const { return gx == o.gx && gy == o.gy; }
    };
    struct HashFn {
        size_t operator()(const HashKey& k) const {
            return (static_cast<size_t>(k.gx) * 73856093u) ^ (static_cast<size_t>(k.gy) * 19349663u);
        }
    };
    std::unordered_map<HashKey, std::vector<int>, HashFn> spatialHash;
    spatialHash.reserve(agentIndices.size() * 2);

    for (int idx : agentIndices) {
        glm::vec3 p = glm::vec3(objects[idx].model[3]);
        HashKey key{ static_cast<int>(std::floor(p.x / kHashCell)),
                     static_cast<int>(std::floor(p.y / kHashCell)) };
        spatialHash[key].push_back(idx);
    }

    uint32_t seeingCount  = 0;
    uint32_t hearingCount = 0;
    std::vector<PathRequest> repathBatch;
    repathBatch.reserve(static_cast<size_t>(m_config.maxRepathsPerFrame));

    // 3. Evaluate Perception, Behavior Goal Selection, RVO Steering & Locomotion
    for (int idx : agentIndices) {
        auto& obj = objects[idx];
        auto& ai  = obj.aiAgent;

        glm::vec3 pos = glm::vec3(obj.model[3]);
        if (!ai.hasHome) {
            ai.homePosition = pos;
            ai.hasHome = true;
            if (glm::length(ai.patrolPointB - ai.homePosition) < 1.0f) {
                ai.patrolPointB = m_navGrid->sampleWalkablePoint(
                    static_cast<uint32_t>(obj.id * 37 + 19), ai.allowedSectorMask, ai.allowedAreaMask);
            }
        }

        // Determine forward vector (Z-up: local +Y is forward)
        glm::vec3 fwd = glm::vec3(obj.model[1]);
        fwd.z = 0.0f;
        float fwdLen = glm::length(fwd);
        fwd = (fwdLen > 1e-4f) ? (fwd / fwdLen) : glm::vec3(0.0f, 1.0f, 0.0f);

        // Locate target actor
        int tgtIdx = -1;
        if (ai.targetActorId >= 0 && ai.targetActorId <= maxId) {
            tgtIdx = idToIndex[ai.targetActorId];
        }
        if (tgtIdx < 0) tgtIdx = defaultTargetIdx;

        // 3A. Perception (Vision FOV Cone + Wall LOS Occlusion + Omnidirectional Hearing)
        ai.seesTarget   = false;
        ai.hearsTarget  = false;
        ai.distToTarget = 999.0f;
        glm::vec3 targetPos(0.0f);
        bool hasTarget = (tgtIdx >= 0 && tgtIdx != idx);

        if (hasTarget) {
            targetPos = glm::vec3(objects[tgtIdx].model[3]);
            glm::vec3 toT = targetPos - pos;
            toT.z = 0.0f;
            float dist = glm::length(toT);
            ai.distToTarget = dist;

            if (dist <= ai.hearingRange) {
                ai.hearsTarget = true;
                hearingCount++;
            }
            if (dist <= ai.visionRange && dist > 1e-4f) {
                glm::vec3 dirToT = toT / dist;
                float cosHalfFov = std::cos(glm::radians(std::clamp(ai.visionFovDeg * 0.5f, 5.0f, 179.0f)));
                if (glm::dot(fwd, dirToT) >= cosHalfFov) {
                    if (m_navGrid->hasLineOfSight(pos, targetPos)) {
                        ai.seesTarget = true;
                        seeingCount++;
                    }
                }
            }
        }

        if (!isPlaying) continue;

        // 3B. Behavior Decision -> Desired Goal World Position
        bool needGoal = false;
        glm::vec3 desiredGoal = ai.currentGoal;
        bool alert = (ai.seesTarget || ai.hearsTarget);

        switch (ai.mode) {
            case AIBehaviorMode::Idle:
                ai.activeState = AIStateRuntime::Idle;
                break;

            case AIBehaviorMode::Patrol:
                ai.activeState = AIStateRuntime::Patrolling;
                desiredGoal = ai.patrolGoingToB ? ai.patrolPointB : ai.homePosition;
                if (glm::length(glm::vec2(desiredGoal.x - pos.x, desiredGoal.y - pos.y)) < 1.1f) {
                    ai.patrolGoingToB = !ai.patrolGoingToB;
                    desiredGoal = ai.patrolGoingToB ? ai.patrolPointB : ai.homePosition;
                    ai.waypointsReached++;
                    m_telemetry.totalWaypointsReached++;
                    needGoal = true;
                }
                break;

            case AIBehaviorMode::Chase:
                if (hasTarget) {
                    ai.activeState = AIStateRuntime::Chasing;
                    desiredGoal = targetPos;
                } else {
                    ai.activeState = AIStateRuntime::Idle;
                }
                break;

            case AIBehaviorMode::Guard:
                if (hasTarget && alert) {
                    ai.activeState = AIStateRuntime::Chasing;
                    desiredGoal = targetPos;
                } else {
                    float distHome = glm::length(glm::vec2(ai.homePosition.x - pos.x, ai.homePosition.y - pos.y));
                    if (distHome > 1.0f) {
                        ai.activeState = AIStateRuntime::Patrolling;
                        desiredGoal = ai.homePosition;
                    } else {
                        ai.activeState = AIStateRuntime::Idle;
                    }
                }
                break;

            case AIBehaviorMode::Flee:
                if (hasTarget && (alert || ai.distToTarget < ai.visionRange * 0.85f)) {
                    ai.activeState = AIStateRuntime::Fleeing;
                    glm::vec3 away = pos - targetPos;
                    away.z = 0.0f;
                    float al = glm::length(away);
                    away = (al > 1e-4f) ? (away / al) : glm::vec3(1.0f, 0.0f, 0.0f);
                    desiredGoal = pos + away * 9.0f;
                } else {
                    ai.activeState = AIStateRuntime::Patrolling;
                    if (ai.currentPath.empty() || ai.currentWaypoint >= static_cast<int>(ai.currentPath.size())) {
                        desiredGoal = m_navGrid->sampleWalkablePoint(
                            m_frameSeed + static_cast<uint32_t>(obj.id * 97), ai.allowedSectorMask, ai.allowedAreaMask);
                        needGoal = true;
                    }
                }
                break;

            case AIBehaviorMode::Wander:
                ai.activeState = AIStateRuntime::Patrolling;
                if (ai.currentPath.empty() || ai.currentWaypoint >= static_cast<int>(ai.currentPath.size())) {
                    desiredGoal = m_navGrid->sampleWalkablePoint(
                        m_frameSeed * 13u + static_cast<uint32_t>(obj.id * 53), ai.allowedSectorMask, ai.allowedAreaMask);
                    needGoal = true;
                }
                break;
        }

        // 3C. Enqueue Async A* Repath Request when needed (also immediately reroute if a live-toggled sector blocked our path!)
        if (ai.repathTimer > 0.0f) ai.repathTimer = std::max(0.0f, ai.repathTimer - dt);
        bool pathEmpty = (ai.currentPath.empty() || ai.currentWaypoint >= static_cast<int>(ai.currentPath.size()));
        bool pathBlockedBySector = false;
        if (!pathEmpty) {
            for (int wi = ai.currentWaypoint; wi < static_cast<int>(ai.currentPath.size()); ++wi) {
                if (!m_navGrid->isWorldWalkable(ai.currentPath[wi], ai.allowedSectorMask, ai.allowedAreaMask)) {
                    pathBlockedBySector = true;
                    break;
                }
            }
        }
        bool goalShifted = (glm::length(glm::vec2(desiredGoal.x - ai.currentGoal.x, desiredGoal.y - ai.currentGoal.y)) > 1.35f);

        if (ai.activeState != AIStateRuntime::Idle && !ai.pathPending &&
            (needGoal || pathEmpty || pathBlockedBySector || (ai.repathTimer <= 0.0f && goalShifted)) &&
            static_cast<int>(repathBatch.size()) < m_config.maxRepathsPerFrame) {
            ai.currentGoal = desiredGoal;
            ai.repathTimer = m_config.repathIntervalSec + static_cast<float>(obj.id % 7) * 0.06f;
            ai.pathPending = true;
            repathBatch.push_back({ obj.id, pos, desiredGoal, ai.allowedSectorMask, ai.allowedAreaMask });
        }

        // 3D. Follow Smoothed Path Waypoints + Spatial-Hash RVO Crowd Avoidance!
        glm::vec3 desiredVel(0.0f);
        if (ai.activeState != AIStateRuntime::Idle &&
            !ai.currentPath.empty() &&
            ai.currentWaypoint < static_cast<int>(ai.currentPath.size())) {
            glm::vec3 wp = ai.currentPath[ai.currentWaypoint];
            glm::vec3 toWp = wp - pos;
            toWp.z = 0.0f;
            float distWp = glm::length(toWp);

            if (distWp < 0.65f) {
                ai.currentWaypoint++;
                ai.waypointsReached++;
                m_telemetry.totalWaypointsReached++;
                if (ai.currentWaypoint < static_cast<int>(ai.currentPath.size())) {
                    wp = ai.currentPath[ai.currentWaypoint];
                    toWp = wp - pos;
                    toWp.z = 0.0f;
                    distWp = glm::length(toWp);
                }
            }

            if (distWp > 0.05f && ai.currentWaypoint < static_cast<int>(ai.currentPath.size())) {
                float speedMul = (ai.activeState == AIStateRuntime::Chasing || ai.activeState == AIStateRuntime::Fleeing) ? 1.32f : 1.0f;
                desiredVel = (toWp / distWp) * (ai.moveSpeed * speedMul);
            }
        }

        // RVO Crowd Separation via O(1) 3x3 Spatial Hash Neighborhood
        glm::vec3 rvoForce(0.0f);
        int gx = static_cast<int>(std::floor(pos.x / kHashCell));
        int gy = static_cast<int>(std::floor(pos.y / kHashCell));
        for (int ny = gy - 1; ny <= gy + 1; ++ny) {
            for (int nx = gx - 1; nx <= gx + 1; ++nx) {
                auto it = spatialHash.find({nx, ny});
                if (it == spatialHash.end()) continue;
                for (int otherIdx : it->second) {
                    if (otherIdx == idx) continue;
                    glm::vec3 oPos = glm::vec3(objects[otherIdx].model[3]);
                    glm::vec3 diff = pos - oPos;
                    diff.z = 0.0f;
                    float d = glm::length(diff);
                    float minSep = ai.agentRadius + objects[otherIdx].aiAgent.agentRadius + 0.25f;
                    if (d < minSep && d > 1e-4f) {
                        float push = (minSep - d) / minSep;
                        rvoForce += (diff / d) * (push * ai.moveSpeed * m_config.rvoSeparationWeight);
                    }
                }
            }
        }

        glm::vec3 finalVel = desiredVel + rvoForce;
        float maxSpd = ai.moveSpeed * 1.45f;
        float spd = glm::length(finalVel);
        if (spd > maxSpd && spd > 1e-4f) {
            finalVel *= (maxSpd / spd);
        }

        // Smooth acceleration & wall-safe step on NavGrid
        ai.velocity = glm::mix(ai.velocity, finalVel, std::min(1.0f, dt * 10.0f));
        glm::vec3 nextPos = pos + ai.velocity * dt;

        // Keep agent on walkable NavGrid cells respecting per-agent Sector & Area masks!
        if (!m_navGrid->isWorldWalkable(nextPos, ai.allowedSectorMask, ai.allowedAreaMask)) {
            glm::vec3 tryX(nextPos.x, pos.y, pos.z);
            glm::vec3 tryY(pos.x, nextPos.y, pos.z);
            if (m_navGrid->isWorldWalkable(tryX, ai.allowedSectorMask, ai.allowedAreaMask)) nextPos = tryX;
            else if (m_navGrid->isWorldWalkable(tryY, ai.allowedSectorMask, ai.allowedAreaMask)) nextPos = tryY;
            else nextPos = pos;
        }

        float groundZ = m_navGrid->sampleHeightZ(nextPos);
        if (obj.skeleton.enabled) {
            nextPos.z += (groundZ - nextPos.z) * std::min(1.0f, dt * 14.0f);
            obj.skeleton.autoWalk = false; // AINavSystem drives this rigged character!
            if (glm::length(ai.velocity) > 0.35f) {
                obj.skeleton.animState = (ai.activeState == AIStateRuntime::Chasing || ai.activeState == AIStateRuntime::Fleeing)
                    ? SkeletonAnimState::Run : SkeletonAnimState::Walk;
            } else {
                obj.skeleton.animState = SkeletonAnimState::Idle;
            }
        } else {
            // Standard non-skeleton AI capsule/cube rests half-height above ground
            float halfZ = glm::length(glm::vec3(obj.model[2])) * 0.5f;
            float targetZ = groundZ + halfZ;
            nextPos.z += (targetZ - nextPos.z) * std::min(1.0f, dt * 14.0f);
        }

        // Smoothly rotate actor to face movement direction (Z-up, local +Y forward)
        float velMag = glm::length(glm::vec2(ai.velocity.x, ai.velocity.y));
        glm::vec3 scVec(
            glm::length(glm::vec3(obj.model[0])),
            glm::length(glm::vec3(obj.model[1])),
            glm::length(glm::vec3(obj.model[2]))
        );
        if (velMag > 0.15f) {
            float desiredYaw = std::atan2(ai.velocity.y, ai.velocity.x) - kPi * 0.5f;
            float curYaw     = std::atan2(fwd.y, fwd.x) - kPi * 0.5f;
            float diffYaw    = desiredYaw - curYaw;
            while (diffYaw >  kPi) diffYaw -= 2.0f * kPi;
            while (diffYaw < -kPi) diffYaw += 2.0f * kPi;
            float maxStep = glm::radians(ai.turnSpeedDeg) * dt;
            float newYaw  = curYaw + std::clamp(diffYaw, -maxStep, maxStep);

            obj.prevModel = obj.model;
            obj.model = glm::translate(glm::mat4(1.0f), nextPos)
                      * glm::rotate(glm::mat4(1.0f), newYaw, glm::vec3(0.0f, 0.0f, 1.0f))
                      * glm::scale(glm::mat4(1.0f), scVec);
            obj.localModel = obj.model;
        } else {
            obj.prevModel = obj.model;
            obj.model[3] = glm::vec4(nextPos, 1.0f);
            obj.localModel = obj.model;
        }
    }

    m_telemetry.agentsSeeingTarget  = seeingCount;
    m_telemetry.agentsHearingTarget = hearingCount;

    // 4. Dispatch batched A* pathfinding asynchronously via Cogent::Threading::JobSystem!
    if (!repathBatch.empty()) {
        std::shared_ptr<NavGrid> gridSnap = m_navGrid;
        bool useAsync = m_config.asyncJobPathfinding && Cogent::Threading::JobSystem::Get().IsInitialized();

        if (useAsync) {
            m_pendingJobs.fetch_add(1, std::memory_order_release);
            m_telemetry.asyncJobsDispatched++;
            auto batchPtr = std::make_shared<std::vector<PathRequest>>(std::move(repathBatch));

            Cogent::Threading::JobSystem::Get().Execute([this, gridSnap, batchPtr]() {
                AStarScratch localScratch;
                std::vector<PathResult> localResults;
                localResults.reserve(batchPtr->size());

                for (const auto& req : *batchPtr) {
                    PathResult res{};
                    res.actorId = req.actorId;
                    res.success = gridSnap->findPath(req.start, req.goal, res.path, localScratch,
                                                     req.allowedSectorMask, req.allowedAreaMask);
                    localResults.push_back(std::move(res));
                }

                {
                    std::lock_guard<std::mutex> lk(m_resultsMutex);
                    for (auto& r : localResults) {
                        m_completedPaths.push_back(std::move(r));
                    }
                }
                m_pendingJobs.fetch_sub(1, std::memory_order_release);
            });
        } else {
            // Fast synchronous fallback (e.g. standalone Runtime without JobSystem or Sync toggle)
            for (const auto& req : repathBatch) {
                std::vector<glm::vec3> p;
                bool ok = gridSnap->findPath(req.start, req.goal, p, m_syncScratch,
                                             req.allowedSectorMask, req.allowedAreaMask);
                if (req.actorId >= 0 && req.actorId <= maxId) {
                    int idx = idToIndex[req.actorId];
                    if (idx >= 0 && objects[idx].aiAgent.enabled) {
                        objects[idx].aiAgent.pathPending = false;
                        if (ok && !p.empty()) {
                            objects[idx].aiAgent.currentPath = std::move(p);
                            objects[idx].aiAgent.currentWaypoint = 0;
                            m_telemetry.pathsSolvedTotal++;
                        }
                    }
                }
            }
        }
    }

    auto t1 = std::chrono::high_resolution_clock::now();
    m_telemetry.lastTickMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
}

} // namespace Cogent::AI
