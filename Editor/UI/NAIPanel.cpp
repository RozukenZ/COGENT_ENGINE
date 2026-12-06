#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "NAIPanel.hpp"
#include "ThemeTokens.hpp"
#include "imgui.h"
#include <cstdio>
#include <algorithm>

namespace Cogent::Editor::UI {

void NAIPanel::RenderBehaviorTreeNodeRecursive(const Cogent::AI::BTNode* node, int depth) {
    if (!node) return;

    ImVec4 statusCol(0.55f, 0.58f, 0.64f, 1.0f);
    const char* statusTag = "IDLE";
    if (node->lastStatus == Cogent::AI::NodeStatus::SUCCESS) {
        statusCol = ImVec4(0.22f, 0.90f, 0.48f, 1.0f); // GREEN = SUCCESS (docs/06_AI_SYSTEM.md)
        statusTag = "SUCCESS";
    } else if (node->lastStatus == Cogent::AI::NodeStatus::FAILURE) {
        statusCol = ImVec4(0.95f, 0.30f, 0.32f, 1.0f); // RED = FAILURE
        statusTag = "FAILURE";
    } else if (node->lastStatus == Cogent::AI::NodeStatus::RUNNING) {
        statusCol = ImVec4(0.98f, 0.80f, 0.18f, 1.0f); // YELLOW = RUNNING (Async ML Worker!)
        statusTag = "RUNNING";
    }

    if (depth > 0) ImGui::Indent(16.0f);

    ImGui::PushStyleColor(ImGuiCol_Border, statusCol);
    ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 5.0f);
    char cardId[64];
    snprintf(cardId, sizeof(cardId), "BTNode_%p_%d", static_cast<const void*>(node), depth);
    ImGui::BeginChild(cardId, ImVec2(0, 34), true, ImGuiWindowFlags_NoScrollbar);
    ImGui::TextColored(statusCol, "[%s]", statusTag);
    ImGui::SameLine(72.0f);
    ImGui::TextColored(Theme::Colors::GoldPrimary, "<%s>", node->nodeType.c_str());
    ImGui::SameLine();
    ImGui::TextUnformatted(node->name.c_str());
    ImGui::SameLine(ImGui::GetWindowWidth() - 78.0f);
    ImGui::TextColored(Theme::Colors::TextMuted, "#%llu", static_cast<unsigned long long>(node->tickCount));
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    for (const auto& child : node->GetChildren()) {
        RenderBehaviorTreeNodeRecursive(child.get(), depth + 1);
    }

    if (depth > 0) ImGui::Unindent(16.0f);
}

