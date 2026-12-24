#pragma once

#include <string>
#include <vector>
#include <array>
#include <cstdint>
#include <fstream>
#include <sstream>
#include <thread>
#include <algorithm>
#include <cctype>
#include "../Renderer/ShaderStyleConfig.hpp"

namespace Cogent::Core {

struct PluginEntry {
    std::string id;
    std::string name;
    std::string version;
    std::string category;
    std::string description;
    bool enabled = true;
    bool builtIn = true;
};

struct ProjectEntry {
    std::string name;
    std::string path;
    std::string subtitle;
    std::string lastModified;
    bool is2D = false;
    bool pinned = false;
    int themeVariant = 0; // 0..5 thumbnail style
    int templateId = 0;
};

struct EngineSettings {
    // 1. GRAPHICS
    int   rendererApi     = 0;     // 0 = Vulkan, 1 = DirectX 12 (Experimental)
    int   gpuSelection    = 0;     // 0 = Auto (Best Discrete GPU)
    int   displayMode     = 0;     // 0 = Windowed, 1 = Borderless Fullscreen, 2 = Exclusive Fullscreen
    bool  fullscreen      = false; // Synced with displayMode != 0
    bool  vsync           = true;  // LIVE: switches FIFO vs MAILBOX/IMMEDIATE + recreates swapchain
    int   maxFps          = 0;     // LIVE: 0=Unlimited, 60, 120, 144, 240
    int   shadowQuality   = 2;     // 0=Low, 1=Medium, 2=High (2048 CSM), 3=Ultra
    bool  enableShadows   = true;  // LIVE: toggles CSM shadow pass execution
    bool  enableSSAO      = true;  // LIVE: toggles SSAO
    bool  enableSSS       = true;  // LIVE: toggles Screen Space Shadows
    bool  enableTAA       = true;  // LIVE: toggles TAA + Halton jitter
    bool  enableBloom     = true;  // LIVE: toggles Bloom pass
    // [OLD CODE] bool  rayTracing      = false;
    bool  rayTracing      = true;  // [PHASE C v0.5.0] Universal Low-Spec RT Reflections (opt-in per ReflectionComponent, 0 cost on non-reflective!)
    int   rtQuality       = 1;     // 0=Ultra-Low/iGPU (1/4x Checker), 1=Balanced (1/2x Checker), 2=High (1/2x Full), 3=Ultra (Full-Res)
    int   rtBackendMode   = 0;     // 0=Auto Universal (SSR->Compute LBVH), 1=Pure Software LBVH, 2=SSR-Only
    bool  rtDenoiser      = true;  // Temporal + Bilateral Spatial Denoiser
    bool  rtGlobalGloss   = false; // Optional: also reflect metallic glossy actors without ReflectionComponent
    int   rtReflectionBounces = 2; // [FIX-110] User-configurable RT reflection bounces (1..4)
    int   giDiffuseBounces    = 2; // [FIX-110] User-configurable GI indirect diffuse bounces (1..4)
    bool  globalIllum     = true;
    bool  frameGen        = false;
    int   textureQuality  = 2;     // 0=Low, 1=Med, 2=High, 3=Ultra
    float renderScale     = 1.0f;  // 0.5..2.0
    float exposure        = 1.0f;  // LIVE: tonemap push constant exposure
    float sunIntensity    = 2.5f;  // LIVE: CameraUBO directional sun intensity

    // [PHASE B - v0.4.2] Live Editable Atmosphere, Sky Gradient & Distance Fog
    float skyZenith[3]     = { 0.06f, 0.11f, 0.22f };
    float skyHorizon[3]    = { 0.24f, 0.30f, 0.38f };
    float skyGround[3]     = { 0.05f, 0.055f, 0.065f };
    float ambientIntensity = 1.0f;
    bool  enableFog        = false;
    float fogColor[3]      = { 0.18f, 0.22f, 0.28f };
    float fogDensity       = 0.016f;
    float fogStart         = 10.0f;

    // [FIX-60] Froxel Volumetric Fog (160x90x64) + God Rays & Physical Sky Atmosphere (Rayleigh/Mie)
    bool  enableVolumetricFog = true;
    float volFogDensity       = 0.012f;
    float volFogAnisotropy    = 0.65f;  // Henyey-Greenstein g (-0.85..+0.90)
    float volFogHeightFalloff = 0.14f;  // Exponential height decay
    float volFogBaseHeight    = 0.0f;   // Base altitude Z (m)
    float volFogMaxDist       = 75.0f;  // Far froxel slice distance (m)
    float volFogAlbedo[3]     = { 0.78f, 0.85f, 0.96f };
    bool  enablePhysicalSky   = true;   // Hillaire 2020 Rayleigh + Mie scattering
    float skyRayleighScale    = 1.0f;
    float skyMieScale         = 1.0f;

    // [FIX-88] Continuous Solar Elevation Day-Night Cycle (Default OFF so static lighting stays unchanged!)
    bool  enableDayNightCycle = false;
    float timeOfDayHours      = 10.5f;  // 0.0..24.0 h (06:00 sunrise 0 deg, 12:00 noon 90 deg, 18:00 sunset 0 deg)
    float dayNightSpeed       = 1.0f;   // 1.0 = 0.25 in-game h/s (full 24h cycle in 96s), 0.0 = manual scrub
    float sunAzimuthDeg       = 18.0f;  // Solar orbital azimuth tilt (deg)

