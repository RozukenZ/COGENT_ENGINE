#pragma once
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "../Core/Types.hpp"
#include "../Resources/Model.hpp"
#include "../Animation/AnimationClip.hpp"

namespace Cogent::Resources {

// ============================================================================
// [FIX-65] COGENT Custom Binary Asset Container (.cmesh, .canim, .crig)
//  - Fixed 64-byte header: Magic + Endian BOM + SemVer + TLV Chunks + IEEE CRC32
//  - Zero-copy OS memory-mapped reader (Win32 MapViewOfFile / POSIX mmap)
//  - Smallest-Three 48-bit Quaternion Compression (ACL / Nicholas Frechette)
//  - Octahedral 32-bit Unit Normal Encoding (Cigolle et al., JCGT 2014)
//  - Constant-Track & Bind-Identity Stripping on Animation Export
// ============================================================================

static constexpr uint32_t kBinaryAssetEndianBom   = 0x01020304u;
static constexpr uint16_t kBinaryAssetVerMajor    = 1u;
static constexpr uint16_t kBinaryAssetVerMinor    = 0u;
static constexpr uint16_t kBinaryAssetVerPatch    = 0u;

static constexpr uint32_t kAssetFlagQuantizedPos  = (1u << 0);
static constexpr uint32_t kAssetFlagOctNormals    = (1u << 1);
static constexpr uint32_t kAssetFlagSmallest3Quat = (1u << 2);
static constexpr uint32_t kAssetFlagConstStripped = (1u << 3);
static constexpr uint32_t kAssetFlagSkinnedMesh   = (1u << 4);
static constexpr uint32_t kAssetFlagIndices16     = (1u << 5);

#pragma pack(push, 1)
struct BinaryAssetHeader {
    char     magic[4];           // "CMSH", "CANM", "CRIG"
    uint32_t endianBom;          // 0x01020304
    uint16_t versionMajor;       // Semantic version major
    uint16_t versionMinor;       // Semantic version minor
    uint16_t versionPatch;       // Semantic version patch
    uint16_t headerSize;         // sizeof(BinaryAssetHeader) == 64
    uint32_t flags;              // Encoding feature flags
    uint32_t chunkCount;         // Number of TLV chunks in payload
    uint64_t assetGuid;          // Deterministic 64-bit asset GUID
    uint64_t sourceSize;         // Original source file byte size (for cache validation)
    int64_t  sourceMtime;        // Original source file mtime ticks
    uint32_t payloadSize;        // Total bytes following this header
    uint32_t payloadCrc32;       // IEEE 802.3 CRC32 (0xEDB88320) over payload
    uint32_t reserved[2];        // Zero-padded to exact 64 bytes
};

struct BinaryChunkHeader {
    char     fourcc[4];          // "STRT", "META", "VRTX", "INDX", "SUBM", "BONE", "CLIP", "TRCK", "AVAT"
    uint32_t length;             // Byte size of chunk data immediately following
    uint32_t flags;              // Chunk-specific bitflags
};

// 6-byte Smallest-Three Quaternion (2-bit largest index + 3 x 15-bit signed in [-1/sqrt(2), +1/sqrt(2)])
struct PackedQuat48 {
    uint16_t w0 = 0;
    uint16_t w1 = 0;
    uint16_t w2 = 0;
};

// 4-byte Octahedral Unit Normal (Cigolle et al., JCGT 2014)
struct PackedOctNormal32 {
    int16_t nx = 0;
    int16_t ny = 0;
};

// 6-byte IEEE 754 Half-Float Vec3
struct PackedVec3Half {
    uint16_t x = 0;
    uint16_t y = 0;
    uint16_t z = 0;
};
#pragma pack(pop)

static_assert(sizeof(BinaryAssetHeader) == 64, "BinaryAssetHeader must be exact 64 bytes");
static_assert(sizeof(BinaryChunkHeader) == 12, "BinaryChunkHeader must be exact 12 bytes");
static_assert(sizeof(PackedQuat48)      == 6,  "PackedQuat48 must be exact 6 bytes");
static_assert(sizeof(PackedOctNormal32) == 4,  "PackedOctNormal32 must be exact 4 bytes");
static_assert(sizeof(PackedVec3Half)    == 6,  "PackedVec3Half must be exact 6 bytes");

struct BinaryAssetStats {
    uint64_t rawBytes         = 0;
    uint64_t packedBytes      = 0;
    float    compressionRatio = 1.0f; // packedBytes / rawBytes (e.g. 0.32 = 32% of raw)
    float    ioTimeMs         = 0.0f;
    uint32_t crc32            = 0;
    uint32_t strippedKeys     = 0;
    bool     usedMmap         = false;
};

// Zero-copy RAII OS memory-mapped read-only file viewer (Win32 MapViewOfFile / POSIX mmap)
class MappedBinaryFile {
public:
    MappedBinaryFile() = default;
    ~MappedBinaryFile() { close(); }
    MappedBinaryFile(const MappedBinaryFile&) = delete;
    MappedBinaryFile& operator=(const MappedBinaryFile&) = delete;

