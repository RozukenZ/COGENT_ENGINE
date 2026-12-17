#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <functional>
#include <string>
#include <vector>
#include <imgui.h>
#include <glm/glm.hpp>
#include "../../Core/Types.hpp"

namespace Cogent::Editor::UI {

struct UIWidgetScreenRect {
    glm::vec2 min{ 0.0f, 0.0f };
    glm::vec2 max{ 0.0f, 0.0f };
    glm::vec2 anchorMinPx{ 0.0f, 0.0f };
    glm::vec2 anchorMaxPx{ 0.0f, 0.0f };
    float     canvasScale = 1.0f;

    glm::vec2 size() const { return max - min; }
    bool contains(const glm::vec2& p) const {
        return (p.x >= min.x && p.x <= max.x && p.y >= min.y && p.y <= max.y);
    }
};

struct ViewportUIInteractionResult {
    bool consumedMouse   = false;
    int  clickedActorIdx = -1;
    bool firedOnClick    = false;
    bool modifiedLayout  = false;
};

// ============================================================================
// [FIX-53] In-Game UI Designer & Runtime UI Tester (Unity uGUI RectTransform)
// Draws Canvas/Text/Button/Shape/Image/ProgressBar directly on top of the 3D Viewport.
// Edit Mode : Cyan bounding box, gold anchor pins, 8 resize handles + drag.
// Play Mode : Front-to-back Z-order hit-test, input consumption, Normal/Hover/Pressed, OnClick dispatch.
// ============================================================================
class ViewportUIRenderer {
public:
    // Exact Unity uGUI RectTransform Layout Solver (handles nested parent widgets + aspect scaling!)
    static UIWidgetScreenRect ComputeWidgetRect(
        const std::vector<GameObject>& gameObjects,
        int actorIdx,
        const glm::vec2& vpMin,
        const glm::vec2& vpSize
    );

    // Executes a UI Button's configured OnClick action cleanly (used in Play Mode, Inspector Test, & automated tests)
    static bool ExecuteWidgetOnClick(
        std::vector<GameObject>& gameObjects,
        int buttonActorIdx,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

    // Deterministic Play-Mode click simulator for automated verification (--testui)
    static ViewportUIInteractionResult SimulatePlayClick(
        std::vector<GameObject>& gameObjects,
        const glm::vec2& vpMin,
        const glm::vec2& vpSize,
        const glm::vec2& mouseScreenPos,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr
    );

    // Live per-frame ImDrawList renderer + Edit Mode gizmo handles + Play Mode runtime tester
    ViewportUIInteractionResult RenderAndInteract(
        ImDrawList* dl,
        std::vector<GameObject>& gameObjects,
        int& selectedIndex,
        std::vector<int>& selectedIndices,
        bool isPlaying,
        bool isViewportHovered,
        const ImVec2& vpMin,
        const ImVec2& vpSize,
        const std::function<void()>& onBeginUndo = nullptr,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        const glm::mat4* viewMatrix = nullptr,
        const glm::mat4* projMatrix = nullptr
    );

private:
    enum class DragMode : int {
        None = 0,
        Move = 1,
        ResizeTL = 2, ResizeTC = 3, ResizeTR = 4,
        ResizeML = 5,               ResizeMR = 6,
        ResizeBL = 7, ResizeBC = 8, ResizeBR = 9
    };

    DragMode  m_dragMode         = DragMode::None;
    int       m_dragActorId      = -1;
    glm::vec2 m_dragStartMouse   = { 0.0f, 0.0f };
    glm::vec2 m_dragStartPos     = { 0.0f, 0.0f };
    glm::vec2 m_dragStartSize    = { 0.0f, 0.0f };
    int       m_pressedButtonId  = -1;
    int       m_focusedWidgetId  = -1; // [FIX-83] Gamepad/Keyboard Spatial Focus Navigation ID
};

} // namespace Cogent::Editor::UI
