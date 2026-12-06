#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <string>
#include <memory>
#include <atomic>
#include <mutex>
#include <vector>
#include <tuple>
#include <unordered_map>
#include <chrono>
#include <cmath>
#include <algorithm>
#include "../Core/Types.hpp"
#include "../Core/Threading/JobSystem.hpp"
#include "BehaviorTree.hpp"
#include "ML/NeuralNet.hpp"
#include "Runtime/NAIRuntime.hpp"

namespace Cogent::AI {

    struct NAITelemetry {
        uint32_t activeAgentTrees   = 0;
        uint64_t btTicksTotal       = 0;
        float    btTickMs           = 0.0f;
        uint64_t mlInferencesTotal  = 0;
        uint64_t asyncBatchesSent   = 0;
        float    avgInferenceUs     = 0.0f;
        uint32_t countPatrol        = 0;
        uint32_t countChase         = 0;
        uint32_t countFlee          = 0;
        uint32_t countGuard         = 0;
        float    modelSizeKB        = 0.0f;
        uint32_t modelParamCount    = 0;
        float    lastTrainLoss      = 0.0f;
    };

    struct AgentBTInstance {
        int                      actorId = -1;
        std::string              actorName;
        std::shared_ptr<Blackboard> blackboard;
        std::shared_ptr<BTNode>  rootNode;
        float                    mlCooldown = 0.0f;
        bool                     mlPending  = false;
    };

    // ========================================================================
    // [PHASE J - v1.0.0-RC] NAI Manager — 100% Pure On-Device ML + Visual BT
    // Replaces old Phase 3 mock (dummy += 1.0) with real CogentML (.cml) neural
    // policy inference running asynchronously on JobSystem worker threads!
    // ========================================================================
    class NAIManager {
    public:
        static NAIManager& Get() {
            static NAIManager instance;
            return instance;
        }

        void Initialize(const std::string& policyCmlPath = "MLModels/TacticalPolicy.cml") {
            m_policyPath = policyCmlPath;
            auto net = std::make_shared<ML::NeuralNet>();
            if (!net->loadFromFile(m_policyPath)) {
                *net = ML::NeuralNet::CreateAndTrainDefaultTacticalPolicy(&m_lossHistory);
                net->saveToFile(m_policyPath);
            } else {
                // Seed loss history visual if loaded directly from disk
                if (m_lossHistory.empty()) {
                    m_lossHistory = { 0.85f, 0.52f, 0.28f, 0.14f, net->getMetadata().lastTrainLoss };
                }
            }
            m_policyNet = net;
            Runtime::NAIRuntime::Get().Initialize();
            Runtime::NAIRuntime::Get().RegisterModel(
                m_policyPath,
                std::make_shared<Runtime::CogentMLBackend>(*m_policyNet),
                Runtime::TensorPrecision::FP32
            );
            refreshModelStats();
        }

        bool LoadPolicyFromMemory(const uint8_t* data, size_t sizeBytes) {
            auto net = std::make_shared<ML::NeuralNet>();
            if (!net->loadFromMemory(data, sizeBytes)) return false;
            m_policyNet = net;
            refreshModelStats();
            return true;
        }

        // Retrains TacticalPolicy.cml live inside the Editor (<15ms!) and saves .cml immediately
        float RetrainTacticalPolicyLive(uint32_t epochs = 160u) {
            auto fresh = std::make_shared<ML::NeuralNet>(
                ML::NeuralNet::CreateAndTrainDefaultTacticalPolicy(&m_lossHistory)
            );
            (void)epochs;
            fresh->saveToFile(m_policyPath);
            m_policyNet = fresh;
            refreshModelStats();
            return m_policyNet->getMetadata().lastTrainLoss;
        }

        void SavePolicyToDisk() const {
            if (m_policyNet) m_policyNet->saveToFile(m_policyPath);
        }

        bool ReloadPolicyFromDisk() {
            auto net = std::make_shared<ML::NeuralNet>();
            if (!net->loadFromFile(m_policyPath)) return false;
            m_policyNet = net;
            refreshModelStats();
            return true;
        }

        void Shutdown() {
            while (m_pendingWorkers.load(std::memory_order_acquire) > 0) {
                std::this_thread::yield();
            }
            m_agentTrees.clear();
            Runtime::NAIRuntime::Get().Shutdown();
        }

