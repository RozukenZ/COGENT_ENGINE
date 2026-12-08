#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "VFXSystem.hpp"
#include "../../Core/EmbeddedShaders.hpp"
#include "../../Core/Logger.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace Cogent::Renderer::VFX {

VFXSystem::VFXSystem(GraphicsDevice& dev) : device(dev) {
    applyPreset(VFXPresetId::GoldSparks, false);
    config.enabled = false; // Enabled on demand from VFX Studio, Actor VFX component, Luau VFX.spawn, or --stressvfx
}

VFXSystem::~VFXSystem() {
    cleanup();
}

VkShaderModule VFXSystem::createShaderModule(const std::string& spvPath) {
    std::vector<char> code = EmbeddedShaders::GetShader(spvPath);
    if (code.empty()) {
        throw std::runtime_error("VFXSystem: Missing embedded SPIR-V shader: " + spvPath);
    }
    VkShaderModuleCreateInfo ci{ VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
    ci.codeSize = code.size();
    ci.pCode    = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device.getDevice(), &ci, nullptr, &mod) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to create shader module: " + spvPath);
    }
    return mod;
}

void VFXSystem::init(VkDescriptorSetLayout cameraSetLayout, VkRenderPass hdrRenderPass) {
    if (initialized) return;
    cameraLayout = cameraSetLayout;
    createStorageBuffer();
    createFallbackTexture();
    createDescriptors();
    createComputePipeline();
    createGraphicsPipeline(hdrRenderPass);
    initialized = true;
    needsGpuZeroInit = true;
    LOG_INFO("GPU VFX System initialized (Vulkan Compute + Dual Additive/AlphaBlend Depth-Tested Billboards, capacity: "
        + std::to_string(MAX_VFX_PARTICLES) + " particles, 5.24 MB VRAM).");
}

