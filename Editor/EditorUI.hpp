#pragma once

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_vulkan.h"
#include <vulkan/vulkan.h>
#include <functional> // [FIX] Required for callback
#include <GLFW/glfw3.h>
#include <string>
#include <vector>
#include <mutex>
#include <filesystem>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "UI/UIContext.hpp"
#include "UI/PropertyInspector.hpp"
#include "UI/NodeCanvas.hpp"

enum class AppState {
    LOADING,
    PROJECT_MENU,
    EDITOR
};

class EditorUI {
public:
    void Init(GLFWwindow* window, VkInstance instance, VkPhysicalDevice physicalDevice, 
              VkDevice device, uint32_t queueFamily, VkQueue queue, 
              VkRenderPass renderPass, uint32_t minImageCount);

    // [New] Check if Scene View is focused/hovered for Input
    bool isSceneViewFocused = false;
    bool isSceneViewHovered = false;
    bool isPlaying = false; // Play/Stop toggle so demo animation never fights Gizmo in Edit mode
    size_t visibleObjectCount = 0; // Live VisibilitySystem frustum culling count

    void Update(AppState& currentState, ProjectMode& projectMode, bool& showCursor, float& deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture = VK_NULL_HANDLE, std::function<void(int)> onSpawn = nullptr, glm::vec2* outSceneSize = nullptr, glm::vec2 textureSize = {0,0});
    void Draw(VkCommandBuffer commandBuffer);
    void Cleanup(VkDevice device);
    

private:
    void ApplyModernDarkTheme();
    void RenderLoadingScreen(AppState& currentState);
    void RenderProjectHub(AppState& currentState, ProjectMode& projectMode, bool& showCursor);
    void RenderEditorWorkspace(bool showCursor, float deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize = nullptr, glm::vec2 textureSize = {0,0});
    void RenderHierarchy(std::vector<GameObject>& objects, int& selectedIndex, Camera& camera, std::function<void(int)> onSpawn);
    void RenderHierarchyNode(std::vector<GameObject>& objects, int index, int& selectedIndex, Camera& camera);
    void PushUndoState(const std::vector<GameObject>& objects);
    void Undo(std::vector<GameObject>& objects, int& selectedIndex);
    void Redo(std::vector<GameObject>& objects, int& selectedIndex);
    int PickObjectByRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir, const std::vector<GameObject>& objects) const;
    void RenderConsole(); // [New]
    void RenderFolderBrowserModal(); 
    void RenderSettingsPanel(); // [New] for Engine Settings

    VkDescriptorPool imguiPool = VK_NULL_HANDLE;
    float loadingProgress = 0.0f;
    
    // Console State
    std::vector<std::string> consoleLogs;
    std::mutex consoleLogsMutex;
    bool firstRun = true; // For Docking Layout
    
    // Hierarchy State
    char hierarchySearchBuffer[128] = "";
    
    // Project Hub State
    bool showNewProjectModal = false; // Hanya flag visual
    bool openNewProjectPopup = false; // Trigger untuk OpenPopup
    char projectNameBuffer[128] = "MyNewGame";
    int selectedHubTab = 0; 
    
    // File Browser State
    bool showFolderBrowser = false; // Flag visual
    bool openFolderPopup = false;   // Trigger untuk OpenPopup
    std::string currentPath = ".";  // [FIX] Default ke folder project biar aman
    std::string selectedPath = "."; // [FIX] Default ke folder project biar aman

    // Settings State
    bool showSettings = false;
    int selectedSettingsTab = 0;
    
    // Config State (Graphics)
    int config_RendererAPI = 0; // 0 = Vulkan
    int config_GPUSelection = 0; // 0 = Auto
    bool config_Fullscreen = false;
    bool config_VSync = true;
    bool config_RayTracing = true;
    bool config_GlobalIllumination = true;
    bool config_FrameGen = false;
    int config_TextureQuality = 2; // High
    float config_RenderScale = 1.0f;

    // Phase 3 Modules
    Cogent::Editor::UI::PropertyInspector propertyInspector;
    Cogent::Editor::UI::NodeCanvas nodeCanvas;
    bool showCommandPalette = false;

    // Undo / Redo Scene Snapshot Stack
    std::vector<std::vector<GameObject>> undoStack;
    std::vector<std::vector<GameObject>> redoStack;
    bool gizmoWasUsing = false;
    std::string sceneFilePath = "scene.cogent";

public:
    // Scene Settings
    glm::vec4 sceneBackgroundColor = glm::vec4(0.12f, 0.12f, 0.14f, 1.0f); // Default dark grey
};