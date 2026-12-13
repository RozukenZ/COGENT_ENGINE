#define NOMINMAX
#include "HDRPipeline.hpp"
#include "../Core/Logger.hpp"
#include <cmath>
#include <stdexcept>
#include <array>
#include <algorithm>
#include <cstring>

namespace Cogent {
namespace Renderer {

HDRPipeline::HDRPipeline(GraphicsDevice& device, Graphics::ShaderSystem& shaderSystem, PipelineCache& pipelineCache)
    : m_device(device), m_shaderSystem(shaderSystem), m_pipelineCache(pipelineCache) {}

HDRPipeline::~HDRPipeline() {
    cleanupResources();
}

void HDRPipeline::cleanupResources() {
    if (m_device.getDevice() == VK_NULL_HANDLE) return;
    VkDevice dev = m_device.getDevice();
    VmaAllocator alloc = m_device.getAllocator();

    // [OLD BUG] Did not null handles after destruction -> resize() + ~HDRPipeline() caused double-free crash:
    // if (hdrRenderPass) vkDestroyRenderPass(m_device.getDevice(), hdrRenderPass, nullptr);
    // ...
    if (hdrRenderPass) { vkDestroyRenderPass(dev, hdrRenderPass, nullptr); hdrRenderPass = VK_NULL_HANDLE; }
    if (hdrFramebuffer) { vkDestroyFramebuffer(dev, hdrFramebuffer, nullptr); hdrFramebuffer = VK_NULL_HANDLE; }
    if (hdrView) { vkDestroyImageView(dev, hdrView, nullptr); hdrView = VK_NULL_HANDLE; }
    if (hdrImage) { vmaDestroyImage(alloc, hdrImage, hdrAlloc); hdrImage = VK_NULL_HANDLE; hdrAlloc = VK_NULL_HANDLE; }

    if (tonemapRenderPass) { vkDestroyRenderPass(dev, tonemapRenderPass, nullptr); tonemapRenderPass = VK_NULL_HANDLE; }
    if (tonemapFramebuffer) { vkDestroyFramebuffer(dev, tonemapFramebuffer, nullptr); tonemapFramebuffer = VK_NULL_HANDLE; }
    if (tonemappedView) { vkDestroyImageView(dev, tonemappedView, nullptr); tonemappedView = VK_NULL_HANDLE; }
    if (tonemappedImage) { vmaDestroyImage(alloc, tonemappedImage, tonemappedAlloc); tonemappedImage = VK_NULL_HANDLE; tonemappedAlloc = VK_NULL_HANDLE; }

    for (auto view : bloomMipViews) {
        if (view) vkDestroyImageView(dev, view, nullptr);
    }
    bloomMipViews.clear();
    bloomDownsampleSets.clear();
    bloomUpsampleSets.clear();
    tonemapDescriptorSet = VK_NULL_HANDLE;
    
    if (bloomView) { vkDestroyImageView(dev, bloomView, nullptr); bloomView = VK_NULL_HANDLE; }
    if (bloomImage) { vmaDestroyImage(alloc, bloomImage, bloomAlloc); bloomImage = VK_NULL_HANDLE; bloomAlloc = VK_NULL_HANDLE; }

    if (linearSampler) { vkDestroySampler(dev, linearSampler, nullptr); linearSampler = VK_NULL_HANDLE; }
    if (m_ppUboBuffer) { vmaDestroyBuffer(alloc, m_ppUboBuffer, m_ppUboAlloc); m_ppUboBuffer = VK_NULL_HANDLE; m_ppUboAlloc = VK_NULL_HANDLE; m_ppUboMapped = nullptr; }
    // [FIX-55] Clear non-owning GBuffer auxiliary views so resize() never writes destroyed views before updateAuxiliaryViews()!
    m_velocityView = VK_NULL_HANDLE;
    m_positionView = VK_NULL_HANDLE;

    if (descriptorPool) { vkDestroyDescriptorPool(dev, descriptorPool, nullptr); descriptorPool = VK_NULL_HANDLE; }
    if (bloomDescriptorLayout) { vkDestroyDescriptorSetLayout(dev, bloomDescriptorLayout, nullptr); bloomDescriptorLayout = VK_NULL_HANDLE; }
    if (tonemapDescriptorLayout) { vkDestroyDescriptorSetLayout(dev, tonemapDescriptorLayout, nullptr); tonemapDescriptorLayout = VK_NULL_HANDLE; }
    if (bloomPipelineLayout) { vkDestroyPipelineLayout(dev, bloomPipelineLayout, nullptr); bloomPipelineLayout = VK_NULL_HANDLE; }
    if (tonemapPipelineLayout) { vkDestroyPipelineLayout(dev, tonemapPipelineLayout, nullptr); tonemapPipelineLayout = VK_NULL_HANDLE; }

    // [FIX] Invalidate cached pipelines referencing the destroyed layouts/renderPass so resize() rebuilds cleanly
    m_pipelineCache.invalidate("BloomDownsample");
    m_pipelineCache.invalidate("BloomUpsample");
    m_pipelineCache.invalidate("Tonemap");
    m_pipelineCache.invalidate("TonemapPipeline");
    bloomDownsamplePipeline = VK_NULL_HANDLE;
    bloomUpsamplePipeline = VK_NULL_HANDLE;
    tonemapPipeline = VK_NULL_HANDLE;
}

void HDRPipeline::init(VkExtent2D extent, VkRenderPass swapchainRenderPass) {
    m_extent = extent;
    createHDRTarget(extent);
    createBloomResources(extent);
    createTonemapTarget(extent);
    createPipelines();
    createDescriptorSets();
}

void HDRPipeline::resize(VkExtent2D newExtent) {
    // [OLD BUG] Only called cleanupResources() without recreating any images, framebuffers, or descriptor sets!
    // cleanupResources();
    // // Re-create resources (pipeline caches will reuse pipelines)
    if (newExtent.width == 0 || newExtent.height == 0) return;
    cleanupResources();
    m_extent = newExtent;
    createHDRTarget(newExtent);
    createBloomResources(newExtent);
    createTonemapTarget(newExtent);
    createPipelines();
    createDescriptorSets();
}

void HDRPipeline::createHDRTarget(VkExtent2D extent) {
    VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;

    // Image
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {extent.width, extent.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    if (vmaCreateImage(m_device.getAllocator(), &imageInfo, &allocInfo, &hdrImage, &hdrAlloc, nullptr) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HDR image");
    }

    // View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = hdrImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(m_device.getDevice(), &viewInfo, nullptr, &hdrView) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HDR image view");
    }

    // Render Pass
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = format;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorAttachmentRef{};
    colorAttachmentRef.attachment = 0;
    colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorAttachmentRef;

    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.srcAccessMask = 0;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = 1;
    renderPassInfo.pAttachments = &colorAttachment;
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = 1;
    renderPassInfo.pDependencies = &dependency;

    if (vkCreateRenderPass(m_device.getDevice(), &renderPassInfo, nullptr, &hdrRenderPass) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HDR Render Pass");
    }

    // Framebuffer
    VkFramebufferCreateInfo framebufferInfo{};
    framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebufferInfo.renderPass = hdrRenderPass;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &hdrView;
    framebufferInfo.width = extent.width;
    framebufferInfo.height = extent.height;
    framebufferInfo.layers = 1;

    if (vkCreateFramebuffer(m_device.getDevice(), &framebufferInfo, nullptr, &hdrFramebuffer) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create HDR Framebuffer");
    }
}

void HDRPipeline::createBloomResources(VkExtent2D extent) {
    VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
    // [OLD BUG] Computed 9 mip levels down to 1x1 pixel, flooding the entire viewport with additive bloom whiteout:
    // bloomMipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(extent.width, extent.height)))) - 1; // leave 1 pixel at smallest
    // if (bloomMipLevels < 2) bloomMipLevels = 2; // minimum
    bloomMipLevels = static_cast<uint32_t>(std::floor(std::log2(std::max(extent.width, extent.height)))) - 1;
    bloomMipLevels = std::clamp(bloomMipLevels, 2u, 6u);

    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {extent.width / 2, extent.height / 2, 1}; // Half res
    imageInfo.mipLevels = bloomMipLevels;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_STORAGE_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    if (vmaCreateImage(m_device.getAllocator(), &imageInfo, &allocInfo, &bloomImage, &bloomAlloc, nullptr) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Bloom image");
    }

    // Full View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = bloomImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = bloomMipLevels;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;
    vkCreateImageView(m_device.getDevice(), &viewInfo, nullptr, &bloomView);

    // Mip Views
    bloomMipViews.resize(bloomMipLevels);
    for (uint32_t i = 0; i < bloomMipLevels; i++) {
        viewInfo.subresourceRange.baseMipLevel = i;
        viewInfo.subresourceRange.levelCount = 1;
        vkCreateImageView(m_device.getDevice(), &viewInfo, nullptr, &bloomMipViews[i]);
    }
    
    // Linear Sampler
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    vkCreateSampler(m_device.getDevice(), &samplerInfo, nullptr, &linearSampler);
}

void HDRPipeline::createTonemapTarget(VkExtent2D extent) {
    // [OLD BUG] Used UNORM while tonemap.frag manually applied pow(1/2.2), then ImGui drew to SRGB swapchain -> DOUBLE GAMMA!
    // VkFormat format = VK_FORMAT_R8G8B8A8_UNORM;
    VkFormat format = VK_FORMAT_R8G8B8A8_SRGB;

    // Image
    VkImageCreateInfo imageInfo{};
    imageInfo.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.imageType = VK_IMAGE_TYPE_2D;
    imageInfo.extent = {extent.width, extent.height, 1};
    imageInfo.mipLevels = 1;
    imageInfo.arrayLayers = 1;
    imageInfo.format = format;
    imageInfo.tiling = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    imageInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.samples = VK_SAMPLE_COUNT_1_BIT;

    VmaAllocationCreateInfo allocInfo{};
    allocInfo.usage = VMA_MEMORY_USAGE_GPU_ONLY;

    if (vmaCreateImage(m_device.getAllocator(), &imageInfo, &allocInfo, &tonemappedImage, &tonemappedAlloc, nullptr) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Tonemapped image");
    }

    // View
    VkImageViewCreateInfo viewInfo{};
    viewInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    viewInfo.image = tonemappedImage;
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.format = format;
    viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    viewInfo.subresourceRange.baseMipLevel = 0;
    viewInfo.subresourceRange.levelCount = 1;
    viewInfo.subresourceRange.baseArrayLayer = 0;
    viewInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(m_device.getDevice(), &viewInfo, nullptr, &tonemappedView) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Tonemapped image view");
    }

