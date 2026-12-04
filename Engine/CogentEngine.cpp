#include "CogentEngine.hpp"
#include <set>
#include <algorithm>
#include <fstream>
#include "../Resources/ResourceManager.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

// Statically link the callback for GLFW
void CogentEngine::mouse_callback(GLFWwindow* window, double xposIn, double yposIn) {
    auto app = reinterpret_cast<CogentEngine*>(glfwGetWindowUserPointer(window));
    if (!app) return;

    // [OLD BUG] Rotated camera globally on any RMB drag even outside Scene View, AND double-applied rotation
    // now that EditorUI handles Scene-View-gated RMB Look / MMB Pan / Wheel Zoom cleanly via ImGui MouseDelta:
    // if (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) != GLFW_PRESS) {
    //     app->firstMouse = true;
    //     app->lastX = static_cast<float>(xposIn);
    //     app->lastY = static_cast<float>(yposIn);
    //     return;
    // }
    // float xpos = static_cast<float>(xposIn);
    // float ypos = static_cast<float>(yposIn);
    // if (app->firstMouse) {
    //     app->lastX = xpos;
    //     app->lastY = ypos;
    //     app->firstMouse = false;
    // }
    // float xoffset = xpos - app->lastX;
    // float yoffset = app->lastY - ypos;
    // app->lastX = xpos;
    // app->lastY = ypos;
    // app->mainCamera.processMouseMovement(xoffset, yoffset);
    app->lastX = static_cast<float>(xposIn);
    app->lastY = static_cast<float>(yposIn);
}

// Constructor
// [OLD BUG] Enabled validation layers unconditionally even in Release builds:
// CogentEngine::CogentEngine() : graphicsDevice(true), gBuffer(graphicsDevice, WIDTH, HEIGHT)
CogentEngine::CogentEngine(bool startInEditor)
#ifndef NDEBUG
    : graphicsDevice(true),
#else
    : graphicsDevice(false),
#endif
      gBuffer(graphicsDevice, WIDTH, HEIGHT)
{
    if (startInEditor) {
        currentState = AppState::EDITOR;
    }
    LOG_INFO("CogentEngine constructor executed.");
}

void CogentEngine::framebufferResizeCallback(GLFWwindow* window, int width, int height) {
    auto app = reinterpret_cast<CogentEngine*>(glfwGetWindowUserPointer(window));
    app->framebufferResized = true;
}

void CogentEngine::run() {
    // [NEW] Initialize Job System
    Cogent::Threading::JobSystem::Get().Initialize();
    LOG_INFO("Job System Initialized");

    initWindow();
    initVulkan();
    initResources();
    
    buildRenderGraph();

    LOG_INFO("--- DIAGNOSTIC CHECK ---");
    // ... (Keep original diagnostic logs if needed)
    
    LOG_INFO("--- ALL SYSTEMS GO ---");

    try {
        mainLoop();
    } catch (const std::exception& e) {
        LOG_ERROR("CRITICAL EXCEPTION IN MAIN LOOP: " + std::string(e.what()));
#ifdef _WIN32
        MessageBoxA(nullptr, e.what(), "COGENT ENGINE - FATAL ERROR", MB_OK | MB_ICONERROR);
#else
        std::cerr << "CRITICAL EXCEPTION: " << e.what() << std::endl;
#endif
    } catch (...) { // Turbo catch
        LOG_ERROR("CRITICAL UNKNOWN EXCEPTION IN MAIN LOOP");
#ifdef _WIN32
        MessageBoxA(nullptr, "Unknown Critical Exception in Main Loop!", "COGENT ENGINE - FATAL ERROR", MB_OK | MB_ICONERROR);
#else
        std::cerr << "CRITICAL UNKNOWN EXCEPTION IN MAIN LOOP" << std::endl;
#endif
    }

    cleanup();
}

void CogentEngine::initWindow() {
    glfwInit();
    glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
    // [OLD BUG] Window was locked non-resizable:
    // glfwWindowHint(GLFW_RESIZABLE, GLFW_FALSE);
    glfwWindowHint(GLFW_RESIZABLE, GLFW_TRUE);
    window = glfwCreateWindow(WIDTH, HEIGHT, "COGENT Engine (Phase 0: Foundation)", nullptr, nullptr);
    if (!window) {
        throw std::runtime_error("FATAL: Failed to create GLFW Window! Check if GPU drivers support Vulkan.");
    }
    
    glfwSetWindowUserPointer(window, this); // Important for callbacks
    glfwSetCursorPosCallback(window, mouse_callback);
    glfwSetFramebufferSizeCallback(window, framebufferResizeCallback);
    
    glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_DISABLED);
}

void CogentEngine::initVulkan() {
    // Instance created in GraphicsDevice constructor
    createSurface();
    graphicsDevice.init(surface);
    pipelineCache = std::make_unique<PipelineCache>();
    pipelineCache->init(graphicsDevice.getDevice());
    createDescriptorSetLayout();
    // Command Pool created in GraphicsDevice
    createCommandBuffer();
    createSyncObjects();
    createSwapchain();
    createSwapchainImageViews();
}

void CogentEngine::createSurface() {
    if (glfwCreateWindowSurface(graphicsDevice.getInstance(), window, nullptr, &surface) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat Window Surface!");
    }
}

