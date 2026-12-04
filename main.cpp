#include <iostream>
#include <stdexcept>
#include "Engine/CogentEngine.hpp"
#include "Core/Logger.hpp"

#ifdef _WIN32
// #pragma comment(linker, "/SUBSYSTEM:windows /ENTRY:mainCRTStartup")
#include <windows.h>
#endif

#include <cstring>

int main(int argc, char** argv) {
    bool startInEditor = false;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--editor") == 0) {
            startInEditor = true;
        }
    }

    // 1. Init Logging
    // Use relative path to build directory or where executable runs
    LOG_INIT("cogent_log.txt");
    LOG_INFO("COGENT ENGINE STARTED");
    LOG_INFO("Bootstrapping System...");

    LOG_INFO("Bootstrapping System...");
    
    // Initialize GLFW before CogentEngine (which creates Vulkan Instance)
    if (!glfwInit()) {
        LOG_ERROR("FATAL: Failed to initialize GLFW in main!");
        return EXIT_FAILURE;
    }

    try {
        LOG_INFO("Creating CogentEngine instance...");
        CogentEngine* app = new CogentEngine(startInEditor);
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