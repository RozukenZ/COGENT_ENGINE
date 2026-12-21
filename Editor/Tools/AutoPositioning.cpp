#define NOMINMAX
#include "AutoPositioning.hpp"
#include "../UI/ViewportInputState.hpp"
#include "../UI/ThemeTokens.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <limits>

namespace Cogent::Editor::Tools {

bool AutoPositioning::IsIndexSelected(int idx, const std::vector<int>& selectedIndices) {
    return std::find(selectedIndices.begin(), selectedIndices.end(), idx) != selectedIndices.end();
}

void AutoPositioning::TranslateActor(GameObject& obj, const glm::vec3& delta) {
    obj.model[3].x += delta.x;
    obj.model[3].y += delta.y;
    obj.model[3].z += delta.z;
    obj.localModel = obj.model;
    obj.aabbMin += delta;
    obj.aabbMax += delta;
}

bool AutoPositioning::ProjectWorldToViewport(
    const glm::vec3& worldPos,
    const glm::mat4& viewProj,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize,
    ImVec2& outScreenPos)
{
    glm::vec4 clip = viewProj * glm::vec4(worldPos, 1.0f);
    if (clip.w <= 1e-4f) return false;
    glm::vec3 ndc = glm::vec3(clip) / clip.w;
    if (ndc.z < 0.0f || ndc.z > 1.0f) return false;
    // Camera::getProjectionMatrix already applies Vulkan Y-flip (ndc.y = -1 top, +1 bottom)
    outScreenPos.x = vpOrigin.x + (ndc.x * 0.5f + 0.5f) * vpSize.x;
    outScreenPos.y = vpOrigin.y + (ndc.y * 0.5f + 0.5f) * vpSize.y;
    return true;
}

void AutoPositioning::DrawDashedLine(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 col, float thickness, float dashLen, float gapLen) {
    float dx = b.x - a.x;
    float dy = b.y - a.y;
    float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1.0f) return;
    float ux = dx / len;
    float uy = dy / len;
    float step = dashLen + gapLen;
    for (float t = 0.0f; t < len; t += step) {
        float tEnd = (std::min)(t + dashLen, len);
        dl->AddLine(ImVec2(a.x + ux * t, a.y + uy * t),
                    ImVec2(a.x + ux * tEnd, a.y + uy * tEnd),
                    col, thickness);
    }
}

SnapResult AutoPositioning::EvaluateMagneticSnap(
    int activeIndex,
    const std::vector<int>& selectedIndices,
    std::vector<GameObject>& objects,
    glm::mat4& activeModelMatrix,
    float snapThreshold,
    bool bypassSnap)
{
    SnapResult res{};
    if (activeIndex < 0 || activeIndex >= static_cast<int>(objects.size())) return res;

    const auto& activeObj = objects[activeIndex];
    // Compute current moved AABB from previous AABB half-extent + new model translation
    glm::vec3 prevCenter = (activeObj.aabbMin + activeObj.aabbMax) * 0.5f;
    glm::vec3 halfExt    = (activeObj.aabbMax - activeObj.aabbMin) * 0.5f;
    glm::vec3 posDelta   = glm::vec3(activeModelMatrix[3]) - glm::vec3(activeObj.model[3]);
    glm::vec3 curCenter  = prevCenter + posDelta;
    glm::vec3 curMin     = curCenter - halfExt;
    glm::vec3 curMax     = curCenter + halfExt;

    const char* axisNames[3] = { "X", "Y", "Z" };

    float bestDist[3]  = { snapThreshold, snapThreshold, snapThreshold };
    float bestDelta[3] = { 0.0f, 0.0f, 0.0f };
    bool  foundAxis[3] = { false, false, false };
    SmartGuideLine bestGuide[3];

    // Nearest neighbor distance ruler tracking (horizontal X and Y)
    float nearestGap = 12.0f;
    bool hasRuler = false;
    DistanceRuler bestRuler{};

    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (i == activeIndex || IsIndexSelected(i, selectedIndices)) continue;
        const auto& other = objects[i];
        if (!other.visible) continue;

        glm::vec3 oMin = other.aabbMin;
        glm::vec3 oMax = other.aabbMax;
        glm::vec3 oCenter = (oMin + oMax) * 0.5f;
        glm::vec3 oSize = oMax - oMin;
        bool isHugePlane = (oSize.x > 12.0f && oSize.y > 12.0f && oSize.z < 0.25f);

        // Skip very distant objects for snappy performance
        if (!isHugePlane && glm::length(oCenter - curCenter) > 35.0f) continue;

        // Evaluate 5 alignment pairs per axis
        for (int ax = 0; ax < 3; ++ax) {
            if (isHugePlane && ax != 2) continue; // Only floor-snap Z on huge ground planes!

            struct Candidate { float delta; float guideCoord; bool isFlush; const char* lbl; };
            Candidate cands[5] = {
                { oCenter[ax] - curCenter[ax], oCenter[ax], false, "Center" },
                { oMin[ax]    - curMin[ax],    oMin[ax],    false, "Min"    },
                { oMax[ax]    - curMax[ax],    oMax[ax],    false, "Max"    },
                { oMax[ax]    - curMin[ax],    oMax[ax],    true,  "Flush"  },
                { oMin[ax]    - curMax[ax],    oMin[ax],    true,  "Flush"  }
            };

            // For huge ground plane, only test resting ON TOP (oMax.z - curMin.z)
            int startC = isHugePlane ? 3 : 0;
            int endC   = isHugePlane ? 4 : 5;

            for (int c = startC; c < endC; ++c) {
                float d = std::abs(cands[c].delta);
                if (d < bestDist[ax]) {
                    bestDist[ax] = d;
                    bestDelta[ax] = cands[c].delta;
                    foundAxis[ax] = true;

                    glm::vec3 pStart = curCenter;
                    glm::vec3 pEnd   = oCenter;
                    pStart[ax] = cands[c].guideCoord;
                    pEnd[ax]   = cands[c].guideCoord;
                    if (isHugePlane) {
                        pStart = glm::vec3(curCenter.x - 1.5f, curCenter.y, oMax.z);
                        pEnd   = glm::vec3(curCenter.x + 1.5f, curCenter.y, oMax.z);
                    }

                    SmartGuideLine g{};
                    g.startWorld = pStart;
                    g.endWorld   = pEnd;
                    g.axis       = ax;
                    g.isFlush    = cands[c].isFlush;
                    g.badge      = isHugePlane ? "Floor Z" : (std::string(cands[c].lbl) + " " + axisNames[ax]);
                    bestGuide[ax] = g;
                }
            }
        }

        // Compute Canva-style nearest gap distance ruler on X or Y
        if (!isHugePlane) {
            bool overlapY = (curMin.y <= oMax.y + 0.5f && curMax.y >= oMin.y - 0.5f);
            bool overlapX = (curMin.x <= oMax.x + 0.5f && curMax.x >= oMin.x - 0.5f);
            if (overlapY) {
                float gapX = (curMin.x > oMax.x) ? (curMin.x - oMax.x) : ((oMin.x > curMax.x) ? (oMin.x - curMax.x) : -1.0f);
                if (gapX > 0.05f && gapX < nearestGap) {
                    nearestGap = gapX;
                    hasRuler = true;
                    float midY = (curCenter.y + oCenter.y) * 0.5f;
                    float midZ = curCenter.z;
                    bestRuler.axis = 0;
                    bestRuler.distanceMeters = gapX;
                    bestRuler.startWorld = glm::vec3((curMin.x > oMax.x) ? oMax.x : curMax.x, midY, midZ);
                    bestRuler.endWorld   = glm::vec3((curMin.x > oMax.x) ? curMin.x : oMin.x, midY, midZ);
                }
            }
            if (overlapX) {
                float gapY = (curMin.y > oMax.y) ? (curMin.y - oMax.y) : ((oMin.y > curMax.y) ? (oMin.y - curMax.y) : -1.0f);
                if (gapY > 0.05f && gapY < nearestGap) {
                    nearestGap = gapY;
                    hasRuler = true;
                    float midX = (curCenter.x + oCenter.x) * 0.5f;
                    float midZ = curCenter.z;
                    bestRuler.axis = 1;
                    bestRuler.distanceMeters = gapY;
                    bestRuler.startWorld = glm::vec3(midX, (curMin.y > oMax.y) ? oMax.y : curMax.y, midZ);
                    bestRuler.endWorld   = glm::vec3(midX, (curMin.y > oMax.y) ? curMin.y : oMin.y, midZ);
                }
            }
        }
    }

    // [FIX-07] Collect non-selected, non-huge-ground neighbor indices for Equal-Spacing Magnetic Snap!
    std::vector<int> validNeighbors;
    validNeighbors.reserve(objects.size());
    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (i == activeIndex || IsIndexSelected(i, selectedIndices)) continue;
        const auto& other = objects[i];
        if (!other.visible || other.isLight) continue;
        glm::vec3 oSize = other.aabbMax - other.aabbMin;
        bool isHugePlane = (oSize.x > 12.0f && oSize.y > 12.0f && oSize.z < 0.25f);
        if (isHugePlane) continue;
        glm::vec3 oCenter = (other.aabbMin + other.aabbMax) * 0.5f;
        if (glm::length(oCenter - curCenter) <= 35.0f) {
            validNeighbors.push_back(i);
        }
    }

    // [FIX-07] Equal-Spacing (Canva / Figma) Magnetic Snap along X, Y, Z:
    // If neighbors A & B have gap G (e.g. 1.00 m), dragging C near G from B (or A) immediately snaps C to exact G!
    // Also snaps C to exact midpoint between A & B, and softly snaps single-neighbor gap to clean 0.5m/1.0m increments.
    const float equalGapThreshold = (std::max)(snapThreshold, 0.26f);
    bool  eqFound[3] = { false, false, false };
    float eqBestDist[3] = { equalGapThreshold, equalGapThreshold, equalGapThreshold };
    float eqDelta[3] = { 0.0f, 0.0f, 0.0f };
    float eqMatchedGap[3] = { 0.0f, 0.0f, 0.0f };
    DistanceRuler eqRulerRef[3]{};
    DistanceRuler eqRulerActive[3]{};
    bool eqHasRef[3] = { false, false, false };

    for (int ax = 0; ax < 3; ++ax) {
        int p1 = (ax + 1) % 3;
        int p2 = (ax + 2) % 3;

        // Gather neighbors aligned/overlapping on the two perpendicular axes
        std::vector<int> rowNeighbors;
        for (int idx : validNeighbors) {
            const auto& o = objects[idx];
            bool ov1 = (curMin[p1] <= o.aabbMax[p1] + 1.25f && curMax[p1] >= o.aabbMin[p1] - 1.25f);
            bool ov2 = (curMin[p2] <= o.aabbMax[p2] + 1.25f && curMax[p2] >= o.aabbMin[p2] - 1.25f);
            if (ov1 && ov2) rowNeighbors.push_back(idx);
        }
        if (rowNeighbors.empty()) continue;

        std::sort(rowNeighbors.begin(), rowNeighbors.end(), [&](int a, int b) {
            return objects[a].aabbMin[ax] < objects[b].aabbMin[ax];
        });

        auto makeAxisRuler = [&](float startCoord, float endCoord, float perp1, float perp2, bool isEq) {
            DistanceRuler r{};
            r.axis = ax;
            r.distanceMeters = std::abs(endCoord - startCoord);
            r.isEqualGap = isEq;
            r.startWorld[ax] = startCoord; r.startWorld[p1] = perp1; r.startWorld[p2] = perp2;
            r.endWorld[ax]   = endCoord;   r.endWorld[p1]   = perp1; r.endWorld[p2]   = perp2;
            return r;
        };

        // Case 1: Match consecutive neighbor pair gap (A <-> B has gap G -> snap active next to B or A!)
        for (size_t k = 0; k + 1 < rowNeighbors.size(); ++k) {
            const auto& oA = objects[rowNeighbors[k]];
            const auto& oB = objects[rowNeighbors[k + 1]];
            float gapAB = oB.aabbMin[ax] - oA.aabbMax[ax];
            if (gapAB < 0.05f || gapAB > 15.0f) continue;

            glm::vec3 cA = (oA.aabbMin + oA.aabbMax) * 0.5f;
            glm::vec3 cB = (oB.aabbMin + oB.aabbMax) * 0.5f;
            float refP1 = (cA[p1] + cB[p1]) * 0.5f;
            float refP2 = (cA[p2] + cB[p2]) * 0.5f;

            // Active dragged to the + side of B
            if (curCenter[ax] > oB.aabbMax[ax]) {
                float targetMin = oB.aabbMax[ax] + gapAB;
                float delta = targetMin - curMin[ax];
                if (std::abs(delta) < eqBestDist[ax]) {
                    eqBestDist[ax] = std::abs(delta);
                    eqDelta[ax] = delta;
                    eqMatchedGap[ax] = gapAB;
                    eqFound[ax] = true;
                    eqHasRef[ax] = true;
                    eqRulerRef[ax] = makeAxisRuler(oA.aabbMax[ax], oB.aabbMin[ax], refP1, refP2, true);
                    eqRulerActive[ax] = makeAxisRuler(oB.aabbMax[ax], targetMin, (cB[p1] + curCenter[p1]) * 0.5f, (cB[p2] + curCenter[p2]) * 0.5f, true);
                }
            }
            // Active dragged to the - side of A
            if (curCenter[ax] < oA.aabbMin[ax]) {
                float targetMax = oA.aabbMin[ax] - gapAB;
                float delta = targetMax - curMax[ax];
                if (std::abs(delta) < eqBestDist[ax]) {
                    eqBestDist[ax] = std::abs(delta);
                    eqDelta[ax] = delta;
                    eqMatchedGap[ax] = gapAB;
                    eqFound[ax] = true;
                    eqHasRef[ax] = true;
                    eqRulerRef[ax] = makeAxisRuler(oA.aabbMax[ax], oB.aabbMin[ax], refP1, refP2, true);
                    eqRulerActive[ax] = makeAxisRuler(targetMax, oA.aabbMin[ax], (cA[p1] + curCenter[p1]) * 0.5f, (cA[p2] + curCenter[p2]) * 0.5f, true);
                }
            }
            // Case 2: Exact midpoint between A and B (A <--gap--> Active <--gap--> B)
            float activeSpan = curMax[ax] - curMin[ax];
            if (gapAB > activeSpan + 0.10f && curCenter[ax] > oA.aabbMax[ax] && curCenter[ax] < oB.aabbMin[ax]) {
                float midTarget = (oA.aabbMax[ax] + oB.aabbMin[ax]) * 0.5f;
                float delta = midTarget - curCenter[ax];
                if (std::abs(delta) < eqBestDist[ax]) {
                    float halfGap = (gapAB - activeSpan) * 0.5f;
                    eqBestDist[ax] = std::abs(delta);
                    eqDelta[ax] = delta;
                    eqMatchedGap[ax] = halfGap;
                    eqFound[ax] = true;
                    eqHasRef[ax] = true;
                    eqRulerRef[ax] = makeAxisRuler(oA.aabbMax[ax], midTarget - halfExt[ax], refP1, refP2, true);
                    eqRulerActive[ax] = makeAxisRuler(midTarget + halfExt[ax], oB.aabbMin[ax], refP1, refP2, true);
                }
            }
        }

        // Case 3: When setting the initial gap next to a single neighbor on X/Y, softly snap to clean 0.50m / 1.00m / 1.50m / 2.00m steps!
        if (!eqFound[ax] && ax < 2 && !foundAxis[ax]) {
            const float cleanSteps[] = { 0.5f, 1.0f, 1.5f, 2.0f, 3.0f };
            const float cleanStepThresh = (std::min)(snapThreshold * 0.72f, 0.14f);
            for (int idx : rowNeighbors) {
                const auto& o = objects[idx];
                glm::vec3 oC = (o.aabbMin + o.aabbMax) * 0.5f;
                float gap = 0.0f;
                float sign = 0.0f;
                if (curMin[ax] > o.aabbMax[ax]) { gap = curMin[ax] - o.aabbMax[ax]; sign = 1.0f; }
                else if (o.aabbMin[ax] > curMax[ax]) { gap = o.aabbMin[ax] - curMax[ax]; sign = -1.0f; }
                else continue;

                for (float targetStep : cleanSteps) {
                    float diff = targetStep - gap;
                    if (std::abs(diff) < cleanStepThresh && std::abs(diff) < eqBestDist[ax]) {
                        eqBestDist[ax] = std::abs(diff);
                        eqDelta[ax] = diff * sign;
                        eqMatchedGap[ax] = targetStep;
                        eqFound[ax] = true;
                        eqHasRef[ax] = false;
                        float sCoord = (sign > 0.0f) ? o.aabbMax[ax] : (o.aabbMin[ax] - targetStep);
                        float eCoord = (sign > 0.0f) ? (o.aabbMax[ax] + targetStep) : o.aabbMin[ax];
                        eqRulerActive[ax] = makeAxisRuler(sCoord, eCoord, (oC[p1] + curCenter[p1]) * 0.5f, (oC[p2] + curCenter[p2]) * 0.5f, true);
                    }
                }
            }
        }
    }

    for (int ax = 0; ax < 3; ++ax) {
        // Equal-Spacing snap takes priority over generic alignment on the dragged axis when matched!
        if (eqFound[ax]) {
            if (!bypassSnap) {
                activeModelMatrix[3][ax] += eqDelta[ax];
                res.appliedDelta[ax] = eqDelta[ax];
                res.snappedAny = true;
                res.snappedEqualGap = true;
                res.snappedActorIdx = activeIndex;
                char sumBuf[96];
                std::snprintf(sumBuf, sizeof(sumBuf), "%s %.2f m (%s)",
                    eqHasRef[ax] ? "EQUAL GAP =" : "SNAP GAP =", eqMatchedGap[ax], axisNames[ax]);
                res.lockSummary = sumBuf;
            }
            if (eqHasRef[ax]) res.rulers.push_back(eqRulerRef[ax]);
            res.rulers.push_back(eqRulerActive[ax]);
        } else if (foundAxis[ax]) {
            if (!bypassSnap) {
                activeModelMatrix[3][ax] += bestDelta[ax];
                res.appliedDelta[ax] = bestDelta[ax];
                res.snappedAny = true;
                res.snappedActorIdx = activeIndex;
                if (res.lockSummary.empty()) res.lockSummary = bestGuide[ax].badge;
            }
            res.guides.push_back(bestGuide[ax]);
        }
    }
    if (hasRuler && !res.snappedEqualGap) {
        // Recompute live ruler endpoint with applied delta so ruler stays exact
        bestRuler.endWorld += res.appliedDelta;
        bestRuler.distanceMeters = glm::length(bestRuler.endWorld - bestRuler.startWorld);
        res.rulers.push_back(bestRuler);
    }
    return res;
}

