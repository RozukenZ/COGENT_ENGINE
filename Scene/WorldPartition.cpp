#include "WorldPartition.hpp"

#include <algorithm>
#include <cmath>

namespace Cogent::Scene {

void WorldPartitionSystem::configure(const PartitionConfig& cfg) {
    const bool cellSizeChanged = std::abs(cfg.cellSize - m_cfg.cellSize) > 1e-6;
    m_cfg = cfg;
    m_cfg.cellSize         = std::clamp(m_cfg.cellSize, 8.0, 4096.0);
    m_cfg.loadRadius       = std::max(1.0, m_cfg.loadRadius);
    m_cfg.unloadHysteresis = std::max(0.0, m_cfg.unloadHysteresis);
    m_cfg.hlodRadius       = std::max(0.0, m_cfg.hlodRadius);
    m_cfg.rebaseThreshold  = std::max(1.0, m_cfg.rebaseThreshold);
    if (cellSizeChanged && !m_actors.empty()) {
        rebuildCellMembership();
    }
}

void WorldPartitionSystem::clear() {
    m_cells.clear();
    m_actors.clear();
    m_worldOrigin = glm::dvec3(0.0);
    m_rebaseCount = 0;
    m_lastStats   = StreamingUpdateResult{};
}

CellCoord WorldPartitionSystem::worldToCell(const glm::dvec3& worldPos) const noexcept {
    const double inv = 1.0 / m_cfg.cellSize;
    return CellCoord{
        static_cast<int64_t>(std::floor(worldPos.x * inv)),
        static_cast<int64_t>(std::floor(worldPos.y * inv))
    };
}

double WorldPartitionSystem::distanceToCell2D(const glm::dvec3& worldPos, const CellCoord& cell) const noexcept {
    const double minX = static_cast<double>(cell.x) * m_cfg.cellSize;
    const double maxX = minX + m_cfg.cellSize;
    const double minY = static_cast<double>(cell.y) * m_cfg.cellSize;
    const double maxY = minY + m_cfg.cellSize;

    double dx = 0.0;
    if (worldPos.x < minX)      dx = minX - worldPos.x;
    else if (worldPos.x > maxX) dx = worldPos.x - maxX;

    double dy = 0.0;
    if (worldPos.y < minY)      dy = minY - worldPos.y;
    else if (worldPos.y > maxY) dy = worldPos.y - maxY;

    return std::sqrt(dx * dx + dy * dy);
}

void WorldPartitionSystem::removeActorFromCell(uint64_t actorId, const CellCoord& cell) {
    auto it = m_cells.find(cell);
    if (it == m_cells.end()) return;
    auto& list = it->second.actors;
    auto pos = std::find(list.begin(), list.end(), actorId);
    if (pos != list.end()) {
        *pos = list.back();
        list.pop_back();
    }
    if (list.empty()) {
        m_cells.erase(it);
    }
}

void WorldPartitionSystem::rebuildCellMembership() {
    m_cells.clear();
    for (auto& kv : m_actors) {
        auto& rec = kv.second;
        rec.cell = worldToCell(rec.worldPos);
        auto& c  = m_cells[rec.cell];
        c.coord  = rec.cell;
        c.actors.push_back(rec.actorId);
    }
}

void WorldPartitionSystem::registerActor(uint64_t actorId,
                                         const glm::dvec3& worldPos,
                                         uint32_t dataLayerMask,
                                         bool alwaysLoaded) {
    auto existing = m_actors.find(actorId);
    if (existing != m_actors.end()) {
        const CellCoord newCell = worldToCell(worldPos);
        if (existing->second.cell != newCell) {
            removeActorFromCell(actorId, existing->second.cell);
            auto& c = m_cells[newCell];
            c.coord = newCell;
            c.actors.push_back(actorId);
            existing->second.cell = newCell;
        }
        existing->second.worldPos      = worldPos;
        existing->second.dataLayerMask = dataLayerMask;
        existing->second.alwaysLoaded  = alwaysLoaded;
        return;
    }

    PartitionActorRecord rec{};
    rec.actorId       = actorId;
    rec.worldPos      = worldPos;
    rec.cell          = worldToCell(worldPos);
    rec.dataLayerMask = dataLayerMask;
    rec.alwaysLoaded  = alwaysLoaded;
    rec.state         = alwaysLoaded ? CellState::Loaded : CellState::Unloaded;

    m_actors.emplace(actorId, rec);
    auto& cell = m_cells[rec.cell];
    cell.coord = rec.cell;
    cell.actors.push_back(actorId);
}

void WorldPartitionSystem::updateActorWorldPos(uint64_t actorId, const glm::dvec3& newWorldPos) {
    auto it = m_actors.find(actorId);
    if (it == m_actors.end()) return;
    it->second.worldPos = newWorldPos;
    const CellCoord newCell = worldToCell(newWorldPos);
    if (newCell != it->second.cell) {
        removeActorFromCell(actorId, it->second.cell);
        it->second.cell = newCell;
        auto& c = m_cells[newCell];
        c.coord = newCell;
        c.actors.push_back(actorId);
    }
}

void WorldPartitionSystem::setActorAlwaysLoaded(uint64_t actorId, bool alwaysLoaded) {
    auto it = m_actors.find(actorId);
    if (it != m_actors.end()) {
        it->second.alwaysLoaded = alwaysLoaded;
        if (alwaysLoaded) it->second.state = CellState::Loaded;
    }
}

void WorldPartitionSystem::unregisterActor(uint64_t actorId) {
    auto it = m_actors.find(actorId);
    if (it == m_actors.end()) return;
    removeActorFromCell(actorId, it->second.cell);
    m_actors.erase(it);
}

bool WorldPartitionSystem::hasActor(uint64_t actorId) const noexcept {
    return m_actors.find(actorId) != m_actors.end();
}

void WorldPartitionSystem::setDataLayerActive(uint32_t layerIndex, bool active) noexcept {
    if (layerIndex >= 32u) return;
    const uint32_t bit = 1u << layerIndex;
    if (active) m_activeDataLayers |= bit;
    else        m_activeDataLayers &= ~bit;
}

bool WorldPartitionSystem::isDataLayerActive(uint32_t layerIndex) const noexcept {
    if (layerIndex >= 32u) return false;
    return (m_activeDataLayers & (1u << layerIndex)) != 0u;
}

StreamingUpdateResult WorldPartitionSystem::updateStreaming(const glm::dvec3& cameraWorldPosDouble) {
    StreamingUpdateResult res{};
    res.cameraWorldPos = cameraWorldPosDouble;
    res.newOrigin      = m_worldOrigin;
    res.totalCells     = m_cells.size();
    res.totalActors    = m_actors.size();

    // 1. Floating Origin Rebasing: whenever ||C_d - O_d|| > R_rebase, shift O_d -> C_d
    const glm::dvec3 offsetFromOrigin = cameraWorldPosDouble - m_worldOrigin;
    const double distFromOrigin = glm::length(offsetFromOrigin);
    if (distFromOrigin > m_cfg.rebaseThreshold) {
        glm::dvec3 targetOrigin = cameraWorldPosDouble;
        if (m_cfg.snapOriginToGrid) {
            targetOrigin.x = std::floor(targetOrigin.x);
            targetOrigin.y = std::floor(targetOrigin.y);
            targetOrigin.z = std::floor(targetOrigin.z);
        }
        res.rebased     = true;
        res.rebaseDelta = targetOrigin - m_worldOrigin;
        m_worldOrigin   = targetOrigin;
        res.newOrigin   = m_worldOrigin;
        ++m_rebaseCount;
    }

    // 2. Spatial Hash Cell Streaming (Point-to-AABB 2D distance + hysteresis + optional HLOD)
    const double loadR   = m_cfg.loadRadius;
    const double unloadR = m_cfg.loadRadius + m_cfg.unloadHysteresis;
    const bool   hasHLOD = (m_cfg.hlodRadius > unloadR);

    for (auto& kv : m_cells) {
        PartitionCell& cell = kv.second;
        const double dist = distanceToCell2D(cameraWorldPosDouble, cell.coord);
        cell.lastDistToCamera = dist;

        const CellState prevState = cell.state;
        CellState nextState = CellState::Unloaded;

        if (dist <= loadR) {
            nextState = CellState::Loaded;
        } else if (prevState == CellState::Loaded && dist <= unloadR) {
            // Hysteresis band prevents rapid thrashing on cell boundary
            nextState = CellState::Loaded;
        } else if (hasHLOD && dist <= m_cfg.hlodRadius) {
            nextState = CellState::HLOD;
        } else {
            nextState = CellState::Unloaded;
        }

        if (prevState != CellState::Loaded && nextState == CellState::Loaded) {
            ++res.cellsLoadedThisTick;
        } else if (prevState == CellState::Loaded && nextState != CellState::Loaded) {
            ++res.cellsUnloadedThisTick;
        }
        cell.state = nextState;

        if (nextState == CellState::Loaded)    ++res.totalLoadedCells;
        else if (nextState == CellState::HLOD) ++res.totalHLODCells;
    }

    // 3. Propagate Cell State + Data Layer Filter + AlwaysLoaded override to actors
    for (auto& kv : m_actors) {
        PartitionActorRecord& rec = kv.second;
        if (rec.alwaysLoaded) {
            rec.state = CellState::Loaded;
        } else if ((rec.dataLayerMask & m_activeDataLayers) == 0u) {
            rec.state = CellState::Unloaded;
        } else {
            auto cit = m_cells.find(rec.cell);
            rec.state = (cit != m_cells.end()) ? cit->second.state : CellState::Unloaded;
        }
        if (rec.state == CellState::Loaded) {
            ++res.totalLoadedActors;
        }
    }

    m_lastStats = res;
    return res;
}

glm::vec3 WorldPartitionSystem::worldToLocalRender(const glm::dvec3& worldPosDouble) const noexcept {
    const glm::dvec3 rel = worldPosDouble - m_worldOrigin;
    return glm::vec3(static_cast<float>(rel.x), static_cast<float>(rel.y), static_cast<float>(rel.z));
}

glm::dvec3 WorldPartitionSystem::localRenderToWorld(const glm::vec3& localPos) const noexcept {
    return m_worldOrigin + glm::dvec3(static_cast<double>(localPos.x),
                                      static_cast<double>(localPos.y),
                                      static_cast<double>(localPos.z));
}

glm::vec3 WorldPartitionSystem::getActorLocalRenderPos(uint64_t actorId) const noexcept {
    auto it = m_actors.find(actorId);
    if (it == m_actors.end()) return glm::vec3(0.0f);
    return worldToLocalRender(it->second.worldPos);
}

glm::dvec3 WorldPartitionSystem::getActorWorldPos(uint64_t actorId) const noexcept {
    auto it = m_actors.find(actorId);
    if (it == m_actors.end()) return glm::dvec3(0.0);
    return it->second.worldPos;
}

CellState WorldPartitionSystem::getCellState(const CellCoord& cell) const noexcept {
    auto it = m_cells.find(cell);
    return (it != m_cells.end()) ? it->second.state : CellState::Unloaded;
}

CellState WorldPartitionSystem::getActorState(uint64_t actorId) const noexcept {
    auto it = m_actors.find(actorId);
    return (it != m_actors.end()) ? it->second.state : CellState::Unloaded;
}

bool WorldPartitionSystem::isActorLoaded(uint64_t actorId) const noexcept {
    return getActorState(actorId) == CellState::Loaded;
}

double WorldPartitionSystem::measureRelativeFloat32Error(const glm::dvec3& actorWorld,
                                                         const glm::dvec3& cameraWorld,
                                                         const glm::dvec3& origin) noexcept {
    // True double-precision vector from camera to actor
    const glm::dvec3 exactRel = actorWorld - cameraWorld;

    // FP32 render-space positions relative to floating origin
    const glm::vec3 actorLocalF32(static_cast<float>(actorWorld.x - origin.x),
                                  static_cast<float>(actorWorld.y - origin.y),
                                  static_cast<float>(actorWorld.z - origin.z));
    const glm::vec3 camLocalF32(static_cast<float>(cameraWorld.x - origin.x),
                                static_cast<float>(cameraWorld.y - origin.y),
                                static_cast<float>(cameraWorld.z - origin.z));
    const glm::vec3 renderRelF32 = actorLocalF32 - camLocalF32;

    const glm::dvec3 renderRelD(static_cast<double>(renderRelF32.x),
                                static_cast<double>(renderRelF32.y),
                                static_cast<double>(renderRelF32.z));
    return glm::length(renderRelD - exactRel);
}

} // namespace Cogent::Scene
