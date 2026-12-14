#include "VolumetricFogPass.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/Logger.hpp"

#include <cstring>
#include <stdexcept>

namespace Cogent::Renderer {

VolumetricFogPass::VolumetricFogPass(GraphicsDevice& device)
    : m_device(device) {}

VolumetricFogPass::~VolumetricFogPass() {
    cleanup();
}

void VolumetricFogPass::init(VkImageView shadowMapView, VkSampler shadowSampler, VkBuffer shadowUbo0, VkBuffer shadowUbo1) {
    if (m_initialized) return;

    m_allocatedVramBytes = 0;
    create3DVolume(m_scatterImage, m_scatterMemory, m_scatterView, VK_IMAGE_USAGE_STORAGE_BIT);
    create3DVolume(m_integratedImage, m_integratedMemory, m_integratedView, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);

    // Linear trilinear clamped 3D sampler for smooth froxel composite in lighting.frag
    VkSamplerCreateInfo sInfo{};
    sInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sInfo.magFilter    = VK_FILTER_LINEAR;
    sInfo.minFilter    = VK_FILTER_LINEAR;
    sInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.maxAnisotropy = 1.0f;
    if (vkCreateSampler(m_device.getDevice(), &sInfo, nullptr, &m_volumeSampler) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create 3D volume sampler!");
    }

    createUBOs();
    createDescriptorsAndPipelines();
    transitionInitialLayouts();
    updateShadowInputs(shadowMapView, shadowSampler, shadowUbo0, shadowUbo1);

    m_initialized = true;
    LOG_INFO("VolumetricFogPass [FIX-60]: Initialized 2x 160x90x64 R16G16B16A16_SFLOAT 3D Froxel Volumes ("
             + std::to_string(static_cast<double>(m_allocatedVramBytes) / (1024.0 * 1024.0)) + " MB VRAM).");
}

void VolumetricFogPass::create3DVolume(VkImage& img, VkDeviceMemory& mem, VkImageView& view, VkImageUsageFlags usage) {
    VkDevice dev = m_device.getDevice();

    VkImageCreateInfo imgInfo{};
    imgInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType     = VK_IMAGE_TYPE_3D;
    imgInfo.format        = VK_FORMAT_R16G16B16A16_SFLOAT;
    imgInfo.extent        = { FROXEL_W, FROXEL_H, FROXEL_D };
    imgInfo.mipLevels     = 1;
    imgInfo.arrayLayers   = 1;
    imgInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage         = usage;
    imgInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(dev, &imgInfo, nullptr, &img) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create 3D froxel image!");
    }

    VkMemoryRequirements memReqs{};
    vkGetImageMemoryRequirements(dev, img, &memReqs);
    m_allocatedVramBytes += memReqs.size;

    VkMemoryAllocateInfo allocInfo{};
    allocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    allocInfo.allocationSize  = memReqs.size;
    allocInfo.memoryTypeIndex = m_device.findMemoryType(
        memReqs.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);

    if (vkAllocateMemory(dev, &allocInfo, nullptr, &mem) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to allocate 3D froxel memory!");
    }
    vkBindImageMemory(dev, img, mem, 0);

    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image                           = img;
    viewInfo.viewType                        = VK_IMAGE_VIEW_TYPE_3D;
    viewInfo.format                          = VK_FORMAT_R16G16B16A16_SFLOAT;
    viewInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel   = 0;
    viewInfo.subresourceRange.levelCount     = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount     = 1;

    if (vkCreateImageView(dev, &viewInfo, nullptr, &view) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create 3D froxel image view!");
    }
}

void VolumetricFogPass::createUBOs() {
    VkDevice dev = m_device.getDevice();
    VolumetricFogUBOData def{};
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkBufferCreateInfo bInfo{};
        bInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bInfo.size        = sizeof(VolumetricFogUBOData);
        bInfo.usage       = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bInfo, nullptr, &m_uboBuffers[f]) != VK_SUCCESS) {
            throw std::runtime_error("VolumetricFogPass: Failed to create UBO buffer!");
        }
        VkMemoryRequirements req{};
        vkGetBufferMemoryRequirements(dev, m_uboBuffers[f], &req);
        VkMemoryAllocateInfo aInfo{};
        aInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        aInfo.allocationSize  = req.size;
        aInfo.memoryTypeIndex = m_device.findMemoryType(
            req.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &aInfo, nullptr, &m_uboMemory[f]) != VK_SUCCESS) {
            throw std::runtime_error("VolumetricFogPass: Failed to allocate UBO memory!");
        }
        vkBindBufferMemory(dev, m_uboBuffers[f], m_uboMemory[f], 0);
        vkMapMemory(dev, m_uboMemory[f], 0, sizeof(VolumetricFogUBOData), 0, &m_uboMapped[f]);
        std::memcpy(m_uboMapped[f], &def, sizeof(VolumetricFogUBOData));
    }
}

