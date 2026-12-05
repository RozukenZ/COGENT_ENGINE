#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "AnimationPanel.hpp"
#include "ThemeTokens.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace Cogent::Editor::UI {

using namespace Cogent::Animation;

namespace {

ImU32 PropertyBadgeColor(AnimPropertyType p) {
    switch (p) {
        case AnimPropertyType::Position:       return IM_COL32(218, 92, 92, 255);
        case AnimPropertyType::Rotation:       return IM_COL32(92, 198, 124, 255);
        case AnimPropertyType::Scale:          return IM_COL32(92, 160, 240, 255);
        case AnimPropertyType::Color:          return IM_COL32(212, 175, 55, 255);
        case AnimPropertyType::Emissive:       return IM_COL32(246, 168, 56, 255);
        case AnimPropertyType::LightIntensity: return IM_COL32(252, 214, 96, 255);
        case AnimPropertyType::CameraPosition:
        case AnimPropertyType::CameraFOV:      return IM_COL32(182, 128, 246, 255);
        default:                               return IM_COL32(150, 158, 170, 255);
    }
}

void DrawDiamond(ImDrawList* dl, const ImVec2& c, float r, ImU32 fillCol, ImU32 borderCol) {
    ImVec2 pts[4] = {
        ImVec2(c.x, c.y - r),
        ImVec2(c.x + r, c.y),
        ImVec2(c.x, c.y + r),
        ImVec2(c.x - r, c.y)
    };
    dl->AddConvexPolyFilled(pts, 4, fillCol);
    dl->AddPolyline(pts, 4, borderCol, ImDrawFlags_Closed, 1.25f);
}

} // anonymous namespace

