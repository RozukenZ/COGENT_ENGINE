#include "EditorUI.hpp"
#include <array>
#include <iostream>
#include <cmath>
#include "ImGuizmo.h"
#include "imgui_internal.h"
#include <filesystem>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/Logger.hpp"

#ifdef _WIN32
#include <windows.h>
#include <shobjidl.h>
#endif

namespace fs = std::filesystem;

void EditorUI::Init(GLFWwindow* window, VkInstance instance, VkPhysicalDevice physicalDevice, 
                    VkDevice device, uint32_t queueFamily, VkQueue queue, 
                    VkRenderPass renderPass, uint32_t minImageCount) 
{
    // 1. Create Descriptor Pool
    VkDescriptorPoolSize pool_sizes[] = {
        { VK_DESCRIPTOR_TYPE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1000 },
        { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_TEXEL_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1000 },
        { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER_DYNAMIC, 1000 },
        { VK_DESCRIPTOR_TYPE_INPUT_ATTACHMENT, 1000 }
    };

    VkDescriptorPoolCreateInfo pool_info = {};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.flags = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT;
    pool_info.maxSets = 1000;
    pool_info.poolSizeCount = std::size(pool_sizes);
    pool_info.pPoolSizes = pool_sizes;

    vkCreateDescriptorPool(device, &pool_info, nullptr, &imguiPool);

    // 2. Setup Context
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO(); (void)io;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // Enable Docking

    // 3. Apply Ultra Modern Theme
    ApplyModernDarkTheme();

    // 4. Subscribe to Logger
    Cogent::Core::Logger::Get().AddCallback([this](const std::string& msg) {
        consoleLogs.push_back(msg);
        if (consoleLogs.size() > 1000) {
            consoleLogs.erase(consoleLogs.begin());
        }
    });

    // 4. Setup Backend
    ImGui_ImplGlfw_InitForVulkan(window, true);
    
    ImGui_ImplVulkan_InitInfo init_info = {};
    init_info.Instance = instance;
    init_info.PhysicalDevice = physicalDevice;
    init_info.Device = device;
    init_info.QueueFamily = queueFamily;
    init_info.Queue = queue;
    init_info.PipelineCache = VK_NULL_HANDLE;
    init_info.DescriptorPool = imguiPool;
    init_info.MinImageCount = minImageCount;
    init_info.ImageCount = minImageCount;
    
    init_info.PipelineInfoMain.RenderPass = renderPass;
    init_info.PipelineInfoMain.Subpass = 0;
    init_info.PipelineInfoMain.MSAASamples = VK_SAMPLE_COUNT_1_BIT; 
    
    ImGui_ImplVulkan_Init(&init_info);

    // [Phase 3] Initialize UIContext
    int width, height;
    glfwGetFramebufferSize(window, &width, &height);
    Cogent::Editor::UI::UIContext::Get().Initialize(static_cast<float>(width), static_cast<float>(height));

    // Mock Commands
    auto& cmd = Cogent::Editor::UI::UIContext::Get().GetCommandPalette();
    cmd.RegisterCommand("file.save", "Save Scene", "Ctrl+S", [](){ LOG_INFO("Command: Save Scene Executed"); });
    cmd.RegisterCommand("edit.undo", "Undo Action", "Ctrl+Z", [](){ LOG_INFO("Command: Undo Executed"); });
    cmd.RegisterCommand("create.cube", "Create 3D Cube", "Ctrl+Shift+C", [](){ LOG_INFO("Command: Create Cube Executed"); });

    // Mock Node Canvas
    auto& nodeBegin = nodeCanvas.CreateNode("Event BeginPlay", {100.0f, 200.0f});
    nodeCanvas.AddPinToNode(nodeBegin.id, "Exec Out", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);
    
    auto& nodePrint = nodeCanvas.CreateNode("Print String", {500.0f, 200.0f});
    nodeCanvas.AddPinToNode(nodePrint.id, "Exec In", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::EXEC);
    nodeCanvas.AddPinToNode(nodePrint.id, "Message", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::STRING);
    nodeCanvas.ConnectPins(100, 101);
}

// [FIX] Parameter fungsi ditambahkan: onSpawn callback, outSceneSize, textureSize
void EditorUI::Update(AppState& currentState, ProjectMode& projectMode, bool& showCursor, float& deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize, glm::vec2 textureSize) {
    
    // 1. Setup Frame ImGui
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();

    // 2. Setup Fullscreen Window Docking (Opsional tapi bagus untuk Editor)
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    
    // 8. Properties Inspector (Right)
    propertyInspector.RenderImGui();
    
    // 9. NVS Studio Canvas
    nodeCanvas.RenderImGui();

    // 10. Floating Panels
    // Check Global Shortcuts
    if (ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_P)) {
        showCommandPalette = true;
    }

    if (showCommandPalette) {
        ImGui::OpenPopup("Command Palette");
    }

    if (ImGui::BeginPopupModal("Command Palette", &showCommandPalette, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::SetWindowFontScale(1.2f);
        ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.0f, 1.0f), ">");
        ImGui::SameLine();
        
        static char searchBuffer[128] = "";
        ImGui::SetKeyboardFocusHere();
        ImGui::PushItemWidth(400);
        ImGui::InputText("##cmd_search", searchBuffer, sizeof(searchBuffer));
        ImGui::PopItemWidth();
        
        std::string query(searchBuffer);
        if (!query.empty()) {
            auto results = Cogent::Editor::UI::UIContext::Get().GetCommandPalette().Search(query);
            for (const auto& res : results) {
                if (ImGui::Selectable(res.command->displayName.c_str())) {
                    res.command->executeCallback();
                    showCommandPalette = false;
                    searchBuffer[0] = '\0';
                }
                ImGui::SameLine(300);
                ImGui::TextDisabled("%s", res.command->shortcut.c_str());
            }
        }
        
        if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
            showCommandPalette = false;
        }
        ImGui::EndPopup();
    }
    
    if (showSettings) {
        RenderSettingsPanel();
    }

    // 3. State Machine Logic
    if (currentState == AppState::LOADING) {
        RenderLoadingScreen(currentState);
    } 
    else if (currentState == AppState::PROJECT_MENU) {
        try {
            RenderProjectHub(currentState, projectMode, showCursor);
            
            // [FIX] Logic Folder Browser (Floating Window)
            if (openFolderPopup) {
                showFolderBrowser = true;
                openFolderPopup = false;
            }

            if (showFolderBrowser) {
                RenderFolderBrowserModal();
            }
            LOG_INFO("RenderProjectHub Finished");
        } catch (const std::exception& e) {
            LOG_ERROR("Exception in ProjectHub: " + std::string(e.what()));
        }
    } 
    else if (currentState == AppState::EDITOR) {
        // [FIX] Passing data Camera & Object ke Workspace
        // Agar Gizmo dan Inspector bisa bekerja!
        RenderEditorWorkspace(showCursor, deltaTime, camera, selectedObject, gameObjects, selectedIndex, sceneTexture, onSpawn, outSceneSize, textureSize);
    }

    // 4. Render Draw Data
    LOG_INFO("ImGui::Render() Starting...");
    ImGui::Render();
    LOG_INFO("ImGui::Render() Finished");
}

