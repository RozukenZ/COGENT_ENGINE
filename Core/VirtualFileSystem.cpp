#ifndef NOMINMAX
#define NOMINMAX
#endif

#include "VirtualFileSystem.hpp"
#include "Logger.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <unordered_set>

namespace fs = std::filesystem;

namespace Cogent::Core {

VirtualFileSystem& VirtualFileSystem::Get() {
    static VirtualFileSystem s_vfs;
    return s_vfs;
}

std::string VirtualFileSystem::NormalizeVirtualPath(const std::string& rawPath, bool* outSafe) {
    if (outSafe) *outSafe = true;
    std::string p = rawPath;

    // Strip optional "vfs://" scheme (case-insensitive)
    if (p.size() >= 6) {
        std::string scheme = p.substr(0, 6);
        for (char& c : scheme) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (scheme == "vfs://") {
            p = p.substr(6);
        }
    }

    for (char& c : p) {
        if (c == '\\') c = '/';
    }

    // Collapse redundant slashes and reject directory traversal ("..")
    std::vector<std::string> parts;
    size_t start = 0;
    while (start <= p.size()) {
        size_t slash = p.find('/', start);
        std::string seg = (slash == std::string::npos) ? p.substr(start) : p.substr(start, slash - start);
        if (!seg.empty() && seg != ".") {
            if (seg == "..") {
                if (outSafe) *outSafe = false;
                return std::string();
            }
            parts.push_back(std::move(seg));
        }
        if (slash == std::string::npos) break;
        start = slash + 1;
    }

    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out.push_back('/');
        out += parts[i];
    }
    return out;
}

void VirtualFileSystem::sortMountsDescendingUnlocked() {
    std::stable_sort(m_mounts.begin(), m_mounts.end(),
        [](const MountEntry& a, const MountEntry& b) {
            return a.priority > b.priority;
        });
}

void VirtualFileSystem::initDefaultMounts(const std::string& projectRootDir, const std::string& cacheDir) {
    std::error_code ec;
    if (!projectRootDir.empty() && fs::exists(projectRootDir, ec)) {
        mountDirectory("disk_project", projectRootDir, 0);

        // Auto-mount any .cpak archives in project root or dlc/ folder (priority 10 / 15)
        for (const auto& entry : fs::directory_iterator(projectRootDir, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            std::string ext = entry.path().extension().string();
            for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (ext == ".cpak") {
                mountCPak("cpak_" + entry.path().stem().string(), entry.path().string(), 10);
            }
        }
        fs::path dlcDir = fs::path(projectRootDir) / "dlc";
        if (fs::exists(dlcDir, ec) && fs::is_directory(dlcDir, ec)) {
            for (const auto& entry : fs::directory_iterator(dlcDir, ec)) {
                if (!entry.is_regular_file(ec)) continue;
                std::string ext = entry.path().extension().string();
                for (char& c : ext) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (ext == ".cpak") {
                    mountCPak("dlc_" + entry.path().stem().string(), entry.path().string(), 15);
                }
            }
        }
        fs::path hotfixDir = fs::path(projectRootDir) / "hotfix";
        if (fs::exists(hotfixDir, ec) && fs::is_directory(hotfixDir, ec)) {
            mountDirectory("hotfix_disk", hotfixDir.string(), 20);
        }
    }
    if (!cacheDir.empty() && fs::exists(cacheDir, ec)) {
        mountDirectory("disk_cache", cacheDir, 5);
    }
    LOG_INFO("VirtualFileSystem [FIX-66]: Initialized (" + std::to_string(getMounts().size()) + " active mounts).");
}

bool VirtualFileSystem::mountDirectory(const std::string& mountName, const std::string& diskDirPath, int priority) {
    if (mountName.empty() || diskDirPath.empty()) return false;
    std::error_code ec;
    if (!fs::exists(diskDirPath, ec) || !fs::is_directory(diskDirPath, ec)) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    m_mounts.erase(std::remove_if(m_mounts.begin(), m_mounts.end(),
        [&](const MountEntry& m) { return m.name == mountName; }), m_mounts.end());

    MountEntry me{};
    me.name       = mountName;
    me.kind       = VfsMountKind::Directory;
    me.priority   = priority;
    me.sourceRoot = fs::weakly_canonical(diskDirPath, ec).string();
    if (me.sourceRoot.empty()) me.sourceRoot = diskDirPath;
    m_mounts.push_back(std::move(me));
    sortMountsDescendingUnlocked();
    return true;
}

bool VirtualFileSystem::mountCPak(const std::string& mountName, const std::string& cpakFilePath, int priority) {
    if (mountName.empty() || cpakFilePath.empty()) return false;
    auto pak = std::make_shared<Cogent::Tools::CPakArchive>();
    if (!pak->LoadFromFile(cpakFilePath)) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    m_mounts.erase(std::remove_if(m_mounts.begin(), m_mounts.end(),
        [&](const MountEntry& m) { return m.name == mountName; }), m_mounts.end());

    MountEntry me{};
    me.name       = mountName;
    me.kind       = VfsMountKind::CPakArchive;
    me.priority   = priority;
    me.sourceRoot = cpakFilePath;
    me.cpak       = std::move(pak);
    m_mounts.push_back(std::move(me));
    sortMountsDescendingUnlocked();
    return true;
}

bool VirtualFileSystem::mountMemoryOverlay(const std::string& mountName, int priority) {
    if (mountName.empty()) return false;
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mounts.erase(std::remove_if(m_mounts.begin(), m_mounts.end(),
        [&](const MountEntry& m) { return m.name == mountName; }), m_mounts.end());

    MountEntry me{};
    me.name       = mountName;
    me.kind       = VfsMountKind::MemoryOverlay;
    me.priority   = priority;
    me.sourceRoot = "<memory>";
    m_mounts.push_back(std::move(me));
    sortMountsDescendingUnlocked();
    return true;
}

bool VirtualFileSystem::putMemoryFile(const std::string& mountName, const std::string& virtualPath, const std::vector<uint8_t>& bytes) {
    bool safe = true;
    std::string norm = NormalizeVirtualPath(virtualPath, &safe);
    if (!safe || norm.empty()) return false;

    std::lock_guard<std::mutex> lock(m_mutex);
    for (auto& m : m_mounts) {
        if (m.name == mountName && m.kind == VfsMountKind::MemoryOverlay) {
            FName key = FName::FromLower(norm);
            m.memFiles[key] = bytes;
            m.memPaths[key] = norm;
            return true;
        }
    }
    return false;
}

bool VirtualFileSystem::putMemoryText(const std::string& mountName, const std::string& virtualPath, const std::string& text) {
    std::vector<uint8_t> bytes(text.begin(), text.end());
    return putMemoryFile(mountName, virtualPath, bytes);
}

bool VirtualFileSystem::unmount(const std::string& mountName) {
    std::lock_guard<std::mutex> lock(m_mutex);
    size_t before = m_mounts.size();
    m_mounts.erase(std::remove_if(m_mounts.begin(), m_mounts.end(),
        [&](const MountEntry& m) { return m.name == mountName; }), m_mounts.end());
    return m_mounts.size() < before;
}

void VirtualFileSystem::clearAllMounts() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_mounts.clear();
}

