#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <vulkan/vulkan.h>
#include <vector>
#include <glm/glm.hpp>
#include "../Core/Types.hpp"
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "Lighting2D.hpp"

namespace Cogent::Renderer {

// ============================================================================
// [FIX-80] GPU 2D VISIBILITY POLYGON LIGHTING PASS (0 MB VRAM, 0 ms when OFF!)
// Renders additive 2D Point/Spot/Global light fans clipped by exact O(E log E)
// Amit Patel Visibility Polygons directly into HDR_Color (0 VUID!)
// ============================================================================

struct Light2DPushConstant {
    glm::vec4 v0AndRadius;     // xyz = light origin, w = radius R
    glm::vec4 v1AndIntensity;  // xyz = poly[i],      w = intensity I0
    glm::vec4 v2AndType;       // xyz = poly[i+1],    w = type (0=Point,1=Spot,2=Global)
    glm::vec4 colorAndCone;    // rgb = light color,  w = cos(spotHalfAngle)
    glm::vec4 spotDirAndPlane; // xyz = spotDir,      w = softFalloff
};
static_assert(sizeof(Light2DPushConstant) == 80, "Light2DPushConstant must fit within 128B limit");

class Lighting2DPass {
public:
    explicit Lighting2DPass(GraphicsDevice& device);
    ~Lighting2DPass();

    Lighting2DPass(const Lighting2DPass&) = delete;
    Lighting2DPass& operator=(const Lighting2DPass&) = delete;

    void init(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout);
    void recreatePipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout);

    // Renders all active 2D lights & updates Fog of War grid (0 ms when disabled or 0 Light2D actors!)
    void render(
        VkCommandBuffer cmd,
        VkDescriptorSet cameraSet,
        const std::vector<GameObject>& objects,
        bool enabled
    );

    bool isInitialized() const { return m_initialized; }
    const FogOfWarGrid2D& getFogOfWar() const { return m_fogOfWar; }
    uint32_t getLastTriangleCount() const { return m_lastTriCount; }

    static bool& GlobalEnabled() {
        static bool s_enabled = true;
        return s_enabled;
    }

private:
    void buildPipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout);
    void cleanupAll();

    GraphicsDevice&  m_device;
    bool             m_initialized  = false;
    VkPipelineLayout m_pipeLayout   = VK_NULL_HANDLE;
    VkPipeline       m_pipeline     = VK_NULL_HANDLE;
    FogOfWarGrid2D   m_fogOfWar{};
    uint32_t         m_lastTriCount = 0;
};

} // namespace Cogent::Renderer