void EditorUI::Draw(VkCommandBuffer commandBuffer) {
    LOG_INFO("EditorUI::Draw called");
    if (ImGui::GetDrawData()) {
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);
        LOG_INFO("ImGui_ImplVulkan_RenderDrawData Finished");
    } else {
        LOG_WARN("ImGui::GetDrawData() returned NULL!");
    }
}

void EditorUI::Cleanup(VkDevice device) {
    Cogent::Editor::UI::UIContext::Get().Shutdown();
    ImGui_ImplVulkan_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
    vkDestroyDescriptorPool(device, imguiPool, nullptr);
}

// ==================================================================================
//                              ULTRA MODERN THEME (AAA STYLE)
// ==================================================================================

void EditorUI::ApplyModernDarkTheme() {
    ImGuiStyle& style = ImGui::GetStyle();
    
    // AAA Style Spacing & Rounding
    style.WindowPadding     = ImVec2(10.0f, 10.0f);
    style.FramePadding      = ImVec2(8.0f, 6.0f);
    style.ItemSpacing       = ImVec2(8.0f, 8.0f);
    style.ItemInnerSpacing  = ImVec2(6.0f, 6.0f);
    style.IndentSpacing     = 20.0f;
    style.ScrollbarSize     = 14.0f;
    
    // Sleek rounded corners for modern professional look
    style.WindowRounding    = 8.0f;
    style.ChildRounding     = 6.0f;
    style.FrameRounding     = 4.0f;
    style.PopupRounding     = 8.0f;
    style.ScrollbarRounding = 12.0f;
    style.GrabRounding      = 4.0f;
    style.TabRounding       = 4.0f;
    
    // Minimalist Borders
    style.WindowBorderSize  = 1.0f;
    style.FrameBorderSize   = 0.0f; // Flat inputs
    style.PopupBorderSize   = 1.0f;

    // Modern color palette - Obsidian / Carbon
    ImVec4* colors = style.Colors;
    
    // Text
    colors[ImGuiCol_Text]                   = ImVec4(0.92f, 0.92f, 0.95f, 1.00f);
    colors[ImGuiCol_TextDisabled]           = ImVec4(0.50f, 0.50f, 0.50f, 1.00f);
    
    // Backgrounds - Deep Slate
    colors[ImGuiCol_WindowBg]               = ImVec4(0.10f, 0.10f, 0.11f, 1.00f);
    colors[ImGuiCol_ChildBg]                = ImVec4(0.12f, 0.12f, 0.13f, 1.00f);
    colors[ImGuiCol_PopupBg]                = ImVec4(0.14f, 0.14f, 0.16f, 0.98f);
    
    // Borders
    colors[ImGuiCol_Border]                 = ImVec4(0.20f, 0.20f, 0.22f, 1.00f);
    colors[ImGuiCol_BorderShadow]           = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
    
    // Title bars
    colors[ImGuiCol_TitleBg]                = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
    colors[ImGuiCol_TitleBgActive]          = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
    colors[ImGuiCol_TitleBgCollapsed]       = ImVec4(0.08f, 0.08f, 0.09f, 0.51f);
    colors[ImGuiCol_MenuBarBg]              = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
    
    // Frames - Input fields, etc
    colors[ImGuiCol_FrameBg]                = ImVec4(0.18f, 0.18f, 0.20f, 1.00f);
    colors[ImGuiCol_FrameBgHovered]         = ImVec4(0.22f, 0.22f, 0.25f, 1.00f);
    colors[ImGuiCol_FrameBgActive]          = ImVec4(0.25f, 0.25f, 0.28f, 1.00f);
    
    // Buttons - Accent Color (Subtle Blue)
    colors[ImGuiCol_Button]                 = ImVec4(0.20f, 0.22f, 0.25f, 1.00f);
    colors[ImGuiCol_ButtonHovered]          = ImVec4(0.25f, 0.35f, 0.55f, 1.00f);
    colors[ImGuiCol_ButtonActive]           = ImVec4(0.30f, 0.45f, 0.70f, 1.00f);
    
    // Accent color - Electric blue
    colors[ImGuiCol_CheckMark]              = ImVec4(0.00f, 0.44f, 0.88f, 1.00f);
    colors[ImGuiCol_SliderGrab]             = ImVec4(0.00f, 0.44f, 0.88f, 1.00f);
    colors[ImGuiCol_SliderGrabActive]       = ImVec4(0.00f, 0.55f, 1.00f, 1.00f);
    
    // Headers - Collapsible sections
    colors[ImGuiCol_Header]                 = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
    colors[ImGuiCol_HeaderHovered]          = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
    colors[ImGuiCol_HeaderActive]           = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
    
    // Separator
    colors[ImGuiCol_Separator]              = ImVec4(0.18f, 0.18f, 0.18f, 1.00f);
    colors[ImGuiCol_SeparatorHovered]       = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
    colors[ImGuiCol_SeparatorActive]        = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
    
    // Tabs - Modern flat tabs
    colors[ImGuiCol_Tab]                    = ImVec4(0.15f, 0.15f, 0.17f, 1.00f);
    colors[ImGuiCol_TabHovered]             = ImVec4(0.20f, 0.25f, 0.35f, 1.00f);
    colors[ImGuiCol_TabActive]              = ImVec4(0.25f, 0.35f, 0.55f, 1.00f);
    colors[ImGuiCol_TabUnfocused]           = ImVec4(0.12f, 0.12f, 0.14f, 1.00f);
    colors[ImGuiCol_TabUnfocusedActive]     = ImVec4(0.15f, 0.20f, 0.30f, 1.00f);
    
    // Docking
    colors[ImGuiCol_DockingPreview]         = ImVec4(0.30f, 0.45f, 0.70f, 0.30f);
    colors[ImGuiCol_DockingEmptyBg]         = ImVec4(0.08f, 0.08f, 0.09f, 1.00f);
    
    // Scrollbar
    colors[ImGuiCol_ScrollbarBg]            = ImVec4(0.05f, 0.05f, 0.05f, 1.00f);
    colors[ImGuiCol_ScrollbarGrab]          = ImVec4(0.20f, 0.20f, 0.20f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabHovered]   = ImVec4(0.25f, 0.25f, 0.25f, 1.00f);
    colors[ImGuiCol_ScrollbarGrabActive]    = ImVec4(0.30f, 0.30f, 0.30f, 1.00f);
}

// ==================================================================================
//                              MODERN RENDER FUNCTIONS
// ==================================================================================

