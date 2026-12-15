#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "RadianceCascadesPass.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace Cogent::Renderer {

VkExtent2D RadianceCascadesPass::ComputeGIExtent(VkExtent2D fullExt) {
    // Half-resolution aligned to multiple of 16 (required by 4-cascade spacing 2,4,8,16)
    // Clamped to 960x544 so VRAM stays guaranteed < 14 MB (well under 24 MB budget even at 4K!)
    uint32_t w = std::max(64u, ((fullExt.width  / 2u) + 15u) & ~15u);
    uint32_t h = std::max(64u, ((fullExt.height / 2u) + 15u) & ~15u);
    w = std::min(w, 960u);
    h = std::min(h, 544u);
    return VkExtent2D{ w, h };
}

RadianceCascadesPass::RadianceCascadesPass(GraphicsDevice& device, VkExtent2D fullExtent)
    : m_device(device), m_fullExtent(fullExtent), m_giExtent(ComputeGIExtent(fullExtent)) {
    m_telemetry.cascadeCount = kCascadeCount;
}

RadianceCascadesPass::~RadianceCascadesPass() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    destroyImages();

    if (m_pipeline != VK_NULL_HANDLE)       vkDestroyPipeline(dev, m_pipeline, nullptr);
    if (m_pipeLayout != VK_NULL_HANDLE)     vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr);
    if (m_descPool != VK_NULL_HANDLE)       vkDestroyDescriptorPool(dev, m_descPool, nullptr);
    if (m_setLayout != VK_NULL_HANDLE)      vkDestroyDescriptorSetLayout(dev, m_setLayout, nullptr);
    if (m_linearSampler != VK_NULL_HANDLE)  vkDestroySampler(dev, m_linearSampler, nullptr);
    if (m_nearestSampler != VK_NULL_HANDLE) vkDestroySampler(dev, m_nearestSampler, nullptr);
}

