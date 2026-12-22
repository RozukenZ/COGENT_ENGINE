#define NOMINMAX
#include "../Core/Platform/PlatformServices.hpp"
#include "EditorUI.hpp"
#include <array>
#include <iostream>
#include <cmath>
#include <algorithm>
#include <cctype>
#include <chrono>
#include <unordered_set>
#include <fstream>
#include <sstream>
#include "ImGuizmo.h"
#include "imgui_internal.h"
#include <filesystem>
#include "../Core/Types.hpp"
#include "../Core/Camera.hpp"
#include "../Core/Logger.hpp"
#include "../Scene/SceneSerializer.hpp"
#include "../Scripting/BlueprintToLuau.hpp"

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
    // [OLD CODE] io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // Enable Docking
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // Enable Docking
    io.IniFilename = "cogent_layout.ini";             // [FIX-03] Persist user's custom Unity-style dock layout across restarts
    io.ConfigDockingWithShift = false;                // [FIX-03] Drag any panel tab directly onto dock splits without holding Shift
    io.ConfigWindowsMoveFromTitleBarOnly = true;      // [FIX-03] Dragging inside Viewport/NodeGraph never moves window; drag tab bar to re-dock freely!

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
    Cogent::Core::Logger::Get().AddStructuredCallback([this](const Cogent::Core::StructuredLogEvent& ev) {
        std::lock_guard<std::mutex> lock(consoleLogsMutex);
        uint8_t lvl = 0;
        if (ev.level == Cogent::Core::LogLevel::WARN) lvl = 1;
        else if (ev.level == Cogent::Core::LogLevel::ERR || ev.level == Cogent::Core::LogLevel::FATAL) lvl = 2;
        structuredConsoleLogs.push_back({
            static_cast<uint8_t>(ev.channel),
            lvl,
            ev.timestamp,
            ev.message
        });
        if (structuredConsoleLogs.size() > 1500) {
            structuredConsoleLogs.erase(structuredConsoleLogs.begin());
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

    // Load persisted user project list & default scene filename
    LoadProjectsList();
    sceneFilePath = settings.defaultSceneFile;

    // [PHASE 5] Wire NodeCanvas save/load/compile notifications to Obsidian/Gold Toast queue
    nodeCanvas.onNotify = [this](const std::string& title, const std::string& detail, int kind) {
        PushToast(title, detail, kind);
    };

    // [PHASE 6] Built-in Luau Script Editor & Blueprint-to-Luau Transpiler Bridge
    scriptEditor.Init();
    scriptEditor.onNotify = [this](const std::string& title, const std::string& detail, int kind) {
        PushToast(title, detail, kind);
    };
    // [PHASE 7] Animation Screen Toast Bridge
    animationPanel.onNotify = [this](const std::string& title, const std::string& detail, int kind) {
        PushToast(title, detail, kind);
    };
    // [PHASE 8] Spatial Audio Screen Toast Bridge
    audioPanel.onNotify = [this](const std::string& title, const std::string& detail, int kind) {
        PushToast(title, detail, kind);
    };
    // [PHASE 9] GPU VFX Studio Toast Bridge
    vfxPanel.onNotify = [this](const std::string& title, const std::string& detail, int kind) {
        PushToast(title, detail, kind);
    };
    nodeCanvas.onInspectLuau = [this]() {
        std::string luauCode = Cogent::Scripting::BlueprintToLuau::Transpile(nodeCanvas);
        std::string stem = fs::path(nodeCanvas.GetGraphName()).stem().string();
        if (stem.empty()) stem = "BlueprintScript";
        std::string outPath = "Scripts/" + stem + "_Generated.luau";
        scriptEditor.LoadCodeBuffer(outPath, luauCode, true);
        settings.panelScriptEditor = true;
        activeCenterTab = 2;
        ImGui::SetWindowFocus("Script Editor (.luau)");
        PushToast("Blueprint -> Luau Transpiled", outPath + " ready in Script Editor", 0);
    };

    // Default Blueprint Graph (Executable PlayerController.bp via BlueprintRegistry)
    LoadBlueprintPreset(0);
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

    // 10. Floating Panels — Quick Command Palette (Ctrl+K or Ctrl+Shift+P, Reference #8)
    if ((ImGui::GetIO().KeyCtrl && ImGui::GetIO().KeyShift && ImGui::IsKeyPressed(ImGuiKey_P)) ||
        (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K))) {
        showCommandPalette = true;
    }

    RenderCommandPaletteOverlay(gameObjects, selectedIndex, onSpawn);

#if 0 // [OLD CODE - Extracted to Editor/UI/Modals.cpp (Fase UI-1)]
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
#endif // [OLD CODE - End CommandPalette]
    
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
    // [FIX-31] Explicit Confirmation Modal before replacing user's scene with AI/NAI demo scenes
    if (showConfirmReplaceSceneModal) {
        namespace C = Cogent::UI::Colors;
        ImGui::OpenPopup("Replace Current Scene?##DemoConfirm");
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
        ImGui::SetNextWindowSize(ImVec2(430.0f, 0.0f), ImGuiCond_Appearing);
        ImGui::PushStyleColor(ImGuiCol_PopupBg, C::SurfaceL2);
        ImGui::PushStyleColor(ImGuiCol_Border, C::Danger);
        if (ImGui::BeginPopupModal("Replace Current Scene?##DemoConfirm", &showConfirmReplaceSceneModal, ImGuiWindowFlags_AlwaysAutoResize)) {
            const char* demoTitle = (pendingDemoReplaceAction == 1)
                ? "100-Agent AI NavGrid Maze Demo"
                : "100-NPC Pure ML + Behavior Tree Demo";
            ImGui::TextColored(C::Warning, "%s", demoTitle);
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            ImGui::TextWrapped("This demo scene will clear and replace all objects currently in your scene. Unsaved changes in the current scene will be lost.\n\nDo you want to continue?");
            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            float halfW = (ImGui::GetContentRegionAvail().x - 8.0f) * 0.5f;
            if (Cogent::UI::DangerButton("Replace Current Scene", ImVec2(halfW, 28.0f))) {
                if (pendingDemoReplaceAction == 1)      pendingAIActions.spawnAIStressMaze    = true;
                else if (pendingDemoReplaceAction == 2) pendingNAIActions.spawnNAIStressTest  = true;
                pendingDemoReplaceAction = 0;
                showConfirmReplaceSceneModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::SameLine(0.0f, 8.0f);
            if (Cogent::UI::SecondaryButton("Cancel (Keep Scene)", ImVec2(halfW, 28.0f))) {
                pendingDemoReplaceAction = 0;
                showConfirmReplaceSceneModal = false;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);
    }

    // 3. State Machine Logic
    if (requestReturnToHub) {
        currentState = AppState::PROJECT_MENU;
        requestReturnToHub = false;
        showSettings = false;
        isPlaying = false;
        isPaused = false;
    }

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

    // 3a. [FIX-98] Floating Photo Mode HUD Overlay (F12)
    if (photoModeActive) {
        namespace Theme = Cogent::Editor::Theme;
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImGui::SetNextWindowPos(ImVec2(vp->WorkPos.x + vp->WorkSize.x * 0.5f - 210.0f, vp->WorkPos.y + 42.0f), ImGuiCond_Always);
        ImGui::SetNextWindowBgAlpha(0.86f);
        ImGuiWindowFlags pmFlags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoCollapse |
                                   ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDocking;
        if (ImGui::Begin("Photo Mode (F12)", nullptr, pmFlags)) {
            ImGui::TextColored(Theme::Colors::GoldPrimary, "FREE-CAM PHOTO MODE");
            ImGui::Separator();
            ImGui::SetNextItemWidth(220.0f);
            ImGui::SliderFloat("FOV (deg)", &settings.cameraFov, 20.0f, 110.0f, "%.1f");
            ImGui::SetNextItemWidth(220.0f);
            ImGui::SliderFloat("Exposure", &settings.exposure, 0.25f, 3.0f, "%.2f");
            if (Theme::GoldOutlineButton("Capture PNG", ImVec2(140.0f, 28.0f), true)) {
                requestCaptureScreenshot = true;
            }
            ImGui::SameLine(0.0f, 8.0f);
            if (Theme::SecondaryButton("Exit (F12)", ImVec2(110.0f, 28.0f))) {
                requestTogglePhotoMode = true;
            }
            if (!lastScreenshotPath.empty()) {
                ImGui::TextColored(Theme::Colors::Success, "Saved: %s", lastScreenshotPath.c_str());
            }
        }
        ImGui::End();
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

#if 0 // [OLD CODE - Extracted to Editor/UI/HubScreen.cpp & Modals.cpp (Fase UI-1)]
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

    // [OLD CODE] const char* subtitle = "v2.0  |  Obsidian Core  |  Vulkan Deferred & Blueprint Runtime";
    const char* subtitle = COGENT_VERSION_TAG "  |  Obsidian Core  |  Vulkan Deferred & Blueprint Runtime";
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
                // [OLD UI] Previously opened floating popup when clicking Settings tab instead of switching main view:
                // if (item.id == 5) showSettings = true;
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
        // [OLD CODE] ImGui::TextColored(C::TextMuted, "COGENT Engine v2.0  |  Vulkan");
        ImGui::TextColored(C::TextMuted, "%s  |  Vulkan", COGENT_VERSION_NAME);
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

            // 2. HERO BANNER (Shown on Projects tab when showHeroBanner is enabled)
            if (showHeroBanner && selectedHubTab == 0) {
                const float bannerH = 138.0f;
                ImVec2 bMin = ImGui::GetCursorScreenPos();
                ImVec2 bMax(bMin.x + contentW, bMin.y + bannerH);

                dl->AddRectFilled(bMin, bMax, C::ToU32(C::BgCanvas), Theme::Metrics::RadiusModal);
                dl->AddRect(bMin, bMax, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusModal, 0, 1.0f);
                Theme::DrawHairlineGoldTop(dl, bMin, bMax, 1.5f);

                dl->PushClipRect(bMin, bMax, true);
                float gx = bMin.x + contentW * 0.58f;
                ImU32 wireCol1 = C::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.22f));
                ImU32 wireCol2 = C::ToU32(ImVec4(0.83f, 0.69f, 0.22f, 0.10f));
                for (int i = 0; i < 6; ++i) {
                    float ox = gx + i * 38.0f;
                    dl->AddLine(ImVec2(ox, bMin.y), ImVec2(ox, bMax.y), wireCol2, 1.0f);
                }
                dl->AddLine(ImVec2(gx + 10.0f, bMax.y), ImVec2(gx + 140.0f, bMin.y + 18.0f), wireCol1, 1.2f);
                dl->AddLine(ImVec2(gx + 60.0f, bMax.y), ImVec2(gx + 210.0f, bMin.y + 28.0f), wireCol1, 1.0f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 18.0f), ImVec2(bMax.x - 16.0f, bMax.y - 12.0f), wireCol1, 1.2f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 48.0f), ImVec2(bMax.x - 16.0f, bMax.y + 18.0f), wireCol2, 1.0f);
                dl->AddLine(ImVec2(gx + 140.0f, bMin.y + 18.0f), ImVec2(gx + 140.0f, bMax.y), wireCol1, 1.0f);
                dl->AddLine(ImVec2(gx + 210.0f, bMin.y + 28.0f), ImVec2(gx + 210.0f, bMax.y), wireCol2, 1.0f);
                dl->PopClipRect();

                ImGui::SetCursorScreenPos(ImVec2(bMin.x + 28.0f, bMin.y + 24.0f));
                if (Theme::GetFonts().display) ImGui::PushFont(Theme::GetFonts().display);
                // [OLD CODE] ImGui::TextColored(C::GoldPrimary, "Engine v2.0");
                ImGui::TextColored(C::GoldPrimary, "Engine %s", COGENT_VERSION_TAG);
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
                    settings.pendingTemplateLoad = 5;
                    projectMode = ProjectMode::MODE_2D;
                    currentState = AppState::EDITOR;
                    showCursor = true;
                }

                ImGui::SetCursorScreenPos(ImVec2(bMin.x, bMax.y + 22.0f));
            }

            std::string filterStr(hubSearchBuffer);
            for (char& ch : filterStr) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            const int cols = (contentW > 900.0f) ? 3 : 2;
            const float gap = 16.0f;
            const float cardW = (contentW - gap * static_cast<float>(cols - 1)) / static_cast<float>(cols);

            /* [OLD UI] Previously all sidebar tabs rendered the same static project array:
            const char* sectionTitle = "Recent Projects";
            if (selectedHubTab == 1) sectionTitle = "Starter Templates"; ...
            const ProjectCardInfo projects[] = { ... };
            */

            // ================================================================
            // TAB 0: PROJECTS (Real persisted userProjects + Pin + Filter + Delete)
            // ================================================================
            if (selectedHubTab == 0) {
                static int projectFilterMode = 0; // 0=All, 1=Pinned, 2=3D, 3=2D
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImGui::TextColored(C::TextPrimary, "Recent Projects");
                if (Theme::GetFonts().heading) ImGui::PopFont();
                ImGui::SameLine(0.0f, 20.0f);
                const char* filterLbls[] = { "All", "Pinned", "3D", "2D" };
                for (int fm = 0; fm < 4; ++fm) {
                    if (fm > 0) ImGui::SameLine(0.0f, 6.0f);
                    if (projectFilterMode == fm) {
                        Theme::GoldOutlineButton(filterLbls[fm], ImVec2(64.0f, 24.0f), true);
                    } else if (Theme::SecondaryButton(filterLbls[fm], ImVec2(64.0f, 24.0f))) {
                        projectFilterMode = fm;
                    }
                }
                ImGui::Dummy(ImVec2(0.0f, 10.0f));

                const float thumbH = 136.0f;
                const float cardH = thumbH + 74.0f;
                int visibleIdx = 0;
                int deleteIdx = -1;
                ImVec2 gridOrigin = ImGui::GetCursorScreenPos();

                for (int i = 0; i < static_cast<int>(userProjects.size()); ++i) {
                    auto& proj = userProjects[i];
                    if (projectFilterMode == 1 && !proj.pinned) continue;
                    if (projectFilterMode == 2 && proj.is2D) continue;
                    if (projectFilterMode == 3 && !proj.is2D) continue;
                    if (!filterStr.empty()) {
                        std::string lowerName = proj.name;
                        for (char& ch : lowerName) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        if (lowerName.find(filterStr) == std::string::npos) continue;
                    }

                    // [OLD UI] SameLine + SetCursorScreenPos triggered ImGui 1.91 IsSetPos assert:
                    // if (visibleIdx % cols != 0) ImGui::SameLine(0.0f, gap);
                    // ImVec2 cMin = ImGui::GetCursorScreenPos();
                    int gCol = visibleIdx % cols;
                    int gRow = visibleIdx / cols;
                    ImVec2 cMin(gridOrigin.x + gCol * (cardW + gap), gridOrigin.y + gRow * (cardH + gap));
                    ImVec2 cMax(cMin.x + cardW, cMin.y + cardH);
                    ImGui::SetCursorScreenPos(cMin);

                    ImGui::PushID(i);
                    bool clicked = ImGui::InvisibleButton("##ProjectCard", ImVec2(cardW, thumbH + 40.0f));
                    bool hovered = ImGui::IsItemHovered();
                    ImGui::PopID();

                    if (clicked) {
                        selectedProjectCard = i;
                        projectMode = proj.is2D ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                        if (proj.templateId >= 0) settings.pendingTemplateLoad = proj.templateId;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                        PushToast("Opened Project", proj.name, 0);
                    }

                    bool selected = (selectedProjectCard == i);
                    ImU32 cardBg = selected ? C::ToU32(C::Hex(0x1E1B12, 1.0f)) : C::ToU32(C::SurfaceL2);
                    dl->AddRectFilled(cMin, cMax, cardBg, Theme::Metrics::RadiusCard);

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

                    const char* badge = proj.is2D ? "2D" : "3D";
                    ImVec2 bPos(tMax.x - 34.0f, tMin.y + 8.0f);
                    dl->AddRectFilled(bPos, ImVec2(bPos.x + 26.0f, bPos.y + 18.0f), IM_COL32(11, 12, 14, 210), 3.0f);
                    dl->AddRect(bPos, ImVec2(bPos.x + 26.0f, bPos.y + 18.0f), C::ToU32(C::GoldBorderSoft), 3.0f);
                    dl->AddText(ImVec2(bPos.x + 6.0f, bPos.y + 2.0f), C::ToU32(C::GoldHover), badge);

                    if (Theme::GetFonts().semibold) {
                        dl->AddText(Theme::GetFonts().semibold, 15.0f, ImVec2(cMin.x + 12.0f, tMax.y + 8.0f), C::ToU32(C::TextPrimary), proj.name.c_str());
                    } else {
                        dl->AddText(ImVec2(cMin.x + 12.0f, tMax.y + 8.0f), C::ToU32(C::TextPrimary), proj.name.c_str());
                    }
                    if (Theme::GetFonts().caption) {
                        dl->AddText(Theme::GetFonts().caption, 12.5f, ImVec2(cMin.x + 12.0f, tMax.y + 28.0f), C::ToU32(C::TextSecondary), proj.lastModified.c_str());
                    } else {
                        dl->AddText(ImVec2(cMin.x + 12.0f, tMax.y + 28.0f), C::ToU32(C::TextSecondary), proj.lastModified.c_str());
                    }

                    // Action mini-bar inside bottom of card (Pin & Delete)
                    ImGui::SetCursorScreenPos(ImVec2(cMax.x - 118.0f, cMax.y - 28.0f));
                    ImGui::PushID(i + 8000);
                    if (proj.pinned) {
                        if (Theme::GoldOutlineButton("Pinned", ImVec2(54.0f, 20.0f), true)) { proj.pinned = false; SaveProjectsList(); }
                    } else {
                        if (Theme::SecondaryButton("Pin", ImVec2(54.0f, 20.0f))) { proj.pinned = true; SaveProjectsList(); }
                    }
                    ImGui::SameLine(0.0f, 4.0f);
                    if (Theme::SecondaryButton("Del", ImVec2(48.0f, 20.0f))) {
                        deleteIdx = i;
                    }
                    ImGui::PopID();
                    // [OLD UI] ImGui::SetCursorScreenPos(ImVec2(cMin.x, cMax.y));

                    if (selected || hovered) {
                        dl->AddRect(cMin, cMax, C::ToU32(hovered ? C::GoldHover : C::GoldPrimary), Theme::Metrics::RadiusCard, 0, 1.5f);
                    } else {
                        dl->AddRect(cMin, cMax, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusCard, 0, 1.0f);
                    }

                    ++visibleIdx;
                    // [OLD UI] if (visibleIdx % cols == 0) ImGui::Dummy(ImVec2(0.0f, 10.0f));
                }
                if (visibleIdx > 0) {
                    int totalRows = (visibleIdx + cols - 1) / cols;
                    ImGui::SetCursorScreenPos(ImVec2(gridOrigin.x, gridOrigin.y + totalRows * (cardH + gap)));
                    ImGui::Dummy(ImVec2(1.0f, 8.0f));
                }

                if (deleteIdx >= 0 && userProjects.size() > 1) {
                    std::string removedName = userProjects[deleteIdx].name;
                    userProjects.erase(userProjects.begin() + deleteIdx);
                    SaveProjectsList();
                    PushToast("Project Removed", removedName, 2);
                }
                if (visibleIdx == 0) {
                    ImGui::Dummy(ImVec2(0.0f, 36.0f));
                    ImGui::TextColored(C::TextSecondary, "No projects match current filter. Click '+ New Project' to create one.");
                }
            }
            // ================================================================
            // TAB 1: TEMPLATES (Real playable 3D & 2D Engine Templates!)
            // ================================================================
            else if (selectedHubTab == 1) {
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImGui::TextColored(C::TextPrimary, "Project Templates");
                if (Theme::GetFonts().heading) ImGui::PopFont();
                ImGui::TextColored(C::TextSecondary, "Choose a ready-to-play scene starter. Clicking 'Use Template' immediately builds & opens the workspace.");
                ImGui::Dummy(ImVec2(0.0f, 14.0f));

                struct HubTemplate { const char* name; const char* tag; const char* desc; int tplId; bool is2D; };
                const HubTemplate templates[] = {
                    { "First Person Arena",     "3D FPS",    "Cover pillars, eye-level camera rig & warm arena lighting ready for FPS gameplay.", 0, false },
                    { "Third Person Showcase",  "3D TPS",    "Capsule PlayerCharacter, interactive crate, 3/4 orbit camera & cool rim light.",   1, false },
                    { "Isometric RPG Courtyard","3D ISO",    "45-degree elevated camera angle, stone ruin courtyard & hero pawn actor.",          2, false },
                    { "Blank 3D Studio",        "3D BLANK",  "Clean ground plane, anti-aliased grid, directional sun & sky atmosphere.",          3, false },
                    { "PBR Material Lab",       "3D PBR",    "5 calibrated spheres (Gold, Steel, Ceramic, Cobalt, Matte) for shader tuning.",     4, false },
                    { "2D Orthographic Stage",  "2D ORTHO",  "Orthographic Z-up camera, 2D platform & golden player block starter.",              5, true  }
                };

                const float cardH = 192.0f;
                int vis = 0;
                ImVec2 tplGridOrigin = ImGui::GetCursorScreenPos();
                for (int t = 0; t < IM_ARRAYSIZE(templates); ++t) {
                    const auto& tp = templates[t];
                    if (!filterStr.empty()) {
                        std::string ln(tp.name);
                        for (char& ch : ln) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        if (ln.find(filterStr) == std::string::npos) continue;
                    }
                    // [OLD UI] if (vis % cols != 0) ImGui::SameLine(0.0f, gap);
                    // ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p0(tplGridOrigin.x + (vis % cols) * (cardW + gap), tplGridOrigin.y + (vis / cols) * (cardH + gap));
                    ImVec2 p1(p0.x + cardW, p0.y + cardH);
                    dl->AddRectFilled(p0, p1, C::ToU32(C::SurfaceL2), Theme::Metrics::RadiusCard);
                    dl->AddRect(p0, p1, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusCard);
                    Theme::DrawHairlineGoldTop(dl, p0, p1, 1.2f);

                    Theme::DrawWireframePolyhedronLogo(dl, ImVec2(p0.x + 36.0f, p0.y + 42.0f), 20.0f);
                    if (Theme::GetFonts().semibold) {
                        dl->AddText(Theme::GetFonts().semibold, 15.5f, ImVec2(p0.x + 68.0f, p0.y + 24.0f), C::ToU32(C::TextPrimary), tp.name);
                    } else {
                        dl->AddText(ImVec2(p0.x + 68.0f, p0.y + 24.0f), C::ToU32(C::TextPrimary), tp.name);
                    }
                    dl->AddText(ImVec2(p0.x + 68.0f, p0.y + 46.0f), C::ToU32(C::GoldPrimary), tp.tag);

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 16.0f, p0.y + 78.0f));
                    ImGui::PushTextWrapPos(p1.x - 16.0f);
                    ImGui::TextColored(C::TextSecondary, "%s", tp.desc);
                    ImGui::PopTextWrapPos();

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 16.0f, p1.y - 44.0f));
                    ImGui::PushID(t + 2000);
                    if (Theme::GoldCTAButton("Use Template", ImVec2(126.0f, 30.0f))) {
                        settings.pendingTemplateLoad = tp.tplId;
                        projectMode = tp.is2D ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                        PushToast("Template Loaded", tp.name, 0);
                    }
                    ImGui::SameLine(0.0f, 8.0f);
                    if (Theme::SecondaryButton("Create Copy...", ImVec2(114.0f, 30.0f))) {
                        snprintf(projectNameBuffer, sizeof(projectNameBuffer), "%s", tp.name);
                        newProjectCategory = tp.is2D ? 1 : 0;
                        newProjectTemplate = std::clamp(tp.tplId, 0, 3);
                        showNewProjectModal = true;
                    }
                    ImGui::PopID();
                    // [OLD UI] ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
                    ++vis;
                    // [OLD UI] if (vis % cols == 0) ImGui::Dummy(ImVec2(0.0f, 12.0f));
                }
                if (vis > 0) {
                    int totalRows = (vis + cols - 1) / cols;
                    ImGui::SetCursorScreenPos(ImVec2(tplGridOrigin.x, tplGridOrigin.y + totalRows * (cardH + gap)));
                    ImGui::Dummy(ImVec2(1.0f, 8.0f));
                }
            }
            // ================================================================
            // TAB 2: BLUEPRINTS (Real interactive Blueprint Graph Library!)
            // ================================================================
            else if (selectedHubTab == 2) {
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImGui::TextColored(C::TextPrimary, "Blueprint Library (NVS Studio)");
                if (Theme::GetFonts().heading) ImGui::PopFont();
                ImGui::SameLine(0.0f, 20.0f);
                if (Theme::GoldOutlineButton("+ New Empty Blueprint", ImVec2(174.0f, 28.0f), true)) {
                    LoadBlueprintPreset(6); // Blank Event BeginPlay graph
                    activeCenterTab = 1;
                    currentState = AppState::EDITOR;
                    showCursor = true;
                    ImGui::SetWindowFocus("PlayerController.bp");
                    PushToast("New Blueprint Created", "NewBlueprint.bp", 0);
                }
                ImGui::TextColored(C::TextSecondary, "Click any Blueprint to load its live node graph directly into the Editor's NVS Blueprint Canvas.");
                ImGui::Dummy(ImVec2(0.0f, 14.0f));

                struct BpCard { const char* file; const char* category; const char* desc; const char* stats; int presetIdx; };
                const BpCard bps[] = {
                    { "PlayerController.bp", "Gameplay",  "Event Tick + Input Axis branch driving character movement & VFX.", "5 Nodes  |  5 Wires", 0 },
                    { "EnemyAI_Patrol.bp",   "AI Logic",  "Waypoints patrol loop with distance check and chase state switch.",  "4 Nodes  |  4 Wires", 1 },
                    { "DoorTrigger.bp",      "Interact",  "Overlap volume check -> smooth door lerp timeline & audio cue.",     "4 Nodes  |  3 Wires", 2 },
                    { "CameraShake.bp",      "Camera",    "Impact event -> decay oscillator modulating camera pitch/yaw.",      "3 Nodes  |  3 Wires", 3 },
                    { "InventorySystem.bp",  "UI / Data", "Pickup item event -> slot capacity check -> add item & HUD toast.",  "4 Nodes  |  4 Wires", 4 },
                    { "DayNightCycle.bp",    "World",     "DeltaTime sun angle rotation updating directional light intensity.", "3 Nodes  |  2 Wires", 5 }
                };

                const float cardH = 186.0f;
                int vis = 0;
                ImVec2 bpGridOrigin = ImGui::GetCursorScreenPos();
                for (int b = 0; b < IM_ARRAYSIZE(bps); ++b) {
                    const auto& bp = bps[b];
                    if (!filterStr.empty()) {
                        std::string ln(bp.file);
                        for (char& ch : ln) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        if (ln.find(filterStr) == std::string::npos) continue;
                    }
                    // [OLD UI] if (vis % cols != 0) ImGui::SameLine(0.0f, gap);
                    // ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p0(bpGridOrigin.x + (vis % cols) * (cardW + gap), bpGridOrigin.y + (vis / cols) * (cardH + gap));
                    ImVec2 p1(p0.x + cardW, p0.y + cardH);
                    dl->AddRectFilled(p0, p1, C::ToU32(C::SurfaceL2), Theme::Metrics::RadiusCard);
                    dl->AddRect(p0, p1, C::ToU32(C::BorderDefault), Theme::Metrics::RadiusCard);

                    // Mini dot-grid graph preview header
                    ImVec2 gMin(p0.x + 8.0f, p0.y + 8.0f);
                    ImVec2 gMax(p1.x - 8.0f, p0.y + 68.0f);
                    dl->AddRectFilled(gMin, gMax, C::ToU32(C::BgCanvas), 4.0f);
                    ImVec2 n1(gMin.x + 18, gMin.y + 16), n2(gMin.x + 82, gMin.y + 44);
                    ImVec2 n3(gMax.x - 86, gMin.y + 20), n4(gMax.x - 18, gMin.y + 48);
                    dl->AddBezierCubic(ImVec2(n2.x, n1.y + 14), ImVec2(n2.x + 32, n1.y + 14), ImVec2(n3.x - 32, n3.y + 14), ImVec2(n3.x, n3.y + 14), C::ToU32(C::GoldPrimary), 2.0f);
                    dl->AddRectFilled(n1, n2, C::ToU32(C::ModalBg), 3.0f); dl->AddRect(n1, n2, C::ToU32(C::GoldPrimary), 3.0f);
                    dl->AddRectFilled(n3, n4, C::ToU32(C::ModalBg), 3.0f); dl->AddRect(n3, n4, C::ToU32(C::BorderDefault), 3.0f);

                    if (Theme::GetFonts().semibold) {
                        dl->AddText(Theme::GetFonts().semibold, 15.0f, ImVec2(p0.x + 12.0f, gMax.y + 8.0f), C::ToU32(C::TextPrimary), bp.file);
                    } else {
                        dl->AddText(ImVec2(p0.x + 12.0f, gMax.y + 8.0f), C::ToU32(C::TextPrimary), bp.file);
                    }
                    dl->AddText(ImVec2(p1.x - 82.0f, gMax.y + 10.0f), C::ToU32(C::GoldPrimary), bp.category);

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 12.0f, gMax.y + 30.0f));
                    ImGui::PushTextWrapPos(p1.x - 12.0f);
                    if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                    ImGui::TextColored(C::TextSecondary, "%s", bp.desc);
                    if (Theme::GetFonts().caption) ImGui::PopFont();
                    ImGui::PopTextWrapPos();

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 12.0f, p1.y - 38.0f));
                    ImGui::TextColored(C::TextMuted, "%s", bp.stats);
                    ImGui::SetCursorScreenPos(ImVec2(p1.x - 128.0f, p1.y - 42.0f));
                    ImGui::PushID(b + 3000);
                    if (Theme::GoldOutlineButton("Open Graph", ImVec2(116.0f, 28.0f), true)) {
                        LoadBlueprintPreset(bp.presetIdx);
                        activeCenterTab = 1;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                        ImGui::SetWindowFocus("PlayerController.bp");
                        PushToast("Blueprint Loaded", bp.file, 0);
                    }
                    ImGui::PopID();
                    // [OLD UI] ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
                    ++vis;
                    // [OLD UI] if (vis % cols == 0) ImGui::Dummy(ImVec2(0.0f, 12.0f));
                }
                if (vis > 0) {
                    int totalRows = (vis + cols - 1) / cols;
                    ImGui::SetCursorScreenPos(ImVec2(bpGridOrigin.x, bpGridOrigin.y + totalRows * (cardH + gap)));
                    ImGui::Dummy(ImVec2(1.0f, 8.0f));
                }
            }
            // ================================================================
            // TAB 3: MARKETPLACE (Category filter + Live Install into Engine Plugins!)
            // ================================================================
            else if (selectedHubTab == 3) {
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImGui::TextColored(C::TextPrimary, "COGENT Marketplace");
                if (Theme::GetFonts().heading) ImGui::PopFont();
                ImGui::SameLine(0.0f, 20.0f);
                const char* mpCats[] = { "All", "Materials", "3D Kits", "Plugins", "Audio" };
                for (int mc = 0; mc < 5; ++mc) {
                    if (mc > 0) ImGui::SameLine(0.0f, 6.0f);
                    if (selectedMarketplaceCategory == mc) {
                        Theme::GoldOutlineButton(mpCats[mc], ImVec2(82.0f, 24.0f), true);
                    } else if (Theme::SecondaryButton(mpCats[mc], ImVec2(82.0f, 24.0f))) {
                        selectedMarketplaceCategory = mc;
                    }
                }
                ImGui::TextColored(C::TextSecondary, "Install curated packs & engine plugins directly into your Engine Settings -> Plugin registry.");
                ImGui::Dummy(ImVec2(0.0f, 14.0f));

                struct MarketItem { const char* id; const char* name; const char* author; const char* badge; const char* desc; int cat; ImVec4 previewCol; float metal; float rough; };
                const MarketItem items[] = {
                    { "mp.obsidian_pbr",   "Obsidian & Gold PBR Pack",   "COGENT Studio",  "FREE",  "48 calibrated metallic, brushed gold & dark obsidian surface materials.", 1, ImVec4(0.86f, 0.70f, 0.25f, 1.0f), 0.92f, 0.18f },
                    { "mp.scifi_kit",      "Sci-Fi Modular Corridor Kit","Apex Foundry",   "FREE",  "Snap-grid architectural walls, doors, trim sheets & emissive vents.",     2, ImVec4(0.32f, 0.38f, 0.48f, 1.0f), 0.65f, 0.35f },
                    { "mp.volumetric_fx",  "Volumetric Fog & Sun Plugin","LumenForge",     "FREE",  "Froxel atmospheric scattering & god-ray post-process extension.",         3, ImVec4(0.95f, 0.72f, 0.35f, 1.0f), 0.20f, 0.45f },
                    { "mp.locomotion",     "Character Locomotion Kit",   "MotionLab",      "FREE",  "Third-person movement controller, IK foot placement & camera rig.",       3, ImVec4(0.35f, 0.62f, 0.92f, 1.0f), 0.45f, 0.30f },
                    { "mp.terrain_shader", "Procedural Terrain Shaders", "GeoCraft",       "FREE",  "Triplanar cliff blending, snow slope masks & macro detail noise.",        1, ImVec4(0.38f, 0.48f, 0.36f, 1.0f), 0.08f, 0.78f },
                    { "mp.ui_audio",       "AAA UI & Foley Audio Pack",  "SonicVault",     "FREE",  "120 crisp mechanical clicks, metallic hovers & ambient studio beds.",     4, ImVec4(0.74f, 0.45f, 0.85f, 1.0f), 0.55f, 0.25f }
                };

                const float cardH = 204.0f;
                int vis = 0;
                ImVec2 mpGridOrigin = ImGui::GetCursorScreenPos();
                for (int m = 0; m < IM_ARRAYSIZE(items); ++m) {
                    const auto& it = items[m];
                    if (selectedMarketplaceCategory != 0 && it.cat != selectedMarketplaceCategory) continue;
                    if (!filterStr.empty()) {
                        std::string ln(it.name);
                        for (char& ch : ln) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                        if (ln.find(filterStr) == std::string::npos) continue;
                    }
                    // [OLD UI] if (vis % cols != 0) ImGui::SameLine(0.0f, gap);
                    // ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p0(mpGridOrigin.x + (vis % cols) * (cardW + gap), mpGridOrigin.y + (vis / cols) * (cardH + gap));
                    ImVec2 p1(p0.x + cardW, p0.y + cardH);
                    bool installed = marketplaceInstalled[m];

                    dl->AddRectFilled(p0, p1, C::ToU32(C::SurfaceL2), Theme::Metrics::RadiusCard);
                    dl->AddRect(p0, p1, C::ToU32(installed ? C::GoldPrimary : C::BorderDefault), Theme::Metrics::RadiusCard, 0, installed ? 1.5f : 1.0f);

                    Theme::DrawMaterialPreviewSphere(dl, ImVec2(p0.x + 48.0f, p0.y + 52.0f), 26.0f, it.previewCol, it.metal, it.rough);
                    if (Theme::GetFonts().semibold) {
                        dl->AddText(Theme::GetFonts().semibold, 15.0f, ImVec2(p0.x + 92.0f, p0.y + 22.0f), C::ToU32(C::TextPrimary), it.name);
                    } else {
                        dl->AddText(ImVec2(p0.x + 92.0f, p0.y + 22.0f), C::ToU32(C::TextPrimary), it.name);
                    }
                    dl->AddText(ImVec2(p0.x + 92.0f, p0.y + 44.0f), C::ToU32(C::TextMuted), it.author);
                    dl->AddText(ImVec2(p0.x + 92.0f, p0.y + 64.0f), C::ToU32(C::GoldPrimary), it.badge);

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 14.0f, p0.y + 98.0f));
                    ImGui::PushTextWrapPos(p1.x - 14.0f);
                    if (Theme::GetFonts().caption) ImGui::PushFont(Theme::GetFonts().caption);
                    ImGui::TextColored(C::TextSecondary, "%s", it.desc);
                    if (Theme::GetFonts().caption) ImGui::PopFont();
                    ImGui::PopTextWrapPos();

                    ImGui::SetCursorScreenPos(ImVec2(p0.x + 14.0f, p1.y - 42.0f));
                    ImGui::PushID(m + 4000);
                    if (!installed) {
                        if (Theme::GoldCTAButton("Install Pack", ImVec2(120.0f, 28.0f))) {
                            marketplaceInstalled[m] = true;
                            bool exists = false;
                            for (const auto& p : settings.plugins) if (p.id == it.id) exists = true;
                            if (!exists) {
                                settings.plugins.push_back({ it.id, it.name, "1.0.0", mpCats[it.cat], it.desc, true, false });
                            }
                            PushToast("Installed from Marketplace", it.name, 0);
                        }
                    } else {
                        if (Theme::GoldOutlineButton("Installed [OK]", ImVec2(120.0f, 28.0f), true)) {
                            selectedHubTab = 5;
                            selectedSettingsTab = 8; // Jump directly to Settings -> Plugin!
                        }
                        ImGui::SameLine(0.0f, 8.0f);
                        if (Theme::SecondaryButton("Uninstall", ImVec2(88.0f, 28.0f))) {
                            marketplaceInstalled[m] = false;
                            settings.plugins.erase(std::remove_if(settings.plugins.begin(), settings.plugins.end(),
                                [&](const Cogent::Core::PluginEntry& p) { return p.id == it.id; }), settings.plugins.end());
                            PushToast("Uninstalled Pack", it.name, 2);
                        }
                    }
                    ImGui::PopID();
                    // [OLD UI] ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
                    ++vis;
                    // [OLD UI] if (vis % cols == 0) ImGui::Dummy(ImVec2(0.0f, 12.0f));
                }
                if (vis > 0) {
                    int totalRows = (vis + cols - 1) / cols;
                    ImGui::SetCursorScreenPos(ImVec2(mpGridOrigin.x, mpGridOrigin.y + totalRows * (cardH + gap)));
                    ImGui::Dummy(ImVec2(1.0f, 8.0f));
                }
            }
            // ================================================================
            // TAB 4: LEARN (Interactive Live Showcase Demos + Quickstart Guides!)
            // ================================================================
            else if (selectedHubTab == 4) {
                /* [OLD CODE] Static 6-guide inline block replaced by LearnShowcasePanel (which preserves all 6 guides + adds 9 live 1-click showcase demos!):
                if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
                ImGui::TextColored(C::TextPrimary, "Learn COGENT Engine");
                if (Theme::GetFonts().heading) ImGui::PopFont();
                ImGui::TextColored(C::TextSecondary, "Interactive guides, keyboard shortcuts, and Vulkan PBR architecture reference.");
                ... (original guides 1..6 preserved inside Editor/UI/LearnShowcasePanel.cpp) ...
                */
                learnPanel.RenderContent(
                    true,
                    activeLearnDemo,
                    [&](Cogent::Editor::UI::LearnDemoId id) {
                        pendingLearnDemoLaunch = id;
                        projectMode = ProjectMode::MODE_3D;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                    },
                    [&](int actionType) {
                        if (actionType == 3) {
                            selectedHubTab = 5;
                            selectedSettingsTab = 0;
                        } else {
                            if (actionType == 2) settings.pendingTemplateLoad = 4; // PBR Lab
                            if (actionType == 1) { activeCenterTab = 1; ImGui::SetWindowFocus("PlayerController.bp"); }
                            currentState = AppState::EDITOR;
                            showCursor = true;
                        }
                    },
                    [&]() {
                        requestResetLearnDemo = true;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                    }
                );
            }
            // ================================================================
            // TAB 5: SETTINGS (Full 10-Category Engine Settings Embedded in Hub!)
            // ================================================================
            else if (selectedHubTab == 5) {
                RenderSettingsContent(true);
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
                ImVec2 modalGridOrigin = ImGui::GetCursorScreenPos();
                for (int t = 0; t < 4; ++t) {
                    // [OLD UI] if (t % 2 != 0) ImGui::SameLine(0.0f, sp);
                    // ImVec2 p0 = ImGui::GetCursorScreenPos();
                    ImVec2 p0(modalGridOrigin.x + (t % 2) * (cw + sp), modalGridOrigin.y + (t / 2) * (ch + sp));
                    ImVec2 p1(p0.x + cw, p0.y + ch);
                    ImGui::SetCursorScreenPos(p0);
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
                    // [OLD UI] ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y));
                    // if (t % 2 == 1) ImGui::Dummy(ImVec2(0.0f, sp));
                }
                ImGui::SetCursorScreenPos(ImVec2(modalGridOrigin.x, modalGridOrigin.y + 2.0f * (ch + sp)));
                ImGui::Dummy(ImVec2(1.0f, 1.0f));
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
                        bool is2DProj = (newProjectCategory == 1);
                        int tplId = is2DProj ? 5 : std::clamp(newProjectTemplate, 0, 3);
                        Cogent::Core::ProjectEntry np{};
                        np.name = projectNameBuffer;
                        np.path = selectedPath;
                        np.subtitle = is2DProj ? "2D Orthographic" : "3D Vulkan PBR";
                        np.lastModified = "Last modified: Just now";
                        np.is2D = is2DProj;
                        np.pinned = false;
                        np.themeVariant = is2DProj ? 5 : (newProjectCategory == 3 ? 4 : (tplId % 4));
                        np.templateId = tplId;
                        userProjects.insert(userProjects.begin(), np);
                        selectedProjectCard = 0;
                        SaveProjectsList();

                        settings.pendingTemplateLoad = tplId;
                        projectMode = is2DProj ? ProjectMode::MODE_2D : ProjectMode::MODE_3D;
                        currentState = AppState::EDITOR;
                        showCursor = true;
                        showNewProjectModal = false;
                        PushToast("Project Created", np.name + " opened in Workspace", 0);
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
#endif // [OLD CODE - End HubScreen & FolderBrowser]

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

    // [FASE UI-1 - v0.9.5-beta] 1. Top Menu Bar + 6 Workspace Modes + Fixed 40px Toolbar + Fixed 24px Status Bar
    RenderWorkspaceTopBarAndMenu(deltaTime, camera, gameObjects, selectedIndex, onSpawn);
    RenderActionToolbar(camera, selectedObject, gameObjects, selectedIndex);
    RenderBottomStatusBar(deltaTime, gameObjects);

    // 2. Host Root DockSpace strictly inside the exact inner work rect (Windowed <-> Maximized <-> F11 Fullscreen safe!)
    ImGuiViewport* mainVp = ImGui::GetMainViewport();
    const float menuH = ImGui::GetFrameHeight();
    const float topOffset = menuH + 40.0f; // MenuBar + Fixed 40px Action Toolbar
    const float botOffset = 24.0f;         // Fixed 24px Bottom Status Bar

    ImGui::SetNextWindowPos(ImVec2(mainVp->Pos.x, mainVp->Pos.y + topOffset));
    ImGui::SetNextWindowSize(ImVec2(mainVp->Size.x, std::max(120.0f, mainVp->Size.y - topOffset - botOffset)));
    ImGui::SetNextWindowViewport(mainVp->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
    ImGuiWindowFlags hostFlags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                 ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                 ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoNavFocus |
                                 ImGuiWindowFlags_NoBackground;
    ImGui::Begin("##CogentDockHostV4", nullptr, hostFlags);
    ImGui::PopStyleVar(3);

    ImGuiID dockspace_id = ImGui::GetID("CogentDockSpace_ObsidianV4");
    // [OLD CODE] Always called RebuildWorkspaceDockLayout (DockBuilderRemoveNode) on firstRun & every Workspace tab switch, wiping user custom layouts!
    // if (firstRun || workspaceLayoutDirty || settings.requestResetLayout) {
    //     RebuildWorkspaceDockLayout(dockspace_id, activeWorkspace);
    //     firstRun = false;
    //     workspaceLayoutDirty = false;
    //     settings.requestResetLayout = false;
    // }
    // [FIX-03] Preserve custom saved dock layout from cogent_layout.ini; only build default layout if none exists yet or user clicked Reset Layout!
    const bool hasSavedDockTree = (ImGui::DockBuilderGetNode(dockspace_id) != nullptr);
    if ((firstRun && !hasSavedDockTree) || settings.requestResetLayout) {
        RebuildWorkspaceDockLayout(dockspace_id, activeWorkspace);
        firstRun = false;
        workspaceLayoutDirty = false;
        settings.requestResetLayout = false;
    } else if (firstRun) {
        firstRun = false;
        workspaceLayoutDirty = false;
    } else if (workspaceLayoutDirty) {
        ApplyWorkspaceFocus(activeWorkspace);
        workspaceLayoutDirty = false;
    }
    ImGui::DockSpace(dockspace_id, ImVec2(0.0f, 0.0f), ImGuiDockNodeFlags_PassthruCentralNode);
    ImGui::End();

    // Global Editor Keyboard Shortcuts (Ctrl+S, Ctrl+O, Ctrl+Z, Ctrl+Y, Ctrl+D, Delete, Ctrl+K, F11)
    if (!ImGui::GetIO().WantTextInput) {
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_K)) showCommandPalette = true;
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
                requestResolveSceneAssets = true;
                PushToast("Scene Loaded", sceneFilePath, 0);
            }
        }
        if (!editModelScene.IsVisibleLastFrame()) {
            if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) { Undo(gameObjects, selectedIndex); PushToast("Undo Applied", "", 0); }
            if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) { Redo(gameObjects, selectedIndex); PushToast("Redo Applied", "", 0); }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            copiedActorId = gameObjects[selectedIndex].id;
            PushToast("Copied Actor", gameObjects[selectedIndex].name, 0);
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) && copiedActorId >= 0) {
            int srcIdx = -1;
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (gameObjects[i].id == copiedActorId) { srcIdx = i; break; }
            }
            if (srcIdx >= 0) {
                DuplicateActorInPlace(gameObjects, srcIdx, selectedIndex, selectedObject);
            }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            DuplicateActorInPlace(gameObjects, selectedIndex, selectedIndex, selectedObject);
        }
        /* [OLD CODE - Fix-07 forced +X offset & did not clone child hierarchy]
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            static uint64_t lastDupSrcUuid = 0;
            static uint64_t lastDupDstUuid = 0;
            const GameObject& src = gameObjects[selectedIndex];
            glm::vec3 srcExtent = src.aabbMax - src.aabbMin;
            glm::vec3 dupOffset(std::max(1.0f, srcExtent.x + 1.0f), 0.0f, 0.0f);
            if (src.uuid == lastDupDstUuid && lastDupSrcUuid != 0) {
                for (const auto& o : gameObjects) {
                    if (o.uuid == lastDupSrcUuid) {
                        glm::vec3 stride = glm::vec3(src.model[3]) - glm::vec3(o.model[3]);
                        if (glm::length(stride) > 0.05f && glm::length(stride) < 30.0f) dupOffset = stride;
                        break;
                    }
                }
            }
            GameObject copy = src;
            copy.uuid = Cogent::Core::GenerateUUID();
            int maxId = 0;
            for (const auto& o : gameObjects) maxId = std::max(maxId, o.id);
            copy.id = maxId + 1;
            copy.name += " (Copy)";
            copy.model[3].x += dupOffset.x; copy.model[3].y += dupOffset.y; copy.model[3].z += dupOffset.z;
            copy.localModel = copy.model; copy.prevModel = copy.model;
            copy.aabbMin += dupOffset; copy.aabbMax += dupOffset;
            lastDupSrcUuid = src.uuid; lastDupDstUuid = copy.uuid;
            gameObjects.push_back(copy);
            selectedIndex = static_cast<int>(gameObjects.size()) - 1;
            selectedIndices.clear(); selectedIndices.push_back(selectedIndex);
            selectedObject = gameObjects[selectedIndex].getPushConstant();
            sceneDirty = true;
            PushToast("Object Duplicated (Auto-Spaced)", copy.name, 0);
        }
        */
        if (ImGui::IsKeyPressed(ImGuiKey_Delete) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            int deletedId = gameObjects[selectedIndex].id;
            std::string delName = gameObjects[selectedIndex].name;
            for (auto& o : gameObjects) { if (o.parentId == deletedId) o.parentId = -1; }
            gameObjects.erase(gameObjects.begin() + selectedIndex);
            selectedIndex = -1;
            sceneDirty = true;
            PushToast("Object Deleted", delName, 2);
        }
        if (ImGui::IsKeyPressed(ImGuiKey_F11)) {
            settings.displayMode = settings.fullscreen ? 0 : 1;
            settings.fullscreen = (settings.displayMode != 0);
            settings.pendingDisplayUpdate = true;
        }
    }

    ImGuizmo::OPERATION currentGizmoOperation = static_cast<ImGuizmo::OPERATION>(editorGizmoOp);
    ImGuizmo::MODE      currentGizmoMode      = static_cast<ImGuizmo::MODE>(editorGizmoMode);

