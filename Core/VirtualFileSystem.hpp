#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "HashedString.hpp"
#include "CPakArchive.hpp"

namespace Cogent::Core {

// ============================================================================
// [FIX-66] Virtual File System (vfs://) with Priority-Layered Mounting
//  - Resolution Rule: Resolve(p) = argmax_{m in Mounts, p in m} Priority(m)
//  - Default Stack: Hotfix Overlay (20) > DLC/Mod Pack (15) > .cpak (10) > Disk (0)
//  - Supports Directory, .cpak Archive, and In-Memory Overlay backends
// ============================================================================

enum class VfsMountKind : int {
    Directory     = 0, // Local disk directory (Project / Hotfix / Mod folder)
    CPakArchive   = 1, // Compressed .cpak archive via Cogent::Tools::CPakArchive
    MemoryOverlay = 2  // In-memory virtual overlay (OTA hotfixes / procedural assets)
};

inline const char* VfsMountKindName(VfsMountKind k) {
    switch (k) {
        case VfsMountKind::Directory:     return "DiskDir";
        case VfsMountKind::CPakArchive:   return "CPak";
        case VfsMountKind::MemoryOverlay: return "MemOverlay";
        default:                          return "Unknown";
    }
}

struct VfsMountInfo {
    std::string  mountName;
    VfsMountKind kind       = VfsMountKind::Directory;
    int          priority   = 0;
    std::string  sourceRoot;
    size_t       entryCount = 0;
};

struct VfsResolvedFile {
    bool         found      = false;
    std::string  normalizedPath;  // Canonical relative path (no vfs://, forward slashes)
    std::string  mountName;
    VfsMountKind mountKind  = VfsMountKind::Directory;
    int          priority   = -1;
    std::string  physicalPath;    // Populated for Directory mounts
};

class VirtualFileSystem {
public:
    static VirtualFileSystem& Get();

    // Canonicalizes "vfs://foo\bar/baz" -> "foo/bar/baz" and rejects ".." traversal
    static std::string NormalizeVirtualPath(const std::string& rawPath, bool* outSafe = nullptr);

    // Initialize default workspace mounts (Project Disk=0, Cache=5, Hotfix dir=20, auto-discover .cpak=10)
    void initDefaultMounts(const std::string& projectRootDir, const std::string& cacheDir = "");

    // Mount backends (higher priority wins on conflict!)
    bool mountDirectory(const std::string& mountName, const std::string& diskDirPath, int priority = 0);
    bool mountCPak(const std::string& mountName, const std::string& cpakFilePath, int priority = 10);
    bool mountMemoryOverlay(const std::string& mountName, int priority = 20);

    // Populate in-memory overlay files
    bool putMemoryFile(const std::string& mountName, const std::string& virtualPath, const std::vector<uint8_t>& bytes);
    bool putMemoryText(const std::string& mountName, const std::string& virtualPath, const std::string& text);

    bool unmount(const std::string& mountName);
    void clearAllMounts();

    // Priority-ordered resolution & unified read API
    VfsResolvedFile resolve(const std::string& virtualPath) const;
    bool            exists(const std::string& virtualPath) const;
    bool            readBytes(const std::string& virtualPath, std::vector<uint8_t>& outBytes, VfsResolvedFile* outMeta = nullptr) const;
    bool            readText(const std::string& virtualPath, std::string& outText, VfsResolvedFile* outMeta = nullptr) const;

    // Deduplicated listing across all mounts matching optional prefix (e.g. "config/")
    std::vector<std::string>  listFiles(const std::string& prefix = "") const;
    std::vector<VfsMountInfo> getMounts() const;
    std::string               formatMountsReport() const;

private:
    struct MountEntry {
        std::string  name;
        VfsMountKind kind     = VfsMountKind::Directory;
        int          priority = 0;
        std::string  sourceRoot;
        std::shared_ptr<Cogent::Tools::CPakArchive>          cpak;
        std::unordered_map<FName, std::vector<uint8_t>>      memFiles;
        std::unordered_map<FName, std::string>               memPaths;
    };

    void sortMountsDescendingUnlocked();

    mutable std::mutex      m_mutex;
    std::vector<MountEntry> m_mounts;
};

} // namespace Cogent::Core
