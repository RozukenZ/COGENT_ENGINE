#pragma once
#include <iostream>
#include <fstream>
#include <string>
#include <mutex>
#include <chrono>
#include <ctime>
#include <vector>
#include <functional>
#include <sstream>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
#endif

namespace Cogent::Core {

    enum class LogLevel {
        INFO,
        WARN,
        ERR, // ERROR is defined in Windows.h
        FATAL
    };

    // [FIX-06] Separate Game/Script, Editor, and low-level Engine/System logs (Unity-style Console)
    enum class LogChannel : uint8_t {
        Game   = 0, // Luau print(), Blueprint Print, gameplay & script runtime errors
        Editor = 1, // User actions: Import, Save/Load, Bake, Create Asset
        System = 2  // Low-level Vulkan/GBuffer/Shader/Startup engine logs
    };

    struct StructuredLogEvent {
        LogChannel  channel = LogChannel::System;
        LogLevel    level   = LogLevel::INFO;
        std::string timestamp;
        std::string message;
    };

    class Logger {
    public:
        static Logger& Get() {
            static Logger instance;
            return instance;
        }

        void Init(const std::string& filename) {
            std::lock_guard<std::mutex> lock(_mutex);
            _logFile.open(filename, std::ios::out | std::ios::trunc);
            if (!_logFile.is_open()) {
                std::cerr << "Failed to open log file: " << filename << std::endl;
            }
            // Install Crash Handler
            #ifdef _WIN32
            SetUnhandledExceptionFilter(TopLevelExceptionHandler);
            #endif
        }

        static LogChannel ClassifyDefaultChannel(const std::string& msg) {
            if (msg.rfind("[Luau", 0) == 0 || msg.rfind("[BP", 0) == 0 ||
                msg.rfind("[Game", 0) == 0 || msg.rfind("[Script", 0) == 0 ||
                msg.find("LuauRuntime:") != std::string::npos ||
                msg.find("BlueprintRuntime:") != std::string::npos ||
                msg.find("Luau Hot-Reloaded") != std::string::npos) {
                return LogChannel::Game;
            }
            if (msg.rfind("[Editor]", 0) == 0 || msg.rfind("AssetImporter:", 0) == 0 ||
                msg.rfind("Spawned Object:", 0) == 0 || msg.find("Scene Saved") != std::string::npos ||
                msg.find("Scene Loaded") != std::string::npos) {
                return LogChannel::Editor;
            }
            return LogChannel::System;
        }

        template<typename... Args>
        void Log(LogLevel level, Args... args) {
            std::stringstream ss;
            ((ss << args), ...);
            std::string message = ss.str();
            LogWithChannel(ClassifyDefaultChannel(message), level, message);
        }

        template<typename... Args>
        void LogChannelMsg(LogChannel channel, LogLevel level, Args... args) {
            std::stringstream ss;
            ((ss << args), ...);
            LogWithChannel(channel, level, ss.str());
        }

        void LogWithChannel(LogChannel channel, LogLevel level, const std::string& message) {
            std::lock_guard<std::mutex> lock(_mutex);

            std::string ts = FormatTimestamp();
            std::string formatted = FormatMessageWithTs(ts, level, message);

            if (level == LogLevel::ERR || level == LogLevel::FATAL) {
                std::cerr << formatted << '\n' << std::flush;
            } else {
                std::cout << formatted << '\n';
            }

            if (_logFile.is_open()) {
                _logFile << formatted << '\n';
                if (level != LogLevel::INFO) {
                    _logFile.flush();
                }
            }

            for (const auto& callback : _callbacks) {
                callback(formatted);
            }

            if (!_structuredCallbacks.empty()) {
                StructuredLogEvent ev{ channel, level, ts, message };
                for (const auto& cb : _structuredCallbacks) {
                    cb(ev);
                }
            }

            if (level == LogLevel::FATAL) {
                abort();
            }
        }

        void AddCallback(std::function<void(const std::string&)> callback) {
            std::lock_guard<std::mutex> lock(_mutex);
            _callbacks.push_back(callback);
        }

        void AddStructuredCallback(std::function<void(const StructuredLogEvent&)> callback) {
            std::lock_guard<std::mutex> lock(_mutex);
            _structuredCallbacks.push_back(callback);
        }

        // [FIX] Allow EditorUI to unregister its [this] callback before destruction (prevents UAF on exit)
        void ClearCallbacks() {
            std::lock_guard<std::mutex> lock(_mutex);
            _callbacks.clear();
            _structuredCallbacks.clear();
        }

    private:
        Logger() {}
        ~Logger() {
            if (_logFile.is_open()) _logFile.close();
        }

