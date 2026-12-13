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
#include <cstdio>
#include "RuntimePaths.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>
// [OLD CODE - Fix-54 loads DbgHelp.dll dynamically at crash/diagnostic time so no static import is required]
// #pragma comment(lib, "dbghelp.lib")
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

        // [FIX-54] Zero-Heap-Allocation SEH Crash Handler + Non-Fatal Diagnostic Dump Generator (dump/)
        bool WriteDiagnosticDump(const char* tag, std::string* outDmpPath = nullptr, std::string* outTxtPath = nullptr) {
#ifdef _WIN32
            RuntimePaths::Get().EnsureInit();
            return GenerateDumpStackSafe(nullptr, tag ? tag : "diag", outDmpPath, outTxtPath);
#else
            (void)tag; (void)outDmpPath; (void)outTxtPath;
            return false;
#endif
        }

        const std::string& GetLogFilePath() const { return _logFilePath; }

        void Init(const std::string& filename) {
            std::lock_guard<std::mutex> lock(_mutex);
            _logFilePath = filename;
            _logFile.open(filename, std::ios::out | std::ios::trunc);
            if (!_logFile.is_open()) {
                std::cerr << "Failed to open log file: " << filename << std::endl;
            }
            // Install Zero-Heap-Allocation Crash Handler pointing to dump/
            #ifdef _WIN32
            RuntimePaths::Get().EnsureInit();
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
        std::string   _logFilePath;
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
        using MiniDumpWriteDumpFn = BOOL(WINAPI*)(
            HANDLE, DWORD, HANDLE, MINIDUMP_TYPE,
            PMINIDUMP_EXCEPTION_INFORMATION, PMINIDUMP_USER_STREAM_INFORMATION, PMINIDUMP_CALLBACK_INFORMATION);

        // [FIX-54] Stack-only, zero-heap-allocation crash & diagnostic dump writer into dump/
        static bool GenerateDumpStackSafe(PEXCEPTION_POINTERS pExceptionInfo, const char* prefix,
                                          std::string* outDmpPath = nullptr, std::string* outTxtPath = nullptr) {
            const wchar_t* dumpDirW = RuntimePaths::Get().GetStaticDumpDirW();
            if (!dumpDirW || dumpDirW[0] == L'\0') dumpDirW = L"dump";
            CreateDirectoryW(dumpDirW, nullptr);

            SYSTEMTIME st{};
            GetLocalTime(&st);

            wchar_t prefixW[48] = {};
            if (prefix && prefix[0] != '\0') {
                size_t k = 0;
                for (; prefix[k] != '\0' && k < 44; ++k) prefixW[k] = static_cast<wchar_t>(prefix[k]);
                prefixW[k] = L'\0';
            } else {
                wcscpy_s(prefixW, L"crash");
            }

            wchar_t dmpPathW[MAX_PATH] = {};
            wchar_t txtPathW[MAX_PATH] = {};
            swprintf_s(dmpPathW, MAX_PATH, L"%s\\%s_%04u%02u%02u_%02u%02u%02u.dmp",
                dumpDirW, prefixW, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);
            swprintf_s(txtPathW, MAX_PATH, L"%s\\%s_%04u%02u%02u_%02u%02u%02u.txt",
                dumpDirW, prefixW, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond);

            bool dmpOk = false;
            HMODULE hDbgHelp = LoadLibraryW(L"DbgHelp.dll");
            if (hDbgHelp) {
                auto pMiniDump = reinterpret_cast<MiniDumpWriteDumpFn>(GetProcAddress(hDbgHelp, "MiniDumpWriteDump"));
                if (pMiniDump) {
                    HANDLE hDmp = CreateFileW(dmpPathW, GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
                    if (hDmp != INVALID_HANDLE_VALUE) {
                        MINIDUMP_EXCEPTION_INFORMATION mdei{};
                        mdei.ThreadId          = GetCurrentThreadId();
                        mdei.ExceptionPointers = pExceptionInfo;
                        mdei.ClientPointers    = FALSE;
                        const MINIDUMP_TYPE dumpType = static_cast<MINIDUMP_TYPE>(
                            MiniDumpWithIndirectlyReferencedMemory | MiniDumpWithThreadInfo);
                        dmpOk = (pMiniDump(GetCurrentProcess(), GetCurrentProcessId(), hDmp, dumpType,
                                           pExceptionInfo ? &mdei : nullptr, nullptr, nullptr) != FALSE);
                        CloseHandle(hDmp);
                    }
                }
                FreeLibrary(hDbgHelp);
            }

            // Write human-readable crash/diagnostic report (.txt) using stack buffer only
            bool txtOk = false;
            HANDLE hTxt = CreateFileW(txtPathW, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hTxt != INVALID_HANDLE_VALUE) {
                char report[4096];
                int pos = 0;
                pos += snprintf(report + pos, sizeof(report) - pos,
                    "=== COGENT ENGINE CRASH / DIAGNOSTIC REPORT ===\r\n"
                    "Timestamp : %04u-%02u-%02u %02u:%02u:%02u\r\n"
                    "ProcessID : %lu | ThreadID : %lu\r\n"
                    "Minidump  : %s\r\n",
                    st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond,
                    GetCurrentProcessId(), GetCurrentThreadId(),
                    dmpOk ? "OK" : "FAILED");

                if (pExceptionInfo && pExceptionInfo->ExceptionRecord) {
                    pos += snprintf(report + pos, sizeof(report) - pos,
                        "Exception : 0x%08lX at Address 0x%p\r\n",
                        pExceptionInfo->ExceptionRecord->ExceptionCode,
                        pExceptionInfo->ExceptionRecord->ExceptionAddress);
#if defined(_M_X64) || defined(__x86_64__)
                    if (pExceptionInfo->ContextRecord) {
                        const CONTEXT* ctx = pExceptionInfo->ContextRecord;
                        pos += snprintf(report + pos, sizeof(report) - pos,
                            "Registers : RIP=0x%016llX RSP=0x%016llX RBP=0x%016llX\r\n",
                            static_cast<unsigned long long>(ctx->Rip),
                            static_cast<unsigned long long>(ctx->Rsp),
                            static_cast<unsigned long long>(ctx->Rbp));
                    }
#endif
                } else {
                    pos += snprintf(report + pos, sizeof(report) - pos,
                        "Kind      : Non-Fatal Diagnostic Snapshot (%s)\r\n",
                        prefix ? prefix : "diag");
                }

                // Capture live callstack frames (zero heap allocations)
                void* frames[32] = {};
                USHORT frameCnt = CaptureStackBackTrace(0, 32, frames, nullptr);
                pos += snprintf(report + pos, sizeof(report) - pos, "CallStack (%u frames):\r\n", frameCnt);
                for (USHORT fi = 0; fi < frameCnt && pos < static_cast<int>(sizeof(report)) - 64; ++fi) {
                    pos += snprintf(report + pos, sizeof(report) - pos, "  [%02u] 0x%p\r\n", fi, frames[fi]);
                }

                DWORD written = 0;
                txtOk = (WriteFile(hTxt, report, static_cast<DWORD>(pos), &written, nullptr) != FALSE);
                CloseHandle(hTxt);
            }

            if (outDmpPath || outTxtPath) {
                char narrowBuf[MAX_PATH * 2] = {};
                if (outDmpPath) {
                    WideCharToMultiByte(CP_UTF8, 0, dmpPathW, -1, narrowBuf, sizeof(narrowBuf), nullptr, nullptr);
                    *outDmpPath = narrowBuf;
                }
                if (outTxtPath) {
                    WideCharToMultiByte(CP_UTF8, 0, txtPathW, -1, narrowBuf, sizeof(narrowBuf), nullptr, nullptr);
                    *outTxtPath = narrowBuf;
                }
            }
            return dmpOk && txtOk;
        }

        static LONG WINAPI TopLevelExceptionHandler(PEXCEPTION_POINTERS pExceptionInfo) {
            /* [OLD CODE - Fix-54 replaced heap-allocating Log()+start_crash.dmp with stack-only dump/ crash writer!]
            Logger::Get().Log(LogLevel::ERR, "CRASH DETECTED! Exception Code: 0x", std::hex, pExceptionInfo->ExceptionRecord->ExceptionCode);
            Logger::Get().GenerateDump(pExceptionInfo);
            */
            GenerateDumpStackSafe(pExceptionInfo, "crash");
            return EXCEPTION_CONTINUE_SEARCH;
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