void CogentEngine::initResources() {
    LOG_INFO("Initializing G-Buffer...");
    // [OLD BUG] gBuffer was fixed to WIDTHxHEIGHT even if Windows clamped swapchainExtent smaller:
    // gBuffer.init();
    gBuffer.resize(swapchainExtent.width, swapchainExtent.height);
    
    // Initialize Streamer
    streamer = std::make_unique<Cogent::Resources::Streamer>(graphicsDevice);
    
    // Initialize ResourceManager with Streamer
    Cogent::Resources::ResourceManager::Get().Init(graphicsDevice.getDevice(), graphicsDevice.getPhysicalDevice(), graphicsDevice.getCommandPool(), graphicsDevice.getGraphicsQueue(), streamer.get());
    
    createUniformBuffer();
    createDescriptorPool();
    createDescriptorSets();
    
    LOG_INFO("Loading Default White Texture...");
    // Assuming texture path is relative to executable
    whiteTexture.load(graphicsDevice.getDevice(), graphicsDevice.getPhysicalDevice(), graphicsDevice.getCommandPool(), graphicsDevice.getGraphicsQueue(), "textures/white.png"); 
    
    createTextureDescriptors();

    LOG_INFO("Building Graphics Pipeline...");
    std::vector<VkDescriptorSetLayout> layouts = { descriptorSetLayout, textureDescriptorLayout };
    // [OLD BUG] Passed {WIDTH, HEIGHT} instead of swapchainExtent:
    // gBufferPipeline.init(graphicsDevice.getDevice(), gBuffer.getRenderPass(), {WIDTH, HEIGHT}, layouts);
    // gridPipeline.init(graphicsDevice.getDevice(), gBuffer.getRenderPass(), {WIDTH, HEIGHT}, { descriptorSetLayout });
    gBufferPipeline.init(graphicsDevice.getDevice(), gBuffer.getRenderPass(), swapchainExtent, layouts);
    gridPipeline.init(graphicsDevice.getDevice(), gBuffer.getRenderPass(), swapchainExtent, { descriptorSetLayout });
    
    LOG_INFO("Generating Primitive Meshes...");
    meshes.resize(4); // 0=Cube, 1=Sphere, 2=Capsule, 3=Plane
    PrimitiveMesh generator;

    generator.createCube();
    // [OLD BUG] Uploaded meshes into slow HOST_VISIBLE RAM without staging copy:
    // meshes[0].loadFromMesh(graphicsDevice.getDevice(), graphicsDevice.getPhysicalDevice(), generator.vertices, generator.indices);
    meshes[0].loadFromMesh(graphicsDevice, generator.vertices, generator.indices);

    generator.createSphere(1.0f, 64, 64);
    meshes[1].loadFromMesh(graphicsDevice, generator.vertices, generator.indices);

    generator.createCapsule(0.5f, 2.0f, 32, 16);
    meshes[2].loadFromMesh(graphicsDevice, generator.vertices, generator.indices);

    // Plane mesh for ground (Z-up world -> XY plane at Z=0, normal +Z, CCW winding)
    generator.vertices.clear();
    generator.indices.clear();
    // [OLD BUG] Built ground plane in XZ (Y=0) with normal (0,1,0) and inverted winding — stood vertically like a wall in Z-up world!
    // generator.vertices.push_back({{-5.0f, 0.0f, -5.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f}});
    // generator.vertices.push_back({{ 5.0f, 0.0f, -5.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f}});
    // generator.vertices.push_back({{ 5.0f, 0.0f,  5.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 1.0f}});
    // generator.vertices.push_back({{-5.0f, 0.0f,  5.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 1.0f}});
    generator.vertices.push_back({{-5.0f, -5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 0.0f}});
    generator.vertices.push_back({{ 5.0f, -5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 0.0f}});
    generator.vertices.push_back({{ 5.0f,  5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {1.0f, 1.0f}});
    generator.vertices.push_back({{-5.0f,  5.0f, 0.0f}, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 1.0f}, {0.0f, 1.0f}});
    generator.indices = {0, 1, 2, 2, 3, 0};
    meshes[3].loadFromMesh(graphicsDevice, generator.vertices, generator.indices);

    createTextureSampler(); 
    // createLightingDescriptors();  // REMOVED: Handled by DeferredLightingPass
    createLightingRenderPass(); 
    createSwapchainFramebuffers(); 

    shaderSystem = std::make_unique<Cogent::Graphics::ShaderSystem>(graphicsDevice);
    // [OLD BUG] Re-created pipelineCache here without cleaning up the one created in initVulkan() (leaked VkPipelineCache!):
    // pipelineCache = std::make_unique<PipelineCache>();
    // pipelineCache->init(graphicsDevice.getDevice());
    
    // Initialize HDRPipeline
    hdrPipeline = std::make_unique<Cogent::Renderer::HDRPipeline>(graphicsDevice, *shaderSystem, *pipelineCache);
    hdrPipeline->init(swapchainExtent, lightingRenderPass);
    
    // Initialize LightCulling
    lightCulling = std::make_unique<LightCulling>(graphicsDevice, *pipelineCache);
    lightCulling->init(swapchainExtent, 1024); // max 1024 lights

    // Initialize SSAO (bound to both per-frame UBOs for 2 frames-in-flight)
    ssao = std::make_unique<Cogent::Renderer::SSAO>(graphicsDevice, *pipelineCache, swapchainExtent);
    ssao->updateDescriptorSets(gBuffer.getPositionImageView(), gBuffer.getNormalImageView(), uniformBuffers[0], uniformBuffers[1]);

    // Initialize SSS (created before DeferredLightingPass so SSS_Mask view can be bound!)
    screenSpaceShadows = std::make_unique<ScreenSpaceShadows>(graphicsDevice, swapchainExtent);
    screenSpaceShadows->updateDescriptorSets(gBuffer.getDepthImageView(), textureSampler, uniformBuffers[0]);

    // Initialize CSM ShadowPass (3-cascade 2048x2048 directional shadow map)
    shadowPass = std::make_unique<ShadowPass>(graphicsDevice);

    // Initialize VisibilitySystem (CPU Frustum Culling integrated into render loop!)
    visibilitySystem = std::make_unique<Cogent::Renderer::VisibilitySystem>();

    // Initialize Deferred Lighting Pass (with GBuffer + SSS + SSAO + CSM ShadowMap + ShadowUBO)
    deferredLightingPass = std::make_unique<DeferredLightingPass>(graphicsDevice, hdrPipeline->getHDRRenderPass(), swapchainExtent);
    deferredLightingPass->init(descriptorSetLayout, lightCulling->getDescriptorSetLayout());
    deferredLightingPass->updateDescriptorSets(
        gBuffer,
        ssao->getSSAOOutputView(),
        screenSpaceShadows->getOutputView(),
        shadowPass->getShadowImageView(),
        shadowPass->getSampler(),
        shadowPass->getShadowUBO(0),
        shadowPass->getShadowUBO(1)
    );

    // Initialize TAA (update descriptor sets once at init, NOT every frame during command recording!)
    taaPass = std::make_unique<Cogent::Renderer::TAAPass>(graphicsDevice, *pipelineCache);
    taaPass->init(swapchainExtent);
    taaPass->updateDescriptorSets(hdrPipeline->getHDRView(), gBuffer.getVelocityImageView(), gBuffer.getDepthImageView());
    
    LOG_INFO("Resources Initialized Successfully!");

    LOG_INFO("Initializing ImGui Editor UI...");
    
    // Initialize ImGui Editor UI & populate live hardware info + load persisted engine_settings.cfg
    VkPhysicalDeviceProperties gpuProps{};
    vkGetPhysicalDeviceProperties(graphicsDevice.getPhysicalDevice(), &gpuProps);
    editorUI.settings.detectedGpuName = gpuProps.deviceName;
    editorUI.settings.Load("engine_settings.cfg");

    auto indices = GraphicsDevice::findQueueFamilies(graphicsDevice.getPhysicalDevice(), surface);

    editorUI.Init(window, graphicsDevice.getInstance(), graphicsDevice.getPhysicalDevice(), graphicsDevice.getDevice(), 
                indices.graphicsFamily.value(),
                graphicsDevice.getGraphicsQueue(), lightingRenderPass, 2);

    // Apply persisted display mode / VSync if different from initial startup
    if (editorUI.settings.displayMode != currentDisplayMode) {
        applyDisplayMode(editorUI.settings.displayMode);
    }

    sceneDescriptorSet = ImGui_ImplVulkan_AddTexture(textureSampler, hdrPipeline->getTonemappedView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    LOG_INFO("Initializing Ray Tracer...");
    rayTracer.init(graphicsDevice.getDevice(), graphicsDevice.getPhysicalDevice(), graphicsDevice.getCommandPool(), graphicsDevice.getGraphicsQueue(), swapchainExtent);

    LOG_INFO("Spawning Demo Scene...");
    
    // [OLD BUG] Placed Ground Plane at Z=-1 while Grid was at Z=0 cutting right through the Center Cube,
    // and set huge emissive=6.0 / lightIntensity=18.0 spheres right next to the Cube causing blinding whiteout:
    // spawnObject(3, glm::vec3(0.0f, 0.0f, -1.0f)); 
    // gameObjects.back().name = "Ground Plane";
    // gameObjects.back().color = glm::vec4(0.35f, 0.37f, 0.40f, 1.0f);
    // gameObjects.back().roughness = 0.85f;
    // gameObjects.back().metallic = 0.05f;
    // gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(5.0f, 5.0f, 1.0f));
    // spawnObject(0, glm::vec3(0.0f, 0.0f, 0.0f)); 
    // gameObjects.back().name = "Center Cube";
    // gameObjects.back().color = glm::vec4(0.85f, 0.12f, 0.12f, 1.0f);
    // gameObjects.back().roughness = 0.35f;
    // gameObjects.back().metallic = 0.2f;
    // spawnObject(1, glm::vec3(2.5f, 0.0f, 0.0f));
    // gameObjects.back().name = "Orbiting Emissive Sphere";
    // gameObjects.back().color = glm::vec4(1.0f, 0.98f, 0.92f, 1.0f);
    // gameObjects.back().emissive = 6.0f;
    // gameObjects.back().isLight = true;
    // gameObjects.back().lightColor = glm::vec3(1.0f, 0.98f, 0.92f);
    // gameObjects.back().lightIntensity = 18.0f;
    // gameObjects.back().lightRange = 10.0f;
    // spawnObject(1, glm::vec3(-3.0f, 3.0f, 2.0f));
    // gameObjects.back().name = "Point Light (Blue)";
    // gameObjects.back().color = glm::vec4(0.25f, 0.45f, 1.0f, 1.0f);
    // gameObjects.back().emissive = 4.0f;
    // gameObjects.back().isLight = true;
    // gameObjects.back().lightColor = glm::vec3(0.25f, 0.45f, 1.0f);
    // gameObjects.back().lightIntensity = 14.0f;
    // gameObjects.back().lightRange = 10.0f;
    // spawnObject(1, glm::vec3(3.0f, -3.0f, 2.0f));
    // gameObjects.back().name = "Point Light (Orange)";
    // gameObjects.back().color = glm::vec4(1.0f, 0.55f, 0.15f, 1.0f);
    // gameObjects.back().emissive = 4.0f;
    // gameObjects.back().isLight = true;
    // gameObjects.back().lightColor = glm::vec3(1.0f, 0.55f, 0.15f);
    // gameObjects.back().lightIntensity = 14.0f;
    // gameObjects.back().lightRange = 10.0f;

    // 0. Ground Plane at Z=0 (Z-up world)
    spawnObject(3, glm::vec3(0.0f, 0.0f, 0.0f));
    gameObjects.back().name = "Ground Plane";
    gameObjects.back().color = glm::vec4(0.24f, 0.26f, 0.30f, 1.0f);
    gameObjects.back().roughness = 0.82f;
    gameObjects.back().metallic = 0.04f;
    gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(3.0f, 3.0f, 1.0f));
    gameObjects.back().localModel = gameObjects.back().model;
    gameObjects.back().prevModel = gameObjects.back().model;

    // 1. Center Red PBR Cube sitting cleanly ON TOP of Ground Plane (Z=0.5)
    spawnObject(0, glm::vec3(0.0f, 0.0f, 0.5f));
    gameObjects.back().name = "Center Cube";
    gameObjects.back().color = glm::vec4(0.84f, 0.16f, 0.16f, 1.0f);
    gameObjects.back().roughness = 0.32f;
    gameObjects.back().metallic = 0.15f;

    // 2. Brushed Gold Metallic PBR Sphere (showcases specular highlights & crisp CSM shadows)
    spawnObject(1, glm::vec3(-1.9f, 0.4f, 0.55f));
    gameObjects.back().name = "Metallic Sphere";
    gameObjects.back().color = glm::vec4(0.92f, 0.72f, 0.32f, 1.0f);
    gameObjects.back().roughness = 0.22f;
    gameObjects.back().metallic = 0.88f;
    gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(0.55f));
    gameObjects.back().localModel = gameObjects.back().model;
    gameObjects.back().prevModel = gameObjects.back().model;

    // 3. Orbiting Emissive Light Sphere (only orbits in PLAY mode so Edit mode Gizmo works!)
    spawnObject(1, glm::vec3(2.2f, -0.6f, 1.3f));
    gameObjects.back().name = "Orbiting Light";
    gameObjects.back().color = glm::vec4(1.0f, 0.96f, 0.88f, 1.0f);
    gameObjects.back().emissive = 2.6f;
    gameObjects.back().isLight = true;
    gameObjects.back().lightColor = glm::vec3(1.0f, 0.96f, 0.88f);
    gameObjects.back().lightIntensity = 6.5f;
    gameObjects.back().lightRange = 9.0f;
    gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(0.22f));
    gameObjects.back().localModel = gameObjects.back().model;
    gameObjects.back().prevModel = gameObjects.back().model;

    // 4. Cool Blue Rim Point Light
    spawnObject(1, glm::vec3(-2.6f, 2.5f, 1.9f));
    gameObjects.back().name = "Point Light (Blue)";
    gameObjects.back().color = glm::vec4(0.30f, 0.55f, 1.0f, 1.0f);
    gameObjects.back().emissive = 2.2f;
    gameObjects.back().isLight = true;
    gameObjects.back().lightColor = glm::vec3(0.30f, 0.55f, 1.0f);
    gameObjects.back().lightIntensity = 5.5f;
    gameObjects.back().lightRange = 9.0f;
    gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(0.18f));
    gameObjects.back().localModel = gameObjects.back().model;
    gameObjects.back().prevModel = gameObjects.back().model;

    // 5. Warm Orange Fill Point Light
    spawnObject(1, glm::vec3(2.6f, 2.2f, 1.9f));
    gameObjects.back().name = "Point Light (Orange)";
    gameObjects.back().color = glm::vec4(1.0f, 0.58f, 0.20f, 1.0f);
    gameObjects.back().emissive = 2.2f;
    gameObjects.back().isLight = true;
    gameObjects.back().lightColor = glm::vec3(1.0f, 0.58f, 0.20f);
    gameObjects.back().lightIntensity = 5.5f;
    gameObjects.back().lightRange = 9.0f;
    gameObjects.back().model = glm::scale(gameObjects.back().model, glm::vec3(0.18f));
    gameObjects.back().localModel = gameObjects.back().model;
    gameObjects.back().prevModel = gameObjects.back().model;

    // Select Center Cube by default and sync selectedObject properly
    selectedObjectIndex = 1;
    selectedObject = gameObjects[1].getPushConstant();
}

void CogentEngine::spawnObject(int meshID, glm::vec3 position) {
    LOG_INFO("Attempting to Spawn Object with MeshID: " + std::to_string(meshID));
    GameObject obj;
    obj.id = (int)gameObjects.size();
    
    if (meshID < 0 || meshID >= meshes.size()) {
        LOG_ERROR("Invalid MeshID: " + std::to_string(meshID));
        return;
    }

    obj.meshID = meshID; 

    if (meshID == 0) obj.name = "Cube " + std::to_string(obj.id);
    else if (meshID == 1) obj.name = "Sphere " + std::to_string(obj.id);
    else if (meshID == 2) obj.name = "Capsule " + std::to_string(obj.id);
    else if (meshID == 3) obj.name = "Plane " + std::to_string(obj.id);
    else obj.name = "Object " + std::to_string(obj.id);
    
    obj.model = glm::translate(glm::mat4(1.0f), position);
    obj.localModel = obj.model;
    obj.prevModel = obj.model;
    if (meshID >= 0 && meshID < static_cast<int>(meshes.size())) {
        obj.updateWorldAABB(meshes[meshID].getLocalAabbMin(), meshes[meshID].getLocalAabbMax());
    }
    if (obj.color == glm::vec4(0.0f)) // Only set default if not already set
        obj.color = glm::vec4(1.0f, 1.0f, 1.0f, 1.0f); 

    gameObjects.push_back(obj);
    selectedObjectIndex = static_cast<int>(gameObjects.size()) - 1;
    
    LOG_INFO("Spawned Object: " + obj.name);
}

void CogentEngine::updateSceneHierarchyAndAABBs() {
    // Propagate parent-child transforms (if parentId is a valid object index/ID) and update world AABBs
    auto findById = [&](int targetId) -> int {
        if (targetId < 0) return -1;
        for (size_t i = 0; i < gameObjects.size(); ++i) {
            if (gameObjects[i].id == targetId) return static_cast<int>(i);
        }
        return -1;
    };

    for (size_t i = 0; i < gameObjects.size(); ++i) {
        auto& obj = gameObjects[i];
        int pIdx = findById(obj.parentId);
        if (pIdx >= 0 && pIdx != static_cast<int>(i)) {
            obj.model = gameObjects[pIdx].model * obj.localModel;
        } else {
            obj.localModel = obj.model;
        }

        if (obj.meshID >= 0 && obj.meshID < static_cast<int>(meshes.size())) {
            obj.updateWorldAABB(meshes[obj.meshID].getLocalAabbMin(), meshes[obj.meshID].getLocalAabbMax());
        }
    }
}

void CogentEngine::applyDisplayMode(int mode) {
    if (!window) return;
    mode = std::clamp(mode, 0, 2);
    GLFWmonitor* monitor = glfwGetPrimaryMonitor();
    const GLFWvidmode* vidMode = monitor ? glfwGetVideoMode(monitor) : nullptr;
    if (!monitor || !vidMode) return;

    // Save windowed geometry before entering fullscreen
    if (currentDisplayMode == 0 && mode != 0) {
        glfwGetWindowPos(window, &windowedPosX, &windowedPosY);
        glfwGetWindowSize(window, &windowedWidth, &windowedHeight);
        if (windowedWidth < 640) windowedWidth = 1280;
        if (windowedHeight < 480) windowedHeight = 720;
    }

    if (mode == 0) {
        // Windowed mode (restores titlebar & previous size/position)
        glfwSetWindowMonitor(window, nullptr, windowedPosX, windowedPosY, windowedWidth, windowedHeight, 0);
        glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_TRUE);
        glfwSetWindowPos(window, windowedPosX, windowedPosY);
        glfwSetWindowSize(window, windowedWidth, windowedHeight);
    } else if (mode == 1) {
        // Borderless Fullscreen (instant alt-tab, zero monitor flicker)
        int mx = 0, my = 0;
        glfwGetMonitorPos(monitor, &mx, &my);
        glfwSetWindowMonitor(window, nullptr, mx, my, vidMode->width, vidMode->height, 0);
        glfwSetWindowAttrib(window, GLFW_DECORATED, GLFW_FALSE);
        glfwSetWindowPos(window, mx, my);
        glfwSetWindowSize(window, vidMode->width, vidMode->height);
    } else {
        // Exclusive Fullscreen
        glfwSetWindowMonitor(window, monitor, 0, 0, vidMode->width, vidMode->height, vidMode->refreshRate);
    }

    currentDisplayMode = mode;
    editorUI.settings.displayMode = mode;
    editorUI.settings.fullscreen = (mode != 0);
    framebufferResized = true;
    LOG_INFO("Display mode changed to: " + std::string(mode == 0 ? "Windowed" : (mode == 1 ? "Borderless Fullscreen" : "Exclusive Fullscreen")));
}