    // Render Pass
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = format;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;

    VkAttachmentReference colorAttachmentRef{};
    colorAttachmentRef.attachment = 0;
    colorAttachmentRef.layout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;

    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorAttachmentRef;

    VkSubpassDependency dependencies[2];
    dependencies[0].srcSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[0].dstSubpass = 0;
    dependencies[0].srcStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[0].srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[0].dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[0].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[0].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    dependencies[1].srcSubpass = 0;
    dependencies[1].dstSubpass = VK_SUBPASS_EXTERNAL;
    dependencies[1].srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependencies[1].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    dependencies[1].dstStageMask = VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    dependencies[1].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    dependencies[1].dependencyFlags = VK_DEPENDENCY_BY_REGION_BIT;

    VkRenderPassCreateInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO;
    renderPassInfo.attachmentCount = 1;
    renderPassInfo.pAttachments = &colorAttachment;
    renderPassInfo.subpassCount = 1;
    renderPassInfo.pSubpasses = &subpass;
    renderPassInfo.dependencyCount = 2;
    renderPassInfo.pDependencies = dependencies;

    if (vkCreateRenderPass(m_device.getDevice(), &renderPassInfo, nullptr, &tonemapRenderPass) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Tonemap Render Pass");
    }

    // Framebuffer
    VkFramebufferCreateInfo framebufferInfo{};
    framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
    framebufferInfo.renderPass = tonemapRenderPass;
    framebufferInfo.attachmentCount = 1;
    framebufferInfo.pAttachments = &tonemappedView;
    framebufferInfo.width = extent.width;
    framebufferInfo.height = extent.height;
    framebufferInfo.layers = 1;

