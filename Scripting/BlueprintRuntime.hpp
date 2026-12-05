#pragma once

#include <string>
#include <vector>
#include <unordered_map>
#include <unordered_set>
#include <functional>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Editor/UI/NodeCanvas.hpp"
#include "../Physics/PhysicsWorld.hpp"

struct GLFWwindow;

namespace Cogent::Scripting {

struct BPValue {
    float       f   = 0.0f;
    glm::vec3   v   = glm::vec3(0.0f);
    bool        b   = false;
    std::string s;
    int         obj = -1;
};

struct BlueprintExecContext {
    GLFWwindow*                     window       = nullptr;
    std::vector<GameObject>*        gameObjects  = nullptr;
    Cogent::Physics::PhysicsWorld*  physicsWorld = nullptr;
    float                           deltaTime    = 0.0f;
    float                           elapsedTime  = 0.0f;
    std::function<void(const std::string&, const std::string&, int)> onToast;
    std::function<void(int, glm::vec3)> onSpawnPrimitive;
};

class BlueprintRuntime {
public:
    // Loads & binds all GameObjects with non-empty blueprintPath when entering Play Mode
    void beginPlay(
        const std::vector<GameObject>& objects,
        const Cogent::Editor::UI::NodeCanvas& activeEditorCanvas,
        BlueprintExecContext& ctx
    );

    // Executes Event Tick, On Key Pressed, Pending Delays, and Jolt On Collision / On Trigger Enter
    void tick(
        BlueprintExecContext& ctx,
        const std::vector<Cogent::Physics::CollisionEvent>& collisions
    );

    // Clears all runtime instances on Stop
    void endPlay();

    size_t   getActiveInstanceCount() const { return _instances.size(); }
    uint64_t getTotalExecutedNodes() const  { return _totalExecutedNodes; }

private:
    struct PendingDelay {
        uint32_t outExecPinId = 0;
        float    remainingSec = 0.0f;
    };

    struct Instance {
        int                              actorIndex = -1;
        uint64_t                         actorUuid  = 0;
        Cogent::Editor::UI::NodeCanvas   graph;
        std::unordered_map<std::string, BPValue> variables;
        std::unordered_set<uint32_t>     doOnceFired;
        std::vector<PendingDelay>        delays;
        std::unordered_map<uint32_t, bool> prevKeyDown;
        // Cached output values produced by the last executed event/action node
        std::unordered_map<uint32_t, BPValue> pinOutputs;
    };

    std::vector<Instance> _instances;
    uint64_t _totalExecutedNodes = 0;

    void executeFromExecPin(Instance& inst, uint32_t outExecPinId, BlueprintExecContext& ctx, int& stepBudget);
    void executeNode(Instance& inst, const Cogent::Editor::UI::EditorNode& node, BlueprintExecContext& ctx, int& stepBudget);
    BPValue evaluateInputPin(Instance& inst, const Cogent::Editor::UI::NodePin& pin, BlueprintExecContext& ctx, int depth);
    BPValue evaluateOutputPin(Instance& inst, uint32_t outPinId, BlueprintExecContext& ctx, int depth);
    static int keyNameToGlfwKey(const std::string& keyName);
};

} // namespace Cogent::Scripting