void VFXSystem::createStorageBuffer() {
    VkBufferCreateInfo bufInfo{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
    bufInfo.size        = static_cast<VkDeviceSize>(MAX_VFX_PARTICLES) * sizeof(GPUParticle);
    bufInfo.usage       = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
    bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    if (vmaCreateBuffer(device.getAllocator(), &bufInfo, &allocInfo, &particleBuffer, &particleAllocation, nullptr) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to allocate 65K GPU Particle SSBO!");
    }
}

void VFXSystem::createFallbackTexture() {
    fallbackTexture = std::make_unique<Texture>();
    fallbackTexture->createSolidColor(
        device.getDevice(),
        device.getPhysicalDevice(),
        device.getCommandPool(),
        device.getGraphicsQueue(),
        255, 255, 255, 255
    );
}

void VFXSystem::updateParticleTextureDescriptor(VkImageView view, VkSampler sampler) {
    if (vfxDescriptorSet == VK_NULL_HANDLE || view == VK_NULL_HANDLE || sampler == VK_NULL_HANDLE) return;
    VkDescriptorImageInfo imgInfo{};
    imgInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imgInfo.imageView   = view;
    imgInfo.sampler     = sampler;

    VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet          = vfxDescriptorSet;
    write.dstBinding      = 1;
    write.descriptorCount = 1;
    write.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo      = &imgInfo;
    vkUpdateDescriptorSets(device.getDevice(), 1, &write, 0, nullptr);
}

void VFXSystem::updateDepthDescriptor(VkImageView depthView, VkSampler sampler) {
    if (!initialized || vfxDescriptorSet == VK_NULL_HANDLE || depthView == VK_NULL_HANDLE || sampler == VK_NULL_HANDLE) return;
    VkDescriptorImageInfo depthInfo{};
    depthInfo.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
    depthInfo.imageView   = depthView;
    depthInfo.sampler     = sampler;

    VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet          = vfxDescriptorSet;
    write.dstBinding      = 2;
    write.descriptorCount = 1;
    write.descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    write.pImageInfo      = &depthInfo;
    vkUpdateDescriptorSets(device.getDevice(), 1, &write, 0, nullptr);
}

bool VFXSystem::loadCustomTexture(const std::string& filepath) {
    if (!initialized || filepath.empty()) return false;
    std::error_code ec;
    if (!std::filesystem::exists(filepath, ec)) {
        LOG_WARN("VFXSystem::loadCustomTexture: File not found: " + filepath);
        return false;
    }

    auto newTex = std::make_unique<Texture>();
    newTex->load(
        device.getDevice(),
        device.getPhysicalDevice(),
        device.getCommandPool(),
        device.getGraphicsQueue(),
        filepath,
        true // sRGB color sprite with preserved RGBA alpha
    );
    if (newTex->isLoadedFromFallback() || newTex->getImageView() == VK_NULL_HANDLE) {
        newTex->cleanup(device.getDevice());
        LOG_WARN("VFXSystem::loadCustomTexture: Failed to decode image: " + filepath);
        return false;
    }

    vkDeviceWaitIdle(device.getDevice());
    if (customTexture) {
        customTexture->cleanup(device.getDevice());
        customTexture.reset();
    }
    customTexture = std::move(newTex);
    loadedTexturePath = filepath;
    config.customTexturePath = filepath;
    updateParticleTextureDescriptor(customTexture->getImageView(), customTexture->getSampler());
    LOG_INFO("VFXSystem: Loaded custom particle image '" + filepath + "' ("
        + std::to_string(customTexture->getWidth()) + "x" + std::to_string(customTexture->getHeight()) + ").");
    return true;
}

void VFXSystem::clearCustomTexture() {
    if (!initialized) {
        loadedTexturePath.clear();
        config.customTexturePath.clear();
        return;
    }
    vkDeviceWaitIdle(device.getDevice());
    if (customTexture) {
        customTexture->cleanup(device.getDevice());
        customTexture.reset();
    }
    loadedTexturePath.clear();
    config.customTexturePath.clear();
    if (fallbackTexture && fallbackTexture->getImageView() != VK_NULL_HANDLE) {
        updateParticleTextureDescriptor(fallbackTexture->getImageView(), fallbackTexture->getSampler());
    }
}

void VFXSystem::createDescriptors() {
    VkDevice dev = device.getDevice();

    // [OLD CODE] Single binding (binding=0 SSBO only)
    // [FIX-35] 3 bindings: 0=ParticleBuffer SSBO, 1=uParticleTex, 2=uSceneDepth
    std::array<VkDescriptorSetLayoutBinding, 3> bindings{};
    bindings[0].binding         = 0;
    bindings[0].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    bindings[0].descriptorCount = 1;
    bindings[0].stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;

    bindings[1].binding         = 1;
    bindings[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[1].descriptorCount = 1;
    bindings[1].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;

    bindings[2].binding         = 2;
    bindings[2].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bindings[2].descriptorCount = 1;
    bindings[2].stageFlags      = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    layoutInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    layoutInfo.pBindings    = bindings.data();
    if (vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &vfxDescriptorLayout) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to create descriptor set layout!");
    }

    std::array<VkDescriptorPoolSize, 2> poolSizes{};
    poolSizes[0].type            = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSizes[0].descriptorCount = 1;
    poolSizes[1].type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSizes[1].descriptorCount = 2;

    VkDescriptorPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes    = poolSizes.data();
    poolInfo.maxSets       = 1;
    if (vkCreateDescriptorPool(dev, &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to create descriptor pool!");
    }

    VkDescriptorSetAllocateInfo allocInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    allocInfo.descriptorPool     = descriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts        = &vfxDescriptorLayout;
    if (vkAllocateDescriptorSets(dev, &allocInfo, &vfxDescriptorSet) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to allocate VFX descriptor set!");
    }

    VkDescriptorBufferInfo bufInfo{};
    bufInfo.buffer = particleBuffer;
    bufInfo.offset = 0;
    bufInfo.range  = static_cast<VkDeviceSize>(MAX_VFX_PARTICLES) * sizeof(GPUParticle);

    VkDescriptorImageInfo fallbackImg{};
    fallbackImg.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    fallbackImg.imageView   = fallbackTexture->getImageView();
    fallbackImg.sampler     = fallbackTexture->getSampler();

    std::array<VkWriteDescriptorSet, 3> writes{};
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet          = vfxDescriptorSet;
    writes[0].dstBinding      = 0;
    writes[0].descriptorCount = 1;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    writes[0].pBufferInfo     = &bufInfo;

    writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet          = vfxDescriptorSet;
    writes[1].dstBinding      = 1;
    writes[1].descriptorCount = 1;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].pImageInfo      = &fallbackImg;

    // Initialize binding=2 with fallback until updateDepthDescriptor() binds GBuffer_Depth
    writes[2].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[2].dstSet          = vfxDescriptorSet;
    writes[2].dstBinding      = 2;
    writes[2].descriptorCount = 1;
    writes[2].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[2].pImageInfo      = &fallbackImg;

    vkUpdateDescriptorSets(dev, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void VFXSystem::createComputePipeline() {
    VkDevice dev = device.getDevice();

    VkPushConstantRange pushRange{};
    pushRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pushRange.offset     = 0;
    pushRange.size       = sizeof(VFXPushConstants);

    VkPipelineLayoutCreateInfo plInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    plInfo.setLayoutCount         = 1;
    plInfo.pSetLayouts            = &vfxDescriptorLayout;
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pushRange;
    if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &computePipelineLayout) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to create compute pipeline layout!");
    }

    VkShaderModule compMod = createShaderModule("Shaders/vfx_update.comp.spv");

    VkPipelineShaderStageCreateInfo stage{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO };
    stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    stage.module = compMod;
    stage.pName  = "main";

    VkComputePipelineCreateInfo cpInfo{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpInfo.stage  = stage;
    cpInfo.layout = computePipelineLayout;

    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpInfo, nullptr, &computePipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, compMod, nullptr);
        throw std::runtime_error("VFXSystem: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, compMod, nullptr);
}

void VFXSystem::createGraphicsPipeline(VkRenderPass hdrRenderPass) {
    VkDevice dev = device.getDevice();

    if (additivePipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(dev, additivePipeline, nullptr);
        additivePipeline = VK_NULL_HANDLE;
    }
    if (alphaBlendPipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(dev, alphaBlendPipeline, nullptr);
        alphaBlendPipeline = VK_NULL_HANDLE;
    }
    if (graphicsPipelineLayout == VK_NULL_HANDLE) {
        std::array<VkDescriptorSetLayout, 2> setLayouts = { cameraLayout, vfxDescriptorLayout };
        VkPushConstantRange gfxPush{};
        gfxPush.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
        gfxPush.offset     = 0;
        gfxPush.size       = sizeof(VFXRenderPushConstants);

        VkPipelineLayoutCreateInfo plInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plInfo.setLayoutCount         = static_cast<uint32_t>(setLayouts.size());
        plInfo.pSetLayouts            = setLayouts.data();
        plInfo.pushConstantRangeCount = 1;
        plInfo.pPushConstantRanges    = &gfxPush;
        if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &graphicsPipelineLayout) != VK_SUCCESS) {
            throw std::runtime_error("VFXSystem: Failed to create graphics pipeline layout!");
        }
    }

    VkShaderModule vertMod = createShaderModule("Shaders/vfx_render.vert.spv");
    VkShaderModule fragMod = createShaderModule("Shaders/vfx_render.frag.spv");

    VkPipelineShaderStageCreateInfo stages[2]{};
    stages[0].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[0].stage  = VK_SHADER_STAGE_VERTEX_BIT;
    stages[0].module = vertMod;
    stages[0].pName  = "main";
    stages[1].sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    stages[1].stage  = VK_SHADER_STAGE_FRAGMENT_BIT;
    stages[1].module = fragMod;
    stages[1].pName  = "main";

    // Procedural billboards from gl_VertexIndex + gl_InstanceIndex (no vertex buffer needed!)
    VkPipelineVertexInputStateCreateInfo vi{ VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };

    VkPipelineInputAssemblyStateCreateInfo ia{ VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

    VkPipelineViewportStateCreateInfo vp{ VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
    vp.viewportCount = 1;
    vp.scissorCount  = 1;

    VkPipelineRasterizationStateCreateInfo rs{ VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode    = VK_CULL_MODE_NONE;
    rs.frontFace   = VK_FRONT_FACE_COUNTER_CLOCKWISE;
    rs.lineWidth   = 1.0f;

    VkPipelineMultisampleStateCreateInfo ms{ VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
    ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

    // HDR render pass has no depth attachment; depth occlusion is performed per-pixel in vfx_render.frag vs GBuffer_Depth!
    VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable  = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates    = dynStates;

    // 1. Additive HDR Blending Pipeline (Fire, Sparks, Magic, Energy -> feeds ACES Bloom automatically!)
    VkPipelineColorBlendAttachmentState cbAdd{};
    cbAdd.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cbAdd.blendEnable         = VK_TRUE;
    cbAdd.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAdd.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAdd.colorBlendOp        = VK_BLEND_OP_ADD;
    cbAdd.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAdd.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cbAdd.alphaBlendOp        = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cbAddState{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbAddState.attachmentCount = 1;
    cbAddState.pAttachments    = &cbAdd;

    // 2. [FIX-35] Alpha Blend Pipeline (Smoke, Dust, Leaves, Custom PNG Sprites!)
    VkPipelineColorBlendAttachmentState cbAlpha{};
    cbAlpha.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cbAlpha.blendEnable         = VK_TRUE;
    cbAlpha.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    cbAlpha.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cbAlpha.colorBlendOp        = VK_BLEND_OP_ADD;
    cbAlpha.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAlpha.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cbAlpha.alphaBlendOp        = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cbAlphaState{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cbAlphaState.attachmentCount = 1;
    cbAlphaState.pAttachments    = &cbAlpha;

    VkGraphicsPipelineCreateInfo gpInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
    gpInfo.stageCount          = 2;
    gpInfo.pStages             = stages;
    gpInfo.pVertexInputState   = &vi;
    gpInfo.pInputAssemblyState = &ia;
    gpInfo.pViewportState      = &vp;
    gpInfo.pRasterizationState = &rs;
    gpInfo.pMultisampleState   = &ms;
    gpInfo.pDepthStencilState  = &ds;
    gpInfo.pColorBlendState    = &cbAddState;
    gpInfo.pDynamicState       = &dyn;
    gpInfo.layout              = graphicsPipelineLayout;
    gpInfo.renderPass          = hdrRenderPass;
    gpInfo.subpass             = 0;

    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpInfo, nullptr, &additivePipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, vertMod, nullptr);
        vkDestroyShaderModule(dev, fragMod, nullptr);
        throw std::runtime_error("VFXSystem: Failed to create HDR Additive billboard graphics pipeline!");
    }

    gpInfo.pColorBlendState = &cbAlphaState;
    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpInfo, nullptr, &alphaBlendPipeline) != VK_SUCCESS) {
        vkDestroyPipeline(dev, additivePipeline, nullptr);
        additivePipeline = VK_NULL_HANDLE;
        vkDestroyShaderModule(dev, vertMod, nullptr);
        vkDestroyShaderModule(dev, fragMod, nullptr);
        throw std::runtime_error("VFXSystem: Failed to create HDR Alpha Blend billboard graphics pipeline!");
    }

    vkDestroyShaderModule(dev, vertMod, nullptr);
    vkDestroyShaderModule(dev, fragMod, nullptr);
}

void VFXSystem::recreateRenderPipeline(VkRenderPass hdrRenderPass) {
    if (!initialized) return;
    createGraphicsPipeline(hdrRenderPass);
}

void VFXSystem::cleanup() {
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    if (additivePipeline != VK_NULL_HANDLE)       { vkDestroyPipeline(dev, additivePipeline, nullptr); additivePipeline = VK_NULL_HANDLE; }
    if (alphaBlendPipeline != VK_NULL_HANDLE)     { vkDestroyPipeline(dev, alphaBlendPipeline, nullptr); alphaBlendPipeline = VK_NULL_HANDLE; }
    if (graphicsPipelineLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, graphicsPipelineLayout, nullptr); graphicsPipelineLayout = VK_NULL_HANDLE; }
    if (computePipeline != VK_NULL_HANDLE)        { vkDestroyPipeline(dev, computePipeline, nullptr); computePipeline = VK_NULL_HANDLE; }
    if (computePipelineLayout != VK_NULL_HANDLE)  { vkDestroyPipelineLayout(dev, computePipelineLayout, nullptr); computePipelineLayout = VK_NULL_HANDLE; }
    if (descriptorPool != VK_NULL_HANDLE)         { vkDestroyDescriptorPool(dev, descriptorPool, nullptr); descriptorPool = VK_NULL_HANDLE; }
    if (vfxDescriptorLayout != VK_NULL_HANDLE)    { vkDestroyDescriptorSetLayout(dev, vfxDescriptorLayout, nullptr); vfxDescriptorLayout = VK_NULL_HANDLE; }
    if (customTexture)                            { customTexture->cleanup(dev); customTexture.reset(); }
    if (fallbackTexture)                          { fallbackTexture->cleanup(dev); fallbackTexture.reset(); }
    loadedTexturePath.clear();
    if (particleBuffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(device.getAllocator(), particleBuffer, particleAllocation);
        particleBuffer     = VK_NULL_HANDLE;
        particleAllocation = VK_NULL_HANDLE;
    }
    initialized = false;
}

void VFXSystem::applyPreset(VFXPresetId preset, bool preserveCount) {
    uint32_t savedCount = config.particleCount;
    bool savedEn = config.enabled;
    int savedAct = config.attachedActorIdx;
    glm::vec3 savedPos = config.emitterPos;

    config.presetId = static_cast<int>(preset);
    switch (preset) {
        case VFXPresetId::GoldSparks:
            config.particleCount  = 12000;
            config.emitterShape   = static_cast<int>(VFXEmitterShape::Sphere);
            config.emitRadius     = 0.30f;
            config.coneAngleDeg   = 28.0f;
            config.boxHeight      = 0.8f;
            config.baseVelocity   = glm::vec3(0.0f, 0.0f, 4.2f);
            config.velocitySpread = 3.0f;
            config.gravityZ       = -6.5f;
            config.drag           = 0.35f;
            config.swirlStrength  = 2.6f;
            config.turbulence     = 1.4f;
            config.floorBounce    = 0.62f;
            config.startSize      = 0.065f;
            config.endSize        = 0.012f;
            config.minLife        = 0.8f;
            config.maxLife        = 2.4f;
            config.colorStart     = glm::vec3(1.00f, 0.90f, 0.44f);
            config.colorMid       = glm::vec3(1.00f, 0.64f, 0.16f);
            config.colorEnd       = glm::vec3(0.95f, 0.32f, 0.06f);
            config.hdrBloomBoost  = 3.4f;
            config.rotationSpeed  = 2.2f;
            config.blendMode      = static_cast<int>(VFXBlendMode::Additive);
            break;

        case VFXPresetId::EmberFire:
            config.particleCount  = 14000;
            config.emitterShape   = static_cast<int>(VFXEmitterShape::Cone);
            config.emitRadius     = 0.55f;
            config.coneAngleDeg   = 22.0f;
            config.boxHeight      = 0.8f;
            config.baseVelocity   = glm::vec3(0.0f, 0.0f, 2.8f);
            config.velocitySpread = 1.1f;
            config.gravityZ       = 1.2f; // Buoyant upward flame
            config.drag           = 0.60f;
            config.swirlStrength  = 0.8f;
            config.turbulence     = 2.6f;
            config.floorBounce    = 0.0f;
            config.startSize      = 0.14f;
            config.endSize        = 0.02f;
            config.minLife        = 0.6f;
            config.maxLife        = 1.8f;
            config.colorStart     = glm::vec3(1.00f, 0.72f, 0.22f);
            config.colorMid       = glm::vec3(1.00f, 0.34f, 0.06f);
            config.colorEnd       = glm::vec3(0.55f, 0.05f, 0.02f);
            config.hdrBloomBoost  = 3.0f;
            config.rotationSpeed  = 1.4f;
            config.blendMode      = static_cast<int>(VFXBlendMode::Additive);
            break;

        case VFXPresetId::ArcanePortal:
            config.particleCount  = 16000;
            config.emitterShape   = static_cast<int>(VFXEmitterShape::Ring);
            config.emitRadius     = 1.35f;
            config.coneAngleDeg   = 25.0f;
            config.boxHeight      = 0.4f;
            config.baseVelocity   = glm::vec3(0.0f, 0.0f, 0.6f);
            config.velocitySpread = 0.8f;
            config.gravityZ       = 0.0f;
            config.drag           = 0.40f;
            config.swirlStrength  = 7.5f;
            config.turbulence     = 1.5f;
            config.floorBounce    = 0.0f;
            config.startSize      = 0.075f;
            config.endSize        = 0.015f;
            config.minLife        = 1.2f;
            config.maxLife        = 3.0f;
            config.colorStart     = glm::vec3(0.32f, 0.88f, 1.00f);
            config.colorMid       = glm::vec3(0.45f, 0.45f, 1.00f);
            config.colorEnd       = glm::vec3(0.76f, 0.18f, 1.00f);
            config.hdrBloomBoost  = 3.6f;
            config.rotationSpeed  = 3.0f;
            config.blendMode      = static_cast<int>(VFXBlendMode::Additive);
            break;

        case VFXPresetId::HeavySmoke:
            config.particleCount  = 6000;
            config.emitterShape   = static_cast<int>(VFXEmitterShape::Cone);
            config.emitRadius     = 0.65f;
            config.coneAngleDeg   = 32.0f;
            config.boxHeight      = 0.6f;
            config.baseVelocity   = glm::vec3(0.25f, 0.0f, 1.4f);
            config.velocitySpread = 0.65f;
            config.gravityZ       = 0.35f;
            config.drag           = 0.85f;
            config.swirlStrength  = 0.3f;
            config.turbulence     = 1.6f;
            config.floorBounce    = 0.0f;
            config.startSize      = 0.18f;
            config.endSize        = 0.55f;
            config.minLife        = 1.8f;
            config.maxLife        = 4.2f;
            config.colorStart     = glm::vec3(0.32f, 0.34f, 0.38f);
            config.colorMid       = glm::vec3(0.20f, 0.21f, 0.24f);
            config.colorEnd       = glm::vec3(0.08f, 0.09f, 0.11f);
            config.hdrBloomBoost  = 0.90f;
            config.rotationSpeed  = 0.65f;
            config.blendMode      = static_cast<int>(VFXBlendMode::AlphaBlend); // [FIX-35] True dark volumetric smoke!
            break;

        case VFXPresetId::CyberSnow:
            config.particleCount  = 20000;
            config.emitterShape   = static_cast<int>(VFXEmitterShape::Box);
            config.emitRadius     = 5.5f;
            config.coneAngleDeg   = 25.0f;
            config.boxHeight      = 3.5f;
            config.baseVelocity   = glm::vec3(0.3f, 0.15f, -1.2f);
            config.velocitySpread = 0.45f;
            config.gravityZ       = -0.5f;
            config.drag           = 0.30f;
            config.swirlStrength  = 0.25f;
            config.turbulence     = 1.2f;
            config.floorBounce    = 0.0f;
            config.startSize      = 0.055f;
            config.endSize        = 0.030f;
            config.minLife        = 2.2f;
            config.maxLife        = 5.0f;
            config.colorStart     = glm::vec3(0.76f, 0.92f, 1.00f);
            config.colorMid       = glm::vec3(0.48f, 0.75f, 1.00f);
            config.colorEnd       = glm::vec3(0.22f, 0.52f, 0.95f);
            config.hdrBloomBoost  = 1.8f;
            config.rotationSpeed  = 1.1f;
            config.blendMode      = static_cast<int>(VFXBlendMode::Additive);
            break;
    }

    if (preserveCount) config.particleCount = savedCount;
    config.enabled          = savedEn;
    config.attachedActorIdx = savedAct;
    config.emitterPos       = savedPos;
}

void VFXSystem::triggerBurst(const std::string& presetName, const glm::vec3& worldPos, uint32_t count) {
    std::string p = presetName;
    for (char& c : p) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (p.find("fire") != std::string::npos || p.find("ember") != std::string::npos) applyPreset(VFXPresetId::EmberFire, false);
    else if (p.find("portal") != std::string::npos || p.find("arcane") != std::string::npos) applyPreset(VFXPresetId::ArcanePortal, false);
    else if (p.find("smoke") != std::string::npos) applyPreset(VFXPresetId::HeavySmoke, false);
    else if (p.find("snow") != std::string::npos) applyPreset(VFXPresetId::CyberSnow, false);
    else applyPreset(VFXPresetId::GoldSparks, false);

    config.emitterPos    = worldPos;
    config.particleCount = std::clamp(count, 256u, MAX_VFX_PARTICLES);
    config.enabled       = true;
    pendingBurst         = true;
}

bool VFXSystem::savePresetToFile(const std::string& filepath) const {
    std::error_code ec;
    std::filesystem::path p(filepath);
    if (p.has_parent_path()) {
        std::filesystem::create_directories(p.parent_path(), ec);
    }
    std::ofstream out(filepath, std::ios::trunc);
    if (!out.is_open()) return false;

    out << "# COGENT Engine Custom VFX Preset (.cvfx v1)\n";
    out << "particleCount=" << config.particleCount << "\n";
    out << "emitterShape=" << config.emitterShape << "\n";
    out << "emitRadius=" << config.emitRadius << "\n";
    out << "coneAngleDeg=" << config.coneAngleDeg << "\n";
    out << "boxHeight=" << config.boxHeight << "\n";
    out << "baseVelocity=" << config.baseVelocity.x << " " << config.baseVelocity.y << " " << config.baseVelocity.z << "\n";
    out << "velocitySpread=" << config.velocitySpread << "\n";
    out << "gravityZ=" << config.gravityZ << "\n";
    out << "drag=" << config.drag << "\n";
    out << "swirlStrength=" << config.swirlStrength << "\n";
    out << "turbulence=" << config.turbulence << "\n";
    out << "floorBounce=" << config.floorBounce << "\n";
    out << "floorZ=" << config.floorZ << "\n";
    out << "startSize=" << config.startSize << "\n";
    out << "endSize=" << config.endSize << "\n";
    out << "minLife=" << config.minLife << "\n";
    out << "maxLife=" << config.maxLife << "\n";
    out << "colorStart=" << config.colorStart.r << " " << config.colorStart.g << " " << config.colorStart.b << "\n";
    out << "colorMid=" << config.colorMid.r << " " << config.colorMid.g << " " << config.colorMid.b << "\n";
    out << "colorEnd=" << config.colorEnd.r << " " << config.colorEnd.g << " " << config.colorEnd.b << "\n";
    out << "hdrBloomBoost=" << config.hdrBloomBoost << "\n";
    out << "rotationSpeed=" << config.rotationSpeed << "\n";
    out << "blendMode=" << config.blendMode << "\n";
    out << "depthTest=" << (config.depthTest ? 1 : 0) << "\n";
    out << "softDepthFade=" << config.softDepthFade << "\n";
    out << "flipbookCols=" << config.flipbookCols << "\n";
    out << "flipbookRows=" << config.flipbookRows << "\n";
    out << "flipbookSpeed=" << config.flipbookSpeed << "\n";
    out << "customTexturePath=" << config.customTexturePath << "\n";
    return out.good();
}

bool VFXSystem::loadPresetFromFile(const std::string& filepath) {
    std::ifstream in(filepath);
    if (!in.is_open()) return false;

    std::string pendingTex;
    std::string line;
    while (std::getline(in, line)) {
        if (line.empty() || line[0] == '#') continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos) continue;
        std::string key = line.substr(0, eq);
        std::string val = line.substr(eq + 1);
        std::istringstream ss(val);

        if      (key == "particleCount")  { uint32_t v = 8192; ss >> v; config.particleCount = std::clamp(v, 256u, MAX_VFX_PARTICLES); }
        else if (key == "emitterShape")   { int v = 0; ss >> v; config.emitterShape = std::clamp(v, 0, 4); }
        else if (key == "emitRadius")     { ss >> config.emitRadius; }
        else if (key == "coneAngleDeg")   { ss >> config.coneAngleDeg; }
        else if (key == "boxHeight")      { ss >> config.boxHeight; }
        else if (key == "baseVelocity")   { ss >> config.baseVelocity.x >> config.baseVelocity.y >> config.baseVelocity.z; }
        else if (key == "velocitySpread") { ss >> config.velocitySpread; }
        else if (key == "gravityZ")       { ss >> config.gravityZ; }
        else if (key == "drag")           { ss >> config.drag; }
        else if (key == "swirlStrength")  { ss >> config.swirlStrength; }
        else if (key == "turbulence")     { ss >> config.turbulence; }
        else if (key == "floorBounce")    { ss >> config.floorBounce; }
        else if (key == "floorZ")         { ss >> config.floorZ; }
        else if (key == "startSize")      { ss >> config.startSize; }
        else if (key == "endSize")        { ss >> config.endSize; }
        else if (key == "minLife")        { ss >> config.minLife; }
        else if (key == "maxLife")        { ss >> config.maxLife; }
        else if (key == "colorStart")     { ss >> config.colorStart.r >> config.colorStart.g >> config.colorStart.b; }
        else if (key == "colorMid")       { ss >> config.colorMid.r >> config.colorMid.g >> config.colorMid.b; }
        else if (key == "colorEnd")       { ss >> config.colorEnd.r >> config.colorEnd.g >> config.colorEnd.b; }
        else if (key == "hdrBloomBoost")  { ss >> config.hdrBloomBoost; }
        else if (key == "rotationSpeed")  { ss >> config.rotationSpeed; }
        else if (key == "blendMode")      { int v = 0; ss >> v; config.blendMode = std::clamp(v, 0, 1); }
        else if (key == "depthTest")      { int v = 1; ss >> v; config.depthTest = (v != 0); }
        else if (key == "softDepthFade")  { ss >> config.softDepthFade; }
        else if (key == "flipbookCols")   { int v = 1; ss >> v; config.flipbookCols = std::clamp(v, 1, 16); }
        else if (key == "flipbookRows")   { int v = 1; ss >> v; config.flipbookRows = std::clamp(v, 1, 16); }
        else if (key == "flipbookSpeed")  { ss >> config.flipbookSpeed; }
        else if (key == "customTexturePath") { pendingTex = val; }
    }

    if (!pendingTex.empty()) {
        loadCustomTexture(pendingTex);
    } else {
        clearCustomTexture();
    }
    config.enabled = true;
    pendingBurst = true;
    return true;
}