void CogentEngine::applySceneTemplate(int templateId) {
    gameObjects.clear();
    playVelZ.clear();

    auto makeGround = [&](glm::vec4 col, float scaleXY) {
        spawnObject(3, glm::vec3(0.0f, 0.0f, 0.0f));
        auto& g = gameObjects.back();
        g.name = "Ground Plane";
        g.color = col;
        g.roughness = 0.82f;
        g.metallic = 0.05f;
        g.model = glm::scale(g.model, glm::vec3(scaleXY, scaleXY, 1.0f));
        g.localModel = g.model;
        g.prevModel = g.model;
    };

    if (templateId == 0) {
        // First Person Arena
        projectMode = ProjectMode::MODE_3D;
        mainCamera.isOrthographic = false;
        mainCamera.position = glm::vec3(0.0f, -8.5f, 2.2f);
        mainCamera.yaw = 90.0f; mainCamera.pitch = -10.0f;
        mainCamera.processMouseMovement(0.0f, 0.0f);
        makeGround(glm::vec4(0.20f, 0.22f, 0.26f, 1.0f), 4.0f);
        for (int i = -1; i <= 1; ++i) {
            spawnObject(0, glm::vec3(i * 3.0f, 2.5f, 1.0f));
            auto& p = gameObjects.back();
            p.name = "Cover Pillar " + std::to_string(i + 2);
            p.color = glm::vec4(0.32f, 0.34f, 0.38f, 1.0f);
            p.roughness = 0.55f; p.metallic = 0.25f;
            p.model = glm::scale(p.model, glm::vec3(1.0f, 1.0f, 2.0f));
            p.localModel = p.model; p.prevModel = p.model;
        }
        spawnObject(1, glm::vec3(0.0f, 0.0f, 1.8f));
        auto& l = gameObjects.back();
        l.name = "Arena Key Light"; l.color = glm::vec4(1.0f, 0.88f, 0.65f, 1.0f);
        l.emissive = 3.0f; l.isLight = true; l.lightColor = glm::vec3(1.0f, 0.88f, 0.65f);
        l.lightIntensity = 12.0f; l.lightRange = 14.0f;
        l.model = glm::scale(l.model, glm::vec3(0.24f)); l.localModel = l.model; l.prevModel = l.model;
    } else if (templateId == 1) {
        // Third Person Showcase (Capsule character + gold orb + floor)
        projectMode = ProjectMode::MODE_3D;
        mainCamera.isOrthographic = false;
        mainCamera.position = glm::vec3(0.0f, -6.5f, 3.8f);
        mainCamera.yaw = 90.0f; mainCamera.pitch = -24.0f;
        mainCamera.processMouseMovement(0.0f, 0.0f);
        makeGround(glm::vec4(0.24f, 0.26f, 0.30f, 1.0f), 3.5f);
        spawnObject(2, glm::vec3(0.0f, 0.0f, 1.0f));
        auto& ch = gameObjects.back();
        ch.name = "PlayerCharacter"; ch.color = glm::vec4(0.84f, 0.68f, 0.24f, 1.0f);
        ch.metallic = 0.65f; ch.roughness = 0.28f;
        spawnObject(0, glm::vec3(2.2f, 1.2f, 0.5f));
        gameObjects.back().name = "Interactive Crate"; gameObjects.back().color = glm::vec4(0.75f, 0.22f, 0.20f, 1.0f);
        spawnObject(1, glm::vec3(-2.4f, 1.8f, 2.2f));
        auto& pl = gameObjects.back();
        pl.name = "Rim Point Light"; pl.color = glm::vec4(0.35f, 0.60f, 1.0f, 1.0f);
        pl.emissive = 2.6f; pl.isLight = true; pl.lightColor = glm::vec3(0.35f, 0.60f, 1.0f);
        pl.lightIntensity = 8.0f; pl.lightRange = 12.0f;
        pl.model = glm::scale(pl.model, glm::vec3(0.2f)); pl.localModel = pl.model; pl.prevModel = pl.model;
    } else if (templateId == 2) {
        // Isometric RPG Courtyard
        projectMode = ProjectMode::MODE_3D;
        mainCamera.isOrthographic = false;
        mainCamera.position = glm::vec3(-6.5f, -6.5f, 7.5f);
        mainCamera.yaw = 45.0f; mainCamera.pitch = -40.0f;
        mainCamera.processMouseMovement(0.0f, 0.0f);
        makeGround(glm::vec4(0.22f, 0.25f, 0.24f, 1.0f), 3.5f);
        spawnObject(2, glm::vec3(0.0f, 0.0f, 1.0f));
        gameObjects.back().name = "HeroPawn"; gameObjects.back().color = glm::vec4(0.28f, 0.58f, 0.88f, 1.0f);
        for (int i = 0; i < 4; ++i) {
            float ang = i * 1.5707f + 0.78f;
            spawnObject(0, glm::vec3(std::cos(ang) * 2.8f, std::sin(ang) * 2.8f, 0.6f));
            gameObjects.back().name = "Stone Ruin " + std::to_string(i + 1);
            gameObjects.back().color = glm::vec4(0.45f, 0.44f, 0.42f, 1.0f);
            gameObjects.back().roughness = 0.85f;
        }
    } else if (templateId == 3) {
        // Blank Studio Scene
        projectMode = ProjectMode::MODE_3D;
        mainCamera.isOrthographic = false;
        mainCamera.position = glm::vec3(0.0f, -6.5f, 3.8f);
        mainCamera.yaw = 90.0f; mainCamera.pitch = -26.0f;
        mainCamera.processMouseMovement(0.0f, 0.0f);
        makeGround(glm::vec4(0.22f, 0.24f, 0.28f, 1.0f), 3.0f);
    } else if (templateId == 4) {
        // PBR Material Showcase Lab (5 spheres across metallic/roughness spectrum)
        projectMode = ProjectMode::MODE_3D;
        mainCamera.isOrthographic = false;
        mainCamera.position = glm::vec3(0.0f, -7.2f, 3.2f);
        mainCamera.yaw = 90.0f; mainCamera.pitch = -20.0f;
        mainCamera.processMouseMovement(0.0f, 0.0f);
        makeGround(glm::vec4(0.18f, 0.20f, 0.23f, 1.0f), 4.0f);
        const glm::vec4 cols[5] = {
            {0.92f, 0.74f, 0.30f, 1.0f}, {0.82f, 0.84f, 0.88f, 1.0f},
            {0.82f, 0.16f, 0.16f, 1.0f}, {0.20f, 0.56f, 0.88f, 1.0f}, {0.18f, 0.72f, 0.48f, 1.0f}
        };
        const char* names[5] = { "Gold Mirror", "Brushed Steel", "Crimson Ceramic", "Cobalt Satin", "Emerald Matte" };
        const float metals[5] = { 0.95f, 0.85f, 0.10f, 0.35f, 0.05f };
        const float roughs[5] = { 0.12f, 0.28f, 0.22f, 0.45f, 0.78f };
        for (int i = 0; i < 5; ++i) {
            spawnObject(1, glm::vec3((i - 2) * 1.55f, 0.0f, 0.55f));
            auto& s = gameObjects.back();
            s.name = names[i]; s.color = cols[i]; s.metallic = metals[i]; s.roughness = roughs[i];
            s.model = glm::scale(s.model, glm::vec3(0.55f)); s.localModel = s.model; s.prevModel = s.model;
        }
    } else {
        // 2D Orthographic Stage
        projectMode = ProjectMode::MODE_2D;
        mainCamera.set2DMode();
        spawnObject(0, glm::vec3(0.0f, 0.0f, 0.0f));
        gameObjects.back().name = "Player Sprite 2D";
        gameObjects.back().color = glm::vec4(0.84f, 0.68f, 0.24f, 1.0f);
        spawnObject(0, glm::vec3(0.0f, 0.0f, -2.0f));
        auto& pf = gameObjects.back();
        pf.name = "Platform 2D"; pf.color = glm::vec4(0.28f, 0.31f, 0.36f, 1.0f);
        pf.model = glm::scale(pf.model, glm::vec3(10.0f, 1.0f, 0.8f)); pf.localModel = pf.model; pf.prevModel = pf.model;
    }

    selectedObjectIndex = (gameObjects.size() > 1) ? 1 : (gameObjects.empty() ? -1 : 0);
    if (selectedObjectIndex >= 0) {
        selectedObject = gameObjects[selectedObjectIndex].getPushConstant();
    }
    updateSceneHierarchyAndAABBs();
    LOG_INFO("Loaded scene template ID: " + std::to_string(templateId));
}

