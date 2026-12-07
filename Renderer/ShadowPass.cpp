#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include "ShadowPass.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include <stdexcept>
#include <algorithm>
#include <cmath>
#include <cstring>

ShadowPass::ShadowPass(GraphicsDevice& device, VkDescriptorSetLayout instanceDescLayout)
    : device(device), instanceSetLayout(instanceDescLayout) {
    init();
}

ShadowPass::~ShadowPass() {
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    // [OLD BUG] Destroyed shadowImage BEFORE cascades[i].view & cascades[i].framebuffer!
    // vkDestroyImage(device.getDevice(), shadowImage, nullptr);
    // for (auto& cascade : cascades) {
    //     vkDestroyImageView(device.getDevice(), cascade.view, nullptr);
    //     vkDestroyFramebuffer(device.getDevice(), cascade.framebuffer, nullptr);
    // }
    if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(dev, pipeline, nullptr);
    if (pipelineLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, pipelineLayout, nullptr);

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        if (shadowUboBuffers[f] != VK_NULL_HANDLE) vkDestroyBuffer(dev, shadowUboBuffers[f], nullptr);
        if (shadowUboMemories[f] != VK_NULL_HANDLE) vkFreeMemory(dev, shadowUboMemories[f], nullptr);
    }

    for (auto& cascade : cascades) {
        if (cascade.framebuffer != VK_NULL_HANDLE) vkDestroyFramebuffer(dev, cascade.framebuffer, nullptr);
        if (cascade.view != VK_NULL_HANDLE) vkDestroyImageView(dev, cascade.view, nullptr);
    }

    // [FIX-09] Destroy Local Light Shadow Array resources cleanly before renderPass
    for (int i = 0; i < MAX_LOCAL_SHADOW_LAYERS; ++i) {
        if (localLayerFramebuffers[i] != VK_NULL_HANDLE) vkDestroyFramebuffer(dev, localLayerFramebuffers[i], nullptr);
        if (localLayerViews[i] != VK_NULL_HANDLE) vkDestroyImageView(dev, localLayerViews[i], nullptr);
    }
    if (localShadowImageView != VK_NULL_HANDLE) vkDestroyImageView(dev, localShadowImageView, nullptr);
    if (localShadowImage != VK_NULL_HANDLE) vkDestroyImage(dev, localShadowImage, nullptr);
    if (localShadowMemory != VK_NULL_HANDLE) vkFreeMemory(dev, localShadowMemory, nullptr);

    if (descriptorSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, descriptorSetLayout, nullptr);
    if (sampler != VK_NULL_HANDLE) vkDestroySampler(dev, sampler, nullptr);
    if (shadowImageView != VK_NULL_HANDLE) vkDestroyImageView(dev, shadowImageView, nullptr);
    if (shadowImage != VK_NULL_HANDLE) vkDestroyImage(dev, shadowImage, nullptr);
    if (shadowMemory != VK_NULL_HANDLE) vkFreeMemory(dev, shadowMemory, nullptr);
    if (renderPass != VK_NULL_HANDLE) vkDestroyRenderPass(dev, renderPass, nullptr);
}

void ShadowPass::init() {
    createRenderPass();
    createResources();
    createDescriptorSetLayout();
    createPipeline();
    createUniformBuffers();
}

void ShadowPass::createRenderPass() {
    VkAttachmentDescription attachment{};
    attachment.format = VK_FORMAT_D32_SFLOAT;
    attachment.samples = VK_SAMPLE_COUNT_1_BIT;
    attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    attachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    attachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    attachment.finalLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;

    VkAttachmentReference depthRef{};
    depthRef.attachment = 0;
    depthRef.layout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.pDepthStencilAttachment = &depthRef;

    std::array<VkSubpassDependency, 2> dependencies;
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[0].dstStageMask = VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[0].dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[1].srcAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    createInfo.attachmentCount = 1;
    createInfo.pAttachments = &attachment;
    createInfo.subpassCount = 1;
    createInfo.pSubpasses = &subpass;
    createInfo.dependencyCount = static_cast<uint32_t>(dependencies.size());
    createInfo.pDependencies = dependencies.data();

    if (vkCreateRenderPass(device.getDevice(), &createInfo, nullptr, &renderPass) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Shadow Render Pass!");
    }
}