    bool open(const std::string& filepath);
    void close();

    const uint8_t* data() const { return m_data; }
    size_t         size() const { return m_size; }
    bool           isOpen() const { return m_data != nullptr && m_size > 0; }
    bool           usedMmap() const { return m_usedMmap; }

private:
    const uint8_t* m_data     = nullptr;
    size_t         m_size     = 0;
    bool           m_usedMmap = false;
    void*          m_fileH    = nullptr;
    void*          m_mapH     = nullptr;
    std::vector<uint8_t> m_fallbackBuf;
};

// ============================================================================
// Pure Math & Integrity Utilities (Exposed for Engine + Unit Verification)
// ============================================================================
uint32_t          ComputeCRC32(const void* data, size_t size);
uint64_t          ComputeAssetGUID64(const std::string& key);

uint16_t          FloatToHalf(float value);
float             HalfToFloat(uint16_t halfBits);

PackedQuat48      EncodeSmallestThreeQuat(const glm::quat& q);
glm::quat         DecodeSmallestThreeQuat(const PackedQuat48& p);

PackedOctNormal32 EncodeOctahedralNormal(const glm::vec3& n);
glm::vec3         DecodeOctahedralNormal(const PackedOctNormal32& p);

// ============================================================================
// .cmesh — Compressed Binary Mesh + SubMeshes + Native Skeleton Container
// ============================================================================
struct CMeshBinaryData {
    std::vector<Vertex>              vertices;
    std::vector<uint32_t>            indices;
    std::vector<Model::SubMesh>      subMeshes;
    std::vector<Model::ImportedBone> bones;
    glm::vec4                        baseColor  = glm::vec4(1.0f);
    float                            metallic   = 0.05f;
    float                            roughness  = 0.55f;
    std::string                      defaultTexPath;
    uint64_t                         sourceSize  = 0;
    int64_t                          sourceMtime = 0;
};

bool SaveCMeshBinary(
    const std::string& filepath,
    const CMeshBinaryData& data,
    BinaryAssetStats* outStats = nullptr
);

bool LoadCMeshBinaryMapped(
    const std::string& filepath,
    CMeshBinaryData& outData,
    uint64_t expectedSourceSize = 0,
    int64_t expectedSourceMtime = 0,
    bool verifySourceMeta = false,
    BinaryAssetStats* outStats = nullptr
);

// ============================================================================
// .canim — Compressed Binary Skeletal Animation Clip (Smallest-Three + Strip)
// ============================================================================
bool SaveCAnimBinary(
    const std::string& filepath,
    const Cogent::Animation::AnimationClip& clip,
    bool stripConstantTracks = true,
    BinaryAssetStats* outStats = nullptr
);

bool LoadCAnimBinaryMapped(
    const std::string& filepath,
    Cogent::Animation::AnimationClip& outClip,
    BinaryAssetStats* outStats = nullptr
);

// ============================================================================
// .crig — Compressed Binary Skeleton + Humanoid Avatar + SpringBone Physics
// ============================================================================
bool SaveCRigBinary(
    const std::string& filepath,
    const SkeletonRootComponent& skeleton,
    BinaryAssetStats* outStats = nullptr
);

bool LoadCRigBinaryMapped(
    const std::string& filepath,
    SkeletonRootComponent& outSkeleton,
    BinaryAssetStats* outStats = nullptr
);

// Global runtime toggle wired to CVar `asset.binary_cache 1/0` (default ON)
bool& BinaryAssetCacheEnabled();

} // namespace Cogent::Resources
