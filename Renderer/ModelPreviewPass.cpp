#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "ModelPreviewPass.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"

#include <imgui_impl_vulkan.h>
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <cstring>

namespace Cogent::Renderer {

namespace {
uint32_t FloatToBitsU32(float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    return bits;
}
} // anonymous namespace

bool ModelPreviewPass::init(GraphicsDevice& device, VkDescriptorSetLayout bindlessTexSetLayout,
                            uint32_t width, uint32_t height) {
    if (m_initialized) return true;
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE || bindlessTexSetLayout == VK_NULL_HANDLE) return false;
    m_width  = std::max<uint32_t>(64u, width);
    m_height = std::max<uint32_t>(64u, height);

    if (!createAttachments(device)) return false;
    if (!createRenderPassAndFramebuffer(dev)) return false;
    if (!createBoneResources(device)) return false;
    if (!createGridVertexBuffer(device)) return false;
    if (!createPipelines(dev, bindlessTexSetLayout)) return false;

    // One-time transition of color attachment -> SHADER_READ_ONLY_OPTIMAL so Frame 0 ImGui sampling has 0 VUID!
    VkCommandBuffer cmd = device.beginSingleTimeCommands();
    VulkanUtils::transitionImageLayout(
        cmd, m_colorImage, VK_FORMAT_R8G8B8A8_UNORM,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        0, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    device.endSingleTimeCommands(cmd);

    VkSamplerCreateInfo sampInfo{};
    sampInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampInfo.magFilter    = VK_FILTER_LINEAR;
    sampInfo.minFilter    = VK_FILTER_LINEAR;
    sampInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    sampInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampInfo.maxAnisotropy = 1.0f;
    if (vkCreateSampler(dev, &sampInfo, nullptr, &m_sampler) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to create sampler!");
        cleanup(dev);
        return false;
    }

    m_imguiTexSet = ImGui_ImplVulkan_AddTexture(m_sampler, m_colorView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    m_initialized = true;
    LOG_INFO("ModelPreviewPass [FIX-49/101]: Initialized offscreen " + std::to_string(m_width) + "x" +
             std::to_string(m_height) + " Vulkan render target (3-Point Lit + GPU LBS).");
    return true;
}

bool ModelPreviewPass::createAttachments(GraphicsDevice& device) {
    VkDevice dev = device.getDevice();
    VkPhysicalDevice phys = device.getPhysicalDevice();

    VulkanUtils::createImage(
        dev, phys, m_width, m_height,
        VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        m_colorImage, m_colorMemory);
    m_colorView = VulkanUtils::createImageView(dev, m_colorImage, VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_ASPECT_COLOR_BIT);

    VulkanUtils::createImage(
        dev, phys, m_width, m_height,
        VK_FORMAT_D32_SFLOAT, VK_IMAGE_TILING_OPTIMAL,
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
        VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
        m_depthImage, m_depthMemory);
    m_depthView = VulkanUtils::createImageView(dev, m_depthImage, VK_FORMAT_D32_SFLOAT, VK_IMAGE_ASPECT_DEPTH_BIT);

    return (m_colorView != VK_NULL_HANDLE && m_depthView != VK_NULL_HANDLE);
}

bool ModelPreviewPass::createRenderPassAndFramebuffer(VkDevice dev) {
    VkAttachmentDescription colorAtt{};
    colorAtt.format         = VK_FORMAT_R8G8B8A8_UNORM;
    colorAtt.samples        = VK_SAMPLE_COUNT_1_BIT;
    colorAtt.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAtt.storeOp        = VK_ATTACHMENT_STORE_OP_STORE;
    colorAtt.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAtt.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAtt.finalLayout    = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentDescription depthAtt{};
    depthAtt.format         = VK_FORMAT_D32_SFLOAT;
    depthAtt.samples        = VK_SAMPLE_COUNT_1_BIT;
    depthAtt.loadOp         = VK_ATTACHMENT_LOAD_OP_CLEAR;
    depthAtt.storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    depthAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    depthAtt.initialLayout  = VK_IMAGE_LAYOUT_UNDEFINED;
    depthAtt.finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    std::array<VkAttachmentDescription, 2> attachments = { colorAtt, depthAtt };

    VkAttachmentReference colorRef{ 0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL };
    VkAttachmentReference depthRef{ 1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL };

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount    = 1;
    subpass.pColorAttachments       = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;

    std::array<VkSubpassDependency, 2> deps{};
    // Wait for prior frame's ImGui fragment read before overwriting offscreen color attachment
    deps[0].srcSubpass      = VK_SUBPASS_EXTERNAL;
    deps[0].dstSubpass      = 0;
    deps[0].srcStageMask    = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].dstStageMask    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    deps[0].srcAccessMask   = VK_ACCESS_SHADER_READ_BIT;
    deps[0].dstAccessMask   = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    deps[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    // Make rendered color attachment visible to ImGui fragment shader immediately after pass ends
    deps[1].srcSubpass      = 0;
    deps[1].dstSubpass      = VK_SUBPASS_EXTERNAL;
    deps[1].srcStageMask    = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    deps[1].dstStageMask    = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    deps[1].srcAccessMask   = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    deps[1].dstAccessMask   = VK_ACCESS_SHADER_READ_BIT;
    deps[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo rpInfo{};
    rpInfo.sType           = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    rpInfo.attachmentCount = static_cast<uint32_t>(attachments.size());
    rpInfo.pAttachments    = attachments.data();
    rpInfo.subpassCount    = 1;
    rpInfo.pSubpasses      = &subpass;
    rpInfo.dependencyCount = static_cast<uint32_t>(deps.size());
    rpInfo.pDependencies   = deps.data();

    if (vkCreateRenderPass(dev, &rpInfo, nullptr, &m_renderPass) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to create VkRenderPass!");
        return false;
    }

    std::array<VkImageView, 2> fbViews = { m_colorView, m_depthView };
    VkFramebufferCreateInfo fbInfo{};
    fbInfo.sType           = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    fbInfo.renderPass      = m_renderPass;
    fbInfo.attachmentCount = static_cast<uint32_t>(fbViews.size());
    fbInfo.pAttachments    = fbViews.data();
    fbInfo.width           = m_width;
    fbInfo.height          = m_height;
    fbInfo.layers          = 1;

    if (vkCreateFramebuffer(dev, &fbInfo, nullptr, &m_framebuffer) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to create VkFramebuffer!");
        return false;
    }
    return true;
}

bool ModelPreviewPass::createBoneResources(GraphicsDevice& device) {
    VkDevice dev = device.getDevice();
    VkPhysicalDevice phys = device.getPhysicalDevice();

    VkDescriptorSetLayoutBinding bnd{};
    bnd.binding         = 0;
    bnd.descriptorCount = 1;
    bnd.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bnd.stageFlags      = VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings    = &bnd;
    if (vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &m_boneSetLayout) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to create bone descriptor layout!");
        return false;
    }

    VkDescriptorPoolSize poolSz{};
    poolSz.type            = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSz.descriptorCount = kMaxFramesInFlight;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes    = &poolSz;
    poolInfo.maxSets       = kMaxFramesInFlight;
    if (vkCreateDescriptorPool(dev, &poolInfo, nullptr, &m_bonePool) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to create bone descriptor pool!");
        return false;
    }

    std::array<VkDescriptorSetLayout, kMaxFramesInFlight> layouts;
    layouts.fill(m_boneSetLayout);
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool     = m_bonePool;
    allocInfo.descriptorSetCount = kMaxFramesInFlight;
    allocInfo.pSetLayouts        = layouts.data();
    if (vkAllocateDescriptorSets(dev, &allocInfo, m_boneSets.data()) != VK_SUCCESS) {
        LOG_ERROR("ModelPreviewPass: Failed to allocate bone descriptor sets!");
        return false;
    }

    const VkDeviceSize bufSize = sizeof(glm::mat4) * MAX_SKIN_BONES_PER_ACTOR;
    std::vector<glm::mat4> identityPalette(MAX_SKIN_BONES_PER_ACTOR, glm::mat4(1.0f));

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        VkBufferCreateInfo bInfo{};
        bInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bInfo.size        = bufSize;
        bInfo.usage       = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bInfo, nullptr, &m_boneBufs[i]) != VK_SUCCESS) return false;

        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev, m_boneBufs[i], &req);
        VkMemoryAllocateInfo mInfo{};
        mInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mInfo.allocationSize  = req.size;
        mInfo.memoryTypeIndex = findMemoryType(phys, req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &mInfo, nullptr, &m_boneMems[i]) != VK_SUCCESS) return false;
        vkBindBufferMemory(dev, m_boneBufs[i], m_boneMems[i], 0);
        vkMapMemory(dev, m_boneMems[i], 0, bufSize, 0, &m_boneMapped[i]);
        std::memcpy(m_boneMapped[i], identityPalette.data(), bufSize);

        VkDescriptorBufferInfo dbi{};
        dbi.buffer = m_boneBufs[i];
        dbi.offset = 0;
        dbi.range  = bufSize;
        VkWriteDescriptorSet write{};
        write.sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet          = m_boneSets[i];
        write.dstBinding      = 0;
        write.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.descriptorCount = 1;
        write.pBufferInfo     = &dbi;
        vkUpdateDescriptorSets(dev, 1, &write, 0, nullptr);
    }
    return true;
}

