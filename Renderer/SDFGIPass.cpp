#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "SDFGIPass.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace Cogent::Renderer {

VkExtent2D SDFGIPass::ComputeHalfExtent(VkExtent2D fullExt) {
    uint32_t w = std::max(64u, (fullExt.width  + 1u) / 2u);
    uint32_t h = std::max(64u, (fullExt.height + 1u) / 2u);
    w = std::min(w, 768u);
    h = std::min(h, 432u);
    return VkExtent2D{ w, h };
}

SDFGIPass::SDFGIPass(GraphicsDevice& device, VkExtent2D fullExtent)
    : m_device(device), m_fullExtent(fullExtent), m_halfExtent(ComputeHalfExtent(fullExtent)) {
    m_telemetry.gridResolution = kGridRes;
    m_telemetry.mipLevels      = kMipLevels;
}

SDFGIPass::~SDFGIPass() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    destroyGpuResources();

    if (m_pipeline != VK_NULL_HANDLE)       vkDestroyPipeline(dev, m_pipeline, nullptr);
    if (m_pipeLayout != VK_NULL_HANDLE)     vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr);
    if (m_descPool != VK_NULL_HANDLE)       vkDestroyDescriptorPool(dev, m_descPool, nullptr);
    if (m_setLayout != VK_NULL_HANDLE)      vkDestroyDescriptorSetLayout(dev, m_setLayout, nullptr);
    if (m_linearSampler != VK_NULL_HANDLE)  vkDestroySampler(dev, m_linearSampler, nullptr);
    if (m_nearestSampler != VK_NULL_HANDLE) vkDestroySampler(dev, m_nearestSampler, nullptr);
}

void SDFGIPass::init() {
    if (m_initialized) return;
    VkDevice dev = m_device.getDevice();

    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter     = VK_FILTER_LINEAR;
    si.minFilter     = VK_FILTER_LINEAR;
    si.mipmapMode    = VK_SAMPLER_MIPMAP_MODE_LINEAR;
    si.addressModeU  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeV  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.addressModeW  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    si.maxLod        = static_cast<float>(kMipLevels - 1);
    si.maxAnisotropy = 1.0f;
    si.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    if (vkCreateSampler(dev, &si, nullptr, &m_linearSampler) != VK_SUCCESS) {
        throw std::runtime_error("SDFGIPass: Failed to create linear sampler!");
    }
    si.magFilter  = VK_FILTER_NEAREST;
    si.minFilter  = VK_FILTER_NEAREST;
    si.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    if (vkCreateSampler(dev, &si, nullptr, &m_nearestSampler) != VK_SUCCESS) {
        throw std::runtime_error("SDFGIPass: Failed to create nearest sampler!");
    }

    // Bindings: 0=outVoxelMip(3D), 1=outSdf3D(3D), 2=outGI2D(2D),
    //           3=inVoxelRad3D, 4=inSdf3D, 5=gPos, 6=gNorm, 7=gAlb, 8=boxSSBO
    std::array<VkDescriptorSetLayoutBinding, 9> b{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    for (uint32_t i = 3; i <= 7; ++i) {
        b[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    }
    b[8] = { 8, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = static_cast<uint32_t>(b.size());
    li.pBindings    = b.data();
    if (vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_setLayout) != VK_SUCCESS) {
        throw std::runtime_error("SDFGIPass: Failed to create descriptor set layout!");
    }

    std::array<VkDescriptorPoolSize, 3> ps{};
    ps[0] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          3u * kMipLevels };
    ps[1] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 5u * kMipLevels };
    ps[2] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         1u * kMipLevels };
    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = static_cast<uint32_t>(ps.size());
    pi.pPoolSizes    = ps.data();
    pi.maxSets       = kMipLevels;
    if (vkCreateDescriptorPool(dev, &pi, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("SDFGIPass: Failed to create descriptor pool!");
    }

    std::array<VkDescriptorSetLayout, kMipLevels> layouts{};
    layouts.fill(m_setLayout);
    VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool     = m_descPool;
    ai.descriptorSetCount = kMipLevels;
    ai.pSetLayouts        = layouts.data();
    if (vkAllocateDescriptorSets(dev, &ai, m_mipSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("SDFGIPass: Failed to allocate descriptor sets!");
    }

    auto code = EmbeddedShaders::GetShader("sdfgi_cone.comp.spv");
    if (code.empty()) {
        throw std::runtime_error("SDFGIPass: Missing embedded sdfgi_cone.comp.spv!");
    }
    VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

    VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SDFGIPushConstant) };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount         = 1;
    pli.pSetLayouts            = &m_setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges    = &pcr;
    if (vkCreatePipelineLayout(dev, &pli, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("SDFGIPass: Failed to create pipeline layout!");
    }

    VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = mod;
    cpi.stage.pName  = "main";
    cpi.layout       = m_pipeLayout;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &m_pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("SDFGIPass: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, mod, nullptr);

    m_initialized        = true;
    m_allocated          = false;
    m_allocatedVramBytes = 0;
    LOG_INFO("SDFGIPass [FIX-73]: Ready (Lazy Allocation: 0.00 MB VRAM until r.sdfgi 1).");
}

void SDFGIPass::transitionImage(VkCommandBuffer cmd, VkImage img,
                                uint32_t baseMip, uint32_t mipCount,
                                VkImageLayout oldL, VkImageLayout newL,
                                VkAccessFlags srcA, VkAccessFlags dstA,
                                VkPipelineStageFlags srcS, VkPipelineStageFlags dstS) {
    VkImageMemoryBarrier b{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
    b.oldLayout = oldL;
    b.newLayout = newL;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, baseMip, mipCount, 0, 1 };
    b.srcAccessMask = srcA;
    b.dstAccessMask = dstA;
    vkCmdPipelineBarrier(cmd, srcS, dstS, 0, 0, nullptr, 0, nullptr, 1, &b);
}

void SDFGIPass::createGpuResources() {
    VkDevice dev = m_device.getDevice();
    m_allocatedVramBytes = 0;

    // 1. 64^3 7-mip 3D Radiance+Opacity Volume
    {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType     = VK_IMAGE_TYPE_3D;
        ii.extent        = { kGridRes, kGridRes, kGridRes };
        ii.mipLevels     = kMipLevels;
        ii.arrayLayers   = 1;
        ii.format        = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples       = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &m_voxelRadImg) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create 3D voxel radiance image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, m_voxelRadImg, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &m_voxelRadMem) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to allocate 3D voxel radiance memory!");
        }
        vkBindImageMemory(dev, m_voxelRadImg, m_voxelRadMem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = m_voxelRadImg;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_3D;
        vi.format           = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &m_voxelRadFullView) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create full 3D voxel view!");
        }
        for (uint32_t m = 0; m < kMipLevels; ++m) {
            vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, m, 1, 0, 1 };
            if (vkCreateImageView(dev, &vi, nullptr, &m_voxelRadMipViews[m]) != VK_SUCCESS) {
                throw std::runtime_error("SDFGIPass: Failed to create 3D voxel mip view!");
            }
        }
    }

    // 2. 64^3 3D Signed Distance Field (R32_SFLOAT)
    {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType     = VK_IMAGE_TYPE_3D;
        ii.extent        = { kGridRes, kGridRes, kGridRes };
        ii.mipLevels     = 1;
        ii.arrayLayers   = 1;
        ii.format        = VK_FORMAT_R32_SFLOAT;
        ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples       = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &m_voxelSdfImg) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create 3D SDF image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, m_voxelSdfImg, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &m_voxelSdfMem) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to allocate 3D SDF memory!");
        }
        vkBindImageMemory(dev, m_voxelSdfImg, m_voxelSdfMem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = m_voxelSdfImg;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_3D;
        vi.format           = VK_FORMAT_R32_SFLOAT;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &m_voxelSdfView) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create 3D SDF view!");
        }
    }

    // 3. Half-Res 2D GI + DFAO Output (R16G16B16A16_SFLOAT)
    {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType     = VK_IMAGE_TYPE_2D;
        ii.extent        = { m_halfExtent.width, m_halfExtent.height, 1 };
        ii.mipLevels     = 1;
        ii.arrayLayers   = 1;
        ii.format        = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.tiling        = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples       = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &m_giOutImg) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create 2D GI output image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, m_giOutImg, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &m_giOutMem) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to allocate 2D GI output memory!");
        }
        vkBindImageMemory(dev, m_giOutImg, m_giOutMem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = m_giOutImg;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        vi.format           = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &m_giOutView) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create 2D GI output view!");
        }
    }

    // 4. Scene Voxel Box SSBO (256 * 48B = 12 KB)
    {
        VkDeviceSize sz = sizeof(VoxelBoxGPU) * kMaxVoxelBoxes;
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size        = sz;
        bi.usage       = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bi, nullptr, &m_boxBuf) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to create VoxelBox SSBO!");
        }
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(dev, m_boxBuf, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &m_boxMem) != VK_SUCCESS) {
            throw std::runtime_error("SDFGIPass: Failed to allocate VoxelBox SSBO memory!");
        }
        vkBindBufferMemory(dev, m_boxBuf, m_boxMem, 0);
        vkMapMemory(dev, m_boxMem, 0, sz, 0, &m_boxMapped);
        std::memset(m_boxMapped, 0, static_cast<size_t>(sz));
        m_allocatedVramBytes += mr.size;
    }

    // Clear all 3 images cleanly and place in GENERAL (3D volumes stay GENERAL during Stage 0/1/2 cleanly!)
    // Wait: Vulkan allows GENERAL for both STORAGE_IMAGE and COMBINED_IMAGE_SAMPLER, which avoids
    // per-mip layout conflicts when sampling mip (m-1) while writing mip (m) of the SAME VkImage!
    VkCommandBuffer cmd = m_device.beginSingleTimeCommands();
    VkClearColorValue zeroClear = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
    VkClearColorValue oneAO     = {{ 0.0f, 0.0f, 0.0f, 1.0f }};
    VkClearColorValue farSdf    = {{ 50.0f, 0.0f, 0.0f, 0.0f }};

    transitionImage(cmd, m_voxelRadImg, 0, kMipLevels,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageSubresourceRange radRng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, kMipLevels, 0, 1 };
    vkCmdClearColorImage(cmd, m_voxelRadImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &radRng);
    transitionImage(cmd, m_voxelRadImg, 0, kMipLevels,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    transitionImage(cmd, m_voxelSdfImg, 0, 1,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    VkImageSubresourceRange oneRng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    vkCmdClearColorImage(cmd, m_voxelSdfImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &farSdf, 1, &oneRng);
    transitionImage(cmd, m_voxelSdfImg, 0, 1,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    transitionImage(cmd, m_giOutImg, 0, 1,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdClearColorImage(cmd, m_giOutImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &oneAO, 1, &oneRng);
    transitionImage(cmd, m_giOutImg, 0, 1,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    m_device.endSingleTimeCommands(cmd);

    m_allocated                    = true;
    m_telemetry.allocated          = true;
    m_telemetry.allocatedVramBytes = m_allocatedVramBytes;
}

void SDFGIPass::destroyGpuResources() {
    VkDevice dev = m_device.getDevice();
    for (uint32_t m = 0; m < kMipLevels; ++m) {
        if (m_voxelRadMipViews[m] != VK_NULL_HANDLE) {
            vkDestroyImageView(dev, m_voxelRadMipViews[m], nullptr);
            m_voxelRadMipViews[m] = VK_NULL_HANDLE;
        }
    }
    if (m_voxelRadFullView != VK_NULL_HANDLE) { vkDestroyImageView(dev, m_voxelRadFullView, nullptr); m_voxelRadFullView = VK_NULL_HANDLE; }
    if (m_voxelRadImg != VK_NULL_HANDLE)      { vkDestroyImage(dev, m_voxelRadImg, nullptr);          m_voxelRadImg = VK_NULL_HANDLE; }
    if (m_voxelRadMem != VK_NULL_HANDLE)      { vkFreeMemory(dev, m_voxelRadMem, nullptr);            m_voxelRadMem = VK_NULL_HANDLE; }

    if (m_voxelSdfView != VK_NULL_HANDLE) { vkDestroyImageView(dev, m_voxelSdfView, nullptr); m_voxelSdfView = VK_NULL_HANDLE; }
    if (m_voxelSdfImg != VK_NULL_HANDLE)  { vkDestroyImage(dev, m_voxelSdfImg, nullptr);      m_voxelSdfImg = VK_NULL_HANDLE; }
    if (m_voxelSdfMem != VK_NULL_HANDLE)  { vkFreeMemory(dev, m_voxelSdfMem, nullptr);        m_voxelSdfMem = VK_NULL_HANDLE; }

    if (m_giOutView != VK_NULL_HANDLE) { vkDestroyImageView(dev, m_giOutView, nullptr); m_giOutView = VK_NULL_HANDLE; }
    if (m_giOutImg != VK_NULL_HANDLE)  { vkDestroyImage(dev, m_giOutImg, nullptr);      m_giOutImg = VK_NULL_HANDLE; }
    if (m_giOutMem != VK_NULL_HANDLE)  { vkFreeMemory(dev, m_giOutMem, nullptr);        m_giOutMem = VK_NULL_HANDLE; }

    if (m_boxMapped && m_boxMem != VK_NULL_HANDLE) { vkUnmapMemory(dev, m_boxMem); m_boxMapped = nullptr; }
    if (m_boxBuf != VK_NULL_HANDLE) { vkDestroyBuffer(dev, m_boxBuf, nullptr); m_boxBuf = VK_NULL_HANDLE; }
    if (m_boxMem != VK_NULL_HANDLE) { vkFreeMemory(dev, m_boxMem, nullptr);    m_boxMem = VK_NULL_HANDLE; }

    m_allocated                    = false;
    m_allocatedVramBytes           = 0;
    m_telemetry.allocated          = false;
    m_telemetry.allocatedVramBytes = 0;
}

bool SDFGIPass::ensureAllocated(const GBuffer& gbuffer) {
    if (!m_initialized || m_allocated) return false;
    createGpuResources();
    updateGBufferDescriptors(gbuffer);
    LOG_INFO("SDFGIPass [FIX-73]: Lazy-Allocated 64^3 7-Mip SVO Radiance + 64^3 3D SDF + 2D GI/DFAO ("
        + std::to_string(static_cast<double>(m_allocatedVramBytes) / (1024.0 * 1024.0)) + " MB VRAM).");
    return true;
}

void SDFGIPass::releaseResources() {
    if (!m_allocated) return;
    vkDeviceWaitIdle(m_device.getDevice());
    destroyGpuResources();
    LOG_INFO("SDFGIPass [FIX-73]: Released SVO/SDFGI resources (0.00 MB VRAM).");
}

void SDFGIPass::resize(VkExtent2D newFullExtent, const GBuffer* gbufferIfAllocated) {
    m_fullExtent = newFullExtent;
    m_halfExtent = ComputeHalfExtent(newFullExtent);
    if (m_allocated) {
        destroyGpuResources();
        createGpuResources();
        if (gbufferIfAllocated) {
            updateGBufferDescriptors(*gbufferIfAllocated);
        }
    }
}

void SDFGIPass::updateGBufferDescriptors(const GBuffer& gbuffer) {
    if (!m_initialized || !m_allocated) return;
    VkDevice dev = m_device.getDevice();

    // 3D volumes use VK_IMAGE_LAYOUT_GENERAL for both storage and sampled views (0 layout-mismatch VUIDs!)
    VkDescriptorImageInfo outSdfInf { VK_NULL_HANDLE,   m_voxelSdfView,    VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo outGIInf  { VK_NULL_HANDLE,   m_giOutView,       VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo inRadInf  { m_linearSampler,  m_voxelRadFullView,VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo inSdfInf  { m_linearSampler,  m_voxelSdfView,    VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo posInf    { m_nearestSampler, gbuffer.getPositionImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo nrmInf    { m_nearestSampler, gbuffer.getNormalImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo albInf    { m_nearestSampler, gbuffer.getAlbedoImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorBufferInfo boxInf   { m_boxBuf, 0, VK_WHOLE_SIZE };

    for (uint32_t m = 0; m < kMipLevels; ++m) {
        VkDescriptorImageInfo outMipInf{ VK_NULL_HANDLE, m_voxelRadMipViews[m], VK_IMAGE_LAYOUT_GENERAL };
        std::array<VkWriteDescriptorSet, 9> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outMipInf, nullptr, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outSdfInf, nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &outGIInf,  nullptr, nullptr };
        w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &inRadInf, nullptr, nullptr };
        w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &inSdfInf, nullptr, nullptr };
        w[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &posInf,   nullptr, nullptr };
        w[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &nrmInf,   nullptr, nullptr };
        w[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &albInf,   nullptr, nullptr };
        w[8] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 8, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &boxInf, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    }
}

void SDFGIPass::syncSceneBoxes(const std::vector<GameObject>& gameObjects, uint32_t layerMask, const glm::vec3& cameraCenter) {
    if (!m_allocated || !m_boxMapped) return;

    // Snap voxel volume around camera in 2m increments to prevent voxel swimming
    glm::vec3 snapped = glm::floor(cameraCenter / 2.0f) * 2.0f;
    m_gridMin = snapped - glm::vec3(16.0f, 16.0f, 8.0f);
    m_gridMax = snapped + glm::vec3(16.0f, 16.0f, 24.0f);

    m_cpuBoxes.clear();
    for (const auto& obj : gameObjects) {
        if (!obj.visible || obj.meshID == MESH_EMPTY) continue;
        if ((layerMask & (1u << (obj.layer & 31u))) == 0u) continue;
        if (m_cpuBoxes.size() >= kMaxVoxelBoxes) break;

        glm::vec3 c = (obj.aabbMin + obj.aabbMax) * 0.5f;
        glm::vec3 h = glm::max((obj.aabbMax - obj.aabbMin) * 0.5f, glm::vec3(0.15f));
        glm::vec3 linCol(
            std::pow(std::clamp(obj.color.r, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.g, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.b, 0.0f, 1.0f), 2.2f));
        float emiss = obj.emissive;
        if (obj.isLight && obj.lightType != 0) {
            linCol = glm::clamp(obj.lightColor, glm::vec3(0.0f), glm::vec3(1.0f));
            emiss  = std::max(emiss, obj.lightIntensity * 2.0f);
        }

        VoxelBoxGPU bx{};
        bx.centerAndEmiss = glm::vec4(c, emiss);
        bx.halfExtAndPad  = glm::vec4(h, 0.0f);
        bx.albedoAndRough = glm::vec4(linCol, std::clamp(obj.roughness, 0.04f, 1.0f));
        m_cpuBoxes.push_back(bx);
    }

    m_boxCount           = static_cast<uint32_t>(m_cpuBoxes.size());
    m_telemetry.boxCount = m_boxCount;
    if (!m_cpuBoxes.empty()) {
        std::memcpy(m_boxMapped, m_cpuBoxes.data(), m_cpuBoxes.size() * sizeof(VoxelBoxGPU));
    }
}

void SDFGIPass::execute(
    VkCommandBuffer cmd,
    bool enabled,
    float giIntensity,
    float dfaoStrength,
    const glm::vec3& sunDir,
    float sunIntensity)
{
    m_telemetry.enabled = enabled && m_allocated;
    if (!enabled || !m_initialized || !m_allocated) return; // True 0 ms when OFF!

    const float voxSz = (m_gridMax.x - m_gridMin.x) / static_cast<float>(kGridRes);
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

    // Put giOutImg into GENERAL before Stage 0/1/2 (bound as binding 2 storage image!)
    transitionImage(cmd, m_giOutImg, 0, 1,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    SDFGIPushConstant pc{};
    pc.gridMinAndVoxelSz = glm::vec4(m_gridMin, voxSz);
    pc.gridMaxAndBoxCnt  = glm::vec4(m_gridMax, static_cast<float>(m_boxCount));
    pc.sunDirAndInt      = glm::vec4(sunDir, sunIntensity);
    pc.giParams          = glm::vec4(std::clamp(giIntensity, 0.0f, 3.0f), std::clamp(dfaoStrength, 0.0f, 1.0f),
                                     static_cast<float>(kGridRes), static_cast<float>(kMipLevels - 1));

    // STAGE 0: Voxelize scene boxes into 64^3 Mip-0 Radiance + 64^3 Exact 3D SDF
    pc.dimsAndStage = glm::uvec4(kGridRes, kGridRes, kGridRes, 0u);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_mipSets[0], 0, nullptr);
    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SDFGIPushConstant), &pc);
    vkCmdDispatch(cmd, kGridRes / 4u, kGridRes / 4u, kGridRes / 4u);

    VkMemoryBarrier mb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER };
    mb.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;

    // STAGE 1: 3D Octree Mipmap Downsample Chain (Mip 1..6: 32 -> 16 -> 8 -> 4 -> 2 -> 1)
    for (uint32_t m = 1; m < kMipLevels; ++m) {
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                             0, 1, &mb, 0, nullptr, 0, nullptr);
        uint32_t dstDim = kGridRes >> m;
        uint32_t g      = std::max(1u, (dstDim + 3u) / 4u);
        pc.dimsAndStage = glm::uvec4(dstDim, dstDim, m - 1u, 1u);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_mipSets[m], 0, nullptr);
        vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SDFGIPushConstant), &pc);
        vkCmdDispatch(cmd, g, g, g);
    }

    // Barrier before Stage 2 Cone Tracing
    vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, nullptr, 0, nullptr);

    // STAGE 2: Screen-Space 5-Cone Voxel Cone Tracing + DFAO
    pc.dimsAndStage = glm::uvec4(m_halfExtent.width, m_halfExtent.height, 1u, 2u);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_mipSets[0], 0, nullptr);
    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(SDFGIPushConstant), &pc);
    vkCmdDispatch(cmd, (m_halfExtent.width + 3u) / 4u, (m_halfExtent.height + 3u) / 4u, 1u);

    transitionImage(cmd, m_giOutImg, 0, 1,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
}

} // namespace Cogent::Renderer
