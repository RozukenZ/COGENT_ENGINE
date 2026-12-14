#pragma once
#include <vulkan/vulkan.h>
#include <vk_mem_alloc.h>
#include <vector>
#include <optional>
#include <stdexcept>
#include <iostream>

struct QueueFamilyIndices {
    std::optional<uint32_t> graphicsFamily;
    std::optional<uint32_t> presentFamily;
    std::optional<uint32_t> computeFamily;

    bool isComplete() {
        return graphicsFamily.has_value() && presentFamily.has_value() && computeFamily.has_value();
    }
};

class GraphicsDevice {
public:
    GraphicsDevice(bool enableValidationLayers = true);
    ~GraphicsDevice();

    void init(VkSurfaceKHR surface); // Requires surface to pick suitable GPU
    void cleanup();

    VkInstance getInstance() const { return instance; }
    VkDevice getDevice() const { return device; }
    VkPhysicalDevice getPhysicalDevice() const { return physicalDevice; }
    VkQueue getGraphicsQueue() const { return graphicsQueue; }
    VkQueue getPresentQueue() const { return presentQueue; }
    VkCommandPool getCommandPool() const { return commandPool; }
    VmaAllocator getAllocator() const { return allocator; }

    // [PHASE C - v0.5.0] Universal Hardware Capability Probes (RTX RayQuery vs Universal Compute LBVH)
    bool isHwRayQuerySupported() const { return hwRayQuerySupported; }
    bool isIntegratedGpu() const { return integratedGpu; }
    bool isDepthClampSupported() const { return depthClampSupported; }
    bool isFillModeNonSolidSupported() const { return fillModeNonSolidSupported; }
    const std::string& getDeviceName() const { return physicalDeviceName; }

    // Helper functions
    uint32_t findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties);
    VkCommandBuffer beginSingleTimeCommands();
    void endSingleTimeCommands(VkCommandBuffer commandBuffer);
    
    // Static helpers for device selection
    static QueueFamilyIndices findQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface);
    static bool isDeviceSuitable(VkPhysicalDevice device, VkSurfaceKHR surface);

private:
    void createInstance();
    void setupDebugMessenger();
    bool checkValidationLayerSupport();
    void pickPhysicalDevice(VkSurfaceKHR surface);
    void createLogicalDevice(VkSurfaceKHR surface);
    void createCommandPool();

    // [OLD BUG] Uninitialized Vulkan handles caused crash in cleanup() if init() failed partway:
    // VkInstance instance;
    // VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    // VkDevice device;
    // VkQueue graphicsQueue;
    // VkQueue presentQueue;
    // VkCommandPool commandPool;
    // VmaAllocator allocator;
    VkInstance instance = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT debugMessenger = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice = VK_NULL_HANDLE;
    VkDevice device = VK_NULL_HANDLE;
    VkQueue graphicsQueue = VK_NULL_HANDLE;
    VkQueue presentQueue = VK_NULL_HANDLE;
    VkCommandPool commandPool = VK_NULL_HANDLE;
    VmaAllocator allocator = VK_NULL_HANDLE;

    bool enableValidationLayers;
    bool validationLayersActive = false;

    // [PHASE C - v0.5.0] Detected GPU capabilities for adaptive RT reflections
    bool hwRayQuerySupported = false;
    bool integratedGpu = false;
    bool depthClampSupported = false; // [FIX-26] Hardware depth clamping for zoom-stable CSM shadow casters
    bool fillModeNonSolidSupported = false; // [FIX-64] VK_POLYGON_MODE_LINE wireframe debug view mode
    std::string physicalDeviceName = "Vulkan GPU";
};
