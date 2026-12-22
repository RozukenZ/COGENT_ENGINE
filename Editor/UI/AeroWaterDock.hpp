#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <functional>
#include <string>
#include <vector>
#include "../../Core/Types.hpp"
#include "../../Animation/AnimationClip.hpp"
#include "../../Physics/WaterSystem.hpp"
#include "../../Physics/WindSystem.hpp"
#include "../../Renderer/ModelPreviewPass.hpp"
#include "../../Resources/Model.hpp"

namespace Cogent::Editor::UI {

struct AeroWaterDockActions {
    bool launchWindTunnelScene = false;
    bool launchWaterLabScene   = false;
    bool spawnWaterPool        = false;
    bool applyAndTestInScene   = false; // [FIX-15] Enables RigidBody+Wind/Buoyancy on selected object & starts Play Mode!
};

// ============================================================================
// Dock #10 — Aerodynamics & Water/Fluid Interaction Lab (Mode: World — Ref #10)
// [FIX-15 / FIX-105] Real 3D Vulkan Character Viewport (ModelPreviewPass),
// Live Animation + 120 Hz Bone Physics, 360-deg Orbit & Wind/Water Direction Controls!
// ============================================================================
class AeroWaterDock {
public:
    AeroWaterDockActions RenderImGui(
        bool* pOpen,
        float deltaTime,
        Cogent::Physics::WindSystem& windSystem,
        Cogent::Physics::WaterSystem& waterSystem,
        std::vector<GameObject>& gameObjects,
        int selectedIndex,
        const std::vector<Model>* sceneMeshes,
        bool& showAeroPressureOverlay,
        float gravityZ,
        const std::function<void(const std::string&, const std::string&, int)>& onToast = nullptr,
        bool embedded = false, // [FIX-43] true = rendered as child inside Character & Animation Studio (Tab 4)
        VkDescriptorSet modelPreviewTexture = VK_NULL_HANDLE, // [FIX-105] Real 3D Vulkan model preview target
        Cogent::Animation::AnimationController* animController = nullptr // [FIX-105] Live animation playback in Lab
    );

    // [FIX-105] Builds isolated 3D Vulkan ModelPreviewRequest for real character rendering in Physics Lab!
    Cogent::Renderer::ModelPreviewRequest BuildPreviewRequest(
        const std::vector<GameObject>& gameObjects,
        int selectedIndex,
        const std::vector<Model>& sceneMeshes
    ) const;

    bool IsVisibleLastFrame() const { return m_visibleLastFrame; }
    void ForceVisibleForTest(bool v) { m_visibleLastFrame = v; }
    void EndFrameVisibilitySync() {
        m_visibleLastFrame = m_visibleThisFrame;
        m_visibleThisFrame = false;
    }

    // [FIX-105] Programmatic controls (also verified in automated tests!)
    void SetOrbitAngles(float yawDeg, float pitchDeg, float distance) {
        m_camYawDeg   = yawDeg;
        m_camPitchDeg = pitchDeg;
        m_camDistance = distance;
    }
    void SetModelTurntableYaw(float yawDeg) { m_modelTurntableYawDeg = yawDeg; }
    float GetEffectiveCameraYawDeg() const { return m_camYawDeg + m_modelTurntableYawDeg; }
    void SetShadeMode(int mode) { m_shadeMode = mode; }
    int  GetShadeMode() const { return m_shadeMode; }
    bool IsAnimPlaying() const { return m_animPlaying; }

private:
    struct ProjectedPressureTri {
        float ax, ay, bx, by, cx, cy;
        float depth;
        float pressureRatio; // 0 = Green (low), 0.5 = Orange (med), 1.0 = Red (high stagnation)
    };

    bool  m_visibleThisFrame = false;
    bool  m_visibleLastFrame = false;

    int   m_activeTab        = 0;     // 0 = Aero & Wind, 1 = Water & Buoyancy
    int   m_presetIdx        = 0;     // 0=Calm Sea, 1=Storm Surge, 2=High-G Flight, 3=Hydrofoil
    bool  m_simRunning       = true;
    float m_simTime          = 0.0f;

    // [FIX-105] Real 3D Vulkan Viewport Camera + 360-deg Model Turntable + Shade/Overlay Controls
    float     m_camYawDeg            = -28.0f;
    float     m_camPitchDeg          = 14.0f;
    float     m_camDistance          = 3.1f;
    glm::vec3 m_camTarget            = glm::vec3(0.0f, 0.0f, 0.90f);
    float     m_modelTurntableYawDeg = 0.0f;   // Allows rotating model 360 deg relative to wind/water!
    bool      m_autoSpinModel        = false;
    int       m_shadeMode            = 2;      // 0=Clay, 1=Lit, 2=Tex (real textured model default!)
    bool      m_showGrid             = true;
    bool      m_showHeatmapOverlay   = false;  // Optional translucent pressure heatmap overlay
    int       m_lastActorId          = -1;

    // [FIX-105] Live Animation & 120 Hz Hair/Cloth Bone Physics inside Physics Lab
    int       m_selectedClipIdx      = -1;
    bool      m_animPlaying          = false;
    float     m_animTime             = 0.0f;
    bool      m_liveBonePhysics      = true;
    float     m_lastBoneDeflectDeg   = 0.0f;
    float     m_lastChestDispMm      = 0.0f;   // [FIX-114] Live Chest soft-tissue displacement (mm)
    float     m_lastThighDispMm      = 0.0f;   // [FIX-114] Live Thigh soft-tissue displacement (mm)
    GameObject m_isolatedPhysicsActor{};       // Persistent copy so 120 Hz XPBD hair/cloth velocity carries across frames!
    int       m_isolatedActorId      = -1;
    std::vector<glm::mat4> m_previewSkinMatrices;
    bool      m_hasPreviewPose       = false;

    // Combined Aero + Hydro Simulation Parameters
    float m_airDensity       = 1.225f;
    float m_waterDrag        = 0.42f;
    float m_sparkHistory[36] = {};
    float m_lastSparkTime    = -1.0f;

    // Reusable per-frame triangle sort buffer (0 heap allocations in steady state!)
    std::vector<ProjectedPressureTri> m_triBuffer;
};

} // namespace Cogent::Editor::UI
