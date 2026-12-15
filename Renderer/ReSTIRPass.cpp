#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ReSTIRPass.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <array>
#include <stdexcept>

namespace Cogent::Renderer {

VkExtent2D ReSTIRPass::ComputeHalfExtent(VkExtent2D fullExt) {
    // Half-resolution capped at 768x432 so 2x RGBA32F + 1x RGBA16F stays < 14 MB VRAM even at 4K!
    uint32_t w = std::max(64u, (fullExt.width  + 1u) / 2u);
    uint32_t h = std::max(64u, (fullExt.height + 1u) / 2u);
    w = std::min(w, 768u);
    h = std::min(h, 432u);
    return VkExtent2D{ w, h };
}

ReSTIRPass::ReSTIRPass(GraphicsDevice& device, VkExtent2D fullExtent)
    : m_device(device), m_fullExtent(fullExtent), m_halfExtent(ComputeHalfExtent(fullExtent)) {}

ReSTIRPass::~ReSTIRPass() {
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

void ReSTIRPass::init() {
    if (m_initialized) return;
    VkDevice dev = m_device.getDevice();

    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter     = VK_FILTER_LINEAR;
    si.minFilter     = VK_FILTER_LINEAR;
    si.addressModeU  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxAnisotropy = 1.0f;
    si.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    if (vkCreateSampler(dev, &si, nullptr, &m_linearSampler) != VK_SUCCESS) {
        throw std::runtime_error("ReSTIRPass: Failed to create linear sampler!");
    }
    si.magFilter = VK_FILTER_NEAREST;
    si.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(dev, &si, nullptr, &m_nearestSampler) != VK_SUCCESS) {
        throw std::runtime_error("ReSTIRPass: Failed to create nearest sampler!");
    }

    // Bindings:
    // 0: outReservoir   (STORAGE_IMAGE)
    // 1: outDirectLight (STORAGE_IMAGE)
    // 2: inReservoir    (COMBINED_IMAGE_SAMPLER)
    // 3..7: GBuffer Pos/Norm/Alb/Mat/Vel (COMBINED_IMAGE_SAMPLER)
    // 8: LightBuffer    (STORAGE_BUFFER)
    std::array<VkDescriptorSetLayoutBinding, 9> b{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    for (uint32_t i = 2; i <= 7; ++i) {
        b[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    }
    b[8] = { 8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = static_cast<uint32_t>(b.size());
    li.pBindings    = b.data();
    if (vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_setLayout) != VK_SUCCESS) {
        throw std::runtime_error("ReSTIRPass: Failed to create descriptor set layout!");
    }

    // Pool for 2 * MAX_FRAMES sets (stage0 & stage1 per frame-in-flight)
    const uint32_t totalSets = 2u * MAX_FRAMES;
    std::array<VkDescriptorPoolSize, 3> ps{};
    ps[0] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          2u * totalSets };
    ps[1] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 6u * totalSets };
    ps[2] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         1u * totalSets };

    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = static_cast<uint32_t>(ps.size());
    pi.pPoolSizes    = ps.data();
    pi.maxSets       = totalSets;
    if (vkCreateDescriptorPool(dev, &pi, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("ReSTIRPass: Failed to create descriptor pool!");
    }

    std::array<VkDescriptorSetLayout, 4> layouts = { m_setLayout, m_setLayout, m_setLayout, m_setLayout };
    VkDescriptorSet sets[4] = {};
    VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool     = m_descPool;
    ai.descriptorSetCount = 4;
    ai.pSetLayouts        = layouts.data();
    if (vkAllocateDescriptorSets(dev, &ai, sets) != VK_SUCCESS) {
        throw std::runtime_error("ReSTIRPass: Failed to allocate descriptor sets!");
    }
    m_stage0Sets[0] = sets[0];
    m_stage0Sets[1] = sets[1];
    m_stage1Sets[0] = sets[2];
    m_stage1Sets[1] = sets[3];

    auto code = EmbeddedShaders::GetShader("restir_di.comp.spv");
    if (code.empty()) {
        throw std::runtime_error("ReSTIRPass: Missing embedded restir_di.comp.spv!");
    }
    VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

    VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReSTIRPushConstant) };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount         = 1;
    pli.pSetLayouts            = &m_setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges    = &pcr;
    if (vkCreatePipelineLayout(dev, &pli, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("ReSTIRPass: Failed to create pipeline layout!");
    }

    VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = mod;
    cpi.stage.pName  = "main";
    cpi.layout       = m_pipeLayout;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &m_pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("ReSTIRPass: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, mod, nullptr);

    m_initialized        = true;
    m_allocated          = false;
    m_historyValid       = false;
    m_allocatedVramBytes = 0;
    LOG_INFO("ReSTIRPass [FIX-71]: Ready (Lazy Allocation: 0.00 MB VRAM until r.restir_di 1).");
}

void ReSTIRPass::transitionImage(VkCommandBuffer cmd, VkImage img,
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

void ReSTIRPass::createImages() {
    VkDevice dev = m_device.getDevice();
    m_allocatedVramBytes = 0;

    auto makeImg = [&](VkFormat fmt, VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType     = VK_IMAGE_TYPE_2D;
        ii.extent        = { m_halfExtent.width, m_halfExtent.height, 1 };
        ii.mipLevels     = 1;
        ii.arrayLayers   = 1;
        ii.format        = fmt;
        ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples       = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &img) != VK_SUCCESS) {
            throw std::runtime_error("ReSTIRPass: Failed to create reservoir/output image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("ReSTIRPass: Failed to allocate reservoir/output memory!");
        }
        vkBindImageMemory(dev, img, mem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = img;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        vi.format           = fmt;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &view) != VK_SUCCESS) {
            throw std::runtime_error("ReSTIRPass: Failed to create image view!");
        }
    };

    makeImg(VK_FORMAT_R32G32B32A32_SFLOAT, m_resCurrImg,   m_resCurrMem,   m_resCurrView);
    makeImg(VK_FORMAT_R32G32B32A32_SFLOAT, m_resHistImg,   m_resHistMem,   m_resHistView);
    makeImg(VK_FORMAT_R16G16B16A16_SFLOAT, m_directOutImg, m_directOutMem, m_directOutView);

    VkCommandBuffer cmd = m_device.beginSingleTimeCommands();
    VkClearColorValue clearRes = {{ -1.0f, 0.0f, 0.0f, 0.0f }};
    VkClearColorValue clearZero = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
    VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImage imgs[3] = { m_resCurrImg, m_resHistImg, m_directOutImg };
    for (int i = 0; i < 3; ++i) {
        transitionImage(cmd, imgs[i],
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdClearColorImage(cmd, imgs[i], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (i < 2) ? &clearRes : &clearZero, 1, &rng);
        transitionImage(cmd, imgs[i],
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    m_device.endSingleTimeCommands(cmd);

    m_allocated                    = true;
    m_historyValid                 = false;
    m_telemetry.allocated          = true;
    m_telemetry.width              = m_halfExtent.width;
    m_telemetry.height             = m_halfExtent.height;
    m_telemetry.allocatedVramBytes = m_allocatedVramBytes;
}

void ReSTIRPass::destroyImages() {
    VkDevice dev = m_device.getDevice();
    auto killImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        if (view != VK_NULL_HANDLE) { vkDestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
        if (img != VK_NULL_HANDLE)  { vkDestroyImage(dev, img, nullptr);      img = VK_NULL_HANDLE; }
        if (mem != VK_NULL_HANDLE)  { vkFreeMemory(dev, mem, nullptr);        mem = VK_NULL_HANDLE; }
    };
    killImg(m_resCurrImg,   m_resCurrMem,   m_resCurrView);
    killImg(m_resHistImg,   m_resHistMem,   m_resHistView);
    killImg(m_directOutImg, m_directOutMem, m_directOutView);

    m_allocated                    = false;
    m_historyValid                 = false;
    m_allocatedVramBytes           = 0;
    m_telemetry.allocated          = false;
    m_telemetry.allocatedVramBytes = 0;
    m_telemetry.width              = 0;
    m_telemetry.height             = 0;
}

bool ReSTIRPass::ensureAllocated(const GBuffer& gbuffer, VkBuffer lightBuf0, VkBuffer lightBuf1) {
    if (!m_initialized || m_allocated) return false;
    createImages();
    updateDescriptors(gbuffer, lightBuf0, lightBuf1);
    LOG_INFO("ReSTIRPass [FIX-71]: Lazy-Allocated 2x RGBA32F Reservoirs + 1x RGBA16F Direct ("
        + std::to_string(m_halfExtent.width) + "x" + std::to_string(m_halfExtent.height) + ", "
        + std::to_string(static_cast<double>(m_allocatedVramBytes) / (1024.0 * 1024.0)) + " MB VRAM).");
    return true;
}

void ReSTIRPass::releaseResources() {
    if (!m_allocated) return;
    vkDeviceWaitIdle(m_device.getDevice());
    destroyImages();
    LOG_INFO("ReSTIRPass [FIX-71]: Released ReSTIR DI resources (0.00 MB VRAM).");
}

void ReSTIRPass::resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated, VkBuffer lightBuf0, VkBuffer lightBuf1) {
    m_fullExtent = newFullExtent;
    m_halfExtent = ComputeHalfExtent(newFullExtent);
    if (m_allocated) {
        destroyImages();
        createImages();
        if (gbufferIfAllocated && lightBuf0 != VK_NULL_HANDLE) {
            updateDescriptors(*gbufferIfAllocated, lightBuf0, lightBuf1);
        }
    }
}

void ReSTIRPass::updateDescriptors(const GBuffer& gbuffer, VkBuffer lightBuf0, VkBuffer lightBuf1) {
    if (!m_initialized || !m_allocated || lightBuf0 == VK_NULL_HANDLE) return;
    VkDevice dev = m_device.getDevice();

    VkDescriptorImageInfo outCurr  { VK_NULL_HANDLE,   m_resCurrView,   VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo outHist  { VK_NULL_HANDLE,   m_resHistView,   VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo outDir   { VK_NULL_HANDLE,   m_directOutView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo inCurr   { m_nearestSampler, m_resCurrView,   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo inHist   { m_nearestSampler, m_resHistView,   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo posInf   { m_nearestSampler, gbuffer.getPositionImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo nrmInf   { m_nearestSampler, gbuffer.getNormalImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo albInf   { m_nearestSampler, gbuffer.getAlbedoImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo matInf   { m_nearestSampler, gbuffer.getMaterialImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo velInf   { m_nearestSampler, gbuffer.getVelocityImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    VkBuffer lBufs[MAX_FRAMES] = { lightBuf0, (lightBuf1 != VK_NULL_HANDLE) ? lightBuf1 : lightBuf0 };

    auto writeSet = [&](VkDescriptorSet dst, const VkDescriptorImageInfo* outRes, const VkDescriptorImageInfo* inRes, VkBuffer lBuf) {
        VkDescriptorBufferInfo lbInfo{ lBuf, 0, VK_WHOLE_SIZE };
        std::array<VkWriteDescriptorSet, 9> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, outRes, nullptr, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outDir, nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, inRes, nullptr, nullptr };
        w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &posInf, nullptr, nullptr };
        w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &nrmInf, nullptr, nullptr };
        w[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &albInf, nullptr, nullptr };
        w[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &matInf, nullptr, nullptr };
        w[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &velInf, nullptr, nullptr };
        w[8] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, dst, 8, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &lbInfo, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    };

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        writeSet(m_stage0Sets[f], &outCurr, &inHist, lBufs[f]);
        writeSet(m_stage1Sets[f], &outHist, &inCurr, lBufs[f]);
    }
}

void ReSTIRPass::execute(
    VkCommandBuffer cmd,
    uint32_t frameIndex,
    bool enabled,
    uint32_t activeLightCount,
    uint32_t candidateK,
    float intensityScale,
    const glm::vec3& camPos)
{
    m_telemetry.enabled      = enabled && m_allocated;
    m_telemetry.activeLights = activeLightCount;
    if (!enabled || !m_initialized || !m_allocated) return; // True 0 ms when OFF!

    const uint32_t f  = frameIndex % MAX_FRAMES;
    const uint32_t gx = (m_halfExtent.width  + 7u) / 8u;
    const uint32_t gy = (m_halfExtent.height + 7u) / 8u;

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

    // Prepare directOutImg in GENERAL across both stages (bound as storage image in descriptor layout)
    transitionImage(cmd, m_directOutImg,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    // STAGE 0: Initial RIS + Temporal Reuse (reads resHist -> writes resCurr)
    transitionImage(cmd, m_resCurrImg,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    ReSTIRPushConstant pc{};
    pc.dimsAndStage   = glm::uvec4(m_halfExtent.width, m_halfExtent.height, m_frameCounter, 0u);
    pc.lightAndFlags  = glm::uvec4(activeLightCount, std::clamp(candidateK, 4u, 64u), m_historyValid ? 0u : 1u, 4u);
    pc.camPosAndScale = glm::vec4(camPos, std::clamp(intensityScale, 0.0f, 4.0f));

    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_stage0Sets[f], 0, nullptr);
    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReSTIRPushConstant), &pc);
    vkCmdDispatch(cmd, gx, gy, 1);

    // Barrier: resCurr GENERAL -> SHADER_READ_ONLY, resHist SHADER_READ_ONLY -> GENERAL
    transitionImage(cmd, m_resCurrImg,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    transitionImage(cmd, m_resHistImg,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    // STAGE 1: 4-Neighbor Bilateral Spatial Reuse + Direct Light Resolve (reads resCurr -> writes resHist & directOut)
    pc.dimsAndStage.w = 1u;
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_stage1Sets[f], 0, nullptr);
    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReSTIRPushConstant), &pc);
    vkCmdDispatch(cmd, gx, gy, 1);

    // Return both written images cleanly to SHADER_READ_ONLY_OPTIMAL
    transitionImage(cmd, m_resHistImg,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    transitionImage(cmd, m_directOutImg,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    m_historyValid = true;
    m_frameCounter++;
}

} // namespace Cogent::Renderer
