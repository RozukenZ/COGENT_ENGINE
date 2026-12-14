#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"

namespace Cogent::SceneIO {

// ============================================================================
// [FIX-62] REUSABLE PREFAB SYSTEM (.cprefab)
// Saves entire GameObject subtree (children, rig, materials, scripts, UI, physics)
// Instantiates independent copies with remapped IDs/UUIDs/parentId
// Supports Apply Overrides & Revert to Prefab!
// ============================================================================

class PrefabSystem {
public:
    // Save rootIndex and all its recursive descendants into a reusable .cprefab file
    static bool SaveAsPrefab(
        int                           rootIndex,
        const std::vector<GameObject>& allObjects,
        const std::string&            filepath
    );

    // Instantiate a .cprefab file into allObjects at spawnPos.
    // Returns index of spawned root in allObjects (or -1 on failure).
    static int InstantiatePrefab(
        const std::string&       filepath,
        std::vector<GameObject>& allObjects,
        const glm::vec3&         spawnPos,
        std::vector<int>*        outSpawnedIndices = nullptr
    );

    // Write instance overrides back to its .cprefab asset and sync sibling instances (preserving their world transforms!)
    static bool ApplyOverridesToPrefab(
        int                      instanceIndex,
        std::vector<GameObject>& allObjects
    );

    // Restore an instance's component data from its linked .cprefab asset (preserving its ID, UUID, parentId & world transform!)
    static bool RevertInstanceToPrefab(
        int                      instanceIndex,
        std::vector<GameObject>& allObjects
    );
};

} // namespace Cogent::SceneIO