NAIPanelActions NAIPanel::RenderImGui(
    bool* pOpen,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    Cogent::Optimization::PlayAutoOptimizer* autoOptimizer
) {
    NAIPanelActions act{};
    if (!pOpen || !*pOpen) return act;
    namespace C = Theme::Colors;

    auto& nai = Cogent::AI::NAIManager::Get();
    const auto& tel = nai.GetTelemetry();

    ImGui::SetNextWindowSize(ImVec2(500, 640), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("NAI Pure ML & Behavior Tree Studio", pOpen)) {
        ImGui::End();
        return act;
    }

    if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
    ImGui::TextColored(C::GoldPrimary, "COGENT NAI — 100% PURE ON-DEVICE ML (.cml)");
    if (Theme::GetFonts().semibold) ImGui::PopFont();
    ImGui::TextColored(C::TextMuted, "Zero Prompting | Zero Cloud API | Zero External Deploy | Visual BT + Blackboard");
    ImGui::Separator();

    if (Theme::GoldOutlineButton("Launch 100-NPC NAI Pure ML + BT Stress Test (--testnai)", ImVec2(-1, 30), true)) {
        act.spawnNAIStressTest = true;
    }

    ImGui::Spacing();
    // Global NAI Telemetry Strip
    ImGui::BeginChild("NAITelemetry", ImVec2(0, 88), true);
    ImGui::Text("Active BT+ML NPCs: %u  |  BT Ticks: %llu (%.3f ms/frame)",
        tel.activeAgentTrees, static_cast<unsigned long long>(tel.btTicksTotal), tel.btTickMs);
    ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
        "CogentML Inferences: %llu  |  Async Batches: %llu  |  Avg: %.2f us/infer",
        static_cast<unsigned long long>(tel.mlInferencesTotal),
        static_cast<unsigned long long>(tel.asyncBatchesSent),
        tel.avgInferenceUs);
    ImGui::TextColored(ImVec4(0.32f, 0.94f, 0.62f, 1.0f),
        "Policy Actions: Patrol %u | Chase %u | Flee %u | Guard %u",
        tel.countPatrol, tel.countChase, tel.countFlee, tel.countGuard);
    if (autoOptimizer) {
        ImGui::TextColored(C::GoldPrimary,
            "Predictive ML Optimizer: EMA %.2f ms | ML Pred %.2f ms | Tier: %s",
            autoOptimizer->GetEmaFrameMs(), autoOptimizer->GetPredictedFrameMs(),
            autoOptimizer->GetActiveTierName().c_str());
    }
    ImGui::EndChild();

    ImGui::Spacing();

    // Auto-select inspected agent tree (selected actor or first active tree)
    if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()) &&
        gameObjects[selectedObjectIndex].aiAgent.useBehaviorTreeML) {
        m_inspectedActorId = gameObjects[selectedObjectIndex].id;
    }
    auto* inst = nai.FindAgentTree(m_inspectedActorId);
    if (!inst && !nai.GetAgentTrees().empty()) {
        m_inspectedActorId = nai.GetAgentTrees().begin()->first;
        inst = nai.FindAgentTree(m_inspectedActorId);
    }

    if (ImGui::BeginTabBar("NAIStudioTabs")) {
        // TAB 1: VISUAL BEHAVIOR TREE LIVE DEBUGGER (Green=SUCCESS, Red=FAILURE, Yellow=RUNNING)
        if (ImGui::BeginTabItem("Behavior Tree Debugger")) {
            if (!inst) {
                ImGui::Spacing();
                ImGui::TextWrapped("No Behavior Tree + CogentML NPC active yet. Launch '--testnai' above or enable 'Use Behavior Tree + ML Policy' on any AI Agent in Inspector.");
            } else {
                ImGui::TextColored(C::GoldPrimary, "LIVE AGENT TREE: %s (ID %d)", inst->actorName.c_str(), inst->actorId);
                ImGui::TextColored(ImVec4(0.22f, 0.90f, 0.48f, 1.0f), "[GREEN=SUCCESS]");
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.95f, 0.30f, 0.32f, 1.0f), "[RED=FAILURE]");
                ImGui::SameLine();
                ImGui::TextColored(ImVec4(0.98f, 0.80f, 0.18f, 1.0f), "[YELLOW=RUNNING]");
                ImGui::Separator();

                ImGui::BeginChild("BTCanvasScroll", ImVec2(0, 0), false);
                RenderBehaviorTreeNodeRecursive(inst->rootNode.get(), 0);
                ImGui::EndChild();
            }
            ImGui::EndTabItem();
        }

        // TAB 2: REALTIME BLACKBOARD INSPECTOR (Live Read + Edit!)
        if (ImGui::BeginTabItem("Blackboard Inspector")) {
            if (!inst || !inst->blackboard) {
                ImGui::Spacing();
                ImGui::TextWrapped("Select an active NAI agent to inspect and edit its live Blackboard keys.");
            } else {
                ImGui::TextColored(C::GoldPrimary, "BLACKBOARD: %s (Live Editable)", inst->actorName.c_str());
                ImGui::TextColored(C::TextMuted, "Tip: Drag 'Health' below 0.25 to watch CogentML switch this NPC into FLEE live!");
                ImGui::Separator();

                auto entries = inst->blackboard->GetSnapshot();
                std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.key < b.key; });

                for (auto& e : entries) {
                    if (e.kind == Cogent::AI::BBValueKind::Float) {
                        float v = e.floatVal;
                        float maxV = (e.key == "DistToTarget") ? 35.0f : 1.0f;
                        if (ImGui::SliderFloat(e.key.c_str(), &v, 0.0f, maxV, "%.3f")) {
                            inst->blackboard->Set(e.key, v);
                        }
                    } else if (e.kind == Cogent::AI::BBValueKind::Bool) {
                        bool bv = e.boolVal;
                        if (ImGui::Checkbox(e.key.c_str(), &bv)) {
                            inst->blackboard->Set(e.key, bv);
                        }
                    } else if (e.kind == Cogent::AI::BBValueKind::Int) {
                        int iv = e.intVal;
                        if (ImGui::InputInt(e.key.c_str(), &iv)) {
                            inst->blackboard->Set(e.key, iv);
                        }
                    } else {
                        ImGui::Text("%-18s : %s", e.key.c_str(), e.strVal.c_str());
                    }
                }
            }
            ImGui::EndTabItem();
        }

        // TAB 3: PURE ON-DEVICE ML STUDIO (CogentML .cml Trainer & Weights)
        if (ImGui::BeginTabItem("CogentML (.cml) Studio")) {
            auto net = nai.GetPolicyNet();
            ImGui::TextColored(C::GoldPrimary, "ACTIVE MODEL: %s", nai.GetPolicyPath().c_str());
            if (net && net->isValid()) {
                ImGui::Text("Architecture : %s (Softmax Policy)", net->getArchitectureString().c_str());
                ImGui::Text("Parameters   : %u FP32 weights  |  Disk Size: %.2f KB", tel.modelParamCount, tel.modelSizeKB);
                ImGui::Text("Final Loss   : %.4f  |  Epochs Trained: %u", tel.lastTrainLoss, net->getMetadata().epochsTrained);
            }
            ImGui::Spacing();

            const auto& hist = nai.GetLossHistory();
            if (!hist.empty()) {
                ImGui::PlotLines("Training Loss", hist.data(), static_cast<int>(hist.size()),
                    0, "Cross-Entropy Loss (On-Device SGD)", 0.0f, 1.5f, ImVec2(-1, 110));
            }

            ImGui::Spacing();
            if (Theme::GoldOutlineButton("Train TacticalPolicy.cml Live (160 Epochs On-Device)", ImVec2(-1, 28), true)) {
                act.retrainPolicyML = true;
            }
            ImGui::Spacing();
            float halfW = (ImGui::GetContentRegionAvail().x - 6.0f) * 0.5f;
            if (Theme::GoldOutlineButton("Save .cml Weights", ImVec2(halfW, 25), false)) {
                act.savePolicyCML = true;
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::GoldOutlineButton("Reload .cml Weights", ImVec2(halfW, 25), false)) {
                act.reloadPolicyCML = true;
            }

            ImGui::Spacing();
            ImGui::Separator();
            ImGui::TextWrapped("All .cml weights in MLModels/ are automatically packaged into game.cpak by BuildCooker and run natively inside standalone COGENT_Runtime.exe with ZERO external dependencies!");
            ImGui::EndTabItem();
        }

        ImGui::EndTabBar();
    }

    ImGui::End();
    return act;
}

} // namespace Cogent::Editor::UI