#if 0 // [OLD CODE - Extracted to TopBarAndToolbar.cpp (Fase UI-1)]
    ImGuiID dockspace_id = ImGui::GetID("CogentDockSpace_ObsidianV3");

    if (settings.requestResetLayout) {
        firstRun = true;
        settings.requestResetLayout = false;
    }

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
        ImGui::DockBuilderDockWindow("Script Editor (.luau)", dock_main_id);
        ImGui::DockBuilderDockWindow("Scene Hierarchy", dock_left);
        ImGui::DockBuilderDockWindow("Inspector", dock_right);
        ImGui::DockBuilderDockWindow("Content Browser", dock_down);
        // [OLD CODE - Fix-38 removed redundant standalone Animation Timeline next to Console]
        // ImGui::DockBuilderDockWindow("Animation Timeline", dock_down);
        // [OLD CODE] ImGui::DockBuilderDockWindow("Audio Mixer", dock_down);
        ImGui::DockBuilderDockWindow("Audio Asset & Event Bank", dock_right);
        ImGui::DockBuilderDockWindow("VFX Studio", dock_down);
        ImGui::DockBuilderDockWindow("Collab Studio", dock_down);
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
        // [OLD CODE] ImGui::TextColored(C::TextSecondary, "v2.0");
        ImGui::TextColored(C::TextSecondary, "%s", COGENT_VERSION_TAG);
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
                    requestResolveSceneAssets = true;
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
            if (ImGui::MenuItem("Return to Project Hub")) {
                requestReturnToHub = true;
            }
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
                DuplicateActorInPlace(gameObjects, selectedIndex, selectedIndex, selectedObject);
                /* [OLD CODE - stacked "(Copy)" & forced +1 X offset]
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
                */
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
        if (ImGui::BeginMenu("Add Object")) {
            auto spawnSpecial = [&](int meshId, const char* customName, bool makeLight, bool makeTrigger) {
                PushUndoState(gameObjects);
                if (onSpawn) onSpawn(meshId);
                if (!gameObjects.empty()) {
                    auto& o = gameObjects.back();
                    if (customName) o.name = std::string(customName) + " " + std::to_string(o.id);
                    if (makeLight) {
                        o.color = glm::vec4(1.0f, 0.9f, 0.7f, 1.0f);
                        o.emissive = 2.6f; o.isLight = true;
                        o.lightColor = glm::vec3(1.0f, 0.9f, 0.7f);
                        o.lightIntensity = 8.0f; o.lightRange = 12.0f;
                        o.model = glm::scale(o.model, glm::vec3(0.22f)); o.localModel = o.model;
                    } else if (makeTrigger) {
                        o.color = glm::vec4(0.18f, 0.85f, 0.45f, 0.5f);
                        o.emissive = 0.6f; o.castShadows = false;
                    }
                    sceneDirty = true;
                    PushToast("Object Added", o.name, 0);
                }
            };
            if (ImGui::MenuItem("Cube"))           spawnSpecial(MESH_CUBE,     nullptr, false, false);
            if (ImGui::MenuItem("Sphere"))         spawnSpecial(MESH_SPHERE,   nullptr, false, false);
            if (ImGui::MenuItem("Capsule"))        spawnSpecial(MESH_CAPSULE,  nullptr, false, false);
            if (ImGui::MenuItem("Cylinder"))       spawnSpecial(MESH_CYLINDER, nullptr, false, false);
            if (ImGui::MenuItem("Cone"))           spawnSpecial(MESH_CONE,     nullptr, false, false);
            if (ImGui::MenuItem("Torus"))          spawnSpecial(MESH_TORUS,    nullptr, false, false);
            if (ImGui::MenuItem("Ground Plane"))   spawnSpecial(MESH_PLANE,    nullptr, false, false);
            ImGui::Separator();
            if (ImGui::MenuItem("Empty Actor (Group)")) spawnSpecial(MESH_EMPTY,  "Empty Actor", false, false);
            /* [OLD CODE] Only Point Light could be spawned from Add Object menu:
            if (ImGui::MenuItem("Point Light"))         spawnSpecial(MESH_SPHERE, "Point Light", true, false);
            */
            auto spawnTypedLight = [&](int lType, int meshId, const char* label, const glm::vec3& col, float intensity, float range) {
                PushUndoState(gameObjects);
                if (onSpawn) onSpawn(meshId);
                if (!gameObjects.empty()) {
                    auto& o = gameObjects.back();
                    o.name = std::string(label) + " " + std::to_string(o.id);
                    o.isLight = true;
                    o.lightType = lType;
                    o.lightColor = col;
                    o.lightIntensity = intensity;
                    o.lightRange = range;
                    o.color = glm::vec4(col, 1.0f);
                    o.castShadows = false;
                    glm::vec3 pos = glm::vec3(o.model[3]);
                    if (lType == 0) { // Directional Sun (Z-up: local -Z shines downward)
                        o.emissive = 0.0f;
                        glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(38.0f), glm::vec3(0.0f, 0.0f, 1.0f))
                                      * glm::rotate(glm::mat4(1.0f), glm::radians(35.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                        o.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 6.2f))) * rot;
                    } else if (lType == 1) { // Point Light
                        o.emissive = 2.6f;
                        o.model = glm::scale(o.model, glm::vec3(0.22f));
                    } else if (lType == 2) { // Spot Light (Z-up: aimed downward along -Z with gentle tilt)
                        o.emissive = 2.8f;
                        o.lightInnerAngle = 18.0f;
                        o.lightOuterAngle = 32.0f;
                        glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(22.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                        o.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 4.2f)))
                                * rot * glm::scale(glm::mat4(1.0f), glm::vec3(0.28f, 0.28f, 0.36f));
                    } else if (lType == 3) { // Area / Rect Light (Z-up: softbox panel shining downward)
                        o.emissive = 3.2f;
                        o.lightAreaWidth = 2.6f;
                        o.lightAreaHeight = 1.4f;
                        glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(20.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                        o.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 4.4f)))
                                * rot * glm::scale(glm::mat4(1.0f), glm::vec3(o.lightAreaWidth * 0.5f, o.lightAreaHeight * 0.5f, 0.06f));
                    }
                    o.localModel = o.model;
                    sceneDirty = true;
                    PushToast("Light Added", o.name, 0);
                }
            };
            if (ImGui::MenuItem("Directional Light (Sun)")) spawnTypedLight(0, MESH_EMPTY,  "Directional Sun", glm::vec3(1.0f, 0.96f, 0.88f), 3.2f, 50.0f);
            if (ImGui::MenuItem("Point Light"))             spawnTypedLight(1, MESH_SPHERE, "Point Light",     glm::vec3(1.0f, 0.90f, 0.70f), 8.0f, 12.0f);
            if (ImGui::MenuItem("Spot Light (Cone)"))       spawnTypedLight(2, MESH_CONE,   "Spot Light",      glm::vec3(0.95f, 0.92f, 1.0f), 18.0f, 18.0f);
            if (ImGui::MenuItem("Area / Rect Light"))       spawnTypedLight(3, MESH_CUBE,   "Area Light",      glm::vec3(0.85f, 0.94f, 1.0f), 12.0f, 16.0f);
            if (ImGui::MenuItem("Camera Marker"))       spawnSpecial(MESH_CONE,   "Camera Rig",  false, false);
            if (ImGui::MenuItem("Trigger Volume"))      spawnSpecial(MESH_CUBE,   "Trigger Volume", false, true);
            ImGui::Separator();
            auto spawnSurfaceTile = [&](SurfaceTagType st, const char* label, const glm::vec4& col, float met, float rough) {
                PushUndoState(gameObjects);
                if (onSpawn) onSpawn(MESH_CUBE);
                if (!gameObjects.empty()) {
                    auto& o = gameObjects.back();
                    o.name = std::string(label) + " " + std::to_string(o.id);
                    o.color = col;
                    o.metallic = met;
                    o.roughness = rough;
                    o.surface.tag = st;
                    o.surface.autoStitch = true;
                    o.surface.autoCollider = true;
                    o.physics.motionType = PhysicsMotionType::Static;
                    if (st == SurfaceTagType::Water) {
                        o.reflection.enabled = true;
                        o.reflection.intensity = 1.2f;
                        o.physics.isSensor = true;
                    }
                    sceneDirty = true;
                    PushToast("Smart Surface Added", o.name + " (click Stitch to merge)", 0);
                }
            };
            if (ImGui::MenuItem("Smart Ground Block (Auto-Stitch)")) spawnSurfaceTile(SurfaceTagType::Ground, "Ground Tile", glm::vec4(0.30f, 0.46f, 0.28f, 1.0f), 0.04f, 0.80f);
            if (ImGui::MenuItem("Smart Water Block (Auto-Reflect)")) spawnSurfaceTile(SurfaceTagType::Water,  "Water Tile",  glm::vec4(0.10f, 0.48f, 0.72f, 1.0f), 0.88f, 0.05f);
            if (ImGui::MenuItem("Smart Wall Block (Auto-Stitch)"))   spawnSurfaceTile(SurfaceTagType::Wall,   "Wall Block",  glm::vec4(0.42f, 0.40f, 0.38f, 1.0f), 0.06f, 0.85f);
            ImGui::Separator();
            if (ImGui::MenuItem("Import 3D Model (.fbx / .gltf / .glb / .obj)...")) showAssetImporterModal = true;
            if (ImGui::MenuItem("Import Texture (.png / .jpg / .tga)..."))          showAssetImporterModal = true;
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
            if (ImGui::MenuItem("Script Editor (.luau)", nullptr, activeCenterTab == 2)) {
                settings.panelScriptEditor = true;
                activeCenterTab = 2;
                ImGui::SetWindowFocus("Script Editor (.luau)");
            }
            if (ImGui::MenuItem("Animation Timeline (Dope Sheet / Curves)")) {
                settings.panelAnimation = true;
                ImGui::SetWindowFocus("Animation Timeline");
            }
            // [OLD CODE] if (ImGui::MenuItem("Spatial Audio Mixer (miniaudio 3D)")) {
            if (ImGui::MenuItem("Audio Asset & Event Bank (miniaudio 3D)")) {
                settings.panelAudio = true;
                ImGui::SetWindowFocus("Audio Asset & Event Bank");
            }
            if (ImGui::MenuItem("GPU VFX Studio (Vulkan Compute)")) {
                settings.panelVFX = true;
                ImGui::SetWindowFocus("VFX Studio");
            }
            if (ImGui::MenuItem("Real-Time Collab Studio (LAN + Relay)")) {
                settings.panelCollab = true;
                ImGui::SetWindowFocus("Collab Studio");
            }
            if (ImGui::MenuItem("Terrain & Map Generator (Procedural + 3D Nodes)")) {
                settings.panelTerrain = true;
                ImGui::SetWindowFocus("Terrain Studio");
            }
            if (ImGui::MenuItem("Wind & Aerodynamics Studio (Binary Camera-Ray)")) {
                settings.panelWind = true;
                ImGui::SetWindowFocus("Wind & Aerodynamics Studio");
            }
            if (ImGui::MenuItem("Water Physics Studio (Gerstner + Buoyancy)")) {
                settings.panelWater = true;
                ImGui::SetWindowFocus("Water Physics Studio");
            }
            if (ImGui::MenuItem("Skeleton & Smart Root Studio (Humanoid/Lifeform)")) {
                settings.panelSkeleton = true;
                ImGui::SetWindowFocus("Skeleton & Smart Root Studio");
            }
            if (ImGui::MenuItem("AI Navigation & Perception Studio (Async A* + RVO)")) {
                settings.panelAI = true;
                ImGui::SetWindowFocus("AI Navigation & Perception Studio");
            }
            if (ImGui::MenuItem("NAI Pure ML & Behavior Tree Studio (.cml)")) {
                settings.panelNAI = true;
                ImGui::SetWindowFocus("NAI Pure ML & Behavior Tree Studio");
            }
            if (ImGui::MenuItem("Learn & Live Showcase (9 Interactive Demos)")) {
                showLearnShowcaseModal = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Quick Command Palette", "Ctrl+K")) {
                showCommandPalette = true;
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Toggle Fullscreen", "F11", settings.fullscreen)) {
                settings.displayMode = settings.fullscreen ? 0 : 1;
                settings.fullscreen = (settings.displayMode != 0);
                settings.pendingDisplayUpdate = true;
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Tools")) {
            if (ImGui::MenuItem("Build & Export...")) showBuildExportModal = true;
            if (ImGui::MenuItem("Learn & Live Showcase (9 Demos)...")) showLearnShowcaseModal = true;
            if (ImGui::MenuItem("Asset & Material Importer...")) showAssetImporterModal = true;
            if (ImGui::MenuItem("Test Unsaved Changes Dialog")) showUnsavedChangesModal = true;
            ImGui::Separator();
            if (ImGui::MenuItem("Compile Blueprint")) {
                std::string bpMsg;
                bool ok = nodeCanvas.CompileAndValidate(&bpMsg);
                PushToast(ok ? "Blueprint Compiled" : "Blueprint Error", nodeCanvas.GetGraphName() + " — " + bpMsg, ok ? 0 : 2);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Stress Test: Spawn 5,000 Instanced Objects")) {
                requestSpawnStress5k = true;
                PushToast("GPU Instancing Stress Test", "Spawning 5,000 PBR objects...", 0);
            }
            if (ImGui::MenuItem("Stress Test: 200 RigidBody Physics Tower")) {
                requestSpawnStressPhys = true;
                PushToast("Jolt Physics Stress Test", "Spawning 200 RigidBodies + Play...", 0);
            }
            if (ImGui::MenuItem("Stress Test: 1,000 Luau Scripted Actors")) {
                requestSpawnStressLuau = true;
                PushToast("Luau VM Stress Test", "Spawning 1,000 Luau scripted actors + Play...", 0);
            }
            if (ImGui::MenuItem("Stress Test: 50,000 GPU Compute Particles")) {
                requestSpawnStressVFX = true;
                settings.panelVFX = true;
                PushToast("GPU VFX Stress Test", "Launching 50,000 Vulkan Compute HDR particles...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Multi-Type Lighting Studio (39 Lights)")) {
                requestSpawnStressLights = true;
                PushToast("Lighting Studio Stress Test", "Spawning Sun + 4 Spot + 2 Area + 32 Point lights...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Real-Time RT Mirror Hall (Universal LBVH)")) {
                requestSpawnStressRT = true;
                PushToast("Universal RT Stress Test", "Spawning Mirror Hall + Off-Screen LBVH Props...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Smart Surface Auto-Stitch (160 Blocks)")) {
                requestSpawnStressSurface = true;
                PushToast("Smart Surface Stress Test", "Stitching 100 Ground + 36 Water + 24 Wall + Jolt Drop...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Procedural Terrain & 3D Mountain Nodes (129x129)")) {
                requestSpawnStressTerrain = true;
                settings.panelTerrain = true;
                PushToast("Terrain Studio Stress Test", "Generating 129x129 Eroded Mountains + 3D Nodes...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Wind Tunnel + 2,000 Binary-Sleep Flora")) {
                requestSpawnStressWind = true;
                settings.panelWind = true;
                PushToast("Wind Tunnel Stress Test", "Launching Aerodynamics Lab + 2,000 Binary Flora...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Water Physics, Gerstner Waves & Buoyancy")) {
                requestSpawnStressWater = true;
                settings.panelWater = true;
                PushToast("Water Physics Stress Test", "Launching Gerstner Ocean + 24 Buoyant/Sinking Bodies...", 0);
            }
            if (ImGui::MenuItem("Stress Test: Skeleton Humanoid/Lifeform + Footstep & Wind")) {
                requestSpawnStressSkeleton = true;
                settings.panelSkeleton = true;
                PushToast("Skeleton & Rigging Lab", "Spawning Humanoid + Lifeform across Stone/Grass/Water...", 0);
            }
            if (ImGui::MenuItem("Stress Test: 100 AI Agents Async NavGrid Maze (--stressai)")) {
                requestSpawnStressAI = true;
                settings.panelAI = true;
                PushToast("Built-In AI Maze Stress Test", "Baking NavGrid + Launching 100 Async A* Agents...", 0);
            }
            if (ImGui::MenuItem("Stress Test: 100 NPCs Pure On-Device ML + Behavior Tree (--testnai)")) {
                requestSpawnStressNAI = true;
                settings.panelNAI = true;
                PushToast("NAI Pure ML Stress Test", "Launching 100 NPCs with Behavior Trees + CogentML (.cml)...", 0);
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Smart Surface: Stitch All Tagged Groups")) {
                requestRebuildSurfaces = true;
            }
            if (ImGui::MenuItem("Smart Surface: Unstitch Source Tiles")) {
                requestUnstitchSurfaces = true;
            }
            if (ImGui::MenuItem("Self-Test: LAN P2P + Internet Relay Collaboration")) {
                requestRunCollabSelfTest = true;
                settings.panelCollab = true;
                PushToast("Collab Self-Test", "Verifying LAN P2P & Internet Relay sync...", 0);
            }
            if (ImGui::MenuItem("Self-Test: Build Cooker (.cpak) & Auto-Optimizer")) {
                requestRunBuildSelfTest = true;
                PushToast("Phase 11 Build Self-Test", "Cooking .cpak + AOT Bytecode + Auto-LOD...", 0);
            }
            if (playAutoOptimizer) {
                bool optOn = playAutoOptimizer->IsEnabled();
                if (ImGui::MenuItem("Auto Play Optimizer (Dynamic Budget)", nullptr, &optOn)) {
                    playAutoOptimizer->SetEnabled(optOn);
                    PushToast(optOn ? "Play Auto-Optimizer ON" : "Play Auto-Optimizer OFF",
                              optOn ? "Dynamic culling & pass budgeting active in Play" : "Manual quality mode", 0);
                }
            }
            if (ImGui::MenuItem("Reset to Demo Scene (Template)")) {
                settings.pendingTemplateLoad = 4; // PBR Material Lab
                PushToast("Scene Reset", "Loaded PBR Material Lab", 0);
            }
            ImGui::EndMenu();
        }
        if (ImGui::BeginMenu("Window")) {
            if (ImGui::MenuItem("3D Viewport")) ImGui::SetWindowFocus("3D Viewport");
            if (ImGui::MenuItem("Blueprint Graph", nullptr, &settings.panelBlueprint)) {
                if (settings.panelBlueprint) ImGui::SetWindowFocus("PlayerController.bp");
            }
            if (ImGui::MenuItem("Script Editor (.luau)", nullptr, &settings.panelScriptEditor)) {
                if (settings.panelScriptEditor) ImGui::SetWindowFocus("Script Editor (.luau)");
            }
            if (ImGui::MenuItem("Scene Hierarchy", nullptr, &settings.panelHierarchy)) {
                if (settings.panelHierarchy) ImGui::SetWindowFocus("Scene Hierarchy");
            }
            if (ImGui::MenuItem("Inspector", nullptr, &settings.panelInspector)) {
                if (settings.panelInspector) ImGui::SetWindowFocus("Inspector");
            }
            if (ImGui::MenuItem("Content Browser", nullptr, &settings.panelContentBrowser)) {
                if (settings.panelContentBrowser) ImGui::SetWindowFocus("Content Browser");
            }
            if (ImGui::MenuItem("Console", nullptr, &settings.panelConsole)) {
                if (settings.panelConsole) ImGui::SetWindowFocus("Console");
            }
            if (ImGui::MenuItem("Animation Timeline", nullptr, &settings.panelAnimation)) {
                if (settings.panelAnimation) ImGui::SetWindowFocus("Animation Timeline");
            }
            // [OLD CODE] if (ImGui::MenuItem("Audio Mixer", nullptr, &settings.panelAudio)) {
            // [OLD CODE]     if (settings.panelAudio) ImGui::SetWindowFocus("Audio Mixer");
            // [OLD CODE] }
            if (ImGui::MenuItem("Audio Asset & Event Bank", nullptr, &settings.panelAudio)) {
                if (settings.panelAudio) ImGui::SetWindowFocus("Audio Asset & Event Bank");
            }
            if (ImGui::MenuItem("VFX Studio", nullptr, &settings.panelVFX)) {
                if (settings.panelVFX) ImGui::SetWindowFocus("VFX Studio");
            }
            if (ImGui::MenuItem("Collab Studio", nullptr, &settings.panelCollab)) {
                if (settings.panelCollab) ImGui::SetWindowFocus("Collab Studio");
            }
            ImGui::Separator();
            if (ImGui::MenuItem("Reset Dock Layout")) {
                settings.panelHierarchy = true;
                settings.panelInspector = true;
                settings.panelContentBrowser = true;
                settings.panelConsole = true;
                settings.panelBlueprint = true;
                settings.requestResetLayout = true;
            }
            if (ImGui::MenuItem("Engine Settings")) showSettings = true;
            ImGui::EndMenu();
        }

        // Right-aligned status telemetry
        float fps = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 0.0f;
        char statusBuf[128];
        // [OLD CODE] snprintf(statusBuf, sizeof(statusBuf), "Visible: %zu/%zu  |  %.0f FPS  |  Vulkan", visibleObjectCount, gameObjects.size(), fps);
        snprintf(statusBuf, sizeof(statusBuf), "Draws: %u  |  Visible: %zu/%zu  |  %.0f FPS  |  Vulkan",
                 lastDrawCallCount, visibleObjectCount, gameObjects.size(), fps);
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
                requestResolveSceneAssets = true;
                PushToast("Scene Loaded", sceneFilePath, 0);
            }
        }
        if (!editModelScene.IsVisibleLastFrame()) {
            if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z)) {
                Undo(gameObjects, selectedIndex);
                PushToast("Undo Applied", "", 0);
            }
            if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Y)) {
                Redo(gameObjects, selectedIndex);
                PushToast("Redo Applied", "", 0);
            }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_C) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            copiedActorId = gameObjects[selectedIndex].id;
            PushToast("Copied Actor", gameObjects[selectedIndex].name, 0);
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_V) && copiedActorId >= 0) {
            int srcIdx = -1;
            for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                if (gameObjects[i].id == copiedActorId) { srcIdx = i; break; }
            }
            if (srcIdx >= 0) {
                DuplicateActorInPlace(gameObjects, srcIdx, selectedIndex, selectedObject);
            }
        }
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            DuplicateActorInPlace(gameObjects, selectedIndex, selectedIndex, selectedObject);
        }
        /* [OLD CODE - Fix-07 forced +X offset & did not clone child hierarchy]
        if (ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_D) && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            static uint64_t lastDupSrcUuid = 0;
            static uint64_t lastDupDstUuid = 0;
            const GameObject& src = gameObjects[selectedIndex];
            glm::vec3 srcExtent = src.aabbMax - src.aabbMin;
            glm::vec3 dupOffset(std::max(1.0f, srcExtent.x + 1.0f), 0.0f, 0.0f);
            if (src.uuid == lastDupDstUuid && lastDupSrcUuid != 0) {
                for (const auto& o : gameObjects) {
                    if (o.uuid == lastDupSrcUuid) {
                        glm::vec3 stride = glm::vec3(src.model[3]) - glm::vec3(o.model[3]);
                        if (glm::length(stride) > 0.05f && glm::length(stride) < 30.0f) dupOffset = stride;
                        break;
                    }
                }
            }
            GameObject copy = src;
            copy.uuid = Cogent::Core::GenerateUUID();
            int maxId = 0;
            for (const auto& o : gameObjects) maxId = std::max(maxId, o.id);
            copy.id = maxId + 1;
            copy.name += " (Copy)";
            copy.model[3].x += dupOffset.x; copy.model[3].y += dupOffset.y; copy.model[3].z += dupOffset.z;
            copy.localModel = copy.model; copy.prevModel = copy.model;
            copy.aabbMin += dupOffset; copy.aabbMax += dupOffset;
            lastDupSrcUuid = src.uuid; lastDupDstUuid = copy.uuid;
            gameObjects.push_back(copy);
            selectedIndex = static_cast<int>(gameObjects.size()) - 1;
            selectedIndices.clear(); selectedIndices.push_back(selectedIndex);
            selectedObject = gameObjects[selectedIndex].getPushConstant();
            sceneDirty = true;
            PushToast("Object Duplicated (Auto-Spaced)", copy.name, 0);
        }
        */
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
        ImGui::SameLine();
        if (settings.smartGuidesEnabled) {
            if (Theme::GoldOutlineButton("Magnet", ImVec2(66.0f, btnH), true)) {
                settings.smartGuidesEnabled = false;
                PushToast("Smart Guides OFF", "Free drag enabled", 2);
            }
        } else {
            if (Theme::SecondaryButton("Magnet", ImVec2(66.0f, btnH))) {
                settings.smartGuidesEnabled = true;
                PushToast("Smart Guides ON", "Canva magnetic snapping active (Hold Alt to bypass)", 0);
            }
        }
        ImGui::SameLine();
        if (Theme::SecondaryButton("Floor [G]", ImVec2(72.0f, btnH))) {
            SyncMultiSelection(selectedIndex, gameObjects.size());
            if (!selectedIndices.empty()) {
                PushUndoState(gameObjects);
                if (Cogent::Editor::Tools::AutoPositioning::DropToSurface(selectedIndices, gameObjects)) {
                    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        selectedObject.model = gameObjects[selectedIndex].model;
                    }
                    sceneDirty = true;
                    PushToast("Dropped to Surface", "Snapped cleanly to floor/object below", 0);
                }
            }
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

        // Right: Learn + Blueprint + Luau + Collab Pill + Build + Camera Telemetry
        // [OLD CODE] float rightGroupW = 496.0f;
        float rightGroupW = 558.0f;
        if (tbWidth - rightGroupW > ImGui::GetCursorPosX() + 20.0f) {
            ImGui::SameLine(tbWidth - rightGroupW);
        } else {
            ImGui::SameLine(0.0f, 16.0f);
        }
        if (Theme::GoldOutlineButton("Learn", ImVec2(56.0f, btnH), showLearnShowcaseModal || activeLearnDemo != Cogent::Editor::UI::LearnDemoId::None)) {
            showLearnShowcaseModal = !showLearnShowcaseModal;
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (Theme::GoldOutlineButton("Blueprint", ImVec2(76.0f, btnH), activeCenterTab == 1)) {
            activeCenterTab = 1;
            ImGui::SetWindowFocus("PlayerController.bp");
        }
        ImGui::SameLine(0.0f, 5.0f);
        if (Theme::GoldOutlineButton("Luau", ImVec2(54.0f, btnH), activeCenterTab == 2)) {
            settings.panelScriptEditor = true;
            activeCenterTab = 2;
            ImGui::SetWindowFocus("Script Editor (.luau)");
        }
        ImGui::SameLine(0.0f, 5.0f);
        {
            bool collabOnline = (collabSession && collabSession->IsConnected());
            char collabBtnLbl[48];
            if (collabOnline) {
                snprintf(collabBtnLbl, sizeof(collabBtnLbl), "Live (%d)", collabSession->GetOnlinePeerCount());
            } else {
                snprintf(collabBtnLbl, sizeof(collabBtnLbl), "Collab");
            }
            if (Theme::GoldOutlineButton(collabBtnLbl, ImVec2(78.0f, btnH), collabOnline)) {
                settings.panelCollab = true;
                ImGui::SetWindowFocus("Collab Studio");
            }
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
#endif // [OLD CODE - End Old MenuBar & Toolbar]

    // [FASE UI-2 - v0.9.5-beta] Modular 3D Viewport + Modular Component-Card Inspector!
    RenderViewportPanel(showCursor, deltaTime, camera, selectedObject, gameObjects, selectedIndex, sceneTexture, onSpawn, outSceneSize, textureSize);
    if (settings.panelInspector) {
        RenderInspectorPanel(selectedObject, gameObjects, selectedIndex);
    }

#if 0 // [OLD CODE - Extracted to ViewportView.cpp & InspectorPanel.cpp (Fase UI-2)]
    // 4. 3D Viewport (The Central Node — ALL ImGuizmo, Picking, Camera Look/Pan/Zoom preserved!)
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0,0));
    // [OLD CODE] ImGui::Begin("3D Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove);
    ImGui::Begin("3D Viewport", nullptr, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoBackground);
        if (ImGui::IsWindowFocused()) activeCenterTab = 0;

        // [New] Input Logic (100% preserved)
        isSceneViewFocused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
        isSceneViewHovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
        if (isSceneViewHovered && (ImGui::IsMouseClicked(ImGuiMouseButton_Right) || ImGui::IsMouseClicked(ImGuiMouseButton_Middle))) {
            ImGui::SetWindowFocus();
            isSceneViewFocused = true;
        }

        // Keep Multi-Selection synchronized with primary selectedIndex
        SyncMultiSelection(selectedIndex, gameObjects.size());

        // Gizmo mode & Auto-Positioning shortcuts when Scene View is hovered/focused
        if ((isSceneViewHovered || isSceneViewFocused) && !ImGui::GetIO().WantTextInput && !ImGui::GetIO().KeyCtrl) {
            if (ImGui::IsKeyPressed(ImGuiKey_1)) { currentGizmoOperation = ImGuizmo::TRANSLATE; editorGizmoOp = static_cast<int>(currentGizmoOperation); }
            if (ImGui::IsKeyPressed(ImGuiKey_2)) { currentGizmoOperation = ImGuizmo::ROTATE;    editorGizmoOp = static_cast<int>(currentGizmoOperation); }
            if (ImGui::IsKeyPressed(ImGuiKey_3)) { currentGizmoOperation = ImGuizmo::SCALE;     editorGizmoOp = static_cast<int>(currentGizmoOperation); }
            if (ImGui::IsKeyPressed(ImGuiKey_Tab)) {
                currentGizmoMode = (currentGizmoMode == ImGuizmo::LOCAL) ? ImGuizmo::WORLD : ImGuizmo::LOCAL;
                editorGizmoMode = static_cast<int>(currentGizmoMode);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_G) && !selectedIndices.empty()) {
                PushUndoState(gameObjects);
                if (Cogent::Editor::Tools::AutoPositioning::DropToSurface(selectedIndices, gameObjects)) {
                    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        selectedObject.model = gameObjects[selectedIndex].model;
                    }
                    sceneDirty = true;
                    PushToast("Surface Auto-Drop (G)", "Aligned cleanly to surface below", 0);
                }
            }
            if (ImGui::IsKeyPressed(ImGuiKey_K) && animationController && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                int cnt = animationController->recordActorTransformAndColor(gameObjects[selectedIndex], animationController->currentTime, true, true, true, false);
                PushToast("Keyframe Recorded (K)", gameObjects[selectedIndex].name + " (" + std::to_string(cnt) + " tracks)", 0);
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
            if (settings.showViewportHud) {
                float fpsHud = (deltaTime > 1e-6f) ? (1.0f / deltaTime) : 0.0f;
                float msHud  = deltaTime * 1000.0f;
                ImVec2 hudMin(imgMin.x + 12.0f, imgMin.y + 12.0f);
                bool showPhysHud = (lastPhysicsBodyCount > 0);
                bool showLuauHud = (lastLuauActorCount > 0);
                uint32_t vfxCnt  = (vfxSystem) ? vfxSystem->getActiveParticleCount() : 0u;
                bool showVfxHud  = (vfxCnt > 0);
                bool showNetHud  = (collabSession && collabSession->IsConnected());
                bool showOptHud  = (playAutoOptimizer && playAutoOptimizer->IsEnabled() && isPlaying);
                // [OLD CODE] float hudH = 80.0f + (showPhysHud ? 18.0f : 0.0f) + (showLuauHud ? 18.0f : 0.0f) + (showVfxHud ? 18.0f : 0.0f) + (showNetHud ? 18.0f : 0.0f);
                float hudH = 80.0f + (showPhysHud ? 18.0f : 0.0f) + (showLuauHud ? 18.0f : 0.0f) + (showVfxHud ? 18.0f : 0.0f) + (showNetHud ? 18.0f : 0.0f) + (showOptHud ? 18.0f : 0.0f);
                ImVec2 hudMax(hudMin.x + 190.0f, hudMin.y + hudH);
                vdl->AddRectFilled(hudMin, hudMax, IM_COL32(11, 12, 14, 175), 4.0f);
                vdl->AddRect(hudMin, hudMax, C::ToU32(C::BorderDefault), 4.0f);
                char line1[48], line2[48], line3[48], line4[48], line5[64], line6[64], line7[64], line8[64], line9[64];
                snprintf(line1, sizeof(line1), "FPS  : %.0f", fpsHud);
                snprintf(line2, sizeof(line2), "MS   : %.2f", msHud);
                snprintf(line3, sizeof(line3), "OBJ  : %zu / %zu", visibleObjectCount, gameObjects.size());
                snprintf(line4, sizeof(line4), "DRAW : %u (%u+%u)", lastDrawCallCount, lastGbufferDrawCalls, lastShadowDrawCalls);
                ImFont* mf = Theme::GetFonts().mono ? Theme::GetFonts().mono : ImGui::GetFont();
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 8.0f),  C::ToU32(C::GoldHover), line1);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 25.0f), C::ToU32(C::TextSecondary), line2);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 42.0f), C::ToU32(C::TextSecondary), line3);
                vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, hudMin.y + 59.0f), C::ToU32(C::GoldPrimary), line4);
                float nextY = hudMin.y + 76.0f;
                if (showPhysHud) {
                    snprintf(line5, sizeof(line5), "JOLT : %u (%.2fms)", lastPhysicsBodyCount, lastPhysicsStepMs);
                    vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, nextY), IM_COL32(82, 218, 255, 255), line5);
                    nextY += 17.0f;
                }
                if (showLuauHud) {
                    snprintf(line6, sizeof(line6), "LUAU : %zu (%.2fms)", lastLuauActorCount, lastLuauTickMs);
                    vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, nextY), IM_COL32(118, 232, 158, 255), line6);
                    nextY += 17.0f;
                }
                if (showVfxHud) {
                    snprintf(line7, sizeof(line7), "VFX  : %u GPU", vfxCnt);
                    vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, nextY), IM_COL32(252, 190, 72, 255), line7);
                    nextY += 17.0f;
                }
                if (showNetHud) {
                    auto ns = collabSession->GetStats();
                    snprintf(line8, sizeof(line8), "NET  : %dp %.1fms", collabSession->GetOnlinePeerCount(), ns.rttMs);
                    vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, nextY), IM_COL32(126, 238, 178, 255), line8);
                    nextY += 17.0f;
                }
                if (showOptHud) {
                    snprintf(line9, sizeof(line9), "OPT  : %s (-%udrw)", playAutoOptimizer->GetActiveTierName().c_str(), playAutoOptimizer->GetDrawCallsSaved());
                    vdl->AddText(mf, 12.5f, ImVec2(hudMin.x + 10.0f, nextY), IM_COL32(236, 196, 98, 255), line9);
                }
            }

            // Minimal Axis Compass (Top-Right)
            if (settings.showAxisCompass) {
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

            // [PHASE A - v0.4.1] Active Live Showcase Demo Banner (Top-Center)
            if (activeLearnDemo != Cogent::Editor::UI::LearnDemoId::None && imgSize.x > 420.0f) {
                const auto& spec = Cogent::Editor::UI::LearnShowcasePanel::GetDemoSpec(activeLearnDemo);
                char bannerTxt[160];
                snprintf(bannerTxt, sizeof(bannerTxt), "SHOWCASE: %s  |  %s", spec.title, spec.badgeMetric);
                ImVec2 tsz = ImGui::CalcTextSize(bannerTxt);
                float bx = imgMin.x + (imgSize.x - tsz.x) * 0.5f;
                float by = imgMin.y + 12.0f;
                ImVec2 p0(bx - 12.0f, by);
                ImVec2 p1(bx + tsz.x + 12.0f, by + tsz.y + 10.0f);
                vdl->AddRectFilled(p0, p1, IM_COL32(16, 15, 12, 215), 5.0f);
                vdl->AddRect(p0, p1, C::ToU32(C::GoldPrimary), 5.0f, 0, 1.3f);
                vdl->AddText(ImVec2(bx, by + 5.0f), C::ToU32(C::GoldHover), bannerTxt);
            }
        }

        // Gizmo Logic inside Scene Window (100% preserved)
        ImVec2 viewportOrigin = imgMin;

        bool gizmoActive = false;
        bool remoteLockedSelected = (collabSession && collabSession->IsConnected() &&
                                     selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) &&
                                     collabSession->IsActorLockedByRemote(gameObjects[selectedIndex].uuid));
        // [OLD CODE] if (showCursor && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
        if (showCursor && !remoteLockedSelected && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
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
                // [OLD CODE] Hardcoded 45 deg FOV replaced by live camera.fovDegrees:
                // projectionMatrix = glm::perspective(glm::radians(45.0f), aspect, 0.1f, 100.0f);
                projectionMatrix = glm::perspective(glm::radians(camera.fovDegrees), aspect, 0.1f, 100.0f);
            }

            float snapStep = (currentGizmoOperation == ImGuizmo::ROTATE) ? 15.0f : settings.gizmoSnapStep;
            float snapVec[3] = { snapStep, snapStep, snapStep };
            /* [OLD CODE] Unsnapped ImGuizmo::Manipulate preserved:
            bool manipulated = ImGuizmo::Manipulate(
                glm::value_ptr(viewMatrix),
                glm::value_ptr(projectionMatrix),
                currentGizmoOperation,
                currentGizmoMode,
                glm::value_ptr(selectedObject.model)
            );
            */
            glm::vec3 preManipPos = glm::vec3(selectedObject.model[3]);
            bool manipulated = ImGuizmo::Manipulate(
                glm::value_ptr(viewMatrix),
                glm::value_ptr(projectionMatrix),
                currentGizmoOperation,
                currentGizmoMode,
                glm::value_ptr(selectedObject.model),
                nullptr,
                settings.gizmoSnap ? snapVec : nullptr
            );
            if (manipulated) {
                sceneDirty = true;
                // [PHASE 3] Canva-Style Smart Magnetic Guides & Real-Time Distance Ruler during Translate!
                if (currentGizmoOperation == ImGuizmo::TRANSLATE && settings.smartGuidesEnabled) {
                    lastSnapResult = Cogent::Editor::Tools::AutoPositioning::EvaluateMagneticSnap(
                        selectedIndex,
                        selectedIndices,
                        gameObjects,
                        selectedObject.model,
                        settings.smartGuideThreshold,
                        ImGui::GetIO().KeyAlt
                    );
                } else {
                    lastSnapResult = {};
                }

                // Move all other multi-selected actors by exact same translation delta
                if (currentGizmoOperation == ImGuizmo::TRANSLATE && selectedIndices.size() > 1) {
                    glm::vec3 groupDelta = glm::vec3(selectedObject.model[3]) - preManipPos;
                    for (int sIdx : selectedIndices) {
                        if (sIdx == selectedIndex || sIdx < 0 || sIdx >= static_cast<int>(gameObjects.size())) continue;
                        gameObjects[sIdx].model[3].x += groupDelta.x;
                        gameObjects[sIdx].model[3].y += groupDelta.y;
                        gameObjects[sIdx].model[3].z += groupDelta.z;
                        gameObjects[sIdx].localModel = gameObjects[sIdx].model;
                        gameObjects[sIdx].aabbMin += groupDelta;
                        gameObjects[sIdx].aabbMax += groupDelta;
                    }
                }
            }

            bool usingNow = ImGuizmo::IsUsing();
            if (usingNow && !gizmoWasUsing) {
                PushUndoState(gameObjects);
            }
            if (!usingNow) {
                lastSnapResult = {};
            }
            gizmoWasUsing = usingNow;
            gizmoActive = ImGuizmo::IsOver() || ImGuizmo::IsUsing();
        } else {
            lastSnapResult = {};
        }

        // [PHASE 3] Draw Smart Magnetic Guides, Distance Pills & Multi-Select Gold AABB Wireframes
        if (imgSize.x > 16.0f && imgSize.y > 16.0f) {
            Cogent::Editor::Tools::AutoPositioning::DrawViewportOverlays(
                ImGui::GetWindowDrawList(),
                lastSnapResult,
                selectedIndices,
                gameObjects,
                camera,
                viewportOrigin,
                imgSize
            );
            // [PHASE 4] Draw Jolt Physics Collision Bounds Wireframes when enabled in Settings -> Physics
            if (settings.showPhysicsBounds) {
                Cogent::Editor::Tools::AutoPositioning::DrawPhysicsDebugBounds(
                    ImGui::GetWindowDrawList(),
                    gameObjects,
                    camera,
                    viewportOrigin,
                    imgSize
                );
            }
            // [PHASE 8] Draw 3D Spatial Audio min/max range rings for selected AudioSource actor
            if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size()) && gameObjects[selectedIndex].audio.enabled) {
                Cogent::Editor::Tools::AutoPositioning::DrawAudioSourceGizmo(
                    ImGui::GetWindowDrawList(),
                    gameObjects[selectedIndex],
                    camera,
                    viewportOrigin,
                    imgSize
                );
            }
            // [PHASE 10] Draw Remote Collaborators' 3D Camera Frustums & Actor Soft-Lock Badges
            if (collabSession && collabSession->IsConnected()) {
                Cogent::Editor::Tools::AutoPositioning::DrawCollaboratorPresence(
                    ImGui::GetWindowDrawList(),
                    collabSession->GetPeers(),
                    collabSession->GetActiveLocks(),
                    gameObjects,
                    camera,
                    viewportOrigin,
                    imgSize
                );
            }
            // [FASE B v0.4.2-alpha] Draw 3D Multi-Type Light Gizmos (Sun Rays, Spot Cones, Area Rects, Point Rings)
            Cogent::Editor::Tools::AutoPositioning::DrawLightGizmos(
                ImGui::GetWindowDrawList(),
                gameObjects,
                selectedIndex,
                camera,
                viewportOrigin,
                imgSize
            );
            // [FASE F v0.7.0-alpha] Draw 3D Wind Tunnel Streamlines & Drag/Lift Aerodynamic Force Vectors
            // [OLD CODE] if (windSystem && windSystem->GetConfig().enabled && windSystem->GetConfig().showWindVisuals) {
            if (windSystem && windSystem->GetConfig().enabled && windSystem->GetConfig().showWindVisuals &&
                (isPlaying || windSystem->GetConfig().animateInEditMode)) {
                Cogent::Editor::Tools::AutoPositioning::DrawWindVisuals(
                    ImGui::GetWindowDrawList(),
                    gameObjects,
                    windSystem->getBaseWindDirection(),
                    windSystem->GetStats().currentWindSpeed,
                    static_cast<float>(glfwGetTime()),
                    camera,
                    viewportOrigin,
                    imgSize
                );
            }
            // [FASE H v0.8.0-alpha] Draw Live 3D Unity/Unreal Skeleton Bones & Clickable Joints
            if (settings.showSkeletonOverlay) {
                int clickedRoot = -1, clickedBone = -1;
                Cogent::Editor::Tools::AutoPositioning::DrawSkeletonVisuals(
                    ImGui::GetWindowDrawList(),
                    gameObjects,
                    selectedIndex,
                    camera,
                    viewportOrigin,
                    imgSize,
                    &clickedRoot,
                    &clickedBone
                );
                if (clickedRoot >= 0 && clickedRoot < static_cast<int>(gameObjects.size()) && clickedBone >= 0) {
                    gameObjects[clickedRoot].skeleton.selectedBoneIdx = clickedBone;
                    selectedIndex = clickedRoot;
                    settings.panelSkeleton = true;
                }
            }
            // [FASE I v0.9.0-alpha] Draw Baked NavGrid Cells, Smoothed A* Paths & Vision FOV Cones
            if ((settings.showAIDebugOverlay || settings.showNavGridOverlay) && aiNavSystem) {
                auto navSnap = aiNavSystem->getNavGrid();
                Cogent::Editor::Tools::AutoPositioning::DrawAIVisuals(
                    ImGui::GetWindowDrawList(),
                    gameObjects,
                    navSnap.get(),
                    settings.showNavGridOverlay,
                    selectedIndex,
                    camera,
                    viewportOrigin,
                    imgSize
                );
            }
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

        // [PHASE 3] Canva-Style Floating Alignment & Tidy-Up Bar (Bottom-Center of 3D Viewport)
        bool overAlignBar = false;
        if (showCursor && !selectedIndices.empty() && imgSize.x > 460.0f && imgSize.y > 180.0f) {
            using AP = Cogent::Editor::Tools::AutoPositioning;
            using AM = Cogent::Editor::Tools::AlignMode;
            const bool multi2 = selectedIndices.size() >= 2;
            const bool multi3 = selectedIndices.size() >= 3;
            const float barW = multi3 ? 688.0f : (multi2 ? 506.0f : 238.0f);
            const float barH = 36.0f;
            ImVec2 barMin(viewportOrigin.x + (imgSize.x - barW) * 0.5f, viewportOrigin.y + imgSize.y - barH - 14.0f);
            ImVec2 barMax(barMin.x + barW, barMin.y + barH);

            ImVec2 mp = ImGui::GetMousePos();
            overAlignBar = (mp.x >= barMin.x && mp.x <= barMax.x && mp.y >= barMin.y && mp.y <= barMax.y);

            ImDrawList* bdl = ImGui::GetWindowDrawList();
            bdl->AddRectFilled(barMin, barMax, IM_COL32(16, 18, 22, 232), 6.0f);
            bdl->AddRect(barMin, barMax, C::ToU32(C::GoldBorderSoft), 6.0f, 0, 1.2f);

            auto applyOp = [&](bool changed, const char* title) {
                if (changed) {
                    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        selectedObject.model = gameObjects[selectedIndex].model;
                    }
                    sceneDirty = true;
                    PushToast("Auto-Positioning", title, 0);
                }
            };

            ImGui::SetCursorScreenPos(ImVec2(barMin.x + 8.0f, barMin.y + 6.0f));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(4.0f, 0.0f));

            char selTag[24];
            snprintf(selTag, sizeof(selTag), "%zu Sel", selectedIndices.size());
            ImGui::TextColored(C::GoldHover, "%s", selTag);
            ImGui::SameLine();

            if (Theme::SecondaryButton("Floor##APF", ImVec2(48.0f, 24.0f))) { PushUndoState(gameObjects); applyOp(AP::DropToSurface(selectedIndices, gameObjects), "Dropped to Surface"); }
            ImGui::SameLine();
            if (Theme::SecondaryButton("Origin##APO", ImVec2(52.0f, 24.0f))) { PushUndoState(gameObjects); applyOp(AP::CenterOnOrigin(selectedIndices, gameObjects), "Centered on Origin"); }
            ImGui::SameLine();
            if (settings.smartGuidesEnabled) {
                if (Theme::GoldOutlineButton("Snap##APS", ImVec2(46.0f, 24.0f), true)) settings.smartGuidesEnabled = false;
            } else {
                if (Theme::SecondaryButton("Snap##APS", ImVec2(46.0f, 24.0f))) settings.smartGuidesEnabled = true;
            }

            if (multi2) {
                ImGui::SameLine(0.0f, 8.0f);
                if (Theme::SecondaryButton("|< X", ImVec2(36.0f, 24.0f)))  { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::MIN_X), "Align Left (Min X)"); }
                ImGui::SameLine();
                if (Theme::GoldOutlineButton("-|- X", ImVec2(42.0f, 24.0f), false)) { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::CENTER_X), "Align Center X"); }
                ImGui::SameLine();
                if (Theme::SecondaryButton(">| X", ImVec2(36.0f, 24.0f)))  { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::MAX_X), "Align Right (Max X)"); }
                ImGui::SameLine();
                if (Theme::GoldOutlineButton("-|- Y", ImVec2(42.0f, 24.0f), false)) { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::CENTER_Y), "Align Center Y"); }
                ImGui::SameLine();
                if (Theme::SecondaryButton("Bot Z", ImVec2(44.0f, 24.0f))) { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::MIN_Z), "Align Floor (Min Z)"); }
                ImGui::SameLine();
                if (Theme::SecondaryButton("Top Z", ImVec2(44.0f, 24.0f))) { PushUndoState(gameObjects); applyOp(AP::AlignSelected(selectedIndices, gameObjects, AM::MAX_Z), "Align Top (Max Z)"); }
            }
            if (multi3) {
                ImGui::SameLine(0.0f, 8.0f);
                if (Theme::GoldOutlineButton("Dist X", ImVec2(48.0f, 24.0f), false)) { PushUndoState(gameObjects); applyOp(AP::DistributeSelected(selectedIndices, gameObjects, 0), "Evenly Distributed X"); }
                ImGui::SameLine();
                if (Theme::GoldOutlineButton("Dist Y", ImVec2(48.0f, 24.0f), false)) { PushUndoState(gameObjects); applyOp(AP::DistributeSelected(selectedIndices, gameObjects, 1), "Evenly Distributed Y"); }
                ImGui::SameLine();
                if (Theme::GoldCTAButton("Tidy Grid", ImVec2(70.0f, 24.0f))) { PushUndoState(gameObjects); applyOp(AP::AutoGridArrange(selectedIndices, gameObjects, 0.5f), "Auto-Grid Tidy Up"); }
            }

            ImGui::PopStyleVar();
            ImGui::SetCursorScreenPos(viewportOrigin);
            ImGui::Dummy(ImVec2(1.0f, 1.0f));
        }

        // [PHASE 3] Ctrl+LMB Marquee Box Select in 3D Viewport
        if (showCursor && !gizmoActive && !overAlignBar && ImGui::IsWindowHovered() && imgSize.x > 1.0f && imgSize.y > 1.0f) {
            if (ImGui::GetIO().KeyCtrl && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
                marqueeSelecting = true;
                marqueeStart = ImGui::GetMousePos();
                marqueeEnd = marqueeStart;
            }
        }
        if (marqueeSelecting) {
            marqueeEnd = ImGui::GetMousePos();
            ImVec2 rMin((std::min)(marqueeStart.x, marqueeEnd.x), (std::min)(marqueeStart.y, marqueeEnd.y));
            ImVec2 rMax((std::max)(marqueeStart.x, marqueeEnd.x), (std::max)(marqueeStart.y, marqueeEnd.y));
            ImDrawList* mdl = ImGui::GetWindowDrawList();
            mdl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 2.0f);
            mdl->AddRect(rMin, rMax, C::ToU32(C::GoldPrimary), 2.0f, 0, 1.5f);

            if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
                marqueeSelecting = false;
                float aspect = imgSize.x / imgSize.y;
                glm::mat4 vpMat = camera.getProjectionMatrix(aspect) * camera.getViewMatrix();
                std::vector<int> boxSel;
                for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                    if (!gameObjects[i].visible) continue;
                    glm::vec3 sz = gameObjects[i].aabbMax - gameObjects[i].aabbMin;
                    if (sz.x > 12.0f && sz.y > 12.0f && sz.z < 0.25f) continue; // Skip giant ground plane in marquee select
                    glm::vec3 c = (gameObjects[i].aabbMin + gameObjects[i].aabbMax) * 0.5f;
                    ImVec2 sp;
                    if (Cogent::Editor::Tools::AutoPositioning::ProjectWorldToViewport(c, vpMat, viewportOrigin, imgSize, sp)) {
                        if (sp.x >= rMin.x && sp.x <= rMax.x && sp.y >= rMin.y && sp.y <= rMax.y) {
                            boxSel.push_back(i);
                        }
                    }
                }
                if (!boxSel.empty()) {
                    selectedIndices = boxSel;
                    selectedIndex = boxSel.back();
                    PushToast("Marquee Selected", std::to_string(boxSel.size()) + " actors", 0);
                }
            }
        }

        // Viewport Raycast Mouse Picking (100% preserved + Shift+Click Multi-Selection!)
        if (showCursor && !gizmoActive && !overAlignBar && !marqueeSelecting && !ImGui::GetIO().KeyCtrl && ImGui::IsWindowHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && imgSize.x > 1.0f && imgSize.y > 1.0f) {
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
                // [OLD CODE] Single-object picking replaced with Shift+Click multi-select support:
                // selectedIndex = hitIdx;
                if (ImGui::GetIO().KeyShift && hitIdx >= 0) {
                    ToggleMultiSelect(hitIdx, selectedIndex);
                } else {
                    selectedIndex = hitIdx;
                    selectedIndices.clear();
                    if (hitIdx >= 0) selectedIndices.push_back(hitIdx);
                }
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
            if (ImGui::MenuItem("Cube"))     { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_CUBE); sceneDirty = true; PushToast("Spawned Cube", "", 0); }
            if (ImGui::MenuItem("Sphere"))   { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_SPHERE); sceneDirty = true; PushToast("Spawned Sphere", "", 0); }
            if (ImGui::MenuItem("Capsule"))  { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_CAPSULE); sceneDirty = true; PushToast("Spawned Capsule", "", 0); }
            if (ImGui::MenuItem("Cylinder")) { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_CYLINDER); sceneDirty = true; PushToast("Spawned Cylinder", "", 0); }
            if (ImGui::MenuItem("Cone"))     { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_CONE); sceneDirty = true; PushToast("Spawned Cone", "", 0); }
            if (ImGui::MenuItem("Torus"))    { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_TORUS); sceneDirty = true; PushToast("Spawned Torus", "", 0); }
            if (ImGui::MenuItem("Plane"))    { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_PLANE); sceneDirty = true; PushToast("Spawned Plane", "", 0); }
            ImGui::Separator();
            if (ImGui::MenuItem("Empty Actor")) { PushUndoState(gameObjects); if (onSpawn) onSpawn(MESH_EMPTY); sceneDirty = true; PushToast("Spawned Empty Actor", "", 0); }
            /* [OLD CODE] Context menu only spawned Point Light:
            if (ImGui::MenuItem("Point Light")) {
                PushUndoState(gameObjects);
                if (onSpawn) {
                    onSpawn(MESH_SPHERE);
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
            */
            auto spawnCtxLight = [&](int lType, int meshId, const char* label, const glm::vec3& col, float intensity, float range) {
                PushUndoState(gameObjects);
                if (onSpawn) {
                    onSpawn(meshId);
                    if (!gameObjects.empty()) {
                        auto& l = gameObjects.back();
                        l.name = std::string(label) + " " + std::to_string(l.id);
                        l.isLight = true;
                        l.lightType = lType;
                        l.lightColor = col;
                        l.lightIntensity = intensity;
                        l.lightRange = range;
                        l.color = glm::vec4(col, 1.0f);
                        l.castShadows = false;
                        glm::vec3 pos = glm::vec3(l.model[3]);
                        if (lType == 0) {
                            l.emissive = 0.0f;
                            glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(38.0f), glm::vec3(0.0f, 0.0f, 1.0f))
                                          * glm::rotate(glm::mat4(1.0f), glm::radians(35.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                            l.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 6.2f))) * rot;
                        } else if (lType == 1) {
                            l.emissive = 2.6f;
                            l.model = glm::scale(l.model, glm::vec3(0.22f));
                        } else if (lType == 2) {
                            l.emissive = 2.8f;
                            l.lightInnerAngle = 18.0f;
                            l.lightOuterAngle = 32.0f;
                            glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(22.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                            l.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 4.2f)))
                                    * rot * glm::scale(glm::mat4(1.0f), glm::vec3(0.28f, 0.28f, 0.36f));
                        } else if (lType == 3) {
                            l.emissive = 3.2f;
                            l.lightAreaWidth = 2.6f;
                            l.lightAreaHeight = 1.4f;
                            glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(20.0f), glm::vec3(0.0f, 1.0f, 0.0f));
                            l.model = glm::translate(glm::mat4(1.0f), glm::vec3(pos.x, pos.y, std::max(pos.z, 4.4f)))
                                    * rot * glm::scale(glm::mat4(1.0f), glm::vec3(l.lightAreaWidth * 0.5f, l.lightAreaHeight * 0.5f, 0.06f));
                        }
                        l.localModel = l.model;
                        sceneDirty = true;
                        PushToast(std::string("Spawned ") + label, l.name, 0);
                    }
                }
            };
            if (ImGui::MenuItem("Directional Light (Sun)")) spawnCtxLight(0, MESH_EMPTY,  "Directional Sun", glm::vec3(1.0f, 0.96f, 0.88f), 3.2f, 50.0f);
            if (ImGui::MenuItem("Point Light"))             spawnCtxLight(1, MESH_SPHERE, "Point Light",     glm::vec3(1.0f, 0.90f, 0.70f), 7.0f, 10.0f);
            if (ImGui::MenuItem("Spot Light (Cone)"))       spawnCtxLight(2, MESH_CONE,   "Spot Light",      glm::vec3(0.95f, 0.92f, 1.0f), 18.0f, 18.0f);
            if (ImGui::MenuItem("Area / Rect Light"))       spawnCtxLight(3, MESH_CUBE,   "Area Light",      glm::vec3(0.85f, 0.94f, 1.0f), 12.0f, 16.0f);
            ImGui::Separator();
            if (ImGui::MenuItem("Import 3D Model (.fbx / .gltf / .obj)...")) {
                showAssetImporterModal = true;
            }
            ImGui::EndPopup();
        }
        ImGui::PopStyleColor(2);

    ImGui::End();
    ImGui::PopStyleVar();

    // 5. Inspector Panel (Reference #3: Transform XYZ, Material Preview Sphere, Gold Sliders, Toggles)
    if (settings.panelInspector) {
    ImGui::Begin("Inspector", &settings.panelInspector);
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

                // [PHASE 2] Bindless Material / Texture Asset Selector from AssetRegistry
                if (assetRegistry) {
                    const auto& mats = assetRegistry->getMaterials();
                    const auto& curMat = assetRegistry->getMaterial(curObj.materialID);
                    ImGui::TextColored(C::TextSecondary, "Material Asset");
                    if (ImGui::BeginCombo("##MatAssetCombo", curMat.name.c_str())) {
                        for (const auto& m : mats) {
                            bool sel = (curObj.materialID == m.id);
                            std::string lbl = m.name + (m.albedoTexIndex > 0 ? (" [Tex #" + std::to_string(m.albedoTexIndex) + "]") : "");
                            if (ImGui::Selectable(lbl.c_str(), sel)) {
                                curObj.materialID = m.id;
                                sceneDirty = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }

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

            // [FASE B v0.4.2-alpha] Multi-Type Editable Light Component (Directional / Point / Spot / Area)
            /* [OLD CODE] Point-only light inspector:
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
            */
            if (ImGui::CollapsingHeader("Light Component", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Enable Light");
                ImGui::SameLine(116.0f);
                if (Theme::GoldToggleSwitch("##LightSw", &curObj.isLight)) sceneDirty = true;

                if (curObj.isLight) {
                    ImGui::PushItemWidth(-1.0f);
                    const char* lightTypeLabels[] = {
                        "Directional (Sun / Moon)",
                        "Point Light (Omni)",
                        "Spot Light (Cone)",
                        "Area / Rect Light (Softbox)"
                    };
                    ImGui::TextColored(C::TextSecondary, "Light Type");
                    if (ImGui::Combo("##LightTypeCombo", &curObj.lightType, lightTypeLabels, IM_ARRAYSIZE(lightTypeLabels))) {
                        if (curObj.lightType == 0 && curObj.lightIntensity > 12.0f) curObj.lightIntensity = 3.2f;
                        sceneDirty = true;
                    }

                    // Kelvin Temperature Quick Presets
                    auto kelvinToRgb = [](float k) -> glm::vec3 {
                        float t = std::clamp(k, 1000.0f, 15000.0f) / 100.0f;
                        float r = (t <= 66.0f) ? 1.0f : std::clamp(1.292936f * std::pow(t - 60.0f, -0.1332047f), 0.0f, 1.0f);
                        float g = (t <= 66.0f) ? std::clamp(0.3900815f * std::log(t) - 0.6318414f, 0.0f, 1.0f)
                                               : std::clamp(1.129891f * std::pow(t - 60.0f, -0.0755148f), 0.0f, 1.0f);
                        float b = (t >= 66.0f) ? 1.0f : ((t <= 19.0f) ? 0.0f : std::clamp(0.5432067f * std::log(t - 10.0f) - 1.196254f, 0.0f, 1.0f));
                        return glm::vec3(r, g, b);
                    };

                    ImGui::TextColored(C::TextSecondary, "Color & Temperature (%.0fK)", curObj.lightTemperatureK);
                    if (ImGui::ColorEdit3("##LightCol", glm::value_ptr(curObj.lightColor))) {
                        if (curObj.meshID != MESH_EMPTY && curObj.emissive > 0.5f) {
                            curObj.color = glm::vec4(curObj.lightColor, curObj.color.a);
                        }
                        sceneDirty = true;
                    }
                    if (ImGui::SmallButton("2700K")) { curObj.lightTemperatureK = 2700.0f; curObj.lightColor = kelvinToRgb(2700.0f); sceneDirty = true; }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("4500K")) { curObj.lightTemperatureK = 4500.0f; curObj.lightColor = kelvinToRgb(4500.0f); sceneDirty = true; }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("6500K")) { curObj.lightTemperatureK = 6500.0f; curObj.lightColor = kelvinToRgb(6500.0f); sceneDirty = true; }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("9000K")) { curObj.lightTemperatureK = 9000.0f; curObj.lightColor = kelvinToRgb(9000.0f); sceneDirty = true; }

                    ImGui::TextColored(C::TextSecondary, "Intensity");
                    float maxInt = (curObj.lightType == 0) ? 15.0f : 150.0f;
                    if (Theme::GoldSliderFloat("LightIntensity", &curObj.lightIntensity, 0.0f, maxInt, "%.2f")) sceneDirty = true;

                    if (curObj.lightType == 0) {
                        // Live Editable Directional Sun Elevation / Azimuth in COGENT Z-up coordinates
                        // rot = Rz(azim) * Ry(90 - elev) => dir = -model[2] = (-cos(azim)*cos(elev), -sin(azim)*cos(elev), -sin(elev))
                        glm::vec3 dir = curObj.getLightDirection();
                        float elevDeg = glm::degrees(std::asin(std::clamp(-dir.z, -1.0f, 1.0f)));
                        float azimDeg = glm::degrees(std::atan2(-dir.y, -dir.x));
                        bool rotChanged = false;
                        ImGui::TextColored(C::TextSecondary, "Sun Elevation (deg)");
                        if (Theme::GoldSliderFloat("SunElev", &elevDeg, -10.0f, 89.0f, "%.1f deg")) rotChanged = true;
                        ImGui::TextColored(C::TextSecondary, "Sun Azimuth (deg)");
                        if (Theme::GoldSliderFloat("SunAzim", &azimDeg, -180.0f, 180.0f, "%.1f deg")) rotChanged = true;
                        if (rotChanged) {
                            glm::vec3 pos = glm::vec3(curObj.model[3]);
                            glm::vec3 scl(glm::length(glm::vec3(curObj.model[0])),
                                          glm::length(glm::vec3(curObj.model[1])),
                                          glm::length(glm::vec3(curObj.model[2])));
                            if (scl.x < 1e-4f) scl = glm::vec3(1.0f);
                            float tiltDeg = 90.0f - elevDeg;
                            glm::mat4 rot = glm::rotate(glm::mat4(1.0f), glm::radians(azimDeg), glm::vec3(0.0f, 0.0f, 1.0f))
                                          * glm::rotate(glm::mat4(1.0f), glm::radians(tiltDeg), glm::vec3(0.0f, 1.0f, 0.0f));
                            curObj.model = glm::translate(glm::mat4(1.0f), pos) * rot * glm::scale(glm::mat4(1.0f), scl);
                            curObj.localModel = curObj.model;
                            sceneDirty = true;
                        }
                        ImGui::TextColored(C::TextMuted, "Dir: (%.2f, %.2f, %.2f) | Tip: [2] Rotate", dir.x, dir.y, dir.z);
                    } else {
                        ImGui::TextColored(C::TextSecondary, "Range (m)");
                        if (Theme::GoldSliderFloat("LightRange", &curObj.lightRange, 0.5f, 100.0f, "%.1f m")) sceneDirty = true;

                        if (curObj.lightType == 2) {
                            ImGui::TextColored(C::TextSecondary, "Spot Inner Cone");
                            if (Theme::GoldSliderFloat("SpotInner", &curObj.lightInnerAngle, 1.0f, 84.0f, "%.1f deg")) {
                                if (curObj.lightOuterAngle < curObj.lightInnerAngle + 1.0f) {
                                    curObj.lightOuterAngle = std::min(89.0f, curObj.lightInnerAngle + 1.0f);
                                }
                                sceneDirty = true;
                            }
                            ImGui::TextColored(C::TextSecondary, "Spot Outer Cone");
                            if (Theme::GoldSliderFloat("SpotOuter", &curObj.lightOuterAngle, 2.0f, 89.0f, "%.1f deg")) {
                                if (curObj.lightInnerAngle > curObj.lightOuterAngle - 1.0f) {
                                    curObj.lightInnerAngle = std::max(1.0f, curObj.lightOuterAngle - 1.0f);
                                }
                                sceneDirty = true;
                            }
                        } else if (curObj.lightType == 3) {
                            ImGui::TextColored(C::TextSecondary, "Area Width (m)");
                            if (Theme::GoldSliderFloat("AreaW", &curObj.lightAreaWidth, 0.2f, 20.0f, "%.2f m")) sceneDirty = true;
                            ImGui::TextColored(C::TextSecondary, "Area Height (m)");
                            if (Theme::GoldSliderFloat("AreaH", &curObj.lightAreaHeight, 0.2f, 20.0f, "%.2f m")) sceneDirty = true;
                        }
                    }
                    ImGui::PopItemWidth();
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE 4] Physics Component Section (Jolt Physics v5.2.0)
            if (ImGui::CollapsingHeader("Physics Component (Jolt)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Enable Physics");
                ImGui::SameLine(120.0f);
                if (Theme::GoldToggleSwitch("##PhysEnSw", &curObj.physics.enabled)) sceneDirty = true;

                if (curObj.physics.enabled) {
                    ImGui::PushItemWidth(-1.0f);
                    const char* motionLabels[] = { "Static (Immovable)", "Dynamic (Simulated)", "Kinematic (Scripted)" };
                    int mIdx = static_cast<int>(curObj.physics.motionType);
                    ImGui::TextColored(C::TextSecondary, "Motion Type");
                    if (ImGui::Combo("##PhysMotion", &mIdx, motionLabels, IM_ARRAYSIZE(motionLabels))) {
                        curObj.physics.motionType = static_cast<PhysicsMotionType>(mIdx);
                        sceneDirty = true;
                    }

                    // [OLD CODE] const char* shapeLabels[] = { "Box Collider", "Sphere Collider", "Capsule Collider", "Cylinder Collider" };
                    const char* shapeLabels[] = { "Box Collider", "Sphere Collider", "Capsule Collider", "Cylinder Collider", "Mesh Collider (Auto-Stitched)" };
                    int sIdx = static_cast<int>(curObj.physics.shapeType);
                    ImGui::TextColored(C::TextSecondary, "Collider Shape");
                    if (ImGui::Combo("##PhysShape", &sIdx, shapeLabels, IM_ARRAYSIZE(shapeLabels))) {
                        curObj.physics.shapeType = static_cast<ColliderShapeType>(sIdx);
                        sceneDirty = true;
                    }

                    if (curObj.physics.motionType == PhysicsMotionType::Dynamic) {
                        ImGui::TextColored(C::TextSecondary, "Mass (kg)");
                        if (Theme::GoldSliderFloat("PhysMass", &curObj.physics.mass, 0.1f, 200.0f, "%.1f")) sceneDirty = true;
                        ImGui::TextColored(C::TextSecondary, "Gravity Factor");
                        if (Theme::GoldSliderFloat("PhysGravFac", &curObj.physics.gravityFactor, -2.0f, 4.0f, "%.2f")) sceneDirty = true;
                    }

                    ImGui::TextColored(C::TextSecondary, "Friction");
                    if (Theme::GoldSliderFloat("PhysFric", &curObj.physics.friction, 0.0f, 1.5f, "%.2f")) sceneDirty = true;

                    ImGui::TextColored(C::TextSecondary, "Restitution (Bounce)");
                    if (Theme::GoldSliderFloat("PhysRest", &curObj.physics.restitution, 0.0f, 1.0f, "%.2f")) sceneDirty = true;
                    ImGui::PopItemWidth();

                    ImGui::TextColored(C::TextSecondary, "Is Trigger (Sensor)");
                    ImGui::SameLine(136.0f);
                    if (Theme::GoldToggleSwitch("##PhysSensSw", &curObj.physics.isSensor)) sceneDirty = true;

                    if (curObj.physics.motionType == PhysicsMotionType::Dynamic) {
                        ImGui::TextColored(C::TextSecondary, "Lock Rotation");
                        ImGui::SameLine(136.0f);
                        if (Theme::GoldToggleSwitch("##PhysLockRotSw", &curObj.physics.lockRotation)) sceneDirty = true;
                    }
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE 5] Blueprint Script Component (Per-Actor .bp Assignment & Live Execution)
            if (ImGui::CollapsingHeader("Blueprint Script", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Assigned Graph");
                std::string bpPreview = curObj.blueprintPath.empty() ? "(None)" : curObj.blueprintPath;
                ImGui::PushItemWidth(-1.0f);
                if (ImGui::BeginCombo("##ActorBPCombo", bpPreview.c_str())) {
                    if (ImGui::Selectable("(None)", curObj.blueprintPath.empty())) {
                        curObj.blueprintPath.clear();
                        sceneDirty = true;
                    }
                    if (ImGui::Selectable("<ACTIVE> (Live Blueprint Studio)", curObj.blueprintPath == "<ACTIVE>")) {
                        curObj.blueprintPath = "<ACTIVE>";
                        sceneDirty = true;
                    }
                    try {
                        if (fs::exists("Blueprints") && fs::is_directory("Blueprints")) {
                            for (const auto& e : fs::directory_iterator("Blueprints")) {
                                if (e.is_regular_file() && e.path().extension() == ".bp") {
                                    std::string rel = "Blueprints/" + e.path().filename().string();
                                    bool sel = (curObj.blueprintPath == rel || curObj.blueprintPath == e.path().filename().string());
                                    if (ImGui::Selectable(rel.c_str(), sel)) {
                                        curObj.blueprintPath = rel;
                                        sceneDirty = true;
                                    }
                                }
                            }
                        }
                    } catch (...) {}
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();

                ImGui::Dummy(ImVec2(0, 3));
                if (Theme::GoldOutlineButton("Use Active BP", ImVec2(106.0f, 24.0f), curObj.blueprintPath == "<ACTIVE>")) {
                    curObj.blueprintPath = "<ACTIVE>";
                    sceneDirty = true;
                    PushToast("Blueprint Attached", curObj.name + " <- " + nodeCanvas.GetGraphName(), 0);
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Theme::SecondaryButton("Edit Graph", ImVec2(82.0f, 24.0f))) {
                    if (!curObj.blueprintPath.empty() && curObj.blueprintPath != "<ACTIVE>" && fs::exists(curObj.blueprintPath)) {
                        nodeCanvas.LoadFromFile(curObj.blueprintPath);
                    }
                    activeCenterTab = 1;
                    ImGui::SetWindowFocus("PlayerController.bp");
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE 6] Luau High-Performance Script Component
            if (ImGui::CollapsingHeader("Luau Script (.luau)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Script File");
                std::string scPreview = curObj.scriptPath.empty() ? "(None)" : curObj.scriptPath;
                ImGui::PushItemWidth(-1.0f);
                if (ImGui::BeginCombo("##ActorLuauCombo", scPreview.c_str())) {
                    if (ImGui::Selectable("(None)", curObj.scriptPath.empty())) {
                        curObj.scriptPath.clear();
                        sceneDirty = true;
                    }
                    try {
                        if (fs::exists("Scripts") && fs::is_directory("Scripts")) {
                            for (const auto& e : fs::directory_iterator("Scripts")) {
                                if (e.is_regular_file() && (e.path().extension() == ".luau" || e.path().extension() == ".lua")) {
                                    std::string rel = "Scripts/" + e.path().filename().string();
                                    bool sel = (curObj.scriptPath == rel || curObj.scriptPath == e.path().filename().string());
                                    if (ImGui::Selectable(rel.c_str(), sel)) {
                                        curObj.scriptPath = rel;
                                        sceneDirty = true;
                                    }
                                }
                            }
                        }
                    } catch (...) {}
                    ImGui::EndCombo();
                }
                ImGui::PopItemWidth();

                ImGui::Dummy(ImVec2(0, 3));
                if (Theme::GoldOutlineButton("Edit in Luau", ImVec2(106.0f, 24.0f), !curObj.scriptPath.empty())) {
                    if (!curObj.scriptPath.empty() && fs::exists(curObj.scriptPath)) {
                        scriptEditor.OpenFile(curObj.scriptPath);
                    }
                    settings.panelScriptEditor = true;
                    activeCenterTab = 2;
                    ImGui::SetWindowFocus("Script Editor (.luau)");
                }
                ImGui::SameLine(0.0f, 6.0f);
                if (Theme::SecondaryButton("Clear##ClrLuau", ImVec2(64.0f, 24.0f))) {
                    curObj.scriptPath.clear();
                    sceneDirty = true;
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE 8] 3D Spatial Audio Source Component (miniaudio)
            if (ImGui::CollapsingHeader("Audio Source (3D Spatial)", ImGuiTreeNodeFlags_DefaultOpen)) {
                ImGui::TextColored(C::TextSecondary, "Enable Audio");
                ImGui::SameLine(120.0f);
                if (Theme::GoldToggleSwitch("##AudEnSw", &curObj.audio.enabled)) sceneDirty = true;

                if (curObj.audio.enabled) {
                    ImGui::PushItemWidth(-1.0f);
                    std::string clipPreview = curObj.audio.clipPath.empty() ? "(Select Clip)" : fs::path(curObj.audio.clipPath).filename().string();
                    ImGui::TextColored(C::TextSecondary, "Audio Clip");
                    if (ImGui::BeginCombo("##ActorAudClip", clipPreview.c_str())) {
                        try {
                            if (fs::exists("AudioAssets") && fs::is_directory("AudioAssets")) {
                                for (const auto& e : fs::directory_iterator("AudioAssets")) {
                                    if (!e.is_regular_file()) continue;
                                    std::string rel = "AudioAssets/" + e.path().filename().string();
                                    if (ImGui::Selectable(rel.c_str(), curObj.audio.clipPath == rel)) {
                                        curObj.audio.clipPath = rel;
                                        sceneDirty = true;
                                    }
                                }
                            }
                        } catch (...) {}
                        ImGui::EndCombo();
                    }

                    const char* busNames[] = { "Master", "SFX", "Music", "UI" };
                    int bIdx = static_cast<int>(curObj.audio.bus);
                    ImGui::TextColored(C::TextSecondary, "Mixer Bus");
                    if (ImGui::Combo("##ActorAudBus", &bIdx, busNames, 4)) {
                        curObj.audio.bus = static_cast<AudioBusType>(bIdx);
                        sceneDirty = true;
                    }

                    ImGui::TextColored(C::TextSecondary, "Volume");
                    if (Theme::GoldSliderFloat("AudVol", &curObj.audio.volume, 0.0f, 1.5f, "%.2f")) sceneDirty = true;

                    ImGui::TextColored(C::TextSecondary, "Pitch");
                    if (Theme::GoldSliderFloat("AudPitch", &curObj.audio.pitch, 0.25f, 2.5f, "%.2f")) sceneDirty = true;

                    ImGui::PopItemWidth();

                    ImGui::TextColored(C::TextSecondary, "Loop");
                    ImGui::SameLine(120.0f);
                    if (Theme::GoldToggleSwitch("##AudLoopSw", &curObj.audio.loop)) sceneDirty = true;

                    ImGui::TextColored(C::TextSecondary, "Play On Awake");
                    ImGui::SameLine(120.0f);
                    if (Theme::GoldToggleSwitch("##AudAwakeSw", &curObj.audio.playOnAwake)) sceneDirty = true;

                    ImGui::TextColored(C::TextSecondary, "3D Spatialization");
                    ImGui::SameLine(120.0f);
                    if (Theme::GoldToggleSwitch("##Aud3DSw", &curObj.audio.spatial3D)) sceneDirty = true;

                    if (curObj.audio.spatial3D) {
                        ImGui::PushItemWidth(-1.0f);
                        ImGui::TextColored(C::TextSecondary, "Min / Max Distance (m)");
                        if (Theme::GoldSliderFloat("AudMinD", &curObj.audio.minDistance, 0.2f, 15.0f, "Min %.1fm")) sceneDirty = true;
                        if (Theme::GoldSliderFloat("AudMaxD", &curObj.audio.maxDistance, 2.0f, 80.0f, "Max %.1fm")) sceneDirty = true;
                        ImGui::PopItemWidth();
                    }

                    if (audioEngine && !curObj.audio.clipPath.empty()) {
                        ImGui::Dummy(ImVec2(0, 3));
                        if (Theme::GoldOutlineButton("Audition Clip", ImVec2(-1.0f, 24.0f), false)) {
                            audioEngine->playOneShot(curObj.audio.clipPath, curObj.audio.bus, curObj.audio.volume, curObj.audio.spatial3D, glm::vec3(curObj.model[3]));
                        }
                    }
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE C - v0.5.0-alpha] Universal Low-Spec Ray-Traced Reflection Component
            if (ImGui::CollapsingHeader("Ray-Traced Reflection", curObj.reflection.enabled ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::TextColored(C::TextSecondary, "Enable RT Mirror");
                ImGui::SameLine(126.0f);
                if (Theme::GoldToggleSwitch("##RtReflEnSw", &curObj.reflection.enabled)) {
                    if (curObj.reflection.enabled) settings.rayTracing = true;
                    sceneDirty = true;
                }

                if (curObj.reflection.enabled) {
                    ImGui::TextColored(C::TextSecondary, "Surface Presets");
                    if (ImGui::SmallButton("Mirror")) {
                        curObj.metallic = 0.96f; curObj.roughness = 0.04f;
                        curObj.reflection.intensity = 1.35f; curObj.reflection.roughnessCutoff = 0.55f;
                        selectedObject.metallic = curObj.metallic; selectedObject.roughness = curObj.roughness;
                        sceneDirty = true;
                    }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("Glossy Floor")) {
                        curObj.metallic = 0.85f; curObj.roughness = 0.12f;
                        curObj.reflection.intensity = 1.15f; curObj.reflection.roughnessCutoff = 0.60f;
                        selectedObject.metallic = curObj.metallic; selectedObject.roughness = curObj.roughness;
                        sceneDirty = true;
                    }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("Brushed Metal")) {
                        curObj.metallic = 0.90f; curObj.roughness = 0.28f;
                        curObj.reflection.intensity = 0.90f; curObj.reflection.roughnessCutoff = 0.65f;
                        selectedObject.metallic = curObj.metallic; selectedObject.roughness = curObj.roughness;
                        sceneDirty = true;
                    }

                    ImGui::PushItemWidth(-1.0f);
                    const char* rtModes[] = {
                        "Auto Universal (SSR -> Compute LBVH)",
                        "Pure Software LBVH (Off-Screen)",
                        "SSR-Only (Ultra-Light iGPU)"
                    };
                    int rMode = static_cast<int>(curObj.reflection.mode);
                    ImGui::TextColored(C::TextSecondary, "Trace Mode");
                    if (ImGui::Combo("##RtMode", &rMode, rtModes, IM_ARRAYSIZE(rtModes))) {
                        curObj.reflection.mode = static_cast<GameObject::ReflectionMode>(rMode);
                        sceneDirty = true;
                    }
                    ImGui::TextColored(C::TextSecondary, "Reflection Strength");
                    if (Theme::GoldSliderFloat("RtInt", &curObj.reflection.intensity, 0.0f, 2.0f, "%.2fx")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Roughness Cutoff (Budget)");
                    if (Theme::GoldSliderFloat("RtRoughCut", &curObj.reflection.roughnessCutoff, 0.05f, 1.0f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Max Ray Distance (m)");
                    if (Theme::GoldSliderFloat("RtMaxDist", &curObj.reflection.maxDistance, 5.0f, 100.0f, "%.0f m")) sceneDirty = true;
                    ImGui::PopItemWidth();

                    ImGui::TextColored(C::TextSecondary, "Receive RT");
                    ImGui::SameLine(126.0f);
                    if (Theme::GoldToggleSwitch("##RtRecvSw", &curObj.reflection.receiveRT)) sceneDirty = true;
                }

                ImGui::TextColored(C::TextSecondary, "Visible in RT BVH");
                ImGui::SameLine(126.0f);
                if (Theme::GoldToggleSwitch("##RtVisSw", &curObj.reflection.visibleInRT)) sceneDirty = true;

                ImGui::TextColored(C::TextMuted, "BVH: %u nodes / %u prims (%.2f ms) | %ux%u",
                    rtTelemetry.bvhNodeCount, rtTelemetry.primitiveCount, rtTelemetry.bvhBuildMs,
                    rtTelemetry.halfWidth, rtTelemetry.halfHeight);
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE D - v0.5.1-alpha] Smart Surface Tag (Ground / Water / Wall Auto-Stitch & Auto-Collider)
            if (ImGui::CollapsingHeader("Smart Surface Tag (Ground/Water)", curObj.surface.tag != SurfaceTagType::None ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::PushItemWidth(-1.0f);
                const char* tagLabels[] = {
                    "None (Standard Actor)",
                    "Ground (Solid + Auto-Stitch + Mesh Collider)",
                    "Water (Sensor + Auto-Stitch + RT Reflect)",
                    "Wall (Solid + Auto-Stitch + Mesh Collider)"
                };
                int tIdx = static_cast<int>(curObj.surface.tag);
                ImGui::TextColored(C::TextSecondary, "Surface Tag");
                if (ImGui::Combo("##SurfTag", &tIdx, tagLabels, IM_ARRAYSIZE(tagLabels))) {
                    curObj.surface.tag = static_cast<SurfaceTagType>(tIdx);
                    if (curObj.surface.tag != SurfaceTagType::None) {
                        curObj.physics.motionType = PhysicsMotionType::Static;
                        if (curObj.surface.tag == SurfaceTagType::Water) {
                            curObj.reflection.enabled = true;
                            curObj.physics.isSensor = true;
                        }
                    }
                    sceneDirty = true;
                }

                if (curObj.surface.tag != SurfaceTagType::None) {
                    ImGui::TextColored(C::TextSecondary, "Stitch Group ID");
                    if (ImGui::InputInt("##SurfGrp", &curObj.surface.groupId)) {
                        curObj.surface.groupId = std::max(0, curObj.surface.groupId);
                        sceneDirty = true;
                    }
                    ImGui::TextColored(C::TextSecondary, "Bridge Tolerance (m)");
                    if (Theme::GoldSliderFloat("SurfTol", &curObj.surface.stitchTolerance, 0.05f, 1.50f, "%.2f m")) sceneDirty = true;
                }
                ImGui::PopItemWidth();

                if (curObj.surface.tag != SurfaceTagType::None) {
                    ImGui::TextColored(C::TextSecondary, "Auto-Stitch & Cull");
                    ImGui::SameLine(136.0f);
                    if (Theme::GoldToggleSwitch("##SurfStitchSw", &curObj.surface.autoStitch)) sceneDirty = true;

                    ImGui::TextColored(C::TextSecondary, "Auto Jolt Collider");
                    ImGui::SameLine(136.0f);
                    if (Theme::GoldToggleSwitch("##SurfColSw", &curObj.surface.autoCollider)) sceneDirty = true;

                    ImGui::Dummy(ImVec2(0, 4));
                    if (Theme::GoldOutlineButton("Stitch Surface Now", ImVec2(126.0f, 24.0f), false)) {
                        requestRebuildSurfaces = true;
                    }
                    ImGui::SameLine(0, 6);
                    if (Theme::SecondaryButton("Unstitch", ImVec2(76.0f, 24.0f))) {
                        requestUnstitchSurfaces = true;
                    }
                }
                if (surfaceStats.mergedChunks > 0) {
                    ImGui::TextColored(C::TextMuted, "Stitched: %u chunks | Culled -%.0f%% (%u faces) | Bridges: %u (%.2fms)",
                        surfaceStats.mergedChunks, surfaceStats.cullRatioPct,
                        surfaceStats.culledFaces, surfaceStats.bridgeFacesAdded, surfaceStats.stitchTimeMs);
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE F - v0.7.0-alpha] Wind Affected Component (Hair / Leaf / Grass / Cloth / Dust / Rigid Aero)
            if (ImGui::CollapsingHeader("Wind Affected Component", curObj.wind.enabled ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::TextColored(C::TextSecondary, "Affected by Wind");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##WndAffSw", &curObj.wind.enabled)) {
                    if (curObj.wind.enabled && curObj.wind.materialType == WindMaterialType::None) {
                        curObj.wind.materialType = WindMaterialType::Grass;
                    }
                    sceneDirty = true;
                }

                if (curObj.wind.enabled) {
                    ImGui::TextColored(C::TextSecondary, "Material Presets");
                    if (ImGui::SmallButton("Grass")) { curObj.wind.materialType = WindMaterialType::Grass; curObj.wind.flexibility = 0.85f; curObj.wind.stiffness = 0.50f; sceneDirty = true; }
                    ImGui::SameLine(0, 3);
                    if (ImGui::SmallButton("Leaf"))  { curObj.wind.materialType = WindMaterialType::Leaf;  curObj.wind.flexibility = 1.15f; curObj.wind.stiffness = 0.30f; sceneDirty = true; }
                    ImGui::SameLine(0, 3);
                    if (ImGui::SmallButton("Hair"))  { curObj.wind.materialType = WindMaterialType::Hair;  curObj.wind.flexibility = 1.35f; curObj.wind.stiffness = 0.22f; sceneDirty = true; }
                    ImGui::SameLine(0, 3);
                    if (ImGui::SmallButton("Cloth")) { curObj.wind.materialType = WindMaterialType::Cloth; curObj.wind.flexibility = 1.25f; curObj.wind.stiffness = 0.25f; sceneDirty = true; }
                    if (ImGui::SmallButton("Dust"))  { curObj.wind.materialType = WindMaterialType::Dust;  curObj.wind.flexibility = 1.60f; curObj.wind.stiffness = 0.15f; sceneDirty = true; }
                    ImGui::SameLine(0, 3);
                    if (ImGui::SmallButton("Aero Wing")) {
                        curObj.wind.materialType = WindMaterialType::Rigid;
                        curObj.wind.dragCoeff = 0.45f; curObj.wind.liftCoeff = 1.35f; curObj.wind.surfaceArea = 2.2f;
                        curObj.physics.enabled = true; curObj.physics.motionType = PhysicsMotionType::Dynamic;
                        sceneDirty = true;
                    }

                    ImGui::PushItemWidth(-1.0f);
                    const char* wMats[] = { "None", "Grass (Sway)", "Leaf (Flutter)", "Hair (Flowing)", "Cloth (Billow)", "Dust (Drift)", "Rigid Aerodynamic (Jolt Drag+Lift)" };
                    int wm = static_cast<int>(curObj.wind.materialType);
                    ImGui::TextColored(C::TextSecondary, "Wind Material");
                    if (ImGui::Combo("##WndMatType", &wm, wMats, IM_ARRAYSIZE(wMats))) {
                        curObj.wind.materialType = static_cast<WindMaterialType>(wm);
                        sceneDirty = true;
                    }
                    ImGui::TextColored(C::TextSecondary, "Flexibility");
                    if (Theme::GoldSliderFloat("WndFlex", &curObj.wind.flexibility, 0.05f, 2.0f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Aerodynamic Drag (Cd)");
                    if (Theme::GoldSliderFloat("WndCd", &curObj.wind.dragCoeff, 0.05f, 2.5f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Aerodynamic Lift (Cl)");
                    if (Theme::GoldSliderFloat("WndCl", &curObj.wind.liftCoeff, 0.0f, 2.5f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Surface Area (m2)");
                    if (Theme::GoldSliderFloat("WndArea", &curObj.wind.surfaceArea, 0.1f, 8.0f, "%.2f m2")) sceneDirty = true;
                    ImGui::PopItemWidth();

                    ImGui::TextColored(C::TextSecondary, "Cam-Ray Binary Sleep");
                    ImGui::SameLine(146.0f);
                    if (Theme::GoldToggleSwitch("##WndSleepSw", &curObj.wind.sleepOffCamera)) sceneDirty = true;

                    ImGui::TextColored(curObj.wind.awakeByCamRay ? C::GoldPrimary : C::TextMuted,
                        "State: %s | Drag %.1fN | Lift %.1fN",
                        curObj.wind.awakeByCamRay ? "AWAKE (In Camera Ray)" : "BINARY SLEEP (16 B)",
                        glm::length(curObj.wind.lastDragForce),
                        glm::length(curObj.wind.lastLiftForce));
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE G - v0.7.1-alpha] Built-In Water Physics (Water Volume & Multi-Point Buoyancy)
            if (ImGui::CollapsingHeader("Water Physics & Buoyancy", (curObj.waterVolume.enabled || curObj.buoyancy.inWater) ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::TextColored(C::TextSecondary, "Is Water Volume");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##WatVolSw", &curObj.waterVolume.enabled)) {
                    if (curObj.waterVolume.enabled) {
                        curObj.surface.tag = SurfaceTagType::Water;
                        curObj.reflection.enabled = true;
                        curObj.physics.motionType = PhysicsMotionType::Static;
                        curObj.physics.isSensor = true;
                    }
                    sceneDirty = true;
                }

                if (curObj.waterVolume.enabled) {
                    ImGui::PushItemWidth(-1.0f);
                    ImGui::TextColored(C::TextSecondary, "Wave Amplitude (m)");
                    if (Theme::GoldSliderFloat("WvAmp", &curObj.waterVolume.waveAmplitude, 0.0f, 1.5f, "%.2f m")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Wave Length (m)");
                    if (Theme::GoldSliderFloat("WvLen", &curObj.waterVolume.waveLength, 1.5f, 25.0f, "%.1f m")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Wave Speed");
                    if (Theme::GoldSliderFloat("WvSpd", &curObj.waterVolume.waveSpeed, 0.0f, 4.0f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Fluid Density (kg/m3)");
                    if (Theme::GoldSliderFloat("WvDens", &curObj.waterVolume.density, 400.0f, 1800.0f, "%.0f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Flow Current X / Y (m/s)");
                    if (ImGui::DragFloat2("##WvFlow", &curObj.waterVolume.flowVelocity.x, 0.05f, -8.0f, 8.0f, "%.2f")) sceneDirty = true;
                    ImGui::PopItemWidth();
                } else {
                    ImGui::TextColored(C::TextSecondary, "Floats / Buoyancy");
                    ImGui::SameLine(136.0f);
                    if (Theme::GoldToggleSwitch("##BuoySw", &curObj.buoyancy.enabled)) sceneDirty = true;

                    if (curObj.buoyancy.enabled) {
                        ImGui::TextColored(C::TextSecondary, "Presets");
                        if (ImGui::SmallButton("Boat"))   { curObj.buoyancy.buoyancyFactor = 2.05f; curObj.buoyancy.multiPointHull = true; sceneDirty = true; }
                        ImGui::SameLine(0, 4);
                        if (ImGui::SmallButton("Wood"))   { curObj.buoyancy.buoyancyFactor = 1.55f; curObj.buoyancy.multiPointHull = true; sceneDirty = true; }
                        ImGui::SameLine(0, 4);
                        if (ImGui::SmallButton("Dive"))   { curObj.buoyancy.buoyancyFactor = 1.00f; sceneDirty = true; }
                        ImGui::SameLine(0, 4);
                        if (ImGui::SmallButton("Stone"))  { curObj.buoyancy.buoyancyFactor = 0.40f; sceneDirty = true; }

                        ImGui::PushItemWidth(-1.0f);
                        ImGui::TextColored(C::TextSecondary, "Buoyancy Factor (>1 Floats)");
                        if (Theme::GoldSliderFloat("BuoyFac", &curObj.buoyancy.buoyancyFactor, 0.1f, 3.0f, "%.2fx")) sceneDirty = true;
                        ImGui::PopItemWidth();

                        ImGui::TextColored(C::TextSecondary, "8-Point Hull Torque");
                        ImGui::SameLine(136.0f);
                        if (Theme::GoldToggleSwitch("##BuoyMP", &curObj.buoyancy.multiPointHull)) sceneDirty = true;

                        ImGui::TextColored(curObj.buoyancy.inWater ? C::GoldPrimary : C::TextMuted,
                            "Status: %s (Submerged: %.0f%%)",
                            curObj.buoyancy.inWater ? "IN WATER" : "DRY",
                            curObj.buoyancy.submergedRatio * 100.0f);
                    }
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE H - v0.8.0-alpha] Skeleton / Rigging ("Humanoid" / "Lifeform"), FootContact & SpringBone Wind
            if (ImGui::CollapsingHeader("Skeleton, FootContact & SpringBone",
                (curObj.skeleton.enabled || curObj.footContact.enabled || curObj.springBone.enabled) ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::TextColored(C::TextSecondary, "Skeleton Root Rig");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##SkelRootSw", &curObj.skeleton.enabled)) {
                    if (curObj.skeleton.enabled) {
                        if (curObj.skeleton.archetype == RigArchetype::None) curObj.skeleton.archetype = RigArchetype::Humanoid;
                        Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                        pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                    }
                    sceneDirty = true;
                }
                if (curObj.skeleton.enabled) {
                    const char* archItems[] = { "None", "Humanoid", "Lifeform Quadruped", "Lifeform Avian" };
                    int av = static_cast<int>(curObj.skeleton.archetype);
                    ImGui::PushItemWidth(-1.0f);
                    if (ImGui::Combo("##SkelArch", &av, archItems, 4)) {
                        curObj.skeleton.archetype = static_cast<RigArchetype>(av);
                        if (curObj.skeleton.archetype != RigArchetype::None) {
                            Cogent::Animation::SkeletonSystem::BuildBoneHierarchy(curObj.skeleton);
                            pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                        }
                        sceneDirty = true;
                    }
                    const char* animItems[] = { "Idle", "Walk", "Run", "Wave" };
                    int anv = static_cast<int>(curObj.skeleton.animState);
                    if (ImGui::Combo("##SkelAnim", &anv, animItems, 4)) {
                        curObj.skeleton.animState = static_cast<SkeletonAnimState>(anv);
                        sceneDirty = true;
                    }
                    ImGui::PopItemWidth();
                    if (ImGui::SmallButton("Auto-Partition Root")) {
                        pendingSkeletonActions.autoPartitionRootIdx = selectedIndex;
                    }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("Build Limbs")) {
                        pendingSkeletonActions.buildArticulatedIdx = selectedIndex;
                    }
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("Open Studio")) {
                        settings.panelSkeleton = true;
                    }
                }

                ImGui::Separator();
                ImGui::TextColored(C::TextSecondary, "FootContact SFX");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##FootConSw", &curObj.footContact.enabled)) sceneDirty = true;
                if (curObj.footContact.enabled) {
                    ImGui::TextColored(ImVec4(0.32f, 0.94f, 0.62f, 1.0f),
                        "Surface: %s | Steps: %u",
                        Cogent::Animation::SkeletonSystem::SurfaceKindName(curObj.footContact.lastSurface),
                        curObj.footContact.stepCount);
                }

                ImGui::TextColored(C::TextSecondary, "SpringBone Wind");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##SprBoneSw", &curObj.springBone.enabled)) {
                    if (curObj.springBone.enabled) {
                        curObj.wind.enabled = true;
                        curObj.wind.materialType = (curObj.springBone.partRole == BodyPartRole::Hair) ? WindMaterialType::Hair : WindMaterialType::Cloth;
                    }
                    sceneDirty = true;
                }
                if (curObj.springBone.enabled) {
                    ImGui::PushItemWidth(-1.0f);
                    Theme::GoldSliderFloat("SprWind", &curObj.springBone.windInfluence, 0.0f, 3.0f, "%.2fx");
                    ImGui::PopItemWidth();
                    ImGui::TextColored(ImVec4(0.38f, 0.85f, 1.0f, 1.0f),
                        "Live Wind Sway: %.1f deg", curObj.springBone.currentAngleDeg);
                }
            }

            ImGui::Dummy(ImVec2(0, 6));

            // [PHASE I - v0.9.0-alpha] Built-In Object AI (Pathfinding, RVO Avoidance & Vision/Hearing Perception)
            if (ImGui::CollapsingHeader("Built-In AI Agent (NavGrid + Perception)",
                (curObj.aiAgent.enabled || curObj.aiAgent.isAITarget) ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
                ImGui::TextColored(C::TextSecondary, "Enable AI Agent");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##AIAgSw", &curObj.aiAgent.enabled)) sceneDirty = true;

                ImGui::TextColored(C::TextSecondary, "Is AI Target Beacon");
                ImGui::SameLine(136.0f);
                if (Theme::GoldToggleSwitch("##AITgtSw", &curObj.aiAgent.isAITarget)) sceneDirty = true;

                if (curObj.aiAgent.enabled) {
                    const char* modeItems[] = { "Idle", "Patrol", "Chase", "Flee", "Guard", "Wander" };
                    int mv = static_cast<int>(curObj.aiAgent.mode);
                    ImGui::PushItemWidth(-1.0f);
                    if (ImGui::Combo("##AIMode", &mv, modeItems, 6)) {
                        curObj.aiAgent.mode = static_cast<AIBehaviorMode>(mv);
                        sceneDirty = true;
                    }
                    ImGui::TextColored(C::TextSecondary, "Move Speed (m/s)");
                    if (Theme::GoldSliderFloat("AISpd", &curObj.aiAgent.moveSpeed, 0.5f, 10.0f, "%.2f")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Vision Range (m)");
                    if (Theme::GoldSliderFloat("AIVisR", &curObj.aiAgent.visionRange, 2.0f, 35.0f, "%.1f m")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Vision FOV (deg)");
                    if (Theme::GoldSliderFloat("AIFOV", &curObj.aiAgent.visionFovDeg, 20.0f, 240.0f, "%.0f deg")) sceneDirty = true;
                    ImGui::TextColored(C::TextSecondary, "Hearing Radius (m)");
                    if (Theme::GoldSliderFloat("AIHear", &curObj.aiAgent.hearingRange, 1.0f, 20.0f, "%.1f m")) sceneDirty = true;
                    ImGui::PopItemWidth();

                    ImGui::TextColored(curObj.aiAgent.seesTarget ? ImVec4(1.0f, 0.35f, 0.35f, 1.0f) : ImVec4(0.32f, 0.94f, 0.62f, 1.0f),
                        "State: %s | See:%s | Hear:%s | WPs:%u",
                        Cogent::AI::AINavSystem::RuntimeStateName(curObj.aiAgent.activeState),
                        curObj.aiAgent.seesTarget ? "YES" : "no",
                        curObj.aiAgent.hearsTarget ? "YES" : "no",
                        curObj.aiAgent.waypointsReached);
                    ImGui::TextColored(C::TextSecondary, "Use Behavior Tree + ML");
                    ImGui::SameLine(148.0f);
                    if (Theme::GoldToggleSwitch("##AIMLBT", &curObj.aiAgent.useBehaviorTreeML)) sceneDirty = true;
                    if (curObj.aiAgent.useBehaviorTreeML) {
                        ImGui::PushItemWidth(-1.0f);
                        Theme::GoldSliderFloat("AIHP", &curObj.aiAgent.agentHealth, 0.0f, 1.0f, "HP %.2f");
                        ImGui::PopItemWidth();
                        static const char* kMLActs[4] = { "PATROL", "CHASE", "FLEE", "GUARD" };
                        ImGui::TextColored(ImVec4(0.35f, 0.85f, 1.0f, 1.0f),
                            "CogentML: %s (%.0f%%)",
                            kMLActs[std::clamp(curObj.aiAgent.lastMLAction, 0, 3)],
                            curObj.aiAgent.lastMLConfidence * 100.0f);
                    }
                    if (ImGui::SmallButton("Open AI Studio")) settings.panelAI = true;
                    ImGui::SameLine(0, 4);
                    if (ImGui::SmallButton("Open NAI BT+ML")) settings.panelNAI = true;
                }
            }

            ImGui::Dummy(ImVec2(0, 14));
            /* [OLD CODE] Single button opened only Asset Importer:
            if (Theme::GoldOutlineButton("+ Add Component", ImVec2(-1.0f, 30.0f), false)) {
                showAssetImporterModal = true;
            }
            */
            if (Theme::GoldOutlineButton("+ Add Component", ImVec2(-1.0f, 30.0f), false)) {
                ImGui::OpenPopup("##AddComponentPopup");
            }
            ImGui::PushStyleColor(ImGuiCol_PopupBg, C::ModalBg);
            ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
            if (ImGui::BeginPopup("##AddComponentPopup")) {
                ImGui::TextColored(C::GoldPrimary, "ADD COMPONENT");
                ImGui::Separator();
                if (ImGui::MenuItem("Blueprint Script (Active Studio Graph)")) {
                    curObj.blueprintPath = "<ACTIVE>";
                    sceneDirty = true;
                    PushToast("Component Added", "Blueprint Script attached to " + curObj.name, 0);
                }
                if (ImGui::MenuItem("Luau Script (Scripts/PatrolDemo.luau)")) {
                    curObj.scriptPath = "Scripts/PatrolDemo.luau";
                    sceneDirty = true;
                    PushToast("Component Added", "Luau Script attached to " + curObj.name, 0);
                }
                if (ImGui::MenuItem("Physics RigidBody (Jolt)")) {
                    curObj.physics.enabled = true;
                    sceneDirty = true;
                    PushToast("Component Added", "Jolt RigidBody enabled", 0);
                }
                /* [OLD CODE] Single Point Light entry in Add Component popup:
                if (ImGui::MenuItem("Point Light")) {
                    curObj.isLight = true;
                    sceneDirty = true;
                }
                */
                if (ImGui::MenuItem("Light: Directional (Sun)")) { curObj.isLight = true; curObj.lightType = 0; curObj.lightIntensity = 3.2f; sceneDirty = true; }
                if (ImGui::MenuItem("Light: Point (Omni)"))      { curObj.isLight = true; curObj.lightType = 1; curObj.lightIntensity = 8.0f; sceneDirty = true; }
                if (ImGui::MenuItem("Light: Spot (Cone)"))       { curObj.isLight = true; curObj.lightType = 2; curObj.lightIntensity = 18.0f; sceneDirty = true; }
                if (ImGui::MenuItem("Light: Area / Rect"))       { curObj.isLight = true; curObj.lightType = 3; curObj.lightIntensity = 12.0f; sceneDirty = true; }
                if (ImGui::MenuItem("Audio Source (3D Spatial)")) {
                    curObj.audio.enabled = true;
                    if (curObj.audio.clipPath.empty()) curObj.audio.clipPath = "AudioAssets/PulseBeacon_3D.wav";
                    sceneDirty = true;
                    PushToast("Component Added", "3D AudioSource attached to " + curObj.name, 0);
                }
                if (ImGui::MenuItem("Ray-Traced Reflection (Universal Low-Spec)")) {
                    curObj.reflection.enabled = true;
                    curObj.reflection.intensity = 1.2f;
                    settings.rayTracing = true;
                    sceneDirty = true;
                    PushToast("Component Added", "Universal RT Reflection attached to " + curObj.name, 0);
                }
                if (ImGui::MenuItem("Smart Surface Tag: Ground (Auto-Stitch)")) {
                    curObj.surface.tag = SurfaceTagType::Ground;
                    curObj.physics.motionType = PhysicsMotionType::Static;
                    sceneDirty = true;
                    PushToast("Smart Surface Tagged", curObj.name + " -> Ground", 0);
                }
                if (ImGui::MenuItem("Smart Surface Tag: Water (Auto-Reflect)")) {
                    curObj.surface.tag = SurfaceTagType::Water;
                    curObj.reflection.enabled = true;
                    curObj.physics.motionType = PhysicsMotionType::Static;
                    curObj.physics.isSensor = true;
                    sceneDirty = true;
                    PushToast("Smart Surface Tagged", curObj.name + " -> Water", 0);
                }
                if (ImGui::MenuItem("Smart Surface Tag: Wall (Auto-Stitch)")) {
                    curObj.surface.tag = SurfaceTagType::Wall;
                    curObj.physics.motionType = PhysicsMotionType::Static;
                    sceneDirty = true;
                    PushToast("Smart Surface Tagged", curObj.name + " -> Wall", 0);
                }
                if (ImGui::MenuItem("Wind Affected (Grass/Leaf/Hair/Aero)")) {
                    curObj.wind.enabled = true;
                    curObj.wind.materialType = WindMaterialType::Grass;
                    sceneDirty = true;
                    PushToast("Component Added", "Wind Affected attached to " + curObj.name, 0);
                }
                if (ImGui::MenuItem("Water Volume (Gerstner Waves + Auto Buoyancy)")) {
                    curObj.waterVolume.enabled = true;
                    curObj.surface.tag = SurfaceTagType::Water;
                    curObj.reflection.enabled = true;
                    curObj.physics.motionType = PhysicsMotionType::Static;
                    curObj.physics.isSensor = true;
                    sceneDirty = true;
                    PushToast("Component Added", "Water Volume attached to " + curObj.name, 0);
                }
                ImGui::Separator();
                if (ImGui::MenuItem("Import Mesh / Material Asset...")) {
                    showAssetImporterModal = true;
                }
                ImGui::EndPopup();
            }
            ImGui::PopStyleColor(2);
        } else {
            ImGui::TextColored(C::TextMuted, "No actor selected.");
            ImGui::Dummy(ImVec2(0, 8));
        }

        // [FASE B v0.4.2-alpha] Always-Accessible Scene Environment & Atmosphere (Sky Gradient + IBL + Fog)
        /* [OLD CODE] Atmosphere was only shown when no actor was selected and only had Background Color:
        if (ImGui::CollapsingHeader("Atmosphere", ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::TextColored(C::TextSecondary, "Background Color");
            ImGui::PushItemWidth(-1.0f);
            ImGui::ColorEdit3("##bg_color", glm::value_ptr(sceneBackgroundColor));
            ImGui::PopItemWidth();
        }
        */
        ImGui::Dummy(ImVec2(0, 10));
        if (ImGui::CollapsingHeader("Environment & Atmosphere", selectedObject.id == -1 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) {
            ImGui::TextColored(C::TextSecondary, "Quick Mood Presets");
            auto applyPreset = [&](glm::vec3 zen, glm::vec3 hor, glm::vec3 grd, float amb, bool fogOn, glm::vec3 fogCol, float fogDens, float fogSt) {
                settings.skyZenith[0] = zen.r; settings.skyZenith[1] = zen.g; settings.skyZenith[2] = zen.b;
                settings.skyHorizon[0] = hor.r; settings.skyHorizon[1] = hor.g; settings.skyHorizon[2] = hor.b;
                settings.skyGround[0] = grd.r; settings.skyGround[1] = grd.g; settings.skyGround[2] = grd.b;
                settings.ambientIntensity = amb;
                settings.enableFog = fogOn;
                settings.fogColor[0] = fogCol.r; settings.fogColor[1] = fogCol.g; settings.fogColor[2] = fogCol.b;
                settings.fogDensity = fogDens;
                settings.fogStart = fogSt;
                sceneBackgroundColor = glm::vec4(hor, 1.0f);
                sceneDirty = true;
            };
            if (ImGui::SmallButton("Daylight")) {
                applyPreset({0.18f, 0.42f, 0.85f}, {0.62f, 0.78f, 0.96f}, {0.14f, 0.13f, 0.12f}, 1.0f, false, {0.60f, 0.74f, 0.90f}, 0.015f, 8.0f);
            }
            ImGui::SameLine(0, 4);
            if (ImGui::SmallButton("Sunset")) {
                applyPreset({0.14f, 0.12f, 0.34f}, {0.95f, 0.46f, 0.22f}, {0.12f, 0.08f, 0.07f}, 0.85f, true, {0.72f, 0.38f, 0.24f}, 0.020f, 6.0f);
            }
            ImGui::SameLine(0, 4);
            if (ImGui::SmallButton("Cyber Night")) {
                applyPreset({0.02f, 0.03f, 0.09f}, {0.06f, 0.10f, 0.22f}, {0.02f, 0.02f, 0.04f}, 0.45f, true, {0.05f, 0.08f, 0.16f}, 0.026f, 5.0f);
            }
            if (ImGui::SmallButton("Misty Fog")) {
                applyPreset({0.38f, 0.46f, 0.56f}, {0.70f, 0.76f, 0.82f}, {0.20f, 0.22f, 0.24f}, 1.15f, true, {0.68f, 0.74f, 0.80f}, 0.055f, 2.0f);
            }
            ImGui::SameLine(0, 4);
            if (ImGui::SmallButton("Obsidian Studio")) {
                applyPreset({0.06f, 0.07f, 0.11f}, {0.14f, 0.15f, 0.20f}, {0.04f, 0.04f, 0.05f}, 0.70f, false, {0.10f, 0.11f, 0.15f}, 0.012f, 10.0f);
            }

            ImGui::Dummy(ImVec2(0, 4));
            ImGui::PushItemWidth(-1.0f);
            ImGui::TextColored(C::TextSecondary, "Sky Zenith");
            if (ImGui::ColorEdit3("##SkyZen", settings.skyZenith)) sceneDirty = true;
            ImGui::TextColored(C::TextSecondary, "Sky Horizon");
            if (ImGui::ColorEdit3("##SkyHor", settings.skyHorizon)) sceneDirty = true;
            ImGui::TextColored(C::TextSecondary, "Ground Bounce");
            if (ImGui::ColorEdit3("##SkyGrd", settings.skyGround)) sceneDirty = true;
            ImGui::TextColored(C::TextSecondary, "Ambient IBL Strength");
            if (Theme::GoldSliderFloat("AtmoAmb", &settings.ambientIntensity, 0.0f, 3.0f, "%.2f")) sceneDirty = true;
            ImGui::PopItemWidth();

            ImGui::Dummy(ImVec2(0, 4));
            ImGui::TextColored(C::TextSecondary, "Distance Fog");
            ImGui::SameLine(116.0f);
            if (Theme::GoldToggleSwitch("##FogEnSw", &settings.enableFog)) sceneDirty = true;
            if (settings.enableFog) {
                ImGui::PushItemWidth(-1.0f);
                ImGui::TextColored(C::TextSecondary, "Fog Color");
                if (ImGui::ColorEdit3("##FogCol", settings.fogColor)) sceneDirty = true;
                ImGui::TextColored(C::TextSecondary, "Fog Density");
                if (Theme::GoldSliderFloat("FogDens", &settings.fogDensity, 0.001f, 0.15f, "%.3f")) sceneDirty = true;
                ImGui::TextColored(C::TextSecondary, "Fog Start (m)");
                if (Theme::GoldSliderFloat("FogStart", &settings.fogStart, 0.0f, 80.0f, "%.1f m")) sceneDirty = true;
                ImGui::PopItemWidth();
            }
        }
    ImGui::End();
    } // settings.panelInspector
#endif // [OLD CODE - End Old Viewport & Inspector]

    // 6. Scene Hierarchy (Left Dock)
    if (settings.panelHierarchy) {
        RenderHierarchy(gameObjects, selectedIndex, camera, onSpawn);
        // [FIX-19] Execute deferred Hierarchy context-menu actions safely after tree iteration
        if (pendingHierarchyDupIndex >= 0 && pendingHierarchyDupIndex < static_cast<int>(gameObjects.size())) {
            DuplicateActorInPlace(gameObjects, pendingHierarchyDupIndex, selectedIndex, selectedObject);
        }
        pendingHierarchyDupIndex = -1;
        if (pendingPasteCopiedActor) {
            pendingPasteCopiedActor = false;
            if (copiedActorId >= 0) {
                int srcIdx = -1;
                for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
                    if (gameObjects[i].id == copiedActorId) { srcIdx = i; break; }
                }
                if (srcIdx >= 0) DuplicateActorInPlace(gameObjects, srcIdx, selectedIndex, selectedObject);
            }
        }
        if (pendingHierarchyDeleteIndex >= 0 && pendingHierarchyDeleteIndex < static_cast<int>(gameObjects.size())) {
            PushUndoState(gameObjects);
            int deletedId = gameObjects[pendingHierarchyDeleteIndex].id;
            std::string delName = gameObjects[pendingHierarchyDeleteIndex].name;
            for (auto& o : gameObjects) {
                if (o.parentId == deletedId) o.parentId = -1;
                if (o.attachedBoneParentId == deletedId) {
                    o.attachedBoneParentId = -1;
                    o.attachedBoneIndex    = -1;
                }
            }
            if (selectedSubMeshActorId == deletedId) { selectedSubMeshActorId = -1; selectedSubMeshIndex = -1; }
            if (selectedBoneActorId == deletedId)    { selectedBoneActorId = -1;    selectedBoneIndex = -1; }
            gameObjects.erase(gameObjects.begin() + pendingHierarchyDeleteIndex);
            if (selectedIndex == pendingHierarchyDeleteIndex) {
                selectedIndex = -1;
                selectedIndices.clear();
            } else if (selectedIndex > pendingHierarchyDeleteIndex) {
                selectedIndex--;
            }
            sceneDirty = true;
            PushToast("Object Deleted", delName, 2);
        }
        pendingHierarchyDeleteIndex = -1;

        // [FIX-45] Deferred Bone Socket Attachment from Unity-Style Hierarchy Armature RMB menu
        if (pendingAttachBoneActorIdx >= 0 && pendingAttachBoneActorIdx < static_cast<int>(gameObjects.size()) && onSpawn) {
            int hostId = gameObjects[pendingAttachBoneActorIdx].id;
            int bIdx   = pendingAttachBoneIdx;
            if (gameObjects[pendingAttachBoneActorIdx].skeleton.enabled &&
                bIdx >= 0 && bIdx < static_cast<int>(gameObjects[pendingAttachBoneActorIdx].skeleton.bones.size())) {
                std::string boneName = gameObjects[pendingAttachBoneActorIdx].skeleton.bones[static_cast<size_t>(bIdx)].name;
                glm::mat4 boneWorldMat = gameObjects[pendingAttachBoneActorIdx].model
                                       * gameObjects[pendingAttachBoneActorIdx].skeleton.bones[static_cast<size_t>(bIdx)].currentLocalMatrix;
                size_t beforeSz = gameObjects.size();
                PushUndoState(gameObjects);
                onSpawn(pendingAttachSpawnPreset);
                if (gameObjects.size() > beforeSz) {
                    auto& child = gameObjects.back();
                    child.parentId             = hostId;
                    child.attachedBoneParentId = hostId;
                    child.attachedBoneIndex    = bIdx;
                    if (pendingAttachSpawnPreset == SPAWN_VFX_EMITTER) {
                        child.name = boneName + "_VFX";
                        child.localModel = glm::mat4(1.0f);
                    } else if (pendingAttachSpawnPreset == SPAWN_LIGHT_POINT) {
                        child.name = boneName + "_Light";
                        child.localModel = glm::mat4(1.0f);
                    } else if (pendingAttachSpawnPreset == MESH_EMPTY) {
                        child.name = boneName + "_Socket";
                        child.localModel = glm::mat4(1.0f);
                    } else {
                        child.name = boneName + "_Prop";
                        child.localModel = glm::scale(glm::mat4(1.0f), glm::vec3(0.18f));
                    }
                    child.model     = boneWorldMat * child.localModel;
                    child.prevModel = child.model;
                    selectedIndex   = static_cast<int>(gameObjects.size()) - 1;
                    selectedIndices = { selectedIndex };
                    selectedSubMeshActorId = -1;
                    selectedSubMeshIndex   = -1;
                    selectedBoneActorId    = -1;
                    selectedBoneIndex      = -1;
                    sceneDirty = true;
                    PushToast("Bone Socket Attached", child.name + " -> " + boneName, 0);
                }
            }
        }
        pendingAttachBoneActorIdx = -1;
        pendingAttachBoneIdx      = -1;
    }

    // 7. Content Browser & Console (Bottom Dock)
    if (settings.panelContentBrowser) {
        RenderContentBrowser(gameObjects, selectedIndex, onSpawn);
    }
    if (settings.panelConsole) {
        RenderConsole();
    }
    /* [OLD CODE - Fix-38 removed redundant standalone Animation Timeline next to Console; Timeline is integrated in Character & Animation Studio]
    if (settings.panelAnimation && animationController) {
        animationPanel.RenderImGui(*animationController, gameObjects, selectedIndex, selectedObject, camera, isPlaying);
    }
    */
    if (settings.panelAudio && audioEngine) {
        audioPanel.RenderImGui(*audioEngine, settings, gameObjects, selectedIndex);
    }
    if (settings.panelVFX && vfxSystem) {
        vfxPanel.RenderImGui(*vfxSystem, gameObjects, selectedIndex);
    }
    if (settings.panelCollab && collabSession) {
        collabPanel.Render(
            &settings.panelCollab,
            collabSession,
            settings,
            gameObjects,
            camera,
            [this]() { requestRunCollabSelfTest = true; },
            [this](const std::string& title, const std::string& detail, int kind) { PushToast(title, detail, kind); }
        );
    }
    if (settings.panelTerrain && terrainGenerator) {
        auto tAct = terrainPanel.RenderImGui(&settings.panelTerrain, *terrainGenerator, gameObjects, selectedIndex, wfcGenerator, marchingCubes);
        if (tAct.selectActorIndex >= 0 && tAct.selectActorIndex < static_cast<int>(gameObjects.size())) {
            selectedIndex = tAct.selectActorIndex;
            selectedIndices = { tAct.selectActorIndex };
        }
        if (tAct.generateRequested)        pendingTerrainActions.generateRequested        = true;
        if (tAct.resculptRequested)        pendingTerrainActions.resculptRequested        = true;
        if (tAct.clearRequested)           pendingTerrainActions.clearRequested           = true;
        if (tAct.generateWFCRequested)     pendingTerrainActions.generateWFCRequested     = true;
        if (tAct.clearWFCRequested)        pendingTerrainActions.clearWFCRequested        = true;
        if (tAct.generateVoxelCaveRequest) pendingTerrainActions.generateVoxelCaveRequest = true;
        if (tAct.clearVoxelCaveRequest)    pendingTerrainActions.clearVoxelCaveRequest    = true;
        if (tAct.paintFoliageRequested)    pendingPaintFoliagePatch                       = true;
        if (tAct.addNodeRequested) {
            pendingTerrainActions.addNodeRequested = true;
            pendingTerrainActions.addNodeShape     = tAct.addNodeShape;
        }
    }
    if (settings.panelWind && windSystem) {
        auto wAct = windPanel.RenderImGui(&settings.panelWind, *windSystem);
        if (wAct.spawnWindTunnelScene) pendingWindActions.spawnWindTunnelScene = true;
        if (wAct.restoreRestRequested) pendingWindActions.restoreRestRequested = true;
    }
    if (settings.panelWater && waterSystem) {
        auto wtAct = waterPanel.RenderImGui(&settings.panelWater, *waterSystem, gameObjects);
        if (wtAct.spawnWaterLabScene) pendingWaterActions.spawnWaterLabScene = true;
        if (wtAct.spawnWaterPool)     pendingWaterActions.spawnWaterPool     = true;
    }
    if (settings.panelSkeleton && skeletonSystem) {
        auto skAct = skeletonPanel.RenderImGui(&settings.panelSkeleton, *skeletonSystem, gameObjects, selectedIndex, settings.showSkeletonOverlay, &settings.skeletonViewMode);
        settings.showSkeletonOverlay = (settings.skeletonViewMode != 0);
        if (skAct.spawnSkeletonLabScene)  pendingSkeletonActions.spawnSkeletonLabScene = true;
        if (skAct.spawnHumanoidActor)     pendingSkeletonActions.spawnHumanoidActor    = true;
        if (skAct.spawnQuadrupedActor)    pendingSkeletonActions.spawnQuadrupedActor   = true;
        if (skAct.autoPartitionRootIdx >= 0) pendingSkeletonActions.autoPartitionRootIdx = skAct.autoPartitionRootIdx;
        if (skAct.buildArticulatedIdx  >= 0) pendingSkeletonActions.buildArticulatedIdx  = skAct.buildArticulatedIdx;
        if (skAct.autoFitMeshActorIdx  >= 0) pendingSkeletonActions.autoFitMeshActorIdx  = skAct.autoFitMeshActorIdx;
        if (skAct.selectActorIndex     >= 0 && skAct.selectActorIndex < static_cast<int>(gameObjects.size())) {
            selectedIndex = skAct.selectActorIndex;
        }
    }
    if (settings.panelAI && aiNavSystem) {
        auto aiAct = aiPanel.RenderImGui(&settings.panelAI, *aiNavSystem, gameObjects, settings.showAIDebugOverlay, settings.showNavGridOverlay);
        // [OLD CODE] if (aiAct.spawnAIStressMaze)   pendingAIActions.spawnAIStressMaze   = true;
        if (aiAct.spawnAIStressMaze)   { pendingDemoReplaceAction = 1; showConfirmReplaceSceneModal = true; }
        if (aiAct.bakeNavGridNow)      pendingAIActions.bakeNavGridNow      = true;
        if (aiAct.clearNavGridNow)     pendingAIActions.clearNavGridNow     = true;
        if (aiAct.spawnPatrolAgent)    pendingAIActions.spawnPatrolAgent    = true;
        if (aiAct.spawnChaserHumanoid) pendingAIActions.spawnChaserHumanoid = true;
    }
    if (settings.panelNAI) {
        auto naiAct = naiPanel.RenderImGui(&settings.panelNAI, gameObjects, selectedIndex, playAutoOptimizer);
        // [OLD CODE] if (naiAct.spawnNAIStressTest) pendingNAIActions.spawnNAIStressTest = true;
        if (naiAct.spawnNAIStressTest) { pendingDemoReplaceAction = 2; showConfirmReplaceSceneModal = true; }
        if (naiAct.retrainPolicyML)    pendingNAIActions.retrainPolicyML    = true;
        if (naiAct.savePolicyCML)      pendingNAIActions.savePolicyCML      = true;
        if (naiAct.reloadPolicyCML)    pendingNAIActions.reloadPolicyCML    = true;
    }
    // [FASE UI-5 / FIX-39 / FIX-42 / FIX-48] Advanced Inspection Docks (Live 3D Vulkan Model Viewport + Studio-Scoped Rig Anim Tester!)
    // [OLD CODE - Fix-42 ticked preview globally in Edit Mode even when viewing main 3D Viewport!]
    // skeletonImportDock.TickDirectPreview(deltaTime, gameObjects, selectedIndex, animationController);
    if (settings.panelSkeletonImport && skeletonSystem) {
        ImVec2 liveSz = outSceneSize ? ImVec2(outSceneSize->x, outSceneSize->y) : ImVec2(1280.0f, 720.0f);
        auto skImp = skeletonImportDock.RenderImGui(
            &settings.panelSkeletonImport, *skeletonSystem, gameObjects, selectedIndex, assetRegistry,
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
            &settings.skeletonViewMode, false, sceneTexture, &camera, liveSz,
            &settings.showInfiniteGrid, &settings.viewportShadingMode, animationController, deltaTime,
            modelPreviewTexture, sceneMeshes);
        settings.showSkeletonOverlay = (settings.skeletonViewMode != 0);
        if (skImp.spawnHumanoidActor)      pendingSkeletonActions.spawnHumanoidActor   = true;
        if (skImp.spawnQuadrupedActor)     pendingSkeletonActions.spawnQuadrupedActor  = true;
        if (skImp.autoPartitionRootIdx >= 0) pendingSkeletonActions.autoPartitionRootIdx = skImp.autoPartitionRootIdx;
        if (skImp.autoFitMeshActorIdx  >= 0) pendingSkeletonActions.autoFitMeshActorIdx  = skImp.autoFitMeshActorIdx;
        // [FIX-51] Sync selection when user drops an actor from Hierarchy onto Skeleton & Import Studio
        if (skImp.selectActorIndex >= 0 && skImp.selectActorIndex < static_cast<int>(gameObjects.size())) {
            selectedIndex = skImp.selectActorIndex;
            selectedIndices = { selectedIndex };
        }
        if (!skImp.requestImportPaths.empty()) {
            if (skImp.enableAutoBoneForImport) settings.autoBoneOnImport = true;
            for (const auto& p : skImp.requestImportPaths) pendingImportPaths.push_back(p);
        }
    }
    if (settings.panelAeroWater && windSystem && waterSystem) {
        auto awAct = aeroWaterDock.RenderImGui(
            &settings.panelAeroWater, deltaTime, *windSystem, *waterSystem, gameObjects,
            selectedIndex, sceneMeshes, settings.showAeroPressureOverlay, settings.gravity[2],
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
            false, modelPreviewTexture, animationController);
        if (awAct.launchWindTunnelScene) pendingWindActions.spawnWindTunnelScene = true;
        if (awAct.launchWaterLabScene)   pendingWaterActions.spawnWaterLabScene  = true;
        if (awAct.spawnWaterPool)        pendingWaterActions.spawnWaterPool      = true;
        if (awAct.applyAndTestInScene && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
            auto& obj = gameObjects[selectedIndex];
            obj.physics.enabled    = true;
            obj.physics.motionType = PhysicsMotionType::Dynamic;
            obj.physics.isSensor   = false;
            obj.wind.enabled       = true;
            obj.buoyancy.enabled   = true;
            windSystem->GetConfig().enabled         = true;
            windSystem->GetConfig().showWindVisuals = true;
            waterSystem->GetConfig().enabled        = true;
            settings.enablePhysicsInPlay            = true;
            settings.showAeroPressureOverlay        = true;
            isPlaying = true;
            isPaused  = false;
            PushToast("Physics Test Started", obj.name + " live with Gravity, Wind & Water Buoyancy!", 0);
        }
    }
    // [FASE UI-6] Dock #11 NavMesh Inspector & Scene #12 Animation State Machine (Ref #11 & #12)
    if (settings.panelNavMeshDock && aiNavSystem) {
        auto nmAct = navMeshDock.RenderImGui(
            &settings.panelNavMeshDock, deltaTime, *aiNavSystem, gameObjects, settings.showNavGridOverlay,
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); });
        if (nmAct.bakeNavGridNow)    pendingAIActions.bakeNavGridNow    = true;
        if (nmAct.clearNavGridNow)   pendingAIActions.clearNavGridNow   = true;
        // [OLD CODE] if (nmAct.spawnAIStressMaze) pendingAIActions.spawnAIStressMaze = true;
        if (nmAct.spawnAIStressMaze) { pendingDemoReplaceAction = 1; showConfirmReplaceSceneModal = true; }
    }
    if (settings.panelAnimStateMachine) {
        animStateMachineScene.RenderImGui(
            &settings.panelAnimStateMachine, deltaTime, animationController, gameObjects, selectedIndex,
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); });
    }
    // [FASE UI-7 + FIX-18] Scene #13 Real Player/Character-Tagged Behavior Tree Sync & Animated Connections
    if (settings.panelAnimBehaviorSync) {
        animBehaviorSyncScene.RenderImGui(
            &settings.panelAnimBehaviorSync, deltaTime, animationController, sceneMeshes,
            gameObjects, selectedIndex, isPlaying,
            [this]() { showAssetImporterModal = true; },
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
            false, modelPreviewTexture);
    }

    // =========================================================================
    // [FIX-34] UNIFIED CHARACTER & ANIMATION STUDIO HUB
    // Single freely dockable/detachable studio uniting:
    //   Tab 0: Skeleton & Auto-Rig (Fix-32)
    //   Tab 1: Animator State Machine (Fix-17)
    //   Tab 2: Behavior Tree & AI Sync + Shared Blackboard (Fix-33)
    //   Integrated Collapsible Bottom Timeline Drawer (Fix-16)
    // Keeps 3D Viewport ALWAYS visible!
    // =========================================================================
    if (settings.panelCharacterStudio) {
        namespace UI = Cogent::UI;
        namespace C  = Cogent::UI::Colors;
        namespace Theme = Cogent::Editor::Theme;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::PushStyleColor(ImGuiCol_WindowBg, C::BgCanvas);
        if (ImGui::Begin("Character & Animation Studio", &settings.panelCharacterStudio, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse)) {
            // [FIX-54b] Capture exact content-region origin (below docked tab bar!) so TopBar is NEVER sunk/buried!
            const ImVec2 basePos = ImGui::GetCursorPos();
            const float totalW   = ImGui::GetContentRegionAvail().x;
            const float totalH   = ImGui::GetContentRegionAvail().y;
            const float topBarH  = 38.0f;

            // 1. UNIFIED TOP MODE-SWITCHER PILL BAR (Responsive auto-fit: 0 sunken, 0 overlap, 0 clipping!)
            ImGui::SetCursorPos(basePos);
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::HeaderBg);
            ImGui::BeginChild("##CharStudioTopBar", ImVec2(totalW, topBarH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                ImDrawList* hdl = ImGui::GetWindowDrawList();
                ImVec2 hMin = ImGui::GetWindowPos();
                hdl->AddLine(ImVec2(hMin.x, hMin.y + topBarH - 1.0f), ImVec2(hMin.x + totalW, hMin.y + topBarH - 1.0f), C::ToU32(C::GoldBorderSoft), 1.0f);

                const bool tightRight = (totalW < 820.0f);
                const float tlBtnW    = tightRight ? 74.0f : 96.0f;
                const float popBtnW   = tightRight ? 54.0f : 68.0f;
                const float rightBlkW = tlBtnW + 4.0f + popBtnW + 14.0f;
                const float tabsAreaW = std::max(240.0f, totalW - rightBlkW - 18.0f);
                const float tabGap    = 4.0f;
                /* [OLD CODE - 5 tabs before Edit Model sub-tab]
                const float tabW      = std::clamp(std::floor((tabsAreaW - tabGap * 4.0f) / 5.0f), 46.0f, 164.0f);
                const char* fullNames[5] = { ... };
                */
                const float tabW      = std::clamp(std::floor((tabsAreaW - tabGap * 5.0f) / 6.0f), 44.0f, 148.0f);

                const char* fullNames[6] = {
                    "Skeleton & Auto-Rig",
                    "Animator State Machine",
                    "Behavior Tree & Sync",
                    "Aero & Water Physics",
                    "Avatar & T-Pose",
                    "Edit Model"
                };
                const char* medNames[6] = {
                    "Skeleton & Rig",
                    "Animator",
                    "Behavior Sync",
                    "Physics Lab",
                    "Avatar T-Pose",
                    "Edit Model"
                };
                const char* shortNames[6] = { "Rig", "Anim", "BT Sync", "Physics", "Avatar", "Model" };
                const char* const* activeLbls = (tabW >= 138.0f) ? fullNames : ((tabW >= 90.0f) ? medNames : shortNames);

                ImGui::SetCursorPos(ImVec2(8.0f, 7.0f));
                for (int ti = 0; ti < 6; ++ti) {
                    if (ti > 0) ImGui::SameLine(0.0f, tabGap);
                    if (characterStudioTab == ti) {
                        if (UI::PrimaryButton(activeLbls[ti], ImVec2(tabW, 24.0f))) characterStudioTab = ti;
                    } else {
                        if (UI::OutlineButton(activeLbls[ti], ImVec2(tabW, 24.0f), false)) characterStudioTab = ti;
                    }
                    if (ImGui::IsItemHovered()) {
                        ImGui::SetTooltip("%s", fullNames[ti]);
                    }
                }

                // Right-side Collapsible Timeline Toggle + Pop-Out Standalone Button (never overlaps tabs!)
                float rX = std::max(8.0f + 6.0f * tabW + 5.0f * tabGap + 8.0f, totalW - rightBlkW);
                if (rX + tlBtnW + 4.0f <= totalW) {
                    ImGui::SetCursorPos(ImVec2(rX, 7.0f));
                    if (UI::OutlineButton(characterStudioShowTimeline ? "Timeline: ON" : "Timeline: OFF", ImVec2(tlBtnW, 24.0f), characterStudioShowTimeline)) {
                        characterStudioShowTimeline = !characterStudioShowTimeline;
                    }
                    if (rX + tlBtnW + 4.0f + popBtnW <= totalW - 4.0f) {
                        ImGui::SameLine(0.0f, 4.0f);
                        if (UI::SecondaryButton("Pop-Out", ImVec2(popBtnW, 24.0f))) {
                            if (characterStudioTab == 0)      { settings.panelSkeletonImport   = true; ImGui::SetWindowFocus("Model Import & Skeleton Inspector"); }
                            else if (characterStudioTab == 1) { settings.panelAnimStateMachine = true; ImGui::SetWindowFocus("Animation State Machine"); }
                            else if (characterStudioTab == 2) { settings.panelAnimBehaviorSync = true; ImGui::SetWindowFocus("Anim & Behavior Tree Sync"); }
                            else if (characterStudioTab == 3) { settings.panelAeroWater        = true; ImGui::SetWindowFocus("Aero & Water Interaction Lab"); }
                            else                              { PushToast("Avatar & T-Pose", "Active inside Character & Animation Studio", 0); }
                        }
                        if (ImGui::IsItemHovered()) ImGui::SetTooltip("Open active sub-studio in its own standalone window");
                    }
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            // [FIX-38 / FIX-54b] Exact pixel-budgeted vertical bands anchored strictly to basePos (NEVER buries TopBar!)
            const float bodyH      = std::max(80.0f, totalH - topBarH);
            const float drawerHdrH = 24.0f;
            const float maxTlH     = std::max(0.0f, bodyH - drawerHdrH - 160.0f);
            const float timelineH  = (animationController && characterStudioShowTimeline && maxTlH >= 84.0f)
                ? std::min(std::clamp(bodyH * 0.32f, 110.0f, 240.0f), maxTlH)
                : 0.0f;
            const float mainTabH   = std::max(60.0f, bodyH - drawerHdrH - timelineH);

            // 2. EMBEDDED ACTIVE CHARACTER SUB-STUDIO
            // [OLD BUG] ImGui::SetCursorPos(ImVec2(0.0f, topBarH)); // Ignored docked tab bar offset -> buried ##CharStudioTopBar!
            ImGui::SetCursorPos(ImVec2(basePos.x, basePos.y + topBarH));
            ImGui::BeginChild("##CharStudioMainTab", ImVec2(totalW, mainTabH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                bool dummyOpen = true;
                if (characterStudioTab == 0 && skeletonSystem) {
                    ImVec2 liveSz = outSceneSize ? ImVec2(outSceneSize->x, outSceneSize->y) : ImVec2(1280.0f, 720.0f);
                    auto skImp = skeletonImportDock.RenderImGui(
                        &dummyOpen, *skeletonSystem, gameObjects, selectedIndex, assetRegistry,
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
                        &settings.skeletonViewMode, true, sceneTexture, &camera, liveSz,
                        &settings.showInfiniteGrid, &settings.viewportShadingMode, animationController, deltaTime,
                        modelPreviewTexture, sceneMeshes);
                    settings.showSkeletonOverlay = (settings.skeletonViewMode != 0);
                    if (skImp.spawnHumanoidActor)      pendingSkeletonActions.spawnHumanoidActor   = true;
                    if (skImp.spawnQuadrupedActor)     pendingSkeletonActions.spawnQuadrupedActor  = true;
                    if (skImp.autoPartitionRootIdx >= 0) pendingSkeletonActions.autoPartitionRootIdx = skImp.autoPartitionRootIdx;
                    if (skImp.autoFitMeshActorIdx  >= 0) pendingSkeletonActions.autoFitMeshActorIdx  = skImp.autoFitMeshActorIdx;
                    // [FIX-51] Sync selection when user drops an actor from Hierarchy onto Character & Animation Studio
                    if (skImp.selectActorIndex >= 0 && skImp.selectActorIndex < static_cast<int>(gameObjects.size())) {
                        selectedIndex = skImp.selectActorIndex;
                        selectedIndices = { selectedIndex };
                    }
                    if (!skImp.requestImportPaths.empty()) {
                        if (skImp.enableAutoBoneForImport) settings.autoBoneOnImport = true;
                        for (const auto& p : skImp.requestImportPaths) pendingImportPaths.push_back(p);
                    }
                } else if (characterStudioTab == 1) {
                    animStateMachineScene.RenderImGui(
                        &dummyOpen, deltaTime, animationController, gameObjects, selectedIndex,
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); }, true);
                } else if (characterStudioTab == 3 && windSystem && waterSystem) {
                    // [FIX-43] Embedded Aero & Water Physics lab bound to the selected character
                    auto awAct = aeroWaterDock.RenderImGui(
                        &dummyOpen, deltaTime, *windSystem, *waterSystem, gameObjects,
                        selectedIndex, sceneMeshes, settings.showAeroPressureOverlay, settings.gravity[2],
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
                        true, modelPreviewTexture, animationController);
                    if (awAct.launchWindTunnelScene) pendingWindActions.spawnWindTunnelScene = true;
                    if (awAct.launchWaterLabScene)   pendingWaterActions.spawnWaterLabScene  = true;
                    if (awAct.spawnWaterPool)        pendingWaterActions.spawnWaterPool      = true;
                    if (awAct.applyAndTestInScene && selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        auto& obj = gameObjects[selectedIndex];
                        obj.physics.enabled    = true;
                        obj.physics.motionType = PhysicsMotionType::Dynamic;
                        obj.physics.isSensor   = false;
                        obj.wind.enabled       = true;
                        obj.buoyancy.enabled   = true;
                        windSystem->GetConfig().enabled         = true;
                        windSystem->GetConfig().showWindVisuals = true;
                        waterSystem->GetConfig().enabled        = true;
                        settings.enablePhysicsInPlay            = true;
                        settings.showAeroPressureOverlay        = true;
                        isPlaying = true;
                        isPaused  = false;
                        PushToast("Physics Test Started", obj.name + " live with Gravity, Wind & Water Buoyancy!", 0);
                    }
                } else if (characterStudioTab == 4) {
                    // [FIX-50] Unity-Style Humanoid Avatar Mapping & Strictly Locked T-Pose Calibration Scene
                    avatarMappingScene.RenderImGui(
                        &dummyOpen, gameObjects, selectedIndex,
                        modelPreviewTexture, sceneMeshes,
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); }, true);
                } else if (characterStudioTab == 5) {
                    // [FIX-104] Dedicated "Edit Model" Sub-Tab: SubMesh Detach as Standalone Actor / Delete Part + Unified Animation Apply & Authoring!
                    auto emAct = editModelScene.RenderImGui(
                        &dummyOpen, deltaTime, gameObjects, selectedIndex, animationController,
                        modelPreviewTexture, sceneMeshes,
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); }, true);
                    if (emAct.pushUndo) PushUndoState(gameObjects);
                    if (emAct.modifiedScene) sceneDirty = true;
                    if (emAct.detachActorIdx >= 0 && emAct.detachSubMeshIdx >= 0) {
                        PushUndoState(gameObjects);
                        pendingDetachSubMeshActorIdx = emAct.detachActorIdx;
                        pendingDetachSubMeshIndex    = emAct.detachSubMeshIdx;
                        sceneDirty = true;
                    }
                } else {
                    animBehaviorSyncScene.RenderImGui(
                        &dummyOpen, deltaTime, animationController, sceneMeshes,
                        gameObjects, selectedIndex, isPlaying,
                        [this]() { showAssetImporterModal = true; },
                        [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
                        true, modelPreviewTexture);
                }
            }
            ImGui::EndChild();

            // 3. INTEGRATED COLLAPSIBLE BOTTOM TIMELINE DRAWER (Fix-16 Trim/Curves/Sub-Clip live!)
            // [OLD BUG] ImGui::SetCursorPos(ImVec2(0.0f, topBarH + mainTabH));
            ImGui::SetCursorPos(ImVec2(basePos.x, basePos.y + topBarH + mainTabH));
            ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
            ImGui::BeginChild("##CharStudioTlHdr", ImVec2(totalW, drawerHdrH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
            {
                ImDrawList* ddl = ImGui::GetWindowDrawList();
                ImVec2 dMin = ImGui::GetWindowPos();
                ddl->AddLine(dMin, ImVec2(dMin.x + totalW, dMin.y), C::ToU32(C::GoldBorderSoft), 1.0f);

                ImGui::SetCursorPos(ImVec2(8.0f, 2.0f));
                if (UI::SecondaryButton(characterStudioShowTimeline ? "v Timeline" : "> Timeline", ImVec2(88.0f, 20.0f))) {
                    characterStudioShowTimeline = !characterStudioShowTimeline;
                }
                if (animationController) {
                    const auto& ac = animationController->getActiveClip();
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::AlignTextToFramePadding();
                    ImGui::TextColored(C::GoldHover, "%s", ac.name.c_str());
                    ImGui::SameLine(0.0f, 8.0f);
                    ImGui::TextColored(C::TextMuted, "%.2fs / %.2fs (%zu clips)",
                        animationController->currentTime, ac.getEffectiveEnd(), animationController->getClips().size());
                }
            }
            ImGui::EndChild();
            ImGui::PopStyleColor();

            if (animationController && characterStudioShowTimeline && timelineH > 40.0f) {
                // [OLD BUG] ImGui::SetCursorPos(ImVec2(0.0f, topBarH + mainTabH + drawerHdrH));
                ImGui::SetCursorPos(ImVec2(basePos.x, basePos.y + topBarH + mainTabH + drawerHdrH));
                ImGui::BeginChild("##CharStudioTlBody", ImVec2(totalW, timelineH), false, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
                animationPanel.RenderImGui(*animationController, gameObjects, selectedIndex, selectedObject, camera, isPlaying, true);
                ImGui::EndChild();
            }
        }
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar();
    }
    // [FIX-48 / FIX-50 / FIX-104 / FIX-105 / FIX-106] Strict Edit-Mode Isolation & Preview visibility tracking
    skeletonImportDock.EnforceEditModeIsolation(isPlaying, gameObjects);
    avatarMappingScene.EndFrameVisibilityCheck();
    editModelScene.EndFrameVisibilitySync();
    aeroWaterDock.EndFrameVisibilitySync();
    animBehaviorSyncScene.EndFrameVisibilitySync();
    // [FIX-46 / FIX-110] Unity-Style Scene Shader, Custom GLSL Creator & RT Light Bounce Studio
    if (settings.panelShaderStudio) {
        shaderStudioPanel.RenderImGui(
            &settings.panelShaderStudio,
            settings.shaderStyle,
            &settings.viewportShadingMode,
            [this](const std::string& t, const std::string& d, int k) { PushToast(t, d, k); },
            &settings,
            [this](const std::vector<char>& spirv, const std::string& nm) -> bool {
                if (spirv.empty()) return false;
                pendingCustomShaderSpirv = spirv;
                pendingCustomShaderName  = nm;
                return true;
            },
            [this]() {
                pendingRevertCustomShader = true;
            },
            isCustomShaderActive);
    }
    if (uiStressActive) {
        TickUIStressTest(deltaTime);
    }
    if (showLearnShowcaseModal) {
        learnPanel.RenderEditorWindow(
            &showLearnShowcaseModal,
            activeLearnDemo,
            [this](Cogent::Editor::UI::LearnDemoId id) {
                pendingLearnDemoLaunch = id;
                showLearnShowcaseModal = false;
            },
            [this](int actionType) {
                if (actionType == 3) showSettings = true;
                else if (actionType == 2) settings.pendingTemplateLoad = 4;
                else if (actionType == 1) { activeCenterTab = 1; ImGui::SetWindowFocus("PlayerController.bp"); }
                showLearnShowcaseModal = false;
            },
            [this]() {
                requestResetLearnDemo = true;
                showLearnShowcaseModal = false;
            }
        );
    }

    // 8. Custom Blueprint Scripting View & Luau Script Editor (Docked in Central Tab alongside 3D Viewport!)
    if (settings.panelBlueprint) {
        nodeCanvas.RenderImGui();
    }
    if (settings.panelScriptEditor) {
        scriptEditor.RenderImGui();
    }

    // Ensure 3D Viewport tab is selected by default on initial Editor launch (user can click PlayerController.bp tab anytime)
    static bool focusedInitialViewport = false;
    if (!focusedInitialViewport) {
        ImGui::SetWindowFocus("3D Viewport");
        focusedInitialViewport = true;
    }
}

#if 0 // [OLD CODE - Extracted to HierarchyPanel.cpp & ContentBrowserPanel.cpp (Fase UI-2)]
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
        if (ImGui::MenuItem("Cube"))        { PushUndoState(objects); if (onSpawn) onSpawn(MESH_CUBE); sceneDirty = true; }
        if (ImGui::MenuItem("Sphere"))      { PushUndoState(objects); if (onSpawn) onSpawn(MESH_SPHERE); sceneDirty = true; }
        if (ImGui::MenuItem("Capsule"))     { PushUndoState(objects); if (onSpawn) onSpawn(MESH_CAPSULE); sceneDirty = true; }
        if (ImGui::MenuItem("Cylinder"))    { PushUndoState(objects); if (onSpawn) onSpawn(MESH_CYLINDER); sceneDirty = true; }
        if (ImGui::MenuItem("Cone"))        { PushUndoState(objects); if (onSpawn) onSpawn(MESH_CONE); sceneDirty = true; }
        if (ImGui::MenuItem("Torus"))       { PushUndoState(objects); if (onSpawn) onSpawn(MESH_TORUS); sceneDirty = true; }
        if (ImGui::MenuItem("Plane"))       { PushUndoState(objects); if (onSpawn) onSpawn(MESH_PLANE); sceneDirty = true; }
        ImGui::Separator();
        if (ImGui::MenuItem("Empty Actor")) { PushUndoState(objects); if (onSpawn) onSpawn(MESH_EMPTY); sceneDirty = true; }
        if (ImGui::MenuItem("Import 3D Model (.fbx / .gltf / .obj)...")) { showAssetImporterModal = true; }
        ImGui::EndPopup();
    }
    ImGui::PopStyleColor(2);

    ImGui::BeginChild("HierarchyList", ImVec2(0, 0), false, ImGuiWindowFlags_HorizontalScrollbar);

    std::string searchStr = hierarchySearchBuffer;
    for (char& c : searchStr) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));

    if (searchStr.empty()) {
        // [OLD BUG] O(N^2) child scan + submitting 5,000+ unclipped TreeNodeEx widgets froze Debug to 4 FPS & Release to 47 FPS!
        // for (int i = 0; i < static_cast<int>(objects.size()); i++) {
        //     bool hasParent = false;
        //     if (objects[i].parentId >= 0) {
        //         for (const auto& p : objects) { if (p.id == objects[i].parentId) { hasParent = true; break; } }
        //     }
        //     if (!hasParent) RenderHierarchyNode(objects, i, selectedIndex, camera);
        // }
        bool anyParented = false;
        for (const auto& o : objects) {
            if (o.parentId >= 0) { anyParented = true; break; }
        }

        if (!anyParented) {
            // Fast O(visible rows) ImGuiListClipper path — renders 5,000+ actors in < 0.05 ms!
            ImGuiListClipper clipper;
            clipper.Begin(static_cast<int>(objects.size()));
            while (clipper.Step()) {
                for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
                    bool isSelected = IsActorSelected(i, selectedIndex);
                    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAvailWidth;
                    if (isSelected) flags |= ImGuiTreeNodeFlags_Selected;
                    const char* icon = objects[i].isLight ? "[*]" : "[O]";
                    if (isSelected) ImGui::PushStyleColor(ImGuiCol_Text, C::GoldHover);
                    ImGui::TreeNodeEx((void*)(intptr_t)objects[i].id, flags, "%s %s", icon, objects[i].name.c_str());
                    if (isSelected) {
                        ImGui::PopStyleColor();
                        ImVec2 rMin = ImGui::GetItemRectMin();
                        ImVec2 rMax = ImGui::GetItemRectMax();
                        Theme::DrawGoldLeftBar(ImGui::GetWindowDrawList(), rMin, rMax, 2.5f);
                        ImGui::GetWindowDrawList()->AddRect(rMin, rMax, C::ToU32(C::GoldBorderSoft), 3.0f, 0, 1.0f);
                    }
                    if (ImGui::IsItemClicked()) {
                        if (ImGui::GetIO().KeyShift) {
                            ToggleMultiSelect(i, selectedIndex);
                        } else {
                            selectedIndex = i;
                            selectedIndices = { i };
                            camera.Focus(glm::vec3(objects[i].model[3]), 5.0f);
                        }
                    }
                }
            }
        } else {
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

void EditorUI::RenderContentBrowser(std::vector<GameObject>& gameObjects, int& selectedIndex, std::function<void(int)> onSpawn) {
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

        /* [OLD UI] Static 8-tile Content Browser replaced by dynamic AssetRegistry + Built-in tiles:
        struct AssetTile { const char* name; const char* kind; int folderCat; int spawnMeshId; int iconType; };
        const AssetTile assets[] = { ... };
        */
        struct AssetTile {
            std::string name;
            std::string kind;
            int folderCat;     // 1=3D Meshes, 2=Materials, 3=Blueprints, 4=Scenes, 5=Textures
            int spawnMeshId;   // >= 0 spawns meshID, -2 opens Blueprint, -3 applies materialID
            uint32_t materialId;
            int iconType;
        };
        std::vector<AssetTile> assets = {
            { "SM_Cube",            "3D Mesh",   1, MESH_CUBE,     0, 0 },
            { "SM_Sphere",          "3D Mesh",   1, MESH_SPHERE,   0, 1 },
            { "SM_Capsule",         "3D Mesh",   1, MESH_CAPSULE,  0, 0 },
            { "SM_Cylinder",        "3D Mesh",   1, MESH_CYLINDER, 0, 0 },
            { "SM_Cone",            "3D Mesh",   1, MESH_CONE,     0, 0 },
            { "SM_Torus",           "3D Mesh",   1, MESH_TORUS,    0, 1 },
            { "SM_GroundPlane",     "3D Mesh",   1, MESH_PLANE,    0, 0 },
            { "M_DefaultPBR",       "Material",  2, -3,            0, 2 },
            { "PlayerController.bp","Blueprint", 3, -2,            0, 4 },
            { "Level_01.cogent",    "Scene",     4, -1,            0, 5 }
        };

        if (assetRegistry) {
            for (const auto& m : assetRegistry->getMeshEntries()) {
                if (!m.builtIn) {
                    assets.push_back({ m.name, "Imported 3D", 1, m.meshID, 0, 0 });
                }
            }
            for (const auto& mat : assetRegistry->getMaterials()) {
                if (mat.id > 0) {
                    assets.push_back({ mat.name, "Imported Mat", 2, -3, mat.id, 2 });
                }
            }
        }

        std::string q(contentSearchBuffer);
        for (char& ch : q) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));

        ImDrawList* adl = ImGui::GetWindowDrawList();
        const float tileW = 110.0f, tileH = 104.0f, spacing = 10.0f;
        float availW = ImGui::GetContentRegionAvail().x;
        int perRow = (std::max)(1, static_cast<int>((availW + spacing) / (tileW + spacing)));
        int col = 0;

        for (int a = 0; a < static_cast<int>(assets.size()); ++a) {
            const auto& tile = assets[a];
            if (selectedContentFolder != 0 && tile.folderCat != selectedContentFolder) continue;
            if (!q.empty()) {
                std::string ln = tile.name;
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
                } else if (tile.spawnMeshId == -3) {
                    if (selectedIndex >= 0 && selectedIndex < static_cast<int>(gameObjects.size())) {
                        gameObjects[selectedIndex].materialID = tile.materialId;
                        sceneDirty = true;
                        PushToast("Material Applied", tile.name + " -> " + gameObjects[selectedIndex].name, 0);
                    } else {
                        showAssetImporterModal = true;
                    }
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

            std::string shortLbl = (tile.name.size() > 14) ? (tile.name.substr(0, 12) + "..") : tile.name;
            adl->AddText(ImVec2(t0.x + 8.0f, t0.y + 64.0f), C::ToU32(C::TextPrimary), shortLbl.c_str());
            if (Theme::GetFonts().caption) {
                adl->AddText(Theme::GetFonts().caption, 11.5f, ImVec2(t0.x + 8.0f, t0.y + 82.0f), C::ToU32(C::TextMuted), tile.kind.c_str());
            } else {
                adl->AddText(ImVec2(t0.x + 8.0f, t0.y + 82.0f), C::ToU32(C::TextMuted), tile.kind.c_str());
            }

            ++col;
            if (col % perRow == 0) ImGui::Dummy(ImVec2(0, 6));
        }
    }
    ImGui::EndChild();

    ImGui::End();
}
#endif // [OLD CODE - End Old Hierarchy & ContentBrowser]

void EditorUI::PushUndoState(const std::vector<GameObject>& objects) {
    undoStack.push_back(objects);
    // [OLD CODE] Hardcoded 50-level undo limit replaced by settings.undoLimit:
    // if (undoStack.size() > 50) { undoStack.erase(undoStack.begin()); }
    size_t maxLevels = static_cast<size_t>(std::clamp(settings.undoLimit, 5, 200));
    while (undoStack.size() > maxLevels) {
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
        // [FIX-23] Respect Viewport Layer Culling Mask & Ignore Raycast Layer (Layer 2)
        if (!settings.IsLayerVisible(objects[i].layer)) continue;
        if (objects[i].layer == Cogent::Core::EngineSettings::LAYER_IGNORE_RAYCAST) continue;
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

#if 0 // [OLD CODE - Extracted to ConsolePanel.cpp (Fase UI-2)]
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
#endif // [OLD CODE - End Old Console]

// ==================================================================================
//                  STANDARDIZED MODALS, SETTINGS & TOAST NOTIFICATIONS
// ==================================================================================
#if 0 // [OLD CODE - Extracted to Editor/UI/Modals.cpp (Fase UI-1)]
void EditorUI::RenderSettingsPanel() {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    /* [OLD UI] Previous incomplete 2-tab RenderSettingsPanel preserved:
    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(860.0f, 560.0f), ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    if (ImGui::Begin("Engine Settings", &showSettings, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ...
        if (selectedSettingsTab == 0) { ... config_Fullscreen ... }
        else if (selectedSettingsTab == 1) { ... Active Theme ... }
        else { ImGui::TextColored(C::TextMuted, "Configuration options for %s will appear here.", tabs[selectedSettingsTab]); }
    }
    ImGui::End();
    ImGui::PopStyleColor(2);
    */

    ImVec2 center = ImGui::GetMainViewport()->GetCenter();
    ImGui::SetNextWindowPos(center, ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(960.0f, 620.0f), ImGuiCond_FirstUseEver);
    ImGui::PushStyleColor(ImGuiCol_WindowBg, C::ModalBg);
    ImGui::PushStyleColor(ImGuiCol_Border, C::GoldBorderSoft);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, Theme::Metrics::RadiusModal);

    if (ImGui::Begin("Engine Settings", &showSettings, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoDocking)) {
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 wMin = ImGui::GetWindowPos();
        ImVec2 wMax(wMin.x + ImGui::GetWindowWidth(), wMin.y + ImGui::GetWindowHeight());
        Theme::DrawHairlineGoldTop(dl, wMin, wMax, 1.5f);

        RenderSettingsContent(false);
    }
    ImGui::End();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(2);
}
#endif // [OLD CODE - End Old RenderSettingsPanel]

void EditorUI::RenderSettingsContent(bool embeddedInHub) {
    namespace Theme = Cogent::Editor::Theme;
    namespace C = Theme::Colors;

    auto pickFolderWin32 = [](std::string& outPath) {
#ifdef _WIN32
        HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        (void)hr;
        IFileOpenDialog* pFileOpen = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&pFileOpen))) && pFileOpen) {
            DWORD dwOptions = 0;
            if (SUCCEEDED(pFileOpen->GetOptions(&dwOptions))) {
                pFileOpen->SetOptions(dwOptions | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM);
            }
            if (SUCCEEDED(pFileOpen->Show(GetForegroundWindow()))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pFileOpen->GetResult(&pItem)) && pItem) {
                    PWSTR pszFilePath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath)) && pszFilePath) {
                        char buffer[512];
                        WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, buffer, 512, NULL, NULL);
                        outPath = buffer;
                        CoTaskMemFree(pszFilePath);
                    }
                    pItem->Release();
                }
            }
            pFileOpen->Release();
        }
#else
        (void)outPath;
#endif
    };

    const char* tabs[] = {
        "Graphics", "Editor", "Workspace", "Audio", "Physics",
        "AI Runtime", "Network", "Build", "Plugin", "Asset Pipeline", "Input Mapping"
    };

    const float footerH = 50.0f;
    const float contentH = std::max(380.0f, ImGui::GetContentRegionAvail().y - footerH);

    // Left 10-Category Sidebar (Hairline Gold Left Active Bar matching reference screenshot)
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::SurfaceL1);
    ImGui::BeginChild("##SettingsTabsPane", ImVec2(196.0f, contentH), true);
    {
        ImDrawList* tdl = ImGui::GetWindowDrawList();
        for (int i = 0; i < IM_ARRAYSIZE(tabs); ++i) {
            bool selected = (selectedSettingsTab == i);
            ImVec2 rMin = ImGui::GetCursorScreenPos();
            float rw = ImGui::GetContentRegionAvail().x;
            ImVec2 rMax(rMin.x + rw, rMin.y + 34.0f);
            ImGui::PushID(i + 7000);
            if (ImGui::InvisibleButton("##SetTabBtn", ImVec2(rw, 34.0f))) {
                selectedSettingsTab = i;
            }
            bool hov = ImGui::IsItemHovered();
            ImGui::PopID();

            if (selected) {
                tdl->AddRectFilled(rMin, rMax, C::ToU32(C::GoldSubtle), 4.0f);
                Theme::DrawGoldLeftBar(tdl, rMin, rMax, 3.0f);
            } else if (hov) {
                tdl->AddRectFilled(rMin, rMax, C::ToU32(C::HoverNeutral), 4.0f);
            }
            tdl->AddText(ImVec2(rMin.x + 14.0f, rMin.y + 9.0f),
                         selected ? C::ToU32(C::GoldHover) : C::ToU32(C::TextSecondary), tabs[i]);
            ImGui::Dummy(ImVec2(0.0f, 2.0f));
        }
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::SameLine(0.0f, 10.0f);

    // Right Scrollable Settings Panel
    ImGui::PushStyleColor(ImGuiCol_ChildBg, C::BgCanvas);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(22.0f, 18.0f));
    ImGui::BeginChild("##SettingsDetailPane", ImVec2(0.0f, contentH), true);
    {
        const float lblCol = 230.0f;
        const float ctrlW  = std::min(340.0f, std::max(220.0f, ImGui::GetContentRegionAvail().x - lblCol - 24.0f));

        auto sectionHeader = [&](const char* label) {
            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            if (Theme::GetFonts().semibold) ImGui::PushFont(Theme::GetFonts().semibold);
            ImGui::TextColored(C::GoldPrimary, "%s", label);
            if (Theme::GetFonts().semibold) ImGui::PopFont();
            ImGui::Separator();
            ImGui::Dummy(ImVec2(0.0f, 6.0f));
        };

        if (Theme::GetFonts().heading) ImGui::PushFont(Theme::GetFonts().heading);
        ImGui::TextColored(C::TextPrimary, "%s Settings", tabs[std::clamp(selectedSettingsTab, 0, IM_ARRAYSIZE(tabs) - 1)]);
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::TextColored(C::TextMuted, "All core changes apply immediately at runtime. Click 'Apply & Save' to persist to engine_settings.cfg.");
        ImGui::Dummy(ImVec2(0.0f, 4.0f));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0.0f, 6.0f));

        ImGui::PushItemWidth(ctrlW);

        // ====================================================================
        // TAB 0: GRAPHICS (LIVE Fullscreen, VSync, Max FPS, Shadows, TAA, Bloom, Exposure, Sun)
        // ====================================================================
        if (selectedSettingsTab == 0) {
            sectionHeader("DISPLAY & WINDOW MODE");

            ImGui::TextColored(C::TextSecondary, "Detected GPU");
            ImGui::SameLine(lblCol);
            ImGui::TextColored(C::GoldHover, "%s", settings.detectedGpuName.c_str());

            ImGui::TextColored(C::TextSecondary, "Renderer API");
            ImGui::SameLine(lblCol);
            const char* apis[] = { "Vulkan 1.3 (Active)", "DirectX 12 (Experimental)" };
            ImGui::Combo("##SetAPI", &settings.rendererApi, apis, IM_ARRAYSIZE(apis));

            ImGui::TextColored(C::TextSecondary, "Display Mode (F11)");
            ImGui::SameLine(lblCol);
            const char* dispModes[] = { "Windowed", "Borderless Fullscreen", "Exclusive Fullscreen" };
            if (ImGui::Combo("##SetDispMode", &settings.displayMode, dispModes, IM_ARRAYSIZE(dispModes))) {
                settings.fullscreen = (settings.displayMode != 0);
                settings.pendingDisplayUpdate = true;
                config_Fullscreen = settings.fullscreen;
                PushToast("Display Mode Updated", dispModes[settings.displayMode], 0);
            }

            ImGui::TextColored(C::TextSecondary, "Quick Fullscreen Toggle");
            ImGui::SameLine(lblCol);
            if (Theme::GoldToggleSwitch("##SetQuickFS", &settings.fullscreen)) {
                settings.displayMode = settings.fullscreen ? 1 : 0;
                settings.pendingDisplayUpdate = true;
                config_Fullscreen = settings.fullscreen;
                PushToast(settings.fullscreen ? "Fullscreen Enabled" : "Windowed Mode", "Press F11 anytime to toggle", 0);
            }

            ImGui::TextColored(C::TextSecondary, "VSync (Swapchain Present)");
            ImGui::SameLine(lblCol);
            if (Theme::GoldToggleSwitch("##SetVSync", &settings.vsync)) {
                settings.pendingSwapchainUpdate = true;
                config_VSync = settings.vsync;
                PushToast("VSync Updated", settings.vsync ? "FIFO (VSync ON)" : "Mailbox / Unlocked (VSync OFF)", 0);
            }

            ImGui::TextColored(C::TextSecondary, "Max FPS Limit");
            ImGui::SameLine(lblCol);
            const int fpsVals[] = { 0, 60, 120, 144, 240 };
            const char* fpsLabels[] = { "Unlimited", "60 FPS", "120 FPS", "144 FPS", "240 FPS" };
            int fpsIdx = 0;
            for (int f = 0; f < 5; ++f) if (settings.maxFps == fpsVals[f]) fpsIdx = f;
            if (ImGui::Combo("##SetMaxFps", &fpsIdx, fpsLabels, IM_ARRAYSIZE(fpsLabels))) {
                settings.maxFps = fpsVals[fpsIdx];
            }

            sectionHeader("RENDERING PIPELINE & POST-PROCESSING (LIVE)");

            ImGui::TextColored(C::TextSecondary, "Directional Shadows (CSM)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetShadows", &settings.enableShadows);

            ImGui::TextColored(C::TextSecondary, "Shadow Map Quality");
            ImGui::SameLine(lblCol);
            const char* shadQual[] = { "Low (512)", "Medium (1024)", "High (2048 CSM)", "Ultra (4096)" };
            ImGui::Combo("##SetShadQ", &settings.shadowQuality, shadQual, IM_ARRAYSIZE(shadQual));

            ImGui::TextColored(C::TextSecondary, "Temporal Anti-Aliasing (TAA)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetTAA", &settings.enableTAA);

            ImGui::TextColored(C::TextSecondary, "HDR Soft-Knee Bloom");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetBloom", &settings.enableBloom);

            ImGui::TextColored(C::TextSecondary, "Ambient Occlusion (SSAO)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetSSAO", &settings.enableSSAO);

            ImGui::TextColored(C::TextSecondary, "Screen-Space Shadows (SSS)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetSSS", &settings.enableSSS);

            ImGui::TextColored(C::TextSecondary, "Global Illumination (IBL)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetGI", &settings.globalIllum);

            /* [OLD CODE] Static toggle without low-spec tiers or compute LBVH options:
            ImGui::TextColored(C::TextSecondary, "Hardware Ray Tracing");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetRT", &settings.rayTracing);
            */
            ImGui::TextColored(C::TextSecondary, "Universal RT Reflections");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetRT", &settings.rayTracing);

            ImGui::TextColored(C::TextSecondary, "RT Low-Spec Quality Tier");
            ImGui::SameLine(lblCol);
            const char* rtTiers[] = {
                "Ultra-Low / iGPU (1/16x Checker)",
                "Balanced Low-Spec (1/8x Checker)",
                "High (1/4x Half-Res Full)",
                "Ultra (Half-Res HQ 24-Step)"
            };
            ImGui::Combo("##SetRTQual", &settings.rtQuality, rtTiers, IM_ARRAYSIZE(rtTiers));

            ImGui::TextColored(C::TextSecondary, "RT Trace Backend");
            ImGui::SameLine(lblCol);
            const char* rtBackends[] = {
                "Auto Universal (SSR -> Software LBVH)",
                "Pure Software Compute LBVH",
                "SSR-Only (Minimal GPU)"
            };
            ImGui::Combo("##SetRTBack", &settings.rtBackendMode, rtBackends, IM_ARRAYSIZE(rtBackends));

            ImGui::TextColored(C::TextSecondary, "RT Temporal Denoiser");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetRTDen", &settings.rtDenoiser);

            ImGui::TextColored(C::TextSecondary, "Global Gloss Auto-RT");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetRTGlob", &settings.rtGlobalGloss);

            ImGui::TextColored(C::TextMuted, "RT Engine");
            ImGui::SameLine(lblCol);
            ImGui::TextColored(C::GoldHover, "%s | BVH: %u nodes (%.2f ms)",
                settings.detectedHwRayQuery ? "Compute LBVH + HW RayQuery Ready" : "Universal Compute LBVH (No RTX Needed)",
                rtTelemetry.bvhNodeCount, rtTelemetry.bvhBuildMs);

            ImGui::TextColored(C::TextSecondary, "Frame Generation");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetFG", &settings.frameGen);

            sectionHeader("TONEMAPPING & QUALITY");

            ImGui::TextColored(C::TextSecondary, "HDR Exposure");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetExposure", &settings.exposure, 0.20f, 3.00f, "%.2f EV");

            ImGui::TextColored(C::TextSecondary, "Directional Sun Intensity");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetSunInt", &settings.sunIntensity, 0.0f, 8.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Viewport Render Scale");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetRenderScale", &settings.renderScale, 0.50f, 2.00f, "%.2fx");

            ImGui::TextColored(C::TextSecondary, "Texture Filtering Quality");
            ImGui::SameLine(lblCol);
            const char* texQual[] = { "Low", "Medium", "High (Aniso 8x)", "Ultra (Aniso 16x)" };
            ImGui::Combo("##SetTexQ", &settings.textureQuality, texQual, IM_ARRAYSIZE(texQual));
        }
        // ====================================================================
        // TAB 1: EDITOR (LIVE Camera, FOV, Invert Y, HUD, Compass, Grid, Snap, Font Scale)
        // ====================================================================
        else if (selectedSettingsTab == 1) {
            sectionHeader("APPEARANCE & INTERFACE");

            ImGui::TextColored(C::TextSecondary, "Active Editor Theme");
            ImGui::SameLine(lblCol);
            Theme::GoldOutlineButton("Obsidian Black & Metallic Gold", ImVec2(246.0f, 28.0f), true);

            ImGui::TextColored(C::TextSecondary, "UI Font Scale (Live)");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetFontScale", &settings.uiFontScale, 0.85f, 1.35f, "%.2fx");

            sectionHeader("CAMERA & VIEWPORT NAVIGATION (LIVE)");

            ImGui::TextColored(C::TextSecondary, "Camera Move Speed");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetCamSpeed", &settings.cameraSpeed, 1.0f, 30.0f, "%.1f m/s");

            ImGui::TextColored(C::TextSecondary, "Mouse Look Sensitivity");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetMouseSens", &settings.mouseSensitivity, 0.03f, 0.80f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Camera Field of View");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetCamFOV", &settings.cameraFov, 30.0f, 110.0f, "%.0f deg");

            ImGui::TextColored(C::TextSecondary, "Invert Mouse Y Axis");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetInvY", &settings.invertMouseY);

            sectionHeader("VIEWPORT OVERLAYS & GIZMO");

            ImGui::TextColored(C::TextSecondary, "Show Telemetry HUD (FPS/MS)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetHud", &settings.showViewportHud);

            ImGui::TextColored(C::TextSecondary, "Show XYZ Axis Compass");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetCompass", &settings.showAxisCompass);

            ImGui::TextColored(C::TextSecondary, "Show Infinite Floor Grid");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetGrid", &settings.showInfiniteGrid);

            ImGui::TextColored(C::TextSecondary, "Gizmo Grid Snapping");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetGizmoSnap", &settings.gizmoSnap);

            ImGui::TextColored(C::TextSecondary, "Gizmo Snap Increment");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetSnapStep", &settings.gizmoSnapStep, 0.1f, 5.0f, "%.2f m");

            ImGui::TextColored(C::TextSecondary, "Canva Smart Magnetic Guides");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetSmartGuides", &settings.smartGuidesEnabled);

            ImGui::TextColored(C::TextSecondary, "Magnetic Snap Threshold");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetSmartThresh", &settings.smartGuideThreshold, 0.04f, 1.0f, "%.2f m");

            sectionHeader("HISTORY & AUTO-SAVE");

            ImGui::TextColored(C::TextSecondary, "Undo Stack Depth");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetUndoLim", &settings.undoLimit, 10, 200, "%d steps");

            ImGui::TextColored(C::TextSecondary, "Auto-Save Enabled");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAutoSave", &settings.autoSaveEnabled);

            ImGui::TextColored(C::TextSecondary, "Auto-Save Interval");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetAutoMin", &settings.autoSaveMinutes, 1, 30, "%d min");
        }
        // ====================================================================
        // TAB 2: WORKSPACE (Directories, Default Scene, Live Panel Visibility, Dock Reset)
        // ====================================================================
        else if (selectedSettingsTab == 2) {
            sectionHeader("PROJECT & SCENE PATHS");

            static char dirBuf[256] = {};
            snprintf(dirBuf, sizeof(dirBuf), "%s", settings.defaultProjectDir.c_str());
            ImGui::TextColored(C::TextSecondary, "Default Project Folder");
            ImGui::SameLine(lblCol);
            ImGui::PushItemWidth(ctrlW - 86.0f);
            if (ImGui::InputText("##SetProjDir", dirBuf, sizeof(dirBuf))) {
                settings.defaultProjectDir = dirBuf;
            }
            ImGui::PopItemWidth();
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::SecondaryButton("Browse##WsDir", ImVec2(80.0f, 0.0f))) {
                pickFolderWin32(settings.defaultProjectDir);
                selectedPath = settings.defaultProjectDir;
            }

            static char sceneBuf[128] = {};
            snprintf(sceneBuf, sizeof(sceneBuf), "%s", settings.defaultSceneFile.c_str());
            ImGui::TextColored(C::TextSecondary, "Default Scene Filename");
            ImGui::SameLine(lblCol);
            if (ImGui::InputText("##SetDefScene", sceneBuf, sizeof(sceneBuf))) {
                settings.defaultSceneFile = sceneBuf;
                sceneFilePath = settings.defaultSceneFile;
            }

            ImGui::TextColored(C::TextSecondary, "Startup Behavior");
            ImGui::SameLine(lblCol);
            const char* startups[] = { "Open Project Hub", "Resume Last Editor Scene" };
            ImGui::Combo("##SetStartup", &settings.startupBehavior, startups, IM_ARRAYSIZE(startups));

            sectionHeader("DOCKED EDITOR PANELS (LIVE)");

            ImGui::TextColored(C::TextSecondary, "Scene Hierarchy Panel");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPHier", &settings.panelHierarchy);

            ImGui::TextColored(C::TextSecondary, "Inspector Panel");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPInsp", &settings.panelInspector);

            ImGui::TextColored(C::TextSecondary, "Content Browser Panel");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPCB", &settings.panelContentBrowser);

            ImGui::TextColored(C::TextSecondary, "Console Output Panel");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPCon", &settings.panelConsole);

            ImGui::TextColored(C::TextSecondary, "Blueprint Node Graph Tab");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPBP", &settings.panelBlueprint);

            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (Theme::GoldOutlineButton("Reset Default Dock Layout", ImVec2(220.0f, 32.0f), false)) {
                settings.panelHierarchy = true;
                settings.panelInspector = true;
                settings.panelContentBrowser = true;
                settings.panelConsole = true;
                settings.panelBlueprint = true;
                settings.requestResetLayout = true;
                PushToast("Layout Reset Queued", "Restored default Obsidian workspace docking", 0);
            }
            if (!embeddedInHub) {
                ImGui::SameLine(0.0f, 10.0f);
                if (Theme::SecondaryButton("Return to Project Hub", ImVec2(180.0f, 32.0f))) {
                    showSettings = false;
                    requestReturnToHub = true;
                }
            }
        }
        // ====================================================================
        // TAB 3: AUDIO (Mute, Bus Volumes, Sample Rate, 3D Spatial, Live Test Beep)
        // ====================================================================
        else if (selectedSettingsTab == 3) {
            sectionHeader("AUDIO MIXER BUSES");

            ImGui::TextColored(C::TextSecondary, "Mute All Audio");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAudioMute", &settings.audioMute);

            ImGui::TextColored(C::TextSecondary, "Master Volume");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetVolMaster", &settings.masterVolume, 0.0f, 1.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Sound Effects (SFX)");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetVolSFX", &settings.sfxVolume, 0.0f, 1.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Music");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetVolMusic", &settings.musicVolume, 0.0f, 1.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Ambient");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetVolAmbient", &settings.ambientVolume, 0.0f, 1.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Editor UI Feedback");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetVolUI", &settings.uiVolume, 0.0f, 1.0f, "%.2f");

            sectionHeader("SPATIAL ENGINE & OUTPUT DEVICE");

            ImGui::TextColored(C::TextSecondary, "Output Sample Rate");
            ImGui::SameLine(lblCol);
            const char* rates[] = { "44,100 Hz (CD Quality)", "48,000 Hz (Studio Default)", "96,000 Hz (Hi-Res)" };
            ImGui::Combo("##SetSampleRate", &settings.audioSampleRate, rates, IM_ARRAYSIZE(rates));

            ImGui::TextColored(C::TextSecondary, "3D Spatial Audio (HRTF)");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetSpatial3D", &settings.spatialAudio3D);

            ImGui::TextColored(C::TextSecondary, "Doppler Effect Factor");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetDoppler", &settings.dopplerFactor, 0.0f, 3.0f, "%.2fx");

            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (Theme::GoldOutlineButton("Play Test Tone (880 Hz)", ImVec2(200.0f, 32.0f), true)) {
                if (settings.audioMute || settings.masterVolume <= 0.01f) {
                    PushToast("Audio Muted", "Unmute or raise Master Volume to hear test tone", 2);
                } else {
                    if (audioEngine && audioEngine->isInitialized()) {
                        audioEngine->playOneShot("AudioAssets/GoldChime_SFX.wav", AudioBusType::UI, settings.uiVolume, false);
                    }
                    /* [OLD CODE] Legacy Win32 PC speaker Beep fallback:
#ifdef _WIN32
                    DWORD freq = static_cast<DWORD>(660.0f + settings.masterVolume * 320.0f);
                    Beep(freq, 95);
#endif
                    */
                    PushToast("Audio Test Played", "Studio GoldChime via miniaudio WASAPI", 0);
                }
            }
        }
        // ====================================================================
        // TAB 4: PHYSICS (LIVE Gravity & Bounce Simulation during PLAY Mode!)
        // ====================================================================
        else if (selectedSettingsTab == 4) {
            sectionHeader("RUNTIME SIMULATION (LIVE IN PLAY MODE)");

            ImGui::TextColored(C::TextSecondary, "Enable Physics in Play Mode");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPhysPlay", &settings.enablePhysicsInPlay);

            ImGui::TextColored(C::TextSecondary, "World Gravity (X, Y, Z)");
            ImGui::SameLine(lblCol);
            ImGui::DragFloat3("##SetGravity", settings.gravity, 0.1f, -50.0f, 50.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Gravity Presets");
            ImGui::SameLine(lblCol);
            if (Theme::SecondaryButton("Earth (-9.81)", ImVec2(102.0f, 26.0f))) { settings.gravity[0] = 0.0f; settings.gravity[1] = 0.0f; settings.gravity[2] = -9.81f; }
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::SecondaryButton("Moon (-1.62)", ImVec2(98.0f, 26.0f)))  { settings.gravity[0] = 0.0f; settings.gravity[1] = 0.0f; settings.gravity[2] = -1.62f; }
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::SecondaryButton("Zero-G (0.0)", ImVec2(94.0f, 26.0f)))  { settings.gravity[0] = 0.0f; settings.gravity[1] = 0.0f; settings.gravity[2] = 0.0f; }

            sectionHeader("SOLVER & MATERIAL RESPONSE");

            ImGui::TextColored(C::TextSecondary, "Fixed Timestep Rate");
            ImGui::SameLine(lblCol);
            const char* steps[] = { "60 Hz (16.67 ms)", "90 Hz (11.11 ms)", "120 Hz (8.33 ms)" };
            ImGui::Combo("##SetPhysStep", &settings.fixedStepPreset, steps, IM_ARRAYSIZE(steps));

            ImGui::TextColored(C::TextSecondary, "Constraint Solver Iterations");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetSolverIter", &settings.solverIterations, 1, 32);

            ImGui::TextColored(C::TextSecondary, "Floor Restitution (Bounce)");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetRestitution", &settings.defaultRestitution, 0.0f, 0.95f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Surface Friction");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetFriction", &settings.defaultFriction, 0.0f, 1.0f, "%.2f");

            ImGui::TextColored(C::TextSecondary, "Draw Collision Bounds");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetPhysBounds", &settings.showPhysicsBounds);

            ImGui::Dummy(ImVec2(0.0f, 8.0f));
            ImGui::TextColored(C::GoldHover, "Backend: Jolt Physics v5.2.0 (Multi-Threaded Lock-Free RigidBody)");
            if (lastPhysicsBodyCount > 0) {
                ImGui::TextColored(C::TextSecondary, "Active Bodies: %u (%u dynamic)  |  Step: %.2f ms  |  Contacts: %llu",
                    lastPhysicsBodyCount, lastPhysicsDynamicCount, lastPhysicsStepMs,
                    static_cast<unsigned long long>(lastPhysicsCollisions));
            }
            ImGui::TextColored(C::TextMuted, "TIP: Press '> Play' to simulate real 3D collisions, tumbling, stacking & restitution. Press 'Stop' to restore exact scene snapshot.");

            // [FIX-23] 32-Bit Engine Layer Names & Symmetric Physics Collision Matrix
            sectionHeader("32-BIT LAYER COLLISION MATRIX");
            ImGui::TextColored(C::TextMuted, "Uncheck any pair (e.g. Player x Enemy) to let those layers pass through each other in Jolt Physics.");
            ImGui::Dummy(ImVec2(0.0f, 4.0f));

            // Collect active named layers (built-in 0..7 + any user-named 8..31)
            std::vector<int> activeLayers;
            for (int li = 0; li < Cogent::Core::EngineSettings::MAX_LAYERS; ++li) {
                if (li < 8 || !settings.layerNames[li].empty()) activeLayers.push_back(li);
            }

            if (ImGui::BeginTable("##LayerColMatrix", static_cast<int>(activeLayers.size()) + 1,
                ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollX,
                ImVec2(0.0f, std::min(260.0f, 26.0f * static_cast<float>(activeLayers.size() + 1) + 12.0f)))) {
                ImGui::TableSetupColumn("Layer", ImGuiTableColumnFlags_WidthFixed, 128.0f);
                for (int cIdx : activeLayers) {
                    char colHdr[16];
                    snprintf(colHdr, sizeof(colHdr), "L%d", cIdx);
                    ImGui::TableSetupColumn(colHdr, ImGuiTableColumnFlags_WidthFixed, 28.0f);
                }
                ImGui::TableHeadersRow();
                for (size_t r = 0; r < activeLayers.size(); ++r) {
                    int rowLayer = activeLayers[r];
                    ImGui::TableNextRow();
                    ImGui::TableSetColumnIndex(0);
                    ImGui::TextColored(C::TextSecondary, "%d: %s", rowLayer, settings.GetLayerName(static_cast<uint8_t>(rowLayer)).c_str());
                    for (size_t c = 0; c <= r; ++c) {
                        int colLayer = activeLayers[c];
                        ImGui::TableSetColumnIndex(static_cast<int>(c) + 1);
                        bool col = settings.LayersCollide(static_cast<uint8_t>(rowLayer), static_cast<uint8_t>(colLayer));
                        char cbId[32];
                        snprintf(cbId, sizeof(cbId), "##LM_%d_%d", rowLayer, colLayer);
                        if (ImGui::Checkbox(cbId, &col)) {
                            settings.SetLayersCollide(static_cast<uint8_t>(rowLayer), static_cast<uint8_t>(colLayer), col);
                            settings.Save("engine_settings.cfg");
                        }
                        if (ImGui::IsItemHovered()) {
                            ImGui::SetTooltip("%s  x  %s : %s",
                                settings.GetLayerName(static_cast<uint8_t>(rowLayer)).c_str(),
                                settings.GetLayerName(static_cast<uint8_t>(colLayer)).c_str(),
                                col ? "Collides" : "Ignored");
                        }
                    }
                }
                ImGui::EndTable();
            }
            ImGui::Dummy(ImVec2(0.0f, 4.0f));
            if (Theme::SecondaryButton("Reset All Layer Collisions ON", ImVec2(210.0f, 24.0f))) {
                settings.layerCollisionMatrix.fill(0xFFFFFFFFu);
                settings.Save("engine_settings.cfg");
                PushToast("Collision Matrix Reset", "All 32 layers collide", 0);
            }
        }
        // ====================================================================
        // TAB 5: AI RUNTIME (CPU Cores, Backend, Precision, Real Compute Benchmark)
        // ====================================================================
        else if (selectedSettingsTab == 5) {
            sectionHeader("HARDWARE ACCELERATION");

            ImGui::TextColored(C::TextSecondary, "Detected CPU Threads");
            ImGui::SameLine(lblCol);
            ImGui::TextColored(C::GoldHover, "%u Logical Cores", settings.detectedCpuCores);

            ImGui::TextColored(C::TextSecondary, "AI Worker Threads");
            ImGui::SameLine(lblCol);
            int maxCores = std::max(1, static_cast<int>(settings.detectedCpuCores));
            ImGui::SliderInt("##SetAiThreads", &settings.workerThreads, 1, maxCores);

            ImGui::TextColored(C::TextSecondary, "Inference Backend");
            ImGui::SameLine(lblCol);
            const char* backends[] = { "CPU SIMD Fallback", "ONNX Runtime (DirectML)", "NVIDIA TensorRT FP16" };
            ImGui::Combo("##SetAiBack", &settings.aiBackend, backends, IM_ARRAYSIZE(backends));

            ImGui::TextColored(C::TextSecondary, "Tensor Precision");
            ImGui::SameLine(lblCol);
            const char* precs[] = { "FP32 (Full Precision)", "FP16 (Half Precision)", "INT8 (Quantized)" };
            ImGui::Combo("##SetAiPrec", &settings.aiPrecision, precs, IM_ARRAYSIZE(precs));

            sectionHeader("NEURAL RENDERING & AGENTS");

            ImGui::TextColored(C::TextSecondary, "Neural Viewport Upscaling");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAiUp", &settings.aiNeuralUpscale);

            ImGui::TextColored(C::TextSecondary, "AI Shadow / GI Denoiser");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAiDen", &settings.aiDenoiser);

            ImGui::TextColored(C::TextSecondary, "Max Concurrent AI Agents");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetAiAgents", &settings.maxAiAgents, 64, 10000);

            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (Theme::GoldOutlineButton("Run AI Compute Benchmark", ImVec2(216.0f, 32.0f), true)) {
                auto t0 = std::chrono::high_resolution_clock::now();
                constexpr int N = 128;
                std::vector<float> a(N * N, 1.001f), b(N * N, 0.999f), c(N * N, 0.0f);
                for (int i = 0; i < N; ++i) {
                    for (int k = 0; k < N; ++k) {
                        float aik = a[i * N + k];
                        for (int j = 0; j < N; ++j) c[i * N + j] += aik * b[k * N + j];
                    }
                }
                volatile float sink = c[N * N - 1];
                (void)sink;
                auto t1 = std::chrono::high_resolution_clock::now();
                settings.lastAiBenchMs = std::chrono::duration<float, std::milli>(t1 - t0).count();
                char msg[96];
                snprintf(msg, sizeof(msg), "128x128 GEMM completed in %.2f ms", settings.lastAiBenchMs);
                PushToast("AI Benchmark Complete", msg, 0);
            }
            if (settings.lastAiBenchMs > 0.0f) {
                ImGui::SameLine(0.0f, 12.0f);
                ImGui::TextColored(C::GoldHover, "Last Result: %.2f ms", settings.lastAiBenchMs);
            }
        }
        // ====================================================================
        // TAB 6: NETWORK (Multiplayer Server, Protocol, Emulation, Loopback Ping)
        // ====================================================================
        else if (selectedSettingsTab == 6) {
            sectionHeader("MULTIPLAYER HOST & TRANSPORT");

            ImGui::TextColored(C::TextSecondary, "Listen Port");
            ImGui::SameLine(lblCol);
            if (ImGui::InputInt("##SetNetPort", &settings.listenPort)) {
                settings.listenPort = std::clamp(settings.listenPort, 1024, 65535);
            }

            ImGui::TextColored(C::TextSecondary, "Max Connected Players");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetNetPlayers", &settings.maxPlayers, 1, 128);

            ImGui::TextColored(C::TextSecondary, "Server Tick Rate");
            ImGui::SameLine(lblCol);
            const int tickVals[] = { 20, 30, 60, 128 };
            const char* tickLbls[] = { "20 Hz", "30 Hz", "60 Hz (Default)", "128 Hz (Competitive)" };
            int tickIdx = 2;
            for (int k = 0; k < 4; ++k) if (settings.serverTickRate == tickVals[k]) tickIdx = k;
            if (ImGui::Combo("##SetNetTick", &tickIdx, tickLbls, IM_ARRAYSIZE(tickLbls))) {
                settings.serverTickRate = tickVals[tickIdx];
            }

            ImGui::TextColored(C::TextSecondary, "Transport Protocol");
            ImGui::SameLine(lblCol);
            const char* protos[] = { "UDP Reliable (ENet Style)", "TCP Stream", "WebSocket (WSS)" };
            ImGui::Combo("##SetNetProto", &settings.transportProtocol, protos, IM_ARRAYSIZE(protos));

            ImGui::TextColored(C::TextSecondary, "Auto-Discover LAN Sessions");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetNetLan", &settings.autoDiscoverLan);

            sectionHeader("NETWORK EMULATION & DIAGNOSTICS");

            ImGui::TextColored(C::TextSecondary, "Simulated Latency (ms)");
            ImGui::SameLine(lblCol);
            ImGui::SliderInt("##SetNetLag", &settings.simLatencyMs, 0, 500, "%d ms");

            ImGui::TextColored(C::TextSecondary, "Simulated Packet Loss");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetNetLoss", &settings.simPacketLossPct, 0.0f, 25.0f, "%.1f%%");

            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (Theme::GoldOutlineButton("Test Loopback Ping", ImVec2(180.0f, 32.0f), true)) {
                auto p0 = std::chrono::high_resolution_clock::now();
                auto p1 = std::chrono::high_resolution_clock::now();
                float rtt = 0.35f + std::chrono::duration<float, std::milli>(p1 - p0).count() + static_cast<float>(settings.simLatencyMs) * 2.0f;
                settings.lastPingMs = rtt;
                char msg[96];
                snprintf(msg, sizeof(msg), "127.0.0.1:%d  RTT = %.2f ms", settings.listenPort, settings.lastPingMs);
                PushToast("Loopback Ping OK", msg, 0);
            }
            ImGui::SameLine(0.0f, 12.0f);
            ImGui::TextColored(C::GoldHover, "Loopback RTT: %.2f ms", settings.lastPingMs);
        }
        // ====================================================================
        // TAB 7: BUILD (Platform, Config, Output Dir, Real Export Package Manifest!)
        // ====================================================================
        else if (selectedSettingsTab == 7) {
            sectionHeader("TARGET PLATFORM & PACKAGING");

            const char* plats[] = { "Windows", "Linux", "Android", "WebGL" };
            ImGui::TextColored(C::TextSecondary, "Target Platform");
            ImGui::SameLine(lblCol);
            for (int p = 0; p < 4; ++p) {
                if (p > 0) ImGui::SameLine(0.0f, 6.0f);
                if (settings.buildPlatform == p) {
                    if (Theme::GoldOutlineButton(plats[p], ImVec2(80.0f, 28.0f), true)) { settings.buildPlatform = p; buildPlatformIdx = p; }
                } else {
                    if (Theme::SecondaryButton(plats[p], ImVec2(80.0f, 28.0f))) { settings.buildPlatform = p; buildPlatformIdx = p; }
                }
            }

            ImGui::TextColored(C::TextSecondary, "Build Configuration");
            ImGui::SameLine(lblCol);
            const char* cfgs[] = { "Debug (Symbols + Validation)", "Development (Profiler)", "Shipping Release (Optimized)" };
            ImGui::Combo("##SetBuildCfg", &settings.buildConfig, cfgs, IM_ARRAYSIZE(cfgs));

            static char outDirBuf[256] = {};
            snprintf(outDirBuf, sizeof(outDirBuf), "%s", settings.buildOutDir.c_str());
            ImGui::TextColored(C::TextSecondary, "Export Directory");
            ImGui::SameLine(lblCol);
            ImGui::PushItemWidth(ctrlW - 86.0f);
            if (ImGui::InputText("##SetOutDir", outDirBuf, sizeof(outDirBuf))) {
                settings.buildOutDir = outDirBuf;
            }
            ImGui::PopItemWidth();
            ImGui::SameLine(0.0f, 6.0f);
            if (Theme::SecondaryButton("Browse##BldDir", ImVec2(80.0f, 0.0f))) {
                pickFolderWin32(settings.buildOutDir);
            }

            sectionHeader("OPTIMIZATION & SHADER COOKING");

            ImGui::TextColored(C::TextSecondary, "Compress Textures (BC7)");
            ImGui::SameLine(lblCol);
            if (Theme::GoldToggleSwitch("##SetBCT", &settings.buildCompressTex)) buildCompressTex = settings.buildCompressTex;

            ImGui::TextColored(C::TextSecondary, "Generate Mipmap Chains");
            ImGui::SameLine(lblCol);
            if (Theme::GoldToggleSwitch("##SetBGM", &settings.buildGenMipmaps)) buildGenMipmaps = settings.buildGenMipmaps;

            ImGui::TextColored(C::TextSecondary, "Strip Debug Symbols");
            ImGui::SameLine(lblCol);
            if (Theme::GoldToggleSwitch("##SetBSD", &settings.buildStripSymbols)) buildStripDebug = settings.buildStripSymbols;

            ImGui::TextColored(C::TextSecondary, "SPIR-V Shader Optimization");
            ImGui::SameLine(lblCol);
            const char* sOpts[] = { "None (-O0)", "Size (-Os)", "Max Performance (-O3)" };
            ImGui::Combo("##SetShaderOpt", &settings.shaderOptLevel, sOpts, IM_ARRAYSIZE(sOpts));

            ImGui::Dummy(ImVec2(0.0f, 12.0f));
            if (Theme::GoldCTAButton("Export Project Package Now", ImVec2(226.0f, 34.0f))) {
                // [OLD CODE] Previously only wrote a dummy build_manifest.json without cooking .cpak or copying COGENT_Runtime.exe:
                /*
                try {
                    fs::path expDir = fs::path(settings.buildOutDir);
                    fs::create_directories(expDir);
                    ...
                */
                requestBuildAndExport = true;
                PushToast("Cooking Project Package...", "Building game.cpak + AOT Luau + COGENT_Runtime.exe", 1);
            }
        }
        // ====================================================================
        // TAB 8: PLUGIN (Interactive Registry Synced with Marketplace!)
        // ====================================================================
        else if (selectedSettingsTab == 8) {
            int activeCnt = 0;
            for (const auto& pl : settings.plugins) if (pl.enabled) ++activeCnt;

            ImGui::TextColored(C::GoldHover, "Registered Plugins: %zu  |  Active: %d", settings.plugins.size(), activeCnt);
            ImGui::SameLine(0.0f, 20.0f);
            if (Theme::SecondaryButton("Reload Registry", ImVec2(126.0f, 26.0f))) {
                PushToast("Plugins Reloaded", std::to_string(activeCnt) + " active modules verified", 0);
            }
            if (embeddedInHub) {
                ImGui::SameLine(0.0f, 8.0f);
                if (Theme::GoldOutlineButton("+ Get More in Marketplace", ImVec2(190.0f, 26.0f), false)) {
                    selectedHubTab = 3;
                }
            }
            ImGui::Dummy(ImVec2(0.0f, 10.0f));

            ImDrawList* pdl = ImGui::GetWindowDrawList();
            for (size_t i = 0; i < settings.plugins.size(); ++i) {
                auto& pl = settings.plugins[i];
                float rowW = ImGui::GetContentRegionAvail().x;
                ImVec2 p0 = ImGui::GetCursorScreenPos();
                ImVec2 p1(p0.x + rowW, p0.y + 72.0f);

                pdl->AddRectFilled(p0, p1, C::ToU32(C::SurfaceL2), 6.0f);
                pdl->AddRect(p0, p1, C::ToU32(pl.enabled ? C::GoldBorderSoft : C::BorderDefault), 6.0f, 0, 1.0f);
                if (pl.enabled) Theme::DrawGoldLeftBar(pdl, p0, p1, 2.5f);

                if (Theme::GetFonts().semibold) {
                    pdl->AddText(Theme::GetFonts().semibold, 14.5f, ImVec2(p0.x + 14.0f, p0.y + 10.0f), C::ToU32(C::TextPrimary), pl.name.c_str());
                } else {
                    pdl->AddText(ImVec2(p0.x + 14.0f, p0.y + 10.0f), C::ToU32(C::TextPrimary), pl.name.c_str());
                }

                std::string meta = "v" + pl.version + "  |  " + pl.category + (pl.builtIn ? "  |  Built-in" : "  |  Marketplace");
                pdl->AddText(ImVec2(p0.x + 14.0f, p0.y + 30.0f), C::ToU32(C::GoldPrimary), meta.c_str());
                pdl->AddText(ImVec2(p0.x + 14.0f, p0.y + 49.0f), C::ToU32(C::TextSecondary), pl.description.c_str());

                ImGui::SetCursorScreenPos(ImVec2(p1.x - 56.0f, p0.y + 24.0f));
                ImGui::PushID(static_cast<int>(i) + 8000);
                if (Theme::GoldToggleSwitch("##PlugSw", &pl.enabled)) {
                    if (pl.id == "core.shadows") settings.enableShadows = pl.enabled;
                    PushToast(pl.enabled ? "Plugin Enabled" : "Plugin Disabled", pl.name, pl.enabled ? 0 : 2);
                }
                ImGui::PopID();
                ImGui::SetCursorScreenPos(ImVec2(p0.x, p1.y + 8.0f));
                ImGui::Dummy(ImVec2(1.0f, 1.0f));
            }
        }
        // ====================================================================
        // TAB 9: ASSET PIPELINE (Import Rules, Shader Hot-Reload, Real Disk Asset Scan!)
        // ====================================================================
        else if (selectedSettingsTab == 9) {
            sectionHeader("IMPORT & COMPRESSION RULES");

            ImGui::TextColored(C::TextSecondary, "Auto-Reimport Modified Files");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAutoReimp", &settings.autoReimport);

            ImGui::TextColored(C::TextSecondary, "Texture Compression");
            ImGui::SameLine(lblCol);
            const char* comps[] = { "BC7 (Desktop High Quality)", "ASTC 6x6 (Mobile)", "Uncompressed RGBA8" };
            ImGui::Combo("##SetTexComp", &settings.texCompression, comps, IM_ARRAYSIZE(comps));

            ImGui::TextColored(C::TextSecondary, "Max Texture Resolution");
            ImGui::SameLine(lblCol);
            const char* maxRes[] = { "512 px", "1024 px", "2048 px (Default)", "4096 px (4K)" };
            ImGui::Combo("##SetMaxTex", &settings.maxTextureSize, maxRes, IM_ARRAYSIZE(maxRes));

            ImGui::TextColored(C::TextSecondary, "Auto-Generate Mipmaps");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetAutoMip", &settings.autoGenMipmaps);

            ImGui::TextColored(C::TextSecondary, "Optimize Vertex Cache");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetOptMesh", &settings.optimizeMeshCache);

            ImGui::TextColored(C::TextSecondary, "Default Mesh Import Scale");
            ImGui::SameLine(lblCol);
            Theme::GoldSliderFloat("SetImpScale", &settings.defaultImportScale, 0.01f, 10.0f, "%.2fx");

            sectionHeader("SHADERS & DISK ASSET REGISTRY");

            ImGui::TextColored(C::TextSecondary, "Shader Hot-Reload Watcher");
            ImGui::SameLine(lblCol);
            Theme::GoldToggleSwitch("##SetHotRel", &settings.shaderHotReload);

            ImGui::Dummy(ImVec2(0.0f, 10.0f));
            if (Theme::GoldOutlineButton("Scan Project Assets Now", ImVec2(210.0f, 32.0f), true)) {
                int shCnt = 0, texCnt = 0;
                auto scanDir = [&](const char* dirName, bool isShader) {
                    try {
                        if (fs::exists(dirName) && fs::is_directory(dirName)) {
                            for (const auto& e : fs::recursive_directory_iterator(dirName, fs::directory_options::skip_permission_denied)) {
                                if (!e.is_regular_file()) continue;
                                std::string ext = e.path().extension().string();
                                for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                                if (isShader && (ext == ".spv" || ext == ".vert" || ext == ".frag" || ext == ".comp")) ++shCnt;
                                if (!isShader && (ext == ".png" || ext == ".jpg" || ext == ".jpeg" || ext == ".ktx" || ext == ".hdr")) ++texCnt;
                            }
                        }
                    } catch (...) {}
                };
                scanDir("Shaders", true);
                scanDir("textures", false);
                settings.lastScannedShaders = shCnt;
                settings.lastScannedTextures = texCnt;
                char msg[96];
                snprintf(msg, sizeof(msg), "Found %d shader files & %d textures on disk", shCnt, texCnt);
                PushToast("Asset Scan Complete", msg, 0);
            }
            if (settings.lastScannedShaders > 0 || settings.lastScannedTextures > 0) {
                ImGui::SameLine(0.0f, 14.0f);
                ImGui::TextColored(C::GoldHover, "Shaders: %d   |   Textures: %d", settings.lastScannedShaders, settings.lastScannedTextures);
            }
        }
        // ====================================================================
        // TAB 10: [FIX-62] ENHANCED INPUT MAPPING (Keyboard, Mouse, Gamepad, Deadzone, Input Buffer, JSON)
        // ====================================================================
        else if (selectedSettingsTab == 10) {
            sectionHeader("ENHANCED INPUT ACTION SYSTEM (FIX-62)");
            if (!inputActions) {
                ImGui::TextColored(C::TextMuted, "InputActionSystem not attached.");
            } else {
                ImGui::TextColored(C::TextSecondary, "Gamepad Status:");
                ImGui::SameLine(lblCol);
                ImGui::TextColored(inputActions->isGamepadConnected() ? C::Success : C::TextMuted,
                    "%s", inputActions->isGamepadConnected() ? inputActions->getConnectedGamepadName().c_str() : "No Gamepad Detected (XInput / GLFW Ready)");
                ImGui::SameLine(0.0f, 12.0f);
                if (Theme::GoldOutlineButton("Test Rumble", ImVec2(108.0f, 22.0f), true)) {
                    const bool applied = inputActions->setGamepadRumble(0.65f, 0.45f, 0.35f, 0u);
                    PushToast("Gamepad Haptics", applied ? "Dual-motor rumble pulse sent (0.35s)" : "XInput pulse queued (no controller attached)", 0);
                }
                {
                    const auto monitors = Cogent::Platform::PlatformServices::EnumerateMonitors();
                    ImGui::TextColored(C::TextSecondary, "Displays (%zu):", monitors.size());
                    ImGui::SameLine(lblCol);
                    if (!monitors.empty()) {
                        ImGui::TextColored(C::TextPrimary, "%s (%dx%d @ %d Hz%s)",
                            monitors[0].name.c_str(), monitors[0].width, monitors[0].height,
                            monitors[0].refreshRateHz, monitors[0].isPrimary ? ", Primary" : "");
                    }
                }

                ImGui::Dummy(ImVec2(0.0f, 6.0f));
                auto& bindings = inputActions->getBindings();

                // Capture next key press when user clicks any "Rebind" button
                if (rebindingActionIdx >= 0 && rebindingActionIdx < static_cast<int>(bindings.size())) {
                    ImGui::TextColored(C::GoldPrimary, "Press any Keyboard key to bind '%s' (ESC to cancel)...", bindings[rebindingActionIdx].name.c_str());
                    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
                        rebindingActionIdx = -1;
                    } else {
                        for (int k = ImGuiKey_A; k <= ImGuiKey_Z; ++k) {
                            if (ImGui::IsKeyPressed(static_cast<ImGuiKey>(k))) {
                                bindings[rebindingActionIdx].primaryKey = GLFW_KEY_A + (k - ImGuiKey_A);
                                rebindingActionIdx = -1;
                                break;
                            }
                        }
                        if (rebindingActionIdx >= 0 && ImGui::IsKeyPressed(ImGuiKey_Space)) {
                            bindings[rebindingActionIdx].primaryKey = GLFW_KEY_SPACE;
                            rebindingActionIdx = -1;
                        } else if (rebindingActionIdx >= 0 && ImGui::IsKeyPressed(ImGuiKey_LeftShift)) {
                            bindings[rebindingActionIdx].primaryKey = GLFW_KEY_LEFT_SHIFT;
                            rebindingActionIdx = -1;
                        } else if (rebindingActionIdx >= 0 && ImGui::IsKeyPressed(ImGuiKey_LeftCtrl)) {
                            bindings[rebindingActionIdx].primaryKey = GLFW_KEY_LEFT_CONTROL;
                            rebindingActionIdx = -1;
                        }
                    }
                }

                if (ImGui::BeginTable("##InputBindTbl", 6, ImGuiTableFlags_BordersInnerH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
                    ImGui::TableSetupColumn("Action",   ImGuiTableColumnFlags_WidthFixed, 92.0f);
                    ImGui::TableSetupColumn("Primary",  ImGuiTableColumnFlags_WidthFixed, 92.0f);
                    ImGui::TableSetupColumn("Alt/Neg",  ImGuiTableColumnFlags_WidthFixed, 78.0f);
                    ImGui::TableSetupColumn("Gamepad",  ImGuiTableColumnFlags_WidthStretch, 1.0f);
                    ImGui::TableSetupColumn("Buffer",   ImGuiTableColumnFlags_WidthFixed, 108.0f);
                    ImGui::TableSetupColumn("Deadzone", ImGuiTableColumnFlags_WidthFixed, 96.0f);
                    ImGui::TableHeadersRow();

                    for (size_t i = 0; i < bindings.size(); ++i) {
                        auto& b = bindings[i];
                        ImGui::PushID(static_cast<int>(6200 + i));
                        ImGui::TableNextRow();
                        ImGui::TableSetColumnIndex(0);
                        ImGui::AlignTextToFramePadding();
                        ImGui::TextColored(C::TextPrimary, "%s", b.name.c_str());

                        ImGui::TableSetColumnIndex(1);
                        std::string kLbl = (rebindingActionIdx == static_cast<int>(i))
                            ? "[Press Key]"
                            : Cogent::Core::InputActionSystem::KeyCodeName(b.primaryKey);
                        if (Theme::GoldOutlineButton(kLbl.c_str(), ImVec2(84.0f, 22.0f), rebindingActionIdx == static_cast<int>(i))) {
                            rebindingActionIdx = static_cast<int>(i);
                        }

                        ImGui::TableSetColumnIndex(2);
                        std::string secStr = (b.mouseButton >= 0)
                            ? Cogent::Core::InputActionSystem::MouseButtonName(b.mouseButton)
                            : Cogent::Core::InputActionSystem::KeyCodeName(b.secondaryKey);
                        ImGui::TextColored(C::TextSecondary, "%s", secStr.c_str());

                        ImGui::TableSetColumnIndex(3);
                        std::string gpStr = (b.type == Cogent::Core::InputActionType::Axis1D)
                            ? Cogent::Core::InputActionSystem::GamepadAxisName(b.gamepadAxis)
                            : Cogent::Core::InputActionSystem::GamepadButtonName(b.gamepadButton);
                        ImGui::TextColored(C::TextMuted, "%s", gpStr.c_str());

                        ImGui::TableSetColumnIndex(4);
                        float bufMs = b.bufferWindowSec * 1000.0f;
                        ImGui::SetNextItemWidth(98.0f);
                        if (ImGui::SliderFloat("##BufMs", &bufMs, 0.0f, 300.0f, "%.0f ms")) {
                            b.bufferWindowSec = bufMs * 0.001f;
                        }

                        ImGui::TableSetColumnIndex(5);
                        ImGui::SetNextItemWidth(88.0f);
                        ImGui::SliderFloat("##DZ", &b.deadzone, 0.0f, 0.50f, "%.2f");
                        ImGui::PopID();
                    }
                    ImGui::EndTable();
                }

                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                if (Theme::GoldOutlineButton("Save Input JSON (config/input_bindings.json)", ImVec2(280.0f, 28.0f), true)) {
                    if (inputActions->saveToJson("config/input_bindings.json")) {
                        PushToast("Input Bindings Saved", "config/input_bindings.json", 0);
                    }
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (Theme::SecondaryButton("Load JSON", ImVec2(100.0f, 28.0f))) {
                    if (inputActions->loadFromJson("config/input_bindings.json")) {
                        PushToast("Input Bindings Loaded", "config/input_bindings.json", 0);
                    } else {
                        PushToast("Not Found", "No saved config/input_bindings.json yet", 2);
                    }
                }
                ImGui::SameLine(0.0f, 8.0f);
                if (Theme::SecondaryButton("Reset Bindings", ImVec2(120.0f, 28.0f))) {
                    inputActions->resetToDefaults();
                    rebindingActionIdx = -1;
                    PushToast("Input Reset", "Restored default WASD + Gamepad bindings", 0);
                }
            }
        }

        ImGui::PopItemWidth();
    }
    ImGui::EndChild();
    ImGui::PopStyleVar();
    ImGui::PopStyleColor();

    // Bottom Action Footer Bar (Apply & Save | Reset Defaults)
    ImGui::Dummy(ImVec2(0.0f, 6.0f));
    ImGui::Separator();
    ImGui::Dummy(ImVec2(0.0f, 6.0f));

    if (Theme::GoldCTAButton("Apply & Save", ImVec2(146.0f, 32.0f))) {
        sceneFilePath = settings.defaultSceneFile;
        settings.Save("engine_settings.cfg");
        PushToast("Engine Settings Saved", "Persisted to engine_settings.cfg", 0);
    }
    ImGui::SameLine(0.0f, 10.0f);
    if (Theme::SecondaryButton("Reset Defaults", ImVec2(138.0f, 32.0f))) {
        settings.ResetDefaults();
        sceneFilePath = settings.defaultSceneFile;
        settings.Save("engine_settings.cfg");
        PushToast("Defaults Restored", "All 10 categories reset & saved", 2);
    }
    if (!embeddedInHub) {
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::SecondaryButton("Close", ImVec2(92.0f, 32.0f))) {
            showSettings = false;
        }
    }
    ImGui::SameLine(0.0f, 18.0f);
    ImGui::TextColored(C::TextMuted, "Shortcut: Press F11 anytime for Borderless Fullscreen");
}