void ShadowPass::createResources() {
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent.width = SHADOW_MAP_DIM;
    imageInfo.extent.height = SHADOW_MAP_DIM;
    imageInfo.extent.depth = 1;
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = CASCADE_COUNT;
    imageInfo.format = VK_FORMAT_D32_SFLOAT;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    if (vkCreateImage(device.getDevice(), &imageInfo, nullptr, &shadowImage) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Shadow Image!");
    }

    VkMemoryRequirements memReqs;
    vkGetImageMemoryRequirements(device.getDevice(), shadowImage, &memReqs);

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize = memReqs.size;
    allocInfo.memoryTypeIndex = device.findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(device.getDevice(), &allocInfo, nullptr, &shadowMemory) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate Shadow Memory!");
    }

    vkBindImageMemory(device.getDevice(), shadowImage, shadowMemory, 0);

    // Full View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = shadowImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    viewInfo.format = VK_FORMAT_D32_SFLOAT;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = CASCADE_COUNT;

    if (vkCreateImageView(device.getDevice(), &viewInfo, nullptr, &shadowImageView) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Shadow Image View!");
    }

    // Per-Cascade Views & Framebuffers
    for (int i = 0; i < CASCADE_COUNT; ++i) {
        VkImageViewCreateInfo cvInfo = viewInfo;
        cvInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY; // Render to layer? 
        // Actually usually we use 2D view for framebuffer attachment
        cvInfo.viewType = VK_IMAGE_VIEW_TYPE_2D; 
        cvInfo.subresourceRange.baseArrayLayer = i;
        cvInfo.subresourceRange.layerCount = 1;

        if (vkCreateImageView(device.getDevice(), &cvInfo, nullptr, &cascades[i].view) != VK_SUCCESS) {
             throw std::runtime_error("Failed to create Shadow Cascade View!");
        }

        VkFramebufferCreateInfo fbInfo{};
        fbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        fbInfo.renderPass = renderPass;
        fbInfo.attachmentCount = 1;
        fbInfo.pAttachments = &cascades[i].view;
        fbInfo.width = SHADOW_MAP_DIM;
        fbInfo.height = SHADOW_MAP_DIM;
        fbInfo.layers = 1;

        if (vkCreateFramebuffer(device.getDevice(), &fbInfo, nullptr, &cascades[i].framebuffer) != VK_SUCCESS) {
             throw std::runtime_error("Failed to create Shadow Cascade Framebuffer!");
        }
    }

    // Sampler
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    samplerInfo.mipLodBias = 0.0f;
    samplerInfo.maxAnisotropy = 1.0f;
    samplerInfo.minLod = 0.0f;
    samplerInfo.maxLod = 1.0f;
    samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    samplerInfo.compareEnable = VK_TRUE; 
    samplerInfo.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL; // PCF

    vkCreateSampler(device.getDevice(), &samplerInfo, nullptr, &sampler);

    // [FIX-09] Create 16-Layer 512x512 Local Light Depth Array (Point 360° + Spot + Area Shadows)
    {
        VkImageCreateInfo lImgInfo{};
        lImgInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
        lImgInfo.imageType = VK_IMAGE_TYPE_2D;
        lImgInfo.extent.width = LOCAL_SHADOW_DIM;
        lImgInfo.extent.height = LOCAL_SHADOW_DIM;
        lImgInfo.extent.depth = 1;
        lImgInfo.mipLevels = 1;
        lImgInfo.arrayLayers = MAX_LOCAL_SHADOW_LAYERS;
        lImgInfo.format = VK_FORMAT_D32_SFLOAT;
        lImgInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
        lImgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        lImgInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
        lImgInfo.samples = VK_SAMPLE_COUNT_1_BIT;
        lImgInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        if (vkCreateImage(device.getDevice(), &lImgInfo, nullptr, &localShadowImage) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create Local Shadow Array Image!");
        }

        VkMemoryRequirements lMemReqs{};
        vkGetImageMemoryRequirements(device.getDevice(), localShadowImage, &lMemReqs);

        VkMemoryAllocateInfo lAllocInfo{};
        lAllocInfo.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        lAllocInfo.allocationSize = lMemReqs.size;
        lAllocInfo.memoryTypeIndex = device.findMemoryType(lMemReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

        if (vkAllocateMemory(device.getDevice(), &lAllocInfo, nullptr, &localShadowMemory) != VK_SUCCESS) {
            throw std::runtime_error("Failed to allocate Local Shadow Array Memory!");
        }
        vkBindImageMemory(device.getDevice(), localShadowImage, localShadowMemory, 0);

        VkImageViewCreateInfo lViewInfo{};
        lViewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        lViewInfo.image = localShadowImage;
        lViewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
        lViewInfo.format = VK_FORMAT_D32_SFLOAT;
        lViewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        lViewInfo.subresourceRange.baseMipLevel = 0;
        lViewInfo.subresourceRange.levelCount = 1;
        lViewInfo.subresourceRange.baseArrayLayer = 0;
        lViewInfo.subresourceRange.layerCount = MAX_LOCAL_SHADOW_LAYERS;

        if (vkCreateImageView(device.getDevice(), &lViewInfo, nullptr, &localShadowImageView) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create Local Shadow Array View!");
        }

        for (int i = 0; i < MAX_LOCAL_SHADOW_LAYERS; ++i) {
            VkImageViewCreateInfo lvInfo = lViewInfo;
            lvInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            lvInfo.subresourceRange.baseArrayLayer = static_cast<uint32_t>(i);
            lvInfo.subresourceRange.layerCount = 1;
            if (vkCreateImageView(device.getDevice(), &lvInfo, nullptr, &localLayerViews[i]) != VK_SUCCESS) {
                throw std::runtime_error("Failed to create Local Shadow Layer View!");
            }

            VkFramebufferCreateInfo lfbInfo{};
            lfbInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
            lfbInfo.renderPass = renderPass;
            lfbInfo.attachmentCount = 1;
            lfbInfo.pAttachments = &localLayerViews[i];
            lfbInfo.width = LOCAL_SHADOW_DIM;
            lfbInfo.height = LOCAL_SHADOW_DIM;
            lfbInfo.layers = 1;
            if (vkCreateFramebuffer(device.getDevice(), &lfbInfo, nullptr, &localLayerFramebuffers[i]) != VK_SUCCESS) {
                throw std::runtime_error("Failed to create Local Shadow Layer Framebuffer!");
            }
        }

        // One-time init clear/layout transition so ALL 16 local layers start in DEPTH_STENCIL_READ_ONLY_OPTIMAL (depth=1.0 -> 0 VUID!)
        VkCommandBuffer initCmd = device.beginSingleTimeCommands();
        VkClearValue clearOne{};
        clearOne.depthStencil = { 1.0f, 0 };
        for (int i = 0; i < MAX_LOCAL_SHADOW_LAYERS; ++i) {
            VkRenderPassBeginInfo rpInit{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
            rpInit.renderPass = renderPass;
            rpInit.framebuffer = localLayerFramebuffers[i];
            rpInit.renderArea.offset = { 0, 0 };
            rpInit.renderArea.extent = { static_cast<uint32_t>(LOCAL_SHADOW_DIM), static_cast<uint32_t>(LOCAL_SHADOW_DIM) };
            rpInit.clearValueCount = 1;
            rpInit.pClearValues = &clearOne;
            vkCmdBeginRenderPass(initCmd, &rpInit, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdEndRenderPass(initCmd);
        }
        device.endSingleTimeCommands(initCmd);
    }
}

void ShadowPass::createDescriptorSetLayout() {
    VkDescriptorSetLayoutBinding binding{};
    binding.binding = 0;
    binding.descriptorCount = 1;
    binding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    binding.pImmutableSamplers = nullptr;
    binding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    info.bindingCount = 1;
    info.pBindings = &binding;
    
    vkCreateDescriptorSetLayout(device.getDevice(), &info, nullptr, &descriptorSetLayout);
}

void ShadowPass::createPipeline() {
    auto vertCode = EmbeddedShaders::GetShader("shadow.vert.spv");
    VkShaderModule vertModule = VulkanUtils::createShaderModule(device.getDevice(), vertCode);

    VkPipelineShaderStageCreateInfo vertStage{};
    vertStage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStage.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertStage.module = vertModule;
    vertStage.pName = "main";

    auto bindingDesc = Vertex::getBindingDescription();
    auto attrDescs = Vertex::getAttributeDescriptions();

    VkPipelineVertexInputStateCreateInfo vertexInput{};
    vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertexInput.vertexBindingDescriptionCount = 1;
    vertexInput.pVertexBindingDescriptions = &bindingDesc;
    vertexInput.vertexAttributeDescriptionCount = static_cast<uint32_t>(attrDescs.size());
    vertexInput.pVertexAttributeDescriptions = attrDescs.data();

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    // [OLD CODE] rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.depthClampEnable = device.isDepthClampSupported() ? VK_TRUE : VK_FALSE; // [FIX-26] Never clip tall casters behind cascade near plane on zoom!
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE; // Two-sided shadow casters prevent thin-plane leaks
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_TRUE;
    rasterizer.depthBiasConstantFactor = 1.1f;
    rasterizer.depthBiasSlopeFactor = 1.6f;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable = VK_TRUE;
    depthStencil.depthWriteEnable = VK_TRUE;
    depthStencil.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.attachmentCount = 0;

    std::array<VkDynamicState, 2> dynamicStates = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates = dynamicStates.data();

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;
    pcRange.offset = 0;
    pcRange.size = sizeof(glm::mat4);

    VkPipelineLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    if (instanceSetLayout != VK_NULL_HANDLE) {
        layoutInfo.setLayoutCount = 1;
        layoutInfo.pSetLayouts = &instanceSetLayout;
    }
    layoutInfo.pushConstantRangeCount = 1;
    layoutInfo.pPushConstantRanges = &pcRange;

    if (vkCreatePipelineLayout(device.getDevice(), &layoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(device.getDevice(), vertModule, nullptr);
        throw std::runtime_error("Failed to create Shadow Pipeline Layout!");
    }

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount = 1;
    pipelineInfo.pStages = &vertStage;
    pipelineInfo.pVertexInputState = &vertexInput;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState = &multisampling;
    pipelineInfo.pDepthStencilState = &depthStencil;
    pipelineInfo.pColorBlendState = &colorBlending;
    pipelineInfo.pDynamicState = &dynamicState;
    pipelineInfo.layout = pipelineLayout;
    pipelineInfo.renderPass = renderPass;
    pipelineInfo.subpass = 0;

    if (vkCreateGraphicsPipelines(device.getDevice(), VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(device.getDevice(), vertModule, nullptr);
        throw std::runtime_error("Failed to create Shadow Graphics Pipeline!");
    }

    vkDestroyShaderModule(device.getDevice(), vertModule, nullptr);
}

void ShadowPass::createUniformBuffers() {
    VkDevice dev = device.getDevice();
    VkDeviceSize size = sizeof(ShadowUBO);
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkBufferCreateInfo bufInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bufInfo.size = size;
        bufInfo.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bufInfo, nullptr, &shadowUboBuffers[f]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create Shadow UBO buffer!");
        }

        VkMemoryRequirements memReqs{};
        vkGetBufferMemoryRequirements(dev, shadowUboBuffers[f], &memReqs);

        VkMemoryAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        allocInfo.allocationSize = memReqs.size;
        allocInfo.memoryTypeIndex = device.findMemoryType(memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &allocInfo, nullptr, &shadowUboMemories[f]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to allocate Shadow UBO memory!");
        }
        vkBindBufferMemory(dev, shadowUboBuffers[f], shadowUboMemories[f], 0);
        vkMapMemory(dev, shadowUboMemories[f], 0, size, 0, &shadowUboMapped[f]);
    }
}

void ShadowPass::execute(VkCommandBuffer cmd, const std::vector<GameObject>& objects, const std::vector<Model>& meshes) {
    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(SHADOW_MAP_DIM);
    viewport.height = static_cast<float>(SHADOW_MAP_DIM);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = { static_cast<uint32_t>(SHADOW_MAP_DIM), static_cast<uint32_t>(SHADOW_MAP_DIM) };

    VkClearValue clearDepth{};
    clearDepth.depthStencil = { 1.0f, 0 };

    for (int c = 0; c < CASCADE_COUNT; ++c) {
        VkRenderPassBeginInfo rpInfo{};
        rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpInfo.renderPass = renderPass;
        rpInfo.framebuffer = cascades[c].framebuffer;
        rpInfo.renderArea.offset = {0, 0};
        rpInfo.renderArea.extent = { static_cast<uint32_t>(SHADOW_MAP_DIM), static_cast<uint32_t>(SHADOW_MAP_DIM) };
        rpInfo.clearValueCount = 1;
        rpInfo.pClearValues = &clearDepth;

        vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

        for (const auto& obj : objects) {
            if (!obj.visible || !obj.castShadows || obj.isLight) continue;
            if (obj.meshID >= 0 && obj.meshID < static_cast<int>(meshes.size())) {
                glm::mat4 lightSpaceModel = cascades[c].viewProjMatrix * obj.model;
                vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &lightSpaceModel);
                meshes[obj.meshID].draw(cmd);
            }
        }

        vkCmdEndRenderPass(cmd);
    }
}

void ShadowPass::executeInstanced(VkCommandBuffer cmd, VkDescriptorSet instanceDescSet, const std::vector<DrawBatch>& batches, const std::vector<Model>& meshes) {
    VkViewport viewport{};
    viewport.x = 0.0f;
    viewport.y = 0.0f;
    viewport.width = static_cast<float>(SHADOW_MAP_DIM);
    viewport.height = static_cast<float>(SHADOW_MAP_DIM);
    viewport.minDepth = 0.0f;
    viewport.maxDepth = 1.0f;

    VkRect2D scissor{};
    scissor.offset = {0, 0};
    scissor.extent = { static_cast<uint32_t>(SHADOW_MAP_DIM), static_cast<uint32_t>(SHADOW_MAP_DIM) };

    VkClearValue clearDepth{};
    clearDepth.depthStencil = { 1.0f, 0 };

    for (int c = 0; c < CASCADE_COUNT; ++c) {
        VkRenderPassBeginInfo rpInfo{};
        rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        rpInfo.renderPass = renderPass;
        rpInfo.framebuffer = cascades[c].framebuffer;
        rpInfo.renderArea.offset = {0, 0};
        rpInfo.renderArea.extent = { static_cast<uint32_t>(SHADOW_MAP_DIM), static_cast<uint32_t>(SHADOW_MAP_DIM) };
        rpInfo.clearValueCount = 1;
        rpInfo.pClearValues = &clearDepth;

        vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);
        vkCmdSetViewport(cmd, 0, 1, &viewport);
        vkCmdSetScissor(cmd, 0, 1, &scissor);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        if (instanceDescSet != VK_NULL_HANDLE && instanceSetLayout != VK_NULL_HANDLE) {
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &instanceDescSet, 0, nullptr);
        }
        vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &cascades[c].viewProjMatrix);

        for (const auto& batch : batches) {
            if (batch.meshID >= 0 && batch.meshID < static_cast<int>(meshes.size()) && batch.instanceCount > 0) {
                meshes[batch.meshID].drawInstanced(cmd, batch.instanceCount, batch.firstInstance);
            }
        }

        vkCmdEndRenderPass(cmd);
    }

    // [FIX-09] Render Dynamic Local Light Shadow Layers (512x512, Point 6-face 360° + Spot + Area)
    if (activeLocalLayerCount > 0 && !batches.empty()) {
        VkViewport lvp{};
        lvp.x = 0.0f;
        lvp.y = 0.0f;
        lvp.width  = static_cast<float>(LOCAL_SHADOW_DIM);
        lvp.height = static_cast<float>(LOCAL_SHADOW_DIM);
        lvp.minDepth = 0.0f;
        lvp.maxDepth = 1.0f;

        VkRect2D lsc{};
        lsc.offset = { 0, 0 };
        lsc.extent = { static_cast<uint32_t>(LOCAL_SHADOW_DIM), static_cast<uint32_t>(LOCAL_SHADOW_DIM) };

        int layerCount = std::min(activeLocalLayerCount, MAX_LOCAL_SHADOW_LAYERS);
        for (int layer = 0; layer < layerCount; ++layer) {
            VkRenderPassBeginInfo rpInfo{};
            rpInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
            rpInfo.renderPass = renderPass;
            rpInfo.framebuffer = localLayerFramebuffers[layer];
            rpInfo.renderArea.offset = { 0, 0 };
            rpInfo.renderArea.extent = lsc.extent;
            rpInfo.clearValueCount = 1;
            rpInfo.pClearValues = &clearDepth;

            vkCmdBeginRenderPass(cmd, &rpInfo, VK_SUBPASS_CONTENTS_INLINE);
            vkCmdSetViewport(cmd, 0, 1, &lvp);
            vkCmdSetScissor(cmd, 0, 1, &lsc);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            if (instanceDescSet != VK_NULL_HANDLE && instanceSetLayout != VK_NULL_HANDLE) {
                vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &instanceDescSet, 0, nullptr);
            }
            vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(glm::mat4), &localLightVPs[layer]);

            for (const auto& batch : batches) {
                if (batch.meshID >= 0 && batch.meshID < static_cast<int>(meshes.size()) && batch.instanceCount > 0) {
                    meshes[batch.meshID].drawInstanced(cmd, batch.instanceCount, batch.firstInstance);
                }
            }

            vkCmdEndRenderPass(cmd);
        }
    }
}

