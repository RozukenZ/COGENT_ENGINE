#define NOMINMAX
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
#include "../Scene/SceneSerializer.hpp"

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
    // [OLD BUG] ImGuiConfigFlags_NavEnableKeyboard made ImGui hijack Arrow keys / Spacebar & set WantCaptureKeyboard=true:
    // io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // Enable Docking

    // 3. Load Clean Sans-Serif Typography & Apply Obsidian/Gold Theme
    Cogent::Editor::Theme::LoadEditorFonts(io);
    ApplyModernDarkTheme();

    // 4. Subscribe to Logger (thread-safe with consoleLogsMutex)
    Cogent::Core::Logger::Get().AddCallback([this](const std::string& msg) {
        std::lock_guard<std::mutex> lock(consoleLogsMutex);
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

    // Register Quick Command Palette Actions (preserving all existing commands + adding Obsidian Editor actions)
    auto& cmd = Cogent::Editor::UI::UIContext::Get().GetCommandPalette();
    cmd.RegisterCommand("file.save", "Save Scene", "Ctrl+S", [this](){ LOG_INFO("Command: Save Scene Executed"); PushToast("Scene Saved", sceneFilePath, 0); });
    cmd.RegisterCommand("edit.undo", "Undo Action", "Ctrl+Z", [this](){ LOG_INFO("Command: Undo Executed"); PushToast("Undo Triggered", "", 0); });
    cmd.RegisterCommand("create.cube", "Create 3D Cube", "Ctrl+Shift+C", [this](){ LOG_INFO("Command: Create Cube Executed"); PushToast("Spawn Cue: Cube", "Use Scene View right-click or Content Browser", 0); });
    cmd.RegisterCommand("bp.open", "Open Blueprint Editor", "Ctrl+B", [this](){ activeCenterTab = 1; ImGui::SetWindowFocus("PlayerController.bp"); PushToast("Blueprint Opened", "PlayerController.bp", 0); });
    cmd.RegisterCommand("render.lighting", "Rebuild Lighting", "Shift+L", [this](){ PushToast("Lighting Rebuilt", "3-Cascade CSM + Clustered Lights Updated", 0); });
    cmd.RegisterCommand("tools.build", "Build & Export Project", "Ctrl+Shift+B", [this](){ showBuildExportModal = true; });
    cmd.RegisterCommand("tools.import", "Asset & Material Importer", "Ctrl+I", [this](){ showAssetImporterModal = true; });
    cmd.RegisterCommand("view.settings", "Open Engine Settings", "Ctrl+,", [this](){ showSettings = true; });

    // Default Blueprint Graph (Reference #4: Event Tick / Input Axis -> Branch -> Move Character -> Trigger VFX)
    /* [OLD UI] Previous 2-node mock preserved:
    auto& nodeBegin = nodeCanvas.CreateNode("Event BeginPlay", {100.0f, 200.0f});
    nodeCanvas.AddPinToNode(nodeBegin.id, "Exec Out", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);
    auto& nodePrint = nodeCanvas.CreateNode("Print String", {500.0f, 200.0f});
    nodeCanvas.AddPinToNode(nodePrint.id, "Exec In", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::EXEC);
    nodeCanvas.AddPinToNode(nodePrint.id, "Message", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::STRING);
    nodeCanvas.ConnectPins(100, 101);
    */
    auto& nEvent = nodeCanvas.CreateNode("Event Tick", {60.0f, 90.0f});
    nodeCanvas.AddPinToNode(nEvent.id, "Exec Out", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);   // 100
    nodeCanvas.AddPinToNode(nEvent.id, "DeltaTime", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::FLOAT); // 101

    auto& nInput = nodeCanvas.CreateNode("Input Axis \"Move\"", {60.0f, 230.0f});
    nodeCanvas.AddPinToNode(nInput.id, "AxisValue", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::FLOAT); // 102
    nodeCanvas.AddPinToNode(nInput.id, "Direction", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::VECTOR3); // 103

    auto& nBranch = nodeCanvas.CreateNode("Branch", {310.0f, 105.0f});
    nodeCanvas.AddPinToNode(nBranch.id, "Exec In", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::EXEC);    // 104
    nodeCanvas.AddPinToNode(nBranch.id, "Condition", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::FLOAT); // 105
    nodeCanvas.AddPinToNode(nBranch.id, "True", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);      // 106
    nodeCanvas.AddPinToNode(nBranch.id, "False", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);     // 107

    auto& nMove = nodeCanvas.CreateNode("Move Character", {570.0f, 105.0f});
    nodeCanvas.AddPinToNode(nMove.id, "Exec In", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::EXEC);      // 108
    nodeCanvas.AddPinToNode(nMove.id, "Direction", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::VECTOR3); // 109
    nodeCanvas.AddPinToNode(nMove.id, "Exec Out", Cogent::Editor::UI::PinType::OUTPUT, Cogent::Editor::UI::DataType::EXEC);    // 110

    auto& nVfx = nodeCanvas.CreateNode("Trigger VFX", {820.0f, 105.0f});
    nodeCanvas.AddPinToNode(nVfx.id, "Exec In", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::EXEC);       // 111
    nodeCanvas.AddPinToNode(nVfx.id, "Emitter", Cogent::Editor::UI::PinType::INPUT, Cogent::Editor::UI::DataType::STRING);     // 112

    nodeCanvas.ConnectPins(100, 104); // EXEC (Gold): Event Tick -> Branch
    nodeCanvas.ConnectPins(102, 105); // FLOAT (Blue): Input Axis -> Branch
    nodeCanvas.ConnectPins(106, 108); // EXEC (Gold): Branch(True) -> Move Character
    nodeCanvas.ConnectPins(103, 109); // VEC3 (Violet): Input Direction -> Move Character
    nodeCanvas.ConnectPins(110, 111); // EXEC (Gold): Move Character -> Trigger VFX
}

// [FIX] Parameter fungsi ditambahkan: onSpawn callback, outSceneSize, textureSize
void EditorUI::Update(AppState& currentState, ProjectMode& projectMode, bool& showCursor, float& deltaTime, Camera& camera, ObjectPushConstant& selectedObject, std::vector<GameObject>& gameObjects, int& selectedIndex, VkDescriptorSet sceneTexture, std::function<void(int)> onSpawn, glm::vec2* outSceneSize, glm::vec2 textureSize) {
    
    // 1. Setup Frame ImGui
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplGlfw_NewFrame();
    ImGui::NewFrame();
    // [FIX] Previously NEVER called ImGuizmo::BeginFrame(), so ImGuizmo could not process any mouse click or drag!
    ImGuizmo::BeginFrame();

    // 2. Setup Fullscreen Window Docking (Opsional tapi bagus untuk Editor)
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    
    // [OLD BUG] Rendered propertyInspector & nodeCanvas OUTSIDE any ImGui window even on LOADING & PROJECT_MENU,
    // AND dereferenced stale raw pointers into gameObjects after vector reallocation (UAF crash!):
    // propertyInspector.RenderImGui();
    // nodeCanvas.RenderImGui();

    // 10. Floating Panels — Quick Command Palette (Ctrl+K or Ctrl+Shift+P, Reference #6)
    if ((ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_P)) ||
        (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K))) {
        showCommandPalette = true;
    }

    if (showCommandPalette) {
        ImGui::OpenPopup("Quick Command Palette");
    }

    /* [OLD UI] Previous plain Command Palette preserved:
    if (ImGui::BeginPopupModal("Command Palette", &showCommandPalette, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.0f, 1.0f), ">");
        ...
    }
    */
    {
        namespace Theme = Cogent::Editor::Theme;
        namespace C = Theme::Colors;
        ImVec2 cpCenter = ImGui::GetMainViewport()->GetCenter();
        ImGui::SetNextWindowPos(ImVec2(cpCenter.x, cpCenter.y - 110.0f), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(540.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.0f, 14.0f));

        if (ImGui::BeginPopupModal("Quick Command Palette", &showCommandPalette, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_AlwaysAutoResize)) {
            ImDrawList* cpDl = ImGui::GetWindowDrawList();
            ImVec2 pMin = ImGui::GetWindowPos();
            ImVec2 pMax(pMin.x + ImGui::GetWindowWidth(), pMin.y + ImGui::GetWindowHeight());
            Theme::DrawHairlineGoldTop(cpDl, pMin, pMax, 1.5f);

            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::TextPrimary, "Quick Command Palette");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::SameLine(ImGui::GetWindowWidth() - 95.0f);
            ImGui::TextColored(C::TextMuted, "Ctrl+K");
            ImGui::SameLine(ImGui::GetWindowWidth() - 40.0f);
            if (Theme::SecondaryButton("X", ImVec2(24.0f, 22.0f))) {
                showCommandPalette = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::Dummy(ImVec2(0, 6));
            static char searchBuffer[128] = "";
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            ImGui::PushItemWidth(-1.0f);
            ImGui::InputTextWithHint("##cmd_search", "Search engine actions or tools...", searchBuffer, sizeof(searchBuffer));
            ImGui::PopItemWidth();
            ImGui::Dummy(ImVec2(0, 6));

            auto results = Cogent::Editor::UI::UIContext::Get().GetCommandPalette().Search(std::string(searchBuffer));
            static int selCmd = 0;
            if (selCmd >= static_cast<int>(results.size())) selCmd = 0;

            for (int r = 0; r < static_cast<int>(results.size()); ++r) {
                const auto& res = results[r];
                bool isSel = (r == selCmd);
                ImVec2 rowMin = ImGui::GetCursorScreenPos();
                float rowW = ImGui::GetContentRegionAvail().x;
                ImVec2 rowMax(rowMin.x + rowW, rowMin.y + 32.0f);

                ImGui::PushID(r);
                bool clicked = ImGui::InvisibleButton("##CmdRow", ImVec2(rowW, 32.0f));
                bool hov = ImGui::IsItemHovered();
                ImGui::PopID();
                if (hov) selCmd = r;

                if (isSel) {
                    cpDl->AddRectFilled(rowMin, rowMax, C::ToU32(C::GoldSubtle), 4.0f);
                    cpDl->AddRect(rowMin, rowMax, C::ToU32(C::GoldPrimary), 4.0f, 0, 1.2f);
                    Theme::DrawGoldLeftBar(cpDl, rowMin, rowMax, 2.5f);
                } else if (hov) {
                    cpDl->AddRectFilled(rowMin, rowMax, C::ToU32(C::HoverNeutral), 4.0f);
                }

                cpDl->AddText(ImVec2(rowMin.x + 12.0f, rowMin.y + 8.0f),
                              isSel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextPrimary),
                              res.command->displayName.c_str());

                if (!res.command->shortcut.empty()) {
                    ImVec2 scSz = ImGui::CalcTextSize(res.command->shortcut.c_str());
                    ImVec2 b0(rowMax.x - scSz.x - 16.0f, rowMin.y + 6.0f);
                    ImVec2 b1(rowMax.x - 6.0f, rowMax.y - 6.0f);
                    cpDl->AddRectFilled(b0, b1, C::ToU32(C::SurfaceL2), 3.0f);
                    cpDl->AddRect(b0, b1, C::ToU32(C::BorderDefault), 3.0f);
                    cpDl->AddText(ImVec2(b0.x + 5.0f, b0.y + 2.0f), C::ToU32(C::TextSecondary), res.command->shortcut.c_str());
                }

                if (clicked) {
                    res.command->executeCallback();
                    showCommandPalette = false;
                    searchBuffer[0] = '\0';
                    ImGui::CloseCurrentPopup();
                }
            }

            if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                showCommandPalette = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
        ImGui::PopStyleColor(2);
    }
    
    if (showSettings) {
        RenderSettingsPanel();
    }
    if (showBuildExportModal) {
        RenderBuildExportModal();
    }
    if (showAssetImporterModal) {
        RenderAssetImporterModal();
    }
    if (showUnsavedChangesModal) {
        RenderUnsavedChangesModal();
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
            // [OLD BUG] Logged every frame in ProjectHub:
            // LOG_INFO("RenderProjectHub Finished");
        } catch (const std::exception& e) {
            LOG_ERROR("Exception in ProjectHub: " + std::string(e.what()));
        }
    } 
    else if (currentState == AppState::EDITOR) {
        // [FIX] Passing data Camera & Object ke Workspace
        // Agar Gizmo dan Inspector bisa bekerja!
        RenderEditorWorkspace(showCursor, deltaTime, camera, selectedObject, gameObjects, selectedIndex, sceneTexture, onSpawn, outSceneSize, textureSize);
    }

    // 3b. Render Non-Blocking Obsidian/Gold Toasts overlay
    RenderToasts(deltaTime);

    // 4. Render Draw Data
    // [OLD BUG] Logged twice every frame:
    // LOG_INFO("ImGui::Render() Starting...");
    ImGui::Render();
    // LOG_INFO("ImGui::Render() Finished");
}

void EditorUI::Draw(VkCommandBuffer commandBuffer) {
    // [OLD BUG] Logged twice every frame:
    // LOG_INFO("EditorUI::Draw called");
    if (ImGui::GetDrawData()) {
        ImGui_ImplVulkan_RenderDrawData(ImGui::GetDrawData(), commandBuffer);
        // LOG_INFO("ImGui_ImplVulkan_RenderDrawData Finished");
    } else {
        LOG_WARN("ImGui::GetDrawData() returned NULL!");
    }
}

void EditorUI::Cleanup(VkDevice device) {
    // [FIX] Unregister Logger callback BEFORE EditorUI is destroyed (prevents UAF in main.cpp:42!)
    Cogent::Core::Logger::Get().ClearCallbacks();
    Cogent::Editor::UI::UIContext::Get().Shutdown();
    if (ImGui::GetCurrentContext() != nullptr) {
        ImGui_ImplVulkan_Shutdown();
        ImGui_ImplGlfw_Shutdown();
        ImGui::DestroyContext();
    }
    if (imguiPool != VK_NULL_HANDLE && device != VK_NULL_HANDLE) {
        vkDestroyDescriptorPool(device, imguiPool, nullptr);
        imguiPool = VK_NULL_HANDLE;
    }
}

// ==================================================================================
//                  OBSIDIAN BLACK, CHARCOAL GRAY & HAIRLINE METALLIC GOLD
// ==================================================================================

void EditorUI::ApplyModernDarkTheme() {
    // [OLD UI] Previous flat grey + electric blue theme replaced by centralized ThemeTokens.hpp:
    // ImGuiStyle& style = ImGui::GetStyle();
    // style.WindowPadding     = ImVec2(10.0f, 10.0f);
    // style.FramePadding      = ImVec2(8.0f, 6.0f);
    // ... (electric blue ImVec4(0.00f, 0.44f, 0.88f, 1.00f) accents)
    Cogent::Editor::Theme::ApplyObsidianGoldTheme(ImGui::GetStyle());
}

// ==================================================================================
//                              MODERN RENDER FUNCTIONS
// ==================================================================================