void VolumetricFogPass::createDescriptorsAndPipelines() {
    VkDevice dev = m_device.getDevice();

    // 1. Inject Descriptor Set Layout: 0=VolUBO, 1=CSM ShadowMap, 2=ShadowUBO, 3=imgScatter(storage3D)
    std::array<VkDescriptorSetLayoutBinding, 4> injB{};
    injB[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    injB[1] = { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    injB[2] = { 2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    injB[3] = { 3, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo injLInfo{};
    injLInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    injLInfo.bindingCount = static_cast<uint32_t>(injB.size());
    injLInfo.pBindings    = injB.data();
    if (vkCreateDescriptorSetLayout(dev, &injLInfo, nullptr, &m_injectLayout) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create inject descriptor set layout!");
    }

    // 2. Integrate Descriptor Set Layout: 0=VolUBO, 1=imgScatter(storage3D), 2=imgIntegrated(storage3D)
    std::array<VkDescriptorSetLayoutBinding, 3> intB{};
    intB[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    intB[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    intB[2] = { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo intLInfo{};
    intLInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    intLInfo.bindingCount = static_cast<uint32_t>(intB.size());
    intLInfo.pBindings    = intB.data();
    if (vkCreateDescriptorSetLayout(dev, &intLInfo, nullptr, &m_integrateLayout) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create integrate descriptor set layout!");
    }

    // 3. Descriptor Pool
    std::array<VkDescriptorPoolSize, 3> pSizes{};
    pSizes[0] = { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         3 * MAX_FRAMES };
    pSizes[1] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1 * MAX_FRAMES };
    pSizes[2] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          3 * MAX_FRAMES };

    VkDescriptorPoolCreateInfo pInfo{};
    pInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pInfo.poolSizeCount = static_cast<uint32_t>(pSizes.size());
    pInfo.pPoolSizes    = pSizes.data();
    pInfo.maxSets       = 2 * MAX_FRAMES;
    if (vkCreateDescriptorPool(dev, &pInfo, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to create descriptor pool!");
    }

    // Allocate descriptor sets
    std::array<VkDescriptorSetLayout, MAX_FRAMES> injLayouts{ m_injectLayout, m_injectLayout };
    VkDescriptorSetAllocateInfo allocInj{};
    allocInj.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInj.descriptorPool     = m_descPool;
    allocInj.descriptorSetCount = MAX_FRAMES;
    allocInj.pSetLayouts        = injLayouts.data();
    if (vkAllocateDescriptorSets(dev, &allocInj, m_injectSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to allocate inject descriptor sets!");
    }

    std::array<VkDescriptorSetLayout, MAX_FRAMES> intLayouts{ m_integrateLayout, m_integrateLayout };
    VkDescriptorSetAllocateInfo allocInt{};
    allocInt.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInt.descriptorPool     = m_descPool;
    allocInt.descriptorSetCount = MAX_FRAMES;
    allocInt.pSetLayouts        = intLayouts.data();
    if (vkAllocateDescriptorSets(dev, &allocInt, m_integrateSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("VolumetricFogPass: Failed to allocate integrate descriptor sets!");
    }

    // Update Integrate descriptor sets (static image views + per-frame VolUBO)
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkDescriptorBufferInfo volUboInfo{ m_uboBuffers[f], 0, sizeof(VolumetricFogUBOData) };
        VkDescriptorImageInfo  scImgInfo{ VK_NULL_HANDLE, m_scatterView, VK_IMAGE_LAYOUT_GENERAL };
        VkDescriptorImageInfo  inImgInfo{ VK_NULL_HANDLE, m_integratedView, VK_IMAGE_LAYOUT_GENERAL };

        std::array<VkWriteDescriptorSet, 3> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_integrateSets[f], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &volUboInfo, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_integrateSets[f], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  &scImgInfo, nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_integrateSets[f], 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  &inImgInfo, nullptr, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    // 4. Create Compute Pipelines from Embedded SPIR-V
    auto createCompPipe = [&](const std::string& spvName, VkDescriptorSetLayout dsl, VkPipelineLayout& outLayout, VkPipeline& outPipe) {
        auto code = EmbeddedShaders::GetShader(spvName);
        if (code.empty()) {
            throw std::runtime_error("VolumetricFogPass: Missing embedded SPIR-V shader " + spvName);
        }
        VkShaderModuleCreateInfo smInfo{};
        smInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        smInfo.codeSize = code.size();
        smInfo.pCode    = reinterpret_cast<const uint32_t*>(code.data());
        VkShaderModule mod = VK_NULL_HANDLE;
        if (vkCreateShaderModule(dev, &smInfo, nullptr, &mod) != VK_SUCCESS) {
            throw std::runtime_error("VolumetricFogPass: Failed to create shader module for " + spvName);
        }

        VkPipelineLayoutCreateInfo plInfo{};
        plInfo.sType          = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        plInfo.setLayoutCount = 1;
        plInfo.pSetLayouts    = &dsl;
        if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &outLayout) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("VolumetricFogPass: Failed to create pipeline layout for " + spvName);
        }

        VkComputePipelineCreateInfo cpInfo{};
        cpInfo.sType        = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
        cpInfo.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpInfo.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
        cpInfo.stage.module = mod;
        cpInfo.stage.pName  = "main";
        cpInfo.layout       = outLayout;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpInfo, nullptr, &outPipe) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("VolumetricFogPass: Failed to create compute pipeline for " + spvName);
        }
        vkDestroyShaderModule(dev, mod, nullptr);
    };

    createCompPipe("Shaders/volumetric_inject.comp.spv",    m_injectLayout,    m_injectPipeLayout,    m_injectPipeline);
    createCompPipe("Shaders/volumetric_integrate.comp.spv", m_integrateLayout, m_integratePipeLayout, m_integratePipeline);
}

void VolumetricFogPass::transitionInitialLayouts() {
    VkCommandBuffer cmd = m_device.beginSingleTimeCommands();
    VkImageMemoryBarrier b{};
    b.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout                       = VK_IMAGE_LAYOUT_UNDEFINED;
    b.newLayout                       = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    b.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
    b.image                           = m_integratedImage;
    b.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel   = 0;
    b.subresourceRange.levelCount     = 1;
    b.subresourceRange.baseArrayLayer = 0;
    b.subresourceRange.layerCount     = 1;
    b.srcAccessMask                   = 0;
    b.dstAccessMask                   = VK_ACCESS_SHADER_READ_BIT;

    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, 1, &b);
    m_device.endSingleTimeCommands(cmd);
}

void VolumetricFogPass::updateShadowInputs(VkImageView shadowMapView, VkSampler shadowSampler, VkBuffer shadowUbo0, VkBuffer shadowUbo1) {
    if (shadowMapView == VK_NULL_HANDLE || shadowSampler == VK_NULL_HANDLE) return;
    VkDevice dev = m_device.getDevice();
    VkBuffer sUbos[MAX_FRAMES] = { shadowUbo0, shadowUbo1 };
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkDescriptorBufferInfo volUboInfo{ m_uboBuffers[f], 0, sizeof(VolumetricFogUBOData) };
        VkDescriptorImageInfo  csmInfo{ shadowSampler, shadowMapView, VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL };
        VkDescriptorBufferInfo shdUboInfo{ sUbos[f], 0, VK_WHOLE_SIZE };
        VkDescriptorImageInfo  scImgInfo{ VK_NULL_HANDLE, m_scatterView, VK_IMAGE_LAYOUT_GENERAL };

        std::array<VkWriteDescriptorSet, 4> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_injectSets[f], 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         nullptr, &volUboInfo, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_injectSets[f], 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &csmInfo, nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_injectSets[f], 2, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         nullptr, &shdUboInfo, nullptr };
        w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_injectSets[f], 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          &scImgInfo, nullptr, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    }
}

void VolumetricFogPass::execute(VkCommandBuffer cmd, uint32_t frameIndex, const VolumetricFogUBOData& uboData) {
    if (!m_initialized) return;
    const uint32_t f = frameIndex % MAX_FRAMES;
    std::memcpy(m_uboMapped[f], &uboData, sizeof(VolumetricFogUBOData));

    // Skip compute dispatches cleanly when volumetric fog is disabled (m_integratedImage stays SHADER_READ_ONLY_OPTIMAL!)
    if (uboData.skyAtmoParams.x < 0.5f || uboData.fogAlbedoAndDensity.w <= 1e-5f) {
        return;
    }

    auto makeBarrier = [](VkImage img, VkImageLayout oldL, VkImageLayout newL, VkAccessFlags srcA, VkAccessFlags dstA) {
        VkImageMemoryBarrier b{};
        b.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout                       = oldL;
        b.newLayout                       = newL;
        b.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
        b.image                           = img;
        b.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.baseMipLevel   = 0;
        b.subresourceRange.levelCount     = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount     = 1;
        b.srcAccessMask                   = srcA;
        b.dstAccessMask                   = dstA;
        return b;
    };

    // Pass 1: Transition m_scatterImage -> GENERAL & dispatch volumetric_inject.comp
    VkImageMemoryBarrier b1 = makeBarrier(m_scatterImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b1);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_injectPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_injectPipeLayout, 0, 1, &m_injectSets[f], 0, nullptr);
    vkCmdDispatch(cmd, (FROXEL_W + 7u) / 8u, (FROXEL_H + 7u) / 8u, (FROXEL_D + 3u) / 4u);

    // Barrier between Pass 1 & Pass 2: scatter WRITE->READ, integrated -> GENERAL
    std::array<VkImageMemoryBarrier, 2> b2 = {
        makeBarrier(m_scatterImage,    VK_IMAGE_LAYOUT_GENERAL,   VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT),
        makeBarrier(m_integratedImage, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT,  VK_ACCESS_SHADER_WRITE_BIT)
    };
    vkCmdPipelineBarrier(cmd,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        0, 0, nullptr, 0, nullptr, static_cast<uint32_t>(b2.size()), b2.data());

    // Pass 2: Front-to-back analytical integration
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_integratePipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_integratePipeLayout, 0, 1, &m_integrateSets[f], 0, nullptr);
    vkCmdDispatch(cmd, (FROXEL_W + 7u) / 8u, (FROXEL_H + 7u) / 8u, 1u);

    // Final barrier: integrated volume GENERAL -> SHADER_READ_ONLY_OPTIMAL for lighting.frag!
    VkImageMemoryBarrier b3 = makeBarrier(m_integratedImage, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                          VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &b3);
}

