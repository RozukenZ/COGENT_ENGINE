#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>
#include <glm/glm.hpp>

namespace Cogent::Core {

// ============================================================================
// [FIX-83] Retained UI Layout Engine, 9-Slice, Cubic-Bezier Tweening,
//          World-Space UI Projection, Gamepad Focus Nav & Machado (2009) Colorblind
// ============================================================================

struct UIRect2D {
    glm::vec2 min{ 0.0f, 0.0f };
    glm::vec2 max{ 0.0f, 0.0f };

    float width()  const { return std::max(0.0f, max.x - min.x); }
    float height() const { return std::max(0.0f, max.y - min.y); }
    glm::vec2 size()   const { return glm::vec2(width(), height()); }
    glm::vec2 center() const { return 0.5f * (min + max); }

    bool overlapsStrict(const UIRect2D& o, float eps = 1e-3f) const {
        return (min.x + eps < o.max.x) && (max.x - eps > o.min.x) &&
               (min.y + eps < o.max.y) && (max.y - eps > o.min.y);
    }
};

// ----------------------------------------------------------------------------
// 1. Cubic-Bezier & Standard UI Tweening / Easing Engine
// ----------------------------------------------------------------------------
enum class UIEaseType : int {
    Linear       = 0,
    EaseInCubic  = 1,
    EaseOutCubic = 2,
    EaseInOut    = 3,
    BackOut      = 4,
    BounceOut    = 5
};

class UITween {
public:
    // Exact Bernstein Cubic-Bezier: B(t) = (1-t)^3 P0 + 3(1-t)^2 t P1 + 3(1-t) t^2 P2 + t^3 P3
    static float CubicBezier1D(float t, float p0, float p1, float p2, float p3) {
        const float u  = std::clamp(t, 0.0f, 1.0f);
        const float om = 1.0f - u;
        return (om * om * om) * p0
             + (3.0f * om * om * u) * p1
             + (3.0f * om * u * u) * p2
             + (u * u * u) * p3;
    }

    static glm::vec2 CubicBezier2D(float t, const glm::vec2& p0, const glm::vec2& p1,
                                   const glm::vec2& p2, const glm::vec2& p3) {
        return glm::vec2(
            CubicBezier1D(t, p0.x, p1.x, p2.x, p3.x),
            CubicBezier1D(t, p0.y, p1.y, p2.y, p3.y)
        );
    }

    static float EvaluateEase(UIEaseType ease, float rawT) {
        const float t = std::clamp(rawT, 0.0f, 1.0f);
        switch (ease) {
            case UIEaseType::Linear:
                return t;
            case UIEaseType::EaseInCubic:
                return t * t * t;
            case UIEaseType::EaseOutCubic: {
                const float inv = 1.0f - t;
                return 1.0f - inv * inv * inv;
            }
            case UIEaseType::EaseInOut:
                return CubicBezier1D(t, 0.0f, 0.0f, 1.0f, 1.0f);
            case UIEaseType::BackOut: {
                constexpr float c1 = 1.70158f;
                constexpr float c3 = c1 + 1.0f;
                const float inv = t - 1.0f;
                return 1.0f + c3 * inv * inv * inv + c1 * inv * inv;
            }
            case UIEaseType::BounceOut: {
                constexpr float n1 = 7.5625f;
                constexpr float d1 = 2.75f;
                if (t < 1.0f / d1) {
                    return n1 * t * t;
                } else if (t < 2.0f / d1) {
                    const float u = t - 1.5f / d1;
                    return n1 * u * u + 0.75f;
                } else if (t < 2.5f / d1) {
                    const float u = t - 2.25f / d1;
                    return n1 * u * u + 0.9375f;
                } else {
                    const float u = t - 2.625f / d1;
                    return n1 * u * u + 0.984375f;
                }
            }
            default:
                return t;
        }
    }
};

struct UITweenState {
    bool       active   = false;
    float      fromVal  = 0.0f;
    float      toVal    = 1.0f;
    float      elapsed  = 0.0f;
    float      duration = 0.35f;
    UIEaseType ease     = UIEaseType::EaseOutCubic;