void EditorUI::RenderLoadingScreen(AppState& currentState) {
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove;
    ImGui::Begin("Loading", nullptr, flags);
    
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    
    // Animated logo with glow effect
    ImGui::SetCursorPos(ImVec2(center.x - 180, center.y - 120));
    
    // Title with gradient-like effect (layered text)
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.15f, 0.45f, 0.85f, 0.3f));
    ImGui::SetWindowFontScale(2.8f);
    ImGui::SetCursorPos(ImVec2(center.x - 177, center.y - 117));
    ImGui::Text("COGENT ENGINE");
    ImGui::PopStyleColor();
    
    ImGui::SetCursorPos(ImVec2(center.x - 180, center.y - 120));
    ImGui::SetWindowFontScale(2.8f);
    ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "COGENT ENGINE");
    ImGui::SetWindowFontScale(1.0f);
    
    // Subtitle
    ImGui::SetCursorPos(ImVec2(center.x - 100, center.y - 50));
    ImGui::TextColored(ImVec4(0.7f, 0.7f, 0.75f, 1.0f), "Next-Gen Game Engine");

    // Animated progress
    loadingProgress += 0.008f;
    if (loadingProgress >= 1.0f) {
        loadingProgress = 1.0f;
        currentState = AppState::PROJECT_MENU;
    }

    // Loading text with animation
    ImGui::SetCursorPos(ImVec2(center.x - 220, center.y + 30));
    const char* loadingTexts[] = {
        "Initializing Vulkan Renderer...",
        "Loading Core Modules...",
        "Preparing Workspace...",
        "Almost Ready..."
    };
    int textIndex = static_cast<int>(loadingProgress * 4) % 4;
    ImGui::TextDisabled("%s", loadingTexts[textIndex]);
    
    // Modern progress bar with glow
    ImGui::SetCursorPos(ImVec2(center.x - 250, center.y + 65));
    
    // Background bar
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
    ImGui::PushStyleColor(ImGuiCol_PlotHistogram, ImVec4(0.35f, 0.65f, 1.00f, 1.0f));
    ImGui::ProgressBar(loadingProgress, ImVec2(500, 8), "");
    ImGui::PopStyleColor(2);
    
    // Progress percentage
    ImGui::SetCursorPos(ImVec2(center.x - 20, center.y + 80));
    ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "%.0f%%", loadingProgress * 100);

    ImGui::End();
}