void VolumetricFogPass::cleanup() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    if (m_injectPipeline != VK_NULL_HANDLE)      { vkDestroyPipeline(dev, m_injectPipeline, nullptr); m_injectPipeline = VK_NULL_HANDLE; }
    if (m_integratePipeline != VK_NULL_HANDLE)   { vkDestroyPipeline(dev, m_integratePipeline, nullptr); m_integratePipeline = VK_NULL_HANDLE; }
    if (m_injectPipeLayout != VK_NULL_HANDLE)    { vkDestroyPipelineLayout(dev, m_injectPipeLayout, nullptr); m_injectPipeLayout = VK_NULL_HANDLE; }
    if (m_integratePipeLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, m_integratePipeLayout, nullptr); m_integratePipeLayout = VK_NULL_HANDLE; }
    if (m_descPool != VK_NULL_HANDLE)            { vkDestroyDescriptorPool(dev, m_descPool, nullptr); m_descPool = VK_NULL_HANDLE; }
    if (m_injectLayout != VK_NULL_HANDLE)        { vkDestroyDescriptorSetLayout(dev, m_injectLayout, nullptr); m_injectLayout = VK_NULL_HANDLE; }
    if (m_integrateLayout != VK_NULL_HANDLE)     { vkDestroyDescriptorSetLayout(dev, m_integrateLayout, nullptr); m_integrateLayout = VK_NULL_HANDLE; }
    if (m_volumeSampler != VK_NULL_HANDLE)       { vkDestroySampler(dev, m_volumeSampler, nullptr); m_volumeSampler = VK_NULL_HANDLE; }

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        if (m_uboMapped[f]) { vkUnmapMemory(dev, m_uboMemory[f]); m_uboMapped[f] = nullptr; }
        if (m_uboBuffers[f] != VK_NULL_HANDLE) { vkDestroyBuffer(dev, m_uboBuffers[f], nullptr); m_uboBuffers[f] = VK_NULL_HANDLE; }
        if (m_uboMemory[f] != VK_NULL_HANDLE)  { vkFreeMemory(dev, m_uboMemory[f], nullptr); m_uboMemory[f] = VK_NULL_HANDLE; }
    }

    if (m_scatterView != VK_NULL_HANDLE)      { vkDestroyImageView(dev, m_scatterView, nullptr); m_scatterView = VK_NULL_HANDLE; }
    if (m_scatterImage != VK_NULL_HANDLE)     { vkDestroyImage(dev, m_scatterImage, nullptr); m_scatterImage = VK_NULL_HANDLE; }
    if (m_scatterMemory != VK_NULL_HANDLE)    { vkFreeMemory(dev, m_scatterMemory, nullptr); m_scatterMemory = VK_NULL_HANDLE; }

    if (m_integratedView != VK_NULL_HANDLE)   { vkDestroyImageView(dev, m_integratedView, nullptr); m_integratedView = VK_NULL_HANDLE; }
    if (m_integratedImage != VK_NULL_HANDLE)  { vkDestroyImage(dev, m_integratedImage, nullptr); m_integratedImage = VK_NULL_HANDLE; }
    if (m_integratedMemory != VK_NULL_HANDLE) { vkFreeMemory(dev, m_integratedMemory, nullptr); m_integratedMemory = VK_NULL_HANDLE; }

    m_initialized = false;
}

} // namespace Cogent::Renderer
