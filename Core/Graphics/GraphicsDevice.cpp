#define VMA_IMPLEMENTATION
#include "GraphicsDevice.hpp"
#include <set>
#include <string>
#include <algorithm>
#include "../Logger.hpp"

#define GLFW_INCLUDE_VULKAN
#include <GLFW/glfw3.h>
#include <cstring>

static const std::vector<const char*> kValidationLayers = {
    "VK_LAYER_KHRONOS_validation"
};

static VKAPI_ATTR VkBool32 VKAPI_CALL vulkanDebugCallback(
    VkDebugUtilsMessageSeverityFlagBitsEXT messageSeverity,
    VkDebugUtilsMessageTypeFlagsEXT /*messageType*/,
    const VkDebugUtilsMessengerCallbackDataEXT* pCallbackData,
    void* /*pUserData*/)
{
    if (messageSeverity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        LOG_ERROR(std::string("[VULKAN VALIDATION] ") + pCallbackData->pMessage);
    } else if (messageSeverity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT) {
        LOG_WARN(std::string("[VULKAN VALIDATION] ") + pCallbackData->pMessage);
    }
    return VK_FALSE;
}

static VkResult CreateDebugUtilsMessengerEXT(
    VkInstance instance,
    const VkDebugUtilsMessengerCreateInfoEXT* pCreateInfo,
    const VkAllocationCallbacks* pAllocator,
    VkDebugUtilsMessengerEXT* pDebugMessenger)
{
    auto func = (PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkCreateDebugUtilsMessengerEXT");
    if (func != nullptr) {
        return func(instance, pCreateInfo, pAllocator, pDebugMessenger);
    }
    return VK_ERROR_EXTENSION_NOT_PRESENT;
}

static void DestroyDebugUtilsMessengerEXT(
    VkInstance instance,
    VkDebugUtilsMessengerEXT debugMessenger,
    const VkAllocationCallbacks* pAllocator)
{
    auto func = (PFN_vkDestroyDebugUtilsMessengerEXT)vkGetInstanceProcAddr(instance, "vkDestroyDebugUtilsMessengerEXT");
    if (func != nullptr) {
        func(instance, debugMessenger, pAllocator);
    }
}

QueueFamilyIndices GraphicsDevice::findQueueFamilies(VkPhysicalDevice device, VkSurfaceKHR surface) {
    QueueFamilyIndices indices;

    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, nullptr);

    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(device, &queueFamilyCount, queueFamilies.data());

    int i = 0;
    for (const auto& queueFamily : queueFamilies) {
        if (queueFamily.queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            indices.graphicsFamily = i;
        }

        if (queueFamily.queueFlags & VK_QUEUE_COMPUTE_BIT) {
            indices.computeFamily = i;
        }

        VkBool32 presentSupport = false;
        vkGetPhysicalDeviceSurfaceSupportKHR(device, i, surface, &presentSupport);

        if (presentSupport) {
            indices.presentFamily = i;
        }

        if (indices.isComplete()) break;
        i++;
    }

    return indices;
}

VkCommandBuffer GraphicsDevice::beginSingleTimeCommands() {
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandPool = commandPool;
    allocInfo.commandBufferCount = 1;

    VkCommandBuffer commandBuffer;
    vkAllocateCommandBuffers(device, &allocInfo, &commandBuffer);

    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    beginInfo.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;

    vkBeginCommandBuffer(commandBuffer, &beginInfo);

    return commandBuffer;
}

void GraphicsDevice::endSingleTimeCommands(VkCommandBuffer commandBuffer) {
    vkEndCommandBuffer(commandBuffer);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffer;

    vkQueueSubmit(graphicsQueue, 1, &submitInfo, VK_NULL_HANDLE);
    vkQueueWaitIdle(graphicsQueue);

    vkFreeCommandBuffers(device, commandPool, 1, &commandBuffer);
}