void EditorUI::RenderProjectHub(AppState& currentState, ProjectMode& projectMode, bool& showCursor) {
    showCursor = true; 
    
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.18f, 0.20f, 0.22f, 1.0f)); // Lighter dark grey for main bg
    ImGui::Begin("Hub", nullptr, flags);

    ImGui::Columns(2, "HubSplit", false);
    ImGui::SetColumnWidth(0, 320);

    // --- LEFT SIDEBAR ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f)); // Darker for sidebar
    ImGui::BeginChild("Sidebar", ImVec2(0, 0), true, ImGuiWindowFlags_NoScrollbar);
    
    ImGui::Dummy(ImVec2(0, 30));
    
    // User profile text
    ImGui::SetCursorPosX(30);
    ImGui::SetWindowFontScale(1.6f);
    ImGui::TextColored(ImVec4(0.9f, 0.9f, 0.9f, 1.0f), "Username");
    ImGui::SetWindowFontScale(1.0f);
    
    ImGui::Dummy(ImVec2(0, 40));
    
    // Navigation Buttons
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 4.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_ButtonTextAlign, ImVec2(0.1f, 0.5f)); // Left align text
    
    ImVec4 activeBtn = ImVec4(0.25f, 0.30f, 0.35f, 1.0f); 
    ImVec4 normalBtn = ImVec4(0.0f, 0.0f, 0.0f, 0.0f); // Transparent normal bg

    auto DrawNavBtn = [&](const char* label, int tabIndex) {
        ImGui::PushStyleColor(ImGuiCol_Button, selectedHubTab == tabIndex ? activeBtn : normalBtn);
        ImGui::PushStyleColor(ImGuiCol_Text, selectedHubTab == tabIndex ? ImVec4(1,1,1,1) : ImVec4(0.7f, 0.7f, 0.7f, 1.0f));
        if (ImGui::Button(label, ImVec2(280, 50))) selectedHubTab = tabIndex;
        ImGui::PopStyleColor(2);
        ImGui::Dummy(ImVec2(0, 5));
    };

    ImGui::Indent(20);
    DrawNavBtn("Setting", 0);
    DrawNavBtn("Privacy", 1);
    DrawNavBtn("Appearance", 2);
    DrawNavBtn("Accounts Setting", 3);
    ImGui::Unindent(20);
    
    ImGui::PopStyleVar(2);
    ImGui::EndChild();
    ImGui::PopStyleColor(); // Sidebar ChildBg

    ImGui::NextColumn();

    // --- RIGHT PANEL (CONTENT) ---
    ImGui::BeginChild("MainContent", ImVec2(0, 0), false);
    
    ImGui::Dummy(ImVec2(0, 20));

    if (ImGui::BeginTable("MainLayout", 2, ImGuiTableFlags_None)) {
        ImGui::TableSetupColumn("Left", ImGuiTableColumnFlags_WidthStretch, 0.45f);
        ImGui::TableSetupColumn("Right", ImGuiTableColumnFlags_WidthStretch, 0.55f);
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(0); // Left half of right panel

        // 1. Logo section
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.35f, 0.35f, 0.35f, 1.0f));
        
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 30.0f); // Circle-ish
        ImGui::Button("##LogoCircle", ImVec2(60, 60));
        ImGui::PopStyleVar();
        
        ImGui::SameLine();
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 12.0f);
        ImGui::Button("HERE Lies our logo", ImVec2(ImGui::GetContentRegionAvail().x - 10, 60));
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(3);
        
        ImGui::Dummy(ImVec2(0, 30));

        // 2. Welcome User
        ImGui::SetWindowFontScale(1.8f);
        ImGui::Text("Welcome {user}");
        ImGui::SetWindowFontScale(1.0f);

        ImGui::Dummy(ImVec2(0, 20));

        // 3. Create New Projects (Large Button)
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.40f, 0.40f, 0.40f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.1f, 0.1f, 0.1f, 1.0f)); // Dark text like in wireframe
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 16.0f);
        
        if (ImGui::Button("Create New Projects", ImVec2(ImGui::GetContentRegionAvail().x - 10, 200))) {
            showNewProjectModal = true;
        }
        
        ImGui::Dummy(ImVec2(0, 15));

        // 4. 3D and 2D Buttons
        float halfWidth = (ImGui::GetContentRegionAvail().x - 20) / 2.0f;
        ImGui::Button("3D", ImVec2(halfWidth, 150));
        ImGui::SameLine();
        ImGui::Button("2D", ImVec2(halfWidth, 150));
        
        ImGui::PopStyleVar(); // FrameRounding
        ImGui::PopStyleColor(3); // Button, Hovered, Text

        // Right Column
        ImGui::TableSetColumnIndex(1);
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.40f, 0.40f, 0.40f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.45f, 0.45f, 0.45f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.1f, 0.1f, 0.1f, 1.0f)); // Dark text
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 0.0f);
        
        // Banner Box
        ImGui::Button("Banner gambar untuk what news dll", ImVec2(ImGui::GetContentRegionAvail().x - 20, 220));
        
        ImGui::Dummy(ImVec2(0, 20));

        // YOUR Project Header
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.30f, 0.30f, 1.0f)); // Darker grey for header
        ImGui::Button("YOUR Project", ImVec2(ImGui::GetContentRegionAvail().x - 20, 120));
        ImGui::PopStyleColor(); // Restore grey

        // Carousel Background
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.0f, 0.0f, 0.0f, 0.0f));
        ImGui::BeginChild("Carousel", ImVec2(ImGui::GetContentRegionAvail().x - 20, 250), false, ImGuiWindowFlags_NoScrollbar);
        
        ImGui::Dummy(ImVec2(0, 15));

        float availableWidth = ImGui::GetContentRegionAvail().x;
        float arrowWidth = 40.0f;
        float spacing = 15.0f;
        // 3 Cards spacing logic
        float cardWidth = (availableWidth - (arrowWidth * 2) - (spacing * 4)) / 3.0f;
        
        // Left Arrow
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)); // Invisible bg
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.7f, 0.7f, 0.7f, 1.0f));
        ImGui::SetWindowFontScale(2.5f);
        ImGui::Button("<", ImVec2(arrowWidth, 160));
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor(2);
        
        ImGui::SameLine(0, spacing);

        // 3 Cards
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.50f, 0.50f, 0.50f, 1.0f)); // Light grey
        
        if(ImGui::Button("Name:Projek 1\nLast Changed:", ImVec2(cardWidth, 160))) {
            currentState = AppState::EDITOR; 
            showCursor = false; 
        }
        ImGui::SameLine(0, spacing);
        if(ImGui::Button("Name:Projek 2\nLast Changed:", ImVec2(cardWidth, 160))) {
            currentState = AppState::EDITOR; 
            showCursor = false; 
        }
        ImGui::SameLine(0, spacing);
        if(ImGui::Button("Name:Projek 3\nLast Changed:", ImVec2(cardWidth, 160))) {
            currentState = AppState::EDITOR; 
            showCursor = false; 
        }

        ImGui::PopStyleColor();
        ImGui::SameLine(0, spacing);

        // Right Arrow
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.0f, 0.0f, 0.0f, 0.0f)); // Invisible bg
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.7f, 0.7f, 0.7f, 1.0f));
        ImGui::SetWindowFontScale(2.5f);
        ImGui::Button(">", ImVec2(arrowWidth, 160));
        ImGui::SetWindowFontScale(1.0f);
        ImGui::PopStyleColor(2);
        
        ImGui::Dummy(ImVec2(0, 10));
        
        // Carousel Indicators (Circles)
        ImGui::SetCursorPosX((ImGui::GetWindowWidth() - 150) / 2.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 10.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.6f, 0.6f, 0.6f, 1.0f));
        ImGui::Button("##1", ImVec2(20, 20)); ImGui::SameLine();
        ImGui::Button("##2", ImVec2(20, 20)); ImGui::SameLine();
        ImGui::Button("##3", ImVec2(20, 20)); ImGui::SameLine();
        ImGui::Button("##4", ImVec2(20, 20)); ImGui::SameLine();
        ImGui::Button("##5", ImVec2(20, 20));
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        ImGui::EndChild();
        ImGui::PopStyleColor(); // Carousel ChildBg

        ImGui::PopStyleVar(); // FrameRounding
        ImGui::PopStyleColor(3); // Button, Hovered, Text

        ImGui::EndTable();
    }
    
    // --- CREATE PROJECT OVERLAY ---
    // If flag is active, render the Create Form INSTEAD of using a Popup
    if (showNewProjectModal) {
        // [1] DIMMER BACKGROUND
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos);
        ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.7f));
        ImGui::Begin("##Dimmer", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::End();
        ImGui::PopStyleColor();

        // [2] CREATE PROJECT WINDOW (Floating, Centered)
        ImVec2 center = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(600, 450));
        
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f); 
        
        ImGui::Begin("Create New Project", &showNewProjectModal, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking);
        
        ImGui::SetWindowFontScale(1.3f);
        ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "Create New Project");
        ImGui::SetWindowFontScale(1.0f);
        
        ImGui::Dummy(ImVec2(0, 10));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 20));
        
        ImGui::Text("Project Name");
        ImGui::Dummy(ImVec2(0, 5));
        ImGui::PushItemWidth(-1);
        
        if (projectNameBuffer != nullptr) {
             ImGui::InputTextWithHint("##Name", "Enter project name...", projectNameBuffer, 128);
        }
        
        ImGui::PopItemWidth();
        
        ImGui::Dummy(ImVec2(0, 20));
        ImGui::Text("Project Location");
        ImGui::Dummy(ImVec2(0, 5));
        
        ImGui::PushItemWidth(-120);
        
        char pathBuf[256] = {0}; 
        snprintf(pathBuf, sizeof(pathBuf), "%s", selectedPath.c_str());
        
        ImGui::InputText("##Path", pathBuf, 256, ImGuiInputTextFlags_ReadOnly);
        ImGui::PopItemWidth();
        
        ImGui::SameLine();
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.35f, 0.50f, 1.0f));
        
        if (ImGui::Button("Browse...", ImVec2(100, 0))) {
#ifdef _WIN32
            HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            IFileOpenDialog *pFileOpen;
            hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&pFileOpen));
            if (SUCCEEDED(hr)) {
                DWORD dwOptions;
                if (SUCCEEDED(pFileOpen->GetOptions(&dwOptions))) {
                    pFileOpen->SetOptions(dwOptions | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                }
                hr = pFileOpen->Show(GetForegroundWindow());
                if (SUCCEEDED(hr)) {
                    IShellItem *pItem;
                    hr = pFileOpen->GetResult(&pItem);
                    if (SUCCEEDED(hr)) {
                        PWSTR pszFilePath;                hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                        if (SUCCEEDED(hr)) {
                            char buffer[512];
                            WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, buffer, 512, NULL, NULL);
                            selectedPath = buffer;
                            CoTaskMemFree(pszFilePath);
                        }
                        pItem->Release();
                    }
                }
                pFileOpen->Release();
            }
#else
            openFolderPopup = true;
