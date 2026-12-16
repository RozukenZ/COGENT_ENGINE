#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "Lighting2DPass.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Cogent::Renderer {

Lighting2DPass::Lighting2DPass(GraphicsDevice& device) : m_device(device) {
    m_fogOfWar.reset(32, 32, glm::vec2(-16.0f), glm::vec2(16.0f));
}

Lighting2DPass::~Lighting2DPass() {
    cleanupAll();
}

void Lighting2DPass::init(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout) {
    cleanupAll();
    buildPipeline(hdrRenderPass, cameraSetLayout);
    m_initialized = true;
    LOG_INFO("Lighting2DPass [FIX-80]: Initialized 2D Visibility Polygon Lighting & Fog of War (0 MB VRAM).");
}

void Lighting2DPass::recreatePipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout) {
    if (!m_initialized) return;
    VkDevice dev = m_device.getDevice();
    if (m_pipeline != VK_NULL_HANDLE)   { vkDestroyPipeline(dev, m_pipeline, nullptr); m_pipeline = VK_NULL_HANDLE; }
    if (m_pipeLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr); m_pipeLayout = VK_NULL_HANDLE; }
    buildPipeline(hdrRenderPass, cameraSetLayout);
}

void Lighting2DPass::buildPipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout) {
    VkDevice dev = m_device.getDevice();
    auto vertCode = EmbeddedShaders::GetShader("Shaders/light2d.vert.spv");
    auto fragCode = EmbeddedShaders::GetShader("Shaders/light2d.frag.spv");
    if (vertCode.empty() || fragCode.empty()) {
        throw std::runtime_error("Lighting2DPass: Missing embedded light2d.vert/frag SPIR-V!");
    }

    auto makeMod = [&](const std::vector<char>& code) -> VkShaderModule {
        VkShaderModuleCreateInfo ci{};
        ci.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = code.size();
        ci.pCode    = reinterpret_cast<const uint32_t*>(code.data());
        VkShaderModule m = VK_NULL_HANDLE;
        if (vkCreateShaderModule(dev, &ci, nullptr, &m) != VK_SUCCESS) {
            throw std::runtime_error("Lighting2DPass: Failed to create shader module!");
        }
        return m;
    };

    VkShaderModule vertMod = makeMod(vertCode);
    VkShaderModule fragMod = makeMod(fragCode);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName  = "main";
    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName  = "main";

    VkPipelineVertexInputStateCreateInfo vi{};
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo ia{};
    ia.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{};
    vp.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = 1;
    vp.scissorCount  = 1;

    VkPipelineRasterizationStateCreateInfo rs{};
    rs.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode    = VK_CULL_MODE_NONE;
    rs.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{};
    ms.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo ds{};
    ds.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    ds.depthTestEnable  = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;

    // Additive HDR 2D Light Blending!
    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable         = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.colorBlendOp        = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.alphaBlendOp        = VK_BLEND_OP_ADD;
    cba.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                              VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

    VkPipelineColorBlendStateCreateInfo cb{};
    cb.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments    = &cba;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{};
    dyn.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates    = dynStates;

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcRange.offset     = 0;
    pcRange.size       = sizeof(Light2DPushConstant);

    VkPipelineLayoutCreateInfo plInfo{};
    plInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plInfo.setLayoutCount         = 1;
    plInfo.pSetLayouts            = &cameraSetLayout;
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pcRange;
    if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, fragMod, nullptr);
        vkDestroyShaderModule(dev, vertMod, nullptr);
        throw std::runtime_error("Lighting2DPass: Failed to create pipeline layout!");
    }

    VkGraphicsPipelineCreateInfo gpInfo{};
    gpInfo.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    gpInfo.stageCount          = 2;
    gpInfo.pStages             = stages;
    gpInfo.pVertexInputState   = &vi;
    gpInfo.pInputAssemblyState = &ia;
    gpInfo.pViewportState      = &vp;
    gpInfo.pRasterizationState = &rs;
    gpInfo.pMultisampleState   = &ms;
    gpInfo.pDepthStencilState  = &ds;
    gpInfo.pColorBlendState    = &cb;
    gpInfo.pDynamicState       = &dyn;
    gpInfo.layout              = m_pipeLayout;
    gpInfo.renderPass          = hdrRenderPass;
    gpInfo.subpass             = 0;

    VkResult res = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpInfo, nullptr, &m_pipeline);
    vkDestroyShaderModule(dev, fragMod, nullptr);
    vkDestroyShaderModule(dev, vertMod, nullptr);
    if (res != VK_SUCCESS) {
        throw std::runtime_error("Lighting2DPass: Failed to create graphics pipeline!");
    }
}