    void start(float from, float to, float durationSec, UIEaseType easeMode = UIEaseType::EaseOutCubic) {
        fromVal  = from;
        toVal    = to;
        duration = std::max(1e-4f, durationSec);
        elapsed  = 0.0f;
        ease     = easeMode;
        active   = true;
    }

    float update(float dt) {
        if (!active) return toVal;
        elapsed = std::min(duration, elapsed + std::max(0.0f, dt));
        const float u = std::clamp(elapsed / duration, 0.0f, 1.0f);
        if (u >= 1.0f) active = false;
        return fromVal + (toVal - fromVal) * UITween::EvaluateEase(ease, u);
    }

    float currentValue() const {
        const float u = (duration > 1e-6f) ? std::clamp(elapsed / duration, 0.0f, 1.0f) : 1.0f;
        return fromVal + (toVal - fromVal) * UITween::EvaluateEase(ease, u);
    }
};

// ----------------------------------------------------------------------------
// 2. Nine-Slice Scaling Geometry Solver (Constant Corner Preservation)
// ----------------------------------------------------------------------------
struct NineSlicePatches {
    // Row-major 3x3: [0]=TL [1]=TC [2]=TR [3]=ML [4]=MC [5]=MR [6]=BL [7]=BC [8]=BR
    std::array<UIRect2D, 9> patches{};
};

class NineSliceSolver {
public:
    // borders = (left, top, right, bottom) in screen pixels
    static NineSlicePatches ComputePatches(const UIRect2D& box, const glm::vec4& borders) {
        NineSlicePatches out{};
        const float w = box.width();
        const float h = box.height();

        float bl = std::max(0.0f, borders.x);
        float bt = std::max(0.0f, borders.y);
        float br = std::max(0.0f, borders.z);
        float bb = std::max(0.0f, borders.w);

        // Proportionally shrink borders only if target box is smaller than border sum
        if (bl + br > w && (bl + br) > 1e-5f) {
            const float s = w / (bl + br);
            bl *= s; br *= s;
        }
        if (bt + bb > h && (bt + bb) > 1e-5f) {
            const float s = h / (bt + bb);
            bt *= s; bb *= s;
        }

        const float xs[4] = { box.min.x, box.min.x + bl, box.max.x - br, box.max.x };
        const float ys[4] = { box.min.y, box.min.y + bt, box.max.y - bb, box.max.y };

        for (int r = 0; r < 3; ++r) {
            for (int c = 0; c < 3; ++c) {
                UIRect2D& p = out.patches[static_cast<size_t>(r * 3 + c)];
                p.min = glm::vec2(xs[c],     ys[r]);
                p.max = glm::vec2(xs[c + 1], ys[r + 1]);
            }
        }
        return out;
    }
};

// ----------------------------------------------------------------------------
// 3. Retained UI Layout Group Solver (HBox / VBox / Grid — Guaranteed 0 px Overlap!)
// ----------------------------------------------------------------------------
enum class UILayoutGroupMode : int {
    None       = 0,
    Horizontal = 1, // HBox
    Vertical   = 2, // VBox
    Grid       = 3  // Uniform M-column Grid
};

struct UILayoutGroupConfig {
    UILayoutGroupMode mode        = UILayoutGroupMode::None;
    glm::vec4         padding     = glm::vec4(8.0f, 8.0f, 8.0f, 8.0f); // left, top, right, bottom (px)
    glm::vec2         spacing     = glm::vec2(8.0f, 8.0f);             // gap X, gap Y (px)
    int               gridColumns = 3;
};

class UILayoutSolver {
public:
    static std::vector<UIRect2D> SolveChildren(
        const UIRect2D& parentRect,
        const UILayoutGroupConfig& cfg,
        size_t childCount)
    {
        std::vector<UIRect2D> out;
        if (childCount == 0 || cfg.mode == UILayoutGroupMode::None) return out;
        out.resize(childCount);

        const float innerX = parentRect.min.x + cfg.padding.x;
        const float innerY = parentRect.min.y + cfg.padding.y;
        const float innerW = std::max(1.0f, parentRect.width()  - cfg.padding.x - cfg.padding.z);
        const float innerH = std::max(1.0f, parentRect.height() - cfg.padding.y - cfg.padding.w);
        const float spX    = std::max(0.0f, cfg.spacing.x);
        const float spY    = std::max(0.0f, cfg.spacing.y);

        if (cfg.mode == UILayoutGroupMode::Horizontal) {
            const float totalGap = spX * static_cast<float>(childCount > 1 ? childCount - 1 : 0);
            const float cellW    = std::max(1.0f, (innerW - totalGap) / static_cast<float>(childCount));
            for (size_t i = 0; i < childCount; ++i) {
                const float x0 = innerX + static_cast<float>(i) * (cellW + spX);
                out[i].min = glm::vec2(x0,         innerY);
                out[i].max = glm::vec2(x0 + cellW, innerY + innerH);
            }
        } else if (cfg.mode == UILayoutGroupMode::Vertical) {
            const float totalGap = spY * static_cast<float>(childCount > 1 ? childCount - 1 : 0);
            const float cellH    = std::max(1.0f, (innerH - totalGap) / static_cast<float>(childCount));
            for (size_t i = 0; i < childCount; ++i) {
                const float y0 = innerY + static_cast<float>(i) * (cellH + spY);
                out[i].min = glm::vec2(innerX,          y0);
                out[i].max = glm::vec2(innerX + innerW, y0 + cellH);
            }
        } else {
            const size_t cols = static_cast<size_t>(std::max(1, cfg.gridColumns));
            const size_t rows = (childCount + cols - 1) / cols;
            const float gapW  = spX * static_cast<float>(cols > 1 ? cols - 1 : 0);
            const float gapH  = spY * static_cast<float>(rows > 1 ? rows - 1 : 0);
            const float cellW = std::max(1.0f, (innerW - gapW) / static_cast<float>(cols));
            const float cellH = std::max(1.0f, (innerH - gapH) / static_cast<float>(rows));
            for (size_t i = 0; i < childCount; ++i) {
                const size_t c = i % cols;
                const size_t r = i / cols;
                const float x0 = innerX + static_cast<float>(c) * (cellW + spX);
                const float y0 = innerY + static_cast<float>(r) * (cellH + spY);
                out[i].min = glm::vec2(x0,         y0);
                out[i].max = glm::vec2(x0 + cellW, y0 + cellH);
            }
        }
        return out;
    }

