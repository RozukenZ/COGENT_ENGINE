#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <unordered_map>
#include <memory>
#include <vector>
#include <shared_mutex>
#include <functional>
#include <any>
#include <cstdio>
#include <cstdint>

namespace Cogent::AI {

    enum class BBValueKind : int {
        Float  = 0,
        Bool   = 1,
        Int    = 2,
        String = 3
    };

    struct BlackboardEntryView {
        std::string key;
        BBValueKind kind       = BBValueKind::String;
        float       floatVal   = 0.0f;
        bool        boolVal    = false;
        int         intVal     = 0;
        std::string strVal;
    };

    // Thread-safe Blackboard for async CogentML worker jobs & Behavior Trees (docs/06_AI_SYSTEM.md)
    class Blackboard {
    public:
        template <typename T>
        void Set(const std::string& key, T value) {
            std::unique_lock lock(mutex);
            data[key] = value;
        }

        template <typename T>
        T Get(const std::string& key, T defaultValue = T()) const {
            std::shared_lock lock(mutex);
            auto it = data.find(key);
            if (it != data.end()) {
                try {
                    return std::any_cast<T>(it->second);
                } catch (const std::bad_any_cast&) {
                    return defaultValue;
                }
            }
            return defaultValue;
        }

        // Snapshot all typed entries for the live Blackboard Inspector UI!
        std::vector<BlackboardEntryView> GetSnapshot() const {
            std::shared_lock lock(mutex);
            std::vector<BlackboardEntryView> out;
            out.reserve(data.size());
            for (const auto& kv : data) {
                BlackboardEntryView v{};
                v.key = kv.first;
                if (kv.second.type() == typeid(float)) {
                    v.kind = BBValueKind::Float;
                    v.floatVal = std::any_cast<float>(kv.second);
                    char b[32]; snprintf(b, sizeof(b), "%.3f", v.floatVal);
                    v.strVal = b;
                } else if (kv.second.type() == typeid(bool)) {
                    v.kind = BBValueKind::Bool;
                    v.boolVal = std::any_cast<bool>(kv.second);
                    v.strVal = v.boolVal ? "true" : "false";
                } else if (kv.second.type() == typeid(int)) {
                    v.kind = BBValueKind::Int;
                    v.intVal = std::any_cast<int>(kv.second);
                    v.strVal = std::to_string(v.intVal);
                } else if (kv.second.type() == typeid(std::string)) {
                    v.kind = BBValueKind::String;
                    v.strVal = std::any_cast<std::string>(kv.second);
                } else {
                    v.kind = BBValueKind::String;
                    v.strVal = "<any>";
                }
                out.push_back(std::move(v));
            }
            return out;
        }

    private:
        std::unordered_map<std::string, std::any> data;
        mutable std::shared_mutex mutex;
    };

    enum class NodeStatus {
        SUCCESS,
        FAILURE,
        RUNNING
    };

    /* [OLD CODE - Minimal Phase 3 BTNode before Phase J Visual Debugger & Full Node Library]
    class BTNode {
    public:
        virtual ~BTNode() = default;
        virtual NodeStatus Tick(Blackboard& blackboard) = 0;
    };
    */

    class BTNode {
    public:
        explicit BTNode(std::string nodeName = "Node", std::string typeLabel = "Node")
            : name(std::move(nodeName)), nodeType(std::move(typeLabel)) {}
        virtual ~BTNode() = default;

        NodeStatus Execute(Blackboard& blackboard, float dt = 0.016f) {
            lastDeltaTime = dt;
            NodeStatus st = Tick(blackboard);
            lastStatus = st;
            tickCount++;
            return st;
        }

        virtual NodeStatus Tick(Blackboard& blackboard) = 0;
        virtual const std::vector<std::shared_ptr<BTNode>>& GetChildren() const {
            static const std::vector<std::shared_ptr<BTNode>> kEmpty;
            return kEmpty;
        }

        std::string name;
        std::string nodeType;
        NodeStatus  lastStatus    = NodeStatus::FAILURE;
        uint64_t    tickCount     = 0;
        float       lastDeltaTime = 0.016f;
    };

    class Sequence : public BTNode {
    public:
        explicit Sequence(std::string n = "Sequence") : BTNode(std::move(n), "Sequence") {}
        void AddChild(std::shared_ptr<BTNode> child) { children.push_back(std::move(child)); }
        const std::vector<std::shared_ptr<BTNode>>& GetChildren() const override { return children; }

        NodeStatus Tick(Blackboard& blackboard) override {
            for (auto& child : children) {
                NodeStatus status = child->Execute(blackboard, lastDeltaTime);
                if (status != NodeStatus::SUCCESS) {
                    return status;
                }
            }
            return NodeStatus::SUCCESS;
        }
    private:
        std::vector<std::shared_ptr<BTNode>> children;
    };