void RadianceCascadesPass::init() {
    if (m_initialized) return;
    VkDevice dev = m_device.getDevice();

    // Create samplers (0 MB image VRAM!)
    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter     = VK_FILTER_LINEAR;
    si.minFilter     = VK_FILTER_LINEAR;
    si.addressModeU  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxAnisotropy = 1.0f;
    si.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    if (vkCreateSampler(dev, &si, nullptr, &m_linearSampler) != VK_SUCCESS) {
        throw std::runtime_error("RadianceCascadesPass: Failed to create linear sampler!");
    }
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(dev, &si, nullptr, &m_nearestSampler) != VK_SUCCESS) {
        throw std::runtime_error("RadianceCascadesPass: Failed to create nearest sampler!");
    }

    // Descriptor Set Layout (binding 0 = outImage, 1 = inUpperCascade, 2..5 = GBuffer Pos/Norm/Alb/Mat)
    std::array<VkDescriptorSetLayoutBinding, 6> b{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    for (uint32_t i = 1; i <= 5; ++i) {
        b[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    }
    VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = static_cast<uint32_t>(b.size());
    li.pBindings    = b.data();
    if (vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_setLayout) != VK_SUCCESS) {
        throw std::runtime_error("RadianceCascadesPass: Failed to create descriptor set layout!");
    }

    // Pool for 3 ping-pong/resolve sets
    std::array<VkDescriptorPoolSize, 2> ps{};
    ps[0] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          3 };
    ps[1] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 15 };
    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = static_cast<uint32_t>(ps.size());
    pi.pPoolSizes    = ps.data();
    pi.maxSets       = 3;
    if (vkCreateDescriptorPool(dev, &pi, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("RadianceCascadesPass: Failed to create descriptor pool!");
    }

    std::array<VkDescriptorSetLayout, 3> layouts = { m_setLayout, m_setLayout, m_setLayout };
    VkDescriptorSet sets[3] = {};
    VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool     = m_descPool;
    ai.descriptorSetCount = 3;
    ai.pSetLayouts        = layouts.data();
    if (vkAllocateDescriptorSets(dev, &ai, sets) != VK_SUCCESS) {
        throw std::runtime_error("RadianceCascadesPass: Failed to allocate descriptor sets!");
    }
    m_setWriteA  = sets[0];
    m_setWriteB  = sets[1];
    m_setResolve = sets[2];

    // Compute Pipeline (radiance_cascades.comp.spv)
    auto code = EmbeddedShaders::GetShader("radiance_cascades.comp.spv");
    if (code.empty()) {
        throw std::runtime_error("RadianceCascadesPass: Missing embedded radiance_cascades.comp.spv!");
    }
    VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

    VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RadianceCascadesPushConstant) };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount         = 1;
    pli.pSetLayouts            = &m_setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges    = &pcr;
    if (vkCreatePipelineLayout(dev, &pli, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("RadianceCascadesPass: Failed to create pipeline layout!");
    }

    VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = mod;
    cpi.stage.pName  = "main";
    cpi.layout       = m_pipeLayout;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &m_pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("RadianceCascadesPass: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, mod, nullptr);

    m_initialized = true;
    m_allocated   = false;
    m_allocatedVramBytes = 0;
    LOG_INFO("RadianceCascadesPass [FIX-70]: Ready (Lazy Allocation: 0.00 MB VRAM until r.radiance_gi 1).");
}

void RadianceCascadesPass::transitionImage(VkCommandBuffer cmd, VkImage img,
                                           VkImageLayout oldL, VkImageLayout newL,
                                           VkAccessFlags srcA, VkAccessFlags dstA,
                                           VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    vkCmdPipelineBarrier(cmd, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void RadianceCascadesPass::createImages() {
    VkDevice dev = m_device.getDevice();
    m_allocatedVramBytes = 0;

    auto makeImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType     = VK_IMAGE_TYPE_2D;
        ii.extent        = { m_giExtent.width, m_giExtent.height, 1 };
        ii.mipLevels     = 1;
        ii.arrayLayers   = 1;
        ii.format        = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples       = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &img) != VK_SUCCESS) {
            throw std::runtime_error("RadianceCascadesPass: Failed to create GI image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("RadianceCascadesPass: Failed to allocate GI image memory!");
        }
        vkBindImageMemory(dev, img, mem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = img;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        vi.format           = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &view) != VK_SUCCESS) {
            throw std::runtime_error("RadianceCascadesPass: Failed to create GI image view!");
        }
    };

    makeImg(m_cascadeAImg, m_cascadeAMem, m_cascadeAView);
    makeImg(m_cascadeBImg, m_cascadeBMem, m_cascadeBView);
    makeImg(m_giOutputImg, m_giOutputMem, m_giOutputView);

    // Clear all 3 images to (0,0,0,0) and leave in SHADER_READ_ONLY_OPTIMAL for 0-VUID startup!
    VkCommandBuffer cmd = m_device.beginSingleTimeCommands();
    VkClearColorValue zeroClear = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
    VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImage imgs[3] = { m_cascadeAImg, m_cascadeBImg, m_giOutputImg };
    for (VkImage img : imgs) {
        transitionImage(cmd, img,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &rng);
        transitionImage(cmd, img,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    m_device.endSingleTimeCommands(cmd);

    m_allocated = true;
    m_telemetry.allocated          = true;
    m_telemetry.width              = m_giExtent.width;
    m_telemetry.height             = m_giExtent.height;
    m_telemetry.allocatedVramBytes = m_allocatedVramBytes;
}

void RadianceCascadesPass::destroyImages() {
    VkDevice dev = m_device.getDevice();
    auto killImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        if (view != VK_NULL_HANDLE) { vkDestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
        if (img != VK_NULL_HANDLE)  { vkDestroyImage(dev, img, nullptr);      img = VK_NULL_HANDLE; }
        if (mem != VK_NULL_HANDLE)  { vkFreeMemory(dev, mem, nullptr);        mem = VK_NULL_HANDLE; }
    };
    killImg(m_cascadeAImg, m_cascadeAMem, m_cascadeAView);
    killImg(m_cascadeBImg, m_cascadeBMem, m_cascadeBView);
    killImg(m_giOutputImg, m_giOutputMem, m_giOutputView);

    m_allocated                    = false;
    m_allocatedVramBytes           = 0;
    m_telemetry.allocated          = false;
    m_telemetry.allocatedVramBytes = 0;
    m_telemetry.width              = 0;
    m_telemetry.height             = 0;
}

bool RadianceCascadesPass::ensureAllocated(const GBuffer& gbuffer) {
    if (!m_initialized) return false;
    if (m_allocated) return false; // Already allocated
    createImages();
    updateGBufferDescriptors(gbuffer);
    LOG_INFO("RadianceCascadesPass [FIX-70]: Lazy-Allocated 3x "
        + std::to_string(m_giExtent.width) + "x" + std::to_string(m_giExtent.height)
        + " R16G16B16A16_SFLOAT (" + std::to_string(static_cast<double>(m_allocatedVramBytes) / (1024.0 * 1024.0))
        + " MB VRAM).");
    return true;
}

void RadianceCascadesPass::releaseResources() {
    if (!m_allocated) return;
    vkDeviceWaitIdle(m_device.getDevice());
    destroyImages();
    LOG_INFO("RadianceCascadesPass [FIX-70]: Released GI resources (0.00 MB VRAM).");
}

void RadianceCascadesPass::resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated) {
    m_fullExtent = newFullExtent;
    m_giExtent   = ComputeGIExtent(newFullExtent);
    if (m_allocated) {
        destroyImages();
        createImages();
        if (gbufferIfAllocated) {
            updateGBufferDescriptors(*gbufferIfAllocated);
        }
    }
}

void RadianceCascadesPass::updateGBufferDescriptors(const GBuffer& gbuffer) {
    if (!m_initialized || !m_allocated) return;
    VkDevice dev = m_device.getDevice();

    VkDescriptorImageInfo outA   { VK_NULL_HANDLE,   m_cascadeAView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo outB   { VK_NULL_HANDLE,   m_cascadeBView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo outGI  { VK_NULL_HANDLE,   m_giOutputView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo readA  { m_nearestSampler, m_cascadeAView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo readB  { m_nearestSampler, m_cascadeBView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo posInf { m_nearestSampler, gbuffer.getPositionImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo nrmInf { m_nearestSampler, gbuffer.getNormalImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo albInf { m_nearestSampler, gbuffer.getAlbedoImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo matInf { m_nearestSampler, gbuffer.getMaterialImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    auto writeSet = [&](VkDescriptorSet dst, const VkDescriptorImageInfo* outInfo, const VkDescriptorImageInfo* inUpper) {
        std::array<VkWriteDescriptorSet, 6> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, outInfo, nullptr, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, inUpper, nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &posInf, nullptr, nullptr };
        w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &nrmInf, nullptr, nullptr };
        w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &albInf, nullptr, nullptr };
        w[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &matInf, nullptr, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    };

    writeSet(m_setWriteA,  &outA,  &readB);
    writeSet(m_setWriteB,  &outB,  &readA);
    writeSet(m_setResolve, &outGI, &readA);
}

void RadianceCascadesPass::execute(
    VkCommandBuffer cmd,
    bool enabled,
    float giIntensity,
    float baseIntervalPx,
    float bounceScale,
    const glm::vec3& sunDir,
    float sunIntensity,
    const glm::vec3& skyAmbient)
{
    m_telemetry.enabled = enabled && m_allocated;
    if (!enabled || !m_initialized || !m_allocated) return; // True 0 ms when OFF!

    const uint32_t gx = (m_giExtent.width  + 7u) / 8u;
    const uint32_t gy = (m_giExtent.height + 7u) / 8u;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

    RadianceCascadesPushConstant pc{};
    pc.paramsAndBase = glm::vec4(std::clamp(baseIntervalPx, 1.0f, 8.0f), static_cast<float>(kCascadeCount), giIntensity, 10.0f);
    pc.sunDirAndInt  = glm::vec4(sunDir, sunIntensity);
    pc.skyAndBounce  = glm::vec4(skyAmbient, std::clamp(bounceScale, 0.1f, 3.0f));

    // Top-Down 4-Cascade Trace & Bilinear Merge:
    //   c=3 (odd)  -> writes cascadeB
    //   c=2 (even) -> reads cascadeB, writes cascadeA
    //   c=1 (odd)  -> reads cascadeA, writes cascadeB
    //   c=0 (even) -> reads cascadeB, writes cascadeA (always lands in cascadeA!)
    for (int c = static_cast<int>(kCascadeCount) - 1; c >= 0; --c) {
        const bool writeA = ((c & 1) == 0);
        VkImage         dstImg = writeA ? m_cascadeAImg : m_cascadeBImg;
        VkDescriptorSet dstSet = writeA ? m_setWriteA   : m_setWriteB;

        transitionImage(cmd, dstImg,
            VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
            VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

        pc.dimsAndCascade = glm::uvec4(m_giExtent.width, m_giExtent.height, static_cast<uint32_t>(c), 0u);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &dstSet, 0, nullptr);
        vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RadianceCascadesPushConstant), &pc);
        vkCmdDispatch(cmd, gx, gy, 1);

        transitionImage(cmd, dstImg,
            VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }

    // Final Stage 1: Bilateral Resolve Cascade-0 (cascadeA) -> giOutputImg
    transitionImage(cmd, m_giOutputImg,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    pc.dimsAndCascade = glm::uvec4(m_giExtent.width, m_giExtent.height, 0u, 1u);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_setResolve, 0, nullptr);
    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RadianceCascadesPushConstant), &pc);
    vkCmdDispatch(cmd, gx, gy, 1);

    transitionImage(cmd, m_giOutputImg,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

} // namespace Cogent::Renderer
