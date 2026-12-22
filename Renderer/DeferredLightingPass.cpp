#include "DeferredLightingPass.hpp"
#include <stdexcept>
#include <array>
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"

DeferredLightingPass::DeferredLightingPass(GraphicsDevice& device, VkRenderPass renderPass, VkExtent2D extent)
    : device(device), renderPass(renderPass), extent(extent) {
    // init is called explicitly with layout
}

DeferredLightingPass::~DeferredLightingPass() {
    // [OLD BUG] Leaked sampler and crashed if device was already destroyed:
    // vkDestroyPipeline(device.getDevice(), pipeline, nullptr);
    // vkDestroyPipelineLayout(device.getDevice(), pipelineLayout, nullptr);
    // vkDestroyDescriptorPool(device.getDevice(), descriptorPool, nullptr);
    // vkDestroyDescriptorSetLayout(device.getDevice(), descriptorSetLayout, nullptr);
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE) return;
    if (sampler != VK_NULL_HANDLE) vkDestroySampler(dev, sampler, nullptr);
    if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(dev, pipeline, nullptr);
    if (pipelineLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, pipelineLayout, nullptr);
    if (descriptorPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, descriptorPool, nullptr);
    if (descriptorSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, descriptorSetLayout, nullptr);
}

void DeferredLightingPass::init(VkDescriptorSetLayout globalLayout, VkDescriptorSetLayout clusterLayout) {
    this->globalSetLayout = globalLayout; 
    this->clusterSetLayout = clusterLayout;
    createDescriptorSetLayout();
    createPipeline(renderPass);
    createDescriptorPool();
}