void CogentEngine::mainLoop() {
    while (!glfwWindowShouldClose(window)) {
        float currentFrame = static_cast<float>(glfwGetTime());
        deltaTime = currentFrame - lastFrame;
        lastFrame = currentFrame;

        // Live EngineSettings synchronization (Camera, UI Scale, HDR, Fullscreen, VSync, Templates)
        auto& cfg = editorUI.settings;
        mainCamera.movementSpeed    = cfg.cameraSpeed;
        mainCamera.mouseSensitivity = cfg.mouseSensitivity;
        mainCamera.fovDegrees       = cfg.cameraFov;
        mainCamera.invertMouseY     = cfg.invertMouseY;
        if (ImGui::GetCurrentContext()) {
            ImGui::GetIO().FontGlobalScale = cfg.uiFontScale;
        }
        if (hdrPipeline) {
            hdrPipeline->setExposure(cfg.exposure);
            hdrPipeline->setBloomEnabled(cfg.enableBloom);
        }
        if (cfg.pendingDisplayUpdate) {
            cfg.pendingDisplayUpdate = false;
            applyDisplayMode(cfg.displayMode);
        }
        if (cfg.pendingSwapchainUpdate) {
            cfg.pendingSwapchainUpdate = false;
            framebufferResized = true;
        }
        if (cfg.pendingTemplateLoad >= 0) {
            int tpl = cfg.pendingTemplateLoad;
            cfg.pendingTemplateLoad = -1;
            applySceneTemplate(tpl);
        }

        // F11 shortcut toggles Borderless Fullscreen <-> Windowed anywhere!
        bool f11Now = (glfwGetKey(window, GLFW_KEY_F11) == GLFW_PRESS);
        if (f11Now && !prevF11Pressed) {
            applyDisplayMode(currentDisplayMode == 0 ? 1 : 0);
        }
        prevF11Pressed = f11Now;

        // Update Streamer
        glm::vec3 camPos = mainCamera.position; 
        streamer->update(camPos, deltaTime);

        // Update previous models for motion vectors
        for (auto& obj : gameObjects) {
            obj.prevModel = obj.model;
        }

        // Animate / Physics Simulation ONLY when PLAY mode is active (so Edit mode Gizmo dragging is NEVER overwritten!)
        if (currentState == AppState::EDITOR && editorUI.isPlaying && !gameObjects.empty()) {
            if (playVelZ.size() != gameObjects.size()) playVelZ.assign(gameObjects.size(), 0.0f);

            // Rotate Center Cube gently in-place during PLAY mode
            if (gameObjects.size() > 1 && gameObjects[1].meshID == 0) {
                gameObjects[1].model = glm::rotate(gameObjects[1].model, deltaTime * 0.6f, glm::vec3(0.0f, 0.0f, 1.0f));
                gameObjects[1].localModel = gameObjects[1].model;
            }
            // Orbiting Light (Index 3)
            if (gameObjects.size() > 3 && gameObjects[3].isLight) {
                float radius = 2.4f;
                float speed = 1.2f;
                float angle = currentFrame * speed;
                float x = std::cos(angle) * radius;
                float y = std::sin(angle) * radius;
                gameObjects[3].model = glm::translate(glm::mat4(1.0f), glm::vec3(x, y, 1.3f));
                gameObjects[3].model = glm::scale(gameObjects[3].model, glm::vec3(0.22f));
                gameObjects[3].localModel = gameObjects[3].model;
            }
            // Live Physics Gravity & Floor Bounce when enabled in Engine Settings -> Physics!
            if (cfg.enablePhysicsInPlay && deltaTime > 0.0f && deltaTime < 0.1f) {
                for (size_t i = 1; i < gameObjects.size(); ++i) {
                    auto& o = gameObjects[i];
                    if (o.isLight || o.meshID == 3) continue; // Keep lights & ground plane static
                    float minZ = (o.meshID == 2) ? 1.0f : 0.5f;
                    if (o.model[3].z > minZ + 0.002f || std::abs(playVelZ[i]) > 0.02f) {
                        playVelZ[i] += cfg.gravity[2] * deltaTime;
                        o.model[3].z += playVelZ[i] * deltaTime;
                        if (o.model[3].z <= minZ) {
                            o.model[3].z = minZ;
                            playVelZ[i] = -playVelZ[i] * cfg.defaultRestitution;
                            if (std::abs(playVelZ[i]) < 0.25f) playVelZ[i] = 0.0f;
                        }
                        o.localModel = o.model;
                    }
                }
            }
        } else {
            playVelZ.clear();
        }

        glfwPollEvents();

        if (currentState != AppState::EDITOR) {
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
            showCursor = true;
        }
        else {
            // [New] Editor Mode: Always show cursor, allow movement
            showCursor = true;
            glfwSetInputMode(window, GLFW_CURSOR, GLFW_CURSOR_NORMAL);
            
            // [OLD BUG] Required BOTH isSceneViewFocused (false on RMB click!) AND RMB held, completely blocking WASD/Arrows!
            // if (editorUI.isSceneViewFocused || !ImGui::GetIO().WantCaptureKeyboard) {
            //     if (glfwGetMouseButton(window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) {
            //         mainCamera.processKeyboard(window, deltaTime);
            //     }
            // }
            // Allow WASD / Arrow keys / Q / E / Shift whenever Scene View is hovered OR focused (and not typing text!)
            if (!ImGui::GetIO().WantTextInput && (editorUI.isSceneViewFocused || editorUI.isSceneViewHovered || !ImGui::GetIO().WantCaptureKeyboard)) {
                mainCamera.processKeyboard(window, deltaTime);
            }
        }

        AppState previousState = currentState;
        int prevSelectedIndex = selectedObjectIndex;
        if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size())) {
            selectedObject = gameObjects[selectedObjectIndex].getPushConstant();
        } else {
            selectedObject.id = -1;
        }

        editorUI.visibleObjectCount = visibleObjects.size();
        editorUI.Update(currentState, projectMode, showCursor, deltaTime, mainCamera, selectedObject, gameObjects, selectedObjectIndex, sceneDescriptorSet, [&](int meshID) {
            spawnObject(meshID, mainCamera.position + mainCamera.front * 5.0f); 
        }, &renderingViewportSize, { (float)swapchainExtent.width, (float)swapchainExtent.height });

        // Transition Logic from PROJECT_MENU -> EDITOR
        if (previousState == AppState::PROJECT_MENU && currentState == AppState::EDITOR) {
            if (projectMode == ProjectMode::MODE_2D) {
                mainCamera.set2DMode();
            }
        }

        // [OLD BUG] Per-frame LOG_INFO spam caused massive disk I/O stalls:
        // LOG_INFO("MainLoop: EditorUI::Update returned");

        // [FIX] Only write back inspector/gizmo edits when selection stayed on the same object!
        // [OLD BUG] Previously overwrote newly-clicked object's transform with the previous object's selectedObject!
        if (currentState == AppState::EDITOR && selectedObjectIndex != -1 && selectedObjectIndex == prevSelectedIndex) {
            if (selectedObjectIndex >= 0 && selectedObjectIndex < static_cast<int>(gameObjects.size())) {
                 auto& sel = gameObjects[selectedObjectIndex];
                 if (sel.parentId >= 0) {
                     // Convert edited world matrix back to parent-local space
                     for (const auto& p : gameObjects) {
                         if (p.id == sel.parentId) {
                             sel.localModel = glm::inverse(p.model) * selectedObject.model;
                             break;
                         }
                     }
                 } else {
                     sel.localModel = selectedObject.model;
                 }
                 sel.model = selectedObject.model;
                 sel.color = selectedObject.color;
                 sel.metallic = selectedObject.metallic;
                 sel.roughness = selectedObject.roughness;
                 sel.emissive = selectedObject.emissive;
            }
        }

        // [OLD BUG] Called updateUniformBuffer() BEFORE waiting on inFlightFences[currentFrame] in drawFrame()!
        // Now updateUniformBuffer(currentFrame) is called inside drawFrame() right after vkWaitForFences so CPU never races GPU.
        // if (currentState == AppState::EDITOR) {
        //     updateUniformBuffer();
        // }

        // LOG_INFO("MainLoop: Calling drawFrame");
        drawFrame();
        // Enforce optional Max FPS cap from Engine Settings -> Graphics
        if (cfg.maxFps > 0) {
            double targetSec = 1.0 / static_cast<double>(cfg.maxFps);
            double elapsed = glfwGetTime() - static_cast<double>(currentFrame);
            if (elapsed < targetSec) {
                auto sleepMs = static_cast<long long>((targetSec - elapsed) * 1000.0);
                if (sleepMs > 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs));
                }
            }
        }
        // LOG_INFO("MainLoop: drawFrame returned");
    } // End of main loop
    vkDeviceWaitIdle(graphicsDevice.getDevice());
}

void CogentEngine::cleanup() {
    LOG_INFO("Cleaning up resources...");
    VkDevice dev = graphicsDevice.getDevice();
    if (dev != VK_NULL_HANDLE) {
        vkDeviceWaitIdle(dev);
    }
    
    // [NEW] Shutdown Job System
    Cogent::Threading::JobSystem::Get().Shutdown();

    // [FIX] Shut down EditorUI ONCE before destroying Vulkan device/surface (and unregister Logger callback!)
    // [OLD BUG] Previously called ImGui_ImplVulkan_Shutdown/DestroyContext/vkDestroyDescriptorPool(uninitialized imguiPool)
    // AND THEN called editorUI.Cleanup() which repeated all 4 calls -> guaranteed 0xc0000005 double-free crash!
    // Also destroyed VkDevice BEFORE member destructors (hdrPipeline, ssao, screenSpaceShadows, taaPass, gBuffer, shaderSystem) ran!
    if (dev != VK_NULL_HANDLE) {
        editorUI.Cleanup(dev);
    }

    // Destroy RenderGraph and all GPU subsystems BEFORE vkDestroyDevice / vmaDestroyAllocator
    renderGraph.reset();
    taaPass.reset();
    screenSpaceShadows.reset();
    shadowPass.reset();
    visibilitySystem.reset();
    ssao.reset();
    deferredLightingPass.reset();
    lightCulling.reset();
    hdrPipeline.reset();
    shaderSystem.reset();
    streamer.reset();

    gBuffer.cleanup();

    for (auto& m : meshes) {
        m.cleanup(dev);
    }
    meshes.clear();
    whiteTexture.cleanup(dev);

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (imageAvailableSemaphores[i] != VK_NULL_HANDLE) vkDestroySemaphore(dev, imageAvailableSemaphores[i], nullptr);
        if (inFlightFences[i] != VK_NULL_HANDLE) vkDestroyFence(dev, inFlightFences[i], nullptr);
    }
    for (auto sem : renderFinishedSemaphores) {
        if (sem != VK_NULL_HANDLE) vkDestroySemaphore(dev, sem, nullptr);
    }
    renderFinishedSemaphores.clear();

    if (textureSampler != VK_NULL_HANDLE) vkDestroySampler(dev, textureSampler, nullptr);
    for (auto framebuffer : swapchainFramebuffers) {
        vkDestroyFramebuffer(dev, framebuffer, nullptr);
    }
    swapchainFramebuffers.clear();
    if (lightingRenderPass != VK_NULL_HANDLE) {
        vkDestroyRenderPass(dev, lightingRenderPass, nullptr);
        lightingRenderPass = VK_NULL_HANDLE;
    }

    for (auto imageView : swapchainImageViews) {
        vkDestroyImageView(dev, imageView, nullptr);
    }
    swapchainImageViews.clear();
    if (swapchain != VK_NULL_HANDLE) vkDestroySwapchainKHR(dev, swapchain, nullptr);

    rayTracer.cleanup(dev);
    myModel.cleanup(dev);

    gBufferPipeline.cleanup(dev);
    gridPipeline.cleanup(dev);
    
    if (pipelineCache) {
        pipelineCache->cleanup();
        pipelineCache.reset();
    }

    if (descriptorPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, descriptorPool, nullptr);
    if (descriptorSetLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, descriptorSetLayout, nullptr);
    if (textureDescriptorPool != VK_NULL_HANDLE) vkDestroyDescriptorPool(dev, textureDescriptorPool, nullptr);
    if (textureDescriptorLayout != VK_NULL_HANDLE) vkDestroyDescriptorSetLayout(dev, textureDescriptorLayout, nullptr);
    myTexture.cleanup(dev);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (uniformBuffers[i] != VK_NULL_HANDLE) vkDestroyBuffer(dev, uniformBuffers[i], nullptr);
        if (uniformBuffersMemory[i] != VK_NULL_HANDLE) vkFreeMemory(dev, uniformBuffersMemory[i], nullptr);
    }

    // [OLD BUG] Destroyed surface before ImGui shutdown, double-destroyed ImGui, and destroyed uninitialized imguiPool:
    // vkDestroySurfaceKHR(graphicsDevice.getInstance(), surface, nullptr);
    // ImGui_ImplVulkan_Shutdown();
    // ImGui_ImplGlfw_Shutdown();
    // ImGui::DestroyContext();
    // vkDestroyDescriptorPool(graphicsDevice.getDevice(), imguiPool, nullptr);
    // editorUI.Cleanup(graphicsDevice.getDevice());

    if (surface != VK_NULL_HANDLE && graphicsDevice.getInstance() != VK_NULL_HANDLE) {
        vkDestroySurfaceKHR(graphicsDevice.getInstance(), surface, nullptr);
        surface = VK_NULL_HANDLE;
    }

    graphicsDevice.cleanup();

    if (window) {
        glfwDestroyWindow(window);
        window = nullptr;
    }
    glfwTerminate();
}



// Implementations of Core Helpers
// Core Helpers Removed (Moved to GraphicsDevice)

void CogentEngine::createCommandBuffer() {
    // [OLD BUG] Allocated only 1 command buffer (no CPU-GPU frame overlap):
    // allocInfo.commandBufferCount = 1;
    // vkAllocateCommandBuffers(graphicsDevice.getDevice(), &allocInfo, &commandBuffer);
    VkCommandBufferAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
    allocInfo.commandPool = graphicsDevice.getCommandPool();
    allocInfo.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocInfo.commandBufferCount = MAX_FRAMES_IN_FLIGHT;

    if (vkAllocateCommandBuffers(graphicsDevice.getDevice(), &allocInfo, commandBuffers.data()) != VK_SUCCESS) {
        throw std::runtime_error("Gagal mengalokasikan Command Buffers!");
    }
}

void CogentEngine::createSyncObjects() {
    VkSemaphoreCreateInfo semaphoreInfo{};
    semaphoreInfo.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;

    VkFenceCreateInfo fenceInfo{};
    fenceInfo.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fenceInfo.flags = VK_FENCE_CREATE_SIGNALED_BIT;

    // [OLD BUG] Created only MAX_FRAMES_IN_FLIGHT renderFinishedSemaphores; now created per swapchain image in createSwapchain():
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        if (vkCreateSemaphore(graphicsDevice.getDevice(), &semaphoreInfo, nullptr, &imageAvailableSemaphores[i]) != VK_SUCCESS ||
            vkCreateFence(graphicsDevice.getDevice(), &fenceInfo, nullptr, &inFlightFences[i]) != VK_SUCCESS) {
            throw std::runtime_error("Gagal membuat objek sinkronisasi!");
        }
    }
}

