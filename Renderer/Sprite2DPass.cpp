#include "Sprite2DPass.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include "../Scene/Tilemap2D.hpp"

#include <algorithm>
#include <stdexcept>

namespace Cogent::Renderer {

Sprite2DPass::Sprite2DPass(GraphicsDevice& device) : m_device(device) {}
Sprite2DPass::~Sprite2DPass() { cleanupAll(); }

glm::vec4 Sprite2DPass::ComputeFlipbookUVRect(int frameIndex, int cols, int rows, bool flipX, bool flipY) {
    int c = (std::max)(1, cols);
    int r = (std::max)(1, rows);
    int total = c * r;
    int f = ((frameIndex % total) + total) % total;
    int col = f % c;
    int row = f / c;

    float du = 1.0f / static_cast<float>(c);
    float dv = 1.0f / static_cast<float>(r);
    float u0 = static_cast<float>(col) * du;
    float u1 = u0 + du;
    float v0 = static_cast<float>(row) * dv;
    float v1 = v0 + dv;

    if (flipX) std::swap(u0, u1);
    if (flipY) std::swap(v0, v1);
    return glm::vec4(u0, v0, u1, v1);
}

void Sprite2DPass::init(
    VkRenderPass          hdrRenderPass,
    VkDescriptorSetLayout cameraSetLayout,
    VkImageView           gbufferDepthView,
    VkImageView           defaultSpriteView,
    VkSampler             sampler
) {
    cleanupAll();
    VkDevice dev = m_device.getDevice();

    // Set 1: binding 0 = GBuffer Depth (analytical 3D occlusion), binding 1 = Sprite Texture
    VkDescriptorSetLayoutBinding bindings[2]{};
    bindings[0].binding         = 0;
    bindings[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[1].binding         = 1;
    bindings[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo dslInfo{};
    dslInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslInfo.bindingCount = 2;
    dslInfo.pBindings    = bindings;
    if (vkCreateDescriptorSetLayout(dev, &dslInfo, nullptr, &m_spriteSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("Sprite2DPass: Failed to create descriptor set layout!");
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 2;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes    = &poolSize;
    poolInfo.maxSets       = 1;
    if (vkCreateDescriptorPool(dev, &poolInfo, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("Sprite2DPass: Failed to create descriptor pool!");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool     = m_descPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts        = &m_spriteSetLayout;
    if (vkAllocateDescriptorSets(dev, &allocInfo, &m_descSet) != VK_SUCCESS) {
        throw std::runtime_error("Sprite2DPass: Failed to allocate descriptor set!");
    }

    updateDescriptors(gbufferDepthView, defaultSpriteView, sampler);
    buildPipeline(hdrRenderPass, cameraSetLayout);

    m_initialized = true;
    LOG_INFO("Sprite2DPass [FIX-64]: Initialized Batched 2D & 2.5D HD-2D Sprite/Flipbook Renderer.");
}

void Sprite2DPass::recreatePipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout) {
    VkDevice dev = m_device.getDevice();
    if (m_pipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(dev, m_pipeline, nullptr);
        m_pipeline = VK_NULL_HANDLE;
    }
    if (m_pipeLayout != VK_NULL_HANDLE) {
        vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr);
        m_pipeLayout = VK_NULL_HANDLE;
    }
    if (m_spriteSetLayout != VK_NULL_HANDLE) {
        buildPipeline(hdrRenderPass, cameraSetLayout);
    }
}

void Sprite2DPass::updateDescriptors(VkImageView gbufferDepthView, VkImageView defaultSpriteView, VkSampler sampler) {
    if (m_descSet == VK_NULL_HANDLE || gbufferDepthView == VK_NULL_HANDLE || defaultSpriteView == VK_NULL_HANDLE) return;

    VkDescriptorImageInfo depthInfo{};
    depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    depthInfo.imageView   = gbufferDepthView;
    depthInfo.sampler     = sampler;

    VkDescriptorImageInfo spriteInfo{};
    spriteInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    spriteInfo.imageView   = defaultSpriteView;
    spriteInfo.sampler     = sampler;

    VkWriteDescriptorSet writes[2]{};
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet          = m_descSet;
    writes[0].dstBinding      = 0;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo      = &depthInfo;

    writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet          = m_descSet;
    writes[1].dstBinding      = 1;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].descriptorCount = 1;
    writes[1].pImageInfo      = &spriteInfo;

    vkUpdateDescriptorSets(m_device.getDevice(), 2, writes, 0, nullptr);
}

void Sprite2DPass::buildPipeline(VkRenderPass hdrRenderPass, VkDescriptorSetLayout cameraSetLayout) {
    VkDevice dev = m_device.getDevice();
    auto vertCode = EmbeddedShaders::GetShader("Shaders/sprite2d.vert.spv");
    auto fragCode = EmbeddedShaders::GetShader("Shaders/sprite2d.frag.spv");
    if (vertCode.empty() || fragCode.empty()) {
        throw std::runtime_error("Sprite2DPass: Missing embedded sprite2d.vert/frag SPIR-V!");
    }

    auto makeMod = [&](const std::vector<char>& code) -> VkShaderModule {
        VkShaderModuleCreateInfo ci{};
        ci.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = code.size();
        ci.pCode    = reinterpret_cast<const uint32_t*>(code.data());
        VkShaderModule m = VK_NULL_HANDLE;
        if (vkCreateShaderModule(dev, &ci, nullptr, &m) != VK_SUCCESS) {
            throw std::runtime_error("Sprite2DPass: Failed to create shader module!");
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

    VkPipelineColorBlendAttachmentState cba{};
    cba.blendEnable         = VK_TRUE;
    cba.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cba.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cba.colorBlendOp        = VK_BLEND_OP_ADD;
    cba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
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
    pcRange.size       = sizeof(Sprite2DPushConstant);

    VkDescriptorSetLayout layouts[2] = { cameraSetLayout, m_spriteSetLayout };
    VkPipelineLayoutCreateInfo plInfo{};
    plInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plInfo.setLayoutCount         = 2;
    plInfo.pSetLayouts            = layouts;
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pcRange;
    if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, fragMod, nullptr);
        vkDestroyShaderModule(dev, vertMod, nullptr);
        throw std::runtime_error("Sprite2DPass: Failed to create pipeline layout!");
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
        throw std::runtime_error("Sprite2DPass: Failed to create graphics pipeline!");
    }
}

void Sprite2DPass::render(VkCommandBuffer cmd, VkDescriptorSet cameraSet, const std::vector<GameObject>& objects) const {
    if (!m_initialized || m_pipeline == VK_NULL_HANDLE || m_descSet == VK_NULL_HANDLE) return;

    // Collect & sort enabled sprites & 2D tilemaps by sortingLayer (zero cost if none exist!)
    std::vector<const GameObject*> sprites;
    std::vector<const GameObject*> tilemaps;
    for (const auto& obj : objects) {
        if (!obj.visible) continue;
        if (obj.sprite2D.enabled)  sprites.push_back(&obj);
        if (obj.tilemap2D.enabled) tilemaps.push_back(&obj);
    }
    if (sprites.empty() && tilemaps.empty()) return;

    std::stable_sort(sprites.begin(), sprites.end(), [](const GameObject* a, const GameObject* b) {
        return a->sprite2D.sortingLayer < b->sprite2D.sortingLayer;
    });
    std::stable_sort(tilemaps.begin(), tilemaps.end(), [](const GameObject* a, const GameObject* b) {
        return a->tilemap2D.sortingLayer < b->tilemap2D.sortingLayer;
    });

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeline);
    VkDescriptorSet sets[2] = { cameraSet, m_descSet };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipeLayout, 0, 2, sets, 0, nullptr);

    // [FIX-78] Render 2D Tilemaps (Rectangular / Isometric / Hexagonal with 47-Tile Blob Auto-Tiling)
    for (const GameObject* tmObj : tilemaps) {
        const auto& tm = tmObj->tilemap2D;
        if (tm.width <= 0 || tm.height <= 0 || tm.cells.size() < static_cast<size_t>(tm.width * tm.height)) continue;

        glm::vec3 origin(tmObj->model[3]);
        glm::vec3 axisRight = glm::vec3(tmObj->model[0]);
        glm::vec3 axisPlaneUp = tm.flatOnGround ? glm::vec3(tmObj->model[1]) : glm::vec3(tmObj->model[2]);
        const float sx = glm::length(axisRight);
        const float sy = glm::length(axisPlaneUp);
        axisRight   = (sx > 1e-4f) ? (axisRight / sx) : glm::vec3(1.0f, 0.0f, 0.0f);
        axisPlaneUp = (sy > 1e-4f) ? (axisPlaneUp / sy) : (tm.flatOnGround ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f));

        const auto mode = static_cast<Cogent::Scene::TileGridMode>(std::clamp(tm.gridMode, 0, 2));
        const float tw = std::max(0.1f, tm.tileWidth * sx);
        const float th = std::max(0.1f, tm.tileHeight * sy);
        const auto cells = Cogent::Scene::Tilemap2DSystem::EvaluateAllCells(
            tm.cells, tm.width, tm.height, tw, th, mode, tm.matchSameType);

        // Center grid nicely around actor transform origin
        const glm::vec2 centerOff = Cogent::Scene::Tilemap2DSystem::GridToLocal2D(
            tm.width / 2, tm.height / 2, tw, th, mode);

        const float hexScaleW = (mode == Cogent::Scene::TileGridMode::Hexagonal) ? 1.1547005f : 1.0f;
        for (const auto& cell : cells) {
            const glm::vec2 rel = cell.localCenter - centerOff;
            const glm::vec3 worldPos = origin + axisRight * rel.x + axisPlaneUp * rel.y;

            Sprite2DPushConstant pc{};
            pc.posAndWidth    = glm::vec4(worldPos, tw * hexScaleW);
            pc.uvRect         = glm::vec4(0.0f, 0.0f, 1.0f, 1.0f);
            pc.tintColor      = Cogent::Scene::Tilemap2DSystem::GetTilePaletteColor(cell.tileType);
            pc.rightAndHeight = glm::vec4(axisRight, th);
            pc.upAndFlags     = glm::vec4(axisPlaneUp, 0.0f);
            pc.params         = glm::vec4(0.05f, 2.0f + static_cast<float>(tm.gridMode),
                                          static_cast<float>(cell.maskedBits),
                                          static_cast<float>(cell.blobId));

            vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(Sprite2DPushConstant), &pc);
            vkCmdDraw(cmd, 6, 1, 0, 0);
        }
    }

