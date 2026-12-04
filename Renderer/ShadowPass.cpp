#define GLM_FORCE_RADIANS
#define GLM_FORCE_DEPTH_ZERO_TO_ONE
#include "ShadowPass.hpp"
#include <glm/gtc/matrix_transform.hpp>
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include <stdexcept>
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
    rasterizer.depthClampEnable = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth = 1.0f;
    rasterizer.cullMode = VK_CULL_MODE_NONE; // Two-sided shadow casters prevent thin-plane leaks
    rasterizer.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rasterizer.depthBiasEnable = VK_TRUE;
    rasterizer.depthBiasConstantFactor = 1.5f;
    rasterizer.depthBiasSlopeFactor = 2.0f;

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
}

void ShadowPass::updateCascades(const glm::mat4& cameraView, const glm::mat4& cameraProj, const glm::vec3& lightDir, uint32_t frameIndex) {
    // [OLD BUG] Hardcoded farClip=1000 (Camera is 100), used Y-up (0,1,0) in Z-up engine,
    // passed negative right-handed minZCS/maxZCS directly into glm::ortho, and built lightView 4 redundant times:
    // float farClip = 1000.0f;
    // lightView = glm::lookAt(glm::vec3(0.0f), glm::vec3(0.0f) + glm::normalize(lightDir), glm::vec3(0.0f, 1.0f, 0.0f));
    // glm::mat4 lightProj = glm::ortho(minX, maxX, minY, maxY, minZCS - 100.0f, maxZCS + 100.0f);

    const float nearClip = 0.1f;
    const float farClip = 100.0f;
    const float clipRange = farClip - nearClip;
    const float ratio = farClip / nearClip;
    const float lambda = 0.85f;

    float splitNormalized[CASCADE_COUNT];
    for (int i = 0; i < CASCADE_COUNT; ++i) {
        float p = static_cast<float>(i + 1) / static_cast<float>(CASCADE_COUNT);
        float logSplit = nearClip * std::pow(ratio, p);
        float uniformSplit = nearClip + clipRange * p;
        float d = lambda * logSplit + (1.0f - lambda) * uniformSplit;
        cascades[i].splitDepth = d;
        splitNormalized[i] = (d - nearClip) / clipRange;
    }

    const glm::vec3 dir = glm::normalize(lightDir); // direction light travels
    const glm::vec3 upAxis = (std::abs(dir.z) > 0.99f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(0.0f, 0.0f, 1.0f);
    const glm::mat4 invCam = glm::inverse(cameraProj * cameraView);

    float lastSplitNorm = 0.0f;
    for (int i = 0; i < CASCADE_COUNT; ++i) {
        glm::vec3 frustumCorners[8] = {
            {-1.0f,  1.0f, 0.0f}, { 1.0f,  1.0f, 0.0f}, { 1.0f, -1.0f, 0.0f}, {-1.0f, -1.0f, 0.0f},
            {-1.0f,  1.0f, 1.0f}, { 1.0f,  1.0f, 1.0f}, { 1.0f, -1.0f, 1.0f}, {-1.0f, -1.0f, 1.0f}
        };

        for (int j = 0; j < 8; ++j) {
            glm::vec4 invCorner = invCam * glm::vec4(frustumCorners[j], 1.0f);
            frustumCorners[j] = glm::vec3(invCorner) / invCorner.w;
        }

        for (int j = 0; j < 4; ++j) {
            glm::vec3 ray = frustumCorners[j + 4] - frustumCorners[j];
            glm::vec3 nearCorner = frustumCorners[j] + ray * lastSplitNorm;
            glm::vec3 farCorner  = frustumCorners[j] + ray * splitNormalized[i];
            frustumCorners[j] = nearCorner;
            frustumCorners[j + 4] = farCorner;
        }

        glm::vec3 center(0.0f);
        for (int j = 0; j < 8; ++j) center += frustumCorners[j];
        center /= 8.0f;

        float radius = 0.0f;
        for (int j = 0; j < 8; ++j) {
            radius = std::max(radius, glm::length(frustumCorners[j] - center));
        }
        radius = std::ceil(radius * 16.0f) / 16.0f;

        // Texel snapping in light space to eliminate cascade swimming
        glm::mat4 baseView = glm::lookAt(center - dir * (radius * 2.0f), center, upAxis);
        glm::vec4 originLS = baseView * glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        float texelSize = (radius * 2.0f) / static_cast<float>(SHADOW_MAP_DIM);
        glm::vec2 snappedXY = glm::floor(glm::vec2(originLS.x, originLS.y) / texelSize) * texelSize;
        glm::vec2 offsetXY = snappedXY - glm::vec2(originLS.x, originLS.y);

        glm::mat4 lightProj = glm::ortho(-radius, radius, -radius, radius, 0.1f, radius * 4.0f);
        lightProj[1][1] *= -1.0f; // Vulkan Y-flip
        lightProj[3][0] += offsetXY.x * (2.0f / (radius * 2.0f));
        lightProj[3][1] -= offsetXY.y * (2.0f / (radius * 2.0f));

        cascades[i].viewProjMatrix = lightProj * baseView;
        lastSplitNorm = splitNormalized[i];
    }

    ShadowUBO ubo{};
    for (int i = 0; i < CASCADE_COUNT; ++i) {
        ubo.cascadeViewProj[i] = cascades[i].viewProjMatrix;
    }
    ubo.cascadeSplits = glm::vec4(cascades[0].splitDepth, cascades[1].splitDepth, cascades[2].splitDepth, 0.0015f);
    uint32_t f = frameIndex % MAX_FRAMES;
    if (shadowUboMapped[f]) {
        std::memcpy(shadowUboMapped[f], &ubo, sizeof(ShadowUBO));
    }
}