    static bool HasAnyOverlap(const std::vector<UIRect2D>& rects) {
        for (size_t i = 0; i < rects.size(); ++i) {
            for (size_t j = i + 1; j < rects.size(); ++j) {
                if (rects[i].overlapsStrict(rects[j])) return true;
            }
        }
        return false;
    }
};

// ----------------------------------------------------------------------------
// 4. World-Space UI Projection (p_clip = P * V * p_world, visible iff w > 0 & NDC in [-1,1]^2)
// ----------------------------------------------------------------------------
struct WorldProjectionResult {
    bool      visible   = false;
    glm::vec2 screenPos = glm::vec2(0.0f);
    glm::vec3 ndc       = glm::vec3(0.0f);
    float     clipW     = 0.0f;
};

class WorldToScreenProjector {
public:
    static WorldProjectionResult Project(
        const glm::vec3& worldPos,
        const glm::mat4& viewMatrix,
        const glm::mat4& projMatrix,
        const glm::vec2& vpMin,
        const glm::vec2& vpSize,
        bool projHasVulkanFlippedY = false)
    {
        WorldProjectionResult res{};
        const glm::vec4 clip = projMatrix * (viewMatrix * glm::vec4(worldPos, 1.0f));
        res.clipW = clip.w;
        if (clip.w <= 1e-5f) {
            res.visible = false;
            return res;
        }
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        res.ndc = ndc;

        const float sx = vpMin.x + (ndc.x * 0.5f + 0.5f) * vpSize.x;
        const float sy = projHasVulkanFlippedY
            ? (vpMin.y + (ndc.y * 0.5f + 0.5f) * vpSize.y)
            : (vpMin.y + (0.5f - ndc.y * 0.5f) * vpSize.y);
        res.screenPos = glm::vec2(sx, sy);

        res.visible = (ndc.x >= -1.0f && ndc.x <= 1.0f) &&
                      (ndc.y >= -1.0f && ndc.y <= 1.0f) &&
                      (ndc.z >= -1.0f && ndc.z <= 1.0f);
        return res;
    }
};

// ----------------------------------------------------------------------------
// 5. Gamepad / Keyboard Spatial Focus Navigator
// ----------------------------------------------------------------------------
class UIFocusNavigator {
public:
    // Finds best next focusable widget index along unit/cardinal direction (e.g. (1,0)=Right, (0,1)=Down)
    static int FindNextFocus(
        const std::vector<UIRect2D>& widgetRects,
        int currentIndex,
        const glm::vec2& dir)
    {
        if (widgetRects.empty()) return -1;
        const float dLen = glm::length(dir);
        if (dLen < 1e-4f) return currentIndex;
        const glm::vec2 nDir = dir / dLen;
        if (currentIndex < 0 || currentIndex >= static_cast<int>(widgetRects.size())) return 0;

        const glm::vec2 origin = widgetRects[static_cast<size_t>(currentIndex)].center();
        int   bestIdx   = currentIndex;
        float bestScore = std::numeric_limits<float>::max();

        for (int i = 0; i < static_cast<int>(widgetRects.size()); ++i) {
            if (i == currentIndex) continue;
            const glm::vec2 delta    = widgetRects[static_cast<size_t>(i)].center() - origin;
            const float     parallel = glm::dot(delta, nDir);
            if (parallel <= 1.0f) continue; // Must be strictly forward in requested direction
            const glm::vec2 perpVec  = delta - nDir * parallel;
            const float     perp     = glm::length(perpVec);
            const float     score    = parallel + 2.5f * perp;
            if (score < bestScore) {
                bestScore = score;
                bestIdx   = i;
            }
        }
        return bestIdx;
    }
};

// ----------------------------------------------------------------------------
// 6. Machado (2009) Colorblind Accessibility Simulation Matrix 3x3 (CPU Parity with tonemap.frag!)
//    0 = Off, 1 = Protanopia (Red-blind), 2 = Deuteranopia (Green-blind), 3 = Tritanopia (Blue-blind)
// ----------------------------------------------------------------------------
class ColorblindFilter {
public:
    static const char* ModeName(int mode) {
        switch (mode) {
            case 1:  return "Protanopia (Red-Blind)";
            case 2:  return "Deuteranopia (Green-Blind)";
            case 3:  return "Tritanopia (Blue-Blind)";
            default: return "Off (Standard Vision)";
        }
    }