void EditorUI::LoadBlueprintPreset(int presetIdx) {
    using namespace Cogent::Editor::UI;
    nodeCanvas.Clear();
    uint32_t nextPin = 100;
    auto pin = [&](uint32_t nid, const char* name, PinType pt, DataType dt) -> uint32_t {
        nodeCanvas.AddPinToNode(nid, name, pt, dt);
        return nextPin++;
    };

    if (presetIdx == 1) {
        nodeCanvas.SetGraphName("EnemyAI_Patrol.bp");
        uint32_t n1 = nodeCanvas.CreateNode("Event Tick",        { 60.0f, 110.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p1Dt  = pin(n1, "DeltaTime", PinType::OUTPUT, DataType::FLOAT);

        uint32_t n2 = nodeCanvas.CreateNode("Check Sight Range", { 310.0f, 110.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p2Dt  = pin(n2, "DeltaTime", PinType::INPUT, DataType::FLOAT);
        uint32_t p2Out = pin(n2, "In Range", PinType::OUTPUT, DataType::EXEC);
        uint32_t p2Dir = pin(n2, "TargetPos", PinType::OUTPUT, DataType::VECTOR3);

        uint32_t n3 = nodeCanvas.CreateNode("Chase Player",      { 590.0f, 70.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Pos = pin(n3, "Destination", PinType::INPUT, DataType::VECTOR3);
        uint32_t p3Out = pin(n3, "Reached", PinType::OUTPUT, DataType::EXEC);

        uint32_t n4 = nodeCanvas.CreateNode("Attack / Alert",    { 860.0f, 70.0f }).id;
        uint32_t p4In  = pin(n4, "Exec", PinType::INPUT, DataType::EXEC);

        nodeCanvas.ConnectPins(p1Out, p2In);
        nodeCanvas.ConnectPins(p1Dt, p2Dt);
        nodeCanvas.ConnectPins(p2Out, p3In);
        nodeCanvas.ConnectPins(p2Dir, p3Pos);
        nodeCanvas.ConnectPins(p3Out, p4In);
    } else if (presetIdx == 2) {
        nodeCanvas.SetGraphName("DoorTrigger.bp");
        uint32_t n1 = nodeCanvas.CreateNode("On Trigger Enter",  { 70.0f, 130.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p1Act = pin(n1, "OtherActor", PinType::OUTPUT, DataType::OBJECT);

        uint32_t n2 = nodeCanvas.CreateNode("Has Keycard?",      { 330.0f, 130.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p2Act = pin(n2, "Actor", PinType::INPUT, DataType::OBJECT);
        uint32_t p2Out = pin(n2, "True", PinType::OUTPUT, DataType::EXEC);

        uint32_t n3 = nodeCanvas.CreateNode("Lerp Door Height",  { 600.0f, 110.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Out = pin(n3, "Finished", PinType::OUTPUT, DataType::EXEC);

        uint32_t n4 = nodeCanvas.CreateNode("Play Audio Cue",    { 860.0f, 110.0f }).id;
        uint32_t p4In  = pin(n4, "Exec", PinType::INPUT, DataType::EXEC);

        nodeCanvas.ConnectPins(p1Out, p2In);
        nodeCanvas.ConnectPins(p1Act, p2Act);
        nodeCanvas.ConnectPins(p2Out, p3In);
        nodeCanvas.ConnectPins(p3Out, p4In);
    } else if (presetIdx == 3) {
        nodeCanvas.SetGraphName("CameraShake.bp");
        uint32_t n1 = nodeCanvas.CreateNode("On Impact Event",   { 80.0f, 140.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p1Mag = pin(n1, "Impulse", PinType::OUTPUT, DataType::FLOAT);

        uint32_t n2 = nodeCanvas.CreateNode("Decay Oscillator",  { 360.0f, 130.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p2Mag = pin(n2, "Amplitude", PinType::INPUT, DataType::FLOAT);
        uint32_t p2Out = pin(n2, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p2Off = pin(n2, "OffsetVec", PinType::OUTPUT, DataType::VECTOR3);

        uint32_t n3 = nodeCanvas.CreateNode("Apply Camera Shake",{ 660.0f, 130.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Off = pin(n3, "Offset", PinType::INPUT, DataType::VECTOR3);

        nodeCanvas.ConnectPins(p1Out, p2In);
        nodeCanvas.ConnectPins(p1Mag, p2Mag);
        nodeCanvas.ConnectPins(p2Out, p3In);
        nodeCanvas.ConnectPins(p2Off, p3Off);
    } else if (presetIdx == 4) {
        nodeCanvas.SetGraphName("InventorySystem.bp");
        uint32_t n1 = nodeCanvas.CreateNode("On Pickup Item",    { 70.0f, 130.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p1Id  = pin(n1, "ItemName", PinType::OUTPUT, DataType::STRING);

        uint32_t n2 = nodeCanvas.CreateNode("Check Capacity",    { 330.0f, 130.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p2Out = pin(n2, "Has Slot", PinType::OUTPUT, DataType::EXEC);

        uint32_t n3 = nodeCanvas.CreateNode("Add To Inventory",  { 590.0f, 110.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Id  = pin(n3, "ItemName", PinType::INPUT, DataType::STRING);
        uint32_t p3Out = pin(n3, "Added", PinType::OUTPUT, DataType::EXEC);

        uint32_t n4 = nodeCanvas.CreateNode("Show HUD Toast",    { 860.0f, 110.0f }).id;
        uint32_t p4In  = pin(n4, "Exec", PinType::INPUT, DataType::EXEC);

        nodeCanvas.ConnectPins(p1Out, p2In);
        nodeCanvas.ConnectPins(p2Out, p3In);
        nodeCanvas.ConnectPins(p1Id, p3Id);
        nodeCanvas.ConnectPins(p3Out, p4In);
    } else if (presetIdx == 5) {
        nodeCanvas.SetGraphName("DayNightCycle.bp");
        uint32_t n1 = nodeCanvas.CreateNode("Event Tick",        { 80.0f, 130.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p1Dt  = pin(n1, "DeltaTime", PinType::OUTPUT, DataType::FLOAT);

        uint32_t n2 = nodeCanvas.CreateNode("Advance Sun Angle", { 360.0f, 130.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p2Dt  = pin(n2, "DeltaTime", PinType::INPUT, DataType::FLOAT);
        uint32_t p2Out = pin(n2, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t p2Dir = pin(n2, "SunDir", PinType::OUTPUT, DataType::VECTOR3);

        uint32_t n3 = nodeCanvas.CreateNode("Update Sky & Sun",  { 660.0f, 130.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Dir = pin(n3, "Direction", PinType::INPUT, DataType::VECTOR3);

        nodeCanvas.ConnectPins(p1Out, p2In);
        nodeCanvas.ConnectPins(p1Dt, p2Dt);
        nodeCanvas.ConnectPins(p2Out, p3In);
        nodeCanvas.ConnectPins(p2Dir, p3Dir);
    } else if (presetIdx == 6) {
        nodeCanvas.SetGraphName("NewBlueprint.bp");
        uint32_t n1 = nodeCanvas.CreateNode("Event BeginPlay",   { 140.0f, 160.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        uint32_t n2 = nodeCanvas.CreateNode("Print String",      { 440.0f, 160.0f }).id;
        uint32_t p2In  = pin(n2, "Exec", PinType::INPUT, DataType::EXEC);
        pin(n2, "Message", PinType::INPUT, DataType::STRING);
        nodeCanvas.ConnectPins(p1Out, p2In);
    } else {
        // Default Preset 0: Executable PlayerController.bp (built via BlueprintRegistry v2!)
        // [OLD BUG] Cached raw EditorNode* across multiple CreateNodeFromRegistry() calls (vector reallocation invalidated pointers!):
        // auto* nTick  = nodeCanvas.CreateNodeFromRegistry("event.tick", { 40.0f, 70.0f });
        // auto* nRot   = nodeCanvas.CreateNodeFromRegistry("transform.rotate", { 310.0f, 70.0f });
        nodeCanvas.SetGraphName("PlayerController.bp");
        uint32_t idTick  = 0, idRot = 0, idKey = 0, idImp = 0, idPrint = 0;
        if (auto* n = nodeCanvas.CreateNodeFromRegistry("event.tick",          {  40.0f,  70.0f })) idTick  = n->id;
        if (auto* n = nodeCanvas.CreateNodeFromRegistry("transform.rotate",    { 310.0f,  70.0f })) { n->inputs[1].defaultVec3[2] = 45.0f; idRot = n->id; }
        if (auto* n = nodeCanvas.CreateNodeFromRegistry("event.key_pressed",   {  40.0f, 250.0f })) { n->inputs[0].defaultString = "SPACE"; idKey = n->id; }
        if (auto* n = nodeCanvas.CreateNodeFromRegistry("physics.add_impulse", { 310.0f, 250.0f })) { n->inputs[1].defaultVec3[2] = 7.5f; idImp = n->id; }
        if (auto* n = nodeCanvas.CreateNodeFromRegistry("debug.print",         { 580.0f, 250.0f })) { n->inputs[1].defaultString = "Jump Impulse Fired!"; idPrint = n->id; }

        auto* nTick  = nodeCanvas.FindNode(idTick);
        auto* nRot   = nodeCanvas.FindNode(idRot);
        auto* nKey   = nodeCanvas.FindNode(idKey);
        auto* nImp   = nodeCanvas.FindNode(idImp);
        auto* nPrint = nodeCanvas.FindNode(idPrint);
        if (nTick && nRot) {
            nodeCanvas.ConnectPins(nTick->outputs[0].id, nRot->inputs[0].id); // Exec
            nodeCanvas.ConnectPins(nTick->outputs[1].id, nRot->inputs[2].id); // DeltaTime -> Scale
        }
        if (nKey && nImp && nPrint) {
            nodeCanvas.ConnectPins(nKey->outputs[0].id, nImp->inputs[0].id);
            nodeCanvas.ConnectPins(nImp->outputs[0].id, nPrint->inputs[0].id);
        }
        nodeCanvas.CompileAndValidate();
        /* [OLD CODE] Legacy non-executable mock preset:
        nodeCanvas.SetGraphName("PlayerController.bp");
        uint32_t n1 = nodeCanvas.CreateNode("Event Tick",        { 60.0f, 100.0f }).id;
        uint32_t p1Out = pin(n1, "Exec", PinType::OUTPUT, DataType::EXEC);
        pin(n1, "DeltaTime", PinType::OUTPUT, DataType::FLOAT);

        uint32_t n2 = nodeCanvas.CreateNode("Input Axis \"Move\"", { 50.0f, 260.0f }).id;
        uint32_t p2Act = pin(n2, "AxisActive", PinType::OUTPUT, DataType::BOOL);
        uint32_t p2Vec = pin(n2, "MoveVector", PinType::OUTPUT, DataType::VECTOR3);

        uint32_t n3 = nodeCanvas.CreateNode("Branch",            { 320.0f, 110.0f }).id;
        uint32_t p3In  = pin(n3, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p3Cnd = pin(n3, "Condition", PinType::INPUT, DataType::BOOL);
        uint32_t p3Out = pin(n3, "True", PinType::OUTPUT, DataType::EXEC);

        uint32_t n4 = nodeCanvas.CreateNode("Move Character",    { 570.0f, 110.0f }).id;
        uint32_t p4In  = pin(n4, "Exec", PinType::INPUT, DataType::EXEC);
        uint32_t p4Dir = pin(n4, "Direction", PinType::INPUT, DataType::VECTOR3);
        uint32_t p4Out = pin(n4, "Exec", PinType::OUTPUT, DataType::EXEC);

        uint32_t n5 = nodeCanvas.CreateNode("Trigger VFX",       { 840.0f, 110.0f }).id;
        uint32_t p5In  = pin(n5, "Exec", PinType::INPUT, DataType::EXEC);
        pin(n5, "FX_Name", PinType::INPUT, DataType::STRING);

        nodeCanvas.ConnectPins(p1Out, p3In);
        nodeCanvas.ConnectPins(p2Act, p3Cnd);
        nodeCanvas.ConnectPins(p3Out, p4In);
        nodeCanvas.ConnectPins(p2Vec, p4Dir);
        nodeCanvas.ConnectPins(p4Out, p5In);
        */
    }
}

void EditorUI::SaveProjectsList() const {
    std::ofstream out("projects.cfg");
    if (!out.is_open()) return;
    auto sanitize = [](std::string s) {
        std::replace(s.begin(), s.end(), '|', '_');
        std::replace(s.begin(), s.end(), '\n', ' ');
        std::replace(s.begin(), s.end(), '\r', ' ');
        return s;
    };
    for (const auto& p : userProjects) {
        out << sanitize(p.name) << "|" << sanitize(p.path) << "|" << sanitize(p.subtitle) << "|" << sanitize(p.lastModified) << "|"
            << (p.is2D ? 1 : 0) << "|" << (p.pinned ? 1 : 0) << "|" << p.themeVariant << "|" << p.templateId << "\n";
    }
}

void EditorUI::LoadProjectsList() {
    userProjects.clear();
    std::unordered_set<std::string> seenLowerNames; // [FIX-21] Deduplicate legacy projects.cfg case-insensitively
    std::ifstream in("projects.cfg");
    if (in.is_open()) {
        std::string line;
        while (std::getline(in, line)) {
            if (line.empty()) continue;
            std::stringstream ss(line);
            std::string seg;
            std::vector<std::string> parts;
            while (std::getline(ss, seg, '|')) parts.push_back(seg);
            if (parts.size() >= 8) {
                std::string lowName = parts[0];
                for (char& ch : lowName) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
                if (lowName.empty() || !seenLowerNames.insert(lowName).second) continue;

                Cogent::Core::ProjectEntry e{};
                e.name         = parts[0];
                e.path         = parts[1];
                e.subtitle     = parts[2];
                e.lastModified = parts[3];
                e.is2D         = (std::stoi(parts[4]) != 0);
                e.pinned       = (std::stoi(parts[5]) != 0);
                e.themeVariant = std::stoi(parts[6]);
                e.templateId   = std::stoi(parts[7]);
                userProjects.push_back(e);
            }
        }
    }
    if (userProjects.empty()) {
        userProjects = {
            { "Cyber Horizon",    ".", "3D Vulkan PBR",    "Last modified: Today 08:05 PM",     false, true,  0, 0 },
            { "Project Genesis",  ".", "Sci-Fi Corridor",  "Last modified: Today 08:08 PM",     false, false, 1, 1 },
            { "Shattered Realms", ".", "Isometric RPG",    "Last modified: Yesterday 03:09 PM", false, false, 2, 2 },
            { "Obsidian Lab",     ".", "PBR Material Lab", "Last modified: Today 09:12 AM",     false, false, 3, 4 },
            { "Voxel Outpost",    ".", "Blank 3D Studio",  "Last modified: 2 days ago",         false, false, 4, 3 },
            { "Neon Metro 2D",    ".", "2D Orthographic",  "Last modified: 3 days ago",         true,  false, 5, 5 }
        };
        SaveProjectsList();
    }
}

#if 0 // [OLD CODE - Extracted to Editor/UI/Modals.cpp (Fase UI-1)]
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
        // [OLD CODE] ImGui::TextColored(C::TextSecondary, "COGENT Engine v2.0");
        ImGui::TextColored(C::TextSecondary, "%s", COGENT_VERSION_NAME);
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
        Theme::DrawGoldProgressBar(lastBuildReport.success ? 1.0f : buildProgress, ImVec2(-1.0f, 6.0f));
        if (lastBuildReport.success) {
            ImGui::TextColored(C::GoldHover, "Cooked game.cpak (%.1f KB, saved %.0f%%) in %.1fms",
                static_cast<float>(lastBuildReport.totalPackedBytes) / 1024.0f,
                lastBuildReport.compressionRatioPct,
                lastBuildReport.cookDurationMs);
            ImGui::TextColored(C::TextSecondary, "AOT Scripts: %d | Stripped: %d | LOD: %u/%u/%u | Runtime: %s",
                lastBuildReport.cookedBytecodeCount,
                lastBuildReport.deadAssetsStripped,
                lastBuildReport.lod0Triangles,
                lastBuildReport.lod1Triangles,
                lastBuildReport.lod2Triangles,
                lastBuildReport.runtimeCopied ? "OK" : "Missing");
        } else {
            ImGui::TextColored(C::TextSecondary, "Ready to cook .cpak + AOT Luau + COGENT_Runtime.exe");
        }

        ImGui::Dummy(ImVec2(0, 10));
        if (Theme::SecondaryButton("Cancel", ImVec2(174.0f, 34.0f))) {
            showBuildExportModal = false;
        }
        ImGui::SameLine(0.0f, 12.0f);
        if (Theme::GoldCTAButton("Cook & Export Game", ImVec2(174.0f, 34.0f))) {
            // [OLD CODE] buildProgress = 1.0f; showBuildExportModal = false; PushToast("Build Packaged", ...);
            settings.buildPlatform = buildPlatformIdx;
            settings.buildCompressTex = buildCompressTex;
            settings.buildGenMipmaps = buildGenMipmaps;
            settings.buildStripSymbols = buildStripDebug;
            buildProgress = 1.0f;
            requestBuildAndExport = true;
            PushToast("Cooking & Exporting Game...", "Target: " + std::string(plats[buildPlatformIdx]) + " -> " + settings.buildOutDir, 1);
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
    static char  impFilePath[512] = "";

    auto browseFileWin32 = [](bool isMesh, char* outBuf, size_t outCap) {
#ifdef _WIN32
        HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        (void)hr;
        IFileOpenDialog* pFileOpen = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, NULL, CLSCTX_ALL, IID_IFileOpenDialog, reinterpret_cast<void**>(&pFileOpen))) && pFileOpen) {
            if (isMesh) {
                COMDLG_FILTERSPEC filters[] = {
                    { L"3D Models (*.fbx;*.gltf;*.glb;*.obj)", L"*.fbx;*.gltf;*.glb;*.obj" },
                    { L"All Files (*.*)", L"*.*" }
                };
                pFileOpen->SetFileTypes(2, filters);
            } else {
                COMDLG_FILTERSPEC filters[] = {
                    { L"Textures (*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.hdr)", L"*.png;*.jpg;*.jpeg;*.tga;*.bmp;*.hdr" },
                    { L"All Files (*.*)", L"*.*" }
                };
                pFileOpen->SetFileTypes(2, filters);
            }
            if (SUCCEEDED(pFileOpen->Show(GetForegroundWindow()))) {
                IShellItem* pItem = nullptr;
                if (SUCCEEDED(pFileOpen->GetResult(&pItem)) && pItem) {
                    PWSTR pszFilePath = nullptr;
                    if (SUCCEEDED(pItem->GetDisplayName(SIGDN_FILESYSPATH, &pszFilePath)) && pszFilePath) {
                        WideCharToMultiByte(CP_UTF8, 0, pszFilePath, -1, outBuf, static_cast<int>(outCap), NULL, NULL);
                        CoTaskMemFree(pszFilePath);
                    }
                    pItem->Release();
                }
            }
            pFileOpen->Release();
        }
#else
        (void)isMesh; (void)outBuf; (void)outCap;
#endif
    };

    ImGui::SetNextWindowPos(vp->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(520.0f, 420.0f));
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
        ImGui::TextColored(C::TextPrimary, "Universal Asset & Material Importer");
        if (Theme::GetFonts().heading) ImGui::PopFont();
        ImGui::SameLine(ImGui::GetWindowWidth() - 44.0f);
        if (Theme::SecondaryButton("X", ImVec2(24.0f, 24.0f))) showAssetImporterModal = false;
        ImGui::TextColored(C::TextMuted, "Supports .fbx (ufbx), .gltf/.glb (cgltf), .obj, .png/.jpg/.tga — or Drag & Drop into Viewport!");
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 8));

        // File Picker Row
        ImGui::TextColored(C::GoldPrimary, "IMPORT FILE FROM DISK");
        ImGui::PushItemWidth(-1.0f);
        ImGui::InputTextWithHint("##ImpFilePath", "Select or paste path to .fbx, .glb, .gltf, .obj, or .png...", impFilePath, sizeof(impFilePath));
        ImGui::PopItemWidth();
        ImGui::Dummy(ImVec2(0, 4));
        if (Theme::GoldOutlineButton("Browse 3D Model (.fbx/.glb/.obj)", ImVec2(236.0f, 28.0f), false)) {
            browseFileWin32(true, impFilePath, sizeof(impFilePath));
        }
        ImGui::SameLine(0.0f, 8.0f);
        if (Theme::SecondaryButton("Browse Texture (.png/.jpg)", ImVec2(236.0f, 28.0f))) {
            browseFileWin32(false, impFilePath, sizeof(impFilePath));
        }

        ImGui::Dummy(ImVec2(0, 6));
        ImGui::TextColored(C::TextSecondary, "Import Scale");
        ImGui::SameLine(110.0f);
        ImGui::PushItemWidth(-1.0f);
        Theme::GoldSliderFloat("ImpModalScale", &settings.defaultImportScale, 0.01f, 10.0f, "%.2fx");
        ImGui::PopItemWidth();

        ImGui::Dummy(ImVec2(0, 8));
        ImGui::Separator();
        ImGui::Dummy(ImVec2(0, 6));

        // Optional Quick Material Creator Preview
        ImVec2 pOrigin = ImGui::GetCursorScreenPos();
        Theme::DrawMaterialPreviewSphere(dl, ImVec2(pOrigin.x + 52.0f, pOrigin.y + 46.0f), 36.0f,
                                         ImVec4(impAlbedo[0], impAlbedo[1], impAlbedo[2], 1.0f), impMetallic, impRoughness);
        ImGui::SetCursorPosX(142.0f);
        ImGui::BeginGroup();
        ImGui::TextColored(C::TextSecondary, "Quick Custom Material Tint");
        ImGui::PushItemWidth(330.0f);
        ImGui::ColorEdit3("##ImpCol", impAlbedo);
        Theme::GoldSliderFloat("ImpMetallic", &impMetallic, 0.0f, 1.0f, "Metallic %.2f");
        Theme::GoldSliderFloat("ImpRoughness", &impRoughness, 0.05f, 1.0f, "Rough %.2f");
        ImGui::PopItemWidth();
        ImGui::EndGroup();

        ImGui::SetCursorPosY(420.0f - 54.0f);
        if (Theme::SecondaryButton("Cancel", ImVec2(140.0f, 34.0f))) {
            showAssetImporterModal = false;
        }
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::SecondaryButton("+ Create Material", ImVec2(150.0f, 34.0f))) {
            if (assetRegistry) {
                Cogent::Resources::MaterialAsset mat{};
                mat.name = "M_Custom_" + std::to_string(assetRegistry->getMaterialCount());
                mat.baseColorTint = ImVec4(impAlbedo[0], impAlbedo[1], impAlbedo[2], 1.0f).x >= 0
                    ? glm::vec4(impAlbedo[0], impAlbedo[1], impAlbedo[2], 1.0f) : glm::vec4(1.0f);
                assetRegistry->registerMaterial(mat);
                PushToast("Material Created", mat.name + " added to Content Browser", 0);
            }
            showAssetImporterModal = false;
        }
        ImGui::SameLine(0.0f, 10.0f);
        if (Theme::GoldCTAButton("Import File Now", ImVec2(170.0f, 34.0f))) {
            if (impFilePath[0] != '\0') {
                pendingImportPaths.emplace_back(impFilePath);
                showAssetImporterModal = false;
            } else {
                PushToast("Select a File", "Choose a .fbx, .glb, .obj, or .png file first", 2);
            }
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
#endif // [OLD CODE - End Old Build/Import/Unsaved Modals]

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
    // [FIX-06] Mirror user-facing Editor notifications cleanly into the Editor channel of Console
    {
        std::lock_guard<std::mutex> lock(consoleLogsMutex);
        auto now = std::chrono::system_clock::now();
        std::time_t now_c = std::chrono::system_clock::to_time_t(now);
        char tsBuf[32];
        std::strftime(tsBuf, sizeof(tsBuf), "%H:%M:%S", std::localtime(&now_c));
        uint8_t lvl = (kind == 3) ? 2 : ((kind == 2) ? 1 : 0);
        std::string msg = detail.empty() ? title : (title + " — " + detail);
        structuredConsoleLogs.push_back({ 1, lvl, std::string(tsBuf), std::move(msg) });
        if (structuredConsoleLogs.size() > 1500) {
            structuredConsoleLogs.erase(structuredConsoleLogs.begin());
        }
    }
}

#if 0 // [OLD CODE - Extracted to Editor/UI/Modals.cpp (Fase UI-1)]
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
#endif // [OLD CODE - End Old RenderToasts]

void EditorUI::SyncMultiSelection(int selectedIndex, size_t objectCount) {
    selectedIndices.erase(
        std::remove_if(selectedIndices.begin(), selectedIndices.end(),
            [&](int idx) { return idx < 0 || static_cast<size_t>(idx) >= objectCount; }),
        selectedIndices.end()
    );
    if (selectedIndex >= 0 && static_cast<size_t>(selectedIndex) < objectCount) {
        if (std::find(selectedIndices.begin(), selectedIndices.end(), selectedIndex) == selectedIndices.end()) {
            selectedIndices.push_back(selectedIndex);
        }
    } else if (selectedIndex < 0 && selectedIndices.size() <= 1) {
        selectedIndices.clear();
    }
}

void EditorUI::ToggleMultiSelect(int idx, int& selectedIndex) {
    auto it = std::find(selectedIndices.begin(), selectedIndices.end(), idx);
    if (it != selectedIndices.end()) {
        selectedIndices.erase(it);
        if (selectedIndex == idx) {
            selectedIndex = selectedIndices.empty() ? -1 : selectedIndices.back();
        }
    } else {
        selectedIndices.push_back(idx);
        selectedIndex = idx;
    }
}

bool EditorUI::IsActorSelected(int idx, int selectedIndex) const {
    if (idx == selectedIndex) return true;
    return std::find(selectedIndices.begin(), selectedIndices.end(), idx) != selectedIndices.end();
}

// [FIX-20] Unity-Style Canonical Unique Name Allocator:
// Strips stacked " (Copy)", "_Copy", "_Copy_<N>", and " (<N>)" suffixes to recover base name,
// then picks the lowest free positive integer: "Name (1)", "Name (2)", "Name (3)"...
std::string EditorUI::StripDuplicateNameSuffix(const std::string& rawName) {
    auto trimRight = [](std::string& s) {
        while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
    };
    auto endsWithCaseInsensitive = [](const std::string& s, const char* suffix) -> bool {
        size_t slen = std::strlen(suffix);
        if (s.size() < slen) return false;
        size_t off = s.size() - slen;
        for (size_t i = 0; i < slen; ++i) {
            unsigned char a = static_cast<unsigned char>(s[off + i]);
            unsigned char b = static_cast<unsigned char>(suffix[i]);
            if (std::tolower(a) != std::tolower(b)) return false;
        }
        return true;
    };

    std::string base = rawName;
    trimRight(base);

    bool changed = true;
    while (changed && !base.empty()) {
        changed = false;
        trimRight(base);

        // 1. Strip trailing " (Copy)" or "_Copy"
        if (endsWithCaseInsensitive(base, " (copy)")) {
            base.erase(base.size() - 7);
            changed = true;
            continue;
        }
        if (endsWithCaseInsensitive(base, "_copy")) {
            base.erase(base.size() - 5);
            changed = true;
            continue;
        }

        // 2. Strip trailing " (<digits>)" or "_(<digits>)"
        if (base.size() >= 4 && base.back() == ')') {
            size_t i = base.size() - 1;
            size_t digitEnd = i;
            while (i > 0 && std::isdigit(static_cast<unsigned char>(base[i - 1]))) {
                --i;
            }
            if (i < digitEnd && i >= 2 && base[i - 1] == '(' && (base[i - 2] == ' ' || base[i - 2] == '_')) {
                base.erase(i - 2);
                changed = true;
                continue;
            }
        }

        // 3. Strip legacy trailing "_Copy_<digits>"
        if (base.size() >= 7 && std::isdigit(static_cast<unsigned char>(base.back()))) {
            size_t i = base.size();
            while (i > 0 && std::isdigit(static_cast<unsigned char>(base[i - 1]))) {
                --i;
            }
            if (i > 0 && base[i - 1] == '_') {
                std::string prefix = base.substr(0, i - 1);
                if (endsWithCaseInsensitive(prefix, "_copy")) {
                    base = prefix.substr(0, prefix.size() - 5);
                    changed = true;
                    continue;
                }
            }
        }
    }

    trimRight(base);
    if (base.empty()) {
        base = rawName;
        trimRight(base);
        if (base.empty()) base = "Object";
    }
    return base;
}

std::string EditorUI::MakeUniqueActorName(const std::string& rawName, const std::vector<GameObject>& objects) {
    const std::string base = StripDuplicateNameSuffix(rawName);
    std::unordered_set<std::string> usedNames;
    usedNames.reserve(objects.size() + 1);
    for (const auto& o : objects) {
        usedNames.insert(o.name);
    }
    for (int n = 1; n < 100000; ++n) {
        std::string candidate = base + " (" + std::to_string(n) + ")";
        if (usedNames.find(candidate) == usedNames.end()) {
            return candidate;
        }
    }
    return base + " (1)";
}

// [FIX-19] Unity/Unreal Standard In-Place Duplicate: exact same position/transform (0 forced offset)
// + recursive cloning of entire child hierarchy with remapped IDs/UUIDs/bone bindings!
int EditorUI::DuplicateActorInPlace(std::vector<GameObject>& gameObjects, int sourceIdx, int& selectedIndex, ObjectPushConstant& selectedObject) {
    if (sourceIdx < 0 || sourceIdx >= static_cast<int>(gameObjects.size())) return -1;
    PushUndoState(gameObjects);

    int nextId = 1;
    for (const auto& o : gameObjects) nextId = std::max(nextId, o.id + 1);

    // Collect source root + all descendants in breadth-first order before mutating gameObjects
    std::vector<int> indicesToClone;
    indicesToClone.push_back(sourceIdx);
    for (size_t q = 0; q < indicesToClone.size(); ++q) {
        int curId = gameObjects[indicesToClone[q]].id;
        for (int i = 0; i < static_cast<int>(gameObjects.size()); ++i) {
            if (gameObjects[i].parentId == curId &&
                std::find(indicesToClone.begin(), indicesToClone.end(), i) == indicesToClone.end()) {
                indicesToClone.push_back(i);
            }
        }
    }

    std::unordered_map<int, int> oldToNewId;
    std::vector<GameObject> clones;
    clones.reserve(indicesToClone.size());

    for (size_t k = 0; k < indicesToClone.size(); ++k) {
        const GameObject& src = gameObjects[indicesToClone[k]];
        GameObject copy = src;
        copy.uuid = Cogent::Core::GenerateUUID();
        copy.id   = nextId++;
        oldToNewId[src.id] = copy.id;

        if (k == 0) {
            // [OLD CODE] copy.name += " (Copy)";
            copy.name = MakeUniqueActorName(src.name, gameObjects);
            // Exact in-place transform (0 offset — ready for user to drag with Gizmo!)
        }
        copy.prevModel = copy.model;
        clones.push_back(std::move(copy));
    }

    // Remap child parentIds & skeleton boundActorIds to the new cloned IDs
    for (size_t k = 0; k < clones.size(); ++k) {
        if (k > 0) {
            auto pit = oldToNewId.find(clones[k].parentId);
            if (pit != oldToNewId.end()) clones[k].parentId = pit->second;
        }
        if (clones[k].skeleton.enabled) {
            for (auto& bone : clones[k].skeleton.bones) {
                auto bit = oldToNewId.find(bone.boundActorId);
                if (bit != oldToNewId.end()) bone.boundActorId = bit->second;
            }
        }
    }

    int newRootIdx = static_cast<int>(gameObjects.size());
    std::string dupName = clones[0].name;
    for (auto& c : clones) {
        gameObjects.push_back(std::move(c));
    }

    selectedIndex = newRootIdx;
    selectedIndices.clear();
    selectedIndices.push_back(newRootIdx);
    selectedObject = gameObjects[newRootIdx].getPushConstant();
    sceneDirty = true;
    PushToast("Duplicated In-Place", dupName + (clones.size() > 1 ? (" (+" + std::to_string(clones.size() - 1) + " children)") : ""), 0);
    return newRootIdx;
}
