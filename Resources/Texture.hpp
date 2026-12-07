#pragma once
#include <vulkan/vulkan.h>
#include <string>
#include <vector>
#include "../Core/VulkanUtils.hpp"
#include "Streaming/Streamer.hpp" // For StreamableResource

// Inherit from StreamableResource to support streaming
class Texture : public Cogent::Resources::StreamableResource {
public:
    void load(VkDevice device, VkPhysicalDevice physDevice, VkCommandPool commandPool, VkQueue graphicsQueue, const std::string& filepath, bool isSRGB = true);
    bool loadFromMemory(VkDevice device, VkPhysicalDevice physDevice, VkCommandPool commandPool, VkQueue graphicsQueue, const unsigned char* encodedData, size_t byteSize, const std::string& debugName, bool isSRGB = true);
    void createSolidColor(VkDevice device, VkPhysicalDevice physDevice, VkCommandPool commandPool, VkQueue graphicsQueue, uint8_t r, uint8_t g, uint8_t b, uint8_t a = 255);
    void cleanup(VkDevice device);
    bool isLoadedFromFallback() const { return isFallback; }
    uint32_t getWidth() const { return width; }
    uint32_t getHeight() const { return height; }

    // StreamableResource Implementation
    void loadCPU() override;
    void uploadGPU(GraphicsDevice& device) override;
    void unload() override;

    VkImageView getImageView() { return textureImageView; }
    VkSampler getSampler() { return textureSampler; }

    // Helpers for Legacy Load (if needed) or internal use
    void createImage(VkDevice device, VkPhysicalDevice physDevice, uint32_t width, uint32_t height, VkFormat format, VkImageTiling tiling, VkImageUsageFlags usage, VkMemoryPropertyFlags properties, VkImage& image, VkDeviceMemory& imageMemory, uint32_t mipLevelCount = 1);
    void transitionImageLayout(VkDevice device, VkCommandPool commandPool, VkQueue graphicsQueue, VkImage image, VkFormat format, VkImageLayout oldLayout, VkImageLayout newLayout);
    void copyBufferToImage(VkDevice device, VkCommandPool commandPool, VkQueue graphicsQueue, VkBuffer buffer, VkImage image, uint32_t width, uint32_t height);
    VkCommandBuffer beginSingleTimeCommands(VkDevice device, VkCommandPool commandPool);
    void endSingleTimeCommands(VkDevice device, VkCommandPool commandPool, VkQueue graphicsQueue, VkCommandBuffer commandBuffer);

private:
    VkDevice ownerDevice{VK_NULL_HANDLE}; // [FIX] Allows Texture::unload() to release VRAM without leaking
    VkImage textureImage{VK_NULL_HANDLE};
    VkDeviceMemory textureImageMemory{VK_NULL_HANDLE};
    VkImageView textureImageView{VK_NULL_HANDLE};
    VkSampler textureSampler{VK_NULL_HANDLE};

    uint32_t width = 0, height = 0, mipLevels = 1;
    int texChannels = 0;

    // CPU Data for Streaming
    std::vector<unsigned char> pixelData;
    bool isFallback = false;
};