void AutoPositioning::DrawViewportOverlays(
    ImDrawList* dl,
    const SnapResult& snap,
    const std::vector<int>& selectedIndices,
    const std::vector<GameObject>& objects,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    // 1. Draw Hairline Gold 3D AABB wireframe around multi-selected actors (when >= 2 selected)
    if (selectedIndices.size() >= 2) {
        ImU32 boxCol = C::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.72f));
        static constexpr int edges[12][2] = {
            {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4}, {0,4},{1,5},{2,6},{3,7}
        };
        for (int idx : selectedIndices) {
            if (idx < 0 || idx >= static_cast<int>(objects.size())) continue;
            const auto& o = objects[idx];
            glm::vec3 mn = o.aabbMin, mx = o.aabbMax;
            glm::vec3 corners[8] = {
                {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
                {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}
            };
            ImVec2 sc[8];
            bool ok[8];
            for (int k = 0; k < 8; ++k) ok[k] = ProjectWorldToViewport(corners[k], viewProj, vpOrigin, vpSize, sc[k]);
            for (int e = 0; e < 12; ++e) {
                if (ok[edges[e][0]] && ok[edges[e][1]]) {
                    dl->AddLine(sc[edges[e][0]], sc[edges[e][1]], boxCol, 1.25f);
                }
            }
        }
    }

    // 2. Draw Canva-style Smart Magnetic Guide Lines + Badges
    for (const auto& g : snap.guides) {
        ImVec2 pA, pB;
        if (ProjectWorldToViewport(g.startWorld, viewProj, vpOrigin, vpSize, pA) &&
            ProjectWorldToViewport(g.endWorld, viewProj, vpOrigin, vpSize, pB)) {
            ImU32 lineCol = g.isFlush ? IM_COL32(56, 189, 248, 245) : C::ToU32(C::GoldHover);
            DrawDashedLine(dl, pA, pB, lineCol, 1.8f, 7.0f, 4.0f);
            dl->AddCircleFilled(pA, 3.5f, lineCol, 12);
            dl->AddCircleFilled(pB, 3.5f, lineCol, 12);

            ImVec2 mid((pA.x + pB.x) * 0.5f, (pA.y + pB.y) * 0.5f);
            ImVec2 tSz = ImGui::CalcTextSize(g.badge.c_str());
            ImVec2 b0(mid.x - tSz.x * 0.5f - 6.0f, mid.y - tSz.y * 0.5f - 3.0f);
            ImVec2 b1(mid.x + tSz.x * 0.5f + 6.0f, mid.y + tSz.y * 0.5f + 3.0f);
            dl->AddRectFilled(b0, b1, IM_COL32(11, 12, 14, 225), 4.0f);
            dl->AddRect(b0, b1, lineCol, 4.0f, 0, 1.0f);
            dl->AddText(ImVec2(b0.x + 6.0f, b0.y + 3.0f), lineCol, g.badge.c_str());
        }
    }

    // 1b. [FIX-07] Magnetic Snap Lock Highlight Box + Top-Center Snap Banner!
    if (snap.snappedAny && snap.snappedActorIdx >= 0 && snap.snappedActorIdx < static_cast<int>(objects.size())) {
        const auto& o = objects[snap.snappedActorIdx];
        glm::vec3 mn = o.aabbMin, mx = o.aabbMax;
        glm::vec3 corners[8] = {
            {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
            {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}
        };
        static constexpr int edges[12][2] = {
            {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4}, {0,4},{1,5},{2,6},{3,7}
        };
        ImU32 lockCol = snap.snappedEqualGap ? IM_COL32(46, 204, 113, 245) : C::ToU32(C::GoldHover);
        ImVec2 sc[8]; bool ok[8];
        for (int k = 0; k < 8; ++k) ok[k] = ProjectWorldToViewport(corners[k], viewProj, vpOrigin, vpSize, sc[k]);
        for (int e = 0; e < 12; ++e) {
            if (ok[edges[e][0]] && ok[edges[e][1]]) {
                dl->AddLine(sc[edges[e][0]], sc[edges[e][1]], lockCol, 2.2f);
            }
        }

        if (!snap.lockSummary.empty()) {
            char pillTxt[128];
            std::snprintf(pillTxt, sizeof(pillTxt), "AUTO-POSITION LOCKED: %s  (Hold Alt = Free)", snap.lockSummary.c_str());
            ImVec2 tsz = ImGui::CalcTextSize(pillTxt);
            float bx = vpOrigin.x + (vpSize.x - tsz.x) * 0.5f;
            float by = vpOrigin.y + 14.0f;
            dl->AddRectFilled(ImVec2(bx - 12.0f, by), ImVec2(bx + tsz.x + 12.0f, by + tsz.y + 10.0f), IM_COL32(11, 18, 14, 232), 5.0f);
            dl->AddRect(ImVec2(bx - 12.0f, by), ImVec2(bx + tsz.x + 12.0f, by + tsz.y + 10.0f), lockCol, 5.0f, 0, 1.5f);
            dl->AddText(ImVec2(bx, by + 5.0f), lockCol, pillTxt);
        }
    }

    // 3. Draw Real-Time Distance Ruler Pills (Emerald Double-Bracket for Equal-Gap Lock, Gold for standard distance)
    for (const auto& r : snap.rulers) {
        ImVec2 pA, pB;
        if (ProjectWorldToViewport(r.startWorld, viewProj, vpOrigin, vpSize, pA) &&
            ProjectWorldToViewport(r.endWorld, viewProj, vpOrigin, vpSize, pB)) {
            ImU32 rulerCol = r.isEqualGap ? IM_COL32(46, 204, 113, 250) : C::ToU32(C::GoldPrimary);
            dl->AddLine(pA, pB, rulerCol, r.isEqualGap ? 2.4f : 1.4f);
            dl->AddCircleFilled(pA, r.isEqualGap ? 4.0f : 2.5f, rulerCol, 8);
            dl->AddCircleFilled(pB, r.isEqualGap ? 4.0f : 2.5f, rulerCol, 8);

            // End-cap perpendicular ticks for crisp Canva/Figma spacing brackets
            if (r.isEqualGap) {
                ImVec2 dir(pB.x - pA.x, pB.y - pA.y);
                float len = std::sqrt(dir.x * dir.x + dir.y * dir.y);
                if (len > 4.0f) {
                    ImVec2 perp(-dir.y / len * 7.0f, dir.x / len * 7.0f);
                    dl->AddLine(ImVec2(pA.x - perp.x, pA.y - perp.y), ImVec2(pA.x + perp.x, pA.y + perp.y), rulerCol, 2.0f);
                    dl->AddLine(ImVec2(pB.x - perp.x, pB.y - perp.y), ImVec2(pB.x + perp.x, pB.y + perp.y), rulerCol, 2.0f);
                }
            }

            char distLbl[40];
            if (r.isEqualGap) snprintf(distLbl, sizeof(distLbl), "= %.2f m", r.distanceMeters);
            else              snprintf(distLbl, sizeof(distLbl), "%.2f m", r.distanceMeters);
            ImVec2 mid((pA.x + pB.x) * 0.5f, (pA.y + pB.y) * 0.5f - 16.0f);
            ImVec2 tSz = ImGui::CalcTextSize(distLbl);
            ImVec2 b0(mid.x - tSz.x * 0.5f - 7.0f, mid.y - tSz.y * 0.5f - 3.0f);
            ImVec2 b1(mid.x + tSz.x * 0.5f + 7.0f, mid.y + tSz.y * 0.5f + 3.0f);
            dl->AddRectFilled(b0, b1, r.isEqualGap ? IM_COL32(10, 26, 16, 238) : IM_COL32(14, 16, 20, 220), 4.0f);
            dl->AddRect(b0, b1, rulerCol, 4.0f, 0, r.isEqualGap ? 1.4f : 1.0f);
            dl->AddText(ImVec2(b0.x + 7.0f, b0.y + 3.0f), rulerCol, distLbl);
        }
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawPhysicsDebugBounds(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    static constexpr int edges[12][2] = {
        {0,1},{1,2},{2,3},{3,0}, {4,5},{5,6},{6,7},{7,4}, {0,4},{1,5},{2,6},{3,7}
    };

    const size_t maxDraw = (std::min)(objects.size(), static_cast<size_t>(512));
    for (size_t i = 0; i < maxDraw; ++i) {
        const auto& o = objects[i];
        if (!o.visible || !o.physics.enabled || o.isLight || o.meshID == MESH_EMPTY) continue;

        ImU32 col = IM_COL32(82, 218, 255, 195); // Dynamic = Cyan
        if (o.physics.isSensor) {
            col = IM_COL32(248, 174, 58, 215);   // Sensor/Trigger = Warm Orange
        } else if (o.physics.motionType == PhysicsMotionType::Static) {
            col = IM_COL32(76, 212, 132, 185);   // Static = Emerald Green
        } else if (o.physics.motionType == PhysicsMotionType::Kinematic) {
            col = IM_COL32(198, 136, 255, 200);  // Kinematic = Violet
        }

        glm::vec3 mn = o.aabbMin;
        glm::vec3 mx = o.aabbMax;
        if (mx.z - mn.z < 0.02f) {
            mn.z -= 0.10f; // Match Jolt plane slab thickness visually
        }

        glm::vec3 corners[8] = {
            {mn.x, mn.y, mn.z}, {mx.x, mn.y, mn.z}, {mx.x, mx.y, mn.z}, {mn.x, mx.y, mn.z},
            {mn.x, mn.y, mx.z}, {mx.x, mn.y, mx.z}, {mx.x, mx.y, mx.z}, {mn.x, mx.y, mx.z}
        };
        ImVec2 sc[8];
        bool ok[8];
        for (int k = 0; k < 8; ++k) ok[k] = ProjectWorldToViewport(corners[k], viewProj, vpOrigin, vpSize, sc[k]);
        for (int e = 0; e < 12; ++e) {
            if (ok[edges[e][0]] && ok[edges[e][1]]) {
                dl->AddLine(sc[edges[e][0]], sc[edges[e][1]], col, 1.35f);
            }
        }
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawAudioSourceGizmo(
    ImDrawList* dl,
    const GameObject& obj,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || !obj.audio.enabled || !obj.audio.spatial3D || vpSize.x < 10.0f || vpSize.y < 10.0f) return;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();
    glm::vec3 center(obj.model[3]);

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    auto drawCircle3D = [&](float radius, int planeMode, ImU32 col, float thickness) {
        if (radius <= 0.05f) return;
        constexpr int SEGS = 36;
        ImVec2 prev{};
        bool prevOk = false;
        for (int i = 0; i <= SEGS; ++i) {
            float a = (static_cast<float>(i) / static_cast<float>(SEGS)) * 6.2831853f;
            float ca = std::cos(a) * radius;
            float sa = std::sin(a) * radius;
            glm::vec3 wp = center;
            if (planeMode == 0)      wp += glm::vec3(ca, sa, 0.0f); // XY ring
            else if (planeMode == 1) wp += glm::vec3(ca, 0.0f, sa); // XZ ring
            else                     wp += glm::vec3(0.0f, ca, sa); // YZ ring
            ImVec2 sp{};
            bool ok = ProjectWorldToViewport(wp, viewProj, vpOrigin, vpSize, sp);
            if (ok && prevOk) dl->AddLine(prev, sp, col, thickness);
            prev = sp;
            prevOk = ok;
        }
    };

    // Inner minDistance sphere (Metallic Gold) + outer maxDistance horizon ring (Soft Cyan)
    drawCircle3D(obj.audio.minDistance, 0, IM_COL32(212, 175, 55, 225), 1.6f);
    drawCircle3D(obj.audio.minDistance, 1, IM_COL32(212, 175, 55, 130), 1.1f);
    drawCircle3D(obj.audio.maxDistance, 0, IM_COL32(78, 198, 240, 155), 1.3f);

    dl->PopClipRect();
}

void AutoPositioning::DrawCollaboratorPresence(
    ImDrawList* dl,
    const std::vector<Cogent::Network::PeerPresence>& peers,
    const std::vector<Cogent::Network::ActorLockInfo>& locks,
    const std::vector<GameObject>& objects,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;
    if (peers.empty() && locks.empty()) return;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 view = camera.getViewMatrix();
    glm::mat4 proj = camera.getProjectionMatrix(aspect);
    proj[1][1] *= -1.0f;
    glm::mat4 viewProj = proj * view;

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    // 1. Draw Remote Collaborator 3D Camera Frustums + Floating Name/Ping Pills
    for (const auto& peer : peers) {
        const ImU32 col = IM_COL32(
            static_cast<int>(std::clamp(peer.badgeColor.r, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(peer.badgeColor.g, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(peer.badgeColor.b, 0.0f, 1.0f) * 255.0f),
            240);
        const ImU32 colSoft = IM_COL32(
            static_cast<int>(std::clamp(peer.badgeColor.r, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(peer.badgeColor.g, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(peer.badgeColor.b, 0.0f, 1.0f) * 255.0f),
            120);

        glm::vec3 fwd = glm::length(peer.cameraForward) > 0.001f ? glm::normalize(peer.cameraForward) : glm::vec3(0, 1, 0);
        glm::vec3 upHint = glm::length(peer.cameraUp) > 0.001f ? glm::normalize(peer.cameraUp) : glm::vec3(0, 0, 1);
        glm::vec3 right = glm::cross(fwd, upHint);
        if (glm::length(right) < 0.001f) right = glm::vec3(1, 0, 0);
        else right = glm::normalize(right);
        glm::vec3 up = glm::normalize(glm::cross(right, fwd));

        const glm::vec3 apex = peer.cameraPos;
        const float dist = 1.15f;
        const float halfW = 0.58f;
        const float halfH = 0.36f;
        const glm::vec3 center = apex + fwd * dist;

        glm::vec3 c[4] = {
            center - right * halfW + up * halfH,
            center + right * halfW + up * halfH,
            center + right * halfW - up * halfH,
            center - right * halfW - up * halfH
        };

        ImVec2 sApex, sc[4];
        bool okApex = ProjectWorldToViewport(apex, viewProj, vpOrigin, vpSize, sApex);
        bool okC[4];
        for (int i = 0; i < 4; ++i) okC[i] = ProjectWorldToViewport(c[i], viewProj, vpOrigin, vpSize, sc[i]);

        // Frustum rays & near quad
        for (int i = 0; i < 4; ++i) {
            if (okApex && okC[i]) dl->AddLine(sApex, sc[i], colSoft, 1.4f);
            int next = (i + 1) % 4;
            if (okC[i] && okC[next]) dl->AddLine(sc[i], sc[next], col, 1.8f);
        }
        if (okApex) {
            dl->AddCircleFilled(sApex, 5.5f, col);
            dl->AddCircle(sApex, 7.5f, IM_COL32(15, 16, 20, 220), 12, 1.5f);

            char labelBuf[96];
            if (peer.pingMs > 0.01f)
                std::snprintf(labelBuf, sizeof(labelBuf), "%s (%.1fms)", peer.userName.c_str(), peer.pingMs);
            else
                std::snprintf(labelBuf, sizeof(labelBuf), "%s", peer.userName.c_str());

            ImVec2 tsz = ImGui::CalcTextSize(labelBuf);
            ImVec2 p0(sApex.x - tsz.x * 0.5f - 7.0f, sApex.y - tsz.y - 16.0f);
            ImVec2 p1(sApex.x + tsz.x * 0.5f + 7.0f, sApex.y - 10.0f);
            dl->AddRectFilled(p0, p1, IM_COL32(16, 17, 22, 225), 5.0f);
            dl->AddRect(p0, p1, col, 5.0f, 0, 1.3f);
            dl->AddText(ImVec2(p0.x + 7.0f, p0.y + 3.0f), IM_COL32(242, 240, 232, 255), labelBuf);
        }
    }

    // 2. Draw Soft-Lock Wireframes & Golden/Peer "Edited by <Name>" Badges on Locked Actors
    for (const auto& lk : locks) {
        const GameObject* target = nullptr;
        for (const auto& obj : objects) {
            if (obj.uuid == lk.actorUuid) { target = &obj; break; }
        }
        if (!target) continue;

        const ImU32 col = IM_COL32(
            static_cast<int>(std::clamp(lk.ownerColor.r, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(lk.ownerColor.g, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(lk.ownerColor.b, 0.0f, 1.0f) * 255.0f),
            245);

        glm::vec3 bMin = target->aabbMin;
        glm::vec3 bMax = target->aabbMax;
        if (glm::length(bMax - bMin) < 0.01f) {
            glm::vec3 p = glm::vec3(target->model[3]);
            bMin = p - glm::vec3(0.55f);
            bMax = p + glm::vec3(0.55f);
        }

        glm::vec3 corners[8] = {
            {bMin.x, bMin.y, bMin.z}, {bMax.x, bMin.y, bMin.z},
            {bMax.x, bMax.y, bMin.z}, {bMin.x, bMax.y, bMin.z},
            {bMin.x, bMin.y, bMax.z}, {bMax.x, bMin.y, bMax.z},
            {bMax.x, bMax.y, bMax.z}, {bMin.x, bMax.y, bMax.z}
        };
        static const int edges[12][2] = {
            {0,1},{1,2},{2,3},{3,0},
            {4,5},{5,6},{6,7},{7,4},
            {0,4},{1,5},{2,6},{3,7}
        };
        ImVec2 sc[8];
        bool ok[8];
        for (int i = 0; i < 8; ++i) ok[i] = ProjectWorldToViewport(corners[i], viewProj, vpOrigin, vpSize, sc[i]);
        for (int e = 0; e < 12; ++e) {
            if (ok[edges[e][0]] && ok[edges[e][1]]) {
                dl->AddLine(sc[edges[e][0]], sc[edges[e][1]], col, 2.0f);
            }
        }

        glm::vec3 badgePos((bMin.x + bMax.x) * 0.5f, (bMin.y + bMax.y) * 0.5f, bMax.z + 0.35f);
        ImVec2 sBadge;
        if (ProjectWorldToViewport(badgePos, viewProj, vpOrigin, vpSize, sBadge)) {
            std::string txt = "Edited by " + lk.ownerName;
            ImVec2 tsz = ImGui::CalcTextSize(txt.c_str());
            ImVec2 p0(sBadge.x - tsz.x * 0.5f - 8.0f, sBadge.y - tsz.y * 0.5f - 4.0f);
            ImVec2 p1(sBadge.x + tsz.x * 0.5f + 8.0f, sBadge.y + tsz.y * 0.5f + 4.0f);
            dl->AddRectFilled(p0, p1, IM_COL32(24, 21, 14, 235), 5.0f);
            dl->AddRect(p0, p1, col, 5.0f, 0, 1.5f);
            dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 4.0f), col, txt.c_str());
        }
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawLightGizmos(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    int selectedIndex,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 view = camera.getViewMatrix();
    glm::mat4 proj = camera.getProjectionMatrix(aspect);
    proj[1][1] *= -1.0f;
    glm::mat4 viewProj = proj * view;

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    for (int idx = 0; idx < static_cast<int>(objects.size()); ++idx) {
        const auto& obj = objects[idx];
        if (!obj.isLight || !obj.visible) continue;
        const bool isSel = (idx == selectedIndex);
        // Always show Directional/Spot/Area gizmos (subtle when unselected, vivid gold/colored when selected); Point range only when selected
        if (obj.lightType == 1 && !isSel) continue;

        glm::vec3 pos = glm::vec3(obj.model[3]);
        glm::vec3 dir = obj.getLightDirection();
        glm::vec3 upRef = (std::fabs(dir.z) < 0.95f) ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
        glm::vec3 right = glm::normalize(glm::cross(upRef, dir));
        glm::vec3 up    = glm::normalize(glm::cross(dir, right));

        const int alpha = isSel ? 235 : 110;
        const ImU32 col = IM_COL32(
            static_cast<int>(std::clamp(obj.lightColor.r, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(obj.lightColor.g, 0.0f, 1.0f) * 255.0f),
            static_cast<int>(std::clamp(obj.lightColor.b, 0.0f, 1.0f) * 255.0f),
            alpha);

        if (obj.lightType == 0) {
            // Directional Light: Sun circle + 4 parallel direction rays
            ImVec2 sPos, sTip;
            if (ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sPos)) {
                dl->AddCircle(sPos, isSel ? 10.0f : 7.0f, col, 16, 1.8f);
                dl->AddCircleFilled(sPos, 3.5f, col, 12);
                if (isSel) dl->AddText(ImVec2(sPos.x + 12.0f, sPos.y - 7.0f), col, "SUN / DIR");
            }
            const float rayLen = isSel ? 2.6f : 1.5f;
            if (ProjectWorldToViewport(pos + dir * rayLen, viewProj, vpOrigin, vpSize, sTip) &&
                ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sPos)) {
                dl->AddLine(sPos, sTip, col, isSel ? 2.2f : 1.4f);
            }
            const glm::vec3 offs[4] = { right * 0.4f, -right * 0.4f, up * 0.4f, -up * 0.4f };
            for (const auto& o : offs) {
                ImVec2 a, b;
                if (ProjectWorldToViewport(pos + o, viewProj, vpOrigin, vpSize, a) &&
                    ProjectWorldToViewport(pos + o + dir * (rayLen * 0.85f), viewProj, vpOrigin, vpSize, b)) {
                    dl->AddLine(a, b, col, 1.2f);
                }
            }
        } else if (obj.lightType == 1) {
            // Point Light: Horizon + vertical radius rings when selected
            const float r = std::min(obj.lightRange, 25.0f);
            const int segs = 32;
            for (int plane = 0; plane < 2; ++plane) {
                ImVec2 prev{}; bool prevOk = false;
                for (int s = 0; s <= segs; ++s) {
                    float a = 6.2831853f * static_cast<float>(s) / static_cast<float>(segs);
                    glm::vec3 pt = (plane == 0)
                        ? (pos + glm::vec3(std::cos(a) * r, std::sin(a) * r, 0.0f))
                        : (pos + glm::vec3(std::cos(a) * r, 0.0f, std::sin(a) * r));
                    ImVec2 sp; bool ok = ProjectWorldToViewport(pt, viewProj, vpOrigin, vpSize, sp);
                    if (s > 0 && ok && prevOk) dl->AddLine(prev, sp, col, 1.2f);
                    prev = sp; prevOk = ok;
                }
            }
        } else if (obj.lightType == 2) {
            // Spot Light: 3D wireframe cone matching lightOuterAngle
            float coneLen = std::min(obj.lightRange, isSel ? 8.0f : 3.5f);
            float outerRad = glm::radians(std::clamp(obj.lightOuterAngle, 2.0f, 82.0f));
            float baseR = coneLen * std::tan(outerRad);
            glm::vec3 baseC = pos + dir * coneLen;

            ImVec2 sApex; bool okApex = ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sApex);
            const int segs = 24;
            ImVec2 prev{}; bool prevOk = false;
            for (int s = 0; s <= segs; ++s) {
                float a = 6.2831853f * static_cast<float>(s) / static_cast<float>(segs);
                glm::vec3 rim = baseC + (right * std::cos(a) + up * std::sin(a)) * baseR;
                ImVec2 sp; bool ok = ProjectWorldToViewport(rim, viewProj, vpOrigin, vpSize, sp);
                if (s > 0 && ok && prevOk) dl->AddLine(prev, sp, col, isSel ? 1.6f : 1.1f);
                if ((s % 6 == 0) && okApex && ok) dl->AddLine(sApex, sp, col, isSel ? 1.5f : 1.0f);
                prev = sp; prevOk = ok;
            }
        } else if (obj.lightType == 3) {
            // Area / Rect Light: 3D wireframe rectangle matching lightAreaWidth x lightAreaHeight + normal arrow
            float hw = obj.lightAreaWidth * 0.5f;
            float hh = obj.lightAreaHeight * 0.5f;
            glm::vec3 c[4] = {
                pos - right * hw - up * hh,
                pos + right * hw - up * hh,
                pos + right * hw + up * hh,
                pos - right * hw + up * hh
            };
            ImVec2 sc[4]; bool ok[4];
            for (int i = 0; i < 4; ++i) ok[i] = ProjectWorldToViewport(c[i], viewProj, vpOrigin, vpSize, sc[i]);
            for (int i = 0; i < 4; ++i) {
                int n = (i + 1) % 4;
                if (ok[i] && ok[n]) dl->AddLine(sc[i], sc[n], col, isSel ? 2.0f : 1.3f);
            }
            ImVec2 sC, sN;
            if (ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sC) &&
                ProjectWorldToViewport(pos + dir * 1.4f, viewProj, vpOrigin, vpSize, sN)) {
                dl->AddLine(sC, sN, col, 1.8f);
            }
        }
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawVirtualCameraGizmos(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    int selectedIndex,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize,
    int* outClickedCamIdx)
{
    if (outClickedCamIdx) *outClickedCamIdx = -1;
    if (!dl || vpSize.x < 16.0f || vpSize.y < 16.0f) return;

    const float aspect = vpSize.x / vpSize.y;
    const glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    const ImVec2 mousePos = ImGui::GetMousePos();
    const bool   lmbClick = ImGui::IsMouseClicked(ImGuiMouseButton_Left);

    for (size_t i = 0; i < objects.size(); ++i) {
        const auto& obj = objects[i];
        if (!obj.visible || !obj.virtualCamera.enabled) continue;

        const bool isSel = (static_cast<int>(i) == selectedIndex);
        const auto& vc   = obj.virtualCamera;

        const glm::vec3 pos = glm::vec3(obj.model[3]);
        glm::vec3 fwd = glm::vec3(obj.model[1]);
        if (glm::length(fwd) < 1e-4f) fwd = glm::vec3(0.0f, 1.0f, 0.0f);
        else fwd = glm::normalize(fwd);

        // If LookAt actor is assigned, orient gizmo frustum & raycast straight at it!
        if (vc.lookAtActorId >= 0) {
            for (const auto& t : objects) {
                if (t.id == vc.lookAtActorId) {
                    glm::vec3 d = (glm::vec3(t.model[3]) + vc.lookAtOffset) - pos;
                    if (glm::length(d) > 1e-4f) fwd = glm::normalize(d);
                    break;
                }
            }
        }

        glm::vec3 worldUp(0.0f, 0.0f, 1.0f);
        if (std::abs(glm::dot(fwd, worldUp)) > 0.98f) worldUp = glm::vec3(0.0f, 1.0f, 0.0f);
        const glm::vec3 right = glm::normalize(glm::cross(fwd, worldUp));
        const glm::vec3 up    = glm::normalize(glm::cross(right, fwd));

        const ImU32 frustCol = isSel ? IM_COL32(229, 199, 107, 235) : IM_COL32(56, 189, 248, 175);
        const ImU32 rayCol   = isSel ? IM_COL32(56, 189, 248, 240)  : IM_COL32(56, 189, 248, 145);
        const ImU32 bodyFill = isSel ? IM_COL32(212, 175, 55, 225)  : IM_COL32(28, 34, 44, 215);
        const ImU32 bodyEdge = isSel ? IM_COL32(255, 235, 160, 255) : IM_COL32(56, 189, 248, 235);

        // 1. 3D Perspective View Frustum Wireframe + Top UP Orientation Indicator
        const float fovRad   = glm::radians(std::clamp(vc.computeVerticalFovDeg(), 15.0f, 120.0f));
        const float nearD    = 0.35f;
        const float farD     = isSel ? 9.0f : 4.2f;
        const float camAsp   = 16.0f / 9.0f;
        const float nH       = std::tan(fovRad * 0.5f) * nearD;
        const float nW       = nH * camAsp;
        const float fH       = std::tan(fovRad * 0.5f) * farD;
        const float fW       = fH * camAsp;

        const glm::vec3 nC = pos + fwd * nearD;
        const glm::vec3 fC = pos + fwd * farD;
        const glm::vec3 nPts[4] = {
            nC - right * nW + up * nH,
            nC + right * nW + up * nH,
            nC + right * nW - up * nH,
            nC - right * nW - up * nH
        };
        const glm::vec3 fPts[4] = {
            fC - right * fW + up * fH,
            fC + right * fW + up * fH,
            fC + right * fW - up * fH,
            fC - right * fW - up * fH
        };

        ImVec2 sN[4]{}, sF[4]{}, sPos{};
        bool okN[4]{}, okF[4]{};
        const bool okPos = ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sPos);
        for (int k = 0; k < 4; ++k) {
            okN[k] = ProjectWorldToViewport(nPts[k], viewProj, vpOrigin, vpSize, sN[k]);
            okF[k] = ProjectWorldToViewport(fPts[k], viewProj, vpOrigin, vpSize, sF[k]);
        }
        const float lineW = isSel ? 1.6f : 1.1f;
        for (int k = 0; k < 4; ++k) {
            const int nxt = (k + 1) & 3;
            if (okN[k] && okN[nxt]) dl->AddLine(sN[k], sN[nxt], frustCol, lineW);
            if (okF[k] && okF[nxt]) dl->AddLine(sF[k], sF[nxt], frustCol, lineW);
            if (okN[k] && okF[k])   dl->AddLine(sN[k], sF[k],   frustCol, lineW);
            if (okPos  && okN[k])   dl->AddLine(sPos,  sN[k],   frustCol, 1.0f);
        }
        // Top UP indicator triangle above the near plane
        ImVec2 sUpTip{};
        if (okN[0] && okN[1] && ProjectWorldToViewport(nC + up * (nH * 1.65f), viewProj, vpOrigin, vpSize, sUpTip)) {
            dl->AddTriangleFilled(sN[0], sN[1], sUpTip, isSel ? IM_COL32(212, 175, 55, 130) : IM_COL32(56, 189, 248, 95));
            dl->AddTriangle(sN[0], sN[1], sUpTip, frustCol, 1.2f);
        }

        // 2. Center Forward Sightline Raycast (shows exact aim direction & hit distance!)
        constexpr float kMaxSightDist = 45.0f;
        float bestT = kMaxSightDist;
        bool  hitSomething = false;
        for (size_t j = 0; j < objects.size(); ++j) {
            if (j == i) continue;
            const auto& o = objects[j];
            if (!o.visible || o.isLight || o.virtualCamera.enabled || o.hasUIWidget) continue;
            float tHit = 0.0f;
            if (Cogent::Editor::UI::IntersectRayAABBSlab(pos, fwd, o.aabbMin, o.aabbMax, bestT, tHit)) {
                bestT = tHit;
                hitSomething = true;
            }
        }
        const glm::vec3 rayEnd = pos + fwd * bestT;
        ImVec2 sEnd{};
        if (okPos && ProjectWorldToViewport(rayEnd, viewProj, vpOrigin, vpSize, sEnd)) {
            DrawDashedLine(dl, sPos, sEnd, rayCol, isSel ? 1.8f : 1.2f, 6.0f, 4.0f);
            if (hitSomething) {
                dl->AddCircle(sEnd, isSel ? 6.5f : 4.5f, IM_COL32(46, 204, 113, 240), 16, 1.6f);
                dl->AddCircleFilled(sEnd, 2.5f, IM_COL32(46, 204, 113, 255), 10);
                char distLbl[32];
                std::snprintf(distLbl, sizeof(distLbl), "%.1fm", bestT);
                dl->AddText(ImVec2(sEnd.x + 8.0f, sEnd.y - 7.0f), IM_COL32(210, 250, 225, 240), distLbl);
            } else {
                dl->AddCircleFilled(sEnd, 2.5f, rayCol, 8);
            }
        }

        // 3. Always-Visible 3D Camera Icon Badge (body + lens cone + clickable hit target!)
        if (okPos) {
            const float bw = 13.0f, bh = 9.0f;
            const ImVec2 bMin(sPos.x - bw, sPos.y - bh);
            const ImVec2 bMax(sPos.x + bw * 0.65f, sPos.y + bh);
            dl->AddRectFilled(bMin, bMax, bodyFill, 3.0f);
            dl->AddRect(bMin, bMax, bodyEdge, 3.0f, 0, 1.5f);
            // Lens trapezoid on right side of icon
            const ImVec2 l0(bMax.x, sPos.y - 4.0f);
            const ImVec2 l1(bMax.x + 7.5f, sPos.y - 7.0f);
            const ImVec2 l2(bMax.x + 7.5f, sPos.y + 7.0f);
            const ImVec2 l3(bMax.x, sPos.y + 4.0f);
            dl->AddQuadFilled(l0, l1, l2, l3, bodyFill);
            dl->AddQuad(l0, l1, l2, l3, bodyEdge, 1.4f);
            // Lens circle indicator
            dl->AddCircleFilled(ImVec2(sPos.x - 2.0f, sPos.y), 3.2f, isSel ? IM_COL32(15, 18, 22, 230) : IM_COL32(56, 189, 248, 230), 12);

            // Label badge below icon
            const ImVec2 tsz = ImGui::CalcTextSize(obj.name.c_str());
            const ImVec2 lPos(sPos.x - tsz.x * 0.5f, bMax.y + 3.0f);
            dl->AddRectFilled(ImVec2(lPos.x - 4.0f, lPos.y - 1.0f),
                              ImVec2(lPos.x + tsz.x + 4.0f, lPos.y + tsz.y + 1.0f),
                              IM_COL32(12, 15, 20, 185), 3.0f);
            dl->AddText(lPos, isSel ? IM_COL32(235, 205, 110, 255) : IM_COL32(215, 235, 250, 230), obj.name.c_str());

            // Click on 3D Camera Icon selects this Virtual Camera!
            if (outClickedCamIdx && lmbClick &&
                mousePos.x >= bMin.x - 4.0f && mousePos.x <= l1.x + 4.0f &&
                mousePos.y >= bMin.y - 4.0f && mousePos.y <= bMax.y + 4.0f) {
                *outClickedCamIdx = static_cast<int>(i);
            }
        }
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawWindVisuals(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    const glm::vec3& windDir,
    float windSpeed,
    float globalTime,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize)
{
    if (!dl || vpSize.x < 16.0f || vpSize.y < 16.0f || windSpeed <= 0.05f) return;

    float aspect = vpSize.x / vpSize.y;
    glm::mat4 proj = camera.getProjectionMatrix(aspect);
    proj[1][1] *= -1.0f;
    glm::mat4 viewProj = proj * camera.getViewMatrix();

    glm::vec3 dir = (glm::length(windDir) > 1e-4f) ? glm::normalize(windDir) : glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 upRef = (std::fabs(dir.z) < 0.95f) ? glm::vec3(0, 0, 1) : glm::vec3(1, 0, 0);
    glm::vec3 side  = glm::normalize(glm::cross(upRef, dir));
    glm::vec3 up    = glm::normalize(glm::cross(dir, side));

    // Velocity-mapped streamline color: Calm Cyan -> Moderate Emerald -> Strong Gold -> Gale Crimson
    float speedNorm = std::clamp(windSpeed / 30.0f, 0.0f, 1.0f);
    int rC = static_cast<int>(std::clamp(speedNorm * 2.0f, 0.0f, 1.0f) * 245.0f + 10.0f);
    int gC = static_cast<int>((1.0f - std::max(0.0f, speedNorm - 0.55f) * 1.8f) * 215.0f);
    int bC = static_cast<int>((1.0f - speedNorm) * 240.0f);
    ImU32 streamCol = IM_COL32(rC, gC, bC, 135);

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    // 1. Animated 3D Wind Tunnel Streamlines (3x5 ribbons deflecting around nearby aerodynamic objects!)
    glm::vec3 center = glm::vec3(0.0f, 1.0f, 2.2f);
    float animShift = std::fmod(globalTime * std::clamp(windSpeed * 0.45f, 1.0f, 12.0f), 2.5f);
    for (int iz = -1; iz <= 1; ++iz) {
        for (int iy = -2; iy <= 2; ++iy) {
            glm::vec3 baseStart = center + side * (iy * 2.1f) + up * (iz * 1.35f) - dir * 8.0f;
            ImVec2 prev{}; bool prevOk = false;
            constexpr int kSteps = 14;
            for (int s = 0; s <= kSteps; ++s) {
                float t = static_cast<float>(s) * 1.25f + animShift;
                glm::vec3 pt = baseStart + dir * t;
                // Gentle aerodynamic deflection around active rigid wind-tunnel objects
                for (const auto& o : objects) {
                    if (!o.visible || !o.wind.enabled || o.wind.materialType != WindMaterialType::Rigid) continue;
                    glm::vec3 oc = glm::vec3(o.model[3]);
                    glm::vec3 diff = pt - oc;
                    float dist = glm::length(diff);
                    if (dist < 2.2f && dist > 0.05f) {
                        float push = (1.0f - dist / 2.2f) * 0.85f;
                        pt += (diff / dist) * push;
                    }
                }
                pt += up * (std::sin(globalTime * 3.0f + t * 0.6f + iy) * 0.12f * speedNorm);
                ImVec2 sp;
                bool ok = ProjectWorldToViewport(pt, viewProj, vpOrigin, vpSize, sp);
                if (s > 0 && ok && prevOk) {
                    dl->AddLine(prev, sp, streamCol, 1.4f);
                }
                prev = sp; prevOk = ok;
            }
        }
    }

    // 2. Per-Actor Aerodynamic Force Vectors (Red/Gold = Drag Force, Cyan = Lift Force + Newtons Label!)
    int labeledCount = 0;
    for (const auto& o : objects) {
        if (!o.visible || !o.wind.enabled || !o.wind.awakeByCamRay) continue;
        if (o.wind.materialType != WindMaterialType::Rigid && labeledCount >= 6) continue;

        glm::vec3 pos = glm::vec3(o.model[3]);
        float dragN = glm::length(o.wind.lastDragForce);
        float liftN = glm::length(o.wind.lastLiftForce);
        if (dragN < 0.05f && liftN < 0.05f) continue;

        ImVec2 sPos, sDrag, sLift;
        if (!ProjectWorldToViewport(pos, viewProj, vpOrigin, vpSize, sPos)) continue;

        if (dragN >= 0.05f) {
            float len = std::clamp(std::log(1.0f + dragN) * 0.65f, 0.35f, 3.2f);
            glm::vec3 tip = pos + glm::normalize(o.wind.lastDragForce) * len;
            if (ProjectWorldToViewport(tip, viewProj, vpOrigin, vpSize, sDrag)) {
                dl->AddLine(sPos, sDrag, IM_COL32(255, 95, 65, 230), 2.4f);
                dl->AddCircleFilled(sDrag, 3.5f, IM_COL32(255, 165, 65, 240), 8);
            }
        }
        if (liftN >= 0.05f) {
            float len = std::clamp(std::log(1.0f + liftN) * 0.65f, 0.30f, 2.8f);
            glm::vec3 tip = pos + glm::normalize(o.wind.lastLiftForce) * len;
            if (ProjectWorldToViewport(tip, viewProj, vpOrigin, vpSize, sLift)) {
                dl->AddLine(sPos, sLift, IM_COL32(60, 220, 255, 230), 2.2f);
                dl->AddCircleFilled(sLift, 3.2f, IM_COL32(120, 240, 255, 240), 8);
            }
        }

        if (o.wind.materialType == WindMaterialType::Rigid && labeledCount < 10) {
            char lbl[96];
            snprintf(lbl, sizeof(lbl), "Drag %.0fN | Lift %.0fN", dragN, liftN);
            dl->AddText(ImVec2(sPos.x + 8.0f, sPos.y - 16.0f), IM_COL32(255, 224, 130, 240), lbl);
            labeledCount++;
        }
    }

    dl->PopClipRect();
}

// [FIX-15] Draws Green->Orange->Red Surface Pressure Faces + Gravity/Wind/Buoyancy 3D Force Vectors on Selected Actor!
void AutoPositioning::DrawAeroPressureOverlay(
    ImDrawList* dl,
    const GameObject& obj,
    const glm::vec3& windDir,
    float windSpeed,
    float airDensity,
    float gravityZ,
    float waterBuoyancyScale,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize
) {
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;
    const float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    glm::vec3 center = glm::vec3(obj.model[3]);
    glm::vec3 axX(obj.model[0]);
    glm::vec3 axY(obj.model[1]);
    glm::vec3 axZ(obj.model[2]);
    float sx = std::max(0.05f, glm::length(axX));
    float sy = std::max(0.05f, glm::length(axY));
    float sz = std::max(0.05f, glm::length(axZ));
    glm::vec3 uX = axX / sx;
    glm::vec3 uY = axY / sy;
    glm::vec3 uZ = axZ / sz;
    glm::vec3 hx = uX * (sx * 0.52f);
    glm::vec3 hy = uY * (sy * 0.52f);
    glm::vec3 hz = uZ * (sz * 0.52f);

    glm::vec3 wDir = (glm::length(windDir) > 1e-4f) ? glm::normalize(windDir) : glm::vec3(1.0f, 0.0f, 0.0f);
    float qPa = 0.5f * std::max(0.1f, airDensity) * windSpeed * windSpeed;
    constexpr float kPeakRefPa = 850.0f;

    auto pressureColor = [](float t, float alpha) -> ImU32 {
        t = std::clamp(t, 0.0f, 1.0f);
        float r, g, b;
        if (t < 0.5f) {
            float u = t * 2.0f; // Green (#2ECC71) -> Orange (#F39C12)
            r = 0.180f + (0.953f - 0.180f) * u;
            g = 0.800f + (0.612f - 0.800f) * u;
            b = 0.443f + (0.071f - 0.443f) * u;
        } else {
            float u = (t - 0.5f) * 2.0f; // Orange (#F39C12) -> Red (#E74C3C)
            r = 0.953f + (0.906f - 0.953f) * u;
            g = 0.612f + (0.298f - 0.612f) * u;
            b = 0.071f + (0.235f - 0.071f) * u;
        }
        return IM_COL32(static_cast<int>(r * 255.0f), static_cast<int>(g * 255.0f),
                        static_cast<int>(b * 255.0f), static_cast<int>(alpha * 255.0f));
    };

    // 6 Oriented OBB Faces colored by real stagnation pressure P = q * max(0, dot(n, -wDir))
    struct FaceDef { glm::vec3 n; glm::vec3 c0, c1, c2, c3; };
    FaceDef faces[6] = {
        {  uX, center + hx - hy - hz, center + hx + hy - hz, center + hx + hy + hz, center + hx - hy + hz },
        { -uX, center - hx - hy - hz, center - hx - hy + hz, center - hx + hy + hz, center - hx + hy - hz },
        {  uY, center - hx + hy - hz, center - hx + hy + hz, center + hx + hy + hz, center + hx + hy - hz },
        { -uY, center - hx - hy - hz, center + hx - hy - hz, center + hx - hy + hz, center - hx - hy + hz },
        {  uZ, center - hx - hy + hz, center + hx - hy + hz, center + hx + hy + hz, center - hx + hy + hz },
        { -uZ, center - hx - hy - hz, center - hx + hy - hz, center + hx + hy - hz, center + hx - hy - hz }
    };
    for (const auto& f : faces) {
        ImVec2 s0, s1, s2, s3;
        if (!ProjectWorldToViewport(f.c0, viewProj, vpOrigin, vpSize, s0) ||
            !ProjectWorldToViewport(f.c1, viewProj, vpOrigin, vpSize, s1) ||
            !ProjectWorldToViewport(f.c2, viewProj, vpOrigin, vpSize, s2) ||
            !ProjectWorldToViewport(f.c3, viewProj, vpOrigin, vpSize, s3)) continue;
        float impact = std::max(0.0f, glm::dot(f.n, -wDir));
        float shear  = 0.14f * (1.0f - std::abs(glm::dot(f.n, -wDir)));
        float pRatio = std::clamp((qPa * (impact + shear)) / kPeakRefPa, 0.0f, 1.0f);
        dl->AddQuadFilled(s0, s1, s2, s3, pressureColor(pRatio, 0.30f));
        dl->AddQuad(s0, s1, s2, s3, pressureColor(pRatio, 0.88f), 1.6f);
    }

    // 3 Real 3D Force Vectors: Gravity (-Z), Wind Drag (+wDir), Buoyancy/Lift (+Z)
    auto drawVpArrow = [&](const glm::vec3& a, const glm::vec3& b, ImU32 col, const char* label) {
        ImVec2 sa, sb;
        if (!ProjectWorldToViewport(a, viewProj, vpOrigin, vpSize, sa) ||
            !ProjectWorldToViewport(b, viewProj, vpOrigin, vpSize, sb)) return;
        dl->AddLine(sa, sb, col, 2.8f);
        ImVec2 d(sb.x - sa.x, sb.y - sa.y);
        float len = std::sqrt(d.x * d.x + d.y * d.y);
        if (len > 6.0f) {
            ImVec2 u(d.x / len, d.y / len);
            ImVec2 n(-u.y, u.x);
            dl->AddTriangleFilled(sb,
                ImVec2(sb.x - u.x * 9.0f + n.x * 4.5f, sb.y - u.y * 9.0f + n.y * 4.5f),
                ImVec2(sb.x - u.x * 9.0f - n.x * 4.5f, sb.y - u.y * 9.0f - n.y * 4.5f), col);
        }
        if (label && label[0]) {
            dl->AddText(ImVec2(sb.x + 6.0f, sb.y - 7.0f), col, label);
        }
    };

    float mass = std::max(0.05f, obj.physics.mass);
    float fgN  = mass * std::abs(gravityZ) * std::max(0.0f, obj.physics.gravityFactor);
    float area = std::max(0.05f, (obj.wind.surfaceArea > 0.01f && obj.wind.enabled) ? obj.wind.surfaceArea : (sx * sz));
    float cd   = std::max(0.05f, obj.wind.dragCoeff);
    float fdN  = qPa * cd * area;
    float sub  = obj.buoyancy.inWater ? std::max(0.1f, obj.buoyancy.submergedRatio) : 0.0f;
    float fbN  = sub * 1000.0f * std::abs(gravityZ) * (sx * sy * sz) * std::max(0.1f, obj.buoyancy.buoyancyFactor * waterBuoyancyScale)
               + qPa * std::max(0.0f, obj.wind.liftCoeff) * area;

    float baseRadius = std::max(0.6f, std::max(sx, std::max(sy, sz)) * 0.65f);
    char lGrav[48], lDrag[48], lLift[48];
    snprintf(lGrav, sizeof(lGrav), "Fg %.1f N", fgN);
    snprintf(lDrag, sizeof(lDrag), "Fd %.1f N", fdN);
    snprintf(lLift, sizeof(lLift), "Fb %.1f N", fbN);

    drawVpArrow(center, center + glm::vec3(0.0f, 0.0f, -(baseRadius + std::clamp(fgN * 0.025f, 0.35f, 1.8f))),
                IM_COL32(239, 68, 68, 240), lGrav);
    if (fdN > 0.05f) {
        drawVpArrow(center, center + wDir * (baseRadius + std::clamp(fdN * 0.008f, 0.35f, 2.2f)),
                    IM_COL32(243, 156, 18, 245), lDrag);
    }
    if (fbN > 0.05f) {
        drawVpArrow(center, center + glm::vec3(0.0f, 0.0f, baseRadius + std::clamp(fbN * 0.006f, 0.35f, 1.8f)),
                    IM_COL32(56, 189, 248, 240), lLift);
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawSkeletonVisuals(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    int selectedRootIdx,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize,
    int* outClickedRootIdx,
    int* outClickedBoneIdx
) {
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;
    const float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    ImVec2 mousePos = ImGui::GetMousePos();
    bool mouseInVP = (mousePos.x >= vpOrigin.x && mousePos.x <= vpOrigin.x + vpSize.x &&
                      mousePos.y >= vpOrigin.y && mousePos.y <= vpOrigin.y + vpSize.y);
    bool leftClick = mouseInVP && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && !ImGui::IsAnyItemHovered();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    float bestPickDist = 14.0f;
    int bestRoot = -1;
    int bestBone = -1;

    for (int oi = 0; oi < static_cast<int>(objects.size()); ++oi) {
        const auto& obj = objects[oi];
        const bool isSelectedRig = (oi == selectedRootIdx);
        // [FIX-32] Draw all active rigs cleanly when global Skeleton Overlay is ON (skip non-selected AI crowd to stay uncluttered)
        if (!obj.skeleton.enabled || obj.skeleton.bones.empty()) continue;
        if (!isSelectedRig && !obj.skeleton.showSkeletonInVP) continue;

        const auto& bones = obj.skeleton.bones;

        // [FIX-44] Per-bone Physics Tag color helper (Cyan=Hair, Magenta=Cloth/Skirt, Gold=Ribbon, Orange=SoftBody, Green=Collider)
        auto tagGizmoCol = [](BonePhysicsTag tag, ImU32 fallback) -> ImU32 {
            switch (tag) {
                case BonePhysicsTag::Hair:     return IM_COL32(56,  189, 248, 245); // Cyan
                case BonePhysicsTag::Cloth:    return IM_COL32(232, 121, 249, 245); // Magenta
                case BonePhysicsTag::Skirt:    return IM_COL32(236, 72,  153, 245); // Pink-Magenta
                case BonePhysicsTag::Ribbon:   return IM_COL32(250, 204, 21,  245); // Bright Gold
                case BonePhysicsTag::SoftBody: return IM_COL32(251, 146, 60,  245); // Orange
                case BonePhysicsTag::Collider: return IM_COL32(34,  197, 94,  245); // Green
                default:                       return fallback;
            }
        };
        auto tagShortLabel = [](BonePhysicsTag tag) -> const char* {
            switch (tag) {
                case BonePhysicsTag::Hair:     return " [Hair]";
                case BonePhysicsTag::Cloth:    return " [Cloth]";
                case BonePhysicsTag::Skirt:    return " [Skirt]";
                case BonePhysicsTag::Ribbon:   return " [Ribbon]";
                case BonePhysicsTag::SoftBody: return " [SoftBody]";
                case BonePhysicsTag::Collider: return " [Collider]";
                default:                       return "";
            }
        };

        // 1. Draw parent -> child bone links
        for (int bi = 0; bi < static_cast<int>(bones.size()); ++bi) {
            const auto& b = bones[bi];
            if (b.parentBoneIndex < 0 || b.parentBoneIndex >= static_cast<int>(bones.size())) continue;

            ImVec2 pA, pB;
            if (!ProjectWorldToViewport(bones[b.parentBoneIndex].worldPos, viewProj, vpOrigin, vpSize, pA)) continue;
            if (!ProjectWorldToViewport(b.worldPos, viewProj, vpOrigin, vpSize, pB)) continue;

            ImU32 boneCol = isSelectedRig ? IM_COL32(240, 180, 41, 235) : IM_COL32(215, 165, 55, 165);
            if (b.physicsTag != BonePhysicsTag::None) boneCol = tagGizmoCol(b.physicsTag, boneCol);
            else if (b.hasFootContact) boneCol = IM_COL32(34, 197, 94, 240);
            else if (b.hasSpringBone)  boneCol = IM_COL32(56, 189, 248, 240);

            // Tapered octahedral bone feel: thicker shadow + bright core link
            dl->AddLine(pA, pB, IM_COL32(10, 12, 16, 175), isSelectedRig ? 4.4f : 3.0f);
            dl->AddLine(pA, pB, boneCol, isSelectedRig ? 2.4f : 1.7f);
        }

        // 2. Draw clickable joint spheres, FootContact sound ripple rings, Collider rings, and selected bone tag
        for (int bi = 0; bi < static_cast<int>(bones.size()); ++bi) {
            const auto& b = bones[bi];
            ImVec2 sp;
            if (!ProjectWorldToViewport(b.worldPos, viewProj, vpOrigin, vpSize, sp)) continue;

            bool isSelectedBone = (isSelectedRig && obj.skeleton.selectedBoneIdx == bi);
            float rad = isSelectedBone ? 6.0f : (b.hasFootContact || b.hasSpringBone || b.physicsTag != BonePhysicsTag::None ? 4.6f : 3.5f);

            ImU32 fillCol = IM_COL32(245, 200, 80, 230);
            if (b.physicsTag != BonePhysicsTag::None) fillCol = tagGizmoCol(b.physicsTag, fillCol);
            else if (b.hasFootContact) fillCol = IM_COL32(52, 211, 153, 245);
            else if (b.hasSpringBone)  fillCol = IM_COL32(56, 189, 248, 245);
            if (isSelectedBone) fillCol = IM_COL32(255, 255, 255, 255);

            if (b.physicsTag == BonePhysicsTag::Collider) {
                dl->AddCircle(sp, 10.5f, IM_COL32(34, 197, 94, 145), 18, 1.3f);
            }
            dl->AddCircleFilled(sp, rad + 1.4f, IM_COL32(12, 14, 18, 200), 12);
            dl->AddCircleFilled(sp, rad, fillCol, 12);

            // Footstep contact sound ripple pulse!
            if (b.hasFootContact && b.contactFlash > 0.01f) {
                float rPulse = 8.0f + (1.0f - b.contactFlash) * 26.0f;
                int alpha = static_cast<int>(b.contactFlash * 230.0f);
                dl->AddCircle(sp, rPulse, IM_COL32(52, 240, 180, alpha), 20, 2.2f);
                dl->AddCircle(sp, rPulse * 0.55f, IM_COL32(255, 220, 90, alpha), 16, 1.5f);
            }

            // Pick test for direct click in Viewport
            float dx = mousePos.x - sp.x;
            float dy = mousePos.y - sp.y;
            float dist = std::sqrt(dx * dx + dy * dy);
            if (dist < bestPickDist) {
                bestPickDist = dist;
                bestRoot = oi;
                bestBone = bi;
            }

            if (isSelectedBone || (mouseInVP && dist < 11.0f)) {
                char tag[112];
                snprintf(tag, sizeof(tag), "%s%s%s",
                         b.name.c_str(),
                         b.hasFootContact ? " [FootSFX]" : "",
                         (b.physicsTag != BonePhysicsTag::None) ? tagShortLabel(b.physicsTag)
                                                                : (b.hasSpringBone ? " [SpringWind]" : ""));
                ImVec2 ts = ImGui::CalcTextSize(tag);
                ImVec2 p0(sp.x + 8.0f, sp.y - 10.0f);
                dl->AddRectFilled(ImVec2(p0.x - 4.0f, p0.y - 2.0f), ImVec2(p0.x + ts.x + 5.0f, p0.y + ts.y + 2.0f), IM_COL32(16, 18, 24, 220), 4.0f);
                dl->AddText(p0, IM_COL32(250, 232, 165, 255), tag);
            }
        }
    }

    if (leftClick && bestRoot >= 0 && bestBone >= 0) {
        if (outClickedRootIdx) *outClickedRootIdx = bestRoot;
        if (outClickedBoneIdx) *outClickedBoneIdx = bestBone;
    }

    dl->PopClipRect();
}

void AutoPositioning::DrawAIVisuals(
    ImDrawList* dl,
    const std::vector<GameObject>& objects,
    const Cogent::AI::NavGrid* navGrid,
    bool showNavGrid,
    int selectedIdx,
    Camera& camera,
    const ImVec2& vpOrigin,
    const ImVec2& vpSize
) {
    if (!dl || vpSize.x < 10.0f || vpSize.y < 10.0f) return;
    const float aspect = vpSize.x / vpSize.y;
    glm::mat4 viewProj = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();

    dl->PushClipRect(vpOrigin, ImVec2(vpOrigin.x + vpSize.x, vpOrigin.y + vpSize.y), true);

    // 1. Optional Baked NavGrid Cell Overlay (Emerald = Walkable, Crimson = Blocked Wall, Cyan = Water Cost)
    // [FIX-14] Draws REAL baked cell quads directly on the 3D Viewport floor; draws NOTHING when unbaked!
    if (showNavGrid && navGrid && navGrid->isValid()) {
        const int w = navGrid->getWidth();
        const int h = navGrid->getHeight();
        const float cs = navGrid->getCellSize();
        const glm::vec2 orig = navGrid->getOriginXY();
        const auto& cells = navGrid->getCells();
        // Stride by 2 if very dense so Viewport stays crisp & fast!
        const int step = (w * h > 2500) ? 2 : 1;
        const float qSz = cs * static_cast<float>(step) * 0.92f;
        for (int y = 1; y < h - 1; y += step) {
            for (int x = 1; x < w - 1; x += step) {
                const auto& c = cells[static_cast<size_t>(y) * w + x];
                if (!c.hasSupport) continue; // [FIX-30] Skip outer void (only draw cells backed by solid ground/obstacles!)
                float x0 = orig.x + static_cast<float>(x) * cs;
                float y0 = orig.y + static_cast<float>(y) * cs;
                float z0 = c.heightZ + (c.walkable ? 0.05f : 0.09f);
                ImVec2 s0, s1, s2, s3;
                if (!ProjectWorldToViewport({ x0, y0, z0 }, viewProj, vpOrigin, vpSize, s0) ||
                    !ProjectWorldToViewport({ x0 + qSz, y0, z0 }, viewProj, vpOrigin, vpSize, s1) ||
                    !ProjectWorldToViewport({ x0 + qSz, y0 + qSz, z0 }, viewProj, vpOrigin, vpSize, s2) ||
                    !ProjectWorldToViewport({ x0, y0 + qSz, z0 }, viewProj, vpOrigin, vpSize, s3)) {
                    continue;
                }
                ImU32 fillCol = IM_COL32(34, 197, 94, 52);
                ImU32 edgeCol = IM_COL32(34, 197, 94, 90);
                if (!c.walkable) {
                    fillCol = IM_COL32(239, 68, 68, 112);
                    edgeCol = IM_COL32(248, 113, 113, 185);
                } else if (!navGrid->isSectorEnabled(c.sectorId)) {
                    // [FIX-31] Disabled sector cell shaded slate-gray with crimson edge
                    fillCol = IM_COL32(71, 85, 105, 92);
                    edgeCol = IM_COL32(239, 68, 68, 150);
                } else {
                    auto area = static_cast<NavAreaType>(c.areaId);
                    if (c.isWater || area == NavAreaType::Water) {
                        fillCol = IM_COL32(56, 189, 248, 88);
                        edgeCol = IM_COL32(56, 189, 248, 145);
                    } else if (area == NavAreaType::Road) {
                        fillCol = IM_COL32(250, 204, 21, 78);
                        edgeCol = IM_COL32(250, 204, 21, 145);
                    } else if (area == NavAreaType::Jump) {
                        fillCol = IM_COL32(251, 146, 60, 88);
                        edgeCol = IM_COL32(251, 146, 60, 165);
                    } else if (area == NavAreaType::Hazard) {
                        fillCol = IM_COL32(168, 85, 247, 110);
                        edgeCol = IM_COL32(250, 204, 21, 195);
                    } else if (area == NavAreaType::CustomA) {
                        fillCol = IM_COL32(45, 212, 191, 80);
                        edgeCol = IM_COL32(45, 212, 191, 145);
                    } else if (area == NavAreaType::CustomB) {
                        fillCol = IM_COL32(244, 114, 182, 85);
                        edgeCol = IM_COL32(244, 114, 182, 155);
                    }
                }
                dl->AddQuadFilled(s0, s1, s2, s3, fillCol);
                dl->AddQuad(s0, s1, s2, s3, edgeCol, 1.0f);
            }
        }

        // [FIX-31] Draw 3D Auto-Grid Sector Boundaries, Labels, and Red Cross-Hatch over Disabled Sectors!
        for (const auto& sec : navGrid->getSectors()) {
            if (sec.supportCells == 0) continue;
            const bool en = navGrid->isSectorEnabled(sec.id);
            const float z = 0.12f;
            ImVec2 p0, p1, p2, p3, pc;
            if (ProjectWorldToViewport({ sec.worldMin.x, sec.worldMin.y, z }, viewProj, vpOrigin, vpSize, p0) &&
                ProjectWorldToViewport({ sec.worldMax.x, sec.worldMin.y, z }, viewProj, vpOrigin, vpSize, p1) &&
                ProjectWorldToViewport({ sec.worldMax.x, sec.worldMax.y, z }, viewProj, vpOrigin, vpSize, p2) &&
                ProjectWorldToViewport({ sec.worldMin.x, sec.worldMax.y, z }, viewProj, vpOrigin, vpSize, p3)) {
                ImU32 bCol = en ? IM_COL32(74, 222, 128, 175) : IM_COL32(239, 68, 68, 235);
                dl->AddQuad(p0, p1, p2, p3, bCol, en ? 1.5f : 2.4f);
                if (!en) {
                    dl->AddLine(p0, p2, IM_COL32(239, 68, 68, 215), 2.2f);
                    dl->AddLine(p1, p3, IM_COL32(239, 68, 68, 215), 2.2f);
                }
            }
            glm::vec2 mid = 0.5f * (sec.worldMin + sec.worldMax);
            if (ProjectWorldToViewport({ mid.x, mid.y, z + 0.12f }, viewProj, vpOrigin, vpSize, pc)) {
                std::string lbl = en ? sec.name : (sec.name + " [OFF]");
                ImVec2 ts = ImGui::CalcTextSize(lbl.c_str());
                dl->AddRectFilled(ImVec2(pc.x - ts.x * 0.5f - 4.0f, pc.y - ts.y * 0.5f - 2.0f),
                                  ImVec2(pc.x + ts.x * 0.5f + 4.0f, pc.y + ts.y * 0.5f + 2.0f),
                                  IM_COL32(11, 14, 20, 195), 3.0f);
                dl->AddText(ImVec2(pc.x - ts.x * 0.5f, pc.y - ts.y * 0.5f),
                            en ? IM_COL32(134, 239, 172, 240) : IM_COL32(252, 165, 165, 255), lbl.c_str());
            }
        }
    }

    // 2. Per-Agent Smoothed A* Path Polylines, Vision FOV Cones & Live State Pills
    int drawnCones = 0;
    int drawnPaths = 0;
    for (int oi = 0; oi < static_cast<int>(objects.size()); ++oi) {
        const auto& obj = objects[oi];
        if (!obj.visible || !obj.aiAgent.enabled || !obj.aiAgent.showDebugPath) continue;
        const auto& ai = obj.aiAgent;
        const bool isSel = (oi == selectedIdx);
        glm::vec3 pos = glm::vec3(obj.model[3]);
        glm::vec3 pathStart = pos + glm::vec3(0.0f, 0.0f, 0.25f);

        // Draw A* smoothed path (up to 30 agents or always for selected agent!)
        if ((isSel || drawnPaths < 30) && !ai.currentPath.empty()) {
            ImU32 pathCol = (ai.activeState == AIStateRuntime::Chasing)
                ? IM_COL32(255, 92, 92, isSel ? 240 : 165)
                : (ai.activeState == AIStateRuntime::Fleeing)
                    ? IM_COL32(250, 204, 21, isSel ? 240 : 165)
                    : IM_COL32(56, 210, 255, isSel ? 235 : 140);

            ImVec2 prevSp;
            bool prevOk = ProjectWorldToViewport(pathStart, viewProj, vpOrigin, vpSize, prevSp);
            int startWp = std::clamp(ai.currentWaypoint, 0, static_cast<int>(ai.currentPath.size()));
            for (int wi = startWp; wi < static_cast<int>(ai.currentPath.size()); ++wi) {
                glm::vec3 wp = ai.currentPath[wi] + glm::vec3(0.0f, 0.0f, 0.22f);
                ImVec2 sp;
                bool ok = ProjectWorldToViewport(wp, viewProj, vpOrigin, vpSize, sp);
                if (ok && prevOk) {
                    dl->AddLine(prevSp, sp, pathCol, isSel ? 2.6f : 1.5f);
                }
                if (ok) {
                    dl->AddCircleFilled(sp, isSel ? 3.8f : 2.4f, pathCol, 8);
                }
                prevSp = sp;
                prevOk = ok;
            }
            drawnPaths++;
        }

        // Draw Vision FOV Cone (selected agent or first 12 agents + any agent currently seeing target!)
        if (isSel || ai.seesTarget || drawnCones < 12) {
            glm::vec3 fwd = glm::vec3(obj.model[1]);
            fwd.z = 0.0f;
            float fl = glm::length(fwd);
            fwd = (fl > 1e-4f) ? (fwd / fl) : glm::vec3(0.0f, 1.0f, 0.0f);
            float baseYaw = std::atan2(fwd.y, fwd.x);
            float halfRad = glm::radians(ai.visionFovDeg * 0.5f);
            float coneLen = std::min(ai.visionRange, isSel ? ai.visionRange : 7.5f);

            ImU32 coneCol = ai.seesTarget
                ? IM_COL32(248, 70, 70, 215)
                : (ai.hearsTarget ? IM_COL32(250, 190, 45, 185) : IM_COL32(52, 211, 153, 125));

            glm::vec3 eye = pos + glm::vec3(0.0f, 0.0f, 0.45f);
            ImVec2 sEye;
            if (ProjectWorldToViewport(eye, viewProj, vpOrigin, vpSize, sEye)) {
                constexpr int kArcSteps = 8;
                ImVec2 prevArc;
                bool prevArcOk = false;
                for (int s = 0; s <= kArcSteps; ++s) {
                    float frac = static_cast<float>(s) / static_cast<float>(kArcSteps);
                    float ang = baseYaw - halfRad + frac * (2.0f * halfRad);
                    glm::vec3 tip = eye + glm::vec3(std::cos(ang) * coneLen, std::sin(ang) * coneLen, 0.0f);
                    ImVec2 sTip;
                    bool ok = ProjectWorldToViewport(tip, viewProj, vpOrigin, vpSize, sTip);
                    if (s == 0 || s == kArcSteps) {
                        if (ok) dl->AddLine(sEye, sTip, coneCol, isSel ? 2.0f : 1.2f);
                    }
                    if (s > 0 && ok && prevArcOk) {
                        dl->AddLine(prevArc, sTip, coneCol, isSel ? 2.0f : 1.2f);
                    }
                    prevArc = sTip;
                    prevArcOk = ok;
                }

                if (isSel || ai.seesTarget) {
                    const char* stLbl = (ai.activeState == AIStateRuntime::Chasing) ? "CHASE!"
                                      : (ai.activeState == AIStateRuntime::Fleeing) ? "FLEE"
                                      : (ai.activeState == AIStateRuntime::Patrolling) ? "PATROL" : "IDLE";
                    dl->AddText(ImVec2(sEye.x + 6.0f, sEye.y - 16.0f), coneCol, stLbl);
                }
            }
            drawnCones++;
        }
    }

    dl->PopClipRect();
}

bool AutoPositioning::AlignSelected(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, AlignMode mode) {
    std::vector<int> valid;
    for (int idx : selectedIndices) {
        if (idx >= 0 && idx < static_cast<int>(objects.size())) valid.push_back(idx);
    }
    if (valid.size() < 2) return false;

    int axis = 0;
    int kind = 0; // 0=min, 1=center, 2=max
    switch (mode) {
        case AlignMode::MIN_X:    axis = 0; kind = 0; break;
        case AlignMode::CENTER_X: axis = 0; kind = 1; break;
        case AlignMode::MAX_X:    axis = 0; kind = 2; break;
        case AlignMode::MIN_Y:    axis = 1; kind = 0; break;
        case AlignMode::CENTER_Y: axis = 1; kind = 1; break;
        case AlignMode::MAX_Y:    axis = 1; kind = 2; break;
        case AlignMode::MIN_Z:    axis = 2; kind = 0; break;
        case AlignMode::CENTER_Z: axis = 2; kind = 1; break;
        case AlignMode::MAX_Z:    axis = 2; kind = 2; break;
    }

    float minV = std::numeric_limits<float>::max();
    float maxV = std::numeric_limits<float>::lowest();
    for (int idx : valid) {
        minV = (std::min)(minV, objects[idx].aabbMin[axis]);
        maxV = (std::max)(maxV, objects[idx].aabbMax[axis]);
    }
    float target = (kind == 0) ? minV : ((kind == 2) ? maxV : (minV + maxV) * 0.5f);

    for (int idx : valid) {
        auto& o = objects[idx];
        float cur = (kind == 0) ? o.aabbMin[axis] : ((kind == 2) ? o.aabbMax[axis] : (o.aabbMin[axis] + o.aabbMax[axis]) * 0.5f);
        glm::vec3 d(0.0f);
        d[axis] = target - cur;
        TranslateActor(o, d);
    }
    return true;
}

bool AutoPositioning::DistributeSelected(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, int axis) {
    axis = std::clamp(axis, 0, 2);
    std::vector<int> valid;
    for (int idx : selectedIndices) {
        if (idx >= 0 && idx < static_cast<int>(objects.size())) valid.push_back(idx);
    }
    if (valid.size() < 3) return false;

    std::sort(valid.begin(), valid.end(), [&](int a, int b) {
        float ca = (objects[a].aabbMin[axis] + objects[a].aabbMax[axis]) * 0.5f;
        float cb = (objects[b].aabbMin[axis] + objects[b].aabbMax[axis]) * 0.5f;
        return ca < cb;
    });

    float firstMin = objects[valid.front()].aabbMin[axis];
    float lastMax  = objects[valid.back()].aabbMax[axis];
    float totalExtent = 0.0f;
    for (int idx : valid) {
        totalExtent += (objects[idx].aabbMax[axis] - objects[idx].aabbMin[axis]);
    }
    float totalSpan = lastMax - firstMin;
    float gap = (totalSpan - totalExtent) / static_cast<float>(valid.size() - 1);

    float cursor = objects[valid.front()].aabbMax[axis] + gap;
    for (size_t i = 1; i + 1 < valid.size(); ++i) {
        auto& o = objects[valid[i]];
        float sz = o.aabbMax[axis] - o.aabbMin[axis];
        glm::vec3 d(0.0f);
        d[axis] = cursor - o.aabbMin[axis];
        TranslateActor(o, d);
        cursor += sz + gap;
    }
    return true;
}

bool AutoPositioning::DropToSurface(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects) {
    bool movedAny = false;
    for (int idx : selectedIndices) {
        if (idx < 0 || idx >= static_cast<int>(objects.size())) continue;
        auto& o = objects[idx];
        glm::vec3 c = (o.aabbMin + o.aabbMax) * 0.5f;

        float bestSurfaceZ = 0.0f; // Default floor Z=0
        bool foundSurface = false;
        for (int j = 0; j < static_cast<int>(objects.size()); ++j) {
            if (j == idx || IsIndexSelected(j, selectedIndices)) continue;
            const auto& other = objects[j];
            if (!other.visible) continue;
            if (c.x >= other.aabbMin.x && c.x <= other.aabbMax.x &&
                c.y >= other.aabbMin.y && c.y <= other.aabbMax.y &&
                other.aabbMax.z <= o.aabbMin.z + 0.05f) {
                if (!foundSurface || other.aabbMax.z > bestSurfaceZ) {
                    bestSurfaceZ = other.aabbMax.z;
                    foundSurface = true;
                }
            }
        }
        float dz = bestSurfaceZ - o.aabbMin.z;
        if (std::abs(dz) > 1e-4f) {
            TranslateActor(o, glm::vec3(0.0f, 0.0f, dz));
            movedAny = true;
        }
    }
    return movedAny;
}

bool AutoPositioning::AutoGridArrange(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, float margin) {
    std::vector<int> valid;
    for (int idx : selectedIndices) {
        if (idx >= 0 && idx < static_cast<int>(objects.size())) valid.push_back(idx);
    }
    if (valid.size() < 2) return false;

    int cols = (std::max)(1, static_cast<int>(std::ceil(std::sqrt(static_cast<double>(valid.size())))));
    float maxCellX = 0.5f, maxCellY = 0.5f;
    glm::vec3 groupCenter(0.0f);
    float minFloorZ = std::numeric_limits<float>::max();

    for (int idx : valid) {
        const auto& o = objects[idx];
        glm::vec3 sz = o.aabbMax - o.aabbMin;
        maxCellX = (std::max)(maxCellX, sz.x);
        maxCellY = (std::max)(maxCellY, sz.y);
        groupCenter += (o.aabbMin + o.aabbMax) * 0.5f;
        minFloorZ = (std::min)(minFloorZ, o.aabbMin.z);
    }
    groupCenter /= static_cast<float>(valid.size());

    float stepX = maxCellX + margin;
    float stepY = maxCellY + margin;
    int rows = (static_cast<int>(valid.size()) + cols - 1) / cols;
    float startX = groupCenter.x - (cols - 1) * stepX * 0.5f;
    float startY = groupCenter.y - (rows - 1) * stepY * 0.5f;

    for (size_t i = 0; i < valid.size(); ++i) {
        int col = static_cast<int>(i) % cols;
        int row = static_cast<int>(i) / cols;
        auto& o = objects[valid[i]];
        glm::vec3 curC = (o.aabbMin + o.aabbMax) * 0.5f;
        glm::vec3 d(
            (startX + col * stepX) - curC.x,
            (startY + row * stepY) - curC.y,
            minFloorZ - o.aabbMin.z
        );
        TranslateActor(o, d);
    }
    return true;
}

bool AutoPositioning::CenterOnOrigin(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects) {
    std::vector<int> valid;
    for (int idx : selectedIndices) {
        if (idx >= 0 && idx < static_cast<int>(objects.size())) valid.push_back(idx);
    }
    if (valid.empty()) return false;

    glm::vec3 avg(0.0f);
    for (int idx : valid) avg += (objects[idx].aabbMin + objects[idx].aabbMax) * 0.5f;
    avg /= static_cast<float>(valid.size());

    for (int idx : valid) {
        TranslateActor(objects[idx], glm::vec3(-avg.x, -avg.y, 0.0f));
    }
    return true;
}

} // namespace Cogent::Editor::Tools
