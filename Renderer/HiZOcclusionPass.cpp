#include "HiZOcclusionPass.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace Cogent::Renderer {

namespace {

struct HiZPushData {
    int32_t srcW = 0;
    int32_t srcH = 0;
    int32_t dstW = 0;
    int32_t dstH = 0;
};

uint32_t PrevPow2(uint32_t v) {
    if (v <= 1u) return 1u;
    uint32_t p = 1u;
    while ((p << 1u) <= v) p <<= 1u;
    return p;
}

} // anonymous namespace

HiZOcclusionPass::HiZOcclusionPass(GraphicsDevice& device)
    : m_device(device) {}

HiZOcclusionPass::~HiZOcclusionPass() {
    cleanupAll();
}

void HiZOcclusionPass::init(VkExtent2D viewportExtent, VkImageView gbufferDepthView) {
    if (m_initialized) return;

    VkDevice dev = m_device.getDevice();

    // Create nearest-clamped sampler for exact Hi-Z depth reduction
    VkSamplerCreateInfo sInfo{};
    sInfo.sType        = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sInfo.magFilter    = VK_FILTER_NEAREST;
    sInfo.minFilter    = VK_FILTER_NEAREST;
    sInfo.mipmapMode   = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.maxLod       = 16.0f;
    if (vkCreateSampler(dev, &sInfo, nullptr, &m_sampler) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create sampler!");
    }

    // Descriptor set layout: binding 0 = srcDepth (sampler2D), binding 1 = dstMip (r32f storage image)
    std::array<VkDescriptorSetLayoutBinding, 2> bindings{};
    bindings[0] = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    bindings[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo dslInfo{};
    dslInfo.sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    dslInfo.bindingCount = static_cast<uint32_t>(bindings.size());
    dslInfo.pBindings    = bindings.data();
    if (vkCreateDescriptorSetLayout(dev, &dslInfo, nullptr, &m_descLayout) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create descriptor set layout!");
    }

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcRange.offset     = 0;
    pcRange.size       = sizeof(HiZPushData);

    VkPipelineLayoutCreateInfo plInfo{};
    plInfo.sType                  = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    plInfo.setLayoutCount         = 1;
    plInfo.pSetLayouts            = &m_descLayout;
    plInfo.pushConstantRangeCount = 1;
    plInfo.pPushConstantRanges    = &pcRange;
    if (vkCreatePipelineLayout(dev, &plInfo, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create pipeline layout!");
    }

    auto code = EmbeddedShaders::GetShader("Shaders/hiz_build.comp.spv");
    if (code.empty()) {
        throw std::runtime_error("HiZOcclusionPass: Missing embedded Shaders/hiz_build.comp.spv!");
    }
    VkShaderModuleCreateInfo smInfo{};
    smInfo.sType    = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    smInfo.codeSize = code.size();
    smInfo.pCode    = reinterpret_cast<const uint32_t*>(code.data());
    VkShaderModule mod = VK_NULL_HANDLE;
    if (vkCreateShaderModule(dev, &smInfo, nullptr, &mod) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create shader module!");
    }

    VkComputePipelineCreateInfo cpInfo{};
    cpInfo.sType        = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
    cpInfo.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpInfo.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    cpInfo.stage.module = mod;
    cpInfo.stage.pName  = "main";
    cpInfo.layout       = m_pipeLayout;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpInfo, nullptr, &m_pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("HiZOcclusionPass: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, mod, nullptr);

    createPyramidImage(viewportExtent);
    createPipelineAndDescriptors(gbufferDepthView);

    m_initialized = true;
    LOG_INFO("HiZOcclusionPass [FIX-61]: Initialized Conservative Max-Depth Pyramid ("
             + std::to_string(m_baseExtent.width) + "x" + std::to_string(m_baseExtent.height)
             + ", " + std::to_string(m_mipLevels) + " mips).");
}

void HiZOcclusionPass::resize(VkExtent2D newExtent, VkImageView gbufferDepthView) {
    if (!m_initialized) {
        init(newExtent, gbufferDepthView);
        return;
    }
    cleanupResources();
    createPyramidImage(newExtent);
    createPipelineAndDescriptors(gbufferDepthView);
}

void HiZOcclusionPass::createPyramidImage(VkExtent2D viewportExtent) {
    VkDevice dev = m_device.getDevice();
    m_srcExtent = { std::max(2u, viewportExtent.width), std::max(2u, viewportExtent.height) };
    m_baseExtent = {
        std::max(1u, PrevPow2(m_srcExtent.width  / 2u)),
        std::max(1u, PrevPow2(m_srcExtent.height / 2u))
    };
    const uint32_t maxDim = std::max(m_baseExtent.width, m_baseExtent.height);
    m_mipLevels = static_cast<uint32_t>(std::floor(std::log2(static_cast<double>(maxDim)))) + 1u;

    VkImageCreateInfo imgInfo{};
    imgInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imgInfo.imageType     = VK_IMAGE_TYPE_2D;
    imgInfo.format        = VK_FORMAT_R32_SFLOAT;
    imgInfo.extent        = { m_baseExtent.width, m_baseExtent.height, 1 };
    imgInfo.mipLevels     = m_mipLevels;
    imgInfo.arrayLayers   = 1;
    imgInfo.samples       = VK_SAMPLE_COUNT_1_BIT;
    imgInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imgInfo.usage         = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    imgInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    imgInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;

    if (vkCreateImage(dev, &imgInfo, nullptr, &m_image) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create Hi-Z pyramid image!");
    }

    VkMemoryRequirements req{};
    vkGetImageMemoryRequirements(dev, m_image, &req);
    VkMemoryAllocateInfo aInfo{};
    aInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    aInfo.allocationSize  = req.size;
    aInfo.memoryTypeIndex = m_device.findMemoryType(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (vkAllocateMemory(dev, &aInfo, nullptr, &m_memory) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to allocate Hi-Z memory!");
    }
    vkBindImageMemory(dev, m_image, m_memory, 0);

    // Full pyramid view (all mips)
    VkImageViewCreateInfo fvInfo{};
    fvInfo.sType                           = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    fvInfo.image                           = m_image;
    fvInfo.viewType                        = VK_IMAGE_VIEW_TYPE_2D;
    fvInfo.format                          = VK_FORMAT_R32_SFLOAT;
    fvInfo.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
    fvInfo.subresourceRange.baseMipLevel   = 0;
    fvInfo.subresourceRange.levelCount     = m_mipLevels;
    fvInfo.subresourceRange.baseArrayLayer = 0;
    fvInfo.subresourceRange.layerCount     = 1;
    if (vkCreateImageView(dev, &fvInfo, nullptr, &m_fullView) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create full pyramid view!");
    }

    // Per-mip individual views for iterative downsample compute passes
    m_mipViews.resize(m_mipLevels, VK_NULL_HANDLE);
    for (uint32_t m = 0; m < m_mipLevels; ++m) {
        VkImageViewCreateInfo mvInfo = fvInfo;
        mvInfo.subresourceRange.baseMipLevel = m;
        mvInfo.subresourceRange.levelCount   = 1;
        if (vkCreateImageView(dev, &mvInfo, nullptr, &m_mipViews[m]) != VK_SUCCESS) {
            throw std::runtime_error("HiZOcclusionPass: Failed to create mip view!");
        }
    }
}

void HiZOcclusionPass::createPipelineAndDescriptors(VkImageView gbufferDepthView) {
    VkDevice dev = m_device.getDevice();

    std::array<VkDescriptorPoolSize, 2> pSizes{};
    pSizes[0] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, m_mipLevels };
    pSizes[1] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          m_mipLevels };

    VkDescriptorPoolCreateInfo dpInfo{};
    dpInfo.sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    dpInfo.poolSizeCount = static_cast<uint32_t>(pSizes.size());
    dpInfo.pPoolSizes    = pSizes.data();
    dpInfo.maxSets       = m_mipLevels;
    if (vkCreateDescriptorPool(dev, &dpInfo, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to create descriptor pool!");
    }

    std::vector<VkDescriptorSetLayout> layouts(m_mipLevels, m_descLayout);
    m_mipSets.resize(m_mipLevels, VK_NULL_HANDLE);
    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool     = m_descPool;
    allocInfo.descriptorSetCount = m_mipLevels;
    allocInfo.pSetLayouts        = layouts.data();
    if (vkAllocateDescriptorSets(dev, &allocInfo, m_mipSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("HiZOcclusionPass: Failed to allocate mip descriptor sets!");
    }

    for (uint32_t m = 0; m < m_mipLevels; ++m) {
        VkDescriptorImageInfo srcInfo{};
        srcInfo.sampler     = m_sampler;
        srcInfo.imageView   = (m == 0) ? gbufferDepthView : m_mipViews[m - 1];
        srcInfo.imageLayout = (m == 0) ? VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

        VkDescriptorImageInfo dstInfo{};
        dstInfo.sampler     = VK_NULL_HANDLE;
        dstInfo.imageView   = m_mipViews[m];
        dstInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;

        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &srcInfo, nullptr, nullptr };
        writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_mipSets[m], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          &dstInfo, nullptr, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
    }
}

void HiZOcclusionPass::execute(VkCommandBuffer cmd) {
    if (!m_initialized || m_mipLevels == 0) return;

    auto mipBarrier = [&](uint32_t mip, VkImageLayout oldL, VkImageLayout newL, VkAccessFlags srcA, VkAccessFlags dstA) {
        VkImageMemoryBarrier b{};
        b.sType                           = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout                       = oldL;
        b.newLayout                       = newL;
        b.srcQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex             = VK_QUEUE_FAMILY_IGNORED;
        b.image                           = m_image;
        b.subresourceRange.aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.baseMipLevel   = mip;
        b.subresourceRange.levelCount     = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount     = 1;
        b.srcAccessMask                   = srcA;
        b.dstAccessMask                   = dstA;
        return b;
    };

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);

    uint32_t curSrcW = m_srcExtent.width;
    uint32_t curSrcH = m_srcExtent.height;
    uint32_t curDstW = m_baseExtent.width;
    uint32_t curDstH = m_baseExtent.height;

    for (uint32_t m = 0; m < m_mipLevels; ++m) {
        VkImageMemoryBarrier toGen = mipBarrier(m, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT);
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &toGen);

        HiZPushData pc{ static_cast<int32_t>(curSrcW), static_cast<int32_t>(curSrcH), static_cast<int32_t>(curDstW), static_cast<int32_t>(curDstH) };
        vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(HiZPushData), &pc);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_mipSets[m], 0, nullptr);
        vkCmdDispatch(cmd, (curDstW + 7u) / 8u, (curDstH + 7u) / 8u, 1u);

        VkImageMemoryBarrier toRead = mipBarrier(m, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                                 VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT);
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                             0, 0, nullptr, 0, nullptr, 1, &toRead);

        curSrcW = curDstW;
        curSrcH = curDstH;
        curDstW = std::max(1u, curDstW >> 1u);
        curDstH = std::max(1u, curDstH >> 1u);
    }
}