bool GraphicsDevice::isDeviceSuitable(VkPhysicalDevice device, VkSurfaceKHR surface) {
    QueueFamilyIndices indices = findQueueFamilies(device, surface);
    
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(device, &props);
    LOG_INFO("Checking GPU: " + std::string(props.deviceName));

    if (!indices.graphicsFamily.has_value()) {
        LOG_WARN("  - Missing Graphics Queue");
    }
    if (!indices.presentFamily.has_value()) {
        LOG_WARN("  - Missing Present Queue");
    }
    if (!indices.computeFamily.has_value()) {
        LOG_WARN("  - Missing Compute Queue");
    }
    
    // Check extensions
    uint32_t extensionCount;
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, nullptr);
    std::vector<VkExtensionProperties> availableExtensions(extensionCount);
    vkEnumerateDeviceExtensionProperties(device, nullptr, &extensionCount, availableExtensions.data());

    std::set<std::string> requiredExtensions = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };

    for (const auto& extension : availableExtensions) {
        requiredExtensions.erase(extension.extensionName);
    }

    if (!requiredExtensions.empty()) {
        LOG_WARN("  - Missing Swapchain Extension");
        for (const auto& ext : requiredExtensions) LOG_WARN("    * " + ext);
        return false;
    }

    // Check Swapchain Support (Formats/PresentModes)
    // This requires detailed query logic, avoiding for brevity unless necessary.
    // For now, extensions + queues are sufficient for a "Found" check.

    bool suitable = indices.isComplete() && requiredExtensions.empty();
    if (suitable) LOG_INFO("  - Suitable!");
    else LOG_WARN("  - Not Suitable");
    
    return suitable;
}

void GraphicsDevice::init(VkSurfaceKHR surface) {
    pickPhysicalDevice(surface);
    createLogicalDevice(surface);
    createCommandPool();

    VmaAllocatorCreateInfo allocatorInfo = {};
    allocatorInfo.physicalDevice = physicalDevice;
    allocatorInfo.device = device;
    allocatorInfo.instance = instance;
    allocatorInfo.vulkanApiVersion = VK_API_VERSION_1_3;

    if (vmaCreateAllocator(&allocatorInfo, &allocator) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create VMA Allocator!");
    }
}

GraphicsDevice::GraphicsDevice(bool enableValidation) : enableValidationLayers(enableValidation) {
    LOG_INFO("GraphicsDevice constructor called.");
    createInstance();
    setupDebugMessenger();
    LOG_INFO("Vulkan Instance Created.");
}

GraphicsDevice::~GraphicsDevice() {
    // Often empty, explicit cleanup preferred
}

void GraphicsDevice::cleanup() {
    if (allocator != VK_NULL_HANDLE) {
        vmaDestroyAllocator(allocator);
        allocator = VK_NULL_HANDLE;
    }

    if (commandPool != VK_NULL_HANDLE) {
        vkDestroyCommandPool(device, commandPool, nullptr);
        commandPool = VK_NULL_HANDLE;
    }
    if (device != VK_NULL_HANDLE) {
        vkDestroyDevice(device, nullptr);
        device = VK_NULL_HANDLE;
    }
    if (debugMessenger != VK_NULL_HANDLE && instance != VK_NULL_HANDLE) {
        DestroyDebugUtilsMessengerEXT(instance, debugMessenger, nullptr);
        debugMessenger = VK_NULL_HANDLE;
    }
    if (instance != VK_NULL_HANDLE) {
        vkDestroyInstance(instance, nullptr);
        instance = VK_NULL_HANDLE;
    }
}