void CogentEngine::createSwapchain() {
    VkSurfaceCapabilitiesKHR capabilities;
    vkGetPhysicalDeviceSurfaceCapabilitiesKHR(graphicsDevice.getPhysicalDevice(), surface, &capabilities);

    uint32_t formatCount;
    vkGetPhysicalDeviceSurfaceFormatsKHR(graphicsDevice.getPhysicalDevice(), surface, &formatCount, nullptr);
    std::vector<VkSurfaceFormatKHR> formats(formatCount);
    vkGetPhysicalDeviceSurfaceFormatsKHR(graphicsDevice.getPhysicalDevice(), surface, &formatCount, formats.data());
    
    VkSurfaceFormatKHR surfaceFormat = formats[0];
    for (const auto& availableFormat : formats) {
        if (availableFormat.format == VK_FORMAT_B8G8R8A8_SRGB && availableFormat.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            surfaceFormat = availableFormat;
            break;
        }
    }

    // [OLD BUG] Hardcoded VK_PRESENT_MODE_FIFO_KHR so VSync setting had no effect:
    // VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR; 
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    if (!editorUI.settings.vsync) {
        uint32_t pmCount = 0;
        vkGetPhysicalDeviceSurfacePresentModesKHR(graphicsDevice.getPhysicalDevice(), surface, &pmCount, nullptr);
        std::vector<VkPresentModeKHR> modes(pmCount);
        if (pmCount > 0) {
            vkGetPhysicalDeviceSurfacePresentModesKHR(graphicsDevice.getPhysicalDevice(), surface, &pmCount, modes.data());
            for (auto m : modes) {
                if (m == VK_PRESENT_MODE_MAILBOX_KHR) { presentMode = m; break; }
            }
            if (presentMode == VK_PRESENT_MODE_FIFO_KHR) {
                for (auto m : modes) {
                    if (m == VK_PRESENT_MODE_IMMEDIATE_KHR) { presentMode = m; break; }
                }
            }
        }
    }

    VkExtent2D extent;
    if (capabilities.currentExtent.width != UINT32_MAX) {
        extent = capabilities.currentExtent;
    } else {
        extent = {WIDTH, HEIGHT};
    }

    uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) {
        imageCount = capabilities.maxImageCount;
    }

    VkSwapchainCreateInfoKHR createInfo{};
    createInfo.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    createInfo.surface = surface;
    createInfo.minImageCount = imageCount;
    createInfo.imageFormat = surfaceFormat.format;
    createInfo.imageColorSpace = surfaceFormat.colorSpace;
    createInfo.imageExtent = extent;
    createInfo.imageArrayLayers = 1;
    createInfo.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; 

    QueueFamilyIndices indices = GraphicsDevice::findQueueFamilies(graphicsDevice.getPhysicalDevice(), surface);
    uint32_t queueFamilyIndices[] = {indices.graphicsFamily.value(), indices.graphicsFamily.value()}; 

    createInfo.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    createInfo.preTransform = capabilities.currentTransform;
    createInfo.compositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    createInfo.presentMode = presentMode;
    createInfo.clipped = VK_TRUE;
    createInfo.oldSwapchain = VK_NULL_HANDLE;

    if (vkCreateSwapchainKHR(graphicsDevice.getDevice(), &createInfo, nullptr, &swapchain) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat swapchain!");
    }

    vkGetSwapchainImagesKHR(graphicsDevice.getDevice(), swapchain, &imageCount, nullptr);
    swapchainImages.resize(imageCount);
    vkGetSwapchainImagesKHR(graphicsDevice.getDevice(), swapchain, &imageCount, swapchainImages.data());
    imagesInFlight.assign(imageCount, VK_NULL_HANDLE);

    // Create 1 renderFinishedSemaphore per swapchain image (eliminates VUID-vkQueueSubmit-pSignalSemaphores-00067)
    for (auto sem : renderFinishedSemaphores) {
        if (sem != VK_NULL_HANDLE) vkDestroySemaphore(graphicsDevice.getDevice(), sem, nullptr);
    }
    renderFinishedSemaphores.resize(imageCount, VK_NULL_HANDLE);
    VkSemaphoreCreateInfo semInfo{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    for (uint32_t i = 0; i < imageCount; ++i) {
        if (vkCreateSemaphore(graphicsDevice.getDevice(), &semInfo, nullptr, &renderFinishedSemaphores[i]) != VK_SUCCESS) {
            throw std::runtime_error("Failed to create per-swapchain renderFinishedSemaphore!");
        }
    }

    swapchainImageFormat = surfaceFormat.format;
    swapchainExtent = extent;
}

void CogentEngine::createSwapchainImageViews() {
    swapchainImageViews.resize(swapchainImages.size());

    for (size_t i = 0; i < swapchainImages.size(); i++) {
        VkImageViewCreateInfo createInfo{};
        createInfo.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        createInfo.image = swapchainImages[i];
        createInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
        createInfo.format = swapchainImageFormat;
        createInfo.components.r = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.g = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.b = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.components.a = VK_COMPONENT_SWIZZLE_IDENTITY;
        createInfo.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        createInfo.subresourceRange.baseMipLevel = 0;
        createInfo.subresourceRange.levelCount = 1;
        createInfo.subresourceRange.baseArrayLayer = 0;
        createInfo.subresourceRange.layerCount = 1;

    if (vkCreateImageView(graphicsDevice.getDevice(), &createInfo, nullptr, &swapchainImageViews[i]) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat image views swapchain!");
    }
}
} // End of createSwapchainImageViews

void CogentEngine::recreateSwapchain() {
    int width = 0, height = 0;
    glfwGetFramebufferSize(window, &width, &height);
    while (width == 0 || height == 0) {
        glfwGetFramebufferSize(window, &width, &height);
        glfwWaitEvents();
    }

    VkDevice dev = graphicsDevice.getDevice();
    vkDeviceWaitIdle(dev);

    // [FIX] Free previous ImGui scene descriptor set before destroying old tonemappedView (fixes descriptor leak!)
    if (sceneDescriptorSet != VK_NULL_HANDLE) {
        ImGui_ImplVulkan_RemoveTexture(sceneDescriptorSet);
        sceneDescriptorSet = VK_NULL_HANDLE;
    }

    for (auto framebuffer : swapchainFramebuffers) {
        vkDestroyFramebuffer(dev, framebuffer, nullptr);
    }
    swapchainFramebuffers.clear();
    for (auto imageView : swapchainImageViews) {
        vkDestroyImageView(dev, imageView, nullptr);
    }
    swapchainImageViews.clear();
    if (swapchain != VK_NULL_HANDLE) {
        vkDestroySwapchainKHR(dev, swapchain, nullptr);
        swapchain = VK_NULL_HANDLE;
    }

    createSwapchain();
    createSwapchainImageViews();
    createSwapchainFramebuffers();

    // [OLD BUG] Only resized gBuffer — left hdrPipeline, ssao, taaPass, lightCulling, screenSpaceShadows,
    // deferredLightingPass, and renderGraph referencing old extents and DESTROYED GBuffer image views!
    // gBuffer.resize(swapchainExtent.width, swapchainExtent.height);
    // sceneDescriptorSet = ImGui_ImplVulkan_AddTexture(textureSampler, hdrPipeline->getTonemappedView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);

    gBuffer.resize(swapchainExtent.width, swapchainExtent.height);

    if (hdrPipeline) {
        hdrPipeline->resize(swapchainExtent);
    }
    if (lightCulling) {
        lightCulling->resize(swapchainExtent);
    }
    if (ssao) {
        ssao->resize(swapchainExtent);
        ssao->updateDescriptorSets(gBuffer.getPositionImageView(), gBuffer.getNormalImageView(), uniformBuffers[0], uniformBuffers[1]);
    }
    if (screenSpaceShadows) {
        screenSpaceShadows.reset();
        screenSpaceShadows = std::make_unique<ScreenSpaceShadows>(graphicsDevice, swapchainExtent);
        screenSpaceShadows->updateDescriptorSets(gBuffer.getDepthImageView(), textureSampler, uniformBuffers[0]);
    }
    if (deferredLightingPass && hdrPipeline && lightCulling && ssao && screenSpaceShadows && shadowPass) {
        deferredLightingPass.reset();
        deferredLightingPass = std::make_unique<DeferredLightingPass>(graphicsDevice, hdrPipeline->getHDRRenderPass(), swapchainExtent);
        deferredLightingPass->init(descriptorSetLayout, lightCulling->getDescriptorSetLayout());
        deferredLightingPass->updateDescriptorSets(
            gBuffer,
            ssao->getSSAOOutputView(),
            screenSpaceShadows->getOutputView(),
            shadowPass->getShadowImageView(),
            shadowPass->getSampler(),
            shadowPass->getShadowUBO(0),
            shadowPass->getShadowUBO(1)
        );
    }
    if (taaPass && hdrPipeline) {
        taaPass->resize(swapchainExtent);
        taaPass->updateDescriptorSets(hdrPipeline->getHDRView(), gBuffer.getVelocityImageView(), gBuffer.getDepthImageView());
    }

    // Rebuild RenderGraph with newly recreated VkImage / VkImageView handles
    buildRenderGraph();

    if (hdrPipeline) {
        sceneDescriptorSet = ImGui_ImplVulkan_AddTexture(textureSampler, hdrPipeline->getTonemappedView(), VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    }
}

void CogentEngine::createLightingRenderPass() {
    VkAttachmentDescription colorAttachment{};
    colorAttachment.format = swapchainImageFormat;
    colorAttachment.samples = VK_SAMPLE_COUNT_1_BIT;
    colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    colorAttachment.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
    colorAttachment.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
    colorAttachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    colorAttachment.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;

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

    if (vkCreateRenderPass(graphicsDevice.getDevice(), &renderPassInfo, nullptr, &lightingRenderPass) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat Lighting Render Pass!");
    }
}

void CogentEngine::createSwapchainFramebuffers() {
    swapchainFramebuffers.resize(swapchainImageViews.size());

    for (size_t i = 0; i < swapchainImageViews.size(); i++) {
        VkImageView attachments[] = { swapchainImageViews[i] };

        VkFramebufferCreateInfo framebufferInfo{};
        framebufferInfo.sType = VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO;
        framebufferInfo.renderPass = lightingRenderPass;
        framebufferInfo.attachmentCount = 1;
        framebufferInfo.pAttachments = attachments;
        framebufferInfo.width = swapchainExtent.width;
        framebufferInfo.height = swapchainExtent.height;
        framebufferInfo.layers = 1;

        if (vkCreateFramebuffer(graphicsDevice.getDevice(), &framebufferInfo, nullptr, &swapchainFramebuffers[i]) != VK_SUCCESS) {
            throw std::runtime_error("Gagal membuat Swapchain Framebuffer!");
        }
    }
}

void CogentEngine::createTextureSampler() {
    VkSamplerCreateInfo samplerInfo{};
    samplerInfo.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    samplerInfo.magFilter = VK_FILTER_LINEAR;
    samplerInfo.minFilter = VK_FILTER_LINEAR;
    samplerInfo.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    samplerInfo.anisotropyEnable = VK_FALSE;
    samplerInfo.maxAnisotropy = 1.0f;
    samplerInfo.borderColor = VK_BORDER_COLOR_INT_OPAQUE_BLACK;
    samplerInfo.unnormalizedCoordinates = VK_FALSE;
    samplerInfo.compareEnable = VK_FALSE;
    samplerInfo.compareOp = VK_COMPARE_OP_ALWAYS;
    samplerInfo.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;

    if (vkCreateSampler(graphicsDevice.getDevice(), &samplerInfo, nullptr, &textureSampler) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat Texture Sampler!");
    }
}

// createLightingDescriptors REMOVED (Handled by DeferredLightingPass)

void CogentEngine::createDescriptorSetLayout() {
    VkDescriptorSetLayoutBinding uboLayoutBinding{};
    uboLayoutBinding.binding = 0;
    uboLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    uboLayoutBinding.descriptorCount = 1;
    // [OLD BUG] Only set VERTEX_BIT, causing Vulkan validation error when DeferredLightingPass (FRAGMENT) reads CameraUBO:
    // uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT; 
    uboLayoutBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT;
    uboLayoutBinding.pImmutableSamplers = nullptr;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &uboLayoutBinding;

    if (vkCreateDescriptorSetLayout(graphicsDevice.getDevice(), &layoutInfo, nullptr, &descriptorSetLayout) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat descriptor set layout!");
    }
}

void CogentEngine::createUniformBuffer() {
    VkDeviceSize bufferSize = sizeof(CameraUBO);
    // [OLD BUG] Created only 1 uniformBuffer shared across frames:
    // createBuffer(bufferSize, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, ..., uniformBuffer, uniformBufferMemory);
    // vkMapMemory(graphicsDevice.getDevice(), uniformBufferMemory, 0, bufferSize, 0, &uniformBufferMapped);
    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        createBuffer(bufferSize, 
                     VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT, 
                     VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 
                     uniformBuffers[i], uniformBuffersMemory[i]);
        vkMapMemory(graphicsDevice.getDevice(), uniformBuffersMemory[i], 0, bufferSize, 0, &uniformBuffersMapped[i]);
    }
}