    // [FIX-95] World Partition Cell Streaming & Floating Origin (FP64 Large Worlds — Default OFF: 0 overhead!)
    bool   enableWorldStreaming  = false;
    float  worldStreamRadius     = 250.0f; // Horizontal cell streaming load radius (m)
    float  worldCellSize         = 128.0f; // Spatial hash grid cell size (m)
    float  worldRebaseThreshold  = 500.0f; // Camera distance from local origin before FP64 rebase (m)
    double worldOriginTelemetry[3] = { 0.0, 0.0, 0.0 };
    uint64_t worldRebaseCount    = 0;
    size_t worldLoadedCells      = 0;
    size_t worldTotalCells       = 0;
    size_t worldLoadedActors     = 0;

    // [FIX-70] Real-Time Noiseless GI — Radiance Cascades (Default OFF: 0 MB VRAM & 0 ms when OFF!)
    bool  enableRadianceGI       = false;
    float radianceGiIntensity    = 1.15f; // 0.0..3.0 indirect bounce multiplier
    float radianceGiBaseInterval = 2.0f;  // d0 base interval (px) for [d0*4^c, d0*4^(c+1)]
    float radianceGiBounceScale  = 1.0f;  // 0.2..2.5 surface sunlit bounce weight

    // [FIX-71] ReSTIR DI — Weighted Reservoir Sampling for Many Dynamic Lights (Default OFF: 0 MB / 0 ms!)
    bool  enableReSTIRDI         = false;
    int   restirDiCandidates     = 32;    // K initial RIS candidates per pixel (4..64)
    float restirDiIntensity      = 1.0f;  // Direct lighting multiplier (0.0..3.0)

    // [FIX-72] Progressive Path Tracing & Russian Roulette Reference Mode (Default OFF: 0 MB / 0 ms!)
    bool  enablePathTracing      = false;
    int   pathTraceMaxBounces    = 6;     // 2..8 bounces (Russian Roulette starts at bounce >= 3)

    // [FIX-73] Sparse Voxel Octree (SVO) & 3D SDF Global Illumination + DFAO (Default OFF: 0 MB / 0 ms!)
    bool  enableSDFGI            = false;
    float sdfgiIntensity         = 1.0f;  // 0.0..3.0 cone-traced indirect bounce intensity
    float sdfgiDfaoStrength      = 0.85f; // 0.0..1.0 distance field ambient occlusion weight
    // [FIX-80] 2D Lighting, Visibility Polygon Shadows & Fog of War (0 MB VRAM, 0 ms when no Light2D actors!)
    bool  enableLight2D          = true;

    // 2. EDITOR
    float cameraSpeed       = 6.0f;  // LIVE: mainCamera.movementSpeed
    float mouseSensitivity  = 0.18f; // LIVE: mainCamera.mouseSensitivity
    float cameraFov         = 45.0f; // LIVE: mainCamera.fovDegrees
    bool  invertMouseY      = false; // LIVE: inverts pitch look
    bool  showViewportHud   = true;  // LIVE: toggles top-left FPS/MS HUD
    bool  showAxisCompass   = true;  // LIVE: toggles top-right XYZ compass
    bool  showInfiniteGrid  = true;  // LIVE: toggles gridPipeline draw in GBuffer pass
    int   viewportShadingMode = 2;   // [FIX-39] 0=Flat Clay (Unlit Grey), 1=Lit Clay (Grey + Lights), 2=Textured PBR
    int   debugViewMode       = 0;   // [FIX-64] 0=Lit, 1=Unlit, 2=Wireframe, 3=Overdraw, 4=Complexity, 5=Normals, 6=Roughness, 7=Metallic, 8=Depth, 9=SSAO
    float timeScale           = 1.0f;// [FIX-64] Live time.scale CVar multiplier (0.0..4.0)
    int   activeTonemapper    = 0;   // [FIX-64] Live r.tonemapper CVar override (0=ACES, 1=AgX, 2=Khronos, 3=Uncharted2, 4=Reinhard)
    int   colorblindMode      = 0;   // [FIX-83] Live ui.colorblind CVar (0=Off, 1=Protanopia, 2=Deuteranopia, 3=Tritanopia)
    int   xpbdSubsteps        = 4;   // [FIX-84] Live phys.xpbd_substeps CVar (0=Off, 1..16 substeps/frame)
    bool  enableFluidSim      = false; // [FIX-85] Live phys.fluid CVar (default OFF -> 0 MB / 0 ms when OFF!)
    bool  debugVehiclePhysics = false; // [FIX-87] Live phys.debug_vehicle CVar (suspension/tire force gizmos)
    Cogent::Renderer::SceneShaderStyle shaderStyle{}; // [FIX-46] Live Scene Shader & LookDev Studio Config
    bool  gizmoSnap         = false; // LIVE: passes snap vector to ImGuizmo::Manipulate
    float gizmoSnapStep     = 0.5f;  // LIVE: translate snap grid size
    bool  smartGuidesEnabled   = true;  // LIVE: Canva-style magnetic guides & distance ruler
    float smartGuideThreshold  = 0.18f; // LIVE: magnetic snap distance in meters
    bool  autoSaveEnabled   = true;
    int   autoSaveMinutes   = 5;
    int   undoLimit         = 50;    // LIVE: max Undo stack size
    float uiFontScale       = 1.0f;  // LIVE: ImGui::GetIO().FontGlobalScale