void AnimationPanel::RenderImGui(
    AnimationController& controller,
    std::vector<GameObject>& gameObjects,
    int selectedIndex,
    ObjectPushConstant& selectedObject,
    Camera& camera,
    bool isGamePlaying
) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    if (!ImGui::Begin("Animation Timeline", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
        return;
    }

    AnimationClip& clip = controller.getActiveClip();
    const float topBarH = 36.0f;
    float totalW = ImGui::GetContentRegionAvail().x;
    float totalH = ImGui::GetContentRegionAvail().y;

    auto syncSelectedObj = [&]() {
        if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            selectedObject = gameObjects[selectedIndex].getPushConstant();
        }
    };

    // --- 1. TOP TRANSPORT & KEYFRAMING TOOLBAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
    ImGui::BeginChild("##AnimTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        ImVec2 tMin = ImGui::GetWindowPos();
        ImVec2 tMax(tMin.x + totalW, tMin.y + topBarH);
        tdl->AddLine(ImVec2(tMin.x, tMax.y - 1.0f), ImVec2(tMax.x, tMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(10.0f, 6.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(5.0f, 0.0f));
        const float btnH = 24.0f;

        // Clip Selector Dropdown
        ImGui::PushItemWidth(132.0f);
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

        // Transport Buttons
        ImGui::SameLine();
        if (Theme::SecondaryButton("|<", ImVec2(28.0f, btnH))) {
            controller.setTime(0.0f);
            controller.evaluateAtTime(0.0f, gameObjects, camera);
            syncSelectedObj();
        }
        ImGui::SameLine();
        if (controller.isPlaying) {
            if (Theme::GoldCTAButton("||", ImVec2(34.0f, btnH))) controller.isPlaying = false;
        } else {
            if (Theme::GoldOutlineButton(">", ImVec2(34.0f, btnH), false)) controller.isPlaying = true;
        }
        ImGui::SameLine();
        if (Theme::SecondaryButton("[]", ImVec2(28.0f, btnH))) {
            controller.stopPlayback();
            controller.evaluateAtTime(0.0f, gameObjects, camera);
            syncSelectedObj();
        }
        ImGui::SameLine();
        if (clip.loop) {
            if (Theme::GoldOutlineButton("Loop", ImVec2(44.0f, btnH), true)) clip.loop = false;
        } else {
            if (Theme::SecondaryButton("Loop", ImVec2(44.0f, btnH))) clip.loop = true;
        }
        ImGui::SameLine();
        if (clip.playOnStart) {
            if (Theme::GoldOutlineButton("AutoPlay", ImVec2(66.0f, btnH), true)) clip.playOnStart = false;
        } else {
            if (Theme::SecondaryButton("AutoPlay", ImVec2(66.0f, btnH))) clip.playOnStart = true;
        }

        // Keyframe Recording
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::GoldOutlineButton("* Key (K)", ImVec2(72.0f, btnH), true)) {
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                int cnt = controller.recordActorTransformAndColor(
                    gameObjects[selectedIndex], controller.currentTime,
                    true, true, true, false,
                    static_cast<KeyInterpMode>(_defaultInterpIdx));
                if (onNotify) onNotify("Keyframe Recorded", gameObjects[selectedIndex].name + " (" + std::to_string(cnt) + " tracks @ " + std::to_string(static_cast<int>(std::round(controller.currentTime * clip.fps))) + "f)", 0);
            } else if (onNotify) {
                onNotify("No Actor Selected", "Select an actor in 3D Viewport or Hierarchy to keyframe", 2);
            }
        }
        ImGui::SameLine();
        if (Theme::SecondaryButton("+ Cam", ImVec2(48.0f, btnH))) {
            controller.recordCameraKey(camera, controller.currentTime, static_cast<KeyInterpMode>(_defaultInterpIdx));
            if (onNotify) onNotify("Camera Key Recorded", "Position & FOV captured", 0);
        }

        // Dope Sheet vs Curve Editor Mode Toggle
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::GoldOutlineButton("Dope Sheet", ImVec2(80.0f, btnH), !_curveMode)) _curveMode = false;
        ImGui::SameLine();
        if (Theme::GoldOutlineButton("Curves", ImVec2(62.0f, btnH), _curveMode)) _curveMode = true;

        // Time / Frame Readout + FPS + Duration
        ImGui::SameLine(0.0f, 10.0f);
        int curFrame = static_cast<int>(std::round(controller.currentTime * clip.fps));
        int maxFrame = static_cast<int>(std::round(clip.duration * clip.fps));
        char timeBuf[48];
        snprintf(timeBuf, sizeof(timeBuf), "%03d/%03df (%.2fs)", curFrame, maxFrame, controller.currentTime);
        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImGui::TextColored(C::GoldHover, "%s", timeBuf);
        if (Theme::GetFonts().mono) ImGui::PopFont();

        ImGui::SameLine(0.0f, 8.0f);
        ImGui::PushItemWidth(54.0f);
        int fpsIdx = (clip.fps >= 55.0f) ? 2 : ((clip.fps <= 25.0f) ? 0 : 1);
        const char* fpsOpts[] = { "24", "30", "60" };
        if (ImGui::Combo("##AnimFps", &fpsIdx, fpsOpts, 3)) {
            clip.fps = (fpsIdx == 0) ? 24.0f : ((fpsIdx == 1) ? 30.0f : 60.0f);
        }
        ImGui::PopItemWidth();

        ImGui::SameLine();
        ImGui::PushItemWidth(54.0f);
        if (ImGui::DragFloat("##AnimDur", &clip.duration, 0.1f, 0.5f, 60.0f, "%.1fs")) {
            clip.duration = std::clamp(clip.duration, 0.5f, 60.0f);
        }
        ImGui::PopItemWidth();

        // Demo / Save / Load .canim
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::SecondaryButton("Demo", ImVec2(48.0f, btnH))) {
            controller.buildDemoShowcaseClip(gameObjects);
            controller.isPlaying = true;
            if (onNotify) onNotify("Demo Animation Created", "ShowcaseTurntable playing (Position, Rotation, Color, Emissive)", 0);
        }
        ImGui::SameLine();
        if (Theme::GoldOutlineButton("Save", ImVec2(46.0f, btnH), false)) {
            std::string path = "Animations/" + clip.name + ".canim";
            bool ok = clip.saveToFile(path);
            if (onNotify) onNotify(ok ? "Animation Saved" : "Save Failed", path, ok ? 0 : 2);
        }
        ImGui::SameLine();
        if (Theme::SecondaryButton("Load", ImVec2(46.0f, btnH))) {
            ImGui::OpenPopup("##AnimLoadPopup");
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

    const float bodyH   = std::max(60.0f, totalH - topBarH);
    const float leftW   = (totalW > 520.0f) ? 236.0f : 160.0f;
    const float rightW  = std::max(100.0f, totalW - leftW);
    const float rulerH  = 24.0f;
    const float rowH    = 26.0f;

    // --- 2. LEFT PANEL: TRACK HIERARCHY & + ADD TRACK ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##AnimTracks", ImVec2(leftW, bodyH), true, ImGuiWindowFlags_NoScrollbar);
    {
        // Header matching rulerH
        ImGui::SetCursorPos(ImVec2(8.0f, 3.0f));
        if (Theme::GoldOutlineButton("+ Add Track", ImVec2(92.0f, 20.0f), false)) {
            ImGui::OpenPopup("##AddTrackPopup");
        }
        ImGui::SameLine(0.0f, 6.0f);
        ImGui::TextColored(C::TextMuted, "%zu Tracks", clip.tracks.size());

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
                ldl->AddRectFilled(rowMin, rowMax, IM_COL32(24, 27, 33, 255));
            }

            // Color-coded Property Tag Pill
            ImU32 pCol = PropertyBadgeColor(tr.property);
            ImVec2 tagMin(rowMin.x + 8.0f, rowMin.y + 4.0f);
            ImVec2 tagMax(tagMin.x + 34.0f, rowMin.y + rowH - 4.0f);
            ldl->AddRectFilled(tagMin, tagMax, pCol, 3.0f);
            ldl->AddText(ImVec2(tagMin.x + 5.0f, tagMin.y + 2.0f), IM_COL32(11, 12, 14, 255), AnimPropertyTag(tr.property));

            ImGui::SetCursorScreenPos(ImVec2(tagMax.x + 6.0f, rowMin.y + 4.0f));
            std::string label = tr.actorName + " (" + std::to_string(tr.keyframes.size()) + ")";
            if (ImGui::Selectable((label + "##TrSel").c_str(), sel, 0, ImVec2(leftW - 96.0f, rowH - 6.0f))) {
                _selectedTrackIdx = ti;
                _selectedKeyIdx = -1;
            }

            ImGui::SetCursorScreenPos(ImVec2(rowMax.x - 46.0f, rowMin.y + 3.0f));
            if (tr.muted) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.95f, 0.40f, 0.40f, 1.0f));
            if (ImGui::SmallButton("M")) tr.muted = !tr.muted;
            if (tr.muted) ImGui::PopStyleColor();
            ImGui::SameLine(0.0f, 3.0f);
            if (ImGui::SmallButton("x")) deleteTrackIdx = ti;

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

    // --- 3. RIGHT PANEL: TIMELINE RULER + DOPE SHEET OR CURVE EDITOR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##AnimTimeline", ImVec2(rightW, bodyH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 tlMin = ImGui::GetCursorScreenPos();
        ImVec2 tlSz  = ImGui::GetContentRegionAvail();
        if (tlSz.x < 60.0f) tlSz.x = 60.0f;
        if (tlSz.y < 40.0f) tlSz.y = 40.0f;
        ImVec2 tlMax(tlMin.x + tlSz.x, tlMin.y + tlSz.y);

        const float padL = 14.0f;
        const float padR = 14.0f;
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

        // Ruler background
        ImVec2 rulerMax(tlMax.x, tlMin.y + rulerH);
        dl->AddRectFilled(tlMin, rulerMax, C::ToU32(C::SurfaceL1));
        dl->AddLine(ImVec2(tlMin.x, rulerMax.y), ImVec2(tlMax.x, rulerMax.y), C::ToU32(C::BorderDefault), 1.0f);

        // Draw Time Ticks & Vertical Gridlines
        int numMajor = std::max(2, static_cast<int>(std::ceil(dur)));
        float majorStep = (numMajor > 12) ? 2.0f : ((numMajor > 6) ? 1.0f : 0.5f);
        for (float t = 0.0f; t <= dur + 0.001f; t += majorStep) {
            float x = timeToX(t);
            dl->AddLine(ImVec2(x, tlMin.y + 12.0f), ImVec2(x, rulerMax.y), C::ToU32(C::TextMuted), 1.0f);
            dl->AddLine(ImVec2(x, rulerMax.y), ImVec2(x, tlMax.y), IM_COL32(34, 38, 46, 140), 1.0f);
            char lbl[16];
            snprintf(lbl, sizeof(lbl), "%.1fs", t);
            dl->AddText(ImVec2(x + 3.0f, tlMin.y + 4.0f), C::ToU32(C::TextSecondary), lbl);
        }

        // Ruler Scrubbing Interaction
        ImVec2 mp = ImGui::GetMousePos();
        bool hoveredTimeline = ImGui::IsWindowHovered();
        bool overRuler = hoveredTimeline && (mp.y >= tlMin.y && mp.y <= rulerMax.y && mp.x >= tlMin.x && mp.x <= tlMax.x);
        if (overRuler && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _draggingPlayhead = true;
            controller.isPlaying = false;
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
            // ======================== DOPE SHEET MODE ========================
            for (int ti = 0; ti < static_cast<int>(clip.tracks.size()); ++ti) {
                auto& tr = clip.tracks[ti];
                float y0 = areaMin.y + static_cast<float>(ti) * rowH;
                float y1 = y0 + rowH;
                if (y0 > areaMax.y) break;

                if (ti == _selectedTrackIdx) {
                    dl->AddRectFilled(ImVec2(areaMin.x, y0), ImVec2(areaMax.x, y1), C::ToU32(C::GoldSubtle));
                } else if (ti % 2 == 1) {
                    dl->AddRectFilled(ImVec2(areaMin.x, y0), ImVec2(areaMax.x, y1), IM_COL32(18, 20, 25, 255));
                }
                dl->AddLine(ImVec2(areaMin.x, y1), ImVec2(areaMax.x, y1), IM_COL32(30, 34, 42, 200), 1.0f);

                // Span bar between first and last keyframe
                if (tr.keyframes.size() >= 2) {
                    float sx0 = timeToX(tr.keyframes.front().time);
                    float sx1 = timeToX(tr.keyframes.back().time);
                    dl->AddRectFilled(ImVec2(sx0, y0 + rowH * 0.36f), ImVec2(sx1, y0 + rowH * 0.64f), IM_COL32(212, 175, 55, 42), 2.0f);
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
                    ImU32 bdrCol  = (sel || hov) ? IM_COL32(255, 250, 225, 255) : IM_COL32(18, 20, 24, 255);
                    DrawDiamond(dl, ImVec2(kx, cy), sel ? 6.5f : 5.5f, fillCol, bdrCol);
                }

                // Double-click empty lane to insert keyframe at cursor time
                if (!hitAnyDiamond && hoveredTimeline && mp.y >= y0 && mp.y <= y1 && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
                    float tIns = xToTime(mp.x);
                    glm::vec4 curV = tr.evaluate(tIns);
                    tr.setOrInsertKeyframe(tIns, curV, static_cast<KeyInterpMode>(_defaultInterpIdx));
                    _selectedTrackIdx = ti;
                }
            }

            // Drag keyframe horizontally to retime
            if (_draggingKey) {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left) && _dragTrackIdx >= 0 && _dragTrackIdx < static_cast<int>(clip.tracks.size())) {
                    auto& tr = clip.tracks[_dragTrackIdx];
                    if (_dragKeyIdx >= 0 && _dragKeyIdx < static_cast<int>(tr.keyframes.size())) {
                        float newT = xToTime(mp.x);
                        tr.keyframes[_dragKeyIdx].time = newT;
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
                dl->AddText(ImVec2(areaMin.x + 20.0f, areaMin.y + 18.0f), C::ToU32(C::TextMuted),
                    "No tracks yet. Select an actor and press 'K' (or '* Key (K)' / 'Demo') to create keyframe tracks!");
            }
        } else {
            // ======================== CURVE EDITOR MODE ========================
            if (_selectedTrackIdx < 0 || _selectedTrackIdx >= static_cast<int>(clip.tracks.size())) {
                _selectedTrackIdx = clip.tracks.empty() ? -1 : 0;
            }

            if (_selectedTrackIdx >= 0 && _selectedTrackIdx < static_cast<int>(clip.tracks.size())) {
                auto& tr = clip.tracks[_selectedTrackIdx];
                int nCh = AnimPropertyChannelCount(tr.property);

                // Compute Y value bounds across all keyframes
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
                    float n = (v - vMin) / std::max(1e-4f, vMax - vMin);
                    return areaMax.y - cPadY - n * cH;
                };
                auto yToVal = [&](float y) -> float {
                    float n = (areaMax.y - cPadY - y) / cH;
                    return vMin + n * (vMax - vMin);
                };

                // Horizontal value gridlines
                for (int g = 0; g <= 4; ++g) {
                    float frac = static_cast<float>(g) / 4.0f;
                    float v = vMin + frac * (vMax - vMin);
                    float gy = valToY(v);
                    dl->AddLine(ImVec2(areaMin.x, gy), ImVec2(areaMax.x, gy), IM_COL32(34, 38, 46, 150), 1.0f);
                    char vbuf[24];
                    snprintf(vbuf, sizeof(vbuf), "%.2f", v);
                    dl->AddText(ImVec2(areaMin.x + 4.0f, gy - 12.0f), C::ToU32(C::TextMuted), vbuf);
                }

                const ImU32 chCols[3] = {
                    IM_COL32(230, 86, 86, 255),   // X = Red
                    IM_COL32(82, 208, 126, 255),  // Y = Green
                    IM_COL32(84, 166, 248, 255)   // Z = Blue
                };

                // Plot exact sampled curves (120 segments)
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

                    // Keyframe curve control handles (draggable in X and Y!)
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
                        dl->AddCircle(pt, hov ? 5.5f : 4.2f, IM_COL32(15, 17, 20, 255), 14, 1.3f);
                    }
                }

                // Drag curve point in X (time) & Y (value)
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

                // Track Curve Legend top-right
                std::string legend = tr.actorName + " : " + AnimPropertyLabel(tr.property) + "  (Drag points to sculpt curves)";
                ImVec2 lSz = ImGui::CalcTextSize(legend.c_str());
                dl->AddText(ImVec2(areaMax.x - lSz.x - 14.0f, areaMin.y + 6.0f), C::ToU32(C::GoldHover), legend.c_str());
            } else {
                dl->AddText(ImVec2(areaMin.x + 20.0f, areaMin.y + 18.0f), C::ToU32(C::TextMuted),
                    "Select a track on the left (or click 'Demo') to edit animation curves.");
            }
        }

        // Right-Click Keyframe Context Menu (Interpolation Mode + Delete)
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

        // Draw Metallic Gold Playhead Line + Handle
        float phX = timeToX(controller.currentTime);
        dl->AddLine(ImVec2(phX, tlMin.y + 8.0f), ImVec2(phX, tlMax.y), C::ToU32(C::GoldPrimary), 1.8f);
        DrawDiamond(dl, ImVec2(phX, tlMin.y + 12.0f), 6.0f, C::ToU32(C::GoldHover), IM_COL32(11, 12, 14, 255));

        ImGui::SetCursorScreenPos(tlMin);
        ImGui::Dummy(ImVec2(1.0f, 1.0f));
        dl->PopClipRect();
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
}

} // namespace Cogent::Editor::UI
