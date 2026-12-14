#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "BlueprintRuntime.hpp"
#include "../Core/Logger.hpp"
#include <GLFW/glfw3.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cmath>
#include <cctype>
#include <filesystem>

namespace fs = std::filesystem;

namespace Cogent::Scripting {

using namespace Cogent::Editor::UI;

namespace {

std::string ToUpper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

} // anonymous namespace

int BlueprintRuntime::keyNameToGlfwKey(const std::string& keyName) {
    std::string k = ToUpper(keyName);
    if (k == "SPACE") return GLFW_KEY_SPACE;
    if (k == "ENTER" || k == "RETURN") return GLFW_KEY_ENTER;
    if (k == "SHIFT" || k == "LSHIFT") return GLFW_KEY_LEFT_SHIFT;
    if (k == "UP") return GLFW_KEY_UP;
    if (k == "DOWN") return GLFW_KEY_DOWN;
    if (k == "LEFT") return GLFW_KEY_LEFT;
    if (k == "RIGHT") return GLFW_KEY_RIGHT;
    if (k.size() == 1) {
        char c = k[0];
        if (c >= 'A' && c <= 'Z') return GLFW_KEY_A + (c - 'A');
        if (c >= '0' && c <= '9') return GLFW_KEY_0 + (c - '0');
    }
    return GLFW_KEY_SPACE;
}

void BlueprintRuntime::beginPlay(
    const std::vector<GameObject>& objects,
    const NodeCanvas& activeEditorCanvas,
    BlueprintExecContext& ctx
) {
    endPlay();

    const std::string activePath = activeEditorCanvas.GetDefaultFilePath();
    const std::string activeName = activeEditorCanvas.GetGraphName();

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        if (obj.blueprintPath.empty()) continue;

        Instance inst{};
        inst.actorIndex = static_cast<int>(i);
        inst.actorUuid  = obj.uuid;

        bool loaded = false;
        if (obj.blueprintPath == "<ACTIVE>" || obj.blueprintPath == activeName || obj.blueprintPath == activePath) {
            // Use the live in-memory canvas directly (so edits take effect immediately without saving first!)
            inst.graph = activeEditorCanvas;
            loaded = true;
        } else if (fs::exists(obj.blueprintPath)) {
            loaded = inst.graph.LoadFromFile(obj.blueprintPath);
        } else if (fs::exists("Blueprints/" + obj.blueprintPath)) {
            loaded = inst.graph.LoadFromFile("Blueprints/" + obj.blueprintPath);
        }

        if (!loaded) {
            LOG_WARN("BlueprintRuntime: Failed to load '" + obj.blueprintPath + "' for actor '" + obj.name + "'");
            continue;
        }

        // Seed runtime variables from Blueprint defaults
        for (const auto& v : inst.graph.GetVariables()) {
            BPValue val{};
            val.f = v.floatVal;
            val.v = glm::vec3(v.vec3Val[0], v.vec3Val[1], v.vec3Val[2]);
            val.b = v.boolVal;
            val.s = v.strVal;
            inst.variables[v.name] = val;
        }

        _instances.push_back(std::move(inst));
    }

    // Fire Event BeginPlay on all bound instances
    for (auto& inst : _instances) {
        for (const auto& node : inst.graph.GetNodes()) {
            if (node.typeId == "event.begin_play" && !node.outputs.empty()) {
                int budget = 256;
                executeFromExecPin(inst, node.outputs[0].id, ctx, budget);
            }
        }
    }

    if (!_instances.empty()) {
        LOG_INFO("BlueprintRuntime: Started " + std::to_string(_instances.size()) + " actor Blueprint instance(s).");
    }
}

