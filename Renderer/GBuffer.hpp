#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <array>
#include "../Core/Graphics/GraphicsDevice.hpp"

class GBuffer {
public:
    struct FramebufferAttachment {
        VkImage image = VK_NULL_HANDLE;
        VkDeviceMemory mem = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
    };

    GBuffer(GraphicsDevice& device, uint32_t width, uint32_t height);
    ~GBuffer();

    void resize(uint32_t width, uint32_t height);

    VkRenderPass getRenderPass() const { return renderPass; }
    VkFramebuffer getFramebuffer() const { return framebuffer; }
    
    // G-Buffer Attachment Accessors
    VkImageView getPositionView() const { return position.view; }
    VkImageView getNormalView() const { return normal.view; }
    VkImageView getAlbedoView() const { return albedo.view; }
    VkImageView getMaterialView() const { return material.view; }

    // Compatibility Getters
    VkImageView getPositionImageView() const { return position.view; }
    VkImageView getNormalImageView() const { return normal.view; }
    VkImageView getAlbedoImageView() const { return albedo.view; }
    VkImageView getMaterialImageView() const { return material.view; }
    VkImageView getVelocityImageView() const { return velocity.view; }
    VkImageView getDepthImageView() const { return depth.view; }
    VkImage getDepthImage() const { return depth.image; } // New Getter
    
    // Low-level access for barriers
    VkImage getPositionImage() const { return position.image; }
    VkImage getNormalImage() const { return normal.image; }
    VkImage getAlbedoImage() const { return albedo.image; }
    VkImage getMaterialImage() const { return material.image; }
    VkImage getVelocityImage() const { return velocity.image; }
    
    // Get specific attachment view (0=Pos, 1=Norm, 2=Albedo, 3=Material, 4=Velocity, 5=Depth)
    VkImageView getImageView(int index) const {
        if (index >= 0 && index < attachments.size()) {
            return attachments[index].view;
        }
        return VK_NULL_HANDLE;
    }
    
    // Get Sampler
    VkSampler getSampler() const { return sampler; } // Added Getter

    VkDescriptorSetLayout getDescriptorSetLayout() const { return descriptorSetLayout; }
    VkDescriptorSet getDescriptorSet() const { return descriptorSet; }

    void init(); // Made public for explicit initialization
    void cleanup(); // [FIX] Made public so CogentEngine::cleanup() can destroy GBuffer before graphicsDevice.cleanup()

private:
    // [OLD BUG] cleanup() was private so it only ran in ~GBuffer() AFTER vkDestroyDevice():
    // void cleanup();
    void createAttachment(VkFormat format, VkImageUsageFlags usage, FramebufferAttachment& attachment);

    GraphicsDevice& device;
    uint32_t width, height;

    VkRenderPass renderPass;
    VkFramebuffer framebuffer;

    // Attachments: Position, Normal, Albedo, Material, Velocity, Depth
    FramebufferAttachment position, normal, albedo, material, velocity, depth;
    std::vector<FramebufferAttachment> attachments; // Added to support getImageView(index)
    VkSampler sampler; // Single sampler for all attachments

    VkDescriptorSetLayout descriptorSetLayout;
    VkDescriptorPool descriptorPool;
    VkDescriptorSet descriptorSet;
};