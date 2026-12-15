#pragma once
#include <cstdint>
#include <vector>
#include <string>
#include <functional>
#include <unordered_map>
#include <vulkan/vulkan.h>
#include "GraphicsDevice.hpp"

#include <vk_mem_alloc.h>

// Resource State Tracking
struct RenderGraphResource {
    std::string name;
    VkImage image = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkExtent3D extent = { 0, 0, 1 };
    VkImageUsageFlags usage = 0;

    // For Transient / Graph-Managed Resources
    bool isTransient = false;
    bool usesAliasedPool = false;
    VmaAllocation allocation = VK_NULL_HANDLE;
    VkDeviceSize memSize = 0;
    VkDeviceSize memAlignment = 1;
    uint32_t memTypeBits = 0;
    VkDeviceSize aliasedOffset = 0;
    int firstPass = -1;
    int lastPass  = -1;

    VkImageLayout currentLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    VkAccessFlags currentAccess = 0;
    VkPipelineStageFlags currentStage = VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT;
};

struct RenderPassResourceInfo {
    std::string name;
    VkImageLayout targetLayout;
    VkAccessFlags targetAccess;
    VkPipelineStageFlags targetStage;
};

struct RenderPassNode {
    std::string name;
    std::vector<RenderPassResourceInfo> inputs;
    std::vector<RenderPassResourceInfo> outputs;
    // [FIX] Track post-pass layout/access changes performed by VkRenderPass::finalLayout or internal pass transitions
    std::vector<RenderPassResourceInfo> postStateOverrides;

    std::function<void(VkCommandBuffer, uint32_t)> execute;
    std::function<void(GraphicsDevice&)> setup;
};

// ============================================================================
// [FIX-67] Frostbite-Style First-Fit Interval Transient Memory Aliasing
// ============================================================================
struct TransientAliasingInput {
    std::string  name;
    VkDeviceSize size      = 0;
    VkDeviceSize alignment = 256;
    int          firstPass = 0;
    int          lastPass  = 0;
};

struct TransientAliasedPlacement {
    std::string  name;
    VkDeviceSize offset    = 0;
    VkDeviceSize size      = 0;
    VkDeviceSize alignment = 256;
    int          firstPass = 0;
    int          lastPass  = 0;
};

struct TransientAliasingReport {
    bool         aliasingEnabled     = true;
    uint32_t     transientCount      = 0;
    uint64_t     unaliasedBytes      = 0;
    uint64_t     aliasedPoolBytes    = 0;
    uint64_t     savedBytes          = 0;
    float        savedPercent        = 0.0f;
    bool         overlapFreeVerified = true;
    bool         alignmentVerified   = true;
    std::vector<TransientAliasedPlacement> placements;
};

class RenderGraph {
public:
    RenderGraph(GraphicsDevice& device);
    ~RenderGraph();

    // registration
    void registerImage(const std::string& name, VkImage image, VkImageView view, VkFormat format, VkImageLayout initialLayout = VK_IMAGE_LAYOUT_UNDEFINED);
    void createTransientImage(const std::string& name, VkFormat format, VkExtent3D extent, VkImageUsageFlags usage);

    void addPass(RenderPassNode node);
    void compile();
    void execute(VkCommandBuffer cmd, uint32_t imageIndex);
    void cleanup();

    VkImageView getImageView(const std::string& name);

    // [FIX-67] Global runtime toggle wired to CVar `r.rg_aliasing 1/0`
    static bool& AliasingEnabled();

    // [FIX-67] Pure Frostbite First-Fit Interval Graph Coloring Solver + Verifier
    static TransientAliasingReport SolveTransientAliasing(
        const std::vector<TransientAliasingInput>& inputs,
        bool enableAliasing
    );

    const TransientAliasingReport& getAliasingReport() const { return lastAliasingReport; }
    size_t                         getPassCount() const { return passes.size(); }
    size_t                         getResourceCount() const { return resources.size(); }
    std::string                    formatVramReport() const;

private:
    void insertBarrier(VkCommandBuffer cmd, RenderGraphResource& resource, const RenderPassResourceInfo& target);
    void bindAliasedTransientPool();
    void destroyTransientResources();

    GraphicsDevice& device;
    std::vector<RenderPassNode> passes;
    std::unordered_map<std::string, RenderGraphResource> resources;

    // [FIX-67] Shared VkDeviceMemory pools backing aliased transient render targets (grouped by memoryTypeIndex)
    std::vector<VkDeviceMemory> aliasedPools;
    TransientAliasingReport     lastAliasingReport{};
    uint64_t                    executeFrameCounter = 0;
};