    static glm::vec3 ApplyMachado2009(const glm::vec3& rgb, int mode) {
        const glm::vec3 c = glm::clamp(rgb, glm::vec3(0.0f), glm::vec3(1.0f));
        glm::vec3 out = c;
        if (mode == 1) {
            // Machado et al. (IEEE TVCG 2009) Protanopia severity=1.0
            out = glm::vec3(
                glm::dot(c, glm::vec3( 0.152286f,  1.052583f, -0.204868f)),
                glm::dot(c, glm::vec3( 0.114503f,  0.786281f,  0.099216f)),
                glm::dot(c, glm::vec3(-0.003882f, -0.048116f,  1.051998f))
            );
        } else if (mode == 2) {
            // Machado et al. (IEEE TVCG 2009) Deuteranopia severity=1.0
            out = glm::vec3(
                glm::dot(c, glm::vec3( 0.367322f,  0.860646f, -0.227968f)),
                glm::dot(c, glm::vec3( 0.280085f,  0.672501f,  0.047413f)),
                glm::dot(c, glm::vec3(-0.011820f,  0.042940f,  0.968881f))
            );
        } else if (mode == 3) {
            // Machado et al. (IEEE TVCG 2009) Tritanopia severity=1.0
            out = glm::vec3(
                glm::dot(c, glm::vec3( 1.255528f, -0.076749f, -0.178779f)),
                glm::dot(c, glm::vec3(-0.078411f,  0.930809f,  0.147602f)),
                glm::dot(c, glm::vec3( 0.004733f,  0.691367f,  0.303900f))
            );
        }
        return glm::clamp(out, glm::vec3(0.0f), glm::vec3(1.0f));
    }
};

} // namespace Cogent::Core