bool ModelPreviewPass::createGridVertexBuffer(GraphicsDevice& device) {
    VkDevice dev = device.getDevice();
    VkPhysicalDevice phys = device.getPhysicalDevice();

    // 6-vertex floor quad [-9, +9] at Z = 0 using standard Vertex struct (0 VUID vertex input match!)
    const float R = 9.0f;
    std::array<Vertex, 6> quad{};
    auto makeV = [](float x, float y) {
        Vertex v{};
        v.pos    = glm::vec3(x, y, 0.0f);
        v.normal = glm::vec3(0.0f, 0.0f, 1.0f);
        v.color  = glm::vec3(1.0f);
        return v;
    };
    quad[0] = makeV(-R, -R); quad[1] = makeV( R, -R); quad[2] = makeV( R,  R);
    quad[3] = makeV(-R, -R); quad[4] = makeV( R,  R); quad[5] = makeV(-R,  R);

    VkDeviceSize sz = sizeof(Vertex) * quad.size();
    VkBufferCreateInfo bInfo{};
    bInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bInfo.size        = sz;
    bInfo.usage       = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
    bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    if (vkCreateBuffer(dev, &bInfo, nullptr, &m_gridVB) != VK_SUCCESS) return false;

    VkMemoryRequirements req{};
    vkGetBufferMemoryRequirements(dev, m_gridVB, &req);
    VkMemoryAllocateInfo mInfo{};
    mInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    mInfo.allocationSize  = req.size;
    mInfo.memoryTypeIndex = findMemoryType(phys, req.memoryTypeBits,
        VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    if (vkAllocateMemory(dev, &mInfo, nullptr, &m_gridVBMem) != VK_SUCCESS) return false;
    vkBindBufferMemory(dev, m_gridVB, m_gridVBMem, 0);

    void* ptr = nullptr;
    vkMapMemory(dev, m_gridVBMem, 0, sz, 0, &ptr);
    std::memcpy(ptr, quad.data(), sz);
    vkUnmapMemory(dev, m_gridVBMem);
    return true;
}

bool ModelPreviewPass::createPipelines(VkDevice dev, VkDescriptorSetLayout bindlessTexSetLayout) {
    auto vertCode = EmbeddedShaders::GetShader("Shaders/preview.vert.spv");
    auto fragCode = EmbeddedShaders::GetShader("Shaders/preview.frag.spv");
    if (vertCode.empty()) vertCode = VulkanUtils::readFile("Shaders/preview.vert.spv");
    if (fragCode.empty()) fragCode = VulkanUtils::readFile("Shaders/preview.frag.spv");
    if (vertCode.empty() || fragCode.empty()) {
        LOG_ERROR("ModelPreviewPass: Missing preview.vert.spv or preview.frag.spv!");
        return false;
    }

    VkShaderModule vertMod = VulkanUtils::createShaderModule(dev, vertCode);
    VkShaderModule fragMod = VulkanUtils::createShaderModule(dev, fragCode);

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName  = "main";
    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName  = "main";

    auto bindingDesc = Vertex::getBindingDescription();
    auto attrDescs   = Vertex::getAttributeDescriptions();
    VkPipelineVertexInputStateCreateInfo viInfo{};
    viInfo.sType                           = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    viInfo.vertexBindingDescriptionCount   = 1;
    viInfo.pVertexBindingDescriptions      = &bindingDesc;
    viInfo.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    viInfo.pVertexAttributeDescriptions    = attrDescs.data();

    VkPipelineInputAssemblyStateCreateInfo iaInfo{};
    iaInfo.sType    = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    iaInfo.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkViewport vp{ 0.0f, 0.0f, static_cast<float>(m_width), static_cast<float>(m_height), 0.0f, 1.0f };
    VkRect2D   sc{ { 0, 0 }, { m_width, m_height } };
    VkPipelineViewportStateCreateInfo vpInfo{};
    vpInfo.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vpInfo.viewportCount = 1;
    vpInfo.pViewports    = &vp;
    vpInfo.scissorCount  = 1;
    vpInfo.pScissors     = &sc;

    VkPipelineMultisampleStateCreateInfo msInfo{};
    msInfo.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    msInfo.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    std::array<VkDescriptorSetLayout, 2> setLayouts = { m_boneSetLayout, bindlessTexSetLayout };
    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    pcRange.offset     = 0;
    pcRange.size       = sizeof(PreviewPushConstant);

    VkPipelineLayoutCreateInfo plInfo{};
    plInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plInfo.setLayoutCount         = static_cast<uint32_t>(setLayouts.size());
    plInfo.pSetLayouts            = setLayouts.data();
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pcRange;
    if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &m_pipelineLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, vertMod, nullptr);
        vkDestroyShaderModule(dev, fragMod, nullptr);
        return false;
    }

    auto buildPipe = [&](VkCullModeFlags cullMode, bool depthWrite, bool alphaBlend, VkPipeline& outPipe) -> bool {
        VkPipelineRasterizationStateCreateInfo rast{};
        rast.sType       = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        rast.polygonMode = VK_POLYGON_MODE_FILL;
        rast.lineWidth   = 1.0f;
        rast.cullMode    = cullMode;
        rast.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;

        VkPipelineDepthStencilStateCreateInfo ds{};
        ds.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
        ds.depthTestEnable  = VK_TRUE;
        ds.depthWriteEnable = depthWrite ? VK_TRUE : VK_FALSE;
        ds.depthCompareOp   = VK_COMPARE_OP_LESS_OR_EQUAL;

        VkPipelineColorBlendAttachmentState cbAtt{};
        cbAtt.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
        cbAtt.blendEnable         = alphaBlend ? VK_TRUE : VK_FALSE;
        cbAtt.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        cbAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        cbAtt.colorBlendOp        = VK_BLEND_OP_ADD;
        cbAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        cbAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        cbAtt.alphaBlendOp        = VK_BLEND_OP_ADD;

        VkPipelineColorBlendStateCreateInfo cb{};
        cb.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        cb.attachmentCount = 1;
        cb.pAttachments    = &cbAtt;

        VkGraphicsPipelineCreateInfo gp{};
        gp.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        gp.stageCount          = 2;
        gp.pStages             = stages;
        gp.pVertexInputState   = &viInfo;
        gp.pInputAssemblyState = &iaInfo;
        gp.pViewportState      = &vpInfo;
        gp.pRasterizationState = &rast;
        gp.pMultisampleState   = &msInfo;
        gp.pDepthStencilState  = &ds;
        gp.pColorBlendState    = &cb;
        gp.layout              = m_pipelineLayout;
        gp.renderPass          = m_renderPass;
        gp.subpass             = 0;
        return (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &outPipe) == VK_SUCCESS);
    };

    bool ok = buildPipe(VK_CULL_MODE_BACK_BIT, true,  false, m_modelPipelineBack)
           && buildPipe(VK_CULL_MODE_NONE,     true,  false, m_modelPipelineDouble)
           && buildPipe(VK_CULL_MODE_NONE,     false, true,  m_gridPipeline);

    vkDestroyShaderModule(dev, vertMod, nullptr);
    vkDestroyShaderModule(dev, fragMod, nullptr);
    return ok;
}

