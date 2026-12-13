#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>
#endif

namespace Cogent::Core {

// ============================================================================
// [FIX-54] Managed Runtime Directory Manager (dump/, temp/, cache/, logs/)
// - Auto-creates dump/, temp/, cache/meshes/, cache/shaders/, logs/
// - Automatic fallback to %LOCALAPPDATA%\COGENT_Engine\ if install dir is read-only
// - Pre-populates static wchar_t dump path for zero-heap-allocation SEH crash dumps!
// ============================================================================
class RuntimePaths {
public:
    static RuntimePaths& Get() {
        static RuntimePaths instance;
        return instance;
    }

    bool Init() {
        namespace fs = std::filesystem;
        if (m_initialized) return true;

        fs::path root = fs::current_path();
        if (!IsDirectoryWritable(root)) {
#ifdef _WIN32
            wchar_t localAppData[MAX_PATH] = {};
            DWORD len = GetEnvironmentVariableW(L"LOCALAPPDATA", localAppData, MAX_PATH);
            if (len > 0 && len < MAX_PATH) {
                root = fs::path(localAppData) / "COGENT_Engine";
            } else {
                root = fs::temp_directory_path() / "COGENT_Engine";
            }
#else
            root = fs::temp_directory_path() / "COGENT_Engine";
#endif
        }

        m_rootDir        = root;
        m_dumpDir        = root / "dump";
        m_tempDir        = root / "temp";
        m_cacheDir       = root / "cache";
        m_meshCacheDir   = m_cacheDir / "meshes";
        m_shaderCacheDir = m_cacheDir / "shaders";
        m_logsDir        = root / "logs";

        std::error_code ec;
        fs::create_directories(m_dumpDir,        ec);
        fs::create_directories(m_tempDir,        ec);
        fs::create_directories(m_meshCacheDir,   ec);
        fs::create_directories(m_shaderCacheDir, ec);
        fs::create_directories(m_logsDir,        ec);

#ifdef _WIN32
        std::wstring dumpW = m_dumpDir.wstring();
        wcsncpy_s(m_staticDumpDirW, MAX_PATH, dumpW.c_str(), _TRUNCATE);
#endif
        m_initialized = true;
        return true;
    }

    void EnsureInit() {
        if (!m_initialized) Init();
    }

    // Cleans stale ephemeral files from temp/ on clean engine startup
    size_t CleanupTempOnStartup() {
        EnsureInit();
        namespace fs = std::filesystem;
        size_t removed = 0;
        std::error_code ec;
        if (!fs::exists(m_tempDir, ec)) return 0;
        for (const auto& entry : fs::directory_iterator(m_tempDir, ec)) {
            std::error_code remEc;
            if (fs::remove_all(entry.path(), remEc) > 0) ++removed;
        }
        return removed;
    }

    // Rotates logs/cogent_latest.log -> logs/cogent_YYYYMMDD_HHMMSS.log and keeps at most maxSessions archives
    void RotateLogs(size_t maxSessions = 10) {
        EnsureInit();
        namespace fs = std::filesystem;
        std::error_code ec;
        fs::path latest = m_logsDir / "cogent_latest.log";
        if (fs::exists(latest, ec) && fs::file_size(latest, ec) > 0) {
            auto now = std::chrono::system_clock::now();
            std::time_t tc = std::chrono::system_clock::to_time_t(now);
            std::tm localTm{};
#ifdef _WIN32
            localtime_s(&localTm, &tc);
#else
            localTm = *std::localtime(&tc);
#endif
            char stamp[64];
            snprintf(stamp, sizeof(stamp), "cogent_%04d%02d%02d_%02d%02d%02d.log",
                localTm.tm_year + 1900, localTm.tm_mon + 1, localTm.tm_mday,
                localTm.tm_hour, localTm.tm_min, localTm.tm_sec);
            fs::path archived = m_logsDir / stamp;
            // Avoid collision if launched twice within the same second
            if (fs::exists(archived, ec)) {
                archived = m_logsDir / (std::string(stamp) + ".prev");
            }
            fs::rename(latest, archived, ec);
        }

        // Collect archived session logs sorted newest-first and prune beyond maxSessions
        std::vector<fs::directory_entry> archives;
        for (const auto& entry : fs::directory_iterator(m_logsDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string fn = entry.path().filename().string();
            if (fn != "cogent_latest.log" && fn.rfind("cogent_", 0) == 0) {
                archives.push_back(entry);
            }
        }
        if (archives.size() > maxSessions) {
            std::sort(archives.begin(), archives.end(), [](const fs::directory_entry& a, const fs::directory_entry& b) {
                std::error_code e1, e2;
                return a.last_write_time(e1) > b.last_write_time(e2);
            });
            for (size_t i = maxSessions; i < archives.size(); ++i) {
                std::error_code delEc;
                fs::remove(archives[i].path(), delEc);
            }
        }
    }

    // Clears temp/ and cache/ contents on user request from Engine Settings
    size_t ClearTempAndCache() {
        EnsureInit();
        namespace fs = std::filesystem;
        size_t removed = CleanupTempOnStartup();
        std::error_code ec;
        for (const fs::path& dir : { m_meshCacheDir, m_shaderCacheDir }) {
            if (!fs::exists(dir, ec)) continue;
            for (const auto& entry : fs::directory_iterator(dir, ec)) {
                std::error_code remEc;
                if (fs::remove_all(entry.path(), remEc) > 0) ++removed;
            }
        }
        return removed;
    }

    static void OpenInExplorer(const std::filesystem::path& folder) {
#ifdef _WIN32
        std::wstring w = folder.wstring();
        ShellExecuteW(nullptr, L"open", w.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
        (void)folder;
#endif
    }

    const std::filesystem::path& GetRootDir()        { EnsureInit(); return m_rootDir; }
    const std::filesystem::path& GetDumpDir()        { EnsureInit(); return m_dumpDir; }
    const std::filesystem::path& GetTempDir()        { EnsureInit(); return m_tempDir; }
    const std::filesystem::path& GetCacheDir()       { EnsureInit(); return m_cacheDir; }
    const std::filesystem::path& GetMeshCacheDir()   { EnsureInit(); return m_meshCacheDir; }
    const std::filesystem::path& GetShaderCacheDir() { EnsureInit(); return m_shaderCacheDir; }
    const std::filesystem::path& GetLogsDir()        { EnsureInit(); return m_logsDir; }
    std::string GetLatestLogPath()                   { EnsureInit(); return (m_logsDir / "cogent_latest.log").string(); }

#ifdef _WIN32
    // Zero-heap-allocation pre-populated static path for SEH crash handler!
    const wchar_t* GetStaticDumpDirW() const { return m_staticDumpDirW; }
#endif

private:
    RuntimePaths() = default;

    static bool IsDirectoryWritable(const std::filesystem::path& dir) {
        std::error_code ec;
        std::filesystem::path probe = dir / ".cogent_write_probe.tmp";
        std::ofstream f(probe, std::ios::out | std::ios::trunc);
        if (!f.is_open()) return false;
        f << "ok";
        f.close();
        std::filesystem::remove(probe, ec);
        return true;
    }

    bool                  m_initialized = false;
    std::filesystem::path m_rootDir;
    std::filesystem::path m_dumpDir;
    std::filesystem::path m_tempDir;
    std::filesystem::path m_cacheDir;
    std::filesystem::path m_meshCacheDir;
    std::filesystem::path m_shaderCacheDir;
    std::filesystem::path m_logsDir;
#ifdef _WIN32
    wchar_t               m_staticDumpDirW[MAX_PATH] = L"dump";
#endif
};

} // namespace Cogent::Core
