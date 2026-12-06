#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vector>
#include "../../AI/NAIManager.hpp"
#include "../../Optimization/PlayAutoOptimizer.hpp"
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct NAIPanelActions {
    bool spawnNAIStressTest = false;
    bool retrainPolicyML    = false;
    bool savePolicyCML      = false;
    bool reloadPolicyCML    = false;
};

// [PHASE J - v1.0.0-RC] Visual Behavior Tree Live Debugger (Green/Red/Yellow),
// Realtime Blackboard Inspector & Pure On-Device CogentML (.cml) Studio!
class NAIPanel {
public:
    NAIPanelActions RenderImGui(
        bool* pOpen,
        std::vector<GameObject>& gameObjects,
        int selectedObjectIndex,
        Cogent::Optimization::PlayAutoOptimizer* autoOptimizer
    );

private:
    void RenderBehaviorTreeNodeRecursive(const Cogent::AI::BTNode* node, int depth);
    int  m_inspectedActorId = -1;
};

} // namespace Cogent::Editor::UI
