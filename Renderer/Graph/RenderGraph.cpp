#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "RenderGraph.hpp"
#include <algorithm>
#include <cstdio>
#include <iostream>
#include <sstream>
#include "../../Core/Logger.hpp"
#include "../../Core/Diagnostics/Profiler.hpp"
#include "../../Core/Diagnostics/GpuBreadcrumbs.hpp"

namespace {

inline VkDeviceSize AlignUpBytes(VkDeviceSize val, VkDeviceSize align) {
    if (align <= 1) return val;
    return ((val + align - 1) / align) * align;
}

inline bool LifetimesOverlap(int firstA, int lastA, int firstB, int lastB) {
    // Disjoint iff lastA < firstB || lastB < firstA (Yuriy O'Donnell / Frostbite FrameGraph)
    return !(lastA < firstB || lastB < firstA);
}

inline bool ByteRangesOverlap(VkDeviceSize offA, VkDeviceSize szA, VkDeviceSize offB, VkDeviceSize szB) {
    return !(offA + szA <= offB || offB + szB <= offA);
}

uint32_t FindDeviceLocalMemoryType(VkPhysicalDevice physDev, uint32_t typeBits, VkMemoryPropertyFlags requiredFlags) {
    VkPhysicalDeviceMemoryProperties memProps{};
    vkGetPhysicalDeviceMemoryProperties(physDev, &memProps);
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0u &&
            (memProps.memoryTypes[i].propertyFlags & requiredFlags) == requiredFlags) {
            return i;
        }
    }
    // Fallback to any compatible memory type
    for (uint32_t i = 0; i < memProps.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) != 0u) return i;
    }
    return UINT32_MAX;
}

} // anonymous namespace

bool& RenderGraph::AliasingEnabled() {
    static bool s_enabled = true;
    return s_enabled;
}

RenderGraph::RenderGraph(GraphicsDevice& device) : device(device) {}

RenderGraph::~RenderGraph() {
    cleanup();
}

void RenderGraph::destroyTransientResources() {
    VkDevice dev = device.getDevice();
    if (dev != VK_NULL_HANDLE) {
        for (auto& pair : resources) {
            auto& res = pair.second;
            if (!res.isTransient) continue;
            if (res.view != VK_NULL_HANDLE) {
                vkDestroyImageView(dev, res.view, nullptr);
                res.view = VK_NULL_HANDLE;
            }
            if (res.usesAliasedPool) {
                if (res.image != VK_NULL_HANDLE) {
                    vkDestroyImage(dev, res.image, nullptr);
                    res.image = VK_NULL_HANDLE;
                }
            } else if (res.image != VK_NULL_HANDLE && res.allocation != VK_NULL_HANDLE) {
                vmaDestroyImage(device.getAllocator(), res.image, res.allocation);
                res.image      = VK_NULL_HANDLE;
                res.allocation = VK_NULL_HANDLE;
            }
        }
        for (VkDeviceMemory mem : aliasedPools) {
            if (mem != VK_NULL_HANDLE) {
                vkFreeMemory(dev, mem, nullptr);
            }
        }
    }
    aliasedPools.clear();
}

void RenderGraph::cleanup() {
    destroyTransientResources();
    resources.clear();
    passes.clear();
    lastAliasingReport = TransientAliasingReport{};
}

void RenderGraph::registerImage(const std::string& name, VkImage image, VkImageView view, VkFormat format, VkImageLayout initialLayout) {
    RenderGraphResource res{};
    res.name = name;
    res.image = image;
    res.view = view;
    res.format = format;
    res.isTransient = false;
    res.currentLayout = initialLayout;
    res.currentAccess = 0;
    res.currentStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

    resources[name] = res;
}