    // 3. WORKSPACE
    std::string defaultProjectDir = ".";
    std::string defaultSceneFile  = "scene.cogent";
    int   startupBehavior         = 0; // 0 = Project Hub, 1 = Last Scene
    bool  panelHierarchy          = true;
    bool  panelInspector          = true;
    bool  panelContentBrowser     = true;
    bool  panelConsole            = true;
    bool  panelBlueprint          = true;
    bool  panelScriptEditor       = true;
    // [OLD CODE] bool  panelAnimation          = true;
    bool  panelAnimation          = false; // [FIX-38] Standalone Timeline next to Console removed; Timeline lives inside Character & Animation Studio!
    bool  panelAudio              = true;
    bool  panelVFX                = true;
    bool  panelCollab             = true;
    bool  panelTerrain            = false;
    bool  panelWind               = false;
    bool  panelWater              = false;
    bool  panelSkeleton           = false;
    bool  showSkeletonOverlay     = true;
    int   skeletonViewMode        = 1;     // [FIX-32] Unified 3-Mode Viewport Toggle: 0=Model Only, 1=Model + Bones (X-Ray), 2=Bones Only
    bool  panelAI                 = false;
    bool  showAIDebugOverlay      = true;
    bool  showNavGridOverlay      = false;
    bool  panelNAI                = false;
    // [FASE UI-5, UI-6 & UI-7 + FIX-34] Advanced Inspection Docks & Unified Character Studio Hub
    bool  panelCharacterStudio    = false; // [FIX-34] Unified Character Studio (Rig + Animator + BT + Collapsible Timeline)
    bool  panelSkeletonImport     = false;
    bool  panelAeroWater          = false;
    bool  showAeroPressureOverlay = false; // [FIX-15] Show 3D Pressure Heatmap & Gravity/Wind/Buoyancy vectors in Viewport
    bool  panelNavMeshDock        = false;
    bool  panelAnimStateMachine   = false;
    bool  panelAnimBehaviorSync   = false;
    bool  panelShaderStudio       = false; // [FIX-46] Unity-Style Scene Shader & LookDev Studio
    bool  requestResetLayout      = false;

    // 4. AUDIO
    bool  audioMute        = false;
    float masterVolume     = 0.85f;
    float sfxVolume        = 0.90f;
    float musicVolume      = 0.70f;
    float uiVolume         = 0.65f;
    float ambientVolume    = 0.75f; // [FIX-29] Dedicated Ambient Bus volume (no longer misbound to uiVolume)
    int   audioSampleRate  = 1;     // 0=44100, 1=48000, 2=96000
    bool  spatialAudio3D   = true;
    float dopplerFactor    = 1.0f;

    // 5. PHYSICS
    bool  enablePhysicsInPlay = true;  // LIVE: applies gravity & ground bounce in PLAY mode!
    float gravity[3]          = { 0.0f, 0.0f, -9.81f }; // LIVE: Z-up world gravity
    int   fixedStepPreset     = 0;     // 0=60Hz, 1=90Hz, 2=120Hz
    int   solverIterations    = 8;
    float defaultRestitution  = 0.45f; // LIVE: floor bounce restitution in PLAY mode
    float defaultFriction     = 0.60f;
    bool  showPhysicsBounds   = false;

    // 6. AI RUNTIME
    int   workerThreads       = 8;
    int   aiBackend           = 0;     // 0=CPU Fallback, 1=ONNX DirectML, 2=TensorRT FP16
    int   aiPrecision         = 1;     // 0=FP32, 1=FP16, 2=INT8
    bool  aiNeuralUpscale     = false;
    bool  aiDenoiser          = true;
    int   maxAiAgents         = 1000;
    float lastAiBenchMs       = 0.0f;

    // 7. NETWORK
    int   listenPort          = 7777;
    int   maxPlayers          = 16;
    int   serverTickRate      = 60;
    int   transportProtocol   = 0;     // 0=UDP Reliable, 1=TCP, 2=WebSocket
    int   simLatencyMs        = 0;
    float simPacketLossPct    = 0.0f;
    bool  autoDiscoverLan     = true;
    float lastPingMs          = 0.4f;

    // 8. BUILD
    int   buildPlatform       = 0;     // 0=Windows, 1=Linux, 2=Android, 3=WebGL
    int   buildConfig         = 2;     // 0=Debug, 1=Development, 2=Shipping Release
    std::string buildOutDir   = "./Export";
    bool  buildCompressTex    = true;
    bool  buildGenMipmaps     = true;
    bool  buildStripSymbols   = true;
    bool  buildEncryptCpak    = false; // [FIX-96] Live build.encrypt_cpak CVar (ChaCha20 stream encryption)
    std::string buildEncryptKey = "COGENT-RELEASE-KEY";
    int   shaderOptLevel      = 2;     // 0=None, 1=Size, 2=Performance

    // 9. PLUGINS
    std::vector<PluginEntry> plugins;