#endif
        }
        
        ImGui::PopStyleColor();
        ImGui::Dummy(ImVec2(0, 20));
        
        ImGui::Text("Project Template");
        ImGui::Dummy(ImVec2(0, 10));
        
        static int selectedTemplate = 0; // 0 = 3D, 1 = 2D
        ImGui::RadioButton("3D Project", &selectedTemplate, 0); 
        ImGui::SameLine(200);
        ImGui::RadioButton("2D Project", &selectedTemplate, 1);
        
        ImGui::Dummy(ImVec2(0, 30));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));
        
        float buttonWidth = 150;
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - buttonWidth * 2 - 30);
        
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.25f, 0.30f, 1.0f));
        if (ImGui::Button("CANCEL", ImVec2(buttonWidth, 40))) {
            showNewProjectModal = false;
        }
        ImGui::PopStyleColor();
        
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.35f, 0.65f, 1.00f, 1.0f));
        if (ImGui::Button("CREATE", ImVec2(buttonWidth, 40))) {
            if (std::string(projectNameBuffer).empty()) {
                // Warning logic...
            } else {
                LOG_INFO("Creating Project: " + std::string(projectNameBuffer));
                projectMode = (selectedTemplate == 1) ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                currentState = AppState::EDITOR;
                showCursor = false;
                showNewProjectModal = false;
            }
        }
        ImGui::PopStyleColor();
        
        ImGui::End();
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor();
    }

    ImGui::EndChild();
    ImGui::End();
    ImGui::PopStyleColor();
}
// ==================================================================================

void EditorUI::RenderFolderBrowserModal() {
    // [1] DIMMER
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos);
    ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.7f));
    ImGui::Begin("##DimmerFolder", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::End();
    ImGui::PopStyleColor();

    // [2] BROWSER WINDOW
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(700, 500));

    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 12.0f);
    
    // Use standard window, not popup
    if (ImGui::Begin("Select Folder", &showFolderBrowser, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        
        // --- HEADER ---
        ImGui::SetWindowFontScale(1.3f);
        ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "Select Project Location");
        ImGui::SetWindowFontScale(1.0f);
        
        ImGui::Dummy(ImVec2(0, 5));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));
        
        // --- DRIVE SHORTCUTS ---
        ImGui::Text("Quick Access:");
        ImGui::SameLine();
        
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.25f, 0.30f, 1.0f));
        
        // Tombol Drive (Manual karena filesystem C++ tidak punya deteksi drive cross-platform yang mudah)
        if (ImGui::Button("C:", ImVec2(60, 30))) currentPath = "C:/";
        ImGui::SameLine();
        if (ImGui::Button("D:", ImVec2(60, 30))) currentPath = "D:/";
        ImGui::SameLine();
        if (ImGui::Button("E:", ImVec2(60, 30))) currentPath = "E:/";
        ImGui::SameLine();
        
        // Tombol Home User
        if (ImGui::Button("Home", ImVec2(80, 30))) {
            #ifdef _WIN32
            char* buf = nullptr;
            size_t sz = 0;
            if (_dupenv_s(&buf, &sz, "USERPROFILE") == 0 && buf != nullptr) {
                currentPath = std::string(buf);
                free(buf);
            }
            #else
            const char* home = getenv("HOME");
            if (home) currentPath = std::string(home);
            #endif
        }
        
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        ImGui::Dummy(ImVec2(0, 10));
        
        // --- NAVIGATION BAR ---
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.20f, 0.24f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        
        // Tombol UP
        if (ImGui::Button("â¬†UP", ImVec2(70, 32))) {
            try {
                fs::path p = currentPath;
                if (p.has_parent_path() && p != p.root_path()) {
                    currentPath = p.parent_path().string();
                }
            } catch (...) {}
        }
        
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();
        
        ImGui::SameLine();
        
        // Kolom Path (Read Only)
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0.15f, 0.15f, 0.18f, 1.0f));
        ImGui::PushItemWidth(-1);
        
        char pathDisplay[512] = {0};
        if (currentPath.length() < 512) {
             #ifdef _WIN32
             strncpy_s(pathDisplay, currentPath.c_str(), 511);
             #else
             strncpy(pathDisplay, currentPath.c_str(), 511);
             #endif
        }

        ImGui::InputText("##CurrentPath", pathDisplay, 512, ImGuiInputTextFlags_ReadOnly);
        ImGui::PopItemWidth();
        ImGui::PopStyleColor();
        
        ImGui::Dummy(ImVec2(0, 10));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 5));

        // --- FOLDER LIST (CONTENT) ---
        ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_ChildRounding, 8.0f);
        
        // Area Scrollable
        ImGui::BeginChild("FolderList", ImVec2(0, -90), true);
        
        try {
            // Cek apakah path valid sebelum iterasi
            if (fs::exists(currentPath) && fs::is_directory(currentPath)) {
                bool anyFolders = false;
                
                // Iterasi folder dengan opsi skip_permission_denied
                for (const auto& entry : fs::directory_iterator(currentPath, fs::directory_options::skip_permission_denied)) {
                    // Hanya tampilkan direktori
                    if (entry.is_directory()) {
                        std::string dirName;
                        try { 
                            dirName = entry.path().filename().string(); 
                        } catch (const std::exception& e) {
                             LOG_WARN("Error reading filename: " + std::string(e.what()));
                             continue; 
                        } // Skip jika nama folder encoding error

                        // Skip folder sistem / hidden (biasanya diawali titik atau $)
                        if (dirName.empty() || dirName[0] == '$' || dirName[0] == '.') continue;

                        anyFolders = true;
                        std::string label =  dirName;
                        
                        // Style item list
                        ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2(0.0f, 0.5f));
                        
                        // Seleksi folder (Masuk ke dalam)
                        if (ImGui::Selectable(label.c_str(), false, 0, ImVec2(0, 30))) {
                            currentPath = entry.path().string();
                        }
                        ImGui::PopStyleVar();
                        
                        // Tooltip path lengkap saat hover
                        if (ImGui::IsItemHovered()) {
                            ImGui::BeginTooltip();
                            ImGui::Text("%s", entry.path().string().c_str());
                            ImGui::EndTooltip();
                        }
                    }
                }
                
                if (!anyFolders) {
                    ImGui::Dummy(ImVec2(0, 50));
                    ImGui::SetCursorPosX(ImGui::GetWindowWidth() / 2 - 60);
                    ImGui::TextDisabled("No folders found");
                }
            } else {
                ImGui::Dummy(ImVec2(0, 50));
                ImGui::SetCursorPosX(ImGui::GetWindowWidth() / 2 - 80);
                ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Invalid directory path");
            }
        } 
        catch (...) {
            // Catch-all block agar aplikasi TIDAK CRASH saat akses folder bermasalah
            ImGui::Dummy(ImVec2(0, 50));
            ImGui::SetCursorPosX(ImGui::GetWindowWidth() / 2 - 60);
            ImGui::TextColored(ImVec4(1, 0.4f, 0.4f, 1), "Access Denied");
            LOG_ERROR("Exception in Folder Browser (Read Directory)");
        }
        
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::PopStyleColor();

        // --- FOOTER BUTTONS ---
        ImGui::Dummy(ImVec2(0, 10));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));

        float buttonWidth = 180;
        // Posisikan tombol di kanan bawah
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - buttonWidth * 2 - 30);
        
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, 6.0f);
        
        // Tombol Cancel
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.25f, 0.25f, 0.30f, 1.0f));
        if (ImGui::Button("CANCEL", ImVec2(buttonWidth, 40))) {
            showFolderBrowser = false;
        }
        ImGui::PopStyleColor();
        
        ImGui::SameLine();
        
        // Tombol Select
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.35f, 0.65f, 1.00f, 1.0f));
        if (ImGui::Button("âœ“ SELECT THIS FOLDER", ImVec2(buttonWidth, 40))) {
            selectedPath = currentPath; // Simpan path ke variabel utama
            showFolderBrowser = false;  // Tutup browser
        }
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();

        ImGui::End();
    }
    
    // Kembalikan style rounding modal
    ImGui::PopStyleVar();
}