void DeferredLightingPass::createDescriptorSetLayout() {
    // [OLD BUG] Only 6 bindings (no ShadowMap or ShadowUBO, and binding 4 was unused Depth):
    // std::array<VkDescriptorSetLayoutBinding, 6> bindings{};
    // [OLD CODE] 8 bindings before Phase C RT Reflection:
    // std::array<VkDescriptorSetLayoutBinding, 8> bindings{};
    // [OLD CODE] 9 bindings before Fix-09 Local Light Shadow Array:
    // std::array<VkDescriptorSetLayoutBinding, 9> bindings{};
    // [OLD CODE] 10 bindings before Fix-60 Volumetric Fog 3D + VolumetricAtmoUBO:
    // std::array<VkDescriptorSetLayoutBinding, 10> bindings{};
    // [OLD CODE] 13 bindings before Fix-72 Progressive Path Tracer display sampler:
    // std::array<VkDescriptorSetLayoutBinding, 13> bindings{};
    // Bindings: 0..6=GBuf/SSS/SSAO/CSM, 7=ShadowUBO, 8=RT Refl, 9=LocalShadow, 10=VolFog3D, 11=VolAtmoUBO, 12=RadianceGI, 13=PathTrace
    std::array<VkDescriptorSetLayoutBinding, 14> bindings{};
    for (uint32_t i = 0; i < 7; ++i) {
        bindings[i].binding = i;
        bindings[i].descriptorCount = 1;
        bindings[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        bindings[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    bindings[7].binding = 7;
    bindings[7].descriptorCount = 1;
    bindings[7].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[7].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[8].binding = 8;
    bindings[8].descriptorCount = 1;
    bindings[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[8].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[9].binding = 9;
    bindings[9].descriptorCount = 1;
    bindings[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[9].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[10].binding = 10;
    bindings[10].descriptorCount = 1;
    bindings[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[10].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[11].binding = 11;
    bindings[11].descriptorCount = 1;
    bindings[11].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    bindings[11].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[12].binding = 12;
    bindings[12].descriptorCount = 1;
    bindings[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[12].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[13].binding = 13;
    bindings[13].descriptorCount = 1;
    bindings[13].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[13].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings = bindings.data();

    if (vkCreateDescriptorSetLayout(device.getDevice(), &layoutInfo, nullptr, &descriptorSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Lighting Descriptor Set Layout!");
    }
}

void DeferredLightingPass::createDescriptorPool() {
    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    // [OLD CODE] poolSizes[0].descriptorCount = 11 * MAX_FRAMES;
    poolSizes[0].descriptorCount = 12 * MAX_FRAMES;
    poolSizes[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    // [OLD CODE] poolSizes[1].descriptorCount = 1 * MAX_FRAMES;
    poolSizes[1].descriptorCount = 2 * MAX_FRAMES;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = MAX_FRAMES;

    if (vkCreateDescriptorPool(device.getDevice(), &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Lighting Descriptor Pool!");
    }
}

void DeferredLightingPass::updateDescriptorSets(const GBuffer& gbuffer, VkImageView ssaoMask,
                                                VkImageView sssMask,
                                                VkImageView shadowMapView, VkSampler shadowSampler,
                                                VkBuffer shadowUbo0, VkBuffer shadowUbo1,
                                                VkImageView rtReflectionView,
                                                VkSampler rtReflectionSampler,
                                                VkImageView localShadowMapView,
                                                VkImageView volFogView,
                                                VkSampler volFogSampler,
                                                VkBuffer volUbo0,
                                                VkBuffer volUbo1,
                                                VkImageView radianceGiView,
                                                VkSampler radianceGiSampler,
                                                VkImageView pathTraceView,
                                                VkSampler pathTraceSampler) {
    if (descriptorSets[0] == VK_NULL_HANDLE) {
        std::array<VkDescriptorSetLayout, MAX_FRAMES> layouts = { descriptorSetLayout, descriptorSetLayout };
        VkDescriptorSetAllocateInfo allocInfo{};
        allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocInfo.descriptorPool = descriptorPool;
        allocInfo.descriptorSetCount = MAX_FRAMES;
        allocInfo.pSetLayouts = layouts.data();

        if (vkAllocateDescriptorSets(device.getDevice(), &allocInfo, descriptorSets) != VK_SUCCESS) {
            throw std::runtime_error("Failed to allocate Lighting Descriptor Sets!");
        }
    }

    if (sampler == VK_NULL_HANDLE) {
        VkSamplerCreateInfo samplerInfo{};
        samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        samplerInfo.magFilter = VK_FILTER_NEAREST;
        samplerInfo.minFilter = VK_FILTER_NEAREST;
        samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        samplerInfo.maxAnisotropy = 1.0f;
        samplerInfo.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
        
        if (vkCreateSampler(device.getDevice(), &samplerInfo, nullptr, &sampler) != VK_SUCCESS) {
             throw std::runtime_error("Failed to create Lighting Sampler!");
        }
    }

    // [OLD CODE] std::array<VkDescriptorImageInfo, 11> imageInfos{};
    std::array<VkDescriptorImageInfo, 12> imageInfos{};
    imageInfos[0] = { sampler, gbuffer.getPositionImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[1] = { sampler, gbuffer.getNormalImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[2] = { sampler, gbuffer.getAlbedoImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[3] = { sampler, gbuffer.getMaterialImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[4] = { sampler, sssMask, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[5] = { sampler, ssaoMask, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    imageInfos[6] = { shadowSampler, shadowMapView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL };
    imageInfos[7] = {
        (rtReflectionSampler != VK_NULL_HANDLE) ? rtReflectionSampler : sampler,
        (rtReflectionView    != VK_NULL_HANDLE) ? rtReflectionView    : ssaoMask,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
    };
    imageInfos[8] = {
        shadowSampler,
        (localShadowMapView != VK_NULL_HANDLE) ? localShadowMapView : shadowMapView,
        VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL
    };
    imageInfos[9] = {
        (volFogSampler != VK_NULL_HANDLE) ? volFogSampler : sampler,
        (volFogView    != VK_NULL_HANDLE) ? volFogView    : ssaoMask,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
    };
    imageInfos[10] = {
        (radianceGiSampler != VK_NULL_HANDLE) ? radianceGiSampler : sampler,
        (radianceGiView    != VK_NULL_HANDLE) ? radianceGiView    : ssaoMask,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
    };
    imageInfos[11] = {
        (pathTraceSampler != VK_NULL_HANDLE) ? pathTraceSampler : sampler,
        (pathTraceView    != VK_NULL_HANDLE) ? pathTraceView    : ssaoMask,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
    };

    VkBuffer shadowUbos[MAX_FRAMES] = { shadowUbo0, shadowUbo1 };
    VkBuffer volUbos[MAX_FRAMES]    = {
        (volUbo0 != VK_NULL_HANDLE) ? volUbo0 : shadowUbo0,
        (volUbo1 != VK_NULL_HANDLE) ? volUbo1 : shadowUbo1
    };
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkDescriptorBufferInfo shadowUboInfo{};
        shadowUboInfo.buffer = shadowUbos[f];
        shadowUboInfo.offset = 0;
        shadowUboInfo.range = VK_WHOLE_SIZE;

        VkDescriptorBufferInfo volUboInfo{};
        volUboInfo.buffer = volUbos[f];
        volUboInfo.offset = 0;
        volUboInfo.range = VK_WHOLE_SIZE;

        // [OLD CODE] std::array<VkWriteDescriptorSet, 13> descriptorWrites{};
        std::array<VkWriteDescriptorSet, 14> descriptorWrites{};
        for (uint32_t i = 0; i < 7; ++i) {
            descriptorWrites[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            descriptorWrites[i].dstSet = descriptorSets[f];
            descriptorWrites[i].dstBinding = i;
            descriptorWrites[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            descriptorWrites[i].descriptorCount = 1;
            descriptorWrites[i].pImageInfo = &imageInfos[i];
        }
        descriptorWrites[7].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[7].dstSet = descriptorSets[f];
        descriptorWrites[7].dstBinding = 7;
        descriptorWrites[7].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        descriptorWrites[7].descriptorCount = 1;
        descriptorWrites[7].pBufferInfo = &shadowUboInfo;

        descriptorWrites[8].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[8].dstSet = descriptorSets[f];
        descriptorWrites[8].dstBinding = 8;
        descriptorWrites[8].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[8].descriptorCount = 1;
        descriptorWrites[8].pImageInfo = &imageInfos[7];

        descriptorWrites[9].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[9].dstSet = descriptorSets[f];
        descriptorWrites[9].dstBinding = 9;
        descriptorWrites[9].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[9].descriptorCount = 1;
        descriptorWrites[9].pImageInfo = &imageInfos[8];

        descriptorWrites[10].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[10].dstSet = descriptorSets[f];
        descriptorWrites[10].dstBinding = 10;
        descriptorWrites[10].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[10].descriptorCount = 1;
        descriptorWrites[10].pImageInfo = &imageInfos[9];

        descriptorWrites[11].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[11].dstSet = descriptorSets[f];
        descriptorWrites[11].dstBinding = 11;
        descriptorWrites[11].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        descriptorWrites[11].descriptorCount = 1;
        descriptorWrites[11].pBufferInfo = &volUboInfo;

        descriptorWrites[12].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[12].dstSet = descriptorSets[f];
        descriptorWrites[12].dstBinding = 12;
        descriptorWrites[12].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[12].descriptorCount = 1;
        descriptorWrites[12].pImageInfo = &imageInfos[10];

        descriptorWrites[13].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrites[13].dstSet = descriptorSets[f];
        descriptorWrites[13].dstBinding = 13;
        descriptorWrites[13].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        descriptorWrites[13].descriptorCount = 1;
        descriptorWrites[13].pImageInfo = &imageInfos[11];

        vkUpdateDescriptorSets(device.getDevice(), static_cast<uint32_t>(descriptorWrites.size()), descriptorWrites.data(), 0, nullptr);
    }
}

void DeferredLightingPass::createPipeline(VkRenderPass renderPass) {
    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    
    std::array<VkDescriptorSetLayout, 3> setLayouts = { globalSetLayout, descriptorSetLayout, clusterSetLayout };
    pipelineLayoutInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
    pipelineLayoutInfo.pSetLayouts = setLayouts.data(); 

    VkPushConstantRange atmoRange{};
    atmoRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    atmoRange.offset = 0;
    atmoRange.size = sizeof(AtmospherePushConstant);
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &atmoRange;

    if (vkCreatePipelineLayout(device.getDevice(), &pipelineLayoutInfo, nullptr, &pipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Lighting Pipeline Layout!");
    }

    auto fragCode = EmbeddedShaders::GetShader("lighting.frag.spv");
    std::string err;
    if (!buildPipelineWithFragSpirv(fragCode, pipeline, &err)) {
        throw std::runtime_error("Failed to create Lighting Pipeline: " + err);
    }
    usingCustomShader = false;
}

bool DeferredLightingPass::buildPipelineWithFragSpirv(const std::vector<char>& fragSpirv, VkPipeline& outPipeline, std::string* outError) {
    outPipeline = VK_NULL_HANDLE;
    if (fragSpirv.size() < 20 || (fragSpirv.size() % 4) != 0) {
        if (outError) *outError = "Invalid SPIR-V buffer size.";
        return false;
    }
    uint32_t magic = 0;
    std::memcpy(&magic, fragSpirv.data(), sizeof(magic));
    if (magic != 0x07230203u) {
        if (outError) *outError = "Invalid SPIR-V magic number.";
        return false;
    }

    auto vertCode = EmbeddedShaders::GetShader("lighting.vert.spv");
    if (vertCode.empty()) {
        if (outError) *outError = "Missing embedded lighting.vert.spv.";
        return false;
    }

    VkDevice dev = device.getDevice();
    VkShaderModule vertModule = VulkanUtils::createShaderModule(dev, vertCode);
    VkShaderModule fragModule = VulkanUtils::createShaderModule(dev, fragSpirv);

    VkPipelineShaderStageCreateInfo vertStageInfo{};
    vertStageInfo.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertStageInfo.stage  = VK_SHADER_STAGE_VERTEX_BIT;
    vertStageInfo.module = vertModule;
    vertStageInfo.pName  = "main";

    VkPipelineShaderStageCreateInfo fragStageInfo{};
    fragStageInfo.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragStageInfo.stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragStageInfo.module = fragModule;
    fragStageInfo.pName  = "main";

    VkPipelineShaderStageCreateInfo shaderStages[] = { vertStageInfo, fragStageInfo };

    VkPipelineVertexInputStateCreateInfo vertexInputInfo{};
    vertexInputInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;

    VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
    inputAssembly.sType                  = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    inputAssembly.topology               = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    inputAssembly.primitiveRestartEnable = VK_FALSE;

    VkPipelineViewportStateCreateInfo viewportState{};
    viewportState.sType         = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewportState.viewportCount = 1;
    viewportState.scissorCount  = 1;

    VkPipelineRasterizationStateCreateInfo rasterizer{};
    rasterizer.sType                   = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rasterizer.depthClampEnable        = VK_FALSE;
    rasterizer.rasterizerDiscardEnable = VK_FALSE;
    rasterizer.polygonMode             = VK_POLYGON_MODE_FILL;
    rasterizer.lineWidth               = 1.0f;
    rasterizer.cullMode                = VK_CULL_MODE_NONE;
    rasterizer.frontFace               = VK_FRONT_FACE_COUNTER_CLOCKWISE;

    VkPipelineMultisampleStateCreateInfo multisampling{};
    multisampling.sType                = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    multisampling.sampleShadingEnable  = VK_FALSE;
    multisampling.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    VkPipelineDepthStencilStateCreateInfo depthStencil{};
    depthStencil.sType            = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depthStencil.depthTestEnable  = VK_FALSE;
    depthStencil.depthWriteEnable = VK_FALSE;

    VkPipelineColorBlendAttachmentState colorBlendAttachment{};
    colorBlendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    colorBlendAttachment.blendEnable    = VK_FALSE;

    VkPipelineColorBlendStateCreateInfo colorBlending{};
    colorBlending.sType           = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    colorBlending.logicOpEnable   = VK_FALSE;
    colorBlending.attachmentCount = 1;
    colorBlending.pAttachments    = &colorBlendAttachment;

    std::vector<VkDynamicState> dynamicStates = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR
    };
    VkPipelineDynamicStateCreateInfo dynamicState{};
    dynamicState.sType             = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamicState.dynamicStateCount = static_cast<uint32_t>(dynamicStates.size());
    dynamicState.pDynamicStates    = dynamicStates.data();

    VkGraphicsPipelineCreateInfo pipelineInfo{};
    pipelineInfo.sType               = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipelineInfo.stageCount          = 2;
    pipelineInfo.pStages             = shaderStages;
    pipelineInfo.pVertexInputState   = &vertexInputInfo;
    pipelineInfo.pInputAssemblyState = &inputAssembly;
    pipelineInfo.pViewportState      = &viewportState;
    pipelineInfo.pRasterizationState = &rasterizer;
    pipelineInfo.pMultisampleState   = &multisampling;
    pipelineInfo.pDepthStencilState  = &depthStencil;
    pipelineInfo.pColorBlendState    = &colorBlending;
    pipelineInfo.pDynamicState       = &dynamicState;
    pipelineInfo.layout              = pipelineLayout;
    pipelineInfo.renderPass          = renderPass;
    pipelineInfo.subpass             = 0;

    VkResult r = vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &outPipeline);
    vkDestroyShaderModule(dev, fragModule, nullptr);
    vkDestroyShaderModule(dev, vertModule, nullptr);
    if (r != VK_SUCCESS) {
        outPipeline = VK_NULL_HANDLE;
        if (outError) *outError = "vkCreateGraphicsPipelines failed.";
        return false;
    }
    return true;
}

bool DeferredLightingPass::hotReloadFragmentShader(const std::vector<char>& spirvBytes, std::string* outError) {
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE || pipelineLayout == VK_NULL_HANDLE) {
        if (outError) *outError = "DeferredLightingPass not initialized.";
        return false;
    }
    VkPipeline newPipe = VK_NULL_HANDLE;
    if (!buildPipelineWithFragSpirv(spirvBytes, newPipe, outError)) {
        return false;
    }
    vkDeviceWaitIdle(dev);
    if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(dev, pipeline, nullptr);
    pipeline = newPipe;
    usingCustomShader = true;
    LOG_INFO("DeferredLightingPass [FIX-110]: Hot-reloaded custom fragment shader (" + std::to_string(spirvBytes.size()) + "B SPIR-V).");
    return true;
}

bool DeferredLightingPass::revertToDefaultFragmentShader() {
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE || pipelineLayout == VK_NULL_HANDLE) return false;
    auto fragCode = EmbeddedShaders::GetShader("lighting.frag.spv");
    VkPipeline newPipe = VK_NULL_HANDLE;
    std::string err;
    if (!buildPipelineWithFragSpirv(fragCode, newPipe, &err)) return false;
    vkDeviceWaitIdle(dev);
    if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(dev, pipeline, nullptr);
    pipeline = newPipe;
    usingCustomShader = false;
    LOG_INFO("DeferredLightingPass [FIX-110]: Reverted cleanly to built-in lighting.frag.spv.");
    return true;
}

// [OLD CODE] void DeferredLightingPass::execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex) {
void DeferredLightingPass::execute(VkCommandBuffer cmd, VkDescriptorSet sceneGlobalDescSet, VkDescriptorSet clusterDescSet, uint32_t frameIndex, const AtmospherePushConstant* atmosphere) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
    
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 0, 1, &sceneGlobalDescSet, 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 1, 1, &descriptorSets[frameIndex % MAX_FRAMES], 0, nullptr);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelineLayout, 2, 1, &clusterDescSet, 0, nullptr);

    AtmospherePushConstant defaultAtmo{};
    const AtmospherePushConstant& pc = atmosphere ? *atmosphere : defaultAtmo;
    vkCmdPushConstants(cmd, pipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(AtmospherePushConstant), &pc);
    
    vkCmdDraw(cmd, 3, 1, 0, 0); 
}