    // 10. ASSET PIPELINE & PROJECT TAGS
    bool  autoReimport        = true;
    int   texCompression      = 0;     // 0=BC7, 1=ASTC, 2=Uncompressed
    int   maxTextureSize      = 2;     // 0=512, 1=1024, 2=2048, 3=4096
    bool  autoGenMipmaps      = true;
    bool  optimizeMeshCache   = true;
    float defaultImportScale  = 1.0f;
    bool  autoNormalizeImportScale = true; // [FIX-121] Auto-normalize pathological CAD/glTF scales (>50m or <0.05m) & ground floating pivots
    bool  autoBoneOnImport    = false; // [FIX-04] Auto-generate SkeletonRoot + Auto-Bone rig on imported 3D models
    bool  shaderHotReload     = true;
    int   lastScannedShaders  = 0;
    int   lastScannedTextures = 0;

    // [FIX-22] Unity-Style Global Project Tag Registry (Built-in + User Custom Tags)
    std::vector<std::string> customTags;

    // [FIX-23 / FIX-108] 32-Bit Custom Engine Layer System (Rendering Culling Mask, Lock Mask, Solo, Color Badges, Physics Collision Matrix)
    static constexpr int MAX_LAYERS = 32;
    static constexpr uint8_t LAYER_DEFAULT        = 0;
    static constexpr uint8_t LAYER_TRANSPARENT_FX = 1;
    static constexpr uint8_t LAYER_IGNORE_RAYCAST = 2;
    static constexpr uint8_t LAYER_GROUND         = 3;
    static constexpr uint8_t LAYER_WATER          = 4;
    static constexpr uint8_t LAYER_UI             = 5;
    static constexpr uint8_t LAYER_PLAYER         = 6;
    static constexpr uint8_t LAYER_ENEMY          = 7;
    std::array<std::string, 32> layerNames{};
    std::array<uint32_t, 32>    layerColors{};          // Packed 0xRRGGBB per-layer badge color
    std::array<uint32_t, 32>    layerCollisionMatrix{};
    uint32_t                    viewportCullingMask = 0xFFFFFFFFu;
    uint32_t                    layerLockMask       = 0u;
    int                         soloLayerIndex      = -1;
    uint32_t                    preSoloCullingMask  = 0xFFFFFFFFu;

    static uint32_t DefaultColorForLayer(int i) {
        static constexpr uint32_t kPalette[16] = {
            0x9AA4B2u, // 0 Default (Slate)
            0x56CCF2u, // 1 TransparentFX (Sky Cyan)
            0x7F8C8Du, // 2 Ignore Raycast (Cool Grey)
            0x8D6E63u, // 3 Ground (Earth)
            0x2D9CDBu, // 4 Water (Ocean Blue)
            0xBB6BD9u, // 5 UI (Violet)
            0x27AE60u, // 6 Player (Emerald)
            0xEB5757u, // 7 Enemy (Crimson)
            0xF2C94Cu, // 8 Custom Gold
            0xF2994Au, // 9 Custom Amber
            0x6FCF97u, // 10 Custom Mint
            0x00BCD4u, // 11 Custom Teal
            0xE040FBu, // 12 Custom Magenta
            0xFF6B81u, // 13 Custom Coral
            0x70A1FFu, // 14 Custom Periwinkle
            0xA3CB38u  // 15 Custom Lime
        };
        return kPalette[static_cast<size_t>(i & 15)];
    }

    void InitDefaultLayers() {
        for (int i = 0; i < MAX_LAYERS; ++i) {
            layerNames[i].clear();
            layerColors[i] = DefaultColorForLayer(i);
            layerCollisionMatrix[i] = 0xFFFFFFFFu;
        }
        layerNames[0] = "Default";
        layerNames[1] = "TransparentFX";
        layerNames[2] = "Ignore Raycast";
        layerNames[3] = "Ground";
        layerNames[4] = "Water";
        layerNames[5] = "UI";
        layerNames[6] = "Player";
        layerNames[7] = "Enemy";
        viewportCullingMask = 0xFFFFFFFFu;
        layerLockMask       = 0u;
        soloLayerIndex      = -1;
        preSoloCullingMask  = 0xFFFFFFFFu;
    }

    std::string GetLayerName(uint8_t idx) const {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        if (!layerNames[i].empty()) return layerNames[i];
        return "Layer " + std::to_string(i);
    }

    std::string GetLayerDisplayName(uint8_t idx) const {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        return std::to_string(i) + ": " + GetLayerName(i);
    }

    bool IsLayerDefined(uint8_t idx) const {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        return (i < 8) || !layerNames[i].empty();
    }

    int GetActiveLayerCount() const {
        int cnt = 0;
        for (int i = 0; i < MAX_LAYERS; ++i) {
            if (IsLayerDefined(static_cast<uint8_t>(i))) ++cnt;
        }
        return cnt;
    }

    int FindLayerByName(const std::string& rawName) const {
        const std::string target = LowerTag(TrimTag(rawName));
        if (target.empty()) return -1;
        for (int i = 0; i < MAX_LAYERS; ++i) {
            if (!layerNames[i].empty() && LowerTag(layerNames[i]) == target) return i;
        }
        return -1;
    }

    int AddCustomLayer(const std::string& rawName, uint32_t rgbHex = 0u, std::string* outClean = nullptr) {
        const std::string clean = TrimTag(rawName);
        if (clean.empty()) return -1;
        if (FindLayerByName(clean) >= 0) return -1; // Case-insensitive duplicate guard
        for (int i = 8; i < MAX_LAYERS; ++i) {
            if (layerNames[i].empty()) {
                layerNames[i]           = clean;
                layerColors[i]          = (rgbHex != 0u) ? (rgbHex & 0xFFFFFFu) : DefaultColorForLayer(i);
                layerCollisionMatrix[i] = 0xFFFFFFFFu;
                for (int r = 0; r < MAX_LAYERS; ++r) layerCollisionMatrix[r] |= (1u << i);
                viewportCullingMask    |= (1u << i);
                layerLockMask          &= ~(1u << i);
                if (outClean) *outClean = clean;
                return i;
            }
        }
        return -1; // All 24 custom layer slots (8..31) are occupied
    }

