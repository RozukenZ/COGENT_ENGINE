#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ViewportUIRenderer.hpp"
#include "ThemeComponents.hpp"
#include "../../Core/Logger.hpp"
#include "../../Core/Localization.hpp"
#include "../../Core/UITween.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>

namespace Cogent::Editor::UI {

namespace C = Cogent::UI::Colors;

namespace {

ImU32 Vec4ToU32(const glm::vec4& col) {
    ImVec4 v(
        std::clamp(col.r, 0.0f, 1.0f),
        std::clamp(col.g, 0.0f, 1.0f),
        std::clamp(col.b, 0.0f, 1.0f),
        std::clamp(col.a, 0.0f, 1.0f));
    return C::ToU32(v);
}

int FindActorIdxById(const std::vector<GameObject>& objs, int id) {
    if (id < 0) return -1;
    for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
        if (objs[i].id == id) return i;
    }
    return -1;
}

glm::vec2 ResolveCanvasRefRes(const std::vector<GameObject>& objs, int actorIdx) {
    int cur = actorIdx;
    int guard = 0;
    while (cur >= 0 && cur < static_cast<int>(objs.size()) && guard < 16) {
        const auto& o = objs[cur];
        if (o.hasUIWidget && o.uiWidget.type == Cogent::UIWidgetType::Canvas) {
            return glm::max(o.uiWidget.refResolution, glm::vec2(320.0f, 240.0f));
        }
        cur = FindActorIdxById(objs, o.parentId);
        ++guard;
    }
    for (const auto& o : objs) {
        if (o.hasUIWidget && o.visible && o.uiWidget.type == Cogent::UIWidgetType::Canvas) {
            return glm::max(o.uiWidget.refResolution, glm::vec2(320.0f, 240.0f));
        }
    }
    return glm::vec2(1920.0f, 1080.0f);
}

bool IsHierarchyVisible(const std::vector<GameObject>& objs, int actorIdx) {
    int cur = actorIdx;
    int guard = 0;
    while (cur >= 0 && cur < static_cast<int>(objs.size()) && guard < 16) {
        if (!objs[cur].visible) return false;
        cur = FindActorIdxById(objs, objs[cur].parentId);
        ++guard;
    }
    return true;
}

std::vector<int> CollectSortedUIActors(const std::vector<GameObject>& objs) {
    std::vector<int> indices;
    indices.reserve(objs.size());
    for (int i = 0; i < static_cast<int>(objs.size()); ++i) {
        if (objs[i].hasUIWidget && IsHierarchyVisible(objs, i)) {
            indices.push_back(i);
        }
    }
    std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
        return objs[a].uiWidget.zOrder < objs[b].uiWidget.zOrder;
    });
    return indices;
}

} // namespace

UIWidgetScreenRect ViewportUIRenderer::ComputeWidgetRect(
    const std::vector<GameObject>& gameObjects,
    int actorIdx,
    const glm::vec2& vpMin,
    const glm::vec2& vpSize)
{
    UIWidgetScreenRect out{};
    if (actorIdx < 0 || actorIdx >= static_cast<int>(gameObjects.size())) return out;
    const auto& obj = gameObjects[actorIdx];
    const auto& rt  = obj.uiWidget.rect;

    const glm::vec2 refRes = ResolveCanvasRefRes(gameObjects, actorIdx);
    const float scale = std::max(0.1f, std::min(vpSize.x / refRes.x, vpSize.y / refRes.y));

    glm::vec2 parentMin  = vpMin;
    glm::vec2 parentSize = vpSize;

    // Nested UI parent support (e.g., Button inside Panel inside Canvas)
    int parentIdx = FindActorIdxById(gameObjects, obj.parentId);
    if (parentIdx >= 0 && parentIdx != actorIdx && gameObjects[parentIdx].hasUIWidget) {
        // Guard against any parent cycle
        bool cyclic = false;
        int walk = parentIdx;
        for (int g = 0; g < 16 && walk >= 0; ++g) {
            if (walk == actorIdx) { cyclic = true; break; }
            walk = FindActorIdxById(gameObjects, gameObjects[walk].parentId);
        }
        if (!cyclic) {
            UIWidgetScreenRect pRect = ComputeWidgetRect(gameObjects, parentIdx, vpMin, vpSize);
            parentMin  = pRect.min;
            parentSize = pRect.size();

            // [FIX-83] Automatic Retained Layout Group (HBox / VBox / Grid — guaranteed 0 px overlap!)
            const auto& pw = gameObjects[parentIdx].uiWidget;
            if (pw.layoutMode >= 1 && pw.layoutMode <= 3) {
                std::vector<int> siblings;
                for (int si = 0; si < static_cast<int>(gameObjects.size()); ++si) {
                    if (gameObjects[si].hasUIWidget && gameObjects[si].visible &&
                        gameObjects[si].parentId == gameObjects[parentIdx].id) {
                        siblings.push_back(si);
                    }
                }
                size_t myOrder = 0;
                for (size_t k = 0; k < siblings.size(); ++k) {
                    if (siblings[k] == actorIdx) { myOrder = k; break; }
                }
                Cogent::Core::UILayoutGroupConfig lcfg{};
                lcfg.mode        = static_cast<Cogent::Core::UILayoutGroupMode>(pw.layoutMode);
                lcfg.padding     = pw.layoutPadding * pRect.canvasScale;
                lcfg.spacing     = pw.layoutSpacing * pRect.canvasScale;
                lcfg.gridColumns = std::max(1, pw.gridColumns);
                Cogent::Core::UIRect2D pBox{ pRect.min, pRect.max };
                auto solved = Cogent::Core::UILayoutSolver::SolveChildren(pBox, lcfg, siblings.size());
                if (myOrder < solved.size()) {
                    glm::vec2 scrollShift(0.0f, pw.clipChildren ? -pw.scrollOffsetY * pRect.canvasScale : 0.0f);
                    out.min         = solved[myOrder].min + scrollShift;
                    out.max         = solved[myOrder].max + scrollShift;
                    out.anchorMinPx = pRect.min;
                    out.anchorMaxPx = pRect.max;
                    out.canvasScale = pRect.canvasScale;
                    return out;
                }
            }
        }
    }

    const glm::vec2 aMinPx = parentMin + rt.anchorMin * parentSize;
    const glm::vec2 aMaxPx = parentMin + rt.anchorMax * parentSize;
    glm::vec2 sz = (aMaxPx - aMinPx) + rt.sizeDelta * scale;
    sz.x = std::max(sz.x, 8.0f);
    sz.y = std::max(sz.y, 8.0f);

    // [OLD CODE] const glm::vec2 rMin = aMinPx + rt.anchoredPos * scale - sz * rt.pivot;
    // Exact Unity uGUI RectTransform formula: anchor pivot interpolates between anchorMin and anchorMax so Stretch mode (0,0)-(1,1) stays centered at [parentMin, parentMax]!
    const glm::vec2 anchorPivotPx = glm::mix(aMinPx, aMaxPx, rt.pivot);
    const glm::vec2 rMin = anchorPivotPx + rt.anchoredPos * scale - sz * rt.pivot;
    const glm::vec2 rMax = rMin + sz;

    out.min         = rMin;
    out.max         = rMax;
    out.anchorMinPx = aMinPx;
    out.anchorMaxPx = aMaxPx;
    out.canvasScale = scale;
    return out;
}

