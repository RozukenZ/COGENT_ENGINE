#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <glm/glm.hpp>
#include <array>
#include <cstdint>
#include <vector>

#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Resources/Model.hpp"
#include "../Resources/AssetRegistry.hpp"
#include "ShaderStyleConfig.hpp"
#include "ShadowPass.hpp"

namespace Cogent::Renderer {

// [FIX-49] Dedicated Isolated 3D Model Preview Stage (Offscreen 768x768 Vulkan Render Pass)
// Renders ONLY 1 selected character/model in clean Studio space (zero main-scene clutter!)
// with 3-point studio lighting, independent Studio Camera, procedural floor grid,
// isolated GPU Linear Blend Skinning SSBO, and Clay / Lit / Tex shading modes.
struct ModelPreviewRequest {
    bool      active         = false; // False -> 0 draw calls, 0 ms GPU cost!
    int       actorIndex     = -1;
    bool      showMesh       = true;
    bool      showFloorGrid  = true;
    int       shadeMode      = 2;     // 0=Clay, 1=Lit, 2=Tex
    glm::vec3 cameraPos      = glm::vec3(0.0f, -2.8f, 1.15f);
    glm::mat4 viewMatrix     = glm::mat4(1.0f);
    glm::mat4 projMatrix     = glm::mat4(1.0f);
    float     modelZOffset   = 0.0f;  // Shifts mesh feet cleanly onto Studio Z=0 floor
    bool      useSkinning    = false;
    const std::vector<glm::mat4>* skinMatrices = nullptr;
};

// [FIX-109] Full Scene-Parity Render Parameters for Live Multi-Camera PiP
// Mirrors Main Viewport's Sun/Local Lights, 3-Cascade CSM Shadows, Sky Atmosphere,
// Active SceneShaderStyle (0..5), Shading Mode (Clay/Lit/Tex), Fog, Exposure & Layer Mask!
struct PipSceneRenderParams {
    glm::vec3        sunDirection        = glm::vec3(-0.35f, 0.45f, -0.82f);
    glm::vec3        sunColor            = glm::vec3(1.0f, 0.96f, 0.90f);
    float            sunIntensity        = 2.2f;
    float            ambientStrength     = 0.85f;
    glm::vec3        skyZenith           = glm::vec3(0.16f, 0.34f, 0.62f);
    glm::vec3        skyHorizon          = glm::vec3(0.62f, 0.72f, 0.84f);
    glm::vec3        groundColor         = glm::vec3(0.14f, 0.15f, 0.18f);
    glm::vec3        fogColor            = glm::vec3(0.55f, 0.62f, 0.72f);
    float            fogDensity          = 0.015f;
    float            fogStart            = 18.0f;
    bool             fogEnabled          = false;
    float            exposure            = 1.0f;
    int              viewportShadingMode = 2;          // 0=Flat Clay, 1=Lit Clay, 2=Textured PBR
    uint32_t         viewportCullingMask = 0xFFFFFFFFu;
    bool             shadowsEnabled      = true;
    SceneShaderStyle shaderStyle{};
    const ShadowUBO* shadowUbo           = nullptr;
};

class ModelPreviewPass {
public:
    static constexpr uint32_t kPreviewSize       = 768;
    static constexpr uint32_t kMaxFramesInFlight = 2;
    static constexpr uint32_t kMaxPipSkinSlots   = 16;
    static constexpr uint32_t kMaxPipModels      = 512;

    bool init(GraphicsDevice& device, VkDescriptorSetLayout bindlessTexSetLayout,
              uint32_t width = kPreviewSize, uint32_t height = kPreviewSize);
    void cleanup(VkDevice device);

    // [FIX-109] Bind live 3-Cascade CSM Shadow Map from ShadowPass for real-time shadows in Live PiP!
    void attachSceneShadowMap(VkDevice device, VkImageView shadowArrayView, VkSampler shadowSampler);

    // Records isolated 1-model offscreen render pass ONLY when req.active == true!
    void record(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        const ModelPreviewRequest& req,
        const GameObject* targetActor,
        const std::vector<Model>& meshes,
        const Cogent::Resources::AssetRegistry& assetRegistry,
        VkDescriptorSet bindlessTexSet
    );

    // [FIX-101 / FIX-109] Records full scene-parity shaded preview from a Virtual Camera into this offscreen target!
    void recordScene(
        VkCommandBuffer cmd,
        uint32_t frameIndex,
        const glm::vec3& cameraPos,
        const glm::mat4& viewMatrix,
        const glm::mat4& projMatrix,
        const std::vector<GameObject>& gameObjects,
        const std::vector<Model>& meshes,
        const Cogent::Resources::AssetRegistry& assetRegistry,
        VkDescriptorSet bindlessTexSet,
        bool showFloorGrid = true,
        const PipSceneRenderParams* sceneParams = nullptr
    );

