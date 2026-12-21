#pragma once

#include <string>
#include <vector>
#include <memory>
#include <functional>
#include <cstdint>
#include <glm/glm.hpp>
#include "../../Core/Types.hpp"
#include "../../Core/InputActionSystem.hpp"
#include "../../Core/ObjectPool.hpp"
#include "../../Editor/UI/NodeCanvas.hpp"
#include "../../Physics/PhysicsWorld.hpp"
#include "../../Gameplay/GameplayAbilitySystem.hpp"
#include "../../Gameplay/RPGSystems.hpp"
#include "../../Scene/SaveGameManager.hpp"

struct GLFWwindow;

namespace Cogent::Scripting {

// [FIX-28] Structured syntax/compile diagnostic with exact 1-based line & column span
struct LuauDiagnostic {
    int         line      = 1;
    int         colStart  = 1;
    int         colEnd    = 1;
    std::string message;
    bool        isWarning = false;
};

struct LuauExecContext {
    GLFWwindow*                    window       = nullptr;
    std::vector<GameObject>*       gameObjects  = nullptr;
    Cogent::Physics::PhysicsWorld* physicsWorld = nullptr;
    Cogent::Core::InputActionSystem*       inputActions = nullptr; // [FIX-62] Enhanced Input Actions
    Cogent::Core::ScriptObjectPoolManager* objectPools  = nullptr; // [FIX-62] Zero-Alloc Object Pool
    Cogent::Gameplay::GameplayCombatManager* gasManager = nullptr; // [FIX-89] Gameplay Ability System & Combat
    Cogent::Gameplay::RPGManager*            rpgManager = nullptr; // [FIX-90] Inventory, Loot, Quest DAG & Dialogue
    Cogent::Scene::SaveGameManager*          saveManager = nullptr;// [FIX-97] Local Save-Slot & Autosave Serialization
    float                          deltaTime    = 0.0f;
    float                          elapsedTime  = 0.0f;
    std::function<void(const std::string&, const std::string&, int)> onToast;
    std::function<void(int, glm::vec3)> onSpawnPrimitive;
    // [PHASE 7] Animation State Machine Bridge callable from Luau: Anim.play(clip, blend) / Anim.stop() / Anim.setTime(t)
    std::function<bool(const std::string&, float)> onPlayAnim;
    std::function<void()>                          onStopAnim;
    std::function<void(float)>                     onSetAnimTime;
    // [PHASE 8] Spatial Audio Bridge callable from Luau: Audio.play(clip, vol, [x, y, z])
    std::function<bool(const std::string&, float, bool, glm::vec3)> onPlayAudio;
    // [FIX-29] Event-Driven Audio Bank Bridge callable from Luau: Audio.playEvent(eventName, [x, y, z], [volScale])
    std::function<bool(const std::string&, float, bool, glm::vec3)> onPlayAudioEvent;
    // [PHASE 9] GPU Compute VFX Bridge callable from Luau: VFX.spawn(preset, x, y, z, [count])
    std::function<void(const std::string&, glm::vec3, uint32_t)> onSpawnVFX;
    // [FIX-13] Real Blueprint Execution Trace callbacks (only fired during Play Mode by transpiled Blueprint graphs)
    std::function<void(uint32_t)>           onTraceNode;
    std::function<void(uint32_t, uint32_t)> onTraceWire;
    std::function<void(uint32_t)>           onTraceError;
    uint32_t                                lastTracedNodeId = 0;
};

// pImpl-isolated Sandboxed Luau Bytecode VM Runtime (Phase 6)
// Runs BOTH hand-written .luau scripts AND Blueprint-to-Luau transpiled graphs at native bytecode speed.
class LuauRuntime {
public:
    LuauRuntime();
    ~LuauRuntime();

    LuauRuntime(const LuauRuntime&) = delete;
    LuauRuntime& operator=(const LuauRuntime&) = delete;

    void init();
    void shutdown();

    // Validates syntax & compiles Luau source to bytecode (used by Script Editor & Blueprint Studio Compile)
    bool validateSource(const std::string& source, const std::string& chunkName, std::string& outError, float* outCompileMs = nullptr);

    // [FIX-28] Read-only AST + Bytecode Diagnostics returning ALL exact (line, colStart, colEnd, message) errors without mutating VM!
    bool diagnoseSource(const std::string& source, const std::string& chunkName, std::vector<LuauDiagnostic>& outDiagnostics, float* outCompileMs = nullptr);

    // Compiles & binds all actors carrying scriptPath (.luau) or blueprintPath (transpiled to Luau!) on Play start
    void beginPlay(
        const std::vector<GameObject>& objects,
        const Cogent::Editor::UI::NodeCanvas& activeEditorCanvas,
        LuauExecContext& ctx
    );

    // Instant <5ms Hot-Reload of a .luau file while Play Mode is active
    bool hotReloadScript(
        const std::string& scriptPath,
        const std::string& newSource,
        LuauExecContext& ctx,
        std::string* outError = nullptr
    );

    // Executes onTick(self, dt, time) + onCollision(...) for all bound actors
    void tick(
        LuauExecContext& ctx,
        const std::vector<Cogent::Physics::CollisionEvent>& collisions
    );

    void endPlay();

    // Live Telemetry
    size_t   getActiveActorCount() const;
    float    getLastTickMs() const;
    float    getLastCompileMs() const;
    uint64_t getTotalTicksExecuted() const;
    uint64_t getTotalErrors() const;
    const std::string& getLastError() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace Cogent::Scripting