void RenderGraph::createTransientImage(const std::string& name, VkFormat format, VkExtent3D extent, VkImageUsageFlags usage) {
    RenderGraphResource res{};
    res.name          = name;
    res.format        = format;
    res.extent        = extent;
    res.usage         = usage;
    res.isTransient   = true;
    res.currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    res.currentAccess = 0;
    res.currentStage  = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;

    VkImageCreateInfo imageInfo{};
    imageInfo.sType         = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    imageInfo.flags         = AliasingEnabled() ? VK_IMAGE_CREATE_ALIAS_BIT : 0u;
    imageInfo.imageType     = VK_IMAGE_TYPE_2D;
    imageInfo.extent        = extent;
    imageInfo.mipLevels     = 1;
    imageInfo.arrayLayers   = 1;
    imageInfo.format        = format;
    imageInfo.tiling        = VK_IMAGE_TILING_OPTIMAL;
    imageInfo.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    imageInfo.usage         = usage;
    imageInfo.sharingMode   = VK_SHARING_MODE_EXCLUSIVE;
    imageInfo.samples       = VK_SAMPLE_COUNT_1_BIT;

    // [FIX-67] Create VkImage first & defer VkDeviceMemory binding until compile() so non-overlapping lifetimes share memory!
    VkDevice dev = device.getDevice();
    if (vkCreateImage(dev, &imageInfo, nullptr, &res.image) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create transient VkImage in RenderGraph: " + name);
    }
    VkMemoryRequirements memReq{};
    vkGetImageMemoryRequirements(dev, res.image, &memReq);
    res.usesAliasedPool = true;
    res.memSize         = memReq.size;
    res.memAlignment    = std::max<VkDeviceSize>(memReq.alignment, 1);
    res.memTypeBits     = memReq.memoryTypeBits;

    resources[name] = res;
}

VkImageView RenderGraph::getImageView(const std::string& name) {
    auto it = resources.find(name);
    if (it != resources.end()) {
        return it->second.view;
    }
    return VK_NULL_HANDLE;
}

void RenderGraph::addPass(RenderPassNode node) {
    passes.push_back(std::move(node));
}

// ============================================================================
// [FIX-67] Frostbite-Style First-Fit Interval Graph Coloring Aliasing Solver
//  - Condition: two resources may share bytes iff lastA < firstB || lastB < firstA
//  - Alignment: offset % alignment == 0 for every resource
// ============================================================================
TransientAliasingReport RenderGraph::SolveTransientAliasing(
    const std::vector<TransientAliasingInput>& inputs,
    bool enableAliasing)
{
    TransientAliasingReport rep{};
    rep.aliasingEnabled = enableAliasing;
    rep.transientCount  = static_cast<uint32_t>(inputs.size());
    if (inputs.empty()) return rep;

    // Order largest-first (classic first-fit decreasing bin packing -> higher VRAM reuse!)
    std::vector<size_t> order(inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return inputs[a].size > inputs[b].size;
    });

    std::vector<TransientAliasedPlacement> placed;
    placed.reserve(inputs.size());

    VkDeviceSize linearCursor = 0;
    VkDeviceSize poolHighWater = 0;
    uint64_t totalUnaliased = 0;

    for (size_t idx : order) {
        const auto& in = inputs[idx];
        const VkDeviceSize align = std::max<VkDeviceSize>(in.alignment, 1);
        const VkDeviceSize sz    = in.size;
        totalUnaliased += sz;

        VkDeviceSize chosenOffset = 0;
        if (!enableAliasing) {
            chosenOffset = AlignUpBytes(linearCursor, align);
            linearCursor = chosenOffset + sz;
        } else {
            // Collect byte intervals of already-placed resources whose lifetime overlaps [in.firstPass, in.lastPass]
            std::vector<std::pair<VkDeviceSize, VkDeviceSize>> busy;
            busy.reserve(placed.size());
            for (const auto& p : placed) {
                if (LifetimesOverlap(in.firstPass, in.lastPass, p.firstPass, p.lastPass)) {
                    busy.emplace_back(p.offset, p.offset + p.size);
                }
            }
            std::sort(busy.begin(), busy.end());

            // First-Fit scan from offset 0
            VkDeviceSize cand = 0;
            for (const auto& iv : busy) {
                cand = AlignUpBytes(cand, align);
                if (cand + sz <= iv.first) {
                    break; // Fits cleanly in the gap before iv!
                }
                if (cand < iv.second) {
                    cand = iv.second;
                }
            }
            chosenOffset = AlignUpBytes(cand, align);
        }

        TransientAliasedPlacement pl{};
        pl.name      = in.name;
        pl.offset    = chosenOffset;
        pl.size      = sz;
        pl.alignment = align;
        pl.firstPass = in.firstPass;
        pl.lastPass  = in.lastPass;
        placed.push_back(pl);

        poolHighWater = std::max(poolHighWater, chosenOffset + sz);
    }

    // Formal verification: zero illegal overlaps & 100% alignment compliance
    bool overlapOk = true;
    bool alignOk   = true;
    for (size_t i = 0; i < placed.size(); ++i) {
        if ((placed[i].offset % placed[i].alignment) != 0) alignOk = false;
        for (size_t j = i + 1; j < placed.size(); ++j) {
            if (LifetimesOverlap(placed[i].firstPass, placed[i].lastPass, placed[j].firstPass, placed[j].lastPass) &&
                ByteRangesOverlap(placed[i].offset, placed[i].size, placed[j].offset, placed[j].size)) {
                overlapOk = false;
            }
        }
    }

    rep.unaliasedBytes      = totalUnaliased;
    rep.aliasedPoolBytes    = poolHighWater;
    rep.savedBytes          = (totalUnaliased > poolHighWater) ? (totalUnaliased - poolHighWater) : 0ULL;
    rep.savedPercent        = (totalUnaliased > 0ULL)
        ? (static_cast<float>(rep.savedBytes) * 100.0f / static_cast<float>(totalUnaliased))
        : 0.0f;
    rep.overlapFreeVerified = overlapOk;
    rep.alignmentVerified   = alignOk;
    rep.placements          = std::move(placed);
    return rep;
}