VfsResolvedFile VirtualFileSystem::resolve(const std::string& virtualPath) const {
    VfsResolvedFile res{};
    bool safe = true;
    std::string norm = NormalizeVirtualPath(virtualPath, &safe);
    if (!safe || norm.empty()) return res;
    res.normalizedPath = norm;

    const FName keyLower = FName::FromLower(norm);
    std::lock_guard<std::mutex> lock(m_mutex);
    std::error_code ec;

    // m_mounts is strictly sorted descending by priority -> first hit is argmax Priority(m)!
    for (const auto& m : m_mounts) {
        if (m.kind == VfsMountKind::MemoryOverlay) {
            if (m.memFiles.find(keyLower) != m.memFiles.end()) {
                res.found      = true;
                res.mountName  = m.name;
                res.mountKind  = m.kind;
                res.priority   = m.priority;
                return res;
            }
        } else if (m.kind == VfsMountKind::CPakArchive && m.cpak) {
            if (m.cpak->HasEntry(norm)) {
                res.found      = true;
                res.mountName  = m.name;
                res.mountKind  = m.kind;
                res.priority   = m.priority;
                res.physicalPath = m.sourceRoot;
                return res;
            }
        } else if (m.kind == VfsMountKind::Directory) {
            fs::path candidate = fs::path(m.sourceRoot) / norm;
            if (fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
                res.found        = true;
                res.mountName    = m.name;
                res.mountKind    = m.kind;
                res.priority     = m.priority;
                res.physicalPath = candidate.string();
                return res;
            }
        }
    }
    return res;
}

bool VirtualFileSystem::exists(const std::string& virtualPath) const {
    return resolve(virtualPath).found;
}

