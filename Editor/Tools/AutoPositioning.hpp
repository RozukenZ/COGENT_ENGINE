#pragma once

#include <vector>
#include <string>
#include <glm/glm.hpp>
#include "../../Core/Types.hpp"
#include "../../Core/Camera.hpp"
#include "../../Network/CollabProtocol.hpp"
#include "../../AI/Navigation/NavGrid.hpp"
#include "../../Vendor/imgui/imgui.h"

namespace Cogent::Editor::Tools {

enum class AlignMode {
    MIN_X, CENTER_X, MAX_X,
    MIN_Y, CENTER_Y, MAX_Y,
    MIN_Z, CENTER_Z, MAX_Z
};

struct SmartGuideLine {
    glm::vec3   startWorld{0.0f};
    glm::vec3   endWorld{0.0f};
    int         axis = 0;         // 0=X, 1=Y, 2=Z
    bool        isFlush = false;  // true = surface touch/stacking (Cyan), false = center/edge align (Gold)
    std::string badge;            // e.g. "Center X", "Align Z", "Flush +Z"
};

struct DistanceRuler {
    glm::vec3   startWorld{0.0f};
    glm::vec3   endWorld{0.0f};
    float       distanceMeters = 0.0f;
    int         axis = 0;
    bool        isEqualGap = false; // [FIX-07] True when magnetically locked to matching neighbor spacing!
};

struct SnapResult {
    bool                       snappedAny      = false;
    bool                       snappedEqualGap = false; // [FIX-07] True when snapped to equal spacing (e.g. 1.00 m match)
    int                        snappedActorIdx = -1;    // [FIX-07] Index of actor that just locked for AABB highlight
    std::string                lockSummary;             // [FIX-07] e.g. "EQUAL GAP = 1.00 m (X)"
    glm::vec3                  appliedDelta{0.0f};
    std::vector<SmartGuideLine> guides;
    std::vector<DistanceRuler>  rulers;
};

class AutoPositioning {
public:
    // Evaluates Canva-style magnetic guides while dragging activeIndex and mutates modelMatrix[3] when snapped.
    static SnapResult EvaluateMagneticSnap(
        int activeIndex,
        const std::vector<int>& selectedIndices,
        std::vector<GameObject>& objects,
        glm::mat4& activeModelMatrix,
        float snapThreshold,
        bool bypassSnap
    );

    // Projects a 3D world point to 2D ImGui screen coordinates inside the 3D Viewport.
    static bool ProjectWorldToViewport(
        const glm::vec3& worldPos,
        const glm::mat4& viewProj,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize,
        ImVec2& outScreenPos
    );

    // Draws dashed magnetic guide lines, distance ruler pills, and selected actor AABB wireframes.
    static void DrawViewportOverlays(
        ImDrawList* dl,
        const SnapResult& snap,
        const std::vector<int>& selectedIndices,
        const std::vector<GameObject>& objects,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [PHASE 4] Draws color-coded Jolt Physics collider bounds wireframes (Green=Static, Cyan=Dynamic, Violet=Kinematic, Orange=Sensor)
    static void DrawPhysicsDebugBounds(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [PHASE 8] Draws 3D Spatial Audio minDistance (Gold) & maxDistance (Cyan) range rings for selected AudioSource actor
    static void DrawAudioSourceGizmo(
        ImDrawList* dl,
        const GameObject& obj,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [PHASE 10] Draws remote collaborators' 3D Camera Frustums, Name/Ping pills & Actor Soft-Lock badges
    static void DrawCollaboratorPresence(
        ImDrawList* dl,
        const std::vector<Cogent::Network::PeerPresence>& peers,
        const std::vector<Cogent::Network::ActorLockInfo>& locks,
        const std::vector<GameObject>& objects,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [PHASE B - v0.4.2] Draws 3D Viewport Light Gizmos (Directional sun rays, Spot cones, Area rectangles, Point radius)
    static void DrawLightGizmos(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        int selectedIndex,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [FIX-101] Always renders 3D Camera Icon, Perspective Frustum Wireframe & Forward Sightline Raycast for ALL Virtual Cameras
    static void DrawVirtualCameraGizmos(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        int selectedIndex,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize,
        int* outClickedCamIdx = nullptr
    );

    // [PHASE F - v0.7.0] Draws 3D Wind Tunnel Streamlines (color-coded by velocity & deflecting around objects) + Drag/Lift Force Vectors!
    static void DrawWindVisuals(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        const glm::vec3& windDir,
        float windSpeed,
        float globalTime,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // [FIX-15] Draws Green->Orange->Red Surface Pressure Faces + Gravity/Wind/Buoyancy 3D Force Vectors on Selected Actor!
    static void DrawAeroPressureOverlay(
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
    );

    // [PHASE H - v0.8.0] Draws live 3D Unity/Unreal Skeleton bones & clickable joints (Gold=Core, Emerald=FootContact+Ripple, Cyan=SpringBone Wind)
    static void DrawSkeletonVisuals(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        int selectedRootIdx,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize,
        int* outClickedRootIdx = nullptr,
        int* outClickedBoneIdx = nullptr
    );

    // [PHASE I - v0.9.0] Draws baked NavGrid walkable/blocked cells, A* smoothed paths & Vision FOV Cones (Emerald/Crimson)!
    static void DrawAIVisuals(
        ImDrawList* dl,
        const std::vector<GameObject>& objects,
        const Cogent::AI::NavGrid* navGrid,
        bool showNavGrid,
        int selectedIdx,
        Camera& camera,
        const ImVec2& vpOrigin,
        const ImVec2& vpSize
    );

    // One-click Canva-style alignment across selected actors (returns true if any moved)
    static bool AlignSelected(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, AlignMode mode);

    // Evenly distributes edge-to-edge gaps across >= 3 selected actors along axis (0=X, 1=Y, 2=Z)
    static bool DistributeSelected(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, int axis);

    // Drops selected actors cleanly onto the highest surface below them (or Z=0 floor)
    static bool DropToSurface(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects);

    // Arranges selected actors into a clean Canva "Tidy Up" XY grid with uniform spacing
    static bool AutoGridArrange(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects, float margin = 0.5f);

    // Centers selected actor(s) onto world XY origin (preserving floor height)
    static bool CenterOnOrigin(const std::vector<int>& selectedIndices, std::vector<GameObject>& objects);

private:
    static bool IsIndexSelected(int idx, const std::vector<int>& selectedIndices);
    static void TranslateActor(GameObject& obj, const glm::vec3& delta);
    static void DrawDashedLine(ImDrawList* dl, const ImVec2& a, const ImVec2& b, ImU32 col, float thickness = 1.5f, float dashLen = 6.0f, float gapLen = 4.0f);
};

} // namespace Cogent::Editor::Tools