    class Selector : public BTNode {
    public:
        explicit Selector(std::string n = "Selector") : BTNode(std::move(n), "Selector") {}
        void AddChild(std::shared_ptr<BTNode> child) { children.push_back(std::move(child)); }
        const std::vector<std::shared_ptr<BTNode>>& GetChildren() const override { return children; }

        NodeStatus Tick(Blackboard& blackboard) override {
            for (auto& child : children) {
                NodeStatus status = child->Execute(blackboard, lastDeltaTime);
                if (status != NodeStatus::FAILURE) {
                    return status;
                }
            }
            return NodeStatus::FAILURE;
        }
    private:
        std::vector<std::shared_ptr<BTNode>> children;
    };

    // [PHASE J] Parallel Composite: ticks all children, succeeds once >= successThreshold succeed
    class Parallel : public BTNode {
    public:
        explicit Parallel(std::string n = "Parallel", int threshold = 1)
            : BTNode(std::move(n), "Parallel"), successThreshold(threshold) {}
        void AddChild(std::shared_ptr<BTNode> child) { children.push_back(std::move(child)); }
        const std::vector<std::shared_ptr<BTNode>>& GetChildren() const override { return children; }

        NodeStatus Tick(Blackboard& blackboard) override {
            int succ = 0, run = 0;
            for (auto& child : children) {
                NodeStatus st = child->Execute(blackboard, lastDeltaTime);
                if (st == NodeStatus::SUCCESS) succ++;
                else if (st == NodeStatus::RUNNING) run++;
            }
            if (succ >= successThreshold) return NodeStatus::SUCCESS;
            if (run > 0) return NodeStatus::RUNNING;
            return NodeStatus::FAILURE;
        }
    private:
        std::vector<std::shared_ptr<BTNode>> children;
        int successThreshold = 1;
    };

    // [PHASE J] Inverter Decorator: flips SUCCESS <-> FAILURE, preserves RUNNING
    class Inverter : public BTNode {
    public:
        Inverter(std::string n, std::shared_ptr<BTNode> child)
            : BTNode(std::move(n), "Inverter") {
            if (child) children.push_back(std::move(child));
        }
        const std::vector<std::shared_ptr<BTNode>>& GetChildren() const override { return children; }

        NodeStatus Tick(Blackboard& blackboard) override {
            if (children.empty()) return NodeStatus::FAILURE;
            NodeStatus st = children[0]->Execute(blackboard, lastDeltaTime);
            if (st == NodeStatus::SUCCESS) return NodeStatus::FAILURE;
            if (st == NodeStatus::FAILURE) return NodeStatus::SUCCESS;
            return NodeStatus::RUNNING;
        }
    private:
        std::vector<std::shared_ptr<BTNode>> children;
    };

    // [PHASE J] Cooldown Decorator: gates child execution by cooldownSec
    class Cooldown : public BTNode {
    public:
        Cooldown(std::string n, float sec, std::shared_ptr<BTNode> child)
            : BTNode(std::move(n), "Cooldown"), cooldownSec(sec) {
            if (child) children.push_back(std::move(child));
        }
        const std::vector<std::shared_ptr<BTNode>>& GetChildren() const override { return children; }

        NodeStatus Tick(Blackboard& blackboard) override {
            if (children.empty()) return NodeStatus::FAILURE;
            if (timer > 0.0f) {
                timer -= lastDeltaTime;
                return NodeStatus::FAILURE;
            }
            NodeStatus st = children[0]->Execute(blackboard, lastDeltaTime);
            if (st == NodeStatus::SUCCESS) timer = cooldownSec;
            return st;
        }
    private:
        std::vector<std::shared_ptr<BTNode>> children;
        float cooldownSec = 0.5f;
        float timer       = 0.0f;
    };

    // [PHASE J] Condition Leaf Node
    class ConditionNode : public BTNode {
    public:
        using PredFn = std::function<bool(const Blackboard&)>;
        ConditionNode(std::string n, PredFn fn)
            : BTNode(std::move(n), "Condition"), pred(std::move(fn)) {}

        NodeStatus Tick(Blackboard& blackboard) override {
            return (pred && pred(blackboard)) ? NodeStatus::SUCCESS : NodeStatus::FAILURE;
        }
    private:
        PredFn pred;
    };

    // [PHASE J] Action Leaf Node
    class ActionNode : public BTNode {
    public:
        using ActionFn = std::function<NodeStatus(Blackboard&)>;
        ActionNode(std::string n, ActionFn fn, std::string typeLbl = "Action")
            : BTNode(std::move(n), std::move(typeLbl)), action(std::move(fn)) {}

        NodeStatus Tick(Blackboard& blackboard) override {
            return action ? action(blackboard) : NodeStatus::FAILURE;
        }
    private:
        ActionFn action;
    };

} // namespace Cogent::AI