    if (vkCreateFramebuffer(m_device.getDevice(), &framebufferInfo, nullptr, &tonemapFramebuffer) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Tonemap Framebuffer");
    }
}

void HDRPipeline::createPipelines() {
    // 1. Bloom Compute Layout
    VkDescriptorSetLayoutBinding inputImageBinding{};
    inputImageBinding.binding = 0;
    inputImageBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    inputImageBinding.descriptorCount = 1;
    inputImageBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    VkDescriptorSetLayoutBinding outputImageBinding{};
    outputImageBinding.binding = 1;
    outputImageBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
    outputImageBinding.descriptorCount = 1;
    outputImageBinding.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;

    std::array<VkDescriptorSetLayoutBinding, 2> bloomBindings = {inputImageBinding, outputImageBinding};
    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = static_cast<uint32_t>(bloomBindings.size());
    layoutInfo.pBindings = bloomBindings.data();

    vkCreateDescriptorSetLayout(m_device.getDevice(), &layoutInfo, nullptr, &bloomDescriptorLayout);

    VkPushConstantRange pcRange{};
    pcRange.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
    pcRange.offset = 0;
    pcRange.size = sizeof(float) * 4; // inverse resolution, threshold, etc

    VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
    pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pipelineLayoutInfo.setLayoutCount = 1;
    pipelineLayoutInfo.pSetLayouts = &bloomDescriptorLayout;
    pipelineLayoutInfo.pushConstantRangeCount = 1;
    pipelineLayoutInfo.pPushConstantRanges = &pcRange;
    vkCreatePipelineLayout(m_device.getDevice(), &pipelineLayoutInfo, nullptr, &bloomPipelineLayout);

    // Bloom Pipelines
    VkPipelineShaderStageCreateInfo downStageInfo{};
    downStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    downStageInfo.stage = VK_SHADER_STAGE_COMPUTE_BIT;
    downStageInfo.module = m_shaderSystem.getShaderModule("Shaders/bloom_downsample.comp");
    downStageInfo.pName = "main";

    // Bloom Pipelines using PipelineCache
    bloomDownsamplePipeline = m_pipelineCache.buildComputePipeline("BloomDownsample", downStageInfo, bloomPipelineLayout);

    VkPipelineShaderStageCreateInfo upStageInfo = downStageInfo;
    upStageInfo.module = m_shaderSystem.getShaderModule("Shaders/bloom_upsample.comp");
    bloomUpsamplePipeline = m_pipelineCache.buildComputePipeline("BloomUpsample", upStageInfo, bloomPipelineLayout);

    // 2. Tonemap Graphics Layout (Fix-55: HDR + Bloom + Velocity + Position + PostProcessUBO)
    VkDescriptorSetLayoutBinding hdrTexBinding{};
    hdrTexBinding.binding = 0;
    hdrTexBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    hdrTexBinding.descriptorCount = 1;
    hdrTexBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding bloomTexBinding{};
    bloomTexBinding.binding = 1;
    bloomTexBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    bloomTexBinding.descriptorCount = 1;
    bloomTexBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding velTexBinding{};
    velTexBinding.binding = 2;
    velTexBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    velTexBinding.descriptorCount = 1;
    velTexBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding posTexBinding{};
    posTexBinding.binding = 3;
    posTexBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    posTexBinding.descriptorCount = 1;
    posTexBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding ppUboBinding{};
    ppUboBinding.binding = 4;
    ppUboBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    ppUboBinding.descriptorCount = 1;
    ppUboBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    std::array<VkDescriptorSetLayoutBinding, 5> tonemapBindings = {
        hdrTexBinding, bloomTexBinding, velTexBinding, posTexBinding, ppUboBinding
    };
    VkDescriptorSetLayoutCreateInfo toneLayoutInfo{};
    toneLayoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    toneLayoutInfo.bindingCount = static_cast<uint32_t>(tonemapBindings.size());
    toneLayoutInfo.pBindings = tonemapBindings.data();
    vkCreateDescriptorSetLayout(m_device.getDevice(), &toneLayoutInfo, nullptr, &tonemapDescriptorLayout);

    VkPipelineLayoutCreateInfo tonePipelineLayoutInfo{};
    tonePipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    tonePipelineLayoutInfo.setLayoutCount = 1;
    tonePipelineLayoutInfo.pSetLayouts = &tonemapDescriptorLayout;
    
    // exposure push constant
    VkPushConstantRange tonePcRange{};
    tonePcRange.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    tonePcRange.offset = 0;
    tonePcRange.size = sizeof(float) * 2; // exposure, gamma
    tonePipelineLayoutInfo.pushConstantRangeCount = 1;
    tonePipelineLayoutInfo.pPushConstantRanges = &tonePcRange;

    vkCreatePipelineLayout(m_device.getDevice(), &tonePipelineLayoutInfo, nullptr, &tonemapPipelineLayout);

    // Pipeline using PipelineCache
    VkPipelineShaderStageCreateInfo vertShaderStageInfo{};
    vertShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    vertShaderStageInfo.stage = VK_SHADER_STAGE_VERTEX_BIT;
    vertShaderStageInfo.module = m_shaderSystem.getShaderModule("Shaders/fullscreen.vert");
    vertShaderStageInfo.pName = "main";

    VkPipelineShaderStageCreateInfo fragShaderStageInfo{};
    fragShaderStageInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    fragShaderStageInfo.stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    fragShaderStageInfo.module = m_shaderSystem.getShaderModule("Shaders/tonemap.frag");
    fragShaderStageInfo.pName = "main";

    PipelineConfig config;
    PipelineCache::defaultPipelineConfigInfo(config);
    
    VkPipelineShaderStageCreateInfo shaderStages[] = {vertShaderStageInfo, fragShaderStageInfo};
    config.shaderStages = shaderStages;
    config.shaderStageCount = 2;
    
    config.viewportState.viewportCount = 1;
    config.viewportState.pViewports = nullptr; // dynamic
    config.viewportState.scissorCount = 1;
    config.viewportState.pScissors = nullptr; // dynamic
    
    config.rasterizer.cullMode = VK_CULL_MODE_NONE;
    
    // [FIX 3] Disable depth test for fullscreen tonemap (no depth attachment)
    config.depthStencil.depthTestEnable = VK_FALSE;
    config.depthStencil.depthWriteEnable = VK_FALSE;
    
    config.dynamicStateEnables = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    config.dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    config.dynamicState.dynamicStateCount = static_cast<uint32_t>(config.dynamicStateEnables.size());
    config.dynamicState.pDynamicStates = config.dynamicStateEnables.data();

    config.pipelineLayout = tonemapPipelineLayout;
    config.renderPass = tonemapRenderPass;
    
    tonemapPipeline = m_pipelineCache.buildGraphicsPipeline("TonemapPipeline", config);
}

void HDRPipeline::createDescriptorSets() {
    // [FIX-55] Create persistently mapped host-visible PostProcessUBO buffer (144 bytes)
    if (m_ppUboBuffer == VK_NULL_HANDLE) {
        VkBufferCreateInfo bufInfo{};
        bufInfo.sType       = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bufInfo.size        = sizeof(PostProcessUBOData);
        bufInfo.usage       = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bufInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;

        VmaAllocationCreateInfo vmaInfo{};
        vmaInfo.usage = VMA_MEMORY_USAGE_CPU_TO_GPU;
        vmaInfo.flags = VMA_ALLOCATION_CREATE_MAPPED_BIT;

        VmaAllocationInfo allocOut{};
        if (vmaCreateBuffer(m_device.getAllocator(), &bufInfo, &vmaInfo, &m_ppUboBuffer, &m_ppUboAlloc, &allocOut) != VK_SUCCESS) {
            throw std::runtime_error("HDRPipeline: Failed to create PostProcessUBO buffer");
        }
        m_ppUboMapped = allocOut.pMappedData;
        PostProcessUBOData initData = PostProcessUBOData::Pack(m_activePP, glm::vec3(0.0f), 0.0f, m_extent.width, m_extent.height, false);
        if (m_ppUboMapped) std::memcpy(m_ppUboMapped, &initData, sizeof(initData));
    }

    std::vector<VkDescriptorPoolSize> poolSizes = {
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 100},
        {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 100},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 16}
    };
    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
    poolInfo.pPoolSizes = poolSizes.data();
    poolInfo.maxSets = 100;
    vkCreateDescriptorPool(m_device.getDevice(), &poolInfo, nullptr, &descriptorPool);

    // Allocate Tonemap
    VkDescriptorSetAllocateInfo toneAllocInfo{};
    toneAllocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    toneAllocInfo.descriptorPool = descriptorPool;
    toneAllocInfo.descriptorSetCount = 1;
    toneAllocInfo.pSetLayouts = &tonemapDescriptorLayout;
    vkAllocateDescriptorSets(m_device.getDevice(), &toneAllocInfo, &tonemapDescriptorSet);

    // Update Tonemap (Bindings 0..4)
    VkDescriptorImageInfo hdrImageInfo{};
    hdrImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    hdrImageInfo.imageView = hdrView;
    hdrImageInfo.sampler = linearSampler;

    VkDescriptorImageInfo bloomImageInfo{};
    bloomImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    bloomImageInfo.imageView = bloomView;
    bloomImageInfo.sampler = linearSampler;

    VkDescriptorImageInfo velImageInfo{};
    velImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    velImageInfo.imageView = (m_velocityView != VK_NULL_HANDLE) ? m_velocityView : hdrView;
    velImageInfo.sampler = linearSampler;

    VkDescriptorImageInfo posImageInfo{};
    posImageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    posImageInfo.imageView = (m_positionView != VK_NULL_HANDLE) ? m_positionView : hdrView;
    posImageInfo.sampler = linearSampler;

    VkDescriptorBufferInfo ppUboInfo{};
    ppUboInfo.buffer = m_ppUboBuffer;
    ppUboInfo.offset = 0;
    ppUboInfo.range  = sizeof(PostProcessUBOData);

    std::array<VkWriteDescriptorSet, 5> toneWrites{};
    toneWrites[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    toneWrites[0].dstSet = tonemapDescriptorSet;
    toneWrites[0].dstBinding = 0;
    toneWrites[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    toneWrites[0].descriptorCount = 1;
    toneWrites[0].pImageInfo = &hdrImageInfo;

    toneWrites[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    toneWrites[1].dstSet = tonemapDescriptorSet;
    toneWrites[1].dstBinding = 1;
    toneWrites[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    toneWrites[1].descriptorCount = 1;
    toneWrites[1].pImageInfo = &bloomImageInfo;

    toneWrites[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    toneWrites[2].dstSet = tonemapDescriptorSet;
    toneWrites[2].dstBinding = 2;
    toneWrites[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    toneWrites[2].descriptorCount = 1;
    toneWrites[2].pImageInfo = &velImageInfo;

    toneWrites[3].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    toneWrites[3].dstSet = tonemapDescriptorSet;
    toneWrites[3].dstBinding = 3;
    toneWrites[3].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    toneWrites[3].descriptorCount = 1;
    toneWrites[3].pImageInfo = &posImageInfo;

    toneWrites[4].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    toneWrites[4].dstSet = tonemapDescriptorSet;
    toneWrites[4].dstBinding = 4;
    toneWrites[4].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    toneWrites[4].descriptorCount = 1;
    toneWrites[4].pBufferInfo = &ppUboInfo;
    vkUpdateDescriptorSets(m_device.getDevice(), static_cast<uint32_t>(toneWrites.size()), toneWrites.data(), 0, nullptr);

    // Allocate Bloom sets
    // Downsample passes: 
    // Pass 0: read HDR_Color, write bloom_mip0
    // Pass i: read bloom_mip(i-1), write bloom_mip(i)
    bloomDownsampleSets.resize(bloomMipLevels);
    for(uint32_t i=0; i<bloomMipLevels; i++) {
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = descriptorPool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &bloomDescriptorLayout;
        vkAllocateDescriptorSets(m_device.getDevice(), &alloc, &bloomDownsampleSets[i]);

        VkDescriptorImageInfo inInfo{};
        inInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; // or GENERAL
        inInfo.imageView = (i == 0) ? hdrView : bloomMipViews[i-1];
        inInfo.sampler = linearSampler;

        VkDescriptorImageInfo outInfo{};
        outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        outInfo.imageView = bloomMipViews[i];

        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = bloomDownsampleSets[i];
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].descriptorCount = 1;
        writes[0].pImageInfo = &inInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = bloomDownsampleSets[i];
        writes[1].dstBinding = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].descriptorCount = 1;
        writes[1].pImageInfo = &outInfo;
        vkUpdateDescriptorSets(m_device.getDevice(), 2, writes.data(), 0, nullptr);
    }

    // Upsample passes:
    // Pass i: read bloom_mip(i), write bloom_mip(i-1) (with additive blending in compute)
    bloomUpsampleSets.resize(bloomMipLevels - 1);
    for(int i = bloomMipLevels - 1; i > 0; i--) {
        int targetMip = i - 1;
        VkDescriptorSetAllocateInfo alloc{};
        alloc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        alloc.descriptorPool = descriptorPool;
        alloc.descriptorSetCount = 1;
        alloc.pSetLayouts = &bloomDescriptorLayout;
        vkAllocateDescriptorSets(m_device.getDevice(), &alloc, &bloomUpsampleSets[targetMip]);

        VkDescriptorImageInfo inInfo{};
        inInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        inInfo.imageView = bloomMipViews[i];
        inInfo.sampler = linearSampler;

        VkDescriptorImageInfo outInfo{};
        outInfo.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
        outInfo.imageView = bloomMipViews[targetMip];

        std::array<VkWriteDescriptorSet, 2> writes{};
        writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[0].dstSet = bloomUpsampleSets[targetMip];
        writes[0].dstBinding = 0;
        writes[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        writes[0].descriptorCount = 1;
        writes[0].pImageInfo = &inInfo;

        writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[1].dstSet = bloomUpsampleSets[targetMip];
        writes[1].dstBinding = 1;
        writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
        writes[1].descriptorCount = 1;
        writes[1].pImageInfo = &outInfo;
        vkUpdateDescriptorSets(m_device.getDevice(), 2, writes.data(), 0, nullptr);
    }
}

void HDRPipeline::executeBloom(VkCommandBuffer cmd) {
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomDownsamplePipeline);
    
    // Helper lambda for barrier
    auto imageBarrier = [](VkCommandBuffer cb, VkImage image, uint32_t mipLevel, VkImageLayout oldLayout, VkImageLayout newLayout, VkAccessFlags srcAccess, VkAccessFlags dstAccess, VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage) {
        VkImageMemoryBarrier b{};
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.oldLayout = oldLayout;
        b.newLayout = newLayout;
        b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = image;
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.baseMipLevel = mipLevel;
        b.subresourceRange.levelCount = 1;
        b.subresourceRange.baseArrayLayer = 0;
        b.subresourceRange.layerCount = 1;
        b.srcAccessMask = srcAccess;
        b.dstAccessMask = dstAccess;
        vkCmdPipelineBarrier(cb, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
    };

    // Transition all bloom mips to GENERAL
    // [OLD BUG] Used srcStage TOP_OF_PIPE_BIT (WAR hazard against previous frame's tonemap fragment read):
    // for(uint32_t i=0; i<bloomMipLevels; i++) {
    //     imageBarrier(cmd, bloomImage, i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    // }
    for (uint32_t i = 0; i < bloomMipLevels; i++) {
        imageBarrier(cmd, bloomImage, i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL, 0, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
    }

    uint32_t srcWidth = m_extent.width;
    uint32_t srcHeight = m_extent.height;
    uint32_t mipWidth = std::max(1u, m_extent.width / 2);
    uint32_t mipHeight = std::max(1u, m_extent.height / 2);

    for (uint32_t i = 0; i < bloomMipLevels; i++) {
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomPipelineLayout, 0, 1, &bloomDownsampleSets[i], 0, nullptr);
        
        // [OLD BUG] Passed 1/dstMip instead of 1/srcMip (2x too large sampling footprint in bloom_downsample.comp):
        // float invRes[4] = {1.0f / mipWidth, 1.0f / mipHeight, 0.0f, 0.0f};
        float invRes[4] = {1.0f / static_cast<float>(srcWidth), 1.0f / static_cast<float>(srcHeight), 0.0f, 0.0f};
        // [OLD BUG] Threshold 1.0 caused normal sunlit diffuse/specular surfaces to trigger bloom glare:
        // if (i == 0) invRes[2] = 1.0f; // threshold for pass 0
        if (i == 0) invRes[2] = m_bloomEnabled ? m_bloomThreshold : 1e9f; // 1e9 disables bloom cleanly with all layout barriers intact
        vkCmdPushConstants(cmd, bloomPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float)*4, invRes);
        
        vkCmdDispatch(cmd, (mipWidth + 7)/8, (mipHeight + 7)/8, 1);

        // Transition current mip to READ_ONLY for next pass
        imageBarrier(cmd, bloomImage, i, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

        srcWidth = mipWidth;
        srcHeight = mipHeight;
        mipWidth = std::max(1u, mipWidth / 2);
        mipHeight = std::max(1u, mipHeight / 2);
    }

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomUpsamplePipeline);

    for (int i = bloomMipLevels - 1; i > 0; i--) {
        int targetMip = i - 1;
        mipWidth = std::max(1u, (m_extent.width / 2) >> targetMip);
        mipHeight = std::max(1u, (m_extent.height / 2) >> targetMip);

        // [OLD BUG] Missing VK_ACCESS_SHADER_READ_BIT needed for imageLoad(dstImage, coord) in bloom_upsample.comp:
        // imageBarrier(cmd, bloomImage, targetMip, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        imageBarrier(cmd, bloomImage, targetMip, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, bloomPipelineLayout, 0, 1, &bloomUpsampleSets[targetMip], 0, nullptr);
        
        float pc[4] = {0.005f, 0.0f, 0.0f, 0.0f}; // filter radius
        vkCmdPushConstants(cmd, bloomPipelineLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(float)*4, pc);
        
        vkCmdDispatch(cmd, (mipWidth + 7)/8, (mipHeight + 7)/8, 1);

        // [OLD BUG] dstStage only had COMPUTE_SHADER_BIT, missing FRAGMENT_SHADER_BIT for tonemap.frag sampling mip 0:
        // imageBarrier(cmd, bloomImage, targetMip, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        VkPipelineStageFlags dstStage = (targetMip == 0) ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT;
        imageBarrier(cmd, bloomImage, targetMip, VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, dstStage);
    }
}

void HDRPipeline::executeTonemap(VkCommandBuffer cmd, VkExtent2D extent) {
    VkRenderPassBeginInfo renderPassInfo{};
    renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    renderPassInfo.renderPass = tonemapRenderPass;
    renderPassInfo.framebuffer = tonemapFramebuffer;
    renderPassInfo.renderArea.offset = {0, 0};
    renderPassInfo.renderArea.extent = extent;

    // [FIX 5] Magenta clear for debugging — if viewport is magenta, tonemap pass runs but shader doesn't write
    VkClearValue clearColor = {};
    clearColor.color = {{1.0f, 0.0f, 1.0f, 1.0f}}; 
    renderPassInfo.clearValueCount = 1;
    renderPassInfo.pClearValues = &clearColor;

    vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    
    VkViewport viewportFullscreen{};
    viewportFullscreen.width = (float)extent.width;
    viewportFullscreen.height = (float)extent.height;
    viewportFullscreen.minDepth = 0.0f;
    viewportFullscreen.maxDepth = 1.0f;
    vkCmdSetViewport(cmd, 0, 1, &viewportFullscreen);

    VkRect2D scissorFullscreen{};
    scissorFullscreen.offset = {0, 0};
    scissorFullscreen.extent = extent;
    vkCmdSetScissor(cmd, 0, 1, &scissorFullscreen);
    
    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemapPipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, tonemapPipelineLayout, 0, 1, &tonemapDescriptorSet, 0, nullptr);
    
    // [OLD BUG] Hardcoded exposure=1.0f; now driven live by EngineSettings::exposure:
    // float exposure[2] = {1.0f, 2.2f};
    float exposure[2] = {m_exposure, 2.2f};
    vkCmdPushConstants(cmd, tonemapPipelineLayout, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(float)*2, exposure);
    
    vkCmdDraw(cmd, 3, 1, 0, 0); // Triangle for fullscreen quad
    
    vkCmdEndRenderPass(cmd);
}

void HDRPipeline::updateAuxiliaryViews(VkImageView velocityView, VkImageView positionView) {
    m_velocityView = velocityView;
    m_positionView = positionView;
    if (tonemapDescriptorSet == VK_NULL_HANDLE || linearSampler == VK_NULL_HANDLE) return;

    VkDescriptorImageInfo velInfo{};
    velInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    velInfo.imageView   = (m_velocityView != VK_NULL_HANDLE) ? m_velocityView : hdrView;
    velInfo.sampler     = linearSampler;

    VkDescriptorImageInfo posInfo{};
    posInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    posInfo.imageView   = (m_positionView != VK_NULL_HANDLE) ? m_positionView : hdrView;
    posInfo.sampler     = linearSampler;

    std::array<VkWriteDescriptorSet, 2> writes{};
    writes[0].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[0].dstSet          = tonemapDescriptorSet;
    writes[0].dstBinding      = 2;
    writes[0].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[0].descriptorCount = 1;
    writes[0].pImageInfo      = &velInfo;

    writes[1].sType           = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    writes[1].dstSet          = tonemapDescriptorSet;
    writes[1].dstBinding      = 3;
    writes[1].descriptorType  = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    writes[1].descriptorCount = 1;
    writes[1].pImageInfo      = &posInfo;

    vkUpdateDescriptorSets(m_device.getDevice(), static_cast<uint32_t>(writes.size()), writes.data(), 0, nullptr);
}

void HDRPipeline::updatePostProcessSettings(const PostProcessSettings& settings, const glm::vec3& cameraPos, float timeSec) {
    m_activePP       = settings;
    m_exposure       = settings.exposure;
    m_bloomThreshold = std::max(0.1f, settings.bloomThreshold);
    if (!m_ppUboMapped) return;
    const bool hasAux = (m_velocityView != VK_NULL_HANDLE && m_positionView != VK_NULL_HANDLE);
    PostProcessSettings eff = settings;
    if (!m_bloomEnabled) eff.bloomIntensity = 0.0f;
    PostProcessUBOData ubo = PostProcessUBOData::Pack(eff, cameraPos, timeSec, m_extent.width, m_extent.height, hasAux);
    std::memcpy(m_ppUboMapped, &ubo, sizeof(ubo));
}

} // namespace Renderer
} // namespace Cogent