void CogentEngine::createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags properties, VkBuffer& buffer, VkDeviceMemory& bufferMemory) {
    VkBufferCreateInfo bufferInfo{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    bufferInfo.size = size;
    bufferInfo.usage = usage;
    bufferInfo.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    vkCreateBuffer(graphicsDevice.getDevice(), &bufferInfo, nullptr, &buffer);

    VkMemoryRequirements memRequirements;
    vkGetBufferMemoryRequirements(graphicsDevice.getDevice(), buffer, &memRequirements);

    VkMemoryAllocateInfo allocInfo{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
    allocInfo.allocationSize = memRequirements.size;
    
    // We assume findMemoryType is available as a helper or logic from VulkanUtils/Model
    // For now, implementing simple search here to be self-contained in Engine file
    VkPhysicalDeviceMemoryProperties memProperties;
    vkGetPhysicalDeviceMemoryProperties(graphicsDevice.getPhysicalDevice(), &memProperties);

    uint32_t typeIndex = -1;
    for (uint32_t i = 0; i < memProperties.memoryTypeCount; i++) {
        if ((memRequirements.memoryTypeBits & (1 << i)) && 
            (memProperties.memoryTypes[i].propertyFlags & properties) == properties) {
            typeIndex = i;
            break;
        }
    }
    if (typeIndex == -1) throw std::runtime_error("Failed to find suitable memory type!");
    
    allocInfo.memoryTypeIndex = typeIndex;

    vkAllocateMemory(graphicsDevice.getDevice(), &allocInfo, nullptr, &bufferMemory);
    vkBindBufferMemory(graphicsDevice.getDevice(), buffer, bufferMemory, 0);
}

void CogentEngine::createDescriptorPool() {
    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
    // [OLD BUG] descriptorCount=1, maxSets=1 (only 1 frame-in-flight):
    // poolSize.descriptorCount = 1;
    // poolInfo.maxSets = 1;
    poolSize.descriptorCount = MAX_FRAMES_IN_FLIGHT;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    poolInfo.maxSets = MAX_FRAMES_IN_FLIGHT;

    if (vkCreateDescriptorPool(graphicsDevice.getDevice(), &poolInfo, nullptr, &descriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("Gagal membuat descriptor pool!");
    }
}

void CogentEngine::createDescriptorSets() {
    std::array<VkDescriptorSetLayout, MAX_FRAMES_IN_FLIGHT> layouts;
    layouts.fill(descriptorSetLayout);

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = descriptorPool; 
    allocInfo.descriptorSetCount = MAX_FRAMES_IN_FLIGHT;
    allocInfo.pSetLayouts = layouts.data(); 

    if (vkAllocateDescriptorSets(graphicsDevice.getDevice(), &allocInfo, descriptorSets.data()) != VK_SUCCESS) {
        throw std::runtime_error("Failed to allocate descriptor sets!");
    }

    for (uint32_t i = 0; i < MAX_FRAMES_IN_FLIGHT; ++i) {
        VkDescriptorBufferInfo bufferInfo{};
        bufferInfo.buffer = uniformBuffers[i];      
        bufferInfo.offset = 0;                  
        bufferInfo.range = sizeof(CameraUBO);   

        VkWriteDescriptorSet descriptorWrite{};
        descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        descriptorWrite.dstSet = descriptorSets[i];
        descriptorWrite.dstBinding = 0;         
        descriptorWrite.dstArrayElement = 0;
        descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER; 
        descriptorWrite.descriptorCount = 1;
        descriptorWrite.pBufferInfo = &bufferInfo; 

        vkUpdateDescriptorSets(graphicsDevice.getDevice(), 1, &descriptorWrite, 0, nullptr);
    }
}

void CogentEngine::updateUniformBuffer(uint32_t frameIndex) {
    static auto startTime = std::chrono::high_resolution_clock::now();
    auto currentTime = std::chrono::high_resolution_clock::now();
    float time = std::chrono::duration<float, std::chrono::seconds::period>(currentTime - startTime).count();

    CameraUBO ubo{};
    ubo.view = mainCamera.getViewMatrix();
    float aspect = renderingViewportSize.y > 0 ? (renderingViewportSize.x / renderingViewportSize.y) : 1.777f;
    glm::mat4 baseProj = mainCamera.getProjectionMatrix(aspect);
    // Apply Halton 2,3 sub-pixel jitter for TAA (gated by EngineSettings::enableTAA!)
    glm::mat4 jitteredProj = baseProj;
    glm::vec2 jitter(0.0f);
    if (taaPass && editorUI.settings.enableTAA && !mainCamera.isOrthographic) {
        jitter = Cogent::Renderer::TAAPass::getJitterOffset(taaPass->getFrameCounter(), swapchainExtent);
        jitteredProj[2][0] += jitter.x;
        jitteredProj[2][1] += jitter.y;
    }
    ubo.proj = jitteredProj;
    // NOTE: Y-flip already done inside Camera::getProjectionMatrix()

    static glm::mat4 lastView = ubo.view;
    static glm::mat4 lastProj = baseProj;
    ubo.prevView = lastView;
    ubo.prevProj = lastProj;
    
    lastView = ubo.view;
    lastProj = baseProj;

    ubo.viewPos = mainCamera.position;
    ubo.time = time;
    ubo.deltaTime = deltaTime;
    ubo.jitterX = jitter.x;
    ubo.jitterY = jitter.y;
    ubo._pad3 = 0.0f;

    // Directional Sun in Z-up world (shining downward -Z and slightly angled)
    // [OLD BUG] Sun vector (0.5, -1.0, -0.5) was Y-up angled; updated for Z-up world so top faces are clearly lit:
    // ubo.lightDirection = glm::normalize(glm::vec3(0.5f, -1.0f, -0.5f));
    ubo.lightDirection = glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f));
    ubo.lightColor = glm::vec3(1.0f, 0.96f, 0.90f); // Warm Sun
    // [OLD BUG] Hardcoded sun intensity; now driven live by EngineSettings::sunIntensity:
    // ubo.lightIntensity = 2.5f;
    ubo.lightIntensity = editorUI.settings.sunIntensity;
    
    // Collect active point lights from scene FIRST so gridDimensions.w matches actual count!
    std::vector<PointLight> activeLights;
    activeLights.reserve(gameObjects.size());
    for (const auto& obj : gameObjects) {
        if (obj.isLight && obj.visible) {
            PointLight pl{};
            pl.positionAndRadius = glm::vec4(obj.model[3].x, obj.model[3].y, obj.model[3].z, obj.lightRange);
            pl.colorAndIntensity = glm::vec4(obj.lightColor, obj.lightIntensity);
            activeLights.push_back(pl);
        }
    }

    // Cluster Info
    // [OLD BUG] Set gridDimensions.w = 0 BEFORE building dummyLights, so point light culling ran 0 lights!
    // Also scaled gameObjects[i].color * 250.0f (turning color=(10,10,10) into 625,000 radiance!):
    // ubo.gridDimensions = glm::uvec4((swapchainExtent.width + 15) / 16, (swapchainExtent.height + 15) / 16, 24, 0);
    ubo.gridDimensions = glm::uvec4((swapchainExtent.width + 15) / 16, (swapchainExtent.height + 15) / 16, 24, static_cast<uint32_t>(activeLights.size()));
    ubo.screenDimensions = glm::vec2(swapchainExtent.width, swapchainExtent.height);
    ubo.zNear = 0.1f;
    ubo.zFar = 100.0f;

    memcpy(uniformBuffersMapped[frameIndex], &ubo, sizeof(ubo));
    
    // Propagate parent-child hierarchy and refresh world-space AABBs before culling & shadow pass
    updateSceneHierarchyAndAABBs();

    // Run CPU Frustum Culling via VisibilitySystem (multi-threaded automatically for >= 256 objects)
    if (visibilitySystem) {
        visibilitySystem->update(baseProj * ubo.view, mainCamera.position);
        if (gameObjects.size() >= 256) {
            visibilitySystem->cullParallel(gameObjects, visibleObjects);
        } else {
            visibilitySystem->cull(gameObjects, visibleObjects);
        }
    } else {
        visibleObjects.clear();
        for (const auto& obj : gameObjects) {
            if (obj.visible) visibleObjects.push_back(&obj);
        }
    }

    // Update 3-Cascade Directional Shadow Maps for this frame-in-flight
    if (shadowPass) {
        shadowPass->updateCascades(ubo.view, baseProj, ubo.lightDirection, frameIndex);
    }

    // Update LightCulling UBO and active scene point lights for this frame-in-flight slot
    if (lightCulling) {
        LightCullingUBO lcUBO{};
        lcUBO.viewMatrix = ubo.view;
        lcUBO.projectionMatrix = baseProj;
        lcUBO.inverseProjection = glm::inverse(baseProj);
        lcUBO.gridDimensions = ubo.gridDimensions;
        lcUBO.screenDimensions = ubo.screenDimensions;
        lcUBO.zNear = ubo.zNear;
        lcUBO.zFar = ubo.zFar;
        lightCulling->updateUBO(lcUBO, frameIndex);
        lightCulling->updateLights(activeLights, frameIndex);
    }
}

void CogentEngine::createTextureDescriptors() {
    VkDescriptorSetLayoutBinding samplerLayoutBinding{};
    samplerLayoutBinding.binding = 0;
    samplerLayoutBinding.descriptorCount = 1; 
    samplerLayoutBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    samplerLayoutBinding.pImmutableSamplers = nullptr; 
    samplerLayoutBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

    VkDescriptorSetLayoutCreateInfo layoutInfo{};
    layoutInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    layoutInfo.bindingCount = 1;
    layoutInfo.pBindings = &samplerLayoutBinding;

    if (vkCreateDescriptorSetLayout(graphicsDevice.getDevice(), &layoutInfo, nullptr, &textureDescriptorLayout) != VK_SUCCESS) {
        throw std::runtime_error("FATAL ERROR: Failed to create Texture Descriptor Layout!");
    }

    VkDescriptorPoolSize poolSize{};
    poolSize.type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    poolSize.descriptorCount = 1;

    VkDescriptorPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    poolInfo.poolSizeCount = 1;
    poolInfo.pPoolSizes = &poolSize;
    poolInfo.maxSets = 1; 

    if (vkCreateDescriptorPool(graphicsDevice.getDevice(), &poolInfo, nullptr, &textureDescriptorPool) != VK_SUCCESS) {
        throw std::runtime_error("FATAL ERROR: Failed to create Texture Descriptor Pool!");
    }

    VkDescriptorSetAllocateInfo allocInfo{};
    allocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocInfo.descriptorPool = textureDescriptorPool;
    allocInfo.descriptorSetCount = 1;
    allocInfo.pSetLayouts = &textureDescriptorLayout;

    if (vkAllocateDescriptorSets(graphicsDevice.getDevice(), &allocInfo, &textureDescriptorSet) != VK_SUCCESS) {
        throw std::runtime_error("FATAL ERROR: Failed to allocate Texture Descriptor Set!");
    }

    VkDescriptorImageInfo imageInfo{};
    imageInfo.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    imageInfo.imageView = whiteTexture.getImageView();
    imageInfo.sampler = whiteTexture.getSampler();

    VkWriteDescriptorSet descriptorWrite{};
    descriptorWrite.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    descriptorWrite.dstSet = textureDescriptorSet;
    descriptorWrite.dstBinding = 0; 
    descriptorWrite.dstArrayElement = 0;
    descriptorWrite.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    descriptorWrite.descriptorCount = 1;
    descriptorWrite.pImageInfo = &imageInfo;

    vkUpdateDescriptorSets(graphicsDevice.getDevice(), 1, &descriptorWrite, 0, nullptr);
}

void CogentEngine::drawFrame() {
    VkDevice dev = graphicsDevice.getDevice();

    // [OLD BUG] Waited on single inFlightFence every frame (CPU-GPU lockstep) and updated UBO before waiting:
    // vkWaitForFences(graphicsDevice.getDevice(), 1, &inFlightFence, VK_TRUE, UINT64_MAX);
    vkWaitForFences(dev, 1, &inFlightFences[currentFrame], VK_TRUE, UINT64_MAX);

    uint32_t imageIndex = 0;
    VkResult result = vkAcquireNextImageKHR(dev, swapchain, UINT64_MAX, imageAvailableSemaphores[currentFrame], VK_NULL_HANDLE, &imageIndex);

    if (result == VK_ERROR_OUT_OF_DATE_KHR) {
        recreateSwapchain();
        return; 
    } else if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
        throw std::runtime_error("Failed to acquire swapchain image!");
    }

    // Ensure a previous frame is not still using this swapchain image
    if (imageIndex < imagesInFlight.size() && imagesInFlight[imageIndex] != VK_NULL_HANDLE) {
        vkWaitForFences(dev, 1, &imagesInFlight[imageIndex], VK_TRUE, UINT64_MAX);
    }
    if (imageIndex < imagesInFlight.size()) {
        imagesInFlight[imageIndex] = inFlightFences[currentFrame];
    }

    // Safe to update this frame-in-flight's UBO & LightCulling buffers now that its fence has signaled
    if (currentState == AppState::EDITOR) {
        updateUniformBuffer(currentFrame);
    }

    vkResetFences(dev, 1, &inFlightFences[currentFrame]);
    vkResetCommandBuffer(commandBuffers[currentFrame], 0);
    recordCommandBuffer(commandBuffers[currentFrame], imageIndex);

    VkSubmitInfo submitInfo{};
    submitInfo.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;

    VkSemaphore waitSemaphores[] = { imageAvailableSemaphores[currentFrame] };
    VkPipelineStageFlags waitStages[] = { VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT };
    submitInfo.waitSemaphoreCount = 1;
    submitInfo.pWaitSemaphores = waitSemaphores;
    submitInfo.pWaitDstStageMask = waitStages;

    submitInfo.commandBufferCount = 1;
    submitInfo.pCommandBuffers = &commandBuffers[currentFrame];

    // [OLD BUG] Indexed renderFinishedSemaphores by currentFrame instead of imageIndex:
    // VkSemaphore signalSemaphores[] = { renderFinishedSemaphores[currentFrame] };
    VkSemaphore signalSemaphores[] = { renderFinishedSemaphores[imageIndex] };
    submitInfo.signalSemaphoreCount = 1;
    submitInfo.pSignalSemaphores = signalSemaphores;

    if (vkQueueSubmit(graphicsDevice.getGraphicsQueue(), 1, &submitInfo, inFlightFences[currentFrame]) != VK_SUCCESS) {
        throw std::runtime_error("Failed to submit draw command buffer!");
    }

    VkPresentInfoKHR presentInfo{};
    presentInfo.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
    presentInfo.waitSemaphoreCount = 1;
    presentInfo.pWaitSemaphores = signalSemaphores;

    VkSwapchainKHR swapchains[] = { swapchain };
    presentInfo.swapchainCount = 1;
    presentInfo.pSwapchains = swapchains;
    presentInfo.pImageIndices = &imageIndex;

    result = vkQueuePresentKHR(graphicsDevice.getPresentQueue(), &presentInfo);

    if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR || framebufferResized) {
        framebufferResized = false;
        recreateSwapchain();
    } else if (result != VK_SUCCESS) {
        throw std::runtime_error("Failed to present swapchain image!");
    }

    currentFrame = (currentFrame + 1) % MAX_FRAMES_IN_FLIGHT;
}

