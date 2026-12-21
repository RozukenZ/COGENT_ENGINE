#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AnimStateMachineScene.hpp"
#include "ThemeComponents.hpp"
#include "../../Animation/SkeletonSystem.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

namespace UI    = Cogent::UI;
namespace C     = Cogent::UI::Colors;
namespace Theme = Cogent::Editor::Theme;

using namespace Cogent::Animation;

namespace {

float EvalBlendCurve(int curveType, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    if (curveType == 0) return 1.0f - (1.0f - t) * (1.0f - t); // Ease Out
    if (curveType == 1) return t * t * (3.0f - 2.0f * t);      // Ease In/Out
    return t;                                                   // Linear
}

void DrawBlendCurveCard(const char* id, int curveType, bool active, float w, float h, bool& clicked) {
    ImGui::PushID(id);
    ImVec2 p0 = ImGui::GetCursorScreenPos();
    ImVec2 p1(p0.x + w, p0.y + h);
    ImDrawList* dl = ImGui::GetWindowDrawList();

    dl->AddRectFilled(p0, p1, C::ToU32(C::BgCanvas), 4.0f);
    dl->AddRect(p0, p1, C::ToU32(active ? C::GoldPrimary : C::BorderDefault), 4.0f, 0, active ? 1.4f : 1.0f);

    constexpr int SEGS = 18;
    ImVec2 prev;
    for (int i = 0; i <= SEGS; ++i) {
        float u = static_cast<float>(i) / static_cast<float>(SEGS);
        float v = EvalBlendCurve(curveType, u);
        ImVec2 pt(p0.x + 4.0f + u * (w - 8.0f), p1.y - 4.0f - v * (h - 8.0f));
        if (i > 0) {
            dl->AddQuadFilled(prev, pt, ImVec2(pt.x, p1.y - 3.0f), ImVec2(prev.x, p1.y - 3.0f),
                              C::ToU32(active ? C::Hex(0xD4AF37, 0.28f) : C::Hex(0xD4AF37, 0.14f)));
            dl->AddLine(prev, pt, C::ToU32(active ? C::GoldHover : C::GoldPrimary), active ? 1.8f : 1.3f);
        }
        prev = pt;
    }

    ImGui::SetCursorScreenPos(p0);
    if (ImGui::InvisibleButton("##CurveHit", ImVec2(w, h))) clicked = true;
    ImGui::PopID();
}

void DrawArrowHead(ImDrawList* dl, const ImVec2& from, const ImVec2& to, ImU32 col, float size) {
    ImVec2 d(to.x - from.x, to.y - from.y);
    float len = std::sqrt(d.x * d.x + d.y * d.y);
    if (len < 1e-3f) return;
    ImVec2 u(d.x / len, d.y / len);
    ImVec2 n(-u.y, u.x);
    ImVec2 p1(to.x - u.x * size + n.x * size * 0.52f, to.y - u.y * size + n.y * size * 0.52f);
    ImVec2 p2(to.x - u.x * size - n.x * size * 0.52f, to.y - u.y * size - n.y * size * 0.52f);
    dl->AddTriangleFilled(to, p1, p2, col);
}

} // anonymous namespace

#if 0 // [OLD CODE - Hardcoded 5 states (Entry/Idle/Locomotion/Jump/Slash) & 3 fixed parameters]
AnimStateMachineScene::AnimStateMachineScene() {
    m_states = {
        { 0, "Entry",                 ImVec2( 46.0f, 186.0f), ImVec2( 66.0f, 66.0f), true,  false },
        { 1, "Idle",                  ImVec2(198.0f, 192.0f), ImVec2(114.0f, 54.0f), false, false },
        { 2, "Locomotion BlendSpace", ImVec2(398.0f, 182.0f), ImVec2(168.0f, 74.0f), false, true  },
        { 3, "Jump_Start",            ImVec2(688.0f,  96.0f), ImVec2(148.0f, 54.0f), false, false },
        { 4, "Combat_Slash",          ImVec2(688.0f, 272.0f), ImVec2(148.0f, 54.0f), false, false }
    };
}
#endif

