#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "AnimationPanel.hpp"
#include "AudioPanel.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Platform/NativeFileDialog.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

using namespace Cogent::Animation;

namespace {

ImU32 LinearPropertyBadgeColor(AnimPropertyType p) {
    namespace C = Cogent::UI::Colors;
    switch (p) {
        case AnimPropertyType::Position:       return C::ToU32(C::Hex(0xE74C3C));
        case AnimPropertyType::Rotation:       return C::ToU32(C::Hex(0x2ECC71));
        case AnimPropertyType::Scale:          return C::ToU32(C::Hex(0x38BDF8));
        case AnimPropertyType::Color:          return C::ToU32(C::GoldPrimary);
        case AnimPropertyType::Emissive:       return C::ToU32(C::Hex(0xF59E0B));
        case AnimPropertyType::LightIntensity: return C::ToU32(C::GoldHover);
        case AnimPropertyType::CameraPosition:
        case AnimPropertyType::CameraFOV:      return C::ToU32(C::Hex(0xA78BFA));
        default:                               return C::ToU32(C::TextMuted);
    }
}

void DrawGoldDiamond(ImDrawList* dl, const ImVec2& c, float r, ImU32 fillCol, ImU32 borderCol, bool glow = false) {
    namespace C = Cogent::UI::Colors;
    if (glow) {
        ImVec2 gpts[4] = {
            ImVec2(c.x, c.y - r - 3.0f),
            ImVec2(c.x + r + 3.0f, c.y),
            ImVec2(c.x, c.y + r + 3.0f),
            ImVec2(c.x - r - 3.0f, c.y)
        };
        dl->AddConvexPolyFilled(gpts, 4, C::ToU32(C::Hex(0xD4AF37, 0.28f)));
    }
    ImVec2 pts[4] = {
        ImVec2(c.x, c.y - r),
        ImVec2(c.x + r, c.y),
        ImVec2(c.x, c.y + r),
        ImVec2(c.x - r, c.y)
    };
    dl->AddConvexPolyFilled(pts, 4, fillCol);
    dl->AddPolyline(pts, 4, borderCol, ImDrawFlags_Closed, 1.25f);
}

void FormatTimecode(float seconds, float fps, char* outBuf, size_t outSz) {
    float safeT = std::max(0.0f, seconds);
    int totalSec = static_cast<int>(std::floor(safeT));
    int hrs  = totalSec / 3600;
    int mins = (totalSec % 3600) / 60;
    int secs = totalSec % 60;
    int frms = static_cast<int>(std::floor((safeT - static_cast<float>(totalSec)) * std::max(1.0f, fps)));
    snprintf(outBuf, outSz, "%02d:%02d:%02d:%02d", hrs, mins, secs, frms);
}

float VolumeToDb(float linearVol) {
    if (linearVol <= 0.0005f) return -99.0f;
    return 20.0f * std::log10(linearVol);
}

} // anonymous namespace