void VFXSystem::dispatchCompute(VkCommandBuffer cmd, float deltaTime, float elapsedTime) {
    if (!initialized || !config.enabled || config.particleCount == 0) return;

    // One-time GPU zero initialization of the 65K SSBO (clean, zero staging buffer needed)
    if (needsGpuZeroInit) {
        vkCmdFillBuffer(cmd, particleBuffer, 0, VK_WHOLE_SIZE, 0);
        VkBufferMemoryBarrier fillBar{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
        fillBar.srcAccessMask       = VK_ACCESS_TRANSFER_WRITE_BIT;
        fillBar.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT;
        fillBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        fillBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        fillBar.buffer              = particleBuffer;
        fillBar.offset              = 0;
        fillBar.size                = VK_WHOLE_SIZE;
        vkCmdPipelineBarrier(cmd,
            VK_PIPELINE_STAGE_TRANSFER_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
            0, 0, nullptr, 1, &fillBar, 0, nullptr);
        needsGpuZeroInit = false;
    }

    uint32_t activeCount = std::min(config.particleCount, MAX_VFX_PARTICLES);

    VFXPushConstants pc{};
    pc.emitterPosCount = glm::vec4(config.emitterPos, static_cast<float>(activeCount));
    pc.emitterParams   = glm::vec4(std::clamp(deltaTime, 0.0f, 0.05f), elapsedTime, config.gravityZ, config.drag);
    pc.spawnVelocity   = glm::vec4(config.baseVelocity, config.velocitySpread);
    pc.shapeSize       = glm::vec4(config.emitRadius, config.startSize, config.endSize, config.swirlStrength);
    pc.colorStart      = glm::vec4(config.colorStart * config.hdrBloomBoost, config.minLife);
    pc.colorEnd        = glm::vec4(config.colorEnd * config.hdrBloomBoost, config.maxLife);
    pc.extra           = glm::vec4(config.turbulence, pendingBurst ? 1.0f : 0.0f, config.floorBounce, config.floorZ);
    pc.shapeExtra      = glm::vec4(
        static_cast<float>(std::clamp(config.emitterShape, 0, 4)),
        glm::radians(std::clamp(config.coneAngleDeg, 2.0f, 85.0f)),
        std::max(0.05f, config.boxHeight),
        0.0f
    );
    pendingBurst       = false;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, computePipelineLayout, 0, 1, &vfxDescriptorSet, 0, nullptr);
    vkCmdPushConstants(cmd, computePipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(VFXPushConstants), &pc);

    uint32_t groups = (activeCount + 255u) / 256u;
    vkCmdDispatch(cmd, groups, 1, 1);

    // Memory barrier: Compute SSBO writes -> Vertex Shader SSBO reads
    VkBufferMemoryBarrier ssboBar{ VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER };
    ssboBar.srcAccessMask       = VK_ACCESS_SHADER_WRITE_BIT;
    ssboBar.dstAccessMask       = VK_ACCESS_SHADER_READ_BIT;
    ssboBar.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ssboBar.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    ssboBar.buffer              = particleBuffer;
    ssboBar.offset              = 0;
    ssboBar.size                = VK_WHOLE_SIZE;

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_VERTEX_SHADER_BIT,
        0, 0, nullptr, 1, &ssboBar, 0, nullptr);
}