bool ViewportUIRenderer::ExecuteWidgetOnClick(
    std::vector<GameObject>& gameObjects,
    int buttonActorIdx,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    if (buttonActorIdx < 0 || buttonActorIdx >= static_cast<int>(gameObjects.size())) return false;
    auto& btn = gameObjects[buttonActorIdx];
    if (!btn.hasUIWidget || btn.uiWidget.type != Cogent::UIWidgetType::Button || !btn.uiWidget.interactable) {
        return false;
    }

    btn.uiWidget.clickCount++;
    const auto action = btn.uiWidget.onClickAction;
    const std::string& param = btn.uiWidget.onClickParam;

    switch (action) {
        case Cogent::UIOnClickAction::None:
            return true;
        case Cogent::UIOnClickAction::LogMessage: {
            std::string msg = param.empty() ? (btn.name + " clicked!") : param;
            LOG_INFO("[UI-ONCLICK] " + btn.name + ": " + msg);
            if (onToast) onToast("UI Button OnClick", msg, 0);
            return true;
        }
        case Cogent::UIOnClickAction::ToggleObjectActive: {
            bool found = false;
            for (auto& o : gameObjects) {
                if (o.name == param) {
                    o.visible = !o.visible;
                    found = true;
                    LOG_INFO("[UI-ONCLICK] Toggled '" + o.name + "' visible=" + (o.visible ? "true" : "false"));
                    if (onToast) onToast("UI Toggle Object", o.name + (o.visible ? " -> Visible" : " -> Hidden"), 0);
                    break;
                }
            }
            if (!found && onToast) onToast("UI Toggle Object", "Target actor not found: " + param, 2);
            return true;
        }
        case Cogent::UIOnClickAction::PlayAnimationState: {
            LOG_INFO("[UI-ONCLICK] Trigger Animation State: " + param);
            if (onToast) onToast("UI Trigger Anim", "State: " + (param.empty() ? "(Default)" : param), 0);
            return true;
        }
        case Cogent::UIOnClickAction::IncrementProgress: {
            GameObject* progTarget = nullptr;
            for (auto& o : gameObjects) {
                if (o.hasUIWidget && o.uiWidget.type == Cogent::UIWidgetType::ProgressBar) {
                    if (param.empty() || o.name == param) { progTarget = &o; break; }
                }
            }
            if (!progTarget) {
                for (auto& o : gameObjects) {
                    if (o.hasUIWidget && o.uiWidget.type == Cogent::UIWidgetType::ProgressBar) {
                        progTarget = &o; break;
                    }
                }
            }
            if (progTarget) {
                progTarget->uiWidget.fillAmount += 0.10f;
                if (progTarget->uiWidget.fillAmount > 1.001f) progTarget->uiWidget.fillAmount = 0.0f;
                int pct = static_cast<int>(progTarget->uiWidget.fillAmount * 100.0f + 0.5f);
                if (onToast) onToast("UI Progress Updated", progTarget->name + " = " + std::to_string(pct) + "%", 0);
            }
            return true;
        }
        case Cogent::UIOnClickAction::CallLuauFunction: {
            LOG_INFO("[UI-ONCLICK] Call Luau Function: " + param);
            if (onToast) onToast("UI Luau Callback", "Invoked: " + (param.empty() ? "OnUIClick()" : param), 0);
            return true;
        }
    }
    return true;
}