void AnimStateMachineScene::RenderImGui(
    bool* pOpen,
    float deltaTime,
    Cogent::Animation::AnimationController* animController,
    std::vector<GameObject>& gameObjects,
    int selectedObjectIndex,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    bool embedded)
{
    if (!embedded && (!pOpen || !*pOpen)) return;

    float dt = std::clamp(deltaTime, 0.001f, 0.05f);

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##AnimSMEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Animation State Machine", pOpen, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    GameObject* selObj = (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size()))
                             ? &gameObjects[selectedObjectIndex]
                             : nullptr;

    // Reset graph UI selections cleanly when switching target actors
    int curActorId = selObj ? selObj->id : -1;
    if (curActorId != m_lastBoundActorId) {
        m_lastBoundActorId  = curActorId;
        m_selectedStateId   = 0;
        m_selectedTransId   = 0;
        m_makingTransFromId = 0;
    }

    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // =========================================================================
    // HONEST EMPTY STATE — No Actor Selected or No Animator Attached Yet!
    // =========================================================================
    if (!selObj || !selObj->animator.enabled || !selObj->animator.controller) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetCursorScreenPos();
        ImVec2 wMax(wMin.x + totalW, wMin.y + totalH);
        dl->AddRectFilled(wMin, wMax, C::ToU32(C::BgCanvas));

        float cardW = std::min(440.0f, totalW - 40.0f);
        float cardH = selObj ? 156.0f : 118.0f;
        ImVec2 cMin(wMin.x + (totalW - cardW) * 0.5f, wMin.y + (totalH - cardH) * 0.5f);
        ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
        dl->AddRectFilled(cMin, cMax, C::ToU32(C::Hex(0x14171D, 0.95f)), 8.0f);
        dl->AddRect(cMin, cMax, C::ToU32(C::GoldBorderSoft), 8.0f, 0, 1.2f);

        ImGui::SetCursorScreenPos(ImVec2(cMin.x + 20.0f, cMin.y + 18.0f));
        ImGui::BeginGroup();
        ImGui::PushTextWrapPos(cMax.x - 20.0f);
        if (!selObj) {
            ImGui::TextColored(C::GoldPrimary, "No Actor Selected");
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextColored(C::TextSecondary,
                "Select any Actor or Character in Scene Hierarchy or 3D Viewport to attach and edit a custom Unity-style Animation Controller.");
        } else {
            ImGui::TextColored(C::GoldPrimary, "No Animator Controller on '%s'", selObj->name.c_str());
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextColored(C::TextSecondary,
                "Attach a custom Animator Controller to create your own States, Float/Int/Bool/Trigger Parameters, Transitions, and Live 3D Clip Blending.");
            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (UI::PrimaryButton("+ Add Animator Controller", ImVec2(cardW - 40.0f, 30.0f))) {
                selObj->animator.enabled = true;
                auto ctrl = std::make_shared<AnimatorControllerAsset>();
                ctrl->name = selObj->name + "_Animator";
                std::string firstClip = (animController && !animController->getClips().empty())
                                            ? animController->getClips()[0].name
                                            : "";
                ctrl->addState("Idle", 200.0f, 160.0f, firstClip);
                selObj->animator.controller = ctrl;
                m_selectedStateId = ctrl->defaultStateId;
                if (onToast) onToast("Animator Controller Attached", selObj->name + " ready for custom states & parameters", 0);
            }
        }
        ImGui::PopTextWrapPos();
        ImGui::EndGroup();

        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    auto& ctrl = *selObj->animator.controller;

    // Live Evaluation of Custom Animator State Machine (drives shared AnimationController + 3D Actor!)
    if (m_isPlaying) {
        if (ctrl.evaluate(dt * m_playSpeed, animController, selObj)) {
            if (const auto* activeSt = ctrl.findState(ctrl.activeStateId)) {
                if (onToast) onToast("Animator Transition", selObj->name + " -> " + activeSt->name, 0);
            }
        }
    }

    const float topBarH    = 36.0f;
    const float bottomBarH = 32.0f;
    // [OLD CODE] const float bodyH = std::max(120.0f, totalH - topBarH - bottomBarH);
    // [FIX-38] Exact pixel height so ##ASMBottom is NEVER pushed out & clipped behind Timeline drawer!
    const float bodyH      = std::max(40.0f, totalH - topBarH - bottomBarH);
    const float leftW      = (totalW > 740.0f) ? std::clamp(totalW * 0.22f, 204.0f, 260.0f) : 0.0f;
    const float rightW     = (totalW > 540.0f) ? std::clamp(totalW * 0.27f, 246.0f, 316.0f) : std::max(196.0f, totalW * 0.44f);
    const float midW       = std::max(140.0f, totalW - leftW - rightW);

    // =========================================================================
    // 0. TOP TOOLBAR: CONTROLLER NAME, + STATE, SAVE/LOAD .canimctrl
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##ASMTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 0.0f));

        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(C::GoldPrimary, "Target: %s", selObj->name.c_str());
        ImGui::SameLine(0.0f, 10.0f);

        char ctrlNameBuf[64] = {};
        std::strncpy(ctrlNameBuf, ctrl.name.c_str(), sizeof(ctrlNameBuf) - 1);
        ImGui::PushItemWidth(148.0f);
        if (ImGui::InputText("##CtrlName", ctrlNameBuf, sizeof(ctrlNameBuf))) ctrl.name = ctrlNameBuf;
        ImGui::PopItemWidth();

        ImGui::SameLine(0.0f, 8.0f);
        if (UI::OutlineButton("+ State", ImVec2(66.0f, 24.0f), false)) {
            float sx = 200.0f + static_cast<float>(ctrl.states.size() % 4) * 185.0f;
            float sy = 100.0f + static_cast<float>(ctrl.states.size() / 4) * 100.0f;
            auto& ns = ctrl.addState("State_" + std::to_string(ctrl.nextStateId), sx, sy, "");
            m_selectedStateId = ns.id;
            m_selectedTransId = 0;
        }
        ImGui::SameLine();
        if (UI::PrimaryButton("Save", ImVec2(54.0f, 24.0f))) {
            std::string path = "Animations/" + ctrl.name + ".canimctrl";
            bool ok = ctrl.saveToFile(path);
            if (ok) selObj->animator.controllerPath = path;
            if (onToast) onToast(ok ? "Animator Saved" : "Save Failed", path, ok ? 0 : 2);
        }
        ImGui::SameLine();
        if (UI::SecondaryButton("Load", ImVec2(50.0f, 24.0f))) {
            ImGui::OpenPopup("##LoadAnimCtrlPopup");
        }
        if (m_makingTransFromId != 0) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::Warning, "Click destination state to connect transition (ESC to cancel)");
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        if (ImGui::BeginPopup("##LoadAnimCtrlPopup")) {
            ImGui::TextColored(C::GoldPrimary, "LOAD ANIMATOR (.canimctrl)");
            ImGui::Separator();
            bool found = false;
            try {
                if (fs::exists("Animations") && fs::is_directory("Animations")) {
                    for (const auto& e : fs::directory_iterator("Animations")) {
                        if (e.is_regular_file() && e.path().extension() == ".canimctrl") {
                            found = true;
                            std::string fn = e.path().filename().string();
                            if (ImGui::MenuItem(fn.c_str())) {
                                bool ok = ctrl.loadFromFile(e.path().string());
                                if (ok) {
                                    selObj->animator.controllerPath = e.path().string();
                                    m_selectedStateId = ctrl.defaultStateId;
                                    m_selectedTransId = 0;
                                }
                                if (onToast) onToast(ok ? "Animator Loaded" : "Load Failed", fn, ok ? 0 : 2);
                            }
                        }
                    }
                }
            } catch (...) {}
            if (!found) ImGui::TextColored(C::TextMuted, "(No .canimctrl files in Animations/ yet)");
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // =========================================================================
    // 1. LEFT PANE: CUSTOM PARAMETERS (+ Float/Int/Bool/Trigger) + SHARED CLIPS
    // =========================================================================
    ImGui::SetCursorPos(ImVec2(0.0f, topBarH));
    if (leftW > 0.0f) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##ASMLeft", ImVec2(leftW, bodyH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            float halfH = (bodyH - 22.0f) * 0.56f;

            // Top: 100% Custom Parameters
            ImGui::BeginChild("##ASMParams", ImVec2(0.0f, halfH), false);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Parameters");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                ImGui::SameLine(std::max(80.0f, ImGui::GetContentRegionAvail().x - 56.0f));
                if (UI::OutlineButton("+ Param", ImVec2(58.0f, 20.0f), false)) {
                    ImGui::OpenPopup("##AddAnimParamPop");
                }

                ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
                ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
                if (ImGui::BeginPopup("##AddAnimParamPop")) {
                    ImGui::TextColored(C::GoldPrimary, "ADD PARAMETER");
                    ImGui::Separator();
                    ImGui::SetNextItemWidth(160.0f);
                    ImGui::InputTextWithHint("##NewPName", "Parameter name...", m_newParamName, sizeof(m_newParamName));
                    const char* pTypes[] = { "Float", "Int", "Bool", "Trigger" };
                    ImGui::SetNextItemWidth(160.0f);
                    ImGui::Combo("##NewPType", &m_newParamTypeIdx, pTypes, 4);
                    if (UI::PrimaryButton("Create Parameter", ImVec2(160.0f, 24.0f))) {
                        ctrl.addParameter(m_newParamName, static_cast<AnimatorParamType>(m_newParamTypeIdx));
                        ImGui::CloseCurrentPopup();
                    }
                    ImGui::EndPopup();
                }
                ImGui::PopStyleColor(2);

                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                if (ctrl.parameters.empty()) {
                    ImGui::TextColored(C::TextMuted, "No parameters yet.\nClick '+ Param' to add Float, Int, Bool, or Trigger.");
                } else {
                    int delParamIdx = -1;
                    for (int pi = 0; pi < static_cast<int>(ctrl.parameters.size()); ++pi) {
                        auto& p = ctrl.parameters[pi];
                        ImGui::PushID(pi);
                        float rowW = ImGui::GetContentRegionAvail().x;
                        ImGui::TextColored(C::GoldHover, "[%c]", AnimatorParamTypeName(p.type)[0]);
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::Text("%s", p.name.c_str());

                        ImGui::SameLine(std::max(86.0f, rowW - 86.0f));
                        if (p.type == AnimatorParamType::Float) {
                            ImGui::PushItemWidth(60.0f);
                            ImGui::DragFloat("##PF", &p.floatVal, 0.05f, -100.0f, 100.0f, "%.2f");
                            ImGui::PopItemWidth();
                        } else if (p.type == AnimatorParamType::Int) {
                            ImGui::PushItemWidth(60.0f);
                            ImGui::DragInt("##PI", &p.intVal, 1, -100, 100);
                            ImGui::PopItemWidth();
                        } else if (p.type == AnimatorParamType::Bool) {
                            UI::ToggleSwitch("##PB", &p.boolVal);
                        } else { // Trigger
                            if (UI::OutlineButton(p.boolVal ? "ARMED" : "Fire", ImVec2(58.0f, 20.0f), p.boolVal)) {
                                p.boolVal = true;
                            }
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        if (ImGui::SmallButton("x")) delParamIdx = pi;
                        ImGui::PopID();
                    }
                    if (delParamIdx >= 0) {
                        ctrl.deleteParameter(static_cast<size_t>(delParamIdx));
                    }
                }
            }
            ImGui::EndChild();

            ImGui::Separator();

            // Bottom: Shared Clip Library (Timeline + Cropped Sub-Clips from Fix-16!)
            ImGui::BeginChild("##ASMClips", ImVec2(0.0f, 0.0f), false);
            {
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(C::TextPrimary, "Shared Clip Library");
                if (Theme::GetFonts().semibold) ImGui::PopFont();
                if (animController) {
                    const float halfW = std::max(56.0f, (ImGui::GetContentRegionAvail().x - 4.0f) * 0.5f);
                    if (UI::OutlineButton("+ Import Anims", ImVec2(halfW, 21.0f), true)) {
                        auto files = Cogent::Platform::PickAnimationFilesNative(
                            L"Import Animation Clip(s) — Multi-Select Supported", true);
                        if (!files.empty()) {
                            auto br = animController->importClipsFromFiles(files, true);
                            if (br.importedCount > 0) {
                                animController->stopPlayback();
                                if (selObj && selObj->skeleton.enabled) {
                                    Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                                }
                            }
                            if (onToast) {
                                onToast("Batch Import",
                                    std::to_string(br.importedCount) + " clip(s) added, " +
                                    std::to_string(br.skippedCount) + " skipped", br.importedCount > 0 ? 0 : 2);
                            }
                        }
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::OutlineButton("Folder...", ImVec2(halfW, 21.0f), false)) {
                        std::string folder = Cogent::Platform::PickFolderNative(L"Select Animation Folder");
                        if (!folder.empty()) {
                            auto br = animController->importClipsFromFolder(folder, true, true);
                            if (br.importedCount > 0) {
                                animController->stopPlayback();
                                if (selObj && selObj->skeleton.enabled) {
                                    Cogent::Animation::SkeletonSystem::ResetToBindPose(*selObj);
                                }
                            }
                            if (onToast) {
                                onToast("Folder Import",
                                    std::to_string(br.importedCount) + " clip(s) added, " +
                                    std::to_string(br.skippedCount) + " skipped", br.importedCount > 0 ? 0 : 2);
                            }
                        }
                    }
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));

                if (animController && !animController->getClips().empty()) {
                    const auto& clips = animController->getClips();
                    for (size_t ci = 0; ci < clips.size(); ++ci) {
                        const auto& c = clips[ci];
                        ImGui::PushID(static_cast<int>(ci) + 900);
                        char cLbl[96];
                        snprintf(cLbl, sizeof(cLbl), "%s  %s (%.1fs)", UI::Icons::Play, c.name.c_str(), c.getEffectiveDuration());
                        if (ImGui::Selectable(cLbl, false, 0, ImVec2(std::max(60.0f, ImGui::GetContentRegionAvail().x - 32.0f), 20.0f))) {
                            // Bind clicked clip to selected state if one is selected!
                            if (auto* st = ctrl.findState(m_selectedStateId)) {
                                st->clipName = c.name;
                                if (onToast) onToast("Clip Bound", st->name + " <- " + c.name, 0);
                            }
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Click to assign clip to selected State");
                        ImGui::SameLine();
                        if (ImGui::SmallButton("+")) {
                            float sx = 220.0f + static_cast<float>(ctrl.states.size() % 4) * 185.0f;
                            float sy = 110.0f + static_cast<float>(ctrl.states.size() / 4) * 100.0f;
                            auto& ns = ctrl.addState(c.name, sx, sy, c.name);
                            m_selectedStateId = ns.id;
                            m_selectedTransId = 0;
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Create State from '%s'", c.name.c_str());
                        ImGui::PopID();
                    }
                } else {
                    ImGui::TextColored(C::TextMuted, "No clips in library.\nRecord or create clips in Animation Timeline.");
                }
            }
            ImGui::EndChild();
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        ImGui::SameLine(0.0f, 0.0f);
    }

    // =========================================================================
    // 2. CENTER PANE: 100% CUSTOM STATE MACHINE CANVAS
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##ASMCanvas", ImVec2(midW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 cMin = ImGui::GetCursorScreenPos();
        ImVec2 cSz  = ImGui::GetContentRegionAvail();
        cSz.x = std::max(80.0f, cSz.x);
        cSz.y = std::max(80.0f, cSz.y);
        ImVec2 cMax(cMin.x + cSz.x, cMin.y + cSz.y);

        ImGuiIO& io = ImGui::GetIO();
        bool hov = ImGui::IsWindowHovered();

        auto w2s = [&](ImVec2 w) -> ImVec2 {
            return ImVec2(cMin.x + m_scroll.x + w.x * m_zoom, cMin.y + m_scroll.y + w.y * m_zoom);
        };
        auto s2w = [&](ImVec2 s) -> ImVec2 {
            return ImVec2((s.x - cMin.x - m_scroll.x) / m_zoom, (s.y - cMin.y - m_scroll.y) / m_zoom);
        };

        dl->PushClipRect(cMin, cMax, true);
        dl->AddRectFilled(cMin, cMax, C::ToU32(C::BgCanvas));

        // Obsidian Dot Grid
        if (m_showDotGrid) {
            float step = std::max(10.0f, 22.0f * m_zoom);
            float sx = fmodf(m_scroll.x, step); if (sx < 0.0f) sx += step;
            float sy = fmodf(m_scroll.y, step); if (sy < 0.0f) sy += step;
            ImU32 dCol = C::ToU32(C::GridDot);
            for (float x = sx; x < cSz.x; x += step)
                for (float y = sy; y < cSz.y; y += step)
                    dl->AddRectFilled(ImVec2(cMin.x + x, cMin.y + y), ImVec2(cMin.x + x + 1.5f, cMin.y + y + 1.5f), dCol);
        }

        // Cancel Make Transition on ESC
        if (m_makingTransFromId != 0 && ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            m_makingTransFromId = 0;
        }

        // Pan (MMB) & Zoom (Wheel)
        if (hov) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                m_scroll.x += io.MouseDelta.x;
                m_scroll.y += io.MouseDelta.y;
            }
            if (std::abs(io.MouseWheel) > 0.001f) {
                float factor = (io.MouseWheel > 0.0f) ? 1.10f : 0.91f;
                m_zoom = std::clamp(m_zoom * factor, 0.5f, 1.8f);
            }
        }

        const ImVec2 kNodeSize(164.0f, 58.0f);
        const ImVec2 kEntryPos(32.0f, 162.0f);
        const ImVec2 kEntrySize(74.0f, 52.0f);

        // A. Draw Entry -> Default State Orange Arrow
        {
            ImVec2 eMin = w2s(kEntryPos);
            ImVec2 eMax = w2s(ImVec2(kEntryPos.x + kEntrySize.x, kEntryPos.y + kEntrySize.y));
            if (const auto* defSt = ctrl.findState(ctrl.defaultStateId)) {
                ImVec2 p0(eMax.x, (eMin.y + eMax.y) * 0.5f);
                ImVec2 p1 = w2s(ImVec2(defSt->posX, defSt->posY + kNodeSize.y * 0.5f));
                dl->AddLine(p0, p1, C::ToU32(C::Warning), 2.2f * m_zoom);
                DrawArrowHead(dl, p0, p1, C::ToU32(C::Warning), 10.0f * m_zoom);
            }
            dl->AddRectFilled(eMin, eMax, C::ToU32(C::Hex(0x16422C, 0.95f)), 22.0f * m_zoom);
            dl->AddRect(eMin, eMax, C::ToU32(C::Success), 22.0f * m_zoom, 0, 1.6f);
            ImVec2 ts = ImGui::CalcTextSize("Entry");
            dl->AddText(ImVec2((eMin.x + eMax.x - ts.x) * 0.5f, (eMin.y + eMax.y - ts.y) * 0.5f),
                        C::ToU32(C::TextPrimary), "Entry");
        }

        // B. Draw Custom Transition Arrows + Clickable Condition Pills
        bool anyItemClicked = false;
        for (size_t ti = 0; ti < ctrl.transitions.size(); ++ti) {
            const auto& tr = ctrl.transitions[ti];
            const auto* a  = ctrl.findState(tr.fromStateId);
            const auto* b  = ctrl.findState(tr.toStateId);
            if (!a || !b) continue;

            ImVec2 ca = w2s(ImVec2(a->posX + kNodeSize.x * 0.5f, a->posY + kNodeSize.y * 0.5f));
            ImVec2 cb = w2s(ImVec2(b->posX + kNodeSize.x * 0.5f, b->posY + kNodeSize.y * 0.5f));
            ImVec2 dir(cb.x - ca.x, cb.y - ca.y);
            float dLen = std::max(1.0f, std::sqrt(dir.x * dir.x + dir.y * dir.y));
            ImVec2 u(dir.x / dLen, dir.y / dLen);
            ImVec2 perp(-u.y, u.x);

            // Offset slightly along perpendicular so bidirectional A<->B arrows never overlap!
            float sideOff = 7.0f * m_zoom;
            ImVec2 p0(ca.x + u.x * (kNodeSize.x * 0.48f * m_zoom) + perp.x * sideOff,
                      ca.y + u.y * (kNodeSize.y * 0.48f * m_zoom) + perp.y * sideOff);
            ImVec2 p3(cb.x - u.x * (kNodeSize.x * 0.50f * m_zoom) + perp.x * sideOff,
                      cb.y - u.y * (kNodeSize.y * 0.50f * m_zoom) + perp.y * sideOff);

            bool selT = (tr.id == m_selectedTransId);
            bool hotT = (tr.id == ctrl.lastFiredTransId);
            ImVec4 lCol = selT ? C::GoldHover : (hotT ? C::Success : C::GoldPrimary);
            if (selT || hotT) {
                dl->AddLine(p0, p3, C::ToU32(ImVec4(lCol.x, lCol.y, lCol.z, 0.30f)), 6.0f * m_zoom);
            }
            dl->AddLine(p0, p3, C::ToU32(lCol), (selT ? 2.6f : 1.9f) * m_zoom);
            DrawArrowHead(dl, p0, p3, C::ToU32(lCol), 10.0f * m_zoom);

            // Clickable Condition Pill at Midpoint
            ImVec2 mid((p0.x + p3.x) * 0.5f + perp.x * 12.0f * m_zoom,
                       (p0.y + p3.y) * 0.5f + perp.y * 12.0f * m_zoom);
            std::string lbl = tr.buildLabel();
            float fsz = std::clamp(10.5f * m_zoom, 8.0f, 14.0f);
            ImVec2 ts = ImGui::GetFont()->CalcTextSizeA(fsz, FLT_MAX, 0.0f, lbl.c_str());
            ImVec2 bMin(mid.x - ts.x * 0.5f - 7.0f * m_zoom, mid.y - ts.y * 0.5f - 2.5f * m_zoom);
            ImVec2 bMax(mid.x + ts.x * 0.5f + 7.0f * m_zoom, mid.y + ts.y * 0.5f + 2.5f * m_zoom);
            dl->AddRectFilled(bMin, bMax, C::ToU32(selT ? C::Hex(0x4A3A16, 0.96f) : C::Hex(0x211D14, 0.92f)), 9.0f * m_zoom);
            dl->AddRect(bMin, bMax, C::ToU32(lCol), 9.0f * m_zoom, 0, selT ? 1.5f : 1.0f);
            dl->AddText(ImGui::GetFont(), fsz, ImVec2(mid.x - ts.x * 0.5f, mid.y - ts.y * 0.5f),
                        C::ToU32(C::TextPrimary), lbl.c_str());

            ImGui::PushID(static_cast<int>(tr.id) + 10000);
            ImGui::SetCursorScreenPos(bMin);
            if (ImGui::InvisibleButton("##TrHit", ImVec2(std::max(16.0f, bMax.x - bMin.x), std::max(14.0f, bMax.y - bMin.y)))) {
                m_selectedTransId = tr.id;
                m_selectedStateId = 0;
                anyItemClicked = true;
            }
            ImGui::PopID();
        }

        // Interactive Make-Transition Live Arrow
        if (m_makingTransFromId != 0) {
            if (const auto* src = ctrl.findState(m_makingTransFromId)) {
                ImVec2 sPt = w2s(ImVec2(src->posX + kNodeSize.x * 0.5f, src->posY + kNodeSize.y * 0.5f));
                dl->AddLine(sPt, io.MousePos, C::ToU32(C::GoldHover), 2.4f);
                DrawArrowHead(dl, sPt, io.MousePos, C::ToU32(C::GoldHover), 11.0f);
            }
        }

        // C. Draw Custom Draggable State Nodes
        uint32_t pendingDeleteStateId = 0;
        for (size_t si = 0; si < ctrl.states.size(); ++si) {
            auto& st = ctrl.states[si];
            ImVec2 nMin = w2s(ImVec2(st.posX, st.posY));
            ImVec2 nMax = w2s(ImVec2(st.posX + kNodeSize.x, st.posY + kNodeSize.y));
            bool active  = (st.id == ctrl.activeStateId);
            bool isDef   = (st.id == ctrl.defaultStateId);
            bool sel     = (st.id == m_selectedStateId);
            float rad    = 10.0f * m_zoom;

            dl->AddRectFilled(ImVec2(nMin.x + 3.0f, nMin.y + 4.0f), ImVec2(nMax.x + 3.0f, nMax.y + 4.0f),
                              C::ToU32(C::Hex(0x000000, 0.55f)), rad);

            ImVec4 bodyCol = active ? C::Hex(0x132F25, 0.96f)
                           : (isDef ? C::Hex(0x2F2312, 0.95f) : C::SurfaceL2);
            dl->AddRectFilled(nMin, nMax, C::ToU32(bodyCol), rad);

            if (active) {
                dl->AddRect(ImVec2(nMin.x - 3.5f, nMin.y - 3.5f), ImVec2(nMax.x + 3.5f, nMax.y + 3.5f),
                            C::ToU32(C::Hex(0x2ECC71, 0.25f)), rad + 3.0f, 0, 4.0f);
                dl->AddRect(nMin, nMax, C::ToU32(C::Success), rad, 0, 2.0f);
            } else if (sel) {
                dl->AddRect(nMin, nMax, C::ToU32(C::GoldPrimary), rad, 0, 1.8f);
            } else if (isDef) {
                dl->AddRect(nMin, nMax, C::ToU32(C::Warning), rad, 0, 1.4f);
            } else {
                dl->AddRect(nMin, nMax, C::ToU32(C::BorderDefault), rad, 0, 1.1f);
            }

            // State Title + Bound Clip Subtitle
            ImFont* nf = Theme::GetFonts().semibold ? Theme::GetFonts().semibold : ImGui::GetFont();
            float fsz = std::clamp(13.0f * m_zoom, 8.5f, 18.0f);
            ImVec2 ts = nf->CalcTextSizeA(fsz, FLT_MAX, 0.0f, st.name.c_str());
            dl->AddText(nf, fsz, ImVec2(nMin.x + ((nMax.x - nMin.x) - ts.x) * 0.5f, nMin.y + 9.0f * m_zoom),
                        C::ToU32(C::TextPrimary), st.name.c_str());

            std::string sub = st.clipName.empty() ? "(No Motion Clip)" : st.clipName;
            float sfsz = std::clamp(10.0f * m_zoom, 7.5f, 14.0f);
            ImVec2 sts = ImGui::GetFont()->CalcTextSizeA(sfsz, FLT_MAX, 0.0f, sub.c_str());
            dl->AddText(ImGui::GetFont(), sfsz,
                        ImVec2(nMin.x + ((nMax.x - nMin.x) - sts.x) * 0.5f, nMin.y + 27.0f * m_zoom),
                        C::ToU32(st.clipName.empty() ? C::TextMuted : C::GoldHover), sub.c_str());

            // Live Playback Progress Bar inside Active State
            if (active) {
                float pbPad = 12.0f * m_zoom;
                float pbY   = nMax.y - 10.0f * m_zoom;
                float pbW   = std::max(16.0f, (nMax.x - nMin.x) - pbPad * 2.0f);
                dl->AddRectFilled(ImVec2(nMin.x + pbPad, pbY), ImVec2(nMin.x + pbPad + pbW, pbY + 4.0f * m_zoom),
                                  C::ToU32(C::BgCanvas), 2.0f);
                dl->AddRectFilled(ImVec2(nMin.x + pbPad, pbY), ImVec2(nMin.x + pbPad + pbW * ctrl.stateNormalizedTime, pbY + 4.0f * m_zoom),
                                  C::ToU32(C::Success), 2.0f);
            }

            // Click / Drag / Make Transition / Right-Click Context on State
            ImGui::PushID(static_cast<int>(st.id) + 20000);
            ImGui::SetCursorScreenPos(nMin);
            ImGui::InvisibleButton("##StHit", ImVec2(nMax.x - nMin.x, nMax.y - nMin.y));
            if (ImGui::IsItemClicked(ImGuiMouseButton_Left)) {
                anyItemClicked = true;
                if (m_makingTransFromId != 0 && m_makingTransFromId != st.id) {
                    if (auto* nt = ctrl.addTransition(m_makingTransFromId, st.id)) {
                        m_selectedTransId = nt->id;
                        m_selectedStateId = 0;
                        if (onToast) onToast("Transition Created", "Select conditions in Right Inspector", 0);
                    }
                    m_makingTransFromId = 0;
                } else {
                    m_selectedStateId = st.id;
                    m_selectedTransId = 0;
                }
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
                anyItemClicked = true;
                m_makingTransFromId = 0;
                m_ctxStateId = st.id;
                m_selectedStateId = st.id;
                m_selectedTransId = 0;
                ImGui::OpenPopup("##ASMStateCtx");
            }
            if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 0.0f)) {
                st.posX += io.MouseDelta.x / m_zoom;
                st.posY += io.MouseDelta.y / m_zoom;
            }
            ImGui::PopID();
        }

        // Right-Click on Empty Canvas -> Create State Menu!
        if (hov && !anyItemClicked && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            if (m_makingTransFromId != 0) {
                m_makingTransFromId = 0;
            } else {
                m_ctxSpawnPos = s2w(io.MousePos);
                ImGui::OpenPopup("##ASMCanvasCtx");
            }
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
        if (ImGui::BeginPopup("##ASMCanvasCtx")) {
            ImGui::TextColored(C::GoldPrimary, "CREATE STATE");
            ImGui::Separator();
            if (ImGui::MenuItem("Create Empty State")) {
                auto& ns = ctrl.addState("State_" + std::to_string(ctrl.nextStateId), m_ctxSpawnPos.x, m_ctxSpawnPos.y, "");
                m_selectedStateId = ns.id;
                m_selectedTransId = 0;
            }
            if (animController && !animController->getClips().empty()) {
                if (ImGui::BeginMenu("Create State From Clip")) {
                    for (const auto& c : animController->getClips()) {
                        if (ImGui::MenuItem(c.name.c_str())) {
                            auto& ns = ctrl.addState(c.name, m_ctxSpawnPos.x, m_ctxSpawnPos.y, c.name);
                            m_selectedStateId = ns.id;
                            m_selectedTransId = 0;
                        }
                    }
                    ImGui::EndMenu();
                }
            }
            ImGui::EndPopup();
        }

        if (ImGui::BeginPopup("##ASMStateCtx")) {
            if (auto* st = ctrl.findState(m_ctxStateId)) {
                ImGui::TextColored(C::GoldPrimary, "STATE: %s", st->name.c_str());
                ImGui::Separator();
                if (ImGui::MenuItem("Make Transition")) {
                    m_makingTransFromId = st->id;
                }
                if (ImGui::MenuItem("Set as Default State")) {
                    ctrl.defaultStateId = st->id;
                    ctrl.activeStateId  = st->id;
                }
                if (ImGui::MenuItem("Duplicate State")) {
                    // [OLD CODE] std::string copyName = st->name + "_Copy";
                    // [FIX-20] Strip trailing (Copy)/_Copy/(N) and pick lowest free "Base (N)"
                    std::string base = st->name;
                    auto trimR = [](std::string& s) { while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back(); };
                    trimR(base);
                    bool stripped = true;
                    while (stripped && !base.empty()) {
                        stripped = false;
                        trimR(base);
                        if (base.size() >= 5 && (base.substr(base.size() - 5) == "_Copy" || base.substr(base.size() - 5) == "_copy")) {
                            base.erase(base.size() - 5); stripped = true; continue;
                        }
                        if (base.size() >= 7 && (base.substr(base.size() - 7) == " (Copy)" || base.substr(base.size() - 7) == " (copy)")) {
                            base.erase(base.size() - 7); stripped = true; continue;
                        }
                        if (base.size() >= 4 && base.back() == ')') {
                            size_t i = base.size() - 1, dEnd = i;
                            while (i > 0 && std::isdigit(static_cast<unsigned char>(base[i - 1]))) --i;
                            if (i < dEnd && i >= 2 && base[i - 1] == '(' && (base[i - 2] == ' ' || base[i - 2] == '_')) {
                                base.erase(i - 2); stripped = true; continue;
                            }
                        }
                    }
                    trimR(base);
                    if (base.empty()) base = st->name;
                    std::string copyName = base + " (1)";
                    for (int n = 1; n < 10000; ++n) {
                        std::string cand = base + " (" + std::to_string(n) + ")";
                        bool exists = false;
                        for (const auto& s : ctrl.states) { if (s.name == cand) { exists = true; break; } }
                        if (!exists) { copyName = cand; break; }
                    }
                    std::string copyClip = st->clipName;
                    float cx = st->posX + 36.0f, cy = st->posY + 36.0f;
                    auto& ns = ctrl.addState(copyName, cx, cy, copyClip);
                    m_selectedStateId = ns.id;
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Delete State")) {
                    pendingDeleteStateId = st->id;
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

        if (pendingDeleteStateId != 0) {
            ctrl.deleteState(pendingDeleteStateId);
            if (m_selectedStateId == pendingDeleteStateId) m_selectedStateId = ctrl.defaultStateId;
            if (!ctrl.findTransition(m_selectedTransId)) m_selectedTransId = 0;
        }

        // Bottom-Left Canvas Hint + Bottom-Right Zoom Controls
        dl->AddText(ImVec2(cMin.x + 10.0f, cMax.y - 20.0f), C::ToU32(C::TextMuted),
            "RMB Canvas: + State | RMB State: Make Transition / Delete | MMB: Pan | Wheel: Zoom");

        ImGui::SetCursorScreenPos(ImVec2(cMax.x - 126.0f, cMax.y - 32.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(3.0f, 0.0f));
        if (UI::OutlineButton(UI::Icons::Magnet, ImVec2(26.0f, 22.0f), m_showDotGrid)) m_showDotGrid = !m_showDotGrid;
        ImGui::SameLine();
        if (UI::SecondaryButton("-", ImVec2(24.0f, 22.0f))) m_zoom = std::clamp(m_zoom * 0.88f, 0.5f, 1.8f);
        ImGui::SameLine();
        if (UI::SecondaryButton("+", ImVec2(24.0f, 22.0f))) m_zoom = std::clamp(m_zoom * 1.12f, 0.5f, 1.8f);
        ImGui::SameLine();
        if (UI::SecondaryButton("Fit", ImVec2(34.0f, 22.0f))) { m_zoom = 1.0f; m_scroll = ImVec2(24.0f, 24.0f); }
        ImGui::PopStyleVar();

        ImGui::SetCursorScreenPos(cMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // =========================================================================
    // 3. RIGHT PANE: LIVE STATUS + FULL CUSTOM STATE / TRANSITION INSPECTOR
    // =========================================================================
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    ImGui::BeginChild("##ASMRight", ImVec2(rightW, bodyH), true);
    {
        // Live Actor & Active State Card
        const auto* activeSt = ctrl.findState(ctrl.activeStateId);
        if (UI::ComponentCardBegin("ASMLiveCard", UI::Icons::Play, "Live Runtime Status", nullptr, nullptr, true)) {
            ImGui::TextColored(C::TextSecondary, "Actor: %s", selObj->name.c_str());
            ImGui::TextColored(C::TextMuted, "Active State:");
            ImGui::SameLine();
            UI::DrawBadge(activeSt ? activeSt->name.c_str() : "NONE", activeSt ? C::Success : C::TextMuted);
            ImGui::ProgressBar(ctrl.stateNormalizedTime, ImVec2(-FLT_MIN, 12.0f));
        }
        UI::ComponentCardEnd();

        // Selected State Inspector OR Selected Transition Inspector
        if (auto* selSt = ctrl.findState(m_selectedStateId)) {
            if (UI::ComponentCardBegin("ASMStInsp", UI::Icons::Layers, "State Inspector", nullptr, nullptr, true)) {
                if (UI::BeginPropertyTable("##StInspTbl")) {
                    UI::PropertyRow("State Name");
                    char snBuf[64] = {};
                    std::strncpy(snBuf, selSt->name.c_str(), sizeof(snBuf) - 1);
                    if (ImGui::InputText("##StName", snBuf, sizeof(snBuf))) selSt->name = snBuf;

                    UI::PropertyRow("Motion Type");
                    const char* motTypes[] = { "Single Clip", "1D Blend Tree", "2D Blend Tree" };
                    ImGui::Combo("##StMotType", &selSt->motionType, motTypes, 3);

                    if (selSt->motionType == 0) {
                        UI::PropertyRow("Motion Clip");
                        const char* curClipLbl = selSt->clipName.empty() ? "(None)" : selSt->clipName.c_str();
                        if (ImGui::BeginCombo("##StClip", curClipLbl)) {
                            if (ImGui::Selectable("(None)", selSt->clipName.empty())) selSt->clipName.clear();
                            if (animController) {
                                for (const auto& c : animController->getClips()) {
                                    bool isSel = (selSt->clipName == c.name);
                                    if (ImGui::Selectable(c.name.c_str(), isSel)) selSt->clipName = c.name;
                                }
                            }
                            ImGui::EndCombo();
                        }
                    } else if (selSt->motionType == 1) {
                        UI::PropertyRow("1D Param");
                        char pBuf[64] = {};
                        std::strncpy(pBuf, selSt->blendTree1D.paramName.c_str(), sizeof(pBuf) - 1);
                        if (ImGui::InputText("##BT1DParam", pBuf, sizeof(pBuf))) selSt->blendTree1D.paramName = pBuf;
                    } else if (selSt->motionType == 2) {
                        UI::PropertyRow("2D Param X");
                        char pxBuf[64] = {};
                        std::strncpy(pxBuf, selSt->blendTree2D.paramX.c_str(), sizeof(pxBuf) - 1);
                        if (ImGui::InputText("##BT2DPX", pxBuf, sizeof(pxBuf))) selSt->blendTree2D.paramX = pxBuf;
                        UI::PropertyRow("2D Param Y");
                        char pyBuf[64] = {};
                        std::strncpy(pyBuf, selSt->blendTree2D.paramY.c_str(), sizeof(pyBuf) - 1);
                        if (ImGui::InputText("##BT2DPY", pyBuf, sizeof(pyBuf))) selSt->blendTree2D.paramY = pyBuf;
                        UI::PropertyRow("2D Mode");
                        const char* bt2Modes[] = { "Freeform Cartesian", "Freeform Directional" };
                        ImGui::Combo("##BT2Mode", &selSt->blendTree2D.mode, bt2Modes, 2);
                    }

                    UI::PropertyRow("Speed");
                    UI::GoldSliderFloat("StSpd", &selSt->speed, 0.1f, 3.0f, "%.2fx");

                    UI::PropertyRow("Loop Mode");
                    const char* loopModes[] = { "Clip Default", "Force Loop", "Force Once" };
                    ImGui::Combo("##StLoop", &selSt->loopOverride, loopModes, 3);

                    UI::PropertyRow("Mirror");
                    UI::ToggleSwitch("##StMir", &selSt->mirror);

                    UI::PropertyRow("Write Defs");
                    UI::ToggleSwitch("##StWD", &selSt->writeDefaults);
                    UI::EndPropertyTable();
                }

                // [FIX-57] 1D / 2D Blend Tree Child Samples Editor
                if (selSt->motionType == 1) {
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::GoldHover, "1D Blend Tree Children (%zu)", selSt->blendTree1D.children.size());
                    int delChild = -1;
                    for (int bi = 0; bi < static_cast<int>(selSt->blendTree1D.children.size()); ++bi) {
                        auto& ch = selSt->blendTree1D.children[static_cast<size_t>(bi)];
                        ImGui::PushID(4100 + bi);
                        ImGui::SetNextItemWidth(104.0f);
                        const char* clLbl = ch.clipName.empty() ? "(Clip)" : ch.clipName.c_str();
                        if (ImGui::BeginCombo("##B1C", clLbl)) {
                            if (animController) {
                                for (const auto& c : animController->getClips()) {
                                    if (ImGui::Selectable(c.name.c_str(), ch.clipName == c.name)) ch.clipName = c.name;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::SameLine(0.0f, 4.0f);
                        ImGui::SetNextItemWidth(54.0f);
                        ImGui::DragFloat("##B1T", &ch.threshold, 0.05f, -10.0f, 20.0f, "%.2f");
                        ImGui::SameLine(0.0f, 4.0f);
                        if (ImGui::SmallButton("x")) delChild = bi;
                        ImGui::PopID();
                    }
                    if (delChild >= 0) selSt->blendTree1D.children.erase(selSt->blendTree1D.children.begin() + delChild);
                    if (UI::OutlineButton("+ Add 1D Motion", ImVec2(-FLT_MIN, 22.0f), false)) {
                        float nextTh = selSt->blendTree1D.children.empty() ? 0.0f : (selSt->blendTree1D.children.back().threshold + 1.0f);
                        selSt->blendTree1D.children.push_back({ selSt->clipName, nextTh, 1.0f });
                    }
                } else if (selSt->motionType == 2) {
                    ImGui::Dummy(ImVec2(0.0f, 4.0f));
                    ImGui::TextColored(C::GoldHover, "2D Blend Tree Samples (%zu)", selSt->blendTree2D.children.size());
                    int delChild = -1;
                    for (int bi = 0; bi < static_cast<int>(selSt->blendTree2D.children.size()); ++bi) {
                        auto& ch = selSt->blendTree2D.children[static_cast<size_t>(bi)];
                        ImGui::PushID(4200 + bi);
                        ImGui::SetNextItemWidth(86.0f);
                        const char* clLbl = ch.clipName.empty() ? "(Clip)" : ch.clipName.c_str();
                        if (ImGui::BeginCombo("##B2C", clLbl)) {
                            if (animController) {
                                for (const auto& c : animController->getClips()) {
                                    if (ImGui::Selectable(c.name.c_str(), ch.clipName == c.name)) ch.clipName = c.name;
                                }
                            }
                            ImGui::EndCombo();
                        }
                        ImGui::SameLine(0.0f, 3.0f);
                        ImGui::SetNextItemWidth(42.0f);
                        ImGui::DragFloat("##B2X", &ch.posX, 0.05f, -5.0f, 5.0f, "%.1f");
                        ImGui::SameLine(0.0f, 3.0f);
                        ImGui::SetNextItemWidth(42.0f);
                        ImGui::DragFloat("##B2Y", &ch.posY, 0.05f, -5.0f, 5.0f, "%.1f");
                        ImGui::SameLine(0.0f, 3.0f);
                        if (ImGui::SmallButton("x")) delChild = bi;
                        ImGui::PopID();
                    }
                    if (delChild >= 0) selSt->blendTree2D.children.erase(selSt->blendTree2D.children.begin() + delChild);
                    if (UI::OutlineButton("+ Add 2D Sample", ImVec2(-FLT_MIN, 22.0f), false)) {
                        selSt->blendTree2D.children.push_back({ selSt->clipName, 0.0f, 0.0f, 1.0f });
                    }
                }
                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                if (UI::OutlineButton("Make Transition ->", ImVec2(-FLT_MIN, 24.0f), m_makingTransFromId == selSt->id)) {
                    m_makingTransFromId = selSt->id;
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (UI::SecondaryButton("Set as Default State", ImVec2(-FLT_MIN, 24.0f))) {
                    ctrl.defaultStateId = selSt->id;
                    ctrl.activeStateId  = selSt->id;
                }
                ImGui::Dummy(ImVec2(0.0f, 3.0f));
                if (UI::DangerButton("Delete State", ImVec2(-FLT_MIN, 24.0f))) {
                    uint32_t delId = selSt->id;
                    ctrl.deleteState(delId);
                    m_selectedStateId = ctrl.defaultStateId;
                }
            }
            UI::ComponentCardEnd();
        } else if (auto* selTr = ctrl.findTransition(m_selectedTransId)) {
            if (UI::ComponentCardBegin("ASMTrInsp", UI::Icons::Graph, "Transition Inspector", nullptr, nullptr, true)) {
                const auto* fSt = ctrl.findState(selTr->fromStateId);
                const auto* tSt = ctrl.findState(selTr->toStateId);
                ImGui::TextColored(C::GoldHover, "%s  ->  %s",
                    fSt ? fSt->name.c_str() : "?", tSt ? tSt->name.c_str() : "?");
                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                if (UI::BeginPropertyTable("##TrInspTbl")) {
                    UI::PropertyRow("Blend Time");
                    UI::GoldSliderFloat("TrBld", &selTr->blendDuration, 0.0f, 1.5f, "%.2f s");

                    UI::PropertyRow("Has Exit Time");
                    UI::ToggleSwitch("##TrExT", &selTr->hasExitTime);

                    if (selTr->hasExitTime) {
                        UI::PropertyRow("Exit Time");
                        UI::GoldSliderFloat("TrExV", &selTr->exitTime, 0.05f, 1.0f, "%.2f");
                    }
                    UI::EndPropertyTable();
                }

                // 3 Blend Curve Cards
                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                float cw = std::max(44.0f, (ImGui::GetContentRegionAvail().x - 10.0f) / 3.0f);
                bool c0 = false, c1 = false, c2 = false;
                DrawBlendCurveCard("BC0", 0, selTr->curveType == 0, cw, 28.0f, c0); ImGui::SameLine(0.0f, 5.0f);
                DrawBlendCurveCard("BC1", 1, selTr->curveType == 1, cw, 28.0f, c1); ImGui::SameLine(0.0f, 5.0f);
                DrawBlendCurveCard("BC2", 2, selTr->curveType == 2, cw, 28.0f, c2);
                if (c0) selTr->curveType = 0;
                if (c1) selTr->curveType = 1;
                if (c2) selTr->curveType = 2;

                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                ImGui::TextColored(C::GoldPrimary, "Conditions (%zu)", selTr->conditions.size());
                ImGui::Separator();

                int delCondIdx = -1;
                for (int ci = 0; ci < static_cast<int>(selTr->conditions.size()); ++ci) {
                    auto& cond = selTr->conditions[ci];
                    ImGui::PushID(ci + 30000);

                    // Parameter Combo
                    ImGui::PushItemWidth(92.0f);
                    if (ImGui::BeginCombo("##CP", cond.paramName.empty() ? "(Param)" : cond.paramName.c_str())) {
                        for (const auto& p : ctrl.parameters) {
                            if (ImGui::Selectable(p.name.c_str(), cond.paramName == p.name)) {
                                cond.paramName = p.name;
                                if (p.type == AnimatorParamType::Bool || p.type == AnimatorParamType::Trigger) {
                                    cond.op = AnimatorCompareOp::IfTrue;
                                } else if (cond.op == AnimatorCompareOp::IfTrue || cond.op == AnimatorCompareOp::IfFalse) {
                                    cond.op = AnimatorCompareOp::Greater;
                                }
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::PopItemWidth();

                    const auto* param = ctrl.findParameter(cond.paramName);
                    ImGui::SameLine(0.0f, 3.0f);
                    if (param && param->type == AnimatorParamType::Trigger) {
                        ImGui::TextColored(C::Success, "Fired");
                    } else if (param && param->type == AnimatorParamType::Bool) {
                        bool isT = (cond.op != AnimatorCompareOp::IfFalse);
                        if (ImGui::SmallButton(isT ? "== True" : "== False")) {
                            cond.op = isT ? AnimatorCompareOp::IfFalse : AnimatorCompareOp::IfTrue;
                        }
                    } else {
                        const char* ops[] = { ">", "<", "==", "!=" };
                        int opIdx = std::clamp(static_cast<int>(cond.op), 0, 3);
                        ImGui::PushItemWidth(42.0f);
                        if (ImGui::Combo("##COp", &opIdx, ops, 4)) cond.op = static_cast<AnimatorCompareOp>(opIdx);
                        ImGui::PopItemWidth();
                        ImGui::SameLine(0.0f, 3.0f);
                        ImGui::PushItemWidth(54.0f);
                        if (param && param->type == AnimatorParamType::Int) {
                            ImGui::DragInt("##CThI", &cond.intThreshold, 1);
                        } else {
                            ImGui::DragFloat("##CThF", &cond.threshold, 0.05f, -100.0f, 100.0f, "%.2f");
                        }
                        ImGui::PopItemWidth();
                    }
                    ImGui::SameLine(0.0f, 3.0f);
                    if (ImGui::SmallButton("x")) delCondIdx = ci;
                    ImGui::PopID();
                }
                if (delCondIdx >= 0 && delCondIdx < static_cast<int>(selTr->conditions.size())) {
                    selTr->conditions.erase(selTr->conditions.begin() + delCondIdx);
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));
                ImGui::BeginDisabled(ctrl.parameters.empty());
                if (UI::OutlineButton("+ Add Condition", ImVec2(-FLT_MIN, 22.0f), false)) {
                    AnimatorCondition nc{};
                    nc.paramName = ctrl.parameters.front().name;
                    nc.op = (ctrl.parameters.front().type == AnimatorParamType::Bool ||
                             ctrl.parameters.front().type == AnimatorParamType::Trigger)
                                ? AnimatorCompareOp::IfTrue
                                : AnimatorCompareOp::Greater;
                    nc.threshold = 0.5f;
                    selTr->conditions.push_back(std::move(nc));
                }
                ImGui::EndDisabled();

                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                if (UI::DangerButton("Delete Transition", ImVec2(-FLT_MIN, 24.0f))) {
                    uint32_t delId = selTr->id;
                    ctrl.deleteTransition(delId);
                    m_selectedTransId = 0;
                }
            }
            UI::ComponentCardEnd();
        } else {
            ImGui::TextColored(C::TextMuted, "Click any State node or Transition arrow on the canvas to inspect and customize it.");
        }

        // [FIX-57] Animation Layers & Avatar Masks Card (Multi-Layer Override / Additive Blending)
        if (UI::ComponentCardBegin("ASMLayersCard", UI::Icons::Layers, "Layers & Avatar Masks", nullptr, nullptr, !ctrl.layers.empty())) {
            int delLayer = -1;
            for (int li = 0; li < static_cast<int>(ctrl.layers.size()); ++li) {
                auto& lay = ctrl.layers[static_cast<size_t>(li)];
                ImGui::PushID(4500 + li);
                ImGui::TextColored(C::GoldHover, "Layer %d: %s", li + 1, lay.name.c_str());
                ImGui::SameLine(std::max(120.0f, ImGui::GetContentRegionAvail().x - 18.0f));
                if (ImGui::SmallButton("x")) delLayer = li;
                UI::GoldSliderFloat("##LayW", &lay.weight, 0.0f, 1.0f, "Weight %.2f");
                ImGui::Checkbox("Additive Blend", &lay.additive);
                ImGui::SetNextItemWidth(-FLT_MIN);
                const char* lcLbl = lay.clipName.empty() ? "(Layer Clip)" : lay.clipName.c_str();
                if (ImGui::BeginCombo("##LayClip", lcLbl)) {
                    if (animController) {
                        for (const auto& c : animController->getClips()) {
                            if (ImGui::Selectable(c.name.c_str(), lay.clipName == c.name)) lay.clipName = c.name;
                        }
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::SmallButton("Full"))  lay.mask = Cogent::Animation::AvatarMask::FullBody();
                ImGui::SameLine();
                if (ImGui::SmallButton("Upper")) lay.mask = Cogent::Animation::AvatarMask::UpperBodyOnly();
                ImGui::SameLine();
                if (ImGui::SmallButton("Lower")) lay.mask = Cogent::Animation::AvatarMask::LowerBodyOnly();
                ImGui::Checkbox("Hips", &lay.mask.enableHipsRoot); ImGui::SameLine();
                ImGui::Checkbox("Legs", &lay.mask.enableLowerBody); ImGui::SameLine();
                ImGui::Checkbox("Spine", &lay.mask.enableSpineChest);
                ImGui::Checkbox("Head", &lay.mask.enableHead); ImGui::SameLine();
                ImGui::Checkbox("L-Arm", &lay.mask.enableLeftArm); ImGui::SameLine();
                ImGui::Checkbox("R-Arm", &lay.mask.enableRightArm);
                ImGui::Separator();
                ImGui::PopID();
            }
            if (delLayer >= 0) ctrl.layers.erase(ctrl.layers.begin() + delLayer);
            if (UI::OutlineButton("+ Add Masked Layer", ImVec2(-FLT_MIN, 22.0f), false)) {
                Cogent::Animation::AnimatorLayer nl{};
                nl.name   = "Layer_" + std::to_string(ctrl.layers.size() + 1);
                nl.weight = 1.0f;
                nl.mask   = Cogent::Animation::AvatarMask::UpperBodyOnly();
                ctrl.layers.push_back(std::move(nl));
            }
        }
        UI::ComponentCardEnd();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // =========================================================================
    // 4. BOTTOM TRANSPORT BAR
    // =========================================================================
    ImGui::SetCursorPos(ImVec2(0.0f, topBarH + bodyH));
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##ASMBottom", ImVec2(totalW, bottomBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        ImVec2 bMin = ImGui::GetWindowPos();
        bdl->AddLine(bMin, ImVec2(bMin.x + totalW, bMin.y), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 5.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5.0f, 0.0f));
        if (UI::PrimaryButton(m_isPlaying ? UI::Icons::Pause : UI::Icons::Play, ImVec2(32.0f, 22.0f))) {
            m_isPlaying = !m_isPlaying;
        }
        ImGui::SameLine();
        if (UI::SecondaryButton("Reset Default", ImVec2(92.0f, 22.0f))) {
            ctrl.activeStateId       = ctrl.defaultStateId;
            ctrl.stateElapsedSec     = 0.0f;
            ctrl.stateNormalizedTime = 0.0f;
        }
        ImGui::SameLine(0.0f, 12.0f);
        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(C::TextSecondary, "Preview Speed");
        ImGui::SameLine();
        ImGui::PushItemWidth(76.0f);
        UI::GoldSliderFloat("##ASMSpd", &m_playSpeed, 0.1f, 2.5f, "%.2fx");
        ImGui::PopItemWidth();

        ImGui::SameLine(0.0f, 14.0f);
        ImGui::TextColored(C::TextMuted, "States: %zu | Params: %zu | Transitions: %zu",
                           ctrl.states.size(), ctrl.parameters.size(), ctrl.transitions.size());
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    if (embedded) ImGui::EndChild();
    else ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