void VFXSystem::render(VkCommandBuffer cmd, VkDescriptorSet cameraDescriptorSet) {
    VkPipeline activePipe = (config.blendMode == static_cast<int>(VFXBlendMode::AlphaBlend))
        ? alphaBlendPipeline
        : additivePipeline;
    if (!initialized || !config.enabled || config.particleCount == 0 || activePipe == VK_NULL_HANDLE) return;

    uint32_t activeCount = std::min(config.particleCount, MAX_VFX_PARTICLES);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, activePipe);
    VkDescriptorSet sets[2] = { cameraDescriptorSet, vfxDescriptorSet };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipelineLayout, 0, 2, sets, 0, nullptr);

    VFXRenderPushConstants rpc{};
    rpc.flipbookAndFlags = glm::vec4(
        static_cast<float>(std::clamp(config.flipbookCols, 1, 16)),
        static_cast<float>(std::clamp(config.flipbookRows, 1, 16)),
        hasCustomTexture() ? 1.0f : 0.0f,
        static_cast<float>(std::clamp(config.blendMode, 0, 1))
    );
    rpc.midColorAndRot = glm::vec4(config.colorMid * config.hdrBloomBoost, config.rotationSpeed);
    rpc.depthSoftness  = glm::vec4(
        config.depthTest ? 1.0f : 0.0f,
        std::max(0.0f, config.softDepthFade),
        std::max(0.05f, config.flipbookSpeed),
        1.0f
    );
    vkCmdPushConstants(
        cmd,
        graphicsPipelineLayout,
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        0,
        sizeof(VFXRenderPushConstants),
        &rpc
    );

    // Single instanced draw call for up to 65,536 depth-tested HDR/Alpha-Blended billboards!
    vkCmdDraw(cmd, 6, activeCount, 0, 0);
}

} // namespace Cogent::Renderer::VFX