void CogentEngine::buildRenderGraph() {
    renderGraph = std::make_unique<RenderGraph>(graphicsDevice);

    // [OLD BUG] Registered newly-created GBuffer images with COLOR_ATTACHMENT_OPTIMAL/DEPTH_STENCIL_ATTACHMENT_OPTIMAL
    // even though VkImages start in VK_IMAGE_LAYOUT_UNDEFINED and GBuffer renderPass handles initialLayout=UNDEFINED -> finalLayout=SHADER_READ_ONLY_OPTIMAL!
    // renderGraph->registerImage("GBuffer_Albedo", gBuffer.getAlbedoImage(), gBuffer.getAlbedoImageView(), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // renderGraph->registerImage("GBuffer_Normal", gBuffer.getNormalImage(), gBuffer.getNormalImageView(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // renderGraph->registerImage("GBuffer_Position", gBuffer.getPositionImage(), gBuffer.getPositionImageView(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // renderGraph->registerImage("GBuffer_Material", gBuffer.getMaterialImage(), gBuffer.getMaterialImageView(), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    // renderGraph->registerImage("GBuffer_Depth", gBuffer.getDepthImage(), gBuffer.getDepthImageView(), VK_FORMAT_D32_SFLOAT, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    // renderGraph->registerImage("GBuffer_Velocity", gBuffer.getVelocityImage(), gBuffer.getVelocityImageView(), VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    renderGraph->registerImage("GBuffer_Albedo", gBuffer.getAlbedoImage(), gBuffer.getAlbedoImageView(), VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_LAYOUT_UNDEFINED);
    renderGraph->registerImage("GBuffer_Normal", gBuffer.getNormalImage(), gBuffer.getNormalImageView(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED);
    renderGraph->registerImage("GBuffer_Position", gBuffer.getPositionImage(), gBuffer.getPositionImageView(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED);
    renderGraph->registerImage("GBuffer_Material", gBuffer.getMaterialImage(), gBuffer.getMaterialImageView(), VK_FORMAT_R8G8B8A8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED);
    renderGraph->registerImage("GBuffer_Depth", gBuffer.getDepthImage(), gBuffer.getDepthImageView(), VK_FORMAT_D32_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED);
    renderGraph->registerImage("GBuffer_Velocity", gBuffer.getVelocityImage(), gBuffer.getVelocityImageView(), VK_FORMAT_R16G16_SFLOAT, VK_IMAGE_LAYOUT_UNDEFINED);
    
    if (screenSpaceShadows) {
        renderGraph->registerImage("SSS_Mask", screenSpaceShadows->getImage(), screenSpaceShadows->getOutputView(), VK_FORMAT_R8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED);
    }
    
    if (ssao) {
        renderGraph->registerImage("SSAO_Mask", ssao->getSSAOOutputImage(), ssao->getSSAOOutputView(), VK_FORMAT_R8_UNORM, VK_IMAGE_LAYOUT_UNDEFINED);
    }
    
    // [OLD BUG] Registered single static taaPass->getOutputImage() even though TAA ping-pongs between 2 images!
    // if (taaPass) {
    //     renderGraph->registerImage("TAA_Output", taaPass->getOutputImage(), taaPass->getOutputView(), VK_FORMAT_R16G16B16A16_SFLOAT, VK_IMAGE_LAYOUT_GENERAL);
    // }

    if (hdrPipeline) {
        renderGraph->registerImage("Tonemap_Output", hdrPipeline->getTonemappedImage(), hdrPipeline->getTonemappedView(), VK_FORMAT_R8G8B8A8_SRGB, VK_IMAGE_LAYOUT_UNDEFINED);
    }

    RenderPassNode shadowNode{};
    shadowNode.name = "CSM Shadow Pass";
    shadowNode.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (shadowPass) {
            if (editorUI.settings.enableShadows) {
                shadowPass->execute(cmd, gameObjects, meshes);
            } else {
                // Empty render pass clears shadow depth to 1.0 (unshadowed) while keeping layout valid!
                static const std::vector<GameObject> noCasters;
                shadowPass->execute(cmd, noCasters, meshes);
            }
        }
    };

    RenderPassNode gbufferPass{};
    gbufferPass.name = "GBuffer Pass";
    // GBuffer VkRenderPass transitions UNDEFINED -> COLOR/DEPTH_ATTACHMENT -> SHADER_READ_ONLY/DEPTH_STENCIL_READ_ONLY automatically!
    // Sync RenderGraph state via postStateOverrides so downstream passes see the exact true layout.
    gbufferPass.postStateOverrides = {
        {"GBuffer_Albedo", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {"GBuffer_Normal", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {"GBuffer_Position", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {"GBuffer_Material", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {"GBuffer_Velocity", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT},
        {"GBuffer_Depth", VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT}
    };
    gbufferPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        VkRenderPassBeginInfo renderPassInfo{};
        renderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        renderPassInfo.renderPass = gBuffer.getRenderPass();
        renderPassInfo.framebuffer = gBuffer.getFramebuffer();
        renderPassInfo.renderArea.offset = {0, 0};
        renderPassInfo.renderArea.extent = swapchainExtent;

        std::array<VkClearValue, 6> clearValues{};
        // [OLD BUG] Cleared Position.w = 1.0f, making SSAO treat empty sky pixels as geometry at (0,0,0) (phantom dark halos!):
        // clearValues[0].color = {{0.0f, 0.0f, 0.0f, 1.0f}}; // Position
        clearValues[0].color = {{0.0f, 0.0f, 0.0f, 0.0f}}; // Position (w=0 marks empty sky)
        clearValues[1].color = {{0.0f, 0.0f, 0.0f, 0.0f}}; // Normal
        clearValues[2].color = {{editorUI.sceneBackgroundColor.x, editorUI.sceneBackgroundColor.y, editorUI.sceneBackgroundColor.z, 1.0f}}; // Albedo
        clearValues[3].color = {{0.0f, 0.5f, 1.0f, 0.0f}}; // Material (R=Metallic, G=Roughness, B=AO, A=Emissive)
        clearValues[4].color = {{0.0f, 0.0f, 0.0f, 0.0f}}; // Velocity
        clearValues[5].depthStencil = {1.0f, 0};           // Depth

        renderPassInfo.clearValueCount = static_cast<uint32_t>(clearValues.size());
        renderPassInfo.pClearValues = clearValues.data();

        // [OLD BUG] Dispatched full-screen 1080p RayTracer every frame into an unused storage image (wasted GPU):
        // rayTracer.render(cmd, VK_NULL_HANDLE, mainCamera, static_cast<float>(glfwGetTime()));

        vkCmdBeginRenderPass(cmd, &renderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport viewport{};
        viewport.x = 0.0f;
        viewport.y = 0.0f;
        viewport.width = (float)swapchainExtent.width;
        viewport.height = (float)swapchainExtent.height;
        viewport.minDepth = 0.0f;
        viewport.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewport);

        VkRect2D scissor{};
        scissor.offset = {0, 0};
        scissor.extent = swapchainExtent;
        vkCmdSetScissor(cmd, 0, 1, &scissor);

        vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gBufferPipeline.getPipeline());
        
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, 
            gBufferPipeline.getPipelineLayout(), 0, 1, &descriptorSets[currentFrame], 0, nullptr);
        vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, 
            gBufferPipeline.getPipelineLayout(), 1, 1, &textureDescriptorSet, 0, nullptr);

        // [OLD BUG] Previously drew ALL gameObjects unconditionally without frustum culling:
        // for (const auto& obj : gameObjects) { ... }
        for (const GameObject* objPtr : visibleObjects) {
            if (!objPtr || !objPtr->visible) continue;
            const auto& obj = *objPtr;
            ObjectPushConstant pc = obj.getPushConstant();  
            vkCmdPushConstants(cmd, gBufferPipeline.getPipelineLayout(), VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ObjectPushConstant), &pc);

            if (obj.meshID >= 0 && obj.meshID < static_cast<int>(meshes.size())) {
                meshes[obj.meshID].draw(cmd);
            }
        }

        // [OLD BUG] Unconditionally drew grid; now respects EngineSettings::showInfiniteGrid live:
        // vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline.getPipeline());
        // vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline.getPipelineLayout(), 0, 1, &descriptorSets[currentFrame], 0, nullptr);
        // vkCmdDraw(cmd, 6, 1, 0, 0);
        if (editorUI.settings.showInfiniteGrid) {
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline.getPipeline());
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, gridPipeline.getPipelineLayout(), 0, 1, &descriptorSets[currentFrame], 0, nullptr);
            vkCmdDraw(cmd, 6, 1, 0, 0);
        }

        vkCmdEndRenderPass(cmd);
    };

    RenderPassNode sssPass{};
    sssPass.name = "Screen Space Shadows";
    sssPass.inputs = {
        {"GBuffer_Depth", VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    sssPass.outputs = {
        {"SSS_Mask", VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    sssPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (screenSpaceShadows) {
            // [OLD BUG] Passed travel direction (-Z downward) into sss.comp which expects direction TO light (+Z upward)!
            // That caused SSS rays to march INTO the floor and self-shadow every surface!
            // glm::vec4 lightDir = glm::vec4(normalize(glm::vec3(0.5f, -1.0f, 0.2f)), 0.0f);
            // glm::vec4 lightDir = glm::vec4(glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f)), 0.0f);
            float aspect = renderingViewportSize.y > 0 ? (renderingViewportSize.x / renderingViewportSize.y) : 1.777f;
            glm::vec4 dirToLight = glm::vec4(-glm::normalize(glm::vec3(0.45f, 0.35f, -0.82f)), 0.0f);
            screenSpaceShadows->execute(cmd, mainCamera.getViewMatrix(), mainCamera.getProjectionMatrix(aspect), dirToLight);
        }
    };

    RenderPassNode ssaoPass{};
    ssaoPass.name = "SSAO Pass";
    ssaoPass.inputs = {
        {"GBuffer_Position", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT},
        {"GBuffer_Normal", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    ssaoPass.outputs = {
        {"SSAO_Mask", VK_IMAGE_LAYOUT_GENERAL, VK_ACCESS_SHADER_WRITE_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    ssaoPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (ssao) {
            ssao->executeSSAO(cmd, currentFrame);
            // Note: SSAO::executeSSAOBlur now emits proper VkImageMemoryBarrier for ssaoRawImage (GENERAL -> SHADER_READ_ONLY_OPTIMAL)
            ssao->executeSSAOBlur(cmd);
        }
    };

    RenderPassNode lightCullPass{};
    lightCullPass.name = "Light Culling";
    lightCullPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (lightCulling) {
            lightCulling->execute(cmd, currentFrame);
            
            VkMemoryBarrier lcBarrier{};
            lcBarrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
            lcBarrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            lcBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 1, &lcBarrier, 0, nullptr, 0, nullptr);
        }
    };

    if (hdrPipeline) {
        renderGraph->registerImage("HDR_Color", hdrPipeline->getHDRImage(), hdrPipeline->getHDRView(), hdrPipeline->getHDRFormat(), VK_IMAGE_LAYOUT_UNDEFINED);
    }

    RenderPassNode lightingPass{};
    lightingPass.name = "Deferred Lighting (HDR)";
    lightingPass.inputs = {
        {"GBuffer_Albedo", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {"GBuffer_Normal", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {"GBuffer_Position", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {"GBuffer_Material", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {"SSS_Mask", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT},
        {"SSAO_Mask", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    };
    // hdrRenderPass transitions HDR_Color UNDEFINED -> COLOR_ATTACHMENT_OPTIMAL -> SHADER_READ_ONLY_OPTIMAL
    lightingPass.postStateOverrides = {
        {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT}
    };
    lightingPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        VkRenderPassBeginInfo lightRenderPassInfo{};
        lightRenderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
        lightRenderPassInfo.renderPass = hdrPipeline->getHDRRenderPass();
        lightRenderPassInfo.framebuffer = hdrPipeline->getHDRFramebuffer(); 
        lightRenderPassInfo.renderArea.offset = {0, 0};
        lightRenderPassInfo.renderArea.extent = swapchainExtent;

        // [OLD BUG] Hardcoded neon sky blue clear color ignored editorUI.sceneBackgroundColor:
        // clearColor.color = {{0.53f, 0.81f, 0.92f, 1.0f}};
        VkClearValue clearColor = {};
        clearColor.color = {{
            std::pow(editorUI.sceneBackgroundColor.x, 2.2f),
            std::pow(editorUI.sceneBackgroundColor.y, 2.2f),
            std::pow(editorUI.sceneBackgroundColor.z, 2.2f),
            1.0f
        }};
        lightRenderPassInfo.clearValueCount = 1;
        lightRenderPassInfo.pClearValues = &clearColor;

        vkCmdBeginRenderPass(cmd, &lightRenderPassInfo, VK_SUBPASS_CONTENTS_INLINE);

        VkViewport viewportFullscreen{};
        viewportFullscreen.width = (float)swapchainExtent.width;
        viewportFullscreen.height = (float)swapchainExtent.height;
        viewportFullscreen.minDepth = 0.0f;
        viewportFullscreen.maxDepth = 1.0f;
        vkCmdSetViewport(cmd, 0, 1, &viewportFullscreen);

        VkRect2D scissorFullscreen{};
        scissorFullscreen.offset = {0, 0};
        scissorFullscreen.extent = swapchainExtent;
        vkCmdSetScissor(cmd, 0, 1, &scissorFullscreen);

        if (deferredLightingPass) {
            deferredLightingPass->execute(cmd, descriptorSets[currentFrame], lightCulling ? lightCulling->getDescriptorSet(currentFrame) : VK_NULL_HANDLE, currentFrame);
        }
        vkCmdEndRenderPass(cmd);
    };

    RenderPassNode taaNode{};
    taaNode.name = "Temporal Anti-Aliasing";
    // [OLD BUG] Requested GBuffer_Depth in SHADER_READ_ONLY_OPTIMAL (wrong layout & previously caused COLOR_BIT barrier on D32_SFLOAT!),
    // AND called taaPass->updateDescriptorSets() inside recordCommandBuffer every frame!
    // taaNode.inputs = {
    //     {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT},
    //     {"GBuffer_Velocity", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT},
    //     {"GBuffer_Depth", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    // };
    taaNode.inputs = {
        {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT},
        {"GBuffer_Velocity", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    taaNode.postStateOverrides = {
        {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    };
    taaNode.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (taaPass && hdrPipeline) {
            // [OLD BUG] Updating descriptor sets mid-recording every frame:
            // taaPass->updateDescriptorSets(hdrPipeline->getHDRView(), gBuffer.getVelocityImageView(), gBuffer.getDepthImageView());
            taaPass->dispatch(cmd, swapchainExtent.width, swapchainExtent.height);
            
            // Memory barrier for TAA Output (lastWrittenIdx!) before copy
            VkImageMemoryBarrier barrier{};
            barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            barrier.oldLayout = VK_IMAGE_LAYOUT_GENERAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            barrier.image = taaPass->getOutputImage();
            barrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            barrier.subresourceRange.baseMipLevel = 0;
            barrier.subresourceRange.levelCount = 1;
            barrier.subresourceRange.baseArrayLayer = 0;
            barrier.subresourceRange.layerCount = 1;
            barrier.srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT;
            barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
            
            // Transition HDR_Color to TRANSFER_DST before copy
            VkImageMemoryBarrier hdrPreCopyBarrier{};
            hdrPreCopyBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            hdrPreCopyBarrier.oldLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            hdrPreCopyBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            hdrPreCopyBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            hdrPreCopyBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            hdrPreCopyBarrier.image = hdrPipeline->getHDRImage();
            hdrPreCopyBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            hdrPreCopyBarrier.subresourceRange.baseMipLevel = 0;
            hdrPreCopyBarrier.subresourceRange.levelCount = 1;
            hdrPreCopyBarrier.subresourceRange.baseArrayLayer = 0;
            hdrPreCopyBarrier.subresourceRange.layerCount = 1;
            hdrPreCopyBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT;
            hdrPreCopyBarrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hdrPreCopyBarrier);

            // Copy TAA output back to HDR Image
            VkImageCopy copyRegion{};
            copyRegion.srcSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copyRegion.srcSubresource.layerCount = 1;
            copyRegion.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            copyRegion.dstSubresource.layerCount = 1;
            copyRegion.extent = {swapchainExtent.width, swapchainExtent.height, 1};
            
            vkCmdCopyImage(cmd, taaPass->getOutputImage(), VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                           hdrPipeline->getHDRImage(), VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           1, &copyRegion);
                           
            // Revert TAA Output layout for next frame's history read (GENERAL)
            barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
            barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            barrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
            barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);

            // Transition HDR Image back to SHADER_READ_ONLY for Bloom/Tonemap
            VkImageMemoryBarrier hdrBarrier{};
            hdrBarrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
            hdrBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            hdrBarrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            hdrBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            hdrBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            hdrBarrier.image = hdrPipeline->getHDRImage();
            hdrBarrier.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            hdrBarrier.subresourceRange.baseMipLevel = 0;
            hdrBarrier.subresourceRange.levelCount = 1;
            hdrBarrier.subresourceRange.baseArrayLayer = 0;
            hdrBarrier.subresourceRange.layerCount = 1;
            hdrBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            hdrBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
            vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1, &hdrBarrier);
        }
    };

    RenderPassNode bloomPass{};
    bloomPass.name = "Bloom Pass";
    bloomPass.inputs = {
        {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT}
    };
    bloomPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (hdrPipeline) {
            hdrPipeline->executeBloom(cmd);
        }
    };

    RenderPassNode tonemapPass{};
    tonemapPass.name = "Tonemap & UI Pass";
    tonemapPass.inputs = {
        {"HDR_Color", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    };
    // [OLD BUG] Placed Tonemap_Output in pre-pass outputs with SHADER_READ_ONLY_OPTIMAL before tonemapRenderPass ran!
    // tonemapPass.outputs = {
    //     {"Tonemap_Output", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    // };
    tonemapPass.postStateOverrides = {
        {"Tonemap_Output", VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_ACCESS_SHADER_READ_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    };
    tonemapPass.execute = [this](VkCommandBuffer cmd, uint32_t imageIndex) {
        if (hdrPipeline) {
            hdrPipeline->executeTonemap(cmd, swapchainExtent);
        }
    };

    renderGraph->addPass(shadowNode);
    renderGraph->addPass(gbufferPass);
    renderGraph->addPass(sssPass);
    renderGraph->addPass(ssaoPass);
    renderGraph->addPass(lightCullPass);
    renderGraph->addPass(lightingPass);
    renderGraph->addPass(taaNode);
    renderGraph->addPass(bloomPass);
    renderGraph->addPass(tonemapPass);
}

void CogentEngine::recordCommandBuffer(VkCommandBuffer commandBuffer, uint32_t imageIndex) {
    VkCommandBufferBeginInfo beginInfo{};
    beginInfo.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;

    if (vkBeginCommandBuffer(commandBuffer, &beginInfo) != VK_SUCCESS) {
        throw std::runtime_error("Failed to start recording command buffer!");
    }

    // [OLD BUG] Executed full 3D RenderGraph during LOADING and PROJECT_MENU with all-zero CameraUBO (NaN/div-by-zero!):
    // if (renderGraph) {
    //     renderGraph->execute(commandBuffer, imageIndex);
    // } else {
    //     LOG_ERROR("RenderGraph is not initialized!");
    // }
    if (currentState == AppState::EDITOR) {
        if (renderGraph) {
            renderGraph->execute(commandBuffer, imageIndex);
        } else {
            LOG_ERROR("RenderGraph is not initialized!");
        }
    }

    // Now render ImGui to the swapchain
    VkRenderPassBeginInfo uiRenderPassInfo{};
    uiRenderPassInfo.sType = VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO;
    uiRenderPassInfo.renderPass = lightingRenderPass; // Use swapchain pass
    uiRenderPassInfo.framebuffer = swapchainFramebuffers[imageIndex];
    uiRenderPassInfo.renderArea.offset = {0, 0};
    uiRenderPassInfo.renderArea.extent = swapchainExtent;

    VkClearValue clearColor = {};
    clearColor.color = {{0.0f, 0.0f, 0.0f, 1.0f}}; 
    uiRenderPassInfo.clearValueCount = 1;
    uiRenderPassInfo.pClearValues = &clearColor;

    vkCmdBeginRenderPass(commandBuffer, &uiRenderPassInfo, VK_SUBPASS_CONTENTS_INLINE);
    editorUI.Draw(commandBuffer);
    vkCmdEndRenderPass(commandBuffer);

    if (vkEndCommandBuffer(commandBuffer) != VK_SUCCESS) {
        throw std::runtime_error("Failed to stop recording command buffer!");
    }
}
