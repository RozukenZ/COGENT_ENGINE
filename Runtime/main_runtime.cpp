#include "CogentRuntime.hpp"
#include "../Core/Logger.hpp"
#include "../Core/Version.hpp"
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

int main(int argc, char** argv) {
    std::string pakPath = "game.cpak";
    float benchSec = 0.0f;
    bool uncapped = false;

    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--bench") == 0 && i + 1 < argc) {
            benchSec = static_cast<float>(std::atof(argv[++i]));
        } else if (std::strcmp(argv[i], "--uncapped") == 0) {
            uncapped = true;
        } else if (argv[i][0] != '-') {
            pakPath = argv[i];
        }
    }

    LOG_INIT("cogent_runtime_log.txt");
    // [OLD CODE] LOG_INFO("COGENT STANDALONE RUNTIME v3.0 STARTED (Zero-Editor Shipping Mode)");
    LOG_INFO(std::string("COGENT STANDALONE RUNTIME ") + COGENT_VERSION_TAG + " STARTED (Zero-Editor Shipping Mode)");

    if (!glfwInit()) {
        LOG_ERROR("COGENT_Runtime: Failed to initialize GLFW.");
        return EXIT_FAILURE;
    }

    try {
        Cogent::Runtime::CogentRuntime runtime(pakPath, benchSec, uncapped);
        runtime.run();
    } catch (const std::exception& e) {
        LOG_ERROR(std::string("COGENT_Runtime FATAL: ") + e.what());
        glfwTerminate();
        return EXIT_FAILURE;
    }

    glfwTerminate();
    LOG_INFO("COGENT STANDALONE RUNTIME SHUTDOWN GRACEFULLY");
    return EXIT_SUCCESS;
}