void EditorUI::RenderLoadingScreen(AppState& currentState) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    ImGui::Begin("Loading", nullptr, flags);

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImDrawList* dl = ImGui::GetWindowDrawList();

    // Subtle hairline architectural grid lines on Obsidian backdrop
    ImVec2 vpMin = ImGui::GetMainViewport()->Pos;
    ImVec2 vpMax(vpMin.x + ImGui::GetMainViewport()->Size.x, vpMin.y + ImGui::GetMainViewport()->Size.y);
    for (float x = vpMin.x; x < vpMax.x; x += 64.0f) {
        dl->AddLine(ImVec2(x, vpMin.y), ImVec2(x, vpMax.y), IM_COL32(31, 35, 41, 60), 1.0f);
    }
    for (float y = vpMin.y; y < vpMax.y; y += 64.0f) {
        dl->AddLine(ImVec2(vpMin.x, y), ImVec2(vpMax.x, y), IM_COL32(31, 35, 41, 60), 1.0f);
    }

    // Geometric wireframe gold emblem
    Theme::DrawWireframePolyhedronLogo(dl, ImVec2(center.x, center.y - 125.0f), 34.0f);

    // [OLD UI] Blue layered glow text & blue progress bar:
    // ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.15f, 0.45f, 0.85f, 0.3f));
    // ImGui::TextColored(ImVec4(0.35f, 0.65f, 1.00f, 1.0f), "COGENT ENGINE");
    // ImGui::ProgressBar(loadingProgress, ImVec2(500, 8), "");

    if (Theme::GetFonts().display) ImGui::PushFont(Theme::GetFonts().display);
    const char* title = "COGENT ENGINE";
    float titleW = ImGui::CalcTextSize(title).x;
    ImGui::SetCursorScreenPos(ImVec2(center.x - titleW * 0.5f, center.y - 72.0f));
    ImGui::TextColored(C::TextPrimary, "%s", title);
    if (Theme::GetFonts().display) ImGui::PopFont();

    const char* subtitle = "v2.0  |  Obsidian Core  |  Vulkan Deferred & Blueprint Runtime";
    float subW = ImGui::CalcTextSize(subtitle).x;
    ImGui::SetCursorScreenPos(ImVec2(center.x - subW * 0.5f, center.y - 34.0f));
    ImGui::TextColored(C::TextSecondary, "%s", subtitle);

    // Animated progress (logic preserved identically)
    loadingProgress += 0.008f;
    if (loadingProgress >= 1.0f) {
        loadingProgress = 1.0f;
        currentState = AppState::PROJECT_MENU;
    }

    const char* loadingTexts[] = {
        "Initializing Vulkan Renderer...",
        "Loading Core Modules...",
        "Preparing Workspace...",
        "Almost Ready..."
    };
    int textIndex = static_cast<int>(loadingProgress * 4) % 4;
    float barW = 460.0f;
    ImGui::SetCursorScreenPos(ImVec2(center.x - barW * 0.5f, center.y + 24.0f));
    ImGui::TextColored(C::TextSecondary, "%s", loadingTexts[textIndex]);

    char pctBuf[16];
    snprintf(pctBuf, sizeof(pctBuf), "%.0f%%", loadingProgress * 100.0f);
    float pctW = ImGui::CalcTextSize(pctBuf).x;
    ImGui::SameLine();
    ImGui::SetCursorScreenPos(ImVec2(center.x + barW * 0.5f - pctW, center.y + 24.0f));
    ImGui::TextColored(C::GoldPrimary, "%s", pctBuf);

    ImGui::SetCursorScreenPos(ImVec2(center.x - barW * 0.5f, center.y + 50.0f));
    Theme::DrawGoldProgressBar(loadingProgress, ImVec2(barW, 5.0f));

    ImGui::End();
    ImGui::PopStyleColor();
}