// ==================================================================================
//                          MODERN EDITOR WORKSPACE
// ==================================================================================

   void EditorUI::RenderEditorWorkspace(bool showCursor, float deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize, glm::vec2 textureSize) {
    
    // 1. Setup DockSpace
    ImGuiID dockspace_id = ImGui::GetID("MyDockSpace");

    if (firstRun) {
        ImGui::DockBuilderRemoveNode(dockspace_id);
        ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);

        ImGuiID dock_main_id = dockspace_id;
        ImGuiID dock_up;
        ImGuiID dock_down;
        ImGuiID dock_left;
        ImGuiID dock_right;
        ImGuiID dock_nvs;

        // Split Layout
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.25f, &dock_down, &dock_up);
        ImGui::DockBuilderSplitNode(dock_up, ImGuiDir_Left, 0.2f, &dock_left, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.25f, &dock_right, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.5f, &dock_nvs, &dock_main_id);

        // Dock Windows
        ImGui::DockBuilderDockWindow("Scene View", dock_main_id);
        ImGui::DockBuilderDockWindow("Hierarchy", dock_left);
        ImGui::DockBuilderDockWindow("Inspector", dock_right);
        ImGui::DockBuilderDockWindow("Console", dock_down);
        ImGui::DockBuilderDockWindow("NVS Studio - Node Canvas", dock_nvs);
        ImGui::DockBuilderDockWindow("Toolbar", dock_up); // Put toolbar on top if possible or floating

        ImGui::DockBuilderFinish(dockspace_id);
        firstRun = false;
    }

    ImGui::DockSpaceOverViewport(dockspace_id, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

    // [FIX] Define Gizmo Variables
    static ImGuizmo::OPERATION currentGizmoOperation = ImGuizmo::TRANSLATE;
    static ImGuizmo::MODE currentGizmoMode = ImGuizmo::WORLD;

    // 2. Main Menu Bar
    if (ImGui::BeginMainMenuBar()) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.35f, 0.65f, 1.00f, 1.0f));
        ImGui::Text("COGENT ENGINE");
        ImGui::PopStyleColor();
        ImGui::Separator();
        
        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Save", "Ctrl+S")) {}
            if (ImGui::MenuItem("Exit", "Alt+F4")) exit(0);
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Settings", "Ctrl+,")) {
                showSettings = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            ImGui::MenuItem("Scene", NULL, true);
            ImGui::MenuItem("Inspector", NULL, true);
            ImGui::MenuItem("Hierarchy", NULL, true);
            if (ImGui::MenuItem("Engine Settings")) {
                showSettings = true;
            }
            ImGui::EndMenu();
        }
             
        ImGui::SetCursorPosX(ImGui::GetWindowWidth() - 150);
        ImGui::TextDisabled("%.1f FPS", 1.0f / deltaTime);
        ImGui::EndMainMenuBar();
    }

    // 3. Toolbar (Top)
    ImGui::Begin("Toolbar", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoScrollbar);
        ImGui::Dummy(ImVec2(0, 4));
        
        // Gizmo Controls (Left)
        ImGui::SameLine(10);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(2, 0));
        
        // Use text representation since we don't have icons guaranteed
        if (ImGui::Button(currentGizmoOperation == ImGuizmo::TRANSLATE ? "[T] Trans" : " T ", ImVec2(60, 30))) currentGizmoOperation = ImGuizmo::TRANSLATE;
        ImGui::SameLine();
        if (ImGui::Button(currentGizmoOperation == ImGuizmo::ROTATE ? "[R] Rot" : " R ", ImVec2(60, 30))) currentGizmoOperation = ImGuizmo::ROTATE;
        ImGui::SameLine();
        if (ImGui::Button(currentGizmoOperation == ImGuizmo::SCALE ? "[S] Scale" : " S ", ImVec2(60, 30))) currentGizmoOperation = ImGuizmo::SCALE;
        
        ImGui::SameLine(220);
        if (ImGui::Button(currentGizmoMode == ImGuizmo::LOCAL ? "Local" : "Global", ImVec2(60, 30))) {
            currentGizmoMode = (currentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        }
        ImGui::PopStyleVar();

        // Play Controls (Center)
        ImGui::SameLine(ImGui::GetWindowWidth() / 2 - 65);
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.6f, 0.2f, 1.0f));
        if(ImGui::Button("PLAY", ImVec2(60, 30))) {}
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.8f, 0.2f, 0.2f, 1.0f));
        if(ImGui::Button("STOP", ImVec2(60, 30))) {}
        ImGui::PopStyleColor();
        
        // Debug Coordinates (Right)
        ImGui::SameLine(ImGui::GetWindowWidth() - 250);
        ImGui::TextDisabled("Cam: %.1f, %.1f, %.1f", camera.position.x, camera.position.y, camera.position.z);
    ImGui::End();

    // 4. Scene View (The Central Node)
    // We render the texture here!
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0)); // No padding for image
    ImGui::Begin("Scene View", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        
        // [New] Input Logic
        isSceneViewFocused = ImGui::IsWindowFocused();
        // Get Window Size for Aspect Ratio
        ImVec2 windowSize = ImGui::GetContentRegionAvail();
        
        // [FIX] Return Scene Size for Aspect Ratio Correction
        if (outSceneSize) {
            outSceneSize->x = windowSize.x;
            outSceneSize->y = windowSize.y;
        }



        if (sceneTexture) {
            // [FIX] UV Calculation for Dynamic Viewport
            // We only display the portion of the G-Buffer that we actually rendered to (the top-left corner)
            ImVec2 uv0 = ImVec2(0, 0);
            ImVec2 uv1 = ImVec2(1, 1);
            
            if (textureSize.x > 0 && textureSize.y > 0) {
                uv1.x = windowSize.x / textureSize.x;
                uv1.y = windowSize.y / textureSize.y;
                
                // Safety Clamp (Don't sample outside texture)
                if (uv1.x > 1.0f) uv1.x = 1.0f;
                if (uv1.y > 1.0f) uv1.y = 1.0f;
            }

            ImGui::Image((ImTextureID)sceneTexture, windowSize, uv0, uv1);
        } else {
             ImGui::TextDisabled("No Scene Texture Available");
        }
        
        // Gizmo Logic inside Scene Window
        if (showCursor) {
            ImGuizmo::SetDrawlist();
            ImGuizmo::Enable(true);
            
            ImVec2 windowPos = ImGui::GetWindowPos();
            ImVec2 windowSize = ImGui::GetWindowSize();
            ImGuizmo::SetRect(windowPos.x, windowPos.y, windowSize.x, windowSize.y);

            // Calculate formatted Camera Matrices
            glm::mat4 viewMatrix = camera.getViewMatrix();
            glm::mat4 projectionMatrix = glm::perspective(glm::radians(45.0f), windowSize.x / windowSize.y, 0.1f, 1000.0f);
            projectionMatrix[1][1] *= -1; 
            
            // Removed ImGuizmo::DrawGrid since we now have a native 3D Grid Pipeline

            ImGuizmo::Manipulate(
                glm::value_ptr(viewMatrix),
                glm::value_ptr(projectionMatrix),
                currentGizmoOperation,
                currentGizmoMode,
                glm::value_ptr(selectedObject.model)
            );
        }

        // [FIX] Spawn Context Menu (Inside Scene View)
        // Now safe because we are inside NewFrame() and inside a Window
        if (showCursor && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && ImGui::IsWindowHovered()) {
            ImGui::OpenPopup("SpawnContext");
        }

        if (ImGui::BeginPopup("SpawnContext")) {
            ImGui::Text("Add Object");
            ImGui::Separator();
            
            if (ImGui::MenuItem("Cube"))    { if(onSpawn) onSpawn(0); }
            if (ImGui::MenuItem("Sphere"))  { if(onSpawn) onSpawn(1); }
            if (ImGui::MenuItem("Capsule")) { if(onSpawn) onSpawn(2); }
            ImGui::Separator();
            if (ImGui::MenuItem("Sun (Light)")) { if(onSpawn) onSpawn(3); } // [FIX] Add Sun
            
            ImGui::EndPopup();
        }

    ImGui::End();
    ImGui::PopStyleVar(); // [FIX] Pop WindowPadding pushed at line 888
    // Setup for Gizmo Logic
    // 5. Inspector Panel
    ImGui::Begin("Inspector");
        if (selectedObject.id != -1 && selectedIndex >= 0 && selectedIndex < gameObjects.size()) {
            // [NEW] Object Header like Unity
            bool isActive = true;
            ImGui::Checkbox("##Active", &isActive);
            ImGui::SameLine();
            ImGui::SetWindowFontScale(1.2f);
            ImGui::Text("%s", gameObjects[selectedIndex].name.c_str());
            ImGui::SetWindowFontScale(1.0f);
            
            ImGui::Dummy(ImVec2(0, 10));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 10));
            
            // Transform Section
            if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                // Decompose matrix to display values in DragFloat
                float matrixTranslation[3], matrixRotation[3], matrixScale[3];
                ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(selectedObject.model), matrixTranslation, matrixRotation, matrixScale);
                
                bool valuesChanged = false;
                
                ImGui::PushItemWidth(-1);
                ImGui::Text("Position");
                if (ImGui::DragFloat3("##pos", matrixTranslation, 0.1f)) valuesChanged = true;
                
                ImGui::Dummy(ImVec2(0, 5));
                ImGui::Text("Rotation");
                if (ImGui::DragFloat3("##rot", matrixRotation, 0.1f)) valuesChanged = true;
                
                ImGui::Dummy(ImVec2(0, 5));
                ImGui::Text("Scale");
                if (ImGui::DragFloat3("##scl", matrixScale, 0.1f)) valuesChanged = true;
                ImGui::PopItemWidth();
                
                // Recompose matrix if values changed via UI
                if (valuesChanged) {
                    ImGuizmo::RecomposeMatrixFromComponents(matrixTranslation, matrixRotation, matrixScale, glm::value_ptr(selectedObject.model));
                }
            }
            
            ImGui::Dummy(ImVec2(0, 15));

            // Material Section
            if (ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Albedo Color");
                ImGui::ColorEdit4("##picker", glm::value_ptr(selectedObject.color));
            }

            ImGui::Dummy(ImVec2(0, 30));
            
            // Add Component Button
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 10));
            float btnWidth = 200.0f;
            ImGui::SetCursorPosX((ImGui::GetWindowWidth() - btnWidth) * 0.5f);
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.2f, 0.2f, 1.0f));
            if (ImGui::Button("Add Component", ImVec2(btnWidth, 35))) {
                // Dummy for now
            }
            ImGui::PopStyleColor();
        } else {
            ImGui::TextDisabled("No object selected.");
            ImGui::Dummy(ImVec2(0, 20));
            ImGui::SetWindowFontScale(1.1f);
            ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "SCENE SETTINGS");
            ImGui::SetWindowFontScale(1.0f);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 10));
            
            if (ImGui::CollapsingHeader("Environment", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::Text("Background Color");
                ImGui::ColorEdit3("##bg_color", glm::value_ptr(sceneBackgroundColor));
            }
        }
    ImGui::End();

    // 5. Hierarchy
    RenderHierarchy(gameObjects, selectedIndex, camera, onSpawn);

    // 6. Console
    RenderConsole();
    
    // 7. Inspector (with Phase 3 PropertyInspector)
    ImGui::Begin("Inspector");
    if (selectedIndex >= 0 && selectedIndex < gameObjects.size()) {
        propertyInspector.Clear();
        
        // Dynamically create cards based on selected object
        Cogent::Editor::UI::InspectorCard transformCard;
        transformCard.headerName = "Transform";
        transformCard.AddField("Position", Cogent::Editor::UI::PropertyType::VECTOR3, glm::value_ptr(gameObjects[selectedIndex].model[3]));
        
        Cogent::Editor::UI::InspectorCard meshCard;
        meshCard.headerName = "GameObject Data";
        meshCard.AddField("Name", Cogent::Editor::UI::PropertyType::STRING, &gameObjects[selectedIndex].name);
        
        propertyInspector.AddCard(transformCard);
        propertyInspector.AddCard(meshCard);
        
        // Let PropertyInspector render real ImGui widgets
        propertyInspector.RenderImGui();
    } else {
        ImGui::TextDisabled("Select an object to inspect.");
    }
    ImGui::End();

    // 8. NVS Studio (Phase 3 NodeCanvas)
    nodeCanvas.RenderImGui();
}