bool GraphicsDevice::checkValidationLayerSupport() {
    uint32_t layerCount = 0;
    vkEnumerateInstanceLayerProperties(&layerCount, nullptr);
    std::vector<VkLayerProperties> availableLayers(layerCount);
    vkEnumerateInstanceLayerProperties(&layerCount, availableLayers.data());

    for (const char* layerName : kValidationLayers) {
        bool found = false;
        for (const auto& layerProperties : availableLayers) {
            if (strcmp(layerName, layerProperties.layerName) == 0) {
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

void GraphicsDevice::setupDebugMessenger() {
    if (!validationLayersActive || instance == VK_NULL_HANDLE) return;

    VkDebugUtilsMessengerCreateInfoEXT createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
    createInfo.messageSeverity =
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
    createInfo.messageType =
        VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
        VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
    createInfo.pfnUserCallback = vulkanDebugCallback;

    if (CreateDebugUtilsMessengerEXT(instance, &createInfo, nullptr, &debugMessenger) != VK_SUCCESS) {
        LOG_WARN("Failed to set up Vulkan debug messenger.");
    } else {
        LOG_INFO("Vulkan Validation Layers & Debug Messenger ACTIVE.");
    }
}

void GraphicsDevice::createInstance() {
    VkApplicationInfo appInfo{};
    appInfo.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    appInfo.pApplicationName = "COGENT Engine";
    appInfo.applicationVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.pEngineName = "COGENT";
    appInfo.engineVersion = VK_MAKE_VERSION(1, 0, 0);
    appInfo.apiVersion = VK_API_VERSION_1_3;

    // [OLD BUG] enableValidationLayers was completely ignored; validation layers were never enabled!
    // LOG_INFO("Bypassing glfwGetRequiredInstanceExtensions...");
    // std::vector<const char*> extensions = {
    //     "VK_KHR_surface",
    //     "VK_KHR_win32_surface"
    // };
    // VkInstanceCreateInfo createInfo{};
    // createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    // createInfo.pApplicationInfo = &appInfo;
    // createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    // createInfo.ppEnabledExtensionNames = extensions.data();

    uint32_t glfwExtensionCount = 0;
    const char** glfwExtensions = glfwGetRequiredInstanceExtensions(&glfwExtensionCount);
    std::vector<const char*> extensions;
    if (glfwExtensions && glfwExtensionCount > 0) {
        extensions.assign(glfwExtensions, glfwExtensions + glfwExtensionCount);
    } else {
        extensions = { "VK_KHR_surface", "VK_KHR_win32_surface" };
    }

    validationLayersActive = enableValidationLayers && checkValidationLayerSupport();
    if (enableValidationLayers && !validationLayersActive) {
        LOG_WARN("Vulkan validation layers requested but VK_LAYER_KHRONOS_validation not available.");
    }
    if (validationLayersActive) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }

    VkInstanceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    createInfo.pApplicationInfo = &appInfo;
    createInfo.enabledExtensionCount = static_cast<uint32_t>(extensions.size());
    createInfo.ppEnabledExtensionNames = extensions.data();

    if (validationLayersActive) {
        createInfo.enabledLayerCount = static_cast<uint32_t>(kValidationLayers.size());
        createInfo.ppEnabledLayerNames = kValidationLayers.data();
    } else {
        createInfo.enabledLayerCount = 0;
    }

    LOG_INFO("Calling vkCreateInstance...");
    if (vkCreateInstance(&createInfo, nullptr, &instance) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Vulkan Instance!");
    }
    LOG_INFO("vkCreateInstance returned successfully.");
}

void GraphicsDevice::pickPhysicalDevice(VkSurfaceKHR surface) {
    uint32_t deviceCount = 0;
    vkEnumeratePhysicalDevices(instance, &deviceCount, nullptr);
    if (deviceCount == 0) throw std::runtime_error("Failed to find GPUs with Vulkan support!");

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkEnumeratePhysicalDevices(instance, &deviceCount, devices.data());

    int bestScore = -1;
    VkPhysicalDevice bestDevice = VK_NULL_HANDLE;

    for (const auto& dev : devices) {
        if (!isDeviceSuitable(dev, surface)) continue;
        
        VkPhysicalDeviceProperties deviceProperties;
        VkPhysicalDeviceFeatures deviceFeatures;
        vkGetPhysicalDeviceProperties(dev, &deviceProperties);
        vkGetPhysicalDeviceFeatures(dev, &deviceFeatures);

        int score = 0;

        // Discrete GPUs have a significant performance advantage
        if (deviceProperties.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            score += 1000;
        }

        // Maximum possible size of textures affects graphics quality
        score += deviceProperties.limits.maxImageDimension2D;

        // Application can't function without geometry shaders (if needed, example)
        // if (!deviceFeatures.geometryShader) {
        //     score = 0;
        // }

        LOG_INFO("Found GPU: " + std::string(deviceProperties.deviceName) + " (Score: " + std::to_string(score) + ")");

        if (score > bestScore) {
            bestDevice = dev;
            bestScore = score;
        }
    }
    
    if (bestDevice != VK_NULL_HANDLE) {
        physicalDevice = bestDevice;
    } else {
        throw std::runtime_error("Failed to find a suitable GPU!");
    }
    
    VkPhysicalDeviceProperties props;
    vkGetPhysicalDeviceProperties(physicalDevice, &props);
    physicalDeviceName = props.deviceName;
    integratedGpu = (props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU);

    // [PHASE C - v0.5.0] Probe optional VK_KHR_ray_query + VK_KHR_acceleration_structure capability
    uint32_t extCount = 0;
    vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extCount, nullptr);
    std::vector<VkExtensionProperties> exts(extCount);
    vkEnumerateDeviceExtensionProperties(physicalDevice, nullptr, &extCount, exts.data());
    bool hasRayQuery = false, hasAccelStruct = false;
    for (const auto& e : exts) {
        if (strcmp(e.extensionName, VK_KHR_RAY_QUERY_EXTENSION_NAME) == 0) hasRayQuery = true;
        if (strcmp(e.extensionName, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) == 0) hasAccelStruct = true;
    }
    hwRayQuerySupported = (hasRayQuery && hasAccelStruct);
    LOG_INFO("RHI: Selected Best GPU: " + physicalDeviceName
        + " | Type=" + (integratedGpu ? "Integrated(Low-Spec)" : "Discrete")
        + " | HW_RayQuery=" + (hwRayQuerySupported ? "Capable" : "Universal-Compute-LBVH"));
}

void GraphicsDevice::createLogicalDevice(VkSurfaceKHR surface) {
    QueueFamilyIndices indices = findQueueFamilies(physicalDevice, surface);

    std::vector<VkDeviceQueueCreateInfo> queueCreateInfos;
    std::set<uint32_t> uniqueQueueFamilies = {indices.graphicsFamily.value(), indices.presentFamily.value()};

    float queuePriority = 1.0f;
    for (uint32_t queueFamily : uniqueQueueFamilies) {
        VkDeviceQueueCreateInfo queueCreateInfo{};
        queueCreateInfo.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        queueCreateInfo.queueFamilyIndex = queueFamily;
        queueCreateInfo.queueCount = 1; // We only need 1 queue for now
        queueCreateInfo.pQueuePriorities = &queuePriority;
        queueCreateInfos.push_back(queueCreateInfo);
    }

    // [OLD BUG] Enabled samplerAnisotropy without checking physical device support:
    // VkPhysicalDeviceFeatures deviceFeatures{};
    // deviceFeatures.samplerAnisotropy = VK_TRUE;
    VkPhysicalDeviceFeatures supportedFeatures{};
    vkGetPhysicalDeviceFeatures(physicalDevice, &supportedFeatures);

    VkPhysicalDeviceFeatures deviceFeatures{};
    deviceFeatures.samplerAnisotropy = supportedFeatures.samplerAnisotropy;
    deviceFeatures.depthClamp        = supportedFeatures.depthClamp; // [FIX-26] Prevent shadow caster clipping on zoom-in
    deviceFeatures.fillModeNonSolid  = supportedFeatures.fillModeNonSolid; // [FIX-64] Wireframe Debug View Mode PSO
    depthClampSupported              = (supportedFeatures.depthClamp == VK_TRUE);
    fillModeNonSolidSupported        = (supportedFeatures.fillModeNonSolid == VK_TRUE);

    // [PHASE 1] Enable Vulkan 1.2 Descriptor Indexing for Bindless Material Texture Arrays
    VkPhysicalDeviceVulkan12Features supportedVk12{};
    supportedVk12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    VkPhysicalDeviceFeatures2 supportedFeatures2{};
    supportedFeatures2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    supportedFeatures2.pNext = &supportedVk12;
    vkGetPhysicalDeviceFeatures2(physicalDevice, &supportedFeatures2);

    VkPhysicalDeviceVulkan12Features enabledVk12{};
    enabledVk12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    enabledVk12.shaderSampledImageArrayNonUniformIndexing = supportedVk12.shaderSampledImageArrayNonUniformIndexing;
    enabledVk12.descriptorBindingPartiallyBound           = supportedVk12.descriptorBindingPartiallyBound;
    enabledVk12.runtimeDescriptorArray                    = supportedVk12.runtimeDescriptorArray;

    VkDeviceCreateInfo createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    createInfo.pNext = &enabledVk12;
    createInfo.queueCreateInfoCount = static_cast<uint32_t>(queueCreateInfos.size());
    createInfo.pQueueCreateInfos = queueCreateInfos.data();
    createInfo.pEnabledFeatures = &deviceFeatures;

    const std::vector<const char*> deviceExtensions = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
    createInfo.enabledExtensionCount = static_cast<uint32_t>(deviceExtensions.size());
    createInfo.ppEnabledExtensionNames = deviceExtensions.data();

    if (vkCreateDevice(physicalDevice, &createInfo, nullptr, &device) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Logical Device!");
    }

    vkGetDeviceQueue(device, indices.graphicsFamily.value(), 0, &graphicsQueue);
    vkGetDeviceQueue(device, indices.presentFamily.value(), 0, &presentQueue);
}

void GraphicsDevice::createCommandPool() {
    // We assume graphics queue here.
    // In a real RHI we store the index.
    // HACK: Re-find indices. Ideally store them in class.
    // But since we don't have Surface stored, we can't completely re-find.
    // However, for Graphics queue we only need device.
    
    // Better solutions: Store graphicsFamilyIndex in class.
    // For now, let's query just graphics family.
    
    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(physicalDevice, &queueFamilyCount, queueFamilies.data());

    int graphicsFamilyIndex = -1;
    for (int i = 0; i < queueFamilies.size(); i++) {
        if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            graphicsFamilyIndex = i;
            break;
        }
    }
    
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    poolInfo.queueFamilyIndex = graphicsFamilyIndex;

    if (vkCreateCommandPool(device, &poolInfo, nullptr, &commandPool) != VK_SUCCESS) {
        throw std::runtime_error("Failed to create Command Pool!");
    }
}

uint32_t GraphicsDevice::findMemoryType(uint32_t typeFilter, VkMemoryPropertyFlags properties) {
    VkPhysicalDeviceMemoryProperties memProperties;
    vkGetPhysicalDeviceMemoryProperties(physicalDevice, &memProperties);

    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((typeFilter & (1 << i)) && (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            return i;
        }
    }
    
    // Debug logging on failure
    LOG_ERROR("Failed to find suitable memory type!");
    LOG_ERROR("  Requesting TypeFilter: " + std::to_string(typeFilter));
    LOG_ERROR("  Requesting Properties: " + std::to_string(properties));
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
         LOG_ERROR("  Type " + std::to_string(i) + " Flags: " + std::to_string(memProperties.memoryTypes[i].propertyFlags));
    }

    throw std::runtime_error("Failed to find suitable memory type!");
}