    VkDescriptorSet getImGuiTexture() const { return m_imguiTexSet; }
    uint32_t        getResolution()   const { return m_width; }
    uint32_t        getWidth()        const { return m_width; }
    uint32_t        getHeight()       const { return m_height; }
    bool            isInitialized()   const { return m_initialized; }
    bool            hasSceneShadowMap() const { return m_hasExternalShadowMap; }
    uint32_t        getLastDrawCount() const { return m_lastDrawCount; }
    uint32_t        getLastSkinnedActorCount() const { return m_lastSkinnedActors; }
    uint32_t        getTotalRenderedFrames() const { return m_totalRenderedFrames; }

private:
    struct alignas(16) PreviewPushConstant {
        glm::mat4  mvp;         // 64B
        glm::vec4  camPosShade; // 16B: xyz = camPos, w = shadeMode
        glm::vec4  baseColor;   // 16B
        glm::vec4  matParams;   // 16B: x=metallic, y=roughness, z=alphaCutoff, w=skinSlot+1
        glm::uvec4 texFlags;    // 16B: x=albedoTexIdx, y=alphaCutoutFlag, z=passKind(0=Mesh,1=Grid,2=Sky), w=zOffsetBits/modelIdx
    };
    static_assert(sizeof(PreviewPushConstant) == 128, "PreviewPushConstant must be exactly 128 bytes");

    struct alignas(16) PipSceneUBOData {
        glm::mat4 viewProj;
        glm::mat4 invViewProj;
        glm::mat4 cascadeViewProj[3];
        glm::vec4 cascadeSplits;
        glm::vec4 cascadeTexelSizes;
        glm::vec4 sunDirAndIntensity;
        glm::vec4 sunColorAndAmbient;
        glm::vec4 skyZenithAndFogDensity;
        glm::vec4 skyHorizonAndFogStart;
        glm::vec4 groundAndExposure;
        glm::vec4 fogColorAndMode;
        glm::vec4 styleModeAndCel;
        glm::vec4 styleShadowAndHair;
        glm::vec4 styleRimAndFace;
        glm::vec4 styleOutlineAndGrade;
        glm::vec4 localLightPosRadius[8];
        glm::vec4 localLightColorInt[8];
        glm::vec4 localLightDirType[8];
    };

    bool createAttachments(GraphicsDevice& device);
    bool createRenderPassAndFramebuffer(VkDevice device);
    bool createDummyShadowResources(GraphicsDevice& device);
    bool createBoneResources(GraphicsDevice& device);
    bool createGridVertexBuffer(GraphicsDevice& device);
    bool createPipelines(VkDevice device, VkDescriptorSetLayout bindlessTexSetLayout);

    bool     m_initialized          = false;
    bool     m_hasExternalShadowMap = false;
    uint32_t m_width                = kPreviewSize;
    uint32_t m_height               = kPreviewSize;

    VkImage        m_colorImage  = VK_NULL_HANDLE;
    VkDeviceMemory m_colorMemory = VK_NULL_HANDLE;
    VkImageView    m_colorView   = VK_NULL_HANDLE;

    VkImage        m_depthImage  = VK_NULL_HANDLE;
    VkDeviceMemory m_depthMemory = VK_NULL_HANDLE;
    VkImageView    m_depthView   = VK_NULL_HANDLE;

    // 1x1x3 fallback shadow array so Isolated Studio always has a valid descriptor with 0 VUID
    VkImage        m_dummyShadowImage   = VK_NULL_HANDLE;
    VkDeviceMemory m_dummyShadowMemory  = VK_NULL_HANDLE;
    VkImageView    m_dummyShadowView    = VK_NULL_HANDLE;
    VkSampler      m_dummyShadowSampler = VK_NULL_HANDLE;

    VkSampler       m_sampler     = VK_NULL_HANDLE;
    VkDescriptorSet m_imguiTexSet = VK_NULL_HANDLE;

    VkRenderPass  m_renderPass  = VK_NULL_HANDLE;
    VkFramebuffer m_framebuffer = VK_NULL_HANDLE;

    VkDescriptorSetLayout m_boneSetLayout = VK_NULL_HANDLE;
    VkDescriptorPool      m_bonePool      = VK_NULL_HANDLE;
    std::array<VkDescriptorSet, kMaxFramesInFlight> m_boneSets    = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkBuffer,        kMaxFramesInFlight> m_boneBufs    = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory,  kMaxFramesInFlight> m_boneMems    = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*,           kMaxFramesInFlight> m_boneMapped  = { nullptr, nullptr };

    std::array<VkBuffer,        kMaxFramesInFlight> m_sceneUboBufs    = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory,  kMaxFramesInFlight> m_sceneUboMems    = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*,           kMaxFramesInFlight> m_sceneUboMapped  = { nullptr, nullptr };

    std::array<VkBuffer,        kMaxFramesInFlight> m_modelBufs   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory,  kMaxFramesInFlight> m_modelMems   = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*,           kMaxFramesInFlight> m_modelMapped = { nullptr, nullptr };

    VkBuffer       m_gridVB     = VK_NULL_HANDLE;
    VkDeviceMemory m_gridVBMem  = VK_NULL_HANDLE;

    VkPipelineLayout m_pipelineLayout      = VK_NULL_HANDLE;
    VkPipeline       m_modelPipelineBack   = VK_NULL_HANDLE;
    VkPipeline       m_modelPipelineDouble = VK_NULL_HANDLE;
    VkPipeline       m_gridPipeline        = VK_NULL_HANDLE;
    VkPipeline       m_skyPipeline         = VK_NULL_HANDLE;

    uint32_t m_lastDrawCount       = 0;
    uint32_t m_lastSkinnedActors   = 0;
    uint32_t m_totalRenderedFrames = 0;
};

} // namespace Cogent::Renderer