void EditorUI::RenderProjectHub(AppState& currentState, ProjectMode& projectMode, bool& showCursor) {
    showCursor = true;
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    /* [OLD UI] Previous wireframe Project Hub preserved verbatim:
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove;
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.18f, 0.20f, 0.22f, 1.0f));
    ImGui::Begin("Hub", nullptr, flags);
    ImGui::Columns(2, "HubSplit", false);
    ImGui::SetColumnWidth(0, 320);
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.12f, 0.12f, 0.14f, 1.0f));
    ImGui::BeginChild("Sidebar", ImVec2(0, 0), true, ImGuiWindowFlags_NoScrollbar);
    ... DrawNavBtn("Setting", 0) ... DrawNavBtn("Accounts Setting", 3) ...
    ImGui::Button("HERE Lies our logo", ...);
    ImGui::Text("Welcome {user}");
    if (ImGui::Button("Create New Projects", ...)) showNewProjectModal = true;
    ImGui::Button("3D", ...); ImGui::Button("2D", ...);
    ImGui::Button("Banner gambar untuk what news dll", ...);
    ImGui::Button("YOUR Project", ...);
    if(ImGui::Button("Name:Projek 1\nLast Changed:", ...)) { currentState = AppState::EDITOR; showCursor = false; }
    if(ImGui::Button("Name:Projek 2\nLast Changed:", ...)) { currentState = AppState::EDITOR; showCursor = false; }
    if(ImGui::Button("Name:Projek 3\nLast Changed:", ...)) { currentState = AppState::EDITOR; showCursor = false; }
    */

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);

    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
    ImGui::Begin("Hub", nullptr, flags);

    const float sidebarW = 228.0f;
    const float totalH = ImGui::GetContentRegionAvail().y;

    // --- LEFT SIDEBAR (OBSIDIAN + HAIRLINE RIGHT DIVIDER + GOLD ACTIVE INDICATOR) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::PushStyleColor(ImGuiCol_Border, C::BorderDefault);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("HubSidebar", ImVec2(sidebarW, totalH), true, ImGuiWindowFlags_NoScrollbar);
    {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 sbMin = ImGui::GetWindowPos();

        // Top Wireframe Gold Emblem
        Theme::DrawWireframePolyhedronLogo(dl, ImVec2(sbMin.x + sidebarW * 0.5f, sbMin.y + 44.0f), 22.0f);
        ImGui::Dummy(ImVec2(0.0f, 82.0f));

        // Subtle horizontal divider under logo
        dl->AddLine(ImVec2(sbMin.x + 18.0f, sbMin.y + 78.0f), ImVec2(sbMin.x + sidebarW - 18.0f, sbMin.y + 78.0f), C::ToU32(C::BorderSubtle), 1.0f);

        struct NavItem { const char* icon; const char* label; int id; };
        const NavItem navItems[] = {
            { "[P]", "Projects",    0 },
            { "[T]", "Templates",   1 },
            { "[B]", "Blueprints",  2 },
            { "[M]", "Marketplace", 3 },
            { "[L]", "Learn",       4 },
            { "[S]", "Settings",    5 }
        };

        for (const auto& item : navItems) {
            bool active = (selectedHubTab == item.id);
            ImVec2 rowMin = ImGui::GetCursorScreenPos();
            ImVec2 rowMax(rowMin.x + sidebarW - 1.0f, rowMin.y + 40.0f);

            ImGui::PushID(item.id);
            if (ImGui::InvisibleButton("##HubNavBtn", ImVec2(sidebarW - 1.0f, 40.0f))) {
                selectedHubTab = item.id;
                if (item.id == 5) showSettings = true;
            }
            bool hovered = ImGui::IsItemHovered();
            ImGui::PopID();

            if (active) {
                dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::SurfaceL2));
                Theme::DrawGoldLeftBar(dl, rowMin, rowMax, 2.5f);
            } else if (hovered) {
                dl->AddRectFilled(rowMin, rowMax, C::ToU32(C::HoverNeutral));
            }

            ImU32 iconCol = active ? C::ToU32(C::GoldPrimary) : C::ToU32(C::TextMuted);
            ImU32 textCol = active ? C::ToU32(C::GoldHover) : (hovered ? C::ToU32(C::TextPrimary) : C::ToU32(C::TextSecondary));
            dl->AddText(ImVec2(rowMin.x + 20.0f, rowMin.y + 12.0f), iconCol, item.icon);
            if (active && Theme::GetFonts().semibold) {
                dl->AddText(Theme::GetFonts().semibold, 15.0f, ImVec2(rowMin.x + 50.0f, rowMin.y + 12.0f), textCol, item.label);
            } else {
                dl->AddText(ImVec2(rowMin.x + 50.0f, rowMin.y + 12.0f), textCol, item.label);
            }
        }

        // Bottom-pinned Settings & Engine version info
        ImGui::SetCursorPosY(std::max(ImGui::GetCursorPosY() + 20.0f, totalH - 64.0f));
        dl->AddLine(ImVec2(sbMin.x + 16.0f, sbMin.y + totalH - 68.0f), ImVec2(sbMin.x + sidebarW - 16.0f, sbMin.y + totalH - 68.0f), C::ToU32(C::BorderSubtle), 1.0f);
        ImGui::SetCursorPosX(20.0f);
        if (Theme::SecondaryButton("Engine Settings", ImVec2(sidebarW - 40.0f, 30.0f))) {
            showSettings = true;
        }
        ImGui::SetCursorPosX(22.0f);
        if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
        ImGui::TextColored(C::TextMuted, "COGENT Engine v2.0  |  Vulkan");
        if (Theme::GetFonts().caption) ImGui::PopFont();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);

    ImGui::SameLine(0.0f, 0.0f);

    // --- RIGHT MAIN AREA (TOP BAR + COLLAPSIBLE HERO BANNER + PROJECT GRID) ---
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGui::BeginChild("HubMainArea", ImVec2(0.0f, totalH), false);
    {
        float mainW = ImGui::GetContentRegionAvail().x;
        ImDrawList* mainDl = ImGui::GetWindowDrawList();

        // 1. TOP BAR (Search + Profile + "+ New Project" Gold Outline CTA)
        ImVec2 topMin = ImGui::GetCursorScreenPos();
        ImVec2 topMax(topMin.x + mainW, topMin.y + 58.0f);
        mainDl->AddRectFilled(topMin, topMax, C::ToU32(C::HeaderBg));
        mainDl->AddLine(ImVec2(topMin.x, topMax.y), ImVec2(topMax.x, topMax.y), C::ToU32(C::BorderDefault), 1.0f);

        ImGui::SetCursorPos(ImVec2(24.0f, 14.0f));
        ImGui::PushItemWidth(std::min(340.0f, mainW * 0.36f));
        ImGui::PushStyleColor(ImGuiCol_FrameBg, C::SurfaceL2);
        ImGui::PushStyleColor(ImGuiCol_Border, C::BorderDefault);
        ImGui::InputTextWithHint("##HubSearch", "Search projects, templates...", hubSearchBuffer, sizeof(hubSearchBuffer));
        ImGui::PopStyleColor(2);
        ImGui::PopItemWidth();

        // Right-aligned controls in Top Bar
        const float ctaW = 136.0f;
        const float rightPad = 24.0f;
        ImGui::SetCursorPos(ImVec2(mainW - ctaW - rightPad - 110.0f, 14.0f));
        if (Theme::SecondaryButton(showHeroBanner ? "Hide Banner" : "Show Banner", ImVec2(98.0f, 30.0f))) {
            showHeroBanner = !showHeroBanner;
        }
        ImGui::SetCursorPos(ImVec2(mainW - ctaW - rightPad, 14.0f));
        if (Theme::GoldOutlineButton("+ New Project", ImVec2(ctaW, 30.0f), true)) {
            showNewProjectModal = true;
        }

        // Scrollable Content Area below Top Bar
        ImGui::SetCursorPos(ImVec2(0.0f, 59.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(28.0f, 22.0f));
        ImGui::BeginChild("HubScrollBody", ImVec2(0.0f, 0.0f), false);
        {
            float contentW = ImGui::GetContentRegionAvail().x;
            ImDrawList* dl = ImGui::GetWindowDrawList();

            // 2. HERO BANNER (Optional / Collapsible — matches Reference #1 & #6)
            if (showHeroBanner) {
                const float bannerH = 138.0f;
                ImVec2 bMin = ImGui::GetCursorScreenPos();
                ImVec2 bMax(bMin.x + contentW, bMin.y + bannerH);

                dl->AddRectFilled(bMin, bMax, C::ToU32(C::BgCanvas), Theme::Metrics::RadiusModal);
                dl->AddRect(bMin, bMax, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusModal, 0, 1.0f);
                Theme::DrawHairlineGoldTop(dl, bMin, bMax, 1.5f);

                // Subtle golden architectural wireframe motif on the right half of banner
                dl->PushClipRect(bMin, bMax, true);
                float gx = bMin.x + contentW * 0.58f;
                ImU32 wireCol1 = C::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.22f));
                ImU32 wireCol2 = C::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.10f));
                for (int i = 0; i < 6; ++i) {
                    float ox = gx + i * 38.0f;
                    dl->AddLine(ImVec2(ox, bMin.y), ImVec2(ox, bMax.y), wireCol2, 1.0f);
                }
                // Perspective architectural wireframe lines
                dl->AddLine(ImVec2(gx + 10.0f, bMax.y), ImVec2(gx + 140.0f, bMin.y + 18.0f), wireCol1, 1.2f);
                dl->AddLine(ImVec2(gx + 60.0f, bMax.y), ImVec2(gx + 210.0f, bMin.y + 28.0f), wireCol1, 1.0f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 18.0f), ImVec2(bMax.x - 16.0f, bMax.y - 12.0f), wireCol1, 1.2f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 48.0f), ImVec2(bMax.x - 16.0f, bMax.y + 18.0f), wireCol2, 1.0f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 18.0f), ImVec2(gx + 140.0f, bMax.y), wireCol1, 1.0f);
                dl->AddLine(ImVec2(gx + 210.0f, bMin.y + 28.0f), ImVec2(gx + 210.0f, bMax.y), wireCol2, 1.0f);
                dl->PopClipRect();

                // Banner Text & Action
                ImGui::SetCursorScreenPos(ImVec2(bMin.x + 28.0f, bMin.y + 24.0f));
                if (Theme::GetFonts().display) ImGui::PushFont(Theme::GetFonts().display);
                ImGui::TextColored(C::GoldPrimary, "Engine v2.0");
                ImGui::SameLine();
                ImGui::TextColored(C::TextPrimary, "— Custom Blueprint Core");
                if (Theme::GetFonts().display) ImGui::PopFont();

                ImGui::SetCursorScreenPos(ImVec2(bMin.x + 28.0f, bMin.y + 60.0f));
                ImGui::TextColored(C::TextSecondary, "Vulkan Deferred PBR Renderer, CSM Soft Shadows & Visual Node Scripting.");

                ImGui::SetCursorScreenPos(ImVec2(bMin.x + 28.0f, bMin.y + 92.0f));
                if (Theme::GoldOutlineButton("Open Workspace", ImVec2(142.0f, 30.0f), false)) {
                    projectMode = ProjectMode::MODE_3D;
                    currentState = AppState::EDITOR;
                    showCursor = true;
                }
                ImGui::SameLine(0.0f, 10.0f);
                if (Theme::SecondaryButton("New 2D Scene", ImVec2(124.0f, 30.0f))) {
                    projectMode = ProjectMode::MODE_2D;
                    currentState = AppState::EDITOR;
                    showCursor = true;
                }

                ImGui::SetCursorScreenPos(ImVec2(bMin.x, bMax.y + 22.0f));
            }

            // 3. SECTION HEADER
            const char* sectionTitle = "Recent Projects";
            if (selectedHubTab == 1) sectionTitle = "Starter Templates";
            else if (selectedHubTab == 2) sectionTitle = "Blueprint Workspaces";
            else if (selectedHubTab == 3) sectionTitle = "Marketplace Assets";
            else if (selectedHubTab == 4) sectionTitle = "Learning Resources";

            if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
            ImGui::TextColored(C::TextPrimary, "%s", sectionTitle);
            if (Theme::GetFonts().heading) ImGui::PopFont();
            ImGui::Dummy(ImVec2(0.0f, 10.0f));

            // 4. PROJECT CARDS GRID (3 columns, hairline gold border on hover/selected, opens EDITOR on click)
            struct ProjectCardInfo {
                const char* name;
                const char* subtitle;
                const char* modified;
                ProjectMode mode;
                int themeVariant; // 0=Forest, 1=SciFi Corridor, 2=City, 3=Obsidian Lab, 4=Blueprint, 5=2D Arena
            };
            const ProjectCardInfo projects[] = {
                { "Cyber Horizon",    "3D Vulkan PBR  |  Deferred", "Last modified: Today 08:05 PM", ProjectMode::MODE_3D, 0 },
                { "Project Genesis",  "3D Vulkan PBR  |  CSM + SSS", "Last modified: Today 08:08 PM", ProjectMode::MODE_3D, 1 },
                { "Shattered Realms", "3D Open World  |  Clustered", "Last modified: Today 03:09 PM", ProjectMode::MODE_3D, 2 },
                { "Blueprint Core",   "NVS Visual Graph Starter",    "Last modified: Yesterday",      ProjectMode::MODE_3D, 4 },
                { "Obsidian Foundry", "3D Lighting & Material Lab",  "Last modified: 2 days ago",     ProjectMode::MODE_3D, 3 },
                { "Neon Vanguard 2D", "2D Orthographic Starter",     "Last modified: 3 days ago",     ProjectMode::MODE_2D, 5 }
            };

            std::string filterStr(hubSearchBuffer);
            for (char& ch : filterStr) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

            const int cols = (contentW > 900.0f) ? 3 : 2;
            const float gap = 16.0f;
            const float cardW = (contentW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);
            const float thumbH = 136.0f;
            const float cardH = thumbH + 64.0f;

            int visibleIdx = 0;
            for (int i = 0; i < IM_ARRAYSIZE(projects); ++i) {
                const auto& proj = projects[i];
                if (!filterStr.empty()) {
                    std::string lowerName(proj.name);
                    for (char& ch : lowerName) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                    if (lowerName.find(filterStr) == std::string::npos) continue;
                }

                if (visibleIdx % cols != 0) ImGui::SameLine(0.0f, gap);

                ImVec2 cMin = ImGui::GetCursorScreenPos();
                ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);

                ImGui::PushID(i);
                bool clicked = ImGui::InvisibleButton("##ProjectCard", ImVec2(cardW, cardH));
                bool hovered = ImGui::IsItemHovered();
                ImGui::PopID();

                if (clicked) {
                    selectedProjectCard = i;
                    projectMode = proj.mode;
                    currentState = AppState::EDITOR;
                    showCursor = true;
                }

                bool selected = (selectedProjectCard == i);

                // Card container
                ImU32 cardBg = selected ? C::ToU32(C::Hex(0x1E1B12, 1.0f)) : C::ToU32(C::SurfaceL2);
                dl->AddRectFilled(cMin, cMax, cardBg, Theme::Metrics::RadiusCard);

                // Procedural high-contrast dark engine thumbnail
                ImVec2 tMin(cMin.x + 8.0f, cMin.y + 8.0f);
                ImVec2 tMax(cMax.x - 8.0f, cMin.y + thumbH);
                dl->PushClipRect(tMin, tMax, true);
                if (proj.themeVariant == 0) {
                    dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(18, 28, 24, 255), IM_COL32(28, 42, 32, 255), IM_COL32(10, 14, 12, 255), IM_COL32(14, 20, 16, 255));
                    for (int s = 0; s < 7; ++s) {
                        float tx = tMin.x + 22.0f + s * (cardW / 7.2f);
                        dl->AddRectFilled(ImVec2(tx, tMin.y + 12.0f), ImVec2(tx + 8.0f, tMax.y), IM_COL32(8, 12, 10, 210));
                    }
                    dl->AddCircleFilled(ImVec2(tMin.x + (tMax.x - tMin.x) * 0.55f, tMin.y + 42.0f), 34.0f, IM_COL32(212, 195, 130, 38), 24);
                } else if (proj.themeVariant == 1) {
                    dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(14, 16, 20, 255), IM_COL32(22, 26, 32, 255), IM_COL32(8, 10, 12, 255), IM_COL32(10, 12, 16, 255));
                    ImVec2 vpPt((tMin.x + tMax.x) * 0.5f, (tMin.y + tMax.y) * 0.5f);
                    for (int r = 1; r <= 4; ++r) {
                        float f = r * 0.22f;
                        ImVec2 r0(vpPt.x - (tMax.x - tMin.x) * f * 0.5f, vpPt.y - (tMax.y - tMin.y) * f * 0.5f);
                        ImVec2 r1(vpPt.x + (tMax.x - tMin.x) * f * 0.5f, vpPt.y + (tMax.y - tMin.y) * f * 0.5f);
                        dl->AddRect(r0, r1, IM_COL32(140, 155, 175, 70), 0.0f, 0, 1.0f);
                    }
                    dl->AddLine(tMin, vpPt, IM_COL32(180, 195, 215, 55));
                    dl->AddLine(ImVec2(tMax.x, tMin.y), vpPt, IM_COL32(180, 195, 215, 55));
                    dl->AddLine(ImVec2(tMin.x, tMax.y), vpPt, IM_COL32(180, 195, 215, 55));
                    dl->AddLine(tMax, vpPt, IM_COL32(180, 195, 215, 55));
                } else if (proj.themeVariant == 2) {
                    dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(26, 32, 42, 255), IM_COL32(42, 48, 58, 255), IM_COL32(14, 16, 20, 255), IM_COL32(18, 20, 26, 255));
                    float heights[] = { 0.65f, 0.85f, 0.50f, 0.78f, 0.45f, 0.72f };
                    float bw = (tMax.x - tMin.x) / 6.0f;
                    for (int b = 0; b < 6; ++b) {
                        float bx = tMin.x + b * bw + 4.0f;
                        float by = tMax.y - (tMax.y - tMin.y) * heights[b];
                        dl->AddRectFilled(ImVec2(bx, by), ImVec2(bx + bw - 8.0f, tMax.y), IM_COL32(12, 14, 18, 230));
                        dl->AddRect(ImVec2(bx, by), ImVec2(bx + bw - 8.0f, tMax.y), IM_COL32(90, 100, 118, 60));
                    }
                } else if (proj.themeVariant == 4) {
                    dl->AddRectFilled(tMin, tMax, C::ToU32(C::BgCanvas));
                    for (float gx = tMin.x + 12; gx < tMax.x; gx += 16)
                        for (float gy = tMin.y + 12; gy < tMax.y; gy += 16)
                            dl->AddCircleFilled(ImVec2(gx, gy), 1.0f, C::ToU32(C::GridDot));
                    ImVec2 n1(tMin.x + 24, tMin.y + 34), n2(tMin.x + 100, tMin.y + 72);
                    ImVec2 n3(tMax.x - 108, tMin.y + 42), n4(tMax.x - 24, tMin.y + 82);
                    dl->AddBezierCubic(ImVec2(n2.x, n1.y + 19), ImVec2(n2.x + 36, n1.y + 19), ImVec2(n3.x - 36, n3.y + 19), ImVec2(n3.x, n3.y + 19), C::ToU32(C::GoldPrimary), 2.0f);
                    dl->AddRectFilled(n1, n2, C::ToU32(C::ModalBg), 4.0f);
                    dl->AddRect(n1, n2, C::ToU32(C::GoldPrimary), 4.0f, 0, 1.2f);
                    dl->AddRectFilled(n3, n4, C::ToU32(C::ModalBg), 4.0f);
                    dl->AddRect(n3, n4, C::ToU32(C::BorderDefault), 4.0f, 0, 1.0f);
                } else {
                    dl->AddRectFilledMultiColor(tMin, tMax, IM_COL32(16, 18, 22, 255), IM_COL32(26, 24, 20, 255), IM_COL32(10, 11, 14, 255), IM_COL32(14, 15, 18, 255));
                    Theme::DrawWireframePolyhedronLogo(dl, ImVec2((tMin.x + tMax.x) * 0.5f, (tMin.y + tMax.y) * 0.5f), 26.0f);
                }
                dl->PopClipRect();
                dl->AddRect(tMin, tMax, C::ToU32(C::BorderSubtle), 4.0f);

                // Mode badge (top-right inside thumbnail)
                const char* badge = (proj.mode == ProjectMode::MODE_2D) ? "2D" : "3D";
                ImVec2 bPos(tMax.x - 34.0f, tMin.y + 8.0f);
                dl->AddRectFilled(bPos, ImVec2(bPos.x + 26.0f, bPos.y + 18.0f), IM_COL32(11, 12, 14, 210), 3.0f);
                dl->AddRect(bPos, ImVec2(bPos.x + 26.0f, bPos.y + 18.0f), C::ToU32(C::GoldBorderSoft), 3.0f);
                dl->AddText(ImVec2(bPos.x + 6.0f, bPos.y + 2.0f), C::ToU32(C::GoldHover), badge);

                // Card Title & Metadata
                if (Theme::GetFonts().semibold) {
                    dl->AddText(Theme::GetFonts().semibold, 15.0f, ImVec2(cMin.x + 12.0f, tMax.y + 10.0f), C::ToU32(C::TextPrimary), proj.name);
                } else {
                    dl->AddText(ImVec2(cMin.x + 12.0f, tMax.y + 10.0f), C::ToU32(C::TextPrimary), proj.name);
                }
                if (Theme::GetFonts().caption) {
                    dl->AddText(Theme::GetFonts().caption, 12.5f, ImVec2(cMin.x + 12.0f, tMax.y + 32.0f), C::ToU32(C::TextSecondary), proj.modified);
                } else {
                    dl->AddText(ImVec2(cMin.x + 12.0f, tMax.y + 32.0f), C::ToU32(C::TextSecondary), proj.modified);
                }

                // Hairline Metallic Gold border on hover or selection (Gold Line Rule!)
                if (selected || hovered) {
                    dl->AddRect(cMin, cMax, C::ToU32(hovered ? C::GoldHover : C::GoldPrimary), Theme::Metrics::RadiusCard, 0, 1.5f);
                } else {
                    dl->AddRect(cMin, cMax, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusCard, 0, 1.0f);
                }

                ++visibleIdx;
                if (visibleIdx % cols == 0) {
                    ImGui::Dummy(ImVec2(0.0f, 10.0f));
                }
            }

            if (visibleIdx == 0) {
                ImGui::Dummy(ImVec2(0.0f, 40.0f));
                ImGui::TextColored(C::TextSecondary, "No projects matched \"%s\". Click '+ New Project' to create one.", hubSearchBuffer);
            }
        }
        ImGui::EndChild();
        ImGui::PopStyleVar();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // --- CREATE PROJECT OVERLAY (Reference #2: 2-Column Template Picker + Form, Hairline Gold Modal) ---
    if (showNewProjectModal) {
        /* [OLD UI] Previous single-column blue-accent Create New Project overlay preserved:
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->Pos);
        ImGui::SetNextWindowSize(ImGui::GetMainViewport()->Size);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0, 0, 0, 0.7f));
        ImGui::Begin("##Dimmer", ...); ImGui::End(); ImGui::PopStyleColor();
        ImGui::SetNextWindowSize(ImVec2(600, 450));
        ImGui::Begin("Create New Project", &showNewProjectModal, ...);
        ... ImGui::RadioButton("3D Project", &selectedTemplate, 0); ImGui::RadioButton("2D Project", &selectedTemplate, 1); ...
        */
        // [1] DARK TRANSPARENT BACKDROP
        ImGui::SetNextWindowPos(vp->Pos);
        ImGui::SetNextWindowSize(vp->Size);
        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BackdropDim);
        ImGui::Begin("##DimmerNewProj", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
        ImGui::End();
        ImGui::PopStyleColor();

        // [2] CENTERED GOLD-BORDER MODAL (920x540)
        ImVec2 center = vp->GetCenter();
        ImGui::SetNextWindowPos(center, ImGuiCond_Always, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(920.0f, 540.0f));

        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.2f);

        if (ImGui::Begin("##CreateNewProjectModal", &showNewProjectModal, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
            ImDrawList* mdl = ImGui::GetWindowDrawList();
            ImVec2 mMin = ImGui::GetWindowPos();
            ImVec2 mMax(mMin.x + ImGui::GetWindowWidth(), mMin.y + ImGui::GetWindowHeight());
            Theme::DrawHairlineGoldTop(mdl, mMin, mMax, 1.5f);

            // Header bar
            ImGui::SetCursorPos(ImVec2(24.0f, 18.0f));
            if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
            ImGui::TextColored(C::TextPrimary, "Create New Project");
            if (Theme::GetFonts().heading) ImGui::PopFont();

            ImGui::SetCursorPos(ImVec2(920.0f - 44.0f, 14.0f));
            if (Theme::SecondaryButton("X", ImVec2(28.0f, 28.0f))) {
                showNewProjectModal = false;
            }
            mdl->AddLine(ImVec2(mMin.x, mMin.y + 56.0f), ImVec2(mMax.x, mMin.y + 56.0f), C::ToU32(C::BorderDefault), 1.0f);

            // Body: 3 columns (Categories 190px | Template Cards 420px | Form 310px)
            ImGui::SetCursorPos(ImVec2(0.0f, 57.0f));
            const float bodyH = 540.0f - 57.0f;

            // Left Categories Column
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
            ImGui::BeginChild("NewProjCats", ImVec2(195.0f, bodyH), false);
            {
                ImDrawList* cdl = ImGui::GetWindowDrawList();
                ImGui::Dummy(ImVec2(0.0f, 12.0f));
                const char* cats[] = { "3D Games", "2D Games", "Open World", "Blueprint Starter" };
                for (int c = 0; c < 4; ++c) {
                    bool sel = (newProjectCategory == c);
                    ImVec2 rMin = ImGui::GetCursorScreenPos();
                    ImVec2 rMax(rMin.x + 195.0f, rMin.y + 38.0f);
                    ImGui::PushID(c);
                    if (ImGui::InvisibleButton("##CatBtn", ImVec2(195.0f, 38.0f))) {
                        newProjectCategory = c;
                    }
                    bool hov = ImGui::IsItemHovered();
                    ImGui::PopID();
                    if (sel) {
                        cdl->AddRectFilled(rMin, rMax, C::ToU32(C::SurfaceL2));
                        Theme::DrawGoldLeftBar(cdl, rMin, rMax, 2.5f);
                    } else if (hov) {
                        cdl->AddRectFilled(rMin, rMax, C::ToU32(C::HoverNeutral));
                    }
                    cdl->AddText(ImVec2(rMin.x + 18.0f, rMin.y + 11.0f),
                                 sel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary), cats[c]);
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            mdl->AddLine(ImVec2(mMin.x + 195.0f, mMin.y + 56.0f), ImVec2(mMin.x + 195.0f, mMax.y), C::ToU32(C::BorderDefault), 1.0f);

            ImGui::SameLine(0.0f, 0.0f);

            // Center 2x2 Template Grid
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(18.0f, 18.0f));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
            ImGui::BeginChild("NewProjTemplates", ImVec2(415.0f, bodyH), false);
            {
                ImDrawList* tdl = ImGui::GetWindowDrawList();
                struct TplInfo { const char* title; const char* desc; const char* tag; };
                const TplInfo tpls[] = {
                    { "First Person",  "Camera rig & PBR scene ready for FPS.",     "FPS"  },
                    { "Third Person",  "Character controller & orbit camera.",      "TPS"  },
                    { "Isometric RPG", "Top-down camera & tactical grid layout.",   "ISO"  },
                    { "Blank Scene",   "Clean empty grid & studio lighting setup.", "GRID" }
                };
                const float cw = 182.0f, ch = 196.0f, sp = 14.0f;
                for (int t = 0; t < 4; ++t) {
                    if (t % 2 != 0) ImGui::SameLine(0.0f, sp);
                    ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p1(p0.x + cw, p0.y + ch);
                    ImGui::PushID(t + 100);
                    if (ImGui::InvisibleButton("##TplCard", ImVec2(cw, ch))) {
                        newProjectTemplate = t;
                    }
                    bool hov = ImGui::IsItemHovered();
                    ImGui::PopID();

                    bool sel = (newProjectTemplate == t);
                    tdl->AddRectFilled(p0, p1, C::ToU32(sel ? C::Hex(0x1E1B12, 1.0f) : C::SurfaceL1), Theme::Metrics::RadiusCard);
                    tdl->AddRect(p0, p1, C::ToU32(sel ? C::GoldPrimary : (hov ? C::GoldBorderSoft : C::BorderDefault)), Theme::Metrics::RadiusCard, 0, sel ? 1.5f : 1.0f);

                    // Minimal wireframe icon preview in upper half
                    ImVec2 icCenter(p0.x + cw * 0.5f, p0.y + 62.0f);
                    if (t == 3) {
                        for (int g = -2; g <= 2; ++g) {
                            tdl->AddLine(ImVec2(icCenter.x - 28, icCenter.y + g * 12), ImVec2(icCenter.x + 28, icCenter.y + g * 12), C::ToU32(sel ? C::GoldBorderSoft : C::BorderDefault));
                            tdl->AddLine(ImVec2(icCenter.x + g * 12, icCenter.y - 28), ImVec2(icCenter.x + g * 12, icCenter.y + 28), C::ToU32(sel ? C::GoldBorderSoft : C::BorderDefault));
                        }
                    } else {
                        Theme::DrawWireframePolyhedronLogo(tdl, icCenter, 26.0f);
                    }
                    tdl->AddText(ImVec2(p0.x + 12.0f, p0.y + 114.0f), C::ToU32(sel ? C::GoldHover : C::TextPrimary), tpls[t].title);
                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 12.0f, p0.y + 136.0f));
                    ImGui::PushTextWrapPos(p1.x - 12.0f);
                    if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                    ImGui::TextColored(C::TextSecondary, "%s", tpls[t].desc);
                    if (Theme::GetFonts().caption) ImGui::PopFont();
                    ImGui::PopTextWrapPos();
                    ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
                    if (t % 2 == 1) ImGui::Dummy(ImVec2(0.0f, sp));
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
            mdl->AddLine(ImVec2(mMin.x + 610.0f, mMin.y + 56.0f), ImVec2(mMin.x + 610.0f, mMax.y), C::ToU32(C::BorderDefault), 1.0f);

            ImGui::SameLine(0.0f, 0.0f);

            // Right Form Column
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::ModalBg);
            ImGui::BeginChild("NewProjForm", ImVec2(310.0f, bodyH), false);
            {
                ImGui::TextColored(C::TextSecondary, "Project Name");
                ImGui::PushItemWidth(-1.0f);
                ImGui::InputTextWithHint("##Name", "MyNewAdventure", projectNameBuffer, sizeof(projectNameBuffer));
                ImGui::PopItemWidth();

                ImGui::Dummy(ImVec2(0.0f, 12.0f));
                ImGui::TextColored(C::TextSecondary, "File Path");
                char pathBuf[256] = {0};
                snprintf(pathBuf, sizeof(pathBuf), "%s", selectedPath.c_str());
                ImGui::PushItemWidth(-86.0f);
                ImGui::InputText("##Path", pathBuf, sizeof(pathBuf), ImGuiInputTextFlags_ReadOnly);
                ImGui::PopItemWidth();
                ImGui::SameLine(0.0f, 6.0f);
                if (Theme::SecondaryButton("Browse", ImVec2(78.0f, 0.0f))) {
#ifdef _WIN32
                    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
                    IFileOpenDialog* pFileOpen = nullptr;
                    hr = CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&pFileOpen));
                    if (SUCCEEDED(hr) && pFileOpen) {
                        DWORD dwOptions = 0;
                        if (SUCCEEDED(pFileOpen->GetOptions(&dwOptions))) {
                            pFileOpen->SetOptions(dwOptions | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
                        }
                        hr = pFileOpen->Show(GetForegroundWindow());
                        if (SUCCEEDED(hr)) {
                            IShellItem* pItem = nullptr;
                            hr = pFileOpen->GetResult(&pItem);
                            if (SUCCEEDED(hr) && pItem) {
                                PWSTR pszFilePath = nullptr;
                                hr = pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath);
                                if (SUCCEEDED(hr) && pszFilePath) {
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

                ImGui::Dummy(ImVec2(0.0f, 12.0f));
                ImGui::TextColored(C::TextSecondary, "Renderer");
                const char* renderers[] = { "Deferred - Vulkan PBR", "Forward+ - Vulkan" };
                ImGui::PushItemWidth(-1.0f);
                ImGui::Combo("##NewProjRenderer", &newProjectRenderer, renderers, IM_ARRAYSIZE(renderers));
                ImGui::PopItemWidth();

                ImGui::Dummy(ImVec2(0.0f, 12.0f));
                ImGui::TextColored(C::TextSecondary, "Target Platform");
                const char* platforms[] = { "Windows (x64)", "Linux (x64)", "Android (Vulkan)" };
                ImGui::PushItemWidth(-1.0f);
                ImGui::Combo("##NewProjPlatform", &newProjectPhysics, platforms, IM_ARRAYSIZE(platforms));
                ImGui::PopItemWidth();

                // Bottom-anchored CTA Buttons
                ImGui::SetCursorPosY(bodyH - 64.0f);
                ImGui::Separator();
                ImGui::Dummy(ImVec2(0.0f, 8.0f));

                if (Theme::GoldCTAButton("Create Project", ImVec2(142.0f, 34.0f))) {
                    if (!std::string(projectNameBuffer).empty()) {
                        LOG_INFO("Creating Project: " + std::string(projectNameBuffer));
                        projectMode = (newProjectCategory == 1) ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                        showNewProjectModal = false;
                        PushToast("Project Created", std::string(projectNameBuffer) + " opened in Workspace", 0);
                    }
                }
                ImGui::SameLine(0.0f, 10.0f);
                if (Theme::SecondaryButton("Cancel", ImVec2(114.0f, 34.0f))) {
                    showNewProjectModal = false;
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();
            ImGui::PopStyleVar();
        }
        ImGui::End();
        ImGui::PopStyleVar(3);
        ImGui::PopStyleColor(2);
    }

    ImGui::End();
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(2);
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
    
    // 1. Setup DockSpace (Obsidian & Hairline Gold — Unity/Unreal Ergonomics, Reference #3)
    /* [OLD UI] Previous CogentDockSpace_v2 preserved:
    ImGuiID dockspace_id = ImGui::GetID("CogentDockSpace_v2");
    if (firstRun) {
        ImGui::DockBuilderRemoveNode(dockspace_id);
        ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);
        ImGuiID dock_main_id = dockspace_id;
        ImGuiID dock_toolbar = 0, dock_down = 0, dock_left = 0, dock_right = 0;
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Up, 0.06f, &dock_toolbar, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.22f, &dock_down, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Left, 0.18f, &dock_left, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.25f, &dock_right, &dock_main_id);
        ImGui::DockBuilderDockWindow("Toolbar", dock_toolbar);
        ImGui::DockBuilderDockWindow("Scene View", dock_main_id);
        ImGui::DockBuilderDockWindow("Hierarchy", dock_left);
        ImGui::DockBuilderDockWindow("Inspector", dock_right);
        ImGui::DockBuilderDockWindow("Console", dock_down);
        ImGui::DockBuilderDockWindow("NVS Studio - Node Canvas", dock_down);
        ImGui::DockBuilderFinish(dockspace_id);
        firstRun = false;
    }
    */
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGuiID dockspace_id = ImGui::GetID("CogentDockSpace_ObsidianV3");

    if (firstRun) {
        ImGui::DockBuilderRemoveNode(dockspace_id);
        ImGui::DockBuilderAddNode(dockspace_id, ImGuiDockNodeFlags_DockSpace);
        ImGui::DockBuilderSetNodeSize(dockspace_id, ImGui::GetMainViewport()->Size);

        ImGuiID dock_main_id = dockspace_id;
        ImGuiID dock_toolbar = 0;
        ImGuiID dock_down = 0;
        ImGuiID dock_left = 0;
        ImGuiID dock_right = 0;

        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Up, 0.055f, &dock_toolbar, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Down, 0.24f, &dock_down, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Left, 0.18f, &dock_left, &dock_main_id);
        ImGui::DockBuilderSplitNode(dock_main_id, ImGuiDir_Right, 0.24f, &dock_right, &dock_main_id);

        if (ImGuiDockNode* tbNode = ImGui::DockBuilderGetNode(dock_toolbar)) {
            tbNode->LocalFlags |= ImGuiDockNodeFlags_NoTabBar | ImGuiDockNodeFlags_NoResize;
        }

        ImGui::DockBuilderDockWindow("Toolbar", dock_toolbar);
        ImGui::DockBuilderDockWindow("3D Viewport", dock_main_id);
        ImGui::DockBuilderDockWindow("PlayerController.bp", dock_main_id);
        ImGui::DockBuilderDockWindow("Scene Hierarchy", dock_left);
        ImGui::DockBuilderDockWindow("Inspector", dock_right);
        ImGui::DockBuilderDockWindow("Content Browser", dock_down);
        ImGui::DockBuilderDockWindow("Console", dock_down);

        ImGui::DockBuilderFinish(dockspace_id);
        firstRun = false;
    }

    ImGui::DockSpaceOverViewport(dockspace_id, ImGui::GetMainViewport(), ImGuiDockNodeFlags_PassthruCentralNode);

    // [FIX] Define Gizmo Variables
    static ImGuizmo::OPERATION currentGizmoOperation = ImGuizmo::TRANSLATE;
    static ImGuizmo::MODE currentGizmoMode = ImGuizmo::WORLD;

    // 2. Main Menu Bar (Obsidian Black + Hairline Gold Logo & Status)
    if (ImGui::BeginMainMenuBar()) {
        ImDrawList* mbDl = ImGui::GetWindowDrawList();
        ImVec2 mbMin = ImGui::GetWindowPos();
        ImVec2 mbMax(mbMin.x + ImGui::GetWindowWidth(), mbMin.y + ImGui::GetWindowHeight());
        mbDl->AddLine(ImVec2(mbMin.x, mbMax.y - 1.0f), ImVec2(mbMax.x, mbMax.y - 1.0f), C::ToU32(C::BorderDefault), 1.0f);

        // Mini gold emblem
        Theme::DrawWireframePolyhedronLogo(mbDl, ImVec2(mbMin.x + 14.0f, mbMin.y + ImGui::GetWindowHeight() * 0.5f), 7.0f);
        ImGui::Dummy(ImVec2(18.0f, 0.0f));
        if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
        ImGui::TextColored(C::GoldPrimary, "COGENT");
        if (Theme::GetFonts().semibold) ImGui::PopFont();
        ImGui::TextColored(C::TextSecondary, "v2.0");
        ImGui::Spacing();
        ImGui::Separator();

        if (ImGui::BeginMenu("File")) {
            if (ImGui::MenuItem("Save Scene", "Ctrl+S")) {
                if (Cogent::SceneIO::SceneSerializer::Save(sceneFilePath, gameObjects, camera, sceneBackgroundColor)) {
                    sceneDirty = false;
                    PushToast("Scene Saved", sceneFilePath, 0);
                }
            }
            if (ImGui::MenuItem("Load Scene", "Ctrl+O")) {
                PushUndoState(gameObjects);
                if (Cogent::SceneIO::SceneSerializer::Load(sceneFilePath, gameObjects, camera, sceneBackgroundColor)) {
                    selectedIndex = gameObjects.empty() ? -1 : 0;
                    sceneDirty = false;
                    PushToast("Scene Loaded", sceneFilePath, 0);
                }
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Import Asset & Material...")) {
                showAssetImporterModal = true;
            }
            if (ImGui::MenuItem("Build & Export Settings...")) {
                showBuildExportModal = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Exit", "Alt+F4")) {
                if (sceneDirty) {
                    showUnsavedChangesModal = true;
                    pendingExitAfterSavePrompt = true;
                } else {
                    glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
                }
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Edit")) {
            if (ImGui::MenuItem("Undo", "Ctrl+Z", false, !undoStack.empty())) {
                Undo(gameObjects, selectedIndex);
                PushToast("Undo Applied", "", 0);
            }
            if (ImGui::MenuItem("Redo", "Ctrl+Y", false, !redoStack.empty())) {
                Redo(gameObjects, selectedIndex);
                PushToast("Redo Applied", "", 0);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Duplicate Selected", "Ctrl+D", false, selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()))) {
                PushUndoState(gameObjects);
                GameObject copy = gameObjects[selectedIndex];
                int maxId = 0;
                for (const auto& o : gameObjects) maxId = std::max(maxId, o.id);
                copy.id = maxId + 1;
                copy.name += " (Copy)";
                copy.model = glm::translate(copy.model, glm::vec3(1.0f, 0.0f, 0.0f));
                copy.localModel = copy.model;
                copy.prevModel = copy.model;
                gameObjects.push_back(copy);
                selectedIndex = static_cast<int>(gameObjects.size()) - 1;
                sceneDirty = true;
                PushToast("Object Duplicated", copy.name, 0);
            }
            if (ImGui::MenuItem("Delete Selected", "Del", false, selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()))) {
                PushUndoState(gameObjects);
                int deletedId = gameObjects[selectedIndex].id;
                std::string delName = gameObjects[selectedIndex].name;
                for (auto& o : gameObjects) {
                    if (o.parentId == deletedId) o.parentId = -1;
                }
                gameObjects.erase(gameObjects.begin() + selectedIndex);
                selectedIndex = -1;
                sceneDirty = true;
                PushToast("Object Deleted", delName, 2);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Engine Settings", "Ctrl+,")) {
                showSettings = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("View")) {
            if (ImGui::MenuItem("3D Viewport", nullptr, activeCenterTab == 0)) {
                activeCenterTab = 0;
                ImGui::SetWindowFocus("3D Viewport");
            }
            if (ImGui::MenuItem("Blueprint Graph (PlayerController.bp)", nullptr, activeCenterTab == 1)) {
                activeCenterTab = 1;
                ImGui::SetWindowFocus("PlayerController.bp");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Quick Command Palette", "Ctrl+K")) {
                showCommandPalette = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tools")) {
            if (ImGui::MenuItem("Build & Export...")) showBuildExportModal = true;
            if (ImGui::MenuItem("Asset & Material Importer...")) showAssetImporterModal = true;
            if (ImGui::MenuItem("Test Unsaved Changes Dialog")) showUnsavedChangesModal = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Compile Blueprint")) {
                PushToast("Blueprint Compiled", "PlayerController.bp  (0.4s)", 0);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem("3D Viewport")) ImGui::SetWindowFocus("3D Viewport");
            if (ImGui::MenuItem("Blueprint Graph")) ImGui::SetWindowFocus("PlayerController.bp");
            if (ImGui::MenuItem("Scene Hierarchy")) ImGui::SetWindowFocus("Scene Hierarchy");
            if (ImGui::MenuItem("Inspector")) ImGui::SetWindowFocus("Inspector");
            if (ImGui::MenuItem("Content Browser")) ImGui::SetWindowFocus("Content Browser");
            if (ImGui::MenuItem("Console")) ImGui::SetWindowFocus("Console");
            ImGui::Separator();
            if (ImGui::MenuItem("Engine Settings")) showSettings = true;
            ImGui::EndMenu();
        }

        // Right-aligned status telemetry
        float fps = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 0.0f;
        char statusBuf[96];
        snprintf(statusBuf, sizeof(statusBuf), "Visible: %zu/%zu  |  %.0f FPS  |  Vulkan", visibleObjectCount, gameObjects.size(), fps);
        float stW = ImGui::CalcTextSize(statusBuf).x;
        ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX() + 16.0f, ImGui::GetWindowWidth() - stW - 18.0f));
        ImGui::TextColored(C::TextSecondary, "%s", statusBuf);
        ImGui::EndMainMenuBar();
    }

    // Global Editor Keyboard Shortcuts (Ctrl+S, Ctrl+O, Ctrl+Z, Ctrl+Y, Ctrl+D, Delete, Ctrl+K)
    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K)) {
            showCommandPalette = true;
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_S)) {
            if (Cogent::SceneIO::SceneSerializer::Save(sceneFilePath, gameObjects, camera, sceneBackgroundColor)) {
                sceneDirty = false;
                PushToast("Scene Saved", sceneFilePath, 0);
            }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_O)) {
            PushUndoState(gameObjects);
            if (Cogent::SceneIO::SceneSerializer::Load(sceneFilePath, gameObjects, camera, sceneBackgroundColor)) {
                selectedIndex = gameObjects.empty() ? -1 : 0;
                sceneDirty = false;
                PushToast("Scene Loaded", sceneFilePath, 0);
            }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
            Undo(gameObjects, selectedIndex);
            PushToast("Undo Applied", "", 0);
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
            Redo(gameObjects, selectedIndex);
            PushToast("Redo Applied", "", 0);
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            GameObject copy = gameObjects[selectedIndex];
            int maxId = 0;
            for (const auto& o : gameObjects) maxId = std::max(maxId, o.id);
            copy.id = maxId + 1;
            copy.name += " (Copy)";
            copy.model = glm::translate(copy.model, glm::vec3(1.0f, 0.0f, 0.0f));
            copy.localModel = copy.model;
            copy.prevModel = copy.model;
            gameObjects.push_back(copy);
            selectedIndex = static_cast<int>(gameObjects.size()) - 1;
            sceneDirty = true;
            PushToast("Object Duplicated", copy.name, 0);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            int deletedId = gameObjects[selectedIndex].id;
            std::string delName = gameObjects[selectedIndex].name;
            for (auto& o : gameObjects) {
                if (o.parentId == deletedId) o.parentId = -1;
            }
            gameObjects.erase(gameObjects.begin() + selectedIndex);
            selectedIndex = -1;
            sceneDirty = true;
            PushToast("Object Deleted", delName, 2);
        }
    }

    // 3. Top Toolbar (Reference #3: Transform Left | Play/Pause/Stop Center | Mode & Camera Right)
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::HeaderBg);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 6.0f));
    ImGui::Begin("Toolbar", nullptr, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoCollapse);
    {
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(6.0f, 4.0f));
        const float btnH = 26.0f;

        // Left: Transform Gizmo Tools (Gold Outline on active tool only!)
        if (currentGizmoOperation == ImGuizmo::TRANSLATE) {
            if (Theme::GoldOutlineButton("[1] Move", ImVec2(76.0f, btnH), true)) currentGizmoOperation = ImGuizmo::TRANSLATE;
        } else {
            if (Theme::SecondaryButton("[1] Move", ImVec2(76.0f, btnH))) currentGizmoOperation = ImGuizmo::TRANSLATE;
        }
        ImGui::SameLine();
        if (currentGizmoOperation == ImGuizmo::ROTATE) {
            if (Theme::GoldOutlineButton("[2] Rotate", ImVec2(82.0f, btnH), true)) currentGizmoOperation = ImGuizmo::ROTATE;
        } else {
            if (Theme::SecondaryButton("[2] Rotate", ImVec2(82.0f, btnH))) currentGizmoOperation = ImGuizmo::ROTATE;
        }
        ImGui::SameLine();
        if (currentGizmoOperation == ImGuizmo::SCALE) {
            if (Theme::GoldOutlineButton("[3] Scale", ImVec2(76.0f, btnH), true)) currentGizmoOperation = ImGuizmo::SCALE;
        } else {
            if (Theme::SecondaryButton("[3] Scale", ImVec2(76.0f, btnH))) currentGizmoOperation = ImGuizmo::SCALE;
        }
        ImGui::SameLine();
        if (Theme::SecondaryButton(currentGizmoMode == ImGuizmo::LOCAL ? "Local" : "World", ImVec2(62.0f, btnH))) {
            currentGizmoMode = (currentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
        }

        // Center: Play / Pause / Stop Transport (Gold highlight when active!)
        float tbWidth = ImGui::GetWindowWidth();
        float transportW = 196.0f;
        float centerX = std::max(ImGui::GetCursorPosX() + 16.0f, (tbWidth - transportW) * 0.5f);
        ImGui::SameLine(centerX);
        if (isPlaying && !isPaused) {
            if (Theme::GoldCTAButton("> Play", ImVec2(66.0f, btnH))) { isPlaying = true; isPaused = false; }
        } else {
            if (Theme::GoldOutlineButton("> Play", ImVec2(66.0f, btnH), false)) { isPlaying = true; isPaused = false; }
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (isPaused) {
            if (Theme::GoldOutlineButton("||", ImVec2(34.0f, btnH), true)) { isPaused = false; isPlaying = true; }
        } else {
            if (Theme::SecondaryButton("||", ImVec2(34.0f, btnH))) { if (isPlaying) { isPaused = true; isPlaying = false; } }
        }
        ImGui::SameLine(0.0f, 4.0f);
        if (Theme::SecondaryButton("Stop", ImVec2(52.0f, btnH))) {
            isPlaying = false;
            isPaused = false;
        }

        // Right: Blueprint Switch + Build + Camera Telemetry
        float rightGroupW = 340.0f;
        if (tbWidth - rightGroupW > ImGui::GetCursorPosX() + 20.0f) {
            ImGui::SameLine(tbWidth - rightGroupW);
        } else {
            ImGui::SameLine(0.0f, 16.0f);
        }
        if (Theme::GoldOutlineButton("Blueprint", ImVec2(80.0f, btnH), activeCenterTab == 1)) {
            activeCenterTab = 1;
            ImGui::SetWindowFocus("PlayerController.bp");
        }
        ImGui::SameLine(0.0f, 6.0f);
        if (Theme::SecondaryButton("Build", ImVec2(56.0f, btnH))) {
            showBuildExportModal = true;
        }
        ImGui::SameLine(0.0f, 12.0f);
        if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
        ImGui::TextColored(C::TextSecondary, "Cam %.1f, %.1f, %.1f", camera.position.x, camera.position.y, camera.position.z);
        if (Theme::GetFonts().mono) ImGui::PopFont();

        ImGui::PopStyleVar();
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // 4. 3D Viewport (The Central Node — ALL ImGuizmo, Picking, Camera Look/Pan/Zoom preserved!)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0));
    ImGui::Begin("3D Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove);
        if (ImGui::IsWindowFocused()) activeCenterTab = 0;

        // [New] Input Logic (100% preserved)
        isSceneViewFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        isSceneViewHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (isSceneViewHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
            ImGui::SetWindowFocus();
            isSceneViewFocused = true;
        }

        // Gizmo mode shortcuts when Scene View is hovered/focused
        if ((isSceneViewHovered || isSceneViewFocused) && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_1)) currentGizmoOperation = ImGuizmo::TRANSLATE;
            if (ImGui::IsKeyPressed(ImGuiKey_2)) currentGizmoOperation = ImGuizmo::ROTATE;
            if (ImGui::IsKeyPressed(ImGuiKey_3)) currentGizmoOperation = ImGuizmo::SCALE;
            if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
                currentGizmoMode = (currentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
            }
        }

        // Get Window Size for Aspect Ratio
        ImVec2 windowSize = ImGui::GetContentRegionAvail();
        if (outSceneSize) {
            outSceneSize->x = windowSize.x;
            outSceneSize->y = windowSize.y;
        }

        ImVec2 imgMin = ImGui::GetCursorScreenPos();
        ImVec2 imgSize = windowSize;

        if (sceneTexture) {
            // Draw via WindowDrawList so ImGui::IsAnyItemHovered() stays false and ImGuizmo::CanActivate() works!
            imgMin = ImGui::GetCursorScreenPos();
            imgSize = windowSize;
            ImVec2 imgMax = ImVec2(imgMin.x + imgSize.x, imgMin.y + imgSize.y);
            ImGui::GetWindowDrawList()->AddImage((ImTextureID)sceneTexture, imgMin, imgMax, ImVec2(0, 0), ImVec2(1, 1));
        } else {
            ImGui::TextDisabled("No Scene Texture Available");
        }

        // Subtle Obsidian Viewport Telemetry HUD (Top-Left, Reference #3) & Axis Compass (Top-Right)
        if (imgSize.x > 160.0f && imgSize.y > 100.0f) {
            ImDrawList* vdl = ImGui::GetWindowDrawList();
            float fpsHud = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 0.0f;
            float msHud  = deltaTime * 1000.0f;
            ImVec2 hudMin(imgMin.x + 12.0f, imgMin.y + 12.0f);
            ImVec2 hudMax(hudMin.x + 132.0f, hudMin.y + 62.0f);
            vdl->AddRectFilled(hudMin, hudMax, IM_COL32(11, 12, 14, 175), 4.0f);
            vdl->AddRect(hudMin, hudMax, C::ToU32(C::BorderDefault), 4.0f);
            char line1[48], line2[48], line3[48];
            snprintf(line1, sizeof(line1), "FPS : %.0f", fpsHud);
            snprintf(line2, sizeof(line2), "MS  : %.2f", msHud);
            snprintf(line3, sizeof(line3), "OBJ : %zu / %zu", visibleObjectCount, gameObjects.size());
            ImFont* mf = Theme::GetFonts().mono ? Theme::GetFonts().mono : ImGui::GetFont();
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 8.0f),  C::ToU32(C::GoldHover), line1);
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 25.0f), C::ToU32(C::TextSecondary), line2);
            vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 42.0f), C::ToU32(C::TextSecondary), line3);

            // Minimal Axis Compass (Top-Right)
            ImVec2 compassC(imgMin.x + imgSize.x - 42.0f, imgMin.y + 42.0f);
            vdl->AddCircleFilled(compassC, 26.0f, IM_COL32(11, 12, 14, 155), 24);
            vdl->AddCircle(compassC, 26.0f, C::ToU32(C::BorderDefault), 24, 1.0f);
            glm::mat3 rotView(camera.getViewMatrix());
            auto drawAxis = [&](glm::vec3 worldAxis, ImU32 col, const char* lbl) {
                glm::vec3 v = rotView * worldAxis;
                ImVec2 endPt(compassC.x + v.x * 18.0f, compassC.y - v.y * 18.0f);
                vdl->AddLine(compassC, endPt, col, 1.8f);
                vdl->AddCircleFilled(endPt, 3.0f, col, 12);
                vdl->AddText(ImVec2(endPt.x + 4.0f, endPt.y - 6.0f), col, lbl);
            };
            drawAxis(glm::vec3(1, 0, 0), IM_COL32(215, 78, 78, 255), "X");
            drawAxis(glm::vec3(0, 1, 0), IM_COL32(92, 196, 122, 255), "Y");
            drawAxis(glm::vec3(0, 0, 1), IM_COL32(95, 158, 232, 255), "Z");
        }

        // Gizmo Logic inside Scene Window (100% preserved)
        ImVec2 viewportOrigin = imgMin;

        bool gizmoActive = false;
        if (showCursor && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            ImGuizmo::SetOrthographic(camera.isOrthographic);
            ImGuizmo::SetDrawlist();
            ImGuizmo::Enable(true);
            ImGuizmo::SetRect(viewportOrigin.x, viewportOrigin.y, imgSize.x, imgSize.y);

            float aspect = imgSize.x / imgSize.y;
            glm::mat4 viewMatrix = camera.getViewMatrix();
            glm::mat4 projectionMatrix;
            if (camera.isOrthographic) {
                float halfW = camera.orthographicSize * aspect;
                float halfH = camera.orthographicSize;
                projectionMatrix = glm::ortho(-halfW, halfW, -halfH, halfH, -100.0f, 100.0f);
            } else {
                projectionMatrix = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 100.0f);
            }

            bool manipulated = ImGuizmo::Manipulate(
                glm::value_ptr(viewMatrix),
                glm::value_ptr(projectionMatrix),
                currentGizmoOperation,
                currentGizmoMode,
                glm::value_ptr(selectedObject.model)
            );
            if (manipulated) sceneDirty = true;

            bool usingNow = ImGuizmo::IsUsing();
            if (usingNow && !gizmoWasUsing) {
                PushUndoState(gameObjects);
            }
            gizmoWasUsing = usingNow;
            gizmoActive = ImGuizmo::IsOver() || ImGuizmo::IsUsing();
        }

        // Camera Mouse Look (RMB drag), Pan (MMB drag), and Zoom (Mouse Wheel)
        static bool rmbCameraActive = false;
        if (isSceneViewHovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right)) {
            rmbCameraActive = true;
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Right)) {
            rmbCameraActive = false;
        }
        if (rmbCameraActive) {
            ImVec2 delta = ImGui::GetIO().MouseDelta;
            if (delta.x != 0.0f || delta.y != 0.0f) {
                camera.processMouseMovement(delta.x, -delta.y);
            }
        }
        if (isSceneViewHovered && !gizmoActive) {
            if (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.0f)) {
                ImVec2 delta = ImGui::GetIO().MouseDelta;
                camera.processPan(delta.x, delta.y);
            }
            float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f) {
                camera.processScroll(wheel);
            }
        }

        // Viewport Raycast Mouse Picking (100% preserved)
        if (showCursor && !gizmoActive && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            ImVec2 mousePos = ImGui::GetMousePos();
            float localX = mousePos.x - viewportOrigin.x;
            float localY = mousePos.y - viewportOrigin.y;
            if (localX >= 0.0f && localX <= imgSize.x && localY >= 0.0f && localY <= imgSize.y) {
                float ndcX = (localX / imgSize.x) * 2.0f - 1.0f;
                float ndcY = (localY / imgSize.y) * 2.0f - 1.0f;

                glm::mat4 view = camera.getViewMatrix();
                glm::mat4 proj = camera.getProjectionMatrix(imgSize.x / imgSize.y);
                glm::mat4 invVP = glm::inverse(proj * view);

                glm::vec4 nearWorld = invVP * glm::vec4(ndcX, ndcY, 0.0f, 1.0f);
                glm::vec4 farWorld  = invVP * glm::vec4(ndcX, ndcY, 1.0f, 1.0f);
                nearWorld /= nearWorld.w;
                farWorld  /= farWorld.w;

                glm::vec3 rayOrigin = glm::vec3(nearWorld);
                glm::vec3 rayDir = glm::normalize(glm::vec3(farWorld - nearWorld));
                int hitIdx = PickObjectByRay(rayOrigin, rayDir, gameObjects);
                selectedIndex = hitIdx;
            }
        }

        // Right-click SpawnContext Menu (Styled Obsidian/Gold)
        if (showCursor && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::IsWindowHovered() && !ImGui::IsMouseDragging(ImGuiMouseButton_Right, 4.0f)) {
            ImGui::OpenPopup("SpawnContext");
        }

        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
        ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
        if (ImGui::BeginPopup("SpawnContext")) {
            ImGui::TextColored(C::GoldPrimary, "ADD ACTOR");
            ImGui::Separator();
            if (ImGui::MenuItem("Cube"))    { PushUndoState(gameObjects); if (onSpawn) onSpawn(0); sceneDirty = true; PushToast("Spawned Cube", "", 0); }
            if (ImGui::MenuItem("Sphere"))  { PushUndoState(gameObjects); if (onSpawn) onSpawn(1); sceneDirty = true; PushToast("Spawned Sphere", "", 0); }
            if (ImGui::MenuItem("Capsule")) { PushUndoState(gameObjects); if (onSpawn) onSpawn(2); sceneDirty = true; PushToast("Spawned Capsule", "", 0); }
            if (ImGui::MenuItem("Plane"))   { PushUndoState(gameObjects); if (onSpawn) onSpawn(3); sceneDirty = true; PushToast("Spawned Plane", "", 0); }
            ImGui::Separator();
            if (ImGui::MenuItem("Point Light")) {
                PushUndoState(gameObjects);
                if (onSpawn) {
                    onSpawn(1);
                    if (!gameObjects.empty()) {
                        auto& pl = gameObjects.back();
                        pl.name = "Point Light " + std::to_string(pl.id);
                        pl.color = glm::vec4(1.0f, 0.9f, 0.7f, 1.0f);
                        pl.emissive = 2.6f;
                        pl.isLight = true;
                        pl.lightColor = glm::vec3(1.0f, 0.9f, 0.7f);
                        pl.lightIntensity = 7.0f;
                        pl.lightRange = 10.0f;
                        pl.model = glm::scale(pl.model, glm::vec3(0.22f));
                        pl.localModel = pl.model;
                        sceneDirty = true;
                        PushToast("Spawned Point Light", pl.name, 0);
                    }
                }
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

    ImGui::End();
    ImGui::PopStyleVar();

    // 5. Inspector Panel (Reference #3: Transform XYZ, Material Preview Sphere, Gold Sliders, Toggles)
    ImGui::Begin("Inspector");
        if (selectedObject.id != -1 && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            auto& curObj = gameObjects[selectedIndex];

            // Object Header
            bool isActive = curObj.visible;
            if (Theme::GoldToggleSwitch("##ObjActive", &isActive)) {
                curObj.visible = isActive;
                sceneDirty = true;
            }
            ImGui::SameLine(0.0f, 10.0f);
            if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
            ImGui::TextColored(C::TextPrimary, "%s", curObj.name.c_str());
            if (Theme::GetFonts().heading) ImGui::PopFont();

            ImGui::Dummy(ImVec2(0, 4));
            {
                ImVec2 sMin = ImGui::GetCursorScreenPos();
                ImVec2 sMax(sMin.x + ImGui::GetContentRegionAvail().x, sMin.y + 1.0f);
                Theme::DrawHairlineGoldTop(ImGui::GetWindowDrawList(), sMin, sMax, 1.0f);
            }
            ImGui::Dummy(ImVec2(0, 8));

            // Transform Section (Compact XYZ rows matching Reference #3)
            if (ImGui::CollapsingHeader("Transform", ImGuiTreeNodeFlags_DefaultOpen)) {
                float matrixTranslation[3], matrixRotation[3], matrixScale[3];
                ImGuizmo::DecomposeMatrixToComponents(glm::value_ptr(selectedObject.model), matrixTranslation, matrixRotation, matrixScale);
                bool valuesChanged = false;

                if (ImGui::BeginTable("##TransformTbl", 2, ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Lbl", ImGuiTableColumnFlags_WidthFixed, 68.0f);
                    ImGui::TableSetupColumn("Val", ImGuiTableColumnFlags_WidthStretch);

                    auto drawVecRow = [&](const char* lbl, const char* id, float v[3], float speed) {
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextColored(C::TextSecondary, "%s", lbl);
                        ImGui::TableSetColumnIndex(1);
                        ImGui::PushItemWidth(-1.0f);
                        if (ImGui::DragFloat3(id, v, speed, 0.0f, 0.0f, "%.3f")) valuesChanged = true;
                        ImGui::PopItemWidth();
                    };

                    drawVecRow("Position", "##pos", matrixTranslation, 0.05f);
                    drawVecRow("Rotation", "##rot", matrixRotation, 0.5f);
                    drawVecRow("Scale",    "##scl", matrixScale, 0.05f);
                    ImGui::EndTable();
                }

                if (valuesChanged) {
                    ImGuizmo::RecomposeMatrixFromComponents(matrixTranslation, matrixRotation, matrixScale, glm::value_ptr(selectedObject.model));
                    sceneDirty = true;
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // Material Section with Live Procedural Preview Sphere & Gold Fill Sliders!
            if (ImGui::CollapsingHeader("Material", ImGuiTreeNodeFlags_DefaultOpen)) {
                float availW = ImGui::GetContentRegionAvail().x;
                float previewH = 112.0f;
                ImVec2 pOrigin = ImGui::GetCursorScreenPos();
                ImVec2 sphereCenter(pOrigin.x + availW * 0.5f, pOrigin.y + previewH * 0.5f);
                Theme::DrawMaterialPreviewSphere(
                    ImGui::GetWindowDrawList(),
                    sphereCenter,
                    38.0f,
                    ImVec4(selectedObject.color.r, selectedObject.color.g, selectedObject.color.b, 1.0f),
                    selectedObject.metallic,
                    selectedObject.roughness
                );
                ImGui::Dummy(ImVec2(availW, previewH + 4.0f));

                ImGui::TextColored(C::TextSecondary, "Albedo");
                ImGui::PushItemWidth(-1.0f);
                if (ImGui::ColorEdit4("##picker", glm::value_ptr(selectedObject.color))) sceneDirty = true;

                ImGui::TextColored(C::TextSecondary, "Metallic");
                if (Theme::GoldSliderFloat("Metallic", &selectedObject.metallic, 0.0f, 1.0f, "%.2f")) sceneDirty = true;

                ImGui::TextColored(C::TextSecondary, "Roughness");
                if (Theme::GoldSliderFloat("Roughness", &selectedObject.roughness, 0.05f, 1.0f, "%.2f")) sceneDirty = true;

                ImGui::TextColored(C::TextSecondary, "Emissive");
                if (Theme::GoldSliderFloat("Emissive", &selectedObject.emissive, 0.0f, 32.0f, "%.2f")) sceneDirty = true;
                ImGui::PopItemWidth();
            }

            ImGui::Dummy(ImVec2(0, 6));

            // Hierarchy & Rendering Flags Section
            if (ImGui::CollapsingHeader("Hierarchy & Rendering", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Visible");
                ImGui::SameLine(110.0f);
                if (Theme::GoldToggleSwitch("##VisSw", &curObj.visible)) sceneDirty = true;

                ImGui::TextColored(C::TextSecondary, "Cast Shadows");
                ImGui::SameLine(110.0f);
                if (Theme::GoldToggleSwitch("##ShadSw", &curObj.castShadows)) sceneDirty = true;

                ImGui::Dummy(ImVec2(0, 4));
                ImGui::TextColored(C::TextSecondary, "Parent");
                std::string currentParentLabel = "(Root)";
                for (const auto& candidate : gameObjects) {
                    if (candidate.id == curObj.parentId) {
                        currentParentLabel = candidate.name;
                        break;
                    }
                }
                ImGui::PushItemWidth(-1.0f);
                if (ImGui::BeginCombo("##ParentCombo", currentParentLabel.c_str())) {
                    if (ImGui::Selectable("(Root)", curObj.parentId == -1)) {
                        PushUndoState(gameObjects);
                        curObj.parentId = -1;
                        curObj.localModel = curObj.model;
                        sceneDirty = true;
                    }
                    for (const auto& candidate : gameObjects) {
                        if (candidate.id == curObj.id) continue;
                        bool isSelected = (curObj.parentId == candidate.id);
                        if (ImGui::Selectable(candidate.name.c_str(), isSelected)) {
                            PushUndoState(gameObjects);
                            curObj.parentId = candidate.id;
                            curObj.localModel = glm::inverse(candidate.model) * curObj.model;
                            sceneDirty = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();
            }

            ImGui::Dummy(ImVec2(0, 6));

            // Light Component Section
            if (ImGui::CollapsingHeader("Light Component", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Point Light");
                ImGui::SameLine(110.0f);
                if (Theme::GoldToggleSwitch("##LightSw", &curObj.isLight)) sceneDirty = true;

                if (curObj.isLight) {
                    ImGui::PushItemWidth(-1.0f);
                    ImGui::TextColored(C::TextSecondary, "Light Color");
                    if (ImGui::ColorEdit3("##LightCol", glm::value_ptr(curObj.lightColor))) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Intensity");
                    if (Theme::GoldSliderFloat("LightIntensity", &curObj.lightIntensity, 0.0f, 100.0f, "%.1f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Range");
                    if (Theme::GoldSliderFloat("LightRange", &curObj.lightRange, 0.5f, 50.0f, "%.1f")) sceneDirty = true;
                    ImGui::PopItemWidth();
                }
            }

            ImGui::Dummy(ImVec2(0, 14));
            if (Theme::GoldOutlineButton("+ Add Component", ImVec2(-1.0f, 30.0f), false)) {
                showAssetImporterModal = true;
            }
        } else {
            ImGui::TextColored(C::TextMuted, "No actor selected.");
            ImGui::Dummy(ImVec2(0, 14));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldPrimary, "SCENE ENVIRONMENT");
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 8));
            if (ImGui::CollapsingHeader("Atmosphere", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Background Color");
                ImGui::PushItemWidth(-1.0f);
                ImGui::ColorEdit3("##bg_color", glm::value_ptr(sceneBackgroundColor));
                ImGui::PopItemWidth();
            }
        }
    ImGui::End();

    // 6. Scene Hierarchy (Left Dock)
    RenderHierarchy(gameObjects, selectedIndex, camera, onSpawn);

    // 7. Content Browser & Console (Bottom Dock)
    RenderContentBrowser(onSpawn);
    RenderConsole();

    // 8. Custom Blueprint Scripting View (Docked in Central Tab alongside 3D Viewport!)
    nodeCanvas.RenderImGui();

    // Ensure 3D Viewport tab is selected by default on initial Editor launch (user can click PlayerController.bp tab anytime)
    static bool focusedInitialViewport = false;
    if (!focusedInitialViewport) {
        ImGui::SetWindowFocus("3D Viewport");
        focusedInitialViewport = true;
    }
}

// Tambahkan parameter list object dan index yang dipilih
void EditorUI::RenderHierarchy(std::vector<GameObject>& objects, int& selectedIndex, Camera& camera, std::function<void(int)> onSpawn) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::Begin("Scene Hierarchy");
    
    // Search Bar + Add Button
    ImGui::PushItemWidth(-64.0f);
    ImGui::InputTextWithHint("##HierarchySearch", "Search actors...", hierarchySearchBuffer, 128);
    ImGui::PopItemWidth();
    ImGui::SameLine(0.0f, 6.0f);
    if (Theme::GoldOutlineButton("+ Add", ImVec2(56.0f, 0.0f), false)) {
        ImGui::OpenPopup("HierarchyContextMenu");
    }
    ImGui::Dummy(ImVec2(0, 3));
    ImGui::Separator();

    // Context Menu (Styled Obsidian/Gold)
    if (ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && !ImGui::IsAnyItemHovered()) {
        ImGui::OpenPopup("HierarchyContextMenu");
    }

    ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    if (ImGui::BeginPopup("HierarchyContextMenu")) {
        ImGui::TextColored(C::GoldPrimary, "CREATE ACTOR");
        ImGui::Separator();
        if (ImGui::MenuItem("Cube"))    { PushUndoState(objects); if (onSpawn) onSpawn(0); sceneDirty = true; }
        if (ImGui::MenuItem("Sphere"))  { PushUndoState(objects); if (onSpawn) onSpawn(1); sceneDirty = true; }
        if (ImGui::MenuItem("Capsule")) { PushUndoState(objects); if (onSpawn) onSpawn(2); sceneDirty = true; }
        if (ImGui::MenuItem("Plane"))   { PushUndoState(objects); if (onSpawn) onSpawn(3); sceneDirty = true; }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);

    ImGui::BeginChild("HierarchyList", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);

    std::string searchStr = hierarchySearchBuffer;
    for (char& c : searchStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (searchStr.empty()) {
        for (int i = 0; i < static_cast<int>(objects.size()); i++) {
            bool hasParent = false;
            if (objects[i].parentId >= 0) {
                for (const auto& p : objects) {
                    if (p.id == objects[i].parentId) { hasParent = true; break; }
                }
            }
            if (!hasParent) {
                RenderHierarchyNode(objects, i, selectedIndex, camera);
            }
        }
    } else {
        for (int i = 0; i < static_cast<int>(objects.size()); i++) {
            std::string objNameLower = objects[i].name;
            for (char& c : objNameLower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (objNameLower.find(searchStr) == std::string::npos) continue;

            bool isSelected = (selectedIndex == i);
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (isSelected) flags |= ImGuiTreeNodeFlags_Selected;
            std::string icon = objects[i].isLight ? "[*]" : "[O]";
            std::string label = icon + " " + objects[i].name;
            if (isSelected) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
            ImGui::TreeNodeEx((void*)(intptr_t)i, flags, "%s", label.c_str());
            if (isSelected) {
                ImGui::PopStyleColor();
                ImVec2 rMin = ImGui::GetItemRectMin();
                ImVec2 rMax = ImGui::GetItemRectMax();
                Theme::DrawGoldLeftBar(ImGui::GetWindowDrawList(), rMin, rMax, 2.5f);
                ImGui::GetWindowDrawList()->AddRect(rMin, rMax, C::ToU32(C::GoldBorderSoft), 3.0f, 0, 1.0f);
            }
            if (ImGui::IsItemClicked()) {
                selectedIndex = i;
                camera.Focus(glm::vec3(objects[i].model[3]), 5.0f);
            }
        }
    }

    // Klik area kosong untuk unselect
    if (ImGui::IsMouseDown(0) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered()) {
        selectedIndex = -1;
    }

    ImGui::EndChild();
    ImGui::End();
}

void EditorUI::RenderHierarchyNode(std::vector<GameObject>& objects, int index, int& selectedIndex, Camera& camera) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    bool hasChildren = false;
    for (int c = 0; c < static_cast<int>(objects.size()); ++c) {
        if (c != index && objects[c].parentId == objects[index].id) {
            hasChildren = true;
            break;
        }
    }

    bool isSelected = (selectedIndex == index);
    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
    if (!hasChildren) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
    if (isSelected) flags |= ImGuiTreeNodeFlags_Selected;

    std::string icon = objects[index].isLight ? "[*]" : "[O]";
    std::string label = icon + " " + objects[index].name;

    if (isSelected) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
    bool opened = ImGui::TreeNodeEx((void*)(intptr_t)objects[index].id, flags, "%s", label.c_str());
    if (isSelected) {
        ImGui::PopStyleColor();
        ImVec2 rMin = ImGui::GetItemRectMin();
        ImVec2 rMax = ImGui::GetItemRectMax();
        ImDrawList* dl = ImGui::GetWindowDrawList();
        Theme::DrawGoldLeftBar(dl, rMin, rMax, 2.5f);
        dl->AddRect(rMin, rMax, C::ToU32(C::GoldBorderSoft), 3.0f, 0, 1.0f);
    }

    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
        selectedIndex = index;
        camera.Focus(glm::vec3(objects[index].model[3]), 5.0f);
    }

    if (hasChildren && opened) {
        for (int c = 0; c < static_cast<int>(objects.size()); ++c) {
            if (c != index && objects[c].parentId == objects[index].id) {
                RenderHierarchyNode(objects, c, selectedIndex, camera);
            }
        }
        ImGui::TreePop();
    }
}

void EditorUI::RenderContentBrowser(std::function<void(int)> onSpawn) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::Begin("Content Browser");

    const float leftW = 168.0f;
    // Left Folder Tree
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("##CBFolders", ImVec2(leftW, 0.0f), true);
    {
        ImDrawList* fdl = ImGui::GetWindowDrawList();
        const char* folders[] = { "All Assets", "3D Meshes", "Materials", "Blueprints", "Scenes", "Textures" };
        for (int f = 0; f < IM_ARRAYSIZE(folders); ++f) {
            bool sel = (selectedContentFolder == f);
            ImVec2 rMin = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 rMax(rMin.x + rw, rMin.y + 26.0f);
            ImGui::PushID(f);
            if (ImGui::InvisibleButton("##CBFolder", ImVec2(rw, 26.0f))) {
                selectedContentFolder = f;
            }
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (sel) {
                fdl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 3.0f);
                Theme::DrawGoldLeftBar(fdl, rMin, rMax, 2.0f);
            } else if (hov) {
                fdl->AddRectFilled(rMin, rMax, C::ToU32(C::HoverNeutral), 3.0f);
            }
            fdl->AddText(ImVec2(rMin.x + 10.0f, rMin.y + 5.0f), sel ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary), folders[f]);
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine();

    // Right Asset Tile Grid
    ImGui::BeginChild("##CBAssets", ImVec2(0.0f, 0.0f), false);
    {
        if (Theme::GoldOutlineButton("+ Import", ImVec2(78.0f, 24.0f), false)) {
            showAssetImporterModal = true;
        }
        ImGui::SameLine();
        ImGui::PushItemWidth(260.0f);
        ImGui::InputTextWithHint("##CBSearch", "Search content...", contentSearchBuffer, sizeof(contentSearchBuffer));
        ImGui::PopItemWidth();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 4));

        struct AssetTile { const char* name; const char* kind; int folderCat; int spawnMeshId; int iconType; };
        const AssetTile assets[] = {
            { "SM_Cube",            "3D Mesh",   1,  0, 0 },
            { "SM_Sphere",          "3D Mesh",   1,  1, 1 },
            { "SM_Capsule",         "3D Mesh",   1,  2, 0 },
            { "SM_GroundPlane",     "3D Mesh",   1,  3, 0 },
            { "M_BrushedGold",      "Material",  2, -1, 2 },
            { "M_ObsidianSlate",    "Material",  2, -1, 3 },
            { "PlayerController.bp","Blueprint", 3, -2, 4 },
            { "Level_01.cogent",    "Scene",     4, -1, 5 }
        };

        std::string q(contentSearchBuffer);
        for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        ImDrawList* adl = ImGui::GetWindowDrawList();
        const float tileW = 104.0f, tileH = 102.0f, spacing = 10.0f;
        float availW = ImGui::GetContentRegionAvail().x;
        int perRow = std::max(1, static_cast<int>((availW + spacing) / (tileW + spacing)));
        int col = 0;

        for (int a = 0; a < IM_ARRAYSIZE(assets); ++a) {
            const auto& tile = assets[a];
            if (selectedContentFolder != 0 && tile.folderCat != selectedContentFolder) continue;
            if (!q.empty()) {
                std::string ln(tile.name);
                for (char& ch : ln) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (ln.find(q) == std::string::npos) continue;
            }

            if (col > 0 && col % perRow != 0) ImGui::SameLine(0.0f, spacing);
            ImVec2 t0 = ImGui::GetCursorScreenPos();
            ImVec2 t1(t0.x + tileW, t0.y + tileH);

            ImGui::PushID(a + 500);
            bool clicked = ImGui::InvisibleButton("##AssetTile", ImVec2(tileW, tileH));
            bool dblClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            if (clicked) selectedContentAsset = a;
            if (dblClicked) {
                if (tile.spawnMeshId >= 0 && onSpawn) {
                    onSpawn(tile.spawnMeshId);
                    sceneDirty = true;
                    PushToast("Spawned Asset", tile.name, 0);
                } else if (tile.spawnMeshId == -2) {
                    activeCenterTab = 1;
                    ImGui::SetWindowFocus("PlayerController.bp");
                } else if (tile.folderCat == 2) {
                    showAssetImporterModal = true;
                }
            }

            bool sel = (selectedContentAsset == a);
            adl->AddRectFilled(t0, t1, C::ToU32(sel ? C::Hex(0x1E1B12, 1.0f) : C::SurfaceL2), 5.0f);
            adl->AddRect(t0, t1, C::ToU32(sel ? C::GoldPrimary : (hov ? C::GoldBorderSoft : C::BorderDefault)), 5.0f, 0, sel ? 1.5f : 1.0f);

            ImVec2 ic(t0.x + tileW * 0.5f, t0.y + 34.0f);
            if (tile.iconType == 2) {
                Theme::DrawMaterialPreviewSphere(adl, ic, 18.0f, ImVec4(0.86f, 0.70f, 0.25f, 1.0f), 0.9f, 0.2f);
            } else if (tile.iconType == 3) {
                Theme::DrawMaterialPreviewSphere(adl, ic, 18.0f, ImVec4(0.28f, 0.30f, 0.34f, 1.0f), 0.2f, 0.7f);
            } else if (tile.iconType == 4) {
                adl->AddRectFilled(ImVec2(ic.x - 18, ic.y - 14), ImVec2(ic.x + 18, ic.y + 14), C::ToU32(C::BgCanvas), 3.0f);
                adl->AddRect(ImVec2(ic.x - 18, ic.y - 14), ImVec2(ic.x + 18, ic.y + 14), C::ToU32(C::GoldPrimary), 3.0f);
                adl->AddText(ImVec2(ic.x - 9, ic.y - 7), C::ToU32(C::GoldHover), "BP");
            } else {
                Theme::DrawWireframePolyhedronLogo(adl, ic, 18.0f);
            }

            adl->AddText(ImVec2(t0.x + 8.0f, t0.y + 64.0f), C::ToU32(C::TextPrimary), tile.name);
            if (Theme::GetFonts().caption) {
                adl->AddText(Theme::GetFonts().caption, 11.5f, ImVec2(t0.x + 8.0f, t0.y + 82.0f), C::ToU32(C::TextMuted), tile.kind);
            } else {
                adl->AddText(ImVec2(t0.x + 8.0f, t0.y + 82.0f), C::ToU32(C::TextMuted), tile.kind);
            }

            ++col;
            if (col % perRow == 0) ImGui::Dummy(ImVec2(0, 6));
        }
    }
    ImGui::EndChild();

    ImGui::End();
}

void EditorUI::PushUndoState(const std::vector<GameObject>& objects) {
    undoStack.push_back(objects);
    if (undoStack.size() > 50) {
        undoStack.erase(undoStack.begin());
    }
    redoStack.clear();
}

void EditorUI::Undo(std::vector<GameObject>& objects, int& selectedIndex) {
    if (undoStack.empty()) return;
    redoStack.push_back(objects);
    objects = std::move(undoStack.back());
    undoStack.pop_back();
    if (selectedIndex >= static_cast<int>(objects.size())) {
        selectedIndex = objects.empty() ? -1 : static_cast<int>(objects.size()) - 1;
    }
    LOG_INFO("Editor: Undo applied.");
}

void EditorUI::Redo(std::vector<GameObject>& objects, int& selectedIndex) {
    if (redoStack.empty()) return;
    undoStack.push_back(objects);
    objects = std::move(redoStack.back());
    redoStack.pop_back();
    if (selectedIndex >= static_cast<int>(objects.size())) {
        selectedIndex = objects.empty() ? -1 : static_cast<int>(objects.size()) - 1;
    }
    LOG_INFO("Editor: Redo applied.");
}

int EditorUI::PickObjectByRay(const glm::vec3& rayOrigin, const glm::vec3& rayDir, const std::vector<GameObject>& objects) const {
    int closestIdx = -1;
    float closestT = std::numeric_limits<float>::max();

    for (int i = 0; i < static_cast<int>(objects.size()); ++i) {
        if (!objects[i].visible) continue;
        const glm::vec3& bmin = objects[i].aabbMin;
        const glm::vec3& bmax = objects[i].aabbMax;

        float tmin = 0.0f;
        float tmax = std::numeric_limits<float>::max();
        bool hit = true;

        for (int axis = 0; axis < 3; ++axis) {
            if (std::abs(rayDir[axis]) < 1e-6f) {
                if (rayOrigin[axis] < bmin[axis] || rayOrigin[axis] > bmax[axis]) {
                    hit = false;
                    break;
                }
            } else {
                float invD = 1.0f / rayDir[axis];
                float t1 = (bmin[axis] - rayOrigin[axis]) * invD;
                float t2 = (bmax[axis] - rayOrigin[axis]) * invD;
                if (t1 > t2) std::swap(t1, t2);
                tmin = std::max(tmin, t1);
                tmax = std::min(tmax, t2);
                if (tmin > tmax) {
                    hit = false;
                    break;
                }
            }
        }

        if (hit && tmin >= 0.0f && tmin < closestT) {
            closestT = tmin;
            closestIdx = i;
        }
    }
    return closestIdx;
}

void EditorUI::RenderConsole() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGui::Begin("Console");
    std::lock_guard<std::mutex> lock(consoleLogsMutex);
    if (Theme::SecondaryButton("Clear", ImVec2(64.0f, 24.0f))) consoleLogs.clear();
    ImGui::SameLine();
    ImGui::TextColored(C::TextSecondary, "Logs: %zu", consoleLogs.size());
    ImGui::Separator();

    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::BeginChild("ScrollingRegion", ImVec2(0, 0), true, ImGuiWindowFlags_HorizontalScrollbar);
    if (Theme::GetFonts().mono) ImGui::PushFont(Theme::GetFonts().mono);
    for (const auto& log : consoleLogs) {
        ImVec4 color = C::TextPrimary;
        if (log.find("[INFO]") != std::string::npos) color = C::TextSecondary;
        else if (log.find("[WARN]") != std::string::npos) color = C::Warning;
        else if (log.find("[ERROR]") != std::string::npos) color = C::Danger;
        else if (log.find("[FATAL]") != std::string::npos) color = C::Danger;

        ImGui::PushStyleColor(ImGuiCol_Text, color);
        ImGui::TextUnformatted(log.c_str());
        ImGui::PopStyleColor();
    }
    if (Theme::GetFonts().mono) ImGui::PopFont();

    if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1.0f);

    ImGui::EndChild();
    ImGui::PopStyleColor();
    ImGui::End();
}

// ==================================================================================
//                  STANDARDIZED MODALS, SETTINGS & TOAST NOTIFICATIONS
// ==================================================================================
void EditorUI::RenderSettingsPanel() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(860.0f, 560.0f), ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);

    if (ImGui::Begin("Engine Settings", &showSettings, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetWindowPos();
        ImVec2 wMax(wMin.x + ImGui::GetWindowWidth(), wMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(dl, wMin, wMax, 1.5f);

        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
        ImGui::BeginChild("SettingsTabs", ImVec2(190, 0), true);
        const char* tabs[] = { "Graphics", "Editor", "Workspace", "Audio", "Physics", "AI Runtime", "Network", "Build", "Plugin", "Asset Pipeline" };
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        for (int i = 0; i < IM_ARRAYSIZE(tabs); i++) {
            bool selected = (selectedSettingsTab == i);
            ImVec2 rMin = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 rMax(rMin.x + rw, rMin.y + 30.0f);
            ImGui::PushID(i);
            if (ImGui::InvisibleButton("##SetTab", ImVec2(rw, 30.0f))) selectedSettingsTab = i;
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();
            if (selected) {
                tdl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 3.0f);
                Theme::DrawGoldLeftBar(tdl, rMin, rMax, 2.5f);
            } else if (hov) {
                tdl->AddRectFilled(rMin, rMax, C::ToU32(C::HoverNeutral), 3.0f);
            }
            tdl->AddText(ImVec2(rMin.x + 12.0f, rMin.y + 7.0f), selected ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary), tabs[i]);
        }
        ImGui::EndChild();
        ImGui::PopStyleColor();

        ImGui::SameLine();

        ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
        ImGui::BeginChild("SettingsContent", ImVec2(0, 0), true);
        ImGui::PushItemWidth(320);

        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::GoldPrimary, "%s Settings", tabs[selectedSettingsTab]);
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));

        if (selectedSettingsTab == 0) {
            ImGui::TextColored(C::TextSecondary, "Renderer API");
            const char* apis[] = { "Vulkan (Active)", "DirectX 12 (Experimental)" };
            ImGui::Combo("##API", &config_RendererAPI, apis, IM_ARRAYSIZE(apis));

            ImGui::Dummy(ImVec2(0, 6));
            ImGui::TextColored(C::TextSecondary, "GPU Selection");
            const char* gpus[] = { "Auto (High Performance)", "NVIDIA GeForce RTX", "Integrated GPU" };
            ImGui::Combo("##GPU", &config_GPUSelection, gpus, IM_ARRAYSIZE(gpus));

            ImGui::Dummy(ImVec2(0, 8));
            ImGui::TextColored(C::TextSecondary, "Fullscreen"); ImGui::SameLine(180.0f); Theme::GoldToggleSwitch("##FS", &config_Fullscreen);
            ImGui::TextColored(C::TextSecondary, "VSync");      ImGui::SameLine(180.0f); Theme::GoldToggleSwitch("##VS", &config_VSync);

            ImGui::Dummy(ImVec2(0, 10));
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0, 6));
            ImGui::TextColored(C::GoldPrimary, "ADVANCED FEATURES");
            ImGui::TextColored(C::TextSecondary, "Hardware Ray Tracing"); ImGui::SameLine(180.0f); Theme::GoldToggleSwitch("##RT", &config_RayTracing);
            ImGui::TextColored(C::TextSecondary, "Global Illumination");  ImGui::SameLine(180.0f); Theme::GoldToggleSwitch("##GI", &config_GlobalIllumination);
            ImGui::TextColored(C::TextSecondary, "Frame Generation");     ImGui::SameLine(180.0f); Theme::GoldToggleSwitch("##FG", &config_FrameGen);

            ImGui::Dummy(ImVec2(0, 8));
            ImGui::TextColored(C::TextSecondary, "Texture Quality");
            const char* texQual[] = { "Low", "Medium", "High", "Ultra" };
            ImGui::Combo("##Tex", &config_TextureQuality, texQual, IM_ARRAYSIZE(texQual));

            ImGui::TextColored(C::TextSecondary, "Render Scale");
            Theme::GoldSliderFloat("RenderScale", &config_RenderScale, 0.5f, 2.0f, "%.2fx");
        } else if (selectedSettingsTab == 1) {
            ImGui::TextColored(C::TextSecondary, "Active Theme");
            Theme::GoldOutlineButton("Obsidian Black & Metallic Gold (Active)", ImVec2(280.0f, 30.0f), true);
        } else {
            ImGui::TextColored(C::TextMuted, "Configuration options for %s will appear here.", tabs[selectedSettingsTab]);
        }

        ImGui::PopItemWidth();
        ImGui::EndChild();
        ImGui::PopStyleColor();
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
}