HiZOcclusionPass::CpuHiZPyramid HiZOcclusionPass::BuildCpuPyramid(const std::vector<float>& depthBuffer, int width, int height) {
    CpuHiZPyramid pyr{};
    if (width <= 0 || height <= 0 || depthBuffer.size() < static_cast<size_t>(width * height)) return pyr;
    pyr.baseW = width;
    pyr.baseH = height;
    pyr.mips.push_back(depthBuffer);

    int curW = width, curH = height;
    while (curW > 1 || curH > 1) {
        int nextW = std::max(1, curW / 2);
        int nextH = std::max(1, curH / 2);
        const auto& prev = pyr.mips.back();
        std::vector<float> next(static_cast<size_t>(nextW * nextH), 1.0f);
        for (int y = 0; y < nextH; ++y) {
            for (int x = 0; x < nextW; ++x) {
                int x0 = std::min(x * 2,     curW - 1);
                int x1 = std::min(x * 2 + 1, curW - 1);
                int y0 = std::min(y * 2,     curH - 1);
                int y1 = std::min(y * 2 + 1, curH - 1);
                float d00 = prev[static_cast<size_t>(y0 * curW + x0)];
                float d10 = prev[static_cast<size_t>(y0 * curW + x1)];
                float d01 = prev[static_cast<size_t>(y1 * curW + x0)];
                float d11 = prev[static_cast<size_t>(y1 * curW + x1)];
                next[static_cast<size_t>(y * nextW + x)] = std::max(std::max(d00, d10), std::max(d01, d11));
            }
        }
        pyr.mips.push_back(std::move(next));
        curW = nextW;
        curH = nextH;
    }
    return pyr;
}

bool HiZOcclusionPass::TestAABBOccluded(
    const glm::vec3&     aabbMin,
    const glm::vec3&     aabbMax,
    const glm::mat4&     viewProj,
    const CpuHiZPyramid& pyramid
) {
    if (pyramid.mips.empty() || pyramid.baseW <= 0 || pyramid.baseH <= 0) return false;

    float minU = 1.0f, maxU = 0.0f, minV = 1.0f, maxV = 0.0f;
    float minDepth = 1.0f;

    for (int i = 0; i < 8; ++i) {
        glm::vec3 c(
            (i & 1) ? aabbMax.x : aabbMin.x,
            (i & 2) ? aabbMax.y : aabbMin.y,
            (i & 4) ? aabbMax.z : aabbMin.z
        );
        glm::vec4 clip = viewProj * glm::vec4(c, 1.0f);
        if (clip.w <= 1e-4f) return false; // Intersects near plane -> conservatively visible!
        glm::vec3 ndc = glm::vec3(clip) / clip.w;
        float u = ndc.x * 0.5f + 0.5f;
        float v = ndc.y * 0.5f + 0.5f;
        minU = std::min(minU, u);
        maxU = std::max(maxU, u);
        minV = std::min(minV, v);
        maxV = std::max(maxV, v);
        minDepth = std::min(minDepth, ndc.z);
    }

    if (maxU < 0.0f || minU > 1.0f || maxV < 0.0f || minV > 1.0f) return false;
    minU = std::clamp(minU, 0.0f, 1.0f);
    maxU = std::clamp(maxU, 0.0f, 1.0f);
    minV = std::clamp(minV, 0.0f, 1.0f);
    maxV = std::clamp(maxV, 0.0f, 1.0f);

    float spanPx = std::max((maxU - minU) * static_cast<float>(pyramid.baseW),
                            (maxV - minV) * static_cast<float>(pyramid.baseH));
    int mip = std::clamp(static_cast<int>(std::ceil(std::log2(std::max(spanPx, 1.0f)))),
                         0, static_cast<int>(pyramid.mips.size()) - 1);

    int mw = std::max(1, pyramid.baseW >> mip);
    int mh = std::max(1, pyramid.baseH >> mip);
    const auto& buf = pyramid.mips[static_cast<size_t>(mip)];

    int x0 = std::clamp(static_cast<int>(minU * static_cast<float>(mw)), 0, mw - 1);
    int x1 = std::clamp(static_cast<int>(maxU * static_cast<float>(mw)), 0, mw - 1);
    int y0 = std::clamp(static_cast<int>(minV * static_cast<float>(mh)), 0, mh - 1);
    int y1 = std::clamp(static_cast<int>(maxV * static_cast<float>(mh)), 0, mh - 1);

    float maxOcclDepth = 0.0f;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            maxOcclDepth = std::max(maxOcclDepth, buf[static_cast<size_t>(y * mw + x)]);
        }
    }

    // Standard Vulkan [0,1] depth: if closest corner of AABB is strictly farther than farthest occluder -> 100% occluded!
    return (minDepth > maxOcclDepth + 1e-4f);
}

void HiZOcclusionPass::cleanupResources() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;
    if (m_descPool != VK_NULL_HANDLE) { vkDestroyDescriptorPool(dev, m_descPool, nullptr); m_descPool = VK_NULL_HANDLE; }
    m_mipSets.clear();
    for (auto v : m_mipViews) if (v != VK_NULL_HANDLE) vkDestroyImageView(dev, v, nullptr);
    m_mipViews.clear();
    if (m_fullView != VK_NULL_HANDLE) { vkDestroyImageView(dev, m_fullView, nullptr); m_fullView = VK_NULL_HANDLE; }
    if (m_image != VK_NULL_HANDLE)    { vkDestroyImage(dev, m_image, nullptr); m_image = VK_NULL_HANDLE; }
    if (m_memory != VK_NULL_HANDLE)   { vkFreeMemory(dev, m_memory, nullptr); m_memory = VK_NULL_HANDLE; }
}

void HiZOcclusionPass::cleanupAll() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;
    cleanupResources();
    if (m_pipeline != VK_NULL_HANDLE)   { vkDestroyPipeline(dev, m_pipeline, nullptr); m_pipeline = VK_NULL_HANDLE; }
    if (m_pipeLayout != VK_NULL_HANDLE) { vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr); m_pipeLayout = VK_NULL_HANDLE; }
    if (m_descLayout != VK_NULL_HANDLE) { vkDestroyDescriptorSetLayout(dev, m_descLayout, nullptr); m_descLayout = VK_NULL_HANDLE; }
    if (m_sampler != VK_NULL_HANDLE)    { vkDestroySampler(dev, m_sampler, nullptr); m_sampler = VK_NULL_HANDLE; }
    m_initialized = false;
}

} // namespace Cogent::Renderer