bool VirtualFileSystem::readBytes(const std::string& virtualPath, std::vector<uint8_t>& outBytes, VfsResolvedFile* outMeta) const {
    outBytes.clear();
    bool safe = true;
    std::string norm = NormalizeVirtualPath(virtualPath, &safe);
    if (!safe || norm.empty()) return false;

    const FName keyLower = FName::FromLower(norm);
    std::lock_guard<std::mutex> lock(m_mutex);
    std::error_code ec;

    for (const auto& m : m_mounts) {
        if (m.kind == VfsMountKind::MemoryOverlay) {
            auto it = m.memFiles.find(keyLower);
            if (it != m.memFiles.end()) {
                outBytes = it->second;
                if (outMeta) {
                    outMeta->found          = true;
                    outMeta->normalizedPath = norm;
                    outMeta->mountName      = m.name;
                    outMeta->mountKind      = m.kind;
                    outMeta->priority       = m.priority;
                }
                return true;
            }
        } else if (m.kind == VfsMountKind::CPakArchive && m.cpak) {
            if (m.cpak->HasEntry(norm) && m.cpak->ReadEntry(norm, outBytes)) {
                if (outMeta) {
                    outMeta->found          = true;
                    outMeta->normalizedPath = norm;
                    outMeta->mountName      = m.name;
                    outMeta->mountKind      = m.kind;
                    outMeta->priority       = m.priority;
                    outMeta->physicalPath   = m.sourceRoot;
                }
                return true;
            }
        } else if (m.kind == VfsMountKind::Directory) {
            fs::path candidate = fs::path(m.sourceRoot) / norm;
            if (fs::exists(candidate, ec) && fs::is_regular_file(candidate, ec)) {
                std::ifstream in(candidate, std::ios::binary | std::ios::ate);
                if (!in.is_open()) continue;
                std::streamsize sz = in.tellg();
                if (sz < 0) continue;
                in.seekg(0, std::ios::beg);
                outBytes.resize(static_cast<size_t>(sz));
                if (sz > 0 && !in.read(reinterpret_cast<char*>(outBytes.data()), sz)) continue;
                if (outMeta) {
                    outMeta->found          = true;
                    outMeta->normalizedPath = norm;
                    outMeta->mountName      = m.name;
                    outMeta->mountKind      = m.kind;
                    outMeta->priority       = m.priority;
                    outMeta->physicalPath   = candidate.string();
                }
                return true;
            }
        }
    }
    return false;
}

bool VirtualFileSystem::readText(const std::string& virtualPath, std::string& outText, VfsResolvedFile* outMeta) const {
    std::vector<uint8_t> bytes;
    if (!readBytes(virtualPath, bytes, outMeta)) {
        outText.clear();
        return false;
    }
    outText.assign(bytes.begin(), bytes.end());
    return true;
}

std::vector<std::string> VirtualFileSystem::listFiles(const std::string& prefix) const {
    std::string normPre = NormalizeVirtualPath(prefix);
    std::vector<std::string> results;
    std::unordered_set<FName> seen;

    std::lock_guard<std::mutex> lock(m_mutex);
    std::error_code ec;

    auto addIfMatch = [&](const std::string& relPath) {
        if (!normPre.empty() && relPath.rfind(normPre, 0) != 0) return;
        FName key = FName::FromLower(relPath);
        if (seen.insert(key).second) {
            results.push_back(relPath);
        }
    };

    for (const auto& m : m_mounts) {
        if (m.kind == VfsMountKind::MemoryOverlay) {
            for (const auto& kv : m.memPaths) addIfMatch(kv.second);
        } else if (m.kind == VfsMountKind::CPakArchive && m.cpak) {
            for (const auto& p : m.cpak->ListEntries()) addIfMatch(NormalizeVirtualPath(p));
        } else if (m.kind == VfsMountKind::Directory) {
            fs::path scanRoot = normPre.empty() ? fs::path(m.sourceRoot) : (fs::path(m.sourceRoot) / normPre);
            if (!fs::exists(scanRoot, ec) || !fs::is_directory(scanRoot, ec)) continue;
            for (const auto& entry : fs::recursive_directory_iterator(scanRoot, fs::directory_options::skip_permission_denied, ec)) {
                if (!entry.is_regular_file(ec)) continue;
                fs::path rel = fs::relative(entry.path(), m.sourceRoot, ec);
                if (!ec) addIfMatch(NormalizeVirtualPath(rel.generic_string()));
            }
        }
    }
    std::sort(results.begin(), results.end());
    return results;
}

std::vector<VfsMountInfo> VirtualFileSystem::getMounts() const {
    std::lock_guard<std::mutex> lock(m_mutex);
    std::vector<VfsMountInfo> out;
    out.reserve(m_mounts.size());
    for (const auto& m : m_mounts) {
        VfsMountInfo info{};
        info.mountName  = m.name;
        info.kind       = m.kind;
        info.priority   = m.priority;
        info.sourceRoot = m.sourceRoot;
        if (m.kind == VfsMountKind::MemoryOverlay) info.entryCount = m.memFiles.size();
        else if (m.kind == VfsMountKind::CPakArchive && m.cpak) info.entryCount = m.cpak->ListEntries().size();
        out.push_back(std::move(info));
    }
    return out;
}

std::string VirtualFileSystem::formatMountsReport() const {
    auto mounts = getMounts();
    if (mounts.empty()) return "VFS: No active mounts.";
    std::ostringstream oss;
    oss << "VFS Mounts (" << mounts.size() << ", highest priority wins):";
    for (const auto& m : mounts) {
        oss << "\n  [prio=" << m.priority << "] " << m.mountName
            << " (" << VfsMountKindName(m.kind) << ") -> " << m.sourceRoot;
        if (m.entryCount > 0) oss << " [" << m.entryCount << " entries]";
    }
    return oss.str();
}

} // namespace Cogent::Core