void RenderGraph::bindAliasedTransientPool() {
    // 1. Compute exact [firstPass, lastPass] lifetime interval for every transient resource across all passes
    for (auto& kv : resources) {
        kv.second.firstPass = -1;
        kv.second.lastPass  = -1;
    }
    auto touchResource = [&](const std::string& nm, int passIdx) {
        auto it = resources.find(nm);
        if (it == resources.end()) return;
        if (it->second.firstPass < 0 || passIdx < it->second.firstPass) it->second.firstPass = passIdx;
        if (passIdx > it->second.lastPass) it->second.lastPass = passIdx;
    };
    for (int pIdx = 0; pIdx < static_cast<int>(passes.size()); ++pIdx) {
        for (const auto& r : passes[pIdx].inputs)             touchResource(r.name, pIdx);
        for (const auto& r : passes[pIdx].outputs)            touchResource(r.name, pIdx);
        for (const auto& r : passes[pIdx].postStateOverrides) touchResource(r.name, pIdx);
    }

    // 2. Group unbound transient VkImages by their preferred DEVICE_LOCAL memoryTypeIndex
    VkDevice dev = device.getDevice();
    VkPhysicalDevice physDev = device.getPhysicalDevice();
    std::unordered_map<uint32_t, std::vector<TransientAliasingInput>> groups;
    for (auto& kv : resources) {
        auto& res = kv.second;
        if (!res.isTransient || !res.usesAliasedPool || res.image == VK_NULL_HANDLE || res.view != VK_NULL_HANDLE) continue;
        uint32_t mType = FindDeviceLocalMemoryType(physDev, res.memTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        if (mType == UINT32_MAX) continue;
        int fPass = (res.firstPass >= 0) ? res.firstPass : 0;
        int lPass = (res.lastPass  >= 0) ? res.lastPass  : std::max(0, static_cast<int>(passes.size()) - 1);
        groups[mType].push_back({ res.name, res.memSize, res.memAlignment, fPass, lPass });
    }

    lastAliasingReport = TransientAliasingReport{};
    lastAliasingReport.aliasingEnabled = AliasingEnabled();
    if (groups.empty()) return;

    // 3. Allocate 1 shared VkDeviceMemory per memory type & bind every transient image at its aliased offset!
    for (const auto& g : groups) {
        uint32_t memTypeIdx = g.first;
        TransientAliasingReport grpRep = SolveTransientAliasing(g.second, AliasingEnabled());
        if (grpRep.aliasedPoolBytes == 0) continue;

        VkMemoryAllocateInfo allocInfo{};
        allocInfo.sType           = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        allocInfo.allocationSize  = grpRep.aliasedPoolBytes;
        allocInfo.memoryTypeIndex = memTypeIdx;

        VkDeviceMemory poolMem = VK_NULL_HANDLE;
        if (vkAllocateMemory(dev, &allocInfo, nullptr, &poolMem) != VK_SUCCESS) {
            throw std::runtime_error("RenderGraph: Failed to allocate aliased transient VkDeviceMemory pool!");
        }
        aliasedPools.push_back(poolMem);

        for (const auto& pl : grpRep.placements) {
            auto& res = resources[pl.name];
            res.aliasedOffset = pl.offset;
            if (vkBindImageMemory(dev, res.image, poolMem, pl.offset) != VK_SUCCESS) {
                throw std::runtime_error("RenderGraph: vkBindImageMemory failed for transient image " + pl.name);
            }

            VkImageViewCreateInfo viewInfo{};
            viewInfo.sType    = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
            viewInfo.image    = res.image;
            viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
            viewInfo.format   = res.format;
            if (res.format == VK_FORMAT_D32_SFLOAT || res.format == VK_FORMAT_D24_UNORM_S8_UINT ||
                res.format == VK_FORMAT_D16_UNORM  || res.format == VK_FORMAT_D32_SFLOAT_S8_UINT) {
                viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
            } else {
                viewInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            }
            viewInfo.subresourceRange.baseMipLevel   = 0;
            viewInfo.subresourceRange.levelCount     = 1;
            viewInfo.subresourceRange.baseArrayLayer = 0;
            viewInfo.subresourceRange.layerCount     = 1;

            if (vkCreateImageView(dev, &viewInfo, nullptr, &res.view) != VK_SUCCESS) {
                throw std::runtime_error("RenderGraph: Failed to create transient VkImageView for " + pl.name);
            }
            lastAliasingReport.placements.push_back(pl);
        }

        lastAliasingReport.transientCount      += grpRep.transientCount;
        lastAliasingReport.unaliasedBytes      += grpRep.unaliasedBytes;
        lastAliasingReport.aliasedPoolBytes    += grpRep.aliasedPoolBytes;
        lastAliasingReport.savedBytes          += grpRep.savedBytes;
        lastAliasingReport.overlapFreeVerified  = lastAliasingReport.overlapFreeVerified && grpRep.overlapFreeVerified;
        lastAliasingReport.alignmentVerified    = lastAliasingReport.alignmentVerified && grpRep.alignmentVerified;
    }

    if (lastAliasingReport.unaliasedBytes > 0ULL) {
        lastAliasingReport.savedPercent =
            static_cast<float>(lastAliasingReport.savedBytes) * 100.0f /
            static_cast<float>(lastAliasingReport.unaliasedBytes);
    }
}

void RenderGraph::compile() {
    PROFILE_FUNCTION();
    // [FIX-67] Perform interval lifetime analysis & bind shared aliased VkDeviceMemory pool for transient targets!
    bindAliasedTransientPool();
    for (auto& pass : passes) {
        if (pass.setup) {
            pass.setup(device);
        }
    }
}

void RenderGraph::execute(VkCommandBuffer cmd, uint32_t imageIndex) {
    PROFILE_FUNCTION();
    auto& crumbs = Cogent::Diagnostics::GpuBreadcrumbs::Get();
    crumbs.beginFrame(++executeFrameCounter);

    for (uint32_t pIdx = 0; pIdx < static_cast<uint32_t>(passes.size()); ++pIdx) {
        auto& pass = passes[pIdx];
        crumbs.push(Cogent::Diagnostics::BreadcrumbPhase::PassBegin, pass.name.c_str(), pIdx);

        // 1. Pre-Pass Barriers (Transition Inputs & Outputs)
        for (const auto& input : pass.inputs) {
            auto it = resources.find(input.name);
            if (it != resources.end()) {
                insertBarrier(cmd, it->second, input);
            }
        }
        for (const auto& output : pass.outputs) {
            auto it = resources.find(output.name);
            if (it != resources.end()) {
                insertBarrier(cmd, it->second, output);
            }
        }

        // 2. Execute Pass
        if (pass.execute) {
            pass.execute(cmd, imageIndex);
        }

        // [FIX] Sync tracked state with VkRenderPass::finalLayout or manual in-pass transitions
        for (const auto& post : pass.postStateOverrides) {
            auto it = resources.find(post.name);
            if (it != resources.end()) {
                it->second.currentLayout = post.targetLayout;
                it->second.currentAccess = post.targetAccess;
                it->second.currentStage  = post.targetStage;
            }
        }

        crumbs.push(Cogent::Diagnostics::BreadcrumbPhase::PassEnd, pass.name.c_str(), pIdx);
    }
}

std::string RenderGraph::formatVramReport() const {
    std::ostringstream oss;
    char buf[256];
    snprintf(buf, sizeof(buf),
        "RenderGraph VRAM [r.rg_aliasing=%d]: Passes=%zu | Resources=%zu (Transient=%u) | Unaliased=%.2f MB -> Aliased=%.2f MB (Saved %.1f%%)",
        AliasingEnabled() ? 1 : 0,
        passes.size(), resources.size(), lastAliasingReport.transientCount,
        lastAliasingReport.unaliasedBytes / (1024.0 * 1024.0),
        lastAliasingReport.aliasedPoolBytes / (1024.0 * 1024.0),
        lastAliasingReport.savedPercent);
    oss << buf;
    for (const auto& pl : lastAliasingReport.placements) {
        char pbuf[160];
        snprintf(pbuf, sizeof(pbuf), "\n  [Transient] %-22s life=[%d..%d] off=%llu KB size=%llu KB",
            pl.name.c_str(), pl.firstPass, pl.lastPass,
            static_cast<unsigned long long>(pl.offset / 1024),
            static_cast<unsigned long long>(pl.size / 1024));
        oss << pbuf;
    }
    oss << "\n" << Cogent::Diagnostics::GpuBreadcrumbs::Get().formatReport(8u);
    return oss.str();
}

void RenderGraph::insertBarrier(VkCommandBuffer cmd, RenderGraphResource& resource, const RenderPassResourceInfo& target) {
    const VkAccessFlags writeMask =
        VK_ACCESS_SHADER_WRITE_BIT |
        VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_TRANSFER_WRITE_BIT |
        VK_ACCESS_MEMORY_WRITE_BIT;
    const bool hasWriteHazard = ((resource.currentAccess & writeMask) != 0) || ((target.targetAccess & writeMask) != 0);

    if (resource.currentLayout == target.targetLayout &&
        resource.currentAccess == target.targetAccess &&
        resource.currentStage == target.targetStage &&
        !hasWriteHazard) {
        return;
    }

    VkImageMemoryBarrier barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    barrier.oldLayout = resource.currentLayout;
    barrier.newLayout = target.targetLayout;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = resource.image;

    if (resource.format == VK_FORMAT_D32_SFLOAT ||
        resource.format == VK_FORMAT_D16_UNORM ||
        resource.format == VK_FORMAT_D32_SFLOAT_S8_UINT ||
        resource.format == VK_FORMAT_D24_UNORM_S8_UINT) {
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    } else {
        barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    }

    barrier.subresourceRange.baseMipLevel = 0;
    barrier.subresourceRange.levelCount = 1;
    barrier.subresourceRange.baseArrayLayer = 0;
    barrier.subresourceRange.layerCount = 1;

    barrier.srcAccessMask = resource.currentAccess;
    barrier.dstAccessMask = target.targetAccess;

    vkCmdPipelineBarrier(
        cmd,
        resource.currentStage,
        target.targetStage,
        0,
        0, nullptr,
        0, nullptr,
        1, &barrier
    );

    resource.currentLayout = target.targetLayout;
    resource.currentAccess = target.targetAccess;
    resource.currentStage = target.targetStage;
}
