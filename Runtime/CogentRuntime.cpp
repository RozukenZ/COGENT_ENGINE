#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "CogentRuntime.hpp"
#include "../Core/Logger.hpp"
#include "../Core/VulkanUtils.hpp"
#include "../Geometry/PrimitiveMesh.hpp"
#include "../Scene/SceneSerializer.hpp"

#include "lua.h"
#include "lualib.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace Cogent::Runtime {

namespace {
void TransitionImageLayoutCmd(VkCommandBuffer cmd, VkImage img,
                              VkImageLayout oldLayout, VkImageLayout newLayout,
                              VkAccessFlags srcAccess, VkAccessFlags dstAccess,
                              VkPipelineStageFlags srcStage, VkPipelineStageFlags dstStage)
{
    VkImageMemoryBarrier b{};
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.oldLayout = oldLayout;
    b.newLayout = newLayout;
    b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.baseMipLevel = 0;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.baseArrayLayer = 0;
    b.subresourceRange.layerCount = 1;
    b.srcAccessMask = srcAccess;
    b.dstAccessMask = dstAccess;
    vkCmdPipelineBarrier(cmd, srcStage, dstStage, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Lightweight AOT Luau VM binding: Actor.getPosition / setPosition / rotate
struct RuntimeLuaCtx {
    std::vector<GameObject>* objects = nullptr;
};
RuntimeLuaCtx* g_rtLuaCtx = nullptr;

GameObject* FindObjByUuid(uint64_t uuid) {
    if (!g_rtLuaCtx || !g_rtLuaCtx->objects) return nullptr;
    for (auto& o : *g_rtLuaCtx->objects) {
        if (o.uuid == uuid) return &o;
    }
    return nullptr;
}

int Rt_ActorSetPos(lua_State* L) {
    uint64_t uuid = static_cast<uint64_t>(luaL_checknumber(L, 1));
    float x = static_cast<float>(luaL_checknumber(L, 2));
    float y = static_cast<float>(luaL_checknumber(L, 3));
    float z = static_cast<float>(luaL_checknumber(L, 4));
    if (auto* o = FindObjByUuid(uuid)) {
        o->model[3] = glm::vec4(x, y, z, 1.0f);
        o->localModel = o->model;
    }
    return 0;
}

int Rt_ActorGetPos(lua_State* L) {
    uint64_t uuid = static_cast<uint64_t>(luaL_checknumber(L, 1));
    if (auto* o = FindObjByUuid(uuid)) {
        lua_pushnumber(L, o->model[3].x);
        lua_pushnumber(L, o->model[3].y);
        lua_pushnumber(L, o->model[3].z);
        return 3;
    }
    lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0); lua_pushnumber(L, 0.0);
    return 3;
}

int Rt_ActorRotate(lua_State* L) {
    uint64_t uuid = static_cast<uint64_t>(luaL_checknumber(L, 1));
    float dx = static_cast<float>(luaL_checknumber(L, 2));
    float dy = static_cast<float>(luaL_checknumber(L, 3));
    float dz = static_cast<float>(luaL_checknumber(L, 4));
    if (auto* o = FindObjByUuid(uuid)) {
        if (std::fabs(dz) > 1e-6f) o->model = glm::rotate(o->model, glm::radians(dz), glm::vec3(0, 0, 1));
        if (std::fabs(dy) > 1e-6f) o->model = glm::rotate(o->model, glm::radians(dy), glm::vec3(0, 1, 0));
        if (std::fabs(dx) > 1e-6f) o->model = glm::rotate(o->model, glm::radians(dx), glm::vec3(1, 0, 0));
        o->localModel = o->model;
    }
    return 0;
}

int Rt_ActorSetColor(lua_State* L) {
    uint64_t uuid = static_cast<uint64_t>(luaL_checknumber(L, 1));
    float r = static_cast<float>(luaL_checknumber(L, 2));
    float g = static_cast<float>(luaL_checknumber(L, 3));
    float b = static_cast<float>(luaL_checknumber(L, 4));
    if (auto* o = FindObjByUuid(uuid)) {
        o->color = glm::vec4(r, g, b, 1.0f);
    }
    return 0;
}

int Rt_NoOp(lua_State*) { return 0; }
} // namespace

CogentRuntime::CogentRuntime(const std::string& pakPath, float benchSeconds, bool headlessUncapped)
    : m_pakPath(pakPath),
      m_benchSeconds(benchSeconds),
      m_uncappedVSync(headlessUncapped),
      m_graphicsDevice(false), // ZERO Vulkan Validation Layers in Shipping Runtime!
      m_gBuffer(m_graphicsDevice, 1600, 900)
{
}

CogentRuntime::~CogentRuntime() {
    cleanup();
}

void CogentRuntime::framebufferResizeCallback(GLFWwindow* w, int width, int height) {
    auto* rt = reinterpret_cast<CogentRuntime*>(glfwGetWindowUserPointer(w));
    if (rt && width > 0 && height > 0) {
        rt->m_width = static_cast<uint32_t>(width);
        rt->m_height = static_cast<uint32_t>(height);
        rt->m_framebufferResized = true;
    }
}

void CogentRuntime::run() {
    initWindow();
    initVulkan();
    loadPackageOrDefaultScene();
    initResources();
    initAotLuauVM();
    mainLoop();
}

void CogentRuntime::initWindow() {
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    m_window = glfwCreateWindow(static_cast<int>(m_width), static_cast<int>(m_height),
                                m_projectTitle.c_str(), nullptr, nullptr);
    if (!m_window) throw std::runtime_error("COGENT_Runtime: Failed to create GLFW window.");
    glfwSetWindowUserPointer(m_window, this);
    glfwSetFramebufferSizeCallback(m_window, framebufferResizeCallback);
}

void CogentRuntime::createSurface() {
    if (glfwCreateWindowSurface(m_graphicsDevice.getInstance(), m_window, nullptr, &m_surface) != VK_SUCCESS) {
        throw std::runtime_error("COGENT_Runtime: Failed to create Vulkan surface.");
    }
}

void CogentRuntime::createSwapchain() {
    VkPhysicalDevice phys = m_graphicsDevice.getPhysicalDevice();
    VkSurfaceCapabilitiesKHR caps{};
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(phys, m_surface, &caps);

    uint32_t fmtCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, m_surface, &fmtCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(fmtCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(phys, m_surface, &fmtCount, formats.data());

    VkSurfaceFormatKHR chosen = formats[0];
    for (const auto& f : formats) {
        if (f.format == VK_FORMAT_B8G8R8A8_SRGB && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            chosen = f;
            break;
        }
    }
    m_swapchainFormat = chosen.format;

    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (m_uncappedVSync || !m_settings.vsync) {
        uint32_t pmCount = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(phys, m_surface, &pmCount, nullptr);
        std::vector<VkPresentModeKHR> modes(pmCount);
        vkGetPhysicalDeviceSurfacePresentModesKHR(phys, m_surface, &pmCount, modes.data());
        for (auto m : modes) {
            if (m == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = m; break; }
        }
        if (presentMode == VK_PRESENT_MODE_FIFO_KHR) {
            for (auto m : modes) {
                if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = m; break; }
            }
        }
    }

    if (caps.currentExtent.width != UINT32_MAX) {
        m_swapchainExtent = caps.currentExtent;
    } else {
        m_swapchainExtent = { m_width, m_height };
    }

    uint32_t imgCount = caps.minImageCount + 1;
    if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

    VkSwapchainCreateInfoKHR ci{};
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = m_surface;
    ci.minImageCount = imgCount;
    ci.imageFormat = chosen.format;
    ci.imageColorSpace = chosen.colorSpace;
    ci.imageExtent = m_swapchainExtent;
    ci.imageArrayLayers = 1;
    // Direct GPU Blit target (TRANSFER_DST_BIT) — ZERO ImGui pass, ZERO STORAGE_BIT!
    ci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    ci.presentMode = presentMode;
    ci.clipped = VK_TRUE;

    if (vkCreateSwapchainKHR(m_graphicsDevice.getDevice(), &ci, nullptr, &m_swapchain) != VK_SUCCESS) {
        throw std::runtime_error("COGENT_Runtime: Failed to create swapchain.");
    }

    vkGetSwapchainImagesKHR(m_graphicsDevice.getDevice(), m_swapchain, &imgCount, nullptr);
    m_swapchainImages.resize(imgCount);
    vkGetSwapchainImagesKHR(m_graphicsDevice.getDevice(), m_swapchain, &imgCount, m_swapchainImages.data());
    m_imagesInFlight.assign(imgCount, VK_NULL_HANDLE);

    m_renderFinished.resize(imgCount, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < imgCount; ++i) {
        vkCreateSemaphore(m_graphicsDevice.getDevice(), &si, nullptr, &m_renderFinished[i]);
    }
}

void CogentRuntime::initVulkan() {
    createSurface();
    m_graphicsDevice.init(m_surface);
    createSwapchain();
    createCommandPoolAndBuffers();
    createSyncObjects();

    m_gBuffer.init();
    if (m_swapchainExtent.width != 1600 || m_swapchainExtent.height != 900) {
        m_gBuffer.resize(m_swapchainExtent.width, m_swapchainExtent.height);
    }
    m_pipelineCache = std::make_unique<PipelineCache>();
    m_pipelineCache->init(m_graphicsDevice.getDevice());
    m_shaderSystem = std::make_unique<Cogent::Graphics::ShaderSystem>(m_graphicsDevice);
    m_visibility = std::make_unique<Cogent::Renderer::VisibilitySystem>();

    createDescriptorSetLayouts();
    createUniformBuffers();
    createDescriptorPoolsAndSets();
}

void CogentRuntime::createCommandPoolAndBuffers() {
    QueueFamilyIndices qf = GraphicsDevice::findQueueFamilies(m_graphicsDevice.getPhysicalDevice(), m_surface);
    VkCommandPoolCreateInfo pi{};
    pi.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    pi.queueFamilyIndex = qf.graphicsFamily.value();
    pi.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    vkCreateCommandPool(m_graphicsDevice.getDevice(), &pi, nullptr, &m_commandPool);

    VkCommandBufferAllocateInfo ai{};
    ai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    ai.commandPool = m_commandPool;
    ai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    ai.commandBufferCount = MAX_FRAMES_IN_FLIGHT;
    vkAllocateCommandBuffers(m_graphicsDevice.getDevice(), &ai, m_commandBuffers.data());
}

void CogentRuntime::createSyncObjects() {
    VkSemaphoreCreateInfo si{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fi{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        vkCreateSemaphore(m_graphicsDevice.getDevice(), &si, nullptr, &m_imageAvailable[i]);
        vkCreateFence(m_graphicsDevice.getDevice(), &fi, nullptr, &m_inFlightFences[i]);
    }
}

void CogentRuntime::createDescriptorSetLayouts() {
    VkDevice dev = m_graphicsDevice.getDevice();

    // Set 0: CameraUBO
    VkDescriptorSetLayoutBinding uboBind{};
    uboBind.binding = 0;
    uboBind.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboBind.descriptorCount = 1;
    uboBind.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    VkDescriptorSetLayoutCreateInfo camCi{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    camCi.bindingCount = 1;
    camCi.pBindings = &uboBind;
    vkCreateDescriptorSetLayout(dev, &camCi, nullptr, &m_cameraLayout);

    // Set 1: Bindless Textures (64) + GPU Instance SSBO
    VkDescriptorSetLayoutBinding b0{};
    b0.binding = 0;
    b0.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    b0.descriptorCount = MAX_BINDLESS_TEXTURES;
    b0.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding b1{};
    b1.binding = 1;
    b1.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    b1.descriptorCount = 1;
    b1.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutBinding binds[2] = { b0, b1 };
    VkDescriptorSetLayoutCreateInfo texCi{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
    texCi.bindingCount = 2;
    texCi.pBindings = binds;
    vkCreateDescriptorSetLayout(dev, &texCi, nullptr, &m_texInstLayout);
}

void CogentRuntime::createUniformBuffers() {
    VkDevice dev = m_graphicsDevice.getDevice();
    VkPhysicalDevice phys = m_graphicsDevice.getPhysicalDevice();
    VkDeviceSize sz = sizeof(CameraUBO);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        VkBufferCreateInfo bci{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
        bci.size = sz;
        bci.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (vkCreateBuffer(dev, &bci, nullptr, &m_uboBuffers[i]) != VK_SUCCESS) {
            throw std::runtime_error("COGENT_Runtime: Failed to create UBO buffer.");
        }
        VkMemoryRequirements memReqs{};
        vkGetBufferMemoryRequirements(dev, m_uboBuffers[i], &memReqs);
        VkMemoryAllocateInfo mai{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
        mai.allocationSize = memReqs.size;
        mai.memoryTypeIndex = findMemoryType(phys, memReqs.memoryTypeBits,
                                             VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
        if (vkAllocateMemory(dev, &mai, nullptr, &m_uboMemory[i]) != VK_SUCCESS) {
            throw std::runtime_error("COGENT_Runtime: Failed to allocate UBO memory.");
        }
        vkBindBufferMemory(dev, m_uboBuffers[i], m_uboMemory[i], 0);
        vkMapMemory(dev, m_uboMemory[i], 0, sz, 0, &m_uboMapped[i]);
    }
}

void CogentRuntime::createDescriptorPoolsAndSets() {
    VkDevice dev = m_graphicsDevice.getDevice();

    // Camera pool & sets
    VkDescriptorPoolSize camPs{ VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, MAX_FRAMES_IN_FLIGHT };
    VkDescriptorPoolCreateInfo camPi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    camPi.poolSizeCount = 1;
    camPi.pPoolSizes = &camPs;
    camPi.maxSets = MAX_FRAMES_IN_FLIGHT;
    vkCreateDescriptorPool(dev, &camPi, nullptr, &m_cameraPool);

    std::array<VkDescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> camLayouts{ m_cameraLayout, m_cameraLayout };
    VkDescriptorSetAllocateInfo camAi{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    camAi.descriptorPool = m_cameraPool;
    camAi.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    camAi.pSetLayouts = camLayouts.data();
    vkAllocateDescriptorSets(dev, &camAi, m_cameraSets.data());

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        VkDescriptorBufferInfo bi{ m_uboBuffers[i], 0, sizeof(CameraUBO) };
        VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
        w.dstSet = m_cameraSets[i];
        w.dstBinding = 0;
        w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
        w.descriptorCount = 1;
        w.pBufferInfo = &bi;
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
    }

    // Textures + Instance SSBO pool & sets
    VkDescriptorPoolSize texPs[2] = {
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, MAX_FRAMES_IN_FLIGHT * MAX_BINDLESS_TEXTURES },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, MAX_FRAMES_IN_FLIGHT }
    };
    VkDescriptorPoolCreateInfo texPi{ VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
    texPi.poolSizeCount = 2;
    texPi.pPoolSizes = texPs;
    texPi.maxSets = MAX_FRAMES_IN_FLIGHT;
    vkCreateDescriptorPool(dev, &texPi, nullptr, &m_texInstPool);

    std::array<VkDescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> texLayouts{ m_texInstLayout, m_texInstLayout };
    VkDescriptorSetAllocateInfo texAi{ VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
    texAi.descriptorPool = m_texInstPool;
    texAi.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    texAi.pSetLayouts = texLayouts.data();
    vkAllocateDescriptorSets(dev, &texAi, m_texInstSets.data());
}

void CogentRuntime::loadPackageOrDefaultScene() {
    bool pakLoaded = false;
    std::vector<std::string> candidates;
    if (!m_pakPath.empty()) candidates.push_back(m_pakPath);
    candidates.push_back("game.cpak");
    candidates.push_back("Export/game.cpak");

    for (const auto& c : candidates) {
        if (fs::exists(c) && m_pak.LoadFromFile(c)) {
            m_pakPath = c;
            pakLoaded = true;
            break;
        }
    }

    if (pakLoaded) {
        LOG_INFO("[COGENT_Runtime] Mounted game.cpak: " + m_pakPath + " (" + std::to_string(m_pak.ListEntries().size()) + " entries)");

        // 1. Parse runtime_config.cfg
        std::string cfgTxt;
        if (m_pak.ReadTextEntry("runtime_config.cfg", cfgTxt)) {
            std::istringstream ss(cfgTxt);
            std::string line;
            while (std::getline(ss, line)) {
                auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                std::string k = line.substr(0, eq);
                std::string v = line.substr(eq + 1);
                try {
                    if (k == "projectName" && !v.empty()) m_projectTitle = v + " (COGENT Runtime)";
                    else if (k == "targetFps") m_autoOptimizer.SetTargetFPS(std::stoi(v));
                    else if (k == "vsync") m_settings.vsync = (std::stoi(v) != 0);
                    else if (k == "enableShadows") m_settings.enableShadows = (std::stoi(v) != 0);
                    else if (k == "enableSSAO") m_settings.enableSSAO = (std::stoi(v) != 0);
                    else if (k == "enableSSS") m_settings.enableSSS = (std::stoi(v) != 0);
                    else if (k == "enableTAA") m_settings.enableTAA = (std::stoi(v) != 0);
                    else if (k == "enableBloom") m_settings.enableBloom = (std::stoi(v) != 0);
                    else if (k == "exposure") m_settings.exposure = std::stof(v);
                    else if (k == "sunIntensity") m_settings.sunIntensity = std::stof(v);
                    else if (k == "gravityZ") m_settings.gravity[2] = std::stof(v);
                    else if (k == "masterVolume") m_settings.masterVolume = std::stof(v);
                    else if (k == "sfxVolume") m_settings.sfxVolume = std::stof(v);
                    else if (k == "musicVolume") m_settings.musicVolume = std::stof(v);
                    else if (k == "vfxEnabled") m_vfxEnabled = (std::stoi(v) != 0);
                    else if (k == "vfxParticleCount") m_vfxParticleCount = static_cast<uint32_t>(std::stoul(v));
                    else if (k == "vfxPresetIndex") m_vfxPresetIndex = std::stoi(v);
                } catch (...) {}
            }
            if (m_window) glfwSetWindowTitle(m_window, m_projectTitle.c_str());
        }

        // 2. Load scene.cogent from pak
        std::string sceneTxt;
        if (m_pak.ReadTextEntry("scene.cogent", sceneTxt)) {
            std::string tmpScene = "_rt_scene.tmp";
            {
                std::ofstream out(tmpScene, std::ios::trunc);
                out << sceneTxt;
            }
            Cogent::SceneIO::SceneSerializer::Load(tmpScene, m_gameObjects, m_camera, m_bgColor);
            std::error_code ec;
            fs::remove(tmpScene, ec);
            LOG_INFO("[COGENT_Runtime] Loaded " + std::to_string(m_gameObjects.size()) + " actors from game.cpak/scene.cogent");
        }
    }

    if (m_gameObjects.empty()) {
        // Fallback standalone showcase scene if launched without game.cpak
        GameObject plane;
        plane.id = 0; plane.meshID = MESH_PLANE; plane.name = "Ground";
        plane.color = glm::vec4(0.18f, 0.19f, 0.22f, 1.0f);
        plane.physics.enabled = true; plane.physics.motionType = PhysicsMotionType::Static;
        m_gameObjects.push_back(plane);

        GameObject cube;
        cube.id = 1; cube.meshID = MESH_CUBE; cube.name = "GoldCube";
        cube.model = glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 0.0f, 2.0f));
        cube.localModel = cube.model; cube.prevModel = cube.model;
        cube.color = glm::vec4(0.92f, 0.75f, 0.26f, 1.0f); cube.metallic = 0.85f; cube.roughness = 0.25f;
        cube.physics.enabled = true; cube.physics.motionType = PhysicsMotionType::Dynamic;
        m_gameObjects.push_back(cube);
        m_camera.position = glm::vec3(0.0f, -6.5f, 3.0f);
    }
}

void CogentRuntime::initResources() {
    VkDevice dev = m_graphicsDevice.getDevice();
    VkPhysicalDevice phys = m_graphicsDevice.getPhysicalDevice();
    VkQueue gfxQueue = m_graphicsDevice.getGraphicsQueue();

    // Default white texture + sampler
    m_whiteTexture.createSolidColor(dev, phys, m_commandPool, gfxQueue, 255, 255, 255, 255);
    VkSamplerCreateInfo si{ VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
    si.magFilter = VK_FILTER_LINEAR;
    si.minFilter = VK_FILTER_LINEAR;
    si.addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    si.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    vkCreateSampler(dev, &si, nullptr, &m_textureSampler);

    m_assetRegistry.init(m_whiteTexture.getImageView(), m_textureSampler);

    // Instance SSBOs
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        m_instanceBuffers[i] = std::make_unique<Cogent::Renderer::InstanceBuffer>(m_graphicsDevice, 65536);
        m_assetRegistry.writeTextureArrayDescriptor(dev, m_texInstSets[i], 0);
        updateInstanceDescriptor(i);
    }

    // Build GBuffer Pipeline
    m_gBufferPipeline.init(dev, m_gBuffer.getRenderPass(), m_swapchainExtent, { m_cameraLayout, m_texInstLayout });

    // Primitive Meshes
    m_meshes.resize(MESH_COUNT);
    PrimitiveMesh generator;
    generator.createCube();
    m_meshes[MESH_CUBE].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.createSphere(1.0f, 32, 20);
    m_meshes[MESH_SPHERE].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.createCapsule(0.5f, 2.0f, 20, 10);
    m_meshes[MESH_CAPSULE].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.vertices.clear();
    generator.indices.clear();
    generator.vertices.push_back({{-5.0f, -5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}});
    generator.vertices.push_back({{ 5.0f, -5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}});
    generator.vertices.push_back({{ 5.0f,  5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}});
    generator.vertices.push_back({{-5.0f,  5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}});
    generator.indices = {0, 1, 2, 2, 3, 0};
    m_meshes[MESH_PLANE].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.createCylinder(0.5f, 1.5f, 24);
    m_meshes[MESH_CYLINDER].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.createCone(0.5f, 1.4f, 24);
    m_meshes[MESH_CONE].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);
    generator.createTorus(0.55f, 0.20f, 24, 16);
    m_meshes[MESH_TORUS].loadFromMesh(m_graphicsDevice, generator.vertices, generator.indices);

    // Subsystems: Shadows, SSS, SSAO, Light Culling, HDR, Deferred Lighting, TAA, GPU VFX
    m_shadowPass = std::make_unique<ShadowPass>(m_graphicsDevice, m_texInstLayout);
    m_shadowPass->init();

    m_sssPass = std::make_unique<ScreenSpaceShadows>(m_graphicsDevice, m_swapchainExtent);
    m_sssPass->init();
    m_sssPass->updateDescriptorSets(m_gBuffer.getDepthImageView(), m_textureSampler, m_uboBuffers[0]);

    m_ssao = std::make_unique<Cogent::Renderer::SSAO>(m_graphicsDevice, *m_pipelineCache, m_swapchainExtent);
    m_ssao->init();
    m_ssao->updateDescriptorSets(m_gBuffer.getPositionImageView(), m_gBuffer.getNormalImageView(),
                                 m_uboBuffers[0], m_uboBuffers[1]);

    m_lightCulling = std::make_unique<LightCulling>(m_graphicsDevice, *m_pipelineCache);
    m_lightCulling->init(m_swapchainExtent, 1024);

    m_reflectionPass = std::make_unique<Cogent::Renderer::RT::ReflectionPass>(m_graphicsDevice, m_swapchainExtent);
    m_reflectionPass->init(m_cameraLayout);
    m_reflectionPass->updateGBufferDescriptors(m_gBuffer);

    m_hdrPipeline = std::make_unique<Cogent::Renderer::HDRPipeline>(m_graphicsDevice, *m_shaderSystem, *m_pipelineCache);
    m_hdrPipeline->init(m_swapchainExtent, VK_NULL_HANDLE);

    m_deferredLighting = std::make_unique<DeferredLightingPass>(m_graphicsDevice, m_hdrPipeline->getHDRRenderPass(), m_swapchainExtent);
    m_deferredLighting->init(m_cameraLayout, m_lightCulling->getDescriptorSetLayout());
    m_deferredLighting->updateDescriptorSets(
        m_gBuffer,
        m_ssao->getSSAOOutputView(),
        m_sssPass->getOutputView(),
        m_shadowPass->getShadowImageView(),
        m_shadowPass->getSampler(),
        m_shadowPass->getShadowUBO(0),
        m_shadowPass->getShadowUBO(1),
        m_reflectionPass->getOutputView(),
        m_reflectionPass->getLinearSampler(),
        m_shadowPass->getLocalShadowImageView());

    m_taaPass = std::make_unique<Cogent::Renderer::TAAPass>(m_graphicsDevice, *m_pipelineCache);
    m_taaPass->init(m_swapchainExtent);
    m_taaPass->updateDescriptorSets(m_hdrPipeline->getHDRView(), m_gBuffer.getVelocityImageView(), m_gBuffer.getDepthImageView());

    m_vfxSystem = std::make_unique<Cogent::Renderer::VFX::VFXSystem>(m_graphicsDevice);
    m_vfxSystem->init(m_cameraLayout, m_hdrPipeline->getHDRRenderPass());
    if (m_vfxEnabled && m_vfxParticleCount > 0) {
        m_vfxSystem->applyPreset(static_cast<Cogent::Renderer::VFX::VFXPresetId>(std::clamp(m_vfxPresetIndex, 0, 4)), false);
        m_vfxSystem->getConfig().particleCount = std::clamp(m_vfxParticleCount, 256u, 65536u);
        m_vfxSystem->getConfig().enabled = true;
        m_vfxSystem->requestBurst();
    }

    // [PHASE D - v0.5.1] Auto-Stitch Smart Surface Tags (Ground/Water/Wall) before building Jolt Auto-Colliders!
    m_surfaceStitcher.RebuildAll(m_graphicsDevice, m_gameObjects, m_meshes);

    // Jolt Physics v5.2.0
    m_physics = std::make_unique<Cogent::Physics::PhysicsWorld>();
    m_physics->init();
    {
        std::vector<Cogent::Physics::MeshLocalBounds> bounds(m_meshes.size());
        for (size_t m = 0; m < m_meshes.size(); ++m) {
            bounds[m].min      = m_meshes[m].getLocalAabbMin();
            bounds[m].max      = m_meshes[m].getLocalAabbMax();
            bounds[m].vertices = &m_meshes[m].getVertices();
            bounds[m].indices  = &m_meshes[m].getIndices();
        }
        m_physics->beginSimulation(m_gameObjects, bounds, m_settings);
    }

    // miniaudio 3D Spatial Audio
    m_audio.init(48000);
    m_audio.beginPlay(m_gameObjects, m_settings);

    // PlayAutoOptimizer
    m_autoOptimizer.BeginPlaySession(m_settings);

    // [PHASE J - v1.0.0-RC] Pure On-Device ML (.cml) loaded directly from game.cpak (or disk fallback)!
    Cogent::AI::NAIManager::Get().Initialize("MLModels/TacticalPolicy.cml");
    std::vector<uint8_t> cmlBytes;
    if (m_pak.ReadEntry("MLModels/TacticalPolicy.cml", cmlBytes) && !cmlBytes.empty()) {
        Cogent::AI::NAIManager::Get().LoadPolicyFromMemory(cmlBytes.data(), cmlBytes.size());
    }
}

void CogentRuntime::initAotLuauVM() {
    m_luaState = luaL_newstate();
    if (!m_luaState) return;
    luaL_openlibs(m_luaState);

    static RuntimeLuaCtx s_ctx;
    s_ctx.objects = &m_gameObjects;
    g_rtLuaCtx = &s_ctx;

    // Register lightweight Runtime Engine API tables
    lua_newtable(m_luaState);
    lua_pushcfunction(m_luaState, Rt_ActorSetPos, "setPosition"); lua_setfield(m_luaState, -2, "setPosition");
    lua_pushcfunction(m_luaState, Rt_ActorGetPos, "getPosition"); lua_setfield(m_luaState, -2, "getPosition");
    lua_pushcfunction(m_luaState, Rt_ActorRotate, "rotate");      lua_setfield(m_luaState, -2, "rotate");
    lua_pushcfunction(m_luaState, Rt_ActorSetColor, "setColor");  lua_setfield(m_luaState, -2, "setColor");
    lua_setglobal(m_luaState, "Actor");

    // Stub Physics/Audio/VFX/Anim/Input globals so any cooked bytecode runs cleanly
    const char* stubTables[] = { "Physics", "Audio", "VFX", "Anim", "Input", "Log" };
    for (const char* tbl : stubTables) {
        lua_newtable(m_luaState);
        lua_pushcfunction(m_luaState, Rt_NoOp, "noop");
        lua_setfield(m_luaState, -2, "play");
        lua_pushcfunction(m_luaState, Rt_NoOp, "noop2");
        lua_setfield(m_luaState, -2, "spawn");
        lua_pushcfunction(m_luaState, Rt_NoOp, "noop3");
        lua_setfield(m_luaState, -2, "info");
        lua_setglobal(m_luaState, tbl);
    }

    // Load AOT-compiled binary Luau bytecode (.luauc) directly from game.cpak (ZERO compiler needed!)
    for (const auto& obj : m_gameObjects) {
        std::string bcKey;
        if (!obj.scriptPath.empty()) {
            std::string k = obj.scriptPath;
            while (!k.empty() && (k.back() == '\r' || k.back() == '\n' || k.back() == ' ')) k.pop_back();
            std::replace(k.begin(), k.end(), '\\', '/');
            while (k.rfind("./", 0) == 0) k = k.substr(2);
            bcKey = "bytecode/" + k + "c";
        } else if (!obj.blueprintPath.empty()) {
            std::string k = obj.blueprintPath;
            while (!k.empty() && (k.back() == '\r' || k.back() == '\n' || k.back() == ' ')) k.pop_back();
            std::replace(k.begin(), k.end(), '\\', '/');
            while (k.rfind("./", 0) == 0) k = k.substr(2);
            bcKey = "bytecode/" + k + ".luauc";
        }
        if (bcKey.empty() || !m_pak.HasEntry(bcKey)) continue;

        std::vector<uint8_t> bc;
        if (!m_pak.ReadEntry(bcKey, bc) || bc.empty()) continue;

        if (luau_load(m_luaState, bcKey.c_str(), reinterpret_cast<const char*>(bc.data()), bc.size(), 0) == 0) {
            if (lua_pcall(m_luaState, 0, 1, 0) == 0) {
                // Support both module return table { onTick = ... } and global onTick
                int tickRef = LUA_NOREF;
                if (lua_istable(m_luaState, -1)) {
                    lua_getfield(m_luaState, -1, "onTick");
                    if (lua_isfunction(m_luaState, -1)) {
                        tickRef = lua_ref(m_luaState, -1);
                    }
                    lua_pop(m_luaState, 1);
                }
                lua_pop(m_luaState, 1);

                if (tickRef == LUA_NOREF) {
                    lua_getglobal(m_luaState, "onTick");
                    if (lua_isfunction(m_luaState, -1)) {
                        tickRef = lua_ref(m_luaState, -1);
                    }
                    lua_pop(m_luaState, 1);
                }

                if (tickRef != LUA_NOREF) {
                    m_aotScripts.push_back({ obj.uuid, tickRef, bcKey });
                }
            } else {
                lua_pop(m_luaState, 1);
            }
        } else {
            lua_pop(m_luaState, 1);
        }
    }

    LOG_INFO("[COGENT_Runtime] Luau.VM AOT Bytecode Loaded: " + std::to_string(m_aotScripts.size()) + " compiled actor scripts (0 source files).");
}

void CogentRuntime::tickAotLuauVM(float dt, float totalTime) {
    if (!m_luaState || m_aotScripts.empty()) return;
    for (const auto& s : m_aotScripts) {
        lua_getref(m_luaState, s.tickRef);
        lua_pushnumber(m_luaState, static_cast<double>(s.actorUuid));
        lua_pushnumber(m_luaState, static_cast<double>(dt));
        lua_pushnumber(m_luaState, static_cast<double>(totalTime));
        if (lua_pcall(m_luaState, 3, 0, 0) != 0) {
            lua_pop(m_luaState, 1);
        }
    }
}

void CogentRuntime::shutdownAotLuauVM() {
    m_aotScripts.clear();
    if (m_luaState) {
        lua_close(m_luaState);
        m_luaState = nullptr;
    }
    g_rtLuaCtx = nullptr;
}

void CogentRuntime::updateInstanceDescriptor(uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES_IN_FLIGHT;
    VkDescriptorBufferInfo bi{ m_instanceBuffers[f]->getBuffer(), 0, m_instanceBuffers[f]->getBufferSize() };
    VkWriteDescriptorSet w{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET };
    w.dstSet = m_texInstSets[f];
    w.dstBinding = 1;
    w.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    w.descriptorCount = 1;
    w.pBufferInfo = &bi;
    vkUpdateDescriptorSets(m_graphicsDevice.getDevice(), 1, &w, 0, nullptr);
}

void CogentRuntime::buildInstanceBatches(uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES_IN_FLIGHT;
    m_instanceScratch.clear();
    m_gbufferBatches.clear();
    m_shadowBatches.clear();

    const float maxCullDist = m_autoOptimizer.GetDistanceCullRadius();
    const float maxCullDistSq = maxCullDist * maxCullDist;

    std::vector<std::vector<const GameObject*>> byMesh(m_meshes.size());
    for (const GameObject* obj : m_visibleObjects) {
        if (!obj || !obj->visible) continue;
        if (obj->meshID < 0 || obj->meshID >= static_cast<int>(m_meshes.size())) continue;
        glm::vec3 d = glm::vec3(obj->model[3]) - m_camera.position;
        if (glm::dot(d, d) > maxCullDistSq) continue;
        byMesh[obj->meshID].push_back(obj);
    }

    for (size_t m = 0; m < byMesh.size(); ++m) {
        if (byMesh[m].empty()) continue;
        uint32_t first = static_cast<uint32_t>(m_instanceScratch.size());
        for (const GameObject* obj : byMesh[m]) {
            GPUInstanceData inst{};
            inst.model        = obj->model;
            inst.prevModel    = obj->prevModel;
            inst.color        = obj->color;
            inst.pbrParams    = glm::vec4(obj->metallic, obj->roughness, obj->emissive, static_cast<float>(obj->id));
            // [OLD CODE] inst.materialData = glm::uvec4(obj->materialID, 0u, 0u, 0u);
            inst.materialData = glm::uvec4(obj->materialID, 0u, 0u, obj->packReflectionFlags());
            m_instanceScratch.push_back(inst);
        }
        uint32_t cnt = static_cast<uint32_t>(m_instanceScratch.size()) - first;
        m_gbufferBatches.push_back({ static_cast<int>(m), first, cnt });
        m_shadowBatches.push_back({ static_cast<int>(m), first, cnt });
    }

    if (m_instanceBuffers[f]->update(m_instanceScratch)) {
        updateInstanceDescriptor(f);
    }
    m_lastDrawCalls = static_cast<uint32_t>(m_gbufferBatches.size() + m_shadowBatches.size());
}

void CogentRuntime::updateUniformBuffer(uint32_t frameIndex) {
    uint32_t f = frameIndex % MAX_FRAMES_IN_FLIGHT;
    float aspect = static_cast<float>(m_swapchainExtent.width) / static_cast<float>(std::max(1u, m_swapchainExtent.height));
    glm::mat4 view = m_camera.getViewMatrix();
    glm::mat4 proj = m_camera.getProjectionMatrix(aspect);
    proj[1][1] *= -1.0f;

    CameraUBO ubo{};
    ubo.view = view;
    ubo.proj = proj;
    ubo.prevView = (m_frameCounter == 0) ? view : m_prevView;
    ubo.prevProj = (m_frameCounter == 0) ? proj : m_prevProj;
    ubo.viewPos = m_camera.position;
    ubo.time = static_cast<float>(glfwGetTime());
    ubo.deltaTime = m_deltaTime;
    ubo.jitterX = 0.0f;
    ubo.jitterY = 0.0f;
    ubo.lightDirection = glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f));
    ubo.lightColor = glm::vec3(1.0f, 0.96f, 0.88f);
    ubo.lightIntensity = m_settings.sunIntensity;

    // [PHASE B - v0.4.2] Resolve primary Directional Sun & pack multi-type SceneLights (Dir/Point/Spot/Area)
    std::vector<SceneLight> pts;
    bool foundPrimaryDir = false;
    for (const auto& o : m_gameObjects) {
        if (!o.isLight || !o.visible) continue;
        if (o.lightType == 0 && !foundPrimaryDir) {
            foundPrimaryDir = true;
            ubo.lightDirection = o.getLightDirection();
            ubo.lightColor     = o.lightColor;
            ubo.lightIntensity = o.lightIntensity;
            continue;
        }
        SceneLight sl{};
        sl.positionAndRadius = glm::vec4(glm::vec3(o.model[3]), std::max(1.0f, o.lightRange));
        sl.colorAndIntensity = glm::vec4(o.lightColor, o.lightIntensity);
        sl.directionAndType  = glm::vec4(o.getLightDirection(), static_cast<float>(o.lightType));
        float cIn  = std::cos(glm::radians(std::clamp(o.lightInnerAngle, 1.0f, 88.0f)));
        float cOut = std::cos(glm::radians(std::clamp(std::max(o.lightOuterAngle, o.lightInnerAngle + 1.0f), 2.0f, 89.0f)));
        sl.spotAndAreaParams = glm::vec4(cIn, cOut, o.lightAreaWidth, o.lightAreaHeight);
        pts.push_back(sl);
    }
    ubo.gridDimensions = glm::uvec4(16, 9, 24, static_cast<uint32_t>(pts.size()));
    ubo.screenDimensions = glm::vec2(m_swapchainExtent.width, m_swapchainExtent.height);
    ubo.zNear = 0.1f;
    ubo.zFar = 500.0f;

    std::memcpy(m_uboMapped[f], &ubo, sizeof(ubo));

    // Update Clustered LightCulling UBO & Scene Multi-Type Lights
    if (m_lightCulling) {
        m_lightCulling->updateLights(pts, f);
        LightCullingUBO lcu{};
        lcu.viewMatrix = view;
        lcu.projectionMatrix = proj;
        lcu.inverseProjection = glm::inverse(proj);
        lcu.gridDimensions = glm::uvec4(16, 9, 24, static_cast<uint32_t>(pts.size()));
        lcu.screenDimensions = glm::vec2(m_swapchainExtent.width, m_swapchainExtent.height);
        lcu.zNear = 0.1f;
        lcu.zFar = 500.0f;
        m_lightCulling->updateUBO(lcu, f);
    }

    m_prevView = view;
    m_prevProj = proj;
}

void CogentRuntime::recordCommandBuffer(VkCommandBuffer cmd, uint32_t imageIndex) {
    VkCommandBufferBeginInfo bi{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
    vkBeginCommandBuffer(cmd, &bi);

    // 1. CSM Shadow Pass
    if (m_settings.enableShadows && m_shadowPass) {
        float aspect = static_cast<float>(m_swapchainExtent.width) / static_cast<float>(std::max(1u, m_swapchainExtent.height));
        glm::mat4 view = m_camera.getViewMatrix();
        glm::mat4 proj = m_camera.getProjectionMatrix(aspect);
        proj[1][1] *= -1.0f;
        glm::vec3 lightDir = glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f));
        m_shadowPass->updateCascades(view, proj, lightDir, m_currentFrame);
        m_shadowPass->executeInstanced(cmd, m_texInstSets[m_currentFrame], m_shadowBatches, m_meshes);
    }

