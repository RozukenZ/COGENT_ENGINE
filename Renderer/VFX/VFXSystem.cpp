#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "VFXSystem.hpp"
#include "../../Core/EmbeddedShaders.hpp"
#include "../../Core/Logger.hpp"

#include <algorithm>
#include <array>
#include <cctype>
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
    createDescriptors();
    createComputePipeline();
    createGraphicsPipeline(hdrRenderPass);
    initialized = true;
    needsGpuZeroInit = true;
    LOG_INFO("GPU VFX System initialized (Vulkan Compute + HDR Additive Billboards, capacity: "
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

void VFXSystem::createDescriptors() {
    VkDevice dev = device.getDevice();

    VkDescriptorSetLayoutBinding ssboBinding{};
    ssboBinding.binding         = 0;
    ssboBinding.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    ssboBinding.descriptorCount = 1;
    ssboBinding.stageFlags      = VK_SHADER_STAGE_COMPUTE_BIT | VK_SHADER_STAGE_VERTEX_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings    = &ssboBinding;
    if (vkCreateDescriptorSetLayout(dev, &layoutInfo, nullptr, &vfxDescriptorLayout) != VK_SUCCESS) {
        throw std::runtime_error("VFXSystem: Failed to create descriptor set layout!");
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type            = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    poolSize.descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes    = &poolSize;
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

    VkWriteDescriptorSet write{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    write.dstSet          = vfxDescriptorSet;
    write.dstBinding      = 0;
    write.descriptorCount = 1;
    write.descriptorType  = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo     = &bufInfo;
    vkUpdateDescriptorSets(dev, 1, &write, 0, nullptr);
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

    if (graphicsPipeline != VK_NULL_HANDLE) {
        vkDestroyPipeline(dev, graphicsPipeline, nullptr);
        graphicsPipeline = VK_NULL_HANDLE;
    }
    if (graphicsPipelineLayout == VK_NULL_HANDLE) {
        std::array<VkDescriptorSetLayout, 2> setLayouts = { cameraLayout, vfxDescriptorLayout };
        VkPipelineLayoutCreateInfo plInfo{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        plInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
        plInfo.pSetLayouts    = setLayouts.data();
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

    VkPipelineDepthStencilStateCreateInfo ds{ VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
    ds.depthTestEnable  = VK_FALSE;
    ds.depthWriteEnable = VK_FALSE;

    // Additive HDR Blending directly into HDR_Color (feeds ACES Bloom automatically!)
    VkPipelineColorBlendAttachmentState cbAtt{};
    cbAtt.colorWriteMask      = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT | VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    cbAtt.blendEnable         = VK_TRUE;
    cbAtt.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAtt.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAtt.colorBlendOp        = VK_BLEND_OP_ADD;
    cbAtt.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    cbAtt.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    cbAtt.alphaBlendOp        = VK_BLEND_OP_ADD;

    VkPipelineColorBlendStateCreateInfo cb{ VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
    cb.attachmentCount = 1;
    cb.pAttachments    = &cbAtt;

    VkDynamicState dynStates[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo dyn{ VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
    dyn.dynamicStateCount = 2;
    dyn.pDynamicStates    = dynStates;

    VkGraphicsPipelineCreateInfo gpInfo{ VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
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
    gpInfo.layout              = graphicsPipelineLayout;
    gpInfo.renderPass          = hdrRenderPass;
    gpInfo.subpass             = 0;

    if (vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gpInfo, nullptr, &graphicsPipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, vertMod, nullptr);
        vkDestroyShaderModule(dev, fragMod, nullptr);
        throw std::runtime_error("VFXSystem: Failed to create HDR billboard graphics pipeline!");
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

    if (graphicsPipeline != VK_NULL_HANDLE)       { vkDestroyPipeline(dev, graphicsPipeline, nullptr); graphicsPipeline = VK_NULL_HANDLE; }
    if (graphicsPipelineLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, graphicsPipelineLayout, nullptr); graphicsPipelineLayout = VK_NULL_HANDLE; }
    if (computePipeline != VK_NULL_HANDLE)        { vkDestroyPipeline(dev, computePipeline, nullptr); computePipeline = VK_NULL_HANDLE; }
    if (computePipelineLayout != VK_NULL_HANDLE)  { vkDestroyPipelineLayout(dev, computePipelineLayout, nullptr); computePipelineLayout = VK_NULL_HANDLE; }
    if (descriptorPool != VK_NULL_HANDLE)         { vkDestroyDescriptorPool(dev, descriptorPool, nullptr); descriptorPool = VK_NULL_HANDLE; }
    if (vfxDescriptorLayout != VK_NULL_HANDLE)    { vkDestroyDescriptorSetLayout(dev, vfxDescriptorLayout, nullptr); vfxDescriptorLayout = VK_NULL_HANDLE; }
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
            config.emitRadius     = 0.30f;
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
            config.colorStart     = glm::vec3(1.00f, 0.86f, 0.36f);
            config.colorEnd       = glm::vec3(0.95f, 0.42f, 0.08f);
            config.hdrBloomBoost  = 3.4f;
            break;

        case VFXPresetId::EmberFire:
            config.particleCount  = 14000;
            config.emitRadius     = 0.55f;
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
            config.colorStart     = glm::vec3(1.00f, 0.52f, 0.12f);
            config.colorEnd       = glm::vec3(0.65f, 0.06f, 0.02f);
            config.hdrBloomBoost  = 3.0f;
            break;

        case VFXPresetId::ArcanePortal:
            config.particleCount  = 16000;
            config.emitRadius     = 1.35f;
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
            config.colorStart     = glm::vec3(0.32f, 0.85f, 1.00f);
            config.colorEnd       = glm::vec3(0.72f, 0.20f, 1.00f);
            config.hdrBloomBoost  = 3.6f;
            break;

        case VFXPresetId::HeavySmoke:
            config.particleCount  = 6000;
            config.emitRadius     = 0.65f;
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
            config.colorStart     = glm::vec3(0.28f, 0.30f, 0.34f);
            config.colorEnd       = glm::vec3(0.08f, 0.09f, 0.11f);
            config.hdrBloomBoost  = 0.65f;
            break;

        case VFXPresetId::CyberSnow:
            config.particleCount  = 20000;
            config.emitRadius     = 5.5f;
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
            config.colorStart     = glm::vec3(0.72f, 0.90f, 1.00f);
            config.colorEnd       = glm::vec3(0.22f, 0.52f, 0.95f);
            config.hdrBloomBoost  = 1.8f;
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
    if (!initialized || !config.enabled || config.particleCount == 0 || graphicsPipeline == VK_NULL_HANDLE) return;

    uint32_t activeCount = std::min(config.particleCount, MAX_VFX_PARTICLES);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipeline);
    VkDescriptorSet sets[2] = { cameraDescriptorSet, vfxDescriptorSet };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, graphicsPipelineLayout, 0, 2, sets, 0, nullptr);

    // Single instanced draw call for up to 65,536 HDR billboards!
    vkCmdDraw(cmd, 6, activeCount, 0, 0);
}

} // namespace Cogent::Renderer::VFX
