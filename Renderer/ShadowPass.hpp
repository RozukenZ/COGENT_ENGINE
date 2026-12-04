#pragma once
#include <vulkan/vulkan.h>
#include <vector>
#include <array>
#include <glm/glm.hpp>
#include "../Core/Graphics/GraphicsDevice.hpp"
#include "../Core/Types.hpp"
#include "../Resources/Model.hpp"

struct ShadowUBO {
    glm::mat4 cascadeViewProj[3];
    glm::vec4 cascadeSplits; // x=split0, y=split1, z=split2, w=bias
};

class ShadowPass {
public:
    static const int CASCADE_COUNT = 3;
    static const int SHADOW_MAP_DIM = 2048;
    static constexpr uint32_t MAX_FRAMES = 2;

    struct Cascade {
        float splitDepth = 0.0f;
        glm::mat4 viewProjMatrix = glm::mat4(1.0f);
        VkImageView view = VK_NULL_HANDLE;
        VkFramebuffer framebuffer = VK_NULL_HANDLE;
    };

    ShadowPass(GraphicsDevice& device, VkDescriptorSetLayout instanceDescLayout = VK_NULL_HANDLE);
    ~ShadowPass();

    void init();
    void updateCascades(const glm::mat4& cameraView, const glm::mat4& cameraProj, const glm::vec3& lightDir, uint32_t frameIndex = 0);
    void execute(VkCommandBuffer cmd, const std::vector<GameObject>& objects, const std::vector<Model>& meshes);
    void executeInstanced(VkCommandBuffer cmd, VkDescriptorSet instanceDescSet, const std::vector<DrawBatch>& batches, const std::vector<Model>& meshes);
    
    VkRenderPass getRenderPass() const { return renderPass; }
    const std::array<Cascade, CASCADE_COUNT>& getCascades() const { return cascades; }
    VkSampler getSampler() const { return sampler; }
    VkImage getShadowImage() const { return shadowImage; }
    VkImageView getShadowImageView() const { return shadowImageView; }
    VkBuffer getShadowUBO(uint32_t frameIndex = 0) const { return shadowUboBuffers[frameIndex % MAX_FRAMES]; }
    VkDescriptorSetLayout getDescriptorSetLayout() const { return descriptorSetLayout; }

private:
    void createRenderPass();
    void createResources();
    void createDescriptorSetLayout();
    void createPipeline();
    void createUniformBuffers();

    GraphicsDevice& device;
    // [OLD BUG] Uninitialized handles & no shadow graphics pipeline / UBO:
    // VkRenderPass renderPass;
    // VkSampler sampler;
    // VkImage shadowImage;
    // VkDeviceMemory shadowMemory;
    // VkImageView shadowImageView;
    // VkDescriptorSetLayout descriptorSetLayout;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkSampler sampler = VK_NULL_HANDLE;
    
    // Depth Array Texture
    VkImage shadowImage = VK_NULL_HANDLE;
    VkDeviceMemory shadowMemory = VK_NULL_HANDLE;
    VkImageView shadowImageView = VK_NULL_HANDLE; // Full array view

    std::array<Cascade, CASCADE_COUNT> cascades;
    VkDescriptorSetLayout descriptorSetLayout = VK_NULL_HANDLE;
    VkDescriptorSetLayout instanceSetLayout = VK_NULL_HANDLE; // Non-owning: Set 0 InstanceSSBO layout

    // Depth-only shadow graphics pipeline
    VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;

    // Double-buffered ShadowUBO for 2 frames-in-flight
    std::array<VkBuffer, MAX_FRAMES> shadowUboBuffers = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<VkDeviceMemory, MAX_FRAMES> shadowUboMemories = { VK_NULL_HANDLE, VK_NULL_HANDLE };
    std::array<void*, MAX_FRAMES> shadowUboMapped = { nullptr, nullptr };
};
