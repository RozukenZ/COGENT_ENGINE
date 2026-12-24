cmake_minimum_required(VERSION 3.20)
project(COGENT_Engine)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Fix MSVC warnings and mismatched runtimes
if(MSVC)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
endif()

# Generate embedded shaders
execute_process(
    COMMAND python embed_shaders.py
    WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
)

# 1. Vulkan & Libraries
find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)

# [CI/CD PORTABLE] Setup External & Vendor Dependencies:
#   1. Uses local Vendor/ and D:/SDK/... automatically if present (0s overhead on local workstation!)
#   2. Automatically falls back to pinned CMake FetchContent (JoltPhysics v5.2.0, Luau 0.749,
#      GLFW 3.4, GLM 1.0.1, tinyobjloader v2.0.0rc13) on clean GitHub Actions runners or any new PC!
include(FetchContent)
option(COGENT_FORCE_FETCH_DEPS "Ignore local Vendor/JoltPhysics, Vendor/luau, and D:/SDK paths and fetch via FetchContent" OFF)

# [PHASE 4] Real Physics Engine — Jolt Physics v5.2.0 (MIT, Lock-Free Multi-Threaded)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
if(NOT COGENT_FORCE_FETCH_DEPS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/JoltPhysics/Build/CMakeLists.txt")
    message(STATUS "COGENT Vendor: Using local JoltPhysics at Vendor/JoltPhysics/Build")
    add_subdirectory(Vendor/JoltPhysics/Build)
else()
    message(STATUS "COGENT Vendor: Local JoltPhysics not found — fetching JoltPhysics v5.2.0 via FetchContent")
    FetchContent_Declare(
        JoltPhysics
        GIT_REPOSITORY https://github.com/jrouwe/JoltPhysics.git
        GIT_TAG        v5.2.0
        GIT_SHALLOW    TRUE
        SOURCE_SUBDIR  Build
    )
    FetchContent_MakeAvailable(JoltPhysics)
endif()

# [PHASE 6] High-Performance Scripting Engine — Luau 0.749 (MIT, Sandboxed Bytecode VM)
set(LUAU_BUILD_CLI OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_WEB OFF CACHE BOOL "" FORCE)
set(LUAU_WERROR OFF CACHE BOOL "" FORCE)
set(LUAU_STATIC_CRT OFF CACHE BOOL "" FORCE)
set(LUAU_EXTERN_C OFF CACHE BOOL "" FORCE)
set(LUAU_BUILD_SHARED OFF CACHE BOOL "" FORCE)
if(NOT COGENT_FORCE_FETCH_DEPS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/luau/CMakeLists.txt")
    message(STATUS "COGENT Vendor: Using local Luau at Vendor/luau")
    add_subdirectory(Vendor/luau)
else()
    message(STATUS "COGENT Vendor: Local Luau not found — fetching Luau 0.749 via FetchContent")
    FetchContent_Declare(
        luau
        GIT_REPOSITORY https://github.com/luau-lang/luau.git
        GIT_TAG        0.749
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(luau)
endif()

set(GLFW_INCLUDE_DIR    "D:/SDK/GLFW/glfw-3.4.bin.WIN64/include"    CACHE PATH "GLFW include dir")
set(GLFW_LIBRARY_DIR    "D:/SDK/GLFW/glfw-3.4.bin.WIN64/lib-vc2022" CACHE PATH "GLFW library dir")
set(TINYOBJ_INCLUDE_DIR "D:/SDK/tinyobjloader"                      CACHE PATH "tinyobjloader include dir")
set(GLM_INCLUDE_DIR     "D:/SDK/GLM"                                CACHE PATH "GLM include dir")

if(NOT COGENT_FORCE_FETCH_DEPS AND EXISTS "${GLFW_INCLUDE_DIR}/GLFW/glfw3.h" AND EXISTS "${GLFW_LIBRARY_DIR}/glfw3.lib")
    set(COGENT_GLFW_LIB "${GLFW_LIBRARY_DIR}/glfw3.lib")
    message(STATUS "COGENT SDK: Using local GLFW at ${GLFW_INCLUDE_DIR}")
else()
    message(STATUS "COGENT SDK: Local GLFW not found — fetching GLFW 3.4 via FetchContent")
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG        3.4
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(glfw)
    set(GLFW_INCLUDE_DIR "${glfw_SOURCE_DIR}/include")
    set(COGENT_GLFW_LIB  glfw)
endif()

if(NOT COGENT_FORCE_FETCH_DEPS AND EXISTS "${GLM_INCLUDE_DIR}/glm/glm.hpp")
    message(STATUS "COGENT SDK: Using local GLM at ${GLM_INCLUDE_DIR}")
else()
    message(STATUS "COGENT SDK: Local GLM not found — fetching GLM 1.0.1 via FetchContent")
    set(GLM_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        glm
        GIT_REPOSITORY https://github.com/g-truc/glm.git
        GIT_TAG        1.0.1
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(glm)
    set(GLM_INCLUDE_DIR "${glm_SOURCE_DIR}")
endif()

if(NOT COGENT_FORCE_FETCH_DEPS AND EXISTS "${TINYOBJ_INCLUDE_DIR}/tiny_obj_loader.h")
    message(STATUS "COGENT SDK: Using local tinyobjloader at ${TINYOBJ_INCLUDE_DIR}")
else()
    message(STATUS "COGENT SDK: Local tinyobjloader not found — fetching tinyobjloader v2.0.0rc13 via FetchContent")
    set(TINYOBJLOADER_BUILD_TEST_LOADER OFF CACHE BOOL "" FORCE)
    set(TINYOBJLOADER_BUILD_OBJ_STICHER OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        tinyobjloader
        GIT_REPOSITORY https://github.com/tinyobjloader/tinyobjloader.git
        GIT_TAG        v2.0.0rc13
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(tinyobjloader)
    set(TINYOBJ_INCLUDE_DIR "${tinyobjloader_SOURCE_DIR}")
endif()

# 2. DEFINISIKAN SUMBER KODE (Source Files)
# Kita harus sebutkan path lengkapnya sekarang
set(SOURCE_FILES
    ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/EmbeddedShaders.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/GBuffer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RenderPipeline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RenderPipeline.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/LightingPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/LightingPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ModelPreviewPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ModelPreviewPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VolumetricFogPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VolumetricFogPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/HiZOcclusionPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/HiZOcclusionPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RadianceCascadesPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RadianceCascadesPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ReSTIRPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ReSTIRPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/SDFGIPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/SDFGIPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Sprite2DPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Sprite2DPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2D.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2DPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2DPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Model.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Texture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/AssetRegistry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/AssetImporter.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/GltfCpuLoader.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/GltfCpuLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BlendLoader.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BlendLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BinaryAssetFormat.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BinaryAssetFormat.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx/ufbx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Streaming/Streamer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Types.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualCamera.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualCamera.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/InputActionSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/InputActionSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Platform/PlatformServices.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Platform/PlatformServices.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/ObjectPool.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CVarSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CVarSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Localization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Localization.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/HashedString.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualFileSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualFileSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/PrefabSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/PrefabSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/Tilemap2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/Tilemap2D.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Version.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CPakArchive.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CPakArchive.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/DeltaPatcher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/DeltaPatcher.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Optimization/PlayAutoOptimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Optimization/PlayAutoOptimizer.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/BuildCooker.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/BuildCooker.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VulkanUtils.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Camera.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Logger.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Memory/MemoryManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_draw.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_demo.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_impl_glfw.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_impl_vulkan.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_tables.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui/imgui_widgets.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/EditorUI.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/Tools/AutoPositioning.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/UIContext.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ThemeComponents.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/HubScreen.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/TopBarAndToolbar.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/Modals.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ViewportView.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/HierarchyPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/InspectorPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ContentBrowserPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ConsolePanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/CommandPalette.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/DockingSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/PropertyInspector.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NodeCanvas.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NodeGraphPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/BlueprintRegistry.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ScriptEditorPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ScriptEditorPanel.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/TimelineMixerPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/StudioPanels.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/SkeletonImportDock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/SkeletonImportDock.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AvatarMappingScene.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AvatarMappingScene.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/EditModelScene.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/EditModelScene.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AeroWaterDock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AeroWaterDock.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NavMeshDock.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NavMeshDock.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimStateMachineScene.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimStateMachineScene.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimBehaviorSyncScene.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimBehaviorSyncScene.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ShaderStudioPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ShaderStudioPanel.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ViewportUIRenderer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/ViewportUIRenderer.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ShaderStyleConfig.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/CustomShaderLibrary.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/CustomShaderLibrary.cpp
    # [OLD CODE - Unified in Fase UI-3 TimelineMixerPanel.cpp / StudioPanels.cpp]
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimationPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AnimationPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AudioPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AudioPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/VFXPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/VFXPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/CollabPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/CollabPanel.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/LearnShowcasePanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/LearnShowcasePanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/TerrainPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/TerrainPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/WindPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/WindPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/WaterPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/WaterPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/SkeletonPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/SkeletonPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AIPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/AIPanel.hpp
    # ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NAIPanel.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Editor/UI/NAIPanel.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Network/CollabProtocol.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Network/CollabSession.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Network/CollabSession.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer/RelayServer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer/RelayServer.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VFX/VFXSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VFX/VFXSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/AnimationClip.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/AnimationClip.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/SkeletonSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/SkeletonSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/IKSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/IKSolver.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/GeodesicVoxelBinder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/GeodesicVoxelBinder.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/FCurveEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/FCurveEditor.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/NLASystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/WorldPartition.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/WorldPartition.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/SaveGameManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/SaveGameManager.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/NavGrid.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/NavGrid.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AdvancedNav.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AdvancedNav.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AINavSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AINavSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/ML/NeuralNet.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/ML/NeuralNet.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Runtime/NAIRuntime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Runtime/NAIRuntime.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/NAIManager.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/GOAPPlanner.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/UtilityAI.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/EQSQuery.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/BehaviorTree.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Audio/AudioEngine.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Audio/AudioEngine.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/BlueprintRuntime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/BlueprintRuntime.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/BlueprintToLuau.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/BlueprintToLuau.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/Luau/LuauRuntime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scripting/Luau/LuauRuntime.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ImGuizmo/ImGuizmo.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/PrimitiveMesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/PrimitiveMesh.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SmartSurfaceStitcher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SmartSurfaceStitcher.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TerrainGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TerrainGenerator.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshSimplifier.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshSimplifier.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SplineSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SplineSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/WFCGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/WFCGenerator.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MarchingCubes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MarchingCubes.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TreeGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TreeGenerator.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/VoronoiFracture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/VoronoiFracture.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshEditor.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/PhysicsWorld.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/PhysicsWorld.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Physics2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Physics2D.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/XPBDSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/XPBDSolver.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/FluidSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/FluidSolver.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/VehicleController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/VehicleController.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/CharacterController3D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/CharacterController3D.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/GameplayAbilitySystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/GameplayAbilitySystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/RPGSystems.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/RPGSystems.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WindSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WindSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WaterSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WaterSystem.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/RayTracer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/BVHBuilder.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/BVHBuilder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/PathTracerPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/PathTracerPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Engine/CogentEngine.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/GraphicsDevice.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/Swapchain.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/DescriptorManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/PipelineCache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Diagnostics/GpuProfiler.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Diagnostics/GpuBreadcrumbs.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/ShaderSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Graph/RenderGraph.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/HDRPipeline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/DeferredLightingPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/ReflectionPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/ReflectionPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/SVGFDenoiser.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ShadowPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting/LightCulling.cpp

    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ScreenSpaceShadows.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/SSAO.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/TAAPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Visibility/VisibilitySystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/InstanceBuffer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ANSR/ANSRPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/PostProcess/AutoExposurePass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VulkanUtils.cpp
)

# 3. Create Executable
add_executable(${PROJECT_NAME} ${SOURCE_FILES})
if(MSVC)
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Engine/CogentEngine.cpp PROPERTIES COMPILE_OPTIONS "/bigobj")
endif()

# 4. INCLUDE DIRECTORIES (Agar #include tidak error)
# Ini trik agar kamu tetap bisa nulis #include "GBuffer.hpp" tanpa nulis folder-nya
target_include_directories(${PROJECT_NAME} PRIVATE 
    ${Vulkan_INCLUDE_DIRS} 
    "${GLFW_INCLUDE_DIR}"
    "${TINYOBJ_INCLUDE_DIR}"
    "${GLM_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Graph"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VFX"
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/imgui"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ImGuizmo"
    "${CMAKE_CURRENT_SOURCE_DIR}/Editor"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene"
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry
    "${CMAKE_CURRENT_SOURCE_DIR}/RayTracing"
    "${CMAKE_CURRENT_SOURCE_DIR}/Physics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Gameplay"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scripting"
    "${CMAKE_CURRENT_SOURCE_DIR}/Animation"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI"
    "${CMAKE_CURRENT_SOURCE_DIR}/Audio"
    "${CMAKE_CURRENT_SOURCE_DIR}/Network"
    "${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer"
    "${CMAKE_CURRENT_SOURCE_DIR}/Optimization"
    "${CMAKE_CURRENT_SOURCE_DIR}/Tools"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/miniaudio"
    "${CMAKE_CURRENT_SOURCE_DIR}/Engine"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/VMA"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/cgltf"
)

# [OLD CODE] target_link_libraries(${PROJECT_NAME} PRIVATE Vulkan::Vulkan "${GLFW_LIBRARY_DIR}/glfw3.lib")
# [OLD CODE] target_link_libraries(${PROJECT_NAME} PRIVATE Vulkan::Vulkan "${GLFW_LIBRARY_DIR}/glfw3.lib" Jolt)
# [OLD CODE] target_link_libraries(${PROJECT_NAME} PRIVATE 
#     Vulkan::Vulkan 
#     "${GLFW_LIBRARY_DIR}/glfw3.lib"
#     Jolt
#     Luau.Compiler
#     Luau.VM
# )
target_link_libraries(${PROJECT_NAME} PRIVATE 
    Vulkan::Vulkan 
    ${COGENT_GLFW_LIB}
    Jolt
    Luau.Compiler
    Luau.VM
    $<$<BOOL:${WIN32}>:ws2_32>
)

# [FIX-54] No-Terminal GUI Launch on Windows (/SUBSYSTEM:WINDOWS + /ENTRY:mainCRTStartup)
# Double-clicking COGENT_Engine.exe launches cleanly with 0 black console window,
# while CLI flags (--test*, --stress*, --console) attach cleanly to the parent terminal!
if(MSVC)
    set_target_properties(${PROJECT_NAME} PROPERTIES WIN32_EXECUTABLE TRUE)
    target_link_options(${PROJECT_NAME} PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
endif()

# [PHASE 10] Standalone Lightweight Internet Collaboration Relay Server (< 200 KB)
add_executable(CogentRelayServer
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer/main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer/RelayServer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer/RelayServer.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Network/CollabProtocol.hpp
)
target_include_directories(CogentRelayServer PRIVATE
    "${GLM_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Network"
    "${CMAKE_CURRENT_SOURCE_DIR}/Tools/CogentRelayServer"
)
target_link_libraries(CogentRelayServer PRIVATE
    Threads::Threads
    $<$<BOOL:${WIN32}>:ws2_32>
)

# [PHASE 11] Standalone Shipping Game Runtime (Zero ImGui, Zero EditorUI, Zero Luau.Compiler!)
set(RUNTIME_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/Runtime/main_runtime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Runtime/CogentRuntime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Runtime/CogentRuntime.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CPakArchive.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CPakArchive.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/DeltaPatcher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/DeltaPatcher.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Platform/PlatformServices.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Platform/PlatformServices.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Localization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Localization.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/EmbeddedShaders.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VulkanUtils.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/GraphicsDevice.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/DescriptorManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/PipelineCache.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/ShaderSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/GBuffer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RenderPipeline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/HDRPipeline.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/DeferredLightingPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/ReflectionPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/ReflectionPass.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/RayTracing/SVGFDenoiser.hpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ShadowPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting/LightCulling.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/ScreenSpaceShadows.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/SSAO.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/TAAPass.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Visibility/VisibilitySystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/InstanceBuffer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VFX/VFXSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Model.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/Texture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/AssetRegistry.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/PrimitiveMesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SmartSurfaceStitcher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TerrainGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/WFCGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MarchingCubes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TreeGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/VoronoiFracture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/Tilemap2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/PhysicsWorld.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Physics2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/XPBDSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/FluidSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/VehicleController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/CharacterController3D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/GameplayAbilitySystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/RPGSystems.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WindSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WaterSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/AnimationClip.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/SkeletonSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/IKSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/GeodesicVoxelBinder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/FCurveEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/WorldPartition.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/SaveGameManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BinaryAssetFormat.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/GltfCpuLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BlendLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx/ufbx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/cgltf/cgltf_impl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/NavGrid.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AdvancedNav.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AINavSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/ML/NeuralNet.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Runtime/NAIRuntime.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Audio/AudioEngine.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Optimization/PlayAutoOptimizer.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Optimization/PlayAutoOptimizer.hpp
)
add_executable(COGENT_Runtime ${RUNTIME_SOURCES})
target_compile_definitions(COGENT_Runtime PRIVATE COGENT_RUNTIME_ONLY=1)
target_include_directories(COGENT_Runtime PRIVATE
    ${Vulkan_INCLUDE_DIRS}
    "${GLFW_INCLUDE_DIR}"
    "${TINYOBJ_INCLUDE_DIR}"
    "${GLM_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer/VFX"
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene"
    "${CMAKE_CURRENT_SOURCE_DIR}/Geometry"
    "${CMAKE_CURRENT_SOURCE_DIR}/Physics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Gameplay"
    "${CMAKE_CURRENT_SOURCE_DIR}/Animation"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI"
    "${CMAKE_CURRENT_SOURCE_DIR}/Audio"
    "${CMAKE_CURRENT_SOURCE_DIR}/Optimization"
    "${CMAKE_CURRENT_SOURCE_DIR}/Runtime"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/miniaudio"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/VMA"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/cgltf"
)
target_link_libraries(COGENT_Runtime PRIVATE
    Vulkan::Vulkan
    ${COGENT_GLFW_LIB}
    Jolt
    Luau.VM
)

add_executable(test_glfw test_glfw.cpp)
target_link_libraries(test_glfw PRIVATE Vulkan::Vulkan ${COGENT_GLFW_LIB})
target_include_directories(test_glfw PRIVATE "${GLFW_INCLUDE_DIR}")

add_executable(test_cts test_cts.cpp)
target_include_directories(test_cts PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_cts PRIVATE Threads::Threads)

add_executable(test_res test_res.cpp 
    Resources/Texture.cpp 
    Resources/Streaming/Streamer.cpp
    Core/Logger.hpp)
target_include_directories(test_res PRIVATE 
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/VMA"
    "${GLM_INCLUDE_DIR}"
    "${TINYOBJ_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Geometry"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene"
    ${Vulkan_INCLUDE_DIRS}
)
target_link_libraries(test_res PRIVATE Threads::Threads Vulkan::Vulkan)

add_executable(test_visibility test_visibility.cpp 
    Renderer/Visibility/VisibilitySystem.cpp
    Core/Logger.hpp)
target_include_directories(test_visibility PRIVATE 
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${GLM_INCLUDE_DIR}"
    ${Vulkan_INCLUDE_DIRS}
)
target_link_libraries(test_visibility PRIVATE Threads::Threads)

add_executable(test_ai test_ai.cpp Core/Logger.hpp)
target_include_directories(test_ai PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_ai PRIVATE Threads::Threads)

add_executable(test_performance test_performance.cpp Core/Diagnostics/FramePacer.cpp)
target_include_directories(test_performance PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_performance PRIVATE Threads::Threads)

add_executable(test_raytracing test_raytracing.cpp RayTracing/BVHBuilder.cpp)
target_include_directories(test_raytracing PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${GLM_INCLUDE_DIR}" ${Vulkan_INCLUDE_DIRS})
target_link_libraries(test_raytracing PRIVATE Threads::Threads Vulkan::Vulkan)

add_executable(test_nai_runtime test_nai_runtime.cpp AI/Runtime/NAIRuntime.cpp)
target_include_directories(test_nai_runtime PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_nai_runtime PRIVATE Threads::Threads)

add_executable(test_framegen test_framegen.cpp Renderer/NFG/NFGPass.cpp AI/Runtime/NAIRuntime.cpp Core/Diagnostics/FramePacer.cpp)
target_include_directories(test_framegen PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_framegen PRIVATE Threads::Threads)

add_executable(test_nvs test_nvs.cpp Scripting/NVS/NVSCompiler.cpp Scripting/NVS/NVSVM.cpp)
target_include_directories(test_nvs PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_nvs PRIVATE Threads::Threads)

add_executable(test_telemetry test_telemetry.cpp Core/Diagnostics/TelemetrySystem.cpp)
target_include_directories(test_telemetry PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_telemetry PRIVATE Threads::Threads)

add_executable(test_analyzer test_analyzer.cpp Core/Diagnostics/NXCompare.cpp Core/Diagnostics/TelemetrySystem.cpp)
target_include_directories(test_analyzer PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_analyzer PRIVATE Threads::Threads)

add_executable(test_has test_has.cpp Core/Diagnostics/HAS.cpp)
target_include_directories(test_has PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
target_link_libraries(test_has PRIVATE Threads::Threads)

# ============================================================================
# [FIX-69 / CI-CD] CTest Automated Unit & Feature Test Suite (23 Suites)
# ============================================================================
enable_testing()
add_executable(cogent_test_suite
    ${CMAKE_CURRENT_SOURCE_DIR}/tests/cogent_test_suite.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/EmbeddedShaders.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualFileSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CPakArchive.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Tools/DeltaPatcher.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/CVarSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Localization.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/InputActionSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Platform/PlatformServices.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/VirtualCamera.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BinaryAssetFormat.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/GltfCpuLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Resources/BlendLoader.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx/ufbx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/Vendor/cgltf/cgltf_impl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/PrimitiveMesh.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshSimplifier.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/SplineSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/WFCGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MarchingCubes.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/TreeGenerator.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/VoronoiFracture.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Geometry/MeshEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/RayTracing/BVHBuilder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics/GraphicsDevice.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Graph/RenderGraph.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/CustomShaderLibrary.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Lighting2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/AnimationClip.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/SkeletonSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/IKSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/GeodesicVoxelBinder.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Animation/FCurveEditor.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/WorldPartition.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/SaveGameManager.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/PhysicsWorld.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/Physics2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/XPBDSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/FluidSolver.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/VehicleController.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/CharacterController3D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/GameplayAbilitySystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Gameplay/RPGSystems.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WindSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Physics/WaterSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/PrefabSystem.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/Scene/Tilemap2D.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/AI/Navigation/AdvancedNav.cpp
)
target_include_directories(cogent_test_suite PRIVATE
    ${Vulkan_INCLUDE_DIRS}
    "${GLFW_INCLUDE_DIR}"
    "${TINYOBJ_INCLUDE_DIR}"
    "${GLM_INCLUDE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core"
    "${CMAKE_CURRENT_SOURCE_DIR}/Core/Graphics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer"
    "${CMAKE_CURRENT_SOURCE_DIR}/Renderer/Graph"
    "${CMAKE_CURRENT_SOURCE_DIR}/Resources"
    "${CMAKE_CURRENT_SOURCE_DIR}/Scene"
    "${CMAKE_CURRENT_SOURCE_DIR}/Geometry"
    "${CMAKE_CURRENT_SOURCE_DIR}/RayTracing"
    "${CMAKE_CURRENT_SOURCE_DIR}/Physics"
    "${CMAKE_CURRENT_SOURCE_DIR}/Gameplay"
    "${CMAKE_CURRENT_SOURCE_DIR}/Animation"
    "${CMAKE_CURRENT_SOURCE_DIR}/AI"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/VMA"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/ufbx"
    "${CMAKE_CURRENT_SOURCE_DIR}/Vendor/cgltf"
)
target_link_libraries(cogent_test_suite PRIVATE
    Vulkan::Vulkan
    ${COGENT_GLFW_LIB}
    Jolt
    Threads::Threads
)
add_test(NAME Cogent_Unit_Tests    COMMAND cogent_test_suite --suite=unit)
add_test(NAME Cogent_Feature_Tests COMMAND cogent_test_suite --suite=feature)