void ModelPreviewPass::record(
    VkCommandBuffer cmd,
    uint32_t frameIndex,
    const ModelPreviewRequest& req,
    const GameObject* targetActor,
    const std::vector<Model>& meshes,
    const Cogent::Resources::AssetRegistry& assetRegistry,
    VkDescriptorSet bindlessTexSet)
{
    m_lastDrawCount = 0;
    if (!m_initialized || !req.active || bindlessTexSet == VK_NULL_HANDLE) return;

    const uint32_t fi = frameIndex % kMaxFramesInFlight;

    // Upload isolated bone palette for this preview frame (Identity when static or not animating!)
    if (m_boneMapped[fi]) {
        glm::mat4* dst = reinterpret_cast<glm::mat4*>(m_boneMapped[fi]);
        size_t copyCnt = 0;
        if (req.useSkinning && req.skinMatrices && !req.skinMatrices->empty()) {
            copyCnt = std::min<size_t>(req.skinMatrices->size(), MAX_SKIN_BONES_PER_ACTOR);
            std::memcpy(dst, req.skinMatrices->data(), copyCnt * sizeof(glm::mat4));
        }
        for (size_t b = copyCnt; b < MAX_SKIN_BONES_PER_ACTOR; ++b) {
            dst[b] = glm::mat4(1.0f);
        }
    }

    std::array<VkClearValue, 2> clears{};
    clears[0].color        = { { 0.075f, 0.086f, 0.110f, 1.0f } }; // Clean dark studio slate backdrop
    clears[1].depthStencil = { 1.0f, 0 };

    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass        = m_renderPass;
    rpBegin.framebuffer       = m_framebuffer;
    rpBegin.renderArea.offset = { 0, 0 };
    rpBegin.renderArea.extent = { m_width, m_height };
    rpBegin.clearValueCount   = static_cast<uint32_t>(clears.size());
    rpBegin.pClearValues      = clears.data();

    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    std::array<VkDescriptorSet, 2> sets = { m_boneSets[fi], bindlessTexSet };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0,
                            static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);

    const glm::mat4 vp = req.projMatrix * req.viewMatrix;

    // 1. Draw ONLY the single selected model placed cleanly at origin (0, 0, modelZOffset)!
    if (req.showMesh && targetActor && targetActor->meshID >= 0 &&
        targetActor->meshID < static_cast<int>(meshes.size()))
    {
        const Model& mdl = meshes[targetActor->meshID];
        const bool skinnedNow = req.useSkinning && mdl.isSkinned();
        const glm::mat4 studioModel = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, req.modelZOffset));
        const glm::mat4 mvp = vp * studioModel;

        const auto& subs = mdl.getSubMeshes();
        if (!subs.empty()) {
            for (size_t si = 0; si < subs.size(); ++si) {
                // [OLD CODE - Fix-45 only checked subMeshVisible]
                // if (si < targetActor->subMeshVisible.size() && !targetActor->subMeshVisible[si]) continue;
                // [FIX-51] Respect BOTH per-SubMesh visibility AND per-instance SubMesh removal!
                if (!targetActor->isSubMeshRenderable(si)) continue;

                const auto& sm = subs[si];
                uint32_t matId = sm.materialID;
                if (si < targetActor->subMeshMaterialOverride.size() && targetActor->subMeshMaterialOverride[si] != 0u) {
                    matId = targetActor->subMeshMaterialOverride[si];
                }
                const auto& ma = assetRegistry.getMaterial(matId);
                uint32_t texSlot    = ma.albedoTexIndex;
                glm::vec4 tint      = (matId != 0u) ? ma.baseColorTint : sm.baseColor;
                float metallic      = sm.metallic;
                float roughness     = sm.roughness;
                uint8_t alphaMode   = (matId != 0u) ? ma.alphaMode     : sm.alphaMode;
                float alphaCutoff   = (matId != 0u) ? ma.alphaCutoff   : sm.alphaCutoff;
                bool doubleSided    = (matId != 0u) ? ma.doubleSided   : sm.doubleSided;

                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  doubleSided ? m_modelPipelineDouble : m_modelPipelineBack);

                PreviewPushConstant pc{};
                pc.mvp         = mvp;
                pc.camPosShade = glm::vec4(req.cameraPos, static_cast<float>(std::clamp(req.shadeMode, 0, 2)));
                pc.baseColor   = tint;
                pc.matParams   = glm::vec4(metallic, roughness, alphaCutoff, skinnedNow ? 1.0f : 0.0f);
                pc.texFlags    = glm::uvec4(texSlot, (alphaMode == 1) ? 1u : 0u, 0u, FloatToBitsU32(req.modelZOffset));

                vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(pc), &pc);
                mdl.drawSubMeshInstanced(cmd, sm.firstIndex, sm.indexCount, 1u, 0u);
            }
            m_lastDrawCount = 1; // Strictly 1 isolated model!
        } else {
            const auto& ma = assetRegistry.getMaterial(targetActor->materialID);
            uint32_t texSlot = ma.albedoTexIndex;
            glm::vec4 tint   = (targetActor->materialID != 0u) ? (targetActor->color * ma.baseColorTint) : targetActor->color;
            bool dblSided    = ma.doubleSided;

            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              dblSided ? m_modelPipelineDouble : m_modelPipelineBack);

            PreviewPushConstant pc{};
            pc.mvp         = mvp;
            pc.camPosShade = glm::vec4(req.cameraPos, static_cast<float>(std::clamp(req.shadeMode, 0, 2)));
            pc.baseColor   = tint;
            pc.matParams   = glm::vec4(targetActor->metallic, targetActor->roughness, 0.5f, skinnedNow ? 1.0f : 0.0f);
            pc.texFlags    = glm::uvec4(texSlot, 0u, 0u, FloatToBitsU32(req.modelZOffset));

            vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(pc), &pc);
            mdl.draw(cmd);
            m_lastDrawCount = 1; // Strictly 1 isolated model!
        }
    }

    // 2. Draw clean procedural Studio Floor Grid (depth-tested against the model, alpha-blended!)
    if (req.showFloorGrid && m_gridVB != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_gridPipeline);
        PreviewPushConstant gpc{};
        gpc.mvp         = vp;
        gpc.camPosShade = glm::vec4(req.cameraPos, 0.0f);
        gpc.texFlags    = glm::uvec4(0u, 0u, 1u, 0u);
        vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(gpc), &gpc);
        VkBuffer vbs[] = { m_gridVB };
        VkDeviceSize offs[] = { 0 };
        vkCmdBindVertexBuffers(cmd, 0, 1, vbs, offs);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);
    ++m_totalRenderedFrames;
}