        std::ofstream _logFile;
        std::mutex _mutex;
        std::vector<std::function<void(const std::string&)>> _callbacks;
        std::vector<std::function<void(const StructuredLogEvent&)>> _structuredCallbacks;

        std::string FormatTimestamp() {
            auto now = std::chrono::system_clock::now();
            std::time_t now_c = std::chrono::system_clock::to_time_t(now);
            char buf[32];
            std::strftime(buf, sizeof(buf), "%H:%M:%S", std::localtime(&now_c));
            return std::string(buf);
        }

        std::string FormatMessageWithTs(const std::string& /*shortTs*/, LogLevel level, const std::string& msg) {
            auto now = std::chrono::system_clock::now();
            std::time_t now_c = std::chrono::system_clock::to_time_t(now);
            char buf[100];
            std::strftime(buf, sizeof(buf), "[%Y-%m-%d %H:%M:%S]", std::localtime(&now_c));

            std::string levelStr;
            switch (level) {
                case LogLevel::INFO: levelStr = "[INFO] "; break;
                case LogLevel::WARN: levelStr = "[WARN] "; break;
                case LogLevel::ERR:  levelStr = "[ERROR] "; break;
                case LogLevel::FATAL: levelStr = "[FATAL] "; break;
            }
            return std::string(buf) + " " + levelStr + msg;
        }

        #ifdef _WIN32
        static LONG WINAPI TopLevelExceptionHandler(PEXCEPTION_POINTERS pExceptionInfo) {
            // [OLD BUG] Log(LogLevel::FATAL, ...) called abort() BEFORE GenerateDump() could execute!
            // Logger::Get().Log(LogLevel::FATAL, "CRASH DETECTED! Exception Code: 0x", std::hex, pExceptionInfo->ExceptionRecord->ExceptionCode);
            // Logger::Get().GenerateDump(pExceptionInfo);
            Logger::Get().Log(LogLevel::ERR, "CRASH DETECTED! Exception Code: 0x", std::hex, pExceptionInfo->ExceptionRecord->ExceptionCode);
            Logger::Get().GenerateDump(pExceptionInfo);
            return EXCEPTION_CONTINUE_SEARCH;
        }

        void GenerateDump(PEXCEPTION_POINTERS pExceptionInfo) {
            HANDLE hFile = CreateFileA("start_crash.dmp", GENERIC_READ | GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
            if ((hFile != NULL) && (hFile != INVALID_HANDLE_VALUE)) {
                MINIDUMP_EXCEPTION_INFORMATION mdei;
                mdei.ThreadId = GetCurrentThreadId();
                mdei.ExceptionPointers = pExceptionInfo;
                mdei.ClientPointers = FALSE;

                MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), hFile, MiniDumpNormal, &mdei, NULL, NULL);
                CloseHandle(hFile);
                Log(LogLevel::ERR, "Minidump created: start_crash.dmp");
            } else {
                Log(LogLevel::ERR, "Failed to create minidump");
            }
        }
        #endif
    };
}

// Global Macros
#define LOG_INIT(file) Cogent::Core::Logger::Get().Init(file)
#define LOG_INFO(...) Cogent::Core::Logger::Get().Log(Cogent::Core::LogLevel::INFO, __VA_ARGS__)
#define LOG_WARN(...) Cogent::Core::Logger::Get().Log(Cogent::Core::LogLevel::WARN, __VA_ARGS__)
#define LOG_ERROR(...) Cogent::Core::Logger::Get().Log(Cogent::Core::LogLevel::ERR, __VA_ARGS__)
#define LOG_FATAL(...) Cogent::Core::Logger::Get().Log(Cogent::Core::LogLevel::FATAL, __VA_ARGS__)
#define LOG_GAME(...)       Cogent::Core::Logger::Get().LogChannelMsg(Cogent::Core::LogChannel::Game,   Cogent::Core::LogLevel::INFO, __VA_ARGS__)
#define LOG_GAME_WARN(...)  Cogent::Core::Logger::Get().LogChannelMsg(Cogent::Core::LogChannel::Game,   Cogent::Core::LogLevel::WARN, __VA_ARGS__)
#define LOG_GAME_ERROR(...) Cogent::Core::Logger::Get().LogChannelMsg(Cogent::Core::LogChannel::Game,   Cogent::Core::LogLevel::ERR,  __VA_ARGS__)
#define LOG_EDITOR(...)     Cogent::Core::Logger::Get().LogChannelMsg(Cogent::Core::LogChannel::Editor, Cogent::Core::LogLevel::INFO, __VA_ARGS__)