ViewportUIInteractionResult ViewportUIRenderer::SimulatePlayClick(
    std::vector<GameObject>& gameObjects,
    const glm::vec2& vpMin,
    const glm::vec2& vpSize,
    const glm::vec2& mouseScreenPos,
    const std::function<void(const std::string&, const std::string&, int)>& onToast)
{
    ViewportUIInteractionResult res{};
    auto sorted = CollectSortedUIActors(gameObjects);
    // Front-to-back Z-order hit test!
    for (int ri = static_cast<int>(sorted.size()) - 1; ri >= 0; --ri) {
        int idx = sorted[ri];
        const auto& w = gameObjects[idx].uiWidget;
        if (!w.raycastTarget || w.type == Cogent::UIWidgetType::Canvas) continue;
        UIWidgetScreenRect r = ComputeWidgetRect(gameObjects, idx, vpMin, vpSize);
        if (r.contains(mouseScreenPos)) {
            res.consumedMouse   = true;
            res.clickedActorIdx = idx;
            if (w.type == Cogent::UIWidgetType::Button && w.interactable) {
                res.firedOnClick = ExecuteWidgetOnClick(gameObjects, idx, onToast);
            }
            break;
        }
    }
    return res;
}

ViewportUIInteractionResult ViewportUIRenderer::RenderAndInteract(
    ImDrawList* dl,
    std::vector<GameObject>& gameObjects,
    int& selectedIndex,
    std::vector<int>& selectedIndices,
    bool isPlaying,
    bool isViewportHovered,
    const ImVec2& vpMinIm,
    const ImVec2& vpSizeIm,
    const std::function<void()>& onBeginUndo,
    const std::function<void(const std::string&, const std::string&, int)>& onToast,
    const glm::mat4* viewMatrix,
    const glm::mat4* projMatrix)
{
    ViewportUIInteractionResult result{};
    if (!dl || vpSizeIm.x < 16.0f || vpSizeIm.y < 16.0f) return result;

    auto sorted = CollectSortedUIActors(gameObjects);
    if (sorted.empty()) {
        m_dragMode = DragMode::None;
        m_dragActorId = -1;
        m_pressedButtonId = -1;
        return result;
    }

    const glm::vec2 vpMin(vpMinIm.x, vpMinIm.y);
    const glm::vec2 vpSize(vpSizeIm.x, vpSizeIm.y);
    const ImVec2 vpMaxIm(vpMinIm.x + vpSizeIm.x, vpMinIm.y + vpSizeIm.y);
    const ImGuiIO& io = ImGui::GetIO();
    const glm::vec2 mousePos(io.MousePos.x, io.MousePos.y);
    const bool lmbClicked  = ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const bool lmbDown     = ImGui::IsMouseDown(ImGuiMouseButton_Left);
    const bool lmbReleased = ImGui::IsMouseReleased(ImGuiMouseButton_Left);

    // Precompute screen rects for all visible UI widgets (including [FIX-83] World-Space Projection!)
    std::vector<UIWidgetScreenRect> rects(sorted.size());
    std::vector<uint8_t> widgetOnScreen(sorted.size(), 1u);
    for (size_t i = 0; i < sorted.size(); ++i) {
        const int aIdx = sorted[i];
        auto& obj = gameObjects[aIdx];
        auto& w   = obj.uiWidget;
        // Advance optional UI Tween timer smoothly
        if (w.tweenOnShow && w.tweenElapsed < w.tweenDuration) {
            w.tweenElapsed = std::min(w.tweenDuration, w.tweenElapsed + std::max(0.0f, io.DeltaTime));
        }
        rects[i] = ComputeWidgetRect(gameObjects, aIdx, vpMin, vpSize);
        if (w.worldSpace && viewMatrix && projMatrix) {
            glm::vec3 anchorPos = glm::vec3(obj.model[3]);
            const int fIdx = FindActorIdxById(gameObjects, w.worldFollowActorId);
            if (fIdx >= 0) anchorPos = glm::vec3(gameObjects[fIdx].model[3]);
            const auto projRes = Cogent::Core::WorldToScreenProjector::Project(
                anchorPos + w.worldOffset, *viewMatrix, *projMatrix, vpMin, vpSize, false);
            if (!projRes.visible) {
                widgetOnScreen[i] = 0u;
            } else {
                const glm::vec2 halfSz = rects[i].size() * 0.5f;
                rects[i].min = projRes.screenPos - halfSz;
                rects[i].max = projRes.screenPos + halfSz;
            }
        }
    }

    // Determine topmost hovered interactive/raycast widget (front-to-back!)
    int topHoverSortedPos = -1;
    if (isViewportHovered) {
        for (int ri = static_cast<int>(sorted.size()) - 1; ri >= 0; --ri) {
            const auto& w = gameObjects[sorted[ri]].uiWidget;
            if (isPlaying) {
                if (!w.raycastTarget || w.type == Cogent::UIWidgetType::Canvas) continue;
            } else {
                if (w.type == Cogent::UIWidgetType::Canvas) continue;
            }
            if (rects[ri].contains(mousePos)) {
                topHoverSortedPos = ri;
                break;
            }
        }
    }

    // -------------------------------------------------------------------------
    // PLAY MODE: Runtime UI Interaction & Strict Input Consumption
    // -------------------------------------------------------------------------
    if (isPlaying) {
        m_dragMode = DragMode::None;
        m_dragActorId = -1;
        if (topHoverSortedPos >= 0) {
            int actorIdx = sorted[topHoverSortedPos];
            auto& w = gameObjects[actorIdx].uiWidget;
            result.consumedMouse = true;
            if (w.clipChildren && std::abs(io.MouseWheel) > 1e-4f) {
                w.scrollOffsetY = std::max(0.0f, w.scrollOffsetY - io.MouseWheel * 28.0f);
            }
            if (w.type == Cogent::UIWidgetType::Button && w.interactable) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (lmbClicked) {
                    m_pressedButtonId = gameObjects[actorIdx].id;
                    m_focusedWidgetId = gameObjects[actorIdx].id;
                    result.clickedActorIdx = actorIdx;
                }
                if (lmbReleased && m_pressedButtonId == gameObjects[actorIdx].id) {
                    result.firedOnClick = ExecuteWidgetOnClick(gameObjects, actorIdx, onToast);
                    result.clickedActorIdx = actorIdx;
                }
            } else if (w.type == Cogent::UIWidgetType::Checkbox && w.interactable) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (lmbClicked) {
                    w.checkboxChecked = !w.checkboxChecked;
                    m_focusedWidgetId = gameObjects[actorIdx].id;
                    result.clickedActorIdx = actorIdx;
                }
            } else if (w.type == Cogent::UIWidgetType::Slider && w.interactable) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
                if (lmbDown) {
                    const auto& sr = rects[static_cast<size_t>(topHoverSortedPos)];
                    const float frac = std::clamp((mousePos.x - sr.min.x) / std::max(sr.size().x, 1.0f), 0.0f, 1.0f);
                    w.sliderValue = w.sliderMin + frac * (w.sliderMax - w.sliderMin);
                    m_focusedWidgetId = gameObjects[actorIdx].id;
                    result.clickedActorIdx = actorIdx;
                }
            } else if (w.type == Cogent::UIWidgetType::Dropdown && w.interactable) {
                ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                if (lmbClicked) {
                    int optCount = 1;
                    for (char ch : w.dropdownOptions) if (ch == ',') ++optCount;
                    w.dropdownIndex = (w.dropdownIndex + 1) % std::max(1, optCount);
                    m_focusedWidgetId = gameObjects[actorIdx].id;
                    result.clickedActorIdx = actorIdx;
                }
            }
        }
        // [FIX-83] Spatial Gamepad / Keyboard Arrow Focus Navigation in Play Mode
        {
            glm::vec2 navDir(0.0f);
            if (ImGui::IsKeyPressed(ImGuiKey_RightArrow)) navDir.x += 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_LeftArrow))  navDir.x -= 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_DownArrow))  navDir.y += 1.0f;
            if (ImGui::IsKeyPressed(ImGuiKey_UpArrow))    navDir.y -= 1.0f;
            if (glm::length(navDir) > 0.5f) {
                std::vector<Cogent::Core::UIRect2D> focusRects;
                std::vector<int> focusActorIds;
                int curFocusIdx = -1;
                for (size_t i = 0; i < sorted.size(); ++i) {
                    const auto& fw = gameObjects[sorted[i]].uiWidget;
                    if (!fw.interactable || fw.type == Cogent::UIWidgetType::Canvas || fw.type == Cogent::UIWidgetType::Text) continue;
                    if (gameObjects[sorted[i]].id == m_focusedWidgetId) curFocusIdx = static_cast<int>(focusRects.size());
                    focusRects.push_back({ rects[i].min, rects[i].max });
                    focusActorIds.push_back(gameObjects[sorted[i]].id);
                }
                const int nextF = Cogent::Core::UIFocusNavigator::FindNextFocus(focusRects, curFocusIdx, navDir);
                if (nextF >= 0 && nextF < static_cast<int>(focusActorIds.size())) {
                    m_focusedWidgetId = focusActorIds[static_cast<size_t>(nextF)];
                }
            }
        }
        if (!lmbDown) m_pressedButtonId = -1;
    } else {
        // ---------------------------------------------------------------------
        // EDIT MODE: 8-Handle Resize, Body Drag & Click-to-Select UI Designer!
        // ---------------------------------------------------------------------
        m_pressedButtonId = -1;
        auto getHandlePts = [](const UIWidgetScreenRect& r, ImVec2 outH[8]) {
            float mx = (r.min.x + r.max.x) * 0.5f;
            float my = (r.min.y + r.max.y) * 0.5f;
            outH[0] = ImVec2(r.min.x, r.min.y); // TL
            outH[1] = ImVec2(mx,      r.min.y); // TC
            outH[2] = ImVec2(r.max.x, r.min.y); // TR
            outH[3] = ImVec2(r.min.x, my);      // ML
            outH[4] = ImVec2(r.max.x, my);      // MR
            outH[5] = ImVec2(r.min.x, r.max.y); // BL
            outH[6] = ImVec2(mx,      r.max.y); // BC
            outH[7] = ImVec2(r.max.x, r.max.y); // BR
        };

        // 1. Continue active drag/resize
        if (m_dragMode != DragMode::None && m_dragActorId >= 0) {
            int dIdx = FindActorIdxById(gameObjects, m_dragActorId);
            if (!lmbDown || dIdx < 0 || !gameObjects[dIdx].hasUIWidget) {
                m_dragMode    = DragMode::None;
                m_dragActorId = -1;
            } else {
                result.consumedMouse  = true;
                result.modifiedLayout = true;
                UIWidgetScreenRect curRect = ComputeWidgetRect(gameObjects, dIdx, vpMin, vpSize);
                float invScale = 1.0f / std::max(curRect.canvasScale, 0.1f);
                glm::vec2 deltaRef = (mousePos - m_dragStartMouse) * invScale;
                auto& rt = gameObjects[dIdx].uiWidget.rect;

                if (m_dragMode == DragMode::Move) {
                    rt.anchoredPos = m_dragStartPos + deltaRef;
                } else {
                    glm::vec2 newSz  = m_dragStartSize;
                    glm::vec2 newPos = m_dragStartPos;
                    const bool left   = (m_dragMode == DragMode::ResizeTL || m_dragMode == DragMode::ResizeML || m_dragMode == DragMode::ResizeBL);
                    const bool right  = (m_dragMode == DragMode::ResizeTR || m_dragMode == DragMode::ResizeMR || m_dragMode == DragMode::ResizeBR);
                    const bool top    = (m_dragMode == DragMode::ResizeTL || m_dragMode == DragMode::ResizeTC || m_dragMode == DragMode::ResizeTR);
                    const bool bottom = (m_dragMode == DragMode::ResizeBL || m_dragMode == DragMode::ResizeBC || m_dragMode == DragMode::ResizeBR);
                    if (right) {
                        newSz.x = std::max(24.0f, m_dragStartSize.x + deltaRef.x);
                        newPos.x = m_dragStartPos.x + (newSz.x - m_dragStartSize.x) * rt.pivot.x;
                    }
                    if (left) {
                        newSz.x = std::max(24.0f, m_dragStartSize.x - deltaRef.x);
                        newPos.x = m_dragStartPos.x - (newSz.x - m_dragStartSize.x) * (1.0f - rt.pivot.x);
                    }
                    if (bottom) {
                        newSz.y = std::max(18.0f, m_dragStartSize.y + deltaRef.y);
                        newPos.y = m_dragStartPos.y + (newSz.y - m_dragStartSize.y) * rt.pivot.y;
                    }
                    if (top) {
                        newSz.y = std::max(18.0f, m_dragStartSize.y - deltaRef.y);
                        newPos.y = m_dragStartPos.y - (newSz.y - m_dragStartSize.y) * (1.0f - rt.pivot.y);
                    }
                    rt.sizeDelta   = newSz;
                    rt.anchoredPos = newPos;
                }
            }
        } else if (isViewportHovered) {
            // 2. Check selected UI widget's 8 resize handles FIRST
            bool hitHandle = false;
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                gameObjects[selectedIndex].hasUIWidget &&
                gameObjects[selectedIndex].uiWidget.type != Cogent::UIWidgetType::Canvas)
            {
                UIWidgetScreenRect selRect = ComputeWidgetRect(gameObjects, selectedIndex, vpMin, vpSize);
                ImVec2 hPts[8];
                getHandlePts(selRect, hPts);
                for (int hi = 0; hi < 8; ++hi) {
                    if (std::abs(mousePos.x - hPts[hi].x) <= 7.0f && std::abs(mousePos.y - hPts[hi].y) <= 7.0f) {
                        hitHandle = true;
                        result.consumedMouse = true;
                        ImGui::SetMouseCursor((hi == 1 || hi == 6) ? ImGuiMouseCursor_ResizeNS
                                            : ((hi == 3 || hi == 4) ? ImGuiMouseCursor_ResizeEW : ImGuiMouseCursor_ResizeAll));
                        if (lmbClicked) {
                            if (onBeginUndo) onBeginUndo();
                            m_dragMode       = static_cast<DragMode>(static_cast<int>(DragMode::ResizeTL) + hi);
                            m_dragActorId    = gameObjects[selectedIndex].id;
                            m_dragStartMouse = mousePos;
                            m_dragStartPos   = gameObjects[selectedIndex].uiWidget.rect.anchoredPos;
                            m_dragStartSize  = gameObjects[selectedIndex].uiWidget.rect.sizeDelta;
                        }
                        break;
                    }
                }
            }

            // 3. Otherwise check body click / drag on hovered UI widget
            if (!hitHandle && topHoverSortedPos >= 0) {
                int hitActorIdx = sorted[topHoverSortedPos];
                result.consumedMouse = true;
                if (lmbClicked) {
                    selectedIndex = hitActorIdx;
                    selectedIndices = { hitActorIdx };
                    result.clickedActorIdx = hitActorIdx;
                    if (onBeginUndo) onBeginUndo();
                    m_dragMode       = DragMode::Move;
                    m_dragActorId    = gameObjects[hitActorIdx].id;
                    m_dragStartMouse = mousePos;
                    m_dragStartPos   = gameObjects[hitActorIdx].uiWidget.rect.anchoredPos;
                    m_dragStartSize  = gameObjects[hitActorIdx].uiWidget.rect.sizeDelta;
                }
            }
        }
    }

    // -------------------------------------------------------------------------
    // RENDER ALL UI WIDGETS IN Z-ORDER ASCENDING (Clipped strictly to Viewport!)
    // -------------------------------------------------------------------------
    dl->PushClipRect(vpMinIm, vpMaxIm, true);
    ImFont* font = ImGui::GetFont();

    for (size_t si = 0; si < sorted.size(); ++si) {
        if (!widgetOnScreen[si]) continue;
        const int actorIdx = sorted[si];
        const auto& obj = gameObjects[actorIdx];
        const auto& w   = obj.uiWidget;
        // Recompute rect if we just dragged it this frame so rendering has 0-frame lag!
        UIWidgetScreenRect r = (result.modifiedLayout && obj.id == m_dragActorId)
            ? ComputeWidgetRect(gameObjects, actorIdx, vpMin, vpSize) : rects[si];

        // [FIX-83] Optional Cubic-Bezier / Eased Tween scale animation on show
        if (w.tweenOnShow && w.tweenDuration > 1e-4f && w.tweenElapsed < w.tweenDuration) {
            const float u = std::clamp(w.tweenElapsed / w.tweenDuration, 0.0f, 1.0f);
            const float s = std::max(0.05f, Cogent::Core::UITween::EvaluateEase(
                static_cast<Cogent::Core::UIEaseType>(std::clamp(w.tweenEase, 0, 5)), u));
            const glm::vec2 ctr = 0.5f * (r.min + r.max);
            const glm::vec2 hSz = 0.5f * r.size() * s;
            r.min = ctr - hSz;
            r.max = ctr + hSz;
        }

        // [FIX-83] Optional parent ScrollView scissor rect clipping
        bool pushedParentClip = false;
        const int pClipIdx = FindActorIdxById(gameObjects, obj.parentId);
        if (pClipIdx >= 0 && gameObjects[pClipIdx].hasUIWidget && gameObjects[pClipIdx].uiWidget.clipChildren) {
            const UIWidgetScreenRect pr = ComputeWidgetRect(gameObjects, pClipIdx, vpMin, vpSize);
            dl->PushClipRect(ImVec2(pr.min.x, pr.min.y), ImVec2(pr.max.x, pr.max.y), true);
            pushedParentClip = true;
        }

        const ImVec2 pMin(r.min.x, r.min.y);
        const ImVec2 pMax(r.max.x, r.max.y);
        const float  rad   = std::max(0.0f, w.cornerRadius * r.canvasScale);
        const float  bThk  = std::max(0.0f, w.borderThickness * std::max(0.6f, r.canvasScale));
        const float  fSize = std::clamp(w.fontSize * r.canvasScale, 10.0f, 96.0f);

        auto drawAlignedText = [&](const std::string& rawTxt, const ImVec2& bMin, const ImVec2& bMax, ImU32 col) {
            if (rawTxt.empty() || !font) return;
            // [FIX-82] Resolve @loc:key, @loc:key|count, and @{key} tags live via LocalizationManager
            const std::string txt = Cogent::Core::LocalizationManager::Global().resolveWidgetText(rawTxt);
            if (txt.empty()) return;
            ImVec2 tSz = font->CalcTextSizeA(fSize, FLT_MAX, 0.0f, txt.c_str());
            float tx = bMin.x + 8.0f * r.canvasScale;
            if (w.textAlign == 1)      tx = (bMin.x + bMax.x - tSz.x) * 0.5f;
            else if (w.textAlign == 2) tx = bMax.x - tSz.x - 8.0f * r.canvasScale;
            float ty = (bMin.y + bMax.y - tSz.y) * 0.5f;
            if (w.useMSDF && w.msdfOutlineWidth > 0.05f) {
                const float ow = std::clamp(w.msdfOutlineWidth * r.canvasScale, 0.5f, 4.0f);
                const ImU32 outCol = Vec4ToU32(w.msdfOutlineColor);
                dl->AddText(font, fSize, ImVec2(tx - ow, ty),      outCol, txt.c_str());
                dl->AddText(font, fSize, ImVec2(tx + ow, ty),      outCol, txt.c_str());
                dl->AddText(font, fSize, ImVec2(tx,      ty - ow), outCol, txt.c_str());
                dl->AddText(font, fSize, ImVec2(tx,      ty + ow), outCol, txt.c_str());
            } else {
                // Subtle drop shadow for high readability over bright 3D scenes
                dl->AddText(font, fSize, ImVec2(tx + 1.0f, ty + 1.0f), IM_COL32(0, 0, 0, 150), txt.c_str());
            }
            dl->AddText(font, fSize, ImVec2(tx, ty), col, txt.c_str());
        };

        switch (w.type) {
            case Cogent::UIWidgetType::Canvas: {
                if (!isPlaying) {
                    // Subtle cyan reference boundary in Edit Mode only (clean in Play Mode!)
                    dl->AddRect(ImVec2(pMin.x + 2.0f, pMin.y + 2.0f), ImVec2(pMax.x - 2.0f, pMax.y - 2.0f),
                                Vec4ToU32(w.borderColor), 0.0f, 0, 1.2f);
                    char cLbl[96];
                    snprintf(cLbl, sizeof(cLbl), "UI Canvas (%.0fx%.0f)", w.refResolution.x, w.refResolution.y);
                    dl->AddText(ImVec2(pMin.x + 8.0f, pMax.y - 18.0f), Vec4ToU32(w.borderColor), cLbl);
                }
                break;
            }
            case Cogent::UIWidgetType::Text: {
                if (w.color.a > 0.01f) {
                    dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                }
                drawAlignedText(w.text, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::Button: {
                const bool isHov   = isPlaying && (static_cast<int>(si) == topHoverSortedPos) && w.interactable;
                const bool isPress = isPlaying && (m_pressedButtonId == obj.id) && w.interactable;
                glm::vec4 bg = isPress ? w.pressedColor : (isHov ? w.hoverColor : w.color);
                if (!w.interactable) bg.a *= 0.45f;
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(bg), rad);
                if (bThk > 0.1f) {
                    glm::vec4 bc = isHov ? glm::vec4(1.0f, 0.88f, 0.45f, 1.0f) : w.borderColor;
                    dl->AddRect(pMin, pMax, Vec4ToU32(bc), rad, 0, bThk);
                }
                ImU32 lblCol = isPress ? IM_COL32(16, 18, 22, 255) : Vec4ToU32(w.textColor);
                drawAlignedText(w.text, pMin, pMax, lblCol);
                break;
            }
            case Cogent::UIWidgetType::Shape: {
                if (w.shapeKind == Cogent::UIShapeKind::Circle) {
                    ImVec2 ctr((pMin.x + pMax.x) * 0.5f, (pMin.y + pMax.y) * 0.5f);
                    float cRad = std::min(pMax.x - pMin.x, pMax.y - pMin.y) * 0.5f;
                    dl->AddCircleFilled(ctr, cRad, Vec4ToU32(w.color), 36);
                    if (bThk > 0.1f) dl->AddCircle(ctr, cRad, Vec4ToU32(w.borderColor), 36, bThk);
                } else if (w.shapeKind == Cogent::UIShapeKind::OutlineFrame) {
                    dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, std::max(2.0f, bThk));
                } else {
                    float useRad = (w.shapeKind == Cogent::UIShapeKind::Rectangle) ? 0.0f : rad;
                    dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), useRad);
                    if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), useRad, 0, bThk);
                }
                if (!w.text.empty()) drawAlignedText(w.text, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::Image: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                // Crisp stylized image frame diagonal cross when no custom sprite path is loaded
                if (w.imagePath.empty()) {
                    ImU32 crossCol = C::ToU32(C::Hex(0x38BDF8, 0.28f));
                    dl->AddLine(pMin, pMax, crossCol, 1.0f);
                    dl->AddLine(ImVec2(pMax.x, pMin.y), ImVec2(pMin.x, pMax.y), crossCol, 1.0f);
                }
                if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, bThk);
                std::string imgLbl = w.imagePath.empty() ? w.text
                    : std::filesystem::path(w.imagePath).filename().string();
                if (!imgLbl.empty()) drawAlignedText(imgLbl, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::ProgressBar: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                float fillFrac = std::clamp(w.fillAmount, 0.0f, 1.0f);
                if (fillFrac > 0.002f) {
                    float pad = std::max(1.5f, bThk);
                    ImVec2 fMin(pMin.x + pad, pMin.y + pad);
                    ImVec2 fMax(pMin.x + pad + (pMax.x - pMin.x - pad * 2.0f) * fillFrac, pMax.y - pad);
                    if (fMax.x > fMin.x) {
                        dl->AddRectFilled(fMin, fMax, Vec4ToU32(w.fillColor), std::max(0.0f, rad - 1.0f));
                    }
                }
                if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, bThk);
                char pBuf[128];
                int pct = static_cast<int>(fillFrac * 100.0f + 0.5f);
                const std::string resolvedLbl = Cogent::Core::LocalizationManager::Global().resolveWidgetText(w.text);
                if (!resolvedLbl.empty()) snprintf(pBuf, sizeof(pBuf), "%s  %d%%", resolvedLbl.c_str(), pct);
                else                      snprintf(pBuf, sizeof(pBuf), "%d%%", pct);
                drawAlignedText(pBuf, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::Slider: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                const float frac = std::clamp((w.sliderValue - w.sliderMin) / std::max(w.sliderMax - w.sliderMin, 1e-4f), 0.0f, 1.0f);
                const float trackY = 0.5f * (pMin.y + pMax.y);
                const float trackH = std::max(4.0f, 6.0f * r.canvasScale);
                const float padX   = 10.0f * r.canvasScale;
                const float x0     = pMin.x + padX;
                const float x1     = std::max(x0 + 4.0f, pMax.x - padX);
                const float thumbX = x0 + (x1 - x0) * frac;
                dl->AddRectFilled(ImVec2(x0, trackY - trackH * 0.5f), ImVec2(x1, trackY + trackH * 0.5f), IM_COL32(36, 42, 54, 230), trackH * 0.5f);
                dl->AddRectFilled(ImVec2(x0, trackY - trackH * 0.5f), ImVec2(thumbX, trackY + trackH * 0.5f), Vec4ToU32(w.fillColor), trackH * 0.5f);
                dl->AddCircleFilled(ImVec2(thumbX, trackY), std::max(6.0f, 9.0f * r.canvasScale), Vec4ToU32(w.fillColor), 16);
                if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, bThk);
                char sBuf[96];
                snprintf(sBuf, sizeof(sBuf), "%s  %.2f", w.text.c_str(), w.sliderValue);
                drawAlignedText(sBuf, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::Checkbox: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                const float boxSz = std::min(pMax.y - pMin.y - 10.0f, 22.0f * r.canvasScale);
                const ImVec2 b0(pMin.x + 10.0f * r.canvasScale, 0.5f * (pMin.y + pMax.y - boxSz));
                const ImVec2 b1(b0.x + boxSz, b0.y + boxSz);
                dl->AddRectFilled(b0, b1, w.checkboxChecked ? Vec4ToU32(w.fillColor) : IM_COL32(28, 32, 42, 240), 4.0f);
                dl->AddRect(b0, b1, Vec4ToU32(w.borderColor), 4.0f, 0, 1.4f);
                if (w.checkboxChecked) {
                    dl->AddLine(ImVec2(b0.x + boxSz * 0.22f, b0.y + boxSz * 0.52f), ImVec2(b0.x + boxSz * 0.44f, b0.y + boxSz * 0.76f), IM_COL32(12, 16, 20, 255), 2.2f);
                    dl->AddLine(ImVec2(b0.x + boxSz * 0.44f, b0.y + boxSz * 0.76f), ImVec2(b0.x + boxSz * 0.80f, b0.y + boxSz * 0.26f), IM_COL32(12, 16, 20, 255), 2.2f);
                }
                drawAlignedText(w.text, ImVec2(b1.x + 6.0f, pMin.y), pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::InputField: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, bThk);
                drawAlignedText(w.text, pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
            case Cogent::UIWidgetType::Dropdown: {
                dl->AddRectFilled(pMin, pMax, Vec4ToU32(w.color), rad);
                if (bThk > 0.1f) dl->AddRect(pMin, pMax, Vec4ToU32(w.borderColor), rad, 0, bThk);
                // Extract active option from comma-separated dropdownOptions
                std::string activeOpt = w.text;
                if (!w.dropdownOptions.empty()) {
                    int idx = 0; size_t pos = 0;
                    while (pos <= w.dropdownOptions.size()) {
                        size_t comma = w.dropdownOptions.find(',', pos);
                        std::string item = (comma == std::string::npos)
                            ? w.dropdownOptions.substr(pos) : w.dropdownOptions.substr(pos, comma - pos);
                        if (idx == w.dropdownIndex) { activeOpt = item; break; }
                        if (comma == std::string::npos) break;
                        pos = comma + 1; ++idx;
                    }
                }
                drawAlignedText(activeOpt + "  v", pMin, pMax, Vec4ToU32(w.textColor));
                break;
            }
        }

        // [FIX-83] Nine-Slice corner frame visualization (constant corner patches!)
        if (w.nineSliceEnabled && w.type != Cogent::UIWidgetType::Canvas) {
            const auto ns = Cogent::Core::NineSliceSolver::ComputePatches({ r.min, r.max }, w.nineSliceBorders);
            const ImU32 sliceCol = Vec4ToU32(glm::vec4(w.borderColor.r, w.borderColor.g, w.borderColor.b, 0.55f));
            for (int cornerIdx : { 0, 2, 6, 8 }) {
                const auto& cp = ns.patches[static_cast<size_t>(cornerIdx)];
                dl->AddRect(ImVec2(cp.min.x, cp.min.y), ImVec2(cp.max.x, cp.max.y), sliceCol, 0.0f, 0, 1.0f);
            }
        }

        // [FIX-83] Play-Mode Gamepad/Keyboard Focus Ring
        if (isPlaying && obj.id == m_focusedWidgetId) {
            dl->AddRect(ImVec2(pMin.x - 2.0f, pMin.y - 2.0f), ImVec2(pMax.x + 2.0f, pMax.y + 2.0f),
                        C::ToU32(C::GoldPrimary), rad + 2.0f, 0, 2.2f);
        }

        if (pushedParentClip) dl->PopClipRect();

        // EDIT MODE SELECTION OVERLAY: Cyan RectTransform Box + Gold Anchor Pin + 8 Resize Handles
        if (!isPlaying && actorIdx == selectedIndex && w.type != Cogent::UIWidgetType::Canvas) {
            ImU32 cyanCol = C::ToU32(C::InfoCyan);
            ImU32 goldCol = C::ToU32(C::GoldPrimary);
            dl->AddRect(pMin, pMax, cyanCol, 0.0f, 0, 1.6f);

            // Anchor marker(s)
            ImVec2 aMin(r.anchorMinPx.x, r.anchorMinPx.y);
            ImVec2 aMax(r.anchorMaxPx.x, r.anchorMaxPx.y);
            dl->AddCircle(aMin, 5.5f, goldCol, 12, 1.6f);
            dl->AddLine(ImVec2(aMin.x - 8.0f, aMin.y), ImVec2(aMin.x + 8.0f, aMin.y), goldCol, 1.2f);
            dl->AddLine(ImVec2(aMin.x, aMin.y - 8.0f), ImVec2(aMin.x, aMin.y + 8.0f), goldCol, 1.2f);
            if (glm::length(r.anchorMaxPx - r.anchorMinPx) > 2.0f) {
                dl->AddRect(aMin, aMax, C::ToU32(C::Hex(0xD4AF37, 0.65f)), 0.0f, 0, 1.0f);
            }

            // 8 Resize handles
            float mx = (pMin.x + pMax.x) * 0.5f;
            float my = (pMin.y + pMax.y) * 0.5f;
            ImVec2 hPts[8] = {
                { pMin.x, pMin.y }, { mx, pMin.y }, { pMax.x, pMin.y },
                { pMin.x, my },                     { pMax.x, my },
                { pMin.x, pMax.y }, { mx, pMax.y }, { pMax.x, pMax.y }
            };
            for (int hi = 0; hi < 8; ++hi) {
                ImVec2 h0(hPts[hi].x - 3.5f, hPts[hi].y - 3.5f);
                ImVec2 h1(hPts[hi].x + 3.5f, hPts[hi].y + 3.5f);
                dl->AddRectFilled(h0, h1, C::ToU32(C::BgCanvas), 1.0f);
                dl->AddRect(h0, h1, cyanCol, 1.0f, 0, 1.4f);
            }
        }
    }

    dl->PopClipRect();
    return result;
}

} // namespace Cogent::Editor::UI