void ModelPreviewPass::recordScene(
    VkCommandBuffer cmd,
    uint32_t frameIndex,
    const glm::vec3& cameraPos,
    const glm::mat4& viewMatrix,
    const glm::mat4& projMatrix,
    const std::vector<GameObject>& gameObjects,
    const std::vector<Model>& meshes,
    const Cogent::Resources::AssetRegistry& assetRegistry,
    VkDescriptorSet bindlessTexSet,
    bool showFloorGrid)
{
    if (!m_initialized || bindlessTexSet == VK_NULL_HANDLE) return;

    const uint32_t fi = frameIndex % kMaxFramesInFlight;
    if (m_boneMapped[fi]) {
        glm::mat4* dst = reinterpret_cast<glm::mat4*>(m_boneMapped[fi]);
        for (size_t b = 0; b < MAX_SKIN_BONES_PER_ACTOR; ++b) {
            dst[b] = glm::mat4(1.0f);
        }
    }

    std::array<VkClearValue, 2> clears{};
    clears[0].color        = { { 0.085f, 0.115f, 0.165f, 1.0f } }; // Clean sky-tinted PiP backdrop
    clears[1].depthStencil = { 1.0f, 0 };

    VkRenderPassBeginInfo rpBegin{};
    rpBegin.sType             = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    rpBegin.renderPass        = m_renderPass;
    rpBegin.framebuffer       = m_framebuffer;
    rpBegin.renderArea.offset = { 0, 0 };
    rpBegin.renderArea.extent = { m_width, m_height };
    rpBegin.clearValueCount   = static_cast<uint32_t>(clears.size());
    rpBegin.pClearValues      = clears.data();

    vkCmdBeginRenderPass(cmd, &rpBegin, VK_SUBPASS_CONTENTS_INLINE);

    std::array<VkDescriptorSet, 2> sets = { m_boneSets[fi], bindlessTexSet };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_pipelineLayout, 0,
                            static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);

    const glm::mat4 vp = projMatrix * viewMatrix;
    uint32_t drawnActors = 0;

    for (const auto& obj : gameObjects) {
        if (!obj.visible || obj.worldStreamedOut || obj.isLight || obj.hasUIWidget || obj.virtualCamera.enabled) continue;
        if (obj.meshID < 0 || obj.meshID >= static_cast<int>(meshes.size())) continue;

        const Model& mdl = meshes[static_cast<size_t>(obj.meshID)];
        const glm::mat4 mvp = vp * obj.model;
        const auto& subs = mdl.getSubMeshes();
        if (!subs.empty()) {
            for (size_t si = 0; si < subs.size(); ++si) {
                if (!obj.isSubMeshRenderable(si)) continue;
                const auto& sm = subs[si];
                uint32_t matId = sm.materialID;
                if (si < obj.subMeshMaterialOverride.size() && obj.subMeshMaterialOverride[si] != 0u) {
                    matId = obj.subMeshMaterialOverride[si];
                }
                const auto& ma = assetRegistry.getMaterial(matId);
                uint32_t texSlot  = ma.albedoTexIndex;
                glm::vec4 tint    = (matId != 0u) ? ma.baseColorTint : sm.baseColor;
                uint8_t alphaMode = (matId != 0u) ? ma.alphaMode : sm.alphaMode;
                float alphaCut    = (matId != 0u) ? ma.alphaCutoff : sm.alphaCutoff;
                bool doubleSided  = (matId != 0u) ? ma.doubleSided : sm.doubleSided;

                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  doubleSided ? m_modelPipelineDouble : m_modelPipelineBack);
                PreviewPushConstant pc{};
                pc.mvp         = mvp;
                pc.camPosShade = glm::vec4(cameraPos, 2.0f); // Textured PBR
                pc.baseColor   = tint;
                pc.matParams   = glm::vec4(sm.metallic, sm.roughness, alphaCut, 0.0f);
                pc.texFlags    = glm::uvec4(texSlot, (alphaMode == 1) ? 1u : 0u, 0u, 0u);
                vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                   0, sizeof(pc), &pc);
                mdl.drawSubMeshInstanced(cmd, sm.firstIndex, sm.indexCount, 1u, 0u);
            }
            ++drawnActors;
        } else {
            const auto& ma = assetRegistry.getMaterial(obj.materialID);
            uint32_t texSlot = ma.albedoTexIndex;
            glm::vec4 tint   = (obj.materialID != 0u) ? (obj.color * ma.baseColorTint) : obj.color;
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              ma.doubleSided ? m_modelPipelineDouble : m_modelPipelineBack);
            PreviewPushConstant pc{};
            pc.mvp         = mvp;
            pc.camPosShade = glm::vec4(cameraPos, 2.0f);
            pc.baseColor   = tint;
            pc.matParams   = glm::vec4(obj.metallic, obj.roughness, 0.5f, 0.0f);
            pc.texFlags    = glm::uvec4(texSlot, 0u, 0u, 0u);
            vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof(pc), &pc);
            mdl.draw(cmd);
            ++drawnActors;
        }
    }

    if (showFloorGrid && m_gridVB != VK_NULL_HANDLE) {
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_gridPipeline);
        PreviewPushConstant gpc{};
        gpc.mvp         = vp;
        gpc.camPosShade = glm::vec4(cameraPos, 0.0f);
        gpc.texFlags    = glm::uvec4(0u, 0u, 1u, 0u);
        vkCmdPushConstants(cmd, m_pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                           0, sizeof(gpc), &gpc);
        VkBuffer vbs[] = { m_gridVB };
        VkDeviceSize offs[] = { 0 };
        vkCmdBindVertexBuffers(cmd, 0, 1, vbs, offs);
        vkCmdDraw(cmd, 6, 1, 0, 0);
    }

    vkCmdEndRenderPass(cmd);
    m_lastDrawCount = drawnActors;
    ++m_totalRenderedFrames;
}