// Tambahkan parameter list object dan index yang dipilih
void EditorUI::RenderHierarchy(std::vector<GameObject>& objects, int& selectedIndex, Camera& camera, std::function<void(int)> onSpawn) {
    ImGui::Begin("Hierarchy");
    
    // Search Bar
    ImGui::PushItemWidth(-1);
    ImGui::InputTextWithHint("##HierarchySearch", "Search...", hierarchySearchBuffer, 128);
    ImGui::PopItemWidth();
    ImGui::Dummy(ImVec2(0, 5));
    
    // [New] Explicit Create Button
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.2f, 0.2f, 1.0f));
    if (ImGui::Button("+ Add Object", ImVec2(-1, 0))) {
        ImGui::OpenPopup("HierarchyContextMenu");
    }
    ImGui::PopStyleColor();
    ImGui::Separator();
    
    // [New] Context Menu
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsAnyItemHovered()) {
        ImGui::OpenPopup("HierarchyContextMenu");
    }

    if (ImGui::BeginPopup("HierarchyContextMenu")) {
        ImGui::TextDisabled("Create Object");
        ImGui::Separator();
        if (ImGui::MenuItem("Cube")) { if(onSpawn) onSpawn(0); }
        if (ImGui::MenuItem("Sphere")) { if(onSpawn) onSpawn(1); }
        if (ImGui::MenuItem("Capsule")) { if(onSpawn) onSpawn(2); } 
        ImGui::Separator();
        if (ImGui::MenuItem("Sun Light")) { if(onSpawn) onSpawn(3); } 
        ImGui::EndPopup();
    }
    
    ImGui::BeginChild("HierarchyList", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
    
    // Loop semua object
    std::string searchStr = hierarchySearchBuffer;
    // convert to lowercase for case-insensitive search
    for (char& c : searchStr) c = std::tolower(c);
    
    for (int i = 0; i < objects.size(); i++) {
        std::string objNameLower = objects[i].name;
        for (char& c : objNameLower) c = std::tolower(c);
        
        // Filter logic
        if (!searchStr.empty() && objNameLower.find(searchStr) == std::string::npos) {
            continue;
        }
        
        ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
        if (selectedIndex == i) {
            flags |= ImGuiTreeNodeFlags_Selected;
        }

        // Determine icon based on object type or name (simple logic)
        std::string icon = "[O]"; // Default icon
        if (objects[i].name.find("Light") != std::string::npos || objects[i].name.find("Sun") != std::string::npos) {
            icon = "[*]";
        }

        std::string label = icon + " " + objects[i].name;
        ImGui::TreeNodeEx((void*)(intptr_t)i, flags, "%s", label.c_str());

        if (ImGui::IsItemClicked()) {
            selectedIndex = i;
            
            // [New] Focus Camera on Click
            glm::vec3 objPos = glm::vec3(objects[i].model[3]);
            camera.Focus(objPos, 5.0f);
        }
    }
    
    // Klik area kosong untuk unselect
    if (ImGui::IsMouseDown(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered()) {
        selectedIndex = -1;
    }
    
    ImGui::EndChild();
    ImGui::End();
}

void EditorUI::RenderConsole() {
    ImGui::Begin("Console");
    if (ImGui::Button("Clear")) consoleLogs.clear();
    ImGui::SameLine();
    ImGui::Text("Log Count: %zu", consoleLogs.size());
    ImGui::Separator();
    
    ImGui::BeginChild("ScrollingRegion", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);
    for (const auto& log : consoleLogs) {
        ImVec4 color = ImVec4(1,1,1,1);
        if (log.find("[INFO]") != std::string::npos) color = ImVec4(1,1,1,1);
        else if (log.find("[WARN]") != std::string::npos) color = ImVec4(1,1,0,1);
        else if (log.find("[ERROR]") != std::string::npos) color = ImVec4(1,0.4f,0.4f,1);
        else if (log.find("[FATAL]") != std::string::npos) color = ImVec4(1,0,0,1);
        
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(log.c_str());
        ImGui::PopStyleColor();
    }
    
    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0f);
        
    ImGui::EndChild();
    ImGui::End();
}