void EditorUI::RenderBuildExportModal() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BackdropDim);
    ImGui::Begin("##DimmerBuild", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::End();
    ImGui::PopStyleColor();

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(410.0f, 465.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));

    if (ImGui::Begin("##BuildExportModal", &showBuildExportModal, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetWindowPos();
        ImVec2 wMax(wMin.x + ImGui::GetWindowWidth(), wMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(dl, wMin, wMax, 1.5f);

        if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
        ImGui::TextColored(C::TextSecondary, "COGENT Engine v2.0");
        if (Theme::GetFonts().caption) ImGui::PopFont();
        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::TextPrimary, "Build & Export Settings");
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 6));

        ImGui::TextColored(C::TextSecondary, "Platform");
        const char* plats[] = { "Windows", "Linux", "Android", "WebGL" };
        for (int p = 0; p < 4; ++p) {
            if (p > 0) ImGui::SameLine(0.0f, 8.0f);
            bool sel = (buildPlatformIdx == p);
            if (sel) {
                if (Theme::GoldOutlineButton(plats[p], ImVec2(84.0f, 44.0f), true)) buildPlatformIdx = p;
            } else {
                if (Theme::SecondaryButton(plats[p], ImVec2(84.0f, 44.0f))) buildPlatformIdx = p;
            }
        }

        ImGui::Dummy(ImVec2(0, 10));
        ImGui::TextColored(C::TextSecondary, "Optimization");
        ImGui::TextColored(C::TextPrimary, "Compress Textures"); ImGui::SameLine(330.0f); Theme::GoldToggleSwitch("##BCT", &buildCompressTex);
        ImGui::TextColored(C::TextPrimary, "Generate Mipmaps");  ImGui::SameLine(330.0f); Theme::GoldToggleSwitch("##BGM", &buildGenMipmaps);
        ImGui::TextColored(C::TextPrimary, "Strip Debug Info");  ImGui::SameLine(330.0f); Theme::GoldToggleSwitch("##BSD", &buildStripDebug);

        ImGui::Dummy(ImVec2(0, 8));
        const char* targets[] = { "Low", "Medium", "High", "Ultra" };
        const char* apis[] = { "Vulkan", "DirectX 12" };
        ImGui::TextColored(C::TextSecondary, "Target"); ImGui::SameLine(110.0f); ImGui::PushItemWidth(-1.0f); ImGui::Combo("##BTarget", &buildTargetQuality, targets, 4); ImGui::PopItemWidth();
        ImGui::TextColored(C::TextSecondary, "API");    ImGui::SameLine(110.0f); ImGui::PushItemWidth(-1.0f); ImGui::Combo("##BApi", &buildApiIdx, apis, 2); ImGui::PopItemWidth();

        ImGui::Dummy(ImVec2(0, 12));
        Theme::DrawGoldProgressBar(buildProgress, ImVec2(-1.0f, 6.0f));
        ImGui::TextColored(C::TextSecondary, "Shaders Ready (%.0f%%)", buildProgress * 100.0f);

        ImGui::Dummy(ImVec2(0, 14));
        if (Theme::SecondaryButton("Cancel", ImVec2(174.0f, 34.0f))) {
            showBuildExportModal = false;
        }
        ImGui::SameLine(0.0f, 12.0f);
        if (Theme::GoldCTAButton("Build Engine", ImVec2(174.0f, 34.0f))) {
            buildProgress = 1.0f;
            showBuildExportModal = false;
            PushToast("Build Packaged", std::string("Target: ") + plats[buildPlatformIdx] + " (Vulkan)", 0);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void EditorUI::RenderAssetImporterModal() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BackdropDim);
    ImGui::Begin("##DimmerImport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::End();
    ImGui::PopStyleColor();

    static float impAlbedo[3] = { 0.86f, 0.72f, 0.34f };
    static float impMetallic = 0.82f;
    static float impRoughness = 0.18f;
    static int   impMapping = 0;

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(430.0f, 360.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(20.0f, 18.0f));

    if (ImGui::Begin("##AssetImporterModal", &showAssetImporterModal, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetWindowPos();
        ImVec2 wMax(wMin.x + ImGui::GetWindowWidth(), wMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(dl, wMin, wMax, 1.5f);

        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::TextPrimary, "Asset & Material Importer");
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::SameLine(ImGui::GetWindowWidth() - 44.0f);
        if (Theme::SecondaryButton("X", ImVec2(24.0f, 24.0f))) showAssetImporterModal = false;
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 10));

        ImVec2 pOrigin = ImGui::GetCursorScreenPos();
        Theme::DrawMaterialPreviewSphere(dl, ImVec2(pOrigin.x + 62.0f, pOrigin.y + 54.0f), 42.0f,
                                         ImVec4(impAlbedo[0], impAlbedo[1], impAlbedo[2], 1.0f), impMetallic, impRoughness);
        ImGui::SetCursorPosX(160.0f);
        ImGui::BeginGroup();
        ImGui::TextColored(C::TextSecondary, "Albedo");
        ImGui::PushItemWidth(220.0f);
        ImGui::ColorEdit3("##ImpCol", impAlbedo);
        ImGui::PopItemWidth();
        ImGui::Dummy(ImVec2(0, 4));
        ImGui::TextColored(C::TextSecondary, "Mapping");
        const char* maps[] = { "Triplanar", "UV0 Standard", "World Aligned" };
        ImGui::PushItemWidth(220.0f);
        ImGui::Combo("##ImpMap", &impMapping, maps, 3);
        ImGui::PopItemWidth();
        ImGui::EndGroup();

        ImGui::SetCursorScreenPos(ImVec2(pOrigin.x, pOrigin.y + 120.0f));
        ImGui::PushItemWidth(-1.0f);
        ImGui::TextColored(C::TextSecondary, "Metallic");
        Theme::GoldSliderFloat("ImpMetallic", &impMetallic, 0.0f, 1.0f, "%.2f");
        ImGui::TextColored(C::TextSecondary, "Roughness");
        Theme::GoldSliderFloat("ImpRoughness", &impRoughness, 0.05f, 1.0f, "%.2f");
        ImGui::PopItemWidth();

        ImGui::Dummy(ImVec2(0, 14));
        if (Theme::SecondaryButton("Discard", ImVec2(182.0f, 34.0f))) {
            showAssetImporterModal = false;
        }
        ImGui::SameLine(0.0f, 14.0f);
        if (Theme::GoldCTAButton("Import Asset", ImVec2(182.0f, 34.0f))) {
            showAssetImporterModal = false;
            PushToast("Material Imported", "M_CustomGold added to Content Browser", 0);
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void EditorUI::RenderUnsavedChangesModal() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(vp->Pos);
    ImGui::SetNextWindowSize(vp->Size);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BackdropDim);
    ImGui::Begin("##DimmerUnsaved", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus);
    ImGui::End();
    ImGui::PopStyleColor();

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(410.0f, 250.0f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));

    if (ImGui::Begin("##UnsavedModal", &showUnsavedChangesModal, ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetWindowPos();
        ImVec2 wMax(wMin.x + ImGui::GetWindowWidth(), wMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(dl, wMin, wMax, 1.5f);

        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::TextPrimary, "Unsaved Scene Changes");
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::Separator();

        // Warning Triangle Emblem in Hairline Gold (Reference #5)
        ImVec2 triC(wMin.x + ImGui::GetWindowWidth() * 0.5f, wMin.y + 84.0f);
        dl->AddTriangle(ImVec2(triC.x, triC.y - 22.0f), ImVec2(triC.x - 24.0f, triC.y + 18.0f), ImVec2(triC.x + 24.0f, triC.y + 18.0f), C::ToU32(C::GoldPrimary), 1.8f);
        dl->AddText(ImVec2(triC.x - 3.0f, triC.y - 6.0f), C::ToU32(C::GoldHover), "!");

        ImGui::SetCursorPosY(118.0f);
        ImGui::TextWrapped("You have unsaved changes in '%s'. If you close now, you will lose your progress.", sceneFilePath.c_str());

        ImGui::SetCursorPosY(194.0f);
        if (Theme::SecondaryButton("Discard", ImVec2(172.0f, 34.0f))) {
            showUnsavedChangesModal = false;
            sceneDirty = false;
            if (pendingExitAfterSavePrompt) {
                glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
            }
        }
        ImGui::SameLine(0.0f, 14.0f);
        if (Theme::GoldCTAButton("Save & Continue", ImVec2(172.0f, 34.0f))) {
            showUnsavedChangesModal = false;
            sceneDirty = false;
            PushToast("Scene Saved", sceneFilePath, 0);
            if (pendingExitAfterSavePrompt) {
                glfwSetWindowShouldClose(glfwGetCurrentContext(), GLFW_TRUE);
            }
        }
    }
    ImGui::End();
    ImGui::PopStyleVar(2);
    ImGui::PopStyleColor(2);
}