    bool RenameLayer(uint8_t idx, const std::string& rawName) {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        if (i == LAYER_DEFAULT) return false; // Preserve Layer 0 "Default" as safe fallback
        const std::string clean = TrimTag(rawName);
        if (clean.empty()) return false;
        const int existing = FindLayerByName(clean);
        if (existing >= 0 && existing != static_cast<int>(i)) return false;
        layerNames[i] = clean;
        return true;
    }

    bool RemoveCustomLayer(uint8_t idx) {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        if (i < 8 || layerNames[i].empty()) return false;
        if (soloLayerIndex == static_cast<int>(i)) ClearSoloLayer();
        layerNames[i].clear();
        layerColors[i]          = DefaultColorForLayer(i);
        layerCollisionMatrix[i] = 0xFFFFFFFFu;
        for (int r = 0; r < MAX_LAYERS; ++r) layerCollisionMatrix[r] |= (1u << i);
        viewportCullingMask    |= (1u << i);
        layerLockMask          &= ~(1u << i);
        return true;
    }

    uint32_t GetLayerColor(uint8_t idx) const {
        const uint8_t i = static_cast<uint8_t>(idx & 31u);
        const uint32_t c = layerColors[i] & 0xFFFFFFu;
        return (c != 0u) ? c : DefaultColorForLayer(i);
    }

    void SetLayerColor(uint8_t idx, uint32_t rgbHex) {
        layerColors[static_cast<size_t>(idx & 31u)] = (rgbHex & 0xFFFFFFu);
    }

    bool IsLayerVisible(uint8_t idx) const {
        return (viewportCullingMask & (1u << (idx & 31u))) != 0u;
    }

    void SetLayerVisible(uint8_t idx, bool visible) {
        const uint32_t bit = (1u << (idx & 31u));
        soloLayerIndex = -1;
        if (visible) viewportCullingMask |= bit;
        else         viewportCullingMask &= ~bit;
    }

    bool IsLayerLocked(uint8_t idx) const {
        return (layerLockMask & (1u << (idx & 31u))) != 0u;
    }

    void SetLayerLocked(uint8_t idx, bool locked) {
        const uint32_t bit = (1u << (idx & 31u));
        if (locked) layerLockMask |= bit;
        else        layerLockMask &= ~bit;
    }

    void ToggleSoloLayer(uint8_t idx) {
        const int i = static_cast<int>(idx & 31u);
        if (soloLayerIndex == i) {
            ClearSoloLayer();
        } else {
            if (soloLayerIndex < 0) preSoloCullingMask = viewportCullingMask;
            soloLayerIndex      = i;
            viewportCullingMask = (1u << i);
        }
    }

    void ClearSoloLayer() {
        if (soloLayerIndex >= 0) {
            viewportCullingMask = preSoloCullingMask;
            soloLayerIndex      = -1;
        }
    }

    bool LayersCollide(uint8_t a, uint8_t b) const {
        const uint8_t ia = static_cast<uint8_t>(a & 31u);
        const uint8_t ib = static_cast<uint8_t>(b & 31u);
        return (layerCollisionMatrix[ia] & (1u << ib)) != 0u;
    }

    void SetLayersCollide(uint8_t a, uint8_t b, bool collide) {
        const uint8_t ia = static_cast<uint8_t>(a & 31u);
        const uint8_t ib = static_cast<uint8_t>(b & 31u);
        if (collide) {
            layerCollisionMatrix[ia] |= (1u << ib);
            layerCollisionMatrix[ib] |= (1u << ia);
        } else {
            layerCollisionMatrix[ia] &= ~(1u << ib);
            layerCollisionMatrix[ib] &= ~(1u << ia);
        }
    }

    static const std::vector<std::string>& GetBuiltinTags() {
        static const std::vector<std::string> kBuiltins = {
            "Untagged", "Player", "Character", "Enemy", "NPC", "Environment", "MainCamera", "Respawn"
        };
        return kBuiltins;
    }

    static std::string TrimTag(const std::string& raw) {
        size_t a = 0;
        while (a < raw.size() && std::isspace(static_cast<unsigned char>(raw[a]))) ++a;
        size_t b = raw.size();
        while (b > a && std::isspace(static_cast<unsigned char>(raw[b - 1]))) --b;
        std::string out = raw.substr(a, b - a);
        out.erase(std::remove_if(out.begin(), out.end(), [](char c) {
            return c == ',' || c == '|' || c == '\r' || c == '\n' || c == '=';
        }), out.end());
        return out;
    }

    static std::string LowerTag(std::string s) {
        for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
        return s;
    }

    bool HasTag(const std::string& rawTag) const {
        const std::string low = LowerTag(TrimTag(rawTag));
        if (low.empty()) return false;
        for (const auto& b : GetBuiltinTags()) {
            if (LowerTag(b) == low) return true;
        }
        for (const auto& c : customTags) {
            if (LowerTag(c) == low) return true;
        }
        return false;
    }

