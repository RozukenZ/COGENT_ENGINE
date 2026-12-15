#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "PathTracerPass.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Core/EmbeddedShaders.hpp"
#include "../Core/Logger.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace Cogent::RayTracing {

VkExtent2D PathTracerPass::ComputeHalfExtent(VkExtent2D fullExt) {
    // Half-res capped at 768x432 so accum(RGBA32F) + display(RGBA16F) + SSBOs stay < 16 MB VRAM (< 24 MB)!
    uint32_t w = std::max(64u, (fullExt.width  + 1u) / 2u);
    uint32_t h = std::max(64u, (fullExt.height + 1u) / 2u);
    w = std::min(w, 768u);
    h = std::min(h, 432u);
    return VkExtent2D{ w, h };
}

PathTracerPass::PathTracerPass(GraphicsDevice& device, VkExtent2D fullExtent)
    : m_device(device), m_fullExtent(fullExtent), m_halfExtent(ComputeHalfExtent(fullExtent)) {}

PathTracerPass::~PathTracerPass() {
    VkDevice dev = m_device.getDevice();
    if (dev == VK_NULL_HANDLE) return;

    destroyGpuResources();

    if (m_pipeline != VK_NULL_HANDLE)      vkDestroyPipeline(dev, m_pipeline, nullptr);
    if (m_pipeLayout != VK_NULL_HANDLE)    vkDestroyPipelineLayout(dev, m_pipeLayout, nullptr);
    if (m_descPool != VK_NULL_HANDLE)      vkDestroyDescriptorPool(dev, m_descPool, nullptr);
    if (m_setLayout != VK_NULL_HANDLE)     vkDestroyDescriptorSetLayout(dev, m_setLayout, nullptr);
    if (m_linearSampler != VK_NULL_HANDLE) vkDestroySampler(dev, m_linearSampler, nullptr);
}