void BlueprintRuntime::tick(
    BlueprintExecContext& ctx,
    const std::vector<Cogent::Physics::CollisionEvent>& collisions
) {
    if (_instances.empty()) return;

    for (auto& inst : _instances) {
        if (!ctx.gameObjects || inst.actorIndex < 0 || static_cast<size_t>(inst.actorIndex) >= ctx.gameObjects->size()) {
            continue;
        }

        // 1. Advance active Delay nodes
        for (size_t di = 0; di < inst.delays.size(); ) {
            inst.delays[di].remainingSec -= ctx.deltaTime;
            if (inst.delays[di].remainingSec <= 0.0f) {
                uint32_t resumePin = inst.delays[di].outExecPinId;
                inst.delays.erase(inst.delays.begin() + static_cast<ptrdiff_t>(di));
                int budget = 256;
                executeFromExecPin(inst, resumePin, ctx, budget);
            } else {
                ++di;
            }
        }

        // 2. Fire Event Tick & On Key Pressed
        for (const auto& node : inst.graph.GetNodes()) {
            if (node.typeId == "event.tick") {
                if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].f = ctx.deltaTime;
                if (node.outputs.size() >= 3) inst.pinOutputs[node.outputs[2].id].f = ctx.elapsedTime;
                if (!node.outputs.empty()) {
                    int budget = 256;
                    executeFromExecPin(inst, node.outputs[0].id, ctx, budget);
                }
            } else if (node.typeId == "event.key_pressed" && ctx.window) {
                std::string keyStr = (!node.inputs.empty()) ? node.inputs[0].defaultString : "SPACE";
                int glfwKey = keyNameToGlfwKey(keyStr);
                bool downNow = (glfwGetKey(ctx.window, glfwKey) == GLFW_PRESS);
                bool downPrev = inst.prevKeyDown[node.id];
                inst.prevKeyDown[node.id] = downNow;
                if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].b = downNow;
                if (downNow && !downPrev && !node.outputs.empty()) {
                    int budget = 256;
                    executeFromExecPin(inst, node.outputs[0].id, ctx, budget);
                }
            }
        }

        // 3. Fire Jolt On Collision / On Trigger Enter for this actor
        for (const auto& col : collisions) {
            int otherIdx = -1;
            if (col.objIndexA == inst.actorIndex) otherIdx = col.objIndexB;
            else if (col.objIndexB == inst.actorIndex) otherIdx = col.objIndexA;
            if (otherIdx < 0) continue;

            for (const auto& node : inst.graph.GetNodes()) {
                if (!col.isSensor && node.typeId == "event.collision") {
                    if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].obj = otherIdx;
                    if (node.outputs.size() >= 3) inst.pinOutputs[node.outputs[2].id].v   = col.contactPoint;
                    if (node.outputs.size() >= 4) inst.pinOutputs[node.outputs[3].id].f   = col.impactSpeed;
                    if (!node.outputs.empty()) {
                        int budget = 256;
                        executeFromExecPin(inst, node.outputs[0].id, ctx, budget);
                    }
                } else if (col.isSensor && node.typeId == "event.trigger_enter") {
                    if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].obj = otherIdx;
                    if (!node.outputs.empty()) {
                        int budget = 256;
                        executeFromExecPin(inst, node.outputs[0].id, ctx, budget);
                    }
                }
            }
        }
    }
}

void BlueprintRuntime::endPlay() {
    _instances.clear();
    _totalExecutedNodes = 0;
}

void BlueprintRuntime::executeFromExecPin(Instance& inst, uint32_t outExecPinId, BlueprintExecContext& ctx, int& stepBudget) {
    if (stepBudget <= 0) return;
    for (const auto& w : inst.graph.GetWires()) {
        if (w.outputPinId == outExecPinId) {
            uint32_t targetNodeId = 0;
            if (inst.graph.FindPin(w.inputPinId, &targetNodeId)) {
                if (const EditorNode* nextNode = inst.graph.FindNode(targetNodeId)) {
                    // Special case: Do Once Reset input pin (index 1)
                    if (nextNode->typeId == "flow.do_once" && nextNode->inputs.size() >= 2 && w.inputPinId == nextNode->inputs[1].id) {
                        inst.doOnceFired.erase(nextNode->id);
                        return;
                    }
                    executeNode(inst, *nextNode, ctx, stepBudget);
                }
            }
            return;
        }
    }
}

BPValue BlueprintRuntime::evaluateInputPin(Instance& inst, const NodePin& pin, BlueprintExecContext& ctx, int depth) {
    if (depth > 32) return {};
    // Check if an incoming wire drives this input pin
    for (const auto& w : inst.graph.GetWires()) {
        if (w.inputPinId == pin.id) {
            return evaluateOutputPin(inst, w.outputPinId, ctx, depth + 1);
        }
    }
    // Otherwise return inline default value
    BPValue val{};
    val.f = pin.defaultFloat;
    val.v = glm::vec3(pin.defaultVec3[0], pin.defaultVec3[1], pin.defaultVec3[2]);
    val.b = pin.defaultBool;
    val.s = pin.defaultString;
    return val;
}

