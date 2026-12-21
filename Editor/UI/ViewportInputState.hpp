#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-99] Deterministic Viewport Right-Click Hold-vs-Click State Machine
//   - Prevents RMB camera-look / fly-hold / drag from ever opening the
//     "+ ADD ACTOR" context menu upon release!
//   - Opens context menu ONLY on a clean short click:
//       * holdDurationSec <= maxClickDurationSec (default 220 ms)
//       * maxDisplacementPx <= maxDragPixels     (default 4.0 px)
//       * totalTravelPx     <= maxDragPixels     (catches drag-and-return!)
//       * no camera look / WASD fly motion occurred while RMB was held
// ============================================================================
struct ViewportRmbContextTracker {
    float maxClickDurationSec = 0.22f;
    float maxDragPixels       = 4.0f;

    bool  tracking            = false;
    float holdDurationSec     = 0.0f;
    float pressX              = 0.0f;
    float pressY              = 0.0f;
    float maxDisplacementPx   = 0.0f;
    float totalTravelPx       = 0.0f;
    bool  usedCameraMotion    = false;

    void reset() noexcept {
        tracking          = false;
        holdDurationSec   = 0.0f;
        pressX            = 0.0f;
        pressY            = 0.0f;
        maxDisplacementPx = 0.0f;
        totalTravelPx     = 0.0f;
        usedCameraMotion  = false;
    }

    void onPress(float x, float y, bool allowed) noexcept {
        reset();
        if (!allowed) return;
        tracking = true;
        pressX   = x;
        pressY   = y;
    }

    void onHeld(float dt, float curX, float curY, float deltaX, float deltaY, bool cameraMoveKeyHeld) noexcept {
        if (!tracking) return;
        if (dt > 0.0f) holdDurationSec += dt;

        const float stepLen = std::hypot(deltaX, deltaY);
        totalTravelPx += stepLen;

        const float disp = std::hypot(curX - pressX, curY - pressY);
        if (disp > maxDisplacementPx) maxDisplacementPx = disp;

        if (cameraMoveKeyHeld ||
            totalTravelPx > maxDragPixels ||
            maxDisplacementPx > maxDragPixels ||
            holdDurationSec > maxClickDurationSec) {
            usedCameraMotion = true;
        }
    }

    bool onRelease(bool stillHovered, bool overOverlay, bool gizmoActive) noexcept {
        const bool shouldOpen =
            tracking &&
            stillHovered &&
            !overOverlay &&
            !gizmoActive &&
            !usedCameraMotion &&
            (holdDurationSec <= maxClickDurationSec) &&
            (maxDisplacementPx <= maxDragPixels) &&
            (totalTravelPx <= maxDragPixels);
        reset();
        return shouldOpen;
    }
};

// ============================================================================
// [FIX-101] Collapsible Multi-Camera PiP Drawer State Machine (Bottom-Right)
//   - Supports switching among unlimited Virtual Cameras
//   - Minimize collapses to a single-line bottom pull-bar (0 ms GPU cost!)
//   - Dragging upward (dy <= -pullUpThresholdPx) OR clicking pops it back up!
// ============================================================================
struct CameraPipDrawerState {
    bool  minimized          = false;
    int   selectedCamActorId = -1;
    float pullDragAccumY     = 0.0f;
    float pullUpThresholdPx  = 8.0f;

    void minimize() noexcept {
        minimized      = true;
        pullDragAccumY = 0.0f;
    }

    void expand() noexcept {
        minimized      = false;
        pullDragAccumY = 0.0f;
    }

    // Returns true on the exact frame the minimized pull-bar pops open!
    bool updatePullBar(bool isDragging, float mouseDeltaY, bool clicked) noexcept {
        if (!minimized) {
            pullDragAccumY = 0.0f;
            return false;
        }
        if (clicked) {
            expand();
            return true;
        }
        if (isDragging) {
            // [OLD CODE] pullDragAccumY += mouseDeltaY; // Downward jitter built up positive debt against upward swipe!
            // Clamp at 0 so dragging downward against the bottom bezel never delays a subsequent upward pull-up.
            pullDragAccumY = (std::min)(0.0f, pullDragAccumY + mouseDeltaY);
            if (pullDragAccumY <= -pullUpThresholdPx) {
                expand();
                return true;
            }
        } else {
            pullDragAccumY = 0.0f;
        }
        return false;
    }

    // Resolves which index in vcamActorIds is currently previewed (sticks to selectedCamActorId if still present)
    int resolveActiveIndex(const std::vector<int>& vcamActorIds) noexcept {
        if (vcamActorIds.empty()) {
            selectedCamActorId = -1;
            return -1;
        }
        for (size_t i = 0; i < vcamActorIds.size(); ++i) {
            if (vcamActorIds[i] == selectedCamActorId) return static_cast<int>(i);
        }
        selectedCamActorId = vcamActorIds.front();
        return 0;
    }
};

// ============================================================================
// [FIX-101] Exact Ray-vs-AABB Sightline Raycast for Virtual Camera Range Line
// ============================================================================
struct CameraSightlineHit {
    bool      hit         = false;
    float     distance    = 0.0f;
    int       hitActorIdx = -1;
    glm::vec3 hitPoint    = glm::vec3(0.0f);
};

inline bool IntersectRayAABBSlab(const glm::vec3& origin, const glm::vec3& dir,
                                 const glm::vec3& bMin, const glm::vec3& bMax,
                                 float tMax, float& outT) noexcept {
    float tmin = 0.001f;
    float tmax = tMax;
    for (int a = 0; a < 3; ++a) {
        if (std::abs(dir[a]) < 1e-7f) {
            if (origin[a] < bMin[a] || origin[a] > bMax[a]) return false;
        } else {
            const float invD = 1.0f / dir[a];
            float t0 = (bMin[a] - origin[a]) * invD;
            float t1 = (bMax[a] - origin[a]) * invD;
            if (t0 > t1) std::swap(t0, t1);
            tmin = std::max(tmin, t0);
            tmax = std::min(tmax, t1);
            if (tmax < tmin) return false;
        }
    }
    outT = tmin;
    return true;
}

} // namespace Cogent::Editor::UI