    // 2. G-Buffer Pass
    {
        VkRenderPassBeginInfo rpi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rpi.renderPass = m_gBuffer.getRenderPass();
        rpi.framebuffer = m_gBuffer.getFramebuffer();
        rpi.renderArea = { {0, 0}, m_swapchainExtent };
        std::array<VkClearValue, 6> clears{};
        clears[0].color = {{0, 0, 0, 0}};
        clears[1].color = {{0, 0, 0, 0}};
        clears[2].color = {{m_bgColor.x, m_bgColor.y, m_bgColor.z, 1.0f}};
        clears[3].color = {{0, 0.5f, 1.0f, 0}};
        clears[4].color = {{0, 0, 0, 0}};
        clears[5].depthStencil = {1.0f, 0};
        rpi.clearValueCount = static_cast<uint32_t>(clears.size());
        rpi.pClearValues = clears.data();

        vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{ 0, 0, static_cast<float>(m_swapchainExtent.width), static_cast<float>(m_swapchainExtent.height), 0.0f, 1.0f };
        VkRect2D sc{ {0, 0}, m_swapchainExtent };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_gBufferPipeline.getPipeline());
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_gBufferPipeline.getPipelineLayout(), 0, 1, &m_cameraSets[m_currentFrame], 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, m_gBufferPipeline.getPipelineLayout(), 1, 1, &m_texInstSets[m_currentFrame], 0, nullptr);
        for (const auto& batch : m_gbufferBatches) {
            m_meshes[batch.meshID].drawInstanced(cmd, batch.instanceCount, batch.firstInstance);
        }
        vkCmdEndRenderPass(cmd);
    }

    // 3. SSS + SSAO + Clustered Light Culling + GPU VFX Compute
    if (m_sssPass) {
        TransitionImageLayoutCmd(cmd, m_sssPass->getOutputImage(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                                 0, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        if (m_settings.enableSSS) {
            float aspect = static_cast<float>(m_swapchainExtent.width) / static_cast<float>(std::max(1u, m_swapchainExtent.height));
            glm::vec4 dirToLight(-glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f)), 0.0f);
            m_sssPass->execute(cmd, m_camera.getViewMatrix(), m_camera.getProjectionMatrix(aspect), dirToLight);
        }
        TransitionImageLayoutCmd(cmd, m_sssPass->getOutputImage(), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    if (m_ssao) {
        TransitionImageLayoutCmd(cmd, m_ssao->getSSAOOutputImage(), VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL,
                                 0, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT);
        if (m_settings.enableSSAO) {
            m_ssao->executeSSAO(cmd, m_currentFrame);
            m_ssao->executeSSAOBlur(cmd);
        }
        TransitionImageLayoutCmd(cmd, m_ssao->getSSAOOutputImage(), VK_IMAGE_LAYOUT_GENERAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                                 VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);
    }
    if (m_lightCulling) {
        m_lightCulling->execute(cmd, m_currentFrame);
        VkMemoryBarrier mb{ VK_STRUCTURE_TYPE_MEMORY_BARRIER, nullptr, VK_ACCESS_SHADER_WRITE_BIT, VK_ACCESS_SHADER_READ_BIT };
        vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &mb, 0, nullptr, 0, nullptr);
    }
    if (m_reflectionPass) {
        m_reflectionPass->execute(
            cmd,
            m_cameraSets[m_currentFrame],
            m_currentFrame,
            m_settings.rayTracing,
            m_settings.rtQuality,
            m_settings.rtBackendMode,
            m_settings.rtDenoiser,
            m_settings.rtGlobalGloss,
            glm::vec3(m_settings.skyZenith[0], m_settings.skyZenith[1], m_settings.skyZenith[2]),
            glm::vec3(m_settings.skyHorizon[0], m_settings.skyHorizon[1], m_settings.skyHorizon[2]),
            glm::vec3(m_settings.skyGround[0], m_settings.skyGround[1], m_settings.skyGround[2]),
            m_settings.ambientIntensity,
            glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f)),
            m_settings.sunIntensity);
    }
    if (m_vfxSystem && m_vfxSystem->getActiveParticleCount() > 0) {
        m_vfxSystem->dispatchCompute(cmd, m_deltaTime, static_cast<float>(glfwGetTime()));
    }

    // 4. Deferred Lighting + Additive GPU VFX into HDR_Color
    {
        VkRenderPassBeginInfo rpi{ VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO };
        rpi.renderPass = m_hdrPipeline->getHDRRenderPass();
        rpi.framebuffer = m_hdrPipeline->getHDRFramebuffer();
        rpi.renderArea = { {0, 0}, m_swapchainExtent };
        VkClearValue cv{};
        cv.color = {{ std::pow(m_bgColor.x, 2.2f), std::pow(m_bgColor.y, 2.2f), std::pow(m_bgColor.z, 2.2f), 1.0f }};
        rpi.clearValueCount = 1;
        rpi.pClearValues = &cv;

        vkCmdBeginRenderPass(cmd, &rpi, VK_SUBPASS_CONTENTS_INLINE);
        VkViewport vp{ 0, 0, static_cast<float>(m_swapchainExtent.width), static_cast<float>(m_swapchainExtent.height), 0.0f, 1.0f };
        VkRect2D sc{ {0, 0}, m_swapchainExtent };
        vkCmdSetViewport(cmd, 0, 1, &vp);
        vkCmdSetScissor(cmd, 0, 1, &sc);
        // [OLD CODE] m_deferredLighting->execute(cmd, m_cameraSets[m_currentFrame], m_lightCulling->getDescriptorSet(m_currentFrame), m_currentFrame);
        AtmospherePushConstant rtAtmo{};
        rtAtmo.skyZenithAndFogDensity = glm::vec4(m_settings.skyZenith[0], m_settings.skyZenith[1], m_settings.skyZenith[2], m_settings.fogDensity);
        rtAtmo.skyHorizonAndAmbient   = glm::vec4(m_settings.skyHorizon[0], m_settings.skyHorizon[1], m_settings.skyHorizon[2], m_settings.ambientIntensity);
        rtAtmo.groundAndFogStart      = glm::vec4(m_settings.skyGround[0], m_settings.skyGround[1], m_settings.skyGround[2], m_settings.fogStart);
        rtAtmo.fogColorAndEnabled     = glm::vec4(m_settings.fogColor[0], m_settings.fogColor[1], m_settings.fogColor[2], m_settings.enableFog ? 1.0f : 0.0f);
        m_deferredLighting->execute(cmd, m_cameraSets[m_currentFrame], m_lightCulling->getDescriptorSet(m_currentFrame), m_currentFrame, &rtAtmo);
        if (m_vfxSystem && m_vfxSystem->getActiveParticleCount() > 0) {
            m_vfxSystem->render(cmd, m_cameraSets[m_currentFrame]);
        }
        vkCmdEndRenderPass(cmd);
    }

    // 5. Bloom + ACES Tonemap
    m_hdrPipeline->setExposure(m_settings.exposure);
    m_hdrPipeline->setBloomEnabled(m_settings.enableBloom);
    if (m_settings.enableBloom) {
        m_hdrPipeline->executeBloom(cmd);
    }
    m_hdrPipeline->executeTonemap(cmd, m_swapchainExtent);

    // 6. DIRECT HARDWARE BLIT: Tonemapped Output -> Swapchain Image (ZERO ImGui overhead!)
    TransitionImageLayoutCmd(cmd, m_hdrPipeline->getTonemappedImage(),
                             VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                             VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
                             VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);
    TransitionImageLayoutCmd(cmd, m_swapchainImages[imageIndex],
                             VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                             0, VK_ACCESS_TRANSFER_WRITE_BIT,
                             VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT);

    VkImageBlit blit{};
    blit.srcSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.srcOffsets[0] = { 0, 0, 0 };
    blit.srcOffsets[1] = { static_cast<int32_t>(m_swapchainExtent.width), static_cast<int32_t>(m_swapchainExtent.height), 1 };
    blit.dstSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
    blit.dstOffsets[0] = { 0, 0, 0 };
    blit.dstOffsets[1] = { static_cast<int32_t>(m_swapchainExtent.width), static_cast<int32_t>(m_swapchainExtent.height), 1 };

    vkCmdBlitImage(cmd,
                   m_hdrPipeline->getTonemappedImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                   m_swapchainImages[imageIndex], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                   1, &blit, VK_FILTER_LINEAR);

    TransitionImageLayoutCmd(cmd, m_swapchainImages[imageIndex],
                             VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR,
                             VK_ACCESS_TRANSFER_WRITE_BIT, 0,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT);
    TransitionImageLayoutCmd(cmd, m_hdrPipeline->getTonemappedImage(),
                             VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                             VK_ACCESS_TRANSFER_READ_BIT, VK_ACCESS_SHADER_READ_BIT,
                             VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT);

    vkEndCommandBuffer(cmd);
}