BPValue BlueprintRuntime::evaluateOutputPin(Instance& inst, uint32_t outPinId, BlueprintExecContext& ctx, int depth) {
    if (depth > 32) return {};

    // Cached runtime output from an event or impure action node
    auto cachedIt = inst.pinOutputs.find(outPinId);
    if (cachedIt != inst.pinOutputs.end()) {
        return cachedIt->second;
    }

    uint32_t ownerId = 0;
    const NodePin* pin = inst.graph.FindPin(outPinId, &ownerId);
    const EditorNode* node = pin ? inst.graph.FindNode(ownerId) : nullptr;
    if (!pin || !node) return {};

    const std::string& t = node->typeId;
    BPValue res{};

    auto inVal = [&](size_t idx) -> BPValue {
        if (idx < node->inputs.size()) return evaluateInputPin(inst, node->inputs[idx], ctx, depth + 1);
        return {};
    };

    if (t == "math.add")         { res.f = inVal(0).f + inVal(1).f; }
    else if (t == "math.sub")    { res.f = inVal(0).f - inVal(1).f; }
    else if (t == "math.mul")    { res.f = inVal(0).f * inVal(1).f; }
    else if (t == "math.div")    { float d = inVal(1).f; res.f = (std::abs(d) > 1e-6f) ? (inVal(0).f / d) : 0.0f; }
    else if (t == "math.lerp")   { float a = inVal(0).f, b = inVal(1).f, al = inVal(2).f; res.f = a + (b - a) * al; }
    else if (t == "math.clamp")  { res.f = std::clamp(inVal(0).f, inVal(1).f, inVal(2).f); }
    else if (t == "math.sin")    { res.f = std::sin(inVal(0).f); }
    else if (t == "math.cos")    { res.f = std::cos(inVal(0).f); }
    else if (t == "math.make_vec3") { res.v = glm::vec3(inVal(0).f, inVal(1).f, inVal(2).f); }
    else if (t == "math.break_vec3") {
        glm::vec3 vv = inVal(0).v;
        if (pin->name == "X") res.f = vv.x;
        else if (pin->name == "Y") res.f = vv.y;
        else res.f = vv.z;
    }
    else if (t == "math.vec3_add")  { res.v = inVal(0).v + inVal(1).v; }
    else if (t == "math.vec3_dist") { res.f = glm::length(inVal(0).v - inVal(1).v); }
    else if (t == "math.compare") {
        float a = inVal(0).f, b = inVal(1).f;
        res.b = (pin->name == "Equal") ? (std::abs(a - b) < 1e-4f) : (a > b);
    }
    else if (t == "transform.get_pos") {
        if (ctx.gameObjects && inst.actorIndex >= 0 && static_cast<size_t>(inst.actorIndex) < ctx.gameObjects->size()) {
            res.v = glm::vec3((*ctx.gameObjects)[inst.actorIndex].model[3]);
        }
    }
    else if (t == "var.get") {
        std::string vname = inVal(0).s;
        auto vit = inst.variables.find(vname);
        if (vit != inst.variables.end()) res = vit->second;
    }
    else if (t == "var.literal_float") {
        res.f = inVal(0).f;
    }

    return res;
}