    bool AddCustomTag(const std::string& rawTag, std::string* outCleanTag = nullptr) {
        std::string clean = TrimTag(rawTag);
        if (clean.empty() || HasTag(clean)) return false;
        customTags.push_back(clean);
        if (outCleanTag) *outCleanTag = clean;
        return true;
    }

    bool RemoveCustomTag(const std::string& tag) {
        const std::string low = LowerTag(TrimTag(tag));
        auto it = std::remove_if(customTags.begin(), customTags.end(), [&](const std::string& t) {
            return LowerTag(t) == low;
        });
        if (it == customTags.end()) return false;
        customTags.erase(it, customTags.end());
        return true;
    }

    // Runtime Hardware Metadata & Live Synchronization Flags
    std::string detectedGpuName = "Vulkan GPU";
    bool        detectedHwRayQuery = false;
    bool        detectedIntegratedGpu = false;
    uint32_t    detectedCpuCores = 4;
    bool        pendingDisplayUpdate   = false;
    bool        pendingSwapchainUpdate = false;
    int         pendingTemplateLoad    = -1; // >= 0 triggers CogentEngine::applySceneTemplate()

    EngineSettings() {
        detectedCpuCores = std::max(1u, std::thread::hardware_concurrency());
        workerThreads = static_cast<int>(std::max(1u, detectedCpuCores > 1 ? detectedCpuCores - 1 : 1));
        InitDefaultPlugins();
        InitDefaultLayers();
    }

    void InitDefaultPlugins() {
        plugins = {
            { "core.vulkan_pbr",    "Vulkan Deferred PBR Core",      "2.0.0", "Renderer",  "5-attachment G-Buffer, Cook-Torrance BRDF, ACES HDR & Bloom.", true, true },
            { "core.shadows",       "CSM + Screen-Space Shadows",    "2.0.0", "Lighting",  "3-Cascade 2048x2048 Hardware PCF + Screen-Space raymarched shadows.", true, true },
            { "core.clustered",     "Clustered Forward+ Lights",     "2.0.0", "Lighting",  "16x16x24 compute light culling supporting up to 1024 point lights.", true, true },
            { "core.nvs_blueprint", "NVS Visual Blueprint Studio",   "2.0.0", "Scripting", "Visual node graph compiler, VM runtime & interactive node editor.", true, true },
            { "core.imguizmo",      "ImGuizmo 3D Manipulator",       "1.9.1", "Editor",    "Translate, Rotate & Scale viewport gizmos with World/Local space.", true, true },
            { "core.serializer",    "COGENT Scene Serializer IO",    "2.0.0", "Core",      "Save/Load .cogent scene files, hierarchy & camera state.", true, true }
        };
    }

    void ResetDefaults() {
        std::string savedGpu = detectedGpuName;
        uint32_t savedCores = detectedCpuCores;
        *this = EngineSettings();
        detectedGpuName = savedGpu;
        detectedCpuCores = savedCores;
        pendingDisplayUpdate = true;
        pendingSwapchainUpdate = true;
    }

    bool Save(const std::string& path = "engine_settings.cfg") const {
        std::ofstream out(path);
        if (!out.is_open()) return false;
        out << "displayMode=" << displayMode << "\n";
        out << "fullscreen=" << (fullscreen ? 1 : 0) << "\n";
        out << "vsync=" << (vsync ? 1 : 0) << "\n";
        out << "maxFps=" << maxFps << "\n";
        out << "shadowQuality=" << shadowQuality << "\n";
        out << "enableShadows=" << (enableShadows ? 1 : 0) << "\n";
        out << "enableSSAO=" << (enableSSAO ? 1 : 0) << "\n";
        out << "enableSSS=" << (enableSSS ? 1 : 0) << "\n";
        out << "enableTAA=" << (enableTAA ? 1 : 0) << "\n";
        out << "enableBloom=" << (enableBloom ? 1 : 0) << "\n";
        out << "exposure=" << exposure << "\n";
        out << "sunIntensity=" << sunIntensity << "\n";
        out << "renderScale=" << renderScale << "\n";
        out << "cameraSpeed=" << cameraSpeed << "\n";
        out << "mouseSensitivity=" << mouseSensitivity << "\n";
        out << "cameraFov=" << cameraFov << "\n";
        out << "invertMouseY=" << (invertMouseY ? 1 : 0) << "\n";
        out << "showViewportHud=" << (showViewportHud ? 1 : 0) << "\n";
        out << "showAxisCompass=" << (showAxisCompass ? 1 : 0) << "\n";
        out << "showInfiniteGrid=" << (showInfiniteGrid ? 1 : 0) << "\n";
        out << "gizmoSnap=" << (gizmoSnap ? 1 : 0) << "\n";
        out << "gizmoSnapStep=" << gizmoSnapStep << "\n";
        out << "smartGuidesEnabled=" << (smartGuidesEnabled ? 1 : 0) << "\n";
        out << "smartGuideThreshold=" << smartGuideThreshold << "\n";
        out << "uiFontScale=" << uiFontScale << "\n";
        out << "defaultProjectDir=" << defaultProjectDir << "\n";
        out << "defaultSceneFile=" << defaultSceneFile << "\n";
        out << "audioMute=" << (audioMute ? 1 : 0) << "\n";
        out << "masterVolume=" << masterVolume << "\n";
        out << "sfxVolume=" << sfxVolume << "\n";
        out << "musicVolume=" << musicVolume << "\n";
        out << "uiVolume=" << uiVolume << "\n";
        out << "ambientVolume=" << ambientVolume << "\n";
        out << "skeletonViewMode=" << skeletonViewMode << "\n";
        out << "enablePhysicsInPlay=" << (enablePhysicsInPlay ? 1 : 0) << "\n";
        out << "enableDayNightCycle=" << (enableDayNightCycle ? 1 : 0) << "\n";
        out << "timeOfDayHours=" << timeOfDayHours << "\n";
        out << "dayNightSpeed=" << dayNightSpeed << "\n";
        out << "sunAzimuthDeg=" << sunAzimuthDeg << "\n";
        out << "enableWorldStreaming=" << (enableWorldStreaming ? 1 : 0) << "\n";
        out << "worldStreamRadius=" << worldStreamRadius << "\n";
        out << "worldCellSize=" << worldCellSize << "\n";
        out << "worldRebaseThreshold=" << worldRebaseThreshold << "\n";
        out << "gravityZ=" << gravity[2] << "\n";
        out << "defaultRestitution=" << defaultRestitution << "\n";
        out << "workerThreads=" << workerThreads << "\n";
        out << "aiBackend=" << aiBackend << "\n";
        out << "listenPort=" << listenPort << "\n";
        out << "maxPlayers=" << maxPlayers << "\n";
        out << "buildPlatform=" << buildPlatform << "\n";
        out << "buildOutDir=" << buildOutDir << "\n";
        out << "autoReimport=" << (autoReimport ? 1 : 0) << "\n";
        out << "autoNormalizeImportScale=" << (autoNormalizeImportScale ? 1 : 0) << "\n";
        out << "customTags=";
        for (size_t i = 0; i < customTags.size(); ++i) {
            if (i > 0) out << ",";
            out << TrimTag(customTags[i]);
        }
        out << "\n";
        out << "viewportCullingMask=" << viewportCullingMask << "\n";
        out << "layerLockMask=" << layerLockMask << "\n";
        out << "rtReflectionBounces=" << rtReflectionBounces << "\n";
        out << "pathTraceMaxBounces=" << pathTraceMaxBounces << "\n";
        out << "giDiffuseBounces=" << giDiffuseBounces << "\n";
        for (int i = 1; i < MAX_LAYERS; ++i) {
            if (!layerNames[i].empty()) {
                out << "layerName_" << i << "=" << TrimTag(layerNames[i]) << "\n";
            }
        }
        for (int i = 0; i < MAX_LAYERS; ++i) {
            const uint32_t c = GetLayerColor(static_cast<uint8_t>(i));
            if (c != DefaultColorForLayer(i)) {
                out << "layerColor_" << i << "=" << c << "\n";
            }
        }
        for (int i = 0; i < MAX_LAYERS; ++i) {
            if (layerCollisionMatrix[i] != 0xFFFFFFFFu) {
                out << "layerMatrix_" << i << "=" << layerCollisionMatrix[i] << "\n";
            }
        }
        return true;
    }

    bool Load(const std::string& path = "engine_settings.cfg") {
        std::ifstream in(path);
        if (!in.is_open()) return false;
        std::string line;
        while (std::getline(in, line)) {
            auto eq = line.find('=');
            if (eq == std::string::npos) continue;
            std::string k = line.substr(0, eq);
            std::string v = line.substr(eq + 1);
            try {
                if (k == "displayMode") displayMode = std::stoi(v);
                else if (k == "fullscreen") fullscreen = (std::stoi(v) != 0);
                else if (k == "vsync") vsync = (std::stoi(v) != 0);
                else if (k == "maxFps") maxFps = std::stoi(v);
                else if (k == "shadowQuality") shadowQuality = std::stoi(v);
                else if (k == "enableShadows") enableShadows = (std::stoi(v) != 0);
                else if (k == "enableSSAO") enableSSAO = (std::stoi(v) != 0);
                else if (k == "enableSSS") enableSSS = (std::stoi(v) != 0);
                else if (k == "enableTAA") enableTAA = (std::stoi(v) != 0);
                else if (k == "enableBloom") enableBloom = (std::stoi(v) != 0);
                else if (k == "exposure") exposure = std::clamp(std::stof(v), 0.2f, 3.0f);
                else if (k == "sunIntensity") sunIntensity = std::clamp(std::stof(v), 0.0f, 8.0f);
                else if (k == "renderScale") renderScale = std::clamp(std::stof(v), 0.5f, 2.0f);
                else if (k == "cameraSpeed") cameraSpeed = std::clamp(std::stof(v), 1.0f, 30.0f);
                else if (k == "mouseSensitivity") mouseSensitivity = std::clamp(std::stof(v), 0.03f, 1.0f);
                else if (k == "cameraFov") cameraFov = std::clamp(std::stof(v), 30.0f, 110.0f);
                else if (k == "invertMouseY") invertMouseY = (std::stoi(v) != 0);
                else if (k == "showViewportHud") showViewportHud = (std::stoi(v) != 0);
                else if (k == "showAxisCompass") showAxisCompass = (std::stoi(v) != 0);
                else if (k == "showInfiniteGrid") showInfiniteGrid = (std::stoi(v) != 0);
                else if (k == "gizmoSnap") gizmoSnap = (std::stoi(v) != 0);
                else if (k == "gizmoSnapStep") gizmoSnapStep = std::clamp(std::stof(v), 0.1f, 10.0f);
                else if (k == "smartGuidesEnabled") smartGuidesEnabled = (std::stoi(v) != 0);
                else if (k == "smartGuideThreshold") smartGuideThreshold = std::clamp(std::stof(v), 0.02f, 1.5f);
                else if (k == "uiFontScale") uiFontScale = std::clamp(std::stof(v), 0.85f, 1.35f);
                else if (k == "defaultProjectDir" && !v.empty()) defaultProjectDir = v;
                else if (k == "defaultSceneFile" && !v.empty()) defaultSceneFile = v;
                else if (k == "audioMute") audioMute = (std::stoi(v) != 0);
                else if (k == "masterVolume") masterVolume = std::clamp(std::stof(v), 0.0f, 1.0f);
                else if (k == "sfxVolume") sfxVolume = std::clamp(std::stof(v), 0.0f, 1.0f);
                else if (k == "musicVolume") musicVolume = std::clamp(std::stof(v), 0.0f, 1.0f);
                else if (k == "uiVolume") uiVolume = std::clamp(std::stof(v), 0.0f, 1.0f);
                else if (k == "ambientVolume") ambientVolume = std::clamp(std::stof(v), 0.0f, 1.0f);
                else if (k == "skeletonViewMode") {
                    skeletonViewMode = std::clamp(std::stoi(v), 0, 2);
                    showSkeletonOverlay = (skeletonViewMode != 0);
                }
                else if (k == "enablePhysicsInPlay") enablePhysicsInPlay = (std::stoi(v) != 0);
                else if (k == "enableDayNightCycle") enableDayNightCycle = (std::stoi(v) != 0);
                else if (k == "timeOfDayHours") timeOfDayHours = std::clamp(std::stof(v), 0.0f, 24.0f);
                else if (k == "dayNightSpeed") dayNightSpeed = std::clamp(std::stof(v), 0.0f, 20.0f);
                else if (k == "sunAzimuthDeg") sunAzimuthDeg = std::clamp(std::stof(v), -180.0f, 180.0f);
                else if (k == "enableWorldStreaming") enableWorldStreaming = (std::stoi(v) != 0);
                else if (k == "worldStreamRadius") worldStreamRadius = std::clamp(std::stof(v), 16.0f, 5000.0f);
                else if (k == "worldCellSize") worldCellSize = std::clamp(std::stof(v), 16.0f, 1024.0f);
                else if (k == "worldRebaseThreshold") worldRebaseThreshold = std::clamp(std::stof(v), 32.0f, 5000.0f);
                else if (k == "gravityZ") gravity[2] = std::stof(v);
                else if (k == "defaultRestitution") defaultRestitution = std::clamp(std::stof(v), 0.0f, 0.98f);
                else if (k == "workerThreads") workerThreads = std::max(1, std::stoi(v));
                else if (k == "aiBackend") aiBackend = std::stoi(v);
                else if (k == "listenPort") listenPort = std::clamp(std::stoi(v), 1024, 65535);
                else if (k == "maxPlayers") maxPlayers = std::clamp(std::stoi(v), 1, 128);
                else if (k == "buildPlatform") buildPlatform = std::stoi(v);
                else if (k == "buildOutDir" && !v.empty()) buildOutDir = v;
                else if (k == "autoReimport") autoReimport = (std::stoi(v) != 0);
                else if (k == "autoNormalizeImportScale") autoNormalizeImportScale = (std::stoi(v) != 0);
                else if (k == "customTags") {
                    customTags.clear();
                    std::stringstream ts(v);
                    std::string item;
                    while (std::getline(ts, item, ',')) {
                        AddCustomTag(item);
                    }
                }
                else if (k == "viewportCullingMask") {
                    viewportCullingMask = static_cast<uint32_t>(std::stoul(v));
                }
                else if (k == "layerLockMask") {
                    layerLockMask = static_cast<uint32_t>(std::stoul(v));
                }
                else if (k == "rtReflectionBounces") {
                    rtReflectionBounces = std::clamp(std::stoi(v), 1, 4);
                }
                else if (k == "pathTraceMaxBounces") {
                    pathTraceMaxBounces = std::clamp(std::stoi(v), 1, 8);
                }
                else if (k == "giDiffuseBounces") {
                    giDiffuseBounces = std::clamp(std::stoi(v), 1, 4);
                }
                else if (k.rfind("layerName_", 0) == 0) {
                    int idx = std::stoi(k.substr(10));
                    if (idx >= 1 && idx < MAX_LAYERS) {
                        std::string tr = TrimTag(v);
                        if (!tr.empty() || idx >= 8) layerNames[idx] = tr;
                    }
                }
                else if (k.rfind("layerColor_", 0) == 0) {
                    int idx = std::stoi(k.substr(11));
                    if (idx >= 0 && idx < MAX_LAYERS) layerColors[idx] = (static_cast<uint32_t>(std::stoul(v)) & 0xFFFFFFu);
                }
                else if (k.rfind("layerMatrix_", 0) == 0) {
                    int idx = std::stoi(k.substr(12));
                    if (idx >= 0 && idx < MAX_LAYERS) layerCollisionMatrix[idx] = static_cast<uint32_t>(std::stoul(v));
                }
            } catch (...) {}
        }
        fullscreen = (displayMode != 0);
        return true;
    }
};

} // namespace Cogent::Core