void EditorUI::PushToast(const std::string& title, const std::string& detail, int kind, float progress) {
    EditorToast t;
    t.title = title;
    t.detail = detail;
    t.kind = kind;
    t.progress = progress;
    t.lifetime = 3.5f;
    t.age = 0.0f;
    toasts.push_back(t);
    if (toasts.size() > 4) {
        toasts.erase(toasts.begin());
    }
}

void EditorUI::RenderToasts(float deltaTime) {
    if (toasts.empty()) return;
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    float dt = std::clamp(deltaTime, 0.0f, 0.1f);
    for (auto it = toasts.begin(); it != toasts.end(); ) {
        it->age += dt;
        if (it->age >= it->lifetime) it = toasts.erase(it);
        else ++it;
    }
    if (toasts.empty()) return;

    ImGuiViewport* vp = ImGui::GetMainViewport();
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    const float cardW = 310.0f;
    const float margin = 20.0f;
    float yCursor = vp->Pos.y + vp->Size.y - margin;

    for (int i = static_cast<int>(toasts.size()) - 1; i >= 0; --i) {
        const auto& t = toasts[i];
        float cardH = t.detail.empty() ? 46.0f : 62.0f;
        float alpha = (t.lifetime - t.age < 0.4f) ? std::clamp((t.lifetime - t.age) / 0.4f, 0.0f, 1.0f) : 1.0f;

        ImVec2 p0(vp->Pos.x + vp->Size.x - cardW - margin, yCursor - cardH);
        ImVec2 p1(vp->Pos.x + vp->Size.x - margin, yCursor);

        ImVec4 bg = C::ModalBg; bg.w = 0.96f * alpha;
        ImVec4 br = (t.kind == 2) ? C::Warning : C::BorderDefault; br.w = alpha;
        ImVec4 bar = (t.kind == 2) ? C::Warning : C::GoldPrimary; bar.w = alpha;

        dl->AddRectFilled(p0, p1, C::ToU32(bg), 6.0f);
        dl->AddRect(p0, p1, C::ToU32(br), 6.0f, 0, 1.0f);
        dl->AddRectFilled(p0, ImVec2(p0.x + 4.0f, p1.y), C::ToU32(bar), 6.0f, ImDrawFlags_RoundCornersLeft);

        ImVec4 titleCol = C::TextPrimary; titleCol.w = alpha;
        ImVec4 detCol = C::TextSecondary; detCol.w = alpha;
        if (Theme::GetFonts().semibold) {
            dl->AddText(Theme::GetFonts().semibold, 14.5f, ImVec2(p0.x + 16.0f, p0.y + 11.0f), C::ToU32(titleCol), t.title.c_str());
        } else {
            dl->AddText(ImVec2(p0.x + 16.0f, p0.y + 11.0f), C::ToU32(titleCol), t.title.c_str());
        }
        if (!t.detail.empty()) {
            dl->AddText(ImVec2(p0.x + 16.0f, p0.y + 33.0f), C::ToU32(detCol), t.detail.c_str());
        }

        // Bottom subtle lifetime progress line in Gold
        float rem = std::clamp(1.0f - (t.age / t.lifetime), 0.0f, 1.0f);
        dl->AddRectFilled(ImVec2(p0.x + 4.0f, p1.y - 2.0f), ImVec2(p0.x + 4.0f + (cardW - 8.0f) * rem, p1.y), C::ToU32(bar));

        yCursor -= (cardH + 10.0f);
    }
}