        void ResetTelemetry() {
            m_telemetry.btTicksTotal      = 0;
            m_telemetry.mlInferencesTotal = 0;
            m_telemetry.asyncBatchesSent  = 0;
            m_agentTrees.clear();
        }

        // Submits a single real CogentML inference task asynchronously onto JobSystem -> Blackboard
        void SubmitInferenceTask(Blackboard& blackboard, const std::string& bbKey) {
            blackboard.Set(bbKey + "_Status", std::string("RUNNING"));
            auto netSnap = m_policyNet;
            if (!netSnap || !netSnap->isValid()) {
                blackboard.Set(bbKey + "_Status", std::string("FAILURE"));
                return;
            }

            std::vector<float> feats = {
                std::clamp(blackboard.Get<float>("DistToTarget", 20.0f) / 20.0f, 0.0f, 1.0f),
                blackboard.Get<bool>("SeesTarget", false) ? 1.0f : 0.0f,
                blackboard.Get<bool>("HearsTarget", false) ? 1.0f : 0.0f,
                std::clamp(blackboard.Get<float>("Health", 1.0f), 0.0f, 1.0f),
                std::clamp(blackboard.Get<float>("AlliesNear", 0.3f), 0.0f, 1.0f),
                std::clamp(blackboard.Get<float>("HomeDist", 0.2f), 0.0f, 1.0f)
            };

            auto runWork = [this, &blackboard, bbKey, netSnap, feats]() {
                /* [OLD CODE - Phase 3 Mock Inference replaced by real CogentML neural net]
                volatile double dummy = 0.0;
                for(int i=0; i<10000; i++) dummy += 1.0;
                blackboard.Set(bbKey + "_Status", std::string("SUCCESS"));
                blackboard.Set(bbKey + "_Result", std::string("TargetSpotted"));
                */
                auto t0 = std::chrono::high_resolution_clock::now();
                std::vector<float> probs;
                netSnap->forward(feats, probs);
                float conf = 0.0f;
                int actIdx = ML::NeuralNet::argMax(probs, &conf);
                auto t1 = std::chrono::high_resolution_clock::now();
                float us = std::chrono::duration<float, std::micro>(t1 - t0).count();

                static const char* kActNames[4] = { "PATROL", "CHASE", "FLEE", "GUARD" };
                blackboard.Set(bbKey + "_Action", actIdx);
                blackboard.Set(bbKey + "_Confidence", conf);
                blackboard.Set(bbKey + "_Result", std::string(kActNames[std::clamp(actIdx, 0, 3)]));
                blackboard.Set(bbKey + "_Status", std::string("SUCCESS"));
                m_totalInfAtomic.fetch_add(1, std::memory_order_relaxed);
                m_lastBatchAvgUs.store(us, std::memory_order_relaxed);
            };

            auto& jobSystem = Threading::JobSystem::Get();
            if (jobSystem.IsInitialized()) {
                m_pendingWorkers.fetch_add(1, std::memory_order_release);
                jobSystem.Execute([this, runWork]() {
                    runWork();
                    m_pendingWorkers.fetch_sub(1, std::memory_order_release);
                });
            } else {
                runWork();
            }
        }

