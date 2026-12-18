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
    int  geodesicBindActorIdx   = -1; // [FIX-93] Run SIGGRAPH 2013 Geodesic Voxel Binding (64^3) on actor mesh
    int  weightPaintActorIdx    = -1; // [FIX-93] Apply interactive Weight Paint Brush stroke at selected bone
    int  weightPaintBoneIdx     = -1;
    float weightBrushRadius     = 0.25f;
    float weightBrushStrength   = 0.50f;
    int  weightBrushMode        = 0;  // 0=Add, 1=Subtract, 2=Blur, 3=Replace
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