void BlueprintRuntime::executeNode(Instance& inst, const EditorNode& node, BlueprintExecContext& ctx, int& stepBudget) {
    if (stepBudget <= 0) return;
    --stepBudget;
    ++_totalExecutedNodes;

    auto inVal = [&](size_t idx) -> BPValue {
        if (idx < node.inputs.size()) return evaluateInputPin(inst, node.inputs[idx], ctx, 0);
        return {};
    };

    GameObject* selfObj = (ctx.gameObjects && inst.actorIndex >= 0 && static_cast<size_t>(inst.actorIndex) < ctx.gameObjects->size())
        ? &(*ctx.gameObjects)[inst.actorIndex] : nullptr;

    const std::string& t = node.typeId;

    // --- FLOW CONTROL ---
    if (t == "flow.branch") {
        bool cond = inVal(1).b;
        size_t outIdx = cond ? 0 : 1;
        if (outIdx < node.outputs.size()) executeFromExecPin(inst, node.outputs[outIdx].id, ctx, stepBudget);
        return;
    }
    if (t == "flow.sequence") {
        for (const auto& op : node.outputs) {
            if (op.dataType == DataType::EXEC) executeFromExecPin(inst, op.id, ctx, stepBudget);
        }
        return;
    }
    if (t == "flow.for_loop") {
        int first = static_cast<int>(inVal(1).f);
        int last  = std::min(first + 64, static_cast<int>(inVal(2).f));
        for (int idx = first; idx <= last && stepBudget > 0; ++idx) {
            if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].f = static_cast<float>(idx);
            if (!node.outputs.empty()) executeFromExecPin(inst, node.outputs[0].id, ctx, stepBudget);
        }
        if (node.outputs.size() >= 3) executeFromExecPin(inst, node.outputs[2].id, ctx, stepBudget);
        return;
    }
    if (t == "flow.delay") {
        float dur = std::max(0.01f, inVal(1).f);
        if (!node.outputs.empty()) {
            inst.delays.push_back({ node.outputs[0].id, dur });
        }
        return;
    }
    if (t == "flow.do_once") {
        if (inst.doOnceFired.count(node.id) == 0) {
            inst.doOnceFired.insert(node.id);
            if (!node.outputs.empty()) executeFromExecPin(inst, node.outputs[0].id, ctx, stepBudget);
        }
        return;
    }

    // --- TRANSFORM & SCENE ---
    if (t == "transform.set_pos" && selfObj) {
        glm::vec3 p = inVal(1).v;
        selfObj->model[3] = glm::vec4(p, 1.0f);
        selfObj->localModel = selfObj->model;
    } else if (t == "transform.add_offset" && selfObj) {
        glm::vec3 d = inVal(1).v;
        selfObj->model[3].x += d.x;
        selfObj->model[3].y += d.y;
        selfObj->model[3].z += d.z;
        selfObj->localModel = selfObj->model;
    } else if (t == "transform.rotate" && selfObj) {
        glm::vec3 deg = inVal(1).v;
        float sc = (node.inputs.size() >= 3) ? inVal(2).f : 1.0f;
        glm::vec3 rad = glm::radians(deg * sc);
        if (std::abs(rad.z) > 1e-6f) selfObj->model = glm::rotate(selfObj->model, rad.z, glm::vec3(0, 0, 1));
        if (std::abs(rad.y) > 1e-6f) selfObj->model = glm::rotate(selfObj->model, rad.y, glm::vec3(0, 1, 0));
        if (std::abs(rad.x) > 1e-6f) selfObj->model = glm::rotate(selfObj->model, rad.x, glm::vec3(1, 0, 0));
        selfObj->localModel = selfObj->model;
    } else if (t == "transform.set_scale" && selfObj) {
        glm::vec3 sc = glm::max(inVal(1).v, glm::vec3(0.01f));
        glm::vec3 pos = glm::vec3(selfObj->model[3]);
        selfObj->model = glm::scale(glm::translate(glm::mat4(1.0f), pos), sc);
        selfObj->localModel = selfObj->model;
    } else if (t == "transform.look_at" && selfObj) {
        glm::vec3 target = inVal(1).v;
        glm::vec3 pos = glm::vec3(selfObj->model[3]);
        glm::vec3 dir = target - pos;
        if (glm::length(dir) > 1e-4f) {
            float yaw = std::atan2(dir.y, dir.x);
            glm::vec3 sc(glm::length(glm::vec3(selfObj->model[0])), glm::length(glm::vec3(selfObj->model[1])), glm::length(glm::vec3(selfObj->model[2])));
            selfObj->model = glm::scale(glm::rotate(glm::translate(glm::mat4(1.0f), pos), yaw, glm::vec3(0, 0, 1)), sc);
            selfObj->localModel = selfObj->model;
        }
    } else if (t == "scene.set_color" && selfObj) {
        glm::vec3 c = inVal(1).v;
        selfObj->color = glm::vec4(std::clamp(c.x, 0.0f, 1.0f), std::clamp(c.y, 0.0f, 1.0f), std::clamp(c.z, 0.0f, 1.0f), 1.0f);
    } else if (t == "scene.spawn_actor" && ctx.onSpawnPrimitive) {
        std::string mName = ToUpper(inVal(1).s);
        int mid = MESH_CUBE;
        if (mName == "SPHERE") mid = MESH_SPHERE;
        else if (mName == "CAPSULE") mid = MESH_CAPSULE;
        else if (mName == "CYLINDER") mid = MESH_CYLINDER;
        else if (mName == "CONE") mid = MESH_CONE;
        else if (mName == "TORUS") mid = MESH_TORUS;
        ctx.onSpawnPrimitive(mid, inVal(2).v);
    }

    // --- JOLT PHYSICS ---
    else if (t == "physics.add_impulse" && ctx.physicsWorld) {
        ctx.physicsWorld->addImpulse(inst.actorIndex, inVal(1).v);
    } else if (t == "physics.add_force" && ctx.physicsWorld) {
        ctx.physicsWorld->addForce(inst.actorIndex, inVal(1).v);
    } else if (t == "physics.set_velocity" && ctx.physicsWorld) {
        ctx.physicsWorld->setLinearVelocity(inst.actorIndex, inVal(1).v);
    } else if (t == "physics.raycast" && ctx.physicsWorld) {
        Cogent::Physics::RaycastHit hit{};
        bool didHit = ctx.physicsWorld->raycast(inVal(1).v, inVal(2).v, inVal(3).f, hit);
        if (node.outputs.size() >= 3) inst.pinOutputs[node.outputs[2].id].v = hit.point;
        if (node.outputs.size() >= 4) inst.pinOutputs[node.outputs[3].id].f = hit.distance;
        size_t branchOut = didHit ? 0 : 1;
        if (branchOut < node.outputs.size()) executeFromExecPin(inst, node.outputs[branchOut].id, ctx, stepBudget);
        return;
    } else if (t == "physics.radial_impulse" && ctx.physicsWorld) {
        int n = ctx.physicsWorld->applyRadialImpulse(inVal(1).v, std::max(0.1f, inVal(2).f), inVal(3).f, (node.inputs.size() >= 5 ? inVal(4).f : 0.2f), true);
        if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].f = static_cast<float>(n);
    } else if (t == "physics.sphere_cast" && ctx.physicsWorld) {
        Cogent::Physics::RaycastHit hit{};
        bool didHit = ctx.physicsWorld->sphereCast(inVal(1).v, inVal(2).v, std::max(0.05f, inVal(3).f), std::max(0.1f, inVal(4).f), hit);
        if (node.outputs.size() >= 3) inst.pinOutputs[node.outputs[2].id].v = hit.point;
        if (node.outputs.size() >= 4) inst.pinOutputs[node.outputs[3].id].f = hit.distance;
        size_t branchOut = didHit ? 0 : 1;
        if (branchOut < node.outputs.size()) executeFromExecPin(inst, node.outputs[branchOut].id, ctx, stepBudget);
        return;
    } else if (t == "physics.overlap_sphere" && ctx.physicsWorld) {
        auto hits = ctx.physicsWorld->overlapSphere(inVal(1).v, std::max(0.05f, inVal(2).f));
        if (node.outputs.size() >= 2) inst.pinOutputs[node.outputs[1].id].f = static_cast<float>(hits.size());
    }

    // --- VARIABLES ---
    else if (t == "var.set") {
        std::string vname = inVal(1).s;
        inst.variables[vname].f = inVal(2).f;
    }

    // --- AUDIO / VFX / DEBUG ---
    else if (t == "debug.print") {
        std::string msg = inVal(1).s;
        float val = (node.inputs.size() >= 3) ? inVal(2).f : 0.0f;
        LOG_INFO("[BP:" + (selfObj ? selfObj->name : "Actor") + "] " + msg
            + (std::abs(val) > 1e-6f ? (" (" + std::to_string(val) + ")") : ""));
    } else if (t == "debug.toast" && ctx.onToast) {
        ctx.onToast(inVal(1).s, inVal(2).s, 0);
    } else if (t == "audio.play") {
        LOG_INFO("[BP Audio] PlaySound('" + inVal(1).s + "', vol=" + std::to_string(inVal(2).f) + ")");
    } else if (t == "audio.play_event") {
        LOG_INFO("[BP Audio] PlayEvent('" + inVal(1).s + "', volScale=" + std::to_string(inVal(3).f) + ")");
    } else if (t == "anim.set_param") {
        LOG_INFO("[BP Anim/BT] SetParam('" + inVal(1).s + "', val=" + std::to_string(inVal(2).f) + ")");
    } else if (t == "anim.fire_trigger") {
        LOG_INFO("[BP Anim/BT] FireTrigger('" + inVal(1).s + "')");
    } else if (t == "vfx.spawn") {
        LOG_INFO("[BP VFX] SpawnVFX('" + inVal(1).s + "')");
    }

    // Continue along default output Exec pin (index 0)
    if (!node.outputs.empty() && node.outputs[0].dataType == DataType::EXEC) {
        executeFromExecPin(inst, node.outputs[0].id, ctx, stepBudget);
    }
}

} // namespace Cogent::Scripting
