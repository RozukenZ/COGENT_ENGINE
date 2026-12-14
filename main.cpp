#include <iostream>
#include <stdexcept>
#include "Engine/CogentEngine.hpp"
#include "Core/Logger.hpp"
#include "Core/RuntimePaths.hpp"
#include <cstdio>

#ifdef _WIN32
// #pragma comment(linker, "/SUBSYSTEM:windows /ENTRY:mainCRTStartup")
#include <windows.h>
#endif

#include <cstring>

int main(int argc, char** argv) {
    bool startInEditor = false;
    bool stressTest5k = false;
    bool stressTestPhys = false;
    bool testBlueprint = false;
    bool stressTestLuau = false;
    bool testAnimation = false;
    bool testAudio = false;
    bool stressTestVFX = false;
    bool testCollab = false;
    bool testBuild = false;
    bool testLearn = false;
    bool testLights = false;
    bool testRT = false;
    bool testSurface = false;
    bool testTerrain = false;
    bool testWind = false;
    bool testWater = false;
    bool testSkeleton = false;
    bool stressAI = false;
    bool testNAI = false;
    bool testUI = false;
    bool testPhysics = false;
    bool wantsCliConsole = false;
    std::vector<std::string> initialImports;
    for (int i = 1; i < argc; ++i) {
        if (std::strncmp(argv[i], "--test", 6) == 0 ||
            std::strncmp(argv[i], "--stress", 8) == 0 ||
            std::strcmp(argv[i], "--console") == 0) {
            wantsCliConsole = true;
        }
        if (std::strcmp(argv[i], "--editor") == 0) {
            startInEditor = true;
        } else if (std::strcmp(argv[i], "--stress5k") == 0) {
            startInEditor = true;
            stressTest5k = true;
        } else if (std::strcmp(argv[i], "--stressphys") == 0) {
            startInEditor = true;
            stressTestPhys = true;
        } else if (std::strcmp(argv[i], "--testbp") == 0) {
            startInEditor = true;
            testBlueprint = true;
        } else if (std::strcmp(argv[i], "--stressluau") == 0) {
            startInEditor = true;
            stressTestLuau = true;
        } else if (std::strcmp(argv[i], "--testanim") == 0) {
            startInEditor = true;
            testAnimation = true;
        } else if (std::strcmp(argv[i], "--testaudio") == 0) {
            startInEditor = true;
            testAudio = true;
        } else if (std::strcmp(argv[i], "--stressvfx") == 0) {
            startInEditor = true;
            stressTestVFX = true;
        } else if (std::strcmp(argv[i], "--testcollab") == 0) {
            startInEditor = true;
            testCollab = true;
        } else if (std::strcmp(argv[i], "--testbuild") == 0) {
            startInEditor = true;
            testBuild = true;
        } else if (std::strcmp(argv[i], "--testlearn") == 0) {
            startInEditor = true;
            testLearn = true;
        } else if (std::strcmp(argv[i], "--testlights") == 0) {
            startInEditor = true;
            testLights = true;
        } else if (std::strcmp(argv[i], "--testrt") == 0) {
            startInEditor = true;
            testRT = true;
        } else if (std::strcmp(argv[i], "--testsurface") == 0) {
            startInEditor = true;
            testSurface = true;
        } else if (std::strcmp(argv[i], "--testterrain") == 0) {
            startInEditor = true;
            testTerrain = true;
        } else if (std::strcmp(argv[i], "--testwind") == 0) {
            startInEditor = true;
            testWind = true;
        } else if (std::strcmp(argv[i], "--testwater") == 0) {
            startInEditor = true;
            testWater = true;
        } else if (std::strcmp(argv[i], "--testskeleton") == 0) {
            startInEditor = true;
            testSkeleton = true;
        } else if (std::strcmp(argv[i], "--stressai") == 0 || std::strcmp(argv[i], "--testai") == 0) {
            startInEditor = true;
            stressAI = true;
        } else if (std::strcmp(argv[i], "--testnai") == 0) {
            startInEditor = true;
            testNAI = true;
        } else if (std::strcmp(argv[i], "--testui") == 0) {
            startInEditor = true;
            testUI = true;
        } else if (std::strcmp(argv[i], "--testphysics") == 0) {
            startInEditor = true;
            testPhysics = true;
        } else if (std::strcmp(argv[i], "--import") == 0 && i + 1 < argc) {
            startInEditor = true;
            initialImports.push_back(argv[++i]);
        }
    }

    // [FIX-54] Conditional Parent Console Attach:
    // Normal GUI double-click spawns ZERO terminal window (/SUBSYSTEM:WINDOWS),
    // while CLI invocations (--test*, --stress*, --console) cleanly print to the caller's terminal!
#ifdef _WIN32
    if (wantsCliConsole) {
        if (AttachConsole(ATTACH_PARENT_PROCESS)) {
            FILE* fOut = nullptr;
            FILE* fErr = nullptr;
            freopen_s(&fOut, "CONOUT$", "w", stdout);
            freopen_s(&fErr, "CONOUT$", "w", stderr);
            std::ios::sync_with_stdio(true);
        }
    }
#endif

    // [FIX-54] Initialize Managed Runtime Directories (dump/, temp/, cache/, logs/)
    auto& rPaths = Cogent::Core::RuntimePaths::Get();
    rPaths.Init();
    const size_t cleanedTemp = rPaths.CleanupTempOnStartup();
    rPaths.RotateLogs(10);

    // 1. Init Logging into logs/cogent_latest.log
    // [OLD CODE] LOG_INIT("cogent_log.txt");
    LOG_INIT(rPaths.GetLatestLogPath());
    LOG_INFO("COGENT ENGINE STARTED");
    LOG_INFO("Runtime Paths Ready: logs=" + rPaths.GetLogsDir().string() +
             " | dump=" + rPaths.GetDumpDir().string() +
             " | cache=" + rPaths.GetMeshCacheDir().string() +
             " | temp=" + rPaths.GetTempDir().string() +
             " (cleaned " + std::to_string(cleanedTemp) + " stale temp items)");
    LOG_INFO("Bootstrapping System...");
    
    // Initialize GLFW before CogentEngine (which creates Vulkan Instance)
    if (!glfwInit()) {
        LOG_ERROR("FATAL: Failed to initialize GLFW in main!");
        return EXIT_FAILURE;
    }

    try {
        LOG_INFO("Creating CogentEngine instance...");
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain, testWind);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain, testWind, testWater);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain, testWind, testWater, testSkeleton);
        // [OLD CODE] CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain, testWind, testWater, testSkeleton, stressAI);
        CogentEngine* app = new CogentEngine(startInEditor, stressTest5k, initialImports, stressTestPhys, testBlueprint, stressTestLuau, testAnimation, testAudio, stressTestVFX, testCollab, testBuild, testLearn, testLights, testRT, testSurface, testTerrain, testWind, testWater, testSkeleton, stressAI, testNAI);
        if (testUI) app->enableUIStressTest();
        if (testPhysics) app->enablePhysicsFix58Test();
        LOG_INFO("CogentEngine instance created. Running app...");
        app->run();
        delete app;
    } catch (const std::exception& e) {
        LOG_ERROR("FATAL ERROR: " + std::string(e.what()));
#ifdef _WIN32
        MessageBoxA(nullptr, e.what(), "COGENT ENGINE - FATAL ERROR", MB_OK | MB_ICONERROR);
#else
        std::cerr << e.what() << std::endl;
#endif
        return EXIT_FAILURE;
    }

    LOG_INFO("COGENT ENGINE SHUTDOWN GRACEFULLY");
    return EXIT_SUCCESS;
}