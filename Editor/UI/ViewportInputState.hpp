#pragma once

#include <algorithm>
#include <cmath>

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

} // namespace Cogent::Editor::UI
