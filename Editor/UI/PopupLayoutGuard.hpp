#pragma once

#include <algorithm>
#include <cmath>

namespace Cogent::Editor::UI {

// ============================================================================
// [FIX-107] Stable Non-Shrinking Floating Popup / Drawer Layout Math
// Eliminates the Dear ImGui AlwaysAutoResize + GetContentRegionAvail().y
// shrinking feedback loop by computing explicit, viewport-clamped outer size
// and scroll-list height purely from anchor & viewport metrics.
// ============================================================================
struct StablePopupRect {
    float x          = 0.0f;
    float y          = 0.0f;
    float width      = 300.0f;
    float height     = 380.0f;
    float listHeight = 280.0f;
    float minWidth   = 280.0f;
    float minHeight  = 260.0f;
    float maxWidth   = 380.0f;
    float maxHeight  = 540.0f;
    bool  flippedBelow = false;
};

struct StablePopupParams {
    float workPosX      = 0.0f;
    float workPosY      = 0.0f;
    float workSizeW     = 1920.0f;
    float workSizeH     = 1080.0f;
    float anchorX       = 1600.0f;
    float anchorY       = 980.0f;
    float anchorHeight  = 30.0f;
    float desiredW      = 308.0f;
    float desiredH      = 420.0f;
    float minW          = 280.0f;
    float minH          = 260.0f;
    float headerChromeH = 74.0f; // Title + Search bar + Separator + WindowPadding*2
    float minListH      = 176.0f;
    float edgeMargin    = 8.0f;
    float gapPx         = 6.0f;
    bool  preferAbove   = true;
};

inline StablePopupRect ComputeStableDrawerPopup(const StablePopupParams& p) {
    StablePopupRect r{};
    const float safeWorkW = std::max(320.0f, p.workSizeW);
    const float safeWorkH = std::max(280.0f, p.workSizeH);
    const float margin    = std::max(4.0f, p.edgeMargin);

    const float maxAllowedW = std::max(p.minW, safeWorkW - margin * 2.0f);
    const float maxAllowedH = std::max(p.minH, std::min(safeWorkH * 0.78f, safeWorkH - margin * 2.0f));

    r.width     = std::clamp(p.desiredW, p.minW, maxAllowedW);
    r.height    = std::clamp(p.desiredH, std::min(p.minH, maxAllowedH), maxAllowedH);
    r.minWidth  = r.width;
    r.minHeight = r.height;
    r.maxWidth  = std::min(maxAllowedW, r.width + 64.0f);
    r.maxHeight = std::min(maxAllowedH, r.height + 96.0f);

    // Explicit deterministic scroll-list height — NEVER derived from GetContentRegionAvail().y!
    const float rawListH = r.height - std::max(0.0f, p.headerChromeH);
    r.listHeight = std::max(std::min(p.minListH, r.height * 0.65f), rawListH);

    // Horizontal placement: align cleanly with anchor, clamp inside viewport work rect
    float px = p.anchorX - 12.0f;
    if (px + r.width > p.workPosX + safeWorkW - margin) {
        px = p.workPosX + safeWorkW - r.width - margin;
    }
    if (px < p.workPosX + margin) {
        px = p.workPosX + margin;
    }

    // Vertical placement: prefer opening above sticky footer CTA; flip below if insufficient space above
    const float spaceAbove = (p.anchorY - p.gapPx) - (p.workPosY + margin);
    const float spaceBelow = (p.workPosY + safeWorkH - margin) - (p.anchorY + p.anchorHeight + p.gapPx);

    float py = 0.0f;
    if (p.preferAbove) {
        if (spaceAbove >= r.height || spaceAbove >= spaceBelow) {
            py = p.anchorY - r.height - p.gapPx;
            r.flippedBelow = false;
        } else {
            py = p.anchorY + p.anchorHeight + p.gapPx;
            r.flippedBelow = true;
        }
    } else {
        if (spaceBelow >= r.height || spaceBelow >= spaceAbove) {
            py = p.anchorY + p.anchorHeight + p.gapPx;
            r.flippedBelow = true;
        } else {
            py = p.anchorY - r.height - p.gapPx;
            r.flippedBelow = false;
        }
    }

    // Final vertical clamp inside work rect so popup NEVER clips off screen
    if (py + r.height > p.workPosY + safeWorkH - margin) {
        py = p.workPosY + safeWorkH - r.height - margin;
    }
    if (py < p.workPosY + margin) {
        py = p.workPosY + margin;
    }

    r.x = std::floor(px);
    r.y = std::floor(py);
    return r;
}

} // namespace Cogent::Editor::UI
