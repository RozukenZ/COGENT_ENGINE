#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "ReflectionPass.hpp"
#include "../../Core/VulkanUtils.hpp"
#include "../../Core/EmbeddedShaders.hpp"
#include "../../Core/Logger.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <numeric>
#include <stdexcept>

namespace Cogent::Renderer::RT {

namespace {
    inline uint32_t expandBits10(uint32_t v) {
        v = (v * 0x00010001u) & 0xFF0000FFu;
        v = (v * 0x00000101u) & 0x0F00F00Fu;
        v = (v * 0x00000011u) & 0xC30C30C3u;
        v = (v * 0x00000005u) & 0x49249249u;
        return v;
    }

    inline uint32_t morton3D(float x, float y, float z) {
        x = std::min(std::max(x * 1024.0f, 0.0f), 1023.0f);
        y = std::min(std::max(y * 1024.0f, 0.0f), 1023.0f);
        z = std::min(std::max(z * 1024.0f, 0.0f), 1023.0f);
        uint32_t xx = expandBits10(static_cast<uint32_t>(x));
        uint32_t yy = expandBits10(static_cast<uint32_t>(y));
        uint32_t zz = expandBits10(static_cast<uint32_t>(z));
        return (xx << 2) | (yy << 1) | zz;
    }
}

ReflectionPass::ReflectionPass(GraphicsDevice& dev, VkExtent2D fullExt)
    : device(dev), fullExtent(fullExt) {
    halfExtent.width  = std::max(1u, (fullExtent.width  + 1u) / 2u);
    halfExtent.height = std::max(1u, (fullExtent.height + 1u) / 2u);
    cpuPrimitives.reserve(MAX_RT_PRIMITIVES);
    cpuNodes.reserve(MAX_LBVH_NODES);
    mortonCodes.reserve(MAX_RT_PRIMITIVES);
    sortedIndices.reserve(MAX_RT_PRIMITIVES);
    telemetry.hwRayQueryCapable = device.isHwRayQuerySupported();
}

ReflectionPass::~ReflectionPass() {
    VkDevice dev = device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    destroyImages();

    for (uint32_t i = 0; i < MAX_FRAMES; ++i) {
        if (primMapped[i] && primMemories[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, primMemories[i]);
            primMapped[i] = nullptr;
        }
        if (primBuffers[i] != VK_NULL_HANDLE)  vkDestroyBuffer(dev, primBuffers[i], nullptr);
        if (primMemories[i] != VK_NULL_HANDLE) vkFreeMemory(dev, primMemories[i], nullptr);

        if (nodeMapped[i] && nodeMemories[i] != VK_NULL_HANDLE) {
            vkUnmapMemory(dev, nodeMemories[i]);
            nodeMapped[i] = nullptr;
        }
        if (nodeBuffers[i] != VK_NULL_HANDLE)  vkDestroyBuffer(dev, nodeBuffers[i], nullptr);
        if (nodeMemories[i] != VK_NULL_HANDLE) vkFreeMemory(dev, nodeMemories[i], nullptr);
    }

    if (linearSampler != VK_NULL_HANDLE)    vkDestroySampler(dev, linearSampler, nullptr);
    if (nearestSampler != VK_NULL_HANDLE)   vkDestroySampler(dev, nearestSampler, nullptr);
    if (tracePipeline != VK_NULL_HANDLE)    vkDestroyPipeline(dev, tracePipeline, nullptr);
    if (tracePipeLayout != VK_NULL_HANDLE)  vkDestroyPipelineLayout(dev, tracePipeLayout, nullptr);
    if (denoisePipeline != VK_NULL_HANDLE)  vkDestroyPipeline(dev, denoisePipeline, nullptr);
    if (denoisePipeLayout != VK_NULL_HANDLE) vkDestroyPipelineLayout(dev, denoisePipeLayout, nullptr);
    if (descriptorPool != VK_NULL_HANDLE)   vkDestroyDescriptorPool(dev, descriptorPool, nullptr);
    if (traceSetLayout != VK_NULL_HANDLE)   vkDestroyDescriptorSetLayout(dev, traceSetLayout, nullptr);
    if (denoiseSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, denoiseSetLayout, nullptr);
}

void ReflectionPass::init(VkDescriptorSetLayout cameraGlobalSetLayout) {
    cameraSetLayout = cameraGlobalSetLayout;

    // Samplers
    VkSamplerCreateInfo sInfo{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    sInfo.magFilter     = VK_FILTER_LINEAR;
    sInfo.minFilter     = VK_FILTER_LINEAR;
    sInfo.addressModeU  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeV  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.addressModeW  = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sInfo.maxAnisotropy = 1.0f;
    sInfo.borderColor   = VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK;
    if (vkCreateSampler(device.getDevice(), &sInfo, nullptr, &linearSampler) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to create linear sampler!");
    }

    sInfo.magFilter = VK_FILTER_NEAREST;
    sInfo.minFilter = VK_FILTER_NEAREST;
    if (vkCreateSampler(device.getDevice(), &sInfo, nullptr, &nearestSampler) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to create nearest sampler!");
    }

    createImages();
    createBuffers();
    createDescriptors();
    createPipelines();

    initialized = true;
    telemetry.halfWidth  = halfExtent.width;
    telemetry.halfHeight = halfExtent.height;
    LOG_INFO("Phase C Universal RT ReflectionPass initialized ("
        + std::to_string(halfExtent.width) + "x" + std::to_string(halfExtent.height)
        + " Half-Res Hybrid SSR->Compute LBVH + Temporal Denoiser | HW_RayQuery="
        + (telemetry.hwRayQueryCapable ? "Capable" : "Universal-Compute") + ").");
}

void ReflectionPass::transitionImage(VkCommandBuffer cmd, VkImage img,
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

void ReflectionPass::createImages() {
    VkDevice dev = device.getDevice();
    auto makeImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        VkImageCreateInfo ii{ VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
        ii.imageType   = VK_IMAGE_TYPE_2D;
        ii.extent      = { halfExtent.width, halfExtent.height, 1 };
        ii.mipLevels   = 1;
        ii.arrayLayers = 1;
        ii.format      = VK_FORMAT_R16G16B16A16_SFLOAT;
        ii.tiling      = VK_IMAGE_TILING_OPTIMAL;
        ii.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        ii.usage       = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT
                       | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
        ii.samples     = VK_SAMPLE_COUNT_1_BIT;
        ii.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateImage(dev, &ii, nullptr, &img) != VK_SUCCESS) {
            throw std::runtime_error("ReflectionPass: Failed to create RT image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("ReflectionPass: Failed to allocate RT image memory!");
        }
        vkBindImageMemory(dev, img, mem, 0);

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image = img;
        vi.viewType = VK_IMAGE_VIEW_TYPE_2D;
        vi.format = VK_FORMAT_R16G16B16A16_SFLOAT;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &view) != VK_SUCCESS) {
            throw std::runtime_error("ReflectionPass: Failed to create RT image view!");
        }
    };

    makeImg(rawImage, rawMemory, rawView);
    makeImg(denoisedImage, denoisedMem, denoisedView);
    makeImg(historyImage, historyMem, historyView);

    // Clear all 3 images to transparent black (0,0,0,0) and leave in SHADER_READ_ONLY_OPTIMAL
    // so frame 0 reads valid zeroed memory with ZERO Vulkan Validation errors!
    VkCommandBuffer cmd = device.beginSingleTimeCommands();
    VkClearColorValue zeroClear = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
    VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
    VkImage imgs[3] = { rawImage, denoisedImage, historyImage };
    for (VkImage img : imgs) {
        transitionImage(cmd, img,
            VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
            0, VK_ACCESS_TRANSFER_WRITE_BIT,
            VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
        vkCmdClearColorImage(cmd, img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &rng);
        transitionImage(cmd, img,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }
    device.endSingleTimeCommands(cmd);
    historyValid = false;
}

void ReflectionPass::destroyImages() {
    VkDevice dev = device.getDevice();
    auto killImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        if (view != VK_NULL_HANDLE) { vkDestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
        if (img != VK_NULL_HANDLE)  { vkDestroyImage(dev, img, nullptr);      img = VK_NULL_HANDLE; }
        if (mem != VK_NULL_HANDLE)  { vkFreeMemory(dev, mem, nullptr);        mem = VK_NULL_HANDLE; }
    };
    killImg(rawImage, rawMemory, rawView);
    killImg(denoisedImage, denoisedMem, denoisedView);
    killImg(historyImage, historyMem, historyView);
}

void ReflectionPass::createBuffers() {
    VkDevice dev = device.getDevice();
    auto makeSSBO = [&](VkDeviceSize size, VkBuffer& buf, VkDeviceMemory& mem, void*& mapped) {
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size  = size;
        bi.usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bi, nullptr, &buf) != VK_SUCCESS) {
            throw std::runtime_error("ReflectionPass: Failed to create LBVH SSBO!");
        }
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(dev, buf, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = device.findMemoryType(mr.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("ReflectionPass: Failed to allocate LBVH SSBO memory!");
        }
        vkBindBufferMemory(dev, buf, mem, 0);
        vkMapMemory(dev, mem, 0, size, 0, &mapped);
        std::memset(mapped, 0, static_cast<size_t>(size));
    };

    const VkDeviceSize primSize = sizeof(RTPrimitiveGPU) * MAX_RT_PRIMITIVES;
    const VkDeviceSize nodeSize = sizeof(LBVHNodeGPU)    * MAX_LBVH_NODES;
    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        makeSSBO(primSize, primBuffers[f], primMemories[f], primMapped[f]);
        makeSSBO(nodeSize, nodeBuffers[f], nodeMemories[f], nodeMapped[f]);
    }
}

void ReflectionPass::createDescriptors() {
    VkDevice dev = device.getDevice();

    // Set 1 for rt_reflect.comp:
    // 0: outRawRefl (STORAGE_IMAGE)
    // 1: gPosition  (COMBINED_IMAGE_SAMPLER)
    // 2: gNormal    (COMBINED_IMAGE_SAMPLER)  [w = ReflectionComponent intensity!]
    // 3: gAlbedo    (COMBINED_IMAGE_SAMPLER)
    // 4: gMaterial  (COMBINED_IMAGE_SAMPLER)
    // 5: primSSBO   (STORAGE_BUFFER)
    // 6: nodeSSBO   (STORAGE_BUFFER)
    std::array<VkDescriptorSetLayoutBinding, 7> tb{};
    tb[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    for (uint32_t i = 1; i <= 4; ++i) {
        tb[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    }
    tb[5] = { 5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    tb[6] = { 6, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo tl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    tl.bindingCount = static_cast<uint32_t>(tb.size());
    tl.pBindings    = tb.data();
    if (vkCreateDescriptorSetLayout(dev, &tl, nullptr, &traceSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to create trace descriptor set layout!");
    }

    // Set 0 for rt_denoise.comp:
    // 0: outDenoised (STORAGE_IMAGE)
    // 1: rawRefl     (COMBINED_IMAGE_SAMPLER)
    // 2: historyRefl (COMBINED_IMAGE_SAMPLER)
    // 3: gNormal     (COMBINED_IMAGE_SAMPLER)
    // 4: gMaterial   (COMBINED_IMAGE_SAMPLER)
    // 5: gVelocity   (COMBINED_IMAGE_SAMPLER)
    std::array<VkDescriptorSetLayoutBinding, 6> db{};
    db[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    for (uint32_t i = 1; i <= 5; ++i) {
        db[i] = { i, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    }
    VkDescriptorSetLayoutCreateInfo dl{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    dl.bindingCount = static_cast<uint32_t>(db.size());
    dl.pBindings    = db.data();
    if (vkCreateDescriptorSetLayout(dev, &dl, nullptr, &denoiseSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to create denoise descriptor set layout!");
    }

    // Pool for 2 trace sets + 1 denoise set
    std::array<VkDescriptorPoolSize, 3> ps{};
    ps[0] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,          MAX_FRAMES + 1 };
    ps[1] = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 4 * MAX_FRAMES + 5 };
    ps[2] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         2 * MAX_FRAMES };

    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = static_cast<uint32_t>(ps.size());
    pi.pPoolSizes    = ps.data();
    pi.maxSets       = MAX_FRAMES + 1;
    if (vkCreateDescriptorPool(dev, &pi, nullptr, &descriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to create descriptor pool!");
    }

    std::array<VkDescriptorSetLayout, MAX_FRAMES> tLayouts = { traceSetLayout, traceSetLayout };
    VkDescriptorSetAllocateInfo tai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    tai.descriptorPool     = descriptorPool;
    tai.descriptorSetCount = MAX_FRAMES;
    tai.pSetLayouts        = tLayouts.data();
    if (vkAllocateDescriptorSets(dev, &tai, traceSets) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to allocate trace descriptor sets!");
    }

    VkDescriptorSetAllocateInfo dai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    dai.descriptorPool     = descriptorPool;
    dai.descriptorSetCount = 1;
    dai.pSetLayouts        = &denoiseSetLayout;
    if (vkAllocateDescriptorSets(dev, &dai, &denoiseSet) != VK_SUCCESS) {
        throw std::runtime_error("ReflectionPass: Failed to allocate denoise descriptor set!");
    }
}

void ReflectionPass::createPipelines() {
    VkDevice dev = device.getDevice();

    // 1. rt_reflect.comp (Set 0 = CameraUBO global, Set 1 = traceSetLayout)
    {
        auto code = EmbeddedShaders::GetShader("rt_reflect.comp.spv");
        if (code.empty()) throw std::runtime_error("ReflectionPass: Missing embedded rt_reflect.comp.spv!");
        VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

        std::array<VkDescriptorSetLayout, 2> layouts = { cameraSetLayout, traceSetLayout };
        VkPushConstantRange pcRange{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReflectionPushConstant) };

        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount         = static_cast<uint32_t>(layouts.size());
        pli.pSetLayouts            = layouts.data();
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges    = &pcRange;
        if (vkCreatePipelineLayout(dev, &pli, nullptr, &tracePipeLayout) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("ReflectionPass: Failed to create trace pipeline layout!");
        }

        VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
        cpi.stage.module = mod;
        cpi.stage.pName  = "main";
        cpi.layout       = tracePipeLayout;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &tracePipeline) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("ReflectionPass: Failed to create trace compute pipeline!");
        }
        vkDestroyShaderModule(dev, mod, nullptr);
    }

    // 2. rt_denoise.comp (Set 0 = denoiseSetLayout)
    {
        auto code = EmbeddedShaders::GetShader("rt_denoise.comp.spv");
        if (code.empty()) throw std::runtime_error("ReflectionPass: Missing embedded rt_denoise.comp.spv!");
        VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

        VkPushConstantRange pcRange{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReflectionPushConstant) };
        VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
        pli.setLayoutCount         = 1;
        pli.pSetLayouts            = &denoiseSetLayout;
        pli.pushConstantRangeCount = 1;
        pli.pPushConstantRanges    = &pcRange;
        if (vkCreatePipelineLayout(dev, &pli, nullptr, &denoisePipeLayout) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("ReflectionPass: Failed to create denoise pipeline layout!");
        }

        VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
        cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
        cpi.stage.module = mod;
        cpi.stage.pName  = "main";
        cpi.layout       = denoisePipeLayout;
        if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &denoisePipeline) != VK_SUCCESS) {
            vkDestroyShaderModule(dev, mod, nullptr);
            throw std::runtime_error("ReflectionPass: Failed to create denoise compute pipeline!");
        }
        vkDestroyShaderModule(dev, mod, nullptr);
    }
}

void ReflectionPass::resize(VkExtent2D newFullExtent, const GBuffer& gbuffer) {
    fullExtent = newFullExtent;
    halfExtent.width  = std::max(1u, (fullExtent.width  + 1u) / 2u);
    halfExtent.height = std::max(1u, (fullExtent.height + 1u) / 2u);
    telemetry.halfWidth  = halfExtent.width;
    telemetry.halfHeight = halfExtent.height;

    destroyImages();
    createImages();
    updateGBufferDescriptors(gbuffer);
}

void ReflectionPass::updateGBufferDescriptors(const GBuffer& gbuffer) {
    if (!initialized) return;
    VkDevice dev = device.getDevice();

    VkDescriptorImageInfo rawOutInfo{ VK_NULL_HANDLE, rawView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo posInfo { nearestSampler, gbuffer.getPositionImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo normInfo{ nearestSampler, gbuffer.getNormalImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo albInfo { nearestSampler, gbuffer.getAlbedoImageView(),   VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo matInfo { nearestSampler, gbuffer.getMaterialImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo velInfo { nearestSampler, gbuffer.getVelocityImageView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    for (uint32_t f = 0; f < MAX_FRAMES; ++f) {
        VkDescriptorBufferInfo primBI{ primBuffers[f], 0, VK_WHOLE_SIZE };
        VkDescriptorBufferInfo nodeBI{ nodeBuffers[f], 0, VK_WHOLE_SIZE };

        std::array<VkWriteDescriptorSet, 7> w{};
        w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &rawOutInfo, nullptr, nullptr };
        w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &posInfo,  nullptr, nullptr };
        w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &normInfo, nullptr, nullptr };
        w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &albInfo,  nullptr, nullptr };
        w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &matInfo,  nullptr, nullptr };
        w[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &primBI, nullptr };
        w[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, traceSets[f], 6, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &nodeBI, nullptr };
        vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
    }

    VkDescriptorImageInfo denOutInfo{ VK_NULL_HANDLE, denoisedView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo rawReadInfo{ linearSampler, rawView,     VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
    VkDescriptorImageInfo histReadInfo{ linearSampler, historyView, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };

    std::array<VkWriteDescriptorSet, 6> dw{};
    dw[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &denOutInfo, nullptr, nullptr };
    dw[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &rawReadInfo,  nullptr, nullptr };
    dw[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &histReadInfo, nullptr, nullptr };
    dw[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &normInfo,     nullptr, nullptr };
    dw[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &matInfo,      nullptr, nullptr };
    dw[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, denoiseSet, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &velInfo,      nullptr, nullptr };
    vkUpdateDescriptorSets(dev, static_cast<uint32_t>(dw.size()), dw.data(), 0, nullptr);
}

int32_t ReflectionPass::buildBVHRecursive(const std::vector<uint32_t>& indices,
                                          const std::vector<uint32_t>& codes,
                                          int start, int end,
                                          std::vector<LBVHNodeGPU>& outNodes,
                                          const std::vector<RTPrimitiveGPU>& prims) {
    int32_t nodeIdx = static_cast<int32_t>(outNodes.size());
    outNodes.push_back(LBVHNodeGPU{});

    if (end - start == 1) {
        uint32_t pIdx = indices[start];
        outNodes[nodeIdx].bMin       = glm::vec3(prims[pIdx].boundsMinAndType);
        outNodes[nodeIdx].bMax       = glm::vec3(prims[pIdx].boundsMaxAndEmiss);
        outNodes[nodeIdx].leftChild  = -(static_cast<int32_t>(pIdx) + 1); // Leaf encoding
        outNodes[nodeIdx].rightChild = -1;
        return nodeIdx;
    }

    // Spatial Morton-bit split (Karras-style radix midpoint for high BVH SAH quality at O(N) speed!)
    uint32_t firstCode = codes[indices[start]];
    uint32_t lastCode  = codes[indices[end - 1]];
    int split = (start + end) >> 1;
    if (firstCode != lastCode) {
        uint32_t diff = firstCode ^ lastCode;
        // Find highest differing bit
        uint32_t mask = 1u << 29;
        while (mask > 0u && (diff & mask) == 0u) mask >>= 1;
        // Binary search for first element with bit set
        int lo = start, hi = end - 1;
        while (lo < hi) {
            int mid = (lo + hi) >> 1;
            if ((codes[indices[mid]] & mask) == 0u) lo = mid + 1;
            else hi = mid;
        }
        if (lo > start && lo < end) split = lo;
    }

    int32_t leftIdx  = buildBVHRecursive(indices, codes, start, split, outNodes, prims);
    int32_t rightIdx = buildBVHRecursive(indices, codes, split, end,   outNodes, prims);

    outNodes[nodeIdx].bMin       = glm::min(outNodes[leftIdx].bMin, outNodes[rightIdx].bMin);
    outNodes[nodeIdx].bMax       = glm::max(outNodes[leftIdx].bMax, outNodes[rightIdx].bMax);
    outNodes[nodeIdx].leftChild  = leftIdx;
    outNodes[nodeIdx].rightChild = rightIdx;
    return nodeIdx;
}

void ReflectionPass::updateSceneBVH(const std::vector<GameObject>& gameObjects, uint32_t frameIndex) {
    if (!initialized) return;
    auto t0 = std::chrono::steady_clock::now();

    cpuPrimitives.clear();
    cpuNodes.clear();
    uint32_t mirrorCount = 0;

    glm::vec3 sceneMin( 1e9f);
    glm::vec3 sceneMax(-1e9f);

    for (const auto& obj : gameObjects) {
        if (!obj.visible) continue;
        if (obj.reflection.enabled && obj.reflection.receiveRT) {
            mirrorCount++;
        }
        if (obj.meshID == MESH_EMPTY) continue;
        if (!obj.reflection.visibleInRT) continue;
        if (cpuPrimitives.size() >= MAX_RT_PRIMITIVES) break;

        glm::vec3 bMin = obj.aabbMin;
        glm::vec3 bMax = obj.aabbMax;
        // Pad degenerate thin planes slightly so rays never slip through 0-thickness AABBs
        glm::vec3 ext = bMax - bMin;
        if (ext.x < 0.04f) { bMin.x -= 0.02f; bMax.x += 0.02f; }
        if (ext.y < 0.04f) { bMin.y -= 0.02f; bMax.y += 0.02f; }
        if (ext.z < 0.04f) { bMin.z -= 0.02f; bMax.z += 0.02f; }

        glm::vec3 center = (bMin + bMax) * 0.5f;
        glm::vec3 halfE  = (bMax - bMin) * 0.5f;
        float shapeType  = (obj.meshID == MESH_SPHERE) ? 1.0f : 0.0f;
        float radiusOrMet = (obj.meshID == MESH_SPHERE)
            ? std::max(0.05f, (halfE.x + halfE.y + halfE.z) / 3.0f)
            : obj.metallic;

        // Convert authored sRGB albedo to linear so RT reflections match Deferred PBR brightness!
        glm::vec3 linCol(
            std::pow(std::clamp(obj.color.r, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.g, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.b, 0.0f, 1.0f), 2.2f));
        float emiss = obj.emissive;
        if (obj.isLight && obj.lightType != 0 && emiss < 1.5f) {
            linCol = glm::clamp(obj.lightColor, glm::vec3(0.0f), glm::vec3(1.0f));
            emiss = std::max(emiss, 3.0f);
        }

        RTPrimitiveGPU p{};
        p.boundsMinAndType   = glm::vec4(bMin, shapeType);
        p.boundsMaxAndEmiss  = glm::vec4(bMax, emiss);
        p.albedoAndRoughness = glm::vec4(linCol, std::clamp(obj.roughness, 0.04f, 1.0f));
        p.centerAndRadius    = glm::vec4(center, radiusOrMet);
        cpuPrimitives.push_back(p);

        sceneMin = glm::min(sceneMin, center);
        sceneMax = glm::max(sceneMax, center);
    }

    if (!cpuPrimitives.empty()) {
        const size_t n = cpuPrimitives.size();
        mortonCodes.resize(n);
        sortedIndices.resize(n);
        glm::vec3 span = glm::max(sceneMax - sceneMin, glm::vec3(0.001f));
        for (size_t i = 0; i < n; ++i) {
            glm::vec3 c = (glm::vec3(cpuPrimitives[i].centerAndRadius) - sceneMin) / span;
            mortonCodes[i]   = morton3D(c.x, c.y, c.z);
            sortedIndices[i] = static_cast<uint32_t>(i);
        }
        std::sort(sortedIndices.begin(), sortedIndices.end(),
            [&](uint32_t a, uint32_t b) { return mortonCodes[a] < mortonCodes[b]; });

        buildBVHRecursive(sortedIndices, mortonCodes, 0, static_cast<int>(n), cpuNodes, cpuPrimitives);

        uint32_t f = frameIndex % MAX_FRAMES;
        std::memcpy(primMapped[f], cpuPrimitives.data(), cpuPrimitives.size() * sizeof(RTPrimitiveGPU));
        std::memcpy(nodeMapped[f], cpuNodes.data(),      cpuNodes.size()      * sizeof(LBVHNodeGPU));
    }

    telemetry.primitiveCount = static_cast<uint32_t>(cpuPrimitives.size());
    telemetry.bvhNodeCount   = static_cast<uint32_t>(cpuNodes.size());
    telemetry.mirrorActors   = mirrorCount;
    telemetry.bvhBuildMs     = std::chrono::duration<float, std::milli>(
        std::chrono::steady_clock::now() - t0).count();
}

void ReflectionPass::execute(VkCommandBuffer cmd,
                             VkDescriptorSet cameraGlobalSet,
                             uint32_t frameIndex,
                             bool enabled,
                             int qualityTier,
                             int backendMode,
                             bool denoiseEnabled,
                             bool globalGlossFallback,
                             const glm::vec3& skyZenith,
                             const glm::vec3& skyHorizon,
                             const glm::vec3& skyGround,
                             float ambientStrength,
                             const glm::vec3& sunDir,
                             float sunIntensity) {
    if (!initialized) return;
    uint32_t f = frameIndex % MAX_FRAMES;

    const bool shouldTrace = enabled && (telemetry.mirrorActors > 0u || globalGlossFallback);
    telemetry.active = shouldTrace;

    // Fast path: if RT disabled or zero reflective actors in scene, clear denoised output to (0,0,0,0) in ~0.01ms!
    if (!shouldTrace) {
        if (historyValid) {
            VkClearColorValue zeroClear = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
            VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            transitionImage(cmd, denoisedImage,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
                VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
            vkCmdClearColorImage(cmd, denoisedImage, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &rng);
            transitionImage(cmd, denoisedImage,
                VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
                VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
            historyValid = false;
        }
        return;
    }

    uint32_t qBits = static_cast<uint32_t>(std::clamp(qualityTier, 0, 3)) & 0x3u;
    uint32_t bBits = (static_cast<uint32_t>(std::clamp(backendMode, 0, 2)) & 0x3u) << 2u;
    uint32_t flags = qBits | bBits
                   | (1u << 4u) // enabled
                   | (globalGlossFallback ? (1u << 5u) : 0u)
                   | (denoiseEnabled      ? (1u << 6u) : 0u)
                   | (!historyValid       ? (1u << 7u) : 0u);

    ReflectionPushConstant pc{};
    pc.skyZenithAndAmbient  = glm::vec4(skyZenith, ambientStrength);
    pc.skyHorizonAndMaxDist = glm::vec4(skyHorizon, (qualityTier == 3) ? 60.0f : 40.0f);
    pc.skyGroundAndRoughCut = glm::vec4(skyGround, 0.65f);
    pc.dimsAndFlags         = glm::uvec4(halfExtent.width, halfExtent.height, frameCounter, flags);
    pc.bvhCounts            = glm::uvec4(telemetry.bvhNodeCount, telemetry.primitiveCount, fullExtent.width, fullExtent.height);
    pc.sunDirAndIntensity   = glm::vec4(sunDir, sunIntensity);

    uint32_t gx = (halfExtent.width  + 7u) / 8u;
    uint32_t gy = (halfExtent.height + 7u) / 8u;

    // PASS 1: Hybrid SSR-First -> Software Compute LBVH Trace (rt_reflect.comp)
    transitionImage(cmd, rawImage,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, tracePipeline);
    VkDescriptorSet traceBindSets[2] = { cameraGlobalSet, traceSets[f] };
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, tracePipeLayout, 0, 2, traceBindSets, 0, nullptr);
    vkCmdPushConstants(cmd, tracePipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReflectionPushConstant), &pc);
    vkCmdDispatch(cmd, gx, gy, 1);

    // Barrier: rawImage GENERAL -> SHADER_READ_ONLY_OPTIMAL, denoisedImage SHADER_READ_ONLY -> GENERAL
    transitionImage(cmd, rawImage,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    transitionImage(cmd, denoisedImage,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    // PASS 2: Temporal Variance-Clamped + Bilateral Spatial Denoiser (rt_denoise.comp)
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, denoisePipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, denoisePipeLayout, 0, 1, &denoiseSet, 0, nullptr);
    vkCmdPushConstants(cmd, denoisePipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ReflectionPushConstant), &pc);
    vkCmdDispatch(cmd, gx, gy, 1);

    // Copy denoisedImage -> historyImage for next frame's temporal reprojection
    transitionImage(cmd, denoisedImage,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    transitionImage(cmd, historyImage,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkImageCopy region{};
    region.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    region.extent         = { halfExtent.width, halfExtent.height, 1 };
    vkCmdCopyImage(cmd,
        denoisedImage, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
        historyImage,  VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        1, &region);

    // Transition both to SHADER_READ_ONLY_OPTIMAL for DeferredLightingPass & next frame
    transitionImage(cmd, denoisedImage,
        VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    transitionImage(cmd, historyImage,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    historyValid = true;
    frameCounter++;
}

} // namespace Cogent::Renderer::RT