void PathTracerPass::init() {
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
        throw std::runtime_error("PathTracerPass: Failed to create sampler!");
    }

    // Bindings: 0=accumImage, 1=outDisplay, 2=instances, 3=blasNodes, 4=blasTris
    std::array<VkDescriptorSetLayoutBinding, 5> b{};
    b[0] = { 0, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[1] = { 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[2] = { 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[3] = { 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
    b[4] = { 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };

    VkDescriptorSetLayoutCreateInfo li{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    li.bindingCount = static_cast<uint32_t>(b.size());
    li.pBindings    = b.data();
    if (vkCreateDescriptorSetLayout(dev, &li, nullptr, &m_setLayout) != VK_SUCCESS) {
        throw std::runtime_error("PathTracerPass: Failed to create descriptor set layout!");
    }

    std::array<VkDescriptorPoolSize, 2> ps{};
    ps[0] = { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  2 };
    ps[1] = { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 3 };
    VkDescriptorPoolCreateInfo pi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    pi.poolSizeCount = static_cast<uint32_t>(ps.size());
    pi.pPoolSizes    = ps.data();
    pi.maxSets       = 1;
    if (vkCreateDescriptorPool(dev, &pi, nullptr, &m_descPool) != VK_SUCCESS) {
        throw std::runtime_error("PathTracerPass: Failed to create descriptor pool!");
    }

    VkDescriptorSetAllocateInfo ai{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    ai.descriptorPool     = m_descPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts        = &m_setLayout;
    if (vkAllocateDescriptorSets(dev, &ai, &m_descSet) != VK_SUCCESS) {
        throw std::runtime_error("PathTracerPass: Failed to allocate descriptor set!");
    }

    auto code = EmbeddedShaders::GetShader("pathtrace.comp.spv");
    if (code.empty()) {
        throw std::runtime_error("PathTracerPass: Missing embedded pathtrace.comp.spv!");
    }
    VkShaderModule mod = VulkanUtils::createShaderModule(dev, code);

    VkPushConstantRange pcr{ VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PathTracePushConstant) };
    VkPipelineLayoutCreateInfo pli{ VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
    pli.setLayoutCount         = 1;
    pli.pSetLayouts            = &m_setLayout;
    pli.pushConstantRangeCount = 1;
    pli.pPushConstantRanges    = &pcr;
    if (vkCreatePipelineLayout(dev, &pli, nullptr, &m_pipeLayout) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("PathTracerPass: Failed to create pipeline layout!");
    }

    VkComputePipelineCreateInfo cpi{ VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO };
    cpi.stage.sType  = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    cpi.stage.stage  = VK_SHADER_STAGE_COMPUTE_BIT;
    cpi.stage.module = mod;
    cpi.stage.pName  = "main";
    cpi.layout       = m_pipeLayout;
    if (vkCreateComputePipelines(dev, VK_NULL_HANDLE, 1, &cpi, nullptr, &m_pipeline) != VK_SUCCESS) {
        vkDestroyShaderModule(dev, mod, nullptr);
        throw std::runtime_error("PathTracerPass: Failed to create compute pipeline!");
    }
    vkDestroyShaderModule(dev, mod, nullptr);

    m_initialized        = true;
    m_allocated          = false;
    m_allocatedVramBytes = 0;
    LOG_INFO("PathTracerPass [FIX-72]: Ready (Lazy Allocation: 0.00 MB VRAM until r.pathtrace 1).");
}

void PathTracerPass::transitionImage(VkCommandBuffer cmd, VkImage img,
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

void PathTracerPass::createGpuResources() {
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
            throw std::runtime_error("PathTracerPass: Failed to create image!");
        }
        VkMemoryRequirements mr{};
        vkGetImageMemoryRequirements(dev, img, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("PathTracerPass: Failed to allocate image memory!");
        }
        vkBindImageMemory(dev, img, mem, 0);
        m_allocatedVramBytes += mr.size;

        VkImageViewCreateInfo vi{ VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
        vi.image            = img;
        vi.viewType         = VK_IMAGE_VIEW_TYPE_2D;
        vi.format           = fmt;
        vi.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
        if (vkCreateImageView(dev, &vi, nullptr, &view) != VK_SUCCESS) {
            throw std::runtime_error("PathTracerPass: Failed to create image view!");
        }
    };

    auto makeSSBO = [&](VkDeviceSize size, VkBuffer& buf, VkDeviceMemory& mem, void*& mapped) {
        VkBufferCreateInfo bi{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bi.size        = size;
        bi.usage       = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
        bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bi, nullptr, &buf) != VK_SUCCESS) {
            throw std::runtime_error("PathTracerPass: Failed to create SSBO!");
        }
        VkMemoryRequirements mr{};
        vkGetBufferMemoryRequirements(dev, buf, &mr);
        VkMemoryAllocateInfo ai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        ai.allocationSize  = mr.size;
        ai.memoryTypeIndex = m_device.findMemoryType(mr.memoryTypeBits,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &ai, nullptr, &mem) != VK_SUCCESS) {
            throw std::runtime_error("PathTracerPass: Failed to allocate SSBO memory!");
        }
        vkBindBufferMemory(dev, buf, mem, 0);
        vkMapMemory(dev, mem, 0, size, 0, &mapped);
        std::memset(mapped, 0, static_cast<size_t>(size));
        m_allocatedVramBytes += mr.size;
    };

    makeImg(VK_FORMAT_R32G32B32A32_SFLOAT, m_accumImg,   m_accumMem,   m_accumView);
    makeImg(VK_FORMAT_R16G16B16A16_SFLOAT, m_displayImg, m_displayMem, m_displayView);

    makeSSBO(sizeof(PTInstanceGPU) * MAX_PT_INSTANCES, m_instBuf, m_instMem, m_instMapped);
    makeSSBO(sizeof(BVHNode)       * MAX_PT_NODES,     m_nodeBuf, m_nodeMem, m_nodeMapped);
    makeSSBO(sizeof(PTTriangleGPU) * MAX_PT_TRIS,      m_triBuf,  m_triMem,  m_triMapped);

    // Clear images and put accumImg in GENERAL, displayImg in SHADER_READ_ONLY_OPTIMAL
    VkCommandBuffer cmd = m_device.beginSingleTimeCommands();
    VkClearColorValue zeroClear = {{ 0.0f, 0.0f, 0.0f, 0.0f }};
    VkImageSubresourceRange rng = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };

    transitionImage(cmd, m_accumImg,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdClearColorImage(cmd, m_accumImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &rng);
    transitionImage(cmd, m_accumImg,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    transitionImage(cmd, m_displayImg,
        VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
        0, VK_ACCESS_TRANSFER_WRITE_BIT,
        VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    vkCmdClearColorImage(cmd, m_displayImg, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &zeroClear, 1, &rng);
    transitionImage(cmd, m_displayImg,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    m_device.endSingleTimeCommands(cmd);

    m_allocated                    = true;
    m_sampleCount                  = 0;
    m_telemetry.allocated          = true;
    m_telemetry.width              = m_halfExtent.width;
    m_telemetry.height             = m_halfExtent.height;
    m_telemetry.allocatedVramBytes = m_allocatedVramBytes;

    updateDescriptors();
}

void PathTracerPass::destroyGpuResources() {
    VkDevice dev = m_device.getDevice();
    auto killImg = [&](VkImage& img, VkDeviceMemory& mem, VkImageView& view) {
        if (view != VK_NULL_HANDLE) { vkDestroyImageView(dev, view, nullptr); view = VK_NULL_HANDLE; }
        if (img != VK_NULL_HANDLE)  { vkDestroyImage(dev, img, nullptr);      img = VK_NULL_HANDLE; }
        if (mem != VK_NULL_HANDLE)  { vkFreeMemory(dev, mem, nullptr);        mem = VK_NULL_HANDLE; }
    };
    auto killBuf = [&](VkBuffer& buf, VkDeviceMemory& mem, void*& mapped) {
        if (mapped && mem != VK_NULL_HANDLE) { vkUnmapMemory(dev, mem); mapped = nullptr; }
        if (buf != VK_NULL_HANDLE) { vkDestroyBuffer(dev, buf, nullptr); buf = VK_NULL_HANDLE; }
        if (mem != VK_NULL_HANDLE) { vkFreeMemory(dev, mem, nullptr);    mem = VK_NULL_HANDLE; }
    };

    killImg(m_accumImg,   m_accumMem,   m_accumView);
    killImg(m_displayImg, m_displayMem, m_displayView);
    killBuf(m_instBuf,    m_instMem,    m_instMapped);
    killBuf(m_nodeBuf,    m_nodeMem,    m_nodeMapped);
    killBuf(m_triBuf,     m_triMem,     m_triMapped);

    m_meshRootNode.clear();
    m_meshVertSig.clear();
    m_flatNodes.clear();
    m_flatTris.clear();

    m_allocated                    = false;
    m_sampleCount                  = 0;
    m_allocatedVramBytes           = 0;
    m_telemetry.allocated          = false;
    m_telemetry.allocatedVramBytes = 0;
    m_telemetry.width              = 0;
    m_telemetry.height             = 0;
}

void PathTracerPass::updateDescriptors() {
    if (!m_initialized || !m_allocated) return;
    VkDevice dev = m_device.getDevice();

    VkDescriptorImageInfo  accInf{ VK_NULL_HANDLE, m_accumView,   VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorImageInfo  dspInf{ VK_NULL_HANDLE, m_displayView, VK_IMAGE_LAYOUT_GENERAL };
    VkDescriptorBufferInfo insInf{ m_instBuf, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo nodInf{ m_nodeBuf, 0, VK_WHOLE_SIZE };
    VkDescriptorBufferInfo triInf{ m_triBuf,  0, VK_WHOLE_SIZE };

    std::array<VkWriteDescriptorSet, 5> w{};
    w[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_descSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  &accInf, nullptr, nullptr };
    w[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_descSet, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,  &dspInf, nullptr, nullptr };
    w[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_descSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &insInf, nullptr };
    w[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_descSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &nodInf, nullptr };
    w[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, m_descSet, 4, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &triInf, nullptr };
    vkUpdateDescriptorSets(dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
}

bool PathTracerPass::ensureAllocated() {
    if (!m_initialized || m_allocated) return false;
    createGpuResources();
    LOG_INFO("PathTracerPass [FIX-72]: Lazy-Allocated Progressive Path Tracer ("
        + std::to_string(m_halfExtent.width) + "x" + std::to_string(m_halfExtent.height) + ", "
        + std::to_string(static_cast<double>(m_allocatedVramBytes) / (1024.0 * 1024.0)) + " MB VRAM).");
    return true;
}

void PathTracerPass::releaseResources() {
    if (!m_allocated) return;
    vkDeviceWaitIdle(m_device.getDevice());
    destroyGpuResources();
    LOG_INFO("PathTracerPass [FIX-72]: Released Path Tracer resources (0.00 MB VRAM).");
}

void PathTracerPass::resize(VkExtent2D newFullExtent) {
    m_fullExtent = newFullExtent;
    m_halfExtent = ComputeHalfExtent(newFullExtent);
    if (m_allocated) {
        destroyGpuResources();
        createGpuResources();
    }
}

void PathTracerPass::syncScene(const std::vector<GameObject>& gameObjects, const std::vector<Model>& meshes, uint32_t layerMask) {
    if (!m_allocated || !m_instMapped || !m_nodeMapped || !m_triMapped) return;

    // 1. Rebuild per-mesh 16-bin SAH-BVH BLAS only if mesh count/signature changed
    bool blasDirty = (m_meshRootNode.size() != meshes.size());
    if (!blasDirty) {
        for (size_t i = 0; i < meshes.size(); ++i) {
            if (m_meshVertSig[i] != meshes[i].getIndices().size()) { blasDirty = true; break; }
        }
    }
    if (blasDirty) {
        m_blasBuilder.Cleanup();
        m_meshRootNode.assign(meshes.size(), -1);
        m_meshVertSig.resize(meshes.size(), 0);
        m_flatNodes.clear();
        m_flatTris.clear();

        for (size_t m = 0; m < meshes.size(); ++m) {
            const auto& v = meshes[m].getVertices();
            const auto& idx = meshes[m].getIndices();
            m_meshVertSig[m] = idx.size();
            if (v.empty() || idx.size() < 3u) continue;
            // Cap ultra-dense meshes cleanly so we stay within SSBO budget
            if (idx.size() / 3u > 8192u) continue;
            if (m_flatTris.size() + idx.size() / 3u >= MAX_PT_TRIS) break;

            uint32_t bid = m_blasBuilder.BuildBLAS(VK_NULL_HANDLE, v, idx);
            const BVHBlas* blas = m_blasBuilder.GetBLAS(bid);
            if (!blas || blas->nodes.empty()) continue;
            if (m_flatNodes.size() + blas->nodes.size() >= MAX_PT_NODES) break;

            const uint32_t nodeBase = static_cast<uint32_t>(m_flatNodes.size());
            const uint32_t triBase  = static_cast<uint32_t>(m_flatTris.size());

            // Pack triangles in BLAS leaf-reordered order so leaf leftFirst..+primCount is contiguous!
            for (uint32_t ti : blas->triIndices) {
                const auto& st = blas->triangles[ti];
                PTTriangleGPU gt{};
                gt.v0     = glm::vec4(st.v0, 0.0f);
                gt.e1     = glm::vec4(st.e1, 0.0f);
                gt.e2     = glm::vec4(st.e2, 0.0f);
                glm::vec3 sn = st.n0 + st.n1 + st.n2;
                gt.normal = glm::vec4((glm::length(sn) > 1e-4f) ? glm::normalize(sn) : glm::vec3(0,0,1), 0.0f);
                m_flatTris.push_back(gt);
            }
            for (const auto& nd : blas->nodes) {
                BVHNode shifted = nd;
                shifted.leftFirst += (nd.primCount > 0u) ? triBase : nodeBase;
                m_flatNodes.push_back(shifted);
            }
            m_meshRootNode[m] = static_cast<int32_t>(nodeBase);
        }

        if (!m_flatNodes.empty()) {
            std::memcpy(m_nodeMapped, m_flatNodes.data(), m_flatNodes.size() * sizeof(BVHNode));
        }
        if (!m_flatTris.empty()) {
            std::memcpy(m_triMapped, m_flatTris.data(), m_flatTris.size() * sizeof(PTTriangleGPU));
        }
    }

    // 2. Upload visible scene instances
    m_cpuInstances.clear();
    for (const auto& obj : gameObjects) {
        if (!obj.visible || obj.meshID == MESH_EMPTY) continue;
        if ((layerMask & (1u << (obj.layer & 31u))) == 0u) continue;
        if (m_cpuInstances.size() >= MAX_PT_INSTANCES) break;

        glm::vec3 bMin = obj.aabbMin - glm::vec3(0.01f);
        glm::vec3 bMax = obj.aabbMax + glm::vec3(0.01f);
        glm::mat4 safeM = obj.model;
        if (std::abs(glm::determinant(glm::mat3(safeM))) < 1e-8f) {
            safeM = glm::translate(glm::mat4(1.0f), (bMin + bMax) * 0.5f);
        }

        int32_t blasRoot = -1;
        if (obj.meshID >= 0 && static_cast<size_t>(obj.meshID) < m_meshRootNode.size()) {
            blasRoot = m_meshRootNode[obj.meshID];
        }

        glm::vec3 linCol(
            std::pow(std::clamp(obj.color.r, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.g, 0.0f, 1.0f), 2.2f),
            std::pow(std::clamp(obj.color.b, 0.0f, 1.0f), 2.2f));
        float emiss = obj.emissive;
        if (obj.isLight && obj.lightType != 0) {
            linCol = glm::clamp(obj.lightColor, glm::vec3(0.0f), glm::vec3(1.0f));
            emiss  = std::max(emiss, obj.lightIntensity * 2.0f);
        }

        PTInstanceGPU inst{};
        inst.invModel          = glm::inverse(safeM);
        inst.modelMat          = safeM;
        inst.boundsMinAndBlas  = glm::vec4(bMin, static_cast<float>(blasRoot));
        inst.boundsMaxAndEmiss = glm::vec4(bMax, emiss);
        inst.albedoAndRough    = glm::vec4(linCol, std::clamp(obj.roughness, 0.04f, 1.0f));
        inst.metalAndFlags     = glm::vec4(std::clamp(obj.metallic, 0.0f, 1.0f), 1.5f, 0.0f, 0.0f);
        m_cpuInstances.push_back(inst);
    }

    m_instanceCount = static_cast<uint32_t>(m_cpuInstances.size());
    m_telemetry.instanceCount = m_instanceCount;
    if (!m_cpuInstances.empty()) {
        std::memcpy(m_instMapped, m_cpuInstances.data(), m_cpuInstances.size() * sizeof(PTInstanceGPU));
    }
}

void PathTracerPass::execute(
    VkCommandBuffer cmd,
    bool enabled,
    const glm::mat4& viewProj,
    const glm::vec3& camPos,
    const glm::vec3& sunDir,
    float sunIntensity,
    const glm::vec3& skyZenith,
    uint32_t maxBounces)
{
    m_telemetry.enabled = enabled && m_allocated;
    if (!enabled || !m_initialized || !m_allocated) return; // True 0 ms when OFF!

    // Detect camera motion -> auto-reset progressive accumulation when camera moves!
    float matDiff = 0.0f;
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) {
            matDiff += std::abs(viewProj[c][r] - m_prevViewProj[c][r]);
        }
    }
    if (matDiff > 1e-4f) {
        m_sampleCount  = 0;
        m_prevViewProj = viewProj;
    }

    transitionImage(cmd, m_displayImg,
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_GENERAL,
        VK_ACCESS_SHADER_READ_BIT, VK_ACCESS_SHADER_WRITE_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);

    vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeline);
    vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, m_pipeLayout, 0, 1, &m_descSet, 0, nullptr);

    PathTracePushConstant pc{};
    pc.invViewProj       = glm::inverse(viewProj);
    pc.camPosAndSample   = glm::vec4(camPos, static_cast<float>(m_sampleCount));
    pc.sunDirAndInt      = glm::vec4(sunDir, sunIntensity);
    pc.dimsAndCounts     = glm::uvec4(m_halfExtent.width, m_halfExtent.height, m_instanceCount, std::clamp(maxBounces, 2u, 8u));
    pc.skyZenithAndHoriz = glm::vec4(skyZenith, static_cast<float>(m_frameSeed & 0xFFFFu));

    vkCmdPushConstants(cmd, m_pipeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(PathTracePushConstant), &pc);
    const uint32_t gx = (m_halfExtent.width  + 7u) / 8u;
    const uint32_t gy = (m_halfExtent.height + 7u) / 8u;
    vkCmdDispatch(cmd, gx, gy, 1);

    transitionImage(cmd, m_displayImg,
        VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT,
        VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
        VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    m_sampleCount++;
    m_frameSeed++;
    m_telemetry.accumulatedSamples = m_sampleCount;
}

} // namespace Cogent::RayTracing