void CogentRuntime::drawFrame() {
    VkDevice dev = m_graphicsDevice.getDevice();
    vkWaitForFences(dev, 1, &m_inFlightFences[m_currentFrame], VK_TRUE, UINT64_MAX);

    uint32_t imageIndex = 0;
    VkResult res = vkAcquireNextImageKHR(dev, m_swapchain, UINT64_MAX, m_imageAvailable[m_currentFrame], VK_NULL_HANDLE, &imageIndex);
    if (res != VK_SUCCESS && res != VK_SUBOPTIMAL_KHR) return;

    if (m_imagesInFlight[imageIndex] != VK_NULL_HANDLE) {
        vkWaitForFences(dev, 1, &m_imagesInFlight[imageIndex], VK_TRUE, UINT64_MAX);
    }
    m_imagesInFlight[imageIndex] = m_inFlightFences[m_currentFrame];

    // Frustum culling + GPU instancing batching
    float aspect = static_cast<float>(m_swapchainExtent.width) / static_cast<float>(std::max(1u, m_swapchainExtent.height));
    glm::mat4 proj = m_camera.getProjectionMatrix(aspect);
    proj[1][1] *= -1.0f;
    glm::mat4 vp = proj * m_camera.getViewMatrix();
    m_visibility->update(vp, m_camera.position);
    m_visibility->cull(m_gameObjects, m_visibleObjects);
    buildInstanceBatches(m_currentFrame);
    updateUniformBuffer(m_currentFrame);
    if (m_reflectionPass && m_settings.rayTracing) {
        m_reflectionPass->updateSceneBVH(m_gameObjects, m_currentFrame);
    }

    vkResetFences(dev, 1, &m_inFlightFences[m_currentFrame]);
    vkResetCommandBuffer(m_commandBuffers[m_currentFrame], 0);
    recordCommandBuffer(m_commandBuffers[m_currentFrame], imageIndex);

    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_TRANSFER_BIT };
    VkSubmitInfo si{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &m_imageAvailable[m_currentFrame];
    si.pWaitDstStageMask = waitStages;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &m_commandBuffers[m_currentFrame];
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &m_renderFinished[imageIndex];
    vkQueueSubmit(m_graphicsDevice.getGraphicsQueue(), 1, &si, m_inFlightFences[m_currentFrame]);

    VkPresentInfoKHR pi{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &m_renderFinished[imageIndex];
    pi.swapchainCount = 1;
    pi.pSwapchains = &m_swapchain;
    pi.pImageIndices = &imageIndex;
    vkQueuePresentKHR(m_graphicsDevice.getPresentQueue(), &pi);

    m_currentFrame = (m_currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
    m_frameCounter++;
}

void CogentRuntime::mainLoop() {
    auto lastTime = std::chrono::steady_clock::now();
    auto benchStart = lastTime;
    uint64_t benchFrames = 0;

    while (!glfwWindowShouldClose(m_window)) {
        glfwPollEvents();
        if (glfwGetKey(m_window, GLFW_KEY_ESCAPE) == GLFW_PRESS) {
            glfwSetWindowShouldClose(m_window, GLFW_TRUE);
        }

        auto now = std::chrono::steady_clock::now();
        m_deltaTime = std::clamp(std::chrono::duration<float>(now - lastTime).count(), 0.0005f, 0.1f);
        lastTime = now;

        m_camera.processKeyboard(m_window, m_deltaTime);

        for (auto& obj : m_gameObjects) obj.prevModel = obj.model;

        // Tick Camera-Ray Binary Wind + Built-In Water Buoyancy + Jolt Physics + AOT Luau VM + miniaudio 3D + PlayAutoOptimizer
        float rtAspect = static_cast<float>(m_swapchainExtent.width) / static_cast<float>(std::max(1u, m_swapchainExtent.height));
        float rtNow = static_cast<float>(glfwGetTime());
        m_windSystem.update(m_deltaTime, rtNow, m_camera, rtAspect, m_gameObjects, m_physics.get(), true);
        m_waterSystem.update(m_deltaTime, rtNow, m_settings.gravity[2], m_gameObjects, m_physics.get(), true,
            [this](const Cogent::Physics::WaterSplashEvent& ev) {
                if (ev.triggerVFX && m_vfxSystem) {
                    m_vfxSystem->triggerBurst("water_splash", ev.position, 140u);
                }
                if (ev.triggerAudio) {
                    m_audio.playOneShot("AudioAssets/WaterSplash_3D.wav", AudioBusType::SFX, 0.7f, true, ev.position);
                }
            });
        if (m_physics) {
            m_physics->step(m_deltaTime, m_gameObjects, m_settings);
        }
        Cogent::AI::NAIManager::Get().UpdateAgentTrees(m_deltaTime, true, m_gameObjects);
        m_aiNavSystem.update(m_deltaTime, true, m_gameObjects, nullptr);
        m_skeletonSystem.update(m_deltaTime, true, m_gameObjects, &m_windSystem, &m_waterSystem,
            [this](const Cogent::Animation::FootstepEvent& ev) {
                m_audio.playOneShot(ev.wavPath, AudioBusType::SFX, ev.volume, true, ev.worldPos);
            });
        tickAotLuauVM(m_deltaTime, static_cast<float>(glfwGetTime()));

        // Recompute AABBs for frustum culling
        for (auto& obj : m_gameObjects) {
            glm::vec3 c = glm::vec3(obj.model[3]);
            glm::vec3 ext(glm::length(glm::vec3(obj.model[0])),
                          glm::length(glm::vec3(obj.model[1])),
                          glm::length(glm::vec3(obj.model[2])));
            float r = (obj.meshID == MESH_PLANE) ? 6.0f : 0.6f;
            obj.aabbMin = c - ext * r;
            obj.aabbMax = c + ext * r;
        }

        m_audio.update(m_deltaTime, m_gameObjects, m_camera, m_settings);
        m_autoOptimizer.Tick(m_deltaTime,
                             static_cast<uint32_t>(m_gameObjects.size()),
                             static_cast<uint32_t>(m_visibleObjects.size()),
                             m_lastDrawCalls,
                             true,
                             m_settings);

        drawFrame();
        benchFrames++;

        if (m_benchSeconds > 0.0f) {
            double elapsed = std::chrono::duration<double>(now - benchStart).count();
            if (elapsed >= static_cast<double>(m_benchSeconds)) {
                double avgFps = static_cast<double>(benchFrames) / std::max(0.001, elapsed);
                char buf[320];
                std::snprintf(buf, sizeof(buf),
                    "[RUNTIME-BENCH] PASS | AvgFPS=%.1f | FrameMs=%.2f | DrawCalls=%u | Actors=%zu | AOTScripts=%zu | VFX=%u | OptTier=%s | PakEntries=%zu",
                    avgFps,
                    1000.0 / std::max(1.0, avgFps),
                    m_lastDrawCalls,
                    m_gameObjects.size(),
                    m_aotScripts.size(),
                    m_vfxSystem ? m_vfxSystem->getActiveParticleCount() : 0u,
                    m_autoOptimizer.GetActiveTierName().c_str(),
                    m_pak.ListEntries().size());
                LOG_INFO(std::string(buf));
                std::cout << buf << std::endl;
                break;
            }
        }
    }

    vkDeviceWaitIdle(m_graphicsDevice.getDevice());
}

void CogentRuntime::cleanup() {
    if (!m_window) return;
    VkDevice dev = m_graphicsDevice.getDevice();
    if (dev != VK_NULL_HANDLE) vkDeviceWaitIdle(dev);

    Cogent::AI::NAIManager::Get().Shutdown();
    shutdownAotLuauVM();
    m_audio.shutdown();
    if (m_physics) { m_physics->shutdown(); m_physics.reset(); }

    m_vfxSystem.reset();
    m_taaPass.reset();
    m_reflectionPass.reset();
    m_deferredLighting.reset();
    m_hdrPipeline.reset();
    m_lightCulling.reset();
    m_ssao.reset();
    m_sssPass.reset();
    m_shadowPass.reset();
    m_visibility.reset();
    m_shaderSystem.reset();
    if (m_pipelineCache) { m_pipelineCache->cleanup(); m_pipelineCache.reset(); }

    m_gBuffer.cleanup();
    m_gBufferPipeline.cleanup(dev);
    for (auto& m : m_meshes) m.cleanup(dev);
    m_meshes.clear();
    m_whiteTexture.cleanup(dev);
    if (m_textureSampler != VK_NULL_HANDLE) { vkDestroySampler(dev, m_textureSampler, nullptr); m_textureSampler = VK_NULL_HANDLE; }

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        m_instanceBuffers[i].reset();
        if (m_uboBuffers[i] != VK_NULL_HANDLE) vkDestroyBuffer(dev, m_uboBuffers[i], nullptr);
        if (m_uboMemory[i] != VK_NULL_HANDLE) vkFreeMemory(dev, m_uboMemory[i], nullptr);
        if (m_imageAvailable[i] != VK_NULL_HANDLE) vkDestroySemaphore(dev, m_imageAvailable[i], nullptr);
        if (m_inFlightFences[i] != VK_NULL_HANDLE) vkDestroyFence(dev, m_inFlightFences[i], nullptr);
    }
    for (auto s : m_renderFinished) if (s != VK_NULL_HANDLE) vkDestroySemaphore(dev, s, nullptr);
    m_renderFinished.clear();

    if (m_cameraPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, m_cameraPool, nullptr);
    if (m_cameraLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, m_cameraLayout, nullptr);
    if (m_texInstPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, m_texInstPool, nullptr);
    if (m_texInstLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, m_texInstLayout, nullptr);
    if (m_commandPool != VK_NULL_HANDLE) vkDestroyCommandPool(dev, m_commandPool, nullptr);
    if (m_swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(dev, m_swapchain, nullptr);

    // [OLD CODE] Called vkDestroySurfaceKHR AFTER m_graphicsDevice.cleanup() which destroyed VkInstance!
    // m_graphicsDevice.cleanup();
    // if (m_surface != VK_NULL_HANDLE) { vkDestroySurfaceKHR(m_graphicsDevice.getInstance(), m_surface, nullptr); m_surface = VK_NULL_HANDLE; }
    if (m_surface != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(m_graphicsDevice.getInstance(), m_surface, nullptr);
        m_surface = VK_NULL_HANDLE;
    }
    m_graphicsDevice.cleanup();

    glfwDestroyWindow(m_window);
    m_window = nullptr;
}

} // namespace Cogent::Runtime
