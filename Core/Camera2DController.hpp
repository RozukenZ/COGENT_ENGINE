#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cmath>
#include <algorithm>
#include <vector>
#include <glm/glm.hpp>
#include "Types.hpp"

namespace Cogent::Core {

// ============================================================================
// [FIX-81] 2D PIXEL-PERFECT CAMERA, MULTI-LAYER PARALLAX, ROOM CONFINING & HITSTOP
//   1. Pixel-Perfect Sub-Pixel Snapping (eliminates pixel shimmer on pixel-art):
//        p_snap = round(p_cam * PPU) / PPU
//   2. Multi-Layer Parallax Scrolling:
//        worldShift(layer) = delta_cam * (1 - f_parallax)   [f=0: distant sky stays fixed on screen,
//                                                            f=1: foreground scrolls 1:1 with world]
//        apparentScreenMotion(layer) = delta_cam * f_parallax
//   3. Camera Room Confining:
//        Clamps camera center to [roomMin + halfView, roomMax - halfView]
//   4. Combat Hitstop / Freeze Frame:
//        triggerHitstop(durationSec) freezes gameplay dt for exact duration, then recovers seamlessly
// ============================================================================

struct HitstopController {
    float remainingSec = 0.0f;
    float totalFreezeCountSec = 0.0f;
    uint32_t triggerCount = 0;

    void triggerHitstop(float durationSec) {
        if (durationSec <= 0.0f) return;
        remainingSec = std::max(remainingSec, durationSec);
        ++triggerCount;
    }

    bool isFrozen() const { return remainingSec > 0.0f; }

    // Advance hitstop timer using raw unscaled frame dt; returns effective gameplay dt (0.0 while frozen!)
    float update(float rawDt) {
        if (rawDt <= 0.0f) return 0.0f;
        if (remainingSec <= 0.0f) return rawDt;

        if (rawDt <= remainingSec) {
            remainingSec -= rawDt;
            totalFreezeCountSec += rawDt;
            return 0.0f;
        }
        const float leftover = rawDt - remainingSec;
        totalFreezeCountSec += remainingSec;
        remainingSec = 0.0f;
        return leftover;
    }

    void reset() {
        remainingSec = 0.0f;
        totalFreezeCountSec = 0.0f;
        triggerCount = 0;
    }
};

class Camera2DController {
public:
    // Exact Pixel-Perfect Snapping: p_snap = round(p_cam * PPU) / PPU
    static glm::vec2 SnapPixelPerfect(const glm::vec2& camPos, float ppu) {
        const float p = std::max(1.0f, ppu);
        return glm::vec2(
            std::round(camPos.x * p) / p,
            std::round(camPos.y * p) / p
        );
    }

    static glm::vec3 SnapPixelPerfect3D(const glm::vec3& camPos, float ppu, bool snapY = false) {
        const float p = std::max(1.0f, ppu);
        return glm::vec3(
            std::round(camPos.x * p) / p,
            snapY ? (std::round(camPos.y * p) / p) : camPos.y,
            std::round(camPos.z * p) / p
        );
    }

    // Verify sub-pixel alignment error in pixels (exact snapped coordinate -> 0.000 px!)
    static float ComputeSubPixelErrorPx(const glm::vec2& pos, float ppu) {
        const float p = std::max(1.0f, ppu);
        const float px = pos.x * p;
        const float py = pos.y * p;
        const float ex = std::abs(px - std::round(px));
        const float ey = std::abs(py - std::round(py));
        return std::max(ex, ey);
    }

    // Multi-Layer Parallax World Offset: delta_layer = delta_cam * (1 - f_parallax)
    //   f = 0.0 -> worldOffset = delta_cam  (infinite sky follows camera -> stationary on screen!)
    //   f = 0.25 -> worldOffset = 0.75 * delta_cam (apparent motion relative to camera = 0.25 * delta_cam!)
    //   f = 1.0 -> worldOffset = 0          (foreground fixed in world -> 1:1 motion!)
    static glm::vec2 ComputeParallaxWorldOffset(const glm::vec2& camDelta, float parallaxFactor) {
        const float f = std::clamp(parallaxFactor, 0.0f, 1.0f);
        return camDelta * (1.0f - f);
    }

    static glm::vec2 ComputeParallaxApparentMotion(const glm::vec2& camDelta, float parallaxFactor) {
        return camDelta - ComputeParallaxWorldOffset(camDelta, parallaxFactor);
    }

    // Camera Room Confining: clamp camera center inside [roomMin + halfView, roomMax - halfView]
    static glm::vec2 ConfineToRoomBounds(
        const glm::vec2& camPos,
        const glm::vec2& halfViewExtents,
        const glm::vec2& roomMin,
        const glm::vec2& roomMax)
    {
        glm::vec2 out = camPos;
        const float minX = roomMin.x + halfViewExtents.x;
        const float maxX = roomMax.x - halfViewExtents.x;
        const float minY = roomMin.y + halfViewExtents.y;
        const float maxY = roomMax.y - halfViewExtents.y;

        if (minX <= maxX) out.x = std::clamp(out.x, minX, maxX);
        else              out.x = 0.5f * (roomMin.x + roomMax.x);

        if (minY <= maxY) out.y = std::clamp(out.y, minY, maxY);
        else              out.y = 0.5f * (roomMin.y + roomMax.y);

        return out;
    }

    // Apply live Multi-Layer Parallax scrolling to all scene actors with ParallaxLayer2DComponent
    static void ApplyParallaxLayers(
        std::vector<GameObject>& gameObjects,
        const glm::vec2& camPos2D,
        const glm::vec2& camAnchor2D)
    {
        const glm::vec2 camDelta = camPos2D - camAnchor2D;
        for (auto& obj : gameObjects) {
            if (!obj.visible || !obj.parallax2D.enabled) continue;
            auto& pl = obj.parallax2D;
            if (!pl.originCaptured) {
                pl.baseOrigin     = glm::vec2(obj.model[3].x, obj.model[3].z);
                pl.originCaptured = true;
            }
            const glm::vec2 worldShift = ComputeParallaxWorldOffset(camDelta, pl.parallaxFactor);
            obj.model[3].x      = pl.baseOrigin.x + worldShift.x;
            obj.model[3].z      = pl.baseOrigin.y + worldShift.y;
            obj.localModel[3].x = obj.model[3].x;
            obj.localModel[3].z = obj.model[3].z;
        }
    }
};

} // namespace Cogent::Core