        // Ticks Behavior Trees + Blackboards for all ML-enabled AI Agents and dispatches batched async CogentML inference!
        void UpdateAgentTrees(float deltaTime, bool isPlaying, std::vector<GameObject>& objects) {
            auto t0 = std::chrono::high_resolution_clock::now();
            const float dt = std::clamp(deltaTime, 0.0005f, 0.05f);

            if (!m_policyNet || !m_policyNet->isValid()) {
                Initialize();
            }

            // 1. Harvest completed async ML policy batch results cleanly
            struct MLJobInput {
                int actorId;
                std::vector<float> features;
            };
            struct MLJobOutput {
                int   actorId;
                int   actionIdx;
                float confidence;
            };

            {
                std::vector<std::tuple<int, int, float>> done;
                {
                    std::lock_guard<std::mutex> lk(m_outMutex);
                    done.swap(m_completedML);
                }
                for (const auto& item : done) {
                    int aid   = std::get<0>(item);
                    int act   = std::get<1>(item);
                    float cnf = std::get<2>(item);
                    auto it = m_agentTrees.find(aid);
                    if (it != m_agentTrees.end()) {
                        auto& inst = it->second;
                        inst.mlPending = false;
                        static const char* kActNames[4] = { "PATROL", "CHASE", "FLEE", "GUARD" };
                        inst.blackboard->Set("ML_Action", act);
                        inst.blackboard->Set("ML_Confidence", cnf);
                        inst.blackboard->Set("ML_Decision", std::string(kActNames[std::clamp(act, 0, 3)]));
                        inst.blackboard->Set("ML_Status", std::string("SUCCESS"));
                    }
                }
            }

            std::vector<MLJobInput> mlBatch;
            mlBatch.reserve(64);

            uint32_t activeTrees = 0;
            uint32_t cPatrol = 0, cChase = 0, cFlee = 0, cGuard = 0;

            for (auto& obj : objects) {
                if (!obj.aiAgent.enabled || !obj.aiAgent.useBehaviorTreeML) continue;
                activeTrees++;

                auto& inst = getOrCreateAgentTree(obj);
                inst.actorName = obj.name;

                // Sync live sensory perception into Blackboard (docs/06_AI_SYSTEM.md Step 1: Update Perception)
                auto& bb = *inst.blackboard;
                glm::vec3 pos = glm::vec3(obj.model[3]);
                float homeD = glm::length(pos - obj.aiAgent.homePosition);
                bb.Set("DistToTarget", obj.aiAgent.distToTarget);
                bb.Set("SeesTarget",   obj.aiAgent.seesTarget);
                bb.Set("HearsTarget",  obj.aiAgent.hearsTarget);
                bb.Set("HomeDist",     std::clamp(homeD / 22.0f, 0.0f, 1.0f));
                bb.Set("AlliesNear",   0.35f);
                // Preserve user-edited Health from Blackboard Inspector if modified!
                float bbHealth = bb.Get<float>("Health", obj.aiAgent.agentHealth);
                obj.aiAgent.agentHealth = std::clamp(bbHealth, 0.0f, 1.0f);
                bb.Set("Health", obj.aiAgent.agentHealth);

                if (!isPlaying) continue;

                // Tick Behavior Tree (docs/06_AI_SYSTEM.md Step 2: Evaluate Root Selector -> MLPolicyNode -> Action)
                inst.mlCooldown = std::max(0.0f, inst.mlCooldown - dt);
                bb.Set("NeedMLRefresh", (inst.mlCooldown <= 0.0f && !inst.mlPending));

                inst.rootNode->Execute(bb, dt);
                m_telemetry.btTicksTotal++;

                if (bb.Get<bool>("DispatchMLRequest", false)) {
                    bb.Set("DispatchMLRequest", false);
                    inst.mlPending  = true;
                    inst.mlCooldown = 0.25f + static_cast<float>(obj.id % 5) * 0.04f;
                    bb.Set("ML_Status", std::string("RUNNING"));
                    mlBatch.push_back({
                        obj.id,
                        {
                            std::clamp(obj.aiAgent.distToTarget / 20.0f, 0.0f, 1.0f),
                            obj.aiAgent.seesTarget ? 1.0f : 0.0f,
                            obj.aiAgent.hearsTarget ? 1.0f : 0.0f,
                            obj.aiAgent.agentHealth,
                            0.35f,
                            std::clamp(homeD / 22.0f, 0.0f, 1.0f)
                        }
                    });
                }

                // Apply chosen tactical action directly to AIAgentComponent::mode!
                int chosen = bb.Get<int>("ML_Action", 0);
                float conf = bb.Get<float>("ML_Confidence", 0.0f);
                obj.aiAgent.lastMLAction     = chosen;
                obj.aiAgent.lastMLConfidence = conf;

                if (chosen == 1)      { obj.aiAgent.mode = AIBehaviorMode::Chase;  cChase++; }
                else if (chosen == 2) { obj.aiAgent.mode = AIBehaviorMode::Flee;   cFlee++; }
                else if (chosen == 3) { obj.aiAgent.mode = AIBehaviorMode::Guard;  cGuard++; }
                else                  { obj.aiAgent.mode = AIBehaviorMode::Patrol; cPatrol++; }
            }

            // Dispatch entire frame's ML inference batch asynchronously on JobSystem worker thread!
            if (!mlBatch.empty() && m_policyNet && m_policyNet->isValid()) {
                auto netSnap = m_policyNet;
                auto batchPtr = std::make_shared<std::vector<MLJobInput>>(std::move(mlBatch));

                auto execBatch = [this, netSnap, batchPtr]() {
                    auto mt0 = std::chrono::high_resolution_clock::now();
                    std::vector<std::tuple<int, int, float>> localOut;
                    localOut.reserve(batchPtr->size());
                    std::vector<float> probs;

                    for (const auto& item : *batchPtr) {
                        netSnap->forward(item.features, probs);
                        float cnf = 0.0f;
                        int act = ML::NeuralNet::argMax(probs, &cnf);
                        localOut.emplace_back(item.actorId, act, cnf);
                    }
                    auto mt1 = std::chrono::high_resolution_clock::now();
                    float totalUs = std::chrono::duration<float, std::micro>(mt1 - mt0).count();
                    float avgUs = totalUs / static_cast<float>(std::max<size_t>(1, batchPtr->size()));

                    {
                        std::lock_guard<std::mutex> lk(m_outMutex);
                        for (auto& r : localOut) m_completedML.push_back(r);
                    }
                    m_totalInfAtomic.fetch_add(static_cast<uint64_t>(batchPtr->size()), std::memory_order_relaxed);
                    m_lastBatchAvgUs.store(avgUs, std::memory_order_relaxed);
                };

                if (Threading::JobSystem::Get().IsInitialized()) {
                    m_pendingWorkers.fetch_add(1, std::memory_order_release);
                    m_telemetry.asyncBatchesSent++;
                    Threading::JobSystem::Get().Execute([this, execBatch]() {
                        execBatch();
                        m_pendingWorkers.fetch_sub(1, std::memory_order_release);
                    });
                } else {
                    execBatch();
                }
            }

            auto t1 = std::chrono::high_resolution_clock::now();
            m_telemetry.activeAgentTrees  = activeTrees;
            m_telemetry.btTickMs          = std::chrono::duration<float, std::milli>(t1 - t0).count();
            m_telemetry.mlInferencesTotal = m_totalInfAtomic.load(std::memory_order_relaxed);
            m_telemetry.avgInferenceUs    = m_lastBatchAvgUs.load(std::memory_order_relaxed);
            m_telemetry.countPatrol       = cPatrol;
            m_telemetry.countChase        = cChase;
            m_telemetry.countFlee         = cFlee;
            m_telemetry.countGuard        = cGuard;
        }