    for (const GameObject* o : sprites) {
        const auto& s = o->sprite2D;
        glm::vec3 pos(o->model[3]);
        glm::vec3 right = glm::vec3(o->model[0]);
        glm::vec3 up    = glm::vec3(o->model[2]);
        float rLen = glm::length(right);
        float uLen = glm::length(up);
        right = (rLen > 1e-4f) ? (right / rLen) : glm::vec3(1.0f, 0.0f, 0.0f);
        up    = (uLen > 1e-4f) ? (up / uLen)    : glm::vec3(0.0f, 0.0f, 1.0f);

        Sprite2DPushConstant pc{};
        pc.posAndWidth    = glm::vec4(pos, s.size.x * rLen);
        pc.uvRect         = ComputeFlipbookUVRect(s.currentFrame, s.flipbookCols, s.flipbookRows, s.flipX, s.flipY);
        pc.tintColor      = s.tint;
        pc.rightAndHeight = glm::vec4(right, s.size.y * uLen);
        pc.upAndFlags     = glm::vec4(up, s.billboard ? 1.0f : 0.0f);
        int totalFrames   = (std::max)(1, s.flipbookCols * s.flipbookRows);
        pc.params         = glm::vec4(s.alphaCutoff, s.texturePath.empty() ? 1.0f : 0.0f,
                                      static_cast<float>(s.currentFrame), static_cast<float>(totalFrames));

        vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(Sprite2DPushConstant), &pc);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }
}

void Sprite2DPass::cleanupAll() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;
    if (m_pipeline != VK_NULL_HANDLE)        { vkDestroyPipeline(dev, m_pipeline, nullptr); m_pipeline = VK_NULL_HANDLE; }
    if (m_pipeLayout != VK_NULL_HANDLE)      { vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr); m_pipeLayout = VK_NULL_HANDLE; }
    if (m_descPool != VK_NULL_HANDLE)        { vkDestroyDescriptorPool(dev, m_descPool, nullptr); m_descPool = VK_NULL_HANDLE; }
    if (m_spriteSetLayout != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(dev, m_spriteSetLayout, nullptr); m_spriteSetLayout = VK_NULL_HANDLE; }
    m_descSet     = VK_NULL_HANDLE;
    m_initialized = false;
}

} // namespace Cogent::Renderer