// ============================================================================
// ANIMATION TIMELINE (Ref #6 — Gold Timecode Pill, Gold Diamonds, Playhead)
// ============================================================================
void AnimationPanel::RenderImGui(
    AnimationController& controller,
    std::vector<GameObject>& gameObjects,
    int selectedIndex,
    ObjectPushConstant& selectedObject,
    Camera& camera,
    bool isGamePlaying,
    bool embedded
) {
    namespace UI = Cogent::UI;
    namespace C  = Cogent::UI::Colors;
    namespace Theme = Cogent::Editor::Theme;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(embedded ? ImGuiCol_ChildBg : ImGuiCol_WindowBg, C::BgCanvas);
    bool opened = embedded
        ? ImGui::BeginChild("##AnimTimelineEmbedded", ImVec2(0.0f, 0.0f), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)
        : ImGui::Begin("Animation Timeline", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    if (!opened) {
        if (embedded) ImGui::EndChild();
        else ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    AnimationClip& clip = controller.getActiveClip();
    const float topBarH = 38.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    auto syncSelectedObj = [&]() {
        if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            selectedObject = gameObjects[selectedIndex].getPushConstant();
        }
    };

    // --- 1. TOP TRANSPORT BAR WITH METALLIC GOLD TIMECODE PILL ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##AnimTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 7.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));
        const float btnH = 24.0f;
        const bool compactBar = (totalW < 880.0f);

        // Transport Controls (Ref #6 Left + Fix-16 Trim-Aware Transport)
        if (controller.isPlaying) {
            if (UI::PrimaryButton(UI::Icons::Pause, ImVec2(32.0f, btnH))) controller.isPlaying = false;
        } else {
            if (UI::PrimaryButton(UI::Icons::Play, ImVec2(32.0f, btnH))) {
                float tStart = clip.getEffectiveStart();
                float tEnd   = clip.getEffectiveEnd();
                if (controller.currentTime < tStart || controller.currentTime >= tEnd - 0.005f) {
                    controller.setTime(tStart);
                }
                controller.isPlaying = true;
            }
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Play / Pause Animation (within Trim Range)");

        ImGui::SameLine();
        if (UI::OutlineButton(UI::Icons::Refresh, ImVec2(28.0f, btnH), clip.loop)) clip.loop = !clip.loop;
        if (ImGui::IsItemHovered()) ImGui::SetTooltip(clip.loop ? "Loop Time: ON" : "Loop Time: OFF (Stop at Trim Out)");

        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::StepPrev, ImVec2(28.0f, btnH))) {
            float tStart = clip.getEffectiveStart();
            controller.setTime(tStart);
            controller.evaluateAtTime(tStart, gameObjects, camera);
            syncSelectedObj();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Jump to Trim Start");

        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::Stop, ImVec2(28.0f, btnH))) {
            controller.stopPlayback();
            controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
            syncSelectedObj();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Stop & Reset to Trim Start");

        ImGui::SameLine();
        if (UI::SecondaryButton(UI::Icons::StepNext, ImVec2(28.0f, btnH))) {
            float step = 1.0f / std::max(1.0f, clip.fps);
            controller.setTime(std::min(clip.getEffectiveEnd(), controller.currentTime + step));
            controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
            syncSelectedObj();
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Step Forward 1 Frame");

        // Record Keyframe Crimson Button (Ref #6 red dot)
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, C::Hex(0xE74C3C, 0.22f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C::Hex(0xE74C3C, 0.42f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, C::Danger);
        ImGui::PushStyleColor(ImGuiCol_Border, C::Danger);
        ImGui::PushStyleColor(ImGuiCol_Text, C::Danger);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameBorderSize, 1.0f);
        if (ImGui::Button("O##RecKey", ImVec2(26.0f, btnH))) {
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                int cnt = controller.recordActorTransformAndColor(
                    gameObjects[selectedIndex], controller.currentTime,
                    true, true, true, false,
                    static_cast<KeyInterpMode>(_defaultInterpIdx));
                if (onNotify) onNotify("Keyframe Recorded", gameObjects[selectedIndex].name + " (" + std::to_string(cnt) + " tracks)", 0);
            } else if (onNotify) {
                onNotify("No Actor Selected", "Select an actor in Hierarchy or Viewport first", 2);
            }
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(5);
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Record Keyframe for Selected Actor (K)");

        // Clip Selector
        ImGui::SameLine(0.0f, 8.0f);
        ImGui::PushItemWidth(compactBar ? 96.0f : 126.0f);
        if (ImGui::BeginCombo("##ClipSel", clip.name.c_str())) {
            auto& allClips = controller.getClips();
            for (int ci = 0; ci < static_cast<int>(allClips.size()); ++ci) {
                bool sel = (ci == controller.getActiveClipIndex());
                if (ImGui::Selectable(allClips[ci].name.c_str(), sel)) {
                    controller.setActiveClipIndex(ci);
                }
            }
            ImGui::Separator();
            if (ImGui::Selectable("+ New Empty Clip")) {
                AnimationClip nc{};
                nc.name = "Clip_" + std::to_string(allClips.size() + 1);
                allClips.push_back(std::move(nc));
                controller.setActiveClipIndex(static_cast<int>(allClips.size()) - 1);
            }
            ImGui::EndCombo();
        }
        ImGui::PopItemWidth();

        // Mode Toggle: Dope Sheet | Curves
        ImGui::SameLine(0.0f, 6.0f);
        if (UI::OutlineButton(compactBar ? "Dope" : "Dope Sheet", ImVec2(compactBar ? 48.0f : 78.0f, btnH), !_curveMode)) _curveMode = false;
        ImGui::SameLine();
        if (UI::OutlineButton("Curves", ImVec2(56.0f, btnH), _curveMode)) _curveMode = true;

        // Centered Metallic Gold Timecode Pill (Ref #6 Signature!)
        char tcBuf[32];
        FormatTimecode(controller.currentTime, clip.fps, tcBuf, sizeof(tcBuf));
        float pillW = 94.0f;
        float curX  = ImGui::GetCursorPosX() + 8.0f;
        float centerPillX = std::max(curX, (totalW - pillW) * 0.5f);
        if (centerPillX + pillW + 170.0f < totalW) {
            ImGui::SetCursorPos(ImVec2(centerPillX, 7.0f));
        } else {
            ImGui::SameLine(0.0f, 8.0f);
        }
        {
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImVec2 p1(p0.x + pillW, p0.y + btnH);
            tdl->AddRectFilled(p0, p1, C::ToU32(C::GoldPrimary), 4.0f);
            tdl->AddRect(p0, p1, C::ToU32(C::GoldHover), 4.0f, 0, 1.0f);
            if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
            ImVec2 ts = ImGui::CalcTextSize(tcBuf);
            tdl->AddText(ImVec2(p0.x + (pillW - ts.x) * 0.5f, p0.y + (btnH - ts.y) * 0.5f),
                         C::ToU32(C::TextOnGold), tcBuf);
            if (Theme::GetFonts().mono) ImGui::PopFont();
            ImGui::Dummy(ImVec2(pillW, btnH));
        }

        // Right Utilities (FPS, Dur, Demo, Save, Load)
        float rightPackW = compactBar ? 154.0f : 272.0f;
        float rightStart = std::max(ImGui::GetCursorPosX() + 8.0f, totalW - rightPackW - 10.0f);
        if (rightStart + 120.0f <= totalW) {
            ImGui::SetCursorPos(ImVec2(rightStart, 7.0f));
            if (!compactBar) {
                ImGui::PushItemWidth(48.0f);
                int fpsIdx = (clip.fps >= 55.0f) ? 2 : ((clip.fps <= 25.0f) ? 0 : 1);
                const char* fpsOpts[] = { "24", "30", "60" };
                if (ImGui::Combo("##AnimFps", &fpsIdx, fpsOpts, 3)) {
                    clip.fps = (fpsIdx == 0) ? 24.0f : ((fpsIdx == 1) ? 30.0f : 60.0f);
                }
                ImGui::PopItemWidth();
                ImGui::SameLine();
                ImGui::PushItemWidth(48.0f);
                if (ImGui::DragFloat("##AnimDur", &clip.duration, 0.1f, 0.5f, 60.0f, "%.1fs")) {
                    clip.duration = std::clamp(clip.duration, 0.5f, 60.0f);
                }
                ImGui::PopItemWidth();
                ImGui::SameLine(0.0f, 6.0f);
            }
            if (UI::SecondaryButton("Demo", ImVec2(48.0f, btnH))) {
                controller.buildDemoShowcaseClip(gameObjects);
                controller.isPlaying = true;
                if (onNotify) onNotify("Demo Animation Created", "ShowcaseTurntable playing", 0);
            }
            ImGui::SameLine();
            if (UI::OutlineButton("Save", ImVec2(46.0f, btnH), false)) {
                std::string path = "Animations/" + clip.name + ".canim";
                bool ok = clip.saveToFile(path);
                if (onNotify) onNotify(ok ? "Animation Saved" : "Save Failed", path, ok ? 0 : 2);
            }
            ImGui::SameLine();
            if (UI::SecondaryButton("Load", ImVec2(46.0f, btnH))) {
                ImGui::OpenPopup("##AnimLoadPopup");
            }
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        if (ImGui::BeginPopup("##AnimLoadPopup")) {
            ImGui::TextColored(C::GoldPrimary, "LOAD ANIMATION (.canim)");
            ImGui::Separator();
            bool found = false;
            try {
                if (fs::exists("Animations") && fs::is_directory("Animations")) {
                    for (const auto& e : fs::directory_iterator("Animations")) {
                        if (e.is_regular_file() && e.path().extension() == ".canim") {
                            found = true;
                            std::string fn = e.path().filename().string();
                            if (ImGui::MenuItem(fn.c_str())) {
                                bool ok = clip.loadFromFile(e.path().string());
                                controller.setTime(0.0f);
                                if (onNotify) onNotify(ok ? "Animation Loaded" : "Load Failed", fn, ok ? 0 : 2);
                            }
                        }
                    }
                }
            } catch (...) {}
            if (!found) ImGui::TextColored(C::TextMuted, "(No .canim files in Animations/ yet)");
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    bool requestSaveSubClip = false;

    // --- 1B. [FIX-16] UNITY-STYLE CLIP CROP / TRIM RANGE, SPEED & SUB-CLIP BAR ---
    const float trimBarH = 28.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##AnimTrimBar", ImVec2(totalW, trimBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* bdl = ImGui::GetWindowDrawList();
        ImVec2 bMin = ImGui::GetWindowPos();
        ImVec2 bMax(bMin.x + totalW, bMin.y + trimBarH);
        bdl->AddLine(ImVec2(bMin.x, bMax.y - 1.0f), ImVec2(bMax.x, bMax.y - 1.0f), C::ToU32(C::BorderSubtle), 1.0f);

        float durSafe = std::max(0.1f, clip.duration);
        float tIn  = clip.getEffectiveStart();
        float tOut = clip.getEffectiveEnd();

        ImGui::SetCursorPos(ImVec2(10.0f, 4.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 0.0f));

        ImGui::AlignTextToFramePadding();
        ImGui::TextColored(C::GoldHover, "Trim In");
        ImGui::SameLine();
        ImGui::PushItemWidth(62.0f);
        if (ImGui::DragFloat("##TrimIn", &tIn, 0.02f, 0.0f, std::max(0.0f, tOut - 0.05f), "%.2fs")) {
            clip.trimStart = std::clamp(tIn, 0.0f, std::max(0.0f, tOut - 0.05f));
            if (controller.currentTime < clip.trimStart) {
                controller.setTime(clip.trimStart);
                if (!isGamePlaying) { controller.evaluateAtTime(controller.currentTime, gameObjects, camera); syncSelectedObj(); }
            }
        }
        ImGui::PopItemWidth();

        ImGui::SameLine();
        ImGui::TextColored(C::GoldHover, "Out");
        ImGui::SameLine();
        ImGui::PushItemWidth(62.0f);
        if (ImGui::DragFloat("##TrimOut", &tOut, 0.02f, std::min(durSafe, clip.getEffectiveStart() + 0.05f), durSafe, "%.2fs")) {
            clip.trimEnd = std::clamp(tOut, std::min(durSafe, clip.getEffectiveStart() + 0.05f), durSafe);
            if (controller.currentTime > clip.trimEnd) {
                controller.setTime(clip.trimEnd);
                if (!isGamePlaying) { controller.evaluateAtTime(controller.currentTime, gameObjects, camera); syncSelectedObj(); }
            }
        }
        ImGui::PopItemWidth();

        ImGui::SameLine();
        ImGui::TextColored(C::TextMuted, "(%.2fs)", clip.getEffectiveDuration());

        ImGui::SameLine(0.0f, 10.0f);
        ImGui::TextColored(C::TextSecondary, "Speed");
        ImGui::SameLine();
        ImGui::PushItemWidth(54.0f);
        ImGui::DragFloat("##AnimSpd", &clip.playbackSpeed, 0.02f, 0.1f, 3.0f, "%.2fx");
        clip.playbackSpeed = std::clamp(clip.playbackSpeed, 0.1f, 3.0f);
        ImGui::PopItemWidth();

        ImGui::SameLine(0.0f, 8.0f);
        if (UI::OutlineButton(clip.loop ? "Loop: ON" : "Loop: OFF", ImVec2(66.0f, 20.0f), clip.loop)) {
            clip.loop = !clip.loop;
        }

        if (clip.hasCustomTrim()) {
            ImGui::SameLine();
            if (UI::SecondaryButton("Reset Trim", ImVec2(68.0f, 20.0f))) {
                clip.trimStart = 0.0f;
                clip.trimEnd   = -1.0f;
            }
        }

        ImGui::SameLine(0.0f, 8.0f);
        if (UI::OutlineButton("Save As Sub-Clip", ImVec2(114.0f, 20.0f), clip.hasCustomTrim())) {
            requestSaveSubClip = true;
        }
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("Extract [Trim In .. Trim Out] as a standalone clip in the shared Clip Library");
        }

        // [FIX-94] Pro Animation Suite Controls: Onion Skin (3f), Euler Unwrap & Bake IK -> FK Clip
        ImGui::SameLine(0.0f, 6.0f);
        if (UI::OutlineButton(_onionSkin.enabled ? "Onion: 3f ON" : "Onion: OFF", ImVec2(82.0f, 20.0f), _onionSkin.enabled)) {
            _onionSkin.enabled = !_onionSkin.enabled;
            _onionSkin.framesBefore = 3;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Toggle 3-Frame Ghost Trail Onion Skinning around Playhead");

        ImGui::SameLine(0.0f, 4.0f);
        if (UI::SecondaryButton("Euler Unwrap", ImVec2(82.0f, 20.0f))) {
            int unwrapped = 0;
            for (auto& tr : clip.tracks) {
                if (tr.property == AnimPropertyType::Rotation && tr.keyframes.size() >= 2) {
                    Cogent::Animation::EulerFilter::UnwrapRotationTrack(tr);
                    unwrapped++;
                }
            }
            if (onNotify) onNotify("Euler Discontinuity Filter",
                "Unwrapped " + std::to_string(unwrapped) + " rotation track(s) (gimbal jumps eliminated)", 0);
        }

        ImGui::SameLine(0.0f, 4.0f);
        if (UI::OutlineButton("Bake IK to Clip", ImVec2(92.0f, 20.0f), false)) {
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                gameObjects[selectedIndex].skeleton.bones.size() >= 3) {
                const auto& actor = gameObjects[selectedIndex];
                const auto& av = actor.skeleton.humanoidAvatar;
                int rB = av.getBone(HumanoidBoneSlot::RightUpperArm);
                int mB = av.getBone(HumanoidBoneSlot::RightLowerArm);
                int tB = av.getBone(HumanoidBoneSlot::RightHand);
                if (rB < 0 || mB < 0 || tB < 0) { rB = 0; mB = 1; tB = 2; }
                const glm::vec3 baseTgt = actor.skeleton.ikConfig.rightHandTarget;
                const glm::vec3 pole    = actor.skeleton.ikConfig.rightHandPole;
                auto baked = Cogent::Animation::AnimationBaker::BakeTwoBoneIKToClip(
                    actor, rB, mB, tB,
                    [baseTgt](float t) { return baseTgt + glm::vec3(0.0f, 0.0f, std::sin(t * 3.14159f) * 0.25f); },
                    pole, 1.0f, clip.fps, actor.name + "_BakedIK");
                controller.getClips().push_back(std::move(baked));
                controller.setActiveClipIndex(static_cast<int>(controller.getClips().size()) - 1);
                if (onNotify) onNotify("IK -> FK Bake Complete", "Baked Two-Bone IK trajectory into standalone FK clip!", 0);
            } else if (onNotify) {
                onNotify("Bake IK Requires Rigged Actor", "Select a rigged character with >= 3 bones first.", 2);
            }
        }

        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    AnimationClip& activeClip = controller.getActiveClip();

    const float bodyH  = std::max(60.0f, totalH - topBarH - trimBarH);
    const float leftW  = std::clamp(totalW * 0.22f, 168.0f, 240.0f);
    const float rightW = std::max(100.0f, totalW - leftW);
    const float rulerH = 26.0f;
    const float rowH   = 28.0f;

    // --- 2. LEFT PANE: TRACK LIST WITH EYE / DELETE & + ADD TRACK ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##AnimTracks", ImVec2(leftW, bodyH), true, ImGuiWindowFlags_NoScrollbar);
    {
        ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
        if (UI::OutlineButton("+ Track", ImVec2(70.0f, 20.0f), false)) {
            ImGui::OpenPopup("##AddTrackPopup");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (UI::SecondaryButton("+ Cam", ImVec2(52.0f, 20.0f))) {
            controller.recordCameraKey(camera, controller.currentTime, static_cast<KeyInterpMode>(_defaultInterpIdx));
            if (onNotify) onNotify("Camera Key Recorded", "Position & FOV captured", 0);
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        if (ImGui::BeginPopup("##AddTrackPopup")) {
            bool hasActor = (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()));
            if (hasActor) {
                const auto& a = gameObjects[selectedIndex];
                ImGui::TextColored(C::GoldPrimary, "ACTOR: %s", a.name.c_str());
                ImGui::Separator();
                auto addActorTr = [&](AnimPropertyType pt, const char* lbl) {
                    if (ImGui::MenuItem(lbl)) {
                        auto& tr = clip.getOrCreateTrack(a.uuid, a.name, pt);
                        if (tr.keyframes.empty()) {
                            glm::vec4 defVal(0.0f);
                            if (pt == AnimPropertyType::Position) defVal = glm::vec4(glm::vec3(a.model[3]), 1.0f);
                            else if (pt == AnimPropertyType::Scale) defVal = glm::vec4(1.0f);
                            else if (pt == AnimPropertyType::Color) defVal = a.color;
                            else if (pt == AnimPropertyType::Emissive) defVal = glm::vec4(a.emissive, 0, 0, 0);
                            else if (pt == AnimPropertyType::LightIntensity) defVal = glm::vec4(a.lightIntensity, 0, 0, 0);
                            tr.setOrInsertKeyframe(controller.currentTime, defVal, static_cast<KeyInterpMode>(_defaultInterpIdx));
                        }
                    }
                };
                addActorTr(AnimPropertyType::Position,       "Position (XYZ)");
                addActorTr(AnimPropertyType::Rotation,       "Rotation (Euler)");
                addActorTr(AnimPropertyType::Scale,          "Scale (XYZ)");
                addActorTr(AnimPropertyType::Color,          "Material Color");
                addActorTr(AnimPropertyType::Emissive,       "Emissive Strength");
                addActorTr(AnimPropertyType::LightIntensity, "Light Intensity");
                ImGui::Separator();
            }
            ImGui::TextColored(C::GoldPrimary, "CAMERA");
            if (ImGui::MenuItem("Camera Position")) {
                auto& tr = clip.getOrCreateTrack(0, "Main Camera", AnimPropertyType::CameraPosition);
                if (tr.keyframes.empty()) tr.setOrInsertKeyframe(controller.currentTime, glm::vec4(camera.position, 1.0f));
            }
            if (ImGui::MenuItem("Camera FOV")) {
                auto& tr = clip.getOrCreateTrack(0, "Main Camera", AnimPropertyType::CameraFOV);
                if (tr.keyframes.empty()) tr.setOrInsertKeyframe(controller.currentTime, glm::vec4(camera.fovDegrees, 0, 0, 0));
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

        ImGui::SetCursorPosY(rulerH);
        ImGui::Separator();

        int deleteTrackIdx = -1;
        for (int ti = 0; ti < static_cast<int>(clip.tracks.size()); ++ti) {
            auto& tr = clip.tracks[ti];
            ImGui::PushID(ti);
            bool sel = (_selectedTrackIdx == ti);
            ImVec2 rowMin = ImGui::GetCursorScreenPos();
            ImVec2 rowMax(rowMin.x + leftW, rowMin.y + rowH);
            ImDrawList* ldl = ImGui::GetWindowDrawList();

            if (sel) {
                ldl->AddRectFilled(rowMin, rowMax, C::ToU32(C::GoldSubtle));
                ldl->AddRectFilled(rowMin, ImVec2(rowMin.x + 2.5f, rowMax.y), C::ToU32(C::GoldPrimary));
            } else if (ti % 2 == 1) {
                ldl->AddRectFilled(rowMin, rowMax, C::ToU32(C::SurfaceL2));
            }
            ldl->AddLine(ImVec2(rowMin.x, rowMax.y), ImVec2(rowMax.x, rowMax.y), C::ToU32(C::BorderSubtle), 1.0f);

            ImU32 pCol = LinearPropertyBadgeColor(tr.property);
            ImVec2 tagMin(rowMin.x + 7.0f, rowMin.y + 5.0f);
            ImVec2 tagMax(tagMin.x + 32.0f, rowMin.y + rowH - 5.0f);
            ldl->AddRectFilled(tagMin, tagMax, pCol, 3.0f);
            ldl->AddText(ImVec2(tagMin.x + 4.0f, tagMin.y + 2.0f), C::ToU32(C::TextOnGold), AnimPropertyTag(tr.property));

            ImGui::SetCursorScreenPos(ImVec2(tagMax.x + 6.0f, rowMin.y + 5.0f));
            std::string label = tr.actorName + " (" + std::to_string(tr.keyframes.size()) + ")";
            if (ImGui::Selectable((label + "##TrSel").c_str(), sel, 0, ImVec2(std::max(40.0f, leftW - 92.0f), rowH - 6.0f))) {
                _selectedTrackIdx = ti;
                _selectedKeyIdx = -1;
            }

            // Eye Visibility/Mute Toggle + Delete (Ref #6)
            ImGui::SetCursorScreenPos(ImVec2(rowMax.x - 46.0f, rowMin.y + 4.0f));
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, C::HoverNeutral);
            ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0, 0, 0, 0));
            ImGui::PushStyleColor(ImGuiCol_Text, tr.muted ? C::Danger : C::TextSecondary);
            if (ImGui::Button(UI::Icons::Eye, ImVec2(20.0f, 20.0f))) tr.muted = !tr.muted;
            ImGui::PopStyleColor();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip(tr.muted ? "Track Muted (Click to Enable)" : "Track Active (Click to Mute)");
            ImGui::SameLine(0.0f, 2.0f);
            ImGui::PushStyleColor(ImGuiCol_Text, C::TextMuted);
            if (ImGui::Button(UI::Icons::Close, ImVec2(20.0f, 20.0f))) deleteTrackIdx = ti;
            ImGui::PopStyleColor(4);

            ImGui::SetCursorScreenPos(ImVec2(rowMin.x, rowMax.y));
            ImGui::Dummy(ImVec2(1.0f, 0.0f));
            ImGui::PopID();
        }
        if (deleteTrackIdx >= 0 && deleteTrackIdx < static_cast<int>(clip.tracks.size())) {
            clip.tracks.erase(clip.tracks.begin() + deleteTrackIdx);
            if (_selectedTrackIdx >= static_cast<int>(clip.tracks.size())) _selectedTrackIdx = static_cast<int>(clip.tracks.size()) - 1;
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // --- 3. RIGHT PANE: TIMECODE RULER + GOLD DIAMOND DOPE SHEET / CURVE EDITOR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##AnimTimeline", ImVec2(rightW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 tlMin = ImGui::GetCursorScreenPos();
        ImVec2 tlSz  = ImGui::GetContentRegionAvail();
        tlSz.x = std::max(60.0f, tlSz.x);
        tlSz.y = std::max(40.0f, tlSz.y);
        ImVec2 tlMax(tlMin.x + tlSz.x, tlMin.y + tlSz.y);

        const float padL = 16.0f;
        const float padR = 16.0f;
        const float usableW = std::max(20.0f, tlSz.x - padL - padR);
        const float dur = std::max(0.1f, clip.duration);

        auto timeToX = [&](float t) -> float {
            return tlMin.x + padL + (std::clamp(t, 0.0f, dur) / dur) * usableW;
        };
        auto xToTime = [&](float x) -> float {
            float norm = std::clamp((x - (tlMin.x + padL)) / usableW, 0.0f, 1.0f);
            float t = norm * dur;
            if (!ImGui::GetIO().KeyAlt && clip.fps > 0.0f) {
                t = std::round(t * clip.fps) / clip.fps;
            }
            return std::clamp(t, 0.0f, dur);
        };

        dl->PushClipRect(tlMin, tlMax, true);
        dl->AddRectFilled(tlMin, tlMax, C::ToU32(C::BgCanvas));

        // Timecode Ruler
        ImVec2 rulerMax(tlMax.x, tlMin.y + rulerH);
        dl->AddRectFilled(tlMin, rulerMax, C::ToU32(C::SurfaceL1));
        dl->AddLine(ImVec2(tlMin.x, rulerMax.y), ImVec2(tlMax.x, rulerMax.y), C::ToU32(C::BorderDefault), 1.0f);

        int numMajor = std::max(2, static_cast<int>(std::ceil(dur)));
        float majorStep = (numMajor > 12) ? 2.0f : ((numMajor > 6) ? 1.0f : 0.5f);
        float minorStep = majorStep * 0.25f;

        for (float t = 0.0f; t <= dur + 0.001f; t += minorStep) {
            float x = timeToX(t);
            dl->AddLine(ImVec2(x, rulerMax.y - 5.0f), ImVec2(x, rulerMax.y), C::ToU32(C::BorderDefault), 1.0f);
        }
        for (float t = 0.0f; t <= dur + 0.001f; t += majorStep) {
            float x = timeToX(t);
            dl->AddLine(ImVec2(x, tlMin.y + 13.0f), ImVec2(x, rulerMax.y), C::ToU32(C::TextMuted), 1.0f);
            dl->AddLine(ImVec2(x, rulerMax.y), ImVec2(x, tlMax.y), C::ToU32(C::BorderSubtle), 1.0f);
            char lbl[24];
            FormatTimecode(t, clip.fps, lbl, sizeof(lbl));
            dl->AddText(ImVec2(x + 4.0f, tlMin.y + 3.0f), C::ToU32(C::TextSecondary), lbl);
        }

        // [FIX-16] Unity-Style Active Trim Range Bar & Draggable Trim In/Out Handles on Ruler
        const float effStart = activeClip.getEffectiveStart();
        const float effEnd   = activeClip.getEffectiveEnd();
        const float xTrimIn  = timeToX(effStart);
        const float xTrimOut = timeToX(effEnd);

        // Highlight active playable range along top of ruler
        dl->AddRectFilled(ImVec2(xTrimIn, tlMin.y), ImVec2(xTrimOut, tlMin.y + 4.0f),
                          C::ToU32(activeClip.hasCustomTrim() ? C::Success : C::GoldPrimary));

        // Ruler Scrubbing + Trim Handle Dragging (Trim handles take priority over playhead scrub)
        ImVec2 mp = ImGui::GetMousePos();
        bool hoveredTimeline = ImGui::IsWindowHovered();
        bool overRuler = hoveredTimeline && (mp.y >= tlMin.y && mp.y <= rulerMax.y && mp.x >= tlMin.x && mp.x <= tlMax.x);
        bool overTrimIn  = overRuler && (std::abs(mp.x - xTrimIn) <= 7.0f);
        bool overTrimOut = overRuler && !overTrimIn && (std::abs(mp.x - xTrimOut) <= 7.0f);

        if (overTrimIn || overTrimOut || _draggingTrimIn || _draggingTrimOut) {
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
        }
        if (overTrimIn && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _draggingTrimIn = true;
            controller.isPlaying = false;
        } else if (overTrimOut && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _draggingTrimOut = true;
            controller.isPlaying = false;
        } else if (overRuler && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _draggingPlayhead = true;
            controller.isPlaying = false;
        }

        if (_draggingTrimIn) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                float newIn = std::clamp(xToTime(mp.x), 0.0f, std::max(0.0f, effEnd - 0.05f));
                activeClip.trimStart = newIn;
                controller.setTime(newIn);
                if (!isGamePlaying) {
                    controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
                    syncSelectedObj();
                }
            } else {
                _draggingTrimIn = false;
            }
        }
        if (_draggingTrimOut) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                float newOut = std::clamp(xToTime(mp.x), std::min(dur, effStart + 0.05f), dur);
                activeClip.trimEnd = (newOut >= dur - 0.005f) ? -1.0f : newOut;
                controller.setTime(newOut);
                if (!isGamePlaying) {
                    controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
                    syncSelectedObj();
                }
            } else {
                _draggingTrimOut = false;
            }
        }
        if (_draggingPlayhead) {
            if (ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                controller.setTime(xToTime(mp.x));
                if (!isGamePlaying) {
                    controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
                    syncSelectedObj();
                }
            } else {
                _draggingPlayhead = false;
            }
        }

        ImVec2 areaMin(tlMin.x, rulerMax.y + 1.0f);
        ImVec2 areaMax(tlMax.x, tlMax.y);

        if (!_curveMode) {
            // ======================== DOPE SHEET ========================
            for (int ti = 0; ti < static_cast<int>(clip.tracks.size()); ++ti) {
                auto& tr = clip.tracks[ti];
                float y0 = areaMin.y + static_cast<float>(ti) * rowH;
                float y1 = y0 + rowH;
                if (y0 > areaMax.y) break;

                if (ti == _selectedTrackIdx) {
                    dl->AddRectFilled(ImVec2(areaMin.x, y0), ImVec2(areaMax.x, y1), C::ToU32(C::GoldSubtle));
                } else if (ti % 2 == 1) {
                    dl->AddRectFilled(ImVec2(areaMin.x, y0), ImVec2(areaMax.x, y1), C::ToU32(C::SurfaceL1));
                }
                dl->AddLine(ImVec2(areaMin.x, y1), ImVec2(areaMax.x, y1), C::ToU32(C::BorderSubtle), 1.0f);

                if (tr.keyframes.size() >= 2) {
                    float sx0 = timeToX(tr.keyframes.front().time);
                    float sx1 = timeToX(tr.keyframes.back().time);
                    dl->AddRectFilled(ImVec2(sx0, y0 + rowH * 0.40f), ImVec2(sx1, y0 + rowH * 0.60f),
                                      C::ToU32(C::Hex(0xD4AF37, 0.22f)), 2.0f);
                }

                bool hitAnyDiamond = false;
                float cy = (y0 + y1) * 0.5f;
                for (int ki = 0; ki < static_cast<int>(tr.keyframes.size()); ++ki) {
                    auto& kf = tr.keyframes[ki];
                    float kx = timeToX(kf.time);
                    bool hov = hoveredTimeline && (std::abs(mp.x - kx) <= 8.0f && std::abs(mp.y - cy) <= 9.0f);
                    bool sel = (ti == _selectedTrackIdx && ki == _selectedKeyIdx);
                    if (hov) {
                        hitAnyDiamond = true;
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            _selectedTrackIdx = ti;
                            _selectedKeyIdx   = ki;
                            _draggingKey      = true;
                            _dragTrackIdx     = ti;
                            _dragKeyIdx       = ki;
                        }
                        if (ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                            _selectedTrackIdx = ti;
                            _selectedKeyIdx   = ki;
                            _contextTrackIdx  = ti;
                            _contextKeyIdx    = ki;
                            ImGui::OpenPopup("##KeyframeCtx");
                        }
                    }

                    ImU32 fillCol = (sel || hov) ? C::ToU32(C::GoldHover) : C::ToU32(C::GoldPrimary);
                    ImU32 bdrCol  = (sel || hov) ? C::ToU32(C::TextPrimary) : C::ToU32(C::BgCanvas);
                    DrawGoldDiamond(dl, ImVec2(kx, cy), sel ? 6.5f : 5.5f, fillCol, bdrCol, sel || hov);
                }

                if (!hitAnyDiamond && hoveredTimeline && mp.y >= y0 && mp.y <= y1 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    float tIns = xToTime(mp.x);
                    glm::vec4 curV = tr.evaluate(tIns);
                    tr.setOrInsertKeyframe(tIns, curV, static_cast<KeyInterpMode>(_defaultInterpIdx));
                    _selectedTrackIdx = ti;
                }
            }

            if (_draggingKey) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && _dragTrackIdx >= 0 && _dragTrackIdx < static_cast<int>(clip.tracks.size())) {
                    auto& tr = clip.tracks[_dragTrackIdx];
                    if (_dragKeyIdx >= 0 && _dragKeyIdx < static_cast<int>(tr.keyframes.size())) {
                        tr.keyframes[_dragKeyIdx].time = xToTime(mp.x);
                        if (!isGamePlaying) {
                            controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
                            syncSelectedObj();
                        }
                    }
                } else {
                    if (_dragTrackIdx >= 0 && _dragTrackIdx < static_cast<int>(clip.tracks.size())) {
                        clip.tracks[_dragTrackIdx].sortKeyframes();
                    }
                    _draggingKey = false;
                }
            }

            if (clip.tracks.empty()) {
                dl->AddText(ImVec2(areaMin.x + 18.0f, areaMin.y + 16.0f), C::ToU32(C::TextMuted),
                    "No tracks yet. Select an actor and click the red Record dot (or 'Demo') to create keyframe tracks.");
            }
        } else {
            // ======================== CURVE EDITOR ========================
            if (_selectedTrackIdx < 0 || _selectedTrackIdx >= static_cast<int>(clip.tracks.size())) {
                _selectedTrackIdx = clip.tracks.empty() ? -1 : 0;
            }
            if (_selectedTrackIdx >= 0 && _selectedTrackIdx < static_cast<int>(clip.tracks.size())) {
                auto& tr = clip.tracks[_selectedTrackIdx];
                int nCh = AnimPropertyChannelCount(tr.property);
                float vMin = -1.0f, vMax = 1.0f;
                if (!tr.keyframes.empty()) {
                    vMin = 1e9f; vMax = -1e9f;
                    for (const auto& kf : tr.keyframes) {
                        for (int c = 0; c < nCh; ++c) {
                            vMin = std::min(vMin, kf.value[c]);
                            vMax = std::max(vMax, kf.value[c]);
                        }
                    }
                    float span = std::max(1.0f, vMax - vMin);
                    vMin -= span * 0.25f;
                    vMax += span * 0.25f;
                }
                const float cPadY = 18.0f;
                const float cH = std::max(30.0f, (areaMax.y - areaMin.y) - cPadY * 2.0f);
                auto valToY = [&](float v) -> float {
                    return areaMax.y - cPadY - ((v - vMin) / std::max(1e-4f, vMax - vMin)) * cH;
                };
                auto yToVal = [&](float y) -> float {
                    return vMin + ((areaMax.y - cPadY - y) / cH) * (vMax - vMin);
                };

                for (int g = 0; g <= 4; ++g) {
                    float v = vMin + (static_cast<float>(g) / 4.0f) * (vMax - vMin);
                    float gy = valToY(v);
                    dl->AddLine(ImVec2(areaMin.x, gy), ImVec2(areaMax.x, gy), C::ToU32(C::BorderSubtle), 1.0f);
                    char vbuf[24];
                    snprintf(vbuf, sizeof(vbuf), "%.2f", v);
                    dl->AddText(ImVec2(areaMin.x + 4.0f, gy - 12.0f), C::ToU32(C::TextMuted), vbuf);
                }

                const ImU32 chCols[3] = {
                    C::ToU32(C::Danger),
                    C::ToU32(C::Success),
                    C::ToU32(C::InfoCyan)
                };
                constexpr int SAMPLES = 120;
                for (int c = 0; c < nCh; ++c) {
                    ImU32 col = (nCh == 1) ? C::ToU32(C::GoldPrimary) : chCols[c];
                    ImVec2 prevPt;
                    for (int s = 0; s <= SAMPLES; ++s) {
                        float st = (static_cast<float>(s) / static_cast<float>(SAMPLES)) * dur;
                        glm::vec4 sv = tr.evaluate(st);
                        ImVec2 pt(timeToX(st), valToY(sv[c]));
                        if (s > 0) dl->AddLine(prevPt, pt, col, 2.0f);
                        prevPt = pt;
                    }
                    for (int ki = 0; ki < static_cast<int>(tr.keyframes.size()); ++ki) {
                        auto& kf = tr.keyframes[ki];
                        ImVec2 pt(timeToX(kf.time), valToY(kf.value[c]));
                        bool hov = hoveredTimeline && (std::abs(mp.x - pt.x) <= 7.0f && std::abs(mp.y - pt.y) <= 7.0f);
                        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                            _selectedKeyIdx   = ki;
                            _selectedChannel  = c;
                            _draggingKey      = true;
                            _dragTrackIdx     = _selectedTrackIdx;
                            _dragKeyIdx       = ki;
                            _dragCurveChannel = c;
                        }
                        if (hov && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
                            _contextTrackIdx = _selectedTrackIdx;
                            _contextKeyIdx   = ki;
                            ImGui::OpenPopup("##KeyframeCtx");
                        }
                        dl->AddCircleFilled(pt, hov ? 5.5f : 4.2f, col, 14);
                        dl->AddCircle(pt, hov ? 5.5f : 4.2f, C::ToU32(C::BgCanvas), 14, 1.3f);
                        // [FIX-94] Draw Bezier tangent handle bars on CubicBezier keyframes
                        if (kf.interp == KeyInterpMode::CubicBezier) {
                            const float hDx = 24.0f;
                            ImVec2 outPt(pt.x + hDx, pt.y - kf.outTangent * 18.0f);
                            ImVec2 inPt (pt.x - hDx, pt.y + kf.inTangent  * 18.0f);
                            dl->AddLine(inPt, outPt, C::ToU32(C::GoldHover), 1.1f);
                            dl->AddCircleFilled(outPt, 3.0f, C::ToU32(C::GoldPrimary), 10);
                            dl->AddCircleFilled(inPt,  3.0f, C::ToU32(C::GoldPrimary), 10);
                        }
                    }
                }
                // [FIX-94] Render Onion Skin ghost markers around playhead when enabled
                if (_onionSkin.enabled) {
                    const auto ghosts = Cogent::Animation::OnionSkinSampler::BuildGhostSchedule(
                        controller.currentTime, clip.fps, clip.getEffectiveStart(), clip.getEffectiveEnd(), _onionSkin);
                    for (const auto& g : ghosts) {
                        const float gx = timeToX(g.timeSec);
                        const ImU32 gCol = C::ToU32(ImVec4(g.tint.r, g.tint.g, g.tint.b, g.alpha));
                        dl->AddLine(ImVec2(gx, areaMin.y), ImVec2(gx, areaMax.y), gCol, 1.5f);
                    }
                }
                if (_draggingKey && _dragCurveChannel >= 0) {
                    if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && _dragKeyIdx >= 0 && _dragKeyIdx < static_cast<int>(tr.keyframes.size())) {
                        tr.keyframes[_dragKeyIdx].time = xToTime(mp.x);
                        tr.keyframes[_dragKeyIdx].value[_dragCurveChannel] = yToVal(mp.y);
                        if (!isGamePlaying) {
                            controller.evaluateAtTime(controller.currentTime, gameObjects, camera);
                            syncSelectedObj();
                        }
                    } else {
                        tr.sortKeyframes();
                        _draggingKey = false;
                        _dragCurveChannel = -1;
                    }
                }
                std::string legend = tr.actorName + " : " + AnimPropertyLabel(tr.property);
                ImVec2 lSz = ImGui::CalcTextSize(legend.c_str());
                dl->AddText(ImVec2(areaMax.x - lSz.x - 14.0f, areaMin.y + 6.0f), C::ToU32(C::GoldHover), legend.c_str());
            } else {
                dl->AddText(ImVec2(areaMin.x + 18.0f, areaMin.y + 16.0f), C::ToU32(C::TextMuted),
                    "Select a track on the left (or click 'Demo') to edit animation curves.");
            }
        }

        // Right-Click Keyframe Interpolation Popup
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldPrimary);
        if (ImGui::BeginPopup("##KeyframeCtx")) {
            if (_contextTrackIdx >= 0 && _contextTrackIdx < static_cast<int>(clip.tracks.size())) {
                auto& tr = clip.tracks[_contextTrackIdx];
                if (_contextKeyIdx >= 0 && _contextKeyIdx < static_cast<int>(tr.keyframes.size())) {
                    auto& kf = tr.keyframes[_contextKeyIdx];
                    ImGui::TextColored(C::GoldPrimary, "KEYFRAME @ %.2fs", kf.time);
                    ImGui::Separator();
                    if (ImGui::MenuItem("Step (Constant)",    nullptr, kf.interp == KeyInterpMode::Step))        kf.interp = KeyInterpMode::Step;
                    if (ImGui::MenuItem("Linear",             nullptr, kf.interp == KeyInterpMode::Linear))      kf.interp = KeyInterpMode::Linear;
                    if (ImGui::MenuItem("Ease In/Out Smooth", nullptr, kf.interp == KeyInterpMode::EaseInOut))   kf.interp = KeyInterpMode::EaseInOut;
                    if (ImGui::MenuItem("Cubic Bezier",       nullptr, kf.interp == KeyInterpMode::CubicBezier)) kf.interp = KeyInterpMode::CubicBezier;
                    if (kf.interp == KeyInterpMode::CubicBezier) {
                        ImGui::PushItemWidth(120.0f);
                        ImGui::DragFloat("Out Tangent", &kf.outTangent, 0.05f, -3.0f, 3.0f, "%.2f");
                        ImGui::DragFloat("In Tangent",  &kf.inTangent,  0.05f, -3.0f, 3.0f, "%.2f");
                        ImGui::PopItemWidth();
                    }
                    ImGui::Separator();
                    if (ImGui::MenuItem("Delete Keyframe")) {
                        tr.keyframes.erase(tr.keyframes.begin() + _contextKeyIdx);
                        _selectedKeyIdx = -1;
                    }
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

        // [FIX-16] Dimmed Overlay Outside [Trim In .. Trim Out] + Draggable Trim Brackets
        const float dimInX  = timeToX(activeClip.getEffectiveStart());
        const float dimOutX = timeToX(activeClip.getEffectiveEnd());
        const ImU32 dimCol  = C::ToU32(C::Hex(0x07090D, 0.62f));
        if (dimInX > tlMin.x + padL + 1.0f) {
            dl->AddRectFilled(ImVec2(tlMin.x, tlMin.y), ImVec2(dimInX, tlMax.y), dimCol);
        }
        if (dimOutX < tlMax.x - padR - 1.0f) {
            dl->AddRectFilled(ImVec2(dimOutX, tlMin.y), ImVec2(tlMax.x, tlMax.y), dimCol);
        }
        // Trim In '[' and Trim Out ']' Vertical Guides + Ruler Brackets
        ImU32 trimColIn  = (_draggingTrimIn  || overTrimIn)  ? C::ToU32(C::GoldHover) : C::ToU32(C::Success);
        ImU32 trimColOut = (_draggingTrimOut || overTrimOut) ? C::ToU32(C::GoldHover) : C::ToU32(C::Success);
        dl->AddLine(ImVec2(dimInX,  tlMin.y), ImVec2(dimInX,  tlMax.y), trimColIn,  1.6f);
        dl->AddLine(ImVec2(dimOutX, tlMin.y), ImVec2(dimOutX, tlMax.y), trimColOut, 1.6f);
        // Ruler Bracket Caps
        dl->AddRectFilled(ImVec2(dimInX - 2.0f,  tlMin.y + 1.0f), ImVec2(dimInX + 6.0f,  tlMin.y + 13.0f), trimColIn,  2.0f);
        dl->AddRectFilled(ImVec2(dimOutX - 6.0f, tlMin.y + 1.0f), ImVec2(dimOutX + 2.0f, tlMin.y + 13.0f), trimColOut, 2.0f);

        // Vertical Metallic Gold Playhead Line + Glowing Cap (Ref #6)
        float phX = timeToX(controller.currentTime);
        dl->AddLine(ImVec2(phX, tlMin.y + 8.0f), ImVec2(phX, tlMax.y), C::ToU32(C::Hex(0xD4AF37, 0.25f)), 5.0f);
        dl->AddLine(ImVec2(phX, tlMin.y + 8.0f), ImVec2(phX, tlMax.y), C::ToU32(C::GoldPrimary), 1.8f);
        ImVec2 capMin(phX - 5.0f, tlMin.y + 2.0f);
        ImVec2 capMax(phX + 5.0f, tlMin.y + 15.0f);
        dl->AddRectFilled(capMin, capMax, C::ToU32(C::GoldHover), 2.0f);
        dl->AddRect(capMin, capMax, C::ToU32(C::BgCanvas), 2.0f, 0, 1.0f);

        ImGui::SetCursorScreenPos(tlMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    if (embedded) ImGui::EndChild();
    else ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();

    // [FIX-16] Execute deferred Sub-Clip extraction safely after all clip refs finish this frame
    if (requestSaveSubClip) {
        auto& allClips = controller.getClips();
        const AnimationClip& srcClip = controller.getActiveClip();
        std::string subName = srcClip.name + "_Crop_" + std::to_string(allClips.size() + 1);
        AnimationClip sub = srcClip.extractSubClip(subName, srcClip.getEffectiveStart(), srcClip.getEffectiveEnd());
        allClips.push_back(std::move(sub));
        controller.setActiveClipIndex(static_cast<int>(allClips.size()) - 1);
        controller.setTime(0.0f);
        if (onNotify) {
            onNotify("Sub-Clip Created", subName + " added to shared Clip Library (Timeline + Animator)", 0);
        }
    }
}

// ============================================================================
// [FIX-29] GAME ENGINE AUDIO ASSET & EVENT BANK STUDIO (FMOD / Wwise Style)
// Replaces the cramped 4-bus DJ Mixer with an Event-Driven Game Audio Studio!
// ============================================================================
void AudioPanel::RefreshAudioFiles() {
    _audioFiles.clear();
    auto scan = [&](const std::string& dir) {
        try {
            if (fs::exists(dir) && fs::is_directory(dir)) {
                for (const auto& e : fs::recursive_directory_iterator(dir)) {
                    if (!e.is_regular_file()) continue;
                    std::string ext = e.path().extension().string();
                    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg") {
                        _audioFiles.push_back(e.path().generic_string());
                    }
                }
            }
        } catch (...) {}
    };
    scan("AudioAssets");
    std::sort(_audioFiles.begin(), _audioFiles.end());
    _scannedOnce = true;
}

void AudioPanel::SelectClip(const std::string& path, Cogent::Audio::AudioEngine& engine) {
    _selectedClip = path;
    _cachedWave = engine.extractWaveformPeaks(path, 112);
    if (path.find("Music") != std::string::npos || path.find("BGM") != std::string::npos) _previewBusIdx = 2;
    else if (path.find("UI") != std::string::npos) _previewBusIdx = 3;
    else if (path.find("Ambient") != std::string::npos || path.find("Beacon") != std::string::npos) _previewBusIdx = 4;
    else _previewBusIdx = 1;
}

static bool CaseInsensitiveContains(const std::string& haystack, const char* needle) {
    if (!needle || needle[0] == '\0') return true;
    std::string h = haystack;
    std::string n = needle;
    for (char& c : h) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    for (char& c : n) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return h.find(n) != std::string::npos;
}

static const char* BusShortTag(AudioBusType b) {
    switch (b) {
        case AudioBusType::Master:  return "MST";
        case AudioBusType::SFX:     return "SFX";
        case AudioBusType::Music:   return "MUS";
        case AudioBusType::UI:      return "UI";
        case AudioBusType::Ambient: return "AMB";
        default:                    return "SFX";
    }
}

static ImVec4 BusBadgeColor(AudioBusType b) {
    namespace C = Cogent::UI::Colors;
    switch (b) {
        case AudioBusType::Master:  return C::GoldPrimary;
        case AudioBusType::SFX:     return C::Hex(0xF59E0B);
        case AudioBusType::Music:   return C::Hex(0xA78BFA);
        case AudioBusType::UI:      return C::Hex(0x38BDF8);
        case AudioBusType::Ambient: return C::Hex(0x34D399);
        default:                    return C::GoldPrimary;
    }
}

void AudioPanel::RenderImGui(
    Cogent::Audio::AudioEngine& audioEngine,
    Cogent::Core::EngineSettings& settings,
    std::vector<GameObject>& gameObjects,
    int selectedIndex
) {
    namespace UI    = Cogent::UI;
    namespace C     = Cogent::UI::Colors;
    namespace Theme = Cogent::Editor::Theme;

    if (!_scannedOnce) {
        RefreshAudioFiles();
        if (!_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
    }

    auto& events = audioEngine.getEventBank();
    if (events.empty()) {
        _selectedEventIdx = -1;
    } else if (_selectedEventIdx < 0 || _selectedEventIdx >= static_cast<int>(events.size())) {
        _selectedEventIdx = 0;
        _renameSyncedIdx  = -1;
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    // [OLD CODE] if (!ImGui::Begin("Audio Mixer", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
    if (!ImGui::Begin("Audio Asset & Event Bank", &settings.panelAudio, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float totalW  = ImGui::GetContentRegionAvail().x;
    const float totalH  = ImGui::GetContentRegionAvail().y;
    const float topBarH = 36.0f;
    const float busBarH = _showBusStrip ? 34.0f : 0.0f;

    // --- 1. TOP STUDIO HEADER BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##AudioStudioTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 8.0f));
        ImGui::TextColored(C::GoldPrimary, "%s", UI::Icons::Audio);
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::TextPrimary, totalW > 460.0f ? "Audio Asset & Event Bank" : "Audio Bank");
        if (Theme::GetFonts().semibold) ImGui::PopFont();

        if (totalW > 640.0f) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::TextMuted, "%s | Voices: %zu | Events: %zu | Clips: %zu",
                audioEngine.getBackendName().c_str(),
                audioEngine.getActiveVoiceCount(),
                events.size(),
                _audioFiles.size());
        }

        const bool compactBtns = (totalW < 520.0f);
        const float importW  = compactBtns ? 66.0f : 112.0f;
        const float saveW    = compactBtns ? 48.0f : 74.0f;
        const float busesW   = 56.0f;
        const float refreshW = compactBtns ? 30.0f : 62.0f;
        const float groupW   = importW + saveW + busesW + refreshW + 24.0f;
        float rX = std::max(ImGui::GetCursorPosX() + 8.0f, totalW - groupW);
        if (rX + 60.0f <= totalW) {
            ImGui::SetCursorPos(ImVec2(rX, 6.0f));
            if (UI::PrimaryButton(compactBtns ? "+ Import" : "+ Import Audio...", ImVec2(importW, 24.0f))) {
                auto picked = Cogent::Platform::PickAudioFilesNative(L"Import Audio Clip(s) into AudioAssets", true);
                int imported = 0;
                std::string lastImported;
                for (const auto& src : picked) {
                    std::string dst = audioEngine.importAudioFile(src, "AudioAssets");
                    if (!dst.empty()) {
                        ++imported;
                        lastImported = dst;
                    }
                }
                if (imported > 0) {
                    RefreshAudioFiles();
                    SelectClip(lastImported, audioEngine);
                    if (onNotify) onNotify("Audio Imported", std::to_string(imported) + " clip(s) added to AudioAssets/", 0);
                }
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (UI::OutlineButton(compactBtns ? "Save" : "Save Bank", ImVec2(saveW, 24.0f), false)) {
                if (audioEngine.saveEventBank("AudioAssets/audio_bank.json")) {
                    if (onNotify) onNotify("Audio Bank Saved", "AudioAssets/audio_bank.json (" + std::to_string(events.size()) + " events)", 0);
                } else if (onNotify) {
                    onNotify("Save Failed", "Could not write AudioAssets/audio_bank.json", 2);
                }
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (UI::OutlineButton("Buses", ImVec2(busesW, 24.0f), _showBusStrip)) {
                _showBusStrip = !_showBusStrip;
            }
            ImGui::SameLine(0.0f, 5.0f);
            if (UI::SecondaryButton(compactBtns ? "R" : "Refresh", ImVec2(refreshW, 24.0f))) {
                audioEngine.ensureStarterAudioAssets();
                RefreshAudioFiles();
                if (_selectedClip.empty() && !_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // --- 2. COMPACT 5-BUS MASTER GAIN STRIP (Master / SFX / Music / Ambient / UI) ---
    if (_showBusStrip) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("##AudioBusStrip", ImVec2(totalW, busBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
        {
            ImDrawList* bdl = ImGui::GetWindowDrawList();
            ImVec2 bMin = ImGui::GetWindowPos();
            ImVec2 bMax(bMin.x + totalW, bMin.y + busBarH);
            bdl->AddLine(ImVec2(bMin.x, bMax.y - 1.0f), ImVec2(bMax.x, bMax.y - 1.0f), C::ToU32(C::BorderSubtle), 1.0f);

            ImGui::SetCursorPos(ImVec2(8.0f, 5.0f));
            if (settings.audioMute) {
                if (UI::DangerButton("Muted", ImVec2(54.0f, 22.0f))) settings.audioMute = false;
            } else {
                if (UI::SecondaryButton("Mute", ImVec2(54.0f, 22.0f))) settings.audioMute = true;
            }

            const char* labels[5] = { "Master", "SFX", "Music", "Amb", "UI" };
            float* vols[5] = {
                &settings.masterVolume,
                &settings.sfxVolume,
                &settings.musicVolume,
                &settings.ambientVolume,
                &settings.uiVolume
            };
            const int busIds[5] = { 0, 1, 2, 4, 3 };

            float availBusW = std::max(120.0f, totalW - 74.0f);
            int shownBuses = (availBusW >= 420.0f) ? 5 : ((availBusW >= 250.0f) ? 3 : 1);
            float perW = (availBusW - static_cast<float>(shownBuses - 1) * 8.0f) / static_cast<float>(shownBuses);

            for (int i = 0; i < shownBuses; ++i) {
                ImGui::SameLine(0.0f, 8.0f);
                ImGui::PushID(100 + i);
                float lblW = 38.0f;
                ImGui::AlignTextToFramePadding();
                ImGui::TextColored(i == 0 ? C::GoldHover : C::TextSecondary, "%s", labels[i]);
                ImGui::SameLine(0.0f, 3.0f);
                float slW = std::max(36.0f, perW - lblW - 8.0f);
                ImGui::SetNextItemWidth(slW);
                char fmt[16];
                snprintf(fmt, sizeof(fmt), "%.0f%%", (*vols[i]) * 100.0f);
                UI::GoldSliderFloat("##BusVol", vols[i], 0.0f, 1.0f, fmt);
                // Live micro activity dot on right of slider
                float pk = audioEngine.getBusState(busIds[i]).peakLevel;
                if (pk > 0.02f) {
                    ImVec2 rMax = ImGui::GetItemRectMax();
                    ImVec2 rMin = ImGui::GetItemRectMin();
                    ImU32 dotCol = (pk > 0.85f) ? C::ToU32(C::Danger) : C::ToU32(C::Success);
                    bdl->AddCircleFilled(ImVec2(rMax.x - 5.0f, (rMin.y + rMax.y) * 0.5f), 2.5f, dotCol);
                }
                ImGui::PopID();
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }

    const float bodyH = std::max(120.0f, totalH - topBarH - busBarH);

    // Helper: Draw True Waveform Monitor (L/R stereo if stereo, Mono if mono — ZERO fake sin/cos!)
    auto drawWaveformMonitor = [&](float width, float height, AudioBusType previewBus, float previewPitch) {
        ImDrawList* wdl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetCursorScreenPos();
        ImVec2 wMax(wMin.x + width, wMin.y + height);
        wdl->AddRectFilled(wMin, wMax, C::ToU32(C::SurfaceL1), 4.0f);
        wdl->AddRect(wMin, wMax, C::ToU32(C::BorderDefault), 4.0f);

        std::string resolvedSel = _selectedClip;
        float prog = (audioEngine.isPreviewPlaying() &&
                      (audioEngine.getPreviewClipPath() == resolvedSel ||
                       fs::path(audioEngine.getPreviewClipPath()).filename() == fs::path(resolvedSel).filename()))
            ? audioEngine.getPreviewProgress() : -1.0f;

        if (_cachedWave.valid && !_cachedWave.peaks.empty()) {
            const bool hasStereo = (_cachedWave.channels >= 2 && _cachedWave.peaksR.size() == _cachedWave.peaks.size());
            auto drawLane = [&](const std::vector<float>& peaks, float y0, float y1, const char* chTag) {
                float midY = (y0 + y1) * 0.5f;
                wdl->AddLine(ImVec2(wMin.x + 4.0f, midY), ImVec2(wMax.x - 4.0f, midY), C::ToU32(C::BorderSubtle), 1.0f);
                wdl->AddText(ImVec2(wMin.x + 6.0f, y0 + 2.0f), C::ToU32(C::TextMuted), chTag);
                int nBars = static_cast<int>(peaks.size());
                float barAreaW = std::max(10.0f, (wMax.x - wMin.x) - 18.0f);
                float barStep  = barAreaW / static_cast<float>(nBars);
                float barW     = std::max(1.2f, barStep * 0.72f);
                float maxHalfH = std::max(3.0f, (y1 - y0) * 0.44f);
                for (int b = 0; b < nBars; ++b) {
                    float frac = static_cast<float>(b) / static_cast<float>(nBars);
                    float x0   = wMin.x + 10.0f + static_cast<float>(b) * barStep;
                    float h    = std::max(1.2f, peaks[static_cast<size_t>(b)] * maxHalfH);
                    ImU32 col  = (prog >= 0.0f && frac <= prog) ? C::ToU32(C::GoldHover) : C::ToU32(C::GoldPrimary);
                    wdl->AddRectFilled(ImVec2(x0, midY - h), ImVec2(x0 + barW, midY + h), col, 0.5f);
                }
            };

            if (hasStereo) {
                float mid = (wMin.y + wMax.y) * 0.5f;
                drawLane(_cachedWave.peaks,  wMin.y + 2.0f, mid - 1.0f, "L");
                drawLane(_cachedWave.peaksR, mid + 1.0f,    wMax.y - 2.0f, "R");
            } else {
                drawLane(_cachedWave.peaks, wMin.y + 2.0f, wMax.y - 2.0f, "M");
            }

            if (prog >= 0.0f) {
                float barAreaW = std::max(10.0f, (wMax.x - wMin.x) - 18.0f);
                float px = wMin.x + 10.0f + prog * barAreaW;
                wdl->AddLine(ImVec2(px, wMin.y + 2.0f), ImVec2(px, wMax.y - 2.0f), C::ToU32(C::GoldHover), 1.5f);
            }
        } else {
            const char* hint = _selectedClip.empty() ? "Select an audio clip to inspect waveform" : "Unable to decode waveform";
            ImVec2 hSz = ImGui::CalcTextSize(hint);
            wdl->AddText(ImVec2(wMin.x + (width - hSz.x) * 0.5f, wMin.y + (height - hSz.y) * 0.5f), C::ToU32(C::TextMuted), hint);
        }

        ImGui::Dummy(ImVec2(width, height));

        // Compact Waveform Transport Strip
        bool playing = audioEngine.isPreviewPlaying();
        if (playing) {
            if (UI::PrimaryButton("Stop##WfStop", ImVec2(54.0f, 22.0f))) audioEngine.previewStop();
        } else {
            if (UI::OutlineButton("Play##WfPlay", ImVec2(54.0f, 22.0f), false)) {
                if (!_selectedClip.empty()) {
                    audioEngine.previewPlay(_selectedClip, previewBus, 0.9f, _previewLoop, previewPitch);
                }
            }
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (UI::OutlineButton("Loop##WfLoop", ImVec2(46.0f, 22.0f), _previewLoop)) _previewLoop = !_previewLoop;
        if (_cachedWave.valid) {
            ImGui::SameLine(0.0f, 8.0f);
            ImGui::AlignTextToFramePadding();
            ImGui::TextColored(C::TextMuted, "%s  (%.2fs | %uHz | %uch)",
                fs::path(_selectedClip).filename().string().c_str(),
                _cachedWave.durationSec, _cachedWave.sampleRate, _cachedWave.channels);
        }
    };

    // Helper: Render Audio Asset Library Pane
    auto renderAssetLibrary = [&](float paneW, float paneH) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##AudioAssetLib", ImVec2(paneW, paneH), true);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldHover, "AUDIO ASSET LIBRARY (%zu)", _audioFiles.size());
            if (Theme::GetFonts().semibold) ImGui::PopFont();

            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##AssetSearch", "Search .wav/.mp3/.ogg/.flac...", _assetSearch, sizeof(_assetSearch));
            ImGui::Spacing();

            for (size_t i = 0; i < _audioFiles.size(); ++i) {
                const std::string& path = _audioFiles[i];
                std::string fname = fs::path(path).filename().string();
                if (!CaseInsensitiveContains(fname, _assetSearch)) continue;

                ImGui::PushID(static_cast<int>(i));
                bool isSel = (_selectedClip == path);
                float rowAvailW = ImGui::GetContentRegionAvail().x;
                float btnW = 24.0f;
                float nameW = std::max(60.0f, rowAvailW - btnW * 2.0f - 10.0f);

                if (ImGui::Selectable(fname.c_str(), isSel, 0, ImVec2(nameW, 22.0f))) {
                    SelectClip(path, audioEngine);
                }
                if (ImGui::IsItemHovered()) {
                    ImGui::SetTooltip("%s\nClick to inspect waveform", path.c_str());
                }

                // Quick Play/Audition button
                ImGui::SameLine(0.0f, 4.0f);
                if (UI::SecondaryButton(">##AudClip", ImVec2(btnW, 22.0f))) {
                    SelectClip(path, audioEngine);
                    audioEngine.previewPlay(path, static_cast<AudioBusType>(_previewBusIdx), 0.9f, false, 1.0f);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Audition Clip");

                // Quick Create Event from Clip button
                ImGui::SameLine(0.0f, 3.0f);
                if (UI::OutlineButton("+##CueFromClip", ImVec2(btnW, 22.0f), false)) {
                    std::string stem = fs::path(path).stem().string();
                    auto& newEv = audioEngine.createEvent("SFX_" + stem);
                    newEv.clips.push_back(path);
                    newEv.bus = static_cast<AudioBusType>(_previewBusIdx);
                    newEv.spatial3D = (newEv.bus == AudioBusType::SFX || newEv.bus == AudioBusType::Ambient);
                    newEv.loop      = (newEv.bus == AudioBusType::Music || newEv.bus == AudioBusType::Ambient);
                    _selectedEventIdx = static_cast<int>(audioEngine.getEventBank().size()) - 1;
                    _renameSyncedIdx  = -1;
                    SelectClip(path, audioEngine);
                    audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                    if (onNotify) onNotify("Audio Event Created", newEv.name + " <- " + fname, 0);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Create new Audio Event Cue from this clip");

                ImGui::PopID();
            }

            if (_audioFiles.empty()) {
                ImGui::TextColored(C::TextMuted, "No clips found in AudioAssets/.\nClick '+ Import Audio...' above.");
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    };

    // Helper: Render Event Bank List Pane
    auto renderEventList = [&](float paneW, float paneH) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
        ImGui::BeginChild("##AudioEventBankList", ImVec2(paneW, paneH), true);
        {
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldHover, "AUDIO EVENTS (%zu)", events.size());
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine();
            float addW = 78.0f;
            ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), ImGui::GetWindowWidth() - addW - 10.0f));
            if (UI::PrimaryButton("+ New Cue", ImVec2(addW, 21.0f))) {
                auto& ev = audioEngine.createEvent("SFX_NewCue");
                if (!_selectedClip.empty()) ev.clips.push_back(_selectedClip);
                else if (!_audioFiles.empty()) ev.clips.push_back(_audioFiles[0]);
                _selectedEventIdx = static_cast<int>(events.size()) - 1;
                _renameSyncedIdx  = -1;
                audioEngine.saveEventBank("AudioAssets/audio_bank.json");
            }

            ImGui::SetNextItemWidth(-FLT_MIN);
            ImGui::InputTextWithHint("##EvSearch", "Filter events...", _eventSearch, sizeof(_eventSearch));
            ImGui::Spacing();

            int deleteIdx = -1;
            for (int i = 0; i < static_cast<int>(events.size()); ++i) {
                auto& ev = events[static_cast<size_t>(i)];
                if (!CaseInsensitiveContains(ev.name, _eventSearch)) continue;

                ImGui::PushID(1000 + i);
                bool sel = (_selectedEventIdx == i);
                float availW = ImGui::GetContentRegionAvail().x;
                float trigW  = 24.0f;
                float delW   = 22.0f;
                float rowW   = std::max(60.0f, availW - trigW - delW - 10.0f);

                // Colored Bus Badge + Event Name + clip variation count
                char rowLbl[128];
                snprintf(rowLbl, sizeof(rowLbl), "[%s] %s (%zu)##EvRow", BusShortTag(ev.bus), ev.name.c_str(), ev.clips.size());
                ImGui::PushStyleColor(ImGuiCol_Text, sel ? C::GoldHover : C::TextPrimary);
                if (ImGui::Selectable(rowLbl, sel, 0, ImVec2(rowW, 22.0f))) {
                    _selectedEventIdx = i;
                    _renameSyncedIdx  = -1;
                    if (!ev.clips.empty()) SelectClip(ev.clips[0], audioEngine);
                }
                ImGui::PopStyleColor();

                ImGui::SameLine(0.0f, 4.0f);
                if (UI::OutlineButton(">##TrigEv", ImVec2(trigW, 22.0f), false)) {
                    audioEngine.playEvent(ev.name, 1.0f, false);
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Trigger Event '%s' (with pitch variance)", ev.name.c_str());

                ImGui::SameLine(0.0f, 3.0f);
                if (UI::SecondaryButton("x##DelEv", ImVec2(delW, 22.0f))) {
                    deleteIdx = i;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("Delete Event Cue");

                ImGui::PopID();
            }

            if (deleteIdx >= 0 && deleteIdx < static_cast<int>(events.size())) {
                std::string removedName = events[static_cast<size_t>(deleteIdx)].name;
                audioEngine.removeEvent(removedName);
                audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                if (_selectedEventIdx >= static_cast<int>(events.size())) {
                    _selectedEventIdx = static_cast<int>(events.size()) - 1;
                }
                _renameSyncedIdx = -1;
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    };

    // Helper: Render Event Cue Designer & Integration Pane
    auto renderEventDesigner = [&](float paneW, float paneH) {
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
        ImGui::BeginChild("##AudioEventDesigner", ImVec2(paneW, paneH), false);
        {
            float innerW = ImGui::GetContentRegionAvail().x;
            if (_selectedEventIdx < 0 || _selectedEventIdx >= static_cast<int>(events.size())) {
                ImGui::TextColored(C::TextMuted, "Select or create an Audio Event Cue to design playback, spatialization & code triggers.");
                ImGui::Spacing();
                drawWaveformMonitor(innerW, 88.0f, static_cast<AudioBusType>(_previewBusIdx), 1.0f);
            } else {
                auto& cue = events[static_cast<size_t>(_selectedEventIdx)];
                if (_renameSyncedIdx != _selectedEventIdx) {
                    snprintf(_renameBuf, sizeof(_renameBuf), "%s", cue.name.c_str());
                    _renameSyncedIdx = _selectedEventIdx;
                }

                // Header Badge + Event Name Input
                ImGui::TextColored(BusBadgeColor(cue.bus), "[%s]", BusShortTag(cue.bus));
                ImGui::SameLine(0.0f, 6.0f);
                ImGui::SetNextItemWidth(std::max(120.0f, innerW - 140.0f));
                if (ImGui::InputText("##CueName", _renameBuf, sizeof(_renameBuf), ImGuiInputTextFlags_EnterReturnsTrue)) {
                    std::string newName(_renameBuf);
                    if (!newName.empty() && newName != cue.name && audioEngine.findEvent(newName) == nullptr) {
                        cue.name = newName;
                        audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                    } else {
                        snprintf(_renameBuf, sizeof(_renameBuf), "%s", cue.name.c_str());
                    }
                }
                if (ImGui::IsItemDeactivatedAfterEdit()) {
                    std::string newName(_renameBuf);
                    if (!newName.empty() && newName != cue.name && audioEngine.findEvent(newName) == nullptr) {
                        cue.name = newName;
                        audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                    } else {
                        snprintf(_renameBuf, sizeof(_renameBuf), "%s", cue.name.c_str());
                    }
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (UI::PrimaryButton("Trigger##CueTest", ImVec2(82.0f, 24.0f))) {
                    audioEngine.playEvent(cue.name, 1.0f, false);
                }

                ImGui::Separator();

                // Clips Variation List
                ImGui::TextColored(C::TextSecondary, "Clip Variations (%zu) — randomized per trigger:", cue.clips.size());
                int removeClipIdx = -1;
                for (int c = 0; c < static_cast<int>(cue.clips.size()); ++c) {
                    ImGui::PushID(2000 + c);
                    const std::string& cp = cue.clips[static_cast<size_t>(c)];
                    std::string fn = fs::path(cp).filename().string();
                    bool isWaveClip = (_selectedClip == cp);
                    if (ImGui::Selectable(fn.c_str(), isWaveClip, 0, ImVec2(std::max(80.0f, innerW - 34.0f), 20.0f))) {
                        SelectClip(cp, audioEngine);
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (UI::SecondaryButton("x##RmClip", ImVec2(22.0f, 20.0f))) removeClipIdx = c;
                    ImGui::PopID();
                }
                if (removeClipIdx >= 0) {
                    cue.clips.erase(cue.clips.begin() + removeClipIdx);
                    audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                }

                // Add clip variation dropdown
                ImGui::SetNextItemWidth(std::max(140.0f, innerW - 118.0f));
                if (ImGui::BeginCombo("##AddClipVar", "+ Add Clip Variation...")) {
                    for (const auto& f : _audioFiles) {
                        std::string fn = fs::path(f).filename().string();
                        if (ImGui::Selectable(fn.c_str())) {
                            cue.clips.push_back(f);
                            SelectClip(f, audioEngine);
                            audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                        }
                    }
                    ImGui::EndCombo();
                }
                if (!_selectedClip.empty()) {
                    ImGui::SameLine(0.0f, 6.0f);
                    if (UI::OutlineButton("+ Selected", ImVec2(104.0f, 22.0f), false)) {
                        if (std::find(cue.clips.begin(), cue.clips.end(), _selectedClip) == cue.clips.end()) {
                            cue.clips.push_back(_selectedClip);
                            audioEngine.saveEventBank("AudioAssets/audio_bank.json");
                        }
                    }
                }

                ImGui::Spacing();
                drawWaveformMonitor(innerW, 74.0f, cue.bus, cue.pitch);
                ImGui::Spacing();

                // Playback & Spatialization Property Grid
                bool dirty = false;
                if (UI::BeginPropertyTable("##CuePropsTbl")) {
                    UI::PropertyRow("Bus");
                    const char* busOpts[5] = { "Master", "SFX", "Music", "UI", "Ambient" };
                    int bIdx = static_cast<int>(cue.bus);
                    if (ImGui::Combo("##CueBus", &bIdx, busOpts, 5)) {
                        cue.bus = static_cast<AudioBusType>(bIdx);
                        dirty = true;
                    }

                    UI::PropertyRow("Trigger Mode");
                    const char* trigOpts[5] = { "Manual / Luau", "OnAwake", "OnCollision", "AnimNotify", "Looping Ambient" };
                    int trigIdx = 0;
                    for (int t = 0; t < 5; ++t) if (cue.triggerTag == trigOpts[t]) trigIdx = t;
                    if (ImGui::Combo("##CueTrig", &trigIdx, trigOpts, 5)) {
                        cue.triggerTag = trigOpts[trigIdx];
                        dirty = true;
                    }

                    UI::PropertyRow("Volume");
                    dirty |= UI::GoldSliderFloat("##CueVol", &cue.volume, 0.0f, 1.5f, "%.2f");

                    UI::PropertyRow("Pitch");
                    dirty |= UI::GoldSliderFloat("##CuePitch", &cue.pitch, 0.25f, 2.5f, "%.2fx");

                    UI::PropertyRow("Random Pitch +/-");
                    dirty |= UI::GoldSliderFloat("##CuePVar", &cue.pitchVariance, 0.0f, 0.5f, "+/- %.2f");

                    UI::PropertyRow("Cooldown (s)");
                    dirty |= UI::GoldSliderFloat("##CueCool", &cue.cooldownSec, 0.0f, 2.0f, "%.2f s");

                    UI::PropertyRow("Loop");
                    dirty |= UI::ToggleSwitch("##CueLoop", &cue.loop);

                    UI::PropertyRow("Spatial 3D");
                    dirty |= UI::ToggleSwitch("##Cue3D", &cue.spatial3D);

                    if (cue.spatial3D) {
                        UI::PropertyRow("Min Distance");
                        dirty |= UI::GoldSliderFloat("##CueMinD", &cue.minDistance, 0.2f, 20.0f, "%.1f m");
                        UI::PropertyRow("Max Distance");
                        dirty |= UI::GoldSliderFloat("##CueMaxD", &cue.maxDistance, 1.0f, 120.0f, "%.1f m");
                        if (cue.maxDistance < cue.minDistance + 0.5f) cue.maxDistance = cue.minDistance + 0.5f;
                    }
                    UI::EndPropertyTable();
                }
                if (dirty) audioEngine.saveEventBank("AudioAssets/audio_bank.json");

                ImGui::Spacing();
                ImGui::Separator();
                ImGui::Spacing();

                // Luau Code Snippet Box + Engine Integration Buttons
                std::string luauCall = cue.spatial3D
                    ? ("Audio.playEvent(\"" + cue.name + "\", x, y, z)")
                    : ("Audio.playEvent(\"" + cue.name + "\")");

                ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
                ImGui::BeginChild("##LuauSnippetBox", ImVec2(innerW, 26.0f), true, ImGuiWindowFlags_NoScrollbar);
                ImGui::SetCursorPos(ImVec2(8.0f, 4.0f));
                if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
                ImGui::TextColored(C::GoldHover, "%s", luauCall.c_str());
                if (Theme::GetFonts().mono) ImGui::PopFont();
                ImGui::EndChild();
                ImGui::PopStyleColor();

                ImGui::Spacing();
                float halfBtnW = std::max(90.0f, (innerW - 8.0f) * 0.5f);
                if (UI::OutlineButton("Copy Luau Snippet", ImVec2(halfBtnW, 26.0f), false)) {
                    ImGui::SetClipboardText(luauCall.c_str());
                    if (onNotify) onNotify("Copied Luau Snippet", luauCall, 0);
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (UI::PrimaryButton("Assign to Selected Actor", ImVec2(halfBtnW, 26.0f))) {
                    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        auto& o = gameObjects[static_cast<size_t>(selectedIndex)];
                        o.audio.enabled     = true;
                        o.audio.eventName   = cue.name;
                        o.audio.clipPath    = cue.clips.empty() ? _selectedClip : cue.clips[0];
                        o.audio.bus         = cue.bus;
                        o.audio.volume      = cue.volume;
                        o.audio.pitch       = cue.pitch;
                        o.audio.loop        = cue.loop;
                        o.audio.spatial3D   = cue.spatial3D;
                        o.audio.minDistance = cue.minDistance;
                        o.audio.maxDistance = cue.maxDistance;
                        o.audio.playOnAwake = (cue.triggerTag == "OnAwake" || cue.triggerTag == "Looping Ambient" || cue.loop);
                        if (onNotify) onNotify("Audio Event Assigned", o.name + " <- " + cue.name, 0);
                    } else if (onNotify) {
                        onNotify("Select an Actor", "Click an actor in Scene Hierarchy or 3D Viewport first", 2);
                    }
                }
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
    };

    // --- 3. RESPONSIVE LAYOUT (3-Column when wide/detached, Clean Tabs when docked narrow!) ---
    if (totalW >= 700.0f) {
        const float col1W = std::clamp(totalW * 0.26f, 185.0f, 280.0f);
        const float col2W = std::clamp(totalW * 0.26f, 195.0f, 290.0f);
        const float col3W = std::max(220.0f, totalW - col1W - col2W);

        renderAssetLibrary(col1W, bodyH);
        ImGui::SameLine(0.0f, 0.0f);
        renderEventList(col2W, bodyH);
        ImGui::SameLine(0.0f, 0.0f);
        renderEventDesigner(col3W, bodyH);
    } else {
        // Docked in side panel (e.g. Right Dock next to 3D Viewport): Clean Tabbed Split
        const float tabBarH = 28.0f;
        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("##AudNarrowTabs", ImVec2(totalW, tabBarH), false, ImGuiWindowFlags_NoScrollbar);
        ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
        float tw = std::max(80.0f, (totalW - 22.0f) * 0.5f);
        if (UI::OutlineButton("Event Bank & Cue", ImVec2(tw, 22.0f), _narrowTab == 0)) _narrowTab = 0;
        ImGui::SameLine(0.0f, 6.0f);
        if (UI::OutlineButton("Audio Assets", ImVec2(tw, 22.0f), _narrowTab == 1)) _narrowTab = 1;
        ImGui::EndChild();
        ImGui::PopStyleColor();

        const float innerBodyH = std::max(100.0f, bodyH - tabBarH);
        if (_narrowTab == 0) {
            const float listH = std::clamp(innerBodyH * 0.34f, 110.0f, 210.0f);
            renderEventList(totalW, listH);
            renderEventDesigner(totalW, std::max(120.0f, innerBodyH - listH));
        } else {
            renderAssetLibrary(totalW, innerBodyH);
        }
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

/* [OLD CODE - Replaced by Fix-29 Game Engine Audio Asset & Event Bank Studio]
// ============================================================================
// AUDIO 4-BUS MIXER & STEREO GOLD WAVEFORM MONITOR (Ref #6)
// ============================================================================
void AudioPanel::RefreshAudioFiles() {
    _audioFiles.clear();
    auto scan = [&](const std::string& dir) {
        try {
            if (fs::exists(dir) && fs::is_directory(dir)) {
                for (const auto& e : fs::directory_iterator(dir)) {
                    if (!e.is_regular_file()) continue;
                    std::string ext = e.path().extension().string();
                    for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (ext == ".wav" || ext == ".mp3" || ext == ".flac" || ext == ".ogg") {
                        _audioFiles.push_back(dir + "/" + e.path().filename().string());
                    }
                }
            }
        } catch (...) {}
    };
    scan("AudioAssets");
    std::sort(_audioFiles.begin(), _audioFiles.end());
    _scannedOnce = true;
}

void AudioPanel::SelectClip(const std::string& path, Cogent::Audio::AudioEngine& engine) {
    _selectedClip = path;
    _cachedWave = engine.extractWaveformPeaks(path, 112);
    if (path.find("Music") != std::string::npos) _previewBusIdx = 2;
    else if (path.find("UI") != std::string::npos || path.find("Ambient") != std::string::npos) _previewBusIdx = 3;
    else _previewBusIdx = 1;
}

void AudioPanel::RenderImGui(
    Cogent::Audio::AudioEngine& audioEngine,
    Cogent::Core::EngineSettings& settings,
    std::vector<GameObject>& gameObjects,
    int selectedIndex
) {
    namespace UI    = Cogent::UI;
    namespace C     = Cogent::UI::Colors;
    namespace Theme = Cogent::Editor::Theme;

    if (!_scannedOnce) {
        RefreshAudioFiles();
        if (!_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
    }

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Audio Mixer", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    const float topBarH = 34.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    // --- 1. TOP BAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##AudioTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 7.0f));
        ImGui::TextColored(C::GoldPrimary, "%s", UI::Icons::Audio);
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::TextPrimary, "Audio 4-Bus Mixer");
        if (Theme::GetFonts().semibold) ImGui::PopFont();

        if (totalW > 540.0f) {
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::TextMuted, "%s  |  Voices: %zu  |  HRTF: %s",
                audioEngine.getBackendName().c_str(),
                audioEngine.getActiveVoiceCount(),
                settings.spatialAudio3D ? "ON" : "OFF");
        }

        float rX = std::max(ImGui::GetCursorPosX() + 10.0f, totalW - 186.0f);
        if (rX + 170.0f <= totalW) {
            ImGui::SetCursorPos(ImVec2(rX, 5.0f));
            if (settings.audioMute) {
                if (UI::DangerButton("Muted", ImVec2(64.0f, 23.0f))) settings.audioMute = false;
            } else {
                if (UI::SecondaryButton("Mute All", ImVec2(68.0f, 23.0f))) settings.audioMute = true;
            }
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::OutlineButton("Refresh", ImVec2(96.0f, 23.0f), false)) {
                audioEngine.ensureStarterAudioAssets();
                RefreshAudioFiles();
                if (_selectedClip.empty() && !_audioFiles.empty()) SelectClip(_audioFiles[0], audioEngine);
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    const float bodyH  = std::max(100.0f, totalH - topBarH);
    const float mixerW = std::clamp(totalW * 0.54f, 292.0f, 460.0f);
    const float rightW = std::max(120.0f, totalW - mixerW);

    // --- 2. LEFT: 4-BUS MIXING CONSOLE (MASTER / SFX / MUSIC / AMBIENT — Ref #6) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(8.0f, 8.0f));
    ImGui::BeginChild("##AudioMixerStrips", ImVec2(mixerW, bodyH), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        const char* busNames[4] = { "MASTER", "SFX", "MUSIC", "AMBIENT" };
        float* busVolPtrs[4] = { &settings.masterVolume, &settings.sfxVolume, &settings.musicVolume, &settings.uiVolume };

        if (ImGui::BeginTable("##Mixer4BusTbl", 4, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_BordersInnerV)) {
            ImGui::TableNextRow();
            for (int i = 0; i < 4; ++i) {
                ImGui::TableSetColumnIndex(i);
                ImGui::PushID(i);

                auto& st = audioEngine.getBusState(i);
                float colW = ImGui::GetContentRegionAvail().x;

                // Top Bus Label centered
                ImVec2 lblSz = ImGui::CalcTextSize(busNames[i]);
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.0f, (colW - lblSz.x) * 0.5f));
                if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
                ImGui::TextColored(i == 0 ? C::GoldHover : C::TextPrimary, "%s", busNames[i]);
                if (Theme::GetFonts().semibold) ImGui::PopFont();

                // Mute (M) & Solo (S) Row (Ref #6 Gold Active Solo!)
                float msW = std::max(22.0f, (colW - 6.0f) * 0.5f);
                if (st.muted) {
                    if (UI::DangerButton("M", ImVec2(msW, 22.0f))) st.muted = false;
                } else {
                    if (UI::SecondaryButton("M", ImVec2(msW, 22.0f))) st.muted = true;
                }
                ImGui::SameLine(0.0f, 4.0f);
                if (st.solo) {
                    if (UI::PrimaryButton("S", ImVec2(msW, 22.0f))) st.solo = false;
                } else {
                    if (UI::SecondaryButton("S", ImVec2(msW, 22.0f))) st.solo = true;
                }

                ImGui::Dummy(ImVec2(0.0f, 4.0f));

                // Fader + dB Scale + Stereo VU Meter Area
                float stripH = std::max(60.0f, bodyH - 96.0f);
                ImVec2 areaPos = ImGui::GetCursorScreenPos();
                ImDrawList* dl = ImGui::GetWindowDrawList();

                const bool showScale = (colW >= 78.0f);
                float scaleW = showScale ? 22.0f : 0.0f;
                float faderW = 20.0f;
                float vuGap  = 5.0f;
                float vuW    = 15.0f;
                float groupW = scaleW + faderW + vuGap + vuW;
                float startX = areaPos.x + std::max(0.0f, (colW - groupW) * 0.5f);

                // dB Scale Marks
                if (showScale) {
                    const char* dbMarks[6] = { "+6", "0", "-6", "-12", "-24", "-INF" };
                    if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                    for (int m = 0; m < 6; ++m) {
                        float my = areaPos.y + (static_cast<float>(m) / 5.0f) * (stripH - 12.0f);
                        dl->AddText(ImVec2(startX, my), C::ToU32(C::TextMuted), dbMarks[m]);
                    }
                    if (Theme::GetFonts().caption) ImGui::PopFont();
                }

                // Custom Metallic Gold Vertical Fader
                float fx = startX + scaleW;
                ImGui::SetCursorScreenPos(ImVec2(fx, areaPos.y));
                ImGui::InvisibleButton("##VFaderBtn", ImVec2(faderW, stripH));
                if (ImGui::IsItemActive()) {
                    float normY = 1.0f - std::clamp((ImGui::GetMousePos().y - (areaPos.y + 8.0f)) / std::max(1.0f, stripH - 16.0f), 0.0f, 1.0f);
                    *busVolPtrs[i] = normY;
                }
                bool faderHov = ImGui::IsItemHovered() || ImGui::IsItemActive();

                // Fader track rail
                float railX = fx + faderW * 0.5f;
                dl->AddRectFilled(ImVec2(railX - 2.0f, areaPos.y + 4.0f), ImVec2(railX + 2.0f, areaPos.y + stripH - 4.0f),
                                  C::ToU32(C::BgCanvas), 2.0f);
                float valNorm = std::clamp(*busVolPtrs[i], 0.0f, 1.0f);
                float knobY   = areaPos.y + stripH - 10.0f - valNorm * std::max(4.0f, stripH - 20.0f);
                dl->AddRectFilled(ImVec2(railX - 1.5f, knobY), ImVec2(railX + 1.5f, areaPos.y + stripH - 4.0f),
                                  C::ToU32(C::GoldPrimary), 1.5f);

                // Brushed Metallic Gold Fader Cap
                ImVec2 capMin(fx + 1.0f, knobY - 7.0f);
                ImVec2 capMax(fx + faderW - 1.0f, knobY + 7.0f);
                dl->AddRectFilled(capMin, capMax, C::ToU32(faderHov ? C::GoldHover : C::GoldPrimary), 2.5f);
                dl->AddRect(capMin, capMax, C::ToU32(C::BgCanvas), 2.5f, 0, 1.0f);
                dl->AddLine(ImVec2(capMin.x + 3.0f, knobY), ImVec2(capMax.x - 3.0f, knobY), C::ToU32(C::BgCanvas), 1.5f);

                // Dual Stereo Segmented VU Meter (L & R — Green -> Gold -> Red, Ref #6)
                float vux = fx + faderW + vuGap;
                ImVec2 vuMin(vux, areaPos.y);
                ImVec2 vuMax(vux + vuW, areaPos.y + stripH);
                dl->AddRectFilled(vuMin, vuMax, C::ToU32(C::BgCanvas), 2.5f);
                dl->AddRect(vuMin, vuMax, C::ToU32(C::BorderSubtle), 2.5f);

                float peakL = std::clamp(st.peakLevel * (st.muted || settings.audioMute ? 0.0f : 1.0f), 0.0f, 1.0f);
                float peakR = std::clamp(peakL * 0.92f + 0.02f * std::sin(static_cast<float>(ImGui::GetTime()) * 7.0f + static_cast<float>(i)), 0.0f, 1.0f);
                if (peakL < 0.005f) peakR = 0.0f;

                constexpr int SEGS = 16;
                float segH = (stripH - 4.0f) / static_cast<float>(SEGS);
                float halfVuW = (vuW - 5.0f) * 0.5f;
                auto drawVuCol = [&](float x0, float x1, float lvl) {
                    int lit = static_cast<int>(std::round(lvl * SEGS));
                    for (int s = 0; s < SEGS; ++s) {
                        float sy1 = vuMax.y - 2.0f - static_cast<float>(s) * segH;
                        float sy0 = sy1 - std::max(1.5f, segH - 1.5f);
                        ImU32 col = C::ToU32(C::SurfaceL2);
                        if (s < lit) {
                            if (s >= SEGS - 2)      col = C::ToU32(C::Danger);      // Red Clip
                            else if (s >= SEGS - 6) col = C::ToU32(C::GoldPrimary); // Metallic Gold
                            else                    col = C::ToU32(C::Success);     // Emerald Green
                        }
                        dl->AddRectFilled(ImVec2(x0, sy0), ImVec2(x1, sy1), col, 1.0f);
                    }
                };
                drawVuCol(vuMin.x + 2.0f, vuMin.x + 2.0f + halfVuW, peakL);
                drawVuCol(vuMin.x + 3.0f + halfVuW, vuMax.x - 2.0f, peakR);

                ImGui::SetCursorScreenPos(ImVec2(areaPos.x, areaPos.y + stripH + 4.0f));

                // Bottom Numeric dB Readout Box (Ref #6)
                char dbBuf[24];
                float db = VolumeToDb(*busVolPtrs[i]);
                if (db <= -60.0f) snprintf(dbBuf, sizeof(dbBuf), "-inf dB");
                else snprintf(dbBuf, sizeof(dbBuf), "%+.1f dB", db);

                ImVec2 bMin = ImGui::GetCursorScreenPos();
                ImVec2 bMax(bMin.x + colW, bMin.y + 20.0f);
                dl->AddRectFilled(bMin, bMax, C::ToU32(C::BgCanvas), 3.0f);
                dl->AddRect(bMin, bMax, C::ToU32(C::BorderDefault), 3.0f);
                if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
                ImVec2 dSz = ImGui::CalcTextSize(dbBuf);
                dl->AddText(ImVec2(bMin.x + (colW - dSz.x) * 0.5f, bMin.y + (20.0f - dSz.y) * 0.5f),
                            C::ToU32(C::TextSecondary), dbBuf);
                if (Theme::GetFonts().mono) ImGui::PopFont();
                ImGui::Dummy(ImVec2(colW, 22.0f));

                ImGui::PopID();
            }
            ImGui::EndTable();
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 0.0f);

    // --- 3. RIGHT: STEREO GOLD WAVEFORM MONITOR (L/R) & CLIP AUDITION (Ref #6) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(10.0f, 8.0f));
    ImGui::BeginChild("##AudioRight", ImVec2(rightW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        float innerW = ImGui::GetContentRegionAvail().x;
        std::string clipTitle = _selectedClip.empty() ? "(No Clip)" : fs::path(_selectedClip).filename().string();

        // Compact Clip Selector + Meta Header
        ImGui::SetNextItemWidth(std::min(200.0f, innerW * 0.55f));
        if (ImGui::BeginCombo("##AudClipDrop", clipTitle.c_str())) {
            for (const auto& f : _audioFiles) {
                bool sel = (_selectedClip == f);
                std::string fn = fs::path(f).filename().string();
                if (ImGui::Selectable(fn.c_str(), sel)) SelectClip(f, audioEngine);
            }
            if (_audioFiles.empty()) ImGui::TextColored(C::TextMuted, "(No clips in AudioAssets/)");
            ImGui::EndCombo();
        }
        if (_cachedWave.valid && innerW > 260.0f) {
            ImGui::SameLine(0.0f, 10.0f);
            ImGui::TextColored(C::TextMuted, "%.2fs | %uHz | %uch",
                _cachedWave.durationSec, _cachedWave.sampleRate, _cachedWave.channels);
        }

        // Dual Stereo (L/R) Metallic Gold Waveform Monitor (Ref #6!)
        float wfTotalH = std::max(64.0f, bodyH - 80.0f);
        float chH = (wfTotalH - 6.0f) * 0.5f;
        ImDrawList* wdl = ImGui::GetWindowDrawList();
        float prog = (audioEngine.isPreviewPlaying() && audioEngine.getPreviewClipPath() == _selectedClip)
            ? audioEngine.getPreviewProgress() : -1.0f;

        auto drawWaveLane = [&](const char* chLbl, float seedShift) {
            ImVec2 wMin = ImGui::GetCursorScreenPos();
            ImVec2 wMax(wMin.x + innerW, wMin.y + chH);
            wdl->AddRectFilled(wMin, wMax, C::ToU32(C::SurfaceL1), 4.0f);
            wdl->AddRect(wMin, wMax, C::ToU32(C::BorderDefault), 4.0f);

            float midY = (wMin.y + wMax.y) * 0.5f;
            wdl->AddLine(ImVec2(wMin.x + 4.0f, midY), ImVec2(wMax.x - 4.0f, midY), C::ToU32(C::BorderSubtle), 1.0f);
            wdl->AddText(ImVec2(wMin.x + 6.0f, wMin.y + 3.0f), C::ToU32(C::TextMuted), chLbl);

            if (_cachedWave.valid && !_cachedWave.peaks.empty()) {
                int nBars = static_cast<int>(_cachedWave.peaks.size());
                float barAreaW = std::max(10.0f, (wMax.x - wMin.x) - 16.0f);
                float barStep = barAreaW / static_cast<float>(nBars);
                float barW = std::max(1.2f, barStep * 0.72f);
                float maxHalfH = std::max(4.0f, chH * 0.44f);

                for (int b = 0; b < nBars; ++b) {
                    float frac = static_cast<float>(b) / static_cast<float>(nBars);
                    float x0 = wMin.x + 8.0f + static_cast<float>(b) * barStep;
                    float amp = _cachedWave.peaks[b];
                    if (seedShift > 0.0f) amp = std::clamp(amp * (0.88f + 0.12f * std::cos(static_cast<float>(b) * 0.7f + seedShift)), 0.0f, 1.0f);
                    float h = std::max(1.5f, amp * maxHalfH);
                    ImU32 col = (prog >= 0.0f && frac <= prog) ? C::ToU32(C::GoldHover) : C::ToU32(C::GoldPrimary);
                    wdl->AddRectFilled(ImVec2(x0, midY - h), ImVec2(x0 + barW, midY + h), col, 0.5f);
                }
                if (prog >= 0.0f) {
                    float px = wMin.x + 8.0f + prog * barAreaW;
                    wdl->AddLine(ImVec2(px, wMin.y + 2.0f), ImVec2(px, wMax.y - 2.0f), C::ToU32(C::GoldHover), 1.5f);
                }
            }
            ImGui::Dummy(ImVec2(innerW, chH));
        };

        drawWaveLane("L", 0.0f);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        drawWaveLane("R", 1.3f);
        ImGui::Dummy(ImVec2(0.0f, 4.0f));

        // Bottom Audition & Actor Assign Transport
        bool playingCur = audioEngine.isPreviewPlaying();
        if (playingCur) {
            if (UI::PrimaryButton("Stop", ImVec2(58.0f, 24.0f))) audioEngine.previewStop();
        } else {
            if (UI::OutlineButton("Play", ImVec2(58.0f, 24.0f), false)) {
                if (!_selectedClip.empty()) {
                    audioEngine.previewPlay(_selectedClip, static_cast<AudioBusType>(_previewBusIdx), 0.9f, _previewLoop);
                }
            }
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (UI::OutlineButton("Loop", ImVec2(46.0f, 24.0f), _previewLoop)) _previewLoop = !_previewLoop;
        ImGui::SameLine(0.0f, 5.0f);
        ImGui::PushItemWidth(74.0f);
        const char* bOpts[] = { "Master", "SFX", "Music", "Ambient" };
        ImGui::Combo("##AudBus", &_previewBusIdx, bOpts, 4);
        ImGui::PopItemWidth();

        if (innerW > 290.0f) {
            ImGui::SameLine(0.0f, 6.0f);
            if (UI::PrimaryButton("Assign Actor", ImVec2(std::min(116.0f, ImGui::GetContentRegionAvail().x), 24.0f))) {
                if (!_selectedClip.empty() && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                    auto& o = gameObjects[selectedIndex];
                    o.audio.enabled     = true;
                    o.audio.clipPath    = _selectedClip;
                    o.audio.bus         = static_cast<AudioBusType>(_previewBusIdx);
                    o.audio.spatial3D   = (_previewBusIdx == 1);
                    o.audio.loop        = (_previewBusIdx == 2);
                    o.audio.playOnAwake = true;
                    if (onNotify) onNotify("AudioSource Assigned", o.name + " <- " + clipTitle, 0);
                } else if (onNotify) {
                    onNotify("Select an Actor", "Click an actor in Scene Hierarchy or Viewport first", 2);
                }
            }
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}
*/

} // namespace Cogent::Editor::UI