void ShadowPass::updateCascades(const glm::mat4& cameraView, const glm::mat4& cameraProj, const glm::vec3& lightDir, uint32_t frameIndex) {
    // [FIX-26] Microsoft DirectX / Vulkan Constant-Radius Bounding Sphere CSM Stabilization:
    // 1. Radius is computed purely analytically from (tanHalfFovX, tanHalfFovY, zNearSlice, zFarSlice) ->
    //    100% invariant to camera position, orbit rotation, and zoom movement (ZERO texel swimming!).
    // 2. Cascade center is snapped in pure light-space BEFORE Vulkan Y-flip to integer multiples of worldTexelSize.
    // 3. Generous Z pullback (>= 80m) + hardware depthClampEnable=VK_TRUE prevents shadow caster clipping when zoomed in.

    const float nearClip = 0.1f;
    const float farClip = 100.0f;
    const float clipRange = farClip - nearClip;
    const float ratio = farClip / nearClip;
    const float lambda = 0.82f;

    float splitDepths[CASCADE_COUNT];
    for (int i = 0; i < CASCADE_COUNT; ++i) {
        float p = static_cast<float>(i + 1) / static_cast<float>(CASCADE_COUNT);
        float logSplit = nearClip * std::pow(ratio, p);
        float uniformSplit = nearClip + clipRange * p;
        float d = lambda * logSplit + (1.0f - lambda) * uniformSplit;
        cascades[i].splitDepth = d;
        splitDepths[i] = d;
    }

    const glm::vec3 dir = (glm::length(lightDir) > 1e-4f) ? glm::normalize(lightDir) : glm::vec3(0.3f, 0.3f, -0.9f);
    const glm::vec3 upAxis = (std::abs(dir.z) > 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::mat4 invView = glm::inverse(cameraView);

    // Extract view-space frustum tangents directly from projection matrix (constant across camera movement!)
    const float tanHalfFovX = 1.0f / std::max(std::abs(cameraProj[0][0]), 1e-4f);
    const float tanHalfFovY = 1.0f / std::max(std::abs(cameraProj[1][1]), 1e-4f);

    // Pure light orientation basis (invariant to camera movement for fixed sun direction)
    const glm::mat4 pureLightRot    = glm::lookAt(glm::vec3(0.0f), dir, upAxis);
    const glm::mat4 invPureLightRot = glm::inverse(pureLightRot);

    float texelSizes[CASCADE_COUNT] = { 0.01f, 0.03f, 0.08f };
    float lastSplitDepth = nearClip;

    for (int i = 0; i < CASCADE_COUNT; ++i) {
        const float zNearSlice = lastSplitDepth;
        const float zFarSlice  = splitDepths[i];
        const float centerViewZ = -0.5f * (zNearSlice + zFarSlice);

        // Analytic bounding sphere radius of this view-space frustum slice (100% rotation/zoom invariant!)
        const float dxN = zNearSlice * tanHalfFovX;
        const float dyN = zNearSlice * tanHalfFovY;
        const float dzN = -zNearSlice - centerViewZ;
        const float dxF = zFarSlice  * tanHalfFovX;
        const float dyF = zFarSlice  * tanHalfFovY;
        const float dzF = -zFarSlice  - centerViewZ;
        const float rNear = std::sqrt(dxN * dxN + dyN * dyN + dzN * dzN);
        const float rFar  = std::sqrt(dxF * dxF + dyF * dyF + dzF * dzF);
        float radius = std::ceil(std::max(rNear, rFar) * 4.0f) / 4.0f;
        radius = std::max(radius, 4.0f);

        const float worldTexelSize = (radius * 2.0f) / static_cast<float>(SHADOW_MAP_DIM);
        texelSizes[i] = worldTexelSize;

        // World center of the cascade sphere -> project into pure light space -> snap XY to exact texel grid BEFORE Y-flip!
        const glm::vec3 worldCenter = glm::vec3(invView * glm::vec4(0.0f, 0.0f, centerViewZ, 1.0f));
        glm::vec3 centerLS = glm::vec3(pureLightRot * glm::vec4(worldCenter, 1.0f));
        centerLS.x = std::floor(centerLS.x / worldTexelSize + 0.5f) * worldTexelSize;
        centerLS.y = std::floor(centerLS.y / worldTexelSize + 0.5f) * worldTexelSize;
        const glm::vec3 snappedCenter = glm::vec3(invPureLightRot * glm::vec4(centerLS, 1.0f));

        const float zPullBack = std::max(radius * 3.0f, 80.0f);
        glm::mat4 lightView = glm::lookAt(snappedCenter - dir * zPullBack, snappedCenter, upAxis);
        glm::mat4 lightProj = glm::ortho(-radius, radius, -radius, radius, 0.1f, zPullBack + radius * 2.5f);
        lightProj[1][1] *= -1.0f; // Vulkan Y-flip AFTER texel snapping!

        cascades[i].viewProjMatrix = lightProj * lightView;
        lastSplitDepth = zFarSlice;
    }

    for (int i = 0; i < CASCADE_COUNT; ++i) {
        cachedShadowUbo.cascadeViewProj[i] = cascades[i].viewProjMatrix;
    }
    cachedShadowUbo.cascadeSplits     = glm::vec4(cascades[0].splitDepth, cascades[1].splitDepth, cascades[2].splitDepth, 0.0009f);
    cachedShadowUbo.cascadeTexelSizes = glm::vec4(texelSizes[0], texelSizes[1], texelSizes[2], 0.15f);
    uint32_t f = frameIndex % MAX_FRAMES;
    if (shadowUboMapped[f]) {
        std::memcpy(shadowUboMapped[f], &cachedShadowUbo, sizeof(ShadowUBO));
    }
}

void ShadowPass::updateLocalLights(const std::vector<LocalShadowCasterInput>& casters, bool shadowsEnabled, uint32_t frameIndex) {
    activeLocalLayerCount = 0;
    cachedShadowUbo.localCounts = glm::ivec4(0, 0, shadowsEnabled ? 1 : 0, LOCAL_SHADOW_DIM);

    if (shadowsEnabled && !casters.empty()) {
        // Sort by priority (highest priority = closest/brightest lights get guaranteed shadow slots!)
        std::vector<LocalShadowCasterInput> sorted = casters;
        std::sort(sorted.begin(), sorted.end(), [](const LocalShadowCasterInput& a, const LocalShadowCasterInput& b) {
            return a.priorityScore > b.priorityScore;
        });

        // 6 Z-up cubemap face basis directions matching computeLocalShadow() in lighting.frag
        static const glm::vec3 kFaceDirs[6] = {
            {  1.0f,  0.0f,  0.0f }, // 0: +X
            { -1.0f,  0.0f,  0.0f }, // 1: -X
            {  0.0f,  1.0f,  0.0f }, // 2: +Y
            {  0.0f, -1.0f,  0.0f }, // 3: -Y
            {  0.0f,  0.0f,  1.0f }, // 4: +Z
            {  0.0f,  0.0f, -1.0f }  // 5: -Z
        };
        static const glm::vec3 kFaceUps[6] = {
            {  0.0f,  0.0f,  1.0f }, // +X -> Z up
            {  0.0f,  0.0f,  1.0f }, // -X -> Z up
            {  0.0f,  0.0f,  1.0f }, // +Y -> Z up
            {  0.0f,  0.0f,  1.0f }, // -Y -> Z up
            {  0.0f, -1.0f,  0.0f }, // +Z -> -Y up
            {  0.0f,  1.0f,  0.0f }  // -Z -> +Y up
        };

        int numLocal = 0;
        int usedLayers = 0;

        for (const auto& c : sorted) {
            if (numLocal >= MAX_LOCAL_SHADOW_LIGHTS) break;
            const int needed = (c.lightType == 1) ? 6 : 1; // Point=6 faces (360°), Spot/Area=1 face
            if (usedLayers + needed > MAX_LOCAL_SHADOW_LAYERS) continue;

            const float farPlane = std::max(1.0f, c.range);
            const float nearPlane = std::clamp(farPlane * 0.01f, 0.08f, 0.25f);

            if (c.lightType == 0) {
                // [FIX-26] Secondary Directional Light: 1 texel-snapped orthographic 1024x1024 shadow layer around camera focus!
                glm::vec3 dir = (glm::length(c.direction) > 1e-4f) ? glm::normalize(c.direction) : glm::vec3(0.3f, 0.3f, -0.9f);
                glm::vec3 upAxis = (std::abs(dir.z) > 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
                const float orthoR = 28.0f;
                const float texel = (orthoR * 2.0f) / static_cast<float>(LOCAL_SHADOW_DIM);
                glm::mat4 pureRot = glm::lookAt(glm::vec3(0.0f), dir, upAxis);
                glm::vec3 cLS = glm::vec3(pureRot * glm::vec4(c.position, 1.0f));
                cLS.x = std::floor(cLS.x / texel + 0.5f) * texel;
                cLS.y = std::floor(cLS.y / texel + 0.5f) * texel;
                glm::vec3 snapped = glm::vec3(glm::inverse(pureRot) * glm::vec4(cLS, 1.0f));
                glm::mat4 view = glm::lookAt(snapped - dir * 80.0f, snapped, upAxis);
                glm::mat4 proj = glm::ortho(-orthoR, orthoR, -orthoR, orthoR, 0.1f, 160.0f);
                proj[1][1] *= -1.0f;
                glm::mat4 vp = proj * view;
                localLightVPs[usedLayers] = vp;
                cachedShadowUbo.localLightVP[usedLayers] = vp;
            } else if (c.lightType == 1) {
                glm::mat4 proj = glm::perspective(glm::radians(90.0f), 1.0f, nearPlane, farPlane);
                proj[1][1] *= -1.0f; // Vulkan Y-flip
                for (int face = 0; face < 6; ++face) {
                    glm::mat4 view = glm::lookAt(c.position, c.position + kFaceDirs[face], kFaceUps[face]);
                    glm::mat4 vp = proj * view;
                    localLightVPs[usedLayers + face] = vp;
                    cachedShadowUbo.localLightVP[usedLayers + face] = vp;
                }
            } else {
                glm::vec3 dir = (glm::length(c.direction) > 1e-4f) ? glm::normalize(c.direction) : glm::vec3(0.0f, 0.0f, -1.0f);
                glm::vec3 upAxis = (std::abs(dir.z) > 0.96f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
                float fovDeg = (c.lightType == 2) ? std::clamp(c.outerAngleDeg * 2.05f, 16.0f, 155.0f) : 125.0f;
                glm::vec3 eye = (c.lightType == 3) ? (c.position - dir * 0.25f) : c.position;
                glm::mat4 proj = glm::perspective(glm::radians(fovDeg), 1.0f, nearPlane, farPlane + 0.5f);
                proj[1][1] *= -1.0f; // Vulkan Y-flip
                glm::mat4 view = glm::lookAt(eye, eye + dir, upAxis);
                glm::mat4 vp = proj * view;
                localLightVPs[usedLayers] = vp;
                cachedShadowUbo.localLightVP[usedLayers] = vp;
            }

            cachedShadowUbo.localLightMeta[numLocal] = glm::vec4(c.position, farPlane);
            cachedShadowUbo.localLightInfo[numLocal] = glm::ivec4(usedLayers, needed, static_cast<int>(c.activeLightIndex), c.lightType);
            usedLayers += needed;
            numLocal++;
        }

        activeLocalLayerCount = usedLayers;
        cachedShadowUbo.localCounts = glm::ivec4(numLocal, usedLayers, 1, LOCAL_SHADOW_DIM);
    }

    uint32_t f = frameIndex % MAX_FRAMES;
    if (shadowUboMapped[f]) {
        std::memcpy(shadowUboMapped[f], &cachedShadowUbo, sizeof(ShadowUBO));
    }
}