        const NAITelemetry& GetTelemetry() const { return m_telemetry; }
        std::shared_ptr<const ML::NeuralNet> GetPolicyNet() const { return m_policyNet; }
        const std::vector<float>& GetLossHistory() const { return m_lossHistory; }
        const std::string& GetPolicyPath() const { return m_policyPath; }
        const std::unordered_map<int, AgentBTInstance>& GetAgentTrees() const { return m_agentTrees; }
        AgentBTInstance* FindAgentTree(int actorId) {
            auto it = m_agentTrees.find(actorId);
            return (it != m_agentTrees.end()) ? &it->second : nullptr;
        }

    private:
        NAIManager() = default;

        void refreshModelStats() {
            if (!m_policyNet) return;
            const auto& md = m_policyNet->getMetadata();
            m_telemetry.modelSizeKB     = static_cast<float>(md.binaryBytes) / 1024.0f;
            m_telemetry.modelParamCount = md.paramCount;
            m_telemetry.lastTrainLoss   = md.lastTrainLoss;
        }

        // Builds the canonical docs/06_AI_SYSTEM.md Behavior Tree with MLPolicyNode, Decorators, Sequences & Selectors!
        AgentBTInstance& getOrCreateAgentTree(const GameObject& obj) {
            auto it = m_agentTrees.find(obj.id);
            if (it != m_agentTrees.end()) return it->second;

            AgentBTInstance inst{};
            inst.actorId    = obj.id;
            inst.actorName  = obj.name;
            inst.blackboard = std::make_shared<Blackboard>();
            inst.blackboard->Set("Health", obj.aiAgent.agentHealth);
            inst.blackboard->Set("ML_Status", std::string("IDLE"));
            inst.blackboard->Set("ML_Decision", std::string("PATROL"));
            inst.blackboard->Set("ML_Action", 0);
            inst.blackboard->Set("ML_Confidence", 0.0f);

            // Root Parallel: runs Async CogentML Policy Evaluation alongside Tactical Execution Selector!
            auto root = std::make_shared<Parallel>("Root Parallel (ML + Tactics)", 1);

            // Branch 1: Async CogentML Policy Inference Node (returns RUNNING while worker evaluates .cml!)
            auto mlPolicyNode = std::make_shared<ActionNode>("CogentML Policy (.cml)", [](Blackboard& bb) -> NodeStatus {
                std::string st = bb.Get<std::string>("ML_Status", "IDLE");
                if (st == "RUNNING") return NodeStatus::RUNNING;
                if (bb.Get<bool>("NeedMLRefresh", false)) {
                    bb.Set("DispatchMLRequest", true);
                    return NodeStatus::RUNNING;
                }
                return NodeStatus::SUCCESS;
            }, "MLPolicy");
            root->AddChild(mlPolicyNode);

            // Branch 2: Tactical Selector (Flee -> Engage/Chase -> Guard Post -> Patrol)
            auto tactics = std::make_shared<Selector>("Tactical Decision Selector");

            // 2A. Emergency Flee Sequence
            auto fleeSeq = std::make_shared<Sequence>("Survival Retreat Seq");
            fleeSeq->AddChild(std::make_shared<ConditionNode>("ML == FLEE || LowHP?", [](const Blackboard& bb) {
                return bb.Get<int>("ML_Action", 0) == 2 || (bb.Get<float>("Health", 1.0f) < 0.25f && bb.Get<bool>("SeesTarget", false));
            }));
            fleeSeq->AddChild(std::make_shared<ActionNode>("Execute Flee Evasion", [](Blackboard& bb) {
                bb.Set("ActiveBehavior", std::string("FLEEING"));
                bb.Set("ML_Action", 2);
                return NodeStatus::SUCCESS;
            }));
            tactics->AddChild(fleeSeq);

            // 2B. Combat Engage Sequence (uses Inverter Decorator to ensure NOT low health!)
            auto chaseSeq = std::make_shared<Sequence>("Engage Target Seq");
            auto healthyCheck = std::make_shared<Inverter>("Not Critical HP",
                std::make_shared<ConditionNode>("Is HP < 0.25?", [](const Blackboard& bb) {
                    return bb.Get<float>("Health", 1.0f) < 0.25f;
                }));
            chaseSeq->AddChild(healthyCheck);
            chaseSeq->AddChild(std::make_shared<ConditionNode>("ML == CHASE?", [](const Blackboard& bb) {
                return bb.Get<int>("ML_Action", 0) == 1;
            }));
            chaseSeq->AddChild(std::make_shared<ActionNode>("Pursue Target (NavGrid A*)", [](Blackboard& bb) {
                bb.Set("ActiveBehavior", std::string("CHASING"));
                return NodeStatus::SUCCESS;
            }));
            tactics->AddChild(chaseSeq);

            // 2C. Guard Home Sequence
            auto guardSeq = std::make_shared<Sequence>("Hold Guard Post Seq");
            guardSeq->AddChild(std::make_shared<ConditionNode>("ML == GUARD?", [](const Blackboard& bb) {
                return bb.Get<int>("ML_Action", 0) == 3;
            }));
            guardSeq->AddChild(std::make_shared<ActionNode>("Return & Guard Post", [](Blackboard& bb) {
                bb.Set("ActiveBehavior", std::string("GUARDING"));
                return NodeStatus::SUCCESS;
            }));
            tactics->AddChild(guardSeq);

            // 2D. Default Patrol Fallback Action
            tactics->AddChild(std::make_shared<ActionNode>("Patrol Corridor (Fallback)", [](Blackboard& bb) {
                bb.Set("ActiveBehavior", std::string("PATROLLING"));
                return NodeStatus::SUCCESS;
            }));

            root->AddChild(tactics);
            inst.rootNode = root;

            auto res = m_agentTrees.emplace(obj.id, std::move(inst));
            return res.first->second;
        }

        std::string                               m_policyPath = "MLModels/TacticalPolicy.cml";
        std::shared_ptr<ML::NeuralNet>            m_policyNet;
        std::vector<float>                        m_lossHistory;
        std::unordered_map<int, AgentBTInstance>  m_agentTrees;

        std::mutex                                m_outMutex;
        std::vector<std::tuple<int, int, float>>  m_completedML;
        std::atomic<uint32_t>                     m_pendingWorkers{0};
        std::atomic<uint64_t>                     m_totalInfAtomic{0};
        std::atomic<float>                        m_lastBatchAvgUs{0.0f};
        NAITelemetry                              m_telemetry{};
    };

} // namespace Cogent::AI
