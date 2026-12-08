#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct SkeletonPanelActions {
    bool spawnSkeletonLabScene  = false;
    bool spawnHumanoidActor     = false;
    bool spawnQuadrupedActor    = false;
    int  autoPartitionRootIdx   = -1;
    int  buildArticulatedIdx    = -1;
    int  autoFitMeshActorIdx    = -1; // [FIX-32] Fit native FBX/glTF bones or T/A-Pose volumetric Auto-Rig to mesh
    int  selectActorIndex       = -1;
    std::vector<std::string> requestImportPaths; // [FIX-04] Quick native OS model/folder import for Auto-Bone testing
    bool enableAutoBoneForImport = false;
};

class SkeletonPanel {
public:
    SkeletonPanelActions RenderImGui(
        bool* pOpen,
        Cogent::Animation::SkeletonSystem& skeletonSystem,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        bool& showSkeletonOverlay,
        int* skeletonViewMode = nullptr
    );
};

} // namespace Cogent::Editor::UI
