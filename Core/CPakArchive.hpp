#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Cogent::Tools {

static constexpr uint32_t CPAK_MAGIC   = 0x4B415043u; // "CPAK"
static constexpr uint16_t CPAK_VERSION = 1;

enum CPakEntryFlags : uint16_t {
    CPAK_FLAG_NONE       = 0,
    CPAK_FLAG_COMPRESSED = 1 << 0,
    CPAK_FLAG_BYTECODE   = 1 << 1
};

struct CPakEntryMeta {
    std::string path;
    uint32_t    rawSize    = 0;
    uint32_t    compSize   = 0;
    uint64_t    fnv1aHash  = 0;
    uint16_t    flags      = 0;
    uint64_t    dataOffset = 0;
};

// Lightweight zero-dependency compressed .cpak archive reader/writer (shared by BuildCooker & COGENT_Runtime.exe)
class CPakArchive {
public:
    void Clear();
    void AddEntry(const std::string& virtualPath, const std::vector<uint8_t>& rawData, bool compress = true, uint16_t extraFlags = 0);
    void AddTextEntry(const std::string& virtualPath, const std::string& text, bool compress = true, uint16_t extraFlags = 0);

    bool SaveToFile(const std::string& filePath, uint64_t* outRawBytes = nullptr, uint64_t* outCompBytes = nullptr) const;
    bool LoadFromFile(const std::string& filePath);

    bool HasEntry(const std::string& virtualPath) const;
    bool ReadEntry(const std::string& virtualPath, std::vector<uint8_t>& outData) const;
    bool ReadTextEntry(const std::string& virtualPath, std::string& outText) const;
    std::vector<std::string> ListEntries() const;

    static uint64_t HashFNV1a(const uint8_t* data, size_t len);
    static std::vector<uint8_t> CompressLZ(const std::vector<uint8_t>& src);
    static bool DecompressLZ(const std::vector<uint8_t>& src, size_t expectedRawSize, std::vector<uint8_t>& dst);

private:
    struct StagedEntry {
        std::string          path;
        std::vector<uint8_t> rawData;
        bool                 compress   = true;
        uint16_t             extraFlags = 0;
    };

    std::vector<StagedEntry>                       m_staged;
    std::unordered_map<std::string, CPakEntryMeta> m_loadedIndex;
    std::string                                    m_loadedFilePath;
};

} // namespace Cogent::Tools