void Lighting2DPass::render(
    VkCommandBuffer cmd,
    VkDescriptorSet cameraSet,
    const std::vector<GameObject>& objects,
    bool enabled)
{
    m_lastTriCount = 0;
    if (!enabled || !m_initialized || m_pipeline == VK_NULL_HANDLE) return;

    // Collect active 2D lights & 2D shadow caster wall segments (0 cost if no Light2D actors!)
    std::vector<const GameObject*> lights;
    for (const auto& obj : objects) {
        if (obj.visible && obj.light2D.enabled) lights.push_back(&obj);
    }
    if (lights.empty()) return;

    std::vector<Segment2D> occluders;
    for (const auto& obj : objects) {
        if (!obj.visible || !obj.shadowCaster2D.enabled) continue;
        const auto& sc = obj.shadowCaster2D;
        const glm::vec2 center(obj.model[3].x, obj.model[3].y);
        const float sx = std::max(0.05f, glm::length(glm::vec3(obj.model[0])));
        const float sy = std::max(0.05f, glm::length(glm::vec3(obj.model[1])));
        const float angle = std::atan2(obj.model[0].y, obj.model[0].x);
        Lighting2DMath::AppendBoxSegments(occluders, center, sc.halfExtents * glm::vec2(sx, sy), angle);
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeLayout, 0, 1, &cameraSet, 0, nullptr);

    for (const GameObject* lObj : lights) {
        const auto& l = lObj->light2D;
        const glm::vec3 pos(lObj->model[3]);
        const glm::vec2 origin2D(pos.x, pos.y);
        const float zPlane = pos.z + 0.08f; // Slight elevation above 2D ground tilemap to prevent Z-fighting

        auto poly = Lighting2DMath::ComputeVisibilityPolygon(origin2D, l.radius, occluders);
        if (l.enableFogOfWar) {
            m_fogOfWar.updateFromVisibility(poly);
        }

        const size_t n = poly.vertices.size();
        if (n < 3u) continue;

        const float spotRad = glm::radians(l.spotAngleDeg);
        const glm::vec3 sDir(std::cos(spotRad), std::sin(spotRad), 0.0f);
        const float cosHalf = std::cos(glm::radians(std::clamp(l.spotConeDeg * 0.5f, 5.0f, 89.0f)));

        for (size_t i = 0; i < n; ++i) {
            const glm::vec2& pA = poly.vertices[i];
            const glm::vec2& pB = poly.vertices[(i + 1u) % n];

            Light2DPushConstant pc{};
            pc.v0AndRadius     = glm::vec4(origin2D.x, origin2D.y, zPlane, l.radius);
            pc.v1AndIntensity  = glm::vec4(pA.x, pA.y, zPlane, l.intensity);
            pc.v2AndType       = glm::vec4(pB.x, pB.y, zPlane, static_cast<float>(l.lightType));
            pc.colorAndCone    = glm::vec4(l.color, cosHalf);
            pc.spotDirAndPlane = glm::vec4(sDir, l.softness);

            vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(Light2DPushConstant), &pc);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            ++m_lastTriCount;
        }
    }
}

void Lighting2DPass::cleanupAll() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;
    if (m_pipeline != VK_NULL_HANDLE)   { vkDestroyPipeline(dev, m_pipeline, nullptr); m_pipeline = VK_NULL_HANDLE; }
    if (m_pipeLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr); m_pipeLayout = VK_NULL_HANDLE; }
    m_initialized = false;
}

} // namespace Cogent::Renderer