void ModelPreviewPass::cleanup(VkDevice dev) {
    if (dev == VK_NULL_HANDLE) return;

    if (m_imguiTexSet != VK_NULL_HANDLE) {
        ImGui_ImplVulkan_RemoveTexture(m_imguiTexSet);
        m_imguiTexSet = VK_NULL_HANDLE;
    }
    if (m_sampler != VK_NULL_HANDLE)             { vkDestroySampler(dev, m_sampler, nullptr);             m_sampler = VK_NULL_HANDLE; }
    if (m_modelPipelineBack != VK_NULL_HANDLE)   { vkDestroyPipeline(dev, m_modelPipelineBack, nullptr);  m_modelPipelineBack = VK_NULL_HANDLE; }
    if (m_modelPipelineDouble != VK_NULL_HANDLE) { vkDestroyPipeline(dev, m_modelPipelineDouble, nullptr);m_modelPipelineDouble = VK_NULL_HANDLE; }
    if (m_gridPipeline != VK_NULL_HANDLE)        { vkDestroyPipeline(dev, m_gridPipeline, nullptr);       m_gridPipeline = VK_NULL_HANDLE; }
    if (m_pipelineLayout != VK_NULL_HANDLE)      { vkDestroyPipelineLayout(dev, m_pipelineLayout, nullptr); m_pipelineLayout = VK_NULL_HANDLE; }
    if (m_gridVB != VK_NULL_HANDLE)              { vkDestroyBuffer(dev, m_gridVB, nullptr);               m_gridVB = VK_NULL_HANDLE; }
    if (m_gridVBMem != VK_NULL_HANDLE)           { vkFreeMemory(dev, m_gridVBMem, nullptr);               m_gridVBMem = VK_NULL_HANDLE; }

    for (uint32_t i = 0; i < kMaxFramesInFlight; ++i) {
        if (m_boneMapped[i] && m_boneMems[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, m_boneMems[i]);
            m_boneMapped[i] = nullptr;
        }
        if (m_boneBufs[i] != VK_NULL_HANDLE) { vkDestroyBuffer(dev, m_boneBufs[i], nullptr); m_boneBufs[i] = VK_NULL_HANDLE; }
        if (m_boneMems[i] != VK_NULL_HANDLE) { vkFreeMemory(dev, m_boneMems[i], nullptr);    m_boneMems[i] = VK_NULL_HANDLE; }
        m_boneSets[i] = VK_NULL_HANDLE;
    }
    if (m_bonePool != VK_NULL_HANDLE)      { vkDestroyDescriptorPool(dev, m_bonePool, nullptr);           m_bonePool = VK_NULL_HANDLE; }
    if (m_boneSetLayout != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(dev, m_boneSetLayout, nullptr); m_boneSetLayout = VK_NULL_HANDLE; }

    if (m_framebuffer != VK_NULL_HANDLE) { vkDestroyFramebuffer(dev, m_framebuffer, nullptr); m_framebuffer = VK_NULL_HANDLE; }
    if (m_renderPass != VK_NULL_HANDLE)  { vkDestroyRenderPass(dev, m_renderPass, nullptr);   m_renderPass = VK_NULL_HANDLE; }
    if (m_colorView != VK_NULL_HANDLE)   { vkDestroyImageView(dev, m_colorView, nullptr);     m_colorView = VK_NULL_HANDLE; }
    if (m_colorImage != VK_NULL_HANDLE)  { vkDestroyImage(dev, m_colorImage, nullptr);        m_colorImage = VK_NULL_HANDLE; }
    if (m_colorMemory != VK_NULL_HANDLE) { vkFreeMemory(dev, m_colorMemory, nullptr);         m_colorMemory = VK_NULL_HANDLE; }
    if (m_depthView != VK_NULL_HANDLE)   { vkDestroyImageView(dev, m_depthView, nullptr);     m_depthView = VK_NULL_HANDLE; }
    if (m_depthImage != VK_NULL_HANDLE)  { vkDestroyImage(dev, m_depthImage, nullptr);        m_depthImage = VK_NULL_HANDLE; }
    if (m_depthMemory != VK_NULL_HANDLE) { vkFreeMemory(dev, m_depthMemory, nullptr);         m_depthMemory = VK_NULL_HANDLE; }

    m_initialized = false;
}

} // namespace Cogent::Renderer