// ==================================================================================
//                              SETTINGS PANEL
// ==================================================================================
void EditorUI::RenderSettingsPanel() {
    ImGui::SetNextWindowSize(ImVec2(900, 600), ImGuiCond_FirstUseEver);
    if (ImGui::Begin("Engine Settings", &showSettings, ImGuiWindowFlags_NoCollapse)) {
        
        // Split layout for Settings (Left: Categories, Right: Options)
        ImGui::BeginChild("SettingsTabs", ImVec2(200, 0), true);
        
        const char* tabs[] = { "Graphics", "Editor", "Workspace", "Audio", "Physics", "AI Runtime", "Network", "Build", "Plugin", "Asset Pipeline" };
        for (int i = 0; i < IM_ARRAYSIZE(tabs); i++) {
            bool selected = (selectedSettingsTab == i);
            if (ImGui::Selectable(tabs[i], selected, 0, ImVec2(0, 30))) {
                selectedSettingsTab = i;
            }
        }
        ImGui::EndChild();
        
        ImGui::SameLine();
        
        ImGui::BeginChild("SettingsContent", ImVec2(0, 0), true);
        ImGui::PushItemWidth(300);
        
        ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.0f, 1.0f), "%s Settings", tabs[selectedSettingsTab]);
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));
        
        if (selectedSettingsTab == 0) { // Graphics
            ImGui::Text("Renderer API");
            const char* apis[] = { "Vulkan", "DirectX 12 (Experimental)" };
            ImGui::Combo("##API", &config_RendererAPI, apis, IM_ARRAYSIZE(apis));
            
            ImGui::Dummy(ImVec2(0, 5));
            ImGui::Text("GPU Selection");
            const char* gpus[] = { "Auto (High Performance)", "NVIDIA GeForce RTX 4090", "Intel(R) UHD Graphics" }; // Mock for now
            ImGui::Combo("##GPU", &config_GPUSelection, gpus, IM_ARRAYSIZE(gpus));
            
            ImGui::Dummy(ImVec2(0, 5));
            ImGui::Checkbox("Fullscreen", &config_Fullscreen);
            ImGui::Checkbox("VSync", &config_VSync);
            
            ImGui::Dummy(ImVec2(0, 10));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 5));
            
            ImGui::Text("Advanced Features");
            ImGui::Checkbox("Ray Tracing (Hardware)", &config_RayTracing);
            ImGui::Checkbox("Global Illumination", &config_GlobalIllumination);
            ImGui::Checkbox("Frame Generation", &config_FrameGen);
            
            ImGui::Dummy(ImVec2(0, 5));
            ImGui::Text("Texture Quality");
            const char* texQual[] = { "Low", "Medium", "High", "Ultra" };
            ImGui::Combo("##Tex", &config_TextureQuality, texQual, IM_ARRAYSIZE(texQual));
            
            ImGui::SliderFloat("Render Scale", &config_RenderScale, 0.5f, 2.0f, "%.2fx");
        } else if (selectedSettingsTab == 1) { // Editor
            ImGui::Text("Theme (Requires Restart)");
            ImGui::Button("AAA Dark (Active)", ImVec2(150, 30));
            
            ImGui::Dummy(ImVec2(0, 10));
            ImGui::Text("UI Scale");
            static float uiScale = 1.0f;
            if (ImGui::SliderFloat("##UIScale", &uiScale, 0.5f, 2.0f, "%.1fx")) {
                // Changing UI scale dynamically in ImGui can be tricky, needs font reloading.
            }
        } else {
            ImGui::TextDisabled("Settings for this category are under construction.");
        }
        
        ImGui::PopItemWidth();
        ImGui::EndChild();
    }
    ImGui::End();
}
