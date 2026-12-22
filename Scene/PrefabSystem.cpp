#include "PrefabSystem.hpp"
#include "SceneSerializer.hpp"
#include "../Core/Logger.hpp"

#include <fstream>
#include <filesystem>
#include <unordered_map>
#include <unordered_set>
#include <algorithm>
#include <glm/gtc/matrix_transform.hpp>

namespace Cogent::SceneIO {

namespace {

// Recursively collect rootIndex + all descendant indices in breadth-first parent-before-child order
void CollectSubtreeIndices(int rootIdx, const std::vector<GameObject>& objects, std::vector<int>& outIndices) {
    outIndices.clear();
    if (rootIdx < 0 || rootIdx >= static_cast<int>(objects.size())) return;

    std::unordered_set<int> visited;
    std::vector<int> queue;
    queue.push_back(rootIdx);
    visited.insert(rootIdx);

    size_t head = 0;
    while (head < queue.size()) {
        int curIdx = queue[head++];
        outIndices.push_back(curIdx);
        int curId = objects[curIdx].id;
        for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
            if (visited.count(i)) continue;
            if (objects[i].parentId == curId && curId >= 0) {
                visited.insert(i);
                queue.push_back(i);
            }
        }
    }
}

void CopyPrefabComponentPayload(GameObject& dst, const GameObject& src) {
    // Preserve instance identity, hierarchy link & world transform!
    int         keepId       = dst.id;
    uint64_t    keepUuid     = dst.uuid;
    int         keepParent   = dst.parentId;
    glm::mat4   keepModel    = dst.model;
    glm::mat4   keepLocal    = dst.localModel;
    glm::mat4   keepPrev     = dst.prevModel;
    std::string keepPrefab   = dst.prefabSourcePath;
    uint64_t    keepPrefUuid = dst.prefabRootUuid;

    dst = src;
    dst.id               = keepId;
    dst.uuid             = keepUuid;
    dst.parentId         = keepParent;
    dst.model            = keepModel;
    dst.localModel       = keepLocal;
    dst.prevModel        = keepPrev;
    dst.prefabSourcePath = keepPrefab;
    dst.prefabRootUuid   = keepPrefUuid;
}

} // namespace

bool PrefabSystem::SaveAsPrefab(
    int                            rootIndex,
    const std::vector<GameObject>& allObjects,
    const std::string&             filepath
) {
    if (rootIndex < 0 || rootIndex >= static_cast<int>(allObjects.size())) {
        LOG_ERROR("PrefabSystem: Invalid rootIndex for SaveAsPrefab.");
        return false;
    }

    std::vector<int> subtreeIndices;
    CollectSubtreeIndices(rootIndex, allObjects, subtreeIndices);
    if (subtreeIndices.empty()) return false;

    try {
        std::filesystem::path p(filepath);
        if (p.has_parent_path()) {
            std::filesystem::create_directories(p.parent_path());
        }
    } catch (...) {}

    // Normalize root world position to origin (0,0,0) while keeping exact child relative offsets
    const glm::vec3 rootPos = glm::vec3(allObjects[rootIndex].model[3]);
    const glm::mat4 invOffset = glm::translate(glm::mat4(1.0f), -rootPos);

    std::unordered_map<int, int> oldIdToPrefabLocalId;
    std::vector<GameObject> prefabNodes;
    prefabNodes.reserve(subtreeIndices.size());

    for (size_t k = 0; k < subtreeIndices.size(); ++k) {
        GameObject copy = allObjects[subtreeIndices[k]];
        int newLocalId = static_cast<int>(k);
        oldIdToPrefabLocalId[copy.id] = newLocalId;
        copy.id = newLocalId;
        if (k == 0) {
            copy.parentId = -1;
        } else {
            auto pit = oldIdToPrefabLocalId.find(copy.parentId);
            copy.parentId = (pit != oldIdToPrefabLocalId.end()) ? pit->second : 0;
        }
        copy.model            = invOffset * copy.model;
        copy.localModel       = copy.model;
        copy.prevModel        = copy.model;
        copy.prefabSourcePath = filepath;
        prefabNodes.push_back(std::move(copy));
    }

    std::ofstream out(filepath, std::ios::out | std::ios::trunc);
    if (!out.is_open()) {
        LOG_ERROR("PrefabSystem: Failed to open .cprefab for writing: " + filepath);
        return false;
    }

    out << "COGENT_PREFAB_V1\n";
    SceneSerializer::WriteObjects(out, prefabNodes);
    out.close();
    LOG_INFO("PrefabSystem [FIX-62]: Saved " + std::to_string(prefabNodes.size()) + "-node prefab to " + filepath);
    return true;
}

int PrefabSystem::InstantiatePrefab(
    const std::string&       filepath,
    std::vector<GameObject>& allObjects,
    const glm::vec3&         spawnPos,
    std::vector<int>*        outSpawnedIndices
) {
    std::ifstream in(filepath);
    if (!in.is_open()) {
        LOG_WARN("PrefabSystem: Prefab file not found: " + filepath);
        return -1;
    }

    std::string header;
    if (!std::getline(in, header) ||
        (header.rfind("COGENT_PREFAB_V1", 0) != 0 &&
         header.rfind("COGENT_SCENE_V1", 0) != 0 &&
         header.rfind("COGENT_SCENE_V2", 0) != 0)) {
        LOG_ERROR("PrefabSystem: Invalid .cprefab header in " + filepath);
        return -1;
    }

    std::vector<GameObject> templateNodes;
    SceneSerializer::ReadObjects(in, templateNodes);
    in.close();
    if (templateNodes.empty()) return -1;

    int nextId = 0;
    for (const auto& o : allObjects) {
        if (o.id >= nextId) nextId = o.id + 1;
    }

    const glm::mat4 spawnShift = glm::translate(glm::mat4(1.0f), spawnPos);
    std::unordered_map<int, int> templateIdToSceneId;

    int rootSpawnedIdx = -1;
    uint64_t instanceRootUuid = Cogent::Core::GenerateUUID();

    if (outSpawnedIndices) outSpawnedIndices->clear();

    for (size_t k = 0; k < templateNodes.size(); ++k) {
        GameObject inst = templateNodes[k];
        int oldTemplateId = inst.id;
        int assignedId = nextId++;
        templateIdToSceneId[oldTemplateId] = assignedId;

        inst.id   = assignedId;
        inst.uuid = (k == 0) ? instanceRootUuid : Cogent::Core::GenerateUUID();

        if (k == 0 || inst.parentId < 0) {
            inst.parentId = -1;
        } else {
            auto pit = templateIdToSceneId.find(inst.parentId);
            inst.parentId = (pit != templateIdToSceneId.end()) ? pit->second : templateIdToSceneId[templateNodes[0].id];
        }

        inst.model            = spawnShift * inst.model;
        inst.localModel       = inst.model;
        inst.prevModel        = inst.model;
        inst.prefabSourcePath = filepath;
        inst.prefabRootUuid   = instanceRootUuid;

        int newIdx = static_cast<int>(allObjects.size());
        allObjects.push_back(std::move(inst));
        if (k == 0) rootSpawnedIdx = newIdx;
        if (outSpawnedIndices) outSpawnedIndices->push_back(newIdx);
    }

    return rootSpawnedIdx;
}

bool PrefabSystem::ApplyOverridesToPrefab(
    int                      instanceIndex,
    std::vector<GameObject>& allObjects
) {
    if (instanceIndex < 0 || instanceIndex >= static_cast<int>(allObjects.size())) return false;
    const std::string prefabPath = allObjects[instanceIndex].prefabSourcePath;
    if (prefabPath.empty()) return false;

    if (!SaveAsPrefab(instanceIndex, allObjects, prefabPath)) return false;

    // Propagate updated root component data to sibling instances linked to the same .cprefab
    const GameObject updatedSrc = allObjects[instanceIndex];
    int syncedCount = 0;
    for (int i = 0; i < static_cast<int>(allObjects.size()); ++i) {
        if (i == instanceIndex) continue;
        auto& sib = allObjects[i];
        if (sib.prefabSourcePath == prefabPath && sib.parentId == -1) {
            CopyPrefabComponentPayload(sib, updatedSrc);
            ++syncedCount;
        }
    }
    LOG_INFO("PrefabSystem [FIX-62]: Applied overrides to " + prefabPath + " (synced " + std::to_string(syncedCount) + " sibling instances).");
    return true;
}

bool PrefabSystem::RevertInstanceToPrefab(
    int                      instanceIndex,
    std::vector<GameObject>& allObjects
) {
    if (instanceIndex < 0 || instanceIndex >= static_cast<int>(allObjects.size())) return false;
    const std::string prefabPath = allObjects[instanceIndex].prefabSourcePath;
    if (prefabPath.empty()) return false;

    std::ifstream in(prefabPath);
    if (!in.is_open()) return false;
    std::string header;
    if (!std::getline(in, header) || header.rfind("COGENT_PREFAB_V1", 0) != 0) return false;

    std::vector<GameObject> templateNodes;
    SceneSerializer::ReadObjects(in, templateNodes);
    in.close();
    if (templateNodes.empty()) return false;

    CopyPrefabComponentPayload(allObjects[instanceIndex], templateNodes[0]);
    LOG_INFO("PrefabSystem [FIX-62]: Reverted " + allObjects[instanceIndex].name + " to " + prefabPath);
    return true;
}

} // namespace Cogent::SceneIO